# FIFO acquisition and possible-fall detection

The FIFO classifier came from `2754437` (1.6.17). The **1.6.18** tag adds a local confirmation prompt. Thresholds still require testing with the final enclosure.
Manual SOS remains independent. Only tags with an available IMU can run automatic detection.

## Acquisition and timing

The pinned Zephyr LSM6DSO driver initializes FIFO bypass mode. After its deferred
initialization, `lsm6dso_fifo.c` becomes the sole acquisition owner. It configures
104 Hz accelerometer and gyro acquisition/batching, ±8 g and ±1000 degrees/s,
continuous uncompressed FIFO, and a hardware timestamp in each time slot.
The 40 ms worker polls and drains complete seven-byte tagged FIFO words over the
existing I2C connection; no interrupt wire is needed. No other application code
calls `sensor_sample_fetch()` or changes these settings afterward.

The decoder groups acceleration, angular velocity and timestamp by the two-bit
FIFO time-slot counter. It accepts either sensor order and batches split across
MCU reads. The sensor's 25 us timestamp ticks, including uint32 wraparound, determine
successive sample times. The first timestamp is anchored to MCU uptime at FIFO
configuration; that absolute offset is approximate. Sample intervals are sensor
derived, not the time USB prints a line. Host receipt time separately controls
snapshot freshness. Angular velocity is reported in mrad/s, not orientation angle.

Configuration registers are read back. Unknown tags, duplicate/missing slot
members, skipped slot counters, invalid samples, timestamp intervals outside
7.5–12.5 ms, I2C failures, and current/latched FIFO overrun invalidate the stream.
Each pass drains at most 57 FIFO words; a larger backlog (the worker ran late) is
read over the following passes without sleeping (1.6.27; before, a backlog above
60 words, about 190 ms, was discarded as overflow). A hardware overrun is still
reported from the FIFO status bits. No paired samples for 200 ms is a stalled stream.
The worker flushes/reconfigures FIFO and requires fresh history; it does not
classify missing data as stillness. Counters survive recovery. The decoder's
validity checks are not a payload checksum or a guarantee against all I2C corruption.

References: ST [AN5192](https://www.st.com/resource/en/application_note/an5192-lsm6dso-alwayson-3d-accelerometer-and-3d-gyroscope-stmicroelectronics.pdf),
sections 9.4, 9.5 and 9.11, and the register definitions in the pinned
`modules/hal/st/sensor/stmemsc/lsm6dso_STdC/driver/lsm6dso_reg.h`.

## Fixed initial rules

These normal values are build-time Kconfig constants. From 1.6.24 a separate desk
test profile can replace them at runtime (see below); there is no other adaptation.
Rates/ranges are fixed in the FIFO driver and matching devicetree overlay; changing
those requires changing conversion/timing validation and retesting.

| Rule | Initial value |
| --- | --- |
| History/warmup | 2000 ms of continuous valid samples |
| Candidate | Total acceleration magnitude >= 2500 mg, including gravity |
| Low-acceleration support | Magnitude < 800 mg continuously for >= 30 ms, contained within the preceding 1000 ms (1.6.26; was 600 mg / 50 ms) |
| Rotation support | Angular speed magnitude > 150 degrees/s continuously for >= 30 ms, within -1000 to +500 ms around the impact |
| Observation window | 4000 ms after the candidate (1.6.28; was 3000 ms) |
| Settling allowance | First 500 ms excluded from stillness confirmation |
| Stillness | Acceleration magnitude 750–1250 mg inclusive AND angular speed < 30 degrees/s (1.6.26; was 850–1150 mg, 20 degrees/s) |
| Required stillness | Continuous 2000 ms immediately before the observation window ends |
| Cooldown | 5000 ms after an accepted fall only (1.6.27; a rejection re-arms at once) |

**Why 1.6.26 changed four values.** The tag is worn on the wrist, where the arm
moves and braces during a fall, so the signal rarely approaches true free fall. A
wrist study on UMAFall used a 0.8 g free-fall threshold and judged post-impact
activity between 0.85 g and 1.3 g (Sensors 2018, 18(5):1350); the same study found
the smallest wrist impact among falls at 2.5 g, so the 2500 mg candidate stays.
Replaying the 13 normal-profile bench captures of 2026-11-29 through this detector:
the old rules accepted 3; the new ones accept 4; the remaining NOT_STILL cases
moved again 2.4–3.0 s after impact (picked up before the decision), so a bench test
must leave the tag alone for at least 4 s. These values are a literature-based
starting point, not a validated tuning: replay FallAllD wrist data (±8 g, same
range as the LSM6DSO setting) before relying on them.

A possible fall requires **impact AND (low-acceleration OR rotation support) AND
sustained stillness**. The decision is issued at the end of the observation
window, even if the conditions were satisfied earlier. From 1.6.27 a later sample
at or above the impact threshold, once the current impact's settling time has
passed, restarts the observation from that impact (`reanchors` counts these), up
to 10 s after the first candidate; the decision is made after the LAST impact.
Bench captures showed why: a 1.5 g pick-up opened the window and the real 8.8 g
drop landed 1.7 s later, close to the deadline, so the old rule rejected it as
NOT_STILL and then ignored the next 3 s. A rejected candidate now returns to
monitoring immediately; only an accepted fall starts the cooldown.

**Why 1.6.28 waits one second longer.** Dropping the tag box from standing
height (2026-11-29, 23:09–23:27) gave landings of 2.9–9.4 g, and the box often
bounced or rolled for about 1 s before it lay still. With the 3 s (normal) / 2 s
(test) window, two of six drops still ended NOT_STILL (23:23:45 by 58 ms). With
4 s / 3 s and the 1.6.27 changes above, all six drops replay as POSSIBLE_FALL (assuming
the box lay still after a capture ended), while none of the 23 taps, gentle
shakes and pick-ups in the same session (peaks 1.2–2.1 g) trigger in the normal
profile or with `bg fall test on 2500`. The cost is that every alert is raised
1 s later. Quiet
intervals separated by movement do not add up. Renewed motion before the decision resets the qualifying quiet interval.
A sample gap above 30 ms or non-increasing time invalidates a candidate.

### Desk test profile (1.6.24)

For bench work and demos a light tap on a desk should trigger the full path
(prompt, vibration, LoRa alert, Web) without dropping the tag. `bg fall test on`
switches to a second profile; `bg fall test off` returns to the normal one. The
choice is saved in settings (`bg_fall/test`) and survives reboot, so check
`bg fall test` before field use. The IMU thread applies a change by
re-initializing the detector, which discards a candidate in progress and needs
the usual 2 s of fresh history.

| Rule | Normal | Test |
| --- | --- | --- |
| Candidate | >= 2500 mg | >= 1200 mg (`bg fall test on <mg>`, 1050–7000) |
| Free-fall / rotation cue | one required | measured, not required |
| Observation window | 4000 ms | 3000 ms (1.6.28; was 3000 / 2000 ms) |
| Settling | 500 ms | 300 ms |
| Stillness | 750–1250 mg, < 30 °/s, 2000 ms | 750–1250 mg, < 30 °/s, 1000 ms |
| Cooldown | 5000 ms | 3000 ms |

A firm tap or setting the tag down hard, then leaving it alone for about two
seconds, is enough. Picking it up and putting it down will also trigger, which is
the point of this profile and why it must not be left on. Dumps carry
`require_cue=` and `test=` in the `# config` line; `tools/bg_fall_replay.py` passes
`require_cue` to the detector so test dumps replay with the test rules.

States: WARMUP, MONITORING, OBSERVING, COOLDOWN. Reasons: POSSIBLE_FALL,
NO_SUPPORTING_CUE, NOT_STILL, INVALID_DATA. The old impact helper remains available
for historical tests, but the new IMU path no longer sends SOS directly on impact.
If the optional Saleae marker exists, it pulses for a candidate, not a confirmed
fall. The GPS profile retains its existing D0 pin reservation.

## Local confirmation / 标签确认

The accepted candidate starts a ten-second countdown with about one short motor pulse per second. A debounced Wio USER press before expiry confirms the wearer is OK and cancels the alert. Holding that same press does not generate a second event. A long press outside the confirmation window still sends manual SOS. IMU acquisition continues while classification is paused to avoid re-triggering on the motor.

At timeout the tag queues one Possible Fall frame with the existing bounded LoRa retries. A boot-session field and sequence identify the alert across retries. After C01 acknowledges either a fall or manual SOS, the tag sends a separate incident position with the matching session and sequence, fix age, or a no-fix sentinel. Roll-call position packets keep their existing format. The matching C01 firmware accepts the new packet. The Web still needs end-to-end validation and a separate no-fix display.

`bg fall prompt` starts the confirmation path directly for a bench test. Use it once with a physical Wio press, and once without a press. It does not exercise the classifier.

## Captures and USB commands

The sample ring and frozen capture are static buffers. Capacity is
`(pre_ms + post_ms) * 104 / 1000 + 16` samples each: **640** at the defaults
(1.6.28; 536 before). Each sample currently occupies 24 bytes, so the two arrays
use **30,720 bytes**.
The small margin preserves at least the configured prehistory with nominal clock
tolerance; dumps can contain slightly more than six seconds. Increasing windows
increases RAM use; check the linker report. Capture decisions also retain feature
summaries. No heap allocation is performed during sample acquisition.

```text
bg imu
bg fall
bg fall capture
bg fall dump
bg fall test            # show the active profile
bg fall test on [mg]    # desk test profile, optional impact threshold
bg fall test off        # normal thresholds
```

`bg fall` prints the fixed parameters, verified configuration flag, sample/error
counts, detector state, last result and confirmation status. `prompt_rc=0` after an accepted classification means the prompt started. Check the timeout, radio TX and ACK logs separately.

A finished decision automatically freezes the recent history. `bg fall capture`
requests a snapshot of the current ring for ordinary-motion trials; allow at least
one worker cycle before dumping it. `bg fall dump` exports the frozen CSV with
configuration metadata, expected sample count and an end marker. The shell pins
that buffer during export. Acquisition continues in the other buffer; a new
capture during export is skipped and counted rather than blocking acquisition.
Only the most recent frozen capture is retained. A manual snapshot's last-decision
metadata may refer to an earlier event outside that snapshot.

For a full USB dump, use a persistent serial reader until `# end capture` rather
than the serial helper's default two-second command timeout. Example:

```sh
# Terminal 1, owns RX:
/home/rico/buddyguard-workspace/.venv-host/bin/python tools/bg_serial.py \
  --port /dev/ttyACM1 --log /tmp/fall-capture.log monitor --seconds 60 --until '# end capture'
# Terminal 2, writes only:
/home/rico/buddyguard-workspace/.venv-host/bin/python tools/bg_serial.py \
  --port /dev/ttyACM1 command --no-read bg fall dump
python3 tools/bg_fall_replay.py /tmp/fall-capture.log
```

Use the actual port or stable `/dev/serial/by-id/` path. Replay compiles the actual
firmware detector C source with the host C compiler; it does not approximate the
rules in Python. It uses the dump's fixed parameters and rejects truncated dumps.
Plain CSV without metadata uses the documented defaults. Replays start with a
fresh detector; a manually captured segment beginning inside an existing cooldown
can differ from the live detector's state.

## Protocol and compatibility

LoRa message **9**, `BG_RADIO_POSSIBLE_FALL`, uses the existing 12-byte event frame.
The message sequence remains unchanged across the bounded three-attempt exchange.
It requires an ACK with byte 5 equal to 9; an untyped or SOS ACK cannot confirm it.
The counselor ACKs duplicate packets but records one event through the existing
bounded `(tag, type, session, sequence)` history. The session is at bytes 10–11;
the ACK echoes it. This handles ordinary retransmits and reboot-related duplicates.
Link authentication is a separate requirement. Both roles need compatible firmware.

The counselor GATT service adds **event kind 6**, POSSIBLE_FALL, in the existing
20-byte event layout: version at 0, kind at 1, tag at 2, reserved value at 3,
event ID at 4, reserved request at 8, receipt age in ms at 12, and counselor boot
ID at 16 (integers little-endian). Existing kinds 1–5 keep their meaning. The event
uses the existing history/SYNC path. Its time is counselor receipt time, not the
original physical impact time. Manual SOS remains kind 2.

The external Web client must add kind-6 decoding and a distinct “Possible fall”
label. Its source is not in this repository; no browser UI change is claimed.
The incident position uses LoRa type 10 with the same 16-byte layout as the
roll-call position packet (type 7) followed by the two-byte boot session.
C01 checks the matching alert before forwarding a valid fix. C01 1.6.19 adds
the local motor and separate location-status indications. See the [Web
interface](WEB_ROLL_CALL.md#c01-alert-and-location-states-1619).

## Verification and limitations

Run `bash tests/fall_detection/run.sh` for host tests with AddressSanitizer and
UndefinedBehaviorSanitizer. Tests exercise detector decisions, time discontinuity,
FIFO pairing/conversion/timestamp wrap, message validation, typed ACK matching,
bounded retries and duplicate suppression. Build the same MVP profiles from
[MVP_HARDWARE.md](MVP_HARDWARE.md) in fresh build directories for each role.
See [VALIDATION.md](VALIDATION.md) for actual build and hardware results.

Required hardware follow-up: check sample count versus elapsed time; export while
acquisition runs; record normal motion and controlled fixture events; replay them;
then test the new event with a counselor and updated browser. No person should
perform a dangerous fall to test this prototype. Dropping a loose tag can satisfy
the rules and is not evidence of body-fall detection. Wrist movement, soft falls,
continued movement after a fall and sensor clipping can cause errors. No accuracy
claim for children or field use is supported by synthetic tests or a desk trial.
