/* SPDX-License-Identifier: Apache-2.0 */
/* Collect fleet snapshots and run cloud I/O on a separate worker. */
#include <zephyr/app_version.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>
#include <soc/usb_serial_jtag_struct.h>
#include "memfault/core/platform/device_info.h"
#include "memfault/metrics/metrics.h"
#include "fleet.h"
#include "imu.h"
#include "lora_link.h"
#include "ble_presence.h"

#if defined(CONFIG_BUDDYGUARD_WIFI)
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zephyr/dfu/flash_img.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/net_if.h>
#include <zephyr/net/net_mgmt.h>
#include <zephyr/net/sntp.h>
#include <zephyr/net/wifi_mgmt.h>
#include <zephyr/settings/settings.h>
#include <zephyr/shell/shell.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/clock.h>
#include "memfault/components.h"
#include "memfault/ports/zephyr/http.h"
#include "protocol.h"
#endif

static atomic_t usb_host_active;

/* Tag images carry a compiled tag ID, so every tag needs its own image. A distinct
 * hardware version per tag lets ONE Memfault release hold the counselor image and
 * each tag's image, and update the whole system together. T01 keeps the original
 * string so its existing Memfault identity is unchanged.
 */
#if defined(CONFIG_BUDDYGUARD_COUNSELOR)
#define BG_HW_VERSION "xiao-esp32s3-wio-counselor-v1"
#elif CONFIG_BUDDYGUARD_TAG_ID == 1
#define BG_HW_VERSION "xiao-esp32s3-wio-tag-v1"
#else
#define BG_HW_VERSION "xiao-esp32s3-wio-tag-v1-t0" STRINGIFY(CONFIG_BUDDYGUARD_TAG_ID)
#endif

void memfault_platform_get_device_info(sMemfaultDeviceInfo *info)
{
	*info = (sMemfaultDeviceInfo){
		.device_serial = CONFIG_BUDDYGUARD_DEVICE_SERIAL,
		.software_type = IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) ?
			"buddyguard-counselor" : "buddyguard-tag",
		.software_version = APP_VERSION_STRING,
		/* Cloud hardware variants distinguish the two product roles, even
		 * though both currently use the same development kit. */
		.hardware_version = BG_HW_VERSION,
	};
}

/* Observe USB SOF progression, not a guessed battery percentage or VBUS voltage.
 * Called in main context so the heartbeat callback never sleeps. USB host activity
 * alone does not identify the supply when a battery/external source is attached.
 */
void bg_fleet_poll(void)
{
	uint32_t frame = USB_SERIAL_JTAG.fram_num.sof_frame_index;
	k_sleep(K_MSEC(3));
	atomic_set(&usb_host_active,
		frame != USB_SERIAL_JTAG.fram_num.sof_frame_index);
}

bool bg_fleet_usb_host_active(void)
{
	return atomic_get(&usb_host_active) != 0;
}

void memfault_metrics_heartbeat_collect_data(void)
{
	/* Snapshot existing services; the SDK supplies CPU/heap/thread metrics. */
	struct bg_radio_stats radio = bg_radio_get_stats();
	struct bg_imu_snapshot imu = bg_imu_get();
	bool usb = atomic_get(&usb_host_active) != 0;
	MEMFAULT_METRIC_SET_UNSIGNED(bg_uptime_s, (uint32_t)(k_uptime_get() / 1000));
	MEMFAULT_METRIC_SET_UNSIGNED(bg_lora_rx_total, radio.rx_valid);
	MEMFAULT_METRIC_SET_UNSIGNED(bg_lora_failed_total, radio.tx_exhausted);
	MEMFAULT_METRIC_SET_UNSIGNED(bg_lora_queue_drops_total, radio.queue_drops);
	MEMFAULT_METRIC_SET_UNSIGNED(bg_missing_events_total, bg_roster_missing_count());
	MEMFAULT_METRIC_SET_UNSIGNED(bg_imu_available, imu.available);
	MEMFAULT_METRIC_SET_UNSIGNED(bg_motion, bg_imu_motion());
	MEMFAULT_METRIC_SET_UNSIGNED(bg_image_confirmed, boot_is_img_confirmed());
	MEMFAULT_METRIC_SET_UNSIGNED(bg_usb_host_active, usb);
	MEMFAULT_METRIC_SET_STRING(bg_power_status, usb ? "USB_HOST_ACTIVE" : "UNKNOWN");
	MEMFAULT_METRIC_SET_UNSIGNED(bg_battery_soc_available, 0);
	/* Report the running firmware policy, not an assumed cloud cohort assignment.
	 * A/B only changes diagnostic sampling; BLE presence and alarms are unchanged. */
	unsigned interval = CONFIG_MEMFAULT_METRICS_HEARTBEAT_INTERVAL_SECS;
	MEMFAULT_METRIC_SET_UNSIGNED(bg_report_interval_s, interval);
	MEMFAULT_METRIC_SET_STRING(bg_ab_variant, interval == 15 ? "B_FAST" :
		(interval == 60 ? "A_CONTROL" : "CUSTOM"));
}

#if defined(CONFIG_BUDDYGUARD_WIFI)
/* At base, defer Wi-Fi while BLE is connected because TLS and Bluetooth share the crypto heap. */
LOG_MODULE_REGISTER(bg_wifi, LOG_LEVEL_INF);
enum { WIFI_MODE_OFF, WIFI_MODE_AUTO, WIFI_MODE_ON };
static const char *const mode_names[] = {"off", "auto", "on"};
static atomic_t wifi_mode = ATOMIC_INIT(WIFI_MODE_AUTO);
static atomic_t window_until_s; /* uptime seconds; Web/LoRa "base OTA mode" */

static uint32_t bg_wifi_window_left_s(void)
{
	int32_t left = (int32_t)(atomic_get(&window_until_s) - (int32_t)(k_uptime_get() / 1000));
	return left > 0 ? (uint32_t)left : 0;
}
static struct { char ssid[33], password[65]; } profile;
static struct net_if *iface;
static struct net_mgmt_event_callback ip_event;
static bool ready;
static atomic_t provisioned;
static K_SEM_DEFINE(wake, 0, 1);
static K_SEM_DEFINE(got_ip, 0, 1);
static struct flash_img_context image;
static size_t expected, received;
static unsigned progress;
static bool downloading;
static uint8_t download_buf[1024];

static int bg_wifi_load_profile(const char *key, size_t len, settings_read_cb read, void *arg)
{
	if (!strcmp(key, "mode")) {
		uint8_t saved;
		if (len != 1 || read(arg, &saved, 1) != 1 || saved > WIFI_MODE_ON) { return -EINVAL; }
		atomic_set(&wifi_mode, saved);
		return 0;
	}
	if (strcmp(key, "network") || len != sizeof(profile)) { return -EINVAL; }
	if (read(arg, &profile, sizeof(profile)) != sizeof(profile)) { return -EIO; }
	profile.ssid[32] = profile.password[64] = 0;
	atomic_set(&provisioned, profile.ssid[0] && profile.password[0]);
	return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(bg_wifi, "bg_wifi", NULL, bg_wifi_load_profile, NULL, NULL);

static void bg_wifi_on_ip(struct net_mgmt_event_callback *cb, uint64_t event, struct net_if *net)
{
	ARG_UNUSED(cb); ARG_UNUSED(event);
	if (net == iface) { k_sem_give(&got_ip); }
}

static int bg_wifi_connect(void)
{
	struct wifi_iface_status state = {0};
	int rc = net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &state, sizeof(state));
	if (!rc && state.state == WIFI_STATE_COMPLETED && net_if_ipv4_get_global_addr(iface, NET_ADDR_PREFERRED)) {
		return 0;
	}
	struct wifi_connect_req_params req = {
		.ssid = (uint8_t *)profile.ssid, .ssid_length = strlen(profile.ssid),
		.psk = (uint8_t *)profile.password, .psk_length = strlen(profile.password),
		.security = WIFI_SECURITY_TYPE_PSK, .band = WIFI_FREQ_BAND_2_4_GHZ,
		.channel = WIFI_CHANNEL_ANY, .mfp = WIFI_MFP_OPTIONAL, .timeout = 30,
	};
	k_sem_reset(&got_ip);
	rc = net_mgmt(NET_REQUEST_WIFI_CONNECT, iface, &req, sizeof(req));
	if (rc && rc != -EALREADY) { return rc; }
	return k_sem_take(&got_ip, K_SECONDS(40));
}

static bool bg_wifi_update_available(const sMemfaultOtaInfo *info, void *unused)
{
	ARG_UNUSED(unused);
	/* Reserve coredump + trailer + offset-swap sector; never overwrite primary. */
	expected = info->size;
	received = progress = 0;
	if (!boot_is_img_confirmed() || expected < 32 || expected > 0x150000 - 0x30000 - 4096 ||
	    bg_presence_status().connected) { return false; }
	bg_presence_maintenance(600);
	downloading = true;
	LOG_INF("Wi-Fi OTA downloading %u bytes", (unsigned)expected);
	return flash_img_init(&image) == 0;
}

static bool bg_wifi_update_data(void *buf, size_t len, void *unused)
{
	ARG_UNUSED(unused);
	if (len > expected - received || flash_img_buffered_write(&image, buf, len, false)) {
		return false;
	}
	received += len;
	unsigned percent = received * 100 / expected;
	if (percent / 10 != progress / 10) {
		LOG_INF("Wi-Fi OTA %u%%", percent);
		progress = percent;
	}
	return true;
}

static bool bg_wifi_update_complete(void *unused)
{
	ARG_UNUSED(unused);
	/* The final partial block MUST be flushed before requesting a test boot. */
	if (received != expected || flash_img_buffered_write(&image, NULL, 0, true) ||
	    boot_request_upgrade(BOOT_UPGRADE_TEST)) { return false; }
	LOG_INF("Wi-Fi OTA download complete; test boot requested");
	MEMFAULT_REBOOT_MARK_RESET_IMMINENT(kMfltRebootReason_FirmwareUpdate);
	memfault_platform_reboot();
	return false;
}

static void bg_wifi_cloud_cycle(void)
{
	/* Upload pending crashes before OTA can touch the secondary slot. */
	ssize_t uploaded = memfault_zephyr_port_post_data_return_size();
	if (uploaded < 0) {
		LOG_WRN("Wi-Fi telemetry upload failed: %d", (int)uploaded);
	} else {
		LOG_INF("Wi-Fi telemetry upload: %u bytes", (unsigned int)uploaded);
	}
	size_t core_size;
	if (uploaded < 0 || !boot_is_img_confirmed() ||
	    memfault_coredump_has_valid_coredump(&core_size)) {
		return;
	}
	sMemfaultOtaUpdateHandler handler = {
		.buf = download_buf, .buf_len = sizeof(download_buf),
		.handle_update_available = bg_wifi_update_available, .handle_data = bg_wifi_update_data,
		.handle_download_complete = bg_wifi_update_complete,
	};
	memset(&image, 0, sizeof(image));
	int rc = memfault_zephyr_port_ota_update(&handler);
	/* Failed/interrupted downloads never request a swap; next attempt starts over. */
	if (image.flash_area) { flash_area_close(image.flash_area); image.flash_area = NULL; }
	if (downloading) { bg_presence_maintenance(0); downloading = false; }
	LOG_INF("Wi-Fi OTA check result=%d (0=up-to-date)", rc);
}

/* Why the worker may not use the network right now, or NULL when it may. */
static const char *bg_wifi_blocked_reason(void)
{
	if (!atomic_get(&provisioned)) { return "not provisioned"; }
	if (bg_wifi_window_left_s()) {
		return bg_presence_status().connected ? "BLE client connected" : NULL;
	}
	switch (atomic_get(&wifi_mode)) {
	case WIFI_MODE_OFF: return "mode off";
	case WIFI_MODE_AUTO: if (!bg_fleet_usb_host_active()) { return "auto: not docked on USB"; } break;
	default: break;
	}
	if (bg_presence_status().connected) { return "BLE client connected"; }
	return NULL;
}

/* Leave the network and stop the driver from scanning on its own. */
static void bg_wifi_release_radio(void)
{
	struct wifi_iface_status state = {0};
	if (!net_mgmt(NET_REQUEST_WIFI_IFACE_STATUS, iface, &state, sizeof(state)) &&
	    state.state != WIFI_STATE_DISCONNECTED && state.state != WIFI_STATE_INACTIVE &&
	    state.state != WIFI_STATE_INTERFACE_DISABLED) {
		(void)net_mgmt(NET_REQUEST_WIFI_DISCONNECT, iface, NULL, 0);
	}
}

static void bg_wifi_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	const char *last_block = "";
	k_sem_take(&wake, K_FOREVER);
	while (true) {
		k_timeout_t next = K_SECONDS(30);
		const char *block = bg_wifi_blocked_reason();
		if (block) {
			if (strcmp(block, last_block)) { LOG_INF("Wi-Fi idle: %s", block); }
			bg_wifi_release_radio();
		} else {
			if (*last_block) { LOG_INF("Wi-Fi allowed (mode %s)", mode_names[atomic_get(&wifi_mode)]); }
			int rc = bg_wifi_connect();
			if (!rc) {
				struct sntp_time now;
				/* Keep TLS hostname and certificate validation enabled. */
				if (!sntp_simple("time.cloudflare.com", 5000, &now)) {
					struct timespec ts = {.tv_sec = now.seconds};
					sys_clock_settime(SYS_CLOCK_REALTIME, &ts);
					/* A BLE client may have connected while Wi-Fi was joining. */
					if (!bg_wifi_blocked_reason()) { bg_wifi_cloud_cycle(); }
				} else { LOG_WRN("Time sync unavailable; HTTPS postponed"); }
			} else {
				LOG_WRN("Wi-Fi connection failed: %d; retry in 5 min", rc);
				bg_wifi_release_radio();
				next = K_MINUTES(5);
			}
		}
		last_block = block ? block : "";
		k_sem_take(&wake, next);
	}
}
K_THREAD_DEFINE(bg_wifi_thread, 12288, bg_wifi_worker, NULL, NULL, NULL, 8, 0, 0);

void bg_wifi_base_window(uint32_t seconds)
{
	atomic_set(&window_until_s, seconds ? (atomic_val_t)(k_uptime_get() / 1000 + seconds) : 0);
	LOG_INF("Wi-Fi base window %u s", (unsigned)seconds);
	k_sem_give(&wake);
}

void bg_wifi_start(void)
{
	iface = net_if_get_first_wifi();
	if (!iface ||
	    (!IS_ENABLED(CONFIG_BUDDYGUARD_APP_BLE) && (settings_subsys_init() || settings_load())) ||
	    memfault_zephyr_port_install_root_certs()) {
		LOG_ERR("Wi-Fi fleet initialization failed"); return;
	}
	net_mgmt_init_event_callback(&ip_event, bg_wifi_on_ip, NET_EVENT_IPV4_DHCP_BOUND);
	net_mgmt_add_event_callback(&ip_event);
	ready = true;
	const struct net_linkaddr *mac = net_if_get_link_addr(iface);
	LOG_INF("Wi-Fi STA MAC %02X:%02X:%02X:%02X:%02X:%02X; configured=%u mode=%s",
		mac->addr[0], mac->addr[1], mac->addr[2], mac->addr[3], mac->addr[4], mac->addr[5],
		(unsigned)atomic_get(&provisioned), mode_names[atomic_get(&wifi_mode)]);
	k_sem_give(&wake);
}

static int bg_wifi_command(const struct shell *sh, size_t argc, char **argv)
{
	if (!ready) { return -ENODEV; }
	if (argc == 2 && !strcmp(argv[1], "check")) {
		const char *block = bg_wifi_blocked_reason();
		shell_print(sh, block ? "Wi-Fi idle: %s" : "Wi-Fi check queued%s", block ? block : "");
		k_sem_give(&wake); return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "status")) {
		const struct net_linkaddr *mac = net_if_get_link_addr(iface);
		const char *block = bg_wifi_blocked_reason();
		shell_print(sh, "wifi configured=%u MAC=%02X:%02X:%02X:%02X:%02X:%02X mode=%s window=%us usb=%u ble=%u %s%s",
			(unsigned)atomic_get(&provisioned), mac->addr[0], mac->addr[1], mac->addr[2],
			mac->addr[3], mac->addr[4], mac->addr[5], mode_names[atomic_get(&wifi_mode)],
			(unsigned)bg_wifi_window_left_s(),
			(unsigned)bg_fleet_usb_host_active(), (unsigned)bg_presence_status().connected,
			block ? "idle: " : "allowed", block ? block : ""); return 0;
	}
	if (argc == 3 && !strcmp(argv[1], "window")) {
		char *end;
		unsigned long minutes = strtoul(argv[2], &end, 10);
		if (*end || minutes > BG_WIFI_WINDOW_MAX_MIN) { return -EINVAL; }
		bg_wifi_base_window((uint32_t)minutes * 60U);
		shell_print(sh, "Wi-Fi window %lu min", minutes); return 0;
	}
	if (argc == 3 && !strcmp(argv[1], "mode")) {
		for (uint8_t m = WIFI_MODE_OFF; m <= WIFI_MODE_ON; m++) {
			if (strcmp(argv[2], mode_names[m])) { continue; }
			int rc = settings_save_one("bg_wifi/mode", &m, 1);
			if (!rc) { atomic_set(&wifi_mode, m); k_sem_give(&wake); }
			shell_print(sh, "Wi-Fi mode=%s result=%d", mode_names[m], rc); return rc;
		}
		return -EINVAL;
	}
	if (argc == 5 && !strcmp(argv[1], "provision")) {
		/* Host disables echo; history is disabled. Do not log credential arguments.
		 * Save first, activate on reboot: the worker never races credential changes. */
		char ssid[33] = {0}, password[65] = {0};
		size_t sl = strlen(argv[2]), pl = strlen(argv[3]);
		if (!sl || sl > 64 || (sl & 1) || pl < 16 || pl > 126 || (pl & 1) || strlen(argv[4]) != 32 ||
		    hex2bin(argv[2], sl, ssid, 32) != sl / 2 ||
		    hex2bin(argv[3], pl, password, 64) != pl / 2 ||
		    strlen(ssid) != sl / 2 || strlen(password) != pl / 2) { return -EINVAL; }
		struct { char ssid[33], password[65]; } next = {0};
		memcpy(next.ssid, ssid, sizeof(ssid)); memcpy(next.password, password, sizeof(password));
		int rc = memfault_zephyr_port_set_project_key(argv[4], 32);
		if (!rc) { rc = settings_save_one("bg_wifi/network", &next, sizeof(next)); }
		memset(password, 0, sizeof(password)); memset(&next, 0, sizeof(next));
		shell_print(sh, "Wi-Fi provision result=%d; reboot to apply", rc); return rc;
	}
	return -EINVAL;
}
SHELL_CMD_ARG_REGISTER(bg_wifi, NULL, "status | check | mode <off|auto|on> | window <0..60 min> | provision <ssid hex> <psk hex> <project key>",
	bg_wifi_command, 2, 3);
#endif
