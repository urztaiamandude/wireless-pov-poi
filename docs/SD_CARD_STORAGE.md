# SD Card Storage Implementation

> This page describes an `SDStorageManager` class and an `/images/` directory that are **not in the firmware**. The sketch talks to the SD library directly. Images are `/poi_images/*.pov`. Pattern presets are `/poi_patterns/*.pat`. Sequences are `/poi_sequences/default.seq`. Banks are `/poi_banks/banks.json`. The revision manifest is `/poi_sync/manifest.bin`. `SD_SUPPORT` is already defined. Treat the API sketches below as unused design notes.

## Paired poi

User storage on the card is identical on every paired poi. Uploads, deletions, and renames copy under the same stem, in mirror mode and in independent mode. UART `0x25` reads, writes, deletes, renames, and stats those files for the ESP32. A commit keeps the previous file until the replacement is installed. A leftover `.bak` is restored only when the current file is missing after an interrupted commit. A delete removes the `.bak` and then the file, so an interrupted delete does not look like that commit and recovery cannot put a deleted file back. A delete is recorded in the manifest before the file is removed, and a failed removal is retried. A failed manifest read does not write an empty `/poi_sync/manifest.bin`. Bank files stay within 24000 bytes. Pattern names are 1–31 characters. A deletion tombstone stays in the manifest until both poi have saved that deletion and both files are gone. A card change is recorded in the manifest before the pair is told about it, and a rename that cannot be recorded is reversed with the original name left live. A delete records the file CRC, and a tombstone with no CRC does not delete a later file of the same name. A failed copy stays failed until the cards match again. During failure recovery, or when revisions cannot settle a disagreement, the follower copies the pairing leader unless the leader card is blank or unreadable. See [POI_PAIRING.md](POI_PAIRING.md) for the conflict policy and tombstone clearing. Hardware settings are not stored on the card and are not copied.

## Overview

This document describes the SD card storage implementation for the Teensy 4.1 POV Poi system. The implementation uses the Teensy 4.1's built-in SDIO interface to provide high-speed storage for POV images.

## Features

- **High-speed SDIO interface**: Uses 4-bit SDIO mode for ~20-25 MB/s read speeds
- **Custom POV file format**: Efficient binary format with header validation
- **Comprehensive error handling**: Graceful degradation when SD card is unavailable
- **File management**: Save, load, delete, and list images
- **Storage information**: Query total and free space
- **ESP32 integration**: New message types for wireless SD card control

## Hardware Requirements

- Teensy 4.1 development board with built-in microSD card slot
- microSD card (recommended):
  - Class 10 or higher
  - UHS-I compatible (SanDisk Extreme, Samsung EVO Plus, Kingston Canvas React)
  - 16GB-64GB capacity (64GB microSDXC OK)
  - FAT32 or exFAT formatted

## SD Card Preparation

### Quick Setup

The running sketch is `firmware/teensy_firmware/teensy_firmware.ino`. It creates `/poi_images` and `/poi_patterns`. There is no `firmware/teensy41/` tree. Prepare the card as follows:

1. **Format the card**:
   - Single partition: FAT32 (recommended) or exFAT
   - Quick format is sufficient
   - Keep 10–20% free space for optimal performance

2. **Directory structure**:
   - The sketch uses `/poi_images` and `/poi_patterns` (created on boot if missing)
   - Optional `/tmp` directory for temporary files
   - No benefit to creating separate scratch partitions

3. **Put images on a fresh card**:
   - Copy native `.pov` files, or older POV1 `.pov` files, into `/poi_images`. Names should be letters, digits, `_`, or `-`, at most 31 characters before `.pov`.
   - USB/MTP on the Teensy can copy those files. Image Lab upload also writes `/poi_images/<id>.pov`.
   - After the next catalog refresh, the default show plays every file in that folder. Demo pictures that exist only in RAM do not count.
   - Optional starter images are not written at boot. Install them with `POST /api/sd/starters` or the Banks page if you want that set.

4. **Card specifications**:
   - Type: Class 10 or UHS-I (UHS-I preferred)
   - Capacity: 8GB–64GB (64GB microSDXC works fine)
   - Avoid older/slower cards for best performance

4. **SDIO configuration**:
   - Teensy 4.1 uses built-in SDIO interface
   - Firmware configured with `SdioConfig(FIFO_SDIO)` for best performance (~20-25 MB/s read)
   - No SPI mode - always uses high-speed SDIO

**Note**: The PlatformIO firmware uses `/images` as the storage directory (not `/poi_images/` used by Arduino IDE firmware). This directory is created automatically when you save your first image.

## File Format

The sketch in `firmware/teensy_firmware/teensy_firmware.ino` reads two layouts. Both end in the same memory order: column-major, row 0 = bottom of the picture = LED 0. Paths are `/poi_images/*.pov`. An older note called the POV1 header 24 bytes; the fields below add to 20, which is what `struct.pack('<IIHHII', ...)` writes.

### POV1 (Python tools → SD card)

`examples/image_converter.py` and `pov_sd_converter.py` write this. `loadPovImageFile` reverses rows on load, so an upright file (top row first) shows its top on LED 31.

```
[Header: 20 bytes, little-endian]
  - Magic:    4 bytes (0x504F5631, on disk as 31 56 4F 50)
  - Version:  4 bytes (1)
  - Width:    2 bytes
  - Height:   2 bytes
  - DataSize: 4 bytes (width * height * 3)
  - Reserved: 4 bytes

[Image Data: width * height * 3 bytes]
  - RGB, row-major, top row of the picture first
  - Each pixel: [R][G][B]
```

### Native (Teensy auto-save)

`saveImageToSD()` writes this. Load stores the pixels unchanged, so a file saved after a correct upload still shows the same way.

```
[Header: 4 bytes, little-endian]
  - Width:  2 bytes
  - Height: 2 bytes

[Image Data: width * height * 3 bytes]
  - RGB, column-major (x, then y)
  - Row 0 is already the bottom LED
```

### Pattern Preset File Structure

Pattern presets are stored with `.pat` extension in the `/poi_patterns/` directory:

```
[Header: 5 bytes]
  - Magic:         4 bytes (0x50415431 = "PAT1")
  - PatternCount:  1 byte  (number of patterns, typically 16)

[Pattern Data: 9 bytes per pattern × PatternCount]
  For each pattern:
    - Active:  1 byte (0 = inactive, 1 = active)
    - Type:    1 byte (0-15, pattern type)
    - Color1:  3 bytes (R, G, B of primary color)
    - Color2:  3 bytes (R, G, B of secondary color)
    - Speed:   1 byte (1-255, animation speed)
```

**Usage:**
- Save all patterns: `savePatternPreset("mypreset")` → `/poi_patterns/mypreset.pat`
- Load patterns: `loadPatternPreset("mypreset")` → loads all patterns from file

### Directory Structure

The SD card uses two directories for storing POV content:

```
/
├── poi_images/        # POV image files
│   ├── heart.pov
│   ├── star.pov
│   └── ...
│
└── poi_patterns/      # Pattern preset files
    ├── mypreset.pat
    ├── party.pat
    └── ...
```

**Notes:**
- `poi_images/` stores POV image files in custom `.pov` binary format
- `poi_patterns/` stores pattern preset files in custom `.pat` binary format
- Directories are created automatically when first saving content
- Both directories can contain up to 10 files each (MAX_SD_FILES limit)

## API Reference

### SDStorageManager Class

#### Initialization

```cpp
SDStorageManager sdStorage;

void setup() {
    if (sdStorage.begin()) {
        // SD card initialized successfully
    }
}
```

#### Save Image

```cpp
SDError saveImage(const char* filename, const uint8_t* imageData, size_t width, size_t height);
```

Saves an RGB image to the SD card.

**Parameters:**
- `filename`: Name of the file (without path, will be saved in /images/)
- `imageData`: Pointer to RGB pixel data (width * height * 3 bytes)
- `width`: Image width in pixels
- `height`: Image height in pixels

**Returns:** `SD_OK` on success, error code otherwise

**Example:**
```cpp
uint8_t imageData[360 * 32 * 3];  // 360x32 RGB image
// ... populate imageData ...
SDError err = sdStorage.saveImage("myimage.pov", imageData, 360, 32);
if (err == SD_OK) {
    Serial.println("Image saved!");
}
```

#### Load Image

```cpp
SDError loadImage(const char* filename, uint8_t* buffer, size_t maxBufferSize, size_t& width, size_t& height);
```

Loads an RGB image from the SD card.

**Parameters:**
- `filename`: Name of the file to load
- `buffer`: Pointer to buffer for image data
- `maxBufferSize`: Maximum size of the buffer
- `width`: Output parameter for image width
- `height`: Output parameter for image height

**Returns:** `SD_OK` on success, error code otherwise

**Example:**
```cpp
uint8_t buffer[360 * 32 * 3];
size_t width, height;
SDError err = sdStorage.loadImage("myimage.pov", buffer, sizeof(buffer), width, height);
if (err == SD_OK) {
    Serial.print("Loaded ");
    Serial.print(width);
    Serial.print("x");
    Serial.println(height);
}
```

#### Delete Image

```cpp
SDError deleteImage(const char* filename);
```

Deletes an image file from the SD card.

#### Check if Image Exists

```cpp
bool imageExists(const char* filename);
```

Returns `true` if the specified image file exists.

#### List Images

```cpp
int listImages(char filenames[][64], int maxFiles);
```

Lists all `.pov` files in the images directory.

**Returns:** Number of files found

**Example:**
```cpp
char filenames[32][64];
int count = sdStorage.listImages(filenames, 32);
for (int i = 0; i < count; i++) {
    Serial.println(filenames[i]);
}
```

#### Get Image Info

```cpp
SDError getImageInfo(const char* filename, size_t& width, size_t& height, size_t& fileSize);
```

Retrieves image metadata without loading the full image.

#### Storage Information

```cpp
uint64_t getTotalSpace();  // Total card capacity in bytes
uint64_t getFreeSpace();   // Available space in bytes
bool isCardPresent();      // Check if card is present and mounted
```

#### Error Handling

```cpp
SDError getLastError() const;
const char* getErrorString(SDError error);
```

## Error Codes

```cpp
enum SDError {
    SD_OK = 0,                      // No error
    SD_ERROR_NOT_INITIALIZED,       // SD card not initialized
    SD_ERROR_CARD_NOT_PRESENT,      // SD card not detected
    SD_ERROR_FILE_NOT_FOUND,        // File does not exist
    SD_ERROR_FILE_OPEN_FAILED,      // Cannot open file
    SD_ERROR_FILE_READ_FAILED,      // Read operation failed
    SD_ERROR_FILE_WRITE_FAILED,     // Write operation failed
    SD_ERROR_INVALID_FORMAT,        // Invalid file format
    SD_ERROR_OUT_OF_MEMORY,         // Insufficient memory
    SD_ERROR_DISK_FULL,             // No space left on device
    SD_ERROR_INVALID_FILENAME       // Invalid filename
};
```

## ESP32 Communication Protocol

New message types have been added to the ESP32 interface for SD card operations:

### Message Types

- `MSG_SD_SAVE_IMAGE (0x10)`: Save image to SD card
- `MSG_SD_LIST_IMAGES (0x11)`: Get list of images on SD card
- `MSG_SD_DELETE_IMAGE (0x12)`: Delete image from SD card
- `MSG_SD_GET_INFO (0x13)`: Get SD card storage info
- `MSG_SD_LOAD_IMAGE (0x14)`: Load specific image for display

### Message Format: Save Image

```
Request: [MSG_SD_SAVE_IMAGE][filename_len][filename][width:2][height:2][image_data]
Response: ACK or NACK
```

### Message Format: List Images

```
Request: [MSG_SD_LIST_IMAGES]
Response: [count][filename1_len][filename1][filename2_len][filename2]...
```

### Message Format: Delete Image

```
Request: [MSG_SD_DELETE_IMAGE][filename_len][filename]
Response: ACK or NACK
```

### Message Format: Get Info

```
Request: [MSG_SD_GET_INFO]
Response: [card_present][total_space:8][free_space:8]
```

### Message Format: Load Image

```
Request: [MSG_SD_LOAD_IMAGE][filename_len][filename]
Response: ACK or NACK
```

## POV Engine Integration

The POV engine has been updated to support loading images directly from SD card:

```cpp
// Load image from SD card and prepare for display
SDError loadImageFromSD(const char* filename, SDStorageManager* sdStorage);
```

**Example:**
```cpp
SDError err = povEngine.loadImageFromSD("myimage.pov", &sdStorage);
if (err == SD_OK) {
    povEngine.setEnabled(true);
}
```

The POV engine maintains a small in-memory buffer for the currently displayed image, loading new images from SD on demand.

## Performance Considerations

### Optimization Tips

1. **Pre-allocate files**: When saving images, files are written sequentially to minimize fragmentation
2. **Buffered I/O**: Read and write operations use 512-byte buffers matching SD card block size
3. **SDIO vs SPI**: SDIO provides significantly better performance (~20 MB/s vs ~5 MB/s)
4. **Card quality matters**: UHS-I cards provide best performance for this application

### Measured Performance

On a Teensy 4.1 with SanDisk Extreme 32GB microSD card:
- Write speed: ~15-18 MB/s
- Read speed: ~20-25 MB/s
- Image load time (360x32 RGB): ~1.5ms

## Configuration

There is no `firmware/teensy41/include/config.h`. SD paths are the `SD_IMAGE_DIR` and `SD_PATTERN_DIR` macros in `firmware/teensy_firmware/teensy_firmware.ino`. The snippet below is an old design note, not a file you can edit:

```cpp
// Enable/disable SD card support
#define SD_CARD_ENABLED true

// SD card pin (use BUILTIN_SDCARD for Teensy 4.1)
#define SD_CS_PIN BUILTIN_SDCARD

// Image storage directory
#define SD_IMAGE_DIR "/images"

// Number of images to cache in RAM
#define SD_CACHE_SIZE 2

// File format magic number
#define SD_FILE_MAGIC 0x504F5631  // "POV1"

// SDIO configuration for best performance
#define SD_CONFIG SdioConfig(FIFO_SDIO)
```

## Troubleshooting

### SD Card Not Detected

1. Verify card is properly inserted into Teensy 4.1 slot
2. Check that card is formatted as FAT32 or exFAT
3. Try a different card (some cards have compatibility issues)
4. Check serial output for error codes

### Slow Performance

1. Use a Class 10 or UHS-I card
2. Ensure `SD_CONFIG` uses SDIO, not SPI mode
3. Check for fragmentation (reformat card if needed)
4. Verify card is not damaged or worn out

### File Corruption

1. Always safely remove card (power off before removing)
2. Check for power supply issues (brown-outs during writes)
3. Validate file format with `getImageInfo()` before loading
4. Use error codes to diagnose specific issues

### Memory Issues

1. Reduce `SD_CACHE_SIZE` if running out of RAM
2. Load images on-demand rather than caching multiple images
3. Free old image buffers before loading new ones

## Example Usage

### Complete Example

```cpp
#include "sd_storage.h"
#include "pov_engine.h"

SDStorageManager sdStorage;
POVEngine povEngine(ledDriver);

void setup() {
    Serial.begin(115200);
    
    // Initialize SD card
    if (!sdStorage.begin()) {
        Serial.println("SD card initialization failed!");
        return;
    }
    
    // List available images
    char filenames[10][64];
    int count = sdStorage.listImages(filenames, 10);
    Serial.print("Found ");
    Serial.print(count);
    Serial.println(" images:");
    
    for (int i = 0; i < count; i++) {
        size_t width, height, fileSize;
        if (sdStorage.getImageInfo(filenames[i], width, height, fileSize) == SD_OK) {
            Serial.print("  ");
            Serial.print(filenames[i]);
            Serial.print(" - ");
            Serial.print(width);
            Serial.print("x");
            Serial.print(height);
            Serial.print(" (");
            Serial.print(fileSize);
            Serial.println(" bytes)");
        }
    }
    
    // Load and display first image
    if (count > 0) {
        SDError err = povEngine.loadImageFromSD(filenames[0], &sdStorage);
        if (err == SD_OK) {
            povEngine.setEnabled(true);
            Serial.println("Image loaded and ready for display!");
        }
    }
}

void loop() {
    povEngine.update();
}
```

## Future Enhancements

Potential improvements for future versions:

1. **Image caching**: Implement LRU cache for multiple images in RAM
2. **Compression**: Add image compression to save space
3. **Thumbnails**: Store small preview images for faster browsing
4. **Metadata**: Add tags, descriptions, and creation dates
5. **Playlists**: Support sequential playback of multiple images
6. **OTA updates**: Over-the-air firmware updates via SD card

## References

- [Teensy 4.1 Documentation](https://www.pjrc.com/store/teensy41.html)
- [SdFat Library](https://github.com/greiman/SdFat)
- [SD Card Specifications](https://www.sdcard.org/)
- [FastLED Library](http://fastled.io/)

## License

See main repository LICENSE file.
