# POV Display Orientation Guide

## LED Strip Layout Diagrams
- **Diagram**: ASCII representation of the 32 LED strip. All 32 LEDs are active display pixels. One SN74AHCT125 quad buffer shifts data and clock to 5 V. LED 0 (bottom) displays row 0, and LED 31 (top) displays row 31, when the sacrificial-LED count is 0 (the default).

```
    LED 31 (Top)
    +-------------+
    |             |
    |    LED 31   | <---- Row 31 of the image
    |             |
    |    ...      |
    |             |
    |    LED 0    | <---- Row 0 of the image
    |             |
    +-------------+
```

## Image Data Structure Explanation
Images are converted to **32 pixels tall**, matching the 32 display LEDs (LED 0–LED 31) when sacrificial LEDs are 0. One SN74AHCT125 quad buffer shifts 3.3 V data and clock to 5 V. Each image column is streamed as a time slice while the poi spins. For every column:

- **Row 0 → LED 0** (bottom display LED)
- **Row 31 → LED 31** (top display LED)

This means the image array is indexed from row 0 at the bottom to row 31 at the top, and the firmware writes all LEDs 0–31.

## POV Spinning Effect Visualization

The rotation center is the performer's hand, not LED 0 and not the middle of the strip. The strip hangs out on the leash (default 60 cm to the middle) and sweeps an arc. LED 0 is only the bottom of the picture along that radius.

Each column of pixels is shown in sequence as the poi rotates. The column index wraps at the bitmap width, so the picture tiles at its true aspect ratio. It is not stretched to one image per revolution, and it is not polar-mapped around a hub LED. Persistence of vision blends those time slices into the tiled image around the arc:

```
Time   -> [Col 0]  [Col 1]  [Col 2]  ...  [Col N]
Spin   ->   |        |        |           |
Result -> 2D image appears when the columns are shown evenly in rotation
```

Smooth rotation and consistent frame timing are required so the columns align into a stable image.

## Coordinate System Mapping
**Mapping**: Image row 0 maps to LED 0, continuing up to LED 31 corresponding to image row 31.

| Image Row | LED Index | Physical Location |
|-----------|-----------|-------------------|
| 0 | 0 | Bottom display LED. Handle-side end of the strip. Fire ignites here. |
| 31 | 31 | Top display LED. Free tip. Fire drifts toward this end. |

## Test Pattern Verification Instructions
Use simple patterns to confirm orientation before loading complex images:

1. **Numbered ladder**:
   - Create a 32 (height) × N (width) image with row labels (0 at bottom, 31 at top) using an image editor or by adapting the gradient generator in `examples/test_vertical_flip.py` to draw row labels.
   - Confirm LED 0 shows row 0.
2. **Vertical gradient**: Bottom pixels red → top pixels blue to confirm vertical direction.
3. **Single-row marker**: A bright line on row 0 should appear at LED 0 only.
4. **Spin test**: Display the same pattern while spinning; the image should not flip vertically.

## Where the flip happens

Web uploads and Python files stay **top row first**. One flip on the way into the LED buffer puts the bottom of the picture on row 0.

| Path | What you send | Where it flips |
|------|----------------|----------------|
| React app (Dashboard, Image Lab, sequences, generated art) | Raw RGB, top row first, already fitted | `scalePovImageRow` in `POST /api/image` |
| ESP32 page, single upload and sequence deploy | Same, top row first. Sequence width comes from each image's aspect ratio | Same scaler. **Flip Vertical** flips before that, so the box is an extra flip. Off is upright |
| ESP32 page, generated art | Canvas, top row first | Same scaler |
| Python PNG (`image_converter.py`) | Upright PNG | Web upload, then the same scaler |
| Python `.pov` (POV1) | 20-byte header, row-major, top row first | Teensy `loadPovImageFile` reverses rows |
| Teensy auto-save | 4-byte header, column-major, row 0 already the bottom | Loaded as stored. No second flip |
| Built-in demos | Drawn into the display buffer | Not flipped at draw time |

Do not flip a file and also rely on the scaler. That shows the picture upside down.

## Troubleshooting for Common Orientation Issues
- **Upside-down image**: Leave the converter's vertical flip off, and leave the page's Flip Vertical box unchecked. Both are extra flips on top of the one in firmware.
- **TOP marker**: Text drawn at the top of the file must light LED 31. Text at the bottom lights LED 0.
- **Wrong colors**: Verify RGB order and APA102 wiring (data/clock). Confirm FastLED color order.
- **Level Shift Issues**: The SN74AHCT125 needs VCC at 5 V, and the OE pins of the data and clock channels at GND. A dark LED 0 usually means sacrificial count is still 1 in EEPROM.
- **Stretched images**: Height is 32 unless the 400-column cap binds, in which case height shrinks with the width. Do not clamp width and leave the height at 32.
- **Missing rows**: Check image height and ensure LED indices 0-31 are addressed.

## Technical Specifications Table
| Spec | Value |
|------|-------|
| Total LEDs | 32 |
| Display LEDs | 32 (LED 0–LED 31) |
| Level-shift method | 1× SN74AHCT125 quad buffer (external), 2 of 4 channels on the breadboard, all 4 on the carrier v1. Sacrificial LED is a fallback, default count 0. |
| Image height | 32 pixels (rows 0-31) |
| Brightness range | 0-199 (`MAX_BRIGHTNESS`) |
| Frame rate range | 10-1000 FPS (Teensy hardware limit; validate on hardware) |
| LED type | APA102 by default. SK9822 with `pio run -e teensy41_sk9822` (carrier: `teensy41_sk9822_carrier`) |

## Spin rate and column width

With a GY-521 fitted and speed sync on, each image column is held for `degreesPerColumn / spin rate`. The bitmap is not stretched across one revolution. The column index already wraps at the image width, so the picture tiles around the circle and keeps its proportions on a leash poi. Auto pitch (default) sets `degreesPerColumn` from the spin radius so one column's arc equals the LED pitch, 144 LEDs/m (6.94 mm). At the default 60 cm radius that is 0.66 degrees. A manual value from 0.2 to 10 degrees overrides it. Below the minimum rate (default 180 deg/s) the columns go back to the frame-rate delay, which is also the path when no gyro is fitted.

The rate comes from the gyro axis perpendicular to the spin plane. Default is the MPU-6050 Z axis: mount the GY-521 PCB parallel to that plane so Z points along the axle. On a leash the measured rate is still the revolution rate. See [WIRING.md](WIRING.md).

Validation note: spin at the target frame rate and confirm the image remains smooth and stable with no visible flicker or tearing; reduce FPS if artifacts appear. With speed sync on, confirm one column stays the same angle at two different spin rates above the minimum, and that the picture repeats around the circle instead of filling it once.

## Quick Reference Commands
```bash
# Convert image from repo root. Default display height is 32 (sacrificial count 0).
python3 examples/image_converter.py path/to/image.png

# Run orientation tests
python3 -m pytest examples/test_vertical_flip.py -v

# Build firmware
pio run -e teensy41
cd firmware/esp32_firmware && pio run -e esp32s3
```
