#include <unity.h>

#include "LedPower.h"

void testStripCountAndBudget() {
  TEST_ASSERT_EQUAL_UINT8(2, PHYSICAL_STRIP_COUNT);
  TEST_ASSERT_EQUAL_UINT32(3840, FULL_WHITE_MILLIAMPS);
  TEST_ASSERT_EQUAL_UINT32(3000, LED_MAX_CURRENT_MA);
  TEST_ASSERT_EQUAL_UINT32(1500, FASTLED_BUDGET_MILLIAMPS);
  TEST_ASSERT_EQUAL_UINT32(LED_MAX_CURRENT_MA, FASTLED_BUDGET_MILLIAMPS * PHYSICAL_STRIP_COUNT);
}

void testBrightnessCapStaysUnderThreeAmps() {
  TEST_ASSERT_EQUAL_UINT8(199, MAX_BRIGHTNESS);
  TEST_ASSERT_EQUAL_UINT32(2996, fullWhiteMilliAmps(MAX_BRIGHTNESS));
  TEST_ASSERT_TRUE(fullWhiteMilliAmps(MAX_BRIGHTNESS) <= LED_MAX_CURRENT_MA);
  TEST_ASSERT_EQUAL_UINT32(3011, fullWhiteMilliAmps(MAX_BRIGHTNESS + 1));
  TEST_ASSERT_TRUE(fullWhiteMilliAmps(MAX_BRIGHTNESS + 1) > LED_MAX_CURRENT_MA);
  TEST_ASSERT_EQUAL_UINT32(3840, fullWhiteMilliAmps(255));
}

void testClampBrightness() {
  TEST_ASSERT_EQUAL_UINT8(0, clampBrightness(0));
  TEST_ASSERT_EQUAL_UINT8(0, clampBrightness(-4));
  TEST_ASSERT_EQUAL_UINT8(128, clampBrightness(128));
  TEST_ASSERT_EQUAL_UINT8(199, clampBrightness(199));
  TEST_ASSERT_EQUAL_UINT8(199, clampBrightness(200));
  TEST_ASSERT_EQUAL_UINT8(199, clampBrightness(255));
  TEST_ASSERT_EQUAL_UINT8(199, clampBrightness(1000));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testStripCountAndBudget);
  RUN_TEST(testBrightnessCapStaysUnderThreeAmps);
  RUN_TEST(testClampBrightness);
  return UNITY_END();
}
