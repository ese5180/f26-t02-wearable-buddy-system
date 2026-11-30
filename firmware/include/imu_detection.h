/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_IMU_DETECTION_H
#define BUDDYGUARD_IMU_DETECTION_H
#include <stdbool.h>
#include <stdint.h>

enum bg_motion { BG_MOTION_UNKNOWN = 0, BG_MOTION_STILL = 1, BG_MOTION_MOVING = 2 };
struct bg_motion_filter {
	bool initialized, activity_seen;
	uint32_t started_ms, last_sample_ms, last_activity_ms;
	int32_t previous_accel_mg[3];
};
void bg_motion_reset(struct bg_motion_filter *filter);
/* Caller owns filter and feeds samples in time order; no bus access or allocation. */
enum bg_motion bg_motion_update(struct bg_motion_filter *filter, uint32_t now_ms,
			       const int32_t accel_mg[3], const int32_t gyro_mrad_s[3]);
const char *bg_motion_name(uint8_t motion);

/* Milliseconds on the sensor timeline; angular velocity is mrad/s, NOT angle. */
struct bg_fall_sample {
	uint64_t time_ms;
	int16_t accel_mg[3], gyro_mrad_s[3];
};
struct bg_fall_config {
	uint32_t pre_ms, post_ms, impact_mg, low_mg, cue_ms;
	uint32_t rotation_dps, settling_ms, still_ms, still_band_mg;
	uint32_t still_dps, cooldown_ms;
	/* false only in the bench test profile: impact + stillness is enough. */
	bool require_cue;
};
enum bg_fall_state { BG_FALL_WARMUP, BG_FALL_MONITORING, BG_FALL_OBSERVING, BG_FALL_COOLDOWN };
enum bg_fall_decision { BG_FALL_NONE, BG_FALL_ACCEPTED, BG_FALL_NO_CUE,
	BG_FALL_NOT_STILL, BG_FALL_INVALID_DATA };
struct bg_fall_result {
	enum bg_fall_decision decision;
	uint64_t impact_ms;
	uint32_t peak_mg, peak_rotation_dps, still_ms;
	bool low_cue, rotation_cue;
	uint8_t reanchors; /* later impacts that restarted the observation window */
};
/* State of one continuous supporting cue. A completed cue remains valid
 * until it ages out of the impact window or acquisition is invalidated. */
struct bg_fall_cue {
	uint64_t start_ms, end_ms;
	bool active, valid;
};
struct bg_fall_detector {
	struct bg_fall_config config;
	enum bg_fall_state state;
	struct bg_fall_result result;
	uint64_t first_ms, last_ms, impact_ms, first_impact_ms, cooldown_until;
	struct bg_fall_cue low, rotation;
	uint64_t still_start;
	bool initialized, still_active;
	uint32_t candidates, accepted, rejected, invalid;
};
struct bg_fall_config bg_fall_default_config(void);
/* Bench/demo profile: a light tap on a desk (>= 1.2 g, then still for 1 s) is a
 * candidate without a free-fall or rotation cue. Never for field use. */
struct bg_fall_config bg_fall_test_config(void);
void bg_fall_init(struct bg_fall_detector *d, const struct bg_fall_config *config);
/* Invalidates the candidate and requires fresh history; counters/cooldown survive. */
void bg_fall_invalidate(struct bg_fall_detector *d);
/* Discard history when the reminder motor can interfere with acquisition. */
void bg_fall_suspend(struct bg_fall_detector *d);
enum bg_fall_decision bg_fall_update(struct bg_fall_detector *d, const struct bg_fall_sample *s);
const char *bg_fall_state_name(enum bg_fall_state state);
const char *bg_fall_decision_name(enum bg_fall_decision decision);
#endif
