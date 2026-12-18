# Hardware BOM — one pair

Bill of materials for **one pair** (two poi). Bring-up uses one shared bench supply. Everything else is per poi, so the pair quantity is two unless noted.

Prices are not listed. Buy current parts; do not hunt for old part numbers from earlier notes.

## Per poi (quantity 2 for the pair)

| Qty / poi | Part | Role |
|---|---|---|
| 1 | Teensy 4.1 | POV engine. USB for flashing. |
| 2 | 8 MB PSRAM, Teensy 4.1 footprint (IPS6404L-SQ-SPN or APS6404L-3SQR-SN) | **Required.** Firmware halts without both chips. See [PSRAM_INSTALLATION.md](PSRAM_INSTALLATION.md). |
| 1 | ESP32-S3-DevKitC-1, N16R8 (16 MB flash, 8 MB PSRAM) | WiFi, BLE, web UIs. |
| 2 | APA102 (DotStar) strip, **144 LEDs/m**, 5050, cut to 32. SK9822 of the same density is the breadboard substitute and uses the same pads. | Two 32-LED segments, back to back, on the same clock and data. Pitch is 1000/144 mm (6.94 mm). Each segment is about 222 mm. The back side is a horizontal mirror, so text reads backwards there. Keep the split off the shared clock and data lines short. Full white is 64 × 60 mA ≈ 3.84 A. APA102 firmware is `pio run -e teensy41` (carrier: `teensy41_carrier`). SK9822 firmware is `pio run -e teensy41_sk9822` (carrier: `teensy41_sk9822_carrier`). The brightness cap stays 199 either way. |
| 1 | SN74AHCT125, 14-pin (DIP-14 for the bench, SOIC-14 acceptable) | Quad AHCT buffer. Replaces 2× SN74AHCT1G125 (SOT-23-5), which is unavailable. Breadboard: channel 1 for data and channel 2 for clock, each split to both strips; channels 3 and 4 tied off. Carrier v1: all four channels, one data and one clock driver per strip (SOIC-14 soldered on the board). See [Level shifter wiring](#level-shifter-wiring-each-poi). |
| 1 | 0.1 µF ceramic | Decoupling, across the SN74AHCT125 VCC (pin 14) and GND (pin 7), close to the chip. |
| 1 | microSD card, FAT32 | Teensy 4.1 built-in slot. Images and pattern presets. |
| 1 | microSD male-to-female flex ribbon extension, 15 cm or shorter | Lets you swap the card without opening the handle. Keep the ribbon about 15 cm or shorter; the Teensy 4.1 built-in slot runs 4-bit SDIO at high speed and long flex cables can cause read errors. If reads fail, lower the SD clock in firmware. Mount the female end where it is reachable on the handle. [Pimoroni 15 cm](https://shop.pimoroni.com/en-us/products/microsd-extension-cable) or [Amazon cablecc 10 cm](https://www.amazon.com/dp/B07QXPG8HG). |
| 1 | Panel-mount USB-C female to micro-USB male cable, about 30 cm | Flashes the Teensy 4.1 through the handle wall. It has to be a data cable, not charge-only. Mount the USB-C socket in the handle wall, plug the micro-USB end into the Teensy USB port, and strain-relieve the cable inside the handle because the poi spins. [Adafruit 4056](https://www.adafruit.com/product/4056) is 30 cm and lists 28 AWG data wires. That socket has no PD resistors, so a host that requires them may not enumerate. The same cable is [DigiKey 1528-4056-ND](https://www.digikey.com/en/products/detail/adafruit-industries-llc/4056/9997694), 300 mm, listed for data transfer at 480 Mbps. |
| 2 | 1000 µF electrolytic, 10 V or higher, low ESR | One across 5 V at the buck output, one at the strip power inlet. |
| 1 | Pololu D24V50F5 | 5 V, 5 A buck. Input from the 3S pack (about 9–12.6 V). There is no Pololu D24V25F5S; do not search for that number. |
| 1 | INA219 breakout, 0.1 Ω shunt (R100), address 0x40 (breadboard; the carrier v1 solders an INA219AIDCNR chip and a 0.1 Ω 2512 shunt instead, see below) | Pack voltage and current. Mount on the **handle side** of the XT60 so it stays with the poi when the pack is swapped. Teensy SDA pin 18, SCL pin 19. The firmware reads it. A different shunt value needs a calibration change. Power VCC from **3.3 V** when the GY-521 shares the bus. |
| 1 | GY-521 breakout (MPU-6050), address 0x68 | Spin rate for image column timing. Same Teensy I2C0 bus: SDA pin 18, SCL pin 19. VCC from **3.3 V**, GND common, AD0 tied to GND. Gyro full scale ±2000 deg/s. The sketch keeps fixed column timing if the chip does not answer. |
| 1 | 10 A switch | Battery positive, in the handle, between the XT60 and the buck. |
| 1 | 3S 1300 mAh drone LiPo, XT60 | Quick-swap pod on the spin axis. **No BMS on the poi.** |
| 1 | XT60 pair | Pack side and handle side. |

Optional, per poi:

| Qty / poi | Part | Role |
|---|---|---|
| 1 | MAX9814 electret module | Music-reactive patterns. VCC from Teensy 3.3 V, OUT to Teensy A0, GND common. Gain pin: open = 60 dB, GND = 50 dB, VDD = 40 dB. |

## Shared (not doubled)

| Qty | Part | Role |
|---|---|---|
| 1 | 5 V, 4 A regulated bench supply | Bring-up and bench testing. Uncapped full white is 64 × 60 mA ≈ 3.84 A. The firmware brightness cap (199) holds that case to 2996 mA, so this supply covers one poi. The portable buck is 5 A. Use two supplies only if both poi are on the bench at full brightness together. |
| 1 | Balance charger for 3S LiPo | Charge packs **off** the poi. Do not charge through the buck or the XT60 pod. |

Wire, heat-shrink, and a second XT60 pigtail are assumed.

## Nebula POI carrier board v1 (planned first prototype after breadboard debugging)

The [Nebula POI carrier board v1](../hardware/nebula_carrier_v1/README.md) is a 50 × 90 mm two-layer board for one poi. The Teensy 4.1 and ESP32-S3-DevKitC-1 plug into female headers; the SN74AHCT125, INA219 and its shunt, I2C pull-ups, EN latch and GY-521 are soldered on. The buck, XT60, switch and LED strips connect by wire. Board files, gerbers and netlist: [hardware/nebula_carrier_v1/](../hardware/nebula_carrier_v1/README.md).

Parts **per poi** that the carrier adds or changes (quantities ×2 for the pair). Everything else in the tables above stays the same.

| Qty / poi | Ref | Part | Role |
|---|---|---|---|
| 1 | — | Nebula POI carrier board v1 (bare PCB) | Fab from [nebula_carrier_gerbers.zip](../hardware/nebula_carrier_v1/nebula_carrier_gerbers.zip). |
| 1 | U3 | SN74AHCT125D, SOIC-14 (74HCT125 also works) | All four channels used. |
| 1 | U4 | INA219AIDCNR, SOT-23-8 | Replaces the INA219 breakout. A0 and A1 to GND, address 0x40. |
| 1 | R8 | 0.1 Ω 1% 2512, 1 W or more | Shunt in place of the breakout's R100. Firmware assumes 0.1 Ω. |
| 2 | R6 R7 | 4.7 kΩ 0805 | I2C pull-ups to 3.3 V. |
| 2 | C1 C3 | 100 nF 0805 | Bypass for U3 and U4. |
| 2 | C2 C4 | 10 µF 1206 | 5 V bulk near the buffer and the Teensy VIN pin. |
| 1 | J2 | GY-521 (MPU-6050) module | Soldered flat under the ESP32, chip side up. Same module as the breadboard. |
| 2 | — | Female header 1×24, 2.54 mm, 8.5 mm tall | Teensy socket. |
| 2 | — | Female header 1×22, 2.54 mm, 8.5 mm tall | ESP32 socket. |
| 1 | J1 | 2×3 male header, 2.54 mm | Strip A and B ground, clock and data (or solder wires). |
| 1 | J6 | 1×3 male header, 2.54 mm | Optional MAX9814: 3V3 / GND / OUT. |
| 1 | Q1 | MMBT3904, SOT-23 | EN latch. |
| 1 | Q2 | MMBT3906, SOT-23 | EN latch. |
| 1 | R1 | 47 kΩ 0805 | EN latch: Teensy pin 2 to Q1 base. |
| 3 | R2 R3 R4 | 100 kΩ 0805 | EN latch. |
| 1 | R5 | 470 kΩ 0805 | EN latch. |
| 2 | C5 C6 | 10 nF 0805 | EN latch. |
| — | J3 J4 J5 | Wire pads | 18 AWG to the pack and buck; 26–28 AWG to the D24V50F5 EN pin. |

The carrier does not use an INA219 breakout. Its shunt marking question is the same as before: the firmware assumes exactly 0.1 Ω.

## Level shifter wiring (each poi)

One SN74AHCT125 quad buffer (14-pin DIP or SOIC). It is the quad version of the same AHCT family as the SN74AHCT1G125, so it has the same 5 V TTL-level inputs and the same speed. TI 14-pin pinout; confirm pin 1 on the datasheet that ships with the parts you bought.

There are two wirings. The **breadboard stage** uses two channels and splits each output to both strips ([BREADBOARD_WIRING.md](BREADBOARD_WIRING.md)). The **carrier v1**, the planned first prototype after breadboard debugging, uses all four channels, one data and one clock driver per strip.

### Breadboard stage: two channels, outputs split

| Pin | Name | Connect |
|---|---|---|
| 1 | 1OE | GND (channel 1 enabled) |
| 2 | 1A | Teensy pin 11 (data) |
| 3 | 1Y | Both strips' DI |
| 4 | 2OE | GND (channel 2 enabled) |
| 5 | 2A | Teensy pin 13 (clock) |
| 6 | 2Y | Both strips' CI |
| 7 | GND | Common ground |
| 8 | 3Y | Leave open (spare) |
| 9 | 3A | GND |
| 10 | 3OE | 5 V (channel 3 output disabled) |
| 11 | 4Y | Leave open (spare) |
| 12 | 4A | GND |
| 13 | 4OE | 5 V (channel 4 output disabled) |
| 14 | VCC | 5 V. Put a 0.1 µF ceramic between pin 14 and pin 7, close to the chip |

The OE pins are active-low: OE low turns that channel's output on. On the breadboard, channels 3 and 4 are unused. Tying their inputs to GND and their OE pins to VCC keeps their outputs off and their inputs from floating.

### Carrier v1: all four channels

| Pin | Name | Connect |
|---|---|---|
| 1 | 1OE | GND |
| 2 | 1A | Teensy pin 11 (data) |
| 3 | 1Y | Strip A DI |
| 4 | 2OE | GND |
| 5 | 2A | Teensy pin 13 (clock) |
| 6 | 2Y | Strip A CI |
| 7 | GND | Common ground |
| 8 | 3Y | Strip B DI |
| 9 | 3A | Teensy pin 11 (data) |
| 10 | 3OE | GND |
| 11 | 4Y | Strip B CI |
| 12 | 4A | Teensy pin 13 (clock) |
| 13 | 4OE | GND |
| 14 | VCC | 5 V, 100 nF (C1) to GND close to the chip |

Both data inputs (1A, 3A) come from Teensy pin 11 and both clock inputs (2A, 4A) from pin 13, so both strips still show the same 32 frames. Each strip gets its own driver, so there is no split after the buffer outputs. From the board netlist in [hardware/nebula_carrier_v1/netlist.csv](../hardware/nebula_carrier_v1/netlist.csv).

Do not substitute a 74HCT125 unless AHCT is unavailable, and do not use a TXS0108-style bidirectional shifter for the APA102 clock and data at high SPI clocks.

PCB: the Nebula POI carrier board v1 uses one SOIC-14 SN74AHCT125 with all four channels, as in the table above. It is the planned first prototype after breadboard debugging.

Do not power the LED strip from the Teensy 5 V pin. Take strip 5 V from the buck (or the bench supply) with its own wires.

## Portable power order

```
3S LiPo in the spin-axis pod
    XT60
    10 A switch (battery +)
    INA219 high-side shunt (handle)
    Pololu D24V50F5
    5 V rail → Teensy VIN, ESP32 5 V, APA102 5 V
    1000 µF at the buck output and at the strip
```

No 3S BMS in this build. The pack is balance-charged, then unplugged and flown. The firmware warns (brightness cap at 10.5 V, blink at 9.6 V). If the pack stays under 9.0 V for about 3 seconds it drives Teensy pin 2 low into the D24V50F5 EN pin and latches the regulator off until a power cycle. Wire EN as described in [WIRING.md](WIRING.md). Do not add a pull-down on EN. On the carrier v1, pin 2 goes to the on-board EN latch instead, which needs pin 2 HIGH to turn the buck off. Build the carrier with `pio run -e teensy41_carrier` for APA102 or `pio run -e teensy41_sk9822_carrier` for SK9822 (`POI_BOARD_CARRIER_V1`). The default build is breadboard mode. See [WIRING.md](WIRING.md#carrier-v1-en-latch). The operator still owns charging and the 10 A switch.

## Fallback only

If a buffer is not available, LED 0 can be left dark and used as a sacrificial level-shift pixel. Set sacrificial LEDs to 1 in the web UI. That is not the default and not the plan for this pair.
