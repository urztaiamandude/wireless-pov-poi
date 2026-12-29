/*
 * Optional starter pictures, generated on the Teensy when the owner
 * asks to install them. Boot does not write these files.
 *
 * Formulas match scripts/generate_starter_bank.py and
 * firmware/esp32_firmware/webui/starterBank.ts. Roaring Fire pixels
 * come from RoaringFireData.h, which is that generator's seed-312
 * output (NumPy default_rng, BSD-3-Clause).
 *
 * Orientation: led 0 is the bottom of the picture (handle). Columns
 * wrap at 180 so the image tiles at the leash-poi angular pitch.
 *
 * Design inspiration only; no source copied:
 * - Open Pixel Poi (Mitch Lustig, GPL-3.0): patterns as images.
 *   https://github.com/Mitchlol/Open-Pixel-Poi
 */

#ifndef STARTER_IMAGES_H
#define STARTER_IMAGES_H

#include <math.h>
#include <stdint.h>
#include "ImageCatalog.h"
#include "RoaringFireData.h"

static const uint16_t kStarterColumns = 180;
static const uint16_t kStarterLeds = 32;

struct StarterRgb {
  uint8_t r;
  uint8_t g;
  uint8_t b;
};

inline StarterRgb starterHsv(float h, float s, float v) {
  h = h - floorf(h);
  const float hf = h * 6.0f;
  const int i = (int)hf;
  const float f = hf - (float)i;
  const float p = v * (1.0f - s);
  const float q = v * (1.0f - f * s);
  const float t = v * (1.0f - (1.0f - f) * s);
  float r = v, g = t, b = p;
  switch (i % 6) {
    case 0: r = v; g = t; b = p; break;
    case 1: r = q; g = v; b = p; break;
    case 2: r = p; g = v; b = t; break;
    case 3: r = p; g = q; b = v; break;
    case 4: r = t; g = p; b = v; break;
    default: r = v; g = p; b = q; break;
  }
  StarterRgb out;
  out.r = (uint8_t)(r * 255.0f);
  out.g = (uint8_t)(g * 255.0f);
  out.b = (uint8_t)(b * 255.0f);
  return out;
}

inline StarterRgb starterScale(StarterRgb c, float k) {
  if (k < 0.0f) k = 0.0f;
  if (k > 1.0f) k = 1.0f;
  StarterRgb out;
  out.r = (uint8_t)(c.r * k);
  out.g = (uint8_t)(c.g * k);
  out.b = (uint8_t)(c.b * k);
  return out;
}

inline StarterRgb starterMix(StarterRgb a, StarterRgb b, float k) {
  StarterRgb out;
  out.r = (uint8_t)(a.r + (b.r - a.r) * k);
  out.g = (uint8_t)(a.g + (b.g - a.g) * k);
  out.b = (uint8_t)(a.b + (b.b - a.b) * k);
  return out;
}

inline float starterStarBrightness(uint16_t column, uint16_t row) {
  uint32_t h = (uint32_t)column * kStarterLeds + row + 7u;
  h = (h ^ (h >> 16)) * 0x45d9f3bu;
  h = (h ^ (h >> 16)) * 0x45d9f3bu;
  h = h ^ (h >> 16);
  if (h % 1000u >= 45u) return 0.0f;
  return 0.35f + 0.65f * (float)((h / 1000u) % 1000u) / 999.0f;
}

inline const char* starterFontRow(char ch, uint8_t row) {
  static const char* const kN[7] = {"10001", "11001", "10101", "10011", "10001", "10001", "10001"};
  static const char* const kE[7] = {"11111", "10000", "11110", "10000", "11110", "10000", "11111"};
  static const char* const kB[7] = {"11110", "10001", "11110", "10001", "10001", "10001", "11110"};
  static const char* const kU[7] = {"10001", "10001", "10001", "10001", "10001", "10001", "01110"};
  static const char* const kL[7] = {"10000", "10000", "10000", "10000", "10000", "10000", "11111"};
  static const char* const kA[7] = {"01110", "10001", "10001", "11111", "10001", "10001", "10001"};
  static const char* const kS[7] = {"00000", "00000", "00000", "00000", "00000", "00000", "00000"};
  if (row > 6) row = 6;
  switch (ch) {
    case 'N': return kN[row];
    case 'E': return kE[row];
    case 'B': return kB[row];
    case 'U': return kU[row];
    case 'L': return kL[row];
    case 'A': return kA[row];
    default: return kS[row];
  }
}

inline StarterRgb starterPatternPixel(uint8_t index, uint16_t column, uint16_t led) {
  StarterRgb black = {0, 0, 0};
  if (index >= kStarterImageCount || led >= kStarterLeds) return black;
  const uint16_t c = (uint16_t)(column % kStarterColumns);
  const float t = (float)c / (float)kStarterColumns;
  const float u = (float)led / (float)(kStarterLeds - 1);

  if (index == 12) {
    const uint32_t i = ((uint32_t)c * kStarterLeds + led) * 3u;
    StarterRgb fire;
    fire.r = kRoaringFireRgb[i];
    fire.g = kRoaringFireRgb[i + 1];
    fire.b = kRoaringFireRgb[i + 2];
    return fire;
  }

  switch (index) {
    case 0: {  // Nebula Spiral
      const float v = (sinf((t * 3.0f - u * 2.2f) * 2.0f * (float)M_PI) + 1.0f) / 2.0f;
      StarterRgb base = {20, 0, 60};
      return starterMix(base, starterHsv(0.75f - 0.25f * v, 1.0f, 1.0f), powf(v, 1.5f));
    }
    case 1: {  // Aurora Curtain
      const float v = (sinf((t * 5.0f + sinf(u * 3.0f) * 0.3f) * 2.0f * (float)M_PI) + 1.0f) / 2.0f;
      StarterRgb a = {0, 255, 170};
      StarterRgb b = {0, 80, 255};
      return starterScale(starterMix(a, b, u), 0.25f + 0.75f * v * (1.0f - u * 0.4f));
    }
    case 2: {  // Checker Orbit
      StarterRgb on = {255, 180, 0};
      StarterRgb off = {30, 0, 80};
      return (((c / 10) + (led / 4)) % 2) ? on : off;
    }
    case 3: {  // Fire Ring
      const float v = (sinf(t * 2.0f * (float)M_PI * 7.0f + u * 9.0f) +
                       sinf(t * 2.0f * (float)M_PI * 13.0f - u * 5.0f)) / 4.0f + 0.5f;
      StarterRgb a = {120, 10, 0};
      StarterRgb b = {255, 200, 40};
      float k = v * (1.2f - u * 0.5f);
      if (k < 0.0f) k = 0.0f;
      if (k > 1.0f) k = 1.0f;
      return starterMix(a, b, k);
    }
    case 4:  // Split Spin
      return (u < 0.5f) ? starterHsv(t * 2.0f, 1.0f, 1.0f)
                        : starterHsv(t * 2.0f + 0.5f, 1.0f, 1.0f);
    case 5: {  // Starfield
      const float s = starterStarBrightness(c, led);
      StarterRgb star = {200, 220, 255};
      StarterRgb sky = {5, 5, 25};
      return s > 0.0f ? starterScale(star, s) : sky;
    }
    case 6: {  // Waveform
      const float center = 0.5f + 0.32f * sinf(t * 2.0f * (float)M_PI * 3.0f);
      StarterRgb cyan = {0, 255, 220};
      float k = 1.0f - fabsf(u - center) * 7.0f;
      if (k < 0.0f) k = 0.0f;
      return starterScale(cyan, k);
    }
    case 7: {  // Rainbow Strobe
      StarterRgb dark = {0, 0, 0};
      return ((c / 6) % 2 == 0) ? starterHsv(u * 0.85f, 1.0f, 1.0f) : dark;
    }
    case 8: {  // Mandala
      const float v = fabsf(sinf(t * 2.0f * (float)M_PI * 6.0f + u * (float)M_PI * 2.0f));
      const float ring = ((int)(u * 8.0f) % 2 == 0) ? 1.0f : 0.35f;
      return starterScale(starterHsv(0.08f + u * 0.25f, 1.0f, 1.0f), v * ring);
    }
    case 9: {  // Ocean Swell
      const float v = (sinf((t * 4.0f + u * 1.5f) * 2.0f * (float)M_PI) + 1.0f) / 2.0f;
      StarterRgb a = {0, 20, 90};
      StarterRgb b = {0, 220, 255};
      return starterMix(a, b, v);
    }
    case 10: {  // Sunset Bands
      static const StarterRgb bands[4] = {
        {255, 90, 40}, {255, 160, 60}, {200, 40, 120}, {70, 20, 140}};
      uint8_t band = (uint8_t)(u * 4.0f);
      if (band > 3) band = 3;
      return bands[band];
    }
    case 11: {  // NEBULA Text
      static const char word[] = "NEBULA ";
      const uint16_t cc = (uint16_t)((c / 2) % 42);
      const char ch = word[cc / 6];
      const uint8_t cx = (uint8_t)(cc % 6);
      if (led >= 6 && led <= 25 && cx < 5) {
        const uint8_t fontRow = (uint8_t)(((25 - led) / 20.0f) * 7.0f);
        if (starterFontRow(ch, fontRow)[cx] == '1') {
          return starterHsv(t + 0.55f, 1.0f, 1.0f);
        }
      }
      StarterRgb bg = {8, 0, 20};
      return bg;
    }
    default:
      return black;
  }
}

#endif
