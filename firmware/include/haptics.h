/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_HAPTICS_H
#define BUDDYGUARD_HAPTICS_H
#include <stdint.h>

/* Trigger one finite ERM effect. The driver finishes playback autonomously.
 * The DRV2605 is probed at runtime (deferred init): if it did not answer at boot,
 * later calls retry, and if the Zephyr driver refuses the chip the firmware drives
 * its registers directly. */
int bg_haptics_play(void);

enum bg_haptics_path { BG_HAPTICS_NONE, BG_HAPTICS_ZEPHYR, BG_HAPTICS_DIRECT };
struct bg_haptics_info {
	int i2c_rc;    /* last raw STATUS read at 0x5a: 0 = chip answered */
	int init_rc;   /* Zephyr driver device_init() result, 1 = not tried yet */
	uint8_t status; /* raw STATUS register */
	uint8_t chip_id; /* STATUS[7:5]: 3 DRV2605, 4 DRV2604, 6 DRV2604L, 7 DRV2605L */
	uint8_t path;   /* enum bg_haptics_path */
	uint32_t probes;
};
/* Probe now (force) and report; used by `bg haptics`. */
struct bg_haptics_info bg_haptics_probe(void);
#endif
