/*
 * Bank playlist bounds, entry references, playback stepping, and the
 * UART 0x18 payload. No Arduino types: the Teensy sketch, the ESP32
 * sketch, and the host test share this header.
 *
 * A bank is a saved playlist of SD image ids and generated patterns.
 * Saved banks live on the Teensy SD card (/poi_banks/banks.json). The
 * ESP32 owns the entry clock and cues one entry at a time with UART
 * 0x18. Image entries name a stable file stem so adding or reordering
 * pictures does not retarget the playlist.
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
 *   entry: [0][kind][index][count][durationMs BE32][ref][idLen][id...]
 *   pause: [1]   resume: [2]   stop: [3]   preload: [4][idLen][id...]
 * kind: 0 = blackout (ref 0, idLen 0),
 *       1 = SD image (ref unused, id = file stem),
 *       2 = generated pattern type (ref 0-19; 4 Fire, 11 VU meter,
 *           13 audio rainbow, 15 audio sparkle, 19 color fade)
 * durationMs is how long the ESP32 clock holds this entry.
 */

#ifndef BANK_PLAYLIST_H
#define BANK_PLAYLIST_H

#include <stdint.h>
#include "ImageCatalog.h"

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
static const uint8_t kBankCmdPreload = 4;
static const uint8_t kBankEntryHeaderBytes = 10;  // through idLen, before id

inline bool bankEntryRefValid(uint8_t kind, int ref) {
  if (kind == kBankEntryBlackout) return ref == 0;
  if (kind == kBankEntryImage) return true;  // image uses the id string
  if (kind == kBankEntryGenerated) return ref >= 0 && ref <= 19;
  return false;
}

inline uint32_t bankClampDurationMs(uint32_t durationMs) {
  if (durationMs < kBankDurationMinMs) return kBankDurationMinMs;
  if (durationMs > kBankDurationMaxMs) return kBankDurationMaxMs;
  return durationMs;
}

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

inline int bankRandomIndex(uint8_t current, uint8_t count, uint32_t randomValue) {
  if (count == 0) return -1;
  if (count == 1) return 0;
  uint8_t pick = (uint8_t)(randomValue % (count - 1));
  if (pick >= current) pick++;
  return (int)pick;
}

inline uint32_t bankEntryDurationMs(uint32_t bankDefaultMs, int hasOverride,
                                    uint32_t overrideMs) {
  if (hasOverride) return bankClampDurationMs(overrideMs);
  return bankClampDurationMs(bankDefaultMs);
}

inline bool bankEntryPayloadValid(const uint8_t* payload, uint16_t dataLen) {
  if (payload == 0 || dataLen < 1) return false;
  const uint8_t sub = payload[0];
  if (sub == kBankCmdPause || sub == kBankCmdResume || sub == kBankCmdStop) {
    return dataLen == 1;
  }
  if (sub == kBankCmdPreload) {
    if (dataLen < 2) return false;
    const uint8_t idLen = payload[1];
    if (dataLen != (uint16_t)(2u + idLen)) return false;
    return imageIdIsValid((const char*)(payload + 2), idLen);
  }
  if (sub != kBankCmdEntry || dataLen < kBankEntryHeaderBytes) return false;
  const uint8_t kind = payload[1];
  const uint8_t index = payload[2];
  const uint8_t count = payload[3];
  if (count == 0 || count > kBankMaxEntries || index >= count) return false;
  const uint32_t durationMs = ((uint32_t)payload[4] << 24) |
                              ((uint32_t)payload[5] << 16) |
                              ((uint32_t)payload[6] << 8) | payload[7];
  if (durationMs < kBankDurationMinMs || durationMs > kBankDurationMaxMs) {
    return false;
  }
  const uint8_t ref = payload[8];
  const uint8_t idLen = payload[9];
  if (dataLen != (uint16_t)(kBankEntryHeaderBytes + idLen)) return false;
  if (kind == kBankEntryImage) {
    return imageIdIsValid((const char*)(payload + 10), idLen);
  }
  if (idLen != 0) return false;
  return bankEntryRefValid(kind, ref);
}

inline uint8_t bankBuildEntryPayload(uint8_t* out, uint8_t outCap, uint8_t kind,
                                     uint8_t ref, uint8_t index, uint8_t count,
                                     uint32_t durationMs, const char* imageId,
                                     uint8_t imageIdLen) {
  if (out == 0) return 0;
  const uint8_t idLen = (kind == kBankEntryImage) ? imageIdLen : 0;
  const uint8_t need = (uint8_t)(kBankEntryHeaderBytes + idLen);
  if (outCap < need) return 0;
  if (kind == kBankEntryImage &&
      !imageIdIsValid(imageId, imageIdLen)) {
    return 0;
  }
  const uint32_t duration = bankClampDurationMs(durationMs);
  out[0] = kBankCmdEntry;
  out[1] = kind;
  out[2] = index;
  out[3] = count;
  out[4] = (uint8_t)(duration >> 24);
  out[5] = (uint8_t)(duration >> 16);
  out[6] = (uint8_t)(duration >> 8);
  out[7] = (uint8_t)duration;
  out[8] = (kind == kBankEntryImage) ? 0 : ref;
  out[9] = idLen;
  for (uint8_t i = 0; i < idLen; i++) out[10 + i] = (uint8_t)imageId[i];
  return need;
}

inline uint8_t bankBuildPreloadPayload(uint8_t* out, uint8_t outCap,
                                       const char* imageId, uint8_t imageIdLen) {
  if (out == 0 || !imageIdIsValid(imageId, imageIdLen)) return 0;
  const uint8_t need = (uint8_t)(2u + imageIdLen);
  if (outCap < need) return 0;
  out[0] = kBankCmdPreload;
  out[1] = imageIdLen;
  for (uint8_t i = 0; i < imageIdLen; i++) out[2 + i] = (uint8_t)imageId[i];
  return need;
}

#endif
