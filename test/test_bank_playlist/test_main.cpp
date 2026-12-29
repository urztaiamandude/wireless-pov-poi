#include <unity.h>

#include "BankPlaylist.h"

void testEntryRefs() {
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryBlackout, 0));
  TEST_ASSERT_FALSE(bankEntryRefValid(kBankEntryBlackout, 1));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryImage, 0));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryImage, 127));
  TEST_ASSERT_FALSE(bankEntryRefValid(kBankEntryImage, 128));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryGenerated, 4));   // Fire
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryGenerated, 18));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryGenerated, 19));  // One LED
  TEST_ASSERT_FALSE(bankEntryRefValid(kBankEntryGenerated, 20));
  TEST_ASSERT_FALSE(bankEntryRefValid(3, 0));
}

void testDurationClamp() {
  TEST_ASSERT_EQUAL_UINT32(kBankDurationMinMs, bankClampDurationMs(0));
  TEST_ASSERT_EQUAL_UINT32(10000, bankClampDurationMs(10000));
  TEST_ASSERT_EQUAL_UINT32(kBankDurationMaxMs, bankClampDurationMs(99999999u));
}

void testInOrderStepping() {
  TEST_ASSERT_EQUAL_INT(1, bankNextIndexInOrder(0, 3, true));
  TEST_ASSERT_EQUAL_INT(0, bankNextIndexInOrder(2, 3, true));
  TEST_ASSERT_EQUAL_INT(-1, bankNextIndexInOrder(2, 3, false));
  TEST_ASSERT_EQUAL_INT(0, bankPrevIndexInOrder(1, 3, true));
  TEST_ASSERT_EQUAL_INT(2, bankPrevIndexInOrder(0, 3, true));
  TEST_ASSERT_EQUAL_INT(-1, bankPrevIndexInOrder(0, 3, false));
  TEST_ASSERT_EQUAL_INT(-1, bankNextIndexInOrder(0, 0, true));
}

void testRandomAvoidsImmediateRepeat() {
  TEST_ASSERT_EQUAL_INT(-1, bankRandomIndex(0, 0, 7));
  TEST_ASSERT_EQUAL_INT(0, bankRandomIndex(0, 1, 7));
  for (uint32_t r = 0; r < 64; r++) {
    const int pick = bankRandomIndex(2, 5, r);
    TEST_ASSERT_TRUE(pick >= 0 && pick < 5);
    TEST_ASSERT_NOT_EQUAL_INT(2, pick);
  }
}

void testEntryPayloadRoundTrip() {
  uint8_t payload[kBankEntryPayloadBytes];
  bankBuildEntryPayload(payload, kBankEntryGenerated, 4, 2, 13, 10000);
  TEST_ASSERT_TRUE(bankEntryPayloadValid(payload, sizeof(payload)));
  TEST_ASSERT_EQUAL_UINT8(kBankCmdEntry, payload[0]);
  TEST_ASSERT_EQUAL_UINT8(4, payload[2]);

  payload[2] = 20;  // generated type out of range
  TEST_ASSERT_FALSE(bankEntryPayloadValid(payload, sizeof(payload)));
  payload[2] = 4;
  payload[3] = 13;  // index == count
  TEST_ASSERT_FALSE(bankEntryPayloadValid(payload, sizeof(payload)));
  payload[3] = 2;
  TEST_ASSERT_FALSE(bankEntryPayloadValid(payload, 8));  // short frame

  const uint8_t pause[] = {kBankCmdPause};
  const uint8_t stop[] = {kBankCmdStop};
  const uint8_t bad[] = {9};
  TEST_ASSERT_TRUE(bankEntryPayloadValid(pause, 1));
  TEST_ASSERT_TRUE(bankEntryPayloadValid(stop, 1));
  TEST_ASSERT_FALSE(bankEntryPayloadValid(bad, 1));
  TEST_ASSERT_FALSE(bankEntryPayloadValid(pause, 0));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(testEntryRefs);
  RUN_TEST(testDurationClamp);
  RUN_TEST(testInOrderStepping);
  RUN_TEST(testRandomAvoidsImmediateRepeat);
  RUN_TEST(testEntryPayloadRoundTrip);
  return UNITY_END();
}
