# Bench validation

## Memfault OTA on T01 and fall bench, 2026-11-29/30

| Check | Observed result |
| --- | --- |
| Versions | C01 and T02 installed `1.6.27` over USB. T01 (`E0:72:A1:D9:84:08`) ran `1.6.23` with `wifi configured=0 … idle: not provisioned`; it had received the base OTA window (`window=77s`) but had no Wi-Fi profile. |
| T01 provisioning | `tools/bg_wifi.py --device BG-T01` saved the AirPennNet-Device profile and Project Key and rebooted. |
| T01 Wi-Fi OTA | Docked on USB (auto mode): `Wi-Fi telemetry upload: 29368 bytes`, then `Wi-Fi OTA 20% … 50%` of the 948.76 KiB `1.6.27` payload (release `1.6.27`, hardware `xiao-esp32s3-wio-tag-v1`, cohort `ab-a-control`). After the reboot Memfault showed BG-T01 `1.6.27`, "On Target Version", last check-in 2026-11-30 01:21:35 EST. |
| Live fall, T02 | On battery, a fall on T02 raised the alarm on the Web page through C01; the T02 motor did not vibrate in that run. Later runs on `1.6.27` logged `FALL confirm started`, after 10 s `FALL confirm timeout: alert queue result=0`, then `INCIDENT position … fix=0 result=0` (indoors, no fix). |
| Fall classifier | About 70 captures of tag-box drops from standing height, taps, gentle shakes and pick-ups on T02, replayed through the firmware detector. `1.6.26` caught 2 of 6 drops (a pick-up opened the window, the landing fell in the cooldown). `1.6.27` + `1.6.28` caught 6 of 6 drops (2.9–9.4 g) and 0 of 23 non-falls (1.2–2.1 g) in the normal profile, assuming the box lay still after each capture. Details in [FALL_DETECTION.md](FALL_DETECTION.md). |
| LoRa | T01 STATUS every 10 s, ACKed at RSSI −17 to −32 dBm, SNR 12–13 dB on the bench. |
| Web 1.6 | English-only page; browser suite (9 groups, mock C01) passed; live at `https://yunzhedeng.github.io/buddyguard-web/`. |

## Firmware 1.6.22 over Memfault Wi-Fi OTA, live, 2026-11-29

C01, T01 and T02 images were built on the team Mac from `ad11dd1` plus
patches 0001–0003 and checked against the Team 2 public key. Board
`E0:72:A1:D8:3D:60` (the former Wi-Fi T01, still on non-Wi-Fi tag 1.6.6)
received a one-time wired Wi-Fi baseline: `esptool` wrote the signed T02
image to the primary slot at `0x20000` in 4.3 s, leaving MCUboot and the
settings partition untouched. It booted as `version=1.6.22 tag=2
confirmed=1`; the Wi-Fi profile saved in its 1.5.x days was still present.

| Check | Observed result |
| --- | --- |
| T02 on Memfault | `BG-T02`, software `buddyguard-tag` 1.6.22, hardware `xiao-esp32s3-wio-tag-v1-t02`, cohort `default`. `bg_wifi status`: `mode=auto usb=1 ble=0 allowed`; telemetry upload 194 bytes; OTA check up to date. |
| Mode switch | `bg_wifi mode off` → `Wi-Fi idle: mode off`. `bg_wifi mode auto` restored it. |
| One release for all | Memfault release 1.6.22 holds three payloads: counselor (`…-counselor-v1`), T01 (`…-tag-v1`) and T02 (`…-tag-v1-t02`). Activated on `ab-a-control`, `ab-b-fast` and `default`. |
| C01 Wi-Fi OTA | With no Web client, C01 1.6.20 uploaded 29,463 bytes, logged `Wi-Fi OTA downloading 973787 bytes`, reached 90% after about 40 s and rebooted. MCUboot swapped, `Image health check complete; confirm result=0`, `bg status` → `version=1.6.22 … confirmed=1`. About 30 s after boot it logged `Wi-Fi allowed (mode auto)`, uploaded and reported up to date. |
| Base OTA mode button | Web 1.4 on C01 1.6.22, T02 in `mode off`. Pressing the button (10 minutes): C01 result started, T02 queued → started over LoRa. The page then disconnected on purpose. T02 logged `WIFI_WINDOW 10 min`, `Wi-Fi base window 600 s`, `Wi-Fi allowed (mode off)`, uploaded 393 bytes and checked OTA. C01 reported `window=552s … allowed` and checked OTA. |

Open items: Memfault lists `Hard Fault at Unknown Location` for
`buddyguard-counselor` 1.6.12–1.6.20 (5 traces, symbols missing), matching
the unexplained C01 restarts. Upload the matching ELF files to decode them;
1.6.22 ELFs are kept beside the release images. On 1.6.20, HTTPS also failed
(`errno=113`) after about 48 minutes of uptime with no Web client, so the
BLE guard may not be the whole fix; watch 1.6.22 for repeats. Right after
boot Wi-Fi stays idle for one 30 s cycle until the USB check has run.

## Web client with C01 1.6.20, live, 2026-11-29

Chrome on macOS, `web 1.2` then `web 1.3`, C01 `1.6.20`. T01 was away, so a
second board (`E0:72:A1:D8:3D:60`, still on tag `1.6.6` with `tag=1`, no
IMU, GPS or motor attached) stood in as T01. Commands were sent over the USB
consoles; the Web page was read from the browser.

| Check | Observed result |
| --- | --- |
| Pairing and SYNC | `bg_ble status`: `security=2 bonds=1`. Event subscribed, SYNC_DONE 0, roll call and gather enabled only afterwards. |
| Maintenance | After the tag rebooted, TAG_STATE 4 showed Maintenance without an alarm; `bg maintenance 0` produced ONLINE. |
| SOS | `bg sos` → LoRa ACK on attempt 1 → full-screen alarm and notification on the Web. POSITION_STATUS went waiting → no reply (no position responder on 1.6.6). **Got it** sent op 4 and C01 answered ALERT_STATE seen; **Resolved** sent op 5 and C01 answered resolved. |
| Roll call | `01 03 00 00` accepted; POSITION_STATUS waiting → no reply; the tag row showed "Roll call: tag did not reply". |
| Gather | GATHER_RESULT QUEUED → NO_ACK. The 1.6.6 board logged `queries=0`, so it never handled the request. Retest on a current tag build. |
| Missing | `bg heartbeat off`: MISSING 9.5 s after the last heartbeat (limit 11 s). LoRa reachability reply, Missing position status no reply, notification sent. `bg heartbeat on`: RECOVERED. |
| Link drop | `bg_ble disconnect` on C01: `web 1.2` retried `gatt.connect()` six times and each failed at once with `Bluetooth Device is no longer in range.` Chrome on macOS needs a new scan. `web 1.3` stops retrying, notifies and opens the chooser from the red bar. With `web 1.3`, an SOS sent while the page was offline appeared after the next connection marked "received after reconnect", with its position status. Two minutes after a chooser scan, a second `bg_ble disconnect` reconnected on its own in about 2 s: re-subscribed, sent SYNC with boot `0x5ED2277D` and event 21, ignored the already-handled alert and returned SYNC_DONE 0. |
| Not covered | Possible Fall (no `bg fall` on 1.6.6, no IMU), real GPS fixes, motor cues. |

**Memfault upload versus the Web BLE link (C01 1.6.20, on campus).** While
the encrypted Web link was up, every 30 s cloud cycle reached the upload
(Wi-Fi associated and SNTP succeeded) but failed with `mflt: Failed to
connect socket, errno=113` (Zephyr `ECONNABORTED`, the TLS connection was
aborted). In the same milliseconds BLE logged `bt_host_crypto: AES encryption
failed -141` (`PSA_ERROR_INSUFFICIENT_MEMORY`), so HTTPS and BLE appear to
exhaust the shared mbedTLS/PSA heap together. `mflt get_latest_url` with the
link up printed `Checking for app update over HTTPS` and the board reset by
hardware watchdog (`get_reboot_reason` 0x8005, no coredump). After that reboot,
with no Web client connected, C01 uploaded telemetry and reported `Wi-Fi OTA
check result=0` twice. The restart before 14:01 was stored as HardFault
(0x9400), also without a coredump; the 12:38 restart was not captured.
Until this is fixed, disconnect the Web page before Memfault uploads or OTA.

Other observations: the 1.6.6 board's LoRa counters froze after about
85 minutes (an SOS stayed queued) and recovered after `bg reboot`.

## Web client 1.2–1.3, mocked, 2026-11-29

`web/index.html` (`web 1.3 · 2026-11-29`) passed the browser suite in
`tests/web/test_web_ble.py` in headless Chromium. The mocked C01 rejects
Control writes the way `app_ble.c` does: wrong length or version, op outside
1–5, request ID 0, a tag byte on any op except GATHER, writes before the
Event subscription, non-SYNC ops before SYNC, and op 4/5 with an unknown
alert or another boot ID.

| Check | Mocked result |
| --- | --- |
| Session | Two subscription attempts, SYNC with the stored cursor, controls locked until SYNC_DONE. A failed subscription disconnects instead of holding the link. |
| Recovery | After a link drop the page reconnected without the device chooser, kept one Event listener and sent SYNC with the last boot and event IDs. A manual disconnect did not auto-reconnect; **Reconnect C01** restored the session. A new C01 boot returned SYNC_DONE 2 and the gap banner appeared. |
| Alerts | SOS and Possible Fall each raised the alarm and a notification. **Got it** sent op 4 and **Resolved** sent op 5 with the alert's boot ID; kind 9 updated both alerts. Missing sent a notification. Sync replays did not repeat notifications. |
| Status | Maintenance (TAG_STATE 4) showed without an alarm. Kind 7 and 8 showed position status and LoRa reachability on the tag row. |
| Roll call and gather | Roll call wrote `01 03 00 00` with a fresh request ID each time. Gather wrote `01 02 01 00` and showed QUEUED then STARTED. |

The live run with C01 `1.6.20` and T01 `1.6.18` is recorded separately.

## C01 BLE reconnect and recovery, 2026-11-29

C01 `1.6.20` built and verified with the Team 2 public key. After a backed-up
secondary-slot USB trial from `1.6.19`, the board reported `confirmed=1`,
`maintenance=0` and `advertising=1`. A USB status read showed both of the
previously stored bonds (`bonds=2`) and the configured Wi-Fi profile. The
new capacity is four bonds. The encrypted Web subscription and SYNC are
separate from BLE connection status. No Web connection attempt was observed
during the post-upgrade bench capture. The old-bond reconnect and SYNC
remain open. See the [recovery instructions](WEB_ROLL_CALL.md#c01-connect-and-recover-1620).

On the earlier C01 `1.6.19` and T01 `1.6.18` pair, C01 logged
`ONLINE tag=T01` once the tag left maintenance mode. The operator
confirmed T01 was visible as online in the Web client.

## C01 alert and haptics, 2026-11-29

C01 and tag regression builds signed and verified with the Team 2 public key.
The C01 board was backed up before installing a signed `1.6.19` trial image
through the secondary slot over USB. The board reached `confirmed=1`.

| Check | Observed result |
| --- | --- |
| C01 motor | Three inputs were added while the first pulse was active. The driver logged Missing → SOS → Possible Fall → Missing, about a second apart. The operator felt all four pulses. No reset or motor error appeared in that run. |
| LoRa no reply | With only C01 on the bench, `bg query 1` transmitted three attempts with one sequence and stopped with delivery unconfirmed. |
| GPS and fleet | L76K reported 505 valid UART sentences, zero invalid and `NO_FIX`. Wi-Fi provisioning survived the trial install and C01 logged a 233-byte telemetry upload. C01 also completed a Wi-Fi release check. Signed release download and rollback were outside this single-board run. |
| Host protocol | UBSan check passed for the shared fall protocol, typed ACKs, duplicate suppression and the incident GPS format. |

One captured serial fragment ended in `encryption failed -141`. It did not
recur in the next observation window. Encrypted Web pairing still needs its
own verification.

This run exercises the physical motor and local queue using the diagnostic
command. Live tag-triggered vibration, ACK and incident GPS, the verified
three-tag roster run, and the Web client's new event handling still need
their integration tests.

## T01 fall confirmation, 2026-11-29

The included FIFO commit `2754437` was integrated, then the tag and counselor
`1.6.18` Wi-Fi images were built and verified with the Team 2 public key.
T01 was backed up and installed through the MCUboot secondary slot over USB.
The actual board passed trial boot and reported `confirmed=1`. C01's image was
built for the updated wire protocol and remains available for a separate bench run.

| Check | Observed result |
| --- | --- |
| IMU and GPS | T01 verified the 104 Hz FIFO with zero errors/overflows in the sampled run. GNSS was receiving valid UART sentences and reported `NO_FIX` at the bench. |
| Confirmation timeout | `bg fall prompt` started a real countdown on T01. After 10 s the tag queued one Possible Fall and transmitted type 9 three times using one sequence. The bench had no C01 ACK. |
| Physical cancellation | Wio USER cancelled the countdown after 3.6 s. No timeout, Possible Fall TX or manual SOS appeared in the observation window. |
| Manual SOS | Wio USER long press outside the prompt queued SOS and transmitted LoRa type 3. An earlier reset in this session reported HardFault. The local dump places the interrupted thread in the IMU I²C path; root cause is unresolved. |
| Repeat checks | Three further physical cancels and two unattended timeouts completed. The two unattended prompts ended with the original boot still running, `confirmed=1`, and zero FIFO errors/overflows. |
| Host checks | Classifier/FIFO and protocol tests passed under UBSan. Tests cover renewed motion before the stillness deadline, phased cues, ACK/session matching and incident position encoding. A host test of the confirmation worker also checked repeating pulses, cancel, one escalation and retry after a full queue. |

The USB prompt exercises the real countdown, motor and wireless queue. A
controlled fall fixture on the enclosed tag, C01 receipt/ACK and incident
location, Web handling and 3-tag testing remain to be run together.

## Code cleanup, 2026-11-29

The IMU worker now delegates FIFO batch reads, sample processing, and acquisition
recovery to separate functions. Cue tracking uses a small state structure, named
configuration fields, and one shared impact-window check. Thresholds, radio
messages, and capture behavior are unchanged. The batch buffer is sized from the
existing 60-word service limit (20 paired samples).

Host detector/FIFO and protocol tests pass with sanitizers, including added checks
at the supporting-cue window boundary. The retained 536-sample stationary capture
replays without candidates or invalid data. A before/after comparison across
228,165 synthetic samples produced identical decisions and counters (132
candidates, 57 accepted, 75 rejected, 23 invalid). Full signed T01 and C01 builds
passed in `build-fifo-cleanup-t01` and `build-fifo-cleanup-c01`, including image
verification. Only the existing deprecated macros in `src/system/health.c` warned.
The tag's linker RAM allocation is 366,704 / 380,672 bytes (96.33%). These are
software checks. The connected tag has not been updated with this refactor; the hardware results
below describe the implementation before cleanup.

## FIFO possible-fall development, 2026-11-28

Source branch `codex/fifo-fall-detection`, based on `74d4606`, with uncommitted
changes and version 1.6.17. See [algorithm and fixed settings](FALL_DETECTION.md).
Earlier 1.6.16 and 3.7 records below do not validate this new detector.

- Host detector/FIFO tests passed with AddressSanitizer and UndefinedBehaviorSanitizer.
  Cases include supporting cues, rejection of impact alone, continuous inactivity,
  cooldown, sample gaps, non-increasing time, timestamp and time-slot wraparound,
  invalid FIFO words and duplicate/missing members.
- Protocol tests passed for type 9, typed ACK matching, three bounded attempts
  retaining a sequence, and duplicate suppression distinct from manual SOS.
- A synthetic 104 Hz trace was exported and replayed through the actual C detector:
  560 samples, one candidate, one accepted event, zero invalid samples. This checks
  software behavior, not fall-detection accuracy.
- Full signed T01 (IMU, low power, GNSS, haptics, position, Wi-Fi) and C01
  (GNSS, Wi-Fi) builds passed in the existing Linux Zephyr workspace. Image
  verification used the Team 2 public key. Historical deprecation warnings in
  `src/system/health.c` remain.
- Before hardware update, T01 reported 1.6.16 active and confirmed. A verified
  full 8 MiB backup was saved outside Git at
  `/home/rico/buddyguard-backups/t01-before-fifo-20261128/`.

- Signed BLE update installed 1.6.17 on the connected T01. USB reported successful
  image health confirmation; a subsequent BLE image query independently reported
  1.6.17 active and confirmed. FIFO register readback succeeded; after 3,916 paired
  samples, status showed zero FIFO errors, overflows, candidates or invalid events.
- A stationary USB export contained all 536 expected rows and its end marker.
  Sensor timestamps span 5,136 ms, with 9/10 ms integer intervals (104.17 Hz in the
  sensor timebase). Replay reported 536 samples and zero candidates/invalid samples.
  The [recording](../tests/fall_detection/fixtures/t01-stationary-1.6.17.csv) is retained.
  Acquisition continued through export with zero reported errors or capture skips.
  MCU log time suggested approximately 97 samples/s; the two clock timebases have
  not been calibrated against an external reference.
- Full tag linker RAM allocation is 366,688 / 380,672 bytes (96.33%), including
  reserved heaps and stacks. This short bench run does not establish long-term
  stability under simultaneous Wi-Fi/BLE/radio load.

No body-fall accuracy, current consumption, counselor reception, or browser
rendering is established by these checks. Only the student tag is connected.
After the user reported picking up, rotating and setting down T01, live status
showed 20,020 paired samples, zero candidates/accepted/invalid events and zero
FIFO errors/overflows. Subsequent logs showed MOVING. A later 536-sample snapshot
also replayed without candidates or invalid data, but it was taken after the
reported action and does not establish a complete recording of that movement.
This is one handling check, not a false-positive-rate measurement. Broader
normal-motion and controlled fixture trials remain necessary.

Fleet results below were reported by Siwei Lei in the [source commit](https://github.com/Alex-lei-1/buddyguard/commit/5a730b1823df74a9970945415dc7b4f58a03e83f). Dates, versions and release status describe those sessions.

## Web roll call, 2026-11-22

| Check | Observed result |
| --- | --- |
| Signed firmware | T01 and C01 both booted `1.6.16` and reported `confirmed=1`. Both images verify with the Team 2 public key. |
| GNSS recovery | T01's invalid NMEA count initially rose; after a full cold power cycle it received valid NMEA and obtained an outdoor fix. C01 also reported an outdoor fix. |
| LoRa roll call | On one USB-triggered roll call, T01 and C01 logged the same sequence. C01 accepted one valid fix on the first attempt. |
| GATT and Web | C01 had a live, synced BLE client and encoded a kind-5 event for T01. The other computer's map last-location time refreshed. The team subsequently confirmed the Web roll call worked. |
| Fleet | C01 reported a 214-byte HTTPS telemetry upload while its BLE client was connected. |

The live test used one tag. See the [hardware handoff](MVP_HARDWARE.md) for reproduction and the [README](../README.md) for the remaining checks.

## Course repository integration

Local builds passed for the Wi-Fi tag (IMU, 60 s metrics), Wi-Fi counselor (15 s metrics and UART recovery) and baseline BLE/LoRa counselor. Both Wi-Fi builds keep the original image slots and validate against the Team 2 public key. The eight upstream host-tool checks passed against the imported tools. Hardware and Memfault results below are the team's earlier bench evidence.

After moving the fleet, update and motion files into their owning directories, the same three build profiles passed again and their images verified with the committed public key. All nine host and build CLI entry points passed `--help`. The firmware C files retained their prior contents.

## A/B cohort rollout, 2026-11-08

A/B adds one build-time SDK interval override and two policy-identifying metrics. BLE presence, LoRa supervision, signed OTA and crash handling are unchanged. The extra-credit demonstration is targeted rollout and a measurable diagnostic policy change, not a statistically powered comparison or battery-life result.

| Check | Observed result |
|---|---|
| Common A baseline | Both devices installed and confirmed 1.5.0 by Wi-Fi; C01 16:05:47 EST cloud report: A_CONTROL, bg_report_interval_s=60, SDK IntervalMs=60000 |
| Cohort assignment | BG-T01 in ab-a-control; BG-C01 in ab-b-fast |
| B-only release | 1.5.1 contains compatible signed tag and counselor payloads and matching symbols; activated only for ab-b-fast |
| Actual targeting | C01 downloaded and confirmed 1.5.1; T01 remained confirmed 1.5.0 despite a compatible B tag payload |
| Natural cadence | C01 B reports captured at 16:07:23 and 16:07:38 EST; decoded IntervalMs=15000, B_FAST and interval=15. T01 A report at 16:06:46 decodes 60000, A_CONTROL and interval=60 |
| Delivery versus collection | Two consecutive B reports arrived together around 16:07:49; upload polling remains about 30 seconds |
| Real device metrics | Both policy reports decode CPU/heap/USB host state and confirmed=1; T01 reports IMU available=1, C01=0 |
| A/B product regression | After controlled BLE loss/recovery, C01 B 1.5.1 natural report at 16:09:24 EST shows bg_missing_events_total=1, bg_lora_rx_total=14 and no LoRa failures/queue drops |
| Current A coredump | T01 1.5.0 deliberate assert rebooted and uploaded successfully; cloud resolves memfault_demo_cli_cmd_assert. Trace 11100250490; initial SNTP timeout delayed upload, automatic retry succeeded |
| Classroom release | 1.5.2 B_FAST signed payloads and matching ELFs uploaded for both roles; deliberately NOT ACTIVATED. This exact version is built and signature-verified, not installed yet |

C01 before/after reports supply a same-device functional comparison. Different tag/counselor workloads cannot support a CPU or power comparison between these two boards. No forced heartbeat commands were used for the cadence samples. Short bench results do not establish field reliability.

All six 1.5.x role/variant builds passed signature verification. Eight host tests passed; the build rejects an interval override without a fleet profile.

The A/B experiment used 1.5.0 for A and 1.5.1 for B. Reproducing it from a newer branch requires explicit version values and matching role profiles. B uses `--heartbeat-seconds 15`. Existing bootloaders and runtime credentials were preserved. See the [3.6 submission](submissions/3.6-fleet-management/README.md) for the checkoff sequence and the A/B experiment.

## Direct Wi-Fi fleet validation, 2026-11-08 (earlier 1.4.x run)

Both existing MCUboot installations were retained. The initial Wi-Fi 1.4.0 application was installed using signed BLE OTA; subsequent releases were downloaded by each board directly over AirPennNet-Device using HTTPS, with no host telemetry gateway or BLE downloader running.

| Check | Observed result |
|---|---|
| Direct cloud OTA | T01 and C01 progressed through 1.4.1, 1.4.2 and 1.4.3; final USB status reports actual `version=1.4.3 confirmed=1` on both roles |
| Patched download regression | 1.4.2 includes shared PSRAM heap locking; both devices subsequently installed and confirmed 1.4.3 over Wi-Fi. No new spontaneous crash observed in this short patched run |
| Role/version selection | Cloud payloads are separate for `buddyguard-tag` / `xiao-esp32s3-wio-tag-v1` and counselor equivalents; the SDK sends the running version and device identity |
| Automatic telemetry | Board logs show HTTPS upload result 0 and up-to-date OTA result 0; cloud device records show 1.4.3 |
| Current system/power metrics | C01 1.4.3 report captured 15:37:01 EST decoded CPU 19.14%, Heap_BytesFree 14,740 B, image confirmed 1, USB host active 1 and `USB_HOST_ACTIVE`; these are a snapshot, not fixed expected values |
| Wi-Fi/BLE/LoRa coexistence | On both 1.4.3 roles, SOS was ACKed; C01 observed BLE MISSING at age 9,984 ms, completed LoRa QUERY/REPLY on attempt 1, then RECOVERED. T01 still reports actual LSM6DSO address 0x6b, WHO_AM_I 0x6c and fresh samples |
| Critical product metric over Wi-Fi | After two controlled loss/recovery cycles, latest C01 1.4.3 cloud report decodes `bg_missing_events_total=2`, `bg_lora_rx_total=16`, CPU 9.1%, USB host active 1 and `USB_HOST_ACTIVE` |
| Coredump over Wi-Fi | T01 deliberate assert on 1.4.3 was automatically uploaded and decoded: 20 threads, `shell_uart`, `memfault_demo_cli_cmd_assert`, memfault_demo_panics.c:129. C01 deliberate assert also decoded on 1.4.1 |
| Reboot reasons | C01 cloud distinguishes `Fw Update` for 1.4.2/1.4.3, `User Reset`, `Power On Reset` and deliberate `Assert`; latest requested reset gives hardware 0x0008 and stored intent 0x0002 |
| Earlier prepared target | 1.4.4 remains inactive; superseded by the A/B 1.5.2 classroom release above |
| Host checks | 8 tests pass: existing USB gateway checks plus private Wi-Fi profile validation and pseudo-terminal provisioning/echo handling |

[T01 1.4.3 coredump](https://app.memfault.com/organizations/university-of-pennsylvania-w1vt/projects/nrf-project/issues/1805367483/traces/11100090397?tab=trace-details), [C01 reboot history](https://app.memfault.com/organizations/university-of-pennsylvania-w1vt/projects/nrf-project/devices/BG-C01?tab=reboots), [prepared 1.4.4 release](https://app.memfault.com/organizations/university-of-pennsylvania-w1vt/projects/nrf-project/releases/1.4.4).

During early unpatched 1.4.0/1.4.1 testing, transient HTTPS receive failures retried and spontaneous heap-guard faults were observed. The T01 coredump resolves to `sys_heap_free` through ESP32 Wi-Fi's shared PSRAM allocator. The pinned Zephyr shared multi-heap lacked synchronization, so Wi-Fi builds now apply `patches/zephyr-shared-heap-lock.patch`, serializing runtime allocation/free/realloc while retaining heap statistics. The recorded patch hash is `bc0b9f4f535481c96e69de878f2b3712536ba6136b70099b7266f7db9c4eae49`. This short regression is not proof of long-duration reliability.

Credentials are runtime-provisioned from private local files, stored in NVS, and preserved across OTA; they are absent from the source and build configuration. TLS certificate/hostname validation stays enabled. Firmware is staged in secondary, its tail block flushed, and MCUboot is asked for a test boot only after complete receipt. Existing health confirmation and watchdog/revert logic is retained. No deliberate bad-signature or power-cut experiment was repeated over Wi-Fi in this run; earlier BLE security tests are historical evidence below. HTTP resume is not implemented.

Current build artifact sizes: T01 1.4.3 = 966,924 B signed; C01 = 965,739 B. Corresponding file SHA-256 values: T01 `9aa1010017e6705559e4b023f33d5ae6f83cccecf5ea825378a3228efc68e3a5`, C01 `12e198aabe0c293966c4fa3c77c89fb5807d7c00a8c2e6a7b27989ae5a23cc92`. Build reports verify the team signature and record pinned dependencies and patch identity.

Power telemetry still observes USB host activity only. Battery SoC, VBUS voltage and charging-state measurements are unavailable. Wi-Fi uses 2.4 GHz PSK, not PennKey enterprise authentication. See the [3.6 submission](submissions/3.6-fleet-management/README.md) for the demo sequence.

## Earlier USB gateway validation, 2026-11-08

The 1.3.0 `--fleet` profile passed BLE installation on T01 and C01, real metrics and USB host activity upload, User Reset and Assert decoding, and symbolized coredumps from both roles (25,540 B and 24,732 B). C01 reported a real lost-tag event after BLE loss and LoRa QUERY/REPLY. That run used the USB host gateway with an inactive cloud release.

## Earlier hardware validation

Observed on **2026-10-31**, firmware **1.1.20**, implementation commit `0c3a612` with host-tool fixes through `c94a795`. This is a concise record of earlier hardware work; repository cleanup does not perform another hardware test.

The results below summarize earlier bench tests; this repository cleanup did not reflash boards or repeat hardware tests. Detailed test sources, logs and older version records remain in the maintainer's local archive and the Git history.

| Check | Observed result |
|---|---|
| Valid BLE FOTA | T01 and C01 booted 1.1.20 and self-confirmed |
| Wrong key | Full 1.3.2 upload rejected after reset; confirmed 1.1.20 retained |
| Corrupted image | Full 1.4.1 upload rejected; original confirmed digest retained |
| Signed faulty code | 1.2.2 booted unconfirmed, WDT reset, reverted to confirmed 1.1.20 |
| Interrupted upload | Paused at 87,258 B; primary stayed confirmed; same file resumed at that offset |
| BLE loss | MISSING at age 8,619 ms, LoRa QUERY/REPLY, fresh BLE produced RECOVERED |
| Normal operation | 302 s: 20/20 queries, 8/8 SOS; no unexpected reset/missing/queue drops; retries occurred |
| IMU | LSM6DSO at `0x6b`, WHO_AM_I `0x6c`; real movement/still observation |
| UART extra credit | Earlier C01 1.1.19: valid signed recovery, wrong-key rejection, recovery without a working application, good-image restoration |

The October 31 BLE run retained existing bootloaders and had no external TTL cable attached. C01 UART recovery was demonstrated earlier the same day. A successful upload alone is not evidence that MCUboot accepted an image.

This BLE round kept the original bootloader with no external TTL attached; the UART results come from a separate test earlier the same day. A successful upload does not mean the signature check passed: check the version, digest, active and confirmed flags after reset.

## Recorded artifacts

| Device | Unsigned app | Signed app | Installed bootloader |
|---|---:|---:|---:|
| T01, IMU enabled | 436,948 B | 437,099 B | 46,672 B |
| C01, UART recovery | 435,748 B | 435,899 B | 63,728 B |

Signed-file SHA-256:

```text
T01 cc5ccdc189f5e492e1972861cd173e8f318617d64c813edcaca886aad54549ca
C01 d6e3a736dd2fffed7b869b1a77f9f4ef9693f9c955fc88264e83287bf2135c87
```

These identify the recorded files; a fresh build can have different hashes and sizes. Each build generates its own `buddyguard-build.json` and verifies its signed image. Private keys, full Flash backups and signed binaries stay outside Git.

These hashes identify the artifacts of that run; a rebuild may change size or hash, so rely on each build's own report. Private keys, full-flash backups and signed binaries are not uploaded.

Not demonstrated: an uninterrupted 30-minute run, outdoor range/power, complete three-tag concurrency, independent teammate-machine reproduction, or deliberate power loss during swap. LoRa delivery is bounded-retry communication, not a guaranteed safety channel.

Not yet verified: a continuous 30-minute run, outdoor range and power, full three-tag concurrency, independent reproduction on a teammate's computer, and power loss during an exchange. Bounded retries do not guarantee delivery.
