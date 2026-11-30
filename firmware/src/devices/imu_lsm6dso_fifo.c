/* SPDX-License-Identifier: Apache-2.0 */
/* Registers/units: ST LSM6DSO DS12140 and AN5192 sections 9.4, 9.5, 9.11.
 * No compression, sensor-hub or temperature batching. Sole owner after Zephyr init.
 */
#include <errno.h>
#include <string.h>
#include "imu_lsm6dso_fifo.h"

void bg_fifo_decoder_init(struct bg_fifo_decoder *d, uint64_t start_ms)
{
	memset(d, 0, sizeof(*d));
	d->time_us = start_ms * 1000;
}

int bg_fifo_decode(struct bg_fifo_decoder *d, const uint8_t word[7], struct bg_fall_sample *out)
{
	uint8_t tag = word[0] >> 3, slot = (word[0] >> 1) & 3;
	uint8_t bit = tag == 1 ? 1 : tag == 2 ? 2 : tag == 4 ? 4 : 0;
	if (!bit) { return -EBADMSG; }
	if (d->have_slot && slot != d->slot) {
		if (d->mask != 7 || slot != ((d->slot + 1) & 3)) { return -EPIPE; }
		d->mask = 0;
	}
	d->slot = slot;
	d->have_slot = true;
	if (d->mask & bit) { return -EBADMSG; }
	d->mask |= bit;
	if (tag == 4) {
		d->timestamp = (uint32_t)word[1] | (uint32_t)word[2] << 8 |
			(uint32_t)word[3] << 16 | (uint32_t)word[4] << 24;
	} else {
		for (unsigned i = 0; i < 3; ++i) {
			int16_t raw = (int16_t)((uint16_t)word[1 + i * 2] | (uint16_t)word[2 + i * 2] << 8);
			/* ST uses 0x7ffd..0x7fff for invalid/not-yet-ready FIFO data. */
			if (raw >= 32765) { return -EAGAIN; }
			if (tag == 2) { d->pending.accel_mg[i] = (int32_t)raw * 244 / 1000; }
			else { d->pending.gyro_mrad_s[i] = (int64_t)raw * 35 * 3141593 / 180000000; }
		}
	}
	if (d->mask != 7) { return 0; }
	if (d->have_time) {
		uint32_t delta = d->timestamp - d->previous_timestamp;
		/* Timestamp ticks are 25 us. Reject missing slots, reset, or bad timing.
		 * 104 Hz nominal = 385 ticks; allow clock tolerance, not a missing period. */
		if (delta < 300 || delta > 500) { return -EPIPE; }
		d->time_us += (uint64_t)delta * 25;
	}
	d->have_time = true;
	d->previous_timestamp = d->timestamp;
	d->pending.time_ms = d->time_us / 1000;
	*out = d->pending;
	return 1;
}

#ifdef __ZEPHYR__
int bg_fifo_configure(const struct i2c_dt_spec *bus)
{
	/* Bypass first: flush all old slots before enabling a known configuration. */
	static const uint8_t settings[][2] = {
		{0x0a, 0x00}, {0x09, 0x00},
		{0x10, 0x4c}, /* CTRL1_XL: 104 Hz, +/-8 g */
		{0x11, 0x48}, /* CTRL2_G: 104 Hz, +/-1000 dps */
		{0x07, 0x00}, {0x08, 0x00}, /* no compression/ODR-change batching */
		{0x09, 0x44}, /* accel and gyro batch rate 104 Hz */
	};
	for (unsigned i = 0; i < sizeof(settings) / sizeof(settings[0]); ++i) {
		int rc = i2c_reg_write_byte_dt(bus, settings[i][0], settings[i][1]);
		if (rc) { return rc; }
	}
	int rc = i2c_reg_update_byte_dt(bus, 0x12, 0x44, 0x44); /* BDU + IF_INC */
	if (!rc) { rc = i2c_reg_update_byte_dt(bus, 0x19, 0x20, 0x20); } /* timestamp enable */
	if (!rc) { rc = i2c_reg_write_byte_dt(bus, 0x0a, 0x46); } /* timestamp every slot + stream */
	if (rc) { return rc; }
	/* Read back critical settings; never report the requested rate as verified on failure. */
	const uint8_t checks[][2] = {{0x10, 0x4c}, {0x11, 0x48}, {0x09, 0x44}, {0x0a, 0x46}};
	for (unsigned i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i) {
		uint8_t value;
		rc = i2c_reg_read_byte_dt(bus, checks[i][0], &value);
		if (rc || value != checks[i][1]) { return rc ? rc : -EIO; }
	}
	return 0;
}

int bg_fifo_level(const struct i2c_dt_spec *bus, uint16_t *words)
{
	uint8_t status[2];
	int rc = i2c_burst_read_dt(bus, 0x3a, status, sizeof(status));
	if (rc) { return rc; }
	/* Current or latched overrun; a full FIFO is conservatively invalid too. */
	if (status[1] & 0x68) { return -EOVERFLOW; }
	*words = status[0] | ((uint16_t)(status[1] & 3) << 8);
	return 0;
}

int bg_fifo_read(const struct i2c_dt_spec *bus, uint8_t word[7])
{
	return i2c_burst_read_dt(bus, 0x78, word, 7);
}
#endif
