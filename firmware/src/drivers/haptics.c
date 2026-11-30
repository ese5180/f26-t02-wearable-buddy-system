/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include "haptics.h"

#if defined(CONFIG_BUDDYGUARD_HAPTICS)
#include <zephyr/device.h>
#include <zephyr/drivers/haptics/drv2605.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>

LOG_MODULE_REGISTER(bg_haptics, LOG_LEVEL_INF);

#define MOTOR DT_NODELABEL(haptics_motor)
static const struct device *const motor = DEVICE_DT_GET(MOTOR);
static const struct i2c_dt_spec motor_i2c = I2C_DT_SPEC_GET(MOTOR);
K_MUTEX_DEFINE(playback_lock);
static int64_t next_effect_ms, next_probe_ms;
static struct bg_haptics_info info = {.i2c_rc = -ENODEV, .init_rc = 1};

/* DRV2605(L) registers used by the direct path (datasheet SLOS854). */
enum { REG_STATUS = 0x00, REG_MODE = 0x01, REG_LIBRARY = 0x03, REG_SEQ1 = 0x04, REG_SEQ2 = 0x05,
	REG_GO = 0x0c, REG_RATED = 0x16, REG_CLAMP = 0x17, REG_FEEDBACK = 0x1a, REG_CONTROL3 = 0x1d };

/* Only DRV2605 (3) and DRV2605L (7) carry the ROM effect library the direct path
 * uses; DRV2604/DRV2604L (4/6) are RAM-only and are reported, not driven. */
static bool bg_haptics_known_chip(uint8_t id) { return id == 3 || id == 7; }

/* Caller holds playback_lock. */
static void bg_haptics_probe_locked(void)
{
	++info.probes;
	uint8_t status = 0;
	info.i2c_rc = i2c_reg_read_byte_dt(&motor_i2c, REG_STATUS, &status);
	info.status = status;
	info.chip_id = status >> 5;
	if (info.i2c_rc) {
		LOG_WRN("DRV2605 at 0x%02x did not answer: i2c rc=%d (check EN/SDA/SCL)",
			motor_i2c.addr, info.i2c_rc);
		return;
	}
	/* The Zephyr driver initializes at boot as before; a failed boot init cannot be
	 * retried (device_init then returns -EALREADY), hence the direct fallback. */
	if (info.init_rc == 1) {
		info.init_rc = device_is_ready(motor) ? 0 : -ENODEV;
	}
	if (device_is_ready(motor)) {
		info.path = BG_HAPTICS_ZEPHYR;
	} else if (bg_haptics_known_chip(info.chip_id)) {
		info.path = BG_HAPTICS_DIRECT;
	}
	LOG_INF("DRV2605 probe: STATUS=0x%02x chip_id=%u zephyr_init=%d path=%s", status, info.chip_id,
		info.init_rc, info.path == BG_HAPTICS_ZEPHYR ? "zephyr" :
		info.path == BG_HAPTICS_DIRECT ? "direct" : "none");
}

static int bg_haptics_write_reg(uint8_t reg, uint8_t value)
{
	return i2c_reg_write_byte_dt(&motor_i2c, reg, value);
}

/* Same effect as the Zephyr path: ERM open loop, TS2200 library A, effect 15. */
static int bg_haptics_play_direct(void)
{
	int rc = bg_haptics_write_reg(REG_MODE, 0x00); /* out of standby, internal trigger */
	if (!rc) { rc = i2c_reg_update_byte_dt(&motor_i2c, REG_FEEDBACK, 0x80, 0x00); } /* ERM */
	if (!rc) { rc = i2c_reg_update_byte_dt(&motor_i2c, REG_CONTROL3, 0x20, 0x20); } /* open loop */
	if (!rc) { rc = bg_haptics_write_reg(REG_RATED, 0x8d); }
	if (!rc) { rc = bg_haptics_write_reg(REG_CLAMP, 0x8c); }
	if (!rc) { rc = bg_haptics_write_reg(REG_LIBRARY, 0x01); }
	if (!rc) { rc = bg_haptics_write_reg(REG_SEQ1, 15); }
	if (!rc) { rc = bg_haptics_write_reg(REG_SEQ2, 0); }
	if (!rc) { rc = bg_haptics_write_reg(REG_GO, 0x01); }
	return rc;
}

static int bg_haptics_play_zephyr(void)
{
	struct drv2605_rom_data effect = {
		.trigger = DRV2605_MODE_INTERNAL_TRIGGER,
		.library = DRV2605_LIBRARY_TS2200_A,
		.seq_regs = {15, 0},
	};
	const union drv2605_config_data config = {.rom_data = &effect};
	int rc = drv2605_haptic_config(motor, DRV2605_HAPTICS_SOURCE_ROM, &config);
	return rc ? rc : haptics_start_output(motor);
}

int bg_haptics_play(void)
{
	/* Never probes: callers include the LoRa thread (GATHER) and the fall prompt,
	 * which must not wait on I2C timeouts. bg_haptics_poll() probes from main. */
	k_mutex_lock(&playback_lock, K_FOREVER);
	int rc = -EBUSY;
	int64_t now = k_uptime_get();
	if (info.path == BG_HAPTICS_NONE && info.probes == 0 && device_is_ready(motor)) {
		info.path = BG_HAPTICS_ZEPHYR; /* before the first probe: same as 1.6.24 */
	}
	if (info.path == BG_HAPTICS_NONE) {
		rc = -ENODEV;
	} else if (now >= next_effect_ms) {
		rc = info.path == BG_HAPTICS_ZEPHYR ? bg_haptics_play_zephyr() : bg_haptics_play_direct();
		/* Allow the ~750 ms effect to finish before accepting another. */
		next_effect_ms = now + 1000;
		if (rc) {
			LOG_WRN("DRV2605 %s playback failed: %d", info.path == BG_HAPTICS_ZEPHYR ? "zephyr" : "direct", rc);
		}
	}
	k_mutex_unlock(&playback_lock);
	return rc;
}

void bg_haptics_poll(void)
{
	/* Main thread only: while the motor is missing, look for it every 30 s. */
	if (info.path != BG_HAPTICS_NONE || k_uptime_get() < next_probe_ms) {
		return;
	}
	k_mutex_lock(&playback_lock, K_FOREVER);
	bg_haptics_probe_locked();
	next_probe_ms = k_uptime_get() + 30000;
	k_mutex_unlock(&playback_lock);
}

struct bg_haptics_info bg_haptics_probe(void)
{
	k_mutex_lock(&playback_lock, K_FOREVER);
	if (info.path == BG_HAPTICS_NONE) {
		bg_haptics_probe_locked();
		next_probe_ms = k_uptime_get() + 30000;
	} else {
		uint8_t status = 0;
		info.i2c_rc = i2c_reg_read_byte_dt(&motor_i2c, REG_STATUS, &status);
		info.status = status;
	}
	struct bg_haptics_info copy = info;
	k_mutex_unlock(&playback_lock);
	return copy;
}
#else
int bg_haptics_play(void)
{
	return -ENOTSUP;
}

struct bg_haptics_info bg_haptics_probe(void)
{
	return (struct bg_haptics_info){.i2c_rc = -ENOTSUP, .init_rc = -ENOTSUP};
}

void bg_haptics_poll(void) {}
#endif

/* Counselor vibration cues */
#if defined(CONFIG_BUDDYGUARD_COUNSELOR) && defined(CONFIG_BUDDYGUARD_HAPTICS)


struct cue { uint8_t tag; enum bg_alert_cause cause; };
K_MSGQ_DEFINE(urgent_cues, sizeof(struct cue), 12, 1);
K_MSGQ_DEFINE(missing_cues, sizeof(struct cue), 6, 1);
K_SEM_DEFINE(ready, 0, 18);

int bg_alert_cue(uint8_t tag, enum bg_alert_cause cause)
{
	struct cue cue = {.tag = tag, .cause = cause};
	struct k_msgq *queue = cause == BG_ALERT_MISSING ? &missing_cues : &urgent_cues;
	int rc = k_msgq_put(queue, &cue, K_NO_WAIT);
	if (rc == 0) {
		k_sem_give(&ready);
	} else {
		LOG_ERR("Alert vibration queue full tag=T%02u cause=%u", tag, cause);
	}
	return rc;
}

static void bg_alert_cue_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		struct cue cue;
		k_sem_take(&ready, K_FOREVER);
		if (k_msgq_get(&urgent_cues, &cue, K_NO_WAIT) != 0 &&
		    k_msgq_get(&missing_cues, &cue, K_NO_WAIT) != 0) {
			continue;
		}
		int rc;
		while ((rc = bg_haptics_play()) == -EBUSY) {
			k_sleep(K_MSEC(100));
		}
		if (rc == 0) {
			LOG_INF("Alert vibration started tag=T%02u cause=%u", cue.tag, cue.cause);
			/* Select the next cue after this effect, so urgent alerts pass queued Missing cues. */
			k_sleep(K_SECONDS(1));
		} else {
			LOG_ERR("Alert vibration failed tag=T%02u cause=%u rc=%d", cue.tag, cue.cause, rc);
		}
	}
}

K_THREAD_DEFINE(bg_alert_cue_thread, 2048, bg_alert_cue_worker, NULL, NULL, NULL, 7, 0, 0);

#else
int bg_alert_cue(uint8_t tag, enum bg_alert_cause cause)
{
	(void)tag;
	(void)cause;
	return -ENOTSUP;
}
#endif
