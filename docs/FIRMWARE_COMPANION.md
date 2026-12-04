# BuddyGuard Firmware Companion

Team 02 · Jet2Holiday

## Source map

`firmware/src/` groups files by feature. `devices/` contains the IMU, GPS and motor. `communication/` contains BLE and LoRa, including the radio chip interface. `system/` contains board management.

The three `imu*` files form one pipeline. The FIFO file delivers samples, `imu.c` manages acquisition and passes samples to the detector, and `imu_detection.c` runs the rules as pure C so recorded samples can be replayed on a computer.

| Folder | File and key functions |
| --- | --- |
| Startup | [main.c](../firmware/src/main.c) · `main()` initializes services and runs the health loop. |
| Communication | [ble_presence.c](../firmware/src/communication/ble_presence.c) · `bg_presence_tick()` advertises check-ins, `bg_roster_poll()` tracks missing tags. |
| Communication | [ble_app.c](../firmware/src/communication/ble_app.c) · `bg_app_control_write()` handles web commands, `bg_app_publish_work()` sends GATT events. |
| Communication | [lora_link.c](../firmware/src/communication/lora_link.c) · `bg_radio_worker()` sends and receives LoRa, `bg_radio_dispatch()` handles incoming packets. |
| Communication | [protocol.c](../firmware/src/communication/protocol.c) · `bg_radio_frame_valid()`, `bg_radio_exchange_next()`, `bg_radio_history_seen()` validate, retry and deduplicate packets. |
| Communication | [lora_sx1262.c](../firmware/src/communication/lora_sx1262.c) · `bg_radio_driver_send()` operates the physical radio. |
| Devices | [imu.c](../firmware/src/devices/imu.c) · `bg_imu_process_sample()` feeds the algorithm and starts the fall prompt. |
| Devices | [imu_detection.c](../firmware/src/devices/imu_detection.c) · `bg_motion_update()` reports movement, `bg_fall_update()` classifies possible falls. |
| Devices | [imu_lsm6dso_fifo.c](../firmware/src/devices/imu_lsm6dso_fifo.c) · `bg_fifo_decode()` decodes sensor-timed IMU samples. |
| Devices | [gnss.c](../firmware/src/devices/gnss.c) · The UART interrupt validates NMEA, `bg_gnss_position()` returns a recent fix. |
| Devices | [haptics.c](../firmware/src/devices/haptics.c) · `bg_haptics_play()` triggers the motor, `bg_alert_cue()` queues counselor vibration. |
| System | [input.c](../firmware/src/system/input.c) · `bg_user_button_on_press()`, `bg_user_button_on_long_press()` handle USER, and `bg_fall_alert_start()` starts the cancellation timer. |
| System | [console.c](../firmware/src/system/console.c) · `bg_console_command()` and `bg_ble_admin_command()` route USB commands. |
| System | [fleet_ota.c](../firmware/src/system/fleet_ota.c) · `bg_fleet_poll()` monitors docking, `bg_wifi_cloud_cycle()` handles diagnostics and OTA. |
| System | [health.c](../firmware/src/system/health.c) · `bg_health_cycle()` confirms trial images, `bg_live_stalled()` detects stalls. |

## Execution paths

1. **Check-in.** `bg_presence_tick()` → C01 `bg_roster_on_advertisement()` → `bg_roster_poll()`. A timeout queues a BLE Missing event, a vibration cue and a LoRa query.
2. **Fall.** `bg_imu_read_batch()` → `bg_imu_process_sample()` → `bg_fall_update()` → `bg_fall_alert_start()`. If the wearer does not cancel within ten seconds, `bg_radio_possible_fall()` queues a LoRa alert.
3. **Alert and location.** C01 `bg_radio_dispatch()` queues a web event and a motor cue, then acknowledges the alert. After the ACK, the tag calls `bg_gnss_position()` and sends a separate result. C01 matches it by tag, sequence and session.
4. **Web, roll call and gather.** [The web client](../web/index.html) subscribes, writes `SYNC` and parses events in `handleBytes()`. A roll call queues one location request per known tag. A gather ACK follows a successful motor start.
5. **OTA.** `bg_wifi_base_window()` enables base Wi-Fi, `bg_wifi_cloud_cycle()` checks Memfault, and `bg_wifi_update_complete()` requests a trial boot after staging the complete image. MCUboot validates it and `bg_health_cycle()` confirms it after a healthy trial.

## Shared state and data

| Type | What it carries |
| --- | --- |
| [`bg_fall_sample`, `bg_fall_detector`](../firmware/include/imu_detection.h) | A timestamped IMU sample and the state across samples. |
| [`bg_imu_snapshot`](../firmware/include/imu.h) | The latest motion, capture status and detector counters. |
| [`bg_presence_frame`, `bg_position_frame`](../firmware/include/protocol.h) | Decoded presence and position fields. Wire encoding is explicit. |
| [`bg_radio_exchange`](../firmware/include/protocol.h) | The current LoRa transaction, deadline and attempt count. |
| [`struct event`](../firmware/src/communication/ble_app.c) | C01's internal event record. The publisher encodes it as a 20-byte GATT event. |

## Naming and verification

- Project C functions use `bg_<module>_<action>` in snake case. Zephyr's `main()` and Memfault hook names follow their SDK contracts.
- Packet types, byte layouts, GATT UUIDs, USB commands and stored settings are compatibility boundaries.
- Build with [scripts/build.py](../scripts/build.py), compare behavior using [host tests](../tests/fall_detection/run.sh) and [browser tests](../tests/web/test_web_ble.py), and replay IMU data with [bg_fall_replay.py](../tools/bg_fall_replay.py).

### Cleanup parity check

Baseline

| Check | Result |
| --- | --- |
| Source audit | After normalizing function names and LoRa driver calls, 200 function bodies match. The remaining runtime edits are the shared position codec and the inlined GNSS read/stat wrappers. |
| IMU | Motion state and fall decisions match across 20 normal and desk-profile scenarios, covering 19,756 samples. Both revisions pass the host tests and produce the same result for the saved stationary capture. |
| Wireless | 980 encoded position packets and 19,604 decode checks match. The browser passed nine mock-GATT regressions. |
| Board configuration | The application and MCUboot generated matching Kconfig and devicetree for the full tag, full counselor, minimal tag and Fleet-only counselor. |
| Signed builds | Both revisions build and validate for all four profiles with the same signing identity. MCUboot binaries differ only in the embedded build time and its checksum/digest. |

Some log source tags were grouped when files were merged. A physical two-board
run is still needed to verify radio, vibration, positioning and OTA together.
