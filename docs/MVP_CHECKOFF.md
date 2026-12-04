# 3.11 MVP Demo: completion and acceptance checklist

Team 02 · Jet2Holiday · BuddyGuard

**Tested.** T01 `1.6.18` and C01 `1.6.20` each passed a signed trial boot. On T01 we tested short-press cancellation, the timeout fall packet and manual SOS. On C01 `1.6.19` we tested motor queueing, the three-query LoRa limit and Memfault telemetry. Both boards have also shown T01 online on the Web. After the upgrade to `1.6.20`, C01 kept its two existing bonds and its Wi-Fi profile and resumed advertising; the encrypted subscription and SYNC after the upgrade still need acceptance. [Bench results](VALIDATION.md) · [Hardware reproduction](MVP_HARDWARE.md)

**This round's acceptance.** The teaching team expects at least two devices. Our SRS-01 also requires C01 to monitor three tags at once, so we prepare four boards: C01 plus T01, T02 and T03. In the field we keep BLE check-ins, the LoRa P2P star and the BLE link from C01 to the Web. At base, Wi-Fi and HTTPS connect to Memfault for diagnostics and signed OTA. [Course 3.11](https://docs.google.com/document/d/1gKqiMN2WEVwAf0uwNyS8Gh1MBPQqg_3FwDCZpiu_ctY/edit?tab=t.0#heading=h.uh1r3r3u4myw) · [HRS/SRS/SEC](CONCEPT.md#security-requirements-specification)

## 1. Remaining work

| Order | To do |
| --- | --- |
| **Web reconnect.** | Reuse the existing bond in the current browser and confirm that C01 `1.6.20` reaches encryption, subscribes to Event and receives SYNC_DONE. The front end restores the session in three steps: reconnect, subscribe, sync. If pairing fails, use the USB recovery commands and record which step failed. [Interface and recovery](WEB_ROLL_CALL.md#c01-connect-and-recover-1620) |
| **Two-board integration.** | Run button SOS, a simulated fall with an enclosed tag and a lost check-in once each. Check C01 reception, de-duplication, short vibration, position results and the Web display. Verify that the alert arrives first when there is no fix, that no reply can be told apart, and that C01 still alerts after the page disconnects. Use everyday movements as fall controls and record misses and false alarms. Watch T01's IMU I²C sampling and reboot count during the run. |
| **Three tags.** | Give T02 and T03 unique IDs and check assembly, IMU, GPS, the SOS button and vibration. Run three-tag offline timing, roll call and concurrent alerts. Record latency, retries and false alarms; a single-tag test does not count as a three-tag pass. |
| **Wi-Fi OTA and submission.** | Release each device's signed image to its own target and run download, trial boot, confirmation and rollback, checking that the Web reconnects with the original bond after the update. Record the final firmware and Web versions, entry points and results, and export the README PDF from the same commit. |

The firmware already queries status when a check-in is lost and then asks for the position once a reply arrives, links incidents to positions, vibrates C01 locally for alerts, and gives the Web its position, reachability and alert-handling states. Close each item once the Web supports the new events and passes integration. [Firmware index](../firmware/README.md) · [Web messages](WEB_ROLL_CALL.md#c01-alert-and-location-states-1619)

## 2. Bench acceptance

- [ ] **Hardware integration (HRS-01 to HRS-03).** Record the LoRa SPI readback and two-way query results for all four boards, each tag's IMU ID and FIFO sample rate, and UART NMEA checksums and outdoor fix results. Also check the buttons, gather vibration, assembly and power.
- [ ] **Three-tag offline check-in (SRS-01).** Turn off Wi-Fi and cellular and keep BLE. Capture advertising at the 100–150 ms setting and the sequence update about every 2,000 ms. C01 monitors three tags for 30 minutes. Pause one tag's advertising: Missing must appear **within 11 s** of its last fresh BLE heartbeat while the other two stay online. Resume advertising and confirm the tag comes back online. Make sure the test tags have left maintenance mode, and test maintenance expiry separately.
- [ ] **Lost-tag query and recovery.** Test a tag that lost its check-in but still answers LoRa, and one that does not answer LoRa at all. Check the Web's tag ID, alert type, reachability, at most three queries, and recovery after a fresh BLE heartbeat.
- [ ] **Button SOS, possible fall and C01 vibration (fall flow per SRS-02).** The two event types show separately on C01 and the Web, and each triggers one short vibration. Simulate falls with an enclosed tag and verify both USER cancellation within 10 s and the timeout alert. Use walking, running, jumping, removing the tag and motor pulses as controls. Save sample counts, false alarms and misses.
- [ ] **Roll-call position (SRS-03) and incident position.** Cover a valid fix, a reply without a fresh fix and no reply at all. Check at most three requests per tag and the map update rules. Then trigger SOS, possible fall and lost check-in separately and check that positions match incidents. SOS arrives before the position.
- [ ] **LoRa concurrency and retransmission.** During a roll call, have two tags send SOS at the same time, and also test C01 receiving the next alert while it vibrates. Both alerts must be visible on the Web; record the delivery time and attempts for each. Retries of the same event register and vibrate only once, and a new SOS after a tag reboot still registers on its own.
- [ ] **Web disconnect and C01 reboot.** Trigger an alert with the page disconnected and confirm that C01 vibrates locally. After reconnecting, check that open alerts and recent positions sync. Also test that C01 reuses the existing bond after a reboot, completes the encrypted subscription and SYNC, and shows the history-gap notice.
- [ ] **Fleet, OTA and rollback (signature checks per SEC 01).** In Memfault, check all four devices' IDs, running versions and diagnostic reports. With the final demo configuration, complete a signed Wi-Fi download, trial boot and confirmation, and check that the tag ID is unchanged after the update. Verify that an unconfirmed faulty image rolls back. Keep the bad-signature, corrupted and interrupted results and each recovery behavior by version. [Wi-Fi OTA steps](MVP_HARDWARE.md#wi-fi-ota)

Enter each result in [VALIDATION.md](VALIDATION.md) with the date, firmware commit and version, Web version, device IDs, test conditions, expected and observed results, and logs or screenshots. Use test tag IDs. When sharing location logs, use test coordinates or remove exact positions; keep credentials and private keys local.

## 3. Security scope

- **SEC 01** has past signed positive and negative cases. **SEC 02 and 04** still need an explicit group roster, authenticated and encrypted LoRa events and GPS, and replay checks across reboots. Accept ACK de-duplication and link authentication separately.
- **SEC 03:** review the reported fields and the coredump capture with test data, then decide location permissions and retention. **SEC 05** has HTTPS validation enabled; add an untrusted-certificate acceptance record. Align the events allowed to send a position in the concept document with the final behavior.
- Where a requirement is not met, mark its actual scope and verification status in the README. Before a camp pilot, test the enclosure, battery life, GPS cold start, and LoRa coverage under trees and terrain.

## 4. Submission and checkoff

- [ ] **GitHub.** Confirm that the submission link the teaching team opens points to the final firmware, Web version and README. If the course link points to `main`, merge the final commit into it first. The README states the demo devices, build and run entry points, validation results and known gaps.
- [ ] **Gradescope.** Export the root README PDF from the same GitHub commit, check tables, links and fonts, then upload. Book the teaching-team checkoff after both GitHub and Gradescope are submitted.
- [ ] **Live order.** Check device versions → three-tag check-in → SOS and C01 vibration → simulated possible fall → C01 gather and tag vibration → Web roll call and map update time → lost check-in, LoRa query and recovery → Memfault and Wi-Fi OTA. Confirm a valid fix before demonstrating location indoors.
- [ ] **Explain without AI.** Each team member can explain the BLE, LoRa and Wi-Fi split, signing and the current state of wireless data protection, the MCUboot memory map and failure rollback, one Closed Loop change confirmed or overturned by measurement, Memfault device diagnostics, and the purpose and frequency of data collection. Coordinates travel locally over LoRa and then BLE; base Wi-Fi is for diagnostics and updates. [Firmware security](en/FIRMWARE_SECURITY_CHECKOFF.md) · [Closed Loop](closed-loop/README.md) · [Fleet](en/FLEET_MANAGEMENT.md)
