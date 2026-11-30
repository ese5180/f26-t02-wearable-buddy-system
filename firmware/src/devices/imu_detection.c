/* SPDX-License-Identifier: Apache-2.0 */
/* Classify ordinary motion and possible falls from timestamped IMU samples. */
#include <string.h>
#include "imu_detection.h"

void bg_motion_reset(struct bg_motion_filter *filter)
{
	memset(filter, 0, sizeof(*filter));
}

static int64_t bg_motion_abs(int64_t value)
{
	return value < 0 ? -value : value;
}

enum bg_motion bg_motion_update(struct bg_motion_filter *filter, uint32_t now_ms,
			       const int32_t accel_mg[3], const int32_t gyro_mrad_s[3])
{
	/* A sampling gap requires a new warm-up, not a fabricated STILL result. */
	if (filter->initialized && now_ms - filter->last_sample_ms > 1000U) {
		bg_motion_reset(filter);
	}
	if (!filter->initialized) {
		filter->initialized = true;
		filter->started_ms = now_ms;
		filter->last_sample_ms = now_ms;
		memcpy(filter->previous_accel_mg, accel_mg, sizeof(filter->previous_accel_mg));
		return BG_MOTION_UNKNOWN;
	}
	int64_t change = 0;
	bool rotation = false;
	for (unsigned axis = 0; axis < 3; ++axis) {
		change += bg_motion_abs((int64_t)accel_mg[axis] - filter->previous_accel_mg[axis]);
		rotation |= bg_motion_abs(gyro_mrad_s[axis]) > 300;
	}
	memcpy(filter->previous_accel_mg, accel_mg, sizeof(filter->previous_accel_mg));
	filter->last_sample_ms = now_ms;
	if (change > 150 || rotation) {
		filter->last_activity_ms = now_ms;
		filter->activity_seen = true;
	}
	if (now_ms - filter->started_ms < 1000U) {
		return BG_MOTION_UNKNOWN;
	}
	return filter->activity_seen && now_ms - filter->last_activity_ms < 2000U ?
		BG_MOTION_MOVING : BG_MOTION_STILL;
}

const char *bg_motion_name(uint8_t motion)
{
	switch (motion) {
	case BG_MOTION_STILL: return "STILL";
	case BG_MOTION_MOVING: return "MOVING";
	default: return "UNKNOWN";
	}
}

/* Possible-fall detector */
enum {
	CUE_BEFORE_MS = 1000,
	ROTATION_AFTER_MS = 500,
	MAX_SAMPLE_GAP_MS = 30,
	REANCHOR_WINDOW_MS = 10000,
};

struct bg_fall_config bg_fall_default_config(void)
{
#ifdef CONFIG_BUDDYGUARD_FALL_IMPACT_MG
	return (struct bg_fall_config) {
		.pre_ms = CONFIG_BUDDYGUARD_FALL_PRE_MS,
		.post_ms = CONFIG_BUDDYGUARD_FALL_POST_MS,
		.impact_mg = CONFIG_BUDDYGUARD_FALL_IMPACT_MG,
		.low_mg = CONFIG_BUDDYGUARD_FALL_LOW_MG,
		.cue_ms = CONFIG_BUDDYGUARD_FALL_CUE_MS,
		.rotation_dps = CONFIG_BUDDYGUARD_FALL_ROTATION_DPS,
		.settling_ms = CONFIG_BUDDYGUARD_FALL_SETTLING_MS,
		.still_ms = CONFIG_BUDDYGUARD_FALL_STILL_MS,
		.still_band_mg = CONFIG_BUDDYGUARD_FALL_STILL_BAND_MG,
		.still_dps = CONFIG_BUDDYGUARD_FALL_STILL_DPS,
		.cooldown_ms = CONFIG_BUDDYGUARD_FALL_COOLDOWN_MS,
		.require_cue = true,
	};
#else
	return (struct bg_fall_config) {
		.pre_ms = 2000,
		.post_ms = 4000,
		.impact_mg = 2500,
		.low_mg = 800,
		.cue_ms = 30,
		.rotation_dps = 150,
		.settling_ms = 500,
		.still_ms = 2000,
		.still_band_mg = 250,
		.still_dps = 30,
		.cooldown_ms = 5000,
		.require_cue = true,
	};
#endif
}

struct bg_fall_config bg_fall_test_config(void)
{
	/* Desk demo: tap or set the tag down firmly, leave it for about 2 s.
	 * Low/rotation cues are still measured and reported, just not required. */
	return (struct bg_fall_config) {
		.pre_ms = 2000,
		.post_ms = 3000,
		.impact_mg = 1200,
		.low_mg = 800,
		.cue_ms = 20,
		.rotation_dps = 60,
		.settling_ms = 300,
		.still_ms = 1000,
		.still_band_mg = 250,
		.still_dps = 30,
		.cooldown_ms = 3000,
		.require_cue = false,
	};
}

static uint32_t bg_fall_vector_magnitude(const int16_t v[3])
{
	uint64_t n = 0;
	for (unsigned i = 0; i < 3; ++i) { n += (int64_t)v[i] * v[i]; }
	/* Integer square root, identical on host and MCU. */
	uint64_t root = 0, bit = (uint64_t)1 << 62;
	while (bit > n) { bit >>= 2; }
	while (bit) {
		if (n >= root + bit) { n -= root + bit; root = (root >> 1) + bit; }
		else { root >>= 1; }
		bit >>= 2;
	}
	return (uint32_t)root;
}

void bg_fall_init(struct bg_fall_detector *d, const struct bg_fall_config *config)
{
	struct bg_fall_config saved = *config;
	memset(d, 0, sizeof(*d));
	d->config = saved;
}

void bg_fall_invalidate(struct bg_fall_detector *d)
{
	++d->invalid;
	if (d->state == BG_FALL_OBSERVING) {
		d->result.decision = BG_FALL_INVALID_DATA;
		++d->rejected;
	}
	bg_fall_suspend(d);
}

void bg_fall_suspend(struct bg_fall_detector *d)
{
	d->initialized = false;
	d->low = (struct bg_fall_cue) {0};
	d->rotation = (struct bg_fall_cue) {0};
	d->still_active = false;
	d->state = BG_FALL_WARMUP;
}

/* A cue is a continuous run, never a sum of disconnected single samples. */
static void bg_fall_update_cue(struct bg_fall_cue *cue, bool condition, uint64_t now,
		       uint32_t duration)
{
	if (!condition) {
		cue->active = false;
		return;
	}
	if (!cue->active) {
		cue->start_ms = now;
		cue->active = true;
	}
	if (now - cue->start_ms >= duration) {
		cue->valid = true;
		cue->end_ms = now;
	}
}

/* The whole qualifying duration must fit in the second before impact.
 * Post-impact rotation is checked only through impact + 500 ms by the caller. */
static bool bg_fall_cue_supports_impact(const struct bg_fall_cue *cue, uint64_t impact_ms,
			       uint32_t duration)
{
	return cue->valid && cue->end_ms + CUE_BEFORE_MS >= impact_ms + duration;
}

enum bg_fall_decision bg_fall_update(struct bg_fall_detector *d, const struct bg_fall_sample *s)
{
	const struct bg_fall_config *c = &d->config;
	uint64_t t = s->time_ms;
	if (d->initialized && (t <= d->last_ms || t - d->last_ms > MAX_SAMPLE_GAP_MS)) {
		bg_fall_invalidate(d);
		/* Do not consume an out-of-order or discontinuous sample as evidence. */
		return BG_FALL_INVALID_DATA;
	}
	if (!d->initialized) {
		d->first_ms = t;
		d->initialized = true;
	}
	d->last_ms = t;
	uint32_t a = bg_fall_vector_magnitude(s->accel_mg);
	uint32_t g = (uint32_t)((uint64_t)bg_fall_vector_magnitude(s->gyro_mrad_s) * 180000 / 3141593);
	bg_fall_update_cue(&d->low, a < c->low_mg, t, c->cue_ms);
	bg_fall_update_cue(&d->rotation, g > c->rotation_dps, t, c->cue_ms);
	if (d->state == BG_FALL_WARMUP && t - d->first_ms >= c->pre_ms) {
		d->state = t < d->cooldown_until ? BG_FALL_COOLDOWN : BG_FALL_MONITORING;
	}
	if (d->state == BG_FALL_COOLDOWN && t >= d->cooldown_until) { d->state = BG_FALL_MONITORING; }
	if (d->state == BG_FALL_MONITORING && a >= c->impact_mg) {
		d->impact_ms = t;
		d->first_impact_ms = t;
		d->state = BG_FALL_OBSERVING;
		++d->candidates;
		d->still_active = false;
		d->result = (struct bg_fall_result) {
			.impact_ms = t, .peak_mg = a, .peak_rotation_dps = g,
			.low_cue = bg_fall_cue_supports_impact(&d->low, t, c->cue_ms),
			.rotation_cue = bg_fall_cue_supports_impact(&d->rotation, t, c->cue_ms),
		};
	}
	if (d->state != BG_FALL_OBSERVING) { return BG_FALL_NONE; }
	/* Judge stillness after the LAST impact: a pick-up before the real drop, or
	 * knees then hip, must not use up the window. A later impact (after the
	 * settling time of the current one) restarts observation, within 10 s of the
	 * first candidate so continuous activity still ends in a decision. */
	if (a >= c->impact_mg && t - d->impact_ms >= c->settling_ms &&
	    t - d->first_impact_ms < REANCHOR_WINDOW_MS) {
		d->impact_ms = t;
		d->result.impact_ms = t;
		d->result.low_cue = d->result.low_cue || bg_fall_cue_supports_impact(&d->low, t, c->cue_ms);
		d->result.rotation_cue = d->result.rotation_cue ||
			bg_fall_cue_supports_impact(&d->rotation, t, c->cue_ms);
		d->result.still_ms = 0;
		d->still_active = false;
		if (d->result.reanchors < UINT8_MAX) { ++d->result.reanchors; }
	}
	uint64_t elapsed = t - d->impact_ms;
	if (a > d->result.peak_mg) { d->result.peak_mg = a; }
	if (g > d->result.peak_rotation_dps) { d->result.peak_rotation_dps = g; }
	if (elapsed <= ROTATION_AFTER_MS && bg_fall_cue_supports_impact(&d->rotation, d->impact_ms, c->cue_ms)) {
		d->result.rotation_cue = true;
	}
	bool still = elapsed >= c->settling_ms && a >= 1000 - c->still_band_mg &&
		a <= 1000 + c->still_band_mg && g < c->still_dps;
	if (still) {
		if (!d->still_active) { d->still_start = t; d->still_active = true; }
		uint32_t duration = (uint32_t)(t - d->still_start);
		if (duration > d->result.still_ms) { d->result.still_ms = duration; }
	} else { d->still_active = false; }
	if (elapsed < c->post_ms) { return BG_FALL_NONE; }
	if (c->require_cue && !d->result.low_cue && !d->result.rotation_cue) {
		d->result.decision = BG_FALL_NO_CUE;
	} else if (!d->still_active || t - d->still_start < c->still_ms) {
		d->result.decision = BG_FALL_NOT_STILL;
	} else {
		d->result.decision = BG_FALL_ACCEPTED;
	}
	if (d->result.decision == BG_FALL_ACCEPTED) {
		++d->accepted;
		/* Cooldown only after an alert, so one fall is not reported twice. */
		d->state = BG_FALL_COOLDOWN;
		d->cooldown_until = t + c->cooldown_ms;
	} else {
		/* A rejected candidate (handling, a stumble) must not blind the
		 * detector to a real fall right after it. */
		++d->rejected;
		d->state = BG_FALL_MONITORING;
	}
	return d->result.decision;
}

const char *bg_fall_state_name(enum bg_fall_state s)
{
	switch (s) {
	case BG_FALL_WARMUP: return "WARMUP";
	case BG_FALL_MONITORING: return "MONITORING";
	case BG_FALL_OBSERVING: return "OBSERVING";
	case BG_FALL_COOLDOWN: return "COOLDOWN";
	default: return "UNKNOWN";
	}
}
const char *bg_fall_decision_name(enum bg_fall_decision d)
{
	switch (d) {
	case BG_FALL_NONE: return "NONE";
	case BG_FALL_ACCEPTED: return "POSSIBLE_FALL";
	case BG_FALL_NO_CUE: return "NO_SUPPORTING_CUE";
	case BG_FALL_NOT_STILL: return "NOT_STILL";
	case BG_FALL_INVALID_DATA: return "INVALID_DATA";
	default: return "UNKNOWN";
	}
}
