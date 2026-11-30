/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_BLE_PRESENCE_H
#define BUDDYGUARD_BLE_PRESENCE_H
#include <stdbool.h>
#include <stdint.h>
/* Init, tick and status run in main/shell context. Callbacks stay internal. */
struct bg_presence_status {
	uint16_t sequence;
	bool advertising, connected, maintenance, heartbeat;
};
int bg_presence_init(void);
int bg_presence_tick(void);
/* Admission deadline, not forced disconnection. */
void bg_presence_maintenance(unsigned seconds);
void bg_presence_heartbeat(bool enabled);
struct bg_presence_status bg_presence_status(void);

/* Start scanner once, poll from main; tag builds are no-ops. */
int bg_roster_start(void);
void bg_roster_poll(void);
uint32_t bg_roster_missing_count(void);
/* Bit N is set after the first valid heartbeat from tag N this boot. */
uint32_t bg_roster_known_mask(void);
/* Timestamp in uptime milliseconds, or -1 before the first heartbeat. */
int64_t bg_roster_last_seen(uint8_t tag);
#endif
