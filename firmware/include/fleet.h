/* SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#if defined(CONFIG_BUDDYGUARD_FLEET)
void bg_fleet_poll(void);
/* True while a computer or powered hub is enumerating the USB port (base dock). */
bool bg_fleet_usb_host_active(void);
#else
static inline void bg_fleet_poll(void) {}
static inline bool bg_fleet_usb_host_active(void) { return false; }
#endif

#if defined(CONFIG_BUDDYGUARD_WIFI)
void bg_wifi_start(void);
/* Allow Wi-Fi (upload + Memfault OTA) for `seconds` regardless of mode; 0 ends the window.
 * RAM only: a reboot or the deadline returns the board to its saved mode. */
void bg_wifi_base_window(uint32_t seconds);
#else
static inline void bg_wifi_start(void) {}
static inline void bg_wifi_base_window(uint32_t seconds) { (void)seconds; }
#endif
