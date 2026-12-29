#include <unity.h>
#include <string.h>

#include "BankPlaylist.h"
#include "BankFile.h"
#include "DefaultShow.h"
#include "ColorFade.h"
#include "ImageStoreLogic.h"

void testEntryRefs() {
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryBlackout, 0));
  TEST_ASSERT_FALSE(bankEntryRefValid(kBankEntryBlackout, 1));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryImage, 0));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryGenerated, 4));
  TEST_ASSERT_TRUE(bankEntryRefValid(kBankEntryGenerated, 19));
  TEST_ASSERT_FALSE(bankEntryRefValid(kBankEntryGenerated, 20));
  TEST_ASSERT_FALSE(bankEntryRefValid(3, 0));
}

void testDurationClamp() {
  TEST_ASSERT_EQUAL_UINT32(kBankDurationMinMs, bankClampDurationMs(0));
  TEST_ASSERT_EQUAL_UINT32(10000, bankClampDurationMs(10000));
  TEST_ASSERT_EQUAL_UINT32(kBankDurationMaxMs, bankClampDurationMs(99999999u));
  TEST_ASSERT_EQUAL_UINT32(5000, bankEntryDurationMs(10000, 1, 5000));
  TEST_ASSERT_EQUAL_UINT32(10000, bankEntryDurationMs(10000, 0, 5000));
  // No override follows a later change of the bank default.
  TEST_ASSERT_EQUAL_UINT32(15000, bankEntryDurationMs(15000, 0, 5000));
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

void testGeneratedPayloadRoundTrip() {
  uint8_t payload[16];
  const uint8_t n = bankBuildEntryPayload(payload, sizeof(payload), kBankEntryGenerated,
                                          4, 2, 13, 10000, 0, 0);
  TEST_ASSERT_EQUAL_UINT8(10, n);
  TEST_ASSERT_TRUE(bankEntryPayloadValid(payload, n));
  TEST_ASSERT_EQUAL_UINT8(kBankCmdEntry, payload[0]);
  TEST_ASSERT_EQUAL_UINT8(4, payload[8]);

  payload[8] = 20;
  TEST_ASSERT_FALSE(bankEntryPayloadValid(payload, n));
  payload[8] = 4;
  payload[2] = 13;
  TEST_ASSERT_FALSE(bankEntryPayloadValid(payload, n));
  payload[2] = 2;
  TEST_ASSERT_FALSE(bankEntryPayloadValid(payload, 8));

  const uint8_t pause[] = {kBankCmdPause};
  const uint8_t stop[] = {kBankCmdStop};
  const uint8_t bad[] = {9};
  TEST_ASSERT_TRUE(bankEntryPayloadValid(pause, 1));
  TEST_ASSERT_TRUE(bankEntryPayloadValid(stop, 1));
  TEST_ASSERT_FALSE(bankEntryPayloadValid(bad, 1));
  TEST_ASSERT_FALSE(bankEntryPayloadValid(pause, 0));
}

void testImagePayloadUsesStableId() {
  uint8_t payload[48];
  const char* id = "starter-a1";
  const uint8_t n = bankBuildEntryPayload(payload, sizeof(payload), kBankEntryImage,
                                          0, 0, 1, 30000, id, 10);
  TEST_ASSERT_EQUAL_UINT8(20, n);
  TEST_ASSERT_TRUE(bankEntryPayloadValid(payload, n));
  TEST_ASSERT_EQUAL_UINT8(10, payload[9]);
  TEST_ASSERT_EQUAL_UINT8('s', payload[10]);

  uint8_t preload[16];
  const uint8_t p = bankBuildPreloadPayload(preload, sizeof(preload), id, 10);
  TEST_ASSERT_EQUAL_UINT8(12, p);
  TEST_ASSERT_TRUE(bankEntryPayloadValid(preload, p));
}

void testDefaultShowRandomAndHold() {
  TEST_ASSERT_EQUAL_UINT32(30000, kDefaultShowHoldMs);
  TEST_ASSERT_EQUAL_INT(-1, defaultShowNextIndex(0, 0, 3));
  TEST_ASSERT_EQUAL_INT(0, defaultShowNextIndex(0, 1, 9));
  for (uint32_t r = 0; r < 32; r++) {
    const int pick = defaultShowNextIndex(1, 4, r);
    TEST_ASSERT_TRUE(pick >= 0 && pick < 4);
    TEST_ASSERT_NOT_EQUAL_INT(1, pick);
  }
}

void testColorFadeMovesTowardTarget() {
  ColorFadeState state;
  memset(&state, 0, sizeof(state));
  colorFadeBegin(&state, 1000, 0x00FF8040u);
  colorFadeStep(&state, 1000, 0x00FF8040u);
  TEST_ASSERT_EQUAL_UINT8(state.fromR, state.curR);
  colorFadeStep(&state, 1000 + kColorFadePeriodMs / 2, 1);
  TEST_ASSERT_TRUE(state.curR != state.fromR || state.curG != state.fromG ||
                   state.curB != state.fromB);
}

void testDefaultShowFindsCurrentAfterCatalogShift() {
  char catalog[4][kImageIdMaxLen + 1];
  uint8_t count = 0;
  TEST_ASSERT_EQUAL_INT(0, imageCatalogInsert(catalog, &count, 4, "bravo"));
  TEST_ASSERT_EQUAL_INT(1, imageCatalogInsert(catalog, &count, 4, "charlie"));
  TEST_ASSERT_EQUAL_INT(0, imageCatalogFind(catalog, count, "bravo"));
  TEST_ASSERT_EQUAL_INT(0, imageCatalogInsert(catalog, &count, 4, "alpha"));
  const int current = imageCatalogFind(catalog, count, "bravo");
  TEST_ASSERT_EQUAL_INT(1, current);
  for (uint32_t r = 0; r < 32; r++) {
    const int pick = defaultShowNextIndex(current, count, r);
    TEST_ASSERT_TRUE(pick >= 0 && pick < (int)count);
    TEST_ASSERT_NOT_EQUAL_INT(current, pick);
  }
  TEST_ASSERT_EQUAL_INT(-1, imageCatalogFind(catalog, count, "missing"));
  TEST_ASSERT_TRUE(defaultShowNextIndex(-1, count, 3) >= 0);
}

void testBankFileWriteBounds() {
  TEST_ASSERT_FALSE(bankFileWriteLenValid(0));
  TEST_ASSERT_TRUE(bankFileWriteLenValid(1));
  TEST_ASSERT_TRUE(bankFileWriteLenValid(kBankFileMaxBytes));
  TEST_ASSERT_FALSE(bankFileWriteLenValid((uint16_t)(kBankFileMaxBytes + 1)));
  TEST_ASSERT_FALSE(bankFileWriteLenValid(65535));
  TEST_ASSERT_TRUE(bankFileChunkFits(0, 200, 400));
  TEST_ASSERT_FALSE(bankFileChunkFits(23900, 200, 65535));
  TEST_ASSERT_FALSE(bankFileChunkFits(23900, 200, kBankFileMaxBytes));
  TEST_ASSERT_TRUE(bankFileChunkFits(23800, 200, kBankFileMaxBytes));
}

void testCatalogInsertKeepsSortedUniqueIds() {
  char catalog[4][kImageIdMaxLen + 1];
  uint8_t count = 0;
  TEST_ASSERT_EQUAL_INT(0, imageCatalogInsert(catalog, &count, 4, "zeta"));
  TEST_ASSERT_EQUAL_INT(0, imageCatalogInsert(catalog, &count, 4, "alpha"));
  TEST_ASSERT_EQUAL_INT(1, imageCatalogInsert(catalog, &count, 4, "zeta"));
  TEST_ASSERT_EQUAL_UINT8(2, count);
  TEST_ASSERT_EQUAL_STRING("alpha", catalog[0]);
  TEST_ASSERT_EQUAL_STRING("zeta", catalog[1]);
  char stem[kImageIdMaxLen + 1];
  TEST_ASSERT_TRUE(imageStemFromFilename("starter-a1.pov", stem, sizeof(stem)));
  TEST_ASSERT_EQUAL_STRING("starter-a1", stem);
  TEST_ASSERT_FALSE(imageStemFromFilename("../x.pov", stem, sizeof(stem)));
}

int main(int, char**) {
  UNITY_BEGIN();
  RUN_TEST(testEntryRefs);
  RUN_TEST(testDurationClamp);
  RUN_TEST(testInOrderStepping);
  RUN_TEST(testRandomAvoidsImmediateRepeat);
  RUN_TEST(testGeneratedPayloadRoundTrip);
  RUN_TEST(testImagePayloadUsesStableId);
  RUN_TEST(testDefaultShowRandomAndHold);
  RUN_TEST(testColorFadeMovesTowardTarget);
  RUN_TEST(testDefaultShowFindsCurrentAfterCatalogShift);
  RUN_TEST(testBankFileWriteBounds);
  RUN_TEST(testCatalogInsertKeepsSortedUniqueIds);
  return UNITY_END();
}
