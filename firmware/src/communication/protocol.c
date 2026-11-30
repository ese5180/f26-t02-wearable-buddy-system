/* SPDX-License-Identifier: Apache-2.0 */
/* Hardware-independent packet encoding, retries and duplicate detection. */
#include <string.h>
#include <zephyr/sys/byteorder.h>
#include "protocol.h"
void bg_presence_encode(uint8_t out[BG_PRESENCE_SIZE], uint8_t tag,
						uint16_t sequence, uint8_t flags, uint8_t role)
{
	const uint8_t frame[] = {0xff, 0xff, 1, tag, (uint8_t)sequence,
		(uint8_t)(sequence >> 8), flags, role};
	memcpy(out, frame, sizeof(frame));
}

bool bg_presence_decode(const uint8_t *data, size_t size, struct bg_presence_frame *out)
{
	if (!data || !out || size != BG_PRESENCE_SIZE || data[0] != 0xff ||
		data[1] != 0xff || data[2] != 1 || data[7] != 1 ||
		data[3] == 0 || data[3] > BG_MAX_TAGS || (data[6] & ~3)) {
		return false;
	}
	*out = (struct bg_presence_frame) {.tag = data[3], .flags = data[6],
		.sequence = (uint16_t)(data[4] | ((uint16_t)data[5] << 8))};
	return true;
}

void bg_radio_frame_encode(uint8_t out[BG_RADIO_FRAME_SIZE], uint8_t type,
						  uint8_t tag, uint16_t sequence)
{
	/* Default motion/clasp UNKNOWN; link fills fresh optional motion. Battery unavailable. */
	const uint8_t frame[] = {'B', 'G', 1, type, tag, 0, (uint8_t)sequence,
		(uint8_t)(sequence >> 8), 0, 0, 0xff, 0xff};
	memcpy(out, frame, sizeof(frame));
}

bool bg_radio_frame_valid(const uint8_t *data, size_t size)
{
	return data && size == BG_RADIO_FRAME_SIZE && data[0] == 'B' &&
		data[1] == 'G' && data[2] == 1 &&
		((data[3] >= BG_RADIO_STATUS && data[3] <= BG_RADIO_GATHER) ||
		 data[3] == BG_RADIO_LOCATE || data[3] == BG_RADIO_POSSIBLE_FALL ||
		 (data[3] == BG_RADIO_WIFI_WINDOW && data[9] >= 1 &&
		  data[9] <= BG_WIFI_WINDOW_MAX_MIN)) &&
		data[4] > 0 && data[4] <= BG_MAX_TAGS;
}

/* Position packets share all bytes before the optional incident session. */
static void bg_wire_encode_position(uint8_t *out, uint8_t type, const struct bg_position_frame *p)
{
	const uint8_t header[] = {'B', 'G', 1, type, p->tag, p->age_s};

	memcpy(out, header, sizeof(header));
	sys_put_le16(p->sequence, out + 6);
	sys_put_le32((uint32_t)p->latitude_e7, out + 8);
	sys_put_le32((uint32_t)p->longitude_e7, out + 12);
}

static bool bg_wire_decode_position(const uint8_t *data, size_t size, uint8_t type,
				   size_t expected_size, struct bg_position_frame *p)
{
	if (!data || !p || size != expected_size || data[0] != 'B' || data[1] != 'G' ||
	    data[2] != 1 || data[3] != type || data[4] == 0 || data[4] > BG_MAX_TAGS) {
		return false;
	}
	int32_t lat = (int32_t)sys_get_le32(data + 8);
	int32_t lon = (int32_t)sys_get_le32(data + 12);
	if (lat < -900000000 || lat > 900000000 || lon < -1800000000 || lon > 1800000000) {
		return false;
	}
	*p = (struct bg_position_frame){
		.latitude_e7 = lat, .longitude_e7 = lon, .sequence = sys_get_le16(data + 6),
		.tag = data[4], .age_s = data[5],
	};
	return true;
}

void bg_position_encode(uint8_t out[BG_POSITION_FRAME_SIZE], const struct bg_position_frame *position)
{
	bg_wire_encode_position(out, BG_RADIO_POSITION, position);
}

bool bg_position_decode(const uint8_t *data, size_t size, struct bg_position_frame *position)
{
	return bg_wire_decode_position(data, size, BG_RADIO_POSITION, BG_POSITION_FRAME_SIZE, position);
}

void bg_incident_position_encode(uint8_t out[BG_INCIDENT_POSITION_FRAME_SIZE],
	const struct bg_position_frame *position)
{
	bg_wire_encode_position(out, BG_RADIO_INCIDENT_POSITION, position);
	sys_put_le16(position->session, out + BG_POSITION_FRAME_SIZE);
}

bool bg_incident_position_decode(const uint8_t *data, size_t size, struct bg_position_frame *position)
{
	if (!bg_wire_decode_position(data, size, BG_RADIO_INCIDENT_POSITION,
				     BG_INCIDENT_POSITION_FRAME_SIZE, position)) {
		return false;
	}
	position->session = sys_get_le16(data + BG_POSITION_FRAME_SIZE);
	return true;
}

/* In-flight LoRa exchange */
void bg_radio_exchange_start(struct bg_radio_exchange *e,
	const uint8_t frame[BG_RADIO_FRAME_SIZE], uint32_t now,
	uint32_t timeout, uint32_t backoff)
{
	*e = (struct bg_radio_exchange) {
		.active = true, .deadline_ms = now,
		.timeout_ms = timeout, .backoff_ms = backoff,
	};
	memcpy(e->frame, frame, sizeof(e->frame));
}

enum bg_radio_exchange_action bg_radio_exchange_next(struct bg_radio_exchange *e,
	uint32_t now)
{
	/* Subtract before casting so a uint32_t clock wrap preserves short deadlines. */
	if (!e->active || (int32_t)(now - e->deadline_ms) < 0) {
		return BG_EXCHANGE_WAIT;
	}
	if (e->awaiting) {
		if (e->attempts >= 3) {
			e->active = false;
			return BG_EXCHANGE_EXHAUSTED;
		}
		e->awaiting = false;
		e->deadline_ms = now + e->backoff_ms;
		return BG_EXCHANGE_WAIT;
	}
	return BG_EXCHANGE_SEND;
}

void bg_radio_exchange_sent(struct bg_radio_exchange *e, uint32_t now)
{
	++e->attempts;
	e->awaiting = true;
	e->deadline_ms = now + e->timeout_ms;
}

bool bg_radio_exchange_accept(struct bg_radio_exchange *e,
	const uint8_t *frame, size_t size)
{
	if (!e->active || !e->attempts || e->frame[3] == BG_RADIO_LOCATE ||
		!bg_radio_frame_valid(frame, size) ||
		frame[4] != e->frame[4] || frame[6] != e->frame[6] ||
		frame[7] != e->frame[7]) {
		return false;
	}
	uint8_t expected = e->frame[3] == BG_RADIO_QUERY ? BG_RADIO_REPLY : BG_RADIO_ACK;
	if (frame[3] != expected) {
		return false;
	}
	/* GATHER and POSSIBLE_FALL require a typed ACK. Preserve legacy support for
	 * pre-existing packets whose older peers may use an untyped ACK. */
	if (expected == BG_RADIO_ACK && frame[5] != e->frame[3] &&
		(frame[5] != 0 || e->frame[3] == BG_RADIO_GATHER || e->frame[3] == BG_RADIO_POSSIBLE_FALL ||
		 e->frame[3] == BG_RADIO_WIFI_WINDOW)) {
		return false;
	}
	if (bg_radio_is_alert(e->frame[3]) && sys_get_le16(frame + 10) != sys_get_le16(e->frame + 10)) {
		return false;
	}
	e->active = false;
	return true;
}

bool bg_radio_exchange_accept_position(struct bg_radio_exchange *e,
	const struct bg_position_frame *position)
{
	if (!e->active || !e->attempts || e->frame[3] != BG_RADIO_LOCATE ||
	    e->frame[4] != position->tag || sys_get_le16(e->frame + 6) != position->sequence) {
		return false;
	}
	e->active = false;
	return true;
}

/* Recent received frames */
static uint16_t bg_radio_history_alert_session(const uint8_t *frame)
{
	return bg_radio_is_alert(frame[3]) ? sys_get_le16(frame + 10) : 0;
}

bool bg_radio_history_contains(const struct bg_radio_history *h,
	const uint8_t frame[BG_RADIO_FRAME_SIZE])
{
	uint16_t seq = (uint16_t)(frame[6] | ((uint16_t)frame[7] << 8));
	for (unsigned i = 0; i < BG_RADIO_HISTORY_SIZE; ++i) {
		if (h->entries[i].valid && h->entries[i].tag == frame[4] &&
			h->entries[i].type == frame[3] && h->entries[i].sequence == seq &&
			h->entries[i].session == bg_radio_history_alert_session(frame)) {
			return true;
		}
	}
	return false;
}

void bg_radio_history_record(struct bg_radio_history *h,
	const uint8_t frame[BG_RADIO_FRAME_SIZE])
{
	h->entries[h->next].tag = frame[4];
	h->entries[h->next].type = frame[3];
	h->entries[h->next].sequence = (uint16_t)(frame[6] | ((uint16_t)frame[7] << 8));
	h->entries[h->next].session = bg_radio_history_alert_session(frame);
	h->entries[h->next].valid = true;
	h->next = (h->next + 1) % BG_RADIO_HISTORY_SIZE;
}

bool bg_radio_history_seen(struct bg_radio_history *h,
	const uint8_t frame[BG_RADIO_FRAME_SIZE])
{
	if (bg_radio_history_contains(h, frame)) {
		return true;
	}
	bg_radio_history_record(h, frame);
	return false;
}
