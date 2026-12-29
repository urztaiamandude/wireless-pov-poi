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
static const uint8_t kSyncPersistVersion = 4;
static const size_t kSyncPersistSizeV3 = 266;
// Retired counters follow the version 3 peer list in the same blob, so one
// Preferences write cannot commit the peers and drop the counters.
static const size_t kSyncPersistSize = kSyncPersistSizeV3 + 4 + (kSyncMaxPeers * 10);
static_assert(56 + (kSyncMaxPeers * 35) == kSyncPersistSizeV3,
              "version 3 prefix is the header plus one flag byte per peer");
static_assert(kSyncPersistSize == 330, "blob is the peer list plus six retired counters");
// A version 3 save kept counters in this separate key. Version 4 reads it
// only while migrating that blob.
static const uint8_t kSyncRetiredMagic = 0xE2;
static const uint8_t kSyncRetiredVersion = 1;
static const size_t kSyncRetiredSize = 4 + (kSyncMaxPeers * 10);
static const int kSyncAuthKeyLen = 16;
static const int kSyncAuthTagLen = 8;
// Heartbeats between NVS writes. A reboot adds this to the saved send counter
// so those unsaved values are not reused.
static const uint32_t kSyncCounterBootSkip = 256;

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
  uint32_t recvCounter;
  uint8_t paired;
};

struct SyncRetiredRecord {
  uint8_t mac[6];
  uint32_t counter;
};

struct SyncPersistImage {
  uint8_t syncMode;
  uint8_t peerCount;
  uint32_t stateSeq;
  uint32_t nextEditId;
  SyncShowState show;
  uint8_t groupKey[kSyncAuthKeyLen];
  uint8_t keyOwner[6];
  uint32_t sendCounter;
  SyncPersistPeer peers[kSyncMaxPeers];
  uint8_t retiredCount;
  SyncRetiredRecord retired[kSyncMaxPeers];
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

inline bool syncMacEqual(const uint8_t* a, const uint8_t* b) {
  return a && b && syncMacCompare(a, b) == 0;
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
  // Signed so a deadline that crosses the uint32 millis wrap still counts.
  // Remaining is at most the 30 s window. A larger positive value is that
  // signed delta wrapping about 24.9 days after the deadline.
  int32_t remaining = (int32_t)(deadlineMs - nowMs);
  if (remaining <= 0 || (uint32_t)remaining > kSyncPairingWindowMs) return false;
  return true;
}

inline uint32_t pairingWindowRemainingMs(uint32_t nowMs, uint32_t deadlineMs, bool armed) {
  if (!pairingWindowIsOpen(nowMs, deadlineMs, armed)) return 0;
  return deadlineMs - nowMs;
}

// A saved peer is still a peer after reboot. The radio pair exchange does not
// use this. That exchange carries the group key, so it stays inside the window.
inline bool acceptPairRequest(bool alreadyPaired, bool windowOpen, bool autoPair) {
  return alreadyPaired || windowOpen || autoPair;
}

// Pair request and response are the only messages with no authenticator.
// Answering one outside the window would hand the group key to a spoofed MAC.
inline bool acceptUnauthenticatedPair(bool windowOpen, bool autoPair) {
  return windowOpen || autoPair;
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

// Strictly newer, including past uint32 wrap as long as the gap is under 2^31.
inline bool syncCounterNewer(uint32_t incoming, uint32_t lastAccepted) {
  return (int32_t)(incoming - lastAccepted) > 0;
}

// The saved counter can be up to one persist stride behind what peers accepted.
inline uint32_t syncSendCounterAfterBoot(uint32_t saved) {
  uint32_t next = saved + kSyncCounterBootSkip;
  if (next == 0) next = 1;
  return next;
}

// A removed peer keeps its receive counter. Re-adding the MAC must not
// start again at zero, or a captured frame from before the removal is new.
inline uint32_t syncRecvCounterForRejoin(uint32_t slotCounter, uint32_t retiredCounter) {
  if (syncCounterNewer(retiredCounter, slotCounter)) return retiredCounter;
  return slotCounter;
}

// editId 0 is not a follower edit. Only a strictly newer id is adopted, so a
// delayed proposal cannot replace a show the leader already took.
inline bool leaderAdoptsFollowerEdit(uint32_t editId, uint32_t lastSeenEditId) {
  return editId != 0 && syncCounterNewer(editId, lastSeenEditId);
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

inline bool syncKeyIsZero(const uint8_t key[kSyncAuthKeyLen]) {
  if (!key) return true;
  uint8_t acc = 0;
  for (int i = 0; i < kSyncAuthKeyLen; i++) acc |= key[i];
  return acc == 0;
}

// A locked side already saved a group key and must not take a new one from an
// unauthenticated pair packet. Two unlocked sides keep the key whose owner MAC
// is lower. A zero key loses.
inline void syncChooseGroupKey(bool localLocked, const uint8_t localOwner[6],
                               const uint8_t localKey[kSyncAuthKeyLen],
                               bool peerLocked, const uint8_t peerOwner[6],
                               const uint8_t peerKey[kSyncAuthKeyLen],
                               uint8_t outKey[kSyncAuthKeyLen], uint8_t outOwner[6]) {
  bool takePeer = false;
  bool localZero = syncKeyIsZero(localKey);
  bool peerZero = syncKeyIsZero(peerKey);
  if (localZero && !peerZero) takePeer = true;
  else if (!localZero && peerZero) takePeer = false;
  else if (localLocked && !peerLocked) takePeer = false;
  else if (peerLocked && !localLocked) takePeer = true;
  else if (localLocked && peerLocked) takePeer = false;
  else takePeer = syncMacCompare(peerOwner, localOwner) < 0;
  if (takePeer) {
    memcpy(outKey, peerKey, kSyncAuthKeyLen);
    memcpy(outOwner, peerOwner, 6);
  } else {
    memcpy(outKey, localKey, kSyncAuthKeyLen);
    memcpy(outOwner, localOwner, 6);
  }
}

inline bool syncAuthTagEqual(const uint8_t* a, const uint8_t* b, int n) {
  uint8_t diff = 0;
  if (!a || !b || n <= 0) return false;
  for (int i = 0; i < n; i++) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0;
}

inline bool syncMessageNeedsAuth(uint8_t msgType) {
  return msgType != 0x01 && msgType != 0x02;
}

// Compact SHA-256 and HMAC so the tag can be checked in host tests.
// ESP-NOW cannot encrypt a broadcast, and the show heartbeat is a broadcast,
// so the authenticator sits in the packet. Espressif documents that limit in
// the ESP-NOW API reference.
struct SyncSha256 {
  uint32_t state[8];
  uint64_t bits;
  uint8_t buf[64];
  uint32_t len;
};

inline uint32_t syncRotr(uint32_t x, uint32_t n) {
  return (x >> n) | (x << (32u - n));
}

inline void syncSha256Block(SyncSha256* s, const uint8_t block[64]) {
  static const uint32_t k[64] = {
      0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
      0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
      0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
      0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
      0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
      0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
      0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
      0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
  uint32_t w[64];
  for (int i = 0; i < 16; i++) {
    w[i] = ((uint32_t)block[i * 4] << 24) | ((uint32_t)block[i * 4 + 1] << 16) |
           ((uint32_t)block[i * 4 + 2] << 8) | (uint32_t)block[i * 4 + 3];
  }
  for (int i = 16; i < 64; i++) {
    uint32_t s0 = syncRotr(w[i - 15], 7) ^ syncRotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
    uint32_t s1 = syncRotr(w[i - 2], 17) ^ syncRotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
    w[i] = w[i - 16] + s0 + w[i - 7] + s1;
  }
  uint32_t a = s->state[0];
  uint32_t b = s->state[1];
  uint32_t c = s->state[2];
  uint32_t d = s->state[3];
  uint32_t e = s->state[4];
  uint32_t f = s->state[5];
  uint32_t g = s->state[6];
  uint32_t h = s->state[7];
  for (int i = 0; i < 64; i++) {
    uint32_t S1 = syncRotr(e, 6) ^ syncRotr(e, 11) ^ syncRotr(e, 25);
    uint32_t ch = (e & f) ^ ((~e) & g);
    uint32_t t1 = h + S1 + ch + k[i] + w[i];
    uint32_t S0 = syncRotr(a, 2) ^ syncRotr(a, 13) ^ syncRotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t t2 = S0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + t1;
    d = c;
    c = b;
    b = a;
    a = t1 + t2;
  }
  s->state[0] += a;
  s->state[1] += b;
  s->state[2] += c;
  s->state[3] += d;
  s->state[4] += e;
  s->state[5] += f;
  s->state[6] += g;
  s->state[7] += h;
}

inline void syncSha256Init(SyncSha256* s) {
  s->state[0] = 0x6a09e667u;
  s->state[1] = 0xbb67ae85u;
  s->state[2] = 0x3c6ef372u;
  s->state[3] = 0xa54ff53au;
  s->state[4] = 0x510e527fu;
  s->state[5] = 0x9b05688cu;
  s->state[6] = 0x1f83d9abu;
  s->state[7] = 0x5be0cd19u;
  s->bits = 0;
  s->len = 0;
}

inline void syncSha256Update(SyncSha256* s, const uint8_t* data, size_t len) {
  if (!s || (!data && len > 0)) return;
  for (size_t i = 0; i < len; i++) {
    s->buf[s->len++] = data[i];
    if (s->len == 64) {
      syncSha256Block(s, s->buf);
      s->bits += 512;
      s->len = 0;
    }
  }
}

inline void syncSha256Final(SyncSha256* s, uint8_t out[32]) {
  uint64_t totalBits = s->bits + (uint64_t)s->len * 8u;
  s->buf[s->len++] = 0x80;
  if (s->len > 56) {
    while (s->len < 64) s->buf[s->len++] = 0;
    syncSha256Block(s, s->buf);
    s->len = 0;
  }
  while (s->len < 56) s->buf[s->len++] = 0;
  for (int i = 7; i >= 0; i--) s->buf[s->len++] = (uint8_t)((totalBits >> (i * 8)) & 0xffu);
  syncSha256Block(s, s->buf);
  for (int i = 0; i < 8; i++) {
    out[i * 4] = (uint8_t)(s->state[i] >> 24);
    out[i * 4 + 1] = (uint8_t)(s->state[i] >> 16);
    out[i * 4 + 2] = (uint8_t)(s->state[i] >> 8);
    out[i * 4 + 3] = (uint8_t)s->state[i];
  }
}

inline void syncHmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* msg, size_t msgLen,
                           uint8_t out[32]) {
  uint8_t k[64];
  memset(k, 0, sizeof(k));
  if (keyLen > 64) {
    SyncSha256 hashed;
    syncSha256Init(&hashed);
    syncSha256Update(&hashed, key, keyLen);
    syncSha256Final(&hashed, k);
  } else if (key && keyLen > 0) {
    memcpy(k, key, keyLen);
  }
  uint8_t ipad[64];
  uint8_t opad[64];
  for (int i = 0; i < 64; i++) {
    ipad[i] = (uint8_t)(k[i] ^ 0x36u);
    opad[i] = (uint8_t)(k[i] ^ 0x5cu);
  }
  uint8_t inner[32];
  SyncSha256 s;
  syncSha256Init(&s);
  syncSha256Update(&s, ipad, 64);
  if (msg && msgLen > 0) syncSha256Update(&s, msg, msgLen);
  syncSha256Final(&s, inner);
  syncSha256Init(&s);
  syncSha256Update(&s, opad, 64);
  syncSha256Update(&s, inner, 32);
  syncSha256Final(&s, out);
}

inline void syncAuthTag(const uint8_t key[kSyncAuthKeyLen], const uint8_t* msg, size_t msgLen,
                        uint8_t tag[kSyncAuthTagLen]) {
  uint8_t full[32];
  syncHmacSha256(key, kSyncAuthKeyLen, msg, msgLen, full);
  memcpy(tag, full, kSyncAuthTagLen);
}

// The radio addresses are not inside the frame. Binding both rejects a
// captured frame resent from another MAC, and a unicast resent to another
// member of the group. The receiver is only this poi or the broadcast address.
inline void syncAuthTagForSender(const uint8_t key[kSyncAuthKeyLen],
                                 const uint8_t senderMac[6],
                                 const uint8_t destMac[6],
                                 const uint8_t* frame, size_t frameLen,
                                 uint8_t tag[kSyncAuthTagLen]) {
  uint8_t block[12 + 250];
  if (!key || !senderMac || !destMac || !frame || !tag || frameLen > 250) {
    if (tag) memset(tag, 0, kSyncAuthTagLen);
    return;
  }
  memcpy(block, senderMac, 6);
  memcpy(block + 6, destMac, 6);
  if (frameLen > 0) memcpy(block + 12, frame, frameLen);
  syncAuthTag(key, block, 12 + frameLen, tag);
}

enum SyncAuthMatch {
  SYNC_AUTH_NONE = 0,
  SYNC_AUTH_UNICAST = 1,
  SYNC_AUTH_BROADCAST = 2
};

// Unicast is checked first so a peercmd tagged for this MAC is not treated as
// a broadcast. Independent mode uses that distinction for MSG_SET_*.
inline SyncAuthMatch syncAuthMatchDest(const uint8_t key[kSyncAuthKeyLen],
                                       const uint8_t senderMac[6],
                                       const uint8_t localMac[6],
                                       const uint8_t* frame, size_t frameLen,
                                       const uint8_t* tag) {
  uint8_t broadcast[6];
  uint8_t toSelf[kSyncAuthTagLen];
  uint8_t toAll[kSyncAuthTagLen];
  memset(broadcast, 0xFF, sizeof(broadcast));
  syncAuthTagForSender(key, senderMac, localMac, frame, frameLen, toSelf);
  if (syncAuthTagEqual(tag, toSelf, kSyncAuthTagLen)) return SYNC_AUTH_UNICAST;
  syncAuthTagForSender(key, senderMac, broadcast, frame, frameLen, toAll);
  if (syncAuthTagEqual(tag, toAll, kSyncAuthTagLen)) return SYNC_AUTH_BROADCAST;
  return SYNC_AUTH_NONE;
}

inline bool syncAuthTagForLocalOrBroadcast(const uint8_t key[kSyncAuthKeyLen],
                                           const uint8_t senderMac[6],
                                           const uint8_t localMac[6],
                                           const uint8_t* frame, size_t frameLen,
                                           const uint8_t* tag) {
  return syncAuthMatchDest(key, senderMac, localMac, frame, frameLen, tag) != SYNC_AUTH_NONE;
}

// Mirror show changes travel on the heartbeat. Independent mode still applies
// a unicast MSG_SET_* because POST /api/multipoi/peercmd sends that way. A
// broadcast MSG_SET_* is ignored in both modes so a stray packet cannot
// override a poi that is running its own show.
inline bool syncAcceptSetCommand(bool independentMode, SyncAuthMatch dest) {
  return independentMode && dest == SYNC_AUTH_UNICAST;
}

inline bool syncAcceptMirrorContent(bool mirrorMode) {
  return mirrorMode;
}

// Storage copies run whenever the sender is paired. Mirror mode still
// decides whether the follower also changes its show.
inline bool syncAcceptStorageContent(bool senderPaired) {
  return senderPaired;
}

// Cached image and sequence catch-up follows the show leader. A follower
// that still holds an independent-mode upload must not push it when mirror
// starts, or two caches overwrite each other.
inline bool syncLeaderSendsContentCatchUp(bool mirrorMode, bool isLeader) {
  return mirrorMode && isLeader;
}

enum SyncContentBeginDecision {
  SYNC_CONTENT_BEGIN_REJECT = 0,
  SYNC_CONTENT_BEGIN_START = 1,
  SYNC_CONTENT_BEGIN_REACK = 2
};

// Hold the receive buffer while UART is still writing it, and while the
// cache copy waits for an in-flight send. A begin from another peer must
// not replace an active copy. The same sender repeating the same transfer
// id is a retry and only needs the current ACK. The sender keeps retrying
// the begin until this hold ends.
inline SyncContentBeginDecision syncDecideContentBegin(bool rxHeld, bool rxActive,
                                                       bool sameSender,
                                                       bool sameTransfer) {
  if (rxHeld) return SYNC_CONTENT_BEGIN_REJECT;
  if (rxActive && !sameSender) return SYNC_CONTENT_BEGIN_REJECT;
  if (rxActive && sameSender && sameTransfer) return SYNC_CONTENT_BEGIN_REACK;
  return SYNC_CONTENT_BEGIN_START;
}

// A received image or sequence is cached for leader catch-up. Sending it
// back out would echo the copy to the poi that just uploaded it.
inline bool syncReceivedContentShouldSend() {
  return false;
}

inline bool syncAcceptContentChunk(bool rxActive, bool sameSender) {
  return rxActive && sameSender;
}

// User uploads occupy slots 5–127 and wrap to 5. Advance the allocator only
// when the stored slot is at or ahead of it, so a catch-up of an older slot
// does not rewind a later local upload. Slot 127 wraps only when the
// allocator is already at 127 or has wrapped to 5.
inline uint8_t syncNextImageSlotAfterStore(uint8_t nextSlot, uint8_t storedSlot) {
  if (storedSlot < 5 || storedSlot > 127) return nextSlot;
  if (nextSlot < 5 || nextSlot > 127) nextSlot = 5;
  if (storedSlot < nextSlot) return nextSlot;
  if (storedSlot < 127) return (uint8_t)(storedSlot + 1);
  if (nextSlot == 127 || nextSlot == 5) return 5;
  return nextSlot;
}

inline uint8_t syncContentCursorAfterRetire(uint8_t cursor, int retiredIdx) {
  if (retiredIdx < 0) return cursor;
  if (cursor > (uint8_t)retiredIdx) return (uint8_t)(cursor - 1);
  return cursor;
}

// Broken HTTP sync writers. Status, discover, and data stay as an mDNS table.
enum SyncLegacyHttpRoute {
  SYNC_LEGACY_STATUS = 0,
  SYNC_LEGACY_DISCOVER = 1,
  SYNC_LEGACY_DATA = 2,
  SYNC_LEGACY_PUSH = 3,
  SYNC_LEGACY_EXECUTE = 4
};

inline bool syncLegacyHttpRemoved(SyncLegacyHttpRoute route) {
  return route == SYNC_LEGACY_PUSH || route == SYNC_LEGACY_EXECUTE;
}

// ESP-NOW frame is 250 bytes. Authenticated messages spend 8 on the header
// and 8 on the tag, so the payload cap is 234. Image RGB is at most 400×32×3.
static const uint8_t kSyncEspNowFrameMax = 250;
static const uint8_t kSyncAuthHeaderLen = 8;
static const uint8_t kSyncMaxPayload = 234;
static const uint8_t kSyncChunkHeaderLen = 4;
static const uint8_t kSyncChunkDataMax = 230;
static const uint16_t kSyncImageMaxWidth = 400;
static const uint16_t kSyncImageMaxHeight = 32;
static const uint32_t kSyncMaxImageBytes =
    (uint32_t)kSyncImageMaxWidth * (uint32_t)kSyncImageMaxHeight * 3u;
// Native .pov adds a 4-byte header. Banks, patterns, and the manifest fit under this.
static const uint32_t kSyncMaxStoreBytes = kSyncMaxImageBytes + 4u;
static const uint8_t kSyncMaxSeqItems = 10;
static const uint8_t kSyncMaxSeqBytes = 3 + (kSyncMaxSeqItems * 3);
static const uint8_t kSyncContentBitmapBytes = 32;
static const uint8_t kSyncContentKindImage = 1;
static const uint8_t kSyncContentKindSequence = 2;
static const uint8_t kSyncContentKindFile = 3;
// Fixed prefix, then flags, id length, and the id. Images require a stem.
static const uint8_t kSyncContentBeginLen = 20;
static const uint8_t kSyncContentFlagShow = 1;
static const uint8_t kSyncContentAckLen = 2 + kSyncContentBitmapBytes;
static const uint32_t kSyncContentAckWaitMs = 250;
// A held receive can last through a UART image write (about 3.3 s at
// 115200) and an in-flight content send. 64 retries at 250 ms is 16 s.
static const uint8_t kSyncContentMaxRetries = 64;
static const uint8_t kSyncContentChunksPerLoop = 4;

static_assert(kSyncAuthHeaderLen + kSyncMaxPayload + kSyncAuthTagLen == kSyncEspNowFrameMax,
              "authenticated ESP-NOW frame fills 250 bytes");
static_assert(kSyncChunkHeaderLen + kSyncChunkDataMax == kSyncMaxPayload,
              "chunk header plus data fills the payload cap");
static_assert(kSyncMaxImageBytes == 38400u, "strip image is 400x32 RGB");

// Sequence UART body: slot 1–4, 1–10 items, loop 0 or 1, and a length that
// matches the item count. Pattern items are 0–19. Image items use 7 bits.
inline bool syncSequencePayloadValid(const uint8_t* payload, uint8_t len) {
  if (!payload || len < 3) return false;
  uint8_t slot = payload[0];
  uint8_t count = payload[1];
  uint8_t loop = payload[2];
  if (slot == 0 || slot >= 5) return false;
  if (count < 1 || count > kSyncMaxSeqItems) return false;
  if (loop > 1) return false;
  if (len != (uint8_t)(3u + (uint8_t)(count * 3u))) return false;
  for (uint8_t i = 0; i < count; i++) {
    uint8_t item = payload[3u + (uint8_t)(i * 3u)];
    if ((item & 0x80u) != 0 && (item & 0x7Fu) > 19) return false;
  }
  return true;
}
static_assert(kSyncContentAckLen <= 64, "ACK fits the outbound queue slot");
static_assert(kSyncContentBeginLen <= kSyncMaxPayload, "begin fits one packet");

inline void syncPersistWriteU16(uint8_t* p, uint16_t v);
inline void syncPersistWriteU32(uint8_t* p, uint32_t v);
inline uint16_t syncPersistReadU16(const uint8_t* p);
inline uint32_t syncPersistReadU32(const uint8_t* p);

inline uint32_t syncCrc32(const uint8_t* data, size_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  if (!data && len > 0) return 0;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

inline uint16_t syncChunkCount(uint32_t totalBytes) {
  if (totalBytes == 0) return 0;
  return (uint16_t)((totalBytes + (uint32_t)kSyncChunkDataMax - 1u) / (uint32_t)kSyncChunkDataMax);
}

inline uint32_t syncChunkOffset(uint16_t index) {
  return (uint32_t)index * (uint32_t)kSyncChunkDataMax;
}

inline uint8_t syncChunkDataLen(uint32_t totalBytes, uint16_t index) {
  uint32_t offset = syncChunkOffset(index);
  if (offset >= totalBytes) return 0;
  uint32_t remain = totalBytes - offset;
  if (remain > kSyncChunkDataMax) return kSyncChunkDataMax;
  return (uint8_t)remain;
}

inline void syncBitmapClear(uint8_t* bitmap, uint8_t nbytes) {
  if (!bitmap || nbytes == 0) return;
  memset(bitmap, 0, nbytes);
}

inline void syncBitmapSet(uint8_t* bitmap, uint8_t nbytes, uint16_t index) {
  uint16_t byte = (uint16_t)(index / 8u);
  if (!bitmap || byte >= nbytes) return;
  bitmap[byte] = (uint8_t)(bitmap[byte] | (uint8_t)(1u << (index % 8u)));
}

inline bool syncBitmapTest(const uint8_t* bitmap, uint8_t nbytes, uint16_t index) {
  uint16_t byte = (uint16_t)(index / 8u);
  if (!bitmap || byte >= nbytes) return false;
  return (bitmap[byte] & (uint8_t)(1u << (index % 8u))) != 0;
}

inline uint16_t syncBitmapCount(const uint8_t* bitmap, uint8_t nbytes, uint16_t chunkCount) {
  uint16_t n = 0;
  for (uint16_t i = 0; i < chunkCount; i++) {
    if (syncBitmapTest(bitmap, nbytes, i)) n++;
  }
  return n;
}

inline bool syncBitmapComplete(const uint8_t* bitmap, uint8_t nbytes, uint16_t chunkCount) {
  if (chunkCount == 0) return false;
  return syncBitmapCount(bitmap, nbytes, chunkCount) == chunkCount;
}

struct SyncContentBegin {
  uint16_t transferId;
  uint8_t kind;
  uint8_t slot;
  uint16_t width;
  uint16_t height;
  uint32_t totalBytes;
  uint16_t chunkCount;
  uint32_t crc32;
  uint8_t flags;
  uint8_t idLen;
  char id[32];
};

inline bool syncContentIdOk(const char* id, uint8_t idLen) {
  if (idLen == 0) return true;
  if (idLen > 31 || id == 0) return false;
  for (uint8_t i = 0; i < idLen; i++) {
    const char c = id[i];
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

inline bool syncContentBeginValid(const SyncContentBegin& begin) {
  if (begin.transferId == 0) return false;
  if (!syncContentIdOk(begin.id, begin.idLen)) return false;
  if (begin.kind == kSyncContentKindImage) {
    if (begin.slot > 127) return false;
    if (begin.idLen == 0) return false;
    if (begin.width < 1 || begin.height < 1) return false;
    if (begin.width > kSyncImageMaxWidth || begin.height > kSyncImageMaxHeight) return false;
    uint32_t expect = (uint32_t)begin.width * (uint32_t)begin.height * 3u;
    if (begin.totalBytes != expect || begin.totalBytes > kSyncMaxImageBytes) return false;
  } else if (begin.kind == kSyncContentKindSequence) {
    if (begin.slot == 0 || begin.slot >= 5) return false;
    if (begin.totalBytes < 3 || begin.totalBytes > kSyncMaxSeqBytes) return false;
    if (((begin.totalBytes - 3u) % 3u) != 0) return false;
  } else if (begin.kind == kSyncContentKindFile) {
    if (begin.idLen == 0) return false;
    if (begin.totalBytes == 0 || begin.totalBytes > kSyncMaxStoreBytes) return false;
  } else {
    return false;
  }
  if (begin.chunkCount != syncChunkCount(begin.totalBytes)) return false;
  if (begin.chunkCount == 0 || begin.chunkCount > (uint16_t)(kSyncContentBitmapBytes * 8u)) {
    return false;
  }
  return true;
}

inline uint8_t syncContentBeginPackedLen(const SyncContentBegin& begin) {
  return (uint8_t)(kSyncContentBeginLen + begin.idLen);
}

inline void syncContentPackBegin(uint8_t* out, const SyncContentBegin& begin) {
  if (!out) return;
  syncPersistWriteU16(out + 0, begin.transferId);
  out[2] = begin.kind;
  out[3] = begin.slot;
  syncPersistWriteU16(out + 4, begin.width);
  syncPersistWriteU16(out + 6, begin.height);
  syncPersistWriteU32(out + 8, begin.totalBytes);
  syncPersistWriteU16(out + 12, begin.chunkCount);
  syncPersistWriteU32(out + 14, begin.crc32);
  out[18] = begin.flags;
  out[19] = begin.idLen;
  if (begin.idLen > 0) memcpy(out + 20, begin.id, begin.idLen);
}

inline bool syncContentUnpackBegin(const uint8_t* in, int len, SyncContentBegin* begin) {
  if (!in || !begin || len < (int)kSyncContentBeginLen) return false;
  memset(begin, 0, sizeof(*begin));
  begin->transferId = syncPersistReadU16(in + 0);
  begin->kind = in[2];
  begin->slot = in[3];
  begin->width = syncPersistReadU16(in + 4);
  begin->height = syncPersistReadU16(in + 6);
  begin->totalBytes = syncPersistReadU32(in + 8);
  begin->chunkCount = syncPersistReadU16(in + 12);
  begin->crc32 = syncPersistReadU32(in + 14);
  begin->flags = in[18];
  begin->idLen = in[19];
  if (begin->idLen > 31) return false;
  if (len != (int)(kSyncContentBeginLen + begin->idLen)) return false;
  if (begin->idLen > 0) memcpy(begin->id, in + 20, begin->idLen);
  begin->id[begin->idLen] = '\0';
  return syncContentBeginValid(*begin);
}

struct SyncContentRx {
  uint8_t active;
  SyncContentBegin begin;
  uint8_t bitmap[kSyncContentBitmapBytes];
  uint16_t got;
};

inline void syncContentRxReset(SyncContentRx* rx) {
  if (!rx) return;
  memset(rx, 0, sizeof(*rx));
}

inline bool syncContentRxStart(SyncContentRx* rx, const SyncContentBegin& begin) {
  if (!rx || !syncContentBeginValid(begin)) return false;
  syncContentRxReset(rx);
  rx->active = 1;
  rx->begin = begin;
  return true;
}

// Copies one chunk into `data`. A repeat of a chunk already held is ignored
// and still counts as accepted, so a retransmit does not fail the transfer.
inline bool syncContentRxTakeChunk(SyncContentRx* rx, uint8_t* data, uint32_t dataCap,
                                   uint16_t transferId, uint16_t chunkIndex,
                                   const uint8_t* chunk, uint8_t chunkLen) {
  if (!rx || !rx->active || !data || !chunk) return false;
  if (transferId != rx->begin.transferId) return false;
  if (chunkIndex >= rx->begin.chunkCount) return false;
  uint8_t expect = syncChunkDataLen(rx->begin.totalBytes, chunkIndex);
  if (expect == 0 || chunkLen != expect) return false;
  uint32_t offset = syncChunkOffset(chunkIndex);
  if (offset + chunkLen > dataCap || offset + chunkLen > rx->begin.totalBytes) return false;
  if (syncBitmapTest(rx->bitmap, kSyncContentBitmapBytes, chunkIndex)) return true;
  memcpy(data + offset, chunk, chunkLen);
  syncBitmapSet(rx->bitmap, kSyncContentBitmapBytes, chunkIndex);
  rx->got++;
  return true;
}

inline bool syncContentRxComplete(const SyncContentRx* rx, const uint8_t* data) {
  if (!rx || !rx->active || !data) return false;
  if (!syncBitmapComplete(rx->bitmap, kSyncContentBitmapBytes, rx->begin.chunkCount)) {
    return false;
  }
  return syncCrc32(data, rx->begin.totalBytes) == rx->begin.crc32;
}

inline void syncContentPackAck(uint8_t* out, uint16_t transferId, const uint8_t* bitmap) {
  if (!out) return;
  memset(out, 0, kSyncContentAckLen);
  syncPersistWriteU16(out, transferId);
  if (bitmap) memcpy(out + 2, bitmap, kSyncContentBitmapBytes);
}

inline bool syncContentUnpackAck(const uint8_t* in, int len, uint16_t* transferId,
                                 uint8_t* bitmap) {
  if (!in || !transferId || !bitmap || len < (int)kSyncContentAckLen) return false;
  *transferId = syncPersistReadU16(in);
  memcpy(bitmap, in + 2, kSyncContentBitmapBytes);
  return *transferId != 0;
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
  if (image.peerCount > kSyncMaxPeers || image.retiredCount > kSyncMaxPeers) return false;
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
  memcpy(out + 28, image.groupKey, kSyncAuthKeyLen);
  memcpy(out + 44, image.keyOwner, 6);
  syncPersistWriteU32(out + 50, image.sendCounter);
  for (uint8_t i = 0; i < image.peerCount; i++) {
    uint8_t* peer = out + 56 + (i * 35);
    memcpy(peer, image.peers[i].mac, 6);
    memcpy(peer + 6, image.peers[i].name, kSyncPeerNameLen);
    peer[6 + kSyncPeerNameLen - 1] = '\0';
    syncPersistWriteU32(peer + 30, image.peers[i].recvCounter);
    peer[34] = image.peers[i].paired ? 1 : 0;
  }
  out[kSyncPersistSizeV3] = image.retiredCount;
  for (uint8_t i = 0; i < image.retiredCount; i++) {
    uint8_t* row = out + kSyncPersistSizeV3 + 4 + (i * 10);
    memcpy(row, image.retired[i].mac, 6);
    syncPersistWriteU32(row + 6, image.retired[i].counter);
  }
  return true;
}

inline bool syncPersistUnpack(const uint8_t* in, size_t inLen, SyncPersistImage* image) {
  if (!in || !image || inLen < kSyncPersistSizeV3) return false;
  if (in[0] != kSyncPersistMagic) return false;
  bool version4 = in[1] == kSyncPersistVersion && inLen >= kSyncPersistSize;
  bool version3 = in[1] == 3;
  if (!version4 && !version3) return false;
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
  memcpy(image->groupKey, in + 28, kSyncAuthKeyLen);
  memcpy(image->keyOwner, in + 44, 6);
  image->sendCounter = syncPersistReadU32(in + 50);
  for (uint8_t i = 0; i < image->peerCount; i++) {
    const uint8_t* peer = in + 56 + (i * 35);
    memcpy(image->peers[i].mac, peer, 6);
    memcpy(image->peers[i].name, peer + 6, kSyncPeerNameLen);
    image->peers[i].name[kSyncPeerNameLen - 1] = '\0';
    image->peers[i].recvCounter = syncPersistReadU32(peer + 30);
    image->peers[i].paired = peer[34] ? 1 : 0;
  }
  if (!version4) return true;
  if (in[kSyncPersistSizeV3] > kSyncMaxPeers) return false;
  image->retiredCount = in[kSyncPersistSizeV3];
  for (uint8_t i = 0; i < image->retiredCount; i++) {
    const uint8_t* row = in + kSyncPersistSizeV3 + 4 + (i * 10);
    memcpy(image->retired[i].mac, row, 6);
    image->retired[i].counter = syncPersistReadU32(row + 6);
  }
  return true;
}

// Drop one MAC from a retired-counter table and close the gap. A paired MAC
// must not keep a slot, or the next removal evicts some other unpaired MAC.
inline int syncRetiredForget(SyncRetiredRecord* rows, int count, const uint8_t mac[6]) {
  if (!rows || !mac || count <= 0) return count < 0 ? 0 : count;
  for (int i = 0; i < count; i++) {
    if (memcmp(rows[i].mac, mac, 6) != 0) continue;
    for (int j = i; j < count - 1; j++) rows[j] = rows[j + 1];
    memset(&rows[count - 1], 0, sizeof(rows[0]));
    return count - 1;
  }
  return count;
}

inline bool syncRetiredPack(uint8_t* out, size_t outLen,
                            const SyncRetiredRecord* rows, uint8_t count) {
  if (!out || outLen < kSyncRetiredSize) return false;
  if (count > kSyncMaxPeers) return false;
  if (count > 0 && !rows) return false;
  memset(out, 0, kSyncRetiredSize);
  out[0] = kSyncRetiredMagic;
  out[1] = kSyncRetiredVersion;
  out[2] = count;
  for (uint8_t i = 0; i < count; i++) {
    uint8_t* row = out + 4 + (i * 10);
    memcpy(row, rows[i].mac, 6);
    syncPersistWriteU32(row + 6, rows[i].counter);
  }
  return true;
}

inline bool syncRetiredUnpack(const uint8_t* in, size_t inLen,
                              SyncRetiredRecord* rows, uint8_t* countOut) {
  if (!in || !rows || !countOut || inLen < kSyncRetiredSize) return false;
  if (in[0] != kSyncRetiredMagic || in[1] != kSyncRetiredVersion) return false;
  if (in[2] > kSyncMaxPeers) return false;
  memset(rows, 0, sizeof(SyncRetiredRecord) * kSyncMaxPeers);
  *countOut = in[2];
  for (uint8_t i = 0; i < *countOut; i++) {
    const uint8_t* row = in + 4 + (i * 10);
    memcpy(rows[i].mac, row, 6);
    rows[i].counter = syncPersistReadU32(row + 6);
  }
  return true;
}

#endif
