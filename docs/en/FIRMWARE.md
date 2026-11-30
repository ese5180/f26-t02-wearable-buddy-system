# BuddyGuard firmware explanation

[Optional SparkFun LSM6DSO / IMU guide](IMU_LSM6DSO.md)

[中文](../zh/FIRMWARE.md) · [Reproduction guide](GETTING_STARTED.md)

This describes the 1.5.x source with optional Fleet Management. BLE presence and LoRa frames still use protocol version 1. Build/flash/update commands belong in the reproduction guide; this document explains ownership, data flow and constraints.

## How to read the code

Start with `main.c` and each public header: identify who owns the state and who may call it. Then follow **BLE → roster → queued LoRa QUERY → REPLY** for normal operation, and **BLE SMP → secondary slot → MCUboot → health** for updates. Read byte offsets, retry timing and boot confirmation carefully; ordinary shell wrappers need only a quick pass. Sensor details and UART recovery are optional guides.

Module comments summarize responsibility; interface comments state units and caller restrictions; inline comments explain timing/lifecycle decisions. Implementation stays in one owning module, rather than being repeated in callbacks or shell commands.

## Module map

| Source / public interface | Responsibility |
|---|---|
| `src/main.c` | Startup order and the two-second service loop |
| `src/communication/ble/presence.c` / `include/presence.h` | BLE stack, advertising data, connection lifecycle, heartbeat and maintenance admission |
| `src/roster/roster.c` / `include/roster.h` | Counselor passive scanner and per-tag presence/loss/recovery state; no-op on tags |
| `src/communication/lora/link.c` / `include/radio_link.h` | LoRa event queue, worker, sequences, retries/ACK, role-specific QUERY/REPLY |
| `src/communication/lora/exchange.c` / `include/radio_exchange.h` | Pure transaction deadline/retry/response matching |
| `src/communication/lora/history.c` / `include/radio_history.h` | Bounded recent business-event duplicate history |
| `src/drivers/wio_sx1262.c` / `include/radio_driver.h` | Deferred device initialization, PHY settings, SPI readback and serialized RX/TX |
| `src/sensors/imu.c` / `include/imu.h` | Optional LSM6DSO worker, address detection, six-axis snapshot and freshness |
| `src/sensors/motion.c` / `include/motion.h` | Pure C UNKNOWN/STILL/MOVING classifier |
| `src/communication/protocol/wire.c` / `include/wire.h` | Hardware-independent encoding and frame validation |
| `src/update/health.c` / `include/health.h` | Watchdog, flash-slot readiness and delayed MCUboot confirmation |
| `src/fleet/fleet.c` / `include/fleet.h` | Memfault device identity, USB activity and product metrics |
| `src/fleet/wifi_fleet.c` / `include/wifi_fleet.h` | Wi-Fi provisioning, HTTPS uploads and cloud OTA worker |
| `src/console/commands.c` | USB shell adapter calling service APIs |

`firmware/CMakeLists.txt` lists application modules explicitly. `prj.conf` enables Zephyr services; `Kconfig` defines product/demo parameters; `app.overlay` defines the Wio B2B hardware. `sysbuild.conf` and `sysbuild/mcuboot.conf` configure the signed boot chain. `conf/` contains optional IMU, UART recovery, Fleet and Wi-Fi configuration. `scripts/build.py` generates role/ID/fault settings per build; there are no second, hand-edited role profiles to synchronize.

```mermaid
flowchart TD
    MAIN[main: startup / 2 s loop] --> HEALTH[health: WDT / slot check / confirmation]
    MAIN --> PRES[BLE presence]
    MAIN --> ROSTER[counselor roster]
    ROSTER -->|missing → queued QUERY| LINK[LoRa link worker]
    SHELL[USB shell] --> PRES
    SHELL -->|SOS / QUERY| LINK
    LINK --> DRIVER[Wio driver: SPI / radio PHY]
    LINK --> EXCHANGE[Pure retry / response matching]
    LINK --> HISTORY[Recent duplicate history]
    MAIN --> IMU[Optional IMU worker]
    IMU -->|motion snapshot| LINK
    PRES --> WIRE[wire protocol codec]
    ROSTER --> WIRE
    LINK --> WIRE
    SMP[Zephyr BLE SMP] --> SLOT[secondary flash slot]
    SLOT --> BOOT[MCUboot: verify / test swap / revert]
```

## Execution and ownership

1. Main logs version, role and confirmation state, then arms the **8-second reset watchdog before radio initialization**. Wio uses deferred initialization so an unresponsive BUSY pin cannot hang before the application has watchdog protection.
2. It checks both image slots, initializes Wio (readback must be `0x1424`), enables BLE and starts the counselor scanner when applicable. Failure deliberately waits without watchdog feeds.
3. On an unconfirmed fault-test build, it deliberately stops here without feeding WDT. Otherwise it starts the optional IMU worker, the healthy-runtime timer and the optional Wi-Fi service.
4. Every two seconds it polls the roster, increments the BLE presence sequence and updates advertising. Advertising errors reset the healthy window and withhold the watchdog feed. On successful cycles, it may confirm the image after **15 seconds**, then feeds WDT.

A healthy cycle means these startup checks and BLE loop are working. It does **not** prove successful LoRa delivery, correct sensor data or supervision safety. Image confirmation also requires the demo heartbeat enabled. Disabling heartbeat does not itself reset the healthy timer; this preserves the prior implementation.

**Thread liveness (1.6.25, revised 1.6.26).** The LoRa worker, the IMU worker and the system work queue each report progress every loop (`src/update/liveness.c`); main arms all three right after starting them. If LoRa or IMU has not reported for `CONFIG_BUDDYGUARD_STALL_SECONDS` (default 15 s; the work queue gets four times that), the main loop logs `STALL: <thread> ...`, marks the Memfault reboot reason, saves any SOS / possible-fall alert that never finished an exchange (`bg_lora/unsent`; a stale key is deleted), and reboots. The trip is latched: main never feeds the 8 s watchdog again, so a thread that wakes up later cannot cancel the reset. After boot the LoRa worker resends the saved alerts with a new boot session, so C01 shows them as new alerts. This was added after a tag whose LoRa worker stopped inside the Zephyr radio driver kept running for minutes with SOS and fall alerts stuck in its queue. Repeated alerts of the same type are merged while one is still waiting (bookkeeping under one spinlock), so the urgent queue never fills with copies. `bg live` shows each thread's age; `bg live hang lora` blocks the LoRa loop on purpose to test the reset. Known gaps: an alert whose three attempts all fail in the driver (fast failure, no hang) is still dropped; persistence needs settings, which are loaded only in Wi-Fi builds.

**I2C recovery and motor (1.6.25, revised 1.6.26).** The LSM6DSO and the DRV2605 share I2C0. A slave interrupted mid-byte (shock on the wiring, MCU reset during a transfer) can hold SDA low; an MCU reset does not clear it because the slaves stay powered. The IMU worker calls `i2c_recover_bus()` after ten consecutive failed reads and, every 10 s, while the IMU cannot be found at all. The DRV2605 is initialized by Zephyr at boot exactly as before. If that failed, the main thread (never the LoRa thread or the fall prompt) reads its STATUS register at boot and every 30 s; when a DRV2605 (ID 3) or DRV2605L (ID 7) answers, the firmware drives the same ERM effect through direct register writes. DRV2604/DRV2604L (IDs 4/6) have no ROM library and are only reported. `bg haptics` shows the I2C result, chip ID, driver state and path. The fall confirmation prompt runs on its own work queue, not the system work queue, because the SX1262 driver completes LoRa transmissions there.

The LoRa worker has its own 3072-byte stack, priority 5 and an eight-entry request queue. It starts only after the radio passes initialization. **Only that worker calls runtime radio send/receive**, preventing simultaneous LoRa transactions from shell/main. Shell SOS/QUERY only enqueue requests and may return an error if full. BLE callbacks use atomics for connection/restart state; the scanner publishes last-seen/sequence/maintenance atomics consumed by main. The roster fields are individual atomic values, not a transactional snapshot. Presence sequence increments even during a connected SMP session, but those advertisements are paused.

When BLE disconnects, advertising restarts after the connection object is recycled. Stopping a connectable advertisement also recycles an internally reserved connection, so the callback must distinguish an actual disconnection; unconditionally restarting would cause an advertising loop.

## Roles and roster state

Tag IDs are 1–3; counselor ID is 200. Tags advertise and send LoRa STATUS. C01 advertises for management, passively scans tag presence, ACKs events and requests missing-tag status. This is **counselor-to-tag supervision**, not implemented child-to-child pairing.

A previously unseen tag is ignored until a valid first frame. C01 emits ONLINE on first observation. Only a **changed sequence number** refreshes last-seen time; duplicate advertisements do not extend presence. In normal mode, age greater than 8000 ms emits BLE MISSING once and queues a LoRa QUERY. Two-second polling adds detection latency (approximately 8–10 seconds on the bench). A fresh BLE frame emits RECOVERED. LoRa REPLY is logged separately and cannot clear missing-BLE status.

The scanner disables controller duplicate filtering (`BT_LE_SCAN_OPT_NONE`) so changed heartbeat payloads from the same address reach the application. The application performs its own sequence filtering.

If the latest tag frame has its maintenance flag set, the roster uses 600 seconds instead. The maintenance window admits BLE SMP connections for 300 seconds after boot on non-Wi-Fi tags (`bg maintenance 0..600` overrides it). From 1.6.23, Wi-Fi builds start with no window, because they update from Memfault over Wi-Fi and never expose SMP; the Web page shows them ONLINE from the first heartbeat instead of 维护中 for five minutes. A Wi-Fi OTA download still raises the flag while it runs. A connected transfer can finish after the admission deadline. The flag and bounded grace reduce expected-update false alarms but do not guarantee an alarm-free update. Normal frames restore the short timeout.

## On-air formats

All multibyte payload numbers below use little endian. No child names or coordinates are included. LoRa carries an optional motion classification; raw six-axis readings stay in local logs.

### BLE manufacturer data (8 bytes)

| Offset | Size | Meaning |
|---|---|---|
| 0 | 2 | `FF FF`, laboratory company placeholder |
| 2 | 1 | Protocol = 1 |
| 3 | 1 | Device ID |
| 4 | 2 | Presence sequence, wraps at 65535 |
| 6 | 1 | Flags: bit 0 maintenance; bit 1 image unconfirmed |
| 7 | 1 | Role: 1 tag; 2 counselor |

The legacy advertising payload totals 31 bytes: flags, SMP service UUID and manufacturer field. Maintenance scan response includes the device name. Outside maintenance, advertising is non-connectable; names are not supplied in scan response. `wire.c` roster decoding requires exact size/company/protocol, role tag, ID1–3 and no undefined flags. `tools/bg_ble.py` decodes the six manufacturer bytes **after** the company ID, as supplied by Bleak, and historically accepts other nonzero tag IDs; the deployed roster intentionally limits the demo to three tags.

### LoRa application frame (12 bytes)

| Offset | Size | Meaning |
|---|---|---|
| 0 | 2 | ASCII `BG` |
| 2 | 1 | Protocol = 1 |
| 3 | 1 | STATUS=1, ACK=2, SOS=3, QUERY=4, REPLY=5, GATHER=6 |
| 4 | 1 | Target/source tag ID1–3 |
| 5 | 1 | ACK: acknowledged message type. Legacy 0 is accepted for older transactions. GATHER requires 6. Other messages: 0. |
| 6 | 2 | Radio sequence, independent of BLE sequence |
| 8 | 1 | Motion: 0 UNKNOWN, 1 STILL, 2 MOVING |
| 9 | 1 | Clasp, 0 = UNKNOWN |
| 10 | 2 | Battery, `FFFF` = unavailable |

Validation checks exact size/magic/protocol, known type and ID range; it does not authenticate senders or prevent replay. STATUS first becomes due about three seconds after worker startup and then ten seconds after the preceding STATUS starts, subject to queued transactions. STATUS/SOS/REPLY/GATHER expect ACK within 600 ms; QUERY expects matching REPLY within 1500 ms. All have at most three attempts with the same sequence and deterministic tag/sequence backoff. Driver-send errors also consume an attempt and remain bounded. For the [gather cue](../MVP_HARDWARE.md#lora-gather-cue--lora-集合提示), the destination tag records the request after the motor driver accepts playback.

`exchange.c` holds one transaction; it never sleeps or calls hardware. `link.c` continues dispatching all valid packets while waiting/backing off, using the established200 ms receive window. Timeouts can have one window of scheduling delay. Other STATUS/SOS frames are reported and ACKed while a query waits. A tag can defer one query response while its current transmission completes; duplicate query retries coalesce. `history.c` retains the last16 `(tag,type,sequence)` identities; duplicates are still ACKed but do not repeat business logs. This bounded cache is not replay protection. New nonzero ACK byte5 values disambiguate message type; zero-valued legacy ACKs are accepted for rolling upgrades with weaker type matching.

`bg radio` exposes completion, exhaustion, interleaved receive, duplicate and queue-drop counters. `tx_attempts` counts scheduled transaction sends, excluding immediate ACKs. The radio remains half-duplex: local TX cannot simultaneously receive, and losses can still occur. Finite retry exhaustion is reported rather than interpreted as proof of a child's state.

## Hardware and radio settings

| Signal | ESP32S3 GPIO |
|---|---|
| SPI SCK / MISO / MOSI | 7 / 8 / 9 (board pinctrl) |
| NSS / RESET | 41 / 42 |
| BUSY / DIO1 | 40 / 39 |
| Antenna enable | 38 |

In Devicetree, GPIO32–53 use `gpio1` offsets 0–21; e.g. GPIO41 is `gpio1 9`. Keep upstream GPIO register definitions unchanged. SPI max is 2 MHz. Wio uses DIO2 TX switching, DIO3 TCXO at 3.0 V with 10 ms startup, and explicit **DC-DC** regulator mode. These settings target the ESP32S3 B2B kit, not a different XIAO/radio module variant.

PHY: 915 MHz, SF7, BW125 kHz, CR4/5, preamble8, private network, normal IQ, TX4 dBm. Both ends must match. Driver initialization reads registers `0x0740..0x0741` for private sync word `0x1424`; `0xffff` previously indicated the incorrectly seated B2B connection. A correct readback checks SPI communication, not antenna/range performance. Send always attempts to return the radio to RX mode. See [the module datasheet](https://files.seeedstudio.com/products/SenseCAP/Wio_SX1262/Wio-SX1262_Module_Datasheet.pdf).

## Signed updates and storage

`sysbuild` builds MCUboot plus the application. MCUboot uses ECDSA-P256, primary validation and **swap using move**. The build script supplies a private key from outside Git; only the public verification key is embedded. The host sends the signed application through BLE SMP into secondary flash, marks it for **test**, and resets. MCUboot verifies it, swaps the test image into primary, and preserves a return path. The application confirms itself only after its health window. An unconfirmed failed image resets through WDT and MCUboot reverts to the prior confirmed image. The host never confirms an image.

| Region | Offset | Allocated size |
|---|---|---|
| MCUboot | `0x000000` | `0x10000` |
| System reservation | `0x010000` | `0x10000` |
| Primary slot | `0x020000` | `0x150000` = 1,376,256 bytes |
| Secondary slot | `0x170000` | `0x150000` = 1,376,256 bytes |

Physical flash is 8 MiB. Additional upstream reservations follow the listed regions; generated `zephyr.dts` is authoritative. Slots include image header/trailer/swap overhead; usable payload is smaller than allocation. Do not change the partition map as part of routine OTA. `buddyguard-build.json` records actual signed file size/hash; file size is neither partition capacity nor RAM usage. Inspect generated build outputs for final bootloader size.

Signature checking provides application-image authenticity relative to this lab bootloader. **ESP hardware secure-boot eFuses and flash encryption are not enabled**. The development USB loader remains available. BLE SMP access is unpaired/unauthenticated at transport level; a signed image does not authorize the person opening management commands. Wrong-role images signed by the team key are also trusted. No anti-rollback version policy has been configured. Do not describe this as a locked-down production device.

## Shell and host tools

| Command | Meaning |
|---|---|
| `bg status` | Version, role, ID, BLE sequence, connection, maintenance and confirmation |
| `bg radio` | Transaction completion/exhaustion, interleaved RX, duplicate and queue counters |
| `bg maintenance 0..600` | Set management connection admission deadline |
| `bg heartbeat on/off` | Enable/stop BLE presence only; LoRa remains active |
| `bg sos` | Tag: enqueue SOS |
| `bg query 1..3` | Counselor: enqueue one status query |
| `bg reboot` | Cold reset |
| `bg live` | Progress age and limit of the LoRa, IMU and work-queue threads (1.6.25) |
| `bg live hang lora` | Test: block the LoRa loop; the MCU must reset by itself |
| `bg haptics` | Probe DRV2605 at 0x5a: I2C result, chip ID, driver init, playback path |
| `bg fall test [on [mg]\|off]` | Desk test profile for fall detection (1.6.24) |

`tools/bg_serial.py` operates USB shell/logging; use `command --no-read` when a monitor already owns RX. `tools/bg_ble.py` handles discovery, SMP images/upload/test/reset/guarded-secondary-cleanup and the combined update flow, capped at 244-byte packets by default. `scripts/backup_flash.py` creates external full-flash backups; `flash_initial.py` performs destructive initial provisioning; `build.py` pins workspace/role/signing inputs and verifies the output. Historical test harnesses and long captures are maintained locally rather than shipped in the reproduction package. Use the build report and the two-board demo to check a new setup; the retained validation summary describes earlier hardware results.

## Fleet diagnostics and Wi-Fi updates

`fleet.c` exposes the device's running build identity and snapshots of existing services to the Memfault SDK. The SDK collects Zephyr metrics, reboot reasons and coredumps. `wifi_fleet.c` runs the Wi-Fi and HTTPS work in a separate thread. The worker uploads diagnostics, looks up compatible releases and streams the application to secondary before requesting a test boot. MCUboot validates the signature and the existing application health module confirms the trial. The SDK's coredump backend reserves space at the end of secondary. See the [Fleet Management guide](FLEET_MANAGEMENT.md) for profiles, provisioning and demo steps.

## Implemented scope and limits

Implemented: optional SparkFun LSM6DSO sensing with `--imu` (see linked IMU guide); two-board BLE presence/roster; LoRa STATUS/SOS/ACK/QUERY/REPLY; serial demo controls; signed BLE test updates, interruption/resume, rejection and watchdog revert. Consult [the dated validation record](../VALIDATION.md) for exactly which version/test was observed.

Pending: actual buddy pairing; full three-tag concurrent operation; clasp, vibration, battery and GNSS integration; field range and collision testing; authenticated/replay-resistant business frames; authorized management; rotating session IDs. IDs are currently static. Absence of GPS does not make radio identifiers private. Sensors must report real values or UNKNOWN; do not insert simulated data into a real alert.

To extend the firmware, keep sensor hardware in a dedicated driver/service and expose a snapshot to the protocol producer; version the protocol when its meaning changes. Do not place SPI access in shell callbacks, block BLE callbacks, or make a second thread operate the LoRa device. Add security/pairing/range requirements before presenting the prototype as child-safety equipment.

## Optional MCUboot UART recovery

`--serial-recovery` adds a separate bootloader-level SMP server on UART0 (D6 TX/GPIO43, D7 RX/GPIO44). The pinned MCUboot Kconfig needs the automatically applied threading prerequisite; the resulting bootloader is63,728 bytes and retains the existing partitions/team public root. The host probes frequently during reset entry, then allows longer image-hash replies. It writes primary directly, so it does not use BLE test activation or preserve that primary during an interrupted transfer. See the [complete UART procedure](UART_RECOVERY.md) and dated evidence.
