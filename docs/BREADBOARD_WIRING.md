# Breadboard wiring

One poi on the bench. The pin numbers below are the `#define`s in `firmware/teensy_firmware/teensy_firmware.ino` and `firmware/esp32_firmware/esp32_firmware.ino`. Where the sketch does not say something, this page says so instead of filling the gap. Parts and the longer wiring notes are [HARDWARE_BOM.md](HARDWARE_BOM.md) and [WIRING.md](WIRING.md).

This page is the breadboard stage, and its two-channel buffer wiring stays valid for it. The planned first prototype after breadboard debugging is the [Nebula POI carrier board v1](../hardware/nebula_carrier_v1/README.md), which uses all four buffer channels and an EN latch on pin 2; see [WIRING.md](WIRING.md#carrier-v1).

The firmware clocks 32 frames. Two 32-LED strips (144 LEDs/m, 5050) sit back to back and share that clock and data, so both faces show the same picture. The back face is a horizontal mirror. APA102 is the default image (`pio run -e teensy41`). SK9822 strips on this breadboard use `pio run -e teensy41_sk9822`. Same DI, CI, 5 V, and GND either way. Do not flash `teensy41_carrier` or `teensy41_sk9822_carrier` here. `MAX_BRIGHTNESS` is 199 in both chipset builds, which holds full white on both strips to 2996 mA (`3840 × 199 / 255`). The 5 V 4 A bench supply covers one poi at that cap. Uncapped full white would be 64 × 60 mA = 3.84 A. A short is not limited by the brightness cap.

## Pin-by-pin

| From | Pin | To | Pin | Signal |
|---|---|---|---|---|
| Teensy 4.1 | TX1 pin 1 | ESP32-S3 | GPIO16 RX | UART 115200 8N1, 3.3 V, no flow control. `TEENSY_UART_TX_PIN`, `SERIAL_RX_PIN`. |
| ESP32-S3 | GPIO17 TX | Teensy 4.1 | RX1 pin 0 | Same UART. `SERIAL_TX_PIN`, `TEENSY_UART_RX_PIN`. This is the only link between the two chips, including SD access. |
| Teensy 4.1 | GND | ESP32-S3 | GND | Common ground with the strips, buffers, sensors, buck, and bench supply. |
| Teensy 4.1 | pin 11 | SN74AHCT125 | 1A (pin 2) | APA102 data. `DATA_PIN`. |
| Teensy 4.1 | pin 13 | SN74AHCT125 | 2A (pin 5) | APA102 clock. `CLOCK_PIN`. Pin 13 is also the Teensy LED pin, so that LED follows the clock. |
| SN74AHCT125 | 1Y (pin 3) | Both APA102 strips | DI | Short split after Y. 1Y to both DI. |
| SN74AHCT125 | 2Y (pin 6) | Both APA102 strips | CI | Short split after Y. 2Y to both CI. |
| SN74AHCT125 | VCC (pin 14) | 5 V rail | 5 V | Buffer supply. 0.1 µF ceramic from pin 14 to pin 7, close to the chip. |
| SN74AHCT125 | 1OE (pin 1) and 2OE (pin 4) | Common ground | GND | OE low enables the channel. Confirm pin 1 on the datasheet that came with the part. |
| SN74AHCT125 | GND (pin 7) | Common ground | GND | |
| SN74AHCT125 | 3A (pin 9) and 4A (pin 12) | Common ground | GND | Unused channels. Keeps the inputs from floating. |
| SN74AHCT125 | 3OE (pin 10) and 4OE (pin 13) | 5 V rail | 5 V | Unused channels. OE high disables the output. 3Y (pin 8) and 4Y (pin 11) left open. |
| Both APA102 strips | 5 V and GND | 5 V rail and common ground | 5 V, GND | Strip power comes from the bench supply or the buck, not from the Teensy 5 V pin. |
| Teensy 4.1 | pin 18 SDA | INA219 and GY-521 | SDA | Shared I2C0. `BATTERY_I2C_SDA_PIN`, `GYRO_I2C_SDA_PIN`. |
| Teensy 4.1 | pin 19 SCL | INA219 and GY-521 | SCL | Shared I2C0. `BATTERY_I2C_SCL_PIN`, `GYRO_I2C_SCL_PIN`. |
| Teensy 4.1 | 3.3 V | INA219 VCC and GY-521 VCC | VCC | Both modules from 3.3 V so the module pull-ups sit at 3.3 V. |
| INA219 | A0, A1 | open |  | Address `0x40`. The sketch uses that address and does not scan for another one. |
| GY-521 | AD0 | GND |  | Address `0x68`. AD0 high would be `0x69`, which the sketch does not use. |
| INA219 | GND, GY-521 GND | Common ground | GND | |
| INA219 | Vin+ | Pack side of the shunt |  | Header comment: Vin+ on the battery side, Vin- toward the D24V50F5, so positive current is current leaving the pack. |
| INA219 | Vin- | D24V50F5 VIN |  | High-side shunt, on the handle side of the XT60, after the 10 A switch. The sketch does not name the XT60 or the switch. |
| Teensy 4.1 | pin 2 | D24V50F5 | EN | `BUCK_EN_PIN`. Leave the module's 100 kΩ pull-up to VIN. Do not add a pull-down. Do not drive the pin high. The sketch starts it as `INPUT_DISABLE`. This is the default breadboard build (`pio run -e teensy41`, or `pio run -e teensy41_sk9822` when the strips are SK9822). Do not flash `teensy41_carrier` or `teensy41_sk9822_carrier` on the breadboard. |
| Teensy 4.1 | onboard microSD | short extension | microSD | `SD.begin(BUILTIN_SDCARD)`. The ribbon extends that socket. It is not a rewire onto other GPIO. |
| Teensy 4.1 | USB micro-B | Adafruit 4056 | micro-USB male | Panel-mount USB-C female on the other end. Host cable is USB-A to USB-C. |
| Teensy 4.1 | VIN | 5 V rail | 5 V | Board power. |
| ESP32-S3 | 5 V | 5 V rail | 5 V | The sketch does not `#define` this pin. Use the DevKit 5 V pin. See ambiguities. |
| Teensy 4.1 | A0 (pin 14) | MAX9814 OUT | OUT | Optional. Module VCC from 3.3 V. `AUDIO_PIN`. |
| Teensy 4.1 | pin 12 | nothing |  | SPI MISO next to the clock. The sketch says not to use it. |

SN74AHCT125, 14-pin DIP or SOIC (TI N or D):

```
        +--U--+
1OE  1 -|     |- 14  VCC   5 V, 0.1 µF to pin 7
1A   2 -|     |- 13  4OE   5 V (unused)
1Y   3 -|     |- 12  4A    GND (unused)
2OE  4 -|     |- 11  4Y    open (unused)
2A   5 -|     |- 10  3OE   5 V (unused)
2Y   6 -|     |-  9  3A    GND (unused)
GND  7 -|     |-  8  3Y    open (unused)
        +-----+
```
1A = Teensy pin 11 (data), 1Y = both strips DI
2A = Teensy pin 13 (clock), 2Y = both strips CI

## Diagram

```mermaid
flowchart LR
  usbHost["USB-A host"] --> usbC["USB-C into Adafruit 4056"]
  usbC --> teensyUsb["Teensy USB micro-B"]
  pack["3S pack XT60"] --> sw["10 A switch"]
  sw --> shunt["INA219 high-side shunt"]
  shunt --> buck["D24V50F5"]
  bench["5 V 4 A bench"] --> rail["5 V rail"]
  buck --> rail
  rail --> teensyVin["Teensy VIN"]
  rail --> esp5v["ESP32 5 V"]
  rail --> strip5["both strips 5 V"]
  rail --> bufVcc["SN74AHCT125 VCC"]
  teensy3v["Teensy 3.3 V"] --> inaVcc["INA219 VCC"]
  teensy3v --> gyroVcc["GY-521 VCC"]
  teensyPin1["Teensy pin 1 TX"] --> esp16["ESP32 GPIO16 RX"]
  esp17["ESP32 GPIO17 TX"] --> teensyPin0["Teensy pin 0 RX"]
  teensy11["Teensy pin 11"] --> dataGate["SN74AHCT125 1Y"]
  teensy13["Teensy pin 13"] --> clockGate["SN74AHCT125 2Y"]
  dataGate --> strips["two 32-LED strips DI"]
  clockGate --> stripsCi["two 32-LED strips CI"]
  teensy18["Teensy pin 18 SDA"] --> i2c["INA219 0x40 and GY-521 0x68"]
  teensy19["Teensy pin 19 SCL"] --> i2c
  teensy2["Teensy pin 2"] --> buckEn["D24V50F5 EN with 100k pull-up"]
```

Every GND pin on that drawing is one net: Teensy, ESP32, both strips, the buffer, INA219, GY-521, buck, and the bench supply negative.

## Power path

Portable order, from the BOM: 3S 1300 mAh LiPo, XT60, 10 A switch on battery positive, INA219 high-side shunt in the handle, Pololu D24V50F5, then the 5 V rail. No BMS. Put 1000 µF at the buck output and at the strip, correct polarity.

Bench bring-up: disconnect the pack and feed the 5 V rail from the 5 V 4 A supply. That rail powers Teensy VIN, the ESP32 5 V pin, both strips, and the level-shifter VCC. It does not pass through the INA219. A bus voltage under 6 V is reported and is not treated as a pack, so the cutoff does not trip and the LEDs are not dimmed for that reason.

The D24V50F5 EN pin has a 100 kΩ pull-up to VIN on the module. EN left open means the regulator is on. The sketch never drives pin 2 high, because EN sits at pack voltage and a Teensy pin is not 5 V tolerant. Driving pin 2 low is the latched cutoff, and only that path. Do not add a pull-down. A pull-down fights the 100 kΩ and can hold the regulator off while the Teensy is in reset.

## Strips

`NUM_LEDS` is 32. `DATA_PIN` is 11 and `CLOCK_PIN` is 13. Both strips see the same 32 frames. Keep the wires from each buffer output to the two strip inputs short. `COLOR_ORDER` is `BGR`. On first light, show a known red. Many APA102 and SK9822 strips are `BRG`, and the sketch says to swap the define if red and blue trade places.

`DEFAULT_SACRIFICIAL_LEDS` is 0. A Teensy with EEPROM magic `0xA5` at address 0 keeps a saved sacrificial count, and those first LEDs stay dark in normal playback. The wires are still the same.

## I2C

One bus, Teensy pins 18 and 19: the INA219 at `0x40` and the GY-521 at `0x68`. Power both modules from 3.3 V. Do not add a pull-up from SDA or SCL to 5 V. The sketch does not name an external resistor value. Breakout boards usually already have pull-ups to their own VCC.

The INA219 shunt in the sketch is 0.1 Ω (`R100`), calibration 4096, about 3.2 A full scale, PGA ±320 mV. A different shunt value is a firmware change, not a wiring guess.

Leave GY-521 XDA, XCL, and INT open. The sketch does not read them.

## microSD

The card is on the Teensy. `initSDCard()` calls `SD.begin(BUILTIN_SDCARD)`. A comment next to `BUCK_EN_PIN` says the socket uses the back pads 42–47. The extension is a short plug into that socket (the BOM says 15 cm or shorter). The ESP32 reaches files only over the UART. Do not add an SPI SD card on the ESP32, and do not move the card onto pins 11, 12, or 13.

## USB flashing

The Adafruit 4056 is a panel-mount USB-C female to micro-USB male data cable, about 30 cm. The micro-USB male plugs into the Teensy. The socket has no CC resistors (the BOM lists the same cable as having no PD resistors), so a USB-C to USB-C cable often does not enumerate. Use a USB-A to USB-C cable into the panel socket.

Flash the ESP32-S3 on the DevKit USB-C port. That port is not the 4056.

## Pre-power checklist

- Common ground is one net: Teensy, ESP32, both strips, the buffer, INA219, GY-521, buck, bench supply.
- Strip 5 V comes from the bench supply or the buck, with its own wires. It does not come from the Teensy 5 V pin.
- The SN74AHCT125 has VCC (pin 14) at 5 V with a 0.1 µF cap to GND, 1OE and 2OE at GND, and GND (pin 7) at GND. Unused: 3A and 4A at GND, 3OE and 4OE at 5 V. Pin 1 was checked against the datasheet in hand.
- The Y split to the two strips is short.
- INA219 and GY-521 VCC are on 3.3 V. AD0 is grounded. A0 and A1 on the INA219 are open. SDA and SCL are not pulled up to 5 V.
- INA219 Vin+ faces the pack and Vin- faces the buck. On a bench with no pack, the 5 V supply feeds the 5 V rail and does not go through the shunt.
- Teensy pin 2 goes to D24V50F5 EN only. The module's 100 kΩ pull-up stays. There is no pull-down, and pin 2 is not tied to GND.
- 1000 µF capacitors at the buck output and the strip are the right way around.
- The 4056 micro-USB male is in the Teensy. The host cable is USB-A to USB-C.
- Both PSRAM chips are soldered. The sketch halts if they are missing.
- The bench supply is 5 V and can deliver 4 A for one poi. Brightness stops at 199, about 2996 mA of LED current. Set the supply's current limit if it has one. A wiring short is not saved by that cap.
- First pattern is a known red, to check `COLOR_ORDER`.

## What the code does not decide

- `BatteryMonitor.h` says the INA219 VCC may be 3.3 V or 5 V, whichever the module silkscreen allows. The build rule in AGENTS.md and the BOM is 3.3 V, because the GY-521 shares the bus and a 5 V pull-up is not safe. Wire VCC to 3.3 V.
- No I2C pull-up resistance is in the sketch. `Wire.begin()` is called. Do not invent a second pair of resistors, and do not pull the bus up to 5 V.
- The sketch does not number the SDIO pins. It only calls `SD.begin(BUILTIN_SDCARD)`. The back-pad note (42–47) is a comment, not a pin table the firmware configures.
- The ESP32 power pin is not a firmware define. DevKitC-1 boards label the 5 V input `5V` or, on some prints, `VIN`. Use the pin the silkscreen marks as the 5 V input. Do not feed a 3.3 V-only pin from the 5 V rail.
- No button pin exists. Pins 0, 1, 2, 11, 12, 13, 14, 18, and 19 are spoken for. Other Teensy pins are electrically free, and none of them is defined as a button. Do not assign one on the breadboard.
- `digitalRead` of pin 2 is not a measurement of EN while the pin is `INPUT_DISABLE` and the Pololu pull-up is not connected. A floating read is not the regulator state.
- Positive shunt current is defined only by the header comment (Vin+ toward the pack). The sketch does not detect a reversed shunt.
- `COLOR_ORDER` `BGR` is a firmware choice that still has to be checked against a red LED. The code cannot see the color.
