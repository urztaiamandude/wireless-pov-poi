/*
 * Paired-poi storage identity.
 *
 * User content on the Teensy SD card (images, banks, saved patterns,
 * sequences) must match on every paired poi. A missing name is not a
 * delete. Only a newer tombstone deletes. Equal revisions with different
 * bytes are a conflict: the local file stays, and nothing is wiped.
 * A tombstone is dropped only after both poi have durably applied that
 * deletion. The manifest clock keeps a later re-create newer than any
 * tombstone either side has issued.
 *
 * No Arduino types. Host tests include this header.
 */

#ifndef STORAGE_SYNC_H
#define STORAGE_SYNC_H

#include <stdint.h>
#include <string.h>

#include "ImageCatalog.h"

static const uint8_t kStoreKindImage = 1;
static const uint8_t kStoreKindPattern = 2;
static const uint8_t kStoreKindBanks = 3;
static const uint8_t kStoreKindSequence = 4;
static const uint8_t kStoreKindManifest = 5;

static const uint8_t kStoreFlagDeleted = 1;
// Set only after this poi has seen the peer's matching tombstone and saved
// that observation. Clearing waits until both sides have this bit.
static const uint8_t kStoreFlagPeerSeen = 2;
static const uint8_t kStoreNameMax = 31;
static const uint8_t kStoreManifestVersion1 = 1;
static const uint8_t kStoreManifestVersion = 2;
// Manifest count is one byte. 100 images, 100 patterns, banks, sequence,
// and tombstones must fit without dropping a stored record.
static const uint8_t kStoreRecordMax = 255;
static const uint16_t kStoreManifestMaxBytes = 16384;
static const uint32_t kStoreFileMaxBytes = 38404;  // native .pov: 4-byte header + 400x32 RGB
static const uint16_t kStoreBankFileMaxBytes = 24000;

static const uint8_t kStoreOpAnnounce = 1;
static const uint8_t kStoreOpRequestManifest = 2;
static const uint8_t kStoreOpRequestObject = 3;
static const uint8_t kStoreOpRename = 4;

enum StoreAction {
  kStoreNone = 0,
  kStoreTakeRemote = 1,
  kStorePushLocal = 2,
  kStoreConflict = 3
};

struct StoreRecord {
  uint8_t kind;
  uint8_t flags;
  uint32_t rev;
  uint32_t crc;
  uint8_t origin[6];
  char name[kStoreNameMax + 1];
};

inline bool storeKindValid(uint8_t kind) {
  return kind >= kStoreKindImage && kind <= kStoreKindManifest;
}

inline bool storeNameValid(uint8_t kind, const char* name) {
  if (name == 0) return false;
  if (kind == kStoreKindBanks) return strcmp(name, "banks") == 0;
  if (kind == kStoreKindSequence) return strcmp(name, "default") == 0;
  if (kind == kStoreKindManifest) return strcmp(name, "manifest") == 0;
  return imageIdIsValidCString(name);
}

// Card lists may include the extension. The stem is what paired storage uses.
// A name that is not a valid stem is skipped. It does not fail the scan.
inline bool storeListedName(uint8_t kind, const char* listed, uint8_t listedLen, char* out) {
  if (listed == 0 || out == 0 || listedLen == 0 || listedLen > 35) return false;
  char tmp[36];
  memcpy(tmp, listed, listedLen);
  tmp[listedLen] = '\0';
  if (kind == kStoreKindImage && listedLen > 4 && strcmp(tmp + listedLen - 4, ".pov") == 0) {
    tmp[listedLen - 4] = '\0';
  } else if (kind == kStoreKindPattern && listedLen > 4 && strcmp(tmp + listedLen - 4, ".pat") == 0) {
    tmp[listedLen - 4] = '\0';
  }
  if (!storeNameValid(kind, tmp)) return false;
  strncpy(out, tmp, kStoreNameMax);
  out[kStoreNameMax] = '\0';
  return true;
}

// A tombstone keeps the deleted file's CRC. The same bytes still on the card
// are an unfinished delete, not a new file. Different bytes are a new file.
// CRC 0 means the deleted bytes were not read, so it does not match a later
// file that reused the name.
inline bool storeTombstoneStillHolds(bool deleted, uint32_t tombCrc, bool filePresent,
                                     uint32_t fileCrc) {
  if (!deleted || !filePresent || tombCrc == 0) return false;
  return tombCrc == fileCrc;
}

// Prefer the CRC read from the file being deleted. A missing record leaves
// previousCrc at 0, and that value must not be stored as the tombstone CRC.
inline uint32_t storeTombstoneCrc(bool fileStatted, uint32_t fileCrc, uint32_t previousCrc) {
  if (fileStatted) return fileCrc;
  return previousCrc;
}

inline bool storeRecordDeleted(const StoreRecord& rec) {
  return (rec.flags & kStoreFlagDeleted) != 0;
}

inline bool storeRecordPeerSeen(const StoreRecord& rec) {
  return (rec.flags & kStoreFlagPeerSeen) != 0;
}

inline void storeRecordClear(StoreRecord* rec) {
  if (rec) memset(rec, 0, sizeof(*rec));
}

// A local mutation may touch the card only after the manifest can record it.
inline bool storeMutationMayStart(bool manifestReady, bool nameOk, bool recordFits) {
  return manifestReady && nameOk && recordFits;
}

inline bool storeRenameMayStart(bool manifestReady, bool namesOk, bool fromFits,
                                bool toFits, bool banksFit) {
  return manifestReady && namesOk && fromFits && toFits && banksFit;
}

// Higher revision wins. A missing peer record is not a tombstone, so a
// blank or freshly formatted card is filled rather than used to erase the
// other card. Equal revisions with different content stay a conflict.
inline StoreAction storeDecide(bool localHas, const StoreRecord& local,
                               bool remoteHas, const StoreRecord& remote) {
  if (!localHas && !remoteHas) return kStoreNone;
  if (localHas && !remoteHas) {
    return storeRecordDeleted(local) ? kStoreNone : kStorePushLocal;
  }
  if (!localHas && remoteHas) {
    return storeRecordDeleted(remote) ? kStoreNone : kStoreTakeRemote;
  }
  if (local.rev == remote.rev && local.crc == remote.crc &&
      storeRecordDeleted(local) == storeRecordDeleted(remote)) {
    return kStoreNone;
  }
  if (remote.rev > local.rev) return kStoreTakeRemote;
  if (local.rev > remote.rev) return kStorePushLocal;
  // Same revision, different bytes or a delete against a file.
  return kStoreConflict;
}

inline bool storeCardBlank(bool readable, uint8_t liveCount) {
  return readable && liveCount == 0;
}

inline uint8_t storeLiveCount(const StoreRecord* recs, uint8_t count) {
  uint8_t live = 0;
  if (!recs) return 0;
  for (uint8_t i = 0; i < count; i++) {
    if (!storeRecordDeleted(recs[i])) live++;
  }
  return live;
}

// The pairing leader is the recovery source. A higher revision still wins,
// including a follower edit made while the leader was offline. Equal
// revisions with different bytes, and a recovery that cannot be settled by
// revision, copy the leader onto the follower. A blank or unreadable leader
// card is not used to erase the follower.
inline StoreAction storeDecideRecovery(bool localHas, const StoreRecord& local,
                                       bool remoteHas, const StoreRecord& remote,
                                       bool localIsLeader, bool recovering,
                                       bool leaderReadable, bool leaderBlank) {
  const StoreAction action = storeDecide(localHas, local, remoteHas, remote);
  const bool unsettled = action == kStoreConflict ||
                         (recovering && action == kStoreNone && localHas && remoteHas &&
                          (local.crc != remote.crc ||
                           storeRecordDeleted(local) != storeRecordDeleted(remote)));
  if (!unsettled) return action;
  if (!leaderReadable || leaderBlank) return kStoreConflict;
  return localIsLeader ? kStorePushLocal : kStoreTakeRemote;
}

inline uint32_t storeBumpRev(uint32_t rev) {
  return rev == 0xFFFFFFFFu ? rev : rev + 1u;
}

inline uint32_t storeMaxRecordRev(const StoreRecord* recs, uint8_t count) {
  uint32_t maxRev = 0;
  if (!recs) return 0;
  for (uint8_t i = 0; i < count; i++) {
    if (recs[i].rev > maxRev) maxRev = recs[i].rev;
  }
  return maxRev;
}

inline void storeAdvanceClock(uint32_t* clock, uint32_t seen) {
  if (clock && seen > *clock) *clock = seen;
}

// Every local edit takes the next clock value so a re-create beats a
// tombstone the peer has not dropped yet.
inline uint32_t storeNextRev(uint32_t* clock, uint32_t seen) {
  if (!clock) return 1;
  storeAdvanceClock(clock, seen);
  *clock = storeBumpRev(*clock);
  if (*clock == 0) *clock = 1;
  return *clock;
}

// Observe the peer's matching tombstone only when both files are gone.
inline bool storeTombstoneMayObserve(bool localDeleted, bool localFilePresent,
                                     bool peerKnown, bool peerHasRecord,
                                     const StoreRecord& peer, uint32_t localRev) {
  if (!localDeleted || localFilePresent || !peerKnown || !peerHasRecord) return false;
  return storeRecordDeleted(peer) && peer.rev == localRev;
}

// Drop only after this poi saved peer-seen, the peer manifest is known,
// neither card still has the file, and the peer either still holds the
// same observed deletion or has already cleared it.
inline bool storeTombstoneMayDrop(bool localDeleted, bool localFilePresent,
                                  bool localPeerSeen, bool peerKnown,
                                  bool peerHasRecord, const StoreRecord& peer,
                                  uint32_t localRev) {
  if (!localDeleted || localFilePresent || !localPeerSeen || !peerKnown) return false;
  if (!peerHasRecord) return true;
  if (!storeRecordDeleted(peer) || peer.rev != localRev) return false;
  return storeRecordPeerSeen(peer);
}

inline uint16_t storeRecordPackedLen(const StoreRecord& rec) {
  const uint8_t n = (uint8_t)strlen(rec.name);
  return (uint16_t)(1u + 1u + 4u + 4u + 6u + 1u + n);
}

inline uint16_t storeManifestPack(uint8_t* out, uint16_t cap,
                                  const StoreRecord* recs, uint8_t count,
                                  uint32_t clock) {
  if (!out || !recs || count > kStoreRecordMax || cap < 6) return 0;
  out[0] = kStoreManifestVersion;
  out[1] = count;
  out[2] = (uint8_t)clock;
  out[3] = (uint8_t)(clock >> 8);
  out[4] = (uint8_t)(clock >> 16);
  out[5] = (uint8_t)(clock >> 24);
  uint16_t pos = 6;
  for (uint8_t i = 0; i < count; i++) {
    const uint8_t n = (uint8_t)strlen(recs[i].name);
    const uint16_t need = storeRecordPackedLen(recs[i]);
    if ((uint16_t)(pos + need) > cap) return 0;
    out[pos++] = recs[i].kind;
    out[pos++] = recs[i].flags;
    out[pos++] = (uint8_t)(recs[i].rev);
    out[pos++] = (uint8_t)(recs[i].rev >> 8);
    out[pos++] = (uint8_t)(recs[i].rev >> 16);
    out[pos++] = (uint8_t)(recs[i].rev >> 24);
    out[pos++] = (uint8_t)(recs[i].crc);
    out[pos++] = (uint8_t)(recs[i].crc >> 8);
    out[pos++] = (uint8_t)(recs[i].crc >> 16);
    out[pos++] = (uint8_t)(recs[i].crc >> 24);
    memcpy(out + pos, recs[i].origin, 6);
    pos = (uint16_t)(pos + 6);
    out[pos++] = n;
    memcpy(out + pos, recs[i].name, n);
    pos = (uint16_t)(pos + n);
  }
  return pos;
}

inline bool storeManifestUnpack(const uint8_t* in, uint16_t len,
                                StoreRecord* recs, uint8_t cap, uint8_t* countOut,
                                uint32_t* clockOut) {
  if (!in || !recs || !countOut || len < 2) return false;
  const uint8_t version = in[0];
  if (version != kStoreManifestVersion1 && version != kStoreManifestVersion) return false;
  if (version == kStoreManifestVersion && len < 6) return false;
  const uint8_t count = in[1];
  if (count > cap || count > kStoreRecordMax) return false;
  uint32_t clock = 0;
  uint16_t pos = 2;
  if (version == kStoreManifestVersion) {
    clock = (uint32_t)in[2] | ((uint32_t)in[3] << 8) |
            ((uint32_t)in[4] << 16) | ((uint32_t)in[5] << 24);
    pos = 6;
  }
  for (uint8_t i = 0; i < count; i++) {
    if ((uint16_t)(pos + 17) > len) return false;
    storeRecordClear(&recs[i]);
    recs[i].kind = in[pos++];
    recs[i].flags = in[pos++];
    recs[i].rev = (uint32_t)in[pos] | ((uint32_t)in[pos + 1] << 8) |
                  ((uint32_t)in[pos + 2] << 16) | ((uint32_t)in[pos + 3] << 24);
    pos = (uint16_t)(pos + 4);
    recs[i].crc = (uint32_t)in[pos] | ((uint32_t)in[pos + 1] << 8) |
                  ((uint32_t)in[pos + 2] << 16) | ((uint32_t)in[pos + 3] << 24);
    pos = (uint16_t)(pos + 4);
    memcpy(recs[i].origin, in + pos, 6);
    pos = (uint16_t)(pos + 6);
    const uint8_t n = in[pos++];
    if (n == 0 || n > kStoreNameMax || (uint16_t)(pos + n) > len) return false;
    memcpy(recs[i].name, in + pos, n);
    recs[i].name[n] = '\0';
    pos = (uint16_t)(pos + n);
    if (!storeKindValid(recs[i].kind) || !storeNameValid(recs[i].kind, recs[i].name)) {
      return false;
    }
  }
  if (pos != len) return false;
  storeAdvanceClock(&clock, storeMaxRecordRev(recs, count));
  *countOut = count;
  if (clockOut) *clockOut = clock;
  return true;
}

inline int storeFind(const StoreRecord* recs, uint8_t count, uint8_t kind, const char* name) {
  if (!recs || !name) return -1;
  for (uint8_t i = 0; i < count; i++) {
    if (recs[i].kind == kind && strcmp(recs[i].name, name) == 0) return (int)i;
  }
  return -1;
}

// Put one name back to the record it had before a rename. A name the rename
// added is dropped. The restored original must be live, or the next scan
// deletes the file that was renamed back.
inline bool storeRestoreNamedRecord(StoreRecord* recs, uint8_t* count, uint8_t cap,
                                    uint8_t kind, const char* name,
                                    const StoreRecord* before, bool hadBefore) {
  if (!recs || !count || !name) return false;
  const int idx = storeFind(recs, *count, kind, name);
  if (!hadBefore) {
    if (idx < 0) return true;
    for (uint8_t i = (uint8_t)idx; (uint8_t)(i + 1) < *count; i++) {
      recs[i] = recs[(uint8_t)(i + 1)];
    }
    (*count)--;
    return true;
  }
  if (!before) return false;
  if (idx >= 0) {
    recs[idx] = *before;
    return true;
  }
  if (*count >= cap) return false;
  recs[(*count)++] = *before;
  return true;
}

// A failed rename puts the file back under the original name. That name stays
// live only when its manifest record is not a tombstone.
inline bool storeRenameRollbackKeepsFile(bool fileRestored, bool recordDeleted) {
  return fileRestored && !recordDeleted;
}

// The lower MAC drives reconcile so both poi do not push the same file
// at once. Either poi still sends a live change it just made.
enum StoreManifestLoad {
  kStoreManifestKeep = 0,
  kStoreManifestEmpty = 1,
  kStoreManifestReady = 2
};

// A failed read or a corrupt file is not an empty manifest. Keep the
// previous table and do not write an empty history over the card.
inline StoreManifestLoad storeManifestLoadResult(bool readOk, uint32_t len, bool unpackOk) {
  if (!readOk) return kStoreManifestKeep;
  if (len == 0) return kStoreManifestEmpty;
  if (!unpackOk) return kStoreManifestKeep;
  return kStoreManifestReady;
}

inline bool storeScanMayCommit(bool imageListOk, bool patternListOk, bool statsOk) {
  return imageListOk && patternListOk && statsOk;
}

// A live remote record is not synced until the local file matches its CRC.
inline bool storeAnnounceMayMarkSynced(bool remoteDeleted, bool localFileMatches) {
  return remoteDeleted || localFileMatches;
}

// A failed copy stays failed. A loaded manifest and an online peer do not
// prove the cards match, and an idle queue is reported as synced.
inline bool storeClearStepMayPromoteFailed(bool manifestLoaded, bool peerOnline) {
  (void)manifestLoaded;
  (void)peerOnline;
  return false;
}

inline bool storeRecordFits(uint8_t count, bool replacing) {
  return replacing || count < kStoreRecordMax;
}

// File transfers are paired storage. An image or sequence show copy is not.
inline bool storeContentFailureIsStorage(uint8_t contentKind) {
  return contentKind == 3;
}

inline bool storeBankWriteLenOk(uint32_t len) {
  return len > 0 && len <= kStoreBankFileMaxBytes;
}

inline bool storeDrivesReconcile(const uint8_t localMac[6], const uint8_t peerMac[6]) {
  if (!localMac || !peerMac) return false;
  for (int i = 0; i < 6; i++) {
    if (localMac[i] < peerMac[i]) return true;
    if (localMac[i] > peerMac[i]) return false;
  }
  return false;
}

#endif
