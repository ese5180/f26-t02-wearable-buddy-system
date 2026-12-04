# BuddyGuard MVP firmware handoff

Team 02 · Jet2Holiday · XIAO ESP32S3 + Wio-SX1262 B2B

## Bench status

| Device | Verified | Open |
| --- | --- | --- |
| T01, `1.6.18` | Signed and confirmed. Physical fall-prompt cancellation, timeout LoRa transmission, and long-press SOS tested. | Controlled falls with the assembled tag, incident location on the Web, GPS cold starts and battery operation. |
| C01, `1.6.20` | Signed and confirmed. BLE advertised with two stored bonds and the Wi-Fi profile retained. Four motor cues and the LoRa retry limit were verified on `1.6.19`. | Encrypted Web reconnect/SYNC, live triage with three tags, and signed Wi-Fi download and rollback on the final build. |

The `1.6.16` baseline passed single-tag Web roll-call GPS and GATHER.
C01 `1.6.19` with T01 `1.6.18` also showed the tag online in the Web
client. See the [dated results](VALIDATION.md).

Tags broadcast BLE presence. SOS, queries, GATHER and on-demand GPS use LoRa P2P. The browser sends commands and receives events over a direct BLE connection to C01. Both roles use Wi-Fi at base for Memfault diagnostics and signed OTA. See the [Web roll-call contract](WEB_ROLL_CALL.md).

## Wiring

| Module | Connection |
| --- | --- |
| Wio-SX1262 | Seat the underside B2B connector and fit the 915 MHz antenna. Wio USER is active-low GPIO21 and shares the XIAO user LED pin. |
| LSM6DSO on tags, DRV2605L on either role | Share `D4/SDA`, `D5/SCL`, 3.3 V and GND. IMU `0x6B` (alternate `0x6A`), driver `0x5A`. Motor leads go across driver `OUT+` and `OUT-`. |
| L76K on either role | For new assembly, use only GPS `TX` → XIAO `D7/GPIO44`, `3V3` → `3V3` and `GND` → `GND`. Leave GPS `RX`, `WUP` and `RST` open. |

GPIO21 is assigned to the button in this build. If using MCUboot UART recovery, disconnect GPS TX before attaching the USB-to-TTL adapter's TX to D7.

## Build and run

Use the `codex/mvp-firmware-handoff` branch. Follow the [English setup guide](en/GETTING_STARTED.md) for the pinned Zephyr workspace and host tools. When cloning for the first time, select this branch before running `west init`. Set `BG_WS` to the West workspace and `BG_KEY` to the key it can read outside the repository. Team boards require the existing signing identity or pre-signed artifacts from the team. Keep the private signing key outside the repository, and first set `BG_T01_VERSION` and `BG_C01_VERSION` to the new versions you plan to release.

```sh
git switch codex/mvp-firmware-handoff

"$BG_WS/.venv/bin/python" scripts/build.py --workspace "$BG_WS" --key "$BG_KEY" \
  --build-dir "$BG_WS/build-bg-tag1-rollcall" --role tag --tag-id 1 \
  --imu --low-power --gnss --haptics --tag-position --wifi --version "$BG_T01_VERSION"

"$BG_WS/.venv/bin/python" scripts/build.py --workspace "$BG_WS" --key "$BG_KEY" \
  --build-dir "$BG_WS/build-bg-counselor-rollcall" --role counselor \
  --gnss --haptics --wifi --version "$BG_C01_VERSION"

.venv/bin/python -m serial.tools.list_ports -v
```

Use separate build directories and IDs `2` and `3` for T02 and T03. Set `TAG_PORT` and `COUNSELOR_PORT` to the detected ports. Use the [USB provisioning procedure](en/GETTING_STARTED.md#6-first-usb-provisioning--new-boards-only) for a new board. The historical T01 MVP build omitted `--wifi`. A board still on that build needs a Wi-Fi-enabled signed baseline installed and verified before its first cloud update. Back up the board before any USB re-provisioning.

1. **Identify.** Run `bg status` on each board. Check role, tag ID, version and `confirmed=1`. On T01, run `bg imu` and `bg vibrate`; observe motion and feel the pulse.
2. **SOS.** Wait for C01 to see T01's BLE heartbeat. Monitor both USB consoles and hold the tag's Wio USER button for about 1.5 s. Look for `USER SOS queue result=0` on T01 and `SOS received` on C01.
3. **GATHER.** Hold C01's Wio USER for about 1.5 s. It queues individual requests for tags seen since boot, including ones whose BLE heartbeats have since gone missing. Confirm one short pulse on T01, `GATHER vibration started` on T01, and `GATHER confirmed` on C01. An ACK means the vibration driver accepted the request. Retransmission of the same request ACKs it again without replaying the vibration.
4. **GNSS.** Run `bg gnss` twice, a few seconds apart. Increasing `rx_bytes` and `valid` prove UART reception. Wait for `FIX_REPORTED` on T01 before testing the map.
5. **Roll call.** Connect the Web client to `BG-C01` and wait until T01 appears. Click Roll call once and check the last-location time. For a USB-only trigger run `bg locate` on C01 and look for `LOCATE complete tag=T01 ... fix=1`.
6. **Fleet.** Provision C01 per the [Memfault guide](en/FLEET_MANAGEMENT.md). Run `mflt test heartbeat` and look for `Wi-Fi telemetry upload: … bytes` with a positive count.

```sh
.venv/bin/python tools/bg_serial.py --port "$TAG_PORT" command bg status
.venv/bin/python tools/bg_serial.py --port "$COUNSELOR_PORT" monitor --seconds 60
# Single-tag GATHER, with the counselor serial monitor closed:
.venv/bin/python tools/bg_serial.py --port "$COUNSELOR_PORT" command bg gather 1
# Roll call, with the counselor serial monitor closed:
.venv/bin/python tools/bg_serial.py --port "$COUNSELOR_PORT" command bg locate
```

## C01 motor test

With C01 built using `--haptics`, use `bg vibrate` for one direct
pulse. Commands `bg cue sos`, `bg cue fall` and `bg cue missing`
exercise the three inputs to the local motor worker without generating
LoRa or Web events. Confirm one pulse per queued input. Then repeat with
real tag events for the full checkoff.

## Wi-Fi OTA

1. **Provision.** Verify `bg status` reports the intended device and `confirmed=1`. Configure each device's 2.4 GHz Wi-Fi and Memfault access with the [Fleet provisioning guide](en/FLEET_MANAGEMENT.md#2-install-and-provision).
2. **Target.** Upload the role's `firmware/zephyr/zephyr.signed.bin` and matching ELF to Memfault. Tag IDs are compiled into the images. Give each tag image a distinct release version and target only the matching device using its cohort.
3. **Install.** For C01, disconnect the Web BLE session before requesting `bg_wifi check`. The current firmware defers the download while a BLE client is connected. Wait for Wi-Fi OTA progress and reboot.
4. **Verify.** Check the new version, device ID and `confirmed=1` via `bg status` and check the updated version in Memfault. Reconnect the Web client on C01 after confirmation using its existing bond. See [C01 connection recovery](WEB_ROLL_CALL.md#c01-connect-and-recover-1620).

## T01 GPS follow-up

1. **Stacked boards.** Full-header mounting connects GPS `WUP` to D0. The `--tag-position` overlay keeps D0 pulled up as an input and removes the IMU's Saleae marker from that pin. Older Seeed modules route GPS `RST` to D10, which shares Wio SPI MOSI. The revised module routes it to D2. Check your actual board revision. [Seeed change record](https://www.seeedstudio.com/L76K-GNSS-Module-for-Seeed-Studio-XIAO-p-5864.html)
2. **Continuous bad checksums.** During the bench test, raw bytes arrived but the `invalid` count rose continuously. A full T01 power cycle, with USB and battery power removed, restored valid NMEA. The tag then obtained a fix and returned it in a roll call. Repeat this on fully assembled tags and record occurrences.
3. **Map not updating.** If T01 shows `FIX_REPORTED`, watch C01 for a LoRa LOCATE after the click. If `bg locate` updates the map and the button triggers no LOCATE, check the Web Control write for `op=3` and a fresh request ID.

## Code ownership

| Task | Source |
| --- | --- |
| Wio button and eligible tags | [user_button.c](../firmware/src/input/user_button.c), [roster.c](../firmware/src/roster/roster.c) |
| LoRa messages, retries and vibration | [link.c](../firmware/src/radio/link.c), [exchange.c](../firmware/src/radio/exchange.c), [haptics.c](../firmware/src/actuators/haptics.c) |
| GPS UART driver and application status | [l76k.c](../firmware/src/drivers/l76k.c), [gnss.c](../firmware/src/sensors/gnss.c), [l76k.overlay](../firmware/conf/l76k.overlay) |
| Web GATT and location forwarding | [app_ble.c](../firmware/src/ble/app_ble.c), [wire.c](../firmware/src/protocol/wire.c) |
| D0 marker and GPS wake-up | [lsm6dso.overlay](../firmware/conf/lsm6dso.overlay), [l76k-position.overlay](../firmware/conf/l76k-position.overlay) |
| Fleet Wi-Fi and signed OTA | [wifi_fleet.c](../firmware/src/fleet/wifi_fleet.c), [health.c](../firmware/src/update/health.c) |

See [next steps in the project README](../README.md) for multi-tag testing, the Web UI's no-fix and no-reply states, and update regression.
