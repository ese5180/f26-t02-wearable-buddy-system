/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_HAPTICS_H
#define BUDDYGUARD_HAPTICS_H
#include <stdint.h>

/* Trigger one finite ERM effect. The driver finishes playback autonomously.
 * The Zephyr driver initializes at boot as before. If it is not ready, main probes
 * the chip (bg_haptics_poll, every 30 s) and, when a DRV2605/DRV2605L answers,
 * drives its registers directly. Play never probes, so it never blocks on I2C
 * timeouts in the LoRa thread or the fall prompt. */
int bg_haptics_play(void);
void bg_haptics_poll(void);

enum bg_haptics_path { BG_HAPTICS_NONE, BG_HAPTICS_ZEPHYR, BG_HAPTICS_DIRECT };
struct bg_haptics_info {
	int i2c_rc;    /* last raw STATUS read at 0x5a: 0 = chip answered */
	int init_rc;   /* Zephyr driver boot init: 0 ready, -ENODEV failed, 1 not probed yet */
	uint8_t status; /* raw STATUS register */
	uint8_t chip_id; /* STATUS[7:5]: 3 DRV2605, 7 DRV2605L (4/6 = DRV2604/L, no ROM library) */
	uint8_t path;   /* enum bg_haptics_path */
	uint32_t probes;
};
/* Probe now (force) and report; used by `bg haptics`. */
struct bg_haptics_info bg_haptics_probe(void);

enum bg_alert_cause {
	BG_ALERT_SOS = 1,
	BG_ALERT_FALL,
	BG_ALERT_MISSING,
};

int bg_alert_cue(uint8_t tag, enum bg_alert_cause cause);
#endif
