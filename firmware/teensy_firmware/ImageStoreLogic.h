/*
 * Filename stems and catalog order for SD images. No Arduino types.
 *
 * A bank names an image by its stem. Sequence slots 5-127 still map to
 * the sorted catalog so older sequence files keep working. Adding a
 * file can shift those slot numbers; bank entries do not use them.
 */

#ifndef IMAGE_STORE_LOGIC_H
#define IMAGE_STORE_LOGIC_H

#include <stdint.h>
#include <string.h>
#include "ImageCatalog.h"

inline bool imageStemFromFilename(const char* name, char* stem, uint8_t stemCap) {
  if (name == 0 || stem == 0 || stemCap == 0) return false;
  for (const char* p = name; p[0] != '\0'; p++) {
    if (p[0] == '.' && p[1] == '.') return false;
  }
  const char* base = name;
  for (const char* p = name; *p; p++) {
    if (*p == '/' || *p == '\\') base = p + 1;
  }
  size_t len = strlen(base);
  if (len > 4 && base[len - 4] == '.' &&
      (base[len - 3] == 'p' || base[len - 3] == 'P') &&
      (base[len - 2] == 'o' || base[len - 2] == 'O') &&
      (base[len - 1] == 'v' || base[len - 1] == 'V')) {
    len -= 4;
  }
  if (len == 0 || len >= stemCap || len > kImageIdMaxLen) return false;
  for (size_t i = 0; i < len; i++) {
    if (!imageIdCharOk(base[i])) return false;
    stem[i] = base[i];
  }
  stem[len] = '\0';
  return true;
}

inline int imageIdCompare(const char* a, const char* b) {
  if (a == 0 && b == 0) return 0;
  if (a == 0) return -1;
  if (b == 0) return 1;
  return strcmp(a, b);
}

// Insert stem into a sorted unique catalog. Returns the index, or -1.
inline int imageCatalogInsert(char catalog[][kImageIdMaxLen + 1], uint8_t* count,
                              uint8_t cap, const char* stem) {
  if (catalog == 0 || count == 0 || !imageIdIsValidCString(stem)) return -1;
  uint8_t i = 0;
  while (i < *count && imageIdCompare(catalog[i], stem) < 0) i++;
  if (i < *count && imageIdCompare(catalog[i], stem) == 0) return (int)i;
  if (*count >= cap) return -1;
  for (uint8_t j = *count; j > i; j--) {
    memcpy(catalog[j], catalog[j - 1], kImageIdMaxLen + 1);
  }
  memcpy(catalog[i], stem, strlen(stem) + 1);
  (*count)++;
  return (int)i;
}

inline int imageCatalogFind(char catalog[][kImageIdMaxLen + 1], uint8_t count,
                            const char* stem) {
  if (catalog == 0 || stem == 0) return -1;
  for (uint8_t i = 0; i < count; i++) {
    if (strcmp(catalog[i], stem) == 0) return (int)i;
  }
  return -1;
}

// Sequence / mode slot for a catalog index. Demos stay in 0-4.
inline int imageSlotForCatalogIndex(int catalogIndex) {
  if (catalogIndex < 0) return -1;
  const int slot = 5 + catalogIndex;
  if (slot > 127) return -1;
  return slot;
}

inline int imageCatalogIndexForSlot(int slot) {
  if (slot < 5 || slot > 127) return -1;
  return slot - 5;
}

#endif
