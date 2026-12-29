# AGENTS.md

Rules for every coding agent on this repo (Cursor, Claude, Codex, Copilot, Gemini). If `CLAUDE.md`, `.github/copilot-instructions.md`, `.claude/skillz/SKILL.md`, or a project-notes file disagrees with this file, follow this file and fix the other one in the same change.

The root [README.md](README.md) is the description of the hardware. When this file and the README disagree about a part, pin, or power path, the README wins and this file gets updated in that same change.

## Spin geometry: leash poi, do not assume hub rotation

These are leash poi. The rotation center is the performer's hand, the end of the leash, not any LED. The whole strip sits out from that center and sweeps an arc. The default radius is 60 cm from the hand to the middle of the strip.

Draw images column by column at a fixed angular pitch (`degreesPerColumn`). Auto pitch sets that angle so the arc of one column at the radius equals the LED pitch, 144 LEDs/m (6.94 mm, `kSpinLedPitchMm` = 1000/144). At 60 cm that is 0.66 degrees (about 545 columns per revolution). The column index wraps at the bitmap width, so the picture tiles around the circle at its true aspect ratio.

Do not stretch one image across 360 degrees. Do not polar-map or radially warp a bitmap as if LED 0 were a hub. Do not give inner and outer LEDs different radii or per-LED timing compensation. LED 0 (`g_displayLedStart`) is the bottom of the image along the strip, not the center of rotation. Change this only if the owner asks.

## Paired storage: user files match on every paired poi

Any new or changed user storage on a poi must be mirrored to paired poi. Images, banks, saved patterns, and sequences are user storage. An upload, deletion, or rename on one poi happens on the other under the same filename or stem. This holds whenever the poi are paired, in mirror mode and in independent mode, and whichever poi made the change.

A follower stores and displays a mirrored image by stem, not by slot. Renaming an image keeps bank references to that image valid on both poi.

A storage change may touch the card only after the manifest can record it. A delete is saved as a tombstone before the file is removed. A rename, upload, delete, bank write, pattern save, or sequence write that cannot be recorded is not left on one card alone. A failed local delete is retried and is not reported as success.

A peer that is offline during a change is reconciled when it reconnects. A missing file is not a delete. Only a newer tombstone deletes. A properly recorded newer change still wins, including a follower edit made while the leader was offline. The pairing leader, the lowest MAC among saved peers, is the recovery source. When sync is recovering from a failure, or the cards disagree in a way revision cannot settle, such as equal revisions with different bytes, the follower copies the leader. A blank or freshly formatted card is filled from the peer and is never used to wipe the other card. If the leader card is blank or unreadable, do not erase the follower, and report that state. Report a failed or offline copy to the UI. Do not claim both cards match.

Drop a tombstone only after both poi have durably applied that deletion and both files are gone. If the peer is offline, the transfer failed, or a save failed, keep the tombstone. Clearing must not let the deleted file return, including when one poi clears before the other. A later file with the same name gets a revision from the saved manifest clock, so it stays newer than any tombstone still on either card.

ESP-NOW storage transfers stay authenticated. A received change is not sent back. Battery limits, LED config, gyro calibration, and pairing keys stay local to each poi. Change this only if the owner asks.

## Source of truth

- Read [README.md](README.md) before changing hardware, firmware, or docs. Agents have been reading it and leaving it stale. If your change makes a sentence in the README wrong, edit the README in the same PR.
- [docs/README.md](docs/README.md) is a map of the docs. It is not a second manual. Do not add a parallel "current hardware" section there.
- Detail lives in these pages. Edit the existing page. Do not add `QUICKSTART.md`, a second architecture doc, or a copy of the README under another name.
  - [docs/HARDWARE_BOM.md](docs/HARDWARE_BOM.md) — parts for one pair
  - [docs/FLASHING.md](docs/FLASHING.md) — PlatformIO, Arduino IDE, Teensy Loader, browser flashing
  - [docs/TROUBLESHOOTING.md](docs/TROUBLESHOOTING.md)
  - [docs/PROTOCOLS.md](docs/PROTOCOLS.md) — Teensy ↔ ESP32 serial frame `0xFF CMD LEN DATA 0xFE`
  - [docs/WIRING.md](docs/WIRING.md)
  - [docs/BREADBOARD_WIRING.md](docs/BREADBOARD_WIRING.md) — bench hookup from the pin defines
  - [docs/POWER_SUPPLY_DESIGN.md](docs/POWER_SUPPLY_DESIGN.md)
  - [docs/BATTERY_POWER_INTEGRATION.md](docs/BATTERY_POWER_INTEGRATION.md) and [docs/BATTERY_WIRING_QUICK_REFERENCE.md](docs/BATTERY_WIRING_QUICK_REFERENCE.md)

## Hardware baseline

This is the rebuild Jordan is building. Treat it as current even where an older sentence in the tree still says otherwise.

- Teensy 4.1 with two 8 MB PSRAM chips soldered on. The sketch halts if PSRAM is missing.
- ESP32-S3 DevKitC-1 N16R8 (16 MB flash, 8 MB PSRAM). WiFi/BLE and the web UI only. It does not drive the LEDs.
- UART, 115200: Teensy RX1 pin 0 and TX1 pin 1 ↔ ESP32 GPIO16 (RX) and GPIO17 (TX). This is the only link between the two chips, including SD access.
- Two clocked strips, 144 LEDs/m, 5050, 32 LEDs each, mounted back to back. They share Teensy pin 11 (data) and pin 13 (clock), so both show the same 32 frames. `NUM_LEDS` stays 32. The back side is a horizontal mirror, so text reads backwards there; a second data pin would be required to fix that. Keep the split off the shared clock and data lines short. Uncapped full white is 64 × 60 mA, about 3.84 A, before the boards. `MAX_BRIGHTNESS` is 199, so that case is 2996 mA. `LED_MAX_CURRENT_MA` is 3000. FastLED is given half of that (`FASTLED_BUDGET_MILLIAMPS`, 1500) because it only counts the 32 frames it clocks. The default chipset is APA102 (`pio run -e teensy41`). SK9822 is `POI_LED_SK9822` in `firmware/teensy_firmware/LedChipset.h`: `pio run -e teensy41_sk9822` on the breadboard, `pio run -e teensy41_sk9822_carrier` on the carrier. Same pins, same 60 mA model, same cap of 199. APA102's FastLED clock stays the template default (6 MHz). SK9822 passes 12 MHz. Defining `POI_LED_APA102` and `POI_LED_SK9822` together is an `#error`. Do not hand-edit `LED_TYPE` in the sketch to switch strips.
- Level shift: one SN74AHCT125 quad buffer per poi (14-pin DIP or SOIC, VCC = 5 V). It replaces the two SN74AHCT1G125 single-gate buffers, which are unavailable. Breadboard stage: two of its four channels, data (Teensy pin 11) and clock (pin 13), each output split to both strips; the other two tied off. Carrier v1 (planned first prototype after breadboard debugging): all four channels, strip A data 1A/1Y, strip A clock 2A/2Y, strip B data 3A/3Y, strip B clock 4A/4Y, all four OE to GND. Pinouts: [docs/HARDWARE_BOM.md](docs/HARDWARE_BOM.md).
- Carrier board: [hardware/nebula_carrier_v1/](hardware/nebula_carrier_v1/README.md) is the planned first prototype after breadboard debugging. The breadboard docs stay valid for the breadboard stage. On the carrier, Teensy pin 2 drives an on-board EN latch that turns the D24V50F5 off when pin 2 goes HIGH, and the latch resets when the pack is switched off for about 5 s. The firmware picks the pin 2 behavior at compile time: breadboard mode (`POI_BOARD_BREADBOARD`, the default, built by `pio run -e teensy41`) and carrier mode (`POI_BOARD_CARRIER_V1`, built by `pio run -e teensy41_carrier`). Carrier mode drives pin 2 LOW at boot and HIGH at cutoff. Defining both is an `#error`. Do not flash the carrier build on a breadboard wired pin 2 straight to EN, because driving pin 2 HIGH there is unsafe.
- Sacrificial LED count default is 0, and it stays configurable. The MOSFET-plus-sacrificial-LED chain is an alternative, not the default build.
- Portable power: 3S 1300 mAh drone LiPo on XT60 in a quick-swap pod on the spin axis, 10 A switch, INA219 on the handle side of the XT60, Pololu D24V50F5 (5 V, 5 A). No BMS. Bring-up power is a 5 V 4 A bench supply. The INA219 is on Teensy I2C pins 18 (SDA) and 19 (SCL), address 0x40. The sketch reads it when the chip answers. `GET /api/battery` returns that reading. No answer leaves monitoring off and the cutoff cannot trip. Below 10.5 V the LED brightness is capped; below 9.6 V the strip also blinks. A pack that stays under 9.0 V for about 3 seconds blanks the LEDs and drives Teensy pin 2 low into the D24V50F5 EN pin. That cutoff latches until a power cycle. A bus voltage under 6 V is not a pack. `GET` and `POST /api/battery/config` change the three voltages, the cutoff enable, and the capacity; the Teensy keeps them in EEPROM. The 0.1 Ω shunt stays a compile-time constant.
- GY-521 (MPU-6050) on that same I2C0 bus, address 0x68 with AD0 low, VCC from 3.3 V. Gyro full scale ±2000 deg/s. Default spin axis is Z (`GYRO_SPIN_AXIS`), the axis perpendicular to the spin plane when the PCB is parallel to that plane. Column time is degrees per column divided by the measured rate, so an image tiles around the circle and is not stretched to 360 degrees. Auto pitch (default on) sets that angle from the spin radius (default 60 cm) and the LED pitch, 144 LEDs/m. At 60 cm the column is 0.66 degrees. `GET /api/spin` is the live rate. `GET` and `POST /api/spin/config` store speed sync, auto pitch, radius (10–150 cm), degrees per column (0.2–10), and the minimum rate (default 180 deg/s) in EEPROM at address 32. No chip, sync off, or a slower spin keeps the fixed `frameDelay` column gate. Power the INA219 from 3.3 V too, so the shared bus is not pulled up to 5 V.
- Optional MAX9814 on Teensy A0, powered from 3.3 V. Pattern 4 (Fire) steps Fire2012 heat about every 16 ms, ignites at LED 0 (handle / bottom), and drifts toward the tip. A fresh gyro sample and MAX9814 energy lower cooling and raise sparking. A missing gyro or a quiet mic leaves the base fire.

A hardware change (part, pin, power path, LED count, level shifter) updates all of these in the same PR:

- [README.md](README.md)
- [docs/HARDWARE_BOM.md](docs/HARDWARE_BOM.md)
- [docs/WIRING.md](docs/WIRING.md) and the power docs listed above
- The pin defines in both `firmware/teensy_firmware/` and `firmware/esp32_firmware/`

The Teensy is the only device on the APA102 strip. LED rendering and which LEDs are lit belong in `firmware/teensy_firmware/`. `POST /api/brightness` clamps to `MAX_BRIGHTNESS` (199) on the ESP32 and again on the Teensy before `FastLED.setBrightness`. A value above 199 becomes 199. `POST /api/power/mode` can lower the stored brightness before forwarding it (`performance` and `balanced` use 199, `powersave` caps at 180, `ultrasave` at 80). `POST /api/pattern` clamps pattern `index` and `type` to 0–19. `POST /api/hardware/leds` rejects `numLeds` outside 2–32 and a sacrificial count that is not less than `numLeds`. `POST /api/mode` does not range-check mode or index.

## Firmware facts

Checked against the sketches.

- One Teensy sketch: `firmware/teensy_firmware/teensy_firmware.ino`. PlatformIO builds that sketch (`pio run -e teensy41` from the repo root). Arduino IDE can open the same file. There is no second Teensy tree.
- UART is Teensy `Serial1` (pins 0 and 1) ↔ ESP32 `Serial2` (GPIO16 RX, GPIO17 TX) at 115200.
- LED library is FastLED. Do not add a second LED library.
- Large Teensy buffers in the sketch (`images[]`, `cmdBuffer`) are `EXTMEM`. The sketch halts if PSRAM is absent. A 10-image build without PSRAM is not a supported target.
- BLE is the Nordic UART Service, implemented in `firmware/esp32_firmware/src/ble_bridge.cpp`.
- Multi-poi sync is ESP-NOW. The lowest MAC is the leader and is the only poi that sends the clock and the once-a-second show heartbeat. Pairing and the group key are stored on the ESP32. A new peer needs a 30 s pairing window on both poi. After that window, sync packets carry a counter and an HMAC. The README still treats synchronized behavior as experimental until it is tried on hardware.
- WiFi AP address is `192.168.4.1`. The mDNS hostname is `povpoi-` plus the last six characters of the device id, with colons removed. It is not a fixed `povpoi.local`. Windows often fails to resolve it (BUG-006).
- `SD_SUPPORT` is already defined. Image files are `/poi_images`, patterns are `/poi_patterns`, sequences are `/poi_sequences/default.seq`.
- `IMAGE_HEIGHT` is 32 (the array size). How many of those rows are shown is `g_displayLeds`. `DEFAULT_SACRIFICIAL_LEDS` is 0. `MAX_PATTERNS` is 20 (pattern ids 0–19; 19 is the whole-strip color fade).
- The serial frame is `0xFF CMD LEN DATA 0xFE` only. There is no second checksum framing. The ESP32 writes that UART only through `g_teensyUart`. Command routes wait for the Teensy ack. `POST /api/live` does not, because `0x05` has no ack. BLE forwards the Teensy reply as `0xD0 AA D1`. After an ack timeout the writer discards a late matching ack. A partial frame times out after 50 ms and the parser hunts for the next `0xFF`.
- Bring-up self-test: USB serial line `selftest` on either board, or `POST /api/selftest`. UART command `0x17` carries a token; the Teensy replies with marker `0xB4`. `GET /api/selftest` is the last result. The run prints PASS/FAIL lines on USB serial. It never drives `BUCK_EN_PIN` low and the LED walk stays at brightness 16, under `MAX_BRIGHTNESS`. No pin is defined as a button, so the test does not start from a held button.
- Microphone defines in the sketch: `AUDIO_PIN A0`, `AUDIO_SAMPLES 64`, `AUDIO_NOISE_FLOOR 50`. Power the MAX9814 from 3.3 V. Pattern 4 reads that same A0 stream through `AudioSense.h`.
- Battery: `BatteryMonitor.h` is included. Default pack is 1300 mAh 3S. The shunt assumption is 0.1 Ω (`R100`), calibration `4096`, current LSB 100 µA. UART battery command is `0x11` (reply marker `0xBE`). A bus voltage under 6 V is reported as no pack and does not cap brightness.
- Spin: `SpinSensor.h` is included. GY-521 at 0x68 on the INA219's I2C pins. UART `0x14` (reply `0xBF`) is the rate. UART `0x15` / `0x16` (reply `0xB2`) are the speed-sync settings. Image columns use that rate only while sync is on, a sample is fresh, and the absolute rate is at least the minimum. Patterns, live frames, and the retro strobe keep their own timers. The strobe path does not read the gyro.
- SD images are the source of truth. Uploads persist as native `.pov` under `/poi_images` (POV1 files stay readable and convert after load). Banks persist on the Teensy SD card (`/poi_banks/banks.json`) and name images by file stem. With no bank selected, including on boot, the Teensy plays every catalogued SD image for 30 s and picks the next at random, with no immediate repeat when more than one file exists. Demo pictures that live only in RAM do not count. No card or no images falls back to pattern 19, a whole-strip color fade that still respects `MAX_BRIGHTNESS`. That default show runs even if the ESP32 is absent. Starter images are optional (`POST /api/sd/starters`); boot does not seed Starter Bank A. The ESP32 owns a selected bank's entry clock and cues the Teensy with UART `0x18`. Each bank has a default duration (`intervalMs`). An entry may set `durationMs` to override it; an entry with no override follows the default, including after the default changes. In-order playback loops back to the beginning. Random mode, saved on the bank, picks the next entry from the same bank. Limits: 16 banks, 32 entries, 250 ms–1 h per entry.
- Large ESP32 staging buffers (HTTP image upload, scaled strip image, ESP-NOW mirror image cache, UART reply frame, BLE UART queue) are allocated from PSRAM with `heap_caps_malloc(..., MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)` and fall back to internal DRAM if PSRAM is missing. Small objects stay on the stack or in static DRAM. Do not put those large buffers back into static internal DRAM: Wi-Fi AP init needs that heap after BLE starts.

## Project memory

`docs/project_notes/` is the log (`bugs.md`, `decisions.md`, `key_facts.md`, `issues.md`). Procedure: [.claude/skillz/SKILL.md](.claude/skillz/SKILL.md).

Read this file and the README before the notes. If a note disagrees, fix the note. Do not put passwords or tokens in it.

After a bug fix or a hardware decision, add the bug or ADR entry and a line in `issues.md`. A hardware decision still updates the README, the BOM, and the wiring and power docs in the same PR.

## Definition of done

- Docs land in the same PR as the code or hardware change. The README is part of that, not a follow-up.
- Both PlatformIO builds compile when firmware or build config changes:
  - Teensy, from the repo root: `pio run -e teensy41` (APA102, breadboard). Also build `teensy41_carrier`, `teensy41_sk9822`, and `teensy41_sk9822_carrier` when the change touches the chipset flag, the board flag, or a shared Teensy source those envs compile. The root `platformio.ini` is the Teensy project (`src_dir = firmware/teensy_firmware`). Native checks: `pio test -e native` and `pio test -e native_sk9822`.
  - ESP32-S3, only from `firmware/esp32_firmware`: `pio run -e esp32s3`. That `platformio.ini` pins `platform = espressif32@6.9.0` (Arduino-ESP32 2.0.17) and `memory_type = qio_opi`. Do not bump the pin without a successful compile of this sketch. An unpinned install resolves to 8.x and does not compile. The board JSON name still prints "DevKitC-1-N8, No PSRAM"; the image is the 16 MB OPI build.
- A protocol change updates `docs/PROTOCOLS.md` and both sides of the link: the Teensy parser and the ESP32 sender, plus `firmware/esp32_firmware/webui/` when the React app sends that command. The on-device page in the ESP32 sketch uses the same REST API.

## Dead files

Delete an unused file. Do not move it to `archive/`, `old/`, `legacy/`, or a new folder to get it out of the way. Git history is the archive.

Do not add a second document for a topic that already has a page. Edit that page.

`BMPImageReader.h` and `BMPImageSequence.h` are unused today. Leave them until a change actually wires them in. Do not relocate them. `BatteryMonitor.h` and `SpinSensor.h` are included by `teensy_firmware.ino`.

## Branches and pull requests

- One branch per task. Small PRs.
- Firmware and firmware build config (anything under `firmware/`, any `platformio.ini`, any `.ino` / `.h` / `.cpp`) always go through a PR. Do not commit that onto `main` directly.
- Firmware changes and docs-only cleanup go in separate PRs.
- Before starting, list open PRs and remote branches. If an open PR already edits the files you need, wait or ask. Do not open a second branch on the same files.
- Rebase on `main` before finishing.
- Delete the branch after the PR merges.

## Working with other agents

- The PR description names the files and areas you touched.
- Leave a short handoff: what changed, what you did not finish, and which open PR this will conflict with.
- Do not edit a file another open PR is already changing unless the owner asked for that overlap.

## Known gotchas

- The Teensy sketch halts when the PSRAM chips are not soldered on. There is no supported 10-image fallback on this board.
- `COLOR_ORDER` is `BGR`. On first power-up, check it against a known red. Many APA102 and SK9822 strips are `BRG`.
- A Teensy with EEPROM magic `0xA5` at address 0, or an ESP32 that already saved `hw_sacLeds`, keeps that saved sacrificial count. The compile-time default does not erase that store.
- The INA219 warning caps brightness and blinks. In the default breadboard mode, the cutoff drives Teensy pin 2 low into the D24V50F5 EN pin and latches until a power cycle. Pin 2 stays high-Z (`INPUT_DISABLE`) at boot so the regulator's 100 kΩ pull-up to VIN holds EN on. In carrier mode (`teensy41_carrier`), pin 2 starts as an output LOW and the cutoff drives it HIGH into the carrier's EN latch. Do not add a pull-down on EN, and do not drive the pin high: EN sits at pack voltage. There is no BMS. A 0.1 Ω shunt is assumed; a different shunt makes the current reading wrong. A reading under 6 V does not warn and does not shut the buck off.
- A missing GY-521, or a spin under the saved minimum rate, leaves column timing on `frameDelay`. Speed-sync settings persist at EEPROM address 32 (magic `0xC6`). A `0xC5` degrees-per-image record is ignored. The record is separate from the battery record at 16. The spin axis is `GYRO_SPIN_AXIS` in `SpinSensor.h`, not a runtime field. LED pitch is `GYRO_LED_PITCH_MM` (144 LEDs/m, 1000/144 mm). ±2000 deg/s is the full scale.
- `BMPImageReader.h` and `BMPImageSequence.h` in `firmware/teensy_firmware/` are not `#include`d.
- Shipped UI is the React app in `firmware/esp32_firmware/webui/` (built to `dist/`) and the PROGMEM page in `esp32_firmware.ino` when SPIFFS has no `index.html`. `web_preview.html` and `test_webui_server.js` are local tools. Fixes to on-device behavior go in the React app or the sketch, not those two files.
- The PROGMEM page stays self-contained (no CDN, relative API paths). The React app is a normal Vite build and is allowed to use npm.

## Cursor Cloud

Build and test commands that work in the cloud environment, with no hardware attached:

| What | Command |
|---|---|
| Teensy firmware (APA102, breadboard) | `pio run -e teensy41` from the repo root |
| Teensy firmware (APA102, carrier) | `pio run -e teensy41_carrier` |
| Teensy firmware (SK9822, breadboard) | `pio run -e teensy41_sk9822` |
| Teensy firmware (SK9822, carrier) | `pio run -e teensy41_sk9822_carrier` |
| Teensy native tests | `pio test -e native` and `pio test -e native_sk9822` |
| ESP32-S3 firmware | `cd firmware/esp32_firmware && pio run -e esp32s3` |
| Web UI typecheck | `cd firmware/esp32_firmware/webui && npx tsc --noEmit` |
| Web UI build | `cd firmware/esp32_firmware/webui && npm run build` |
| Web UI dev server | `cd firmware/esp32_firmware/webui && npm run dev` (port 3000, host `0.0.0.0`) |
| Python tests | `cd examples && python3 -m pytest test_*.py -v` |
| Mock API | `node firmware/esp32_firmware/test_webui_server.js` (port 8765) |

`pio` is on `~/.local/bin`. Use `python3`. There is no ESLint config and no pre-commit hook; `tsc --noEmit` is the web UI check. The Vite dev server proxies `/api` to `VITE_API_PROXY_TARGET`, default `http://192.168.4.1`. Appending `-t upload` needs a connected board.
