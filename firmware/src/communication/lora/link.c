/* SPDX-License-Identifier: Apache-2.0 */
/* Single runtime radio owner: queue, scheduler and packet dispatch. */
#include <errno.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include "app_ble.h"
#include "alert_cue.h"
#include "gnss.h"
#include "radio_link.h"
#include "radio_driver.h"
#include "radio_exchange.h"
#include "radio_history.h"
#include "haptics.h"
#include "imu.h"
#include "liveness.h"
#include "roster.h"
#include "wifi_fleet.h"
#if defined(CONFIG_SETTINGS)
#include <zephyr/settings/settings.h>
#endif

LOG_MODULE_REGISTER(bg_lora, LOG_LEVEL_INF);

struct request { uint32_t app_request; uint8_t type, tag, source, arg; };
/* During a missing investigation QUERY is followed by a direct LOCATE. */
static struct request missing_locate;
K_MSGQ_DEFINE(requests, sizeof(struct request), 8, 1);
K_MSGQ_DEFINE(urgent_alerts, sizeof(struct request), 8, 1);
K_MSGQ_DEFINE(missing_queries, sizeof(struct request), BG_MAX_TAGS * 2, 1);
K_SEM_DEFINE(radio_started, 0, 1);
static uint16_t next_sequence, boot_session;
static struct {
	int64_t deadline;
	uint32_t alert_id;
	uint16_t sequence, session;
	uint8_t source;
} incident[BG_MAX_TAGS + 1];
static uint16_t incident_sequence;
static int64_t incident_send_at;
static struct bg_radio_exchange exchange;
static uint32_t app_request;
static uint8_t request_source;
static uint32_t roll_call_request;
static struct bg_radio_history history;
static bool reply_pending;
static uint16_t reply_sequence;
static struct bg_position_frame last_position_reply;
static bool position_cached;

enum counter {
	TX_ATTEMPTS, TX_COMPLETED, TX_EXHAUSTED, RX_VALID, RX_INTERLEAVED,
	RX_DUPLICATES, QUERIES_RECEIVED, REPLIES_RECEIVED, QUEUE_DROPS, COUNTER_COUNT,
};
static atomic_t counters[COUNTER_COUNT];

/* Alerts the user raised that have not finished an exchange yet (bit0 SOS, bit1
 * POSSIBLE_FALL). Repeats of a waiting alert are merged, so the urgent queue holds
 * at most one per type; the mask is saved if the MCU must reset and resent at boot. */
/* Guarded by alert_lock: callers run in the input thread, the fall-prompt queue,
 * the shell and the LoRa thread, so check-and-update must be one step. */
static struct k_spinlock alert_lock;
static uint8_t alert_unsent, alerts_waiting[2];
static atomic_t resend_at_boot;

static unsigned bg_radio_alert_index(uint8_t type) { return type == BG_RADIO_SOS ? 0 : 1; }

static void bg_radio_alert_finished(uint8_t type)
{
	unsigned i = bg_radio_alert_index(type);
	k_spinlock_key_t key = k_spin_lock(&alert_lock);
	if (alerts_waiting[i] == 0) {
		alert_unsent &= ~BIT(i);
	}
	k_spin_unlock(&alert_lock, key);
}

void bg_radio_save_unsent_alerts(void)
{
	k_spinlock_key_t key = k_spin_lock(&alert_lock);
	uint8_t mask = alert_unsent;
	k_spin_unlock(&alert_lock, key);
	int rc = -ENOTSUP;
#if defined(CONFIG_SETTINGS)
	/* Also clear a stale key, so nothing old is resent on a later boot. */
	rc = mask ? settings_save_one("bg_lora/unsent", &mask, sizeof(mask)) :
		settings_delete("bg_lora/unsent");
#endif
	LOG_WRN("Unsent alerts before reset: mask=0x%02x saved_rc=%d", mask, rc);
}

#if defined(CONFIG_SETTINGS) && !defined(CONFIG_BUDDYGUARD_COUNSELOR)
static int bg_radio_load_unsent(const char *key, size_t len, settings_read_cb read, void *arg)
{
	uint8_t mask;
	if (strcmp(key, "unsent") || len != sizeof(mask) || read(arg, &mask, sizeof(mask)) != sizeof(mask)) {
		return -EINVAL;
	}
	atomic_set(&resend_at_boot, mask & 0x3);
	return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(bg_lora, "bg_lora", NULL, bg_radio_load_unsent, NULL, NULL);
#endif

static void bg_radio_make_frame(uint8_t *frame, uint8_t type, uint8_t tag, uint16_t seq)
{
	bg_radio_frame_encode(frame, type, tag, seq);
	frame[8] = bg_imu_motion();
	if (bg_radio_is_alert(type)) {
		sys_put_le16(boot_session, frame + 10);
	}
}

static void bg_radio_begin_exchange(uint8_t *frame, uint32_t now)
{
	uint16_t seq = sys_get_le16(frame + 6);
	/* QUERY expects a REPLY, not an ACK. Deterministic tag/sequence jitter
	 * separates retries without blocking reception or fabricating randomness. */
	bg_radio_exchange_start(&exchange, frame, now,
		frame[3] == BG_RADIO_QUERY || frame[3] == BG_RADIO_LOCATE ? 1500 : 600,
		80 + frame[4] * 17 + (seq % 7) * 25);
}

static void bg_radio_finish_location(const struct bg_position_frame *position, uint8_t source, uint32_t related)
{
	bool has_fix = position->age_s != BG_POSITION_NO_FIX;
	if (has_fix) {
		bg_app_position(position->tag, position->latitude_e7, position->longitude_e7, position->age_s);
	}
	bg_app_position_status(position->tag, source, related,
			       has_fix ? BG_APP_FIX_FRESH : BG_APP_FIX_NONE);
}

static void bg_radio_report_timeout(const uint8_t *frame)
{
	uint8_t tag = frame[4];
	if (frame[3] == BG_RADIO_GATHER) {
		bg_app_gather_done(tag, app_request, BG_APP_NO_ACK);
	} else if (frame[3] == BG_RADIO_WIFI_WINDOW) {
		bg_app_wifi_done(tag, app_request, BG_APP_NO_ACK);
	} else if (frame[3] == BG_RADIO_LOCATE) {
		bg_app_position_status(tag, request_source, app_request, BG_APP_FIX_NO_REPLY);
	} else if (frame[3] == BG_RADIO_QUERY && request_source == BG_ALERT_MISSING) {
		bg_app_reachability(tag, app_request, BG_APP_REACH_NO_REPLY);
		bg_app_position_status(tag, request_source, app_request, BG_APP_FIX_NO_REPLY);
	}
}

static void bg_radio_transmit_due(uint32_t now)
{
	enum bg_radio_exchange_action action = bg_radio_exchange_next(&exchange, now);
	if (action == BG_EXCHANGE_WAIT) {
		return;
	}
	uint8_t *frame = exchange.frame;
	uint16_t seq = sys_get_le16(frame + 6);
	if (action == BG_EXCHANGE_EXHAUSTED) {
		atomic_inc(&counters[TX_EXHAUSTED]);
		LOG_WRN("Delivery unconfirmed tag=T%02u type=%u seq=%u after %u attempts",
			frame[4], frame[3], seq, exchange.attempts);
		if (bg_radio_is_alert(frame[3])) {
			bg_radio_alert_finished(frame[3]);
		}
		bg_radio_report_timeout(frame);
		app_request = 0;
		return;
	}
	LOG_INF("TX tag=T%02u type=%u seq=%u attempt=%u",
		frame[4], frame[3], seq, exchange.attempts + 1);
	atomic_inc(&counters[TX_ATTEMPTS]);
	int rc = bg_radio_driver_send(frame, BG_RADIO_FRAME_SIZE);
	bg_radio_exchange_sent(&exchange, (uint32_t)k_uptime_get());
	if (rc) {
		LOG_WRN("LoRa TX error rc=%d; bounded retry remains scheduled", rc);
	}
}

static void bg_radio_acknowledge(uint8_t *frame)
{
	/* Protocol1's reserved byte5 now optionally identifies the original type.
	 * Old peers ignore it; new peers still accept legacy zero-type ACKs. */
	frame[5] = frame[3];
	frame[3] = BG_RADIO_ACK;
	int rc = bg_radio_driver_send(frame, BG_RADIO_FRAME_SIZE);
	if (rc) {
		LOG_WRN("ACK send failed rc=%d; peer may retransmit", rc);
	}
}

static void bg_radio_receive_gather(uint8_t *frame, uint16_t seq)
{
	if (bg_radio_history_contains(&history, frame)) {
		atomic_inc(&counters[RX_DUPLICATES]);
		bg_radio_acknowledge(frame);
		return;
	}

	int rc = bg_haptics_play();
	if (rc != 0) {
		LOG_WRN("GATHER vibration not started seq=%u rc=%d", seq, rc);
		return; /* A busy motor can still accept a later retry. */
	}
	bg_radio_history_record(&history, frame);
	LOG_INF("GATHER vibration started seq=%u", seq);
	bg_radio_acknowledge(frame);
}

static void bg_radio_receive_wifi_window(uint8_t *frame, uint16_t seq)
{
	if (bg_radio_history_contains(&history, frame)) {
		atomic_inc(&counters[RX_DUPLICATES]);
		bg_radio_acknowledge(frame);
		return;
	}
	bg_radio_history_record(&history, frame);
	LOG_INF("WIFI_WINDOW %u min seq=%u", frame[9], seq);
	bg_wifi_base_window((uint32_t)frame[9] * 60U);
	bg_radio_acknowledge(frame);
}

static void bg_radio_respond_position(uint16_t seq)
{
	if (!position_cached || last_position_reply.sequence != seq) {
		last_position_reply = (struct bg_position_frame){
			.sequence = seq, .tag = CONFIG_BUDDYGUARD_TAG_ID, .age_s = BG_POSITION_NO_FIX,
		};
		(void)bg_gnss_position(&last_position_reply.latitude_e7, &last_position_reply.longitude_e7,
				       &last_position_reply.age_s);
		position_cached = true;
	}
	uint8_t packet[BG_POSITION_FRAME_SIZE];
	bg_position_encode(packet, &last_position_reply);
	int rc = bg_radio_driver_send(packet, sizeof(packet));
	LOG_INF("LOCATE reply seq=%u fix=%u result=%d", seq,
		last_position_reply.age_s != BG_POSITION_NO_FIX, rc);
}

static void bg_radio_send_incident_position(void)
{
	struct bg_position_frame position = {
		.tag = CONFIG_BUDDYGUARD_TAG_ID, .age_s = BG_POSITION_NO_FIX,
		.sequence = incident_sequence, .session = boot_session,
	};
	(void)bg_gnss_position(&position.latitude_e7, &position.longitude_e7, &position.age_s);
	uint8_t packet[BG_INCIDENT_POSITION_FRAME_SIZE];
	bg_incident_position_encode(packet, &position);
	int rc = bg_radio_driver_send(packet, sizeof(packet));
	LOG_INF("INCIDENT position seq=%u fix=%u result=%d", position.sequence,
		position.age_s != BG_POSITION_NO_FIX, rc);
	incident_send_at = 0;
}

static void bg_radio_receive_incident_position(const uint8_t *frame, size_t size)
{
	struct bg_position_frame position;
	if (!bg_incident_position_decode(frame, size, &position)) {
		return;
	}
	uint8_t tag = position.tag;
	if (!incident[tag].deadline || incident[tag].sequence != position.sequence ||
	    incident[tag].session != position.session) {
		return;
	}
	incident[tag].deadline = 0;
	atomic_inc(&counters[RX_VALID]);
	LOG_INF("INCIDENT position tag=T%02u seq=%u fix=%u", tag, position.sequence,
		position.age_s != BG_POSITION_NO_FIX);
	bg_radio_finish_location(&position, incident[tag].source, incident[tag].alert_id);
}

static void bg_radio_receive_position(const uint8_t *frame, size_t size)
{
	struct bg_position_frame position;
	if (!bg_position_decode(frame, size, &position) ||
	    !bg_radio_exchange_accept_position(&exchange, &position)) {
		return;
	}
	atomic_inc(&counters[TX_COMPLETED]);
	atomic_inc(&counters[RX_VALID]);
	LOG_INF("LOCATE complete tag=T%02u seq=%u fix=%u", position.tag, position.sequence,
		position.age_s != BG_POSITION_NO_FIX);
	bg_radio_finish_location(&position, request_source, app_request);
	app_request = 0;
}

static void bg_radio_dispatch(uint8_t *frame, int16_t rssi, int8_t snr)
{
	uint8_t type = frame[3];
	uint8_t tag = frame[4];
	uint16_t seq = sys_get_le16(frame + 6);
	atomic_inc(&counters[RX_VALID]);
	bool was_active = exchange.active;
	if (bg_radio_exchange_accept(&exchange, frame, BG_RADIO_FRAME_SIZE)) {
		atomic_inc(&counters[TX_COMPLETED]);
		if (bg_radio_is_alert(exchange.frame[3])) {
			bg_radio_alert_finished(exchange.frame[3]);
		}
		if (IS_ENABLED(CONFIG_BUDDYGUARD_TAG_POSITION) && bg_radio_is_alert(exchange.frame[3])) {
			incident_sequence = seq;
			/* Allow the peer to switch its radio back to RX after its ACK. */
			incident_send_at = k_uptime_get() + 100;
		}
		if (exchange.frame[3] == BG_RADIO_QUERY && request_source == BG_ALERT_MISSING) {
			bg_app_reachability(tag, app_request, BG_APP_REACH_REPLY);
			missing_locate = (struct request){.tag = tag, .type = BG_RADIO_LOCATE,
				.source = BG_ALERT_MISSING, .app_request = app_request};
		} else if (exchange.frame[3] == BG_RADIO_GATHER) {
			bg_app_gather_done(tag, app_request, BG_APP_STARTED);
		} else if (exchange.frame[3] == BG_RADIO_WIFI_WINDOW) {
			bg_app_wifi_done(tag, app_request, BG_APP_STARTED);
		}
		app_request = 0;
		LOG_INF("%s tag=T%02u type=%u seq=%u attempt=%u rssi=%d snr=%d",
			exchange.frame[3] == BG_RADIO_QUERY ? "QUERY complete" :
				exchange.frame[3] == BG_RADIO_GATHER ? "GATHER confirmed" :
				exchange.frame[3] == BG_RADIO_WIFI_WINDOW ? "WIFI_WINDOW confirmed" : "ACK",
			tag, exchange.frame[3], seq, exchange.attempts, rssi, snr);
	} else if (was_active && type != BG_RADIO_ACK) {
		atomic_inc(&counters[RX_INTERLEAVED]);
		LOG_INF("Dispatch while waiting tag=T%02u type=%u seq=%u", tag, type, seq);
	}

	if (IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
		(type == BG_RADIO_STATUS || type == BG_RADIO_SOS || type == BG_RADIO_POSSIBLE_FALL || type == BG_RADIO_REPLY)) {
		if (type == BG_RADIO_REPLY) {
			atomic_inc(&counters[REPLIES_RECEIVED]);
		}
		bool duplicate = bg_radio_history_seen(&history, frame);
		if (!duplicate) {
			LOG_INF("RX tag=T%02u type=%u seq=%u rssi=%d snr=%d motion=%s battery=unavailable",
				tag, type, seq, rssi, snr, bg_motion_name(frame[8]));
			if (bg_radio_is_alert(type)) {
				enum bg_alert_cause cause = type == BG_RADIO_SOS ? BG_ALERT_SOS : BG_ALERT_FALL;
				LOG_WRN("ACTION: counselor check tag T%02u, %s received", tag,
					cause == BG_ALERT_SOS ? "SOS" : "POSSIBLE FALL");
				if (incident[tag].deadline) {
					bg_app_position_status(tag, incident[tag].source,
						incident[tag].alert_id, BG_APP_FIX_NO_REPLY);
				}
				incident[tag].alert_id = bg_app_alert(tag, cause);
				incident[tag].source = cause;
				incident[tag].sequence = seq;
				incident[tag].session = sys_get_le16(frame + 10);
				incident[tag].deadline = k_uptime_get() + 4500;
				bg_alert_cue(tag, cause);
				bg_app_position_status(tag, cause, incident[tag].alert_id, BG_APP_FIX_WAITING);
			}
		} else {
			atomic_inc(&counters[RX_DUPLICATES]);
		}
		bg_radio_acknowledge(frame); /* Also ACK duplicates, even while another query waits. */
	} else if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
		type == BG_RADIO_GATHER && tag == CONFIG_BUDDYGUARD_TAG_ID) {
		bg_radio_receive_gather(frame, seq);
	} else if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
		type == BG_RADIO_WIFI_WINDOW && tag == CONFIG_BUDDYGUARD_TAG_ID) {
		bg_radio_receive_wifi_window(frame, seq);
	} else if (IS_ENABLED(CONFIG_BUDDYGUARD_TAG_POSITION) &&
		   type == BG_RADIO_LOCATE && tag == CONFIG_BUDDYGUARD_TAG_ID) {
		bg_radio_respond_position(seq);
	} else if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
		type == BG_RADIO_QUERY && tag == CONFIG_BUDDYGUARD_TAG_ID) {
		atomic_inc(&counters[QUERIES_RECEIVED]);
		LOG_INF("Received counselor QUERY seq=%u", seq);
		/* Keep one deferred response while an existing STATUS/SOS finishes.
		 * Duplicate QUERY retries reuse the sequence and coalesce with REPLY. */
		if (!(exchange.active && exchange.frame[3] == BG_RADIO_REPLY &&
			sys_get_le16(exchange.frame + 6) == seq)) {
			if (reply_pending && reply_sequence != seq) {
				LOG_WRN("Replacing deferred QUERY reply seq=%u with seq=%u",
					reply_sequence, seq);
			}
			reply_pending = true;
			reply_sequence = seq;
		}
	}
}

static void bg_radio_expire_incident_positions(int64_t now)
{
	for (uint8_t tag = 1; tag <= BG_MAX_TAGS; ++tag) {
		if (incident[tag].deadline && now >= incident[tag].deadline) {
			incident[tag].deadline = 0;
			bg_app_position_status(tag, incident[tag].source,
					       incident[tag].alert_id, BG_APP_FIX_NO_REPLY);
		}
	}
}

static void bg_radio_begin_request(const struct request *r, uint32_t now)
{
	uint8_t frame[BG_RADIO_FRAME_SIZE];
	if (bg_radio_is_alert(r->type)) {
		k_spinlock_key_t key = k_spin_lock(&alert_lock);
		if (alerts_waiting[bg_radio_alert_index(r->type)]) {
			--alerts_waiting[bg_radio_alert_index(r->type)];
		}
		k_spin_unlock(&alert_lock, key);
	}
	bg_radio_make_frame(frame, r->type, r->tag, ++next_sequence);
	if (r->type == BG_RADIO_WIFI_WINDOW) {
		frame[9] = r->arg;
	}
	app_request = r->app_request;
	request_source = r->source;
	if (r->type == BG_RADIO_LOCATE && r->source == BG_APP_ROLL_CALL) {
		bg_app_position_status(r->tag, r->source, r->app_request, BG_APP_FIX_WAITING);
	}
	bg_radio_begin_exchange(frame, now);
}

static void bg_radio_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	k_sem_take(&radio_started, K_FOREVER);
	uint32_t identity = sys_rand32_get();
	next_sequence = (uint16_t)identity;
	boot_session = (uint16_t)(identity >> 16);
	uint32_t next_status = (uint32_t)k_uptime_get() + 3000;
	uint8_t locate_mask = 0;
	for (;;) {
		bg_live_kick(BG_LIVE_LORA);
		if (bg_live_lora_hang_requested()) {
			LOG_ERR("TEST: LoRa thread blocking forever (bg live hang lora)");
			k_sleep(K_FOREVER);
		}
		atomic_val_t resend = atomic_clear(&resend_at_boot);
		if (resend) {
			LOG_WRN("Resending alerts left unsent before the last reset: mask=0x%02x", (unsigned)resend);
#if defined(CONFIG_SETTINGS)
			(void)settings_delete("bg_lora/unsent");
#endif
			if (resend & BIT(0)) { (void)bg_radio_sos(); }
			if (resend & BIT(1)) { (void)bg_radio_possible_fall(); }
		}
		int64_t uptime = k_uptime_get();
		uint32_t now = (uint32_t)uptime;
		uint8_t frame[BG_INCIDENT_POSITION_FRAME_SIZE];
		if (IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR)) {
			bg_radio_expire_incident_positions(uptime);
		}
		struct request req;
		if (exchange.active && exchange.frame[3] == BG_RADIO_STATUS &&
		    k_msgq_num_used_get(&urgent_alerts) != 0) {
			exchange.active = false;
		}
		if (incident_send_at && !exchange.active && k_uptime_get() >= incident_send_at) {
			bg_radio_send_incident_position();
		}
		if (!exchange.active && !incident_send_at) {
			struct request next;
			if (missing_locate.type) {
				next = missing_locate;
				missing_locate.type = 0;
				bg_radio_begin_request(&next, now);
			} else if (k_msgq_get(&missing_queries, &next, K_NO_WAIT) == 0) {
				bg_radio_begin_request(&next, now);
			} else {
				bool has_request = !locate_mask &&
					(k_msgq_get(&urgent_alerts, &req, K_NO_WAIT) == 0 ||
					 k_msgq_get(&requests, &req, K_NO_WAIT) == 0);
				/* In the queue, LOCATE stores the roll-call roster as a bit mask. */
				if (has_request && req.type == BG_RADIO_LOCATE) {
					locate_mask = req.tag;
					roll_call_request = req.app_request;
				}
				if (locate_mask) {
					uint8_t tag = find_lsb_set(locate_mask) - 1;
					locate_mask &= ~BIT(tag);
					next = (struct request){.tag = tag, .type = BG_RADIO_LOCATE,
						.source = BG_APP_ROLL_CALL, .app_request = roll_call_request};
					bg_radio_begin_request(&next, now);
				} else if (has_request) {
					bg_radio_begin_request(&req, now);
				} else if (reply_pending) {
					bg_radio_make_frame(frame, BG_RADIO_REPLY, CONFIG_BUDDYGUARD_TAG_ID, reply_sequence);
					reply_pending = false;
					bg_radio_begin_exchange(frame, now);
				} else if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
					(int32_t)(now - next_status) >= 0) {
					bg_radio_make_frame(frame, BG_RADIO_STATUS, CONFIG_BUDDYGUARD_TAG_ID, ++next_sequence);
					bg_radio_begin_exchange(frame, now);
					next_status = now + 10000;
				}
			}
		}
		bg_radio_transmit_due(now);
		/* No nested ACK receive loop: EVERY valid frame reaches the dispatcher. */
		int16_t rssi;
		int8_t snr;
		/* Keep the established 200 ms RX window: this synchronous driver
		 * sleeps the radio on timeout, so very short windows can cut a packet. */
		int size = bg_radio_driver_receive(frame, K_MSEC(200), &rssi, &snr);
		if (size >= 0 && bg_radio_frame_valid(frame, (size_t)size)) {
			bg_radio_dispatch(frame, rssi, snr);
		} else if (IS_ENABLED(CONFIG_BUDDYGUARD_APP_BLE)) {
			if (size == BG_POSITION_FRAME_SIZE) {
				bg_radio_receive_position(frame, size);
			} else if (size == BG_INCIDENT_POSITION_FRAME_SIZE) {
				bg_radio_receive_incident_position(frame, size);
			}
		}
	}
}

K_THREAD_DEFINE(bg_lora_thread, 3072, bg_radio_worker, NULL, NULL, NULL, 5, 0, 0);

int bg_radio_init(void)
{
	int rc = bg_radio_driver_init();
	if (rc == 0) {
		k_sem_give(&radio_started);
	}
	return rc;
}

static int bg_radio_enqueue_request(struct request req)
{
	struct k_msgq *queue = &requests;
	if (bg_radio_is_alert(req.type)) {
		queue = &urgent_alerts;
	} else if (req.source == BG_ALERT_MISSING) {
		queue = &missing_queries;
	}
	int rc = k_msgq_put(queue, &req, K_NO_WAIT);
	if (rc) {
		static int64_t last_warning = -5000;
		atomic_inc(&counters[QUEUE_DROPS]);
		if (k_uptime_get() - last_warning >= 5000) { /* counted always, logged at most every 5 s */
			LOG_WRN("Radio command queue full: type=%u tag=T%02u drops=%ld", req.type, req.tag,
				(long)atomic_get(&counters[QUEUE_DROPS]));
			last_warning = k_uptime_get();
		}
	}
	return rc;
}

static int bg_radio_enqueue_type(uint8_t type, uint8_t tag, uint32_t request_id)
{
	return bg_radio_enqueue_request((struct request){.app_request = request_id, .type = type, .tag = tag});
}

static int bg_radio_enqueue_alert(uint8_t type)
{
	if (IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR)) {
		return -EINVAL;
	}
	unsigned i = bg_radio_alert_index(type);
	k_spinlock_key_t key = k_spin_lock(&alert_lock);
	alert_unsent |= BIT(i);
	bool merged = alerts_waiting[i] > 0;
	if (!merged) {
		++alerts_waiting[i]; /* before the put, so the LoRa thread never sees it uncounted */
	}
	k_spin_unlock(&alert_lock, key);
	if (merged) {
		/* One waiting frame per type already carries this alert to C01. */
		LOG_INF("Alert type=%u already waiting to send; merged", type);
		return 0;
	}
	int rc = bg_radio_enqueue_type(type, CONFIG_BUDDYGUARD_TAG_ID, 0);
	if (rc) {
		key = k_spin_lock(&alert_lock);
		--alerts_waiting[i];
		k_spin_unlock(&alert_lock, key);
	}
	return rc;
}

int bg_radio_possible_fall(void)
{
	return bg_radio_enqueue_alert(BG_RADIO_POSSIBLE_FALL);
}

int bg_radio_sos(void)
{
	return bg_radio_enqueue_alert(BG_RADIO_SOS);
}

static int bg_radio_enqueue_counselor_request(uint8_t type, uint8_t tag, uint32_t request)
{
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || tag == 0 || tag > BG_MAX_TAGS) {
		return -EINVAL;
	}
	return bg_radio_enqueue_type(type, tag, request);
}

int bg_radio_query(uint8_t tag)
{
	return bg_radio_enqueue_counselor_request(BG_RADIO_QUERY, tag, 0);
}

int bg_radio_find_missing(uint8_t tag, uint32_t alert_id)
{
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || !tag || tag > BG_MAX_TAGS) {
		return -EINVAL;
	}
	LOG_INF("MISSING investigation tag=T%02u alert=%u", tag, alert_id);
	bg_app_reachability(tag, alert_id, BG_APP_REACH_WAITING);
	bg_app_position_status(tag, BG_ALERT_MISSING, alert_id, BG_APP_FIX_WAITING);
	int rc = bg_radio_enqueue_request((struct request){.type = BG_RADIO_QUERY, .tag = tag,
		.source = BG_ALERT_MISSING, .app_request = alert_id});
	if (rc) {
		bg_app_reachability(tag, alert_id, BG_APP_REACH_NO_REPLY);
		bg_app_position_status(tag, BG_ALERT_MISSING, alert_id, BG_APP_FIX_NO_REPLY);
	}
	return rc;
}

int bg_radio_gather(uint8_t tag)
{
	return bg_radio_enqueue_counselor_request(BG_RADIO_GATHER, tag, 0);
}

int bg_radio_gather_for_app(uint8_t tag, uint32_t request)
{
	return bg_radio_enqueue_counselor_request(BG_RADIO_GATHER, tag, request);
}

int bg_radio_locate_group(void)
{
	return bg_radio_locate_group_for_app(0);
}

int bg_radio_locate_group_for_app(uint32_t request)
{
	uint32_t tags = bg_roster_known_mask();
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || !tags) {
		return -ENOENT;
	}
	return bg_radio_enqueue_type(BG_RADIO_LOCATE, (uint8_t)tags, request);
}

int bg_radio_wifi_window_for_app(uint8_t minutes, uint32_t request)
{
	uint32_t tags = bg_roster_known_mask();
	int queued = 0;
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || !minutes || minutes > BG_WIFI_WINDOW_MAX_MIN) {
		return -EINVAL;
	}
	for (uint8_t tag = 1; tag <= BG_MAX_TAGS; ++tag) {
		if ((tags & BIT(tag)) && bg_radio_enqueue_request((struct request){.app_request = request,
			.type = BG_RADIO_WIFI_WINDOW, .tag = tag, .arg = minutes}) == 0) {
			queued |= BIT(tag);
		}
	}
	return queued;
}

struct bg_radio_stats bg_radio_get_stats(void)
{
	return (struct bg_radio_stats) {
		.tx_attempts = atomic_get(&counters[TX_ATTEMPTS]),
		.tx_completed = atomic_get(&counters[TX_COMPLETED]),
		.tx_exhausted = atomic_get(&counters[TX_EXHAUSTED]),
		.rx_valid = atomic_get(&counters[RX_VALID]),
		.rx_interleaved = atomic_get(&counters[RX_INTERLEAVED]),
		.rx_duplicates = atomic_get(&counters[RX_DUPLICATES]),
		.queries_received = atomic_get(&counters[QUERIES_RECEIVED]),
		.replies_received = atomic_get(&counters[REPLIES_RECEIVED]),
		.queue_drops = atomic_get(&counters[QUEUE_DROPS]),
	};
}
