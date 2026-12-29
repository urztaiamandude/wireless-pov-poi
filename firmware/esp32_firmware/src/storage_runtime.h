/*
 * Paired SD storage. Images, banks, saved patterns, and sequences stay
 * identical on every paired poi. Hardware settings stay local.
 *
 * Conflict policy: a higher revision wins. A missing name is not a delete.
 * Only a newer tombstone deletes. Equal revisions with different bytes keep
 * the local file and report a conflict. A blank card is filled from the
 * peer; it is never used to wipe the other card. The lower MAC drives
 * reconnect reconcile. A change received from a peer is not sent back.
 * A tombstone is dropped only after both poi have saved that deletion and
 * both files are gone. The manifest clock makes a later re-create newer
 * than any tombstone still on either card.
 */

#ifndef STORAGE_RUNTIME_H
#define STORAGE_RUNTIME_H

#include <Arduino.h>
#include "StorageSync.h"
#include "teensy_uart.h"
#include "espnow_sync.h"
#include "psram_buf.h"
#include "sync_logic.h"

extern ESPNowSync espNowSync;
extern bool _syncCommandInProgress;
bool storageBanksRewriteImage(const char* from, const char* to);
bool storageBanksReload();

static const uint8_t kStoreUartRead = 1;
static const uint8_t kStoreUartWriteBegin = 2;
static const uint8_t kStoreUartWriteChunk = 3;
static const uint8_t kStoreUartWriteCommit = 4;
static const uint8_t kStoreUartDelete = 5;
static const uint8_t kStoreUartRename = 6;
static const uint8_t kStoreUartStat = 9;
static const uint8_t kStoreChunkMax = 200;

enum StorageSyncState {
  kStorageSolo = 0,
  kStorageSynced = 1,
  kStorageQueued = 2,
  kStorageOffline = 3,
  kStorageFailed = 4,
  kStorageConflict = 5
};

static StoreRecord* g_storeRecs = nullptr;
static uint8_t g_storeCount = 0;
static uint32_t g_storeClock = 0;
static uint32_t g_peerClock = 0;
static uint8_t* g_storeFileBuf = nullptr;
static StorageSyncState g_storageState = kStorageSolo;
static bool g_storageApplying = false;
static bool g_storageLoaded = false;
static bool g_storageNeedScan = true;
static bool g_storageReconcile = false;
static bool g_peerManifestReady = false;
static StoreRecord* g_peerRecs = nullptr;
static uint8_t g_peerCount = 0;
static uint8_t g_reconcileIndex = 0;
static bool g_pendingPush = false;
static uint8_t g_pendingKind = 0;
static char g_pendingName[32];
static bool g_waitingObject = false;
static uint8_t g_waitKind = 0;
static char g_waitName[32];
static unsigned long g_waitSince = 0;
static bool g_awaitRemoteFile = false;
static StoreRecord g_awaitRemote;
static bool g_clearAwaitManifest = false;
static unsigned long g_clearWaitSince = 0;
static bool g_clearNeedFreshManifest = false;
static bool g_storageRecovering = false;
static bool g_peerManifestReadable = false;

struct StoreOpMsg {
  uint8_t len;
  uint8_t data[80];
};
static StoreOpMsg g_storeOps[4];
static uint8_t g_storeOpHead = 0;
static uint8_t g_storeOpCount = 0;

inline const char* storageSyncStateName() {
  switch (g_storageState) {
    case kStorageSolo: return "solo";
    case kStorageSynced: return "synced";
    case kStorageQueued: return "queued";
    case kStorageOffline: return "offline";
    case kStorageFailed: return "failed";
    case kStorageConflict: return "conflict";
  }
  return "failed";
}

inline bool storageEnsureBufs() {
  if (!g_storeRecs) {
    g_storeRecs = static_cast<StoreRecord*>(
        allocPreferPsram(sizeof(StoreRecord) * kStoreRecordMax));
  }
  if (!g_peerRecs) {
    g_peerRecs = static_cast<StoreRecord*>(
        allocPreferPsram(sizeof(StoreRecord) * kStoreRecordMax));
  }
  if (!g_storeFileBuf) {
    g_storeFileBuf = static_cast<uint8_t*>(allocPreferPsram(kStoreFileMaxBytes));
  }
  return g_storeRecs && g_peerRecs && g_storeFileBuf;
}

inline bool storageStat(uint8_t kind, const char* name, uint16_t* sizeOut, uint32_t* crcOut) {
  uint8_t req[3 + 31];
  const uint8_t n = (uint8_t)strlen(name);
  req[0] = kStoreUartStat;
  req[1] = kind;
  req[2] = n;
  memcpy(req + 3, name, n);
  uint8_t reply[8];
  size_t replyLen = 0;
  if (!g_teensyUart.commandReply(0x25, req, (uint8_t)(3 + n), 0xC6, reply, sizeof(reply),
                                 replyLen, 1500)) {
    return false;
  }
  if (replyLen < 7) return false;
  const uint16_t size = (uint16_t)(((uint16_t)reply[1] << 8) | reply[2]);
  const uint32_t crc = ((uint32_t)reply[3] << 24) | ((uint32_t)reply[4] << 16) |
                       ((uint32_t)reply[5] << 8) | (uint32_t)reply[6];
  if (sizeOut) *sizeOut = size;
  if (crcOut) *crcOut = crc;
  return true;
}

inline bool storageReadFile(uint8_t kind, const char* name, uint8_t* out, uint32_t cap,
                            uint32_t* lenOut) {
  if (!out || !lenOut) return false;
  uint16_t offset = 0;
  uint16_t total = 0;
  const uint8_t n = (uint8_t)strlen(name);
  do {
    uint8_t req[6 + 31];
    req[0] = kStoreUartRead;
    req[1] = kind;
    req[2] = n;
    memcpy(req + 3, name, n);
    req[3 + n] = (uint8_t)(offset >> 8);
    req[4 + n] = (uint8_t)(offset & 0xFF);
    req[5 + n] = kStoreChunkMax;
    uint8_t reply[6 + kStoreChunkMax];
    size_t replyLen = 0;
    if (!g_teensyUart.commandReply(0x25, req, (uint8_t)(6 + n), 0xC6, reply, sizeof(reply),
                                   replyLen, 1500)) {
      return false;
    }
    if (replyLen < 6) return false;
    total = (uint16_t)(((uint16_t)reply[1] << 8) | reply[2]);
    const uint16_t gotOff = (uint16_t)(((uint16_t)reply[3] << 8) | reply[4]);
    const uint8_t chunkLen = reply[5];
    if (gotOff != offset || (size_t)(6 + chunkLen) > replyLen) return false;
    if ((uint32_t)offset + chunkLen > cap) return false;
    if (chunkLen) memcpy(out + offset, reply + 6, chunkLen);
    offset = (uint16_t)(offset + chunkLen);
    if (chunkLen == 0) break;
  } while (offset < total);
  *lenOut = total;
  return offset == total;
}

inline bool storageWriteFile(uint8_t kind, const char* name, const uint8_t* data, uint32_t len) {
  if (!data || len == 0 || len > kStoreFileMaxBytes) return false;
  if (kind == kStoreKindBanks && !storeBankWriteLenOk(len)) return false;
  const uint8_t n = (uint8_t)strlen(name);
  uint8_t begin[5 + 31];
  begin[0] = kStoreUartWriteBegin;
  begin[1] = kind;
  begin[2] = n;
  memcpy(begin + 3, name, n);
  begin[3 + n] = (uint8_t)(len >> 8);
  begin[4 + n] = (uint8_t)(len & 0xFF);
  if (g_teensyUart.commandAck(0x25, begin, (uint8_t)(5 + n), 800) != kTeensyAckOk) return false;
  uint32_t offset = 0;
  while (offset < len) {
    const uint8_t chunk = (uint8_t)((len - offset) < kStoreChunkMax ? (len - offset) : kStoreChunkMax);
    uint8_t payload[4 + kStoreChunkMax];
    payload[0] = kStoreUartWriteChunk;
    payload[1] = (uint8_t)(offset >> 8);
    payload[2] = (uint8_t)(offset & 0xFF);
    payload[3] = chunk;
    memcpy(payload + 4, data + offset, chunk);
    if (g_teensyUart.commandAck(0x25, payload, (uint8_t)(4 + chunk), 800) != kTeensyAckOk) {
      return false;
    }
    offset += chunk;
  }
  uint8_t commit[1] = {kStoreUartWriteCommit};
  return g_teensyUart.commandAck(0x25, commit, 1, 2000) == kTeensyAckOk;
}

inline bool storageDeleteFile(uint8_t kind, const char* name) {
  const uint8_t n = (uint8_t)strlen(name);
  uint8_t req[3 + 31];
  req[0] = kStoreUartDelete;
  req[1] = kind;
  req[2] = n;
  memcpy(req + 3, name, n);
  if (g_teensyUart.commandAck(0x25, req, (uint8_t)(3 + n), 1500) != kTeensyAckOk) return false;
  uint16_t size = 0;
  uint32_t crc = 0;
  return storageStat(kind, name, &size, &crc) && size == 0;
}

inline bool storageRenameImage(const char* from, const char* to) {
  const uint8_t a = (uint8_t)strlen(from);
  const uint8_t b = (uint8_t)strlen(to);
  uint8_t req[3 + 62];
  req[0] = kStoreUartRename;
  req[1] = a;
  memcpy(req + 2, from, a);
  req[2 + a] = b;
  memcpy(req + 3 + a, to, b);
  return g_teensyUart.commandAck(0x25, req, (uint8_t)(3 + a + b), 1500) == kTeensyAckOk;
}

inline bool storageLoadManifest();

inline bool storageSaveManifest() {
  if (!storageEnsureBufs()) return false;
  const uint16_t n = storeManifestPack(g_storeFileBuf, kStoreManifestMaxBytes, g_storeRecs,
                                       g_storeCount, g_storeClock);
  if (n == 0) return false;
  if (storageWriteFile(kStoreKindManifest, "manifest", g_storeFileBuf, n)) return true;
  // The in-memory table may already hold a record the card did not save.
  g_storageLoaded = false;
  storageLoadManifest();
  return false;
}

inline bool storageLoadManifest() {
  if (!storageEnsureBufs()) return false;
  uint32_t len = 0;
  const bool readOk = storageReadFile(kStoreKindManifest, "manifest", g_storeFileBuf,
                                      kStoreManifestMaxBytes, &len);
  uint8_t count = 0;
  uint32_t clock = 0;
  const bool unpackOk = readOk && len > 0 &&
      storeManifestUnpack(g_storeFileBuf, (uint16_t)len, g_storeRecs, kStoreRecordMax, &count,
                          &clock);
  const StoreManifestLoad result = storeManifestLoadResult(readOk, len, unpackOk);
  if (result == kStoreManifestKeep) {
    g_storageState = kStorageFailed;
    return false;
  }
  g_storeCount = (result == kStoreManifestEmpty) ? 0 : count;
  g_storeClock = (result == kStoreManifestEmpty) ? 0 : clock;
  g_storageLoaded = true;
  return true;
}

inline int storageFindLocal(uint8_t kind, const char* name) {
  return storeFind(g_storeRecs, g_storeCount, kind, name);
}

inline void storageCaptureRecord(uint8_t kind, const char* name, StoreRecord* out, bool* had) {
  storeRecordClear(out);
  const int idx = storageFindLocal(kind, name);
  if (had) *had = idx >= 0;
  if (idx >= 0 && out) *out = g_storeRecs[idx];
}

inline bool storageApplyRenameRollback(const char* from, const StoreRecord& fromBefore, bool hadFrom,
                                       const char* to, const StoreRecord& toBefore, bool hadTo,
                                       const StoreRecord& banksBefore, bool hadBanks) {
  return storeRestoreNamedRecord(g_storeRecs, &g_storeCount, kStoreRecordMax, kStoreKindImage,
                                 from, &fromBefore, hadFrom) &&
         storeRestoreNamedRecord(g_storeRecs, &g_storeCount, kStoreRecordMax, kStoreKindImage,
                                 to, &toBefore, hadTo) &&
         storeRestoreNamedRecord(g_storeRecs, &g_storeCount, kStoreRecordMax, kStoreKindBanks,
                                 "banks", &banksBefore, hadBanks);
}

// After a failed rename the file is back under `from`. Restore the records
// from before the rename so the saved tombstone cannot delete that file.
inline bool storageRestoreRenameManifest(const char* from, const StoreRecord& fromBefore,
                                         bool hadFrom, const char* to,
                                         const StoreRecord& toBefore, bool hadTo,
                                         const StoreRecord& banksBefore, bool hadBanks) {
  if (!g_storageLoaded && !storageLoadManifest()) return false;
  if (!storageApplyRenameRollback(from, fromBefore, hadFrom, to, toBefore, hadTo,
                                  banksBefore, hadBanks)) {
    return false;
  }
  if (storageSaveManifest()) return true;
  // A failed save reloads the tombstone. Put the live records back and save again.
  if (!g_storageLoaded && !storageLoadManifest()) return false;
  if (!storageApplyRenameRollback(from, fromBefore, hadFrom, to, toBefore, hadTo,
                                  banksBefore, hadBanks)) {
    return false;
  }
  return storageSaveManifest();
}

inline bool storageUpsert(const StoreRecord& rec) {
  const int idx = storageFindLocal(rec.kind, rec.name);
  if (idx >= 0) {
    g_storeRecs[idx] = rec;
    return true;
  }
  if (!storeRecordFits(g_storeCount, false)) return false;
  g_storeRecs[g_storeCount++] = rec;
  return true;
}

inline void storageFillOrigin(StoreRecord* rec) {
  uint8_t mac[6];
  espNowSync.copyLocalMac(mac);
  memcpy(rec->origin, mac, 6);
}

inline bool storageListNames(uint8_t cmd, uint8_t marker, const uint8_t* payload, uint8_t payloadLen,
                             uint8_t kind) {
  uint8_t buffer[4096];
  size_t bytesRead = 0;
  if (!g_teensyUart.commandReply(cmd, payload, payloadLen, marker, buffer, sizeof(buffer),
                                 bytesRead, 1000) || bytesRead < 1) {
    return false;
  }
  const uint8_t count = buffer[0];
  size_t pos = 1;
  uint8_t seen = 0;
  for (uint8_t i = 0; i < count && pos < bytesRead; i++) {
    const uint8_t nameLen = buffer[pos++];
    if (nameLen == 0 || pos + nameLen > bytesRead) return false;
    char listed[36];
    if (nameLen > 35) return false;
    memcpy(listed, buffer + pos, nameLen);
    listed[nameLen] = '\0';
    pos += nameLen;
    seen++;
    char name[32];
    if (!storeListedName(kind, listed, nameLen, name)) continue;
    uint16_t size = 0;
    uint32_t crc = 0;
    if (!storageStat(kind, name, &size, &crc)) return false;
    if (size == 0) continue;
    const int idx = storageFindLocal(kind, name);
    if (idx >= 0 && storeTombstoneStillHolds(storeRecordDeleted(g_storeRecs[idx]),
                                             g_storeRecs[idx].crc, true, crc)) {
      if (!storageDeleteFile(kind, name)) return false;
      continue;
    }
    if (idx < 0) {
      StoreRecord rec;
      storeRecordClear(&rec);
      rec.kind = kind;
      rec.rev = storeNextRev(&g_storeClock, 0);
      rec.crc = crc;
      strncpy(rec.name, name, kStoreNameMax);
      storageFillOrigin(&rec);
      if (!storageUpsert(rec)) return false;
    } else if (!storeRecordDeleted(g_storeRecs[idx]) && g_storeRecs[idx].crc != crc) {
      g_storeRecs[idx].crc = crc;
      g_storeRecs[idx].rev = storeNextRev(&g_storeClock, g_storeRecs[idx].rev);
      storageFillOrigin(&g_storeRecs[idx]);
    } else if (storeRecordDeleted(g_storeRecs[idx])) {
      // Different bytes under a tombstone are a new file, such as a USB copy.
      g_storeRecs[idx].flags = 0;
      g_storeRecs[idx].crc = crc;
      g_storeRecs[idx].rev = storeNextRev(&g_storeClock, g_storeRecs[idx].rev);
      storageFillOrigin(&g_storeRecs[idx]);
    }
  }
  return seen == count;
}

inline bool storageScanCard() {
  if (!g_storageLoaded && !storageLoadManifest()) {
    g_storageState = kStorageFailed;
    return false;
  }
  const bool imagesOk = storageListNames(0x21, 0xCC, nullptr, 0, kStoreKindImage);
  const uint8_t listCmd = 0x03;
  const bool patternsOk = storageListNames(0x30, 0xCD, &listCmd, 1, kStoreKindPattern);
  bool statsOk = true;
  const uint8_t singles[2] = {kStoreKindBanks, kStoreKindSequence};
  const char* names[2] = {"banks", "default"};
  for (uint8_t i = 0; i < 2; i++) {
    uint16_t size = 0;
    uint32_t crc = 0;
    if (!storageStat(singles[i], names[i], &size, &crc)) {
      statsOk = false;
      break;
    }
    if (size == 0) continue;
    const int idx = storageFindLocal(singles[i], names[i]);
    if (idx < 0) {
      StoreRecord rec;
      storeRecordClear(&rec);
      rec.kind = singles[i];
      rec.rev = storeNextRev(&g_storeClock, 0);
      rec.crc = crc;
      strncpy(rec.name, names[i], kStoreNameMax);
      storageFillOrigin(&rec);
      if (!storageUpsert(rec)) {
        statsOk = false;
        break;
      }
    } else if (!storeRecordDeleted(g_storeRecs[idx]) && g_storeRecs[idx].crc != crc) {
      g_storeRecs[idx].crc = crc;
      g_storeRecs[idx].rev = storeNextRev(&g_storeClock, g_storeRecs[idx].rev);
    }
  }
  if (!storeScanMayCommit(imagesOk, patternsOk, statsOk) || !storageSaveManifest()) {
    g_storageState = kStorageFailed;
    return false;
  }
  g_storageNeedScan = false;
  if (g_storageState == kStorageFailed) {
    uint8_t mac[6];
    g_storageState = espNowSync.pairedPeerMac(mac, true) ? kStorageQueued : kStorageSolo;
    if (g_storageState == kStorageQueued) g_storageReconcile = true;
  }
  return true;
}

inline bool storageSendAnnounce(const StoreRecord& rec) {
  uint8_t payload[1 + 1 + 1 + 31 + 4 + 4 + 1];
  const uint8_t n = (uint8_t)strlen(rec.name);
  payload[0] = kStoreOpAnnounce;
  payload[1] = rec.kind;
  payload[2] = n;
  memcpy(payload + 3, rec.name, n);
  uint8_t* p = payload + 3 + n;
  p[0] = (uint8_t)rec.rev;
  p[1] = (uint8_t)(rec.rev >> 8);
  p[2] = (uint8_t)(rec.rev >> 16);
  p[3] = (uint8_t)(rec.rev >> 24);
  p[4] = (uint8_t)rec.crc;
  p[5] = (uint8_t)(rec.crc >> 8);
  p[6] = (uint8_t)(rec.crc >> 16);
  p[7] = (uint8_t)(rec.crc >> 24);
  p[8] = storeRecordDeleted(rec) ? 1 : 0;
  return espNowSync.sendStoreOp(payload, (uint8_t)(3 + n + 9));
}

inline bool storagePushObject(uint8_t kind, const char* name) {
  if (!storageEnsureBufs()) return false;
  uint32_t len = 0;
  if (!storageReadFile(kind, name, g_storeFileBuf, kStoreFileMaxBytes, &len) || len == 0) {
    return false;
  }
  return espNowSync.publishFile(kind, name, g_storeFileBuf, len);
}

inline void storageMarkPeerResult(bool started) {
  uint8_t mac[6];
  if (!espNowSync.pairedPeerMac(mac, false)) {
    g_storageState = kStorageSolo;
    return;
  }
  if (!espNowSync.pairedPeerMac(mac, true)) {
    g_storageState = kStorageOffline;
    g_storageReconcile = true;
    return;
  }
  g_storageState = started ? kStorageQueued : kStorageFailed;
}

inline bool storagePrepareLocalChange(uint8_t kind, const char* name) {
  const bool nameOk = name && storeNameValid(kind, name);
  const bool manifestReady = nameOk && (g_storageLoaded || storageLoadManifest());
  const bool replacing = manifestReady && storageFindLocal(kind, name) >= 0;
  const bool fits = manifestReady && storeRecordFits(g_storeCount, replacing);
  if (!storeMutationMayStart(manifestReady, nameOk, fits)) {
    g_storageState = kStorageFailed;
    return false;
  }
  return true;
}

inline bool storagePrepareRename(const char* from, const char* to) {
  const bool namesOk = storeNameValid(kStoreKindImage, from) && storeNameValid(kStoreKindImage, to);
  const bool manifestReady = namesOk && (g_storageLoaded || storageLoadManifest());
  if (!manifestReady) {
    g_storageState = kStorageFailed;
    return false;
  }
  const bool fromFits = storeRecordFits(g_storeCount, storageFindLocal(kStoreKindImage, from) >= 0);
  uint8_t need = g_storeCount;
  if (storageFindLocal(kStoreKindImage, from) < 0) need++;
  const bool toFits = storageFindLocal(kStoreKindImage, to) >= 0 || storeRecordFits(need, false);
  if (storageFindLocal(kStoreKindImage, to) < 0) need++;
  const bool banksFit = storageFindLocal(kStoreKindBanks, "banks") >= 0 || storeRecordFits(need, false);
  if (!storeRenameMayStart(true, true, fromFits, toFits, banksFit)) {
    g_storageState = kStorageFailed;
    return false;
  }
  return true;
}

// Call after a local SD mutation. deleted writes a tombstone.
// Returns false when the change could not be recorded.
inline bool storageAfterLocalChange(uint8_t kind, const char* name, bool deleted,
                                    bool notifyPeer = true) {
  if (!storagePrepareLocalChange(kind, name)) return false;
  StoreRecord rec;
  storeRecordClear(&rec);
  const int idx = storageFindLocal(kind, name);
  if (idx >= 0) rec = g_storeRecs[idx];
  const uint32_t previousCrc = rec.crc;
  rec.kind = kind;
  strncpy(rec.name, name, kStoreNameMax);
  rec.name[kStoreNameMax] = '\0';
  rec.rev = storeNextRev(&g_storeClock, rec.rev);
  storageFillOrigin(&rec);
  if (deleted) {
    uint16_t size = 0;
    uint32_t crc = 0;
    const bool fileStatted = storageStat(kind, name, &size, &crc) && size > 0;
    rec.flags = kStoreFlagDeleted;
    rec.crc = storeTombstoneCrc(fileStatted, crc, previousCrc);
  } else {
    uint16_t size = 0;
    uint32_t crc = 0;
    if (!storageStat(kind, name, &size, &crc) || size == 0) {
      g_storageState = kStorageFailed;
      return false;
    }
    rec.flags = 0;
    rec.crc = crc;
  }
  bool saved = storageUpsert(rec) && storageSaveManifest();
  if (!saved) saved = storageUpsert(rec) && storageSaveManifest();
  if (!saved) {
    g_storageState = kStorageFailed;
    g_storageNeedScan = true;
    return false;
  }
  if (deleted) g_clearNeedFreshManifest = true;
  if (g_storageApplying || !notifyPeer) return true;

  uint8_t mac[6];
  if (!espNowSync.pairedPeerMac(mac, true)) {
    storageMarkPeerResult(false);
    return true;
  }
  bool started = true;
  if (!deleted) {
    if (!espNowSync.contentIdle()) {
      g_pendingPush = true;
      g_pendingKind = kind;
      strncpy(g_pendingName, name, sizeof(g_pendingName) - 1);
      g_pendingName[sizeof(g_pendingName) - 1] = '\0';
      started = true;
    } else {
      started = storagePushObject(kind, name);
    }
  }
  if (started && !g_pendingPush) started = storageSendAnnounce(rec);
  storageMarkPeerResult(started);
  return true;
}

inline StoreAction storageDecideNow(bool localHas, const StoreRecord& local,
                                    bool remoteHas, const StoreRecord& remote) {
  const bool localIsLeader = espNowSync.isLeader();
  bool leaderReadable = false;
  bool leaderBlank = false;
  if (localIsLeader) {
    leaderReadable = g_storageLoaded;
    leaderBlank = storeCardBlank(leaderReadable, storeLiveCount(g_storeRecs, g_storeCount));
  } else if (g_peerManifestReady && g_peerManifestReadable) {
    leaderReadable = true;
    leaderBlank = storeCardBlank(true, storeLiveCount(g_peerRecs, g_peerCount));
  } else {
    // A live announce from the leader is enough to copy that object.
    // An unread leader manifest is not treated as a blank card.
    leaderReadable = remoteHas;
    leaderBlank = false;
  }
  return storeDecideRecovery(localHas, local, remoteHas, remote, localIsLeader,
                             g_storageRecovering, leaderReadable, leaderBlank);
}

inline bool storageRequest(uint8_t op, uint8_t kind, const char* name);

inline bool storageApplyRemoteFile(uint8_t kind, const char* name, const uint8_t* bytes, uint32_t len) {
  if (!storageEnsureBufs()) return false;
  if (kind == kStoreKindManifest) {
    uint8_t count = 0;
    uint32_t clock = 0;
    if (!storeManifestUnpack(bytes, (uint16_t)len, g_peerRecs, kStoreRecordMax, &count, &clock)) {
      g_peerManifestReadable = false;
      return true;
    }
    g_peerCount = count;
    g_peerClock = clock;
    g_peerManifestReady = true;
    g_peerManifestReadable = true;
    g_clearAwaitManifest = false;
    const uint32_t before = g_storeClock;
    storeAdvanceClock(&g_storeClock, clock);
    for (uint8_t i = 0; i < count; i++) storeAdvanceClock(&g_storeClock, g_peerRecs[i].rev);
    if (g_storageLoaded && g_storeClock != before && !storageSaveManifest()) {
      g_storageState = kStorageFailed;
      return false;
    }
    return true;
  }
  g_storageApplying = true;
  _syncCommandInProgress = true;
  bool ok = storageWriteFile(kind, name, bytes, len);
  if (ok && kind == kStoreKindBanks && !storageBanksReload()) ok = false;
  _syncCommandInProgress = false;
  g_storageApplying = false;
  if (!ok) {
    g_storageState = kStorageFailed;
    return false;
  }
  if (g_waitingObject && kind == g_waitKind && strcmp(name, g_waitName) == 0) {
    g_waitingObject = false;
    const int peer = storeFind(g_peerRecs, g_peerCount, kind, name);
    if (peer >= 0) {
      uint16_t size = 0;
      uint32_t crc = 0;
      storeAdvanceClock(&g_storeClock, g_peerRecs[peer].rev);
      if (!storageStat(kind, name, &size, &crc) || crc != g_peerRecs[peer].crc ||
          !storageUpsert(g_peerRecs[peer]) || !storageSaveManifest()) {
        g_storageState = kStorageFailed;
        return false;
      }
    }
  }
  if (g_awaitRemoteFile && kind == g_awaitRemote.kind && strcmp(name, g_awaitRemote.name) == 0) {
    uint16_t size = 0;
    uint32_t crc = 0;
    storeAdvanceClock(&g_storeClock, g_awaitRemote.rev);
    if (!storageStat(kind, name, &size, &crc) || crc != g_awaitRemote.crc ||
        !storageUpsert(g_awaitRemote) || !storageSaveManifest()) {
      g_storageState = kStorageFailed;
      return false;
    }
    g_awaitRemoteFile = false;
    if (g_storageState != kStorageConflict) g_storageState = kStorageSynced;
  }
  return true;
}

inline void storageApplyAnnounce(const uint8_t* payload, uint8_t len) {
  if (len < 4) return;
  const uint8_t kind = payload[1];
  const uint8_t n = payload[2];
  if (n == 0 || n > 31 || len < (uint8_t)(3 + n + 9)) return;
  char name[32];
  memcpy(name, payload + 3, n);
  name[n] = '\0';
  const uint8_t* p = payload + 3 + n;
  StoreRecord remote;
  storeRecordClear(&remote);
  remote.kind = kind;
  strncpy(remote.name, name, kStoreNameMax);
  remote.rev = (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
  remote.crc = (uint32_t)p[4] | ((uint32_t)p[5] << 8) | ((uint32_t)p[6] << 16) | ((uint32_t)p[7] << 24);
  if (p[8]) remote.flags = kStoreFlagDeleted;
  if (!storeNameValid(kind, name)) return;
  if (!g_storageLoaded && !storageLoadManifest()) {
    g_storageState = kStorageFailed;
    return;
  }
  const uint32_t clockBefore = g_storeClock;
  storeAdvanceClock(&g_storeClock, remote.rev);
  const int idx = storageFindLocal(kind, name);
  const bool localHas = idx >= 0;
  StoreRecord local;
  storeRecordClear(&local);
  if (localHas) local = g_storeRecs[idx];
  const StoreAction action = storageDecideNow(localHas, local, true, remote);
  if (action == kStoreConflict) {
    g_storageState = kStorageConflict;
    return;
  }
  if (action != kStoreTakeRemote) {
    if (g_storeClock != clockBefore && !storageSaveManifest()) {
      g_storageState = kStorageFailed;
    }
    return;
  }
  if (!storeRecordDeleted(remote)) {
    uint16_t size = 0;
    uint32_t crc = 0;
    const bool matches = storageStat(kind, name, &size, &crc) && size > 0 && crc == remote.crc;
    if (!storeAnnounceMayMarkSynced(false, matches)) {
      g_awaitRemote = remote;
      g_awaitRemoteFile = true;
      g_waitingObject = true;
      g_waitKind = kind;
      strncpy(g_waitName, name, sizeof(g_waitName) - 1);
      g_waitName[sizeof(g_waitName) - 1] = '\0';
      g_waitSince = millis();
      if (!storageRequest(kStoreOpRequestObject, kind, name)) {
        g_storageState = kStorageFailed;
        return;
      }
      g_storageState = kStorageQueued;
      return;
    }
  } else {
    g_storageApplying = true;
    _syncCommandInProgress = true;
    bool ok = true;
    uint16_t size = 0;
    uint32_t crc = 0;
    if (!storageStat(kind, name, &size, &crc)) ok = false;
    else if (size > 0) ok = storageDeleteFile(kind, name);
    if (ok && kind == kStoreKindBanks && !storageBanksReload()) ok = false;
    _syncCommandInProgress = false;
    g_storageApplying = false;
    if (!ok) {
      g_storageState = kStorageFailed;
      return;
    }
  }
  if (storeRecordDeleted(remote) && localHas && storeRecordDeleted(local) &&
      local.rev == remote.rev && storeRecordPeerSeen(local)) {
    remote.flags = (uint8_t)(remote.flags | kStoreFlagPeerSeen);
  }
  if (!storageUpsert(remote) || !storageSaveManifest()) {
    g_storageState = kStorageFailed;
    return;
  }
  if (kind == kStoreKindBanks && !storeRecordDeleted(remote) && !storageBanksReload()) {
    g_storageState = kStorageFailed;
    return;
  }
  if (storeRecordDeleted(remote)) g_clearNeedFreshManifest = true;
  if (g_storageState != kStorageConflict) g_storageState = kStorageSynced;
}

inline void storageQueueOp(const uint8_t* payload, uint8_t len) {
  if (!payload || len == 0 || len > sizeof(g_storeOps[0].data)) return;
  if (g_storeOpCount >= 4) return;
  const uint8_t slot = (uint8_t)((g_storeOpHead + g_storeOpCount) % 4);
  g_storeOps[slot].len = len;
  memcpy(g_storeOps[slot].data, payload, len);
  g_storeOpCount++;
}

inline void storageOnStoreOp(const uint8_t* mac, const uint8_t* payload, uint8_t len) {
  (void)mac;
  storageQueueOp(payload, len);
}

inline void storageHandleQueuedOp(const uint8_t* payload, uint8_t len) {
  if (len < 1) return;
  const uint8_t op = payload[0];
  if (op == kStoreOpAnnounce) {
    storageApplyAnnounce(payload, len);
    return;
  }
  if (op == kStoreOpRequestManifest) {
    if (!g_storageLoaded && !storageLoadManifest()) {
      g_storageState = kStorageFailed;
      return;
    }
    if (g_storageNeedScan && !storageScanCard()) return;
    const uint16_t n = storeManifestPack(g_storeFileBuf, kStoreManifestMaxBytes, g_storeRecs,
                                         g_storeCount, g_storeClock);
    if (n > 0) espNowSync.publishFile(kStoreKindManifest, "manifest", g_storeFileBuf, n);
    return;
  }
  if (op == kStoreOpRequestObject && len >= 3) {
    const uint8_t kind = payload[1];
    const uint8_t n = payload[2];
    if (n == 0 || n > 31 || len < (uint8_t)(3 + n)) return;
    char name[32];
    memcpy(name, payload + 3, n);
    name[n] = '\0';
    storagePushObject(kind, name);
    const int idx = storageFindLocal(kind, name);
    if (idx >= 0) storageSendAnnounce(g_storeRecs[idx]);
    return;
  }
  if (op == kStoreOpRename && len >= 4) {
    const uint8_t fromLen = payload[1];
    if (fromLen == 0 || fromLen > 31 || len < (uint8_t)(3 + fromLen)) return;
    char from[32];
    memcpy(from, payload + 2, fromLen);
    from[fromLen] = '\0';
    const uint8_t toLen = payload[2 + fromLen];
    if (toLen == 0 || toLen > 31 || len < (uint8_t)(3 + fromLen + toLen + 4)) return;
    char to[32];
    memcpy(to, payload + 3 + fromLen, toLen);
    to[toLen] = '\0';
    if (!storagePrepareRename(from, to)) {
      g_storageState = kStorageFailed;
      return;
    }
    uint16_t fromSize = 0;
    uint32_t fromCrc = 0;
    const bool fromPresent = storageStat(kStoreKindImage, from, &fromSize, &fromCrc) && fromSize > 0;
    uint16_t toSize = 0;
    uint32_t toCrc = 0;
    const bool toPresent = storageStat(kStoreKindImage, to, &toSize, &toCrc) && toSize > 0;
    g_storageApplying = true;
    _syncCommandInProgress = true;
    bool ok = true;
    if (fromPresent) {
      ok = storageRenameImage(from, to) && storageBanksRewriteImage(from, to);
    } else if (!toPresent) {
      // The old-name tombstone can arrive first and remove the source.
      // Ask for the new name instead of undoing a rename that already landed.
      ok = storageRequest(kStoreOpRequestObject, kStoreKindImage, to);
    }
    _syncCommandInProgress = false;
    if (!ok) {
      if (fromPresent) {
        storageRenameImage(to, from);
        storageBanksRewriteImage(to, from);
      }
      g_storageApplying = false;
      g_storageState = kStorageFailed;
      return;
    }
    // Record the rename locally. Do not send it back.
    StoreRecord fromBefore;
    StoreRecord toBefore;
    StoreRecord banksBefore;
    bool hadFrom = false;
    bool hadTo = false;
    bool hadBanks = false;
    storageCaptureRecord(kStoreKindImage, from, &fromBefore, &hadFrom);
    storageCaptureRecord(kStoreKindImage, to, &toBefore, &hadTo);
    storageCaptureRecord(kStoreKindBanks, "banks", &banksBefore, &hadBanks);
    const bool recorded = storageAfterLocalChange(kStoreKindImage, from, true, false) &&
                          (toPresent || fromPresent
                               ? storageAfterLocalChange(kStoreKindImage, to, false, false)
                               : true) &&
                          storageAfterLocalChange(kStoreKindBanks, "banks", false, false);
    if (!recorded) {
      if (fromPresent) {
        storageRenameImage(to, from);
        storageBanksRewriteImage(to, from);
      }
      storageRestoreRenameManifest(from, fromBefore, hadFrom, to, toBefore, hadTo,
                                   banksBefore, hadBanks);
      g_storageApplying = false;
      g_storageState = kStorageFailed;
      return;
    }
    g_storageApplying = false;
    g_storageState = kStorageSynced;
  }
}

inline bool storageRequest(uint8_t op, uint8_t kind, const char* name) {
  uint8_t payload[3 + 31];
  payload[0] = op;
  if (op == kStoreOpRequestManifest) return espNowSync.sendStoreOp(payload, 1);
  const uint8_t n = (uint8_t)strlen(name);
  payload[1] = kind;
  payload[2] = n;
  memcpy(payload + 3, name, n);
  return espNowSync.sendStoreOp(payload, (uint8_t)(3 + n));
}

inline void storageReconcileStep() {
  if (!g_storageReconcile) return;
  uint8_t localMac[6];
  uint8_t peerMac[6];
  espNowSync.copyLocalMac(localMac);
  if (!espNowSync.pairedPeerMac(peerMac, true)) {
    g_storageState = kStorageOffline;
    return;
  }
  if (!storeDrivesReconcile(localMac, peerMac)) {
    // The follower still needs the peer manifest so it can clear tombstones.
    g_storageReconcile = false;
    g_clearNeedFreshManifest = true;
    return;
  }
  if (!espNowSync.contentIdle()) return;
  if (g_storageNeedScan && !storageScanCard()) {
    g_storageReconcile = false;
    g_storageRecovering = true;
    return;
  }
  if (g_storageState == kStorageFailed || g_storageState == kStorageConflict) {
    g_storageRecovering = true;
  }
  if (!g_peerManifestReady) {
    storageRequest(kStoreOpRequestManifest, 0, nullptr);
    return;
  }
  if (g_waitingObject) {
    if (millis() - g_waitSince > 20000) {
      g_waitingObject = false;
      g_awaitRemoteFile = false;
      g_storageState = kStorageFailed;
      g_storageReconcile = false;
    }
    return;
  }
  while (g_reconcileIndex < g_peerCount || g_reconcileIndex < g_storeCount) {
    StoreRecord remote;
    storeRecordClear(&remote);
    bool remoteHas = false;
    StoreRecord local;
    storeRecordClear(&local);
    bool localHas = false;
    uint8_t kind = 0;
    char name[32];
    name[0] = '\0';
    if (g_reconcileIndex < g_storeCount) {
      local = g_storeRecs[g_reconcileIndex];
      localHas = true;
      kind = local.kind;
      strncpy(name, local.name, sizeof(name) - 1);
    } else {
      remote = g_peerRecs[g_reconcileIndex - g_storeCount];
      remoteHas = true;
      kind = remote.kind;
      strncpy(name, remote.name, sizeof(name) - 1);
      if (storageFindLocal(kind, name) >= 0) {
        g_reconcileIndex++;
        continue;
      }
    }
    if (localHas) {
      const int r = storeFind(g_peerRecs, g_peerCount, kind, name);
      if (r >= 0) {
        remote = g_peerRecs[r];
        remoteHas = true;
      }
    }
    // A live record whose file is gone is treated as missing, not as a delete.
    if (localHas && !storeRecordDeleted(local)) {
      uint16_t size = 0;
      uint32_t crc = 0;
      if (!storageStat(kind, name, &size, &crc) || size == 0) localHas = false;
    }
    const StoreAction action = storageDecideNow(localHas, local, remoteHas, remote);
    g_reconcileIndex++;
    if (action == kStoreNone) continue;
    if (action == kStoreConflict) {
      g_storageState = kStorageConflict;
      g_storageRecovering = true;
      continue;
    }
    if (action == kStorePushLocal) {
      if (storeRecordDeleted(local)) storageSendAnnounce(local);
      else if (!storagePushObject(kind, name)) {
        g_storageState = kStorageFailed;
        g_storageReconcile = false;
        return;
      } else {
        storageSendAnnounce(local);
      }
      return;
    }
    if (action == kStoreTakeRemote) {
      if (storeRecordDeleted(remote)) {
        g_storageApplying = true;
        uint16_t size = 0;
        uint32_t crc = 0;
        bool ok = storageStat(kind, name, &size, &crc);
        if (ok && size > 0) ok = storageDeleteFile(kind, name);
        if (ok && kind == kStoreKindBanks && !storageBanksReload()) ok = false;
        g_storageApplying = false;
        storeAdvanceClock(&g_storeClock, remote.rev);
        if (localHas && storeRecordDeleted(local) && local.rev == remote.rev &&
            storeRecordPeerSeen(local)) {
          remote.flags = (uint8_t)(remote.flags | kStoreFlagPeerSeen);
        }
        if (!ok || !storageUpsert(remote) || !storageSaveManifest()) {
          g_storageState = kStorageFailed;
          g_storageReconcile = false;
          return;
        }
      } else {
        storageRequest(kStoreOpRequestObject, kind, name);
        g_waitingObject = true;
        g_waitKind = kind;
        strncpy(g_waitName, name, sizeof(g_waitName) - 1);
        g_waitSince = millis();
        return;
      }
    }
    return;
  }
  g_storageReconcile = false;
  g_clearNeedFreshManifest = true;
  if (g_storageState != kStorageConflict && g_storageState != kStorageFailed) {
    g_storageState = kStorageSynced;
    g_storageRecovering = false;
  }
}

inline bool storageHasTombstone() {
  for (uint8_t i = 0; i < g_storeCount; i++) {
    if (storeRecordDeleted(g_storeRecs[i])) return true;
  }
  return false;
}

inline bool storageLocalFilePresent(uint8_t kind, const char* name, bool* presentOut) {
  uint16_t size = 0;
  uint32_t crc = 0;
  if (!storageStat(kind, name, &size, &crc)) return false;
  if (presentOut) *presentOut = size > 0;
  return true;
}

// Drop a tombstone only after both poi have saved the deletion and both
// files are gone. A failed save leaves the previous table in place.
inline void storageClearAppliedTombstones() {
  if (!g_storageLoaded || !g_peerManifestReady) return;
  if (g_storageState == kStorageConflict) return;

  bool observed = false;
  for (uint8_t i = 0; i < g_storeCount; i++) {
    StoreRecord& local = g_storeRecs[i];
    if (!storeRecordDeleted(local) || storeRecordPeerSeen(local)) continue;
    bool present = true;
    if (!storageLocalFilePresent(local.kind, local.name, &present)) {
      g_storageLoaded = false;
      storageLoadManifest();
      g_storageState = kStorageFailed;
      return;
    }
    const int peerIdx = storeFind(g_peerRecs, g_peerCount, local.kind, local.name);
    StoreRecord peer;
    storeRecordClear(&peer);
    if (peerIdx >= 0) peer = g_peerRecs[peerIdx];
    if (!storeTombstoneMayObserve(true, present, true, peerIdx >= 0, peer, local.rev)) {
      // Peer has not saved the matching tombstone yet. Ask again. The
      // cached manifest is stale until that reply arrives.
      if (peerIdx < 0) storageSendAnnounce(local);
      g_clearNeedFreshManifest = true;
      continue;
    }
    local.flags = (uint8_t)(local.flags | kStoreFlagPeerSeen);
    observed = true;
  }
  if (observed) {
    if (!storageSaveManifest()) {
      g_storageLoaded = false;
      storageLoadManifest();
      g_storageState = kStorageFailed;
      return;
    }
    g_peerManifestReady = false;
    g_clearNeedFreshManifest = true;
    return;
  }
  if (g_clearNeedFreshManifest) return;

  uint8_t write = 0;
  bool dropped = false;
  for (uint8_t i = 0; i < g_storeCount; i++) {
    const StoreRecord local = g_storeRecs[i];
    bool drop = false;
    if (storeRecordDeleted(local)) {
      bool present = true;
      if (!storageLocalFilePresent(local.kind, local.name, &present)) {
        g_storageLoaded = false;
        storageLoadManifest();
        g_storageState = kStorageFailed;
        return;
      }
      const int peerIdx = storeFind(g_peerRecs, g_peerCount, local.kind, local.name);
      StoreRecord peer;
      storeRecordClear(&peer);
      if (peerIdx >= 0) peer = g_peerRecs[peerIdx];
      drop = storeTombstoneMayDrop(true, present, storeRecordPeerSeen(local), true,
                                   peerIdx >= 0, peer, local.rev);
    }
    if (drop) {
      dropped = true;
      continue;
    }
    g_storeRecs[write++] = local;
  }
  if (!dropped) return;
  g_storeCount = write;
  if (!storageSaveManifest()) {
    g_storageLoaded = false;
    storageLoadManifest();
    g_storageState = kStorageFailed;
  }
}

inline void storageClearStep() {
  uint8_t mac[6];
  if (!espNowSync.pairedPeerMac(mac, true)) {
    g_clearAwaitManifest = false;
    return;
  }
  if (!g_storageLoaded && !storageLoadManifest()) return;
  if (g_storageNeedScan && !storageScanCard()) return;
  // A failed copy stays failed. Tombstone clearing can continue, and an idle
  // queue is not treated as a match.
  if (!storageHasTombstone()) {
    g_clearNeedFreshManifest = false;
    g_clearAwaitManifest = false;
    return;
  }
  if (g_storageReconcile || g_waitingObject || g_awaitRemoteFile || !espNowSync.contentIdle()) {
    return;
  }
  if (!g_peerManifestReady || g_clearNeedFreshManifest) {
    if (g_clearAwaitManifest && millis() - g_clearWaitSince < 20000) return;
    g_peerManifestReady = false;
    g_clearNeedFreshManifest = false;
    if (!storageRequest(kStoreOpRequestManifest, 0, nullptr)) {
      g_storageState = kStorageFailed;
      return;
    }
    g_clearAwaitManifest = true;
    g_clearWaitSince = millis();
    return;
  }
  storageClearAppliedTombstones();
}

inline void storageLoop() {
  while (g_storeOpCount > 0) {
    StoreOpMsg msg = g_storeOps[g_storeOpHead];
    g_storeOpHead = (uint8_t)((g_storeOpHead + 1) % 4);
    g_storeOpCount--;
    storageHandleQueuedOp(msg.data, msg.len);
  }
  if (g_awaitRemoteFile && millis() - g_waitSince > 20000) {
    g_awaitRemoteFile = false;
    g_waitingObject = false;
    g_storageState = kStorageFailed;
  }
  if (espNowSync.contentFailed()) {
    if (storeContentFailureIsStorage(espNowSync.contentFailedKind())) {
      g_storageState = kStorageFailed;
    }
    espNowSync.clearContentFailed();
  } else if (g_pendingPush && espNowSync.contentIdle()) {
    g_pendingPush = false;
    const int idx = storageFindLocal(g_pendingKind, g_pendingName);
    bool started = storagePushObject(g_pendingKind, g_pendingName);
    if (started && idx >= 0) started = storageSendAnnounce(g_storeRecs[idx]);
    storageMarkPeerResult(started);
  } else if (g_storageState == kStorageQueued && espNowSync.contentIdle() && !g_pendingPush &&
             !g_waitingObject && !g_awaitRemoteFile) {
    g_storageState = kStorageSynced;
  }
  static bool wasOnline = false;
  uint8_t mac[6];
  const bool online = espNowSync.pairedPeerMac(mac, true);
  if (online && !wasOnline) {
    g_storageReconcile = true;
    g_peerManifestReady = false;
    g_peerManifestReadable = false;
    g_reconcileIndex = 0;
    g_storageNeedScan = true;
    if (g_storageState == kStorageFailed || g_storageState == kStorageConflict) {
      g_storageRecovering = true;
    }
    if (g_storageState == kStorageOffline || g_storageState == kStorageSolo) {
      g_storageState = kStorageQueued;
    }
  }
  if (!online && espNowSync.pairedPeerMac(mac, false)) g_storageState = kStorageOffline;
  if (!espNowSync.pairedPeerMac(mac, false)) g_storageState = kStorageSolo;
  wasOnline = online;
  storageReconcileStep();
  storageClearStep();
}

inline bool storageRenameLocal(const char* from, const char* to) {
  if (!storeNameValid(kStoreKindImage, from) || !storeNameValid(kStoreKindImage, to)) return false;
  if (!storagePrepareRename(from, to)) return false;
  if (!storageRenameImage(from, to)) return false;
  if (!storageBanksRewriteImage(from, to)) {
    storageRenameImage(to, from);
    return false;
  }
  StoreRecord oldRec;
  StoreRecord toBefore;
  StoreRecord banksBefore;
  bool hadFrom = false;
  bool hadTo = false;
  bool hadBanks = false;
  storeRecordClear(&oldRec);
  storageCaptureRecord(kStoreKindImage, from, &oldRec, &hadFrom);
  storageCaptureRecord(kStoreKindImage, to, &toBefore, &hadTo);
  storageCaptureRecord(kStoreKindBanks, "banks", &banksBefore, &hadBanks);
  if (!storageAfterLocalChange(kStoreKindImage, from, true, false) ||
      !storageAfterLocalChange(kStoreKindImage, to, false, false) ||
      !storageAfterLocalChange(kStoreKindBanks, "banks", false, false)) {
    storageRenameImage(to, from);
    storageBanksRewriteImage(to, from);
    storageRestoreRenameManifest(from, oldRec, hadFrom, to, toBefore, hadTo,
                                 banksBefore, hadBanks);
    g_storageState = kStorageFailed;
    return false;
  }
  uint8_t mac[6];
  if (espNowSync.pairedPeerMac(mac, true)) {
    uint8_t payload[3 + 62 + 4];
    const uint8_t a = (uint8_t)strlen(from);
    const uint8_t b = (uint8_t)strlen(to);
    payload[0] = kStoreOpRename;
    payload[1] = a;
    memcpy(payload + 2, from, a);
    payload[2 + a] = b;
    memcpy(payload + 3 + a, to, b);
    const uint32_t rev = oldRec.rev + 1;
    payload[3 + a + b] = (uint8_t)rev;
    payload[4 + a + b] = (uint8_t)(rev >> 8);
    payload[5 + a + b] = (uint8_t)(rev >> 16);
    payload[6 + a + b] = (uint8_t)(rev >> 24);
    bool started = espNowSync.sendStoreOp(payload, (uint8_t)(7 + a + b));
    const int fromIdx = storageFindLocal(kStoreKindImage, from);
    const int toIdx = storageFindLocal(kStoreKindImage, to);
    if (started && fromIdx >= 0) started = storageSendAnnounce(g_storeRecs[fromIdx]);
    if (started && toIdx >= 0) started = storageSendAnnounce(g_storeRecs[toIdx]);
    storageMarkPeerResult(started);
  }
  return true;
}

// Record the tombstone, then remove the file. A failed removal is retried.
// The tombstone stays, so a later scan finishes the delete on both cards.
inline bool storageDeleteLocal(uint8_t kind, const char* name) {
  if (!storageAfterLocalChange(kind, name, true)) return false;
  if (storageDeleteFile(kind, name)) return true;
  if (storageDeleteFile(kind, name)) return true;
  g_storageNeedScan = true;
  g_storageState = kStorageFailed;
  return false;
}

#endif
