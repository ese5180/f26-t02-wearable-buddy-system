# BuddyGuard

**Team Number: 02**

**Team Name: Jet2Holiday**

| Team Member Name | Email Address |
| --- | --- |
| Siwei Lei | <laialex@engineering.upenn.edu> |
| Rico Zhuang | <zzhuan13@engineering.upenn.edu> |
| Yunzhe Deng | <deng1@engineering.upenn.edu> |
| Yubin Guan | <guan1@engineering.upenn.edu> |

**GitHub Repository URL:** <https://github.com/ese5180/f26-t02-wearable-buddy-system>

BuddyGuard helps camp counselors notice when a camper falls behind or may need help. Campers wear screen-free tags. The counselor carries C01, which scans the tags' BLE heartbeats, uses LoRa P2P for field messages, and connects locally to the counselor's web interface over BLE. C01 can use Wi-Fi at base for device diagnostics and signed updates. See the [refined concept](docs/CONCEPT.md).

## MVP status / 当前进度

| Device or path | Latest verified result |
| --- | --- |
| **T01 · `1.6.18`** | Signed image confirmed. The FIFO fall detector, repeated local vibration, physical USER cancellation, fall-packet timeout and manual SOS were exercised. The detector observes for 3 s and requires the last 2 s to be still. The tag then gives the wearer 10 s to cancel. / 签名版已确认。实测短按取消、超时报疑似摔倒和长按 SOS。 |
| **C01 · `1.6.20`** | Signed image confirmed. Rebooted into Web BLE advertising with two saved bonds and Wi-Fi configuration intact. On `1.6.19`, four physical motor cues and LoRa's three-attempt no-reply path passed single-board testing. / 新版已确认，保留配对与 Wi-Fi 设置。旧版单板已验证短振队列和三次查询上限。 |
| **T01 → C01 → Web** | One-tag check-in was visible on the Web with C01 `1.6.19` and T01 `1.6.18` after exiting tag maintenance. Web roll-call GPS passed on `1.6.16`; earlier bench runs also verified gathering and status recovery. / 已看到单标签上线，早期版本已走通网页点名定位、集合和签到恢复。 |
| **Wi-Fi fleet · `1.6.22`** | One Memfault release carries the C01, T01 and T02 images (per-tag hardware versions). C01 downloaded, swapped and confirmed 1.6.22 over Wi-Fi; T02 reports to Memfault. The Web **基地 OTA 模式** button opened Wi-Fi on C01 and, over LoRa, on T02. Rollback of a faulty image over Wi-Fi remains to be tested. / 一个 release 同时包含三块板的镜像；C01 已经通过 Wi-Fi OTA 升级到 1.6.22；网页按钮经 LoRa 打开了 T02 的 Wi-Fi。Wi-Fi 回滚待测。 |

See the [bench evidence](docs/VALIDATION.md), [fall-confirmation design](docs/FALL_DETECTION.md) and [C01 BLE recovery procedure](docs/WEB_ROLL_CALL.md#c01-connect-and-recover-1620).

## Start here

- [Concept and rental model](docs/CONCEPT.md) distinguishes the tested bench demo, the paid pilot kit and the commercial group kit.
- [Project stages and deliverables](docs/PROJECT_LOG.md) covers sections 3.1 through 3.13 and links to the available work.
- [Documentation index](docs/README.md) lists the English and Chinese setup, firmware and demo guides.
- [Firmware source map](firmware/README.md) links each feature to its code and build configuration.
- [Bench validation](docs/VALIDATION.md) records the exact versions and tests for one tag and one counselor.
- [Web client](web/README.md) is the counselor's computer view of C01 over Web Bluetooth: map, alarms, roll call and gather.

## MVP demo / 演示入口

Use the [MVP hardware guide](docs/MVP_HARDWARE.md) to build both roles. Serve [web/index.html](web/README.md#run) from `127.0.0.1` in Chrome and click **连接 C01**. The page subscribes to Event, sends SYNC and unlocks roll call and gather after SYNC_DONE; it reconnects on its own after a drop. For roll call, get a fresh tag GPS fix, click once and check the marker's last-fix time. The C01 USB command `bg locate` exercises the same LoRa path.

### Location triggers / 定位发送条件

GPS reports are event-triggered. The tag sends a position over LoRa to C01, and C01 forwards it to the Web client over BLE. Routine BLE check-ins report presence. / 平时用 BLE 心跳签到。以下四种事件触发 GPS，通过 LoRa 回传给 C01，再由 C01 通过 BLE 更新网页。

| Trigger / 触发事件 | Expected behavior / 行为 | Status / 进度 |
| --- | --- | --- |
| Possible fall / 疑似摔倒 | The tag sends the fall alert and its available GPS position. / 标签发出疑似摔倒告警，并回传可用位置。 | T01 confirmation and post-ACK GPS implemented in 1.6.18. C01/Web integration pending. / 标签端已实现，待 C01 和网页联测。 |
| Missing check-in / 丢签到 | When BLE heartbeats time out, C01 requests the missing tag's position over LoRa. / BLE 心跳超时后，C01 用 LoRa 向对应标签查位置。 | C01 queries location after a reply to the LoRa status query. Live tag/Web verification remains open. / C01 已实现查状态后查位置，待实板和网页联测。 |
| Web roll call / 网页点名 | C01 asks each enrolled tag for one position per roll call. / C01 逐个向已登记标签查一次位置。 | Verified with T01 and C01. / 单标签实测通过。 |
| Manual SOS / 手动 SOS | The tag sends the SOS and its available GPS position. / 标签发出手动 SOS，并回传可用位置。 | T01 SOS transmission is verified on 1.6.18. The paired alert-and-position path still needs a latest-build end-to-end test. / 标签端已测发包，告警和定位联动待验收。 |

Send the alert promptly while obtaining location. When a fresh fix or LoRa reply is unavailable, keep the last received location and timestamp visible and show the outcome. / 告警先发，定位有结果再更新。无新定位或无回包时，网页保留最近位置和时间，并显示本次结果。

**C01 vibration and alerts · 1.6.19.** The counselor queues a local pulse for each new SOS, Possible Fall or first Missing transition. Missing triggers a LoRa reachability query and a position request if the tag replies. The BLE service publishes separate reachability, position and alert lifecycle events. / C01 对这三类新告警本地短振，丢签到先查 LoRa 状态，再查可达标签的位置。网页接口已补，联测状态见 [验收清单](docs/MVP_CHECKOFF.md)。

### Next steps / 后续工作

Complete the [3.11 MVP checkoff checklist](docs/MVP_CHECKOFF.md) before marking the demo ready. The checklist maps the implementation and bench tests to HRS/SRS and records the submission steps. / 按 [3.11 完成与验收清单](docs/MVP_CHECKOFF.md) 联调、实测和提交。

- Provision T02 and T03, run the 30-minute three-tag offline test, and verify LoRa when a tag stops checking in or two tags send SOS during roll call. / 完成三标签离线联测，覆盖丢签到和双标签并发 SOS。
- Reuse the old bond on C01 `1.6.20` and verify encrypted Event subscription and SYNC. Then test the live SOS, fall and missing alerts from radio receipt through C01 vibration, location result and Web display. / 先验收新版旧配对重连，再联测三类告警、短振和定位。
- Verify signed Wi-Fi OTA through Memfault at base. Disconnect the Web BLE session before updating C01, then reconnect after confirmation. Publish the matching firmware, Web entry point and README, then submit the README PDF to Gradescope. / 基地通过 Memfault 做 Wi-Fi 签名更新。C01 更新前断开网页 BLE，确认新版本后重新连接。更新 GitHub 后从同一版 README 导出 PDF 提交。

## Rental estimates / 当前估价

Prices are modeled per summer quarter. Amounts are in USD.

| Offer | Kit | Modeled rental |
| --- | --- | ---: |
| Paid pilot | 3 tags and 1 counselor unit | $199 + $15 shipping |
| Standard | 8 tags and 1 counselor unit | $649 + shipping at cost |
| Multi-kit reservation | 3+ standard kits reserved in advance by one operator | $599 per kit + shipping at cost |

The existing BOM estimates $258.12 in materials for a pilot kit and $605.83
for an eight-tag kit at single-unit prices. It still includes the earlier
counselor LCD assumption. Reconcile that line with the current Web and motor
design before updating costs. The $650 finished standard-kit cost is a
model target. The model estimates 1.71 years to pay back at $649 and 75%
summer utilization, assuming $40 in annual cloud cost per owned kit.
Demand, eight-tag capacity, finished-kit costs and commercial cloud pricing
still need validation. [BOM assumptions](docs/CONCEPT.md#383-hardware-bom) · [Financial model](docs/CONCEPT.md#385-financial-model)

## 3.6 Fleet Management submission

[English README](docs/submissions/3.6-fleet-management/README.md) · [PDF export](docs/submissions/3.6-fleet-management/README.pdf)

The submission covers Memfault version reporting, signed Wi-Fi OTA, coredumps, reboot reasons, Zephyr and BuddyGuard metrics, USB host activity, and the 60 s versus 15 s A/B rollout. Start with the [English Fleet guide](docs/en/FLEET_MANAGEMENT.md) or [中文操作指南](docs/zh/FLEET_MANAGEMENT.md) to reproduce it.

## 3.7 Closing the Loop submission

[Closed-loop README](docs/closed-loop/README.md) · [Impact pass test](docs/closed-loop/impact-pass-test.md) · [Low-power pass test](docs/closed-loop/lowpower-pass-test.md)

The team used [closed-loop-starter](https://github.com/SolidPD/closed-loop-starter) to define pass conditions, build, flash and measure two tag features. **Impact → automatic SOS** (`--imu`) queues a LoRa SOS after a sudden acceleration change of 1000 mg or more. The standalone IMU bench build pulses D0 for the Saleae. The GPS roll-call build reserves D0 for L76K wake-up. **Low-power profile** (`--low-power`) sets an 80 MHz CPU clock and was measured against the 240 MHz build with the PPK2.

## Build and run

Follow [Getting started](docs/en/GETTING_STARTED.md) or [中文复现](docs/zh/GETTING_STARTED.md) to set up native macOS, Python 3.12, west 1.5.0 and Zephyr SDK 1.0.1. The board target is `xiao_esp32s3/esp32s3/procpu`, with dependencies pinned in [west.yml](west.yml).

| Build profile | What it enables |
| --- | --- |
| `--role tag` / `--role counselor` | BLE presence, LoRa P2P and role-specific application behavior |
| `--imu` | Optional LSM6DSO on a tag, with FIFO-based possible-fall detection |
| `--gnss` | L76K receive and GPS fix status on either role |
| `--tag-position` | Tag only, with `--gnss`. Replies to LoRa roll-call requests and follows acknowledged alerts with available position |
| `--haptics` | DRV2605L motor on either role. Tags vibrate for GATHER or fall confirmation; C01 vibrates for field alerts |
| `--wifi` | MVP update profile for both roles. Enables Memfault diagnostics and signed Wi-Fi OTA at base |
| `--fleet` | Memfault diagnostics with a USB host gateway when used without `--wifi` |
| `--serial-recovery` | Optional MCUboot recovery over UART |
| `--low-power` | Closed-loop low-power profile: 80 MHz CPU |

Build and sign with [scripts/build.py](scripts/build.py). Existing team boards use the Team 2 signing identity. Runtime Wi-Fi credentials and private signing keys are kept outside the repository. See the setup guides before provisioning a board.

## Repository layout

| Path | Contents |
| --- | --- |
| [firmware/](firmware/) | Zephyr application, board configuration and MCUboot configuration |
| [scripts/](scripts/) | Build, flash backup, initial provisioning and recovery bootloader install |
| [tools/](tools/) | BLE update, serial console, Wi-Fi provisioning, USB telemetry gateway and UART recovery |
| [tests/](tests/) | Host tests for fall detection and protocol; browser tests for the Web client |
| [web/](web/) | Counselor Web client (Web Bluetooth to C01) |
| [docs/](docs/) | Project timeline, setup and implementation guides, validation and submissions |
| [keys/](keys/) and [patches/](patches/) | Team public verification key and dependency patches |

See the [project log](docs/PROJECT_LOG.md) for the course milestones and submission links.
