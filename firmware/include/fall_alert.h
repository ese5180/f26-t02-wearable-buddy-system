/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_FALL_ALERT_H
#define BUDDYGUARD_FALL_ALERT_H

#include <stdbool.h>

int bg_fall_alert_start(void);
/* A press that starts during the countdown is reserved until it is released. */
bool bg_fall_alert_cancel(void);
bool bg_fall_alert_pending(void);

#endif
