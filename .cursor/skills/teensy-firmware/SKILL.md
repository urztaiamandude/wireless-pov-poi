---
name: teensy-firmware
description: Use when editing the Teensy 4.1 POV sketch, APA102 output, pin 2 buck cutoff, gyro column timing, the battery monitor, UART frames, or the teensy41 and teensy41_carrier PlatformIO builds.
---

# Teensy 4.1 firmware

[AGENTS.md](../../../AGENTS.md) is the ruleset. [README.md](../../../README.md) is the hardware. If this skill disagrees with either, follow them and fix this skill.

Use `esp32-firmware` for the Wi-Fi API, BLE, or ESP-NOW. Use `esp32-webapp` for the React UI.

## Where to work

One sketch: `firmware/teensy_firmware/teensy_firmware.ino`. The root `platformio.ini` builds it (`src_dir = firmware/teensy_firmware`). Do not add a second Teensy tree, and do not add an `esp32s3` environment to that file.

Host tests compile headers that use no Arduino types: `LedPower.h`, `BuckBoardMode.h`, `SpinGeometry.h`, `PovImageScale.h`, `UartFrame.h`, `SelfTestLogic.h`, `PatternAutoCycle.h`, `SyncClock.h`, `FrameRate.h`, `ImageSlots.h`, `SequenceStore.h`, `FireSim.h`, `AudioSense.h`. `BatteryMonitor.h` and `SpinSensor.h` are included by the sketch. `BMPImageReader.h` and `BMPImageSequence.h` are unused. Leave them until a change wires them in.

## Guardrails

- `MAX_BRIGHTNESS` stays 199. `LedPower.h` computes it and `static_assert`s it. Full white at 199 is 2996 mA for 64 LEDs. The next step is 3011 mA. FastLED gets `FASTLED_BUDGET_MILLIAMPS` (1500), half of `LED_MAX_CURRENT_MA` (3000), because two strips repeat the 32 frames it clocks.
- Breadboard mode is the default. `pio run -e teensy41` leaves `POI_BOARD_BREADBOARD` set in `BuckBoardMode.h`: pin 2 (`BUCK_EN_PIN`) stays high-Z at boot and is driven LOW at cutoff. Carrier mode is opt-in. `pio run -e teensy41_carrier` defines `POI_BOARD_CARRIER_V1`: pin 2 is an output LOW at boot and goes HIGH at cutoff into the carrier EN latch. Defining both is an `#error`. Do not flash the carrier build on a breadboard whose pin 2 is wired straight to EN.
- The self-test walk stays at brightness 16 and never drives pin 2, in either mode.
- LED loops use `g_displayLedStart` and `g_displayLeds`. `NUM_LEDS` stays 32. `DEFAULT_SACRIFICIAL_LEDS` stays 0. FastLED is the only LED library. `COLOR_ORDER` is `BGR`.
- The display loop stays non-blocking. `images[]` and `cmdBuffer` are `EXTMEM`. The sketch halts if the two 8 MB PSRAM chips are missing.
- These are leash poi. Columns advance by `degreesPerColumn` (`SpinGeometry.h`). Do not stretch one image across 360 degrees, polar-map LED 0 as a hub, or give inner and outer LEDs different radii. The full rule is the spin-geometry section of AGENTS.md.
- The SD card is on the Teensy. UART to the ESP32 is `Serial1` (pins 0 and 1) at 115200. The only frame is `0xFF CMD LEN DATA 0xFE`. A partial frame times out after 50 ms (`UartFrame.h`) and the parser hunts for the next `0xFF`. A new command updates `docs/PROTOCOLS.md` and the ESP32 sender in the same change.
- Name the original creator in a comment wherever you adapt code or only an idea, and add the same credit in `CREDITS.md`. Open-Pixel-Poi is GPLv3 and WLED is EUPL, so take ideas only. SmartPoi publishes no license, so copy none of its source. Follow the comment at the top of `firmware/esp32_firmware/src/sync_logic.h`.
- A change under `firmware/` or any `platformio.ini` goes through a pull request. Do not commit it on `main`. Docs-only and hardware-only edits can go to `main`, in their own change, not mixed with firmware. A part, pin, power path, LED count, or level-shifter change also updates the README, the BOM, the wiring and power docs, and the pin defines.

## Verify

From the repo root (`pio` is on `~/.local/bin` in the cloud environment):

```bash
pio run -e teensy41
pio test -e native
```

Also run `pio run -e teensy41_carrier` when `BuckBoardMode.h` or the pin 2 cutoff path changes. `pio test -e native` does not compile the sketch. It checks the pure headers, including brightness 199 and both buck pin levels. Appending `-t upload` needs a connected board.
