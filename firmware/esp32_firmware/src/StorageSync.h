/*
 * Paired-poi storage identity.
 *
 * User content on the Teensy SD card (images, banks, saved patterns,
 * sequences) must match on every paired poi. A missing name is not a
 * delete. Only a newer tombstone deletes. Equal revisions with different
 * bytes are a conflict: the local file stays, and nothing is wiped.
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
static const uint8_t kStoreNameMax = 31;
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

inline bool storeRecordDeleted(const StoreRecord& rec) {
  return (rec.flags & kStoreFlagDeleted) != 0;
}

inline void storeRecordClear(StoreRecord* rec) {
  if (rec) memset(rec, 0, sizeof(*rec));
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

inline uint32_t storeBumpRev(uint32_t rev) {
  return rev == 0xFFFFFFFFu ? rev : rev + 1u;
}

inline uint16_t storeRecordPackedLen(const StoreRecord& rec) {
  const uint8_t n = (uint8_t)strlen(rec.name);
  return (uint16_t)(1u + 1u + 4u + 4u + 6u + 1u + n);
}

inline uint16_t storeManifestPack(uint8_t* out, uint16_t cap,
                                  const StoreRecord* recs, uint8_t count) {
  if (!out || !recs || count > kStoreRecordMax || cap < 2) return 0;
  out[0] = 1;  // version
  out[1] = count;
  uint16_t pos = 2;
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
                                StoreRecord* recs, uint8_t cap, uint8_t* countOut) {
  if (!in || !recs || !countOut || len < 2 || in[0] != 1) return false;
  const uint8_t count = in[1];
  if (count > cap || count > kStoreRecordMax) return false;
  uint16_t pos = 2;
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
  *countOut = count;
  return pos == len;
}

inline int storeFind(const StoreRecord* recs, uint8_t count, uint8_t kind, const char* name) {
  if (!recs || !name) return -1;
  for (uint8_t i = 0; i < count; i++) {
    if (recs[i].kind == kind && strcmp(recs[i].name, name) == 0) return (int)i;
  }
  return -1;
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
