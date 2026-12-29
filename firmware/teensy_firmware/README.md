# Teensy 4.1 firmware

This directory is the only Teensy firmware. `teensy_firmware.ino` is the sketch. PlatformIO builds it from the repository root:

```bash
pio run -e teensy41
```

That is APA102 with breadboard buck cutoff. The other environments are the same sketch:

```bash
pio run -e teensy41_carrier          # APA102, carrier EN latch
pio run -e teensy41_sk9822           # SK9822, breadboard buck cutoff
pio run -e teensy41_sk9822_carrier   # SK9822, carrier EN latch
```

Chipset selection is `firmware/teensy_firmware/LedChipset.h`. No chipset flag means APA102. `POI_LED_SK9822` means SK9822. Defining both fails the build. `MAX_BRIGHTNESS` stays 199. Buck mode stays breadboard unless the env also sets `POI_BOARD_CARRIER_V1`. Arduino IDE opens the same `.ino` (board Teensy 4.1, USB type Serial, 600 MHz) and builds the APA102 breadboard default unless those defines are set for the build. There is no `firmware/teensy41/` tree.

## What the sketch actually does

- Requires 2× 8 MB PSRAM. `setup()` halts if none is detected.
- Clocks 32 frames. Two 144 LEDs/m strips share data and clock and show the same frame. The default chipset is APA102 at FastLED's 6 MHz template clock. `pio run -e teensy41_sk9822` selects SK9822 at 12 MHz. `DEFAULT_SACRIFICIAL_LEDS` is 0, so all 32 indexes display. The count is still configurable (command `0x09`, stored in EEPROM). A saved EEPROM record overrides the default.
- `COLOR_ORDER` is `BGR`. On first power-up, show a known red. If it looks blue, change the define to `BRG`.
- `SD_SUPPORT` is defined. Images are `/poi_images/*.pov`. Pattern presets are `/poi_patterns/*.pat`. Sequences are `/poi_sequences/default.seq`, written after a valid `0x04` upload and reloaded on boot.
- The PSRAM array is `MAX_IMAGES` 128, each up to 400 columns by 32 rows. Slots the ESP32 can upload, load, or put in a sequence are 0–127 (web uploads use 5–127). Sequence playback keeps 7 bits of image index, so the array stops at the last selectable slot. The boot log prints `MAX_IMAGES` (128).
- Patterns 0–19, sequences, live frames. With no bank selected the sketch shuffles SD images every 30 s, or color-fades when the card is missing or empty.
- UART to the ESP32-S3 is binary: `0xFF`, command, length, payload, `0xFE`. Pins: RX1 = 0, TX1 = 1, 115200 8N1.
- INA219 on I2C0 (SDA 18, SCL 19, address 0x40) via `BatteryMonitor.h`. Command `0x11` returns the latest sample. Commands `0x12` and `0x13` read and write the pack limits, which are stored in EEPROM. Pin 2 is the D24V50F5 EN output. In the default breadboard mode it stays high-Z until a latched cutoff, then goes low. In carrier mode (`pio run -e teensy41_carrier`, `POI_BOARD_CARRIER_V1`) it is an output low at boot and goes high at cutoff to trip the carrier's EN latch. The mode is chosen in `BuckBoardMode.h`. A missing chip does not halt the sketch.
- GY-521 (MPU-6050) on the same I2C0 bus, address 0x68, via `SpinSensor.h`. VCC is 3.3 V and AD0 is tied low. Commands `0x14`, `0x15`, and `0x16` are the spin report and the column-pitch settings (EEPROM address 32, magic `0xC6`). Image columns tile at degrees-per-column over the measured rate. A missing chip leaves the `frameDelay` column gate unchanged.

## Not part of the build

These headers are not `#include`d. Each file says so at the top.

- `BMPImageReader.h` — future BMP loader
- `BMPImageSequence.h` — future BMP playlist

## License

MIT. See [LICENSE](../../LICENSE).
