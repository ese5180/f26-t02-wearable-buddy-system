/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdbool.h>
#if defined(CONFIG_BUDDYGUARD_FLEET)
void bg_fleet_poll(void);
/* True while a computer or powered hub is enumerating the USB port (base dock). */
bool bg_fleet_usb_host_active(void);
#else
static inline void bg_fleet_poll(void) {}
static inline bool bg_fleet_usb_host_active(void) { return false; }
#endif
