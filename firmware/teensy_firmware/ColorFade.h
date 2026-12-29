/*
 * Smooth random solid-color fade across the whole strip.
 * No Arduino types. Pattern type 19 and the no-SD fallback share this.
 *
 * Each LED shows the same RGB. The fade walks from the current color to
 * the next target over kColorFadePeriodMs. FastLED brightness still
 * applies afterwards, and that brightness is clamped to MAX_BRIGHTNESS.
 */

#ifndef COLOR_FADE_H
#define COLOR_FADE_H

#include <stdint.h>

static const uint8_t kColorFadePatternType = 19;
static const uint32_t kColorFadePeriodMs = 4000;

struct ColorFadeState {
  uint8_t fromR, fromG, fromB;
  uint8_t toR, toG, toB;
  uint8_t curR, curG, curB;
  uint32_t startedMs;
  uint8_t seeded;
};

inline uint8_t colorFadeLerp(uint8_t a, uint8_t b, uint8_t t) {
  return (uint8_t)(a + (((int)b - (int)a) * (int)t) / 255);
}

inline void colorFadePickTarget(ColorFadeState* state, uint32_t randomValue) {
  if (state == 0) return;
  state->fromR = state->curR;
  state->fromG = state->curG;
  state->fromB = state->curB;
  state->toR = (uint8_t)(randomValue & 0xFF);
  state->toG = (uint8_t)((randomValue >> 8) & 0xFF);
  state->toB = (uint8_t)((randomValue >> 16) & 0xFF);
  // Keep the fallback visible: lift a near-black pick.
  if ((uint16_t)state->toR + state->toG + state->toB < 40) {
    state->toR = (uint8_t)(state->toR + 80);
    state->toG = (uint8_t)(state->toG + 40);
    state->toB = (uint8_t)(state->toB + 80);
  }
  state->startedMs = 0;
  state->seeded = 1;
}

inline void colorFadeBegin(ColorFadeState* state, uint32_t nowMs, uint32_t randomValue) {
  if (state == 0) return;
  state->curR = 0;
  state->curG = 0;
  state->curB = 0;
  colorFadePickTarget(state, randomValue);
  state->startedMs = nowMs;
}

inline void colorFadeStep(ColorFadeState* state, uint32_t nowMs, uint32_t randomValue) {
  if (state == 0) return;
  if (!state->seeded) colorFadeBegin(state, nowMs, randomValue);
  uint32_t elapsed = nowMs - state->startedMs;
  if (elapsed >= kColorFadePeriodMs) {
    state->curR = state->toR;
    state->curG = state->toG;
    state->curB = state->toB;
    colorFadePickTarget(state, randomValue);
    state->startedMs = nowMs;
    elapsed = 0;
  }
  const uint8_t t = (uint8_t)((elapsed * 255u) / kColorFadePeriodMs);
  state->curR = colorFadeLerp(state->fromR, state->toR, t);
  state->curG = colorFadeLerp(state->fromG, state->toG, t);
  state->curB = colorFadeLerp(state->fromB, state->toB, t);
}

#endif
