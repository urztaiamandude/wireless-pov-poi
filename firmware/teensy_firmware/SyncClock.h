/*
 * UART 0x08 clock latch. No Arduino types.
 *
 * ESP-NOW aligns the two ESP32 clocks. The Teensy millis() counter starts
 * on its own boot, so adding an ESP32 offset to Teensy millis() only
 * matches while both chips on that poi have the same uptime. A Teensy
 * reset breaks that.
 *
 * 0x08 therefore carries the ESP32 synced millisecond clock. The Teensy
 * stores offset = received - millis() at the moment of the write. Later,
 * millis() + offset tracks that ESP32 clock, including after a Teensy
 * reboot once the next 0x08 arrives. Payload 0 clears the offset.
 */

#ifndef SYNC_CLOCK_H
#define SYNC_CLOCK_H

#include <stdint.h>

// 0 is the clear sentinel. A synced clock of exactly 0 is sent as 1.
inline int32_t syncClockWireMs(int32_t espMillis, int32_t offsetMs) {
  const int32_t synced = espMillis + offsetMs;
  return (synced == 0) ? 1 : synced;
}

inline int32_t syncClockLatchOffset(int32_t receivedMs, uint32_t teensyMillis) {
  if (receivedMs == 0) return 0;
  return receivedMs - (int32_t)teensyMillis;
}

inline uint32_t syncClockNowMs(uint32_t teensyMillis, int32_t offset) {
  return (uint32_t)((int32_t)teensyMillis + offset);
}

#endif
