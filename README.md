# BuddyGuard

**Team 02 · Jet2Holiday** · <https://github.com/ese5180/f26-t02-wearable-buddy-system>

| Team member | Email |
| --- | --- |
| Siwei Lei | <laialex@engineering.upenn.edu> |
| Rico Zhuang | <zzhuan13@engineering.upenn.edu> |
| Yunzhe Deng | <deng1@engineering.upenn.edu> |
| Yubin Guan | <guan1@engineering.upenn.edu> |

**Final report website (3.13):** <https://ese5180.github.io/f26-t02-wearable-buddy-system/>, served from the `gh-pages` branch. The counselor web client is at [/app/](https://ese5180.github.io/f26-t02-wearable-buddy-system/app/).

BuddyGuard helps camp counselors notice when a camper falls behind, presses for help or may have fallen. Campers wear a screen-free wrist tag. The counselor carries a small gateway (C01) and sees every tag on a phone web page. Nothing in the field needs cellular or Wi-Fi. [Concept, users and rental model](docs/CONCEPT.md)

## What we built

**Hardware.** Every board is a Seeed XIAO ESP32-S3 with a Wio-SX1262 LoRa radio. Tags add an LSM6DSO IMU, an L76K GPS, a DRV2605L haptic driver with a vibration motor, a USER button and a LiPo battery. C01 has the same radio, GPS and motor.

**Firmware.** One Zephyr application with two roles (tag, counselor), booted by MCUboot. Only images signed with the Team 2 ECDSA P-256 key boot.

**How the pieces talk.**

- **BLE presence.** Tags advertise a heartbeat. C01 marks a tag Missing when it stops (limit 11 s).
- **LoRa P2P (915 MHz).** Tags send a status frame every 10 s. SOS, Possible Fall, roll call, gather and position replies are acknowledged and retried up to 3 times, with duplicate suppression.
- **BLE to the web page.** C01 talks to the counselor's phone over an encrypted, bonded link.
- **Wi-Fi at base only.** Boards reach Memfault over HTTPS for diagnostics and signed OTA when docked on USB or when the counselor presses **Base OTA mode**.

**Features.**

- **SOS.** Long press on the tag. The alert goes to C01, C01 vibrates, and the web page raises a full-screen alarm with the tag's last position.
- **Fall detection.** The IMU runs at 104 Hz. A possible fall needs an impact of at least 2.5 g, plus free fall or fast rotation, then about 2 s of stillness after the last impact. The tag then vibrates for 10 s so the camper can cancel with the button. If not cancelled, it sends the alert and its position.
- **Missing.** When BLE heartbeats stop, C01 checks over LoRa whether the tag still answers and asks for its position. It reports Recovered when the heartbeat returns.
- **Roll call and gather.** Roll call asks every tag for one GPS position. Gather makes one tag vibrate.
- **Web client.** [yunzhedeng.github.io/buddyguard-web](https://yunzhedeng.github.io/buddyguard-web/) runs in Android Chrome. It shows a map, alarms, roll call, gather, the counselor's own GPS and base OTA mode. It works offline once opened.
- **Fleet (Memfault).** Version, metrics, reboot reasons and coredumps upload at base. One release holds an image per board, and activation by cohort decides who updates.
- **Self-recovery.** A watchdog reboots the MCU if the LoRa, IMU or system threads stall. The firmware recovers a stuck I²C bus and keeps unsent alerts across the reset.

## Demo versions

| Item | Version |
| --- | --- |
| C01, T01, T02 firmware | `1.6.27` (T01 updated from `1.6.23` by Memfault Wi-Fi OTA on 2026-11-30) |
| Web client | `web 1.7` (English) |
| OTA demo build | `1.6.28`: signed images for C01, T01 and T02, not yet released. Its one change: the fall decision waits 1 s longer for a bouncing landing. |

## Demo flow

1. Open the web page on the phone and press **Connect C01**. The tags show **Online**.
2. **SOS.** Long-press USER on a tag. C01 vibrates and the page shows the alarm. **Got it** and **Resolved** are sent back to C01.
3. **Fall.** Drop the tag, or press **Simulate fall (F)** on the page. The tag vibrates for 10 s; press USER to cancel, or wait for the alarm and position.
4. **Missing.** Switch a tag off. It turns Missing within 11 s, C01 queries it over LoRa, and it shows Recovered when it is back on.
5. **Roll call and gather** from the page.
6. **OTA.** Create Memfault release `1.6.28` with the three signed images and activate it, then press **Base OTA mode**. The boards download over Wi-Fi, verify the signature, reboot and report `1.6.28`.

## Tests completed

| Date | What was tested | Result |
| --- | --- | --- |
| 2026-11-30 | Memfault Wi-Fi OTA on T01 over AirPennNet-Device | `1.6.23` → `1.6.27` downloaded, signature-checked, rebooted and confirmed; Memfault shows "On Target Version" |
| 2026-11-29 | Memfault Wi-Fi OTA on C01, one release for all boards | `1.6.20` → `1.6.22` downloaded, swapped and confirmed |
| 2026-11-29/30 | Base OTA mode button | Opened Wi-Fi on C01 and, over LoRa, on T02 (11-29) and T01 (11-30) |
| 2026-11-29 | Web ↔ C01, live | Encrypted pairing and sync. SOS alarm with seen/resolved. Missing after 9.5 s (limit 11 s) with LoRa reachability and recovery. Roll call. Alerts sent while the page was offline appeared after reconnect. |
| 2026-11-29 | Live fall on T02 | The fall alarm reached the web page through C01. On `1.6.27` the logs show the 10 s countdown, the LoRa alert and the position (no GPS fix indoors). |
| 2026-11-29 | Fall classifier on the bench | About 70 IMU captures of drops, taps, shakes and pick-ups, replayed through the firmware detector. `1.6.26` caught 2 of 6 drops. With `1.6.27` + `1.6.28` the replay catches 6 of 6 drops (2.9–9.4 g) and none of 23 taps, shakes or pick-ups (1.2–2.1 g) in the normal profile. |
| 2026-11-29 | Fall confirmation on T01 (`1.6.18`) | Button cancel 4 of 4. Timeout sent Possible Fall 3 of 3. Long-press SOS sent. |
| 2026-11-29 | C01 haptics and LoRa retries (`1.6.19`) | Four queued motor cues felt. A query to an absent tag stopped after 3 attempts. |
| 2026-11-22 | Web roll call with GPS | Tag position updated on the map |
| 2026-11-11 | Power (PPK2, tag) | 63.2 mA average at 80 MHz, 15.5 % less than at 240 MHz |
| 2026-11-08 | Fleet diagnostics and A/B cohort rollout | Metrics, reboot reasons and symbolized coredumps in Memfault. A release reached only its target cohort. |
| Every build | Host tests and browser tests | Detector, FIFO and protocol tests pass under UBSan. The web suite (9 groups, mock C01) passes. |

Full logs and conditions: [bench validation](docs/VALIDATION.md) · [fall detection design](docs/FALL_DETECTION.md) · [closed-loop tests](docs/closed-loop/README.md)

## Build and run

Set up with [Getting started](docs/en/GETTING_STARTED.md) ([中文](docs/zh/GETTING_STARTED.md)) and wire and flash with the [MVP hardware guide](docs/MVP_HARDWARE.md). Build and sign with [scripts/build.py](scripts/build.py), for example `--role tag --tag-id 1 --imu --gnss --haptics --tag-position --wifi --low-power`. Wi-Fi credentials are provisioned once per board with [tools/bg_wifi.py](tools/bg_wifi.py). Credentials and the private signing key stay outside the repository.

| Path | Contents |
| --- | --- |
| [firmware/](firmware/) | Zephyr application and MCUboot configuration ([source map](firmware/README.md)) |
| [web/](web/) | Counselor web client |
| [scripts/](scripts/), [tools/](tools/) | Build, provisioning, serial console, fleet tools |
| [tests/](tests/) | Host tests and browser tests |
| [docs/](docs/) | Concept, validation, guides and course submissions ([index](docs/README.md), [project log](docs/PROJECT_LOG.md)) |

Earlier course submissions: [3.6 Fleet Management](docs/submissions/3.6-fleet-management/README.md) · [3.7 Closing the Loop](docs/closed-loop/README.md)
