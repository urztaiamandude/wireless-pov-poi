/*
 * Fire2012-style heat simulation for pattern 4.
 *
 * Adapted from Mark Kriegsman's Fire2012 example in FastLED
 * (https://github.com/FastLED/FastLED, MIT). Cooling, upward drift, and
 * random sparks at the base are that algorithm. This header adds leash-poi
 * orientation, a 50–80 Hz step gate, and gyro / audio modulation. No
 * FastLED source is copied. Daniel Garcia maintains FastLED.
 *
 * LED orientation: LED 0 (g_displayLedStart) is the bottom of the picture
 * and the handle-side end of the strip. The last display LED is the top
 * and the free tip. Heat ignites at the handle and drifts toward the tip,
 * so a faster spin stretches the flame outward along the leash radius.
 * The hand is the center of rotation, not LED 0. See AGENTS.md.
 *
 * The physics step is independent of the POV refresh. Display can run at
 * 500–1000 Hz; this simulation steps about every 16 ms (~62 Hz) so the
 * flame stays readable on 32 LEDs. After a stall the caller takes one
 * step and stamps the clock with now, so missed intervals are not replayed
 * as a burst.
 *
 * Cooling, sparking, and heat use saturating 8-bit math so a large gyro
 * or audio boost cannot wrap a uint8_t.
 *
 * No Arduino types. The sketch supplies heat[], the display range, the
 * pattern speed, gyro rate, and audio level / beat.
 */

#ifndef FIRE_SIM_H
#define FIRE_SIM_H

#include <stdint.h>

static const uint8_t kFireHeatCells = 32;
static const uint32_t kFireStepPeriodMs = 16;
static const uint8_t kFireCoolingBase = 55;
static const uint8_t kFireCoolingMin = 16;
static const uint8_t kFireCoolingMax = 80;
static const uint8_t kFireSparkingMax = 255;
static const float kFireSpinFullDps = 720.0f;
static const uint8_t kFireSpinCoolDrop = 32;
static const uint8_t kFireAudioCoolDrop = 18;
static const uint8_t kFireSpinSparkBoost = 90;
static const uint8_t kFireAudioSparkBoost = 100;
static const uint8_t kFireBeatSparkBoost = 70;
static const uint8_t kFireBeatHeatBoost = 80;

inline uint8_t fireQAdd8(uint8_t a, uint8_t b) {
  const uint16_t sum = (uint16_t)a + (uint16_t)b;
  return (sum > 255u) ? (uint8_t)255 : (uint8_t)sum;
}

inline uint8_t fireQSub8(uint8_t a, uint8_t b) {
  return (b > a) ? (uint8_t)0 : (uint8_t)(a - b);
}

inline uint8_t fireScale8(uint8_t amount, uint8_t scale) {
  return (uint8_t)(((uint16_t)amount * (uint16_t)scale) / 255u);
}

inline uint8_t fireClampU8(int value, uint8_t lo, uint8_t hi) {
  if (value < (int)lo) return lo;
  if (value > (int)hi) return hi;
  return (uint8_t)value;
}

// 0 when the gyro has no fresh sample. Otherwise 0–255 from the absolute
// spin rate, saturating at kFireSpinFullDps (2 rev/s, the design spin).
inline uint8_t fireSpinAmount(float absDegPerSec, bool freshSample) {
  if (!freshSample) return 0;
  if (absDegPerSec < 0.0f) absDegPerSec = -absDegPerSec;
  if (absDegPerSec <= 0.0f) return 0;
  if (absDegPerSec >= kFireSpinFullDps) return 255;
  const float scaled = (absDegPerSec / kFireSpinFullDps) * 255.0f + 0.5f;
  if (scaled >= 255.0f) return 255;
  return (uint8_t)scaled;
}

inline uint8_t fireCooling(uint8_t spinAmount, uint8_t audioAmount) {
  uint8_t drop = fireScale8(spinAmount, kFireSpinCoolDrop);
  drop = fireQAdd8(drop, fireScale8(audioAmount, kFireAudioCoolDrop));
  const uint8_t cooling = fireQSub8(kFireCoolingBase, drop);
  return fireClampU8(cooling, kFireCoolingMin, kFireCoolingMax);
}

inline uint8_t fireSparking(uint8_t patternSpeed, uint8_t spinAmount,
                            uint8_t audioAmount, bool beat) {
  uint8_t sparking = patternSpeed;
  sparking = fireQAdd8(sparking, fireScale8(spinAmount, kFireSpinSparkBoost));
  sparking = fireQAdd8(sparking, fireScale8(audioAmount, kFireAudioSparkBoost));
  if (beat) sparking = fireQAdd8(sparking, kFireBeatSparkBoost);
  return sparking;
}

// True on the first call, then once per kFireStepPeriodMs. A late call
// still returns true once; it does not report the missed steps.
inline bool fireStepDue(uint32_t nowMs, uint32_t lastStepMs, bool started) {
  if (!started) return true;
  return (uint32_t)(nowMs - lastStepMs) >= kFireStepPeriodMs;
}

struct FireRng {
  uint32_t state;
};

inline void fireRngSeed(FireRng* rng, uint32_t seed) {
  if (rng == 0) return;
  rng->state = (seed == 0) ? 0xA341316Cu : seed;
}

inline uint8_t fireRng8(FireRng* rng) {
  if (rng == 0) return 0;
  uint32_t x = rng->state;
  x ^= x << 13;
  x ^= x >> 17;
  x ^= x << 5;
  rng->state = x;
  return (uint8_t)x;
}

// Inclusive lo, exclusive hi, matching FastLED random8(lo, hi) when hi > lo.
inline uint8_t fireRngRange(FireRng* rng, uint8_t lo, uint8_t hi) {
  if (hi <= lo) return lo;
  const uint8_t span = (uint8_t)(hi - lo);
  return (uint8_t)(lo + (fireRng8(rng) % span));
}

inline void fireClearHeat(uint8_t* heat, uint8_t cells) {
  if (heat == 0) return;
  for (uint8_t i = 0; i < cells; i++) heat[i] = 0;
}

// One Fire2012 step over the display range. start is the handle / bottom
// LED. count is g_displayLeds. Heat outside that range is left alone.
inline void fireStep(uint8_t* heat, uint8_t cells, uint8_t start, uint8_t count,
                     uint8_t cooling, uint8_t sparking, bool beat, FireRng* rng) {
  if (heat == 0 || count == 0 || start >= cells) return;
  uint8_t end = (uint8_t)(start + count);
  if (end > cells) end = cells;
  if (end <= start) return;

  const uint8_t displayCount = (uint8_t)(end - start);
  uint16_t coolMax = ((uint16_t)cooling * 10u) / displayCount + 2u;
  if (coolMax > 255u) coolMax = 255u;

  for (uint8_t i = start; i < end; i++) {
    const uint8_t cool =
        (coolMax == 0) ? 0 : (uint8_t)(fireRng8(rng) % (uint8_t)coolMax);
    heat[i] = fireQSub8(heat[i], cool);
  }

  if (displayCount >= 3) {
    for (int i = (int)end - 1; i >= (int)start + 2; i--) {
      const uint16_t drifted = (uint16_t)heat[i - 1] + (uint16_t)heat[i - 2] +
                               (uint16_t)heat[i - 2];
      heat[i] = (uint8_t)(drifted / 3u);
    }
  }

  if (fireRng8(rng) < sparking) {
    const uint8_t sparkSpan = (displayCount < 3) ? displayCount : 3;
    const uint8_t y = (uint8_t)(start + fireRngRange(rng, 0, sparkSpan));
    uint8_t spark = fireRngRange(rng, 160, 255);
    if (beat) spark = fireQAdd8(spark, kFireBeatHeatBoost);
    heat[y] = fireQAdd8(heat[y], spark);
  } else if (beat) {
    heat[start] = fireQAdd8(heat[start], kFireBeatHeatBoost);
  }
}

#endif
