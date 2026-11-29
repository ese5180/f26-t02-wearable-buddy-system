/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_ALERT_CUE_H
#define BUDDYGUARD_ALERT_CUE_H

#include <stdint.h>

enum bg_alert_cause {
	BG_ALERT_SOS = 1,
	BG_ALERT_FALL,
	BG_ALERT_MISSING,
};

int bg_alert_cue(uint8_t tag, enum bg_alert_cause cause);

#endif
