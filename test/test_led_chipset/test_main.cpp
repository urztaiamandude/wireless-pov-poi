#include <unity.h>

#include "BuckBoardMode.h"
#include "LedChipset.h"
#include "LedPower.h"
#include "SpinGeometry.h"

// The native env defines neither chipset flag, so it is APA102.
// native_sk9822 defines POI_LED_SK9822 and takes the other branch.
static void testActiveChipsetMatchesBuildFlag(void) {
#if defined(POI_LED_SK9822)
  TEST_ASSERT_EQUAL_UINT8(kLedChipsetSk9822, kLedChipset);
  TEST_ASSERT_EQUAL_UINT8(kSk9822SpiMhz, kLedSpiMhz);
  TEST_ASSERT_EQUAL_UINT32(93, ledShiftMicros());
#else
  TEST_ASSERT_EQUAL_UINT8(kLedChipsetApa102, kLedChipset);
  TEST_ASSERT_EQUAL_UINT8(kApa102SpiMhz, kLedSpiMhz);
  TEST_ASSERT_EQUAL_UINT32(186, ledShiftMicros());
#endif
}

// Both clocks finish inside the fastest column and inside a 0.66 deg
// column at 720 deg/s. The brightness cap does not move with the chipset.
static void testBothClocksFitAndCapStays199(void) {
  TEST_ASSERT_EQUAL_UINT16(140, kLedFrameBytes);
  TEST_ASSERT_EQUAL_UINT8(6, kApa102SpiMhz);
  TEST_ASSERT_EQUAL_UINT8(12, kSk9822SpiMhz);
  TEST_ASSERT_EQUAL_UINT32(186, ledShiftMicrosAt(kApa102SpiMhz));
  TEST_ASSERT_EQUAL_UINT32(93, ledShiftMicrosAt(kSk9822SpiMhz));
  TEST_ASSERT_TRUE(ledShiftMicrosAt(kApa102SpiMhz) < kSpinColumnMinUs);
  TEST_ASSERT_TRUE(ledShiftMicrosAt(kSk9822SpiMhz) < kSpinColumnMinUs);

  const float degrees = columnCentidegForRadius(60) / 100.0f;
  const uint32_t columnUs = columnPeriodUsFor(degrees, 720.0f);
  TEST_ASSERT_UINT32_WITHIN(1, 917, columnUs);
  TEST_ASSERT_TRUE(ledShiftMicrosAt(kApa102SpiMhz) * 4u < columnUs);
  TEST_ASSERT_TRUE(ledShiftMicrosAt(kSk9822SpiMhz) * 4u < columnUs);

  TEST_ASSERT_EQUAL_UINT8(199, MAX_BRIGHTNESS);
  TEST_ASSERT_EQUAL_UINT32(3840, FULL_WHITE_MILLIAMPS);
}

// The LED flag does not change the buck cutoff. No board flag is breadboard.
static void testLedFlagDoesNotSelectCarrier(void) {
#if defined(POI_BOARD_CARRIER_V1)
  TEST_ASSERT_TRUE(kBuckCarrierLatch);
  TEST_ASSERT_EQUAL_UINT8(kBuckPinLow, buckBootDrive());
  TEST_ASSERT_EQUAL_UINT8(kBuckPinHigh, buckCutoffDrive());
#else
  TEST_ASSERT_FALSE(kBuckCarrierLatch);
  TEST_ASSERT_EQUAL_UINT8(kBuckPinHighZ, buckBootDrive());
  TEST_ASSERT_EQUAL_UINT8(kBuckPinLow, buckCutoffDrive());
#endif
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testActiveChipsetMatchesBuildFlag);
  RUN_TEST(testBothClocksFitAndCapStays199);
  RUN_TEST(testLedFlagDoesNotSelectCarrier);
  return UNITY_END();
}
