# Nebula Poi

For coding agents: see [AGENTS.md](AGENTS.md).

Wireless persistence-of-vision (POV) poi. A Teensy 4.1 clocks 32 frames onto two strips that share data and clock. The default chipset is APA102. SK9822 is a compile-time build (`pio run -e teensy41_sk9822`). An ESP32-S3 hosts WiFi, BLE, and the control UIs, and talks to the Teensy over a binary UART protocol.

This README is the source of truth for the current rebuild. If another document disagrees with this file or with the firmware, trust this file and the code. The hardware is being rebuilt from scratch and has not been fully validated end to end.

Parts for one pair: [docs/HARDWARE_BOM.md](docs/HARDWARE_BOM.md).  
Breadboard wiring, from the pin defines: [docs/BREADBOARD_WIRING.md](docs/BREADBOARD_WIRING.md).  
How to flash: [docs/FLASHING.md](docs/FLASHING.md).  
Doc map: [docs/README.md](docs/README.md).  
Open work: [TODO.md](TODO.md).

## Current hardware

| Item | Decision |
|---|---|
| POV engine | Teensy 4.1. **2× 8 MB PSRAM must be soldered on.** The firmware halts if PSRAM is missing. |
| Co-processor | ESP32-S3 DevKitC-1 (N16R8: 16 MB flash, 8 MB PSRAM) |
| LEDs | Two clocked strips, 144 LEDs/m, 5050, 32 LEDs each, back to back on the same data and clock. Firmware still clocks 32 frames. The back side is a horizontal mirror. All 32 indexes are display pixels. **APA102 is the default build** (`pio run -e teensy41`). **SK9822** uses the same pins and the same brightness cap: `pio run -e teensy41_sk9822` on the breadboard, `pio run -e teensy41_sk9822_carrier` on the carrier. The flag is `POI_LED_SK9822` in `firmware/teensy_firmware/LedChipset.h`. |
| Level shift | **1× SN74AHCT125** quad buffer per poi (14-pin), VCC = 5 V, OE pins of the used channels tied to GND, Teensy 3.3 V in, 5 V out to the strips. **Breadboard:** 2 of its 4 channels, data and clock, each split to both strips. **Carrier v1** (planned first prototype after breadboard debugging): all 4 channels, one data and one clock driver per strip. Replaces the 2× SN74AHCT1G125, which is unavailable. Wiring: [docs/HARDWARE_BOM.md](docs/HARDWARE_BOM.md). |
| Carrier board | **Nebula POI carrier board v1**, a 50 × 90 mm board per poi that sockets the Teensy and ESP32 and carries the buffer, INA219 and shunt, I2C pull-ups, a D24V50F5 EN latch and the GY-521. Planned first prototype after breadboard debugging. Files: [hardware/nebula_carrier_v1/](hardware/nebula_carrier_v1/README.md). Its EN latch turns the buck off when Teensy pin 2 goes **high**. Flash it with the carrier build, `pio run -e teensy41_carrier`; the default `teensy41` build is breadboard mode and drives pin 2 **low** at cutoff. See [docs/WIRING.md](docs/WIRING.md#carrier-v1-en-latch). |
| Sacrificial LEDs | **Default 0.** Still configurable at runtime (web UI → Advanced Settings → LED hardware, stored on the Teensy in EEPROM). A sacrificial LED plus a MOSFET shifter is only a fallback if the buffer is not fitted. |
| Color order | Firmware `COLOR_ORDER` is **BGR**. On first power-up, light a known red. If red and blue are swapped, change it to `BRG` in `firmware/teensy_firmware/teensy_firmware.ino` and reflash. Many APA102 and SK9822 strips are BRG. |
| Bring-up power | 5 V, 4 A bench supply. Uncapped full white is about 3.84 A. Brightness stops at 199, which is 2996 mA for both strips at full white. |
| Portable power | 3S 1300 mAh drone LiPo, XT60, quick-swap pod on the spin axis. **No BMS.** Balance-charge the pack off the poi. Pololu **D24V50F5** (5 V, 5 A) buck. INA219 on the **handle side** of the XT60. 10 A switch in the battery positive. |
| Microphone | Optional MAX9814, powered from 3.3 V, output to Teensy **A0**. |
| Spin sensor | GY-521 breakout (MPU-6050), I2C address `0x68` (AD0 low), on the same Teensy I2C0 bus as the INA219 (SDA 18, SCL 19). VCC from **3.3 V**. Gyro full scale ±2000 deg/s. |
| Storage | microSD in the Teensy 4.1 slot. `SD_SUPPORT` is compiled in. Images live in `/poi_images` (`.pov`), pattern presets in `/poi_patterns` (`.pat`), sequences in `/poi_sequences/default.seq`. A male-to-female flex ribbon, 15 cm or shorter, brings the socket out of the handle. |
| Bulk capacitance | 1000 µF across 5 V at the regulator output and at the strip. |

Wiring: [docs/WIRING.md](docs/WIRING.md). Power: [docs/POWER_SUPPLY_DESIGN.md](docs/POWER_SUPPLY_DESIGN.md). PSRAM soldering: [docs/PSRAM_INSTALLATION.md](docs/PSRAM_INSTALLATION.md).

The Teensy reads an INA219 at I2C address `0x40` (SDA pin 18, SCL pin 19) when the chip answers. `GET /api/battery` returns voltage, current, and a percent estimate. Below **10.5 V** the sketch caps LED brightness at 80. Below **9.6 V** the cap is 32 and the strip blinks dark for 120 ms every 2 s. If the pack stays under **9.0 V** (3.0 V per cell) for about 3 seconds, the sketch blanks the LEDs and drives Teensy **pin 2** low into the D24V50F5 **EN** pin. That cutoff latches until a power cycle. There is still **no BMS**. This pin 2 low cutoff matches the breadboard, where pin 2 is wired straight to EN. The carrier v1's EN latch needs the opposite level (pin 2 high at cutoff, output low at boot). The carrier build `teensy41_carrier` does that; the default build stays in breadboard mode. A reading under 6 V is treated as no pack, so a bench 5 V supply does not dim the LEDs or shut the buck off. If nothing answers at `0x40`, monitoring stays off and the cutoff cannot trip. Confirm the breakout shunt is **0.1 Ω** (R100); current math assumes that. `GET` and `POST /api/battery/config` change the warn, critical, and cutoff voltages, whether cutoff is enabled, and the capacity. The Teensy stores those in EEPROM. The shunt value stays a compile-time constant.

The same I2C0 bus also carries a GY-521 (MPU-6050) at address `0x68`. Power that module from **3.3 V**, tie AD0 to GND, and power the INA219 from 3.3 V as well so neither board's pull-ups take SDA or SCL to 5 V. The Teensy checks WHO_AM_I at boot. If the gyro is missing or stops answering, image columns keep the existing frame-rate timing. When it is present and speed sync is on, a spin of at least **180 deg/s** (30 RPM) holds each image column for a fixed angle, so the picture tiles around the circle instead of stretching to fill one revolution. That matches a leash poi swung on a tether. The default radius is **60 cm** from the spin center to the middle of the strip. Auto pitch sets the column angle so the arc at that radius equals the LED pitch (144 LEDs/m, 6.94 mm), which is **0.66 degrees** at 60 cm. A manual degrees-per-column overrides it. The gyro axis is **Z**: the PCB sits parallel to the spin plane, so the axis out of the board is the axle and the rate is still the revolution rate. That axis is a compile-time constant (`GYRO_SPIN_AXIS`), not a web setting. `GET /api/spin` reports rev/s and RPM. `GET` and `POST /api/spin/config` change speed sync, auto pitch, radius, degrees per column, and the minimum rate. Those are stored in Teensy EEPROM at address 32, past the battery record at address 16. Below the minimum rate the frame-rate slider is in charge again. The full scale is ±2000 deg/s (about 333 RPM); a faster spin saturates the gyro.

A Teensy that already has LED config in EEPROM (magic byte `0xA5` at address 0) keeps that saved sacrificial count instead of the compile-time default. Set it from the web UI, or clear that EEPROM byte, on a board that was programmed with the old default of 1. Spin settings use a different record (magic `0xC6` at address 32) and do not touch the LED or battery bytes. An older `0xC5` record (degrees per image) is ignored and the leash defaults load.

## Architecture

```
Phone or browser
    │  WiFi  POV-POI-WiFi / povpoi123 / 192.168.4.1
    ▼
ESP32-S3  (web server, BLE, REST)
    │  UART 115200 8N1
    │  Teensy pin 1 TX1 → ESP32 GPIO 16 RX
    │  Teensy pin 0 RX1 ← ESP32 GPIO 17 TX
    ▼
Teensy 4.1  (POV, FastLED, SD, PSRAM)
    │  pin 11 data, pin 13 clock, through SN74AHCT125
    ▼
APA102 (default) or SK9822 × 2 strips of 32, same data and clock
```

The Teensy is the only chip wired to the LEDs. `POST /api/brightness` clamps to 199. `POST /api/power/mode` can lower that brightness (`powersave` 180, `ultrasave` 80). `POST /api/pattern` clamps pattern index and type to 0–19. `POST /api/hardware/leds` accepts `numLeds` from 2 to 32 only when the sacrificial count is lower than that.

The Teensy↔ESP32 link is a **binary** frame: `0xFF`, command, length, payload, `0xFE`. It is not newline-terminated text. Command bytes and the HTTP API are in [docs/PROTOCOLS.md](docs/PROTOCOLS.md) and [docs/API.md](docs/API.md).

Images live on the Teensy SD card as `.pov` files in `/poi_images`. Paired poi keep the same images, banks, saved patterns, and sequences; a change on one card is copied to the other under the same stem. With no bank selected, including on boot, the Teensy plays every image on that card for 30 seconds and picks the next one at random, skipping an immediate repeat when more than one image exists. Demo pictures that exist only in RAM do not count. If the card is missing or empty, the strip fades between random solid colors. That default show keeps running if the ESP32 is absent. Banks are optional saved playlists of SD image ids and generated patterns, edited on the Banks page and stored in `/poi_banks/banks.json` on the same card, so reflashing the ESP32 does not wipe them. Each bank has a default duration. An entry can override that duration; an entry with no override follows the default, including after the default is changed. In-order playback loops back to the beginning. A random switch, saved with the bank, picks the next entry from the same bank after each duration. Stopping a bank returns to the default show. Starter images are optional installable content, not an automatic bank. On a fresh card, copy native or POV1 `.pov` files into `/poi_images` (USB/MTP on the Teensy, or upload from Image Lab). The Teensy catalogs those files and the default show plays them. Optional starters can be written with `POST /api/sd/starters` or the Banks page. Routes are in [docs/API.md](docs/API.md); the UART payload is in [docs/PROTOCOLS.md](docs/PROTOCOLS.md). Bank playback has not been validated on hardware yet.

`POST /api/selftest` runs the bring-up checks. `GET /api/selftest` returns the last result. A USB serial line `selftest` on either board starts the same run. The firmware defines no button pin, so the test does not start from a held button. The run never drives Teensy pin 2 and the LED walk stays at brightness 16, under the cap of 199.

## Two control UIs, one API

Keep both. They call the same ESP32 REST API.

1. **Simple browser app**, embedded in `firmware/esp32_firmware/esp32_firmware.ino` as the PROGMEM page `rootPage`. The ESP32 serves it at `http://192.168.4.1` when SPIFFS has no `/index.html`. Use it for pairing, image upload, and basic control. It has to stay self-contained: no CDN, no build step.
2. **Richer app**, `firmware/esp32_firmware/webui/` (React, Vite, Capacitor for Android/iOS). Build it and upload the `dist/` files to SPIFFS (`pio run -e esp32s3 -t uploadfs` from `firmware/esp32_firmware`). When `/index.html` is on SPIFFS, that app replaces the embedded page.

`firmware/esp32_firmware/web_preview.html` and `firmware/esp32_firmware/test_webui_server.js` are local dev tools. They are not what the ESP32 serves.

WiFi AP: `POV-POI-WiFi` / `povpoi123` / `http://192.168.4.1`.  
mDNS is **not** a fixed `povpoi.local`. The firmware starts `http://povpoi-<id>.local`, where `<id>` comes from the device id, and prints the name on the ESP32 serial console at boot. Use the IP if mDNS does not resolve.

## Repository layout

| Path | What it is |
|---|---|
| `firmware/teensy_firmware/teensy_firmware.ino` | The only Teensy firmware. |
| `firmware/teensy_firmware/BatteryMonitor.h` | INA219 reader, included by the Teensy sketch. |
| `firmware/teensy_firmware/SpinSensor.h` | GY-521 gyro reader, included by the Teensy sketch. Shares I2C0 with the INA219. |
| `firmware/teensy_firmware/FireSim.h` | Fire2012 heat step for pattern 4. Gyro spin and MAX9814 energy modulate cooling and sparking. |
| `firmware/teensy_firmware/AudioSense.h` | MAX9814 level and beat tracker on Teensy A0, shared by fire. |
| `firmware/teensy_firmware/BMPImageReader.h` | Not included. Future BMP loader. |
| `firmware/teensy_firmware/BMPImageSequence.h` | Not included. Future BMP playlist. |
| `firmware/esp32_firmware/` | ESP32-S3 firmware, embedded page, and `webui/`. |
| `docs/` | Documentation. Start here only after this README. |
| `TODO.md` | Open work: bring-up, firmware follow-ups, and repo cleanup. |
| `examples/` | Python image tools and tests. |
| `platformio.ini` | **Teensy build only.** |

There is no `firmware/teensy41/` tree. Do not document one.

## Build

PlatformIO is the preferred build. Arduino IDE still works; see [docs/FLASHING.md](docs/FLASHING.md).

Teensy 4.1, from the repository root (this `platformio.ini` has `src_dir = firmware/teensy_firmware`):

```bash
pio run -e teensy41
```

That default env is APA102 with breadboard buck cutoff. The other Teensy envs are the same sketch:

```bash
pio run -e teensy41_carrier          # APA102, carrier EN latch
pio run -e teensy41_sk9822           # SK9822, breadboard buck cutoff
pio run -e teensy41_sk9822_carrier   # SK9822, carrier EN latch
```

`MAX_BRIGHTNESS` stays 199 in every env. A build with no chipset flag stays APA102. A build with no board flag stays breadboard mode (`POI_BOARD_BREADBOARD`). Do not define both chipset flags, or both board flags. Arduino IDE opens the same sketch and builds APA102 breadboard mode unless you define `POI_LED_SK9822` (and `POI_BOARD_CARRIER_V1` for the carrier) before the build.

ESP32-S3, from its own project. Do not build it from the root `platformio.ini`. That file's source directory is the Teensy tree.

```bash
cd firmware/esp32_firmware
pio run -e esp32s3
```

That project's `platformio.ini` pins `platform = espressif32@6.9.0` (Arduino-ESP32 2.0.17) and sets `board_build.arduino.memory_type = qio_opi` for the N16R8. Leave the pin. Platform 8.x does not compile this sketch. PlatformIO still prints the board name "DevKitC-1-N8, No PSRAM"; the image is the 16 MB OPI build.

Richer web UI:

```bash
cd firmware/esp32_firmware/webui
npm install
npm run build
cd ..
pio run -e esp32s3 -t uploadfs
```

### Android debug APK

GitHub Actions builds an installable debug APK of the Capacitor app. Android Studio is not required.

The workflow runs on every push to `main`, on pull requests that change `firmware/esp32_firmware/webui/` or the workflow file, and when someone starts it with **Run workflow**.

1. Open the **Actions** tab and choose **Android debug APK**.
2. Open a green run. The newest run on `main` is the current app.
3. Download the **pov-poi-debug-apk** artifact. GitHub wraps it in a zip; the file inside is `app-debug.apk`.
4. Copy that APK to the phone and open it. Android asks you to allow installs from this source (the files app or browser you used). Allow it, then install.

It is a debug build. The debug keystore is created by the Android Gradle plugin, so the workflow has no signing secrets. Join `POV-POI-WiFi` (`povpoi123`) before using the app with a poi.

The ESP32 also serves this app at `http://192.168.4.1` when the built web UI is on SPIFFS. Open that address in the phone browser if you would rather not install the APK. When SPIFFS has no `/index.html`, that same address serves the smaller page embedded in the ESP32 firmware. Both pages show the pack reading from `GET /api/battery` and the spin rate from `GET /api/spin`.

Image tools:

```bash
cd examples
python3 -m pytest test_*.py -v
```

## What is already in the firmware

Images, patterns 0–19 (including music-reactive 11–15 when a mic is fitted, and color fade 19), sequences, brightness, frame rate, SD image and pattern files, BLE, a REST API, live frames, and multi-poi sync code. Pattern 4 is Fire2012: heat ignites at LED 0 (handle / bottom of the picture) and drifts toward LED 31 (tip). The physics step runs about every 16 ms so a 500–1000 FPS refresh does not blur the flame. A fresh GY-521 sample lowers cooling and raises sparking as the spin gets faster, stretching the flame toward the tip. MAX9814 energy and beats do the same. A missing gyro or a quiet mic leaves the base fire. Pattern speed still sets the base sparking. The Teensy PSRAM array is 128 images, slots 0–127, matching the ESP32 API and sequence playback. Frame rate is clamped to 10–1000 FPS. Sequences reload from `/poi_sequences/default.seq` on boot. Sync is experimental until it is tried on two real poi. ESP-NOW pairing and a group key are saved across reboot, a new peer needs a 30 second pairing window on both poi, later sync packets carry a counter and an HMAC, and the lowest MAC rebroadcasts the show about once a second and is the only clock leader. Mirror mode copies an HTTP image or sequence upload to the paired poi in ESP-NOW chunks, and only the leader catch-up sends a cached copy. Independent mode applies a `MSG_SET_*` only as a unicast `peercmd`. The broken HTTP sync writers `/api/sync/push` and `/api/sync/execute` are removed. OTA updates are not implemented. Battery monitoring reads the INA219, warns with a brightness cap, and can latch the D24V50F5 off through its EN pin. Image column timing can follow a GY-521 gyro so a bitmap keeps a constant angular width; with no gyro, or below the minimum spin rate, columns stay on the fixed frame delay.

## License

MIT. See [LICENSE](LICENSE). Reference projects, and what this tree takes from each, are in [CREDITS.md](CREDITS.md).
