/* SPDX-License-Identifier: Apache-2.0 */
/* Local acknowledgement prompt. IMU acquisition and radio scheduling stay independent. */
#include <errno.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "fall_alert.h"
#include "haptics.h"
#include "radio_link.h"

LOG_MODULE_REGISTER(bg_fall_alert, LOG_LEVEL_INF);

enum { CONFIRM_MS = 10000, PULSE_INTERVAL_MS = 1000 };
K_MUTEX_DEFINE(confirm_lock);
static int64_t deadline_ms;
static bool waiting;

static void tick(struct k_work *work);
static K_WORK_DELAYABLE_DEFINE(prompt, tick);

static void tick(struct k_work *work)
{
	ARG_UNUSED(work);
	k_mutex_lock(&confirm_lock, K_FOREVER);
	if (waiting && k_uptime_get() >= deadline_ms) {
		int rc = bg_radio_possible_fall();
		if (rc == -ENOMSG) {
			/* Keep the expired event pending if the radio queue is temporarily full. */
			k_work_reschedule(&prompt, K_MSEC(100));
		} else {
			waiting = false;
			LOG_INF("FALL confirm timeout: alert queue result=%d", rc);
		}
	} else if (waiting) {
		int rc = bg_haptics_play();
		if (rc != 0 && rc != -EBUSY) {
			LOG_WRN("FALL reminder vibration unavailable: %d", rc);
		}
		int64_t remaining = deadline_ms - k_uptime_get();
		k_work_reschedule(&prompt, K_MSEC(CLAMP(remaining, 0, PULSE_INTERVAL_MS)));
	}
	k_mutex_unlock(&confirm_lock);
}

int bg_fall_alert_start(void)
{
	if (IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) || !IS_ENABLED(CONFIG_BUDDYGUARD_IMU)) {
		return -ENOTSUP;
	}
	k_mutex_lock(&confirm_lock, K_FOREVER);
	if (waiting) {
		k_mutex_unlock(&confirm_lock);
		return -EALREADY;
	}
	waiting = true;
	deadline_ms = k_uptime_get() + CONFIRM_MS;
	k_work_reschedule(&prompt, K_NO_WAIT);
	k_mutex_unlock(&confirm_lock);
	LOG_INF("FALL confirm started: press USER within %d ms", CONFIRM_MS);
	return 0;
}

bool bg_fall_alert_cancel(void)
{
	k_mutex_lock(&confirm_lock, K_FOREVER);
	bool acknowledged = waiting && k_uptime_get() < deadline_ms;
	if (acknowledged) {
		waiting = false;
		k_work_cancel_delayable(&prompt);
	}
	k_mutex_unlock(&confirm_lock);
	if (acknowledged) {
		LOG_INF("FALL confirm cancelled by USER");
	}
	return acknowledged;
}

bool bg_fall_alert_pending(void)
{
	k_mutex_lock(&confirm_lock, K_FOREVER);
	bool pending = waiting;
	k_mutex_unlock(&confirm_lock);
	return pending;
}
