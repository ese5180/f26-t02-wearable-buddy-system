/* SPDX-License-Identifier: Apache-2.0 */
/* Bounded recent-event cache; suppresses repeated reports, not malicious replay. */
#include <zephyr/sys/byteorder.h>
#include "radio_history.h"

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
