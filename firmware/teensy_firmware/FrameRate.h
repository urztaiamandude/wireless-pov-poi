/*
 * Frame-rate bounds shared by the ESP32 route, the Teensy 0x07 handler,
 * and the host test. No Arduino types.
 *
 * POST /api/framerate and UART 0x07 (two-byte FPS) accept 10–1000 FPS.
 * The Teensy delay is 1000/fps milliseconds. 1000 FPS is 1 ms, the
 * fastest delay the display loop will run. Below 10 FPS, 1000/fps no
 * longer fits in the ESP32's uint8 cachedFrameDelay.
 *
 * A one-byte 0x07 payload is a legacy delay in milliseconds. That delay
 * is clamped to 1–100 ms, the same window as 10–1000 FPS.
 */

#ifndef FRAME_RATE_H
#define FRAME_RATE_H

#include <stdint.h>

static const uint16_t kFrameRateMinFps = 10;
static const uint16_t kFrameRateMaxFps = 1000;
static const uint8_t kFrameDelayMinMs = 1;
static const uint8_t kFrameDelayMaxMs = 100;

inline uint16_t clampFrameRateFps(int32_t fps) {
  if (fps < (int32_t)kFrameRateMinFps) return kFrameRateMinFps;
  if (fps > (int32_t)kFrameRateMaxFps) return kFrameRateMaxFps;
  return (uint16_t)fps;
}

inline uint32_t frameDelayMsFromFps(uint16_t fps) {
  const uint16_t clamped = clampFrameRateFps((int32_t)fps);
  uint32_t delayMs = 1000u / (uint32_t)clamped;
  if (delayMs < kFrameDelayMinMs) delayMs = kFrameDelayMinMs;
  return delayMs;
}

inline uint8_t cachedFrameDelayFromFps(uint16_t fps) {
  return (uint8_t)frameDelayMsFromFps(fps);
}

inline uint8_t clampLegacyFrameDelayMs(uint8_t delayMs) {
  if (delayMs < kFrameDelayMinMs) return kFrameDelayMinMs;
  if (delayMs > kFrameDelayMaxMs) return kFrameDelayMaxMs;
  return delayMs;
}

#endif
