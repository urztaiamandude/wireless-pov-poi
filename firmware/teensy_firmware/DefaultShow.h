/*
 * Boot / idle fallback show. No Arduino types.
 *
 * When no bank or direct display command has taken over, the Teensy
 * plays every image on the SD card: 30 seconds each, next pick at
 * random, no immediate repeat when more than one file exists. Demo
 * pictures that live only in RAM do not count. An empty card or a
 * missing card falls back to the color-fade pattern.
 *
 * This clock lives on the Teensy so the show keeps running when the
 * ESP32 is absent or not responding.
 */

#ifndef DEFAULT_SHOW_H
#define DEFAULT_SHOW_H

#include <stdint.h>
#include "BankPlaylist.h"

static const uint32_t kDefaultShowHoldMs = 30000;

inline int defaultShowNextIndex(int current, uint8_t count, uint32_t randomValue) {
  if (count == 0) return -1;
  if (current < 0) return (int)(randomValue % count);
  return bankRandomIndex((uint8_t)current, count, randomValue);
}

inline int defaultShowPreloadIndex(int current, uint8_t count, uint32_t randomValue) {
  return defaultShowNextIndex(current, count, randomValue);
}

#endif
