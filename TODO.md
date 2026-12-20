# Open work

Checklist for the rebuild on `main` through the bring-up self-test (PR #218). Hardware has not been validated end to end. Firmware items are separate pull requests, one area at a time. This file is the working list. Bug detail stays in [docs/project_notes/issues.md](docs/project_notes/issues.md). The battery plan stays in [docs/BATTERY_IMPLEMENTATION_ROADMAP.md](docs/BATTERY_IMPLEMENTATION_ROADMAP.md).

## Recently completed

- [x] Docs match the sketches that actually build (#207): UART pins, routes, 32 LEDs, sacrificial default 0, image slots the ESP32 can reach, pairing and BLE behavior.
- [x] Capacitor app uses the saved poi address (`192.168.4.1` by default) instead of the phone's own host (#206). Display Config can edit it and **Test connection** hits that address.
- [x] Web UI placeholder controls removed. Live draw on the dashboard posts frames to `POST /api/live` (#208).
- [x] GitHub Actions **Android debug APK** workflow builds `pov-poi-debug-apk` (`app-debug.apk` inside the zip) on pushes to `main` (#209).
- [x] LED pitch set to 144 LEDs/m (#216, `773d46d`). `kSpinLedPitchMm` in `SpinGeometry.h` is 1000/144 mm (about 6.94 mm). Auto pitch at a 60 cm radius is 0.66 deg per column. Two 32-LED APA102 strips (144/m, 5050) sit back to back on the same clock and data pins. The back side shows a mirrored image, which is accepted.
- [x] LED current cap for both strips (#217, `5e586d6`). `PHYSICAL_STRIP_COUNT` is 2 and `LED_MAX_CURRENT_MA` is 3000 in `LedPower.h`. `MAX_BRIGHTNESS` is 199, so full white on both strips is 2996 mA (`3840 × 199 / 255`). FastLED uses `setPowerModel(PowerModelRGB(100, 100, 100, 5))` and `setMaxPowerInVoltsAndMilliamps(5, 1500)`, half the budget because it only sees the 32 frames it clocks. `POST /api/brightness`, the UART `0x06` handler, and a peer brightness clamp to 199. Power-mode caps are 199, 180, and 80.
- [x] Breadboard wiring guide, [docs/BREADBOARD_WIRING.md](docs/BREADBOARD_WIRING.md) (`ad5dee2`). Pin-by-pin table, diagram, power path, pre-power checklist, and a section on what the code does not decide.
- [x] Bring-up self-test (#218, `6a00847`, ADR-020). Start it with `selftest` on the Teensy or ESP32 USB serial, or `POST /api/selftest`, which sends UART `0x17` with a one-byte token and gets reply marker `0xB4`. `GET /api/selftest` returns the last report. Both the embedded page and the React dashboard have a self-test card. The steps are an I2C scan, INA219 readings, GY-521 WHO_AM_I and gyro Z, a 32-LED walk then red, green, and blue at brightness 16, a UART echo, the SD root, and the cutoff config. It never drives pin 2.

Checked and not left open: `docs/API.md` does not claim pattern speed is 1–100. It also does not state the range. Firmware stores a `uint8_t` (`patterns[].speed`, comment 1–255). The embedded page slider is 1–255. The React app clamps to 1–255, and to 1–127 for Retro Strobe (pattern 18), because bit 7 is the RGB-mode flag.

## Hardware bring-up and on-device testing

Next, once the parts are here. Bench supply first. The pack has no BMS.

- [ ] Wire one poi from [docs/BREADBOARD_WIRING.md](docs/BREADBOARD_WIRING.md) and go through its pre-power checklist.
- [ ] Bench bring-up on a 5 V 4 A supply. Flash the Teensy 4.1 (`pio run -e teensy41` from the repo root) and the ESP32-S3 DevKitC-1 N16R8 (`pio run -e esp32s3` from `firmware/esp32_firmware`). Both PSRAM chips have to be soldered on the Teensy; the sketch halts without them.
- [ ] After flashing, run `selftest` on the bench supply before any other check: USB serial on the Teensy or the ESP32, or the self-test card in either UI.
- [ ] On first light, confirm `COLOR_ORDER` `BGR` with the self-test's red, green, and blue step. Many APA102 strips are `BRG`. The back strip shows a horizontal mirror. That is expected.
- [ ] Set brightness to 199 with both strips full white and confirm the bench supply reads under 3 A. `MAX_BRIGHTNESS` 199 is 2996 mA (`3840 × 199 / 255`).
- [ ] Download `pov-poi-debug-apk` from a green **Android debug APK** run on `main`, install it, join `POV-POI-WiFi` / `povpoi123`, confirm `192.168.4.1` in Display Config, tap **Test connection**, then try brightness, patterns, image upload, Image Lab, and Live draw.
- [ ] If the APK is not installed, the same address in the phone browser serves the React app when SPIFFS has `/index.html`, and the embedded page when it does not.
- [ ] On the 3S 1300 mAh LiPo, confirm `GET /api/battery` against a meter. The warning caps brightness at 10.5 V and blinks at 9.6 V. A pack that stays under 9.0 V for about 3 seconds should blank the LEDs and hold the buck off until a power cycle. There is no BMS. A bench 5 V supply should show "no pack" and leave the buck on. Confirm the EN wire is Teensy pin 2 with no added pull-down.
- [ ] Teensy pin 13 is the APA102 clock (`CLOCK_PIN`) through the SN74AHCT125 quad buffer (one clock channel on the breadboard, two on the carrier v1, one per strip). The onboard LED is on that same pin, so it follows the LED clock. It is not a status heartbeat.

## Firmware

Each block is its own pull request. A protocol change updates `docs/PROTOCOLS.md`, both sides of the UART link, and the React app when it sends the command.

### Battery monitor (INA219)

Wired in. Teensy I2C0, SDA pin 18, SCL pin 19, address `0x40`. Capacity default 1300 mAh. Shunt assumption 0.1 Ω, calibration 4096, current LSB 100 µA. UART `0x11`, `GET /api/battery`, brightness cap at 10.5 V, blink at 9.6 V. Cutoff at 9.0 V drives Teensy pin 2 into the D24V50F5 EN pin. Both UIs show the reading and the limit controls.

- [x] Compile `BatteryMonitor.h` into `teensy_firmware.ino` and read the INA219 without blocking the LED loop for a full conversion.
- [x] Capacity default is 1300 mAh. `setLimits` changes it at runtime. The old 1500 mAh constant is gone.
- [x] Calibration matches a 0.1 Ω shunt. Current is `raw * 0.0001` A. Confirm the breakout is marked R100.
- [x] UART `0x11` / reply `0xBE`, `GET /api/battery`, low-battery brightness cap, readout on the embedded page and the React app.
- [ ] Try it on a real INA219 and a 3S pack. Confirm pin 2 shuts the D24V50F5 off only after the debounce, and that a power cycle on a charged pack brings it back. The 0.1 Ω shunt marking is still unchecked.

### Spin rate (GY-521)

Wired in. Same Teensy I2C0 bus as the INA219, address `0x68`, AD0 low, VCC 3.3 V. Gyro ±2000 deg/s. Default axis Z. Images tile at a fixed degrees-per-column (auto from a 60 cm radius, 0.66 deg, 144 LEDs/m). Minimum 180 deg/s. UART `0x14`, `GET /api/spin`. Settings on `GET`/`POST /api/spin/config`, EEPROM address 32, magic `0xC6`. No chip, or a slower spin, keeps `frameDelay`.

- [x] Compile `SpinSensor.h` into `teensy_firmware.ino`. One I2C transaction per poll, skipped while the INA219 holds the bus. Missing WHO_AM_I leaves the frame-delay gate unchanged.
- [x] UART `0x14`/`0xBF`, `0x15`/`0xB2`, `0x16`, and the REST routes. Both UIs show rev/s, RPM, and the three settings.
- [ ] Try it on a real GY-521. Confirm axis Z matches the axle when the PCB is parallel to the spin plane, and that a spin above 180 deg/s keeps the column angle (the picture tiles) while a slow swing does not.

### Memory safety and bounds

- [x] `receiveImage()` used to accept height up to `IMAGE_HEIGHT * 2` (64) and index `pixels[x][y]` with that limit. The array is 400×32. `POST /api/image` now scales to height 32 (width proportional, cap 400) before the UART frame, and the Teensy drops a frame that is still outside the array.
- [x] `handleSetFrameRate()` stores any `uint16_t` and sets `cachedFrameDelay` with `(uint8_t)(1000 / frameRate)`. Below 10 FPS that byte overflows. Clamp the route to 10–1000 FPS. The Teensy already treats 1000 as the fastest delay it will run (1 ms).

### UART framing and reliability

The Teensy sends an ack from `parseCommand()`. ESP32 command routes wait for that ack, or return 504/503. Live frames stay on the write-only path because `0x05` has no ack. `g_teensyUart` is the only `Serial2` writer. BLE queues frames for the Arduino loop, which forwards the Teensy reply as `0xD0 AA D1` only when that reply belongs to the command just sent. Self-test holds the UART session across every `0xB4` report. After an ack timeout the writer discards a late matching ack. Framing uses a 50 ms idle timeout and resyncs on the next `0xFF` after a bad length or trailer. The wire format is unchanged, so there is still no checksum byte.

- [x] One writer for the Teensy UART.
- [x] Wait for the Teensy ack (or a real error) before returning success.
- [x] Harden baud and framing so a dropped `0xFF` / `0xFE` cannot desync the parser. Payload `0xFE` no longer ends a command early: every command is sized by its length field, and the ESP32 counts the fixed battery and spin replies. A dropped byte now times out or resyncs on the next start marker.

### SD persistence and PSRAM slots

Images (`.pov` in `/poi_images`) and pattern presets (`.pat` in `/poi_patterns`) are saved. Sequences persist to `/poi_sequences/default.seq` and reload on boot.

- [x] Save sequences to the SD card and reload them on boot. The Teensy replaces `/poi_sequences/default.seq` after a valid `0x04` upload and reloads that file after the demo sequence is created. The new record is written to `default.tmp` first, and `default.seq` is replaced only after that write is complete. Boot accepts only a file whose size is exactly one SEQ1 record.
- [x] PSRAM `MAX_IMAGES` is 128. Boot auto-load fills slots from 5 through 127. Sequence items still store the image index in 7 bits, so every allocated slot is selectable.
- [x] `POST /api/sd/load` uses the next user slot (5–127) when `slot` is omitted. An explicit slot must be an integer 0–127. Demo slot 0 is used only when the client asks for it.

### BLE

- [x] `CC_SET_PATTERN` (`0x04`) maps to Teensy `0x03` with the 9-byte body `slot, type, r1, g1, b1, r2, g2, b2, speed`. An 8-byte type-first payload gets slot 0 inserted. A 9-byte slot-first payload is forwarded as-is. See [docs/BLE_PROTOCOL.md](docs/BLE_PROTOCOL.md).
- [x] `CC_SET_PATTERN_ALL` (`0x06`) sends mode 2 with index `0xFF`. The Teensy auto-cycles active pattern slots every 4 seconds from the synced clock and wraps.

### OTA

No `/api/ota/esp32` or `/api/ota/teensy` handler. The React OTA screen was removed on purpose (`firmware/esp32_firmware/webui/README.md`).

- [ ] Add those two endpoints, then put an update screen back. Until then, flash over USB.

### Multi-poi sync

ESP-NOW pairing and sync mode are saved. The lowest MAC is the leader. Nothing is tried on two poi yet. Detail is in [docs/POI_PAIRING.md](docs/POI_PAIRING.md).

- [x] Persist pairing across reboot.
- [x] In mirror mode, copy images (and sequences), not only mode, pattern, brightness, frame rate, and the time sync.
- [x] In independent mode, ignore incoming `MSG_SET_*` from the other poi. Time sync and the show heartbeat are already ignored there. `peercmd` still uses `MSG_SET_*`, so those unicasts are applied.
- [x] Replace or remove the legacy HTTP routes. `POST /api/sync/push` acks and does not apply the body. `POST /api/sync/execute` reports `settingsUpdated: true` even when nothing was sent.
- [ ] Run the ESP-NOW path on two real poi before treating sync as more than experimental.

### Security

The AP password is `povpoi123`. Routes have no auth.

- [ ] Optional WiFi or API authentication.
- [ ] Tighten `server.enableCORS(true)` in `esp32_firmware.ino` (open CORS on every route).

### Patterns and visual modes

- [ ] Spinning-fire emulation mode: simulate fire poi being spun (flickering flame at rest, reactive flame trail and ember intensity driven by GY-521 spin speed while spinning). Keep `MAX_BRIGHTNESS` ≤ 199; any new mode settings are a UI prerequisite for the full web UI.

### Embedded PROGMEM page

`rootPage` in `esp32_firmware.ino` is what `http://192.168.4.1` serves when SPIFFS has no `/index.html`. It is a second UI on the same REST API (pattern speed slider already 1–255, image upload, basic control).

- [ ] Keep it self-contained (no CDN) and either trim it to a small fallback or bring it in line with the React app. Do not let the two drift on commands the sketch actually sends.

## Web app, tooling, and repo cleanup

Not firmware. These can land without a Teensy or ESP32 change. Firmware and docs-only edits stay in separate pull requests.

- [ ] `firmware/esp32_firmware/webui/components/WiringGuide.tsx` draws UART, power, and pins 11/13 straight to the strip. It does not show the SN74AHCT125 quad buffer (VCC 5 V, OE to GND on the channels in use) on those pins.
- [x] `examples/image_converter.py` and `examples/image_converter_gui.py` default to 32 rows. A width cap shrinks height. Output stays upright; the firmware places the bottom row on LED 0.
- [ ] Decide whether to delete [docs/SD_IMPLEMENTATION_SUMMARY.md](docs/SD_IMPLEMENTATION_SUMMARY.md). It is marked obsolete and describes `firmware/teensy41/`, which is not in the tree. Running SD code is in `teensy_firmware.ino` (`/poi_images`, `/poi_patterns`).
- [ ] State pattern `speed` as 1–255 in `docs/API.md` (see the check in Recently completed). Retro Strobe's 1–127 slider limit belongs in that sentence.
- [ ] Multi-poi controls in the React app after the firmware sync items above work on hardware. The dashboard still seeds one local device card. It does not drive ESP-NOW.
- [ ] `.github/workflows/ai-agent-automation.yml` is `disabled_inactivity` on GitHub. The file still has the Teensy and ESP32 PlatformIO jobs and runs on every pull request when enabled. Re-enable it, or replace it, only if those builds should gate merges again. The dynamic CodeQL scan is a separate, active workflow.
