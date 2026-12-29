/*
 * Bank playlist bounds, entry references, playback stepping, and the
 * UART 0x18 payload. No Arduino types: the Teensy sketch, the ESP32
 * sketch, and the host test share this header.
 *
 * A bank is a saved, editable playlist of pattern references (Jordan's
 * model, 2026-12-28). Saved banks and the playback clock live on the
 * ESP32, next to the web UI that edits them and the ESP-NOW show state
 * that mirrors each entry to a paired poi. The Teensy renders: the
 * ESP32 cues one entry at a time with UART 0x18 and the Teensy switches
 * its display to that entry immediately.
 *
 * Design inspiration only; no source copied:
 * - Open Pixel Poi (Mitch Lustig, GPL-3.0) for patterns-are-images and
 *   banks of patterns. https://github.com/Mitchlol/Open-Pixel-Poi
 * - SmartPoi (Tom Hastings / GitHub tomjuggler; no license published)
 *   for pattern families and special Fire/Blackout slots, re-expressed
 *   here as generated entries and quick-access solo play.
 * - WLED (Christian Schwinne / Aircoookie and contributors, EUPL-1.2)
 *   for the preset/playlist-style web UI shell.
 *   https://github.com/wled/WLED
 *
 * UART 0x18 payload:
 *   entry: [0][kind][ref][entryIndex][entryCount][durationMs BE32]
 *   pause: [1]   resume: [2]   stop: [3]
 * kind: 0 = blackout (ref 0), 1 = image slot (ref 0-127),
 *       2 = generated pattern type (ref 0-19; 4 = Fire, 11 = VU meter,
 *           13 = audio rainbow, 15 = audio sparkle, 19 = One LED)
 * A solo quick-access pattern is an entry with index 0 and count 1.
 * durationMs is how long the ESP32 clock holds this entry; the Teensy
 * records it for status but does not advance entries itself.
 */

#ifndef BANK_PLAYLIST_H
#define BANK_PLAYLIST_H

#include <stdint.h>

static const uint8_t kBankMaxBanks = 16;
static const uint8_t kBankMaxEntries = 32;
static const uint32_t kBankDurationMinMs = 250;
static const uint32_t kBankDurationMaxMs = 3600000u;  // 1 hour
static const uint32_t kBankDefaultIntervalMs = 10000;

static const uint8_t kBankEntryBlackout = 0;
static const uint8_t kBankEntryImage = 1;
static const uint8_t kBankEntryGenerated = 2;

static const uint8_t kBankCmdEntry = 0;
static const uint8_t kBankCmdPause = 1;
static const uint8_t kBankCmdResume = 2;
static const uint8_t kBankCmdStop = 3;
static const uint8_t kBankEntryPayloadBytes = 9;

inline bool bankEntryRefValid(uint8_t kind, int ref) {
  if (kind == kBankEntryBlackout) return ref == 0;
  if (kind == kBankEntryImage) return ref >= 0 && ref <= 127;
  if (kind == kBankEntryGenerated) return ref >= 0 && ref <= 19;
  return false;
}

inline uint32_t bankClampDurationMs(uint32_t durationMs) {
  if (durationMs < kBankDurationMinMs) return kBankDurationMinMs;
  if (durationMs > kBankDurationMaxMs) return kBankDurationMaxMs;
  return durationMs;
}

// Next in-order index, or -1 when a non-looping bank has finished.
inline int bankNextIndexInOrder(uint8_t index, uint8_t count, bool loop) {
  if (count == 0) return -1;
  if (index + 1 < count) return (int)index + 1;
  return loop ? 0 : -1;
}

inline int bankPrevIndexInOrder(uint8_t index, uint8_t count, bool loop) {
  if (count == 0) return -1;
  if (index > 0) return (int)index - 1;
  return loop ? (int)count - 1 : -1;
}

// Random pick from the same bank. With more than one entry the current
// entry is not repeated back-to-back. randomValue is caller-supplied
// entropy so this stays host-testable.
inline int bankRandomIndex(uint8_t current, uint8_t count, uint32_t randomValue) {
  if (count == 0) return -1;
  if (count == 1) return 0;
  uint8_t pick = (uint8_t)(randomValue % (count - 1));
  if (pick >= current) pick++;
  return (int)pick;
}

inline bool bankEntryPayloadValid(const uint8_t* payload, uint16_t dataLen) {
  if (payload == 0 || dataLen < 1) return false;
  const uint8_t sub = payload[0];
  if (sub == kBankCmdPause || sub == kBankCmdResume || sub == kBankCmdStop) {
    return true;
  }
  if (sub != kBankCmdEntry || dataLen < kBankEntryPayloadBytes) return false;
  if (!bankEntryRefValid(payload[1], payload[2])) return false;
  const uint8_t index = payload[3];
  const uint8_t count = payload[4];
  if (count == 0 || count > kBankMaxEntries || index >= count) return false;
  const uint32_t durationMs = ((uint32_t)payload[5] << 24) |
                              ((uint32_t)payload[6] << 16) |
                              ((uint32_t)payload[7] << 8) | payload[8];
  return durationMs >= kBankDurationMinMs && durationMs <= kBankDurationMaxMs;
}

inline void bankBuildEntryPayload(uint8_t* out, uint8_t kind, uint8_t ref,
                                  uint8_t index, uint8_t count,
                                  uint32_t durationMs) {
  const uint32_t duration = bankClampDurationMs(durationMs);
  out[0] = kBankCmdEntry;
  out[1] = kind;
  out[2] = ref;
  out[3] = index;
  out[4] = count;
  out[5] = (uint8_t)(duration >> 24);
  out[6] = (uint8_t)(duration >> 16);
  out[7] = (uint8_t)(duration >> 8);
  out[8] = (uint8_t)duration;
}

#endif
