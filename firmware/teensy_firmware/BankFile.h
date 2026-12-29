/*
 * Bank playlist file on the Teensy SD card.
 *
 * Path: /poi_banks/banks.json, with banks.tmp and banks.bak beside it.
 * The ESP32 reads and writes the JSON over UART 0x19. SPIFFS uploadfs
 * does not touch this file.
 *
 * Atomic replace matches the sequence store: write tmp, keep the last
 * good file as bak, then install tmp. Boot recovers tmp or bak when
 * banks.json is missing.
 *
 * No Arduino types.
 */

#ifndef BANK_FILE_H
#define BANK_FILE_H

#include <stdint.h>

static const char kBankDir[] = "/poi_banks";
static const char kBankFile[] = "/poi_banks/banks.json";
static const char kBankTmp[] = "/poi_banks/banks.tmp";
static const char kBankBak[] = "/poi_banks/banks.bak";
static const uint16_t kBankFileMaxBytes = 24000;
static const uint8_t kBankChunkMax = 200;

static const uint8_t kBankFileOpRead = 0;
static const uint8_t kBankFileOpWriteBegin = 1;
static const uint8_t kBankFileOpWriteChunk = 2;
static const uint8_t kBankFileOpWriteCommit = 3;
static const uint8_t kBankFileOpInstallStarters = 4;

inline bool bankFileReadPayloadValid(const uint8_t* payload, uint8_t len) {
  return payload != 0 && len >= 4 && payload[0] == kBankFileOpRead;
}

inline uint16_t bankFileReadOffset(const uint8_t* payload) {
  return (uint16_t)(((uint16_t)payload[1] << 8) | payload[2]);
}

inline uint8_t bankFileReadMax(const uint8_t* payload) {
  uint8_t maxLen = payload[3];
  if (maxLen == 0 || maxLen > kBankChunkMax) maxLen = kBankChunkMax;
  return maxLen;
}

inline bool bankFileWriteLenValid(uint16_t len) {
  return len > 0 && len <= kBankFileMaxBytes;
}

inline bool bankFileChunkFits(uint16_t offset, uint8_t n, uint16_t writeLen) {
  if (!bankFileWriteLenValid(writeLen)) return false;
  const uint32_t end = (uint32_t)offset + (uint32_t)n;
  return end <= writeLen && end <= kBankFileMaxBytes;
}

#endif
