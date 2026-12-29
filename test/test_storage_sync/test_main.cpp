#include <unity.h>
#include <string.h>

#include "StorageSync.h"
#include "sync_logic.h"
#include "StoreCommit.h"
#include "BankFile.h"

void testMissingPeerRecordIsNotADelete() {
  StoreRecord local;
  storeRecordClear(&local);
  local.kind = kStoreKindImage;
  local.rev = 2;
  local.crc = 11;
  strcpy(local.name, "star");
  TEST_ASSERT_EQUAL_INT(kStorePushLocal, storeDecide(true, local, false, local));
  TEST_ASSERT_EQUAL_INT(kStoreTakeRemote, storeDecide(false, local, true, local));
}

void testNewerTombstoneDeletesAndAbsenceDoesNot() {
  StoreRecord live;
  StoreRecord gone;
  storeRecordClear(&live);
  storeRecordClear(&gone);
  live.kind = gone.kind = kStoreKindImage;
  strcpy(live.name, "star");
  strcpy(gone.name, "star");
  live.rev = 2;
  live.crc = 11;
  gone.rev = 3;
  gone.flags = kStoreFlagDeleted;
  TEST_ASSERT_EQUAL_INT(kStoreTakeRemote, storeDecide(true, live, true, gone));
  TEST_ASSERT_EQUAL_INT(kStorePushLocal, storeDecide(true, gone, true, live));
}

void testEqualRevisionDifferentBytesIsAConflict() {
  StoreRecord a;
  StoreRecord b;
  storeRecordClear(&a);
  storeRecordClear(&b);
  a.kind = b.kind = kStoreKindBanks;
  strcpy(a.name, "banks");
  strcpy(b.name, "banks");
  a.rev = b.rev = 4;
  a.crc = 1;
  b.crc = 2;
  TEST_ASSERT_EQUAL_INT(kStoreConflict, storeDecide(true, a, true, b));
  b.crc = 1;
  TEST_ASSERT_EQUAL_INT(kStoreNone, storeDecide(true, a, true, b));
}

void testBlankCardDoesNotWipeThePeer() {
  StoreRecord remote;
  storeRecordClear(&remote);
  remote.kind = kStoreKindSequence;
  remote.rev = 1;
  remote.crc = 9;
  strcpy(remote.name, "default");
  // Local has no record. That is not a tombstone, so the peer file is taken.
  TEST_ASSERT_EQUAL_INT(kStoreTakeRemote, storeDecide(false, remote, true, remote));
  remote.flags = kStoreFlagDeleted;
  TEST_ASSERT_EQUAL_INT(kStoreNone, storeDecide(false, remote, true, remote));
}

void testManifestRoundTripAndLowerMacDrivesReconcile() {
  StoreRecord recs[2];
  storeRecordClear(&recs[0]);
  storeRecordClear(&recs[1]);
  recs[0].kind = kStoreKindImage;
  recs[0].rev = 5;
  recs[0].crc = 99;
  strcpy(recs[0].name, "moon");
  recs[1].kind = kStoreKindPattern;
  recs[1].flags = kStoreFlagDeleted;
  recs[1].rev = 2;
  strcpy(recs[1].name, "fire");
  uint8_t packed[256];
  const uint16_t n = storeManifestPack(packed, sizeof(packed), recs, 2);
  TEST_ASSERT_TRUE(n > 2);
  StoreRecord out[2];
  uint8_t count = 0;
  TEST_ASSERT_TRUE(storeManifestUnpack(packed, n, out, 2, &count));
  TEST_ASSERT_EQUAL_UINT8(2, count);
  TEST_ASSERT_EQUAL_STRING("moon", out[0].name);
  TEST_ASSERT_TRUE(storeRecordDeleted(out[1]));

  uint8_t low[6] = {1, 0, 0, 0, 0, 0};
  uint8_t high[6] = {2, 0, 0, 0, 0, 0};
  TEST_ASSERT_TRUE(storeDrivesReconcile(low, high));
  TEST_ASSERT_FALSE(storeDrivesReconcile(high, low));
}

void testImageBeginRequiresTheSameStem() {
  SyncContentBegin begin;
  memset(&begin, 0, sizeof(begin));
  begin.transferId = 1;
  begin.kind = kSyncContentKindImage;
  begin.slot = 5;
  begin.width = 2;
  begin.height = 2;
  begin.totalBytes = 12;
  begin.chunkCount = syncChunkCount(12);
  TEST_ASSERT_FALSE(syncContentBeginValid(begin));
  begin.idLen = 4;
  memcpy(begin.id, "moon", 4);
  TEST_ASSERT_TRUE(syncContentBeginValid(begin));
  TEST_ASSERT_TRUE(syncAcceptStorageContent(true));
  TEST_ASSERT_FALSE(syncReceivedContentShouldSend());
}

void testManifestReadFailureKeepsHistory() {
  TEST_ASSERT_EQUAL_INT(kStoreManifestKeep, storeManifestLoadResult(false, 40, true));
  TEST_ASSERT_EQUAL_INT(kStoreManifestKeep, storeManifestLoadResult(true, 40, false));
  TEST_ASSERT_EQUAL_INT(kStoreManifestEmpty, storeManifestLoadResult(true, 0, false));
  TEST_ASSERT_EQUAL_INT(kStoreManifestReady, storeManifestLoadResult(true, 40, true));
}

void testCommitKeepsThePreviousFile() {
  TEST_ASSERT_TRUE(storeCommitKeepsPrevious(true, true, false, true));
  TEST_ASSERT_FALSE(storeCommitKeepsPrevious(true, false, false, false));
  TEST_ASSERT_TRUE(storeCommitShouldRestore(false, true));
  TEST_ASSERT_FALSE(storeCommitShouldRestore(true, true));
}

void testScanAndAnnounceDoNotClaimSuccessEarly() {
  TEST_ASSERT_FALSE(storeScanMayCommit(false, true, true));
  TEST_ASSERT_FALSE(storeScanMayCommit(true, false, true));
  TEST_ASSERT_TRUE(storeScanMayCommit(true, true, true));
  TEST_ASSERT_FALSE(storeAnnounceMayMarkSynced(false, false));
  TEST_ASSERT_TRUE(storeAnnounceMayMarkSynced(false, true));
  TEST_ASSERT_TRUE(storeAnnounceMayMarkSynced(true, false));
}

void testManifestHoldsCatalogAndTombstones() {
  TEST_ASSERT_TRUE(kStoreRecordMax >= 202);
  TEST_ASSERT_TRUE(storeRecordFits(254, false));
  TEST_ASSERT_FALSE(storeRecordFits(255, false));
  TEST_ASSERT_TRUE(storeRecordFits(255, true));
  StoreRecord recs[2];
  storeRecordClear(&recs[0]);
  storeRecordClear(&recs[1]);
  recs[0].kind = kStoreKindImage;
  strcpy(recs[0].name, "moon");
  recs[1].kind = kStoreKindPattern;
  recs[1].flags = kStoreFlagDeleted;
  strcpy(recs[1].name, "fire");
  uint8_t packed[128];
  const uint16_t n = storeManifestPack(packed, sizeof(packed), recs, 2);
  TEST_ASSERT_TRUE(n > 2);
  TEST_ASSERT_TRUE(n <= kStoreManifestMaxBytes);
}

void testShowCopyTimeoutIsNotStorageFailure() {
  TEST_ASSERT_FALSE(storeContentFailureIsStorage(kSyncContentKindImage));
  TEST_ASSERT_FALSE(storeContentFailureIsStorage(kSyncContentKindSequence));
  TEST_ASSERT_TRUE(storeContentFailureIsStorage(kSyncContentKindFile));
}

void testBankSyncWriteStaysReloadable() {
  TEST_ASSERT_TRUE(storeBankWriteLenOk(24000));
  TEST_ASSERT_FALSE(storeBankWriteLenOk(24001));
  TEST_ASSERT_TRUE(bankFileWriteLenValid(24000));
  TEST_ASSERT_FALSE(bankFileWriteLenValid(24001));
}

void testPatternNameMustFitPairedStorage() {
  TEST_ASSERT_TRUE(storeNameValid(kStoreKindPattern, "fire"));
  TEST_ASSERT_TRUE(storeNameValid(kStoreKindPattern, "abcdefghijklmnopqrstuvwxyz12345"));
  TEST_ASSERT_FALSE(storeNameValid(kStoreKindPattern, "abcdefghijklmnopqrstuvwxyz123456"));
}

void setUp() {}
void tearDown() {}

int main() {
  UNITY_BEGIN();
  RUN_TEST(testMissingPeerRecordIsNotADelete);
  RUN_TEST(testNewerTombstoneDeletesAndAbsenceDoesNot);
  RUN_TEST(testEqualRevisionDifferentBytesIsAConflict);
  RUN_TEST(testBlankCardDoesNotWipeThePeer);
  RUN_TEST(testManifestRoundTripAndLowerMacDrivesReconcile);
  RUN_TEST(testImageBeginRequiresTheSameStem);
  RUN_TEST(testManifestReadFailureKeepsHistory);
  RUN_TEST(testCommitKeepsThePreviousFile);
  RUN_TEST(testScanAndAnnounceDoNotClaimSuccessEarly);
  RUN_TEST(testManifestHoldsCatalogAndTombstones);
  RUN_TEST(testShowCopyTimeoutIsNotStorageFailure);
  RUN_TEST(testBankSyncWriteStaysReloadable);
  RUN_TEST(testPatternNameMustFitPairedStorage);
  return UNITY_END();
}
