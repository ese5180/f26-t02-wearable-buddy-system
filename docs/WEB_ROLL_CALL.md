# Web roll call / 网页点名

After connecting to C01, subscribe to the existing BuddyGuard Event characteristic and complete `SYNC`. Connect the **Roll call / 点名** button to the Control characteristic below.

- App service `39C2AE25-C509-4902-BAD6-FA7D52CBBB86`
- Control `7F3F8D94-CB46-46A7-AC11-91D75BACF707`, Write With Response
- Event `8ED898B1-50A1-4DAD-8779-2BFA73ED78B9`, Indicate

```js
async function rollCall(controlCharacteristic) {
  const frame = new Uint8Array(16);
  frame.set([1, 3, 0, 0]);
  const [requestId] = crypto.getRandomValues(new Uint32Array(1));
  new DataView(frame.buffer).setUint32(4, requestId || 1, true);
  await controlCharacteristic.writeValueWithResponse(frame);
}
```

C01 snapshots the enrolled roster and requests each tag's location over LoRa. Each tag takes one snapshot of its recent valid GPS fix. Radio retries reuse that snapshot. C01 forwards each matched fix as one existing `TAG_POSITION` indication (event kind 5). `ROLL_CALL` retries at the BLE layer should reuse the same Control frame and request ID for the same click.

点名按钮写入 16 字节 Control 帧，前 4 字节是 `01 03 00 00`。偏移 4 写入非零的小端请求号，最后 8 字节保持 0。每次点击生成新请求号。C01 逐个向已登记标签发定位请求，每个标签只取一次当前有效定位，LoRa 重试沿用同一份结果。

The map reads the tag ID at offset 2 and the fix age in seconds at offset 3. Latitude and longitude are signed little-endian `int32` at offsets 8 and 12, divided by `10^7`. A successful Control write means C01 queued the round. A tag with no fresh fix leaves its existing map marker unchanged. Mark older fixes with their age.

地图继续用已有的 `TAG_POSITION` 解析逻辑。偏移 2 是标签编号，偏移 3 是定位年龄（秒），偏移 8 和 12 是小端有符号经纬度，除以 `10^7`。没有新定位时保留上次的位置并显示时间。固件可用 C01 串口的 `bg locate` 触发同一条 LoRa 路径。

## C01 alert and location states (1.6.19)

The service UUID, 16-byte controls and 20-byte indications stay the same.
Kinds 1–6 keep their previous layout. Decode the new types without changing
the existing map parser. Keep the last valid marker and its actual fix time
until another kind-5 position arrives.

| New indication kind | Byte 3 | Bytes 8–11 (little-endian) | Bytes 12–15 (little-endian) |
| --- | --- | --- | --- |
| 7 Position status | 0 waiting, 1 fresh, 2 previous fix stale, 3 no fix, 4 no reply | Roll-call request ID or original alert event ID | Low byte identifies source (0 roll call, 1 SOS, 2 possible fall, 3 missing). Bits 8–23 give age in seconds of the last fix known to C01, or `0xffff` when unavailable. |
| 8 LoRa reachability | 0 waiting, 1 reply, 2 no reply | Original Missing event ID | Age of this event in milliseconds |
| 9 Alert lifecycle | 1 seen, 2 resolved | Original SOS or Possible Fall event ID | Age of this state change in milliseconds |

Byte 2 remains tag ID. Bytes 4–7 identify the event and bytes 16–19 identify
the C01 boot. TAG_STATE kind 1 also supports value 4 (maintenance).
A new SOS (kind 2) or Possible Fall (kind 6) is Received. To mark it seen or
resolved, write opcode 4 or 5 at control byte 1, use bytes 4–7 for a new
request ID, bytes 8–11 for the original alert event ID, and bytes 12–15
for its C01 boot ID. Bytes 2 and 3 are zero. Confirmation is kind 9.
Missing clears with TAG_STATE Recovered, independently of these controls.

On SYNC, C01 can replay open SOS/fall alerts and their latest state, even
when the original event precedes the client's event cursor. Key them by
boot ID and original alert ID. `SYNC_DONE` value 1 indicates a history
gap and value 2 indicates a C01 restart. Keep an explicit gap indicator
on either result. The current boot retains up to 12 open SOS/fall alerts.

Each roll call requests one fix per registered tag. An incident fix is
forwarded only when the tag's session and sequence match an alert. On
first Missing, C01 queries LoRa reachability and, if the tag answers,
requests its position. The motor runs locally in all three alert cases.
Firmware provides the new messages. The external Web client needs to
decode them and connect its controls.


## C01 connect and recover (1.6.20)

C01 boots with the Web service advertising. The Wi-Fi build keeps its BLE
service layout stable during OTA. Normal signed updates and restarts retain
the existing Bluetooth bonds and Wi-Fi profile in NVS.

1. Use Pair for a new browser/device grant. On an existing grant, use the
   previously selected BG-C01 device and retry its GATT connection. Release the
   old tab or client first. C01 accepts one BLE connection at a time.
2. Discover Service / Control / Event, attach the Event listener, and await
   `startNotifications()`. Control writes and the Event subscription require
   encryption. Allow the system pairing prompt when it is shown.
3. Write SYNC and wait for kind 4 before enabling the live dashboard. On
   disconnect, remove stale listeners and repeat discovery, subscription and
   SYNC. Send the last boot/event IDs to recover available history. Log which
   step failed before suggesting that a user forget the device.

Open the USB shell on C01 for these checks:

| Command or log | Meaning |
| --- | --- |
| `bg_ble status` | Current connection, security level, saved bond count and advertising state. Security 2 or higher indicates encryption. |
| `bg_ble disconnect` | Releases the current BLE client so C01 can advertise again. |
| `bg_ble forget all` | With the client disconnected, removes the saved Bluetooth bonds only. Existing browser hosts must pair again. |
| `BLE security ready` / `BLE security failed` | Distinguishes BLE encryption from an established but unsecured link. Error 2 means the PIN/key is missing. |
| `Web Control rejected` / `App SYNC queued` | Identifies an invalid frame, a missing Event subscription, or an accepted sync. |

If a stale bond or a missing key prevents encryption, first disconnect, then
remove the bond on C01 and forget BG-C01 in the host OS Bluetooth settings if
listed. Use one browser tab to pair again. A successful recovery reaches
encrypted BLE and `SYNC_DONE`. Use `bg status` to confirm the running image
after OTA. Routine updates keep the existing bonds.


## Base OTA mode (1.6.22)

Field operation uses BLE and LoRa only. At base the counselor presses **基地 OTA 模式** in the Web client to open a temporary Wi-Fi window on C01 and every enrolled tag. During the window each board uploads Memfault diagnostics and checks for a release; afterwards it returns to its saved `bg_wifi mode`. The window lives in RAM only, so a reboot also ends it.

Control opcode 6 (WIFI_WINDOW): byte 0 = 1, byte 1 = 6, bytes 2–3 = 0, bytes 4–7 a new non-zero request ID, bytes 8–11 the window in minutes (1–60, little-endian), bytes 12–15 = 0. C01 rejects any other value. C01 opens its own window, then queues LoRa type 11 to each tag in its roster. Byte 9 of the 12-byte LoRa frame carries the minutes. The tag answers with a typed ACK (byte 5 = 11); C01 retries up to three times, as it does for GATHER.

| Indication kind | Byte 2 | Byte 3 | Bytes 8–11 | Bytes 12–15 |
| --- | --- | --- | --- | --- |
| 10 Wi-Fi window result | 0 = C01, 1–3 = tag | 0 queued, 1 window started, 2 no LoRa ACK, 3 rejected (firmware without Wi-Fi) | Control request ID | Window length in minutes |

Kind 10 is live only (event ID 0) and is not replayed by SYNC. C01 does not use HTTPS while a BLE client is connected, so the Web client disconnects on purpose after the results arrive, does not auto-reconnect, and shows when the window ends. Over USB, `bg_wifi window <minutes>` opens the same window on one board and `bg_wifi window 0` closes it.

