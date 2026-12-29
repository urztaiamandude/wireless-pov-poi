/*
 * One LED (pattern type 19): nostalgia for a single-LED rave poi and
 * chemical lights. Original to this project; no source adapted.
 *
 * Only 1-3 adjacent display LEDs are lit, near the tip, and the rest
 * of the strip is black, so a spin traces one thin ring of light
 * instead of a POV picture. The center LED is full value and its two
 * neighbours are dimmer, which softens the point without widening it.
 * Colour starts at chemical-light green (FastLED hue 96) and cycles
 * slowly; pattern speed sets the cycle rate (speed 24 is about one
 * full hue cycle per minute, speed 0 holds green). Timing comes from
 * the synced millisecond clock, so paired poi match.
 *
 * No Arduino types: the sketch maps the result onto the display
 * window (sacrificial offset + display count) and FastLED applies the
 * global brightness / power caps on top.
 */

#ifndef ONE_LED_H
#define ONE_LED_H

#include <stdint.h>

static const uint8_t kOneLedPatternType = 19;
static const uint8_t kOneLedChemicalGreenHue = 96;
static const uint8_t kOneLedCenterScale = 255;
static const uint8_t kOneLedNeighborScale = 96;
// Hue steps per second = speed / 6 (speed 24 -> 4/s -> 64 s cycle).
static const uint32_t kOneLedHueDivisorMs = 6000;

struct OneLedFrame {
  uint8_t center;        // index within the display window
  uint8_t hue;           // FastLED hue 0-255
  uint8_t centerScale;   // 0-255 value scale for the center LED
  uint8_t neighborScale; // 0-255 value scale for adjacent LEDs
  bool hasNeighbors;     // false when the window is too small for 3
};

// displayLeds is the display window size (after sacrificial LEDs).
// nowMs is the synced clock; speed is the pattern speed byte.
inline OneLedFrame oneLedFrame(uint8_t displayLeds, uint32_t nowMs,
                               uint8_t speed) {
  OneLedFrame frame;
  frame.centerScale = kOneLedCenterScale;
  frame.neighborScale = kOneLedNeighborScale;
  frame.hasNeighbors = displayLeds >= 3;
  // Near the tip like the bulb on a cheap rave poi, with room for a
  // dim neighbour on each side. Tiny windows light their last LED.
  frame.center = frame.hasNeighbors
                     ? (uint8_t)(displayLeds - 2)
                     : (uint8_t)(displayLeds == 0 ? 0 : displayLeds - 1);
  const uint32_t hueSteps =
      (uint32_t)(((uint64_t)nowMs * (uint64_t)speed) / kOneLedHueDivisorMs);
  frame.hue = (uint8_t)(kOneLedChemicalGreenHue + (uint8_t)hueSteps);
  return frame;
}

#endif
