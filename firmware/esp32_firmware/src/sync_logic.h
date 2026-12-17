/*
 * Pure multi-poi sync decisions. No ESP-NOW, no Arduino.
 *
 * The show heartbeat is the idea in Adafruit Supernova POV Pixel Poi V2:
 * the controller repeats the whole show about once a second so a poi that
 * missed a packet or rebooted can catch up. That code is MIT, written by
 * Erin St Blaine for Adafruit Industries.
 * https://github.com/adafruit/Adafruit_Learning_System_Guides/blob/988cbb9/Supernova_POV_Poi_V2/controller/code.py
 * https://learn.adafruit.com/supernova-pov-pixel-poi-v2
 *
 * One sender for the clock and the show is the idea in SmartPoi (GitHub
 * tomjuggler; the source credits Tom Hastings in SmartPoiOffline). The main
 * poi broadcasts state and the auxiliary applies it. Neither repository
 * publishes a license, so this is the idea only: no SmartPoi source is copied.
 * https://github.com/tomjuggler/SmartPoi_ESP32/blob/a264956/src/UDPHandler.cpp
 * https://github.com/tomjuggler/SmartPoiOffline
 *
 * Who is leader is the lowest MAC, not a stored main/aux flag, so a reboot
 * does not depend on which poi booted first. The 30 s pairing window is the
 * one proposed in docs/AUDIT_settings_pairing_sound.md.
 */

#ifndef SYNC_LOGIC_H
#define SYNC_LOGIC_H

#include <stdint.h>
#include <string.h>

#include "LedPower.h"

static const uint32_t kSyncPairingWindowMs = 30000;
static const uint32_t kSyncHeartbeatMs = 1000;
static const uint32_t kSyncTimePeriodMs = 5000;
static const uint32_t kSyncPeerTimeoutMs = 10000;
static const uint32_t kSyncMaxRttMs = 50;
static const uint8_t kSyncHeartbeatVersion = 2;
static const uint8_t kSyncHeartbeatFlagAuthoritative = 0x01;
static const int kSyncMaxPeers = 6;
static const int kSyncPeerNameLen = 24;

static const uint8_t kSyncPersistMagic = 0xE1;
static const uint8_t kSyncPersistVersion = 1;
static const size_t kSyncPersistSize = 208;

struct SyncShowState {
  uint8_t mode;
  uint8_t index;
  uint8_t brightness;
  uint16_t fps;
  uint8_t patternIndex;
  uint8_t patternType;
  uint8_t r1;
  uint8_t g1;
  uint8_t b1;
  uint8_t r2;
  uint8_t g2;
  uint8_t b2;
  uint8_t speed;
  uint8_t hasPattern;
  uint32_t stateSeq;
};

struct SyncPersistPeer {
  uint8_t mac[6];
  char name[kSyncPeerNameLen];
};

struct SyncPersistImage {
  uint8_t syncMode;
  uint8_t peerCount;
  uint32_t stateSeq;
  uint32_t nextEditId;
  SyncShowState show;
  SyncPersistPeer peers[kSyncMaxPeers];
};

enum SyncShowDecision {
  SYNC_SHOW_IGNORE = 0,
  SYNC_SHOW_APPLY = 1,
  SYNC_SHOW_RESEND_LOCAL = 2
};

struct SyncRttAverage {
  uint16_t samples[3];
  uint8_t count;
};

inline int syncMacCompare(const uint8_t* a, const uint8_t* b) {
  for (int i = 0; i < 6; i++) {
    if (a[i] < b[i]) return -1;
    if (a[i] > b[i]) return 1;
  }
  return 0;
}

// True when no paired peer has a MAC below ours. A poi with no peers is the
// leader of its own show, so a later pair still has a saved sequence.
inline bool syncSelfIsLeader(const uint8_t self[6], const uint8_t* peerMacs,
                             const uint8_t* paired, int peerCount) {
  if (peerCount < 0) return true;
  for (int i = 0; i < peerCount; i++) {
    if (!paired[i]) continue;
    if (syncMacCompare(peerMacs + (i * 6), self) < 0) return false;
  }
  return true;
}

// True when `sender` is a lower MAC than we are and no paired peer is lower
// than `sender`. The caller has already required that `sender` is paired.
inline bool syncSenderIsClockLeader(const uint8_t sender[6], const uint8_t self[6],
                                    const uint8_t* peerMacs, const uint8_t* paired,
                                    int peerCount) {
  if (syncMacCompare(sender, self) >= 0) return false;
  if (peerCount < 0) return true;
  for (int i = 0; i < peerCount; i++) {
    if (!paired[i]) continue;
    if (syncMacCompare(peerMacs + (i * 6), sender) < 0) return false;
  }
  return true;
}

inline bool pairingWindowIsOpen(uint32_t nowMs, uint32_t deadlineMs, bool armed) {
  if (!armed) return false;
  return (int32_t)(deadlineMs - nowMs) > 0;
}

inline uint32_t pairingWindowRemainingMs(uint32_t nowMs, uint32_t deadlineMs, bool armed) {
  if (!pairingWindowIsOpen(nowMs, deadlineMs, armed)) return 0;
  return deadlineMs - nowMs;
}

// A saved peer is accepted after reboot. A new peer needs the window, unless
// auto-pair was turned back on.
inline bool acceptPairRequest(bool alreadyPaired, bool windowOpen, bool autoPair) {
  return alreadyPaired || windowOpen || autoPair;
}

inline bool syncShowContentEqual(const SyncShowState& a, const SyncShowState& b) {
  return a.mode == b.mode && a.index == b.index && a.brightness == b.brightness &&
         a.fps == b.fps && a.patternIndex == b.patternIndex &&
         a.patternType == b.patternType && a.r1 == b.r1 && a.g1 == b.g1 &&
         a.b1 == b.b1 && a.r2 == b.r2 && a.g2 == b.g2 && a.b2 == b.b2 &&
         a.speed == b.speed && a.hasPattern == b.hasPattern;
}

inline void syncClampShowBrightness(SyncShowState* show) {
  if (!show) return;
  show->brightness = clampBrightness(show->brightness);
}

// Follower rule for a leader heartbeat. Sequence 0 means the leader has not
// published a show yet. A higher sequence replaces the local show. The same
// sequence with different bytes means our edit has not been adopted, so the
// follower sends it again instead of reverting.
inline SyncShowDecision syncDecideShowHeartbeat(bool localMirror, bool senderIsLeader,
                                                uint32_t incomingSeq, uint32_t lastAppliedSeq,
                                                bool contentDiffers) {
  if (!localMirror || !senderIsLeader) return SYNC_SHOW_IGNORE;
  if (incomingSeq == 0 || incomingSeq < lastAppliedSeq) return SYNC_SHOW_IGNORE;
  if (incomingSeq > lastAppliedSeq) return SYNC_SHOW_APPLY;
  if (contentDiffers) return SYNC_SHOW_RESEND_LOCAL;
  return SYNC_SHOW_IGNORE;
}

// editId 0 is not a follower edit. The same id is a retransmit.
inline bool leaderAdoptsFollowerEdit(uint32_t editId, uint32_t lastSeenEditId) {
  return editId != 0 && editId != lastSeenEditId;
}

inline int32_t followerClockOffsetMs(uint32_t leaderMillis, uint32_t localMillis,
                                     uint16_t rttHalfMs) {
  return (int32_t)(leaderMillis - localMillis) + (int32_t)rttHalfMs;
}

inline bool rttSampleAcceptable(uint32_t sentMs, uint32_t nowMs) {
  return (nowMs - sentMs) <= kSyncMaxRttMs;
}

inline void rttAveragePush(SyncRttAverage* avg, uint16_t rttMs) {
  if (!avg) return;
  if (avg->count < 3) {
    avg->samples[avg->count++] = rttMs;
    return;
  }
  avg->samples[0] = avg->samples[1];
  avg->samples[1] = avg->samples[2];
  avg->samples[2] = rttMs;
}

inline uint16_t rttAverageHalfMs(const SyncRttAverage* avg) {
  if (!avg || avg->count == 0) return 0;
  uint32_t sum = 0;
  for (uint8_t i = 0; i < avg->count; i++) sum += avg->samples[i];
  return (uint16_t)((sum / avg->count) / 2u);
}

inline void syncPersistWriteU16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFFu);
  p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

inline void syncPersistWriteU32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFFu);
  p[1] = (uint8_t)((v >> 8) & 0xFFu);
  p[2] = (uint8_t)((v >> 16) & 0xFFu);
  p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

inline uint16_t syncPersistReadU16(const uint8_t* p) {
  return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

inline uint32_t syncPersistReadU32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

inline void syncCopyName(char* dest, int destLen, const char* src) {
  if (!dest || destLen <= 0) return;
  memset(dest, 0, (size_t)destLen);
  if (!src) return;
  strncpy(dest, src, (size_t)destLen - 1);
  dest[destLen - 1] = '\0';
}

// Little-endian blob. Layout is fixed so a newer firmware can reject an
// unknown version instead of reading peers out of place.
inline bool syncPersistPack(uint8_t* out, size_t outLen, const SyncPersistImage& image) {
  if (!out || outLen < kSyncPersistSize) return false;
  if (image.peerCount > kSyncMaxPeers) return false;
  memset(out, 0, kSyncPersistSize);
  out[0] = kSyncPersistMagic;
  out[1] = kSyncPersistVersion;
  out[2] = image.syncMode;
  out[3] = image.peerCount;
  syncPersistWriteU32(out + 4, image.stateSeq);
  syncPersistWriteU32(out + 8, image.nextEditId);
  out[12] = image.show.mode;
  out[13] = image.show.index;
  out[14] = clampBrightness(image.show.brightness);
  out[15] = image.show.hasPattern ? 1 : 0;
  syncPersistWriteU16(out + 16, image.show.fps);
  out[18] = image.show.patternIndex;
  out[19] = image.show.patternType;
  out[20] = image.show.r1;
  out[21] = image.show.g1;
  out[22] = image.show.b1;
  out[23] = image.show.r2;
  out[24] = image.show.g2;
  out[25] = image.show.b2;
  out[26] = image.show.speed;
  for (uint8_t i = 0; i < image.peerCount; i++) {
    uint8_t* peer = out + 28 + (i * 30);
    memcpy(peer, image.peers[i].mac, 6);
    memcpy(peer + 6, image.peers[i].name, kSyncPeerNameLen);
    peer[6 + kSyncPeerNameLen - 1] = '\0';
  }
  return true;
}

inline bool syncPersistUnpack(const uint8_t* in, size_t inLen, SyncPersistImage* image) {
  if (!in || !image || inLen < kSyncPersistSize) return false;
  if (in[0] != kSyncPersistMagic || in[1] != kSyncPersistVersion) return false;
  if (in[3] > kSyncMaxPeers) return false;
  memset(image, 0, sizeof(*image));
  image->syncMode = in[2];
  image->peerCount = in[3];
  image->stateSeq = syncPersistReadU32(in + 4);
  image->nextEditId = syncPersistReadU32(in + 8);
  image->show.mode = in[12];
  image->show.index = in[13];
  image->show.brightness = clampBrightness(in[14]);
  image->show.hasPattern = in[15] ? 1 : 0;
  image->show.fps = syncPersistReadU16(in + 16);
  image->show.patternIndex = in[18];
  image->show.patternType = in[19];
  image->show.r1 = in[20];
  image->show.g1 = in[21];
  image->show.b1 = in[22];
  image->show.r2 = in[23];
  image->show.g2 = in[24];
  image->show.b2 = in[25];
  image->show.speed = in[26];
  image->show.stateSeq = image->stateSeq;
  for (uint8_t i = 0; i < image->peerCount; i++) {
    const uint8_t* peer = in + 28 + (i * 30);
    memcpy(image->peers[i].mac, peer, 6);
    memcpy(image->peers[i].name, peer + 6, kSyncPeerNameLen);
    image->peers[i].name[kSyncPeerNameLen - 1] = '\0';
  }
  return true;
}

#endif
