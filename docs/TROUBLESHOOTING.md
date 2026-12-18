# Troubleshooting

Short checks for the current hardware. The README is the source of truth for what the build is supposed to be.

## Teensy prints FATAL and the LEDs stay off

PSRAM is required. The sketch halts when `external_psram_size` is 0, because the image buffers are placed in external RAM. Solder both 8 MB chips. [PSRAM_INSTALLATION.md](PSRAM_INSTALLATION.md).

## LEDs are dark, random, or flicker

- Bench supply is 5 V and can deliver 4 A. The strip is powered from the supply or the buck, not from the Teensy pin.
- Common ground between supply, Teensy, ESP32-S3, the SN74AHCT125 buffer, and the strip.
- SN74AHCT125 on the breadboard: VCC (pin 14) = 5 V with a 0.1 µF cap to GND (pin 7), 1OE and 2OE = GND, 1A from Teensy pin 11 (data), 2A from pin 13 (clock), 1Y and 2Y to the strips. Unused channels: 3A and 4A to GND, 3OE and 4OE to 5 V.
- SN74AHCT125 on the carrier v1: VCC = 5 V, all four OE to GND, 1A and 3A from pin 11, 2A and 4A from pin 13, 1Y to strip A DI, 2Y to strip A CI, 3Y to strip B DI, 4Y to strip B CI. See [WIRING.md](WIRING.md#carrier-v1).
- Carrier v1 never cuts off at low battery: the on-board EN latch turns off only when Teensy pin 2 goes HIGH. Check the Teensy was flashed with `pio run -e teensy41_carrier` (APA102) or `pio run -e teensy41_sk9822_carrier` (SK9822), not a breadboard build. See [WIRING.md](WIRING.md#carrier-v1-en-latch).
- 1000 µF across 5 V at the strip.
- `COLOR_ORDER` is BGR. A red test that comes out blue means change it to BRG and reflash. That is a channel-order issue, not a wiring fault.

Sacrificial LED 0 is not the default. If an older EEPROM config saved `sacrificial = 1`, LED 0 stays black until you set sacrificial LEDs to 0 in the web UI.

## Colors are wrong but the pattern is right

Change `COLOR_ORDER` in `firmware/teensy_firmware/teensy_firmware.ino` from `BGR` to `BRG` (or the reverse) and reflash the Teensy only.

## No WiFi network

- ESP32-S3 is flashed and powered from 5 V.
- AP name `POV-POI-WiFi`, password `povpoi123`, then `http://192.168.4.1`.
- The hostname is `povpoi-<id>.local`, printed at boot. There is no fixed `povpoi.local`.

## Web UI is the simple page, or the rich app, and you expected the other

The ESP32 serves SPIFFS `/index.html` when that file exists, and the embedded page otherwise. Upload the React build with `pio run -e esp32s3 -t uploadfs` from `firmware/esp32_firmware` to get the rich app. Erase SPIFFS, or never upload it, to get the embedded page. Both speak the same REST API.

## Teensy ignores the web UI

UART is crossed and only these pins:

- Teensy pin 1 (TX1) → ESP32-S3 GPIO 16 (RX)
- Teensy pin 0 (RX1) ← ESP32-S3 GPIO 17 (TX)
- GND joined

115200 8N1. Frames are `0xFF … 0xFE`, not text lines. GPIO 18 is not the link.

## Image looks upside down or mirrored

[POV_DISPLAY_ORIENTATION_GUIDE.md](POV_DISPLAY_ORIENTATION_GUIDE.md). LED 0 is the bottom of the image when sacrificial LEDs are 0.

## Battery reading never appears

`GET /api/battery` should answer even with no pack. `present: false` means the Teensy did not return a sample: the INA219 is not on SDA pin 18 / SCL pin 19, the address is not 0x40, or the UART link is down. `present: true` and `pack: false` means the chip answered and the bus voltage is under 6 V (bench supply, or the XT60 is empty). That case does not shut the buck off. Current is only meaningful if the module shunt is 0.1 Ω. If the poi dies a few seconds after the pack sags under the cutoff, pin 2 has latched the D24V50F5 EN pin low. Recovery is a charged pack and a power cycle. If the buck never starts, pin 2 is being held low or something is pulling EN down. Leave EN to the module's own 100 kΩ pull-up. The warning does not replace a meter, and there is no BMS.

## The picture stretches or shrinks as the spin changes, or it never tracks

`GET /api/spin` should answer even with no gyro. `present: false` means the Teensy did not configure a GY-521: VCC is not 3.3 V, AD0 is not grounded (address must be 0x68), SDA/SCL are not pins 18 and 19, or the UART link is down. WHO_AM_I has to read 0x68. A clone that reads 0x70 is ignored on purpose, and columns stay on the frame-rate slider.

`present: true` and `tracking: false` means the chip is up and the rate is under the minimum (default 180 deg/s, 30 RPM), speed sync is off, or the current mode is not an image. Patterns and the retro strobe keep their own timers. The axis in the JSON is the compile-time axis. Z is correct only when the PCB is parallel to the plane the LEDs sweep. If a hard spin barely moves the rate, the board is on the wrong axis: change `GYRO_SPIN_AXIS` and reflash.

Power the INA219 from 3.3 V on this shared bus. A 5 V pull-up on SDA or SCL can stop both chips.

## More detail

- Wiring: [WIRING.md](WIRING.md)
- Power: [POWER_SUPPLY_DESIGN.md](POWER_SUPPLY_DESIGN.md)
- First pair bring-up: [FIRST_PAIR_QUICKSTART.md](FIRST_PAIR_QUICKSTART.md)
- Orientation: [ORIENTATION_TROUBLESHOOTING.md](ORIENTATION_TROUBLESHOOTING.md)
