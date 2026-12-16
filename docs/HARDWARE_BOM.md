# Hardware BOM — one pair

Bill of materials for **one pair** (two poi). Bring-up uses one shared bench supply. Everything else is per poi, so the pair quantity is two unless noted.

Prices are not listed. Buy current parts; do not hunt for old part numbers from earlier notes.

## Per poi (quantity 2 for the pair)

| Qty / poi | Part | Role |
|---|---|---|
| 1 | Teensy 4.1 | POV engine. USB for flashing. |
| 2 | 8 MB PSRAM, Teensy 4.1 footprint (IPS6404L-SQ-SPN or APS6404L-3SQR-SN) | **Required.** Firmware halts without both chips. See [PSRAM_INSTALLATION.md](PSRAM_INSTALLATION.md). |
| 1 | ESP32-S3-DevKitC-1, N16R8 (16 MB flash, 8 MB PSRAM) | WiFi, BLE, web UIs. |
| 2 | APA102 (DotStar) strip, **144 LEDs/m**, 5050, cut to 32 | Two 32-LED segments, back to back, on the same clock and data. Pitch is 1000/144 mm (6.94 mm). Each segment is about 222 mm. The back side is a horizontal mirror, so text reads backwards there. Keep the split off the shared clock and data lines short. Full white is 64 × 60 mA ≈ 3.84 A. |
| 1 | SN74AHCT125, 14-pin (DIP-14 for the bench, SOIC-14 acceptable) | Quad AHCT buffer. Channel 1 for APA102 data, channel 2 for clock; channels 3 and 4 spare. Replaces 2× SN74AHCT1G125 (SOT-23-5), which is unavailable. |
| 1 | 0.1 µF ceramic | Decoupling, across the SN74AHCT125 VCC (pin 14) and GND (pin 7), close to the chip. |
| 1 | microSD card, FAT32 | Teensy 4.1 built-in slot. Images and pattern presets. |
| 1 | microSD male-to-female flex ribbon extension, 15 cm or shorter | Lets you swap the card without opening the handle. Keep the ribbon about 15 cm or shorter; the Teensy 4.1 built-in slot runs 4-bit SDIO at high speed and long flex cables can cause read errors. If reads fail, lower the SD clock in firmware. Mount the female end where it is reachable on the handle. [Pimoroni 15 cm](https://shop.pimoroni.com/en-us/products/microsd-extension-cable) or [Amazon cablecc 10 cm](https://www.amazon.com/dp/B07QXPG8HG). |
| 1 | Panel-mount USB-C female to micro-USB male cable, about 30 cm | Flashes the Teensy 4.1 through the handle wall. It has to be a data cable, not charge-only. Mount the USB-C socket in the handle wall, plug the micro-USB end into the Teensy USB port, and strain-relieve the cable inside the handle because the poi spins. [Adafruit 4056](https://www.adafruit.com/product/4056) is 30 cm and lists 28 AWG data wires. That socket has no PD resistors, so a host that requires them may not enumerate. The same cable is [DigiKey 1528-4056-ND](https://www.digikey.com/en/products/detail/adafruit-industries-llc/4056/9997694), 300 mm, listed for data transfer at 480 Mbps. |
| 2 | 1000 µF electrolytic, 10 V or higher, low ESR | One across 5 V at the buck output, one at the strip power inlet. |
| 1 | Pololu D24V50F5 | 5 V, 5 A buck. Input from the 3S pack (about 9–12.6 V). There is no Pololu D24V25F5S; do not search for that number. |
| 1 | INA219 breakout, 0.1 Ω shunt (R100), address 0x40 | Pack voltage and current. Mount on the **handle side** of the XT60 so it stays with the poi when the pack is swapped. Teensy SDA pin 18, SCL pin 19. The firmware reads it. A different shunt value needs a calibration change. Power VCC from **3.3 V** when the GY-521 shares the bus. |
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

## Level shifter wiring (each poi)

One SN74AHCT125 quad buffer (14-pin DIP or SOIC). It is the quad version of the same AHCT family as the SN74AHCT1G125, so it has the same 5 V TTL-level inputs and the same speed. TI 14-pin pinout; confirm pin 1 on the datasheet that ships with the parts you bought:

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

The OE pins are active-low: OE low turns that channel's output on. Channels 3 and 4 are unused. Tying their inputs to GND and their OE pins to VCC keeps their outputs off and their inputs from floating. A spare channel can later buffer another 3.3 V → 5 V signal if one is needed; move that channel's OE to GND and its A to the new signal.

Do not substitute a 74HCT125 unless AHCT is unavailable, and do not use a TXS0108-style bidirectional shifter for the APA102 clock and data at high SPI clocks.

PCB: the PCB design is on hold. When PCB work resumes, the level-shifter footprint changes from two SOT-23-5 parts to one 14-pin quad (DIP-14 or SOIC-14) with the pinout above.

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

No 3S BMS in this build. The pack is balance-charged, then unplugged and flown. The firmware warns (brightness cap at 10.5 V, blink at 9.6 V). If the pack stays under 9.0 V for about 3 seconds it drives Teensy pin 2 low into the D24V50F5 EN pin and latches the regulator off until a power cycle. Wire EN as described in [WIRING.md](WIRING.md). Do not add a pull-down on EN. The operator still owns charging and the 10 A switch.

## Fallback only

If a buffer is not available, LED 0 can be left dark and used as a sacrificial level-shift pixel. Set sacrificial LEDs to 1 in the web UI. That is not the default and not the plan for this pair.
