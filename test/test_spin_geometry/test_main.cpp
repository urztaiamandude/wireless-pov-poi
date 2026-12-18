#include <unity.h>

#include "LedChipset.h"
#include "SpinGeometry.h"

void testPitchIs144LedsPerMeter() {
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 6.944f, kSpinLedPitchMm);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 1000.0f / 144.0f, kSpinLedPitchMm);
}

void testAutoPitchAt60cmIs66Centidegrees() {
  const uint16_t centi = columnCentidegForRadius(60);
  TEST_ASSERT_EQUAL_UINT16(66, centi);
  const float columnsPerRev = 360.0f / (centi / 100.0f);
  TEST_ASSERT_TRUE(columnsPerRev > 540.0f);
  TEST_ASSERT_TRUE(columnsPerRev < 550.0f);
}

void testColumnTimeIsDegreesOverRate() {
  const float degrees = columnCentidegForRadius(60) / 100.0f;
  const uint32_t us = columnPeriodUsFor(degrees, 720.0f);
  TEST_ASSERT_UINT32_WITHIN(1, 917, us);
  TEST_ASSERT_TRUE(us > kSpinColumnMinUs);
  TEST_ASSERT_EQUAL_UINT32(us, columnPeriodUsFor(degrees, -720.0f));
  // 140 bytes on the wire. APA102 at 6 MHz is 186 µs. The active
  // chipset (APA102 here, SK9822 when that flag is set) also fits.
  TEST_ASSERT_EQUAL_UINT32(186, ledShiftMicrosAt(kApa102SpiMhz));
  TEST_ASSERT_TRUE(ledShiftMicros() * 4u < us);
}

void testColumnTimeDoesNotStretchToOneRevolution() {
  const float degrees = columnCentidegForRadius(60) / 100.0f;
  const uint32_t tiled = columnPeriodUsFor(degrees, 720.0f);
  const uint32_t stretched = columnPeriodUsFor(360.0f / 64.0f, 720.0f);
  TEST_ASSERT_TRUE(tiled < 1500);
  TEST_ASSERT_TRUE(stretched > 7000);
  TEST_ASSERT_TRUE(tiled < stretched);
}

void testColumnIndexWrapsAtBitmapWidth() {
  uint16_t column = 0;
  for (uint16_t step = 0; step < 64; step++) {
    column = nextImageColumn(column, 64);
  }
  TEST_ASSERT_EQUAL_UINT16(0, column);
  TEST_ASSERT_EQUAL_UINT16(0, nextImageColumn(63, 64));
  TEST_ASSERT_EQUAL_UINT16(256, nextImageColumn(255, 400));
  TEST_ASSERT_EQUAL_UINT16(0, nextImageColumn(399, 400));
  const float degrees = columnCentidegForRadius(60) / 100.0f;
  TEST_ASSERT_TRUE(64.0f * degrees < 360.0f);
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testPitchIs144LedsPerMeter);
  RUN_TEST(testAutoPitchAt60cmIs66Centidegrees);
  RUN_TEST(testColumnTimeIsDegreesOverRate);
  RUN_TEST(testColumnTimeDoesNotStretchToOneRevolution);
  RUN_TEST(testColumnIndexWrapsAtBitmapWidth);
  return UNITY_END();
}
