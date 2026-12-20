/*
 * BLE CC_SET_PATTERN payload mapping. No Arduino types.
 *
 * The opcode numbers (CC_SET_PATTERN 0x04, CC_SET_PATTERN_ALL 0x06) follow
 * the Open-Pixel-Poi BLE command list by Mitch Lustig (GitHub Mitchlol).
 * That project is GPL-3.0. This header uses the opcode names and the
 * "play every stored pattern" idea only. No Open-Pixel-Poi source is copied.
 * https://github.com/Mitchlol/Open-Pixel-Poi
 *
 * This poi's CC_SET_PATTERN body is not Open-Pixel-Poi's bitmap upload.
 * An 8-byte body is type-first:
 *   type, r1, g1, b1, r2, g2, b2, speed
 * and is stored in slot 0. A 9-byte body is already the Teensy layout:
 *   slot, type, r1, g1, b1, r2, g2, b2, speed
 * The Teensy receivePattern() reads that 9-byte form.
 */

#ifndef BLE_PATTERN_TRANSLATE_H
#define BLE_PATTERN_TRANSLATE_H

#include <stdint.h>
#include <string.h>

static const uint8_t kBleSetPatternOpcode = 0x04;
static const uint8_t kBleSetPatternAllOpcode = 0x06;
static const uint8_t kTeensyUploadPatternCmd = 0x03;
static const uint8_t kTeensySetModeCmd = 0x01;
static const uint8_t kTeensyPatternMode = 0x02;
static const uint8_t kBlePatternMaxIndex = 18;
static const uint8_t kBlePatternTypeFirstLen = 8;
static const uint8_t kTeensyPatternPayloadLen = 9;
static const uint8_t kBlePatternDefaultSlot = 0;
static const uint8_t kBlePatternAutoCycleIndex = 0xFF;

// Writes the 9-byte Teensy pattern body. Returns false when the BLE
// payload is neither the 8-byte type-first form nor a 9-byte slot-first
// form with slot and type in 0–18.
inline bool blePatternPayloadToTeensy(const uint8_t* blePayload, uint8_t bleLen,
                                      uint8_t out[9]) {
  if (blePayload == 0 || out == 0) return false;

  if (bleLen == kBlePatternTypeFirstLen) {
    if (blePayload[0] > kBlePatternMaxIndex) return false;
    out[0] = kBlePatternDefaultSlot;
    memcpy(out + 1, blePayload, kBlePatternTypeFirstLen);
    return true;
  }

  if (bleLen == kTeensyPatternPayloadLen) {
    if (blePayload[0] > kBlePatternMaxIndex) return false;
    if (blePayload[1] > kBlePatternMaxIndex) return false;
    memcpy(out, blePayload, kTeensyPatternPayloadLen);
    return true;
  }

  return false;
}

// Builds 0xFF 0x03 0x09 <9 bytes> 0xFE. Returns the frame length, or 0.
inline uint8_t bleSetPatternToUartFrame(const uint8_t* blePayload, uint8_t bleLen,
                                        uint8_t* frame, uint8_t frameCap) {
  if (frame == 0 || frameCap < 13) return 0;
  uint8_t body[9];
  if (!blePatternPayloadToTeensy(blePayload, bleLen, body)) return 0;
  frame[0] = 0xFF;
  frame[1] = kTeensyUploadPatternCmd;
  frame[2] = kTeensyPatternPayloadLen;
  memcpy(frame + 3, body, kTeensyPatternPayloadLen);
  frame[12] = 0xFE;
  return 13;
}

// CC_SET_PATTERN_ALL: mode 2, index 0xFF. The Teensy treats that index as
// auto-cycle across active pattern slots.
inline uint8_t bleSetPatternAllToUartFrame(uint8_t* frame, uint8_t frameCap) {
  if (frame == 0 || frameCap < 6) return 0;
  frame[0] = 0xFF;
  frame[1] = kTeensySetModeCmd;
  frame[2] = 0x02;
  frame[3] = kTeensyPatternMode;
  frame[4] = kBlePatternAutoCycleIndex;
  frame[5] = 0xFE;
  return 6;
}

#endif
