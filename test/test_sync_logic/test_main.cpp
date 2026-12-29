#include <unity.h>

#include "sync_logic.h"

static void macSet(uint8_t out[6], uint8_t a0) {
  out[0] = a0;
  out[1] = 0x11;
  out[2] = 0x22;
  out[3] = 0x33;
  out[4] = 0x44;
  out[5] = 0x55;
}

void testHeartbeatIsAboutOneSecond() {
  TEST_ASSERT_EQUAL_UINT32(1000, kSyncHeartbeatMs);
  TEST_ASSERT_EQUAL_UINT32(30000, kSyncPairingWindowMs);
  TEST_ASSERT_EQUAL_UINT8(199, MAX_BRIGHTNESS);
}

void testLowestMacIsLeader() {
  uint8_t self[6];
  uint8_t peers[12];
  uint8_t paired[2];
  macSet(self, 0x20);
  macSet(peers, 0x10);
  macSet(peers + 6, 0x30);
  paired[0] = 1;
  paired[1] = 1;
  TEST_ASSERT_FALSE(syncSelfIsLeader(self, peers, paired, 2));
  TEST_ASSERT_TRUE(syncSenderIsClockLeader(peers, self, peers, paired, 2));
  TEST_ASSERT_FALSE(syncSenderIsClockLeader(peers + 6, self, peers, paired, 2));

  paired[0] = 0;
  TEST_ASSERT_TRUE(syncSelfIsLeader(self, peers, paired, 2));
  TEST_ASSERT_TRUE(syncSelfIsLeader(self, peers, paired, 0));
}

void testPairingWindowRejectsStrangers() {
  TEST_ASSERT_FALSE(pairingWindowIsOpen(1000, 0, false));
  TEST_ASSERT_TRUE(pairingWindowIsOpen(1000, 1000 + kSyncPairingWindowMs, true));
  TEST_ASSERT_EQUAL_UINT32(500, pairingWindowRemainingMs(1000, 1500, true));
  TEST_ASSERT_FALSE(pairingWindowIsOpen(1500, 1500, true));
  TEST_ASSERT_EQUAL_UINT32(0, pairingWindowRemainingMs(1500, 1500, true));

  uint32_t nearWrap = 0xFFFFF000u;
  uint32_t wrappedDeadline = nearWrap + kSyncPairingWindowMs;
  TEST_ASSERT_TRUE(pairingWindowIsOpen(nearWrap, wrappedDeadline, true));
  TEST_ASSERT_EQUAL_UINT32(kSyncPairingWindowMs,
                           pairingWindowRemainingMs(nearWrap, wrappedDeadline, true));
  TEST_ASSERT_TRUE(pairingWindowIsOpen(100, wrappedDeadline, true));
  TEST_ASSERT_FALSE(pairingWindowIsOpen(wrappedDeadline, wrappedDeadline, true));

  uint32_t deadline = 30000;
  uint32_t longAfter = deadline + 0x80000001u;
  TEST_ASSERT_FALSE(pairingWindowIsOpen(longAfter, deadline, true));
  TEST_ASSERT_EQUAL_UINT32(0, pairingWindowRemainingMs(longAfter, deadline, true));

  TEST_ASSERT_FALSE(acceptPairRequest(false, false, false));
  TEST_ASSERT_TRUE(acceptPairRequest(false, true, false));
  TEST_ASSERT_TRUE(acceptPairRequest(true, false, false));
  TEST_ASSERT_TRUE(acceptPairRequest(false, false, true));

  TEST_ASSERT_FALSE(acceptUnauthenticatedPair(false, false));
  TEST_ASSERT_TRUE(acceptUnauthenticatedPair(true, false));
  TEST_ASSERT_TRUE(acceptUnauthenticatedPair(false, true));
}

void testShowHeartbeatCatchUp() {
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_IGNORE,
                        syncDecideShowHeartbeat(true, true, 0, 0, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_IGNORE,
                        syncDecideShowHeartbeat(false, true, 4, 0, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_IGNORE,
                        syncDecideShowHeartbeat(true, false, 4, 0, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_APPLY,
                        syncDecideShowHeartbeat(true, true, 4, 0, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_APPLY,
                        syncDecideShowHeartbeat(true, true, 5, 4, false));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_IGNORE,
                        syncDecideShowHeartbeat(true, true, 4, 4, false));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_RESEND_LOCAL,
                        syncDecideShowHeartbeat(true, true, 4, 4, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_IGNORE,
                        syncDecideShowHeartbeat(true, true, 3, 4, true));
}

void testFollowerEditAdoptedOnce() {
  TEST_ASSERT_FALSE(leaderAdoptsFollowerEdit(0, 0));
  TEST_ASSERT_TRUE(leaderAdoptsFollowerEdit(1, 0));
  TEST_ASSERT_FALSE(leaderAdoptsFollowerEdit(1, 1));
  TEST_ASSERT_TRUE(leaderAdoptsFollowerEdit(2, 1));
  TEST_ASSERT_FALSE(leaderAdoptsFollowerEdit(1, 2));
}

// A delayed proposal with an older id is not a new edit. Clearing the applied
// sequence, which pair, unpair, and a return to mirror do, makes the leader's
// current sequence apply instead of being sent back as a local edit.
void testOrderingRejectsStaleEdits() {
  TEST_ASSERT_FALSE(leaderAdoptsFollowerEdit(3, 5));
  TEST_ASSERT_FALSE(leaderAdoptsFollowerEdit(5, 5));
  TEST_ASSERT_TRUE(leaderAdoptsFollowerEdit(6, 5));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_APPLY,
                        syncDecideShowHeartbeat(true, true, 5, 0, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_RESEND_LOCAL,
                        syncDecideShowHeartbeat(true, true, 5, 5, true));
  TEST_ASSERT_EQUAL_INT(SYNC_SHOW_IGNORE,
                        syncDecideShowHeartbeat(true, true, 4, 5, true));
}

void testClockOffsetUsesOneLeaderAndRtt() {
  TEST_ASSERT_EQUAL_INT32(1002, followerClockOffsetMs(10000, 9000, 2));
  TEST_ASSERT_EQUAL_INT32(-998, followerClockOffsetMs(9000, 10000, 2));
  TEST_ASSERT_TRUE(rttSampleAcceptable(1000, 1000 + kSyncMaxRttMs));
  TEST_ASSERT_FALSE(rttSampleAcceptable(1000, 1001 + kSyncMaxRttMs));

  SyncRttAverage avg;
  memset(&avg, 0, sizeof(avg));
  TEST_ASSERT_EQUAL_UINT16(0, rttAverageHalfMs(&avg));
  rttAveragePush(&avg, 10);
  rttAveragePush(&avg, 20);
  rttAveragePush(&avg, 30);
  TEST_ASSERT_EQUAL_UINT16(10, rttAverageHalfMs(&avg));
  rttAveragePush(&avg, 4);
  TEST_ASSERT_EQUAL_UINT8(3, avg.count);
  TEST_ASSERT_EQUAL_UINT16(9, rttAverageHalfMs(&avg));
}

void testShowBrightnessStaysAt199() {
  SyncShowState show;
  memset(&show, 0, sizeof(show));
  show.brightness = 200;
  syncClampShowBrightness(&show);
  TEST_ASSERT_EQUAL_UINT8(199, show.brightness);
  show.brightness = 199;
  syncClampShowBrightness(&show);
  TEST_ASSERT_EQUAL_UINT8(199, show.brightness);
  show.brightness = 0;
  syncClampShowBrightness(&show);
  TEST_ASSERT_EQUAL_UINT8(0, show.brightness);
}

void testPersistRoundTrip() {
  SyncPersistImage image;
  memset(&image, 0, sizeof(image));
  image.syncMode = 1;
  image.peerCount = 1;
  image.stateSeq = 0x01020304;
  image.nextEditId = 7;
  image.show.mode = 2;
  image.show.index = 9;
  image.show.brightness = 250;
  image.show.fps = 1000;
  image.show.patternIndex = 4;
  image.show.patternType = 3;
  image.show.r1 = 1;
  image.show.g1 = 2;
  image.show.b1 = 3;
  image.show.r2 = 4;
  image.show.g2 = 5;
  image.show.b2 = 6;
  image.show.speed = 40;
  image.show.hasPattern = 1;
  image.peers[0].mac[0] = 0xAA;
  image.peers[0].mac[5] = 0x11;
  image.peers[0].recvCounter = 0x11223344;
  image.peers[0].paired = 1;
  image.peerCount = 2;
  image.peers[1].mac[0] = 0xBB;
  image.peers[1].recvCounter = 0x55667788;
  image.peers[1].paired = 0;
  image.retiredCount = 1;
  image.retired[0].mac[0] = 0xCC;
  image.retired[0].counter = 77;
  image.groupKey[0] = 0xAB;
  image.groupKey[15] = 0xCD;
  image.keyOwner[0] = 0x10;
  image.sendCounter = 9;
  syncCopyName(image.peers[0].name, kSyncPeerNameLen, "left-poi");

  uint8_t buf[kSyncPersistSize];
  TEST_ASSERT_TRUE(syncPersistPack(buf, sizeof(buf), image));
  TEST_ASSERT_EQUAL_UINT8(kSyncPersistMagic, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(kSyncPersistVersion, buf[1]);
  TEST_ASSERT_EQUAL_UINT8(199, buf[14]);

  SyncPersistImage out;
  TEST_ASSERT_TRUE(syncPersistUnpack(buf, sizeof(buf), &out));
  TEST_ASSERT_EQUAL_UINT8(1, out.syncMode);
  TEST_ASSERT_EQUAL_UINT8(2, out.peerCount);
  TEST_ASSERT_EQUAL_UINT32(0x01020304, out.stateSeq);
  TEST_ASSERT_EQUAL_UINT32(7, out.nextEditId);
  TEST_ASSERT_EQUAL_UINT8(2, out.show.mode);
  TEST_ASSERT_EQUAL_UINT8(9, out.show.index);
  TEST_ASSERT_EQUAL_UINT8(199, out.show.brightness);
  TEST_ASSERT_EQUAL_UINT16(1000, out.show.fps);
  TEST_ASSERT_EQUAL_UINT8(1, out.show.hasPattern);
  TEST_ASSERT_EQUAL_UINT8(6, out.show.b2);
  TEST_ASSERT_EQUAL_UINT8(0xAA, out.peers[0].mac[0]);
  TEST_ASSERT_EQUAL_UINT8(0x11, out.peers[0].mac[5]);
  TEST_ASSERT_EQUAL_STRING("left-poi", out.peers[0].name);
  TEST_ASSERT_EQUAL_UINT32(0x11223344, out.peers[0].recvCounter);
  TEST_ASSERT_EQUAL_UINT8(1, out.peers[0].paired);
  TEST_ASSERT_EQUAL_UINT8(0xBB, out.peers[1].mac[0]);
  TEST_ASSERT_EQUAL_UINT32(0x55667788, out.peers[1].recvCounter);
  TEST_ASSERT_EQUAL_UINT8(0, out.peers[1].paired);
  TEST_ASSERT_EQUAL_UINT8(1, out.retiredCount);
  TEST_ASSERT_EQUAL_UINT8(0xCC, out.retired[0].mac[0]);
  TEST_ASSERT_EQUAL_UINT32(77, out.retired[0].counter);

  uint8_t v3[kSyncPersistSizeV3];
  memcpy(v3, buf, sizeof(v3));
  v3[1] = 3;
  SyncPersistImage legacy;
  TEST_ASSERT_TRUE(syncPersistUnpack(v3, sizeof(v3), &legacy));
  TEST_ASSERT_EQUAL_UINT8(2, legacy.peerCount);
  TEST_ASSERT_EQUAL_UINT8(0, legacy.retiredCount);
  TEST_ASSERT_EQUAL_UINT32(40, syncRecvCounterForRejoin(0, 40));
  TEST_ASSERT_EQUAL_UINT32(50, syncRecvCounterForRejoin(50, 40));
  TEST_ASSERT_EQUAL_UINT32(1, syncRecvCounterForRejoin(0xFFFFFFF0u, 1));
  TEST_ASSERT_EQUAL_UINT8(0xAB, out.groupKey[0]);
  TEST_ASSERT_EQUAL_UINT8(0xCD, out.groupKey[15]);
  TEST_ASSERT_EQUAL_UINT8(0x10, out.keyOwner[0]);
  TEST_ASSERT_EQUAL_UINT32(9, out.sendCounter);

  buf[1] = 2;
  TEST_ASSERT_FALSE(syncPersistUnpack(buf, sizeof(buf), &out));
  buf[1] = 99;
  TEST_ASSERT_FALSE(syncPersistUnpack(buf, sizeof(buf), &out));
  TEST_ASSERT_FALSE(syncPersistUnpack(buf, 10, &out));
  image.peerCount = 7;
  TEST_ASSERT_FALSE(syncPersistPack(buf, sizeof(buf), image));
}

void testRetiredCountersAreSeparate() {
  SyncRetiredRecord rows[kSyncMaxPeers];
  memset(rows, 0, sizeof(rows));
  for (uint8_t i = 0; i < kSyncMaxPeers; i++) {
    rows[i].mac[0] = (uint8_t)(0xA0 + i);
    rows[i].counter = 100u + i;
  }
  uint8_t buf[kSyncRetiredSize];
  TEST_ASSERT_TRUE(syncRetiredPack(buf, sizeof(buf), rows, kSyncMaxPeers));
  TEST_ASSERT_EQUAL_UINT8(kSyncRetiredMagic, buf[0]);
  TEST_ASSERT_EQUAL_UINT8(kSyncMaxPeers, buf[2]);

  SyncRetiredRecord out[kSyncMaxPeers];
  uint8_t count = 0;
  TEST_ASSERT_TRUE(syncRetiredUnpack(buf, sizeof(buf), out, &count));
  TEST_ASSERT_EQUAL_UINT8(kSyncMaxPeers, count);
  TEST_ASSERT_EQUAL_UINT8(0xA5, out[5].mac[0]);
  TEST_ASSERT_EQUAL_UINT32(105u, out[5].counter);

  uint8_t drop[6];
  memset(drop, 0, sizeof(drop));
  drop[0] = 0xA2;
  int left = syncRetiredForget(out, count, drop);
  TEST_ASSERT_EQUAL_INT(5, left);
  TEST_ASSERT_EQUAL_UINT8(0xA3, out[2].mac[0]);
  TEST_ASSERT_EQUAL_UINT32(103u, out[2].counter);
  TEST_ASSERT_EQUAL_UINT8(0, out[5].mac[0]);

  buf[1] = 99;
  TEST_ASSERT_FALSE(syncRetiredUnpack(buf, sizeof(buf), out, &count));
  TEST_ASSERT_FALSE(syncRetiredPack(buf, sizeof(buf), rows, 7));
}

void testGroupKeyAndReplay() {
  uint8_t low[6];
  uint8_t high[6];
  uint8_t keyLow[16];
  uint8_t keyHigh[16];
  uint8_t outKey[16];
  uint8_t outOwner[6];
  macSet(low, 0x10);
  macSet(high, 0x20);
  memset(keyLow, 0x11, sizeof(keyLow));
  memset(keyHigh, 0x22, sizeof(keyHigh));

  syncChooseGroupKey(false, high, keyHigh, false, low, keyLow, outKey, outOwner);
  TEST_ASSERT_EQUAL_UINT8(0x11, outKey[0]);
  TEST_ASSERT_EQUAL_UINT8(0x10, outOwner[0]);

  syncChooseGroupKey(true, high, keyHigh, false, low, keyLow, outKey, outOwner);
  TEST_ASSERT_EQUAL_UINT8(0x22, outKey[0]);

  syncChooseGroupKey(false, high, keyHigh, true, low, keyLow, outKey, outOwner);
  TEST_ASSERT_EQUAL_UINT8(0x11, outKey[0]);

  uint8_t zeros[16];
  memset(zeros, 0, sizeof(zeros));
  TEST_ASSERT_TRUE(syncKeyIsZero(zeros));
  syncChooseGroupKey(false, high, zeros, false, low, keyLow, outKey, outOwner);
  TEST_ASSERT_EQUAL_UINT8(0x11, outKey[0]);

  TEST_ASSERT_TRUE(syncCounterNewer(1, 0));
  TEST_ASSERT_FALSE(syncCounterNewer(5, 5));
  TEST_ASSERT_FALSE(syncCounterNewer(4, 5));
  TEST_ASSERT_TRUE(syncCounterNewer(0, 0xFFFFFFFFu));

  uint8_t digest[32];
  SyncSha256 sha;
  syncSha256Init(&sha);
  syncSha256Update(&sha, (const uint8_t*)"abc", 3);
  syncSha256Final(&sha, digest);
  TEST_ASSERT_EQUAL_UINT8(0xba, digest[0]);
  TEST_ASSERT_EQUAL_UINT8(0x78, digest[1]);
  TEST_ASSERT_EQUAL_UINT8(0xad, digest[31]);

  const char* hmacKey = "key";
  const char* hmacMsg = "The quick brown fox jumps over the lazy dog";
  syncHmacSha256((const uint8_t*)hmacKey, 3, (const uint8_t*)hmacMsg, 43, digest);
  TEST_ASSERT_EQUAL_UINT8(0xf7, digest[0]);
  TEST_ASSERT_EQUAL_UINT8(0xbc, digest[1]);
  TEST_ASSERT_EQUAL_UINT8(0xd8, digest[31]);

  uint8_t tagA[8];
  uint8_t tagB[8];
  uint8_t frame[4] = {0x4E, 0x50, 0x20, 0x01};
  syncAuthTag(keyLow, frame, sizeof(frame), tagA);
  syncAuthTag(keyLow, frame, sizeof(frame), tagB);
  TEST_ASSERT_TRUE(syncAuthTagEqual(tagA, tagB, 8));
  frame[3] = 0x02;
  syncAuthTag(keyLow, frame, sizeof(frame), tagB);
  TEST_ASSERT_FALSE(syncAuthTagEqual(tagA, tagB, 8));
  TEST_ASSERT_TRUE(syncMessageNeedsAuth(0x20));
  TEST_ASSERT_FALSE(syncMessageNeedsAuth(0x01));
  TEST_ASSERT_FALSE(syncMessageNeedsAuth(0x02));

  uint8_t other[6];
  macSet(other, 0x30);
  syncAuthTagForSender(keyLow, low, high, frame, sizeof(frame), tagA);
  syncAuthTagForSender(keyLow, high, high, frame, sizeof(frame), tagB);
  TEST_ASSERT_FALSE(syncAuthTagEqual(tagA, tagB, 8));
  syncAuthTagForSender(keyLow, low, other, frame, sizeof(frame), tagB);
  TEST_ASSERT_FALSE(syncAuthTagEqual(tagA, tagB, 8));
  syncAuthTagForSender(keyLow, low, high, frame, sizeof(frame), tagB);
  TEST_ASSERT_TRUE(syncAuthTagEqual(tagA, tagB, 8));
  TEST_ASSERT_TRUE(syncAuthTagForLocalOrBroadcast(
      keyLow, low, high, frame, sizeof(frame), tagA));
  TEST_ASSERT_FALSE(syncAuthTagForLocalOrBroadcast(
      keyLow, low, other, frame, sizeof(frame), tagA));
  uint8_t broadcast[6];
  memset(broadcast, 0xFF, sizeof(broadcast));
  syncAuthTagForSender(keyLow, low, broadcast, frame, sizeof(frame), tagA);
  TEST_ASSERT_TRUE(syncAuthTagForLocalOrBroadcast(
      keyLow, low, other, frame, sizeof(frame), tagA));
  TEST_ASSERT_EQUAL_INT(SYNC_AUTH_BROADCAST,
                        syncAuthMatchDest(keyLow, low, other, frame, sizeof(frame), tagA));
  syncAuthTagForSender(keyLow, low, high, frame, sizeof(frame), tagA);
  TEST_ASSERT_EQUAL_INT(SYNC_AUTH_UNICAST,
                        syncAuthMatchDest(keyLow, low, high, frame, sizeof(frame), tagA));
  TEST_ASSERT_EQUAL_INT(SYNC_AUTH_NONE,
                        syncAuthMatchDest(keyLow, low, other, frame, sizeof(frame), tagA));

  TEST_ASSERT_EQUAL_UINT32(256u, syncSendCounterAfterBoot(0));
  TEST_ASSERT_EQUAL_UINT32(512u, syncSendCounterAfterBoot(256));
  TEST_ASSERT_TRUE(syncCounterNewer(syncSendCounterAfterBoot(0xFFFFFFF0u), 0xFFFFFFF0u));
}

void testIndependentSetCommandFilter() {
  TEST_ASSERT_FALSE(syncAcceptSetCommand(false, SYNC_AUTH_UNICAST));
  TEST_ASSERT_FALSE(syncAcceptSetCommand(false, SYNC_AUTH_BROADCAST));
  TEST_ASSERT_TRUE(syncAcceptSetCommand(true, SYNC_AUTH_UNICAST));
  TEST_ASSERT_FALSE(syncAcceptSetCommand(true, SYNC_AUTH_BROADCAST));
  TEST_ASSERT_FALSE(syncAcceptSetCommand(true, SYNC_AUTH_NONE));
  TEST_ASSERT_TRUE(syncAcceptMirrorContent(true));
  TEST_ASSERT_FALSE(syncAcceptMirrorContent(false));
}

void testMirrorContentChunkRoundTrip() {
  TEST_ASSERT_EQUAL_UINT8(234, kSyncMaxPayload);
  TEST_ASSERT_EQUAL_UINT8(230, kSyncChunkDataMax);
  TEST_ASSERT_EQUAL_UINT32(38400u, kSyncMaxImageBytes);
  TEST_ASSERT_EQUAL_UINT16(167, syncChunkCount(kSyncMaxImageBytes));
  TEST_ASSERT_EQUAL_UINT8(230, syncChunkDataLen(kSyncMaxImageBytes, 0));
  TEST_ASSERT_EQUAL_UINT8(220, syncChunkDataLen(kSyncMaxImageBytes, 166));
  TEST_ASSERT_EQUAL_UINT8(0, syncChunkDataLen(kSyncMaxImageBytes, 167));

  uint8_t src[500];
  uint8_t dst[500];
  for (int i = 0; i < 500; i++) src[i] = (uint8_t)(i * 3);
  memset(dst, 0, sizeof(dst));

  SyncContentBegin begin;
  memset(&begin, 0, sizeof(begin));
  begin.transferId = 7;
  begin.kind = kSyncContentKindImage;
  begin.slot = 5;
  begin.width = 10;
  begin.height = 10;
  begin.totalBytes = 300;
  begin.chunkCount = syncChunkCount(300);
  begin.crc32 = syncCrc32(src, 300);
  begin.idLen = 4;
  memcpy(begin.id, "star", 4);
  begin.id[4] = '\0';
  TEST_ASSERT_EQUAL_UINT16(2, begin.chunkCount);
  TEST_ASSERT_TRUE(syncContentBeginValid(begin));

  uint8_t packed[kSyncContentBeginLen + 31];
  syncContentPackBegin(packed, begin);
  SyncContentBegin unpacked;
  TEST_ASSERT_TRUE(syncContentUnpackBegin(packed, syncContentBeginPackedLen(begin), &unpacked));
  TEST_ASSERT_EQUAL_UINT16(7, unpacked.transferId);
  TEST_ASSERT_EQUAL_UINT32(begin.crc32, unpacked.crc32);
  TEST_ASSERT_EQUAL_STRING("star", unpacked.id);
  TEST_ASSERT_TRUE(syncAcceptStorageContent(true));
  TEST_ASSERT_FALSE(syncAcceptMirrorContent(false));

  SyncContentRx rx;
  TEST_ASSERT_TRUE(syncContentRxStart(&rx, unpacked));
  uint8_t firstLen = syncChunkDataLen(300, 0);
  TEST_ASSERT_TRUE(syncContentRxTakeChunk(&rx, dst, sizeof(dst), 7, 0, src, firstLen));
  TEST_ASSERT_FALSE(syncContentRxComplete(&rx, dst));
  TEST_ASSERT_TRUE(syncContentRxTakeChunk(&rx, dst, sizeof(dst), 7, 0, src, firstLen));
  uint8_t secondLen = syncChunkDataLen(300, 1);
  TEST_ASSERT_TRUE(syncContentRxTakeChunk(&rx, dst, sizeof(dst), 7, 1, src + 230, secondLen));
  TEST_ASSERT_TRUE(syncContentRxComplete(&rx, dst));
  TEST_ASSERT_EQUAL_UINT8(src[0], dst[0]);
  TEST_ASSERT_EQUAL_UINT8(src[299], dst[299]);

  dst[10] ^= 0xFF;
  TEST_ASSERT_FALSE(syncContentRxComplete(&rx, dst));

  uint8_t ack[kSyncContentAckLen];
  syncContentPackAck(ack, 7, rx.bitmap);
  uint16_t ackId = 0;
  uint8_t ackBits[kSyncContentBitmapBytes];
  TEST_ASSERT_TRUE(syncContentUnpackAck(ack, kSyncContentAckLen, &ackId, ackBits));
  TEST_ASSERT_EQUAL_UINT16(7, ackId);
  TEST_ASSERT_TRUE(syncBitmapComplete(ackBits, kSyncContentBitmapBytes, 2));

  begin.totalBytes = 299;
  TEST_ASSERT_FALSE(syncContentBeginValid(begin));
  begin.slot = 200;
  begin.totalBytes = 300;
  TEST_ASSERT_FALSE(syncContentBeginValid(begin));
}

void testMirrorSequenceFitsOneChunk() {
  uint8_t seq[9] = {1, 2, 1, 5, 0x07, 0xD0, 0x80 | 3, 0x03, 0xE8};
  TEST_ASSERT_EQUAL_UINT16(1, syncChunkCount(sizeof(seq)));
  TEST_ASSERT_EQUAL_UINT8(9, syncChunkDataLen(sizeof(seq), 0));
  TEST_ASSERT_TRUE(sizeof(seq) <= kSyncChunkDataMax);

  SyncContentBegin begin;
  memset(&begin, 0, sizeof(begin));
  begin.transferId = 3;
  begin.kind = kSyncContentKindSequence;
  begin.slot = 1;
  begin.totalBytes = sizeof(seq);
  begin.chunkCount = 1;
  begin.crc32 = syncCrc32(seq, sizeof(seq));
  TEST_ASSERT_TRUE(syncContentBeginValid(begin));

  uint8_t dst[kSyncMaxSeqBytes];
  memset(dst, 0, sizeof(dst));
  SyncContentRx rx;
  TEST_ASSERT_TRUE(syncContentRxStart(&rx, begin));
  TEST_ASSERT_TRUE(syncContentRxTakeChunk(&rx, dst, sizeof(dst), 3, 0, seq, sizeof(seq)));
  TEST_ASSERT_TRUE(syncContentRxComplete(&rx, dst));
  TEST_ASSERT_EQUAL_UINT8(1, dst[0]);
  TEST_ASSERT_EQUAL_UINT8(0x83, dst[6]);

  begin.slot = 0;
  TEST_ASSERT_FALSE(syncContentBeginValid(begin));

  TEST_ASSERT_TRUE(syncSequencePayloadValid(seq, sizeof(seq)));
  uint8_t badCount[9] = {1, 255, 1, 5, 0x07, 0xD0, 0x80 | 3, 0x03, 0xE8};
  TEST_ASSERT_FALSE(syncSequencePayloadValid(badCount, sizeof(badCount)));
  uint8_t fadePattern[6] = {1, 1, 1, 0x80 | 19, 0x00, 0x64};
  TEST_ASSERT_TRUE(syncSequencePayloadValid(fadePattern, sizeof(fadePattern)));
  uint8_t badPattern[6] = {1, 1, 1, 0x80 | 20, 0x00, 0x64};
  TEST_ASSERT_FALSE(syncSequencePayloadValid(badPattern, sizeof(badPattern)));
  uint8_t shortSeq[3] = {1, 1, 1};
  TEST_ASSERT_FALSE(syncSequencePayloadValid(shortSeq, sizeof(shortSeq)));
}

void testLegacySyncRoutesRemoved() {
  TEST_ASSERT_FALSE(syncLegacyHttpRemoved(SYNC_LEGACY_STATUS));
  TEST_ASSERT_FALSE(syncLegacyHttpRemoved(SYNC_LEGACY_DISCOVER));
  TEST_ASSERT_FALSE(syncLegacyHttpRemoved(SYNC_LEGACY_DATA));
  TEST_ASSERT_TRUE(syncLegacyHttpRemoved(SYNC_LEGACY_PUSH));
  TEST_ASSERT_TRUE(syncLegacyHttpRemoved(SYNC_LEGACY_EXECUTE));
}

void testContentBeginSenderAndApplyHold() {
  uint8_t a[6];
  uint8_t b[6];
  macSet(a, 0x20);
  macSet(b, 0x30);
  TEST_ASSERT_TRUE(syncMacEqual(a, a));
  TEST_ASSERT_FALSE(syncMacEqual(a, b));

  TEST_ASSERT_EQUAL_INT(SYNC_CONTENT_BEGIN_REJECT,
                        syncDecideContentBegin(true, false, true, false));
  TEST_ASSERT_EQUAL_INT(SYNC_CONTENT_BEGIN_REJECT,
                        syncDecideContentBegin(false, true, false, true));
  TEST_ASSERT_EQUAL_INT(SYNC_CONTENT_BEGIN_REACK,
                        syncDecideContentBegin(false, true, true, true));
  TEST_ASSERT_EQUAL_INT(SYNC_CONTENT_BEGIN_START,
                        syncDecideContentBegin(false, true, true, false));
  TEST_ASSERT_EQUAL_INT(SYNC_CONTENT_BEGIN_START,
                        syncDecideContentBegin(false, false, false, false));
  TEST_ASSERT_FALSE(syncReceivedContentShouldSend());
  TEST_ASSERT_TRUE(kSyncContentMaxRetries >= 20);

  TEST_ASSERT_TRUE(syncAcceptContentChunk(true, true));
  TEST_ASSERT_FALSE(syncAcceptContentChunk(true, false));
  TEST_ASSERT_FALSE(syncAcceptContentChunk(false, true));
}

void testMirrorSlotAllocatorAndCatchUp() {
  TEST_ASSERT_EQUAL_UINT8(6, syncNextImageSlotAfterStore(5, 5));
  TEST_ASSERT_EQUAL_UINT8(10, syncNextImageSlotAfterStore(10, 5));
  TEST_ASSERT_EQUAL_UINT8(5, syncNextImageSlotAfterStore(127, 127));
  TEST_ASSERT_EQUAL_UINT8(5, syncNextImageSlotAfterStore(5, 127));
  TEST_ASSERT_EQUAL_UINT8(10, syncNextImageSlotAfterStore(10, 127));
  TEST_ASSERT_EQUAL_UINT8(5, syncNextImageSlotAfterStore(5, 3));

  TEST_ASSERT_TRUE(syncLeaderSendsContentCatchUp(true, true));
  TEST_ASSERT_FALSE(syncLeaderSendsContentCatchUp(true, false));
  TEST_ASSERT_FALSE(syncLeaderSendsContentCatchUp(false, true));

  TEST_ASSERT_EQUAL_UINT8(0, syncContentCursorAfterRetire(1, 0));
  TEST_ASSERT_EQUAL_UINT8(1, syncContentCursorAfterRetire(2, 0));
  TEST_ASSERT_EQUAL_UINT8(2, syncContentCursorAfterRetire(2, 3));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testHeartbeatIsAboutOneSecond);
  RUN_TEST(testLowestMacIsLeader);
  RUN_TEST(testPairingWindowRejectsStrangers);
  RUN_TEST(testShowHeartbeatCatchUp);
  RUN_TEST(testFollowerEditAdoptedOnce);
  RUN_TEST(testOrderingRejectsStaleEdits);
  RUN_TEST(testClockOffsetUsesOneLeaderAndRtt);
  RUN_TEST(testShowBrightnessStaysAt199);
  RUN_TEST(testPersistRoundTrip);
  RUN_TEST(testRetiredCountersAreSeparate);
  RUN_TEST(testGroupKeyAndReplay);
  RUN_TEST(testIndependentSetCommandFilter);
  RUN_TEST(testMirrorContentChunkRoundTrip);
  RUN_TEST(testMirrorSequenceFitsOneChunk);
  RUN_TEST(testLegacySyncRoutesRemoved);
  RUN_TEST(testContentBeginSenderAndApplyHold);
  RUN_TEST(testMirrorSlotAllocatorAndCatchUp);
  return UNITY_END();
}
