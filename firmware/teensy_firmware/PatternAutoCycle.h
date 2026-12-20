/*
 * Pattern-mode auto-cycle. No Arduino types.
 *
 * Mode 2 with index 0xFF walks the active pattern slots in order and
 * wraps. Inactive slots are skipped. The live slot is chosen from the
 * synced millisecond clock divided by the dwell, so two poi that share
 * the clock and the same active slots show the same pattern, including
 * after a Teensy reboot once UART 0x08 has latched again. Status and the
 * show heartbeat keep index 0xFF so auto-cycle stays on.
 *
 * CC_SET_PATTERN_ALL (BLE 0x06) is the Open-Pixel-Poi command that means
 * "play every stored pattern", by Mitch Lustig (GitHub Mitchlol). That
 * project is GPL-3.0. This header uses that idea only: cycle the slots
 * this firmware already stores. No Open-Pixel-Poi source is copied.
 * https://github.com/Mitchlol/Open-Pixel-Poi
 */

#ifndef PATTERN_AUTO_CYCLE_H
#define PATTERN_AUTO_CYCLE_H

#include <stdint.h>

static const uint8_t kPatternMode = 2;
static const uint8_t kPatternAutoCycleIndex = 0xFF;
static const uint8_t kPatternSlotCount = 19;
static const uint32_t kPatternAutoCycleDwellMs = 4000;
static const uint8_t kPatternAutoCycleNone = 0xFF;

inline bool patternAutoCycleRequested(uint8_t mode, uint8_t index) {
  return mode == kPatternMode && index == kPatternAutoCycleIndex;
}

inline bool patternSlotActive(const uint8_t* active, uint8_t count, uint8_t slot) {
  return active != 0 && slot < count && active[slot] != 0;
}

inline uint8_t firstActivePatternSlot(const uint8_t* active, uint8_t count) {
  if (active == 0) return kPatternAutoCycleNone;
  for (uint8_t i = 0; i < count; i++) {
    if (active[i] != 0) return i;
  }
  return kPatternAutoCycleNone;
}

// Next active slot after `current`, wrapping. If `current` is not a live
// slot, this is the first active slot. None active returns 0xFF.
inline uint8_t nextActivePatternSlot(const uint8_t* active, uint8_t count,
                                     uint8_t current) {
  if (active == 0 || count == 0) return kPatternAutoCycleNone;
  const uint8_t start = (current < count) ? (uint8_t)((current + 1) % count) : 0;
  for (uint8_t n = 0; n < count; n++) {
    const uint8_t slot = (uint8_t)((start + n) % count);
    if (active[slot] != 0) return slot;
  }
  return kPatternAutoCycleNone;
}

// Slot to show now. Restarts at the first active slot when the current
// one is missing or inactive. Does not advance the dwell timer.
inline uint8_t patternAutoCycleDisplaySlot(const uint8_t* active, uint8_t count,
                                           uint8_t currentSlot) {
  if (patternSlotActive(active, count, currentSlot)) return currentSlot;
  return firstActivePatternSlot(active, count);
}

inline uint8_t patternAutoCycleActiveCount(const uint8_t* active, uint8_t count) {
  if (active == 0) return 0;
  uint8_t n = 0;
  for (uint8_t i = 0; i < count; i++) {
    if (active[i] != 0) n++;
  }
  return n;
}

// Nth active slot, wrapping. None active returns 0xFF.
inline uint8_t patternAutoCycleNthActiveSlot(const uint8_t* active, uint8_t count,
                                             uint8_t nth) {
  const uint8_t n = patternAutoCycleActiveCount(active, count);
  if (n == 0) return kPatternAutoCycleNone;
  const uint8_t want = (uint8_t)(nth % n);
  uint8_t seen = 0;
  for (uint8_t i = 0; i < count; i++) {
    if (active[i] == 0) continue;
    if (seen == want) return i;
    seen++;
  }
  return kPatternAutoCycleNone;
}

// Live slot for this synced millisecond clock. A poi that joins late or
// whose Teensy reboots lands on the same slot as a peer with the same
// clock and the same active flags, after the next UART 0x08 latch.
inline uint8_t patternAutoCycleSlotAtTime(const uint8_t* active, uint8_t count,
                                          uint32_t nowMs, uint32_t dwellMs) {
  const uint8_t n = patternAutoCycleActiveCount(active, count);
  if (n == 0) return kPatternAutoCycleNone;
  const uint32_t dwell = (dwellMs == 0) ? 1u : dwellMs;
  const uint8_t nth = (uint8_t)((nowMs / dwell) % n);
  return patternAutoCycleNthActiveSlot(active, count, nth);
}

inline bool patternAutoCycleDwellElapsed(uint32_t nowMs, uint32_t lastSwitchMs,
                                         uint32_t dwellMs) {
  return (uint32_t)(nowMs - lastSwitchMs) >= dwellMs;
}

// Advance when the dwell has elapsed. Kept for the dwell tests. The
// sketch selects the live slot from patternAutoCycleSlotAtTime().
inline bool patternAutoCycleTick(const uint8_t* active, uint8_t count,
                                 uint32_t nowMs, uint32_t dwellMs,
                                 uint8_t* slot, uint32_t* lastSwitchMs) {
  if (slot == 0 || lastSwitchMs == 0) return false;

  const uint8_t showing = patternAutoCycleDisplaySlot(active, count, *slot);
  if (showing == kPatternAutoCycleNone) {
    const bool changed = *slot != kPatternAutoCycleNone;
    *slot = kPatternAutoCycleNone;
    return changed;
  }

  if (*slot != showing) {
    *slot = showing;
    *lastSwitchMs = nowMs;
    return true;
  }

  if (!patternAutoCycleDwellElapsed(nowMs, *lastSwitchMs, dwellMs)) return false;

  const uint8_t next = nextActivePatternSlot(active, count, *slot);
  *lastSwitchMs = nowMs;
  if (next == *slot) return false;
  *slot = next;
  return true;
}

// A repeated mode 2 / 0xFF command (heartbeat, duplicate write) must not
// restart the dwell. Entering auto-cycle from any other mode or index does.
inline bool patternAutoCycleShouldRestart(uint8_t oldMode, uint8_t oldIndex,
                                          uint8_t newMode, uint8_t newIndex) {
  if (!patternAutoCycleRequested(newMode, newIndex)) return false;
  return !patternAutoCycleRequested(oldMode, oldIndex);
}

#endif
