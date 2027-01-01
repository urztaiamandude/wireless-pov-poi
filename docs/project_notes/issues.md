# POV Poi — Work Log & Issue Tracker

Current issue tracker aligned to the present repository structure.

---

## Status Legend

| Symbol | Meaning |
|--------|---------|
| ✅ | Complete |
| 🔄 | In Progress |
| ⏳ | Planned / Backlog |
| 🐛 | Known Issue |

---

## Current Repository Layout (Verified)

- `firmware/esp32_firmware/`
- `firmware/teensy_firmware/`
- `docs/`
- `examples/`

---

## Completed

- ✅ Teensy + ESP32 firmware communication over UART (115200)
- ✅ Web-based control flow from ESP32 firmware endpoints to Teensy commands
- ✅ BLE bridge implementation for ESP32 firmware (`src/ble_bridge.*`)
- ✅ Python image conversion and test utilities in `examples/`
- ✅ Android debug APK workflow (artifact `pov-poi-debug-apk`); Gradle wrapper 8.13 for AGP 8.13
- 2026-12-06: FEATURE — INA219 monitoring on the Teensy (1300 mAh, 0.1 Ω, UART `0x11`, `GET /api/battery`, brightness warning).
- 2026-12-06: FEATURE — Latched pack cutoff on Teensy pin 2 (D24V50F5 EN), default 9.0 V after 3 s. Runtime limits on `GET`/`POST /api/battery/config`, stored in Teensy EEPROM. ADR-013.
- 2026-12-06: FEATURE — GY-521 spin-rate column timing. UART `0x14`–`0x16`, `GET /api/spin`, settings in EEPROM at address 32. Missing chip keeps `frameDelay`. ADR-014.
- 2026-12-06: FEATURE — Leash tiling. Column time is degrees per column over the measured rate. Auto pitch from a 60 cm radius (1.59 deg). EEPROM magic bumped to `0xC6`. ADR-016.
- 2026-12-06: DOCS — Lock the leash-poi spin geometry into the agent rules. The hand is the center, not LED 0. ADR-017.
- 2026-12-06: FEATURE — microSD male-to-female flex ribbon, 15 cm or shorter, so the card can be swapped without opening the handle. ADR-015.
- 2026-12-06: HARDWARE — APA102 strips are 144 LEDs/m, two 32-LED segments back to back on one data/clock pair. Auto pitch at 60 cm is 0.66 deg. Full white is about 3.84 A. ADR-018.
- 2026-12-07: FIRMWARE — Brightness cap 199 and FastLED budget 1500 mA so 64 LEDs at full white stay at 2996 mA. ADR-019.
- 2026-12-07: FIRMWARE — Bring-up self-test over USB serial, UART `0x17`, and `/api/selftest`. The run does not drive pin 2. No button pin, so there is no held-button start. ADR-020.
- 2026-12-12: FIX-011 — UART frames are sized by their length. A payload byte of 0xFE no longer ends the frame. BUG-011.
- 2026-12-12: FIX-012 — Image uploads scale to 32 rows before the Teensy, and receiveImage() refuses a frame that does not fit the 400×32 array. BUG-012.
- 2026-12-13: FIX-013 — Uploads and POV1 files place the bottom row on LED 0. Height stays 32 unless the width cap shrinks it. Teensy auto-saves still load. ADR-021. BUG-013.
- 2026-12-13: FIX-014 — Colour strobe tiles hold a whole number of palette cycles (60×32, 12 flashes, for the complementary and triadic images). BUG-014.
- 2026-12-17: FEATURE — ESP-NOW pairing is saved, a new peer needs a 30 s window on both poi, and the lowest MAC rebroadcasts the show about once a second and is the only clock leader. Packets after the window carry a counter and an HMAC under the group key. ADR-022. BUG-015.
- 2026-12-17: FIX — Mirror show ordering ignores late `MSG_SET_*` and older proposals. Pair and unpair clear the applied sequence. The clock queue drains before a new leader clears the offset. The peer table and the saved blob share one lock. The auth tag includes the sender MAC, a reboot skips 256 send counters, and a pair resumes counters without lowering a watermark. ADR-022.
- 2026-12-17: FIX — A cleartext pair packet does not change either replay counter. Dropping the last peer keeps the send counter so a re-pair does not stall. ADR-022.
- 2026-12-17: FIX — The sync auth tag includes the destination MAC. A captured unicast is not accepted by another member of the group. ADR-022.
- 2026-12-17: FIX — Removing a peer while another stays paired keeps that MAC's receive counter, including in the saved blob (version 3). Pairing it again does not accept a frame captured before the removal. ADR-022.
- 2026-12-17: FIX — The pairing window closes after 30 seconds and stays closed when `millis()` wraps. A poi left on does not accept a cleartext pair again or send the group key. ADR-022.
- 2026-12-17: FIX — Removed-MAC receive counters are saved apart from the six paired peers, and pairing a MAC again drops it from that table. ADR-022.
- 2026-12-17: FIX — Those counters are in the same Preferences blob as the paired peers (version 4), so one write cannot save the peer list and drop the counter. ADR-022.
- 2026-12-17: FIX — Dropping the last peer keeps that MAC's receive counter. A missed unpair can restore the old group key on the next pair. ADR-022.
- 2026-12-20: FIX-020 — One ESP32 UART writer, command routes wait for the Teensy ack, a dropped frame byte times out or resyncs on the next `0xFF`, and BLE forwards only the reply that belongs to the command just sent. BUG-020.
- 2026-12-18: FEATURE — Teensy builds can select SK9822 (`pio run -e teensy41_sk9822`, or `teensy41_sk9822_carrier` on the carrier). APA102 stays the default. `MAX_BRIGHTNESS` stays 199. ADR-023.
- 2026-12-20: FIX-017 — BLE `CC_SET_PATTERN` inserts slot 0 on an 8-byte type-first body and forwards a 9-byte slot-first body. BUG-017.
- 2026-12-20: FIX-018 — Mode 2 index `0xFF` auto-cycles active pattern slots. BLE `CC_SET_PATTERN_ALL` uses that trigger. BUG-018.
- 2026-12-20: FIX-016 — Pattern Library review fixes: inspiration credits, matching family tab and selection, Fire preview reset, Shuffle tab sync, square spin canvas on resize, and accurate Live Stream wording. BUG-016.
- 2026-12-20: FEATURE — Mirror mode copies HTTP image and sequence uploads over ESP-NOW chunks. Independent mode applies `MSG_SET_*` only as a unicast. The broken `/api/sync/push` and `/api/sync/execute` routes are removed. ADR-026. BUG-021.
- 2026-12-20: FIX — Mirror content receive holds the UART buffer, applies ACKs on `loop()`, checks the begin sender, advances the image slot, and lets only the leader catch-up send a cache. BUG-022.
- 2026-12-20: FIX — A received mirror copy is cached and not sent back. Begin retries cover the UART hold. A mirrored sequence is checked before the UART write. BUG-023.
- 2026-12-20: FIX-024 — Vite production build emits one classic deferred script for SPIFFS and Capacitor. BUG-024.
- 2026-12-20: FIX-025 — Move ESP32 image, sync, UART, and BLE staging buffers into PSRAM so Wi-Fi AP init has internal DRAM after BLE starts. BUG-025.
- 2026-12-21: FEATURE — Starter Bank A adds A13 Roaring Fire, a seamless 180×32 fire tile with outer tips on LED 31.
- 2026-12-21: FEATURE — Pattern 4 fire steps at 16 ms, stretches toward the tip as gyro spin rises, and flares with MAX9814 energy and beats. ADR-027.

---

## Active

- 🔄 Hardware validation of recent firmware and documentation changes
- 🔄 Continued stabilization of ESP32/Teensy integration on physical devices
- 2026-12-20: FIX-019 — Clamp frame rate to 10–1000 FPS, cap image slots at 127, persist sequences to SD, and stop SD load from defaulting to demo slot 0. BUG-019.

---

## Backlog

- ⏳ OTA update workflow hardening
- ⏳ Additional runtime diagnostics for field troubleshooting
- ⏳ Expanded hardware-in-the-loop test coverage

---

- 2026-12-28: Bank playlists — saved standard/show banks on the ESP32, UART 0x18 entry cues to the Teensy, quick-access Fire/music-reactive, Banks UI replacing the fixed Pattern Library grid. ADR-028.
- 2026-12-29: SD images are the source of truth. Default show shuffles every SD image for 30 s, or color-fades when the card is empty or missing. Banks live in `/poi_banks/banks.json`. Starter images are optional. ADR-029 supersedes ADR-028.
- 2026-12-29: FIX-027 — failed bank writes restore RAM, default show re-finds the current stem after a catalog refresh, and a silent or rejected upload leaves the default show running. The later one-bank-type change supersedes the standard-bank interval rule from that fix.
- 2026-12-29: Banks are one type. Each bank has a default duration, optional per-entry overrides, in-order loop, and a saved random switch. ADR-029.
- 2026-12-29: FIX-028 — a rejected bank-file write-begin no longer leaves a length that can overflow the 24000-byte write buffer.
- 2026-12-29: FIX-029 — paired poi copy user SD storage by stem, reconcile after a peer returns, and duration fields commit only a finished valid value. ADR-030. BUG-029.
- 2026-12-29: FIX-030 — paired storage keeps the previous file and manifest across a failed read or write, and does not report synced until the file is present. BUG-030.
- 2026-12-29: Paired storage drops a deletion tombstone only after both poi have applied it, and a later file of the same name uses the manifest clock. ADR-030.
- 2026-12-29: FIX-031 — a storage change is recorded before it is left on the card, and failure recovery copies the pairing leader unless that card is blank or unreadable. BUG-031. ADR-030.
- 2026-12-29: FIX-032 — a delete stays deleted across backup recovery, a failed save, and a failed removal, and one bad file no longer blocks the storage scan. BUG-032. ADR-030.
- 2026-12-29: FIX-033 — a failed rename keeps the restored image, a failed copy stays failed, a zero-CRC tombstone does not delete a replacement, and an interrupted delete does not restore a leftover backup. BUG-033. ADR-030.
- 2027-01-01: DOCS — delete unused duplicates: HARDWARE_SPECS, SD_IMPLEMENTATION_SUMMARY, ORIENTATION_FIX, TEST_MODE, and the leftover `.github/tasks` prompts.

## Known Issues

- 🐛 mDNS hostname reliability can vary by client OS/network setup (fallback: direct IP)
- 🐛 Serial link currently has no flow-control lines; packet framing remains required
- 🐛 Mirror mode still does not copy live frames or an SD load. ESP-NOW sync has not been tried on two real poi.

---

## Notes

- This tracker intentionally excludes references to removed/nonexistent trees.
- The stale PlatformIO Teensy-firmware issue entry was removed because that tree is not present on main.
