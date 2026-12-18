# Wiring Diagram

Current build: one SN74AHCT125 quad buffer per poi, two 32-LED clocked strips (144/m, 5050) on the same data and clock, sacrificial count defaults to 0. APA102 is the default firmware (`pio run -e teensy41`). SK9822 uses the same DI and CI pins (`pio run -e teensy41_sk9822` on this breadboard wiring, `pio run -e teensy41_sk9822_carrier` when the strips are on the carrier). The breadboard stage uses 2 of the 4 channels (one for data and one for clock, each split to both strips). The [carrier v1](#carrier-v1), the planned first prototype after breadboard debugging, uses all 4 channels, one data and one clock driver per strip. Power and parts: [HARDWARE_BOM.md](HARDWARE_BOM.md). The [repository README](../README.md) wins if this page drifts.

## ESP32 Variant Compatibility

**📌 This wiring guide works for ALL ESP32 variants:**
- ✅ **ESP32-WROOM-32** (original ESP32, 4MB flash)
- ✅ **ESP32-DevKitC** (most common development board)
- ✅ **ESP32-S3** (newer variant, 16MB flash recommended)

**All use the same GPIO pins (16/17) - no wiring changes needed between variants!**

**✅ Boot Mode Safety Confirmed:**
- GPIO16 and GPIO17 do **NOT** interfere with boot mode
- Boot mode uses separate pins: GPIO0 (BOOT button) and GPIO46 (strapping)
- Your board will power on and boot normally with these connections
- These pins were specifically chosen to avoid boot issues

See [ESP32-S3 Compatibility Guide](ESP32_S3_COMPATIBILITY.md) for the module comparison and [HARDWARE_BOM.md](HARDWARE_BOM.md) for the parts to buy. There is no separate purchase guide.

## Complete System Wiring

```
┌─────────────────────────────────────────────────────────────────┐
│                        NEBULA POI                                │
└─────────────────────────────────────────────────────────────────┘

┌──────────────────┐
│  POWER           │
│  Bench: 5V 4A    │
│  or D24V50F5     │
└────┬────┬────────┘
     │    │
     │    └──────────────────────────┐
     │                               │
     │                               │
┌────▼──────────────┐         ┌─────▼──────────────┐
│   TEENSY 4.1      │         │  TWO APA102 STRIPS │
│                   │         │  32 LEDs each,     │
│  Pin 11 (MOSI) ──┼─►[AHCT]►│  DI tied together  │
│  Pin 13 (SCK)  ──┼─►[AHCT]►│  CI tied together  │
│  GND ────────────┼────────►│ GND                │
│  VIN (5V) ───────┤         │ 5V ◄────[from PSU] │
│                   │         └────────────────────┘
│  Pin 1 (TX1) ────┼──┐
│  Pin 0 (RX1) ◄───┼──┼─┐
│                   │  │ │      ┌──────────────────┐
│  Pin A0/14 ◄─────┼──┼─┼─────►│  MAX9814 (Opt.)  │
│  3.3V ───────────┼──┼─┼─────►│  Microphone      │
│  GND ────────────┼──┼─┼─────►│  For Audio       │
└───────────────────┘  │ │      └──────────────────┘
                       │ │
                       │ │
┌──────────────────┐   │ │
│   ESP32 / S3     │   │ │
│   (All Variants) │   │ │
│   DevKit/WROOM   │   │ │
│                  │   │ │
│  GPIO17 (TX2) ───┼───┘ │
│  GPIO16 (RX2) ───┼─────┘
│  GND ────────────┤
│  5V (VIN/USB) ───┤
│                  │
└──────────────────┘
        │
        │ WiFi AP
        │ SSID: POV-POI-WiFi
        │ Pass: povpoi123
        │
        ▼
┌──────────────────┐
│  YOUR DEVICE     │
│  (Phone/Laptop)  │
│  Browser:        │
│  192.168.4.1     │
└──────────────────┘
```

**Note**: All ESP32 variants (WROOM-32, DevKitC, ESP32-S3) use the same GPIO pins (16/17) - no wiring changes needed!  
See [ESP32-S3 Compatibility Guide](ESP32_S3_COMPATIBILITY.md) for detailed variant comparison.

## Pin Connections Table

### Teensy 4.1 Pin Assignments

| Teensy Pin | Function | Connects To | Notes |
|------------|----------|-------------|-------|
| Pin 2 | D24V50F5 EN | Buck EN (breadboard). Carrier v1: on-board EN latch input | Breadboard mode (default): high-Z at boot (`INPUT_DISABLE`), driven low to latch the regulator off. See the EN note below. Carrier mode (`teensy41_carrier`): output low at boot, driven high at cutoff. On the [carrier v1](#carrier-v1-en-latch) the latch turns off when pin 2 goes high |
| Pin 11 | SPI MOSI (Data) | SN74AHCT125 1A (pin 2) | Breadboard: 1Y (pin 3) goes to both strips' DI. Carrier v1: also 3A (pin 9); 1Y to strip A DI, 3Y to strip B DI |
| Pin 13 | SPI SCK (Clock) | SN74AHCT125 2A (pin 5) | Breadboard: 2Y (pin 6) goes to both strips' CI. Carrier v1: also 4A (pin 12); 2Y to strip A CI, 4Y to strip B CI |
| Pin 0 | UART RX1 | ESP32 GPIO17 (TX2) | Serial receive from ESP32 |
| Pin 1 | UART TX1 | ESP32 GPIO16 (RX2) | Serial transmit to ESP32 |
| Pin A0 (pin 14) | Analog Input | MAX9814 OUT (optional) | Audio input for music-reactive patterns |
| Pin 18 | I2C0 SDA | INA219 SDA and GY-521 SDA | Shared bus. INA219 address 0x40, GY-521 address 0x68 |
| Pin 19 | I2C0 SCL | INA219 SCL and GY-521 SCL | Shared bus. One transaction per `loop()` pass per chip |
| 3.3V | Power Output | GY-521 VCC, and MAX9814 VCC (optional) | Gyro and microphone. Do not power the GY-521 from 5 V |
| GND | Ground | Common Ground | Shared with ESP32 and LEDs |
| VIN | Power Input | 5V Power Supply | 5V input (or USB power) |

### ESP32 / ESP32-S3 Pin Assignments

**Compatible ESP32 Variants**: This wiring works for ALL ESP32 variants including:
- **ESP32-WROOM-32** (original ESP32, 4MB flash typical)
- **ESP32-DevKitC** (most common development board)
- **ESP32-S3** (newer, 16MB flash + 8MB PSRAM recommended)

All variants use the same GPIO pins - **no wiring changes needed between variants!**

**⚠️ Boot Mode Safety**: GPIO16 and GPIO17 are **safe** to use - they do NOT interfere with boot mode pins (GPIO0, GPIO46). Your board will boot normally with these connections.

| ESP32/S3 Pin | Function | Connects To | Notes |
|--------------|----------|-------------|-------|
| GPIO 16 | UART2 RX | Teensy Pin 1 (TX1) | Serial receive from Teensy, **Boot-safe ✅** |
| GPIO 17 | UART2 TX | Teensy Pin 0 (RX1) | Serial transmit to Teensy, **Boot-safe ✅** |
| GND | Ground | Common Ground | Shared with Teensy and power |
| VIN/5V | Power Input | 5V Power Supply | 5V input or USB power |

### LED strip connections (APA102 or SK9822)

SK9822 uses this same connector. The firmware clock is the only difference, and it is a build flag, not a wiring change.

| Strip pin | Function | Connects To | Notes |
|------------|----------|-------------|-------|
| DI (Data In) | Data Signal | Teensy Pin 11, both strips | Short split after the data buffer. Same 32 frames on both strips |
| CI (Clock In) | Clock Signal | Teensy Pin 13, both strips | Short split after the clock buffer. Do not run a long stub to the second strip |
| 5V | Power | 5V Power Supply | Direct from power supply. Both strips. Full white is about 3.84 A |
| GND | Ground | Common Ground | Shared ground |

## Detailed Connection Instructions

### Step 1: Power Supply Setup

1. **Select Appropriate Power Supply**
   - Bring-up: 5 V regulated, 4 A
   - Portable: 3S LiPo into a Pololu D24V50F5 (see [HARDWARE_BOM.md](HARDWARE_BOM.md))
   - Two strips, 64 LEDs at brightness 255, full white: ~3.84 A, plus Teensy and ESP32-S3. The firmware stops at brightness 199, about 3.0 A of LEDs. The 4 A bench supply covers that. The D24V50F5 is 5 A. The INA219 reads to about 3.2 A.
   
2. **Power Distribution**
   - Connect power supply GND to common ground rail
   - Connect power supply 5V to power rail
   - Add 1000µF capacitor across power lines near LED strip

### Step 2: Teensy 4.1 Connections

1. **LED Control Pins**
   ```
   Teensy Pin 11 → SN74AHCT125 1A (pin 2) → 1Y (pin 3) → both strips' DI
   Teensy Pin 13 → SN74AHCT125 2A (pin 5) → 2Y (pin 6) → both strips' CI
   ```
   - One quad buffer: VCC (pin 14) = 5 V with a 0.1 µF cap to GND (pin 7), 1OE and 2OE = GND, GND common. Unused channels: 3A and 4A to GND, 3OE and 4OE to 5 V. Full 14-pin pinout is in [HARDWARE_BOM.md](HARDWARE_BOM.md). Confirm pin 1 on your datasheet.
   - Keep the 3.3 V side and the 5 V side short
   - Firmware clocks 32 LEDs. Both strips show that frame. Sacrificial-LED count defaults to 0 and stays configurable.
   - Mount the strips back to back. The back side is a horizontal mirror, so text reads backwards. A separate data pin would be required to send the back strip a different frame.

2. **Serial Communication to ESP32**
   ```
   Teensy TX1 (Pin 1) → ESP32 RX2 (GPIO 16)
   Teensy RX1 (Pin 0) → ESP32 TX2 (GPIO 17)
   ```
   - Cross-connection: TX→RX, RX→TX
   - Both devices operate at 3.3V logic level (compatible)

3. **Power**
   ```
   Teensy VIN → 5V Power Supply (+)
   Teensy GND → Power Supply Ground (-)
   ```
   - Alternatively: Power via USB (testing only)

### Step 3: ESP32 or ESP32-S3 Connections

**Note**: All ESP32 variants (WROOM-32, DevKitC, ESP32-S3) use the same GPIO pins (16/17) - no wiring changes needed!

1. **Serial Communication to Teensy**
   ```
   ESP32/S3 RX2 (GPIO 16) → Teensy TX1 (Pin 1)
   ESP32/S3 TX2 (GPIO 17) → Teensy RX1 (Pin 0)
   ```

2. **Power**
   ```
   ESP32/S3 VIN → 5V Power Supply (+)
   ESP32/S3 GND → Power Supply Ground (-)
   ```
   - Alternatively: Power via USB (development/testing)

#### ESP32-S3 UART Wiring

The firmware fixes these pins (`SERIAL_RX_PIN 16`, `SERIAL_TX_PIN 17`). There is no alternate GPIO 18 wiring.

```
Teensy TX1 (Pin 1) → ESP32-S3 GPIO 16 (RX)
Teensy RX1 (Pin 0) ← ESP32-S3 GPIO 17 (TX)
Common GND         → ESP32-S3 GND
```

**UART Configuration:**
- Baud rate: 115200
- Format: 8N1 (8 data bits, no parity, 1 stop bit)
- Logic level: 3.3V (compatible with Teensy 4.1)

**Important Notes:**
- **✅ Boot Mode Safety**: GPIO16 and GPIO17 are **safe** - they do NOT interfere with boot mode
  - Boot mode pins on ESP32-S3: GPIO0 (BOOT button) and GPIO46 (strapping pin)
  - GPIO16/17 can be freely used for serial communication without boot issues
  - Your board will power on and boot normally with these connections
- **⚠️ Avoid boot-strap pins**: Do NOT use GPIO0 or GPIO46 for project connections (reserved for boot mode selection)
- **USB connections**: 
  - Main USB-C CDC port: For flashing firmware and serial monitoring (no adapter needed)
  - CH340K UART port (if present): Optional, only needed for extra console/sniffing
  - Normal operation requires NO USB-to-UART adapter
- **Common ground**: Always connect GND between Teensy and ESP32-S3

### Step 4: APA102 LED Strip

1. **Signal Connections**
   ```
   Both strips' DI ← SN74AHCT125 1Y ← Teensy Pin 11 (MOSI)
   Both strips' CI ← SN74AHCT125 2Y ← Teensy Pin 13 (SCK)
   ```
   - One quad buffer, two channels used on the breadboard (all four on the carrier v1, see [Carrier v1](#carrier-v1)), VCC at 5 V, those channels' OE at GND, shifts 3.3 V to 5 V
   - Keep the wires from each Y pin to the two strips short
   - All 32 indexes (0-31) are display pixels. The second strip repeats them, mirrored when viewed from the back
   - A MOSFET shifter plus a dark sacrificial LED is a fallback only. Set sacrificial count to 1 in the web UI if you build that instead.

2. **Power Connections**
   ```
   APA102 5V → Power Supply (+) [DIRECT CONNECTION]
   APA102 GND → Power Supply (-) [DIRECT CONNECTION]
   ```
   - **Important:** Connect LED power directly to supply
   - Do NOT power LEDs through Teensy
   - Use adequate wire gauge (22 AWG or thicker)

3. **Power Distribution**
   - For longer strips, consider power injection at both ends
   - Add capacitor (1000µF) near LED strip power input

## Ground Connection Diagram

**CRITICAL: All grounds must be connected together!**

```
Power Supply GND ──┬── Teensy GND
                   ├── ESP32/ESP32-S3 GND
                   └── LED Strip GND
```

## Optional Components

### Audio Input for Music Reactive Patterns

For music-reactive pattern modes (VU Meter, Pulse, Audio Rainbow, Center Burst, Audio Sparkle), you'll need to add a microphone module:

**Recommended Hardware: MAX9814 Microphone Module**

The MAX9814 is an ideal choice because it:
- Provides automatic gain control (AGC)
- Outputs 3.3V compatible analog signal
- Has built-in amplification (40-60dB gain)
- Low noise floor
- Frequency response: 20Hz - 20kHz

#### MAX9814 Module Pin Identification

The MAX9814 breakout module has **5 pins**. With the microphone capsule facing **up**, the pins run **left to right** in this order:

```
┌─────────────────────────────────────────────────────────┐
│  MAX9814 MODULE  (microphone capsule facing UP)         │
│                                                         │
│  ← LEFT                                      RIGHT →   │
│                                                         │
│  AR   ●  ─────────────► (1) Attack/Release control     │
│  OUT  ●  ─────────────► (2) Audio signal output        │
│  GAIN ●  ─────────────► (3) Gain select                │
│  VCC  ●  ─────────────► (4) Power input                │
│  GND  ●  ─────────────► (5) Ground                     │
│                                                         │
└─────────────────────────────────────────────────────────┘
```

> **Note:** Some modules (especially from AliExpress) use hard-to-read silkscreen. If any label is unclear, the pin order from left to right (mic facing up) is always: **AR → OUT → GAIN → VCC → GND**.

#### Wiring Diagram

```
┌──────────────────┐
│  MAX9814         │
│  Microphone      │
│                  │
│  AR   ───────────┼──── see AR table below
│  OUT  ───────────┼──── Teensy Pin A0 / pin 14 (analog audio input)
│  GAIN ───────────┼──── see gain table below
│  VCC  ───────────┼──── Teensy 3.3V  (⚠️ Use 3.3V, NOT 5V!)
│  GND  ───────────┼──── GND          (common ground with Teensy)
└──────────────────┘
```

#### Pin-by-Pin Connection Table

| Pin # | Module Pin | Full Name | Connects To | Notes |
|-------|------------|-----------|-------------|-------|
| 1 | **AR** | Attack/Release | See AR table ↓ | Controls AGC response timing |
| 2 | **OUT** | Audio Output | Teensy **Pin A0** (pin 14) | Analog signal (0–3.3V). This is the one wire that carries the audio |
| 3 | **GAIN** | Gain Select | See gain table ↓ | Sets microphone amplification level |
| 4 | **VCC** | Power Supply | Teensy **3.3V** pin | ⚠️ **3.3V only** — do NOT connect to 5V |
| 5 | **GND** | Ground | Common Ground rail | Shared with Teensy GND |

#### GAIN Pin Options

| GAIN connection | Resulting gain | When to use |
|-----------------|---------------|-------------|
| Leave **floating** (unconnected) | **60 dB** (default, highest) | Best for quiet environments |
| Connect to **GND** | **50 dB** | Medium-noise environments |
| Connect to **VCC** (3.3V) | **40 dB** | Loud environments (concerts, speakers nearby) |

**Recommendation:** Start with GAIN floating (60 dB). If the audio patterns are too sensitive or always maxed out, connect GAIN to GND (50 dB).

#### AR (Attack/Release) Pin Options

The AR pin controls how fast the automatic gain control (AGC) responds to changes in volume.

| AR connection | Effect | When to use |
|---------------|--------|-------------|
| Leave **floating** (unconnected) | Default AGC timing (~10 ms attack, ~500 ms release) | **Recommended for most uses** |
| Capacitor (e.g. 1 µF) to **GND** | Slower AGC response | Smooth, gradual adjustments to volume changes |
| Short to **GND** | Fastest AGC response | Very dynamic sounds, rapid beats |

**Recommendation:** Leave AR **unconnected** (floating). This gives the default AGC timing which works well for music-reactive patterns.

#### Recommended Wiring (Quick-Start)

```
MAX9814 AR   ──  (leave unconnected for default AGC)
MAX9814 OUT  ──► Teensy A0 (pin 14)
MAX9814 GAIN ──  (leave unconnected for 60 dB default)
MAX9814 VCC  ──► Teensy 3.3V
MAX9814 GND  ──► Teensy GND
```

Only **3 wires are required**: OUT → A0 (pin 14), VCC → 3.3V, GND → GND.
AR and GAIN can both be left unconnected for a working default configuration.

**Alternative Microphone Options:**
- **Electret Microphone with Amplifier** - Cheaper but requires manual gain tuning
- **MEMS Microphone (I2S)** - Digital option, requires code changes
- **Sparkfun Sound Detector** - Similar to MAX9814, also works well

**Configuration Notes:**
1. Position microphone to face sound source
2. Avoid placing near spinning components (mechanical noise)
3. Calibrate sensitivity using the GAIN pin if patterns are too sensitive or not sensitive enough
4. The analog input range is 0–3.3V (Teensy ADC reads 0–1023)
5. Audio patterns sample at high frequency (~1 kHz) for responsiveness

**Purchasing:**
- Adafruit: MAX9814 Microphone Amplifier Module
- Amazon/AliExpress: "MAX9814 microphone module"
- SparkFun: Sound Detector module

### Logic Level Shifter
If you experience signal issues:
```
Teensy 3.3V ──┬── Shifter LV
              └── (3.3V side)

Power 5V ─────┬── Shifter HV
              └── (5V side)

Teensy Pin 11 ─── Shifter LV1 ~~> HV1 ─── LED DI
Teensy Pin 13 ─── Shifter LV2 ~~> HV2 ─── LED CI
```

### Capacitor Placement
```
LED Strip Power Input:
   5V ──┬─── [1000µF] ───┬─── GND
        │                 │
        └────── LED ──────┘
```

### INA219 (pack voltage and current)

The module stays in the handle, on the battery side of the buck:

```
Pack + → 10 A switch → INA219 Vin+ → shunt → Vin- → D24V50F5 VIN
INA219 SDA → Teensy pin 18
INA219 SCL → Teensy pin 19
INA219 GND → common ground
INA219 VCC → 3.3 V or 5 V, whichever the module silkscreen allows
```

Address 0x40 (A0 and A1 open). The firmware assumes the shunt is 0.1 Ω (R100) and calibrates for about 3.2 A full scale. It reports the reading on `GET /api/battery`. Under about 6 V on the shunt (bench supply on the 5 V rail, or an empty XT60) the warning and the cutoff stay off.

Power the INA219 from **3.3 V** when the GY-521 is on these same pins. A 5 V VCC on the INA219 pulls SDA and SCL up to 5 V through the module resistors. The Teensy 4.1 and the MPU-6050 are not 5 V tolerant.

### GY-521 (MPU-6050 spin rate)

The breakout shares I2C0 with the INA219. Mount the PCB parallel to the plane the LED strip sweeps, so the silkscreen Z axis points along the handle axle. That is `GYRO_SPIN_AXIS` (Z, index 2). X is 0 and Y is 1 if a later board stands the chip on edge; change the constant and reflash. The web UI shows the axis and does not write it.

```
GY-521 VCC → Teensy 3.3 V
GY-521 GND → common ground
GY-521 SDA → Teensy pin 18 (same net as INA219 SDA)
GY-521 SCL → Teensy pin 19 (same net as INA219 SCL)
GY-521 AD0 → GND   (address 0x68; AD0 high would be 0x69)
```

Leave XDA, XCL, and INT open. The sketch programs the gyro for ±2000 deg/s, a 42 Hz digital low-pass, and a 100 Hz sample rate, then smooths in software. `GET /api/spin` is rev/s and RPM. Image columns follow that rate when speed sync is on and the spin is at least the minimum (default 180 deg/s). Each column keeps a fixed angle and the picture tiles around the circle. Auto pitch uses the spin radius (default 60 cm) and the 144 LEDs/m pitch, which is 0.66 degrees per column. Otherwise the frame-rate delay is unchanged. A missing chip is not a fault: WHO_AM_I must read 0x68, and anything else stays on the fixed delay.

### D24V50F5 EN (low-voltage cutoff)

The Pololu D24V50F5 leaves EN pulled up to the reverse-protected input (the pack, up to about 12.6 V) with a 100 kΩ resistor on the board. EN is enabled when it is left open. The regulator turns off when EN is below about 0.6 V.

```
Teensy pin 2 ──────── D24V50F5 EN
```

Do not add another pull-up or a pull-down. The onboard 100 kΩ is the pull-up, and a pull-down fights it and can hold the regulator off while the Teensy is in reset. Do not drive pin 2 high. EN sits at pack voltage, and a Teensy 4.1 pin is not 5 V tolerant. The sketch starts the pin as `INPUT_DISABLE` (high-Z, keeper off). The 100 kΩ then holds EN on, and the Teensy ESD diode clamps the pin near 3.6 V with about 0.1 mA through that resistor.

If the pack stays under the cutoff (default 9.0 V) for about 3 seconds, the sketch blanks the LEDs, sends one UART notice, then `pinMode(OUTPUT)` and `digitalWrite(LOW)` on pin 2. That state latches until the pack is unplugged or the power switch cycles. Voltage rebound does not turn the regulator back on. Both the Teensy and the ESP32 are on the 5 V rail, so the web UI dies with the buck. The pending flag during the 3 second window is the notice the UI can still show.

An optional extra isolation step, not the default build: remove the Pololu "01D" pull-up and switch EN with an NPN or NMOS so the Teensy pin never sees pack voltage. The default wire is the direct connection above. Pin 2 is free of the ESP32 UART (0 and 1), the APA102 data and clock (11 and 13), SPI MISO (12), the microphone (A0 / pin 14), and I2C (18 and 19). The SD socket uses the back pads, not pin 2.

## Carrier v1

The [Nebula POI carrier board v1](../hardware/nebula_carrier_v1/README.md) is the planned first prototype after breadboard debugging. The tables above describe the breadboard stage unless noted. On the carrier the Teensy 4.1 and ESP32-S3-DevKitC-1 plug into sockets, and the buffer, INA219, shunt, I2C pull-ups, EN latch and GY-521 are soldered on, so only the pads below are wired by hand. Pin functions for every pad are in [netlist.csv](../hardware/nebula_carrier_v1/netlist.csv).

![Carrier assembly](../hardware/nebula_carrier_v1/render/assembly.png)

### Buffer: all four channels

| SN74AHCT125 pin | Net | Goes to |
|---|---|---|
| 2 (1A) and 9 (3A) | Teensy pin 11 | APA102 data |
| 5 (2A) and 12 (4A) | Teensy pin 13 | APA102 clock |
| 3 (1Y) | DA | Strip A DI |
| 6 (2Y) | CA | Strip A CI |
| 8 (3Y) | DB | Strip B DI |
| 11 (4Y) | CB | Strip B CI |
| 1, 4, 10, 13 (all OE) | GND | All four channels enabled |
| 14 (VCC) | +5V | 100 nF C1 to GND |

Strip A and strip B connect at J1 (row A and row B: G / CK / DI). Each strip has its own data and clock driver, so there is no split after the outputs. Both strips still get the same data and clock.

### Carrier v1 EN latch

The carrier puts a two-transistor latch between Teensy pin 2 and the D24V50F5 EN pin (J5). Pin 2 reaches Q1's base through 47 kΩ, so pin 2 never sees pack voltage. Schematic: [latch_schematic.png](../hardware/nebula_carrier_v1/render/latch_schematic.png).

- Pin 2 LOW, or high-Z with the 100 kΩ base pull-down, keeps Q1 off and the buck on.
- Pin 2 **HIGH** turns Q1 on, pulls EN below about 0.6 V, and Q2 holds Q1 on. The buck stays off.
- After a cutoff, switch the pack off for about **5 s** to reset the latch.
- Keep the D24V50F5's own pull-up on EN. Do not add a pull-down.

**Firmware board mode:** the Teensy sketch selects the pin 2 behavior at compile time in `firmware/teensy_firmware/BuckBoardMode.h`. The default, `POI_BOARD_BREADBOARD` (`pio run -e teensy41`, or `pio run -e teensy41_sk9822` for SK9822 strips), leaves pin 2 high-Z at boot and drives it **LOW** at cutoff. Carrier mode, `POI_BOARD_CARRIER_V1` (`pio run -e teensy41_carrier` for APA102, `pio run -e teensy41_sk9822_carrier` for SK9822), drives pin 2 LOW at boot and **HIGH** at cutoff. A breadboard build on the carrier never turns the buck off. Do not flash a carrier build on a breadboard wired pin 2 straight to EN, because driving pin 2 HIGH there puts 3.3 V on a node pulled up to pack voltage. Defining both board modes fails the build. The chipset flag does not change pin 2. The self-test never drives pin 2 in either mode.

### Build and safety notes

1. **Teensy VIN/VUSB.** The carrier always powers the Teensy from VIN. Cut the VIN–VUSB pads on the Teensy's underside, or never plug USB into the Teensy while the pack is on.
2. **ESP32 USB.** Do not plug the ESP32's USB in while the pack is on.
3. **GY-521 pin order.** The footprint expects VCC, GND, SCL, SDA, XDA, XCL, AD0, INT. Check the module's silkscreen before soldering. Mount it flat, chip side up, with Kapton tape under it.
4. **Gyro axis.** The firmware reads the gyro Z axis (`GYRO_SPIN_AXIS` = 2), which points out of the carrier. Mount the carrier parallel to the plane the poi spins in.
5. Bench check before the modules go in: resistance from 5V OUT to GND must not be a short; feed 5 V from a current-limited supply into J4 5V OUT and GND; then fit the modules and run `selftest`.
6. Wires into J3, J4 and J5 go in from the bottom side so they clear the USB plugs.

The carrier uses the same GY-521 (MPU-6050) at 0x68, with AD0 to GND, and the same INA219 at 0x40 with a 0.1 Ω shunt, on Teensy pins 18 and 19, as the breadboard and the firmware.


### Current Measurement Points
For a meter check of the 5 V rail:
```
Power Supply (+) ───[Ammeter]─── 5V Rail
```

## Physical Assembly Considerations

### For Spinning POI

1. **Weight Distribution**
   - Mount Teensy and ESP32 together
   - Balance weight around rotation axis
   - Use counterweight if necessary

2. **Secure Mounting**
   - Use hot glue or mounting brackets
   - Ensure no loose wires
   - Protect components from impacts

3. **Wire Management**
   - Use flexible wires for spinning applications
   - Secure wires to prevent tangling
   - Consider strain relief at connection points

4. **Power Options for Portable**
   - USB power bank (5V output)
   - LiPo battery with 5V boost converter
   - 18650 cells (3.7V) with boost to 5V

## Testing Procedure

### Step-by-Step Testing

1. **Visual Inspection**
   - Check all connections
   - Verify no shorts between power and ground
   - Ensure proper polarity

2. **Power Test (No LEDs)**
   - Connect only Teensy and ESP32
   - Power on and check for:
     - Teensy LED indicators
     - ESP32 power LED
     - No smoke or overheating

3. **Serial Communication Test**
   - Upload firmware to both devices
   - Monitor serial outputs
   - Verify communication between devices

4. **LED Test (Low Brightness)**
   - Connect LED strip
   - Set brightness to 25% (64/255)
   - Test basic patterns
   - Monitor current draw

5. **Full System Test**
   - Gradually increase brightness
   - Test all patterns and modes
   - Connect via WiFi
   - Test web interface

## Troubleshooting Wiring Issues

| Symptom | Possible Cause | Solution |
|---------|---------------|----------|
| No LEDs light up | No power to LEDs | Check 5V connection to strip |
| | Wrong data/clock pins | Verify Pin 11 and 13 connections |
| | Level shifting issue | Try adding level shifter |
| Erratic LED behavior | Poor ground connection | Ensure common ground |
| | Signal interference | Shorten data wires, add capacitor |
| | Insufficient power | Upgrade power supply |
| ESP32 won't boot | Low voltage | Check power supply voltage |
| | Brown-out | Add bulk capacitor near ESP32 |
| No serial communication | Wrong RX/TX connections | Verify crossover (TX→RX) |
| | Baud rate mismatch | Confirm 115200 baud both sides |
| | Ground not shared | Connect grounds together |
| High current draw | LEDs at full brightness | Reduce brightness setting |
| | Short circuit | Check for crossed wires |
| Voltage drop | Wire too thin | Use thicker gauge wire |
| | Wire too long | Shorten power wire runs |

## Safety Checklist

- [ ] All connections verified before power on
- [ ] No exposed conductors (solder/cover all connections)
- [ ] Adequate power supply capacity
- [ ] Proper wire gauges used
- [ ] Capacitors installed at LED power input
- [ ] All grounds connected together
- [ ] No shorts between power and ground
- [ ] Components securely mounted
- [ ] Spinning assembly balanced
- [ ] Safe operating environment

## Wire Gauge Recommendations

| Connection | Distance | Wire Gauge |
|------------|----------|------------|
| Power Supply to LEDs | < 1 foot | 22 AWG |
| Power Supply to LEDs | 1-3 feet | 20 AWG |
| LED Data/Clock | < 6 inches | 24-26 AWG |
| Serial (TX/RX) | < 1 foot | 26-28 AWG |
| Ground connections | Any | Match power wire |

## Component Suppliers

Recommended sources for components:
- **Teensy 4.1**: PJRC.com
- **ESP32**: Adafruit, SparkFun, AliExpress
- **ESP32-S3 N16R8** ⭐ (Recommended): Adafruit, SparkFun, AliExpress, Amazon
- **APA102 LEDs**: Adafruit, BTF-Lighting, AliExpress
- **Power Supplies**: Mean Well, Amazon
- **Level Shifters**: Adafruit, SparkFun

---

**Note**: Always double-check connections before applying power. Test incrementally to identify issues early. When in doubt, measure voltages with a multimeter.
