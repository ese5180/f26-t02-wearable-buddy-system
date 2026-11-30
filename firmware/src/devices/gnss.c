/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include <string.h>
#include <zephyr/toolchain.h>
#include "gnss.h"

#if defined(CONFIG_BUDDYGUARD_GNSS)
#include <zephyr/kernel.h>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/util.h>

/* The UART interrupt queues complete, checksum-valid NMEA sentences. */
struct bg_l76k_sentence {
	char text[96];
};

static const struct device *const uart = DEVICE_DT_GET(DT_ALIAS(buddyguard_gnss));
K_MSGQ_DEFINE(sentences, sizeof(struct bg_l76k_sentence), 8, 1);
static struct bg_l76k_sentence pending;
static size_t length;
static atomic_t bytes_received;
static atomic_t invalid_sentences;
static atomic_t dropped_sentences;

static bool bg_l76k_checksum_matches(void)
{
	if (length < 10 || pending.text[length - 3] != '*') {
		return false;
	}

	uint8_t high, low, checksum = 0;
	if (char2hex(pending.text[length - 2], &high) ||
	    char2hex(pending.text[length - 1], &low)) {
		return false;
	}
	for (size_t index = 1; index < length - 3; ++index) {
		checksum ^= (uint8_t)pending.text[index];
	}
	return checksum == ((high << 4) | low);
}

static void bg_l76k_receive_byte(uint8_t byte)
{
	/* A new start marker also resynchronizes after a truncated sentence. */
	if (byte == '$') {
		pending.text[0] = '$';
		length = 1;
		return;
	}
	if (length == 0 || byte == '\r') {
		return;
	}
	if (byte == '\n') {
		pending.text[length] = '\0';
		if (!bg_l76k_checksum_matches()) {
			atomic_inc(&invalid_sentences);
		} else if (k_msgq_put(&sentences, &pending, K_NO_WAIT) != 0) {
			atomic_inc(&dropped_sentences);
		}
		length = 0;
		return;
	}
	if (byte < ' ' || byte > '~' || length == sizeof(pending.text) - 1) {
		atomic_inc(&invalid_sentences);
		length = 0;
		return;
	}
	pending.text[length++] = (char)byte;
}

static void bg_l76k_uart_interrupt(const struct device *dev, void *user_data)
{
	ARG_UNUSED(user_data);
	uart_irq_update(dev);
	if (!uart_irq_rx_ready(dev)) {
		return;
	}
	if (uart_err_check(dev) > 0) {
		length = 0;
	}

	uint8_t buffer[32];
	int received;
	do {
		received = uart_fifo_read(dev, buffer, sizeof(buffer));
		if (received > 0) {
			atomic_add(&bytes_received, received);
			for (int index = 0; index < received; ++index) {
				bg_l76k_receive_byte(buffer[index]);
			}
		}
	} while (received == sizeof(buffer));
}

static int bg_l76k_start(void)
{
	if (!device_is_ready(uart)) {
		return -ENODEV;
	}
	int rc = uart_irq_callback_user_data_set(uart, bg_l76k_uart_interrupt, NULL);
	if (rc == 0) {
		uart_irq_rx_enable(uart);
	}
	return rc;
}


/* The GNSS worker owns the current fix and position cache. */

K_MUTEX_DEFINE(status_lock);
K_THREAD_STACK_DEFINE(gnss_stack, 1536);
static struct k_thread gnss_thread;
static int startup_error = -EAGAIN;
static uint32_t valid_sentences;
static int64_t last_sentence_ms = -1;
static int64_t last_fix_ms;
static enum bg_gnss_fix latest_fix;
static int32_t latitude_e7, longitude_e7;
static int64_t position_ms = -1;

/* NMEA ddmm.mmmm / dddmm.mmmm to signed degrees × 10^7. */
static bool bg_gnss_coordinate(const char *field, unsigned digits, const char *direction,
		       int32_t *out)
{
	const char *p = field;
	int32_t degrees = 0;
	for (unsigned i = 0; i < digits; ++i, ++p) {
		if (*p < '0' || *p > '9') {
			return false;
		}
		degrees = degrees * 10 + *p - '0';
	}
	if (p[0] < '0' || p[0] > '5' || p[1] < '0' || p[1] > '9' || p[2] != '.') {
		return false;
	}
	int32_t minutes = ((p[0] - '0') * 10 + p[1] - '0') * 10000000;
	int32_t place = 1000000;
	for (p += 3; *p >= '0' && *p <= '9'; ++p) {
		minutes += (*p - '0') * place;
		place /= 10;
	}
	bool negative = *direction == (digits == 2 ? 'S' : 'W');
	bool positive = *direction == (digits == 2 ? 'N' : 'E');
	if (*p != ',' || direction[1] != ',' || (!negative && !positive)) {
		return false;
	}
	int32_t limit = digits == 2 ? 90 : 180;
	if (degrees > limit || (degrees == limit && minutes)) {
		return false;
	}
	int32_t value = degrees * 10000000 + (minutes + 30) / 60;
	*out = negative ? -value : value;
	return true;
}

static bool bg_gnss_sentence_position(const char *sentence, int32_t *lat, int32_t *lon)
{
	const char *field[6] = {sentence + 7};
	for (unsigned i = 1; i < ARRAY_SIZE(field); ++i) {
		const char *comma = strchr(field[i - 1], ',');
		if (!comma) {
			return false;
		}
		field[i] = comma + 1;
	}
	unsigned base = strncmp(sentence + 3, "GGA,", 4) == 0 ? 1 : 2;
	return bg_gnss_coordinate(field[base], 2, field[base + 1], lat) &&
	       bg_gnss_coordinate(field[base + 2], 3, field[base + 3], lon);
}

/* GGA and RMC each report fix status, even when there is no UTC or position. */
static enum bg_gnss_fix bg_gnss_sentence_fix(const char *sentence)
{
	const bool gga = strncmp(sentence + 3, "GGA,", 4) == 0;
	if (!gga && strncmp(sentence + 3, "RMC,", 4) != 0) {
		return BG_GNSS_FIX_UNKNOWN;
	}

	const char *field = sentence + 7;
	for (unsigned int index = 1; index < (gga ? 6U : 2U); ++index) {
		field = strchr(field, ',');
		if (field == NULL) {
			return BG_GNSS_FIX_UNKNOWN;
		}
		++field;
	}
	if (field[0] == '\0' || (field[1] != ',' && field[1] != '*')) {
		return BG_GNSS_FIX_UNKNOWN;
	}
	if (field[0] == (gga ? '0' : 'V')) {
		return BG_GNSS_NO_FIX;
	}
	if (gga ? (field[0] >= '1' && field[0] <= '5') : field[0] == 'A') {
		return BG_GNSS_FIX_REPORTED;
	}
	return BG_GNSS_FIX_UNKNOWN;
}

static void bg_gnss_worker(void *a, void *b, void *c)
{
	ARG_UNUSED(a);
	ARG_UNUSED(b);
	ARG_UNUSED(c);

	for (;;) {
		struct bg_l76k_sentence sentence;
		if (k_msgq_get(&sentences, &sentence, K_FOREVER) != 0) {
			continue;
		}
		const enum bg_gnss_fix fix = bg_gnss_sentence_fix(sentence.text);
		int32_t lat, lon;
		bool has_position = fix == BG_GNSS_FIX_REPORTED &&
				    bg_gnss_sentence_position(sentence.text, &lat, &lon);
		const int64_t now = k_uptime_get();
		k_mutex_lock(&status_lock, K_FOREVER);
		++valid_sentences;
		last_sentence_ms = now;
		if (fix != BG_GNSS_FIX_UNKNOWN) {
			latest_fix = fix;
			last_fix_ms = now;
		}
		if (has_position) {
			latitude_e7 = lat;
			longitude_e7 = lon;
			position_ms = now;
		}
		k_mutex_unlock(&status_lock);
	}
}

void bg_gnss_start(void)
{
	const int rc = bg_l76k_start();
	k_mutex_lock(&status_lock, K_FOREVER);
	startup_error = rc;
	k_mutex_unlock(&status_lock);
	if (rc == 0) {
		k_thread_create(&gnss_thread, gnss_stack, K_THREAD_STACK_SIZEOF(gnss_stack),
				bg_gnss_worker, NULL, NULL, NULL, K_PRIO_PREEMPT(7), 0, K_NO_WAIT);
	}
}

struct bg_gnss_status bg_gnss_status(void)
{
	k_mutex_lock(&status_lock, K_FOREVER);
	const uint32_t bytes = (uint32_t)atomic_get(&bytes_received);
	const uint32_t invalid = (uint32_t)atomic_get(&invalid_sentences);
	const uint32_t dropped = (uint32_t)atomic_get(&dropped_sentences);
	const int64_t now = k_uptime_get();
	struct bg_gnss_status status = {
		.enabled = true,
		.fix = now - last_fix_ms < BG_GNSS_FIX_STALE_MS ? latest_fix : BG_GNSS_FIX_UNKNOWN,
		.bytes = bytes,
		.valid_sentences = valid_sentences,
		.invalid_sentences = invalid,
		.dropped_sentences = dropped,
		.sentence_age_ms = last_sentence_ms < 0 ? -1 : now - last_sentence_ms,
		.error = startup_error,
	};
	k_mutex_unlock(&status_lock);
	return status;
}

bool bg_gnss_position(int32_t *lat_e7, int32_t *lon_e7, uint8_t *age_s)
{
	k_mutex_lock(&status_lock, K_FOREVER);
	int64_t age_ms = k_uptime_get() - position_ms;
	bool fresh = position_ms >= 0 && age_ms < BG_GNSS_FIX_STALE_MS &&
		     latest_fix == BG_GNSS_FIX_REPORTED;
	if (fresh) {
		*lat_e7 = latitude_e7;
		*lon_e7 = longitude_e7;
		*age_s = age_ms / 1000;
	}
	k_mutex_unlock(&status_lock);
	return fresh;
}
#else
void bg_gnss_start(void) {}

struct bg_gnss_status bg_gnss_status(void)
{
	return (struct bg_gnss_status){.sentence_age_ms = -1};
}
bool bg_gnss_position(int32_t *lat_e7, int32_t *lon_e7, uint8_t *age_s)
{
	ARG_UNUSED(lat_e7);
	ARG_UNUSED(lon_e7);
	ARG_UNUSED(age_s);
	return false;
}
#endif

const char *bg_gnss_fix_name(enum bg_gnss_fix fix)
{
	switch (fix) {
	case BG_GNSS_NO_FIX:
		return "NO_FIX";
	case BG_GNSS_FIX_REPORTED:
		return "FIX_REPORTED";
	default:
		return "UNKNOWN";
	}
}
