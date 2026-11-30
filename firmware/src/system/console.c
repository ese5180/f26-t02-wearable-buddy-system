/* SPDX-License-Identifier: Apache-2.0 */
/* USB shell adapter; delegates to service APIs rather than operating hardware.
 * USB 命令适配层；调用服务接口，不直接操作硬件。
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/app_version.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/reboot.h>
#include "ble_presence.h"
#include "input.h"
#include "haptics.h"
#include "lora_link.h"
#include "imu.h"
#include "health.h"
#include "gnss.h"
#include "protocol.h"
#if defined(CONFIG_BUDDYGUARD_FLEET)
#include "memfault/core/reboot_tracking.h"
#endif
#if defined(CONFIG_BUDDYGUARD_APP_BLE)
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/hci_types.h>
#include <zephyr/kernel.h>
#endif

static void bg_console_fall_config_print(const struct shell *shell)
{
    struct bg_fall_config c = bg_imu_fall_config();
    shell_print(shell, "# config pre_ms=%u post_ms=%u impact_mg=%u low_mg=%u cue_ms=%u rotation_dps=%u settling_ms=%u still_ms=%u still_band_mg=%u still_dps=%u cooldown_ms=%u require_cue=%u test=%u",
        c.pre_ms, c.post_ms, c.impact_mg, c.low_mg, c.cue_ms, c.rotation_dps,
        c.settling_ms, c.still_ms, c.still_band_mg, c.still_dps, c.cooldown_ms,
        (unsigned)c.require_cue, (unsigned)bg_imu_fall_test_on());
}

static int bg_console_fall_command(const struct shell *shell, size_t argc, char **argv)
{
    if (argc >= 3 && !strcmp(argv[2], "test")) {
        /* bg fall test | bg fall test on [impact_mg] | bg fall test off */
        int rc = 0;
        if (argc >= 4 && !strcmp(argv[3], "on") && argc <= 5) {
            char *end = NULL;
            unsigned long mg = argc == 5 ? strtoul(argv[4], &end, 10) : 0;
            rc = (end && (*end || end == argv[4])) ? -EINVAL : bg_imu_fall_test_set(true, mg);
        } else if (argc == 4 && !strcmp(argv[3], "off")) {
            rc = bg_imu_fall_test_set(false, 0);
        } else if (argc != 3) {
            return -EINVAL;
        }
        struct bg_fall_config c = bg_imu_fall_config();
        shell_print(shell, "fall profile=%s impact_mg=%u cue=%s still_ms=%u decide_ms=%u saved_rc=%d",
            bg_imu_fall_test_on() ? "test" : "normal", c.impact_mg,
            c.require_cue ? "required" : "not-required", c.still_ms, c.post_ms, rc);
        return rc;
    }
    if (argc == 3 && !strcmp(argv[2], "prompt")) {
        int rc = bg_fall_alert_start();
        shell_print(shell, "fall prompt result=%d", rc);
        return rc;
    }
    if (argc == 3 && !strcmp(argv[2], "capture")) {
        int rc = bg_imu_capture_request();
        shell_print(shell, "capture request=%d; allow one acquisition cycle before dump", rc);
        return rc;
    }
    if (argc == 3 && !strcmp(argv[2], "dump")) {
        const struct bg_fall_sample *samples;
        unsigned count;
        struct bg_fall_result result;
        int rc = bg_imu_capture_begin(&samples, &count, &result);
        if (rc) { shell_error(shell, "No available capture: %d", rc); return rc; }
        bg_console_fall_config_print(shell);
        shell_print(shell, "# capture samples=%u decision=%s impact_ms=%llu restarts=%u", count,
                    bg_fall_decision_name(result.decision), (unsigned long long)result.impact_ms,
                    (unsigned)result.reanchors);
        shell_print(shell, "time_ms,ax_mg,ay_mg,az_mg,gx_mrad_s,gy_mrad_s,gz_mrad_s");
        for (unsigned i = 0; i < count; ++i) {
            const struct bg_fall_sample *s = &samples[i];
            shell_print(shell, "%llu,%d,%d,%d,%d,%d,%d", (unsigned long long)s->time_ms,
                s->accel_mg[0], s->accel_mg[1], s->accel_mg[2],
                s->gyro_mrad_s[0], s->gyro_mrad_s[1], s->gyro_mrad_s[2]);
        }
        shell_print(shell, "# end capture");
        bg_imu_capture_end();
        return 0;
    }
    if (argc != 2) { return -EINVAL; }
    struct bg_imu_snapshot s = bg_imu_get();
    shell_print(shell, "fall state=%s candidates=%u accepted=%u rejected=%u invalid=%u last=%s prompt_rc=%d",
        bg_fall_state_name(s.fall_state), s.candidates, s.accepted, s.rejected, s.invalid,
        bg_fall_decision_name(s.fall_result.decision), s.prompt_result);
    shell_print(shell, "fifo verified=%u rate_hz=104 accel_range_g=8 gyro_range_dps=1000 samples=%u errors=%u overflows=%u capture_skips=%u",
        s.fifo_configured, s.samples, s.fifo_errors, s.fifo_overflows, s.capture_skips);
    shell_print(shell, "last peak_mg=%u peak_rotation_dps=%u low_cue=%u rotation_cue=%u still_ms=%u",
        s.fall_result.peak_mg, s.fall_result.peak_rotation_dps,
        s.fall_result.low_cue, s.fall_result.rotation_cue, s.fall_result.still_ms);
    shell_print(shell, "fall confirmation_pending=%u profile=%s", bg_fall_alert_pending(),
        bg_imu_fall_test_on() ? "test" : "normal");
    bg_console_fall_config_print(shell);
    return 0;
}

static int bg_console_command(const struct shell *shell, size_t argc, char **argv)
{
	if (!strcmp(argv[1], "fall")) { return bg_console_fall_command(shell, argc, argv); }
	if (!strcmp(argv[1], "radio") && argc == 2) {
		struct bg_radio_stats s = bg_radio_get_stats();
		shell_print(shell, "radio tx_attempts=%u completed=%u exhausted=%u rx=%u interleaved=%u duplicates=%u queries=%u replies=%u queue_drops=%u",
			s.tx_attempts, s.tx_completed, s.tx_exhausted, s.rx_valid,
			s.rx_interleaved, s.rx_duplicates, s.queries_received,
			s.replies_received, s.queue_drops);
		return 0;
	}
	if (!strcmp(argv[1], "imu") && argc == 2) {
		struct bg_imu_snapshot s = bg_imu_get();
		shell_print(shell, "imu enabled=%u available=%u address=0x%02x whoami=0x%02x motion=%s samples=%u age_ms=%lld error=%d",
			s.enabled, s.available, s.address, s.whoami, bg_motion_name(s.motion),
			s.samples, s.samples ? (long long)(k_uptime_get() - s.sampled_ms) : -1LL,
			s.last_error);
		shell_print(shell, "accel_mg=(%d,%d,%d) gyro_mrad_s=(%d,%d,%d)",
			s.accel_mg[0], s.accel_mg[1], s.accel_mg[2], s.gyro_mrad_s[0],
			s.gyro_mrad_s[1], s.gyro_mrad_s[2]);
		shell_print(shell, "fall=%s candidates=%u accepted=%u fifo_errors=%u overflows=%u",
            bg_fall_state_name(s.fall_state), s.candidates, s.accepted, s.fifo_errors, s.fifo_overflows);
		return 0;
	}
	if (!strcmp(argv[1], "gnss") && argc == 2) {
		const struct bg_gnss_status status = bg_gnss_status();
		shell_print(shell,
			"gnss enabled=%u rx_bytes=%u valid=%u invalid=%u dropped=%u age_ms=%lld fix=%s error=%d",
			status.enabled, status.bytes, status.valid_sentences, status.invalid_sentences,
			status.dropped_sentences, (long long)status.sentence_age_ms,
			bg_gnss_fix_name(status.fix), status.error);
		return 0;
	}
	if (!strcmp(argv[1], "cue") && argc == 3) {
		enum bg_alert_cause cause;
		if (!strcmp(argv[2], "sos")) {
			cause = BG_ALERT_SOS;
		} else if (!strcmp(argv[2], "fall")) {
			cause = BG_ALERT_FALL;
		} else if (!strcmp(argv[2], "missing")) {
			cause = BG_ALERT_MISSING;
		} else {
			return -EINVAL;
		}
		/* Tag 0 identifies a motor-only diagnostic with no Web event. */
		int rc = bg_alert_cue(0, cause);
		shell_print(shell, "cue queue result=%d", rc);
		return rc;
	}
	if (!strcmp(argv[1], "haptics") && argc == 2) {
		struct bg_haptics_info h = bg_haptics_probe();
		shell_print(shell, "haptics i2c_rc=%d status=0x%02x chip_id=%u zephyr_init=%d path=%s probes=%u",
			h.i2c_rc, h.status, h.chip_id, h.init_rc,
			h.path == BG_HAPTICS_ZEPHYR ? "zephyr" : h.path == BG_HAPTICS_DIRECT ? "direct" : "none",
			h.probes);
		return 0;
	}
	if (!strcmp(argv[1], "vibrate") && argc == 2) {
		int rc = bg_haptics_play();
		shell_print(shell, "vibrate start result=%d", rc);
		return rc;
	}
	if (!strcmp(argv[1], "status") && argc == 2) {
		struct bg_presence_status s = bg_presence_status();
		shell_print(shell, "version=%s role=%s tag=%u sequence=%u connected=%ld maintenance=%u confirmed=%u fall_profile=%s",
			APP_VERSION_STRING, IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) ? "COUNSELOR" : "TAG",
			CONFIG_BUDDYGUARD_TAG_ID, s.sequence,
			(long)s.connected, s.maintenance, boot_is_img_confirmed(),
			bg_imu_fall_test_on() ? "TEST" : "normal");
		return 0;
	}
	if (!strcmp(argv[1], "maintenance") && argc == 3) {
		char *end;
		unsigned long seconds = strtoul(argv[2], &end, 10);
		if (!argv[2][0] || *end || seconds > 600) {
			return -EINVAL;
		}
		bg_presence_maintenance(seconds);
		shell_print(shell, "Maintenance admission window: %lu seconds", seconds);
		return 0;
	}
	if (!strcmp(argv[1], "heartbeat") && argc == 3) {
		if (strcmp(argv[2], "on") && strcmp(argv[2], "off")) {
			return -EINVAL;
		}
		bg_presence_heartbeat(!strcmp(argv[2], "on"));
		shell_print(shell, "Heartbeat %s", argv[2]);
		return 0;
	}
	if (!strcmp(argv[1], "live")) {
		/* bg live: progress age per supervised thread. bg live hang lora: test self-reset. */
		if (argc == 4 && !strcmp(argv[2], "hang") && !strcmp(argv[3], "lora")) {
			bg_live_hang_lora();
			shell_print(shell, "LoRa thread will block; MCU should reset within %d s",
				CONFIG_BUDDYGUARD_STALL_SECONDS + 10);
			return 0;
		}
		if (argc != 2) {
			return -EINVAL;
		}
		for (int id = 0; id < BG_LIVE_COUNT; ++id) {
			shell_print(shell, "live %s age_ms=%lld limit_ms=%lld", bg_live_name(id),
				bg_live_age_ms(id), bg_live_limit_ms(id));
		}
		return 0;
	}
	if (!strcmp(argv[1], "reboot") && argc == 2) {
#if defined(CONFIG_BUDDYGUARD_FLEET)
		/* Preserve user intent: the hardware alone only reports a software reset. */
		MEMFAULT_REBOOT_MARK_RESET_IMMINENT(kMfltRebootReason_UserReset);
#endif
		sys_reboot(SYS_REBOOT_COLD);
		return 0;
	}
	if (!strcmp(argv[1], "sos") && argc == 2) {
		int rc = bg_radio_sos();
		shell_print(shell, "SOS queue result=%d", rc);
		return rc;
	}
	if (!strcmp(argv[1], "locate") && argc == 2) {
		int rc = bg_radio_locate_group();
		shell_print(shell, "LOCATE group queue result=%d", rc);
		return rc;
	}
	bool gather = !strcmp(argv[1], "gather");
	if (argc == 3 && (gather || !strcmp(argv[1], "query"))) {
		char *end;
		unsigned long tag = strtoul(argv[2], &end, 10);
		if (!argv[2][0] || *end || tag == 0 || tag > BG_MAX_TAGS) {
			return -EINVAL;
		}
		if (!gather) {
			return bg_radio_query(tag);
		}
		int rc = bg_radio_gather(tag);
		shell_print(shell, "GATHER queue T%02lu result=%d", tag, rc);
		return rc;
	}
	shell_error(shell, "bg status | radio | imu | fall [prompt|capture|dump] | gnss | vibrate | cue <sos|fall|missing> | maintenance <0..600> | heartbeat <on|off> | sos | query <1..3> | gather <1..3> | locate | reboot");
	return -EINVAL;
}

SHELL_CMD_ARG_REGISTER(bg, NULL, "BuddyGuard laboratory controls", bg_console_command, 2, 3);

#if defined(CONFIG_BUDDYGUARD_APP_BLE)
struct link_status {
	unsigned connected;
	unsigned security_level;
	int disconnect_result;
};

static void bg_ble_admin_count_bond(const struct bt_bond_info *info, void *user_data)
{
	ARG_UNUSED(info);
	++*(unsigned *)user_data;
}

static void bg_ble_admin_read_link(struct bt_conn *conn, void *user_data)
{
	struct bt_conn_info info;
	if (bt_conn_get_info(conn, &info) == 0 && info.state == BT_CONN_STATE_CONNECTED) {
		struct link_status *status = user_data;
		++status->connected;
		status->security_level = bt_conn_get_security(conn);
	}
}

static void bg_ble_admin_disconnect_link(struct bt_conn *conn, void *user_data)
{
	struct bt_conn_info info;
	if (bt_conn_get_info(conn, &info) == 0 && info.state == BT_CONN_STATE_CONNECTED) {
		struct link_status *status = user_data;
		status->disconnect_result = bt_conn_disconnect(conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
	}
}

static int bg_ble_admin_command(const struct shell *shell, size_t argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "status") == 0) {
		struct link_status status = {0};
		unsigned bonds = 0;
		bt_conn_foreach(BT_CONN_TYPE_LE, bg_ble_admin_read_link, &status);
		bt_foreach_bond(BT_ID_DEFAULT, bg_ble_admin_count_bond, &bonds);
		shell_print(shell, "ble connected=%u security=%u bonds=%u capacity=%u advertising=%u",
			    status.connected, status.security_level, bonds, CONFIG_BT_MAX_PAIRED,
			    bg_presence_status().advertising);
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "disconnect") == 0) {
		struct link_status status = {.disconnect_result = -ENOTCONN};
		bt_conn_foreach(BT_CONN_TYPE_LE, bg_ble_admin_disconnect_link, &status);
		shell_print(shell, "ble disconnect result=%d", status.disconnect_result);
		return status.disconnect_result;
	}
	if (argc == 3 && strcmp(argv[1], "forget") == 0 && strcmp(argv[2], "all") == 0) {
		if (bg_presence_status().connected) {
			shell_error(shell, "Disconnect the BLE client before forgetting its bonds.");
			return -EBUSY;
		}
		int rc = bt_unpair(BT_ID_DEFAULT, BT_ADDR_LE_ANY);
		shell_print(shell, "ble forget result=%d", rc);
		return rc;
	}
	return -EINVAL;
}

SHELL_CMD_ARG_REGISTER(bg_ble, NULL, "status | disconnect | forget all", bg_ble_admin_command, 2, 1);
#endif
