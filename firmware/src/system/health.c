/* SPDX-License-Identifier: Apache-2.0 */
/* Main-loop watchdog and trial-image confirmation; not a full business-function test. */
#include <errno.h>
#include <zephyr/device.h>
#include <zephyr/dfu/mcuboot.h>
#include <zephyr/drivers/watchdog.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/storage/flash_map.h>
#include "health.h"
#include <zephyr/logging/log_ctrl.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/reboot.h>
#include "radio_link.h"
#if defined(CONFIG_BUDDYGUARD_FLEET)
#include "memfault/core/reboot_tracking.h"
#endif

LOG_MODULE_REGISTER(bg_health, LOG_LEVEL_INF);
static int64_t healthy_since;
static const struct device *const watchdog = DEVICE_DT_GET(DT_ALIAS(watchdog0));
static int watchdog_channel = -1;

int bg_health_watchdog_start(void)
{
	if (!device_is_ready(watchdog)) {
		return -ENODEV;
	}
	struct wdt_timeout_cfg cfg = {
		.window = {.min = 0, .max = 8000},
		.flags = WDT_FLAG_RESET_SOC,
	};
	watchdog_channel = wdt_install_timeout(watchdog, &cfg);
	if (watchdog_channel < 0) {
		return watchdog_channel;
	}
	return wdt_setup(watchdog, 0);
}

int bg_health_check_slots(void)
{
	const struct flash_area *area;
	const uint8_t ids[] = {FIXED_PARTITION_ID(slot0_partition),
		FIXED_PARTITION_ID(slot1_partition)};
	for (size_t i = 0; i < ARRAY_SIZE(ids); ++i) {
		int rc = flash_area_open(ids[i], &area);
		if (rc != 0) {
			return rc;
		}
		bool ready = device_is_ready(flash_area_get_device(area));
		LOG_INF("Image slot %u offset=0x%lx size=%lu ready=%u", (unsigned)i,
			(unsigned long)area->fa_off, (unsigned long)area->fa_size, ready);
		flash_area_close(area);
		if (!ready) {
			return -ENODEV;
		}
	}
	return 0;
}

void bg_health_begin(void)
{
	healthy_since = k_uptime_get();
}

void bg_health_cycle(bool healthy, bool allow_confirmation)
{
	/* Failure restarts the trial window and stops feeding WDT. Confirmation is
	 * irreversible for this trial: do not let the host confirm on upload alone.
	 */
	if (!healthy) {
		healthy_since = k_uptime_get();
		return;
	}
	if (!boot_is_img_confirmed() && allow_confirmation &&
		k_uptime_get() - healthy_since >=
		CONFIG_BUDDYGUARD_CONFIRM_AFTER_SECONDS * 1000LL) {
		int rc = boot_write_img_confirmed();
		LOG_INF("Image health check complete; confirm result=%d", rc);
	}
	(void)wdt_feed(watchdog, watchdog_channel);
}

/* Thread liveness and reset */
static atomic_t last_kick_ms[BG_LIVE_COUNT];
static atomic_t armed;
static atomic_t hang_lora;
static bool tripped;

static const char *const names[BG_LIVE_COUNT] = {"LoRa", "IMU", "system workqueue"};

const char *bg_live_name(int id)
{
	return id >= 0 && id < BG_LIVE_COUNT ? names[id] : "unknown";
}

void bg_live_kick(enum bg_live_id id)
{
	atomic_set(&last_kick_ms[id], (atomic_val_t)(uint32_t)k_uptime_get());
	atomic_set_bit(&armed, id);
}

int64_t bg_live_age_ms(enum bg_live_id id)
{
	if (!atomic_test_bit(&armed, id)) {
		return -1;
	}
	/* Signed difference: a kick landing between the two reads must not wrap
	 * into a 49-day "stall". */
	int32_t age = (int32_t)((uint32_t)k_uptime_get() - (uint32_t)atomic_get(&last_kick_ms[id]));
	return age < 0 ? 0 : age;
}

int64_t bg_live_limit_ms(int id)
{
	/* The shared work queue gets four times the margin: a slow item there is more
	 * likely to be legitimate than a stopped LoRa or IMU loop. */
	return CONFIG_BUDDYGUARD_STALL_SECONDS * 1000LL * (id == BG_LIVE_SYSWQ ? 4 : 1);
}

int bg_live_stalled(void)
{
	for (int id = 0; id < BG_LIVE_COUNT; ++id) {
		if (bg_live_age_ms(id) > bg_live_limit_ms(id)) {
			return id;
		}
	}
	return -1;
}

bool bg_live_tripped(void)
{
	return tripped;
}

void bg_live_trip(int id)
{
	/* Terminal: once tripped the main loop never feeds the watchdog again, and we
	 * reboot right away, so a thread that wakes up later cannot cancel the reset
	 * and leave a saved alert behind to be resent on some unrelated boot. */
	if (tripped) {
		return;
	}
	tripped = true;
	LOG_ERR("STALL: %s thread made no progress for %lld ms; rebooting (watchdog is the backstop)",
		bg_live_name(id), bg_live_age_ms(id));
#if defined(CONFIG_BUDDYGUARD_FLEET)
	MEMFAULT_REBOOT_MARK_RESET_IMMINENT(kMfltRebootReason_SoftwareWatchdog);
#endif
	bg_radio_save_unsent_alerts();
	LOG_PANIC();
	sys_reboot(SYS_REBOOT_COLD);
}

void bg_live_hang_lora(void)
{
	atomic_set(&hang_lora, 1);
}

bool bg_live_lora_hang_requested(void)
{
	return atomic_get(&hang_lora) != 0;
}

static void bg_live_syswq_probe(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(probe, bg_live_syswq_probe);

static void bg_live_syswq_probe(struct k_work *work)
{
	ARG_UNUSED(work);
	bg_live_kick(BG_LIVE_SYSWQ);
	k_work_schedule(&probe, K_SECONDS(2));
}

void bg_live_start(void)
{
	/* Armed now, so a work queue that is already stuck is still supervised. */
	bg_live_kick(BG_LIVE_SYSWQ);
	k_work_schedule(&probe, K_NO_WAIT);
}
