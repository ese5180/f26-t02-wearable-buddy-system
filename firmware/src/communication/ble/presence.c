/* SPDX-License-Identifier: Apache-2.0 */
/* Owns BLE advertising and maintenance admission; callbacks publish lifecycle state. */
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/mgmt/mcumgr/transport/smp_bt.h>
#include <zephyr/settings/settings.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include "presence.h"
#include "app_ble.h"
#include "wire.h"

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
