# 1.6.17 handoff: FIFO-based possible-fall detection

For the current tag flow, see the [1.6.18 fall confirmation document](docs/FALL_DETECTION.md).

This branch adds LSM6DSO FIFO acquisition and fixed rules for possible-fall detection to the MVP firmware. The accelerometer and gyroscope both run at 104 Hz, with ranges of ±8 g and ±1000°/s. The MCU reads the FIFO about every 40 ms. The FIFO stores samples between reads, so the MCU can read several at once, and the sensor timestamps keep the spacing between samples. If data is missing or the FIFO reports an error, the detector drops the current candidate and collects fresh history.

The detector keeps two seconds of history and watches for three seconds after an impact. An acceleration magnitude of at least 2.5 g starts a candidate. The candidate also needs one supporting cue: acceleration below 0.6 g for at least 50 ms in the second before the impact, or rotation above 150°/s for at least 50 ms between one second before and half a second after the impact.

The detector skips the stillness check for the first 500 ms after the impact. After that it requires at least one second of continuous stillness: an acceleration magnitude between 0.85 g and 1.15 g and rotation below 20°/s. At the end of the three-second window it accepts or rejects the candidate, then waits five seconds before starting the next one. These settings are fixed at build time and do not adapt during use.

Possible-fall alerts use their own LoRa message and BLE event. The manual SOS button stays separate. Both the student tag and the counselor device need compatible firmware for the new alert. The external Web client still needs support for the new event. The firmware also adds USB commands to show the detector status, save the most recent recording and export samples. A host tool can replay those samples through the same detection code.

Firmware for both roles builds and the host tests pass. Version 1.6.17 is installed and confirmed on the student tag. A stationary recording contains all 536 expected samples, and replay shows no fall candidate or invalid data. After the tag was picked up, rotated and put down, its counters showed no fall candidates or FIFO errors. The full motion recording was not saved. These checks do not prove fall-detection accuracy.

The prototype cannot reliably tell an unsecured tag being dropped from a person falling. More normal-movement tests and controlled fixture tests are needed. The counselor device's reception and the Web display still need testing. Implementation details and test results are in `docs/FALL_DETECTION.md` and `docs/VALIDATION.md`.
