# 3.11 MVP Demo · 完成与验收清单

Team 02 · Jet2Holiday · BuddyGuard

**已实测。** T01 `1.6.18` 和 C01 `1.6.20` 各自通过了签名试启动。T01 实测短按取消、超时发摔倒包及手动 SOS。C01 在 `1.6.19` 实测马达排队、LoRa 三次查询上限及 Memfault 遥测。两板也曾在 Web 显示 T01 在线。C01 升到 `1.6.20` 后保留两条旧配对及 Wi-Fi，已恢复广播，升级后加密订阅和 SYNC 待验收。 [实测记录](VALIDATION.md) · [硬件复现](MVP_HARDWARE.md)

**本轮验收。** 老师默认要求至少两台设备。团队的 SRS 01 另外要求 C01 同时监控三枚标签，因此准备 C01 + T01/T02/T03 四台。现场保留 BLE 签到、LoRa P2P 星型通信和 C01 到 Web 的 BLE 连接。基地通过 Wi-Fi／HTTPS 连接 Memfault，完成诊断和签名 OTA。 [课程 3.11](https://docs.google.com/document/d/1gKqiMN2WEVwAf0uwNyS8Gh1MBPQqg_3FwDCZpiu_ctY/edit?tab=t.0#heading=h.uh1r3r3u4myw) · [HRS/SRS/SEC](CONCEPT.md#security-requirements-specification)

## 1. Remaining work · 下一轮顺序

| 顺序 | 待完成 |
| --- | --- |
| **Web 重连。** | 在现有浏览器复用配对，确认 C01 `1.6.20` 达到加密状态、Event 订阅成功且收到 SYNC_DONE。前端用重连、订阅、同步三个步骤恢复会话。配对故障时走 USB 恢复命令，记录出错阶段。 [接口与恢复](WEB_ROLL_CALL.md#c01-connect-and-recover-1620) |
| **双板联测。** | 按键 SOS、装壳标签模拟摔倒、丢签到各走一遍。核对 C01 收包、去重、短振、定位结果和网页显示。验证无定位时告警先到、无回包时能区分、网页断线后 C01 仍提醒。用日常动作做摔倒对照并记录漏报、误报。联测中观察 T01 的 IMU I²C 采集和重启计数。 |
| **三标签。** | 按唯一 ID 配好 T02/T03 并查装配、IMU、GPS、SOS 按键、振动。跑三标签离线计时、点名和并发告警。记录延迟、重试和误报，不把一次单标签测试算作三标签通过。 |
| **Wi-Fi OTA 与提交。** | 定向发布各设备的签名镜像，跑下载、试启动、确认、回滚，并核对更新后 Web 是否用原配对重连。记录最终固件与 Web 版本、运行入口及实测，导出同一提交的 README PDF。 |

固件已实现丢签到时查询状态并在有回复后查询位置、事件定位关联、C01 本地告警振动，以及 Web 的定位/可达性/告警处理状态。网页接入新事件并联测后再关闭对应条目。 [固件索引](../firmware/README.md) · [Web 消息](WEB_ROLL_CALL.md#c01-alert-and-location-states-1619)

## 2. Bench acceptance · 实板通过条件

- [ ] **硬件集成（HRS 01–04）。** 四台板明确角色和签名版本。每枚标签记录无线、IMU、GPS、按键、集合振动结果，并核对装配和供电。
- [ ] **三标签离线签到（SRS 01）。** 关闭 Wi-Fi 和蜂窝，保留 BLE。C01 同时监控三枚标签 30 分钟。暂停一枚签到，从其最后一条新 BLE 心跳起 **11 秒内**显示 Missing，其他两枚保持在线。记录时间及误报数。确保测试标签退出维护模式，再单独测试维护到期。
- [ ] **失联查询与恢复（HRS 05、SRS 02）。** 分别让丢签到的标签仍能回 LoRa、完全不回 LoRa。核对 Web 标签 ID、告警类型、可达性、最多三次查询，以及新 BLE 心跳后的恢复。
- [ ] **按键 SOS、疑似摔倒与 C01 短振（HRS 05、SRS 03）。** 两类事件在 C01 与 Web 中独立显示，各触发一次短振。用装壳标签做模拟摔倒，并用走、跑、跳、摘下标签和马达短振作为对照。保存各类样本数量、误报和漏报。
- [ ] **四种定位触发（SRS 04）。** 分别触发 SOS、疑似摔倒、丢签到和网页点名，核对位置与事件对应。覆盖有定位、过期定位、已回包但无定位、完全无回包。SOS 先于定位到达。一次点名每枚标签最多更新一次，一枚失败时其余标签仍能完成。
- [ ] **LoRa 并发与重发。** 点名途中让两枚标签同时发 SOS，另测 C01 振动中收到下一条告警。两条告警都要在 Web 可见，分别记录送达时间和尝试次数。同一事件重试只登记和振动一次，标签重启后的新 SOS 仍能独立登记。
- [ ] **Web 断线和 C01 重启。** 断开网页后触发告警，确认 C01 本地短振。重连后检查开放告警和最近位置同步。另测 C01 重启后沿用已有配对，完成加密订阅和 SYNC，核对历史缺口提示。
- [ ] **Fleet、OTA 和回滚（SRS 05、SEC 01）。** 在 Memfault 核对四台的设备 ID、运行版本和诊断报告。用最终演示配置完成签名 Wi-Fi 下载、试启动和确认，检查更新后标签 ID 未变。验证未确认的故障镜像回滚。按版本留存坏签名、损坏或中断结果及各自的恢复行为。 [Wi-Fi OTA 操作](MVP_HARDWARE.md#wi-fi-ota--基地更新)

每条结果填入 [VALIDATION.md](VALIDATION.md)，记录日期、固件提交和版本、Web 版本、设备 ID、测试条件、预期、实测结果及日志或截图。测试用标签 ID。对外分享定位日志时使用测试坐标或去掉精确位置，凭据和私钥留在本地。

## 3. Security scope · 安全要求与试点

- **SEC 01** 有历史签名正负例。**SEC 02、04** 仍需要显式组名单、LoRa 事件与 GPS 的认证和加密，以及跨重启的防重放验证。ACK 去重和链路认证分别验收。
- **SEC 03** 用测试数据审查上报字段与 coredump 捕获范围，再确定位置权限和留存时间。**SEC 05** 已启用 HTTPS 校验，补不受信证书验收记录。用最终行为同步概念文档中允许发定位的事件。
- 有未达成的要求时，在 README 标出实际范围和验证状态。营地试点前再做装壳、电池续航、GPS 冷启动、树林和地形遮挡下的 LoRa 覆盖测试。

## 4. Submission and checkoff · 提交与现场

- [ ] **GitHub。** 确认老师打开的提交链接指向最终固件、Web 版本和 README。若课程链接指向 `main`，先把最终提交纳入该分支。README 写明演示设备、构建与运行入口、验证结果和已知缺项。
- [ ] **Gradescope。** 用同一个 GitHub 提交的根 README 导出 PDF，检查表格、链接和字体后上传。GitHub 和 Gradescope 都提交后再约 teaching-team checkoff。
- [ ] **现场顺序。** 核对设备版本 → 看三标签签到 → SOS 与 C01 振动 → 模拟疑似摔倒 → C01 集合、标签振动 → 网页点名与地图更新时间 → 丢签到、LoRa 查询与恢复 → Memfault 和 Wi-Fi OTA 验证。室内演示定位前先确认有效 fix。
- [ ] **无 AI 讲解。** 团队各自能讲清 BLE/LoRa/Wi-Fi 分工、签名和无线数据保护现状、MCUboot 内存图与失败回滚、用实测推翻或确认一次 Closed Loop 改动、Memfault 设备诊断、数据收集目的和频率。说明坐标走本地 LoRa → BLE，基地 Wi-Fi 用于诊断及更新。 [Firmware security](en/FIRMWARE_SECURITY_CHECKOFF.md) · [Closed Loop](closed-loop/README.md) · [Fleet](en/FLEET_MANAGEMENT.md)
