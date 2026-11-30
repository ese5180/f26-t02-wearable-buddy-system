# BuddyGuard Firmware Companion

Team 02 · Jet2Holiday

## 目录与职责 / Source map

| Module | Responsibility / 职责 | Start here / 阅读入口 |
| --- | --- | --- |
| Startup | Starts services and coordinates the health loop. / 初始化各服务并协调主循环和健康检查。 | [main.c](../firmware/src/main.c), `main()` |
| Drivers | Own physical I²C, UART and LoRa I/O. / 封装物理总线和 LoRa 收发。 | [lsm6dso_fifo.c](../firmware/src/drivers/lsm6dso_fifo.c), `bg_fifo_decode()` · [l76k.c](../firmware/src/drivers/l76k.c), `bg_l76k_receive()` · [wio_sx1262.c](../firmware/src/drivers/wio_sx1262.c), `bg_radio_driver_send()` |
| Sensors | Collect IMU and GNSS data, report motion and classify possible falls. / 采集 IMU 和 GPS，更新运动状态并判定疑似摔倒。 | [imu.c](../firmware/src/sensors/imu.c), `bg_imu_process_sample()` · [motion.c](../firmware/src/sensors/motion.c), `bg_motion_update()` · [fall_detection.c](../firmware/src/sensors/fall_detection.c), `bg_fall_update()` · [gnss.c](../firmware/src/sensors/gnss.c), `bg_gnss_position()` |
| Input | Routes Wio USER presses and owns the tag's cancellation timer. / 处理 Wio USER 键和摔倒取消倒计时。 | [user_button.c](../firmware/src/input/user_button.c), `bg_user_button_on_press()` / `bg_user_button_on_long_press()` · [fall_alert.c](../firmware/src/input/fall_alert.c), `bg_fall_alert_start()` / `bg_fall_alert_tick()` |
| Actuators | Drives the DRV2605L and queues C01 vibration cues. / 驱动振动马达并调度辅导员端提示。 | [haptics.c](../firmware/src/actuators/haptics.c), `bg_haptics_play()` · [alert_cue.c](../firmware/src/actuators/alert_cue.c), `bg_alert_cue()` |
| BLE | Advertises presence and connects C01 to the web app over GATT. / 标签广播签到，C01 用 GATT 接收网页命令和回传事件。 | [presence.c](../firmware/src/communication/ble/presence.c), `bg_presence_tick()` · [app_ble.c](../firmware/src/communication/ble/app_ble.c), `bg_app_control_write()` / `bg_app_publish_work()` |
| LoRa | Owns queued requests, acknowledgments, retries and duplicate detection. / 管理收发队列、应答、重试和去重。 | [link.c](../firmware/src/communication/lora/link.c), `bg_radio_worker()` / `bg_radio_dispatch()` · [exchange.c](../firmware/src/communication/lora/exchange.c), `bg_radio_exchange_next()` · [history.c](../firmware/src/communication/lora/history.c), `bg_radio_history_seen()` |
| Protocol | Encodes and validates BLE presence and LoRa packets. / 编码和校验 BLE 签到帧及 LoRa 数据包。 | [wire.c](../firmware/src/communication/protocol/wire.c), `bg_presence_decode()` / `bg_radio_frame_valid()` / `bg_incident_position_decode()` · [wire.h](../firmware/include/wire.h) |
| Roster | Tracks which tags are online, missing, recovered or in maintenance. / 维护各标签的签到和离线状态。 | [roster.c](../firmware/src/roster/roster.c), `bg_roster_poll()` |
| Fleet and OTA | Collects diagnostics and stages Memfault downloads in the secondary slot. / 汇总设备诊断，把 OTA 镜像写入备用槽。 | [fleet.c](../firmware/src/fleet/fleet.c), `bg_fleet_poll()` · [wifi_fleet.c](../firmware/src/fleet/wifi_fleet.c), `bg_wifi_cloud_cycle()` / `bg_wifi_update_complete()` |
| Update and recovery | Confirms a healthy trial image and detects stalled threads. / 确认健康的试运行镜像并监测线程卡死。 | [health.c](../firmware/src/update/health.c), `bg_health_cycle()` · [liveness.c](../firmware/src/update/liveness.c), `bg_live_stalled()` / `bg_live_trip()` · [MCUboot settings](../firmware/sysbuild.conf) |
| USB console | Routes bench and maintenance commands to their service APIs. / 将台架验证和维护命令交给对应服务。 | [commands.c](../firmware/src/console/commands.c), `bg_console_command()` · [ble_admin.c](../firmware/src/console/ble_admin.c), `bg_ble_admin_command()` |

## 执行顺序 / Execution paths

1. **签到 / Check-in.** `bg_presence_tick()` → C01 `bg_roster_on_advertisement()` → `bg_roster_poll()`. A timeout queues a BLE Missing event, a vibration cue and a LoRa query. / 签到超时后，C01 给网页发 Missing，并排队振动和 LoRa 查询。
2. **摔倒 / Fall.** `bg_imu_read_batch()` → `bg_imu_process_sample()` → `bg_fall_update()` → `bg_fall_alert_start()`. If the wearer does not cancel within ten seconds, `bg_radio_possible_fall()` queues a LoRa alert. / IMU 判定后先短振等取消，超时才排队发摔倒告警。
3. **告警和坐标 / Alert and location.** C01 `bg_radio_dispatch()` queues a web event and a motor cue, then acknowledges the alert. After the ACK, the tag calls `bg_gnss_position()` and sends a separate result. C01 matches it by tag, sequence and session. / C01 先记告警并回 ACK，标签再发 GPS 结果。定位失败时，网页仍保留告警。
4. **网页、点名和集合 / Web, roll call and gather.** [The web client](../web/index.html) subscribes, writes `SYNC` and parses events in `handleBytes()`. A roll call queues one location request per known tag. A gather ACK follows a successful motor start. / 网页连上后先订阅再同步，点名逐个请求位置，集合在标签启动马达后回 ACK。
5. **OTA.** `bg_wifi_base_window()` enables base Wi-Fi, `bg_wifi_cloud_cycle()` checks Memfault, and `bg_wifi_update_complete()` requests a trial boot after staging the complete image. MCUboot validates it and `bg_health_cycle()` confirms it after a healthy trial. / Wi-Fi 下载完整后请求试运行，MCUboot 验签，应用通过健康检查后确认。

## 共用数据结构 / Shared state and data

| Type | What it carries / 内容 |
| --- | --- |
| [`bg_fall_sample`, `bg_fall_detector`](../firmware/include/fall_detection.h) | A timestamped IMU sample and the state across samples. / 单个带时间戳的样本，以及跨样本维护的摔倒状态机。 |
| [`bg_imu_snapshot`](../firmware/include/imu.h) | The latest motion, capture status and detector counters. / 最近运动状态、采样状态和检测计数。 |
| [`bg_presence_frame`, `bg_position_frame`](../firmware/include/wire.h) | Decoded presence and position fields. Wire encoding is explicit. / 解码后的签到和坐标字段，由协议模块按字节编码。 |
| [`bg_radio_exchange`](../firmware/include/radio_exchange.h) | The current LoRa transaction, deadline and attempt count. / 当前事务、期限和发送次数。 |
| [`struct event`](../firmware/src/communication/ble/app_ble.c) | C01's internal event record. The publisher encodes it as a 20-byte GATT event. / C01 的内部事件，发布时编码为 20 字节的 GATT 数据。 |

## 命名与验证 / Naming and verification

- Project C functions use `bg_<module>_<action>` in snake case. Zephyr's `main()` and Memfault hook names follow their SDK contracts. / 项目 C 函数使用 `bg_<模块>_<动作>`。Zephyr 入口和 Memfault 回调遵循各自的接口。
- Packet types, byte layouts, GATT UUIDs, USB commands and stored settings are compatibility boundaries. / 包类型、字节布局、GATT UUID、USB 命令和持久化设置都是兼容边界。
- Build with [scripts/build.py](../scripts/build.py), compare behavior using [host tests](../tests/fall_detection/run.sh) and [browser tests](../tests/web/test_web_ble.py), and replay IMU data with [bg_fall_replay.py](../tools/bg_fall_replay.py). / 用构建脚本生成不同角色固件，用现有回归测试和 IMU 回放验证改动。
