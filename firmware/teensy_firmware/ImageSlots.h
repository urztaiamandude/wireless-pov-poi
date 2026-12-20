/*
 * Image slot bounds. Sequence items store the image index in 7 bits
 * (bit 7 is the image/pattern flag), so slots stop at 127. The PSRAM
 * array, boot auto-load, UART 0x0B, and the ESP32 API all use this range.
 * No Arduino types.
 *
 * Slots 0–4 are the demo images created at boot. User uploads and an
 * omitted POST /api/sd/load slot use 5–127.
 */

#ifndef IMAGE_SLOTS_H
#define IMAGE_SLOTS_H

#include <stdint.h>

static const uint8_t kMaxImageSlots = 128;
static const uint8_t kLastImageSlot = 127;
static const uint8_t kFirstUserImageSlot = 5;
static const uint8_t kDemoImageSlotCount = 5;

inline bool imageSlotIsValid(int slot) {
  return slot >= 0 && slot <= (int)kLastImageSlot;
}

inline bool userImageSlotIsValid(int slot) {
  return slot >= (int)kFirstUserImageSlot && slot <= (int)kLastImageSlot;
}

inline uint8_t clampUserImageSlot(uint8_t slot) {
  if (slot < kFirstUserImageSlot || slot > kLastImageSlot) return kFirstUserImageSlot;
  return slot;
}

inline uint8_t nextUserImageSlot(uint8_t current) {
  if (!userImageSlotIsValid(current)) return kFirstUserImageSlot;
  if (current >= kLastImageSlot) return kFirstUserImageSlot;
  return (uint8_t)(current + 1);
}

// When POST /api/sd/load omits slot, use the next user slot. Never fall
// back to demo slot 0.
inline uint8_t defaultSdLoadSlot(uint8_t nextSlot) {
  return clampUserImageSlot(nextSlot);
}

#endif
