# BuddyGuard Web client

`index.html` is the counselor's view, on a computer or an Android phone. It connects to `BG-C01` over Web Bluetooth, shows each tag's state and last GPS fix on a map, raises a full-screen alarm for SOS and Possible Fall, and sends roll call, gather and alert-handling commands. The wire format is in [WEB_ROLL_CALL.md](../docs/WEB_ROLL_CALL.md).

Version: `web 1.7 · 2026-11-30` (shown next to the page title). The page is English only from 1.6; 1.7 keeps the map's +/- buttons from floating over the header when you scroll. Tested in the browser test suite against a mock C01; 1.5 was tested against C01 `1.6.22` and T02 `1.6.22`.

## Run

Web Bluetooth and the phone's location need Chrome on a secure origin: `https://…` or `http://localhost`. Opening the file directly (`file://`) or using Safari / iPhone does not work.

**Phone (Android Chrome, e.g. Pixel).** Open `https://yunzhedeng.github.io/buddyguard-web/` (GitHub Pages copy of the five files in this folder; the course organization does not let students turn on Pages for this repository). Chrome's menu → **Add to Home screen** opens it full screen.

**Computer.**

```sh
cd web
python3 -m http.server 8001 --bind 127.0.0.1
# open http://127.0.0.1:8001/ in Chrome
```

1. Click **Connect C01**, pick `BG-C01`, accept the pairing prompt.
2. Wait for **Connected**. The page logs each step: ① GATT connect → ② services → ③ characteristics → ④ encrypted Event subscription → ⑤ SYNC → ⑥ SYNC_DONE.
3. Roll call and gather unlock only after SYNC_DONE.

C01 accepts one central at a time. Close other tabs, phones or nRF Connect sessions first.

### Offline (no Internet at camp)

Tag positions travel tag → LoRa → C01 → Bluetooth, so the field link never needs the Internet. `sw.js` (a service worker) keeps the page, Leaflet and every map tile already viewed on the device:

1. With Internet, open the page once and pan/zoom over the area you will use. The map note shows `N tiles cached`.
2. In the field (airplane mode with Bluetooth and location on is fine) the page, the cached map, C01 and the tags keep working. Tiles never viewed stay grey; with no Leaflet at all the page falls back to a plain canvas with relative positions.

### Counselor position

**📍 My location** uses the phone's own GPS (Geolocation API), so C01 needs no GPS module. A phone GPS works without data; the first fix outdoors can take about a minute. The map shows the counselor as a green dot with an accuracy circle, each tag row shows `120 m away · to your northeast`, and alarms add the same line plus a dashed line from the counselor to the tag. A laptop has no GPS and cannot locate itself offline.

## What it does

| Area | Behavior |
| --- | --- |
| Session | Discovers Service/Control/Event, subscribes to Event (encrypted), writes SYNC with the last boot/event IDs and waits for kind 4 before enabling controls. |
| Recovery | An unexpected disconnect raises a notification and a red bar, drops the old characteristic listeners and retries (1, 2, 4, 8, 15, 30 s), repeating discovery, subscription and SYNC with the saved cursor. Chrome on macOS forgets the device a few minutes after its last scan and then fails at once with `no longer in range`; the page stops retrying and **Reconnect C01** opens the chooser so one pick restores the session. A failed subscription disconnects at once so C01 resumes advertising, and shows the bond-reset steps. |
| History | Replayed history is deduplicated by `boot:event`. SYNC_DONE 1 (gap) or 2 (C01 restarted) shows a banner. |
| Tags | TAG_STATE snapshots every 5 s: not seen, online, Missing, recovered, maintenance. Missing also shows LoRa reachability (kind 8) and the Missing position status (kind 7, source 3). |
| Alerts | SOS (kind 2) and Possible Fall (kind 6) raise a full-screen alarm, siren, title flash and system notification. Missing gives a notification and a short beep. Sync replays are marked "received after reconnect". |
| Alert lifecycle | **Got it** sends op 4 SEEN; **Resolved** sends op 5 RESOLVED, both with the alert's event ID and boot ID. Kind 9 from C01 marks the alert seen/resolved on every client. |
| Location | TAG_POSITION (kind 5) updates the map marker, trail and fix age. POSITION_STATUS (kind 7) shows waiting, fresh, stale, no fix or no reply for roll call and each alert. |
| Roll call | `01 03 00 00` + new request ID. Each tag row shows replied / no reply / waiting. |
| Gather | `01 02 <tag> 00` + new request ID. Shows queued, started, no ACK or rejected. |
| Base OTA mode | `01 06 00 00` + request ID + minutes. C01 and every enrolled tag open Wi-Fi for 10/30/60 minutes to upload diagnostics and take Memfault OTA, then return to BLE + LoRa. The page shows each board's result (kind 10) and then disconnects on purpose, because C01 skips HTTPS while a BLE client is connected. See [WEB_ROLL_CALL.md](../docs/WEB_ROLL_CALL.md#base-ota-mode-1622). |
| Counselor position | **📍 My location** watches the phone's GPS; distance and direction to each tag and to an alarm. Starts by itself once location permission is granted. |
| Phone | Below 700 px wide the secondary buttons fold under **⋯ More**, the map takes 56% of the screen, and the screen stays on while connected (Wake Lock). |
| Offline | Service worker `sw.js`: page and Leaflet network-first with cache fallback; map tiles cache-first (up to 4000). |
| Testing | **Demo data** replays example frames. **Simulate fall** or the **F** key injects a local fall + position without touching C01. |

## Pairing recovery

If subscription fails with `GATT operation failed for unknown reason`, the Mac and C01 disagree on the bond:

1. C01 USB console: `bg_ble disconnect`, then `bg_ble forget all` and wait for `ble forget result=0`.
2. macOS Bluetooth settings: forget `BG-C01` if it is listed.
3. Wait a few seconds, then click **Connect C01** again and accept pairing.

## Tests

[tests/web/test_web_ble.py](../tests/web/test_web_ble.py) drives the page in headless Chromium with a mocked C01 that validates Control frames like `app_ble.c`. It covers SYNC gating, roll call, gather, SOS and fall alarms, op 4/5 with kind 9, maintenance, kind 7/8 display, automatic reconnect with the saved cursor, the gap banner, subscription-failure disconnect and the offline map fallback.

```sh
pip install playwright && python -m playwright install chromium
python3 tests/web/test_web_ble.py
```

Live results with the boards are recorded in [VALIDATION.md](../docs/VALIDATION.md).

## Privacy

Positions stay in the browser tab; nothing is uploaded. Map tiles come from OpenStreetMap and Leaflet from unpkg; without network the page draws positions on a plain canvas. Use test coordinates when sharing logs or screenshots.
