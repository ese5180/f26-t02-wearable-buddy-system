/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_APP_BLE_H
#define BUDDYGUARD_APP_BLE_H

#include <stdint.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/sys/util.h>
#include "alert_cue.h"

#define BG_APP_SERVICE_UUID BT_UUID_128_ENCODE(0x39c2ae25, 0xc509, 0x4902, 0xbad6, 0xfa7d52cbbb86)

enum bg_app_tag_state { BG_APP_NOT_SEEN, BG_APP_ONLINE, BG_APP_MISSING, BG_APP_RECOVERED, BG_APP_MAINTENANCE };
enum bg_app_gather_result { BG_APP_QUEUED, BG_APP_STARTED, BG_APP_NO_ACK, BG_APP_REJECTED };
enum bg_app_position_status { BG_APP_FIX_WAITING, BG_APP_FIX_FRESH, BG_APP_FIX_STALE,
	BG_APP_FIX_NONE, BG_APP_FIX_NO_REPLY };
enum bg_app_reachability { BG_APP_REACH_WAITING, BG_APP_REACH_REPLY, BG_APP_REACH_NO_REPLY };
enum { BG_APP_ROLL_CALL = 0 };

#if defined(CONFIG_BUDDYGUARD_APP_BLE)
void bg_app_init(void);
void bg_app_poll(void);
uint32_t bg_app_tag_event(uint8_t tag, enum bg_app_tag_state state, int64_t heartbeat_ms);
uint32_t bg_app_alert(uint8_t tag, enum bg_alert_cause cause);
void bg_app_gather_done(uint8_t tag, uint32_t request, enum bg_app_gather_result result);
void bg_app_position(uint8_t tag, int32_t lat_e7, int32_t lon_e7, uint8_t age_s);
void bg_app_position_status(uint8_t tag, uint8_t source, uint32_t related,
			   enum bg_app_position_status status);
void bg_app_reachability(uint8_t tag, uint32_t related, enum bg_app_reachability status);
/* Wi-Fi window result per device: tag 0 = C01 itself. Uses the gather result codes. */
void bg_app_wifi_done(uint8_t tag, uint32_t request, enum bg_app_gather_result result);
#else
static inline void bg_app_init(void) {}
static inline void bg_app_poll(void) {}
static inline uint32_t bg_app_tag_event(uint8_t tag, enum bg_app_tag_state state, int64_t heartbeat_ms)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(state);
	ARG_UNUSED(heartbeat_ms);
	return 0;
}
static inline uint32_t bg_app_alert(uint8_t tag, enum bg_alert_cause cause)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(cause);
	return 0;
}
static inline void bg_app_gather_done(uint8_t tag, uint32_t request, enum bg_app_gather_result result)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(request);
	ARG_UNUSED(result);
}
static inline void bg_app_position(uint8_t tag, int32_t lat_e7, int32_t lon_e7, uint8_t age_s)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(lat_e7);
	ARG_UNUSED(lon_e7);
	ARG_UNUSED(age_s);
}
static inline void bg_app_position_status(uint8_t tag, uint8_t source, uint32_t related,
					enum bg_app_position_status status)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(source);
	ARG_UNUSED(related);
	ARG_UNUSED(status);
}
static inline void bg_app_reachability(uint8_t tag, uint32_t related, enum bg_app_reachability status)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(related);
	ARG_UNUSED(status);
}
static inline void bg_app_wifi_done(uint8_t tag, uint32_t request, enum bg_app_gather_result result)
{
	ARG_UNUSED(tag);
	ARG_UNUSED(request);
	ARG_UNUSED(result);
}
#endif
#endif
