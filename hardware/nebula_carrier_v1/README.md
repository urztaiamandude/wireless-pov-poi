# Nebula POI carrier board v1

**Status:** planned first prototype after breadboard debugging (Jordan, Dec 16, 2026). The breadboard build in [docs/BREADBOARD_WIRING.md](../../docs/BREADBOARD_WIRING.md) stays the wiring for the breadboard stage. Pair-level parts and the carrier notes are in [docs/HARDWARE_BOM.md](../../docs/HARDWARE_BOM.md) and [docs/WIRING.md](../../docs/WIRING.md).

> **Firmware note:** the Teensy firmware has a compile-time board mode for the cutoff on pin 2. Build this board with `pio run -e teensy41_carrier` (`POI_BOARD_CARRIER_V1`) when the strips are APA102, or `pio run -e teensy41_sk9822_carrier` when they are SK9822. Pin 2 is an output driven LOW at boot, and at cutoff it goes HIGH to latch the buck off. The breadboard builds, `pio run -e teensy41` and `pio run -e teensy41_sk9822`, start pin 2 high-Z and drive it LOW at cutoff. A breadboard build on this board never cuts the buck off, because the latch needs pin 2 HIGH. Do not flash a carrier build on a breadboard wired pin 2 straight to EN, where driving pin 2 HIGH would put 3.3 V on a node pulled up to pack voltage.

A 50 x 90 mm two-layer board that holds one poi's electronics: the Teensy 4.1 and ESP32-S3-DevKitC-1 plug into female headers, and the buffer, INA219 battery monitor, I2C pull-ups, EN latch and GY-521 gyro are soldered to it. The buck regulator, XT60, switch and LED strips connect by wire.

![assembly](render/assembly.png)

## Assumptions (questions left open)

- **Mounting:** both microcontroller boards are socketed in standard 8.5 mm female headers, side by side, USB ends toward the bottom edge.
- **What's on the board:** buffer, INA219 and its sense resistor, the latch and the GY-521. The buck stays a wired module, because Pololu's dimension drawing does not label its pin order and a footprint built on a guess could put pack voltage on the wrong pin.
- **LED power:** the strips take 5 V and GND straight from the buck output, as [docs/BREADBOARD_WIRING.md](../../docs/BREADBOARD_WIRING.md) already says, so the carrier only carries data, clock and a GND reference to them.

## Connections

| Pad | Signal | Goes to |
|---|---|---|
| J3 BAT+ / BAT- | Pack + (after the 10 A switch) / pack - | XT60 via the switch |
| J4 BUCK IN | Pack + after the 0.1 ohm sense resistor | D24V50F5 VIN |
| J4 GND | Ground | D24V50F5 GND |
| J4 5V OUT | 5 V rail for the Teensy, ESP32 and buffer | D24V50F5 VOUT |
| J5 EN | Latch output | D24V50F5 EN (keep the module's own pull-up, no pull-down) |
| J1 row A: G / CK / DI | Strip A ground reference, clock, data | Strip A |
| J1 row B: G / CK / DI | Strip B ground reference, clock, data | Strip B |
| J6 3V3 / G / MIC | Optional MAX9814 | Module VDD / GND / OUT |

Strip power: 18 AWG from the buck VOUT/GND terminals to each strip, with a 1000 uF capacitor at the buck output and at the strip inlet. 
`netlist.csv` lists every pad on every net with its pin function.

## Must-do before power

1. **Teensy VIN/VUSB.** PJRC: VIN and VUSB are joined, so don't power VIN while USB is plugged in unless you cut the pads that join them on the Teensy's underside. On this board the Teensy is always powered from VIN, so either cut those pads or never plug in USB with the pack switched on.
2. **ESP32 USB.** Espressif lists USB, the 5V pin and the 3V3 pin as mutually exclusive power options. Don't plug the ESP32's USB in while the pack is on.
3. **GY-521 pin order.** The footprint uses the order printed on common GY-521 boards: VCC, GND, SCL, SDA, XDA, XCL, AD0, INT. Check your module's silkscreen matches before soldering it. Mount it flat, chip side up, with its body inside the outline (toward the right). Put Kapton tape under it.
4. **Gyro axis.** The firmware reads the gyro's Z axis (`GYRO_SPIN_AXIS`), which points out of this board. Mount the carrier parallel to the plane the poi spins in, or change that constant.

## Firmware change for the on-board latch

Same as latch board v1, and what `teensy41_carrier` (APA102) and `teensy41_sk9822_carrier` (SK9822) do. Pin 2 starts as an output driven LOW and goes HIGH to latch the buck off. Never drive it HIGH in the self-test. After a cutoff, switch the pack off for about 5 s to reset.

## Build order

1. SMD parts: U3, U4, R8, then the 0805/1206 passives and the latch (Q1, Q2, R1-R5, C5, C6).
2. GY-521 with its own header, flat under the ESP32 position.
3. Female headers for the Teensy (2 x 24) and ESP32 (2 x 22). Plug the modules in while soldering so the headers stay straight.
4. J1 and J6 headers. Wires into J3/J4/J5 from the **bottom side** so they clear the USB plugs.
5. Bench check before the modules go in:
   - Measure resistance from 5V OUT to GND; it should not be a short.
   - Feed 5 V from a current-limited bench supply into J4 5V OUT and GND.
   - Then fit the modules and run the firmware `selftest`.

Height for the enclosure (estimate): the modules sit on 8.5 mm headers, so their tops are about 13-15 mm above the carrier's top surface. Leave room for the USB plugs and the microSD extension at the ends.

## Checks done

- KiCad DRC: 0 unconnected pads, no clearance or short errors. The remaining items are missing-library notices (the board is generated by a script) and silkscreen outline lines overlapping.
- Netlist checked against the firmware `#define`s and datasheet pin names, using pin names taken from the published Teensy and Espressif KiCad libraries, not from this design's own files. The UART crosses correctly: Teensy TX1 goes to ESP32 GPIO16, and ESP32 GPIO17 to Teensy RX1.
- Gerbers re-read in gerbv. The bottom layer is a near-solid GND plane. There is no copper under the ESP32 antenna.
- The traces were routed by a small script-based router. They are electrically checked, not hand-polished.

## Files

`nebula_carrier.kicad_pcb` (KiCad 7+), `nebula_carrier_gerbers.zip`, `BOM.csv`, `netlist.csv`, `render/`, and the scripts that generate the board: `design.py` (parts and nets), `place.py`, `modfp.py`, `router.py`, `build.py`.

The gerbers are inside `nebula_carrier_gerbers.zip` (send that zip to the fab); the loose gerber files are not committed separately. `placed.kicad_pro` and `placed.kicad_prl` were intermediate placement files and are not kept. The generator scripts still hold the absolute paths of the machine that made the board (`/home/claude/...`, `/usr/share/kicad/footprints/`), and `modfp.py` reads the published Teensy and Espressif footprint libraries, so regenerating needs those paths adjusted.
