/*
 * LED current budget for two clocked strips on one data/clock pair.
 * APA102 is the default chipset. SK9822 uses this same 60 mA full-white
 * figure, so MAX_BRIGHTNESS stays 199. See LedChipset.h.
 *
 * NUM_LEDS stays 32. PHYSICAL_STRIP_COUNT is 2, so a full-white frame
 * draws twice what FastLED sees. The web UI copies MAX_BRIGHTNESS in
 * firmware/esp32_firmware/webui/displayLimits.ts.
 */

#ifndef LED_POWER_H
#define LED_POWER_H

#include <stdint.h>

// Strips wired in parallel on the same clock and data. Not the frame count.
static const uint8_t PHYSICAL_STRIP_COUNT = 2;
static const uint8_t LEDS_PER_STRIP = 32;
// 20 mA per channel, the figure the power docs use for these strips.
// Shared by the APA102 and SK9822 builds.
static const uint16_t MA_PER_LED_FULL_WHITE = 60;
// Real 5 V budget for both strips together. Under the 4 A bench supply
// and under the INA219 0.1 ohm full scale (about 3.2 A).
static const uint16_t LED_MAX_CURRENT_MA = 3000;

// 64 LEDs * 60 mA at brightness 255.
static const uint32_t FULL_WHITE_MILLIAMPS =
    (uint32_t)PHYSICAL_STRIP_COUNT * LEDS_PER_STRIP * MA_PER_LED_FULL_WHITE;

// current_mA = FULL_WHITE_MILLIAMPS * brightness / 255
// brightness <= 3000 * 255 / 3840 = 199.218, so 199.
// 199 -> 3840 * 199 / 255 = 2996 mA. 200 -> 3011 mA.
static const uint8_t MAX_BRIGHTNESS =
    (uint8_t)(((uint32_t)LED_MAX_CURRENT_MA * 255u) / FULL_WHITE_MILLIAMPS);

// FastLED sums the 32 frames it clocks. Passing LED_MAX_CURRENT_MA would
// allow about 6000 mA on the wires. Half the budget is the real 3000 mA.
static const uint32_t FASTLED_BUDGET_MILLIAMPS =
    (uint32_t)LED_MAX_CURRENT_MA / PHYSICAL_STRIP_COUNT;

static_assert(PHYSICAL_STRIP_COUNT == 2, "two strips share one data pair");
static_assert(FULL_WHITE_MILLIAMPS == 3840u, "64 * 60 mA");
static_assert(MAX_BRIGHTNESS == 199, "highest brightness under 3000 mA");
static_assert((FULL_WHITE_MILLIAMPS * MAX_BRIGHTNESS) / 255u <= LED_MAX_CURRENT_MA,
              "cap must stay under the budget");
static_assert((FULL_WHITE_MILLIAMPS * (MAX_BRIGHTNESS + 1u)) / 255u > LED_MAX_CURRENT_MA,
              "the next step must exceed the budget");
static_assert(FASTLED_BUDGET_MILLIAMPS == 1500u, "half of 3000 mA");
static_assert(FASTLED_BUDGET_MILLIAMPS * PHYSICAL_STRIP_COUNT == LED_MAX_CURRENT_MA,
              "the FastLED budget must cover both strips exactly");

inline uint32_t fullWhiteMilliAmps(uint8_t brightness) {
  return (FULL_WHITE_MILLIAMPS * brightness) / 255u;
}

inline uint8_t clampBrightness(int requested) {
  if (requested <= 0) return 0;
  if (requested > MAX_BRIGHTNESS) return MAX_BRIGHTNESS;
  return (uint8_t)requested;
}

#endif
