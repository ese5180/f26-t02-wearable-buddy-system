# BuddyGuard

**ESE 5180 IoT Venture · Fall 2026 · Team 02 · Jet2Holiday**

| Team member | Email |
| --- | --- |
| Siwei Lei | <laialex@engineering.upenn.edu> |
| Rico Zhuang | <zzhuan13@engineering.upenn.edu> |
| Yunzhe Deng | <deng1@engineering.upenn.edu> |
| Yubin Guan | <guan1@engineering.upenn.edu> |

- **Final report website** · <https://yunzhedeng.github.io/buddyguard-web/report/>
- **Team repository** · <https://github.com/ese5180/f26-t02-wearable-buddy-system>
- [Counselor web app](https://yunzhedeng.github.io/buddyguard-web/) · [Final pitch deck (Penn Engineering sign-in)](https://docs.google.com/presentation/d/1YHVd3tJrRQizKzeByYUiNraxeLytxUMUPbQr8JNQL94/edit?usp=drive_link)

## 3.13.9 Demo video

The 2:38 demo shows the camper tag and gateway, manual SOS, a possible-fall alert, indoor roll call, and a Memfault firmware rollout. The indoor roll call shows tag replies without a GPS fix. [Watch the demo](https://yunzhedeng.github.io/buddyguard-web/report/#video) · [Download the MP4](https://yunzhedeng.github.io/buddyguard-web/report/assets/buddyguard-demo.mp4)

## What we built

BuddyGuard helps camp counselors notice when a camper falls behind, asks for help or may have fallen between headcounts. Each camper wears a screen-free tag. The counselor carries gateway C01 and uses a phone to see check-ins, alerts and the last reported location when available.

- **Tag to C01.** BLE advertisements carry check-ins. C01 marks a tag Missing within 11 s of its last fresh check-in, queries it over 915 MHz LoRa P2P and clears the alert when check-ins resume. LoRa also carries SOS, fall alerts, roll call, gather and location replies.
- **C01 to phone.** Encrypted, bonded BLE delivers the roster, alarms and last reported positions to the counselor web app. C01 also vibrates for SOS, Possible Fall and Missing. The trail workflow runs without Wi-Fi or cellular service.
- **At base.** Devices use Wi-Fi and HTTPS for Memfault diagnostics and signed OTA. Both the tags and C01 run the same Zephyr application with role-specific builds and MCUboot.

The tags use a XIAO ESP32-S3, Wio-SX1262, LSM6DSO IMU, L76K GNSS, DRV2605L haptics, a USER button and a rechargeable battery. C01 uses the same MCU and radio with GNSS and haptics. [System diagram](https://yunzhedeng.github.io/buddyguard-web/report/#product) · [Hardware guide](docs/MVP_HARDWARE.md)

Feedback from a Greater Philadelphia YMCA registrar highlighted who can see a child's location. Location stays in the local workflow and is shared on alerts or roll call. The summer rental is priced at $199 for a three-tag pilot and $649 for a standard eight-tag kit, each with one gateway. Operators reserving at least three standard kits in advance would pay $599 per kit. The model assumes a $650 finished kit and estimates 1.71 years to payback at 75% summer utilization on the standard rate. [Concept and rental model](docs/CONCEPT.md#385-financial-model)

## 3.13.8 Hardware photos

The final prototypes are three camper tags on black straps and C01 on a blue strap, each in a 3D-printed case. [See the hardware gallery](https://yunzhedeng.github.io/buddyguard-web/report/#photos)

## Requirement scorecard

The report records five software, four hardware and five security checks. The core Missing tests exercised one tag at a time, and outdoor GNSS validation covered T01 and C01. A continuous three-tag run, field range and the 10-hour battery target remain open. [Scorecard](https://yunzhedeng.github.io/buddyguard-web/report/#scorecard) · [Bench data and test conditions](docs/VALIDATION.md)

## 3.13.2 Software requirements

| Requirement | What the test showed |
| --- | --- |
| **SRS-01 · BLE check-ins** | C01 raised Missing in 8.6–9.98 s against an 11 s limit. LoRa reached the tag and BLE recovery worked in all four runs. No false alerts in a separate 196 s run. |
| **SRS-02 · Possible fall** | The tag checks for impact, supporting motion and stillness, then vibrates for 10 s. Replay detected 6 of 6 drops and flagged 0 of 23 handling events. USER cancelled 4 of 4 prompts. Timeout sent 3 of 3 alerts. |
| **SRS-03 · Roll call** | A fresh outdoor T01 fix moved its map marker on the first try. An absent tag stopped after three LoRa transmissions and kept its previous marker. The demo shows the separate “replied, no valid fix” state indoors. |
| **SRS-04 · Impact-to-SOS experiment** | Saleae measured a 50.04 ms D0 pulse and C01 acknowledged SOS within 165–332 ms. This experiment preceded the final fall detector. |
| **SRS-05 · Low-power profile** | Average tag current at 3.3 V fell from 74.88 to 63.24 mA, a 15.5% reduction. All five behavior and power checks passed. |

[Fall detection design](docs/FALL_DETECTION.md) · [Closed-loop pass tests and captures](docs/closed-loop/README.md)

## 3.13.3 Hardware requirements

| Requirement | What the test showed |
| --- | --- |
| **HRS-01 · BLE and LoRa** | Wio-SX1262 returned sync word `0x1424` over SPI. The bench received all 20 queries and 8 SOS frames in a 302 s run. |
| **HRS-02 · IMU** | LSM6DSO samples averaged 104.17 Hz from sensor timestamps. The handling run returned 20,020 paired samples with zero FIFO errors. |
| **HRS-03 · GNSS** | C01 parsed 505 valid NMEA messages and zero invalid messages over UART. The counters are available with `bg gnss`. T01 and C01 obtained outdoor fixes. |
| **HRS-04 · Gateway haptics** | Bench operator felt four separate pulses from four queued alerts. No driver errors or resets occurred. |

## Security requirements

| Requirement | What the test showed |
| --- | --- |
| **SEC 01 · Signed firmware** | MCUboot rejected wrong-key and corrupted images. A signed image that crashed before confirmation rolled back. |
| **SEC 02 · Counselor BLE link** | GATT requires encryption. C01 reported security level 2 with the phone bonded, and the bond survived an update. |
| **SEC 03 · Cloud metrics** | The 13 reviewed metric keys carry device health data. Names, positions and Wi-Fi credentials stay out of the metrics, and the private key stays out of Git. |
| **SEC 04 · Duplicate alerts** | C01 acknowledged retransmissions with the same sequence number and delivered one alert per event. |
| **SEC 05 · HTTPS** | Telemetry and OTA completed over HTTPS with certificate and hostname validation configured. Testing against an untrusted certificate remains open. |

The BuddyGuard LoRa link carries frames in plaintext. Per-kit authentication and encryption remain future work. [Firmware security checks](docs/en/FIRMWARE_SECURITY_CHECKOFF.md)

## Fleet management with Memfault

Devices report firmware version, health metrics, reboot reasons and coredumps at base. A Memfault release holds signed images for the relevant hardware variants. Cohort activation controls which devices receive them.

The earlier bench run confirmed T01's `1.6.23` to `1.6.27` Wi-Fi OTA and C01's boot into `1.6.22`. The final demo shows the `1.6.30` release and Memfault reporting that version on T02 and T03. The serial excerpt in the video is a separate T02 test of `1.6.29`. [Fleet guide](docs/en/FLEET_MANAGEMENT.md) · [OTA build record](docs/submissions/3.13-final-report/OTA-BUILD-RECORD.md) · [Memfault evidence](https://yunzhedeng.github.io/buddyguard-web/report/#fleet)

## 3.13.4 What went well

The local BLE and LoRa links kept the alert path independent of camp internet. Signed images and rollback were in place before cloud OTA. Testing fall captures against the same C detector used on the tag made threshold changes quick to verify. Web Bluetooth let one phone replace the planned gateway LCD.

## 3.13.5 What didn't go well

BLE and HTTPS competed for ESP32-S3 memory, so we disconnect the phone during base updates. The tag still drew about 63 mA against a 32 mA budget. Indoor GPS and the last tag's assembly limited location tests. Most integration runs used one tag and one gateway.

## 3.13.6 If we did it again

Measure current on the first prototype and assemble the wearable cases earlier. Test SOS, Missing and roll call outdoors with all three tags before expanding fall detection. Write a pass test for each requirement before implementing it.

## 3.13.7 Would we change the design?

Keep LoRa P2P and add per-kit authenticated encryption. Move tag updates to a dock or gateway so tags can spend less time awake. Wire the IMU interrupt for wake-on-motion and keep the vibration motor for screen-free feedback. Test kit sizes and alert details with camp directors and counselors.

## 3.13.10 Source code

| Path | Contents |
| --- | --- |
| [firmware/](firmware/) | Tag and gateway firmware, MCUboot config and board overlays ([source map](firmware/README.md)) |
| [web/](web/) | Counselor web client |
| [scripts/](scripts/) and [tools/](tools/) | Build, sign, flash, provision and inspect devices |
| [tests/](tests/) | Firmware host tests and web client tests |
| [docs/](docs/) | Setup, validation, concept and earlier submissions |

Start with the [setup guide](docs/en/GETTING_STARTED.md) and [hardware guide](docs/MVP_HARDWARE.md). Build and sign with [scripts/build.py](scripts/build.py). Provision Wi-Fi separately with [tools/bg_wifi.py](tools/bg_wifi.py). [Fleet management submission](docs/submissions/3.6-fleet-management/README.md) · [Closing the Loop submission](docs/closed-loop/README.md)

**Third-party dependencies.** [Zephyr](https://github.com/zephyrproject-rtos/zephyr), [MCUboot](https://github.com/mcu-tools/mcuboot) and the [Memfault Firmware SDK](https://github.com/memfault/memfault-firmware-sdk) support the firmware. The browser uses [Leaflet 1.9.4](https://leafletjs.com/) and [OpenStreetMap](https://www.openstreetmap.org/copyright). Host tools use [smpclient](https://pypi.org/project/smpclient/), [pySerial](https://github.com/pyserial/pyserial) and [Playwright](https://playwright.dev/python/). The report uses [Overpass](https://github.com/RedHatOfficial/Overpass).

## 3.13.11 AI disclosure

We used Claude and OpenAI Codex for firmware, scripts, web development, test tooling, documentation and presentation materials. The team set the requirements, assembled the hardware, ran the physical tests, spoke to stakeholders and made the design decisions. Instrument captures, device logs and tests support the results. [Full disclosure](https://yunzhedeng.github.io/buddyguard-web/report/#ai)
