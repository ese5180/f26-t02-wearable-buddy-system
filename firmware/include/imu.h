/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_IMU_H
#define BUDDYGUARD_IMU_H
#include <stdbool.h>
#include <stdint.h>
#include "motion.h"
#include "fall_detection.h"

struct bg_imu_snapshot {
	bool enabled, available;
	uint8_t address, whoami;
	enum bg_motion motion;
	/* x/y/z, mg and mrad/s. / 三轴，分别为 mg 与 mrad/s。 */
	int32_t accel_mg[3], gyro_mrad_s[3];
	uint32_t samples;
	uint32_t fifo_overflows, fifo_errors, capture_skips;
	bool fifo_configured;
	enum bg_fall_state fall_state;
	struct bg_fall_result fall_result;
	uint32_t candidates, accepted, rejected, invalid;
	int prompt_result;
	int64_t sampled_ms;
	int last_error;
};
/* Optional service: a missing IMU never blocks main or image confirmation. */
void bg_imu_start(void);
/* Pin the frozen capture while USB exports it; acquisition never waits on USB. */
int bg_imu_capture_request(void);
int bg_imu_capture_begin(const struct bg_fall_sample **samples, unsigned *count,
                        struct bg_fall_result *result);
void bg_imu_capture_end(void);
struct bg_imu_snapshot bg_imu_get(void);
/* Fall thresholds: normal (Kconfig) or the desk test profile. The choice is saved
 * in settings and survives reboot; impact_mg 0 keeps the profile's 1200 mg. */
#define BG_FALL_TEST_IMPACT_MIN_MG 1050
int bg_imu_fall_test_set(bool on, uint32_t impact_mg);
bool bg_imu_fall_test_on(void);
struct bg_fall_config bg_imu_fall_config(void);
/* Missing/stale data returns UNKNOWN. / 缺失或过期时返回 UNKNOWN。 */
enum bg_motion bg_imu_motion(void);
#endif
