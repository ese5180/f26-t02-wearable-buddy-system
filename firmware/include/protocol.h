/* SPDX-License-Identifier: Apache-2.0 */
#ifndef BUDDYGUARD_PROTOCOL_H
#define BUDDYGUARD_PROTOCOL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Byte-level format shared by BLE presence and LoRa. */
enum { BG_PRESENCE_SIZE = 8, BG_RADIO_FRAME_SIZE = 12, BG_POSITION_FRAME_SIZE = 16,
	BG_INCIDENT_POSITION_FRAME_SIZE = 18, BG_MAX_TAGS = 3 };
enum bg_radio_type {
	BG_RADIO_STATUS = 1, BG_RADIO_ACK, BG_RADIO_SOS, BG_RADIO_QUERY, BG_RADIO_REPLY,
	BG_RADIO_GATHER, BG_RADIO_POSITION, BG_RADIO_LOCATE,
	BG_RADIO_POSSIBLE_FALL = 9, BG_RADIO_INCIDENT_POSITION,
	/* C01 -> tag: allow Wi-Fi (Memfault upload/OTA) for frame[9] minutes. Typed ACK. */
	BG_RADIO_WIFI_WINDOW,
};
enum { BG_WIFI_WINDOW_MAX_MIN = 60 };
enum { BG_POSITION_NO_FIX = UINT8_MAX };
struct bg_position_frame {
	int32_t latitude_e7, longitude_e7;
	uint16_t sequence, session;
	uint8_t tag, age_s;
};
void bg_position_encode(uint8_t out[BG_POSITION_FRAME_SIZE], const struct bg_position_frame *position);
bool bg_position_decode(const uint8_t *data, size_t size, struct bg_position_frame *position);
void bg_incident_position_encode(uint8_t out[BG_INCIDENT_POSITION_FRAME_SIZE],
	const struct bg_position_frame *position);
bool bg_incident_position_decode(const uint8_t *data, size_t size, struct bg_position_frame *position);

static inline bool bg_radio_is_alert(uint8_t type)
{
	return type == BG_RADIO_SOS || type == BG_RADIO_POSSIBLE_FALL;
}

struct bg_presence_frame { uint8_t tag, flags; uint16_t sequence; };
void bg_presence_encode(uint8_t out[BG_PRESENCE_SIZE], uint8_t tag,
						uint16_t sequence, uint8_t flags, uint8_t role);
/* Roster accepts only laboratory tag IDs 1..3, role TAG, and defined flags. */
bool bg_presence_decode(const uint8_t *data, size_t size, struct bg_presence_frame *out);
void bg_radio_frame_encode(uint8_t out[BG_RADIO_FRAME_SIZE], uint8_t type,
						  uint8_t tag, uint16_t sequence);
bool bg_radio_frame_valid(const uint8_t *data, size_t size);

/* In-flight exchange */
enum bg_radio_exchange_action {
	BG_EXCHANGE_WAIT, BG_EXCHANGE_SEND, BG_EXCHANGE_EXHAUSTED,
};
/* Pure retry state: no hardware, logging, sleeping or Zephyr dependencies.
 * One in-flight transaction; callers continue dispatching RX while it waits.
 * All durations must be below INT32_MAX ms for wrap-safe comparisons.
 */
struct bg_radio_exchange {
	uint8_t frame[BG_RADIO_FRAME_SIZE];
	uint32_t deadline_ms, timeout_ms, backoff_ms;
	uint8_t attempts;
	bool active, awaiting;
};
void bg_radio_exchange_start(struct bg_radio_exchange *exchange,
	const uint8_t frame[BG_RADIO_FRAME_SIZE], uint32_t now_ms,
	uint32_t timeout_ms, uint32_t backoff_ms);
enum bg_radio_exchange_action bg_radio_exchange_next(
	struct bg_radio_exchange *exchange, uint32_t now_ms);
/* Call after each send attempt, including a driver failure; retries are bounded. */
void bg_radio_exchange_sent(struct bg_radio_exchange *exchange, uint32_t now_ms);
bool bg_radio_exchange_accept(struct bg_radio_exchange *exchange,
	const uint8_t *frame, size_t size);
bool bg_radio_exchange_accept_position(struct bg_radio_exchange *exchange,
	const struct bg_position_frame *position);

/* Recent-frame history */
enum { BG_RADIO_HISTORY_SIZE = 16 };
struct bg_radio_history {
	struct { uint16_t sequence, session; uint8_t type, tag; bool valid; } entries[BG_RADIO_HISTORY_SIZE];
	uint8_t next;
};
/* Validated business frames only. True means already reported; ACK it again.
 * Bounded recent history is duplicate suppression, NOT replay protection.
 */
bool bg_radio_history_seen(struct bg_radio_history *history,
	const uint8_t frame[BG_RADIO_FRAME_SIZE]);
bool bg_radio_history_contains(const struct bg_radio_history *history,
	const uint8_t frame[BG_RADIO_FRAME_SIZE]);
void bg_radio_history_record(struct bg_radio_history *history,
	const uint8_t frame[BG_RADIO_FRAME_SIZE]);
#endif
