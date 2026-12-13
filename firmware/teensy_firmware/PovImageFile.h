/*
 * Two .pov layouts the Teensy loads from the SD card.
 * No Arduino types. The sketch and the host test share this.
 *
 * Memory order, after either layout is loaded: column x, row y, with
 * row 0 at the bottom of the picture. displayImage() copies that row
 * to LED 0 (g_displayLedStart). Row height-1 is the top, LED 31 when
 * the image is 32 rows and the sacrificial count is 0.
 *
 * POV1 is the interchange file from the Python tools. 20-byte header,
 * then row-major RGB with the top of the picture first. The loader
 * reverses rows so the top lands on the high LED.
 *
 * Native is what saveImageToSD() writes. 4-byte header, then
 * column-major RGB already in memory order. Those files load as stored.
 */

#ifndef POV_IMAGE_FILE_H
#define POV_IMAGE_FILE_H

#include <stddef.h>
#include <stdint.h>

static const uint8_t kPov1HeaderBytes = 20;
static const uint32_t kPov1Magic = 0x504F5631u;  // "POV1"
static const uint32_t kPov1Version = 1u;

enum PovFileKind : uint8_t {
  kPovFileInvalid = 0,
  kPovFileNative = 1,
  kPovFilePov1 = 2,
  // First four bytes are the POV1 magic. The other 16 bytes are still needed.
  kPovFilePov1Header = 3,
};

struct PovFileLayout {
  PovFileKind kind;
  uint16_t width;
  uint16_t height;
};

inline bool povMagicIsPov1(const uint8_t* bytes) {
  if (bytes == 0) return false;
  // Python writes struct.pack('<I', 0x504F5631): 31 56 4F 50.
  const bool littleEndian =
      bytes[0] == 0x31 && bytes[1] == 0x56 && bytes[2] == 0x4F && bytes[3] == 0x50;
  const bool ascii =
      bytes[0] == 'P' && bytes[1] == 'O' && bytes[2] == 'V' && bytes[3] == '1';
  return littleEndian || ascii;
}

inline uint16_t povReadLe16(const uint8_t* bytes) {
  return (uint16_t)bytes[0] | ((uint16_t)bytes[1] << 8);
}

inline uint32_t povReadLe32(const uint8_t* bytes) {
  return (uint32_t)bytes[0] | ((uint32_t)bytes[1] << 8) |
         ((uint32_t)bytes[2] << 16) | ((uint32_t)bytes[3] << 24);
}

// headerBytes may be 4 (enough to tell the layouts apart) or 20 (full POV1).
inline PovFileKind povFileIdentify(
    const uint8_t* header, size_t headerBytes,
    uint16_t maxWidth, uint16_t maxHeight,
    PovFileLayout* out) {
  if (out == 0) return kPovFileInvalid;
  out->kind = kPovFileInvalid;
  out->width = 0;
  out->height = 0;
  if (header == 0 || headerBytes < 4 || maxWidth == 0 || maxHeight == 0) {
    return kPovFileInvalid;
  }

  if (povMagicIsPov1(header)) {
    if (headerBytes < kPov1HeaderBytes) {
      out->kind = kPovFilePov1Header;
      return kPovFilePov1Header;
    }
    const uint32_t version = povReadLe32(header + 4);
    const uint16_t width = povReadLe16(header + 8);
    const uint16_t height = povReadLe16(header + 10);
    const uint32_t dataSize = povReadLe32(header + 12);
    const uint32_t expect = (uint32_t)width * (uint32_t)height * 3u;
    if (version != kPov1Version || width < 1 || height < 1 ||
        width > maxWidth || height > maxHeight || dataSize != expect) {
      return kPovFileInvalid;
    }
    out->kind = kPovFilePov1;
    out->width = width;
    out->height = height;
    return kPovFilePov1;
  }

  const uint16_t width = povReadLe16(header);
  const uint16_t height = povReadLe16(header + 2);
  if (width < 1 || height < 1 || width > maxWidth || height > maxHeight) {
    return kPovFileInvalid;
  }
  out->kind = kPovFileNative;
  out->width = width;
  out->height = height;
  return kPovFileNative;
}

// Sequential file pixel → column x and memory row y (row 0 = bottom LED).
inline bool povFilePixelCoord(
    const PovFileLayout& layout, uint32_t pixelIndex,
    uint16_t* x, uint16_t* y) {
  if (x == 0 || y == 0 || layout.width == 0 || layout.height == 0) return false;
  const uint32_t count = (uint32_t)layout.width * (uint32_t)layout.height;
  if (pixelIndex >= count) return false;

  if (layout.kind == kPovFilePov1) {
    *x = (uint16_t)(pixelIndex % layout.width);
    const uint16_t fileRow = (uint16_t)(pixelIndex / layout.width);
    *y = (uint16_t)(layout.height - 1u - fileRow);
    return true;
  }
  if (layout.kind == kPovFileNative) {
    *x = (uint16_t)(pixelIndex / layout.height);
    *y = (uint16_t)(pixelIndex % layout.height);
    return true;
  }
  return false;
}

#endif
