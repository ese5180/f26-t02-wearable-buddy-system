/* SPDX-License-Identifier: Apache-2.0 */
#include <zephyr/input/input.h>
#include <zephyr/logging/log.h>
#include <zephyr/sys/util.h>
#include "fall_alert.h"
#include "radio_link.h"
#include "roster.h"
#include "wire.h"

LOG_MODULE_REGISTER(bg_user_button, LOG_LEVEL_INF);

static bool prompt_press;

static void bg_user_button_on_press(struct input_event *event, void *user_data)
{
	ARG_UNUSED(user_data);
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR) && event->type == INPUT_EV_KEY &&
	    event->code == INPUT_BTN_0 && event->value) {
		/* Retain this press's purpose when the derived long-press event arrives. */
		prompt_press = bg_fall_alert_cancel();
	}
}

INPUT_CALLBACK_DEFINE(DEVICE_DT_GET(DT_NODELABEL(wio_keys)), bg_user_button_on_press, NULL);

static void bg_user_button_on_long_press(struct input_event *event, void *user_data)
{
	ARG_UNUSED(user_data);
	if (event->type != INPUT_EV_KEY || event->code != INPUT_BTN_1 || !event->value) {
		return;
	}
	if (!IS_ENABLED(CONFIG_BUDDYGUARD_COUNSELOR)) {
		if (prompt_press) {
			return;
		}
		const int rc = bg_radio_sos();
		LOG_INF("USER SOS queue result=%d", rc);
		return;
	}

	/* Send a unicast command to each tag seen this session, including tags
	 * whose recent BLE heartbeats are missing but may still hear LoRa. */
	const uint32_t registered = bg_roster_known_mask();
	if (registered == 0) {
		LOG_INF("USER GATHER skipped: no tags registered this session");
		return;
	}
	for (uint8_t tag = 1; tag <= BG_MAX_TAGS; ++tag) {
		if (registered & BIT(tag)) {
			const int rc = bg_radio_gather(tag);
			LOG_INF("USER GATHER queue T%02u result=%d", tag, rc);
		}
	}
}

INPUT_CALLBACK_DEFINE(DEVICE_DT_GET(DT_NODELABEL(wio_longpress)), bg_user_button_on_long_press, NULL);
