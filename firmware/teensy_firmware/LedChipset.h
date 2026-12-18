/*
 * LED chipset for the two clocked strips on DATA_PIN and CLOCK_PIN.
 * No Arduino types, so the native tests can check the selection.
 *
 * Select at most one compile-time define:
 *   POI_LED_APA102   (default) FastLED template APA102. The sketch does
 *                    not pass a clock, so the template default applies.
 *                    In FastLED 3.10 that default is DATA_RATE_MHZ(6).
 *   POI_LED_SK9822   FastLED template SK9822. Same 4-byte frame as APA102
 *                    (start 0x00000000, end 0xFFFFFFFF, 140 bytes for 32
 *                    LEDs). The sketch passes DATA_RATE_MHZ(kSk9822SpiMhz),
 *                    12 MHz, which is that template's default.
 *
 * Defining both is an error. Pins, NUM_LEDS, COLOR_ORDER, and
 * MAX_BRIGHTNESS do not change. Buck cutoff stays POI_BOARD_BREADBOARD
 * unless a board env sets POI_BOARD_CARRIER_V1.
 *
 * SK9822Controller is FastLED's, by Daniel Garcia. The 12 MHz SK9822
 * default (and the 6 MHz APA102 default) come from FastLED 3.7.6, while
 * Zach Vorhies was maintaining the library. That note cites Paul
 * Stoffregen's write-up of APA102 clock degradation along a strip:
 * https://www.pjrc.com/why-apa102-leds-have-trouble-at-24-mhz/
 * This header does not copy that driver or that article. It only
 * selects the controller. See CREDITS.md.
 */

#ifndef LED_CHIPSET_H
#define LED_CHIPSET_H

#include <stdint.h>

#if defined(POI_LED_APA102) && defined(POI_LED_SK9822)
#error "Select only one of POI_LED_APA102 or POI_LED_SK9822"
#endif

#if !defined(POI_LED_APA102) && !defined(POI_LED_SK9822)
#define POI_LED_APA102 1
#endif

enum LedChipsetId : uint8_t {
  kLedChipsetApa102 = 0,
  kLedChipsetSk9822 = 1
};

// Start frame 4 + 4 bytes per LED + end frame 4 * ((n / 32) + 1).
// 32 LEDs: 4 + 128 + 8 = 140. FastLED uses this size for both chipsets.
static const uint16_t kLedFrameBytes = 4u + (4u * 32u) + (4u * ((32u / 32u) + 1u));

// FastLED 3.10 template defaults. APA102 builds leave the rate off the
// addLeds call. SK9822 builds pass kSk9822SpiMhz.
static const uint8_t kApa102SpiMhz = 6;
static const uint8_t kSk9822SpiMhz = 12;

#if defined(POI_LED_SK9822)
static const LedChipsetId kLedChipset = kLedChipsetSk9822;
static const uint8_t kLedSpiMhz = kSk9822SpiMhz;
// FastLED's template name. Defined here, not in the sketch: PlatformIO's
// .ino converter does not evaluate #if, so two LED_TYPE defines in the
// sketch are both recorded and the later one wins.
#define LED_TYPE SK9822
#else
static const LedChipsetId kLedChipset = kLedChipsetApa102;
static const uint8_t kLedSpiMhz = kApa102SpiMhz;
#define LED_TYPE APA102
#endif

static_assert(kLedFrameBytes == 140, "32-LED clocked frame is 140 bytes");
static_assert(kApa102SpiMhz == 6, "APA102 clock stays FastLED's 6 MHz default");
static_assert(kSk9822SpiMhz == 12, "SK9822 clock stays FastLED's 12 MHz default");

// Integer microseconds for one 32-LED frame. 140*8/6 = 186, 140*8/12 = 93.
static inline uint32_t ledShiftMicrosAt(uint8_t mhz) {
  return ((uint32_t)kLedFrameBytes * 8u) / (uint32_t)mhz;
}

static inline uint32_t ledShiftMicros() {
  return ledShiftMicrosAt(kLedSpiMhz);
}

#endif
