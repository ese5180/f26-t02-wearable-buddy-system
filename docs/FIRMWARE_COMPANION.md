# BuddyGuard Firmware Companion

Team 02 · Jet2Holiday

## 目录与职责 / Source map

`firmware/src/` keeps four module folders and the `main.c` entry point.
`firmware/src/` 分成四个模块，`main.c` 是启动入口。

| Folder / 目录 | File and key functions / 文件与关键函数 |
| --- | --- |
| Startup / 启动 | [main.c](../firmware/src/main.c) · `main()` initializes services and runs the health loop. / 初始化服务并协调主循环。 |
| Communication / 通信 | [presence.c](../firmware/src/communication/presence.c) · `bg_presence_tick()` advertises check-ins, `bg_roster_poll()` tracks missing tags. / BLE 签到与标签名单。 |
| Communication / 通信 | [app_ble.c](../firmware/src/communication/app_ble.c) · `bg_app_control_write()` handles web commands, `bg_app_publish_work()` sends GATT events. / 网页命令和事件。 |
| Communication / 通信 | [link.c](../firmware/src/communication/link.c) · `bg_radio_worker()` sends and receives LoRa, `bg_radio_dispatch()` handles incoming packets. / LoRa 队列、收发与分流。 |
| Communication / 通信 | [protocol.c](../firmware/src/communication/protocol.c) · `bg_radio_frame_valid()`, `bg_radio_exchange_next()`, `bg_radio_history_seen()` validate, retry and deduplicate packets. / 帧格式、重试和去重，可在电脑上测试。 |
| Drivers / 驱动 | [wio_sx1262.c](../firmware/src/drivers/wio_sx1262.c) · `bg_radio_driver_send()` operates the physical radio. / 直接操作 LoRa 射频芯片。 |
| Drivers / 驱动 | [lsm6dso_fifo.c](../firmware/src/drivers/lsm6dso_fifo.c) · `bg_fifo_decode()` decodes sensor-timed IMU samples. / 解析 FIFO 样本。 |
| Drivers / 驱动 | [haptics.c](../firmware/src/drivers/haptics.c) · `bg_haptics_play()` triggers the motor, `bg_alert_cue()` queues counselor vibration. / 马达驱动与辅导员提示队列。 |
| Sensors / 传感器 | [imu.c](../firmware/src/sensors/imu.c) · `bg_imu_process_sample()` feeds the algorithm and starts the fall prompt. / 连起取样、判断和确认提示。 |
| Sensors / 传感器 | [motion.c](../firmware/src/sensors/motion.c) · `bg_motion_update()` reports movement, `bg_fall_update()` classifies possible falls. / 普通运动和摔倒是两个独立判断，共用纯 C 文件。 |
| Sensors / 传感器 | [gnss.c](../firmware/src/sensors/gnss.c) · The UART interrupt validates NMEA, `bg_gnss_position()` returns a recent fix. / 从串口收 NMEA、缓存并返回近期定位。 |
| System / 系统 | [input.c](../firmware/src/system/input.c) · `bg_user_button_on_press()`, `bg_user_button_on_long_press()` handle USER, and `bg_fall_alert_start()` starts the cancellation timer. / 短按取消，长按 SOS 或集合。 |
| System / 系统 | [console.c](../firmware/src/system/console.c) · `bg_console_command()` and `bg_ble_admin_command()` route USB commands. / 串口操作和配对恢复。 |
| System / 系统 | [fleet.c](../firmware/src/system/fleet.c) · `bg_fleet_poll()` monitors docking, `bg_wifi_cloud_cycle()` handles diagnostics and OTA. / 设备监测、云端诊断和下载。 |
| System / 系统 | [health.c](../firmware/src/system/health.c) · `bg_health_cycle()` confirms trial images, `bg_live_stalled()` detects stalls. / 试运行确认、线程监测和看门狗。 |

## 执行顺序 / Execution paths

1. **签到 / Check-in.** `bg_presence_tick()` → C01 `bg_roster_on_advertisement()` → `bg_roster_poll()`. A timeout queues a BLE Missing event, a vibration cue and a LoRa query. / 签到超时后，C01 给网页发 Missing，并排队振动和 LoRa 查询。
2. **摔倒 / Fall.** `bg_imu_read_batch()` → `bg_imu_process_sample()` → `bg_fall_update()` → `bg_fall_alert_start()`. If the wearer does not cancel within ten seconds, `bg_radio_possible_fall()` queues a LoRa alert. / IMU 判定后先短振等取消，超时才排队发摔倒告警。
3. **告警和坐标 / Alert and location.** C01 `bg_radio_dispatch()` queues a web event and a motor cue, then acknowledges the alert. After the ACK, the tag calls `bg_gnss_position()` and sends a separate result. C01 matches it by tag, sequence and session. / C01 先记告警并回 ACK，标签再发 GPS 结果。定位失败时，网页仍保留告警。
4. **网页、点名和集合 / Web, roll call and gather.** [The web client](../web/index.html) subscribes, writes `SYNC` and parses events in `handleBytes()`. A roll call queues one location request per known tag. A gather ACK follows a successful motor start. / 网页连上后先订阅再同步，点名逐个请求位置，集合在标签启动马达后回 ACK。
5. **OTA.** `bg_wifi_base_window()` enables base Wi-Fi, `bg_wifi_cloud_cycle()` checks Memfault, and `bg_wifi_update_complete()` requests a trial boot after staging the complete image. MCUboot validates it and `bg_health_cycle()` confirms it after a healthy trial. / Wi-Fi 下载完整后请求试运行，MCUboot 验签，应用通过健康检查后确认。

## 共用数据结构 / Shared state and data

| Type | What it carries / 内容 |
| --- | --- |
| [`bg_fall_sample`, `bg_fall_detector`](../firmware/include/motion.h) | A timestamped IMU sample and the state across samples. / 单个带时间戳的样本，以及跨样本维护的摔倒状态机。 |
| [`bg_imu_snapshot`](../firmware/include/imu.h) | The latest motion, capture status and detector counters. / 最近运动状态、采样状态和检测计数。 |
| [`bg_presence_frame`, `bg_position_frame`](../firmware/include/protocol.h) | Decoded presence and position fields. Wire encoding is explicit. / 解码后的签到和坐标字段，由协议模块按字节编码。 |
| [`bg_radio_exchange`](../firmware/include/protocol.h) | The current LoRa transaction, deadline and attempt count. / 当前事务、期限和发送次数。 |
| [`struct event`](../firmware/src/communication/app_ble.c) | C01's internal event record. The publisher encodes it as a 20-byte GATT event. / C01 的内部事件，发布时编码为 20 字节的 GATT 数据。 |

## 命名与验证 / Naming and verification

- Project C functions use `bg_<module>_<action>` in snake case. Zephyr's `main()` and Memfault hook names follow their SDK contracts. / 项目 C 函数使用 `bg_<模块>_<动作>`。Zephyr 入口和 Memfault 回调遵循各自的接口。
- Packet types, byte layouts, GATT UUIDs, USB commands and stored settings are compatibility boundaries. / 包类型、字节布局、GATT UUID、USB 命令和持久化设置都是兼容边界。
- Build with [scripts/build.py](../scripts/build.py), compare behavior using [host tests](../tests/fall_detection/run.sh) and [browser tests](../tests/web/test_web_ble.py), and replay IMU data with [bg_fall_replay.py](../tools/bg_fall_replay.py). / 用构建脚本生成不同角色固件，用现有回归测试和 IMU 回放验证改动。
