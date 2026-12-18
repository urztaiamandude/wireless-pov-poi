/*
 * Leash-poi column geometry. No Arduino types.
 *
 * The rotation center is the performer's hand, not any LED. See
 * "Spin geometry: leash poi, do not assume hub rotation" in AGENTS.md.
 * Do not stretch one image to 360 degrees, do not polar-map LED 0 as a
 * hub, and do not give each LED its own radius.
 *
 * column_seconds = degreesPerColumn / abs(degPerSec)
 * The column index wraps at the bitmap width, so the picture tiles.
 * Auto pitch: degrees = (ledPitchMm / radiusMm) * (180 / pi).
 *
 * kSpinLedPitchMm is 1000/144 mm (144 LEDs/m, 5050). At a 60 cm radius
 * that is 0.663 degrees, stored as 66 centidegrees (0.66 deg), about
 * 545 columns per revolution. The column index still wraps at the
 * bitmap width. A 32-LED frame is 140 bytes. APA102 at 6 MHz is about
 * 187 µs and SK9822 at 12 MHz is about 93 µs, both inside a 0.92 ms
 * column at 720 deg/s. The clocks live in LedChipset.h.
 */

#ifndef SPIN_GEOMETRY_H
#define SPIN_GEOMETRY_H

#include <stdint.h>

// 144 LEDs/m. The only LED pitch. Teensy, ESP32, and the host test use this.
static const float kSpinLedPitchMm = 1000.0f / 144.0f;
static const uint16_t kSpinColumnCentidegMin = 20;
static const uint16_t kSpinColumnCentidegMax = 1000;
static const uint32_t kSpinColumnMinUs = 500;
static const uint32_t kSpinColumnMaxUs = 50000;

inline uint16_t columnCentidegForRadius(uint8_t radiusCm) {
  const float radiusMm = (float)radiusCm * 10.0f;
  const float degrees = (kSpinLedPitchMm / radiusMm) * (180.0f / 3.14159265f);
  float centi = degrees * 100.0f + 0.5f;
  if (centi < (float)kSpinColumnCentidegMin) centi = (float)kSpinColumnCentidegMin;
  if (centi > (float)kSpinColumnCentidegMax) centi = (float)kSpinColumnCentidegMax;
  return (uint16_t)centi;
}

// 0 when the rate is under 1 deg/s. Otherwise microseconds, clamped.
inline uint32_t columnPeriodUsFor(float degreesPerColumn, float rateDegPerSec) {
  float rate = rateDegPerSec;
  if (rate < 0.0f) rate = -rate;
  if (rate < 1.0f) return 0;
  float us = (degreesPerColumn * 1000000.0f) / rate;
  if (us < (float)kSpinColumnMinUs) us = (float)kSpinColumnMinUs;
  if (us > (float)kSpinColumnMaxUs) us = (float)kSpinColumnMaxUs;
  return (uint32_t)(us + 0.5f);
}

// Next column in the bitmap. Width 0 stays at 0. Wrapping repeats the
// picture. It does not scale the bitmap to fill 360 degrees.
inline uint16_t nextImageColumn(uint16_t column, uint16_t width) {
  if (width == 0) return 0;
  return (uint16_t)((column + 1u) % width);
}

#endif
