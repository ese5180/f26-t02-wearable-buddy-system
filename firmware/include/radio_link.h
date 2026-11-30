#ifndef BUDDYGUARD_RADIO_LINK_H
#define BUDDYGUARD_RADIO_LINK_H
#include <stdint.h>
/* Init after watchdog. Requests are queued; delivery is reported by the worker.
 * 看门狗启动后初始化；命令先排队，送达结果由无线线程报告。 */
int bg_radio_init(void);
int bg_radio_sos(void);
int bg_radio_possible_fall(void);
/* Before a watchdog reset: persist SOS/fall alerts that never finished (resent at boot). */
void bg_radio_save_unsent_alerts(void);
int bg_radio_query(uint8_t tag);
int bg_radio_find_missing(uint8_t tag, uint32_t alert_id);
int bg_radio_gather(uint8_t tag);
int bg_radio_gather_for_app(uint8_t tag, uint32_t request);
int bg_radio_locate_group(void);
int bg_radio_locate_group_for_app(uint32_t request);
/* C01: ask every known tag to allow Wi-Fi for `minutes`. Returns the queued tag mask (BIT(tag)) or <0. */
int bg_radio_wifi_window_for_app(uint8_t minutes, uint32_t request);
/* Approximate monotonic counters since boot, copied atomically per field. */
struct bg_radio_stats {
	uint32_t tx_attempts, tx_completed, tx_exhausted;
	uint32_t rx_valid, rx_interleaved, rx_duplicates;
	uint32_t queries_received, replies_received, queue_drops;
};
struct bg_radio_stats bg_radio_get_stats(void);
#endif
