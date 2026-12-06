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
 */

#ifndef SPIN_GEOMETRY_H
#define SPIN_GEOMETRY_H

#include <stdint.h>

static const float kSpinLedPitchMm = 1000.0f / 60.0f;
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
