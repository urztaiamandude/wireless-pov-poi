#include <unity.h>

#include "FrameRate.h"

void testClampKeepsTheDocumentedRange() {
  TEST_ASSERT_EQUAL_UINT16(10, clampFrameRateFps(10));
  TEST_ASSERT_EQUAL_UINT16(50, clampFrameRateFps(50));
  TEST_ASSERT_EQUAL_UINT16(1000, clampFrameRateFps(1000));
}

void testClampRaisesValuesBelowTen() {
  TEST_ASSERT_EQUAL_UINT16(10, clampFrameRateFps(9));
  TEST_ASSERT_EQUAL_UINT16(10, clampFrameRateFps(1));
  TEST_ASSERT_EQUAL_UINT16(10, clampFrameRateFps(0));
  TEST_ASSERT_EQUAL_UINT16(10, clampFrameRateFps(-4));
}

void testClampCapsValuesAboveOneThousand() {
  TEST_ASSERT_EQUAL_UINT16(1000, clampFrameRateFps(1001));
  TEST_ASSERT_EQUAL_UINT16(1000, clampFrameRateFps(65535));
}

void testDelayFitsTheCachedByte() {
  TEST_ASSERT_EQUAL_UINT32(100, frameDelayMsFromFps(10));
  TEST_ASSERT_EQUAL_UINT32(20, frameDelayMsFromFps(50));
  TEST_ASSERT_EQUAL_UINT32(1, frameDelayMsFromFps(1000));
  TEST_ASSERT_EQUAL_UINT8(100, cachedFrameDelayFromFps(10));
  TEST_ASSERT_EQUAL_UINT8(1, cachedFrameDelayFromFps(1000));
  // Unclamped 1000/4 would be 250, which still fits a byte, but 1000/3
  // is 333 and 1000/1 is 1000. The clamp keeps the stored delay at 100.
  TEST_ASSERT_EQUAL_UINT8(100, cachedFrameDelayFromFps(4));
  TEST_ASSERT_EQUAL_UINT8(100, cachedFrameDelayFromFps(1));
}

void testLegacyDelayMatchesTheSameWindow() {
  TEST_ASSERT_EQUAL_UINT8(1, clampLegacyFrameDelayMs(0));
  TEST_ASSERT_EQUAL_UINT8(1, clampLegacyFrameDelayMs(1));
  TEST_ASSERT_EQUAL_UINT8(20, clampLegacyFrameDelayMs(20));
  TEST_ASSERT_EQUAL_UINT8(100, clampLegacyFrameDelayMs(100));
  TEST_ASSERT_EQUAL_UINT8(100, clampLegacyFrameDelayMs(200));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testClampKeepsTheDocumentedRange);
  RUN_TEST(testClampRaisesValuesBelowTen);
  RUN_TEST(testClampCapsValuesAboveOneThousand);
  RUN_TEST(testDelayFitsTheCachedByte);
  RUN_TEST(testLegacyDelayMatchesTheSameWindow);
  return UNITY_END();
}
