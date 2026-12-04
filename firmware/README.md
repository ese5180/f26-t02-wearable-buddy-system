# Firmware source map

Start with [main.c](src/main.c), then the interfaces under [include/](include/). Each service owns its state; the radio worker alone owns runtime LoRa hardware access. MCUboot is a pinned external workspace dependency, configured under [sysbuild/](sysbuild/) and [conf/](conf/).

## Device firmware

| Topic | Implementation | Learning guide |
|---|---|---|
| BLE presence | [presence.c](src/ble/presence.c), [roster.c](src/roster/roster.c) | [Firmware guide](../docs/en/FIRMWARE.md) |
| Web GATT and GPS roll call | [app_ble.c](src/ble/app_ble.c), [link.c](src/radio/link.c), [wire.c](src/protocol/wire.c) | [Web protocol](../docs/WEB_ROLL_CALL.md) |
| LoRa receive/retry | [link.c](src/radio/link.c), [exchange.c](src/radio/exchange.c), [history.c](src/radio/history.c) | [On-air formats](../docs/en/FIRMWARE.md#on-air-formats) |
| Wire format | [wire.c](src/protocol/wire.c), [wire.h](include/wire.h) | [Field tables](../docs/en/FIRMWARE.md#on-air-formats) |
| Wio radio hardware | [wio_sx1262.c](src/drivers/wio_sx1262.c) | [Full setup](../docs/en/GETTING_STARTED.md) |
| Wio USER | [user_button.c](src/input/user_button.c), [roster.c](src/roster/roster.c) | [MVP handoff](../docs/MVP_HARDWARE.md) |
| IMU | [imu.c](src/sensors/imu.c), [motion.c](src/sensors/motion.c) | [IMU guide](../docs/en/IMU_LSM6DSO.md) |
| GNSS | [L76K UART driver](src/drivers/l76k.c), [GNSS status service](src/sensors/gnss.c) | [MVP hardware](../docs/MVP_HARDWARE.md) |
| Haptics | Zephyr `ti,drv2605` driver, [effect service](src/actuators/haptics.c) | [MVP hardware](../docs/MVP_HARDWARE.md) |
| Signed update and confirmation | [health.c](src/update/health.c), [MCUboot config](sysbuild/mcuboot.conf) | [Security checkoff](../docs/en/FIRMWARE_SECURITY_CHECKOFF.md) |
| Fleet diagnostics | [fleet.c](src/fleet/fleet.c), [fleet.conf](conf/fleet.conf) | [Operations and metrics](../docs/en/FLEET_MANAGEMENT.md) |
| Wi-Fi cloud OTA | [wifi_fleet.c](src/fleet/wifi_fleet.c), [wifi.conf](conf/wifi.conf) | [Fleet guide](../docs/en/FLEET_MANAGEMENT.md) |
| USB commands | [commands.c](src/console/commands.c) | [Host tool](../tools/bg_serial.py) |

## Host commands

| Task | Entry point | Python environment |
| --- | --- | --- |
| Configure, build and sign | [scripts/build.py](../scripts/build.py) | West workspace |
| Back up and provision a board | [backup_flash.py](../scripts/backup_flash.py), [flash_initial.py](../scripts/flash_initial.py) | West workspace |
| Install the recovery bootloader | [install_recovery_bootloader.py](../scripts/install_recovery_bootloader.py) | West workspace |
| Update or inspect the image over BLE | [bg_ble.py](../tools/bg_ble.py) | Repository |
| Read logs and send shell commands | [bg_serial.py](../tools/bg_serial.py) | Repository |
| Set up board Wi-Fi | [bg_wifi.py](../tools/bg_wifi.py) | Repository |
| Relay Memfault diagnostics from USB | [bg_fleet.py](../tools/bg_fleet.py) | Repository |
| Restore an image through MCUboot UART | [bg_uart_recovery.py](../tools/bg_uart_recovery.py) | Repository, with West workspace `imgtool` for uploads |

The two Python environments are defined in the [setup guide](../docs/en/GETTING_STARTED.md). MCUboot, Zephyr BLE SMP and the Memfault SDK are workspace dependencies. The project's source covers device behavior, build profiles, hardware configuration and host workflows. See [validation](../docs/VALIDATION.md) for the corresponding hardware checks.

## FIFO and fall confirmation

`src/drivers/lsm6dso_fifo.c` owns tagged FIFO acquisition and timing.
`src/sensors/fall_detection.c` contains the pure fixed-rule classifier.
`src/sensors/imu.c` owns acquisition, static captures and the classifier integration.
`src/input/fall_alert.c` owns the local vibration countdown and cancellation.
See [configuration, protocol and tests](../docs/FALL_DETECTION.md).
