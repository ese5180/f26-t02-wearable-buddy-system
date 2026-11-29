/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdint.h>
#if defined(CONFIG_BUDDYGUARD_WIFI)
void bg_wifi_start(void);
/* Allow Wi-Fi (upload + Memfault OTA) for `seconds` regardless of mode; 0 ends the window.
 * RAM only: a reboot or the deadline returns the board to its saved mode. */
void bg_wifi_base_window(uint32_t seconds);
#else
static inline void bg_wifi_start(void) {}
static inline void bg_wifi_base_window(uint32_t seconds) { (void)seconds; }
#endif
