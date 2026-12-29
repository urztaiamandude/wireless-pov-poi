#include <unity.h>

#include "OneLed.h"

void testTypeAndChemicalGreenStart() {
  TEST_ASSERT_EQUAL_UINT8(19, kOneLedPatternType);
  const OneLedFrame frame = oneLedFrame(32, 0, 24);
  TEST_ASSERT_EQUAL_UINT8(kOneLedChemicalGreenHue, frame.hue);
}

void testCenterNearTipWithDimNeighbors() {
  const OneLedFrame frame = oneLedFrame(32, 0, 24);
  TEST_ASSERT_EQUAL_UINT8(30, frame.center);  // neighbours at 29 and 31
  TEST_ASSERT_TRUE(frame.hasNeighbors);
  TEST_ASSERT_EQUAL_UINT8(255, frame.centerScale);
  TEST_ASSERT_TRUE(frame.neighborScale > 0);
  TEST_ASSERT_TRUE(frame.neighborScale < frame.centerScale);
}

void testSmallWindowsStayInBounds() {
  const OneLedFrame three = oneLedFrame(3, 0, 24);
  TEST_ASSERT_EQUAL_UINT8(1, three.center);
  TEST_ASSERT_TRUE(three.hasNeighbors);

  const OneLedFrame two = oneLedFrame(2, 0, 24);
  TEST_ASSERT_EQUAL_UINT8(1, two.center);
  TEST_ASSERT_FALSE(two.hasNeighbors);

  const OneLedFrame one = oneLedFrame(1, 0, 24);
  TEST_ASSERT_EQUAL_UINT8(0, one.center);
  TEST_ASSERT_FALSE(one.hasNeighbors);

  const OneLedFrame none = oneLedFrame(0, 0, 24);
  TEST_ASSERT_EQUAL_UINT8(0, none.center);
  TEST_ASSERT_FALSE(none.hasNeighbors);
}

void testHueCycleDrivenBySpeed() {
  // Speed 0 holds chemical green.
  TEST_ASSERT_EQUAL_UINT8(kOneLedChemicalGreenHue,
                          oneLedFrame(32, 3600000, 0).hue);
  // Speed 24: 4 hue steps/s, so +60 after 15 s, full cycle in 64 s.
  TEST_ASSERT_EQUAL_UINT8(kOneLedChemicalGreenHue + 60,
                          oneLedFrame(32, 15000, 24).hue);
  TEST_ASSERT_EQUAL_UINT8(kOneLedChemicalGreenHue,
                          oneLedFrame(32, 64000, 24).hue);
  // Faster speed cycles faster; hue wraps as a byte.
  TEST_ASSERT_TRUE(oneLedFrame(32, 1000, 255).hue !=
                   oneLedFrame(32, 1000, 24).hue);
}

void testDeterministicForSyncedClock() {
  const OneLedFrame a = oneLedFrame(32, 123456, 24);
  const OneLedFrame b = oneLedFrame(32, 123456, 24);
  TEST_ASSERT_EQUAL_UINT8(a.center, b.center);
  TEST_ASSERT_EQUAL_UINT8(a.hue, b.hue);
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testTypeAndChemicalGreenStart);
  RUN_TEST(testCenterNearTipWithDimNeighbors);
  RUN_TEST(testSmallWindowsStayInBounds);
  RUN_TEST(testHueCycleDrivenBySpeed);
  RUN_TEST(testDeterministicForSyncedClock);
  return UNITY_END();
}
