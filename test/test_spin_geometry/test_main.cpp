#include <unity.h>

#include "SpinGeometry.h"

void testAutoPitchAt60cmIs159Centidegrees() {
  const uint16_t centi = columnCentidegForRadius(60);
  TEST_ASSERT_EQUAL_UINT16(159, centi);
}

void testColumnTimeIsDegreesOverRate() {
  const uint32_t us = columnPeriodUsFor(1.59f, 720.0f);
  TEST_ASSERT_UINT32_WITHIN(1, 2208, us);
  TEST_ASSERT_EQUAL_UINT32(us, columnPeriodUsFor(1.59f, -720.0f));
}

void testColumnTimeDoesNotStretchToOneRevolution() {
  const uint32_t tiled = columnPeriodUsFor(1.59f, 720.0f);
  const uint32_t stretched = columnPeriodUsFor(360.0f / 64.0f, 720.0f);
  TEST_ASSERT_TRUE(tiled < 3000);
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
  TEST_ASSERT_TRUE(64 * 1.59f < 360.0f);
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testAutoPitchAt60cmIs159Centidegrees);
  RUN_TEST(testColumnTimeIsDegreesOverRate);
  RUN_TEST(testColumnTimeDoesNotStretchToOneRevolution);
  RUN_TEST(testColumnIndexWrapsAtBitmapWidth);
  return UNITY_END();
}
