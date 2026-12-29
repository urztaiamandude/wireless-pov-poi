#include <unity.h>
#include <string.h>

#include "BlePatternTranslate.h"
#include "PatternAutoCycle.h"
#include "SyncClock.h"

void testTypeFirstEightBytesInsertSlotZero() {
  const uint8_t ble[] = {0x00, 0xFF, 0x00, 0x00, 0x00, 0x00, 0xFF, 0x32};
  uint8_t body[9];
  TEST_ASSERT_TRUE(blePatternPayloadToTeensy(ble, 8, body));
  TEST_ASSERT_EQUAL_UINT8(0, body[0]);
  TEST_ASSERT_EQUAL_UINT8(0, body[1]);
  TEST_ASSERT_EQUAL_UINT8(0xFF, body[2]);
  TEST_ASSERT_EQUAL_UINT8(0x00, body[3]);
  TEST_ASSERT_EQUAL_UINT8(0x00, body[4]);
  TEST_ASSERT_EQUAL_UINT8(0x00, body[5]);
  TEST_ASSERT_EQUAL_UINT8(0x00, body[6]);
  TEST_ASSERT_EQUAL_UINT8(0xFF, body[7]);
  TEST_ASSERT_EQUAL_UINT8(0x32, body[8]);
}

void testTypeFirstUartFrameMatchesTeensyLayout() {
  const uint8_t ble[] = {0x04, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x28};
  uint8_t frame[16];
  TEST_ASSERT_EQUAL_UINT8(13, bleSetPatternToUartFrame(ble, 8, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_UINT8(0xFF, frame[0]);
  TEST_ASSERT_EQUAL_UINT8(0x03, frame[1]);
  TEST_ASSERT_EQUAL_UINT8(0x09, frame[2]);
  TEST_ASSERT_EQUAL_UINT8(0x00, frame[3]);  // slot
  TEST_ASSERT_EQUAL_UINT8(0x04, frame[4]);  // type fire, not slot
  TEST_ASSERT_EQUAL_UINT8(0x10, frame[5]);
  TEST_ASSERT_EQUAL_UINT8(0x28, frame[11]);
  TEST_ASSERT_EQUAL_UINT8(0xFE, frame[12]);
}

void testNineByteSlotFirstPassesThrough() {
  const uint8_t ble[] = {0x03, 0x05, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x40};
  uint8_t body[9];
  TEST_ASSERT_TRUE(blePatternPayloadToTeensy(ble, 9, body));
  TEST_ASSERT_EQUAL_UINT8_ARRAY(ble, body, 9);
}

void testShortAndLongPayloadsAreRejected() {
  const uint8_t ble[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06};
  uint8_t body[9];
  uint8_t frame[16];
  TEST_ASSERT_FALSE(blePatternPayloadToTeensy(ble, 7, body));
  TEST_ASSERT_EQUAL_UINT8(0, bleSetPatternToUartFrame(ble, 7, frame, sizeof(frame)));
  TEST_ASSERT_FALSE(blePatternPayloadToTeensy(ble, 10, body));
}

void testOutOfRangeTypeOrSlotIsRejected() {
  uint8_t typeFirst[] = {20, 0, 0, 0, 0, 0, 0, 50};
  uint8_t slotFirst[] = {20, 0, 0, 0, 0, 0, 0, 0, 50};
  uint8_t body[9];
  TEST_ASSERT_FALSE(blePatternPayloadToTeensy(typeFirst, 8, body));
  TEST_ASSERT_FALSE(blePatternPayloadToTeensy(slotFirst, 9, body));
  slotFirst[0] = 0;
  slotFirst[1] = 20;
  TEST_ASSERT_FALSE(blePatternPayloadToTeensy(slotFirst, 9, body));
  typeFirst[0] = 19;
  TEST_ASSERT_TRUE(blePatternPayloadToTeensy(typeFirst, 8, body));
}

void testPatternAllFrameIsModeTwoIndexFf() {
  uint8_t frame[8];
  TEST_ASSERT_EQUAL_UINT8(6, bleSetPatternAllToUartFrame(frame, sizeof(frame)));
  const uint8_t expect[] = {0xFF, 0x01, 0x02, 0x02, 0xFF, 0xFE};
  TEST_ASSERT_EQUAL_UINT8_ARRAY(expect, frame, 6);
}

void testAutoCycleRequestedOnlyForModeTwoIndexFf() {
  TEST_ASSERT_TRUE(patternAutoCycleRequested(2, 0xFF));
  TEST_ASSERT_FALSE(patternAutoCycleRequested(2, 0));
  TEST_ASSERT_FALSE(patternAutoCycleRequested(1, 0xFF));
  TEST_ASSERT_FALSE(patternAutoCycleRequested(2, 18));
}

void testAutoCycleSkipsInactiveSlotsAndWraps() {
  uint8_t active[20];
  memset(active, 0, sizeof(active));
  active[0] = 1;
  active[2] = 1;
  active[6] = 1;
  TEST_ASSERT_EQUAL_UINT8(0, firstActivePatternSlot(active, 20));
  TEST_ASSERT_EQUAL_UINT8(2, nextActivePatternSlot(active, 20, 0));
  TEST_ASSERT_EQUAL_UINT8(6, nextActivePatternSlot(active, 20, 2));
  TEST_ASSERT_EQUAL_UINT8(0, nextActivePatternSlot(active, 20, 6));
  TEST_ASSERT_EQUAL_UINT8(2, nextActivePatternSlot(active, 20, 1));
}

void testAutoCycleNoneActiveReturnsNone() {
  uint8_t active[20];
  memset(active, 0, sizeof(active));
  TEST_ASSERT_EQUAL_UINT8(kPatternAutoCycleNone, firstActivePatternSlot(active, 20));
  TEST_ASSERT_EQUAL_UINT8(kPatternAutoCycleNone, nextActivePatternSlot(active, 20, 0));
}

void testAutoCycleSlotFollowsSyncedClock() {
  uint8_t active[20];
  memset(active, 0, sizeof(active));
  active[1] = 1;
  active[4] = 1;
  active[7] = 1;
  TEST_ASSERT_EQUAL_UINT8(1, patternAutoCycleSlotAtTime(active, 20, 0, kPatternAutoCycleDwellMs));
  TEST_ASSERT_EQUAL_UINT8(1, patternAutoCycleSlotAtTime(active, 20, kPatternAutoCycleDwellMs - 1,
                                                        kPatternAutoCycleDwellMs));
  TEST_ASSERT_EQUAL_UINT8(4, patternAutoCycleSlotAtTime(active, 20, kPatternAutoCycleDwellMs,
                                                        kPatternAutoCycleDwellMs));
  TEST_ASSERT_EQUAL_UINT8(7, patternAutoCycleSlotAtTime(active, 20, 2 * kPatternAutoCycleDwellMs,
                                                        kPatternAutoCycleDwellMs));
  TEST_ASSERT_EQUAL_UINT8(1, patternAutoCycleSlotAtTime(active, 20, 3 * kPatternAutoCycleDwellMs,
                                                        kPatternAutoCycleDwellMs));
}

void testLateJoinLandsOnTheSameSlotAsAPeer() {
  uint8_t active[20];
  memset(active, 0, sizeof(active));
  active[0] = 1;
  active[2] = 1;
  active[5] = 1;
  const uint32_t leaderNow = 5 * kPatternAutoCycleDwellMs + 250;
  const uint8_t leaderSlot = patternAutoCycleSlotAtTime(active, 20, leaderNow,
                                                        kPatternAutoCycleDwellMs);
  // Follower reboot at the same synced time, not at local start.
  const uint8_t followerSlot = patternAutoCycleSlotAtTime(active, 20, leaderNow,
                                                          kPatternAutoCycleDwellMs);
  TEST_ASSERT_EQUAL_UINT8(5, leaderSlot);
  TEST_ASSERT_EQUAL_UINT8(leaderSlot, followerSlot);
  TEST_ASSERT_TRUE(leaderSlot != firstActivePatternSlot(active, 20));
}

void testAutoCycleTickHoldsThenAdvances() {
  uint8_t active[20];
  memset(active, 0, sizeof(active));
  active[1] = 1;
  active[4] = 1;
  uint8_t slot = 1;
  uint32_t last = 1000;
  TEST_ASSERT_FALSE(patternAutoCycleTick(active, 20, 1000 + kPatternAutoCycleDwellMs - 1,
                                         kPatternAutoCycleDwellMs, &slot, &last));
  TEST_ASSERT_EQUAL_UINT8(1, slot);
  TEST_ASSERT_TRUE(patternAutoCycleTick(active, 20, 1000 + kPatternAutoCycleDwellMs,
                                        kPatternAutoCycleDwellMs, &slot, &last));
  TEST_ASSERT_EQUAL_UINT8(4, slot);
  TEST_ASSERT_EQUAL_UINT32(1000 + kPatternAutoCycleDwellMs, last);
}

void testAutoCycleTickRecoversWhenCurrentSlotGoesInactive() {
  uint8_t active[20];
  memset(active, 0, sizeof(active));
  active[3] = 1;
  uint8_t slot = 1;
  uint32_t last = 50;
  TEST_ASSERT_TRUE(patternAutoCycleTick(active, 20, 80, kPatternAutoCycleDwellMs, &slot, &last));
  TEST_ASSERT_EQUAL_UINT8(3, slot);
  TEST_ASSERT_EQUAL_UINT32(80, last);
}

void testSyncClockLatchIgnoresTeensyUptime() {
  // Leader Teensy has been up 50 s. Follower Teensy rebooted 200 ms ago.
  // Both ESP32s share synced time 50000. After the latch, both Teensies
  // report that same clock, so auto-cycle picks the same slot.
  const int32_t syncedMs = 50000;
  const uint32_t leaderTeensyMs = 50000;
  const uint32_t followerTeensyMs = 200;
  const int32_t leaderOffset = syncClockLatchOffset(
      syncClockWireMs(syncedMs, 0), leaderTeensyMs);
  const int32_t followerOffset = syncClockLatchOffset(
      syncClockWireMs(syncedMs, 0), followerTeensyMs);
  TEST_ASSERT_EQUAL_UINT32(50000, syncClockNowMs(leaderTeensyMs, leaderOffset));
  TEST_ASSERT_EQUAL_UINT32(50000, syncClockNowMs(followerTeensyMs, followerOffset));

  uint8_t active[20];
  memset(active, 0, sizeof(active));
  active[1] = 1;
  active[4] = 1;
  active[7] = 1;
  const uint8_t leaderSlot = patternAutoCycleSlotAtTime(
      active, 20, syncClockNowMs(leaderTeensyMs, leaderOffset),
      kPatternAutoCycleDwellMs);
  const uint8_t followerSlot = patternAutoCycleSlotAtTime(
      active, 20, syncClockNowMs(followerTeensyMs, followerOffset),
      kPatternAutoCycleDwellMs);
  TEST_ASSERT_EQUAL_UINT8(leaderSlot, followerSlot);
}

void testSyncClockClearRestoresLocalMillis() {
  TEST_ASSERT_EQUAL_INT32(0, syncClockLatchOffset(0, 1234));
  TEST_ASSERT_EQUAL_UINT32(1234, syncClockNowMs(1234, 0));
  TEST_ASSERT_EQUAL_INT32(1, syncClockWireMs(0, 0));
}

void testRepeatedAutoCycleCommandDoesNotRestart() {
  TEST_ASSERT_TRUE(patternAutoCycleShouldRestart(0, 0, 2, 0xFF));
  TEST_ASSERT_TRUE(patternAutoCycleShouldRestart(2, 3, 2, 0xFF));
  TEST_ASSERT_FALSE(patternAutoCycleShouldRestart(2, 0xFF, 2, 0xFF));
  TEST_ASSERT_FALSE(patternAutoCycleShouldRestart(2, 0xFF, 2, 1));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testTypeFirstEightBytesInsertSlotZero);
  RUN_TEST(testTypeFirstUartFrameMatchesTeensyLayout);
  RUN_TEST(testNineByteSlotFirstPassesThrough);
  RUN_TEST(testShortAndLongPayloadsAreRejected);
  RUN_TEST(testOutOfRangeTypeOrSlotIsRejected);
  RUN_TEST(testPatternAllFrameIsModeTwoIndexFf);
  RUN_TEST(testAutoCycleRequestedOnlyForModeTwoIndexFf);
  RUN_TEST(testAutoCycleSkipsInactiveSlotsAndWraps);
  RUN_TEST(testAutoCycleNoneActiveReturnsNone);
  RUN_TEST(testAutoCycleSlotFollowsSyncedClock);
  RUN_TEST(testLateJoinLandsOnTheSameSlotAsAPeer);
  RUN_TEST(testAutoCycleTickHoldsThenAdvances);
  RUN_TEST(testAutoCycleTickRecoversWhenCurrentSlotGoesInactive);
  RUN_TEST(testSyncClockLatchIgnoresTeensyUptime);
  RUN_TEST(testSyncClockClearRestoresLocalMillis);
  RUN_TEST(testRepeatedAutoCycleCommandDoesNotRestart);
  return UNITY_END();
}
