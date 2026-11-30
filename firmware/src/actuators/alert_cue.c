/* SPDX-License-Identifier: Apache-2.0 */
#include <errno.h>
#include "alert_cue.h"

#if defined(CONFIG_BUDDYGUARD_COUNSELOR) && defined(CONFIG_BUDDYGUARD_HAPTICS)
#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include "haptics.h"

LOG_MODULE_REGISTER(bg_alert_cue, LOG_LEVEL_INF);

struct cue { uint8_t tag; enum bg_alert_cause cause; };
K_MSGQ_DEFINE(urgent_cues, sizeof(struct cue), 12, 1);
K_MSGQ_DEFINE(missing_cues, sizeof(struct cue), 6, 1);
K_SEM_DEFINE(ready, 0, 18);

int bg_alert_cue(uint8_t tag, enum bg_alert_cause cause)
{
	struct cue cue = {.tag = tag, .cause = cause};
	struct k_msgq *queue = cause == BG_ALERT_MISSING ? &missing_cues : &urgent_cues;
	int rc = k_msgq_put(queue, &cue, K_NO_WAIT);
	if (rc == 0) {
		k_sem_give(&ready);
	} else {
		LOG_ERR("Alert vibration queue full tag=T%02u cause=%u", tag, cause);
	}
	return rc;
}

static void bg_alert_cue_worker(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		struct cue cue;
		k_sem_take(&ready, K_FOREVER);
		if (k_msgq_get(&urgent_cues, &cue, K_NO_WAIT) != 0 &&
		    k_msgq_get(&missing_cues, &cue, K_NO_WAIT) != 0) {
			continue;
		}
		int rc;
		while ((rc = bg_haptics_play()) == -EBUSY) {
			k_sleep(K_MSEC(100));
		}
		if (rc == 0) {
			LOG_INF("Alert vibration started tag=T%02u cause=%u", cue.tag, cue.cause);
			/* Select the next cue after this effect, so urgent alerts pass queued Missing cues. */
			k_sleep(K_SECONDS(1));
		} else {
			LOG_ERR("Alert vibration failed tag=T%02u cause=%u rc=%d", cue.tag, cue.cause, rc);
		}
	}
}

K_THREAD_DEFINE(bg_alert_cue_thread, 2048, bg_alert_cue_worker, NULL, NULL, NULL, 7, 0, 0);

#else
int bg_alert_cue(uint8_t tag, enum bg_alert_cause cause)
{
	(void)tag;
	(void)cause;
	return -ENOTSUP;
}
#endif
