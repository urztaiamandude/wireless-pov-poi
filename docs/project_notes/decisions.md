# POV Poi — Architectural Decision Records (ADRs)

Check this file before proposing any architectural change. Entries are numbered; superseded decisions are marked.

---

### ADR-001: One Teensy sketch, PlatformIO preferred

**Date**: Project inception, revised 2026-11-21  
**Status**: Active.

**Context**: Earlier notes described a second PlatformIO Teensy tree. That tree is not in the repository.

**Decision**: `firmware/teensy_firmware/teensy_firmware.ino` is the only Teensy firmware. Build it with PlatformIO from the repository root (`pio run -e teensy41`). Arduino IDE + Teensy Loader is an alternate way to compile and flash the same file. ESP32-S3 builds only from `firmware/esp32_firmware`, which pins `platform = espressif32@6.9.0`.

**Alternatives**: Maintaining two Teensy codebases. Rejected. There is one sketch.

**Consequences**: Features land in the one sketch. Do not add a second Teensy tree.

---

### ADR-002: All 32 LEDs display; sacrificial count defaults to 0

**Date**: Early hardware design, revised 2026-11-21  
**Status**: Active.

**Context**: The strip has 32 APA102s. Teensy GPIO is 3.3 V and the strip wants 5 V clocks and data. An earlier build darkened LED 0 and hoped the first pixel would level-shift the rest. MOSFET shifter modules were a poor fit.

**Decision**: Fit AHCT buffers for data and clock (originally two SN74AHCT1G125; since 2026-12-16 one SN74AHCT125 quad buffer, because the single-gate part is unavailable; the carrier v1 uses all four of its channels). `DEFAULT_SACRIFICIAL_LEDS` is 0, so LEDs 0–31 all display. The count stays runtime-configurable (command `0x09`, web UI, EEPROM) for a fallback build that still uses a sacrificial pixel. `NUM_LEDS` stays 32.

**Alternatives**: Sacrificial LED 0 as the default. Kept only as the documented fallback.

**Consequences**: Image height follows `g_displayLeds` (32 with a fresh EEPROM). Do not hard-code 31.

---

### ADR-003: Image HEIGHT follows the display LED count

**Date**: Early firmware design, revised 2026-11-21  
**Status**: Active

**Context**: POV images must map to the LEDs that are actually lit. Rotation sets how wide the image can look, not how many LEDs exist.

**Decision**: HEIGHT is `g_displayLeds` (32 when the sacrificial count is 0). WIDTH (column count) comes from the source aspect ratio: `frame_count = round(source_width × (display_leds / source_height))`, capped by `IMAGE_MAX_WIDTH` (400 with the PSRAM build).

**Alternatives**: A fixed height one LED shorter than the strip. Withdrawn. Height follows `g_displayLeds`.

**Consequences**: Converters and the upload path must use the active display height. "Width" means time slices along the spin, not a physical pixel pitch.

---

### ADR-004: ESP32-S3 N16R8 (16 MB Flash, 8 MB PSRAM) is the recommended co-processor variant

**Date**: Mid-project hardware revision  
**Status**: Active

**Context**: Original builds used generic ESP32 WROOM-32 (4 MB Flash, no PSRAM). Expanding image storage and web UI size strained the 4 MB limit.

**Decision**: New builds should use **ESP32-S3 N16R8** (16 MB Flash + 8 MB integrated PSRAM). Existing ESP32 builds are still supported but not recommended for new work.

**Alternatives**: ESP32 with external SPI flash — more complex, higher cost. Staying on ESP32 — limits future image storage growth.

**Consequences**: PlatformIO env `esp32s3` is the default for new builds. PSRAM must be explicitly enabled (OPI PSRAM mode). All new ESP32-S3 code should use `ps_malloc()` for large buffers.

---

### ADR-005: FastLED library for APA102 LED control (Teensy side)

**Date**: Project inception  
**Status**: Active

**Context**: Multiple LED libraries exist for Arduino-compatible platforms.

**Decision**: Use **FastLED** for all LED control on Teensy 4.1. It has mature APA102 SPI support, extensive effects primitives (HSV, palettes), and the team is familiar with its API.

**Alternatives**: Adafruit NeoPixel/DotStar — less performant for APA102 at high frame rates. Raw SPI — more control but more code.

**Consequences**: All pattern code, color manipulation, and LED array operations use FastLED types (`CRGB`, `CRGBPalette16`, `CHSV`, etc.). Do not introduce a competing LED library.

---

### ADR-006: No master/slave hierarchy for multi-POI sync — peer-to-peer only

**Date**: Sync feature implementation  
**Status**: Superseded in part by ADR-022

The "either poi works alone" part still holds. The "no device sends the clock or the show" part does not: ADR-022 elects a leader by MAC.

**Context**: When synchronizing multiple poi devices for paired performance use, a master/slave model is the simplest to implement but creates a single point of failure.

**Decision**: All poi devices are **equal peers**. Discovery via mDNS, bidirectional sync of images/patterns/settings. No device is designated as master.

**Alternatives**: Designated master device — simpler protocol but if master fails, all devices lose sync reference.

**Consequences**: Sync protocol must handle conflict resolution without a single authority. Each device operates standalone; sync is an optional enhancement, not a dependency.

---

### ADR-007: WiFi Access Point mode (not STA/router mode) as the primary wireless interface

**Date**: Project inception  
**Status**: Active

**Context**: The poi is a portable device used in performance environments where a known WiFi router may not be available.

**Decision**: ESP32 operates as a **WiFi Access Point** (SSID: `POV-POI-WiFi`, password: `povpoi123`, IP: `192.168.4.1`). Clients connect directly to the poi. No internet or external router required.

**Alternatives**: Station mode (connect to existing WiFi) — requires configuration per environment, impractical at performances. Both modes simultaneously — possible but adds complexity.

**Consequences**: No internet access from the connected device while using poi WiFi. BLE (Nordic UART Service) available simultaneously as a lower-power control channel.

---

### ADR-008: Serial UART at 115200 baud for Teensy↔ESP32 inter-processor communication

**Date**: Project inception  
**Status**: Active

**Context**: Teensy 4.1 and ESP32 are separate processors that must exchange display commands and image data.

**Decision**: Use hardware UART at **115200 bps** (Teensy TX1/pin1 → ESP32 RX2/GPIO16; ESP32 TX2/GPIO17 → Teensy RX1/pin0). Common ground required.

**Alternatives**: SPI between processors — faster but requires more pins and more complex protocol. I2C — too slow for image data.

**Consequences**: Must implement packet framing to avoid data loss (see BUG-004). Frame rate for large image transfers is limited by UART bandwidth; optimize by caching on Teensy side.

---

### ADR-009: EXTMEM (Teensy) and ps_malloc (ESP32-S3) required for all large buffers

**Date**: During PSRAM integration  
**Status**: Active

**Context**: Image frame buffers and other large data structures exceed on-chip SRAM on both processors.

**Decision**: On **Teensy 4.1**, large global arrays must be declared with `EXTMEM`. On **ESP32-S3**, large dynamic allocations must use `ps_malloc()`, never `malloc()` or `new`.

**Alternatives**: Limit buffer sizes to fit in SRAM — restricts image count and resolution. External SPI RAM chip — already provided by PSRAM on both boards.

**Consequences**: All future features requiring significant memory must plan for EXTMEM/ps_malloc from the start. Add boot-time PSRAM size checks.

---

### ADR-010: BLE uses Nordic UART Service (NUS) for cross-platform compatibility

**Date**: BLE implementation  
**Status**: Active

**Context**: BLE control was added as a lower-latency, lower-power alternative to WiFi. Multiple client platforms (Android, iOS, Windows, Web via Chrome/Edge) must be supported.

**Decision**: Use **Nordic UART Service (NUS)** UUIDs (service `6E400001-...`, TX `6E400003-...`, RX `6E400002-...`). This is a well-known pseudo-standard supported by nRF Connect, Flutter BLE libs, and Web Bluetooth.

**Alternatives**: Custom GATT profile — more control but requires custom client code on every platform. HID profile — only suitable for simple input, not bidirectional data.

**Consequences**: All BLE commands follow the NUS framing. Device advertises as `Wireless POV Poi`. BLE and WiFi operate simultaneously.

---

### ADR-011: docs/project_notes/ is the canonical location for project memory

**Date**: 2025 (project memory setup)  
**Status**: Active

**Context**: AI coding assistants (Claude Code, etc.) lose context between sessions. Critical decisions, bugs, and facts need a persistent, version-controlled home.

**Decision**: All project memory lives in `docs/project_notes/` (bugs.md, decisions.md, key_facts.md, issues.md). This directory is part of the repo and looks like standard engineering documentation.

**Alternatives**: A separate `ai-memory/` folder — stigmatized as AI tooling, unlikely to be maintained by non-AI-assisted contributors.

**Consequences**: All team members (human and AI) should consult and update these files. CLAUDE.md links to them so Claude Code auto-loads them at session start.

---

### ADR-012: INA219 monitor, 0.1 Ω shunt, brightness warning

**Date**: 2026-12-06
**Status**: Superseded in part by ADR-013

The calibration, capacity, and brightness warning below still stand. The sentence that firmware does not switch the pack off does not. ADR-013 is the cutoff.

**Context**: The BOM already places an INA219 on Teensy I2C0 (SDA 18, SCL 19, address 0x40), on the handle side of the XT60. `BatteryMonitor.h` was not compiled in. Its comments said calibration 4096 was 10 A on a 0.004 Ω shunt, while `0.04096 / (0.004 * 10)` is 1024, and `getCurrent()` multiplied by 0.001. The portable pack is a 3S 1300 mAh LiPo with no BMS.

**Decision**: Compile the monitor into the Teensy sketch. Assume the common breakout shunt, 0.1 Ω (R100). Calibration stays 4096, which is `trunc(0.04096 / (0.0001 A * 0.1 Ω))`, and current is the register times 100 µA. Full scale is about 3.2 A. Capacity default is 1300 mAh. Warn at 10.5 V by capping FastLED brightness at 80. At 9.6 V cap brightness at 32 and blink the strip dark for 120 ms every 2 s. A bus voltage under 6 V is reported and does not warn, so the bench 5 V rail does not dim the LEDs. The ESP32 only forwards UART `0x11` as `GET /api/battery`. Firmware does not switch the pack off.

**Alternatives**: Hard-coded 1500 mAh and the old current scale. Rejected; they do not match this pack or the 4096 calibration. A firmware cutoff that blacks the LEDs forever below 9.0 V. Not in this change; the buck enable pin is a safer place for a real disconnect, and it is not wired. Coulomb counting. Not used; percent is a voltage estimate.

**Consequences**: Confirm the shunt marking before trusting amps. Current above about 3.2 A overflows the register. The UI can show a low pack while the poi is still powered. See [BATTERY_POWER_INTEGRATION.md](../BATTERY_POWER_INTEGRATION.md). The "firmware does not switch the pack off" line is replaced by ADR-013.

---

### ADR-013: Latched D24V50F5 cutoff on Teensy pin 2

**Date**: 2026-12-06
**Status**: Active

**Context**: ADR-012 left the pack connected and asked whether the buck enable pin should be the disconnect. The owner kept the 0.1 Ω shunt as a compile-time constant, kept 10.5 V and 9.6 V as the warning defaults, and asked for a real cutoff at 9.0 V plus runtime limits.

**Decision**: `BUCK_EN_PIN` is Teensy pin 2. It is not UART (0/1), APA102 data or clock (11/13), SPI MISO (12), the microphone (14), or I2C (18/19). The pin starts as `INPUT_DISABLE` so the D24V50F5's 100 kΩ pull-up to VIN holds EN on through reset. The sketch never drives the pin high. If a pack (bus at least 6 V) stays under the cutoff for 3000 ms of consecutive samples, the sketch blanks the LEDs, sends `0xFF 0xBC 0x01 0xFE`, then drives pin 2 low. The latch is RAM only. Recovery is a power cycle. Disabling the setting or a voltage rebound does not turn the regulator back on. Warn, critical, cutoff, cutoff enable, and capacity are `GET`/`POST /api/battery/config`, UART `0x12`/`0x13`, stored in Teensy EEPROM at address 16. Rejected values are not stored. The shunt is not a runtime setting.

**Alternatives**: A pull-down on EN so the buck stays off until the pin goes high. Rejected: Teensy pins are not 5 V tolerant, and a pull-down holds the regulator off during reset. Removing the Pololu pull-up and using a transistor. Left as an optional note, not the default wire. ESP32 Preferences as the store. Rejected: the Teensy has to know the limits before the ESP32 talks. Persisting the latch. Rejected: a power cycle must be able to start again on a charged pack.

**Consequences**: Wire pin 2 to EN and do not add a pull-down. Both boards die when EN falls, so the UI warning is the pending flag during the debounce. A bench 5 V supply stays under 6 V and does not trip the cutoff.

---

### ADR-014: GY-521 spin axis Z (one image per revolution is superseded)

**Date**: 2026-12-06
**Status**: Superseded in part by ADR-016

The axis, bus, filter, minimum rate, and fixed-timing fallback below still stand. The 360-degrees-per-image model does not. ADR-016 is the column pitch.

**Context**: Image columns advance on a fixed `frameDelay`, so the same bitmap changes angular width when the poi spins faster or slower. The handle already has an I2C0 bus (SDA 18, SCL 19) for the INA219 at 0x40. A GY-521 (MPU-6050) can share that bus.

**Decision**: Put the GY-521 at address 0x68 (AD0 low), VCC 3.3 V, full-scale ±2000 deg/s, DLPF config 3 (42 Hz), sample divider 9 (100 Hz), software smoother alpha 0.2. The default spin axis is Z (`GYRO_SPIN_AXIS` 2): the PCB is mounted parallel to the plane the LED strip sweeps, so the axis out of the board is the handle axle. That constant is not a web setting. Speed sync defaults on. Degrees per image defaults to 360, so one bitmap is one revolution and columns per revolution equals the image width. The minimum rate defaults to 180 deg/s (30 RPM). Below that, with sync off, or with no chip, `columnPeriodUs()` returns 0 and the sketch keeps the `frameDelay` millisecond gate. While tracking, the column period is clamped to 500–50000 µs. Only image mode and sequence image items use it. Patterns, live frames, and the retro strobe do not, and the strobe path does not start an I2C read. Settings (sync, degrees, minimum rate) are UART `0x15`/`0x16` and `GET`/`POST /api/spin/config`, stored at EEPROM address 32 (magic `0xC5`), past the battery record at 16. The live rate is UART `0x14` and `GET /api/spin`. The gyro takes one I2C transaction per `poll()` and skips the bus while the INA219 is between its two register reads. Both modules are powered from 3.3 V so the shared pull-ups are not at 5 V.

**Alternatives**: A runtime axis field. Rejected for this pass; the orientation is a board constant, same as the shunt, and the UI still reports which axis is compiled in. Columns per revolution as the stored setting instead of degrees per image. Rejected as the stored value because it depends on the bitmap width; 360 degrees expresses the same default (columns per revolution = width) for every image. Default sync off. Rejected: a missing chip already leaves timing unchanged, and a fitted chip should track without a second setup step. Reading all three axes every sample. Rejected: one axis is the spin, and a 6-byte read is more bus time next to the LED loop.

**Consequences**: Spins faster than 2000 deg/s (about 333 RPM) saturate. A board mounted on edge reads the wrong axis until `GYRO_SPIN_AXIS` changes. An MPU-6500 clone (WHO_AM_I 0x70) is ignored. Confirm Z against a known spin direction on the first poi; the sign is reported and the column order does not reverse.

---

### ADR-016: Tile images at a fixed column angle

**Date**: 2026-12-06
**Status**: Active. The 60 LEDs/m pitch number is superseded by ADR-018. Tiling is unchanged.

**Context**: These poi are swung on a leash, not spun like a fan from the lead LED. Stretching one bitmap across 360 degrees changes its proportions. The column index already wraps at the image width, so a constant angle per column tiles the picture around the circle.

**Decision**: Column time is `degreesPerColumn / abs(deg/s)`. Image width is not in that formula. Auto pitch is the default. It sets the column angle so the arc at the spin radius equals the LED pitch, `GYRO_LED_PITCH_MM`. At the time of this ADR that pitch was 1000/60 mm (60 LEDs/m), 1.59 degrees at 60 cm. ADR-018 changes the pitch to 1000/144 mm. The default radius is 60 cm, the leash plus the handle to the middle of the strip. Radius is 10–150 cm. A manual degrees-per-column of 0.2–10 overrides auto. Speed sync, the 180 deg/s minimum, axis Z, and the `frameDelay` fallback stay as in ADR-014. The settings are UART `0x15`/`0x16` and `GET`/`POST /api/spin/config`. EEPROM stays at address 32 with magic `0xC6` and version 2, so a `0xC5` degrees-per-image record does not load. A `0x16` frame is sized by its length byte because a centidegree or rate low byte can be `0xFE`.

**Alternatives**: Keep 360 degrees per image. Rejected: it is the fan-poi model and distorts leash art. Store columns per revolution. Rejected: that number still depends on choosing how many copies fit, and the pitch-at-radius rule already fixes the column angle. A separate pixels-per-revolution field. Rejected: auto pitch is that quantity, derived from radius and the LED pitch constant.

**Consequences**: At 1.59 degrees a revolution holds about 226 columns, so a typical bitmap repeats several times. Turning auto off keeps the last manual pitch, which defaults to the same 1.59 degrees. Confirm the 60 cm radius on the built leash; a shorter tether needs a smaller radius or the columns come out too narrow.

---

### ADR-015: Short microSD flex ribbon out of the handle

**Date**: 2026-12-06
**Status**: Active

**Context**: The card sits in the Teensy 4.1 slot inside the handle. Swapping images means opening the handle. The slot is 4-bit SDIO, so a long flex cable drops reads.

**Decision**: One male-to-female microSD flex ribbon per poi, 15 cm or shorter (Pimoroni 15 cm or cablecc 10 cm). Mount the female end where it can be reached on the handle. If reads fail, lower the SD clock in firmware rather than using a longer ribbon.

**Alternatives**: Opening the handle to swap the card. Left as the fallback if the ribbon misbehaves. A longer extension. Rejected: SDIO at the Teensy slot's speed is unreliable on a long flex.

**Consequences**: The ribbon is in the per-poi BOM. This decision does not change the SD clock. That change waits until a ribbon actually fails a read.

---

### ADR-017: The hand is the center of rotation

**Date**: 2026-12-06
**Status**: Active

**Context**: Agents kept treating the lead LED as a hub, the way a fan or a propeller spins. That geometry is wrong for this poi. ADR-016 already stores column pitch instead of degrees per image. This decision is the rule those agents have to read before they write display code.

**Decision**: The rotation center is the performer's hand, the leash end. No LED is the hub. The strip is offset from that center and sweeps an arc. The default radius is 60 cm to the middle of the strip. Images advance one column at a time at `degreesPerColumn`. Auto pitch makes that angle the LED pitch (now 144 LEDs/m, 6.94 mm; see ADR-018) divided by the radius, 0.66 degrees at 60 cm. The column index wraps at the bitmap width, so the picture tiles at its true aspect ratio. Do not stretch one image across 360 degrees. Do not polar-map or radially warp a bitmap as if LED 0 were a hub. Do not assign inner and outer LEDs different radii or per-LED timing compensation. LED 0 is the bottom of the image along the strip. Change this only if the owner asks. The same text is at the top of AGENTS.md, in CLAUDE.md, in the Copilot instructions, and in `.cursor/rules/spin-geometry.mdc`.

**Alternatives**: Leave the rule only in ADR-016. Rejected: that ADR is about the gyro settings, and agents were still inventing hub mapping in other files. A per-LED radius correction so the outer pixels travel farther. Rejected unless the owner asks. The column is one time slice for the whole strip.

**Consequences**: A new display path, image converter, or pattern that maps angle from LED index is a bug. Bitmap art that draws a starburst inside the picture is fine. That drawing is not the spin model.

---

### ADR-018: 144 LEDs/m strips, two per poi, one data pair

**Date**: 2026-12-06
**Status**: Active

**Context**: The rebuild used one 60 LEDs/m strip (16.67 mm pitch, 1.59 degrees per column at 60 cm). The poi now uses 144 LEDs/m 5050 strip, still 32 LEDs long, with a second identical strip mounted back to back.

**Decision**: `kSpinLedPitchMm` is 1000/144 mm, about 6.94 mm. Auto pitch at 60 cm is 0.66 degrees (66 centidegrees), about 545 columns per revolution. Images still tile. The column index wraps at the bitmap width. `NUM_LEDS` stays 32. Both strips share pin 11 and pin 13, so they show the same frame. The back side is a horizontal mirror and text reads backwards; a second data pin would be required to send it different data. Keep the split from the shared clock and data lines short. Full white is 64 × 60 mA, about 3.84 A. FastLED's APA102 default clock is 6 MHz. 32 frames are 140 bytes, about 187 µs, inside the about 917 µs column at 0.66 degrees and 720 deg/s.

**Alternatives**: Clock 64 LEDs as one chain. Rejected: the two faces would then be different slices of one image, and the column time would have to cover twice the bits. A second data pin so the back strip can be un-mirrored. Not in this change. Leave the pitch at 60 LEDs/m. Rejected: the physical strips are 144/m, and auto pitch would draw columns wider than the pixels.

**Consequences**: A saved manual degrees-per-column stays until it is written again. Auto pitch follows the new constant without an EEPROM magic change. Uncapped full white is 3.84 A. ADR-019 caps brightness so that case stays under 3 A. The D24V50F5 is 5 A.

---

### ADR-019: Cap LED current for two strips on a 4 A bench supply

**Date**: 2026-12-07
**Status**: Active

**Context**: Two 32-LED APA102 strips share clock and data. Brightness 255, all white, is 64 × 60 mA = 3840 mA. The bench supply is 4 A and the INA219 0.1 Ω shunt reads to about 3.2 A. FastLED's `show()` only sums the 32 frames it clocks, and its default channel model is 16/11/15 mA.

**Decision**: `LED_MAX_CURRENT_MA` is 3000. `PHYSICAL_STRIP_COUNT` is 2. `MAX_BRIGHTNESS` is 199, because 3840 × 199 / 255 = 2996 mA and 3840 × 200 / 255 = 3011 mA. `POST /api/brightness`, the UART `0x06` handler, and a peer brightness all clamp to 199. FastLED is given `setPowerModel(PowerModelRGB(100, 100, 100, 5))` (20 mA per channel, 1 mA dark) and `setMaxPowerInVoltsAndMilliamps(5, 1500)`. 1500 is half of 3000 because the second strip repeats the same frame. Power-mode caps stay 199, 180, and 80.

**Alternatives**: Pass 3000 mA straight to FastLED. Rejected: it would allow about 6000 mA on the wires. Leave the WS2812 channel model. Rejected: it would count a white pixel as about 42 mA and the half budget would not hold the real draw. Clock 64 LEDs so FastLED counts both strips. Rejected: the strips are in parallel, not in series.

**Consequences**: A request for 255 is stored and shown as 199. The limiter can still dim a bright frame further. The 4 A bench supply covers one poi at the cap.

---

### ADR-020: Bring-up self-test does not touch the buck enable pin

**Date**: 2026-12-07
**Status**: Active

**Context**: The breadboard build needs a repeatable check of the I2C chips, the INA219, the GY-521, the 32-LED walk, the UART, and the SD socket. `BUCK_EN_PIN` is Teensy pin 2. The only legal drive is the latched cutoff, which pulls that pin low. No sketch pin is a button.

**Decision**: USB serial `selftest` on the Teensy or the ESP32 starts the run. `POST /api/selftest` sends UART `0x17` with a one-byte token. The Teensy replies with marker `0xB4` and 24 payload bytes, sized by the length byte because the token can be `0xFE`. `GET /api/selftest` returns the last report. The LED walk and the red/green/blue hold use brightness 16, and the existing FastLED power limit stays in place. The self-test code never calls `pinMode` or `digitalWrite` on pin 2. A report with `buckDriven` set fails. There is no held-button trigger.

**Alternatives**: Pick an unused Teensy pin and call it a boot button. Rejected: that would be a new hardware assignment, and the pins the sketch already names are in use. Drive pin 2 high to "prove" the regulator is on. Rejected: EN sits at pack voltage through the module's 100 kΩ pull-up.

**Consequences**: A cutoff that latches during the run still uses the existing cutoff path, which is not the self-test. The UART step passes only when the ESP32's token comes back. A Teensy-only USB start reports the UART step as no ping.

---

### ADR-021: Row 0 is the bottom LED; POV1 flips on load

**Date**: 2026-12-13
**Status**: Active

**Context**: Uploads stored the top row at index 0, and `displayImage()` copies index 0 to LED 0, so the picture was upside down. Python `.pov` files used a POV1 header the Teensy did not read. The Teensy already saved a different 4-byte layout. `MAX_BRIGHTNESS` stays 199.

**Decision**: Memory row 0 is the bottom of the picture. Web RGB stays top-first and is flipped once in `scalePovImageRow`. POV1 (20-byte header, row-major, top row first, magic `0x504F5631` little-endian) is flipped once in `loadPovImageFile`. Teensy auto-save stays 4-byte little-endian width and height plus column-major pixels already in memory order, and loads without another flip. The on-device Flip Vertical checkbox and the Python `flip_vertical` flag are extra flips and default off. Height is 32 and width keeps the aspect ratio up to 400; a binding cap shrinks height.

**Alternatives**: Flip inside `displayImage()`. Rejected: that would invert the built-in demos, which are drawn straight into the buffer. Flip every converter and leave the scaler alone. Rejected: the React app, the on-device page, sequences, and generated art would each need the same flip, and one of them would be missed or applied twice. Rewrite auto-save as POV1 only. Rejected: files already on cards would stop loading.

**Consequences**: An image with TOP at the top of the file shows TOP on LED 31. A saved upload reloads the same way. A POV1 file written upright does too. Checking Flip Vertical shows it upside down. BUG-013.

---

### ADR-022: Lowest MAC leads the show heartbeat and the clock

**Date**: 2026-12-17
**Status**: Active

**Context**: ESP-NOW peers lived in RAM, so a reboot dropped the pair. Both poi sent `MSG_SYNC_TIME`, and each adopted the other's clock, so the offset flipped sign and never settled (BUG-015). A missed mode or pattern command was not repeated. ADR-006 had ruled out a permanent master. Supernova V2 repeats the whole show about once a second. SmartPoi has one main poi publish state and the auxiliary apply it. `MAX_BRIGHTNESS` stays 199.

**Decision**: Save paired MACs, the group key, sync mode, and the last show in ESP32 Preferences (`poi_sync`). A new MAC is accepted only while both poi are inside a 30 s pairing window (`POST /api/multipoi/pair` on each). That window closes when the 30 s are up and stays closed across the `millis()` wrap. That exchange is the only cleartext one, and it is where the group key is agreed. A saved pair resumes from the next authenticated heartbeat; a pair packet outside the window is ignored. Every later message carries a counter and an 8-byte HMAC-SHA256 bound to the sender MAC and the destination MAC. A receiver accepts that tag only for its own MAC or the broadcast address. The saved send counter jumps forward by 256 on boot. A pair frame does not change either counter. Dropping the last peer keeps the send counter so a later pair with a poi that still has this MAC does not stall, and keeps that MAC's receive counter. A missed unpair leaves the other poi on the old key, and the next pair adopts it. Dropping one peer while another stays paired keeps that MAC's receive counter, including across a reboot, in the same Preferences blob as the paired peers (version 4) so one write cannot save the peer list and drop the counter. Pairing that MAC again removes it from that list. A captured frame is not new when the MAC is paired again. A version 3 blob still loads. A version 2 blob is ignored. Mirror mode ignores `MSG_SET_*`. The leader adopts a follower proposal only when its edit id is strictly newer. ESP-NOW's own encryption stays off because the show heartbeat is a broadcast, which ESP-NOW does not encrypt. The lowest MAC among the saved peers is the leader. Only the leader sends the clock, and only in mirror mode. The follower offset is `leaderMillis - localMillis + rtt/2`; a round trip over 50 ms is ignored. The leader broadcasts the show (mode, index, pattern, brightness clamped to 199, frame rate, `stateSeq`) about once a second and again when it changes. A follower applies a newer sequence, which covers a missed command and a reboot. An edit on the follower is proposed back; the leader copies it only when the edit id is strictly newer, then bumps the sequence. Each poi still runs with no peer.

**Alternatives**: Keep both poi as clock senders. Rejected: that is the divergence in BUG-015. A user-assigned master stored in NVS. Rejected: a dead master would need a manual failover, and the MAC order already survives a reboot. Supernova's unpaired broadcast to every poi in range. Rejected: this rig pairs two specific poi and should ignore a stranger. Copy SmartPoi or Supernova source. Rejected: SmartPoi publishes no license, and the Supernova MIT code is a different radio and packet format. The idea is used; the source is not copied.

**Consequences**: ADR-006's "no clock leader" rule is superseded. A solo poi is `solo` and keeps its own show. After a pair, the lower MAC's saved show is what the follower converges to. Image and sequence copy is ADR-026. Independent mode ignores the heartbeat and the clock, and still applies a unicast `peercmd`. The React app does not grow a sync screen in this change; the new status fields are listed in [POI_PAIRING.md](../POI_PAIRING.md).

---

### ADR-023: SK9822 is a compile-time LED option; APA102 stays the default

**Date**: 2026-12-18
**Status**: Active

**Context**: Breadboard bring-up is using SK9822 strips in place of APA102. Both are 4-wire clocked LEDs on the same data and clock pins (Teensy 11 and 13, through the SN74AHCT125). FastLED 3.10's `SK9822Controller` uses the same start frame, LED frame, and end frame as APA102 and defaults to 12 MHz. APA102 defaults to 6 MHz. `MAX_BRIGHTNESS` is 199 from the shared 60 mA full-white model. The buck cutoff mode is a separate compile flag and stays breadboard unless a carrier env sets it. ADR-018's pitch and current budget still hold.

**Decision**: `LedChipset.h` selects the chipset. No flag, or `POI_LED_APA102`, is APA102, and that `addLeds` call does not pass a clock. `POI_LED_SK9822` uses FastLED's SK9822 template at `DATA_RATE_MHZ(12)`. Defining both chipset flags is an `#error`. PlatformIO: `teensy41` and `teensy41_carrier` stay APA102. `teensy41_sk9822` is SK9822 with breadboard buck mode. `teensy41_sk9822_carrier` is SK9822 plus `POI_BOARD_CARRIER_V1`. `MAX_BRIGHTNESS` stays 199. `POI_BOARD_BREADBOARD` stays the default when no board flag is set. Pins, `NUM_LEDS`, and `COLOR_ORDER` do not change.

**Alternatives**: Edit `LED_TYPE` in the sketch by hand. Rejected: that is easy to flash onto the wrong board and does not compose with the carrier flag. A runtime chipset switch. Rejected: the strips are soldered, and FastLED's controller is a template. Drive SK9822 with the APA102 template at 6 MHz. Rejected: FastLED already has an SK9822 controller whose 12 MHz default still finishes inside a column. Raise the brightness cap because some SK9822 datasheets quote less than 60 mA. Rejected: the cap stays 199 until a measured current says the budget can move.

**Consequences**: An APA102 `teensy41` build keeps the previous `addLeds` call. SK9822 builds pass 12 MHz. The 140-byte frame and the 3000 mA budget are shared. Flash `teensy41_sk9822` for SK9822 strips on the breadboard. A carrier with SK9822 strips needs `teensy41_sk9822_carrier`, not `teensy41_carrier`. The controller selection follows FastLED (Daniel Garcia; the 12 MHz default is the FastLED 3.7.6 clock, Zach Vorhies, citing Paul Stoffregen). No source from those projects is copied. See [CREDITS.md](../../CREDITS.md).

---

### ADR-024: Image slots stop at 127; sequences persist beside patterns

**Date**: 2026-12-20
**Status**: Active

**Context**: Sequence items store the image index in 7 bits because bit 7 is the image/pattern flag. The PSRAM array was `MAX_IMAGES` 200, so boot auto-load could fill slots 128–199 that the ESP32 API and sequence playback cannot select. Sequences lived only in RAM. `MAX_BRIGHTNESS` stays 199.

**Decision**: Cap the PSRAM build at `MAX_IMAGES` 128 (slots 0–127). Auto-load fills 5–127. Keep the sequence item encoding unchanged. Persist all five sequence slots to `/poi_sequences/default.seq` after a valid `0x04` upload and reload that file on boot, the same way `default.pat` restores patterns. Frame rate is clamped to 10–1000 FPS on both chips.

**Alternatives**: Widen the sequence item encoding so slots 128–199 become selectable. Rejected: that is a protocol change on UART, BLE, the REST API, and both UIs, and the TODO prefers keeping the 7-bit encoding unless a protocol change is warranted. Leave `MAX_IMAGES` at 200 and only stop auto-load at 127. Rejected: a raw UART `0x0B` could still park an image in an unreachable slot.

**Consequences**: Every allocated image slot is selectable. PSRAM use drops because 72 unused image buffers are gone. A card written by older firmware may still hold `.pov` files that auto-load only into slots 5–127. Sequence files from this firmware start with magic `SEQ1`. A later save writes `default.tmp` first, because Teensy `FILE_WRITE` appends, and replaces `default.seq` only after that write is complete. Boot reload accepts only a file whose size is exactly one SEQ1 record.

---

### ADR-025: One ESP32 UART writer, ack before HTTP success, length-sized resync

**Date**: 2026-12-20
**Status**: Active

**Context**: BLE callbacks and HTTP handlers could write `Serial2` at the same time. Most routes answered `"status":"ok"` before the Teensy ack. Length-sized frames stopped a payload `0xFE` from ending a command early, but a dropped byte could still desync the next frame. ADR-008 still holds: the link is 115200 UART.

**Decision**: `g_teensyUart` is the only ESP32 writer. HTTP, BLE, ESP-NOW apply paths, and the status poll take its recursive mutex for the whole request/response exchange. BLE callbacks queue a frame; the Arduino loop sends one command and forwards the Teensy reply as `0xD0 AA D1` or the matching payload notify, and only when that reply belongs to the command just sent. Self-test holds the writer across every `0xB4` report. Command routes wait for `0xAA` or return 504/503. After a timeout the writer waits 150 ms and discards a late matching ack. `POST /api/live` returns after the write because `0x05` has no ack. The wire format stays `0xFF CMD LEN DATA 0xFE` with no checksum byte. A partial frame times out after 50 ms. A bad length or trailer resets the parser and hunts for the next `0xFF`.

**Alternatives**: Add a CRC byte. Rejected: that would break existing tools and `docs/PROTOCOLS.md`. Wait for an ack on live frames. Rejected: the Teensy does not send one, and live draw is high-rate. Let BLE keep writing `Serial2` from the callback. Rejected: that is the interleave.

**Consequences**: A UI that already checks `res.ok` now sees a Teensy timeout as a failed request. Live draw stays responsive. `test_uart_frame` covers dropped bytes, timeout, invalid length, and ack matching.

---

### ADR-026: Mirror copies images and sequences in ESP-NOW chunks

**Date**: 2026-12-20
**Status**: Active

**Context**: ADR-022 mirrors the show heartbeat and leaves image and sequence bytes on the poi that received the upload. An ESP-NOW frame is 250 bytes, and an authenticated payload is 234. A scaled strip image is at most 38400 RGB bytes. Independent-mode `peercmd` still uses unicast `MSG_SET_*`. The legacy HTTP writers `POST /api/sync/push` and `POST /api/sync/execute` reported success without applying a show. `MAX_BRIGHTNESS` stays 199. Image slots stop at 127 (ADR-024). The ESP32 UART writer is `g_teensyUart` (ADR-025).

**Decision**: In mirror mode, unicast the scaled image or the sequence body to each paired peer as `MSG_CONTENT_BEGIN` (`0x50`), `MSG_CONTENT_CHUNK` (`0x51`, 230 data bytes), and `MSG_CONTENT_ACK` (`0x52`) with a chunk bitmap. Retransmit missing chunks. Apply the bytes on the receiver only when the CRC-32 matches. The receiver writes the Teensy through `g_teensyUart` and waits for the ack. A busy writer or a missing ack leaves the receive buffer held so `loop()` can retry. Independent mode does not copy content. Independent mode applies `MSG_SET_*` only when the packet is tagged for this MAC, which is how `peercmd` is delivered. A broadcast `MSG_SET_*` is ignored. Remove the two broken HTTP sync writers. Keep the mDNS list routes.

**Alternatives**: Put the image on the once-a-second heartbeat. Rejected: the heartbeat has to stay inside one frame. Ask the Teensy to read an image back over UART. Rejected for this change: there is no such command, so an SD load still does not copy. Move `peercmd` onto `MSG_PEER_CMD`. Rejected: the pairing doc already delivers `peercmd` as a unicast `MSG_SET_*`. Implement the HTTP writers against ESP-NOW. Rejected: each poi is its own access point, and the execute route never received a usable body from the dashboard.

**Consequences**: A mirror upload can take on the order of 167 chunks plus ACKs. The ESP32 keeps the last image in RAM for a peer that comes back; a reboot clears that cache. Only the leader catch-up sends that cache. Content ACKs are applied on `loop()`, and the receive buffer stays held until the UART write finishes. Begin retries cover that hold. A received copy is cached and not sent back. A mirrored sequence uses the same slot, count, and index checks as the HTTP upload. A mirrored slot stays inside 0–127. Live frames and SD loads are still local. Two real poi have not been tried. See [POI_PAIRING.md](../POI_PAIRING.md). BUG-022. BUG-023.

---

### ADR-027: Pattern 4 fire follows gyro spin and the MAX9814

**Date**: 2026-12-21
**Status**: Active

**Context**: Pattern 4 was a Fire2012-style step on every display refresh. Frame rate can go to 1000 FPS, which blurs a 32-LED flame. The GY-521 already reports spin rate, and the optional MAX9814 on A0 already feeds patterns 11–15. There is no phone-side audio UART. LED 0 is the bottom of the picture and the handle-side end of the strip. `MAX_BRIGHTNESS` stays 199.

**Decision**: Keep pattern 4 as Fire. Step the heat about every 16 ms, independent of the display gate, and render the current heat on every refresh. After a stall, take one step and stamp `now`; do not replay missed intervals. Heat ignites at `g_displayLedStart` and drifts toward the tip. A fresh gyro sample maps absolute rate to 0–255, saturating at 720 deg/s: faster spin lowers cooling and raises sparking. MAX9814 energy and latched beats do the same. Cooling, sparking, and heat use saturating 8-bit math. Pattern `speed` stays the base sparking. A missing gyro or a quiet mic leaves that base fire. No new UART command and no new web UI control.

**Alternatives**: Add pattern ids for gyro fire and audio fire. Rejected: slots stop at 18, and Fire is already pattern 4. Step fire on every display refresh. Rejected: 500–1000 Hz blurs the flame. Drive audio from a new ESP32 UART stream. Rejected for this change: the repo's audio path is the Teensy MAX9814. Add React controls for fire gain. Rejected while the web UI hold is in effect.

**Consequences**: `POST /api/pattern` speed still sets Fire. Gyro and mic modulate on the Teensy. APA102 and SK9822 builds share the same heat step. Host tests cover the bounds, the step gate, handle-to-tip drift, and the quiet-mic fallback. See [CREDITS.md](../../CREDITS.md) for Mark Kriegsman / Fire2012.

---

### ADR-028: Banks are saved playlists; the ESP32 owns the entry clock

**Date**: 2026-12-28
**Status**: Superseded by ADR-029

**Context**: The Pattern Library showed one fixed starter Bank A grid. Jordan's model: a bank is filled from storage ahead of time, saved, editable, and loading it starts playback entry by entry. Standard banks have one interval for every entry, play in order and loop by default, or pick a random entry from the same bank each interval. Show banks set each entry's duration individually. Fire and the music-reactive patterns need explicit access, both solo and as bank entries. The Teensy sequence player caps at 10 items and pattern slots conflate slot and type.

**Decision**: Saved banks persist as JSON in ESP32 SPIFFS (`/banks.json`, seeded Starter Bank A; `uploadfs` resets them). The ESP32 owns the playback clock and cues one entry at a time to the Teensy with UART `0x18` (entry/pause/resume/stop; kind blackout/image slot/generated type, `BankPlaylist.h`). Generated entries render by type on the Teensy from an ephemeral pattern, overwriting no user slot. Entries mirror to a paired poi through the existing ESP-NOW show state (generated via pattern slot 18 on followers). Playback runs from a snapshot; edits save without disturbing it. Limits: 16 banks, 32 entries, 250 ms–1 h per entry. Starter images upload to slots 5–17 before playback (`POST /api/image` form fields `slot`, `show=0`).

**Alternatives**: Run the clock on the Teensy as a bigger sequence. Rejected: banks are edited in the ESP32 web UI, ESP-NOW show mirroring already lives on the ESP32, and a Teensy clock would need the whole bank plus edit sync over UART. Store banks on Teensy microSD. Rejected for this change: the ESP32 would have to read them over UART and MTP-mount conflicts apply; SPIFFS keeps banks next to the editor. Configure a dedicated pattern slot for generated entries on the leader too. Rejected: it would clobber a user pattern slot.

**Consequences**: Bank definitions do not sync between poi yet; only the playing entry mirrors, and image data must already exist on the follower (starter preload mirrors through the existing image copy). BLE display commands bypass the ESP32 bank clock, so a BLE mode change is overridden at the next bank entry. Idle Embers does not exist in firmware yet and is not offered. Hardware validation is still pending.

---

### ADR-029: SD images, Teensy default show, banks on the card

**Date**: 2026-12-29
**Status**: Active

**Context**: Images and banks needed to survive an ESP32 reflash, and a fresh poi had to show something useful on boot even when the ESP32 was absent. A fixed Starter Bank A was the wrong default: the owner asked for a shuffle of whatever is actually on the card.

**Decision**: Native `.pov` files in `/poi_images` are the source of truth. POV1 files stay readable and convert after load. The Teensy holds the current and next picture in PSRAM. With no bank selected, including on boot, the Teensy plays every catalogued SD image for 30 seconds and picks the next at random, with no immediate repeat when more than one file exists. Demo pictures that live only in RAM do not count. No card or no images falls back to pattern 19, a whole-strip color fade that still respects `MAX_BRIGHTNESS`. Banks persist in `/poi_banks/banks.json` on the same card and name images by file stem. There is one bank type: a default duration, optional per-entry duration overrides, in-order loop, and a saved random switch. An entry with no override follows the default, including after the default changes. The ESP32 still owns a selected bank's clock and cues UART `0x18`. Starter images stay optional (`POST /api/sd/starters`); boot does not seed Starter Bank A.

**Alternatives**: Keep banks in ESP32 SPIFFS. Rejected: `uploadfs` would wipe them. Auto-install starter images and seed Starter Bank A. Rejected by the later owner direction. Stretch one image across 360 degrees. Rejected by the spin-geometry rule.

**Consequences**: A fresh card needs `.pov` files in `/poi_images` before the shuffle can run. Paired poi need the same image ids on both cards. Hardware validation is still pending.

---

### ADR-030: Paired poi keep identical user storage

**Date**: 2026-12-29
**Status**: Active

**Context**: The owner has said more than once that storage between paired poi must be identical. Mirror mode previously copied an upload by slot, and only while mirror was on. The follower could show a different file than the stem that was uploaded. Banks, patterns, and sequences were not copied. A peer that was offline missed the change.

**Decision**: Any new or changed user storage on a poi is mirrored to paired poi: images, banks, saved patterns, and sequences. The copy uses the same filename or stem, in mirror mode and in independent mode, whichever poi made the change. The follower stores the image by stem and, in mirror mode, loads that stem. Rename is UART `0x25` and rewrites bank references on both cards. Revisions live in `/poi_sync/manifest.bin`. A missing name is not a delete. Only a newer tombstone deletes. A card change is made only after the manifest can record it. A properly recorded newer change still wins, including a follower edit made while the leader was offline. The pairing leader, the lowest MAC among saved peers, is the recovery source. When sync is recovering from a failure, or revisions cannot settle a disagreement, the follower copies the leader. A blank card is filled from the peer and does not wipe the other card. If the leader card is blank or unreadable, the follower is not erased and that state is reported. The lower MAC drives reconnect reconcile. Transfers stay authenticated and are not echoed. Battery limits, LED config, gyro calibration, and pairing keys stay local. A tombstone is dropped only after both poi have durably applied that deletion and both files are gone. The manifest clock makes a later file of the same name newer than any remaining tombstone. The rule is at the top of AGENTS.md.

**Alternatives**: Copy storage only in mirror mode. Rejected: the owner required identical storage whenever the poi are paired. Treat a missing file as a delete. Rejected: a blank card would wipe the peer. Last writer by clock. Rejected: the poi clocks are not a shared wall clock; revisions are. Drop a tombstone as soon as the local delete finishes. Rejected: the peer may still hold the file, and a later re-create could lose to a tombstone the other card has not dropped. Keep the local file on an equal-revision conflict. Rejected for recovery: the owner asked the follower to match the leader when revision cannot settle the cards.

**Consequences**: `GET /api/storage/sync` reports whether the peer copy is queued, offline, failed, or in conflict. A failed read or write keeps the previous file and the saved manifest, and it does not report `synced`. A USB copy onto one card is a local edit on the next scan. Tombstones clear after both poi have applied the deletion, so repeated upload and delete cycles do not fill the 255-slot table while the peer stays online. An offline peer keeps the tombstone until reconnect. Hardware validation on two real poi is still pending.
