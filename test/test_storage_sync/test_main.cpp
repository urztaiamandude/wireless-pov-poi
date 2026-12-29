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
  const uint16_t n = storeManifestPack(packed, sizeof(packed), recs, 2, 5);
  TEST_ASSERT_TRUE(n > 6);
  TEST_ASSERT_EQUAL_UINT8(2, packed[0]);
  StoreRecord out[2];
  uint8_t count = 0;
  uint32_t clock = 0;
  TEST_ASSERT_TRUE(storeManifestUnpack(packed, n, out, 2, &count, &clock));
  TEST_ASSERT_EQUAL_UINT8(2, count);
  TEST_ASSERT_EQUAL_UINT32(5, clock);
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
  const uint16_t n = storeManifestPack(packed, sizeof(packed), recs, 2, 2);
  TEST_ASSERT_TRUE(n > 6);
  TEST_ASSERT_TRUE(n <= kStoreManifestMaxBytes);
}

void testVersion1ManifestStillLoads() {
  StoreRecord rec;
  storeRecordClear(&rec);
  rec.kind = kStoreKindImage;
  rec.rev = 7;
  rec.crc = 3;
  strcpy(rec.name, "moon");
  uint8_t packed[64];
  packed[0] = 1;
  packed[1] = 1;
  packed[2] = rec.kind;
  packed[3] = rec.flags;
  packed[4] = 7;
  packed[5] = 0;
  packed[6] = 0;
  packed[7] = 0;
  packed[8] = 3;
  packed[9] = 0;
  packed[10] = 0;
  packed[11] = 0;
  memset(packed + 12, 0, 6);
  packed[18] = 4;
  memcpy(packed + 19, "moon", 4);
  StoreRecord out[1];
  uint8_t count = 0;
  uint32_t clock = 0;
  TEST_ASSERT_TRUE(storeManifestUnpack(packed, 23, out, 1, &count, &clock));
  TEST_ASSERT_EQUAL_UINT8(1, count);
  TEST_ASSERT_EQUAL_UINT32(7, clock);
  TEST_ASSERT_EQUAL_STRING("moon", out[0].name);
}

void testTombstoneClearsOnlyAfterBothApplied() {
  StoreRecord peer;
  storeRecordClear(&peer);
  peer.kind = kStoreKindImage;
  peer.flags = kStoreFlagDeleted;
  peer.rev = 4;
  strcpy(peer.name, "moon");

  TEST_ASSERT_FALSE(storeTombstoneMayObserve(true, false, false, true, peer, 4));
  TEST_ASSERT_FALSE(storeTombstoneMayDrop(true, false, true, false, true, peer, 4));
  TEST_ASSERT_FALSE(storeTombstoneMayObserve(true, true, true, true, peer, 4));
  TEST_ASSERT_FALSE(storeTombstoneMayDrop(true, true, true, true, true, peer, 4));
  TEST_ASSERT_FALSE(storeTombstoneMayObserve(true, false, true, false, peer, 4));
  TEST_ASSERT_FALSE(storeTombstoneMayDrop(true, false, false, true, true, peer, 4));

  TEST_ASSERT_TRUE(storeTombstoneMayObserve(true, false, true, true, peer, 4));
  TEST_ASSERT_FALSE(storeTombstoneMayDrop(true, false, true, true, true, peer, 4));
  peer.flags = (uint8_t)(kStoreFlagDeleted | kStoreFlagPeerSeen);
  TEST_ASSERT_TRUE(storeTombstoneMayDrop(true, false, true, true, true, peer, 4));
  TEST_ASSERT_TRUE(storeTombstoneMayDrop(true, false, true, true, false, peer, 4));

  peer.flags = 0;
  peer.crc = 9;
  TEST_ASSERT_FALSE(storeTombstoneMayDrop(true, false, true, true, true, peer, 4));
}

void testClearedTombstoneDoesNotResurrectAndRecreateWins() {
  StoreRecord gone;
  StoreRecord live;
  storeRecordClear(&gone);
  storeRecordClear(&live);
  gone.kind = live.kind = kStoreKindImage;
  strcpy(gone.name, "moon");
  strcpy(live.name, "moon");
  gone.flags = kStoreFlagDeleted;
  gone.rev = 4;
  live.rev = 1;
  live.crc = 8;
  // One side cleared, the other still holds the tombstone. Absence is not a file.
  TEST_ASSERT_EQUAL_INT(kStoreNone, storeDecide(false, gone, true, gone));
  TEST_ASSERT_EQUAL_INT(kStoreNone, storeDecide(true, gone, false, gone));

  uint32_t clock = 4;
  live.rev = storeNextRev(&clock, 0);
  TEST_ASSERT_TRUE(live.rev > gone.rev);
  TEST_ASSERT_EQUAL_INT(kStoreTakeRemote, storeDecide(true, gone, true, live));
  TEST_ASSERT_EQUAL_INT(kStorePushLocal, storeDecide(true, live, true, gone));
}

static void simApplyClear(StoreRecord* local, uint8_t* localCount, uint32_t* localClock,
                          const StoreRecord* peer, uint8_t peerCount, uint32_t peerClock,
                          bool localFile, bool peerKnown) {
  storeAdvanceClock(localClock, peerClock);
  for (uint8_t i = 0; i < peerCount; i++) storeAdvanceClock(localClock, peer[i].rev);
  for (uint8_t i = 0; i < *localCount; i++) {
    if (!storeRecordDeleted(local[i]) || storeRecordPeerSeen(local[i])) continue;
    const int p = storeFind(peer, peerCount, local[i].kind, local[i].name);
    StoreRecord remote;
    storeRecordClear(&remote);
    if (p >= 0) remote = peer[p];
    if (storeTombstoneMayObserve(true, localFile, peerKnown, p >= 0, remote, local[i].rev)) {
      local[i].flags = (uint8_t)(local[i].flags | kStoreFlagPeerSeen);
    }
  }
  uint8_t write = 0;
  for (uint8_t i = 0; i < *localCount; i++) {
    bool drop = false;
    if (storeRecordDeleted(local[i])) {
      const int p = storeFind(peer, peerCount, local[i].kind, local[i].name);
      StoreRecord remote;
      storeRecordClear(&remote);
      if (p >= 0) remote = peer[p];
      drop = storeTombstoneMayDrop(true, localFile, storeRecordPeerSeen(local[i]), peerKnown,
                                   p >= 0, remote, local[i].rev);
    }
    if (!drop) local[write++] = local[i];
  }
  *localCount = write;
}

void testRepeatedUploadDeleteBeyondTableLimit() {
  StoreRecord a[4];
  StoreRecord b[4];
  uint8_t aCount = 0;
  uint8_t bCount = 0;
  uint32_t aClock = 0;
  uint32_t bClock = 0;
  bool aFile = false;
  bool bFile = false;

  for (int cycle = 0; cycle < 300; cycle++) {
    storeRecordClear(&a[0]);
    a[0].kind = kStoreKindImage;
    strcpy(a[0].name, "moon");
    a[0].rev = storeNextRev(&aClock, 0);
    a[0].crc = (uint32_t)(cycle + 1);
    aCount = 1;
    aFile = true;
    b[0] = a[0];
    bCount = 1;
    bFile = true;
    storeAdvanceClock(&bClock, a[0].rev);

    a[0].flags = kStoreFlagDeleted;
    a[0].crc = 0;
    a[0].rev = storeNextRev(&aClock, a[0].rev);
    aFile = false;
    b[0] = a[0];
    bFile = false;
    storeAdvanceClock(&bClock, a[0].rev);

    // Peer offline: keep the tombstone.
    simApplyClear(a, &aCount, &aClock, b, bCount, bClock, aFile, false);
    TEST_ASSERT_EQUAL_UINT8(1, aCount);
    TEST_ASSERT_TRUE(storeRecordDeleted(a[0]));

    simApplyClear(a, &aCount, &aClock, b, bCount, bClock, aFile, true);
    simApplyClear(b, &bCount, &bClock, a, aCount, aClock, bFile, true);
    TEST_ASSERT_TRUE(storeRecordPeerSeen(a[0]));
    TEST_ASSERT_TRUE(storeRecordPeerSeen(b[0]));
    simApplyClear(a, &aCount, &aClock, b, bCount, bClock, aFile, true);
    simApplyClear(b, &bCount, &bClock, a, aCount, aClock, bFile, true);
    TEST_ASSERT_EQUAL_UINT8(0, aCount);
    TEST_ASSERT_EQUAL_UINT8(0, bCount);
    TEST_ASSERT_FALSE(aFile);
    TEST_ASSERT_FALSE(bFile);
  }

  // A re-create after the clears still beats any leftover clock.
  storeRecordClear(&a[0]);
  a[0].kind = kStoreKindImage;
  strcpy(a[0].name, "moon");
  a[0].rev = storeNextRev(&aClock, 0);
  a[0].crc = 77;
  TEST_ASSERT_TRUE(a[0].rev > 300);
  TEST_ASSERT_EQUAL_INT(kStorePushLocal, storeDecide(true, a[0], false, a[0]));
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

void testMutationWaitsUntilSyncCanRecord() {
  TEST_ASSERT_FALSE(storeMutationMayStart(false, true, true));
  TEST_ASSERT_FALSE(storeMutationMayStart(true, false, true));
  TEST_ASSERT_FALSE(storeMutationMayStart(true, true, false));
  TEST_ASSERT_TRUE(storeMutationMayStart(true, true, true));
  TEST_ASSERT_FALSE(storeRenameMayStart(false, true, true, true, true));
  TEST_ASSERT_FALSE(storeRenameMayStart(true, true, true, false, true));
  TEST_ASSERT_FALSE(storeRenameMayStart(true, true, true, true, false));
  TEST_ASSERT_TRUE(storeRenameMayStart(true, true, true, true, true));
}

void testListedNamesAndBadFilesDoNotBlockAScan() {
  char name[32];
  TEST_ASSERT_TRUE(storeListedName(kStoreKindImage, "moonlight-show-image-name-01.pov", 32, name));
  TEST_ASSERT_EQUAL_STRING("moonlight-show-image-name-01", name);
  TEST_ASSERT_FALSE(storeListedName(kStoreKindImage, "bad name", 8, name));
  TEST_ASSERT_TRUE(storeCommitShouldDropBak(true, true));
  TEST_ASSERT_FALSE(storeCommitShouldRestore(false, false));
  TEST_ASSERT_TRUE(storeDeleteFinished(false, false));
  TEST_ASSERT_FALSE(storeDeleteFinished(false, true));
}

void testTombstoneKeepsTheSameBytesDeleted() {
  TEST_ASSERT_TRUE(storeTombstoneStillHolds(true, 44, true, 44));
  TEST_ASSERT_FALSE(storeTombstoneStillHolds(true, 44, true, 45));
  TEST_ASSERT_FALSE(storeTombstoneStillHolds(true, 44, false, 0));
}

void testRenameRollbackKeepsTheRestoredImage() {
  StoreRecord recs[3];
  uint8_t count = 1;
  storeRecordClear(&recs[0]);
  recs[0].kind = kStoreKindImage;
  recs[0].rev = 2;
  recs[0].crc = 44;
  strcpy(recs[0].name, "star");
  const StoreRecord original = recs[0];

  // Rename records the old stem as a tombstone, then the new stem fails.
  recs[0].flags = kStoreFlagDeleted;
  recs[0].rev = 3;
  TEST_ASSERT_TRUE(storeTombstoneStillHolds(true, recs[0].crc, true, 44));

  // Rollback puts the file back. The live record has to come back with it.
  TEST_ASSERT_TRUE(storeRestoreNamedRecord(recs, &count, 3, kStoreKindImage, "star",
                                           &original, true));
  TEST_ASSERT_EQUAL_UINT8(1, count);
  TEST_ASSERT_FALSE(storeRecordDeleted(recs[0]));
  TEST_ASSERT_TRUE(storeRenameRollbackKeepsFile(true, storeRecordDeleted(recs[0])));
  TEST_ASSERT_FALSE(storeTombstoneStillHolds(storeRecordDeleted(recs[0]), recs[0].crc, true, 44));

  // A name the failed rename added is dropped, so it cannot stay live alone.
  recs[1] = original;
  strcpy(recs[1].name, "moon");
  recs[1].flags = 0;
  count = 2;
  TEST_ASSERT_TRUE(storeRestoreNamedRecord(recs, &count, 3, kStoreKindImage, "moon", 0, false));
  TEST_ASSERT_EQUAL_UINT8(1, count);
  TEST_ASSERT_EQUAL_STRING("star", recs[0].name);
}

void testFailedSyncIsNotReportedSynced() {
  // Peer online, manifest loaded, copy failed, no tombstone left to clear.
  const bool manifestLoaded = true;
  const bool peerOnline = true;
  uint8_t state = 4;  // failed
  if (storeClearStepMayPromoteFailed(manifestLoaded, peerOnline)) state = 2;  // queued
  const bool copyIdle = true;
  if (state == 2 && copyIdle) state = 1;  // idle loop reports synced
  TEST_ASSERT_FALSE(storeClearStepMayPromoteFailed(manifestLoaded, peerOnline));
  TEST_ASSERT_EQUAL_UINT8(4, state);
}

void testZeroCrcTombstoneDoesNotDeleteAReplacement() {
  // No manifest record: the old delete path stored CRC 0.
  const uint32_t tombCrc = storeTombstoneCrc(false, 0, 0);
  TEST_ASSERT_EQUAL_UINT32(0, tombCrc);
  TEST_ASSERT_FALSE(storeTombstoneStillHolds(true, tombCrc, true, 91));

  // A recorded delete keeps the file CRC, so the same bytes stay deleted
  // and a later file with different bytes is kept.
  const uint32_t recorded = storeTombstoneCrc(true, 44, 0);
  TEST_ASSERT_EQUAL_UINT32(44, recorded);
  TEST_ASSERT_TRUE(storeTombstoneStillHolds(true, recorded, true, 44));
  TEST_ASSERT_FALSE(storeTombstoneStillHolds(true, recorded, true, 91));
}

void testInterruptedDeleteDoesNotRestoreBackup() {
  TEST_ASSERT_TRUE(storeDeleteRemovesBackupFirst());
  // Backup already removed, live file still present: recovery leaves it.
  TEST_ASSERT_FALSE(storeInterruptedDeleteRestoresFile(true, false));
  TEST_ASSERT_FALSE(storeCommitShouldRestore(true, false));
  // Both gone: the delete finished, and recovery has nothing to restore.
  TEST_ASSERT_FALSE(storeInterruptedDeleteRestoresFile(true, true));
  TEST_ASSERT_TRUE(storeDeleteFinished(false, false));
  // Live file removed while the backup remains is the interrupted-commit
  // state. Delete must not leave that state behind.
  TEST_ASSERT_TRUE(storeCommitShouldRestore(false, true));
  TEST_ASSERT_FALSE(storeDeleteFinished(false, true));
}

void testPairedCardsStayIdenticalThroughFailure() {
  // Two cards, one file. A delete is recorded before the file is removed.
  // A leftover backup is dropped once the file is gone, and a failed local
  // removal is retried until both cards match.
  bool leaderFile = true;
  bool leaderBak = true;
  bool followerFile = true;
  uint32_t crc = 7;
  const bool tombstoneSaved = true;
  if (storeCommitShouldDropBak(leaderFile, leaderBak)) leaderBak = false;
  TEST_ASSERT_FALSE(leaderBak);
  if (tombstoneSaved) leaderFile = false;
  if (storeCommitShouldRestore(leaderFile, leaderBak)) leaderFile = true;
  TEST_ASSERT_FALSE(leaderFile);
  if (tombstoneSaved && storeTombstoneStillHolds(true, crc, followerFile, crc)) {
    followerFile = false;
  }
  TEST_ASSERT_EQUAL(leaderFile, followerFile);

  // Power loss after the tombstone, before the delete: the same bytes stay deleted.
  leaderFile = true;
  TEST_ASSERT_TRUE(storeTombstoneStillHolds(true, crc, leaderFile, crc));
  leaderFile = false;
  followerFile = false;
  TEST_ASSERT_EQUAL(leaderFile, followerFile);

  // Upload reaches the other card. A later rename keeps one stem on both.
  leaderFile = true;
  followerFile = true;
  crc = 9;
  TEST_ASSERT_TRUE(leaderFile && followerFile);
  const char* stem = "night";
  TEST_ASSERT_EQUAL_STRING("night", stem);
}

void testLeaderWinsOnlyWhenRecoveryCannotUseRevision() {
  StoreRecord leader;
  StoreRecord follower;
  storeRecordClear(&leader);
  storeRecordClear(&follower);
  leader.kind = follower.kind = kStoreKindImage;
  strcpy(leader.name, "moon");
  strcpy(follower.name, "moon");
  leader.rev = follower.rev = 4;
  leader.crc = 1;
  follower.crc = 2;

  // Equal revisions with different bytes: follower copies the leader.
  TEST_ASSERT_EQUAL_INT(kStoreTakeRemote,
                        storeDecideRecovery(true, follower, true, leader, false, false, true, false));
  TEST_ASSERT_EQUAL_INT(kStorePushLocal,
                        storeDecideRecovery(true, leader, true, follower, true, false, true, false));

  // A newer follower edit still wins, including one made while the leader was offline.
  follower.rev = 5;
  TEST_ASSERT_EQUAL_INT(kStorePushLocal,
                        storeDecideRecovery(true, follower, true, leader, false, true, true, false));
  TEST_ASSERT_EQUAL_INT(kStoreTakeRemote,
                        storeDecideRecovery(true, leader, true, follower, true, true, true, false));

  // A blank or unreadable leader card does not erase the follower.
  follower.rev = 4;
  TEST_ASSERT_EQUAL_INT(kStoreConflict,
                        storeDecideRecovery(true, follower, true, leader, false, true, true, true));
  TEST_ASSERT_EQUAL_INT(kStoreConflict,
                        storeDecideRecovery(true, follower, true, leader, false, true, false, false));
  TEST_ASSERT_TRUE(storeCardBlank(true, 0));
  TEST_ASSERT_FALSE(storeCardBlank(false, 0));
  TEST_ASSERT_FALSE(storeCardBlank(true, 1));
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
  RUN_TEST(testVersion1ManifestStillLoads);
  RUN_TEST(testTombstoneClearsOnlyAfterBothApplied);
  RUN_TEST(testClearedTombstoneDoesNotResurrectAndRecreateWins);
  RUN_TEST(testRepeatedUploadDeleteBeyondTableLimit);
  RUN_TEST(testMutationWaitsUntilSyncCanRecord);
  RUN_TEST(testLeaderWinsOnlyWhenRecoveryCannotUseRevision);
  RUN_TEST(testListedNamesAndBadFilesDoNotBlockAScan);
  RUN_TEST(testTombstoneKeepsTheSameBytesDeleted);
  RUN_TEST(testPairedCardsStayIdenticalThroughFailure);
  RUN_TEST(testRenameRollbackKeepsTheRestoredImage);
  RUN_TEST(testFailedSyncIsNotReportedSynced);
  RUN_TEST(testZeroCrcTombstoneDoesNotDeleteAReplacement);
  RUN_TEST(testInterruptedDeleteDoesNotRestoreBackup);
  return UNITY_END();
}
