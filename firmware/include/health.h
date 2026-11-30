/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_HEALTH_H
#define BUDDYGUARD_HEALTH_H
#include <stdbool.h>
#include <stdint.h>
/* Main-thread boot checks and trial confirmation; call begin after services start. */
int bg_health_watchdog_start(void);
int bg_health_check_slots(void);
void bg_health_begin(void);
/* Failed cycles reset the healthy window and deliberately do not feed WDT. */
void bg_health_cycle(bool healthy, bool allow_confirmation);

/* Thread liveness: each supervised loop calls bg_live_kick() every iteration. The
 * main loop (which alone feeds the hardware watchdog) stops feeding it when an
 * armed thread has not kicked for CONFIG_BUDDYGUARD_STALL_SECONDS, so a blocked
 * LoRa/IMU thread or system work queue resets the MCU without anyone pressing RESET.
 */
enum bg_live_id { BG_LIVE_LORA, BG_LIVE_IMU, BG_LIVE_SYSWQ, BG_LIVE_COUNT };

void bg_live_start(void);             /* arms the system work queue probe */
void bg_live_kick(enum bg_live_id id); /* first kick arms supervision of that thread */
int bg_live_stalled(void);             /* stalled id, or -1 */
void bg_live_trip(int id);             /* log, mark reboot reason, save unsent alerts, reboot */
bool bg_live_tripped(void);            /* latched: main must never feed the watchdog again */
int64_t bg_live_age_ms(enum bg_live_id id); /* -1 while not armed */
int64_t bg_live_limit_ms(int id);
const char *bg_live_name(int id);
/* Test hook: make the LoRa loop block forever, as the Zephyr driver can. */
void bg_live_hang_lora(void);
bool bg_live_lora_hang_requested(void);
#endif
