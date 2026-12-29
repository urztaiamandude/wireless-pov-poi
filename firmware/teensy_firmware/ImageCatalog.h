/*
 * Stable SD image ids. Banks and the catalog name a file by its stem
 * (/poi_images/<id>.pov). Adding or reordering files does not retarget
 * a bank entry. Sequence slots stay a separate 0-127 index.
 *
 * No Arduino types. The Teensy sketch, the ESP32 sketch, and the host
 * test share this header.
 */

#ifndef IMAGE_CATALOG_H
#define IMAGE_CATALOG_H

#include <stdint.h>
#include <string.h>

static const uint8_t kImageIdMaxLen = 31;
static const uint8_t kImageCatalogMax = 100;
static const uint8_t kStarterImageCount = 13;

inline bool imageIdCharOk(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
         (c >= '0' && c <= '9') || c == '_' || c == '-';
}

inline bool imageIdIsValid(const char* id, uint8_t len) {
  if (id == 0 || len == 0 || len > kImageIdMaxLen) return false;
  for (uint8_t i = 0; i < len; i++) {
    if (!imageIdCharOk(id[i])) return false;
  }
  return true;
}

inline bool imageIdIsValidCString(const char* id) {
  if (id == 0) return false;
  const size_t len = strlen(id);
  if (len > 255) return false;
  return imageIdIsValid(id, (uint8_t)len);
}

// starter-a1 .. starter-a13. Index is 0-based.
inline bool starterImageId(uint8_t index, char* out, uint8_t outCap) {
  if (out == 0 || outCap < 12 || index >= kStarterImageCount) return false;
  out[0] = 's'; out[1] = 't'; out[2] = 'a'; out[3] = 'r';
  out[4] = 't'; out[5] = 'e'; out[6] = 'r'; out[7] = '-';
  out[8] = 'a';
  const uint8_t n = (uint8_t)(index + 1);
  if (n < 10) {
    out[9] = (char)('0' + n);
    out[10] = '\0';
  } else {
    out[9] = '1';
    out[10] = (char)('0' + (n - 10));
    out[11] = '\0';
  }
  return true;
}

inline const char* starterImageName(uint8_t index) {
  static const char* const kNames[kStarterImageCount] = {
    "Nebula Spiral", "Aurora Curtain", "Checker Orbit", "Fire Ring",
    "Split Spin", "Starfield", "Waveform", "Rainbow Strobe", "Mandala",
    "Ocean Swell", "Sunset Bands", "NEBULA Text", "Roaring Fire",
  };
  if (index >= kStarterImageCount) return "";
  return kNames[index];
}

#endif
