#include <unity.h>

#include "ImageSlots.h"

void testReachableSlotsStopAt127() {
  TEST_ASSERT_EQUAL_UINT8(128, kMaxImageSlots);
  TEST_ASSERT_EQUAL_UINT8(127, kLastImageSlot);
  TEST_ASSERT_TRUE(imageSlotIsValid(0));
  TEST_ASSERT_TRUE(imageSlotIsValid(5));
  TEST_ASSERT_TRUE(imageSlotIsValid(127));
  TEST_ASSERT_FALSE(imageSlotIsValid(-1));
  TEST_ASSERT_FALSE(imageSlotIsValid(128));
  TEST_ASSERT_FALSE(imageSlotIsValid(199));
}

void testUserSlotsSkipTheDemoBank() {
  TEST_ASSERT_FALSE(userImageSlotIsValid(0));
  TEST_ASSERT_FALSE(userImageSlotIsValid(4));
  TEST_ASSERT_TRUE(userImageSlotIsValid(5));
  TEST_ASSERT_TRUE(userImageSlotIsValid(127));
  TEST_ASSERT_FALSE(userImageSlotIsValid(128));
}

void testNextUserSlotWrapsAt127() {
  TEST_ASSERT_EQUAL_UINT8(6, nextUserImageSlot(5));
  TEST_ASSERT_EQUAL_UINT8(5, nextUserImageSlot(127));
  TEST_ASSERT_EQUAL_UINT8(5, nextUserImageSlot(0));
  TEST_ASSERT_EQUAL_UINT8(5, nextUserImageSlot(200));
}

void testOmittedSdLoadSlotNeverUsesDemoZero() {
  TEST_ASSERT_EQUAL_UINT8(5, defaultSdLoadSlot(5));
  TEST_ASSERT_EQUAL_UINT8(42, defaultSdLoadSlot(42));
  TEST_ASSERT_EQUAL_UINT8(127, defaultSdLoadSlot(127));
  TEST_ASSERT_EQUAL_UINT8(5, defaultSdLoadSlot(0));
  TEST_ASSERT_EQUAL_UINT8(5, defaultSdLoadSlot(4));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testReachableSlotsStopAt127);
  RUN_TEST(testUserSlotsSkipTheDemoBank);
  RUN_TEST(testNextUserSlotWrapsAt127);
  RUN_TEST(testOmittedSdLoadSlotNeverUsesDemoZero);
  return UNITY_END();
}
