# Hardware Specifications

**Complete hardware reference for Nebula POI system**

---

## Component Overview

### Main Controller: Teensy 4.1

**Specifications:**
- **MCU:** NXP i.MX RT1062 (ARM Cortex-M7)
- **Clock Speed:** 600 MHz
- **Flash:** 8 MB (onboard)
- **RAM:** 1024 KB
- **PSRAM:** **Required.** 2× 8 MB (16 MB) soldered to the Teensy 4.1. The firmware halts if PSRAM is missing. See [PSRAM_INSTALLATION.md](PSRAM_INSTALLATION.md).
- **USB:** Native USB 2.0 (480 Mbit/sec)
- **SD Card:** Built-in microSD card socket
- **GPIO:** 55 digital pins

**Why Teensy 4.1?**
- Fast enough for real-time POV rendering (600 MHz)
- Hardware SPI for APA102 control
- Sufficient RAM for frame buffers
- FastLED library support
- Built-in SD card for image storage

**Used Pins:**
- Pin 0 (RX1): Serial receive from ESP32
- Pin 1 (TX1): Serial transmit to ESP32  
- Pin 11: APA102 Data (MOSI)
- Pin 13: APA102 Clock (SCK)

---

## WiFi Module: ESP32-S3

### ESP32-S3 DevKitC-1 N16R8 (this build)

**Specifications:**
- **MCU:** Xtensa dual-core LX7
- **Clock Speed:** 240 MHz (per core)
- **Flash:** 16 MB
- **PSRAM:** 8 MB on the module. The sketch does not store images there. Images go to the Teensy.
- **WiFi:** 802.11 b/g/n (2.4 GHz)
- **Bluetooth:** BLE 5.0 (Nordic UART Service in the sketch)
- **USB:** Native USB (OTG)

**Pin Configuration:**
- GPIO 16 (Serial2 RX): Serial receive from Teensy TX1
- GPIO 17 (Serial2 TX): Serial transmit to Teensy RX1
- GPIO 18 is not used. Do not move the UART there. GPIO 43/44 are not the Teensy link.

The PlatformIO environment is `esp32s3` in `firmware/esp32_firmware`. An original ESP32 is not a second supported build. See [ESP32_S3_COMPATIBILITY.md](ESP32_S3_COMPATIBILITY.md).

---

## LED Strip: APA102 (SK9822 optional)

### Specification

**Type:** APA102 (Dotstar compatible), 144 LEDs/m, 5050. SK9822 is the same wiring and the same 32-frame clock-out, selected with `pio run -e teensy41_sk9822` (breadboard) or `pio run -e teensy41_sk9822_carrier` (carrier). APA102 remains the default (`pio run -e teensy41`).
- **Count:** two strips of 32 LEDs, back to back, shared data and clock
- **Display:** firmware clocks 32 LEDs (LED 0-31). The back strip repeats that frame and reads as a horizontal mirror
- **Level shifter:** one SN74AHCT125 quad buffer, VCC 5 V, used channels' OE to GND. Breadboard: 2 of 4 channels (data on Teensy pin 11, clock on pin 13), keep the split to the two strips short. Carrier v1: all 4 channels, one data and one clock driver per strip
- **Color order in the sketch:** `BGR`. Check a known red on first power-up.

**Electrical:**
- **Voltage:** 5V DC
- **Current per LED:** ~60mA @ full white
- **Total max current:** 64 × 60mA = 3.84A
- **Typical current:** ~2A (mixed colors, <50% brightness)

**Protocol:**
- **Type:** SPI-like (2-wire)
- **Clock:** Independent of data
- **Speed:** FastLED APA102 default is 6 MHz. The SK9822 build passes 12 MHz, FastLED's SK9822 default. 32 frames are 140 bytes either way, about 187 µs at 6 MHz and about 93 µs at 12 MHz
- **Timing:** A 0.66 degree column at 720 deg/s is about 917 µs, so the shift fits in the column

**Advantages over WS2812:**
- Clock signal = precise timing
- Less sensitive to voltage drop
- Higher refresh rates possible
- Better for POV applications

**Physical:**
- **Pitch:** 6.94mm per LED (144 LEDs/meter, 5050)
- **Total length:** 32 / 144 m ≈ 222 mm per strip. Two strips.
- **Width:** 10-12mm typical
- **IP rating:** IP30 (non-weatherproof) to IP67 (silicone coating)

---

## Optional: MAX9814 Microphone

**Purpose:** Music-reactive patterns (11-15)

**Specifications:**
- **Type:** Electret microphone with AGC
- **Gain:** Auto-adjusting (40-60dB)
- **Output:** Analog (0-3.3V)
- **Supply:** 2.7V - 5.5V
- **Frequency Response:** 20Hz - 20kHz

**Module Pin Layout (5 pins):**

With the microphone capsule facing **up**, pins run **left to right**: AR → OUT → GAIN → VCC → GND.

| Pin # | Name | Connects To | Notes |
|-------|------|-------------|-------|
| 1 | **AR** | Leave floating (recommended) | Attack/Release for AGC timing. Unconnected = default (~10 ms attack, ~500 ms release) |
| 2 | **OUT** | Teensy **Pin A0** (pin 14) | Analog audio signal output |
| 3 | **GAIN** | Leave floating (60 dB default) | Float = 60 dB, GND = 50 dB, VCC = 40 dB |
| 4 | **VCC** | Teensy **3.3V** | ⚠️ 3.3V only — never connect to 5V |
| 5 | **GND** | Common Ground | Shared ground rail |

**Minimum required connections (3 wires):**
```
MAX9814 OUT  →  Teensy A0 (pin 14)
MAX9814 VCC  →  Teensy 3.3V
MAX9814 GND  →  Teensy GND
```
AR and GAIN can both be left unconnected for a fully working default setup.

**Not Required If:**
- You only use basic patterns (0-10)
- Music-reactive patterns not needed

---

## Power Supply Requirements

### Minimum Configuration
- **Voltage:** 5V DC (±5%)
- **Current:** 2A minimum
- **Connector:** Barrel jack or USB-C (depending on build)

### Recommended Configuration
- **Voltage:** 5V DC
- **Current:** 3A (headroom for full brightness)
- **Type:** Regulated switching supply
- **Protection:** Over-current, short-circuit

### Current Budget

| Component | Idle | Typical | Max |
|-----------|------|---------|-----|
| Teensy 4.1 | 100mA | 150mA | 200mA |
| ESP32-S3 | 80mA | 150mA | 250mA |
| APA102 (32 LEDs) | 32mA | 500mA | 1920mA |
| **Total** | **212mA** | **800mA** | **2370mA** |

**Recommendations:**
- **Development:** USB power (500mA) OK for low brightness
- **Testing:** 2A supply minimum
- **Production:** 3A supply for full brightness headroom

---

## Wiring Specifications

### Serial Communication (Teensy ↔ ESP32)

**Protocol:** UART
- **Baud Rate:** 115200 bps
- **Data Bits:** 8
- **Parity:** None
- **Stop Bits:** 1
- **Flow Control:** None

**Connections:**
```
Teensy TX1 (Pin 1)  →  ESP32 RX2 (GPIO 16)
Teensy RX1 (Pin 0)  ←  ESP32 TX2 (GPIO 17)
Common Ground       ←→ Common Ground
```

**Voltage Levels:**
- Teensy: 3.3V logic (5V tolerant on most pins)
- ESP32: 3.3V logic (NOT 5V tolerant)
- **Direct connection OK** (both 3.3V)

### LED Strip (Teensy → APA102)

**Protocol:** SPI (software or hardware)
- **Clock Frequency:** ~1 MHz (adjustable)
- **Data Format:** 32-bit per LED (start frame + RGB + brightness)

**Connections:**
```
Teensy Pin 11 (MOSI) → Level Shifter IN → Level Shifter OUT → APA102 DI (Data In)
Teensy Pin 13 (SCK)  → Level Shifter IN → Level Shifter OUT → APA102 CI (Clock In)
5V Power             → APA102 5V
Common Ground        → APA102 GND
```

**Level Shifting:**
- One SN74AHCT125 quad buffer (14-pin): two channels used on the breadboard, all four on the carrier v1
- VCC = 5 V, used channels' OE tied to GND, Teensy 3.3 V into A, 5 V out of Y. Pinout in [HARDWARE_BOM.md](HARDWARE_BOM.md)
- All 32 LEDs used for display. Sacrificial-LED count defaults to 0 and is runtime-configurable.
- A MOSFET shifter with LED 0 left dark is a fallback only.

---

## Physical Build Considerations

### POI Handle Design

**Grip Area:**
- Length: 10-15cm minimum
- Diameter: 25-30mm comfortable
- Material: PVC pipe, 3D printed, turned wood

**Component Housing:**
- Teensy + ESP32: Near handle (balanced)
- Battery: Handle or counterweight
- LED strip: Extended along poi length

**Weight Distribution:**
- Target: 150-250g total
- Balance point: At grip for easy spinning
- Counterweight if needed

### Enclosure Requirements

**Protection Level:**
- IP40 minimum (dust protection)
- IP65 recommended (water resistant)
- Consider: Dropping, spinning forces, weather

**Material Options:**
- PLA/PETG: 3D printed, lightweight
- Polycarbonate: Impact resistant, clear
- Aluminum: Heat dissipation, durable

**Ventilation:**
- Teensy needs minimal cooling
- ESP32 can get warm (WiFi active)
- Small vent holes if enclosed

---

## Assembly Checklist

### Before Powering On

- [ ] All ground connections common
- [ ] 5V power NOT connected to 3.3V pins
- [ ] Serial TX → RX, RX → TX (crossover)
- [ ] APA102 data/clock correct polarity
- [ ] No short circuits between power/ground
- [ ] Firmware uploaded to both MCUs

### First Power-On Test

1. Connect the 5 V 4 A bench supply
2. Check Teensy LED (should blink if programmed)
3. Check ESP32 WiFi (SSID "POV-POI-WiFi" appears)
4. Connect to WiFi, navigate to 192.168.4.1
5. Test basic pattern (Rainbow = pattern 0)
6. Verify LEDs light up

---

## Bill of Materials (BOM)

### Essential Components

| Part | Spec | Qty | Est. Cost |
|------|------|-----|-----------|
| Teensy 4.1 | With headers | 1 | $30 |
| ESP32-S3 N16R8 | DevKit | 1 | $10-15 |
| APA102 Strip | 144/m, 5050, 32 LEDs | 2 | see [HARDWARE_BOM.md](HARDWARE_BOM.md) |
| Power Supply | 5V 4A bench, or Pololu D24V50F5 for the pack | 1 | see [HARDWARE_BOM.md](HARDWARE_BOM.md) |
| Wires | 22-24 AWG | Set | $5 |

**Total Essential:** ~$70-85

### Optional Components

| Part | Purpose | Est. Cost |
|------|---------|-----------|
| MAX9814 Mic | Music-reactive | $8 |
| MicroSD Card | Image storage | $5 |
| 3D Printed Case | Enclosure | $10 (filament) |
| Battery Pack | Portable power | $20-30 |

---

## Troubleshooting Hardware

### LEDs Not Lighting
- Check 5V power to strip
- Verify data/clock pins (11, 13)
- Test with low brightness first
- Measure voltage at LED strip (should be ~5V)

### Serial Communication Failure
- Verify baud rate (115200)
- Check TX/RX crossover
- Confirm common ground
- Monitor with serial terminal on both ends

### WiFi Not Appearing
- ESP32 powered? (check 3.3V regulator if separate)
- Firmware uploaded correctly?
- Wait 10-15 seconds after power-on
- Check antenna connection (if external)

---

## Safety Notes

⚠️ **Electrical Safety**
- Use properly rated power supply
- Avoid exposing electronics to water
- Check for shorts before applying power
- Do not exceed LED current ratings

⚠️ **Mechanical Safety**
- Secure all components (centrifugal force when spinning)
- Balance poi to avoid wrist strain
- Use wrist straps or lanyards
- Be aware of surroundings when spinning

⚠️ **Optical Safety**
- Avoid looking directly at LEDs at full brightness
- Use lower brightness indoors
- Consider diffuser for strip

---

## References

- [Teensy 4.1 Datasheet](https://www.pjrc.com/store/teensy41.html)
- [ESP32-S3 Datasheet](https://www.espressif.com/sites/default/files/documentation/esp32-s3_datasheet_en.pdf)
- [APA102 Protocol](https://cpldcpu.wordpress.com/2014/11/30/understanding-the-apa102-superled/)
- [FastLED Library](https://github.com/FastLED/FastLED)

---

**For wiring diagrams, see:** [WIRING.md](WIRING.md)
**For the pair BOM, see:** [HARDWARE_BOM.md](HARDWARE_BOM.md)
**For troubleshooting, see:** [TROUBLESHOOTING.md](TROUBLESHOOTING.md)
