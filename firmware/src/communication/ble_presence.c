/* SPDX-License-Identifier: Apache-2.0 */
/* BLE advertising, maintenance admission and the counselor roster. */
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/mgmt/mcumgr/transport/smp_bt.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include "ble_presence.h"
#include "ble_app.h"
#include "protocol.h"
#include "haptics.h"
#include "lora_link.h"

LOG_MODULE_REGISTER(bg_presence, LOG_LEVEL_INF);

/* 0xffff is a laboratory placeholder, not a company identifier for production.
 * On-air payload: company(2), protocol(1), tag(1), sequence LE(2), flags(1), role(1).
 * Flags: bit0 maintenance, bit1 unconfirmed. No child names or location are sent.
 */
static uint8_t presence[] = {0xff, 0xff, 1, CONFIG_BUDDYGUARD_TAG_ID, 0, 0, 0, 1};
static const struct bt_data ad[] = {
	BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
#if defined(CONFIG_BUDDYGUARD_APP_BLE)
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, BG_APP_SERVICE_UUID),
#else
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, SMP_BT_SVC_UUID_VAL),
#endif
	BT_DATA(BT_DATA_MANUFACTURER_DATA, presence, sizeof(presence)),
};
static const struct bt_data sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME,
		sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};
#if defined(CONFIG_BUDDYGUARD_APP_BLE)
static const struct bt_data maintenance_sd[] = {
	BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
	BT_DATA_BYTES(BT_DATA_UUID128_ALL, SMP_BT_SVC_UUID_VAL),
};
/* Zephyr's SMP transport registers at boot. Keep it available during maintenance. */
static bool smp_registered = true;
#endif

/* Non-connectable presence advertising. Interval units are 0.625 ms; the default
 * 100 ms (max 150 ms) equals Zephyr's BT_LE_ADV_NCONN_IDENTITY used before.
 */
#define ADV_UNITS(ms) ((ms) * 8 / 5)
static const struct bt_le_adv_param presence_params = BT_LE_ADV_PARAM_INIT(
	BT_LE_ADV_OPT_USE_IDENTITY, ADV_UNITS(CONFIG_BUDDYGUARD_PRESENCE_ADV_INTERVAL_MS),
	ADV_UNITS(CONFIG_BUDDYGUARD_PRESENCE_ADV_INTERVAL_MS * 3 / 2), NULL);

static atomic_t connected;
static atomic_t restart_advertising;
static atomic_t awaiting_recycle;
static atomic_t heartbeat_enabled = ATOMIC_INIT(1);
static atomic_t maintenance_deadline;
static bool advertising;
static bool advertising_connectable;
static uint16_t sequence;
static bool bg_presence_in_maintenance(void)
{
	uint32_t now = (uint32_t)(k_uptime_get() / 1000);
	uint32_t until = (uint32_t)atomic_get(&maintenance_deadline);
	return (int32_t)(until - now) > 0;
}

static void bg_presence_on_connected(struct bt_conn *conn, uint8_t error)
{
	ARG_UNUSED(conn);
	if (error) {
		atomic_set(&restart_advertising, 1);
		LOG_WRN("BLE connection failed: %u", error);
		return;
	}
	atomic_set(&connected, 1);
	LOG_INF("BLE client connected; presence advertising pauses during the connection");
}

static void bg_presence_on_disconnected(struct bt_conn *conn, uint8_t reason)
{
	ARG_UNUSED(conn);
	atomic_set(&awaiting_recycle, 1);
	atomic_set(&connected, 0);
	LOG_INF("BLE client disconnected: %u", reason);
}

static void bg_presence_on_recycled(void)
{
	/* Stopping a connectable advertisement also recycles its reserved
	 * connection object. Only a real client disconnection needs a restart.
	 */
	if (atomic_cas(&awaiting_recycle, 1, 0)) {
		atomic_set(&restart_advertising, 1);
	}
}

#if defined(CONFIG_BUDDYGUARD_APP_BLE)
static void bg_presence_on_security_changed(struct bt_conn *conn, bt_security_t level, enum bt_security_err error)
{
	ARG_UNUSED(conn);
	if (error != BT_SECURITY_ERR_SUCCESS) {
		LOG_WRN("BLE security failed: level=%u error=%u", level, error);
	} else {
		LOG_INF("BLE security ready: level=%u", level);
	}
}
#endif

BT_CONN_CB_DEFINE(connection_callbacks) = {
	.connected = bg_presence_on_connected,
	.disconnected = bg_presence_on_disconnected,
	.recycled = bg_presence_on_recycled,
#if defined(CONFIG_BUDDYGUARD_APP_BLE)
	.security_changed = bg_presence_on_security_changed,
#endif
};

static int bg_presence_update_advertising(void)
{
	bool maintenance = bg_presence_in_maintenance();
	bool connectable = maintenance || IS_ENABLED(CONFIG_BUDDYGUARD_APP_BLE);
	const struct bt_data *response = connectable ? sd : NULL;
	size_t response_len = connectable ? ARRAY_SIZE(sd) : 0;
	if (atomic_get(&connected)) {
		/* Limit the maintenance admission window; an active upload is allowed to
		 * finish. Production access authorization is a separate requirement.
		 */
		advertising = false;
		return 0;
	}
#if defined(CONFIG_BUDDYGUARD_APP_BLE)
	/* Wi-Fi builds keep the app's GATT layout stable through Wi-Fi maintenance. */
	bool enable_smp = maintenance && !IS_ENABLED(CONFIG_BUDDYGUARD_WIFI);
	if (smp_registered != enable_smp) {
		int rc = enable_smp ? smp_bt_register() : smp_bt_unregister();
		if (rc) {
			return rc;
		}
		smp_registered = enable_smp;
	}
	if (enable_smp) {
		response = maintenance_sd;
		response_len = ARRAY_SIZE(maintenance_sd);
	}
#endif
	if (atomic_cas(&restart_advertising, 1, 0)) {
		if (advertising) {
			(void)bt_le_adv_stop();
		}
		advertising = false;
	}
	if (!atomic_get(&heartbeat_enabled)) {
		if (advertising) {
			(void)bt_le_adv_stop();
			advertising = false;
		}
		return 0;
	}
	if (advertising && advertising_connectable != connectable) {
		(void)bt_le_adv_stop();
		advertising = false;
	}
	bg_presence_encode(presence, CONFIG_BUDDYGUARD_TAG_ID, sequence,
		(maintenance ? 1 : 0) | (boot_is_img_confirmed() ? 0 : 2),
		IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) ? 2 : 1);
	if (advertising) {
		return bt_le_adv_update_data(ad, ARRAY_SIZE(ad), response, response_len);
	}
	const struct bt_le_adv_param *params = connectable ?
		BT_LE_ADV_CONN_FAST_1 : &presence_params;
	int rc = bt_le_adv_start(params, ad, ARRAY_SIZE(ad), response, response_len);
	if (rc == 0) {
		advertising = true;
		advertising_connectable = connectable;
		LOG_INF("Advertising started: %s", IS_ENABLED(CONFIG_BUDDYGUARD_APP_BLE) ?
			"BuddyGuard App" : maintenance ? "maintenance/SMP" : "presence");
	}
	return rc;
}

int bg_presence_init(void)
{
	int rc = bt_enable(NULL);
#if defined(CONFIG_BUDDYGUARD_APP_BLE)
	if (rc == 0) {
		rc = settings_subsys_init();
	}
	if (rc == 0) {
		rc = settings_load();
	}
#endif
	if (rc == 0) {
		bg_presence_maintenance(CONFIG_BUDDYGUARD_MAINTENANCE_SECONDS);
	}
	return rc;
}

int bg_presence_tick(void)
{
	++sequence;
	return bg_presence_update_advertising();
}

void bg_presence_maintenance(unsigned seconds)
{
	atomic_set(&maintenance_deadline,
		(atomic_val_t)(k_uptime_get() / 1000 + seconds));
}

void bg_presence_heartbeat(bool enabled)
{
	atomic_set(&heartbeat_enabled, enabled);
}

struct bg_presence_status bg_presence_status(void)
{
	return (struct bg_presence_status) {
		.sequence = sequence, .advertising = advertising,
		.connected = atomic_get(&connected), .maintenance = bg_presence_in_maintenance(),
		.heartbeat = atomic_get(&heartbeat_enabled),
	};
}

/* Counselor roster */
#if defined(CONFIG_BUDDYGUARD_COUNSELOR)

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
