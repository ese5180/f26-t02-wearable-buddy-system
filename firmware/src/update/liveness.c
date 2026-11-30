/* SPDX-License-Identifier: Apache-2.0 */
/* Thread liveness supervision on top of the main-loop hardware watchdog.
 * 在主循环硬件看门狗之上监控关键线程是否还在推进。 */
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/atomic.h>
#include "liveness.h"
#include "radio_link.h"
#if defined(CONFIG_BUDDYGUARD_FLEET)
#include "memfault/core/reboot_tracking.h"
#endif

LOG_MODULE_REGISTER(bg_live, LOG_LEVEL_INF);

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
	return (uint32_t)((uint32_t)k_uptime_get() - (uint32_t)atomic_get(&last_kick_ms[id]));
}

int64_t bg_live_limit_ms(int id)
{
	/* The shared work queue gets twice the margin: a slow item there is more
	 * likely to be legitimate than a stopped LoRa or IMU loop. */
	return CONFIG_BUDDYGUARD_STALL_SECONDS * 1000LL * (id == BG_LIVE_SYSWQ ? 2 : 1);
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

void bg_live_trip(int id)
{
	if (tripped) {
		return;
	}
	tripped = true;
	LOG_ERR("STALL: %s thread made no progress for %lld ms; stopping watchdog feed, MCU resets in <= 8 s",
		bg_live_name(id), bg_live_age_ms(id));
	bg_radio_save_unsent_alerts();
#if defined(CONFIG_BUDDYGUARD_FLEET)
	MEMFAULT_REBOOT_MARK_RESET_IMMINENT(kMfltRebootReason_SoftwareWatchdog);
#endif
}

void bg_live_hang_lora(void)
{
	atomic_set(&hang_lora, 1);
}

bool bg_live_lora_hang_requested(void)
{
	return atomic_get(&hang_lora) != 0;
}

static void syswq_probe(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(probe, syswq_probe);

static void syswq_probe(struct k_work *work)
{
	ARG_UNUSED(work);
	bg_live_kick(BG_LIVE_SYSWQ);
	k_work_schedule(&probe, K_SECONDS(2));
}

void bg_live_start(void)
{
	k_work_schedule(&probe, K_NO_WAIT);
}
