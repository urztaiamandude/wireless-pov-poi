---
name: esp32-firmware
description: Use when editing ESP32-S3 firmware, the UART link to the Teensy, the Wi-Fi REST API, BLE Nordic UART, ESP-NOW pairing, SPIFFS, or the esp32s3 PlatformIO build.
---

# ESP32-S3 firmware

[AGENTS.md](../../../AGENTS.md) is the ruleset. [README.md](../../../README.md) is the hardware. If this skill disagrees with either, follow them and fix this skill.

Use `teensy-firmware` for LED rendering, pin 2, or the gyro. Use `esp32-webapp` for React. Use `phone-apps` for the Capacitor shell. The phone does not speak BLE today.

## Where to work

The project is `firmware/esp32_firmware/`. Build it only from that directory. The sketch is `esp32_firmware.ino`. BLE is `src/ble_bridge.cpp`. ESP-NOW pairing and the show heartbeat are `src/espnow_sync.h` and `src/sync_logic.h`.

Do not add an `esp32s3` environment to the root `platformio.ini`. That file compiles the Teensy sources.

## Guardrails

- Board is the ESP32-S3 DevKitC-1 N16R8 (16 MB flash, 8 MB OPI PSRAM). `platformio.ini` pins `platform = espressif32@6.9.0` and `board_build.arduino.memory_type = qio_opi`. Do not bump the platform pin without a successful `pio run -e esp32s3` of this sketch. An unpinned install resolves to 8.x and does not compile. The board JSON name still prints "DevKitC-1-N8, No PSRAM".
- `data_dir` is `webui/dist` and the filesystem is SPIFFS. `GET /` serves `/index.html` from SPIFFS when that file exists, and the PROGMEM `rootPage` in the sketch otherwise.
- UART is `Serial2` at 115200: GPIO16 RX and GPIO17 TX, wired to Teensy pins 1 and 0. The only frame is `0xFF CMD LEN DATA 0xFE`. There is no second checksum framing. All writes go through `g_teensyUart` in `src/teensy_uart.cpp`. Command routes wait for the Teensy ack. `POST /api/live` returns after the write because `0x05` has no ack. BLE forwards the Teensy reply as `0xD0 AA D1` only when that reply belongs to the command just sent. After an ack timeout the writer discards a late matching ack. A protocol change updates `docs/PROTOCOLS.md`, the Teensy parser, this sender, and `webui/` when the React app sends that command. The PROGMEM page uses the same REST routes.
- Large staging buffers go in PSRAM through `allocPreferPsram()` in `src/psram_buf.h` (SPIRAM first, internal DRAM fallback). Do not restore the old static DRAM image, sync, UART, or BLE queue arrays. Do not add an SPI SD driver. The SD card is on the Teensy. Image and pattern commands go over UART (`SD_SUPPORT` is already defined). Paths are `/poi_images` and `/poi_patterns`.
- Clamp brightness to `MAX_BRIGHTNESS` (199) before it is forwarded. The Teensy clamps again. `POST /api/pattern` clamps `index` and `type` to 0–18. `POST /api/hardware/leds` rejects `numLeds` outside 2–32. `POST /api/mode` does not range-check mode or index.
- Wi-Fi AP address is `192.168.4.1`. The mDNS hostname is `povpoi-` plus the last six characters of the device id, colons removed. It is not a fixed `povpoi.local`.
- Multi-poi sync is ESP-NOW. The lowest MAC is the leader and is the only poi that sends the clock and the once-a-second show heartbeat. A new peer needs a 30 s pairing window on both poi. After that window, packets carry a counter and an HMAC. Read `docs/POI_PAIRING.md` before changing it. The README still treats synchronized behavior as experimental until it is tried on hardware.
- BLE is the Nordic UART Service in `src/ble_bridge.cpp`. The byte contract is `docs/BLE_PROTOCOL.md`. The GAP name is `Wireless POV Poi`. The header comment that says "Flutter" is stale. There is no Flutter app in this repo. Do not add one from that comment.
- Name the original creator in a comment wherever you adapt code or only an idea, and add the same credit in `CREDITS.md`. Open-Pixel-Poi is GPLv3 and WLED is EUPL, so take ideas only. SmartPoi publishes no license, so copy none of its source. The comment at the top of `src/sync_logic.h` is the pattern.
- A change under `firmware/` or any `platformio.ini` goes through a pull request. Do not commit it on `main`. Docs-only and hardware-only edits can go to `main`, in their own change, not mixed with firmware.

## Verify

```bash
cd firmware/esp32_firmware && pio run -e esp32s3
```

From the repo root, `pio test -e native` covers `sync_logic.h`, `UartFrame.h`, `BlePatternTranslate.h`, and `SyncClock.h`. It does not compile this sketch. Appending `-t upload` or `-t uploadfs` needs a connected board. Do not upload a rebuilt web bundle while the `esp32-webapp` UI hold is in effect.
