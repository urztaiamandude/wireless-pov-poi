# POV Poi — Key Facts & Configuration Reference

Quick lookup for ports, pins, constants, and non-secret configuration.

## Spin geometry

Leash poi. The rotation center is the performer's hand, not LED 0 and not the middle of the strip. The strip is offset from that center. Default radius is 60 cm to the middle of the strip. Columns advance at `degreesPerColumn` (auto pitch 0.66 degrees at 60 cm, from a 6.94 mm LED pitch, 144 LEDs/m) and the bitmap tiles when the column index wraps. Do not stretch one image to 360 degrees, do not polar-map it around a hub LED, and do not apply per-LED radius compensation. ADR-017.

## Paired storage

User SD content (images, banks, saved patterns, sequences) matches on every paired poi. Revisions and the manifest clock are in `/poi_sync/manifest.bin`. A tombstone is cleared only after both poi have applied that deletion. The pairing leader is the recovery source when revision cannot settle the cards. UART `0x25` moves those files. ADR-030.

---

## Hardware Identity

| Item | Value |
|------|-------|
| Project name | Nebula POV Poi (`wireless-pov-poi`) |
| Main controller | Teensy 4.1 @ 600 MHz |
| Co-processor | ESP32-S3 DevKitC-1 N16R8 (16 MB flash, 8 MB PSRAM). WiFi, BLE, and the web UI only |
| LED strips | Two clocked strips, 144 LEDs/m, 5050, 32 LEDs each, back to back, shared data and clock. Firmware clocks 32 frames. The back strip is a horizontal mirror. Default chipset is APA102 (`pio run -e teensy41`, carrier `teensy41_carrier`). SK9822 is `pio run -e teensy41_sk9822` (carrier `teensy41_sk9822_carrier`). Same pins, same cap of 199. |
| Default display LEDs | 32 (sacrificial count defaults to 0; still configurable) |
| Level shift | 1× SN74AHCT125 quad buffer (14-pin), VCC 5 V, used OE to GND. Breadboard: 2 of 4 channels, outputs split to both strips. Carrier v1: all 4 channels, one data and one clock driver per strip |
| Carrier board | Nebula POI carrier board v1 in hardware/nebula_carrier_v1/, planned first prototype after breadboard debugging. GY-521 (MPU-6050), INA219 0x40 with 0.1 Ω shunt. EN latch: pin 2 HIGH turns the buck off. APA102: `pio run -e teensy41_carrier`. SK9822: `pio run -e teensy41_sk9822_carrier`. Both set `POI_BOARD_CARRIER_V1`. Default `teensy41` is APA102 breadboard mode |
| PSRAM | Required, 2× 8 MB. Firmware halts without it |
| Color order | `COLOR_ORDER BGR` in the Teensy sketch. Verify on first power-up |
| Bring-up power | 5 V 4 A bench. Uncapped full white is 3.84 A. The brightness cap keeps that case at 2996 mA, under the supply and under the INA219 0.1 Ω full scale of about 3.2 A. |
| Portable power | 3S 1300 mAh XT60, no BMS, Pololu D24V50F5, INA219 in the handle, 10 A switch |
| Storage | microSD in the Teensy 4.1 SDIO slot. Optional male-to-female flex ribbon, 15 cm or shorter |

---

## Pin Assignments

### Teensy 4.1

| Pin | Function |
|-----|----------|
| 11 | Strip DATA (DI). APA102 or SK9822 |
| 13 | Strip CLOCK (CI). APA102 or SK9822 |
| 0 (RX1) | UART RX ← ESP32 TX |
| 1 (TX1) | UART TX → ESP32 RX |
| 2 | D24V50F5 EN. `BUCK_EN_PIN`. Breadboard mode (default): high-Z at boot, driven low to latch the buck off. Carrier mode: output low at boot, driven high to latch the buck off |
| 18 / 19 | I2C0 SDA / SCL shared by the INA219 at 0x40 (`BatteryMonitor.h`) and the GY-521 at 0x68 (`SpinSensor.h`). Both modules from 3.3 V |
| A0 | Optional MAX9814, powered from 3.3 V |

### ESP32 / ESP32-S3

| Pin | Function |
|-----|----------|
| GPIO 16 | UART RX ← Teensy TX1 |
| GPIO 17 | UART TX → Teensy RX1 |

---

## Runtime Defaults (Current Firmware)

| Setting | Value |
|---------|-------|
| AP SSID | `POV-POI-WiFi` |
| AP IP | `192.168.4.1` (mDNS is `povpoi-<id>.local`, not `povpoi.local`) |
| Baud rate (Teensy ↔ ESP32) | 115200 |
| Brightness | `MAX_BRIGHTNESS` 199 (`LedPower.h`). Full white at 199 is 2996 mA for 64 LEDs. `POST /api/brightness` clamps to that. `powersave` can cap at 180 and `ultrasave` at 80. FastLED budget is 1500 mA because it counts 32 frames and two strips draw them |
| Frame rate | `POST /api/framerate` and UART `0x07` clamp to 10–1000 FPS. Power modes set 1000, 60, 30, or 15. The Teensy delay is `1000 / fps` ms, at least 1 ms |
| Pack monitor | 1300 mAh 3S. Shunt assumption 0.1 Ω, cal 4096, 100 µA/bit. Warn 10.5 V (brightness cap 80). Critical 9.6 V (cap 32, 120 ms blink / 2 s). Cutoff 9.0 V for 3 s, then pin 2 holds EN low. A bus voltage under 6 V is not treated as a pack. UART `0x11`/`0xBE`, limits `0x12`/`0xB1` and `0x13`. EEPROM magic `0xB1` at address 16. `GET /api/battery` and `GET`/`POST /api/battery/config` |
| Spin sensor | GY-521 MPU-6050, address 0x68, AD0 low, VCC 3.3 V. Gyro ±2000 deg/s (16.4 LSB/deg/s), DLPF 42 Hz, sample 100 Hz, smoother alpha 0.2. Axis Z (`GYRO_SPIN_AXIS` 2) when the PCB is parallel to the spin plane. Speed sync default on. Images tile at degrees per column (auto from radius, default 60 cm → 0.66 deg). LED pitch `GYRO_LED_PITCH_MM` is 1000/144 mm. Minimum 180 deg/s. Column period clamped 500–50000 µs. UART `0x14`/`0xBF`, settings `0x15`/`0xB2` and `0x16`. EEPROM magic `0xC6` at address 32. `GET /api/spin` and `GET`/`POST /api/spin/config` |
| Self-test | USB line `selftest`, or `POST /api/selftest` (UART `0x17`, reply `0xB4`). `GET /api/selftest` is the last result. LED walk brightness is 16. The run does not drive pin 2. No button pin is defined. |
| Image slots | Teensy array `MAX_IMAGES` 128. ESP32 upload, SD load slot, and sequence image indexes are 0–127. Web uploads use 5–127. An omitted `POST /api/sd/load` slot uses the next user slot, never demo slot 0 |
| Sequences | RAM slots 0–4. A valid UART `0x04` writes `default.tmp`, then replaces `/poi_sequences/default.seq`. Boot reloads only an exact SEQ1 record |
| Image orientation | Stored row 0 is the bottom of the picture (LED 0). Web RGB and POV1 files are top-first and flipped once on the way in. Teensy auto-save is column-major and already in that order. Height 32, width at most 400; a binding width cap shrinks height. `MAX_BRIGHTNESS` stays 199 |
| Fire (pattern 4) | Fire2012 heat in `FireSim.h`. Step period 16 ms. Ignites at `g_displayLedStart` (handle / bottom) and drifts toward the tip. Gyro spin and MAX9814 energy (`AudioSense.h`, A0) lower cooling and raise sparking. Pattern `speed` is the base sparking. Missing gyro or quiet mic: base fire. `MAX_BRIGHTNESS` stays 199 |

---

## Firmware Locations (Current Repo Layout)

| Component | Path |
|-----------|------|
| ESP32 firmware | `firmware/esp32_firmware/esp32_firmware.ino` |
| Teensy firmware | `firmware/teensy_firmware/teensy_firmware.ino` |
| ESP32 BLE bridge | `firmware/esp32_firmware/src/ble_bridge.h` and `firmware/esp32_firmware/src/ble_bridge.cpp` |
| ESP32 platform pin | `espressif32@6.9.0` in `firmware/esp32_firmware/platformio.ini` |

---

## Key Source Directories

| Directory | Purpose |
|-----------|---------|
| `firmware/esp32_firmware/` | ESP32/ESP32-S3 firmware + web assets |
| `firmware/teensy_firmware/` | Teensy 4.1 firmware |
| `docs/` | Project documentation |
| `docs/project_notes/` | Project memory / tracking notes |
| `examples/` | Python image tools and tests |
| `scripts/` | Utility scripts |

---

## Image Tools

| Tool | Command |
|------|---------|
| GUI converter | `cd examples && python3 image_converter_gui.py` |
| CLI converter | `cd examples && python3 image_converter.py <image>` |

---

## Notes

- Teensy is the only controller physically driving the LED strips (APA102 by default, SK9822 when that env is built).
- The ESP32-S3 hosts WiFi, BLE, and the web UI, and forwards control data over UART. `g_teensyUart` is the only `Serial2` writer. Command routes wait for the Teensy ack. Live frames (`0x05`) do not. A partial UART frame times out after 50 ms. Large staging buffers (upload, scaled image, ESP-NOW mirror images, UART reply, BLE queue) live in PSRAM so Wi-Fi AP init still has internal DRAM after BLE starts. Boot logs print `[MEM]` free internal heap and free PSRAM.
- `POST /api/pattern` clamps pattern index and type to 0–19. Images persist on the Teensy SD card. Banks live in `/poi_banks/banks.json`. With no bank selected the Teensy shuffles SD images every 30 s, or color-fades if the card is empty or missing. `POST /api/hardware/leds` rejects `numLeds` outside 2–32.
- ESP-NOW peers, sync mode, the last show, and removed-MAC receive counters are stored in one Preferences blob, namespace `poi_sync`, version 4. A version 2 blob is ignored. A version 3 blob still loads. The lowest MAC is the show and clock leader. A new peer needs a 30 s pairing window on both poi. Removing a peer, including the last one, keeps that MAC's receive counter. Pairing it again drops that entry. Mirror mode copies an HTTP image or sequence upload over ESP-NOW chunks. A received copy is cached and not sent back. Only the leader catch-up sends a cached image. Independent mode applies `MSG_SET_*` only as a unicast `peercmd`. `POST /api/sync/push` and `POST /api/sync/execute` are removed.
- BLE `CC_SET_PATTERN` forwards a 9-byte Teensy body. An 8-byte type-first payload gets slot 0 inserted. `CC_SET_PATTERN_ALL` starts pattern auto-cycle (mode 2, index `0xFF`, 4 s per active slot). See `docs/BLE_PROTOCOL.md`.
