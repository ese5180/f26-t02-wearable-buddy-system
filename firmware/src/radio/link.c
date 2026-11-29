/* SPDX-License-Identifier: Apache-2.0 */
/* Single runtime radio owner: queue, scheduler and packet dispatch.
 * 唯一运行期无线硬件使用者；重试和去重策略分别交给 exchange/history。 */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/random/random.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include "app_ble.h"
#include "gnss.h"
#include "radio_link.h"
#include "radio_driver.h"
#include "radio_exchange.h"
#include "radio_history.h"
#include "haptics.h"
#include "imu.h"
#include "roster.h"

LOG_MODULE_REGISTER(bg_lora, LOG_LEVEL_INF);

struct request { uint32_t app_request; uint8_t type; uint8_t tag; };
K_MSGQ_DEFINE(requests, sizeof(struct request), 8, 1);
K_MSGQ_DEFINE(urgent_alerts, sizeof(struct request), 8, 1);
K_SEM_DEFINE(radio_started, 0, 1);
static uint16_t next_sequence, boot_session;
static struct {
	uint16_t sequence, session;
	bool pending;
} incident[BG_MAX_TAGS + 1];
static uint16_t incident_sequence;
static int64_t incident_send_at;
static struct bg_radio_exchange exchange;
static uint32_t app_request;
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

static void make_frame(uint8_t *frame, uint8_t type, uint8_t tag, uint16_t seq)
{
	bg_radio_frame_encode(frame, type, tag, seq);
	frame[8] = bg_imu_motion();
	if (bg_radio_is_alert(type)) {
		sys_put_le16(boot_session, frame + 10);
	}
}

static void begin(uint8_t *frame, uint32_t now)
{
	uint16_t seq = sys_get_le16(frame + 6);
	/* QUERY expects a REPLY, not an ACK. Deterministic tag/sequence jitter
	 * separates retries without blocking reception or fabricating randomness. */
	bg_radio_exchange_start(&exchange, frame, now,
		frame[3] == BG_RADIO_QUERY || frame[3] == BG_RADIO_LOCATE ? 1500 : 600,
		80 + frame[4] * 17 + (seq % 7) * 25);
}

static void transmit_due(uint32_t now)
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
		bg_app_gather_done(frame[4], app_request, BG_APP_NO_ACK);
		app_request = 0;
		return;
	}
	LOG_INF("TX tag=T%02u type=%u seq=%u attempt=%u",
		frame[4], frame[3], seq, exchange.attempts + 1);
	atomic_inc(&counters[TX_ATTEMPTS]);
	int rc = bg_radio_driver_send(frame);
	bg_radio_exchange_sent(&exchange, (uint32_t)k_uptime_get());
	if (rc) {
		LOG_WRN("LoRa TX error rc=%d; bounded retry remains scheduled", rc);
	}
}

static void acknowledge(uint8_t *frame)
{
	/* Protocol1's reserved byte5 now optionally identifies the original type.
	 * Old peers ignore it; new peers still accept legacy zero-type ACKs. */
	frame[5] = frame[3];
	frame[3] = BG_RADIO_ACK;
	int rc = bg_radio_driver_send(frame);
	if (rc) {
		LOG_WRN("ACK send failed rc=%d; peer may retransmit", rc);
	}
}

static void receive_gather(uint8_t *frame, uint16_t seq)
{
	if (bg_radio_history_contains(&history, frame)) {
		atomic_inc(&counters[RX_DUPLICATES]);
		acknowledge(frame);
		return;
	}

	int rc = bg_haptics_play();
	if (rc != 0) {
		LOG_WRN("GATHER vibration not started seq=%u rc=%d", seq, rc);
		return; /* A busy motor can still accept a later retry. */
	}
	bg_radio_history_record(&history, frame);
	LOG_INF("GATHER vibration started seq=%u", seq);
	acknowledge(frame);
}

static void respond_position(uint16_t seq)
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
	int rc = bg_radio_driver_send_position(packet);
	LOG_INF("LOCATE reply seq=%u fix=%u result=%d", seq,
		last_position_reply.age_s != BG_POSITION_NO_FIX, rc);
}

static void send_incident_position(void)
{
	struct bg_position_frame position = {
		.tag = CONFIG_BUDDYGUARD_TAG_ID, .age_s = BG_POSITION_NO_FIX,
		.sequence = incident_sequence, .session = boot_session,
	};
	(void)bg_gnss_position(&position.latitude_e7, &position.longitude_e7, &position.age_s);
	uint8_t packet[BG_INCIDENT_POSITION_FRAME_SIZE];
	bg_incident_position_encode(packet, &position);
	int rc = bg_radio_driver_send_incident_position(packet);
	LOG_INF("INCIDENT position seq=%u fix=%u result=%d", position.sequence,
		position.age_s != BG_POSITION_NO_FIX, rc);
	incident_send_at = 0;
}

static void receive_incident_position(const uint8_t *frame, size_t size)
{
	struct bg_position_frame position;
	if (!bg_incident_position_decode(frame, size, &position)) {
		return;
	}
	uint8_t tag = position.tag;
	if (!incident[tag].pending || incident[tag].sequence != position.sequence ||
	    incident[tag].session != position.session) {
		return;
	}
	incident[tag].pending = false;
	atomic_inc(&counters[RX_VALID]);
	LOG_INF("INCIDENT position tag=T%02u seq=%u fix=%u", tag, position.sequence,
		position.age_s != BG_POSITION_NO_FIX);
	if (position.age_s != BG_POSITION_NO_FIX) {
		bg_app_position(tag, position.latitude_e7, position.longitude_e7, position.age_s);
	}
}

static void receive_position(const uint8_t *frame, size_t size)
{
	struct bg_position_frame position;
	if (!bg_position_decode(frame, size, &position) ||
	    !bg_radio_exchange_accept_position(&exchange, &position)) {
		return;
	}
	atomic_inc(&counters[TX_COMPLETED]);
	atomic_inc(&counters[RX_VALID]);
	bool has_fix = position.age_s != BG_POSITION_NO_FIX;
	LOG_INF("LOCATE complete tag=T%02u seq=%u fix=%u", position.tag, position.sequence, has_fix);
	if (has_fix) {
		bg_app_position(position.tag, position.latitude_e7, position.longitude_e7, position.age_s);
	}
}

static void dispatch(uint8_t *frame, int16_t rssi, int8_t snr)
{
	uint8_t type = frame[3];
	uint8_t tag = frame[4];
	uint16_t seq = sys_get_le16(frame + 6);
	atomic_inc(&counters[RX_VALID]);
	bool was_active = exchange.active;
	if (bg_radio_exchange_accept(&exchange, frame, BG_RADIO_FRAME_SIZE)) {
		atomic_inc(&counters[TX_COMPLETED]);
		if (IS_ENABLED(CONFIG_BUDDYGUARD_TAG_POSITION) && bg_radio_is_alert(exchange.frame[3])) {
			incident_sequence = seq;
			/* Allow the peer to switch its radio back to RX after its ACK. */
			incident_send_at = k_uptime_get() + 100;
		}
		bg_app_gather_done(tag, app_request, BG_APP_STARTED);
		app_request = 0;
		LOG_INF("%s tag=T%02u type=%u seq=%u attempt=%u rssi=%d snr=%d",
			exchange.frame[3] == BG_RADIO_QUERY ? "QUERY complete" :
				exchange.frame[3] == BG_RADIO_GATHER ? "GATHER confirmed" : "ACK",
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
			if (bg_radio_is_alert(type)) {
				incident[tag].sequence = seq;
				incident[tag].session = sys_get_le16(frame + 10);
				incident[tag].pending = true;
			}
			LOG_INF("RX tag=T%02u type=%u seq=%u rssi=%d snr=%d motion=%s battery=unavailable",
				tag, type, seq, rssi, snr, bg_motion_name(frame[8]));
			if (type == BG_RADIO_SOS) {
				LOG_WRN("ACTION: counselor check tag T%02u, SOS received", tag);
				bg_app_sos(tag);
			} else if (type == BG_RADIO_POSSIBLE_FALL) {
				LOG_WRN("ACTION: counselor check tag T%02u, POSSIBLE FALL received", tag);
				bg_app_possible_fall(tag);
			}
		} else {
			atomic_inc(&counters[RX_DUPLICATES]);
		}
		acknowledge(frame); /* Also ACK duplicates, even while another query waits. */
	} else if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
		type == BG_RADIO_GATHER && tag == CONFIG_BUDDYGUARD_TAG_ID) {
		receive_gather(frame, seq);
	} else if (IS_ENABLED(CONFIG_BUDDYGUARD_TAG_POSITION) &&
		   type == BG_RADIO_LOCATE && tag == CONFIG_BUDDYGUARD_TAG_ID) {
		respond_position(seq);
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

static void worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	k_sem_take(&radio_started, K_FOREVER);
	uint32_t identity = sys_rand32_get();
	next_sequence = (uint16_t)identity;
	boot_session = (uint16_t)(identity >> 16);
	uint32_t next_status = (uint32_t)k_uptime_get() + 3000;
	uint8_t locate_mask = 0;
	for (;;) {
		uint32_t now = (uint32_t)k_uptime_get();
		uint8_t frame[BG_INCIDENT_POSITION_FRAME_SIZE];
		struct request req;
		if (exchange.active && exchange.frame[3] == BG_RADIO_STATUS &&
		    k_msgq_num_used_get(&urgent_alerts) != 0) {
			exchange.active = false;
		}
		if (incident_send_at && !exchange.active && k_uptime_get() >= incident_send_at) {
			send_incident_position();
		}
		if (!exchange.active && !incident_send_at) {
			bool has_request = !locate_mask &&
				(k_msgq_get(&urgent_alerts, &req, K_NO_WAIT) == 0 ||
				 k_msgq_get(&requests, &req, K_NO_WAIT) == 0);
			if (has_request && req.type == BG_RADIO_LOCATE) {
				locate_mask = req.tag;
			}
			if (locate_mask) {
				uint8_t tag = find_lsb_set(locate_mask) - 1;
				locate_mask &= ~BIT(tag);
				make_frame(frame, BG_RADIO_LOCATE, tag, ++next_sequence);
				begin(frame, now);
			} else if (has_request) {
				make_frame(frame, req.type, req.tag, ++next_sequence);
				app_request = req.app_request;
				begin(frame, now);
			} else if (reply_pending) {
				make_frame(frame, BG_RADIO_REPLY, CONFIG_BUDDYGUARD_TAG_ID, reply_sequence);
				reply_pending = false;
				begin(frame, now);
			} else if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) &&
				(int32_t)(now - next_status) >= 0) {
				make_frame(frame, BG_RADIO_STATUS, CONFIG_BUDDYGUARD_TAG_ID, ++next_sequence);
				begin(frame, now);
				next_status = now + 10000;
			}
		}
		transmit_due(now);
		/* No nested ACK receive loop: EVERY valid frame reaches the dispatcher. */
		int16_t rssi;
		int8_t snr;
		/* Keep the established 200 ms RX window: this synchronous driver
		 * sleeps the radio on timeout, so very short windows can cut a packet. */
		int size = bg_radio_driver_receive(frame, K_MSEC(200), &rssi, &snr);
		if (size >= 0 && bg_radio_frame_valid(frame, (size_t)size)) {
			dispatch(frame, rssi, snr);
		} else if (IS_ENABLED(CONFIG_BUDDYGUARD_APP_BLE)) {
			if (size == BG_POSITION_FRAME_SIZE) {
				receive_position(frame, size);
			} else if (size == BG_INCIDENT_POSITION_FRAME_SIZE) {
				receive_incident_position(frame, size);
			}
		}
	}
}

K_THREAD_DEFINE(bg_lora_thread, 3072, worker, NULL, NULL, NULL, 5, 0, 0);

int bg_radio_init(void)
{
	int rc = bg_radio_driver_init();
	if (rc == 0) {
		k_sem_give(&radio_started);
	}
	return rc;
}

static int enqueue(uint8_t type, uint8_t tag, uint32_t request_id)
{
	struct request req = {.app_request = request_id, .type = type, .tag = tag};
	struct k_msgq *queue = bg_radio_is_alert(type) ? &urgent_alerts : &requests;
	int rc = k_msgq_put(queue, &req, K_NO_WAIT);
	if (rc) {
		atomic_inc(&counters[QUEUE_DROPS]);
		LOG_WRN("Radio command queue full: type=%u tag=T%02u", type, tag);
	}
	return rc;
}

int bg_radio_possible_fall(void)
{
	return IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) ? -EINVAL :
		enqueue(BG_RADIO_POSSIBLE_FALL, CONFIG_BUDDYGUARD_TAG_ID, 0);
}

int bg_radio_sos(void)
{
	return IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) ? -EINVAL :
		enqueue(BG_RADIO_SOS, CONFIG_BUDDYGUARD_TAG_ID, 0);
}

static int enqueue_counselor_request(uint8_t type, uint8_t tag, uint32_t request)
{
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || tag == 0 || tag > BG_MAX_TAGS) {
		return -EINVAL;
	}
	return enqueue(type, tag, request);
}

int bg_radio_query(uint8_t tag)
{
	return enqueue_counselor_request(BG_RADIO_QUERY, tag, 0);
}

int bg_radio_gather(uint8_t tag)
{
	return enqueue_counselor_request(BG_RADIO_GATHER, tag, 0);
}

int bg_radio_gather_for_app(uint8_t tag, uint32_t request)
{
	return enqueue_counselor_request(BG_RADIO_GATHER, tag, request);
}

int bg_radio_locate_group(void)
{
	uint32_t tags = bg_roster_known_mask();
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || !tags) {
		return -ENOENT;
	}
	return enqueue(BG_RADIO_LOCATE, (uint8_t)tags, 0);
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
