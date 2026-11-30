/* SPDX-License-Identifier: Apache-2.0 */
/* Counselor-only presence state; fresh BLE sequences drive loss/recovery and queued queries. */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "app_ble.h"
#include "alert_cue.h"
#include "radio_link.h"
#include "roster.h"
#include "wire.h"

LOG_MODULE_REGISTER(bg_roster, LOG_LEVEL_INF);

#if defined(CONFIG_BUDDYGUARD_COUNSELOR)
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/sys/atomic.h>

struct heartbeat {
	int64_t received_ms;
	uint16_t sequence;
	bool maintenance, seen;
};

struct member {
	struct heartbeat heartbeat;
	enum bg_app_tag_state state; /* owned by bg_roster_poll */
};
static struct k_spinlock heartbeat_lock;
static struct member roster[BG_MAX_TAGS + 1];
static atomic_t known_tags;
/* Count online -> missing transitions once; RAM resets this count on reboot. */
static atomic_t missing_events;

uint32_t bg_roster_missing_count(void)
{
	return (uint32_t)atomic_get(&missing_events);
}

uint32_t bg_roster_known_mask(void)
{
	return (uint32_t)atomic_get(&known_tags);
}

static struct heartbeat bg_roster_get_heartbeat(uint8_t tag)
{
	k_spinlock_key_t key = k_spin_lock(&heartbeat_lock);
	struct heartbeat heartbeat = roster[tag].heartbeat;
	k_spin_unlock(&heartbeat_lock, key);
	return heartbeat;
}

int64_t bg_roster_last_seen(uint8_t tag)
{
	const struct heartbeat heartbeat = bg_roster_get_heartbeat(tag);
	return heartbeat.seen ? heartbeat.received_ms : -1;
}

static bool bg_roster_parse_presence(struct bt_data *data, void *user_data)
{
	ARG_UNUSED(user_data);
	struct bg_presence_frame frame;
	if (data->type != BT_DATA_MANUFACTURER_DATA ||
		!bg_presence_decode(data->data, data->data_len, &frame)) {
		return true;
	}
	const int64_t now = k_uptime_get();
	k_spinlock_key_t key = k_spin_lock(&heartbeat_lock);
	struct heartbeat *heartbeat = &roster[frame.tag].heartbeat;
	if (!heartbeat->seen || heartbeat->sequence != frame.sequence) {
		*heartbeat = (struct heartbeat){.received_ms = now, .sequence = frame.sequence,
			.maintenance = (frame.flags & 1) != 0, .seen = true};
	}
	k_spin_unlock(&heartbeat_lock, key);
	atomic_or(&known_tags, BIT(frame.tag));
	return false;
}

static void bg_roster_on_advertisement(const bt_addr_le_t *addr, int8_t rssi, uint8_t type,
		     struct net_buf_simple *data)
{
	ARG_UNUSED(addr); ARG_UNUSED(rssi); ARG_UNUSED(type);
	bt_data_parse(data, bg_roster_parse_presence, NULL);
}

int bg_roster_start(void)
{
	/* Presence requires every fresh sequence, not discovery of each address
	 * once. The convenience macro enables controller duplicate filtering,
	 * which can suppress changing manufacturer payloads on this controller.
	 * Keep radio scan timing unchanged; deduplicate by sequence in our parser.
	 */
	const struct bt_le_scan_param parameters = {
		.type = BT_LE_SCAN_TYPE_PASSIVE,
		.options = BT_LE_SCAN_OPT_NONE,
		.interval = BT_GAP_SCAN_FAST_INTERVAL,
		.window = BT_GAP_SCAN_FAST_WINDOW,
	};
	int rc = bt_le_scan_start(&parameters, bg_roster_on_advertisement);
	if (rc == 0) {
		LOG_INF("Counselor BLE roster started: controller duplicate filtering OFF; demo timeout=%u ms; maintenance grace=%u s",
			CONFIG_BUDDYGUARD_PRESENCE_TIMEOUT_MS,
			CONFIG_BUDDYGUARD_MAINTENANCE_GRACE_SECONDS);
	}
	return rc;
}

void bg_roster_poll(void)
{
	for (uint8_t tag = 1; tag <= BG_MAX_TAGS; ++tag) {
		struct member *m = &roster[tag];
		const struct heartbeat heartbeat = bg_roster_get_heartbeat(tag);
		if (!heartbeat.seen) {
			continue;
		}
		/* Read uptime after the coherent snapshot, so a newer BLE timestamp
		 * cannot wrap into a large unsigned age. */
		int64_t age = k_uptime_get() - heartbeat.received_ms;
		int64_t timeout = heartbeat.maintenance ?
			CONFIG_BUDDYGUARD_MAINTENANCE_GRACE_SECONDS * 1000 :
			CONFIG_BUDDYGUARD_PRESENCE_TIMEOUT_MS;
		enum bg_app_tag_state next = heartbeat.maintenance ? BG_APP_MAINTENANCE : BG_APP_ONLINE;
		if (age > timeout) {
			next = BG_APP_MISSING;
		}
		if (next == m->state) {
			continue;
		}
		if (next == BG_APP_MISSING) {
			if (bg_roster_get_heartbeat(tag).received_ms != heartbeat.received_ms) {
				continue;
			}
			atomic_inc(&missing_events);
			LOG_WRN("BLE MISSING tag=T%02u age_ms=%lld; requesting LoRa status and location",
				tag, (long long)age);
			uint32_t id = bg_app_tag_event(tag, BG_APP_MISSING, heartbeat.received_ms);
			bg_alert_cue(tag, BG_ALERT_MISSING);
			(void)bg_radio_find_missing(tag, id);
		} else {
			bool recovered = m->state == BG_APP_MISSING;
			LOG_INF("%s tag=T%02u seq=%u maintenance=%u",
				recovered ? "RECOVERED" : next == BG_APP_MAINTENANCE ? "MAINTENANCE" : "ONLINE",
				tag, heartbeat.sequence, heartbeat.maintenance);
			if (recovered) {
				(void)bg_app_tag_event(tag, BG_APP_RECOVERED, heartbeat.received_ms);
			}
			if (!recovered || next == BG_APP_MAINTENANCE) {
				(void)bg_app_tag_event(tag, next, heartbeat.received_ms);
			}
		}
		m->state = next;
	}
}
#else
int bg_roster_start(void) { return 0; }
void bg_roster_poll(void) {}
uint32_t bg_roster_missing_count(void) { return 0; }
uint32_t bg_roster_known_mask(void) { return 0; }
int64_t bg_roster_last_seen(uint8_t tag) { ARG_UNUSED(tag); return -1; }
#endif
