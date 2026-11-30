/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_IMU_LSM6DSO_FIFO_H
#define BUDDYGUARD_IMU_LSM6DSO_FIFO_H
#include "imu_detection.h"

#define BG_FIFO_RATE_HZ 104
/* Uncompressed accel + gyro + timestamp, all at the same 104 Hz time slot. */
struct bg_fifo_decoder {
	struct bg_fall_sample pending;
	uint64_t time_us;
	uint32_t timestamp, previous_timestamp;
	uint8_t slot, mask;
	bool have_slot, have_time;
};
void bg_fifo_decoder_init(struct bg_fifo_decoder *d, uint64_t start_ms);
/* 1: complete paired sample; 0: partial slot; negative: discard/restart stream. */
int bg_fifo_decode(struct bg_fifo_decoder *d, const uint8_t word[7], struct bg_fall_sample *out);
#ifdef __ZEPHYR__
#include <zephyr/drivers/i2c.h>
int bg_fifo_configure(const struct i2c_dt_spec *bus);
int bg_fifo_level(const struct i2c_dt_spec *bus, uint16_t *words);
int bg_fifo_read(const struct i2c_dt_spec *bus, uint8_t word[7]);
#endif
#endif
