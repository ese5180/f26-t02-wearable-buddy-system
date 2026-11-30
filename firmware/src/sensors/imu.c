/* SPDX-License-Identifier: Apache-2.0 */
/* Owns optional I2C sampling; consumers read a locked snapshot, never the sensor bus. */
#include <errno.h>
#include <zephyr/kernel.h>
#include "imu.h"
#include <string.h>
#include "lsm6dso_fifo.h"

#if defined(CONFIG_BUDDYGUARD_IMU)
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/drivers/sensor.h>
#include <zephyr/logging/log.h>
#include "fall_alert.h"
#include "liveness.h"
#if defined(CONFIG_SETTINGS)
#include <zephyr/settings/settings.h>
#endif

LOG_MODULE_REGISTER(bg_imu, LOG_LEVEL_INF);
K_MUTEX_DEFINE(snapshot_lock);
K_SEM_DEFINE(imu_started, 0, 1);
static struct bg_imu_snapshot latest = {.enabled = true, .last_error = -EAGAIN};
static struct bg_motion_filter filter;
static struct bg_fall_detector detector;
static struct bg_fifo_decoder decoder;
BUILD_ASSERT(CONFIG_BUDDYGUARD_FALL_POST_MS >= CONFIG_BUDDYGUARD_FALL_SETTLING_MS + CONFIG_BUDDYGUARD_FALL_STILL_MS,
			 "Observation must fit settling and inactivity durations");
#define FIFO_MAX_WORDS 60
#define FIFO_BATCH_SAMPLES (FIFO_MAX_WORDS / 3)
#define CAPACITY (((CONFIG_BUDDYGUARD_FALL_PRE_MS + CONFIG_BUDDYGUARD_FALL_POST_MS) * BG_FIFO_RATE_HZ / 1000) + 16)
static struct bg_fall_sample ring[CAPACITY], frozen[CAPACITY];
static unsigned ring_next, ring_count, frozen_count;
static struct bg_fall_result frozen_result;
static bool exporting;
static atomic_t capture_requested;
K_MUTEX_DEFINE(capture_lock);

/* Threshold profile. The shell/settings only set these; the IMU thread alone
 * re-initializes the detector, so classification never races a change. */
static atomic_t test_profile, test_impact_mg, profile_changed = ATOMIC_INIT(1);
struct fall_test_setting { uint16_t impact_mg; uint8_t on; uint8_t reserved; };

static struct bg_fall_config bg_imu_active_config(void)
{
	if (!atomic_get(&test_profile)) { return bg_fall_default_config(); }
	struct bg_fall_config c = bg_fall_test_config();
	if (atomic_get(&test_impact_mg)) { c.impact_mg = (uint32_t)atomic_get(&test_impact_mg); }
	return c;
}

struct bg_fall_config bg_imu_fall_config(void) { return bg_imu_active_config(); }
bool bg_imu_fall_test_on(void) { return atomic_get(&test_profile) != 0; }

int bg_imu_fall_test_set(bool on, uint32_t impact_mg)
{
	if (impact_mg && (impact_mg < BG_FALL_TEST_IMPACT_MIN_MG || impact_mg > 7000)) { return -EINVAL; }
	atomic_set(&test_profile, on);
	atomic_set(&test_impact_mg, on ? impact_mg : 0);
	atomic_set(&profile_changed, 1);
	int rc = 0;
#if defined(CONFIG_SETTINGS)
	struct fall_test_setting saved = {.impact_mg = on ? (uint16_t)impact_mg : 0, .on = on};
	rc = settings_save_one("bg_fall/test", &saved, sizeof(saved));
#endif
	return rc;
}

#if defined(CONFIG_SETTINGS)
static int bg_imu_load_fall_test(const char *key, size_t len, settings_read_cb read, void *arg)
{
	struct fall_test_setting saved;
	if (strcmp(key, "test") || len != sizeof(saved) || read(arg, &saved, sizeof(saved)) != sizeof(saved) ||
	    (saved.impact_mg && (saved.impact_mg < BG_FALL_TEST_IMPACT_MIN_MG || saved.impact_mg > 7000))) {
		return -EINVAL;
	}
	atomic_set(&test_profile, saved.on != 0);
	atomic_set(&test_impact_mg, saved.on ? saved.impact_mg : 0);
	atomic_set(&profile_changed, 1);
	return 0;
}
SETTINGS_STATIC_HANDLER_DEFINE(bg_fall, "bg_fall", NULL, bg_imu_load_fall_test, NULL, NULL);
#endif

static void bg_imu_freeze_capture(struct bg_imu_snapshot *snapshot)
{
	k_mutex_lock(&capture_lock, K_FOREVER);
	if (exporting) { ++snapshot->capture_skips; }
	else {
		for (unsigned i = 0; i < ring_count; ++i) {
			frozen[i] = ring[(ring_next + CAPACITY - ring_count + i) % CAPACITY];
		}
		frozen_count = ring_count;
		frozen_result = detector.result;
	}
	k_mutex_unlock(&capture_lock);
}

int bg_imu_capture_request(void)
{
	atomic_set(&capture_requested, 1);
	return 0;
}

int bg_imu_capture_begin(const struct bg_fall_sample **samples, unsigned *count,
			 struct bg_fall_result *result)
{
	k_mutex_lock(&capture_lock, K_FOREVER);
	int rc = exporting ? -EBUSY : !frozen_count ? -ENODATA : 0;
	if (!rc) {
		exporting = true;
		*samples = frozen;
		*count = frozen_count;
		*result = frozen_result;
	}
	k_mutex_unlock(&capture_lock);
	return rc;
}
void bg_imu_capture_end(void)
{
	k_mutex_lock(&capture_lock, K_FOREVER);
	exporting = false;
	k_mutex_unlock(&capture_lock);
}

/* Optional logic-analyzer marker: high for CONFIG_BUDDYGUARD_IMPACT_MARKER_MS per impact. */
#if DT_NODE_HAS_PROP(DT_PATH(zephyr_user), impact_gpios)
static const struct gpio_dt_spec marker = GPIO_DT_SPEC_GET(DT_PATH(zephyr_user), impact_gpios);
static void bg_imu_marker_off(struct k_work *work)
{
	ARG_UNUSED(work);
	(void)gpio_pin_set_dt(&marker, 0);
}
static K_WORK_DELAYABLE_DEFINE(marker_work, bg_imu_marker_off);
static void bg_imu_marker_init(void)
{
	if (gpio_is_ready_dt(&marker)) {
		(void)gpio_pin_configure_dt(&marker, GPIO_OUTPUT_INACTIVE);
	}
}
static void bg_imu_marker_pulse(void)
{
	if (gpio_is_ready_dt(&marker)) {
		(void)gpio_pin_set_dt(&marker, 1);
		k_work_reschedule(&marker_work, K_MSEC(CONFIG_BUDDYGUARD_IMPACT_MARKER_MS));
	}
}
#else
static void bg_imu_marker_init(void) {}
static void bg_imu_marker_pulse(void) {}
#endif

static const struct i2c_dt_spec *active_bus;

static const struct {
	struct i2c_dt_spec bus;
	const struct device *sensor;
} candidates[] = {
	{I2C_DT_SPEC_GET(DT_NODELABEL(imu_high)), DEVICE_DT_GET(DT_NODELABEL(imu_high))},
	{I2C_DT_SPEC_GET(DT_NODELABEL(imu_low)), DEVICE_DT_GET(DT_NODELABEL(imu_low))},
};

static const struct device *bg_imu_probe(struct bg_imu_snapshot *sample)
{
	for (unsigned i = 0; i < ARRAY_SIZE(candidates); ++i) {
		uint8_t whoami = 0;
		if (!i2c_is_ready_dt(&candidates[i].bus)) {
			continue;
		}
		int rc = i2c_reg_read_byte_dt(&candidates[i].bus, 0x0f, &whoami);
		if (rc || whoami != 0x6c) {
			continue;
		}
		sample->address = candidates[i].bus.addr;
		sample->whoami = whoami;
		LOG_INF("LSM6DSO detected: I2C address=0x%02x WHO_AM_I=0x%02x",
			sample->address, whoami);
		/* Both possible addresses are deferred; only initialize the detected one. */
		rc = device_init(candidates[i].sensor);
		if (rc != 0 && rc != -EALREADY) {
			LOG_ERR("LSM6DSO driver initialization failed: %d", rc);
			continue;
		}
		if (device_is_ready(candidates[i].sensor)) {
			active_bus = &candidates[i].bus;
			return candidates[i].sensor;
		}
	}
	return NULL;
}

static void bg_imu_publish(const struct bg_imu_snapshot *sample)
{
	k_mutex_lock(&snapshot_lock, K_FOREVER);
	latest = *sample;
	k_mutex_unlock(&snapshot_lock);
}

/* Reject the entire batch if acquisition fails or overruns during the read.
 * At most one batch is drained per pass; a backlog (the thread ran late) is read
 * over the next passes instead of being discarded. A real hardware overrun is
 * still reported by bg_fifo_level() from the FIFO status bits. */
static int bg_imu_read_batch(struct bg_fall_sample batch[FIFO_BATCH_SAMPLES], unsigned *count, bool *more)
{
	uint16_t words;
	int rc = bg_fifo_level(active_bus, &words);
	if (rc) { return rc; }
	/* One pending half-sample can complete first, so leave room for it. */
	unsigned to_read = MIN(words, FIFO_MAX_WORDS - 3);
	*more = words > to_read;

	*count = 0;
	for (unsigned i = 0; i < to_read; ++i) {
		uint8_t word[7];
		struct bg_fall_sample paired;
		rc = bg_fifo_read(active_bus, word);
		if (rc) { return rc; }
		rc = bg_fifo_decode(&decoder, word, &paired);
		if (rc < 0) { return rc; }
		if (rc == 1) {
			if (*count == FIFO_BATCH_SAMPLES) { return -EOVERFLOW; }
			batch[(*count)++] = paired;
		}
	}
	return bg_fifo_level(active_bus, &words);
}

static void bg_imu_process_sample(struct bg_imu_snapshot *sample, const struct bg_fall_sample *value)
{
	ring[ring_next] = *value;
	ring_next = (ring_next + 1) % CAPACITY;
	if (ring_count < CAPACITY) { ++ring_count; }
	for (unsigned axis = 0; axis < 3; ++axis) {
		sample->accel_mg[axis] = value->accel_mg[axis];
		sample->gyro_mrad_s[axis] = value->gyro_mrad_s[axis];
	}
	sample->motion = bg_motion_update(&filter, value->time_ms,
					 sample->accel_mg, sample->gyro_mrad_s);
	++sample->samples;
	sample->available = true;
	sample->last_error = 0;
	sample->sampled_ms = k_uptime_get(); /* host freshness, not event timing */
	/* The reminder motor can shake the IMU. Discard classifier history during the
	 * prompt while retaining raw capture and ordinary motion reporting. */
	if (bg_fall_alert_pending()) {
		if (detector.initialized) {
			bg_fall_suspend(&detector);
		}
		return;
	}
	uint32_t previous_candidates = detector.candidates;
	enum bg_fall_decision decision = bg_fall_update(&detector, value);
	if (detector.candidates != previous_candidates) {
		bg_imu_marker_pulse();
		LOG_INF("FALL candidate=%u sensor_ms=%llu", detector.candidates,
				(unsigned long long)value->time_ms);
	}
	if (decision != BG_FALL_NONE) {
		if (decision == BG_FALL_ACCEPTED) { sample->prompt_result = bg_fall_alert_start(); }
		LOG_INF("FALL decision=%s peak_mg=%u low=%u rotation=%u still_ms=%u restarts=%u",
				bg_fall_decision_name(decision), detector.result.peak_mg,
				detector.result.low_cue, detector.result.rotation_cue, detector.result.still_ms,
				detector.result.reanchors);
		bg_imu_freeze_capture(sample);
		if (decision == BG_FALL_INVALID_DATA) { ring_count = ring_next = 0; }
	}
}

static void bg_imu_recover_acquisition(struct bg_imu_snapshot *sample, int rc)
{
	if (rc == -EOVERFLOW) { ++sample->fifo_overflows; }
	else { ++sample->fifo_errors; }
	bg_fall_invalidate(&detector);
	if (ring_count) { bg_imu_freeze_capture(sample); }
	ring_count = ring_next = 0;
	bg_motion_reset(&filter);
	sample->available = sample->fifo_configured = false;
	sample->motion = BG_MOTION_UNKNOWN;
	sample->last_error = rc;
}

static void bg_imu_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a); ARG_UNUSED(b); ARG_UNUSED(c);
	k_sem_take(&imu_started, K_FOREVER);
	bg_imu_marker_init();
	struct bg_fall_config config = bg_fall_default_config();
	bg_fall_init(&detector, &config);
	struct bg_imu_snapshot sample = {.enabled = true, .last_error = -ENODEV};
	const struct device *sensor = NULL;
	int64_t last_received = k_uptime_get(), last_log = -10000;
	int64_t last_recovery = -10000;
	unsigned consecutive_errors = 0;
	for (;;) {
		bg_live_kick(BG_LIVE_IMU);
		if (atomic_cas(&profile_changed, 1, 0)) {
			config = bg_imu_active_config();
			bg_fall_init(&detector, &config);
			if (config.require_cue) {
				LOG_INF("Fall profile normal: impact>=%umg cue>=%ums still>=%ums decide at +%ums",
					config.impact_mg, config.cue_ms, config.still_ms, config.post_ms);
			} else {
				LOG_WRN("Fall profile TEST (desk demo, not for wearing): impact>=%umg, no cue, "
					"still>=%ums; 'bg fall test off' to restore", config.impact_mg, config.still_ms);
			}
		}
		if (!sensor) {
			sensor = bg_imu_probe(&sample);
			if (!sensor) {
				/* A stuck SDA also hides the IMU at boot: recover the bus here
				 * too, not only after a successful probe. */
				if (k_uptime_get() - last_recovery >= 10000 &&
				    i2c_is_ready_dt(&candidates[0].bus)) {
					int recovery = i2c_recover_bus(candidates[0].bus.bus);
					LOG_WRN("IMU not found; I2C bus recovery rc=%d", recovery);
					last_recovery = k_uptime_get();
				}
				bg_imu_publish(&sample);
				k_sleep(K_SECONDS(2));
				continue;
			}
		}
		int rc = 0;
		if (!sample.fifo_configured) {
			rc = bg_fifo_configure(active_bus);
			if (!rc) {
				sample.fifo_configured = true;
				bg_fifo_decoder_init(&decoder, k_uptime_get());
				last_received = k_uptime_get();
				LOG_INF("FIFO verified: accel/gyro 104 Hz, +/-8g +/-1000dps, timestamps every slot");
			}
		}
		struct bg_fall_sample batch[FIFO_BATCH_SAMPLES];
		unsigned count = 0;
		bool more = false;
		if (!rc) { rc = bg_imu_read_batch(batch, &count, &more); }
		if (!rc && !count && k_uptime_get() - last_received > 200) { rc = -ETIMEDOUT; }
		if (rc) {
			bg_imu_recover_acquisition(&sample, rc);
			if (k_uptime_get() - last_log >= 2000) {
				LOG_WRN("FIFO invalid rc=%d; candidate invalidated, flushing/re-warming", rc);
				last_log = k_uptime_get();
			}
			/* A slave left mid-byte holds SDA low and survives MCU resets: clock it
			 * free (I2C bus recovery) instead of retrying the same transfer forever. */
			if (rc != -EOVERFLOW && ++consecutive_errors >= 10 &&
			    k_uptime_get() - last_recovery >= 5000) {
				int recovery = i2c_recover_bus(active_bus->bus);
				LOG_WRN("I2C bus recovery after %u failed IMU reads: rc=%d", consecutive_errors, recovery);
				consecutive_errors = 0;
				last_recovery = k_uptime_get();
			}
		} else {
			consecutive_errors = 0;
			for (unsigned i = 0; i < count; ++i) {
				bg_imu_process_sample(&sample, &batch[i]);
				last_received = sample.sampled_ms;
			}
		}
		if (atomic_cas(&capture_requested, 1, 0)) { bg_imu_freeze_capture(&sample); }
		sample.fall_state = detector.state;
		sample.fall_result = detector.result;
		sample.candidates = detector.candidates;
		sample.accepted = detector.accepted;
		sample.rejected = detector.rejected;
		sample.invalid = detector.invalid;
		bg_imu_publish(&sample);
		if (k_uptime_get() - last_log >= 2000) {
			LOG_INF("IMU FIFO samples=%u motion=%s fall=%s errors=%u overflows=%u",
					sample.samples, bg_motion_name(sample.motion), bg_fall_state_name(detector.state),
					sample.fifo_errors, sample.fifo_overflows);
			last_log = k_uptime_get();
		}
		k_sleep(K_MSEC(rc ? 100 : more ? 1 : 40)); /* catch up a backlog right away */
	}
}

K_THREAD_DEFINE(bg_imu_thread, 3072, bg_imu_worker, NULL, NULL, NULL, 7, 0, 0);

void bg_imu_start(void)
{
	k_sem_give(&imu_started);
}

struct bg_imu_snapshot bg_imu_get(void)
{
	k_mutex_lock(&snapshot_lock, K_FOREVER);
	struct bg_imu_snapshot sample = latest;
	k_mutex_unlock(&snapshot_lock);
	if (!sample.samples || k_uptime_get() - sample.sampled_ms > 1000) {
		sample.available = false;
		sample.motion = BG_MOTION_UNKNOWN;
		if (sample.samples && sample.last_error == 0) {
			sample.last_error = -ETIMEDOUT;
		}
	}
	return sample;
}
#else
void bg_imu_start(void) {}
struct bg_fall_config bg_imu_fall_config(void) { return bg_fall_default_config(); }
bool bg_imu_fall_test_on(void) { return false; }
int bg_imu_fall_test_set(bool on, uint32_t impact_mg) { ARG_UNUSED(on); ARG_UNUSED(impact_mg); return -ENOTSUP; }
int bg_imu_capture_request(void) { return -ENOTSUP; }
int bg_imu_capture_begin(const struct bg_fall_sample **samples, unsigned *count,
			 struct bg_fall_result *result)
{ ARG_UNUSED(samples); ARG_UNUSED(count); ARG_UNUSED(result); return -ENOTSUP; }
void bg_imu_capture_end(void) {}
struct bg_imu_snapshot bg_imu_get(void)
{
	return (struct bg_imu_snapshot) {.last_error = -ENOTSUP};
}
#endif

enum bg_motion bg_imu_motion(void)
{
	struct bg_imu_snapshot sample = bg_imu_get();
	return sample.available ? sample.motion : BG_MOTION_UNKNOWN;
}
