#include <unity.h>

#include "BuckBoardMode.h"

// Default build (no define) is the breadboard.
static void testDefaultIsBreadboard(void) {
#if !defined(POI_BOARD_CARRIER_V1)
  TEST_ASSERT_FALSE(kBuckCarrierLatch);
  TEST_ASSERT_EQUAL_UINT8(kBuckPinHighZ, buckBootDrive());
  TEST_ASSERT_EQUAL_UINT8(kBuckPinLow, buckCutoffDrive());
#else
  TEST_ASSERT_TRUE(kBuckCarrierLatch);
  TEST_ASSERT_EQUAL_UINT8(kBuckPinLow, buckBootDrive());
  TEST_ASSERT_EQUAL_UINT8(kBuckPinHigh, buckCutoffDrive());
#endif
}

// Neither mode ever boots with pin 2 HIGH.
static void testBootNeverHigh(void) {
  TEST_ASSERT_NOT_EQUAL(kBuckPinHigh, buckBootDrive());
}

// Breadboard cutoff is LOW; carrier cutoff is HIGH.
static void testCutoffLevelMatchesBoard(void) {
  if (kBuckCarrierLatch) {
    TEST_ASSERT_EQUAL_UINT8(kBuckPinHigh, buckCutoffDrive());
  } else {
    TEST_ASSERT_EQUAL_UINT8(kBuckPinLow, buckCutoffDrive());
  }
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testDefaultIsBreadboard);
  RUN_TEST(testBootNeverHigh);
  RUN_TEST(testCutoffLevelMatchesBoard);
  return UNITY_END();
}
