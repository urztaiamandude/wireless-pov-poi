# Image Conversion Guide

This guide explains how images are automatically converted to POV-compatible format in the Nebula Poi.

## Overview

**IMPORTANT: The LED strip forms the VERTICAL axis of the POV display.**

- **HEIGHT is 32 pixels** — one row per display LED. When the width cap binds, height shrinks so the aspect ratio holds
- **WIDTH is SCALED PROPORTIONALLY** — same factor as height, at most 400 columns
- **LED 0 (bottom)** displays the **bottom** of the image
- **LED 31 (top of the strip)** displays the **top** of the image
- **Columns play left to right**
- **Files stay upright** (top row first). `scalePovImageRow` flips a web upload once. A POV1 file is flipped once when the Teensy loads it. Do not also flip in the converter

## Conversion Flow

### 1. Web Interface (Browser)

**Process:**
1. User selects any image file (JPG, PNG, etc.)
2. JavaScript Canvas API resizes image to 32 pixels **HIGH**
3. Width is scaled proportionally using the same scale factor
4. Image is converted to raw RGB data
5. RGB data is uploaded to ESP32
6. ESP32 forwards data to Teensy for final processing

**Advantages:**
- No server-side processing needed
- Works with any image size
- Fast conversion using browser's native image handling
- Reduces data transfer (only RGB data sent)

**Code Location:** `esp32_firmware/esp32_firmware.ino` (JavaScript section in HTML)

### 2. Python GUI Converter (Recommended for Desktop)

**Process:**
1. User runs `python image_converter_gui.py`
2. Select image(s) through file browser
3. Preview before/after conversion in real-time
4. Height is fixed at 32 (matching display LEDs)
5. Width is scaled proportionally using the same scale factor
6. PIL/Pillow library resizes image with settings
7. Save converted image(s) to chosen location
8. User uploads pre-converted image to device

**Advantages:**
- User-friendly visual interface
- Real-time preview of conversion
- Before/after comparison
- Adjustable max width setting
- Batch conversion support
- Cross-platform (Windows, Mac, Linux)
- Helpful error messages with installation guidance

**Code Location:** `examples/image_converter_gui.py`

### 3. Python Script (Command-Line Pre-conversion)

**Process:**
1. User runs `python image_converter.py input.jpg`
2. PIL/Pillow library loads and resizes image
3. Image resized to 32 pixels **HIGH**
4. Width scaled proportionally using the same scale factor
5. Contrast enhancement applied (optional)
6. Output saved as PNG file
7. User uploads pre-converted image

**Advantages:**
- Command-line automation
- Scriptable for batch processing
- Contrast enhancement for better visibility
- No GUI dependencies
- Fast for single images

**Code Location:** `examples/image_converter.py`

### 4. ESP32 scale, then Teensy store

**Process:**
1. `POST /api/image` receives raw RGB, top row first
2. `fitPovImageSize` sets height to 32 and width from the aspect ratio, capped at 400. A binding cap shrinks height
3. `scalePovImageRow` samples `sy = srcHeight - 1 - (srcHeight * dstY / dstHeight)`, so output row 0 is the bottom of the picture
4. The Teensy stores that order in `receiveImage()`. It does not flip again
5. `displayImage()` copies `pixels[column][i]` to LED `i`

**Code Location:** `firmware/teensy_firmware/PovImageScale.h`, called from `firmware/esp32_firmware/esp32_firmware.ino`. The Teensy store is `receiveImage()` in `teensy_firmware.ino`.

## Conversion Specifications

### Target Dimensions
- **Height:** 32 pixels (FIXED - matches 32 display LEDs)
- **Width:** Scaled proportionally using the same scale factor as height (max configurable)
- **Proportions:** Maintained from source image to prevent warping

### LED Orientation
- **LED 0** (bottom of strip): Displays **bottom** of image (stored row 0)
- **LED 31** (top of strip): Displays **top** of image (stored row 31)
- **One flip:** It happens in `scalePovImageRow` for web uploads, and in `loadPovImageFile` for POV1 files. The on-device Flip Vertical checkbox and `flip_vertical` in the Python tools are extra flips
- **When spinning:** Columns advance left to right and the picture tiles at its own width

### Algorithm
- **Method:** Nearest-neighbor interpolation
- **Vertical sample:** Output row 0 reads the bottom source row
- **Width cap:** Height shrinks instead of clamping width alone
- **Result:** Sharp pixels, upright on the strip

### Color Space
- **Format:** RGB (24-bit color)
- **Channels:** Red, Green, Blue (0-255 each)
- **Storage:** 3 bytes per pixel

### Size Limits
- **Height:** 32 pixels, or less when a picture wider than 400 columns is scaled down
- **Width:** From the aspect ratio, at most 400
- **Minimum:** 1×1
- **Typical:** 64×32 pixels = 6,144 bytes (2:1 aspect ratio)

## Testing Image Conversion

### Test GUI Converter

Install dependencies and run the GUI:
```bash
cd examples
pip install -r requirements.txt
python3 image_converter_gui.py
```

**GUI Testing Steps:**
1. Click "Select Image" and choose a test image
2. Verify before/after previews display correctly
3. Adjust settings:
   - Height is fixed at 32 (matching display LEDs)
   - Max width can be adjusted
   - Horizontal flip option
   - Contrast enhancement
4. Check that preview updates in real-time
5. Click "Convert & Save" and verify output file
6. Test "Select Multiple" for batch conversion

### Run Automated Tests

Test the Python converter:
```bash
cd examples
python3 test_image_converter.py
```

Expected output: 8/8 tests passed

### Test Individual Images

**Using GUI (Recommended):**
```bash
cd examples
python3 image_converter_gui.py
```
Then select your image through the interface.

**Using Command-Line:**
```bash
cd examples
python3 image_converter.py ../path/to/your/image.jpg
```

Output: `image_pov.png` (32 pixels tall)

### Test Web Interface

1. Connect to POV-POI-WiFi
2. Open http://192.168.4.1
3. Upload any image (will be auto-converted)
4. Check ESP32 serial output for conversion details

## Image Quality Tips

### For Best Results

1. **High Contrast:** Use bright colors on dark backgrounds
2. **Simple Designs:** Complex photos don't work well at 32 pixels
3. **Bold Shapes:** Large, clear shapes are most visible
4. **Test First:** Try simple patterns before complex images

### Recommended Source Images

- **Minimum Width:** 100+ pixels (for better detail)
- **Aspect Ratio:** Portrait (taller than wide) works best
- **Format:** PNG (for quality) or JPG (for smaller files)
- **Content:** Icons, symbols, simple graphics

### Avoid

- Very complex photographs (too much detail lost)
- Images with fine text (becomes unreadable)
- Low contrast images (hard to see while spinning)
- Very wide images (extreme aspect ratio changes)

## Troubleshooting

### "Image too large" Error
- **Cause:** The strip is 32 pixels tall. A raw upload taller than that used to be forwarded as-is.
- **Solution:** `POST /api/image` scales the RGB to height 32 (width proportional, at most 400) before the Teensy sees it. The on-device page and the React image lab already export at that height.

### "Upload failed" Error
- **Check:** WiFi connection to POV-POI-WiFi
- **Check:** ESP32 is powered and responsive
- **Check:** Serial connection between ESP32 and Teensy

### Image Looks Distorted
- **Cause:** Aspect ratio of source image very different from display
- **Solution:** Pre-crop image to roughly 1:2 aspect ratio (e.g., 100×200)

### Colors Look Different
- **Cause:** LED color accuracy vs. screen display
- **Cause:** Brightness settings affect color perception
- **Solution:** Adjust brightness and test in low-light environment

## Architecture Diagram

```
┌─────────────────────────────────────────────────────────────┐
│                    IMAGE CONVERSION FLOW                     │
└─────────────────────────────────────────────────────────────┘

User Image (Any Size)
    │
    ├─── Via Web Browser ─────┐
    │    • Canvas API          │
    │    • Resize to 32px      │
    │    • Convert to RGB      │
    │                          ↓
    │                    ESP32 Receiver
    │                          │
    └─── Via Python Script ────┤
         • PIL/Pillow          │
         • Resize to 32px      │
         • Save as PNG         │
                               ↓
                        Teensy 4.1 Processor
                               │
                         • Receive RGB data
                         • Validate/resize if needed
                         • Store in display buffer
                               │
                               ↓
                        APA102 LED Display
                         32 LEDs × RGB
```

## Code Examples

### JavaScript (Web Interface)

```javascript
async function convertImageToPOVFormat(file) {
    const img = new Image();
    const canvas = document.createElement('canvas');
    const ctx = canvas.getContext('2d');
    
    // HEIGHT is fixed at 32 (matching display LEDs)
    // WIDTH is scaled proportionally using the same scale factor
    const targetHeight = 32;
    const scaleFactor = targetHeight / img.height;
    const targetWidth = Math.round(img.width * scaleFactor);
    
    canvas.width = targetWidth;
    canvas.height = targetHeight;
    
    ctx.imageSmoothingEnabled = false; // Nearest neighbor
    ctx.drawImage(img, 0, 0, targetWidth, targetHeight);
    
    // Top row first. The ESP32 scaler flips so LED 0 is the bottom.
    const imageData = ctx.getImageData(0, 0, targetWidth, targetHeight);
    
    // Extract RGB data
    return convertToRGB(imageData);
}
```

### Python (Image Converter)

```python
new_width, new_height = fit_pov_size(img.width, img.height, height=32, max_width=400)
img = img.resize((new_width, new_height), Image.NEAREST)
# Leave the PNG upright. Upload flips once.
img.save(output_path, 'PNG')
```

`fit_pov_size` matches the firmware: half-up width, and a width past 400 shrinks the height.

### C++ (upload scaler)

```cpp
// PovImageScale.h — one output row. dstY 0 is the bottom of the picture.
uint32_t srcRow = ((uint32_t)srcHeight * dstY) / dstHeight;
uint16_t sy = (uint16_t)((srcHeight - 1u) - srcRow);
```

The Teensy stores the rows it is sent. It does not scale and it does not flip a UART image.

## Performance Metrics

### Web Interface
- **Conversion Time:** 50-200ms (depends on image size)
- **Upload Time:** 100-500ms (depends on WiFi)
- **Total Time:** < 1 second typically

### Python Script
- **Conversion Time:** 50-300ms (depends on image size)
- **File I/O:** 10-50ms
- **Total Time:** < 500ms typically

### Teensy Processing
- **Receive Time:** 50-100ms (serial transfer)
- **Resize Time:** 5-20ms (if needed)
- **Storage Time:** < 1ms
- **Total Time:** < 150ms typically

## Future Enhancements

### Completed Features ✓
- [x] Mobile-responsive web interface
- [x] PWA support for installable web app
- [x] Touch-optimized controls for mobile

### Planned Features
- [ ] Bulk image upload and conversion
- [ ] Image rotation and flip options
- [ ] Color palette optimization
- [ ] Dithering for better grayscale images
- [ ] Animation support (GIF to frame sequence)

### Advanced Options
- Bilinear interpolation (smoother but slower)
- Edge enhancement filters
- Custom aspect ratio handling
- Image compression for storage
- Multiple image slots

## Mobile-Friendly Features

### Mobile Web Interface

The web interface is now fully mobile-responsive with:

**Mobile Features:**
- Touch-optimized controls (44px minimum touch targets)
- Responsive layouts for phones and tablets
- Larger buttons and sliders for touch
- PWA support - install as native app
- Offline functionality with service worker
- Optimized image upload for mobile

**PWA Installation:**
1. Open http://192.168.4.1 in mobile browser
2. Click "Install App" button (if supported)
3. Or use browser's "Add to Home Screen"
4. App works offline for basic controls

**Mobile Optimizations:**
- CSS optimized for small screens
- Touch-friendly sliders (32px thumbs)
- Pattern buttons in 2-column grid
- Larger text for readability
- No pinch-to-zoom needed

## References

- [Image Converter Source](../examples/image_converter.py)
- [Test Suite](../examples/test_image_converter.py)
- [ESP32 Firmware](../firmware/esp32_firmware/esp32_firmware.ino)
- [Teensy Firmware](../firmware/teensy_firmware/teensy_firmware.ino)

---

For questions or issues with image conversion, check [TROUBLESHOOTING.md](TROUBLESHOOTING.md).
