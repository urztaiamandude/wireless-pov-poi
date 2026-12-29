/*
 * ESP-NOW multi-poi synchronization.
 *
 * Mirror mode shares one show. The poi with the lowest MAC is the leader.
 * Only that poi sends the clock and the full-state heartbeat. A follower
 * that misses a command, or reboots, applies the next heartbeat.
 *
 * The repeated full state is the Supernova V2 pattern (Erin St Blaine for
 * Adafruit Industries, MIT): the show is broadcast about once a second so a
 * poi that was out of range catches up.
 * https://github.com/adafruit/Adafruit_Learning_System_Guides/blob/988cbb9/Supernova_POV_Poi_V2/controller/code.py
 * https://learn.adafruit.com/supernova-pov-pixel-poi-v2
 *
 * One side publishing and the other applying is SmartPoi's main/auxiliary
 * split (GitHub tomjuggler; SmartPoiOffline credits Tom Hastings). Those
 * repositories do not publish a license. The idea is used here; none of that
 * source is copied.
 * https://github.com/tomjuggler/SmartPoi_ESP32/blob/a264956/src/main.cpp
 *
 * Pairing is saved in ESP32 Preferences. A new peer is accepted only during
 * the 30 s window opened by POST /api/multipoi/pair. A saved peer resumes
 * from the next authenticated heartbeat; a pair packet outside the window
 * is ignored, because that packet is where the group key is sent. The window
 * is the one in docs/AUDIT_settings_pairing_sound.md.
 *
 * ESP-NOW encryption does not cover a broadcast, and the heartbeat is a
 * broadcast, so every other message carries a counter and an 8-byte
 * HMAC-SHA256 of the packet under the group key. Espressif documents the
 * broadcast limit in the ESP-NOW API reference. The key is exchanged only
 * inside the pairing window.
 *
 * Incoming radio callbacks enqueue work. loop() sends ESP-NOW and applies
 * the show on the main task, so the WiFi task does not write the Teensy UART.
 *
 * Mirror mode also copies an uploaded image or sequence. The RGB blob is
 * larger than one ESP-NOW frame, so it is split into 230-byte chunks and
 * reassembled with a bitmap ACK. Content ACKs are applied on loop(), not in
 * the radio callback. The receive buffer stays held until the UART write
 * finishes. A received copy is cached and is not sent back. Begin retries
 * cover that hold. Only the leader catch-up sends a cached image. Independent mode
 * ignores MSG_SET_* unless the packet is a unicast peercmd, which
 * docs/POI_PAIRING.md still delivers that way.
 */

#ifndef ESPNOW_SYNC_H
#define ESPNOW_SYNC_H

#include <esp_now.h>
#include <esp_system.h>
#include <WiFi.h>
#include <Preferences.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <string.h>

#include "sync_logic.h"
#include "psram_buf.h"

#define SYNC_MAGIC_0 0x4E  // 'N' for Nebula
#define SYNC_MAGIC_1 0x50  // 'P' for Poi

#define MSG_PAIR_REQUEST    0x01
#define MSG_PAIR_RESPONSE   0x02
#define MSG_UNPAIR          0x03
#define MSG_SET_MODE        0x10
#define MSG_SET_PATTERN     0x11
#define MSG_SET_BRIGHTNESS  0x12
#define MSG_SET_FRAMERATE   0x13
#define MSG_BANK_CUE        0x14
#define MSG_HEARTBEAT       0x20
#define MSG_SHOW_PROPOSE    0x21
#define MSG_SYNC_TIME       0x30
#define MSG_TIME_PING       0x31
#define MSG_TIME_PONG       0x32
#define MSG_PEER_CMD        0x40
#define MSG_CONTENT_BEGIN   0x50
#define MSG_CONTENT_CHUNK   0x51
#define MSG_CONTENT_ACK     0x52
#define MSG_STORE_OP        0x53

enum SyncMode {
  SYNC_MIRROR = 0,
  SYNC_INDEPENDENT = 1
};

enum PeerState {
  PEER_NONE = 0,
  PEER_DISCOVERING = 1,
  PEER_PAIR_SENT = 2,
  PEER_PAIRED = 3
};

struct SyncPeer {
  uint8_t mac[6];
  char name[32];
  PeerState state;
  unsigned long lastSeen;
  uint8_t currentMode;
  uint8_t currentIndex;
  uint8_t brightness;
  bool online;
  uint32_t lastEditId;
  uint32_t recvCounter;
};

struct __attribute__((packed)) HeartbeatPayload {
  uint8_t version;
  uint8_t flags;
  uint8_t mode;
  uint8_t index;
  uint8_t brightness;
  uint16_t fps;
  uint32_t stateSeq;
  uint8_t patternIndex;
  uint8_t patternType;
  uint8_t r1, g1, b1, r2, g2, b2;
  uint8_t speed;
  uint8_t hasPattern;
  uint8_t syncMode;
  uint32_t uptimeMs;
  char name[24];
};

struct __attribute__((packed)) ShowProposePayload {
  uint32_t editId;
  uint8_t mode;
  uint8_t index;
  uint8_t brightness;
  uint16_t fps;
  uint8_t patternIndex;
  uint8_t patternType;
  uint8_t r1, g1, b1, r2, g2, b2;
  uint8_t speed;
  uint8_t hasPattern;
};

struct __attribute__((packed)) ModePayload {
  uint8_t mode;
  uint8_t index;
};

struct __attribute__((packed)) PatternPayload {
  uint8_t index;
  uint8_t type;
  uint8_t r1, g1, b1;
  uint8_t r2, g2, b2;
  uint8_t speed;
};

struct __attribute__((packed)) BrightnessPayload {
  uint8_t brightness;
};

struct __attribute__((packed)) FrameRatePayload {
  uint16_t fps;
};

struct __attribute__((packed)) SyncTimePayload {
  uint32_t masterMillis;
  uint16_t rttHalfMs;
};

struct __attribute__((packed)) TimePingPayload {
  uint32_t token;
};

struct __attribute__((packed)) PairPayload {
  uint8_t mac[6];
  char name[24];
  uint8_t accepted;
  uint8_t groupKey[kSyncAuthKeyLen];
  uint8_t keyOwner[6];
  uint8_t keyLocked;
};

struct __attribute__((packed)) PeerCmdPayload {
  uint8_t cmdType;
  uint8_t data[32];
  uint8_t dataLen;
};

typedef void (*SyncModeChangeCallback)(uint8_t mode, uint8_t index);
typedef void (*SyncPatternCallback)(uint8_t index, uint8_t type, uint8_t r1, uint8_t g1, uint8_t b1, uint8_t r2, uint8_t g2, uint8_t b2, uint8_t speed);
typedef void (*SyncBrightnessCallback)(uint8_t brightness);
typedef void (*SyncFrameRateCallback)(uint16_t fps);
typedef void (*SyncTimeCallback)(int32_t offsetMs);
typedef void (*SyncPeerUpdateCallback)(const SyncPeer* peer);
typedef bool (*SyncImageCallback)(uint8_t slot, uint16_t width, uint16_t height,
                                  const uint8_t* rgb, uint32_t rgbLen,
                                  const char* id, bool show);
typedef bool (*SyncSequenceCallback)(const uint8_t* payload, uint8_t len);
typedef void (*SyncBankCueCallback)(const uint8_t* payload, uint8_t len);
typedef bool (*SyncFileCallback)(uint8_t kind, const char* name,
                                 const uint8_t* bytes, uint32_t len);
typedef void (*SyncStoreOpCallback)(const uint8_t* mac, const uint8_t* payload, uint8_t len);

#define MAX_SYNC_PEERS 6
static_assert(MAX_SYNC_PEERS == kSyncMaxPeers, "peer cap matches the saved blob");
static_assert(sizeof(HeartbeatPayload) <= 64, "heartbeat fits an ESP-NOW payload");
static_assert(sizeof(ShowProposePayload) <= 64, "propose fits an ESP-NOW payload");
static_assert(sizeof(PairPayload) <= 64, "pair payload fits the outbound queue");

class ESPNowSync {
public:
  ESPNowSync() : _peerCount(0), _syncMode(SYNC_MIRROR), _seq(0),
                 _lastHeartbeat(0), _lastTimeSync(0),
                 _onModeChange(nullptr), _onPattern(nullptr),
                 _onBrightness(nullptr), _onFrameRate(nullptr),
                 _onSyncTime(nullptr), _onPeerUpdate(nullptr),
                 _onImage(nullptr), _onSequence(nullptr), _onBankCue(nullptr),
                 _onFile(nullptr), _onStoreOp(nullptr),
                 _autoPairEnabled(false), _timeOffset(0) {
    memset(_peers, 0, sizeof(_peers));
    memset(_retired, 0, sizeof(_retired));
    _txImage = nullptr;
    _rxImage = nullptr;
    memset(_txSeq, 0, sizeof(_txSeq));
    memset(_rxSeq, 0, sizeof(_rxSeq));
    memset(_txAcked, 0, sizeof(_txAcked));
    memset(_txMac, 0, sizeof(_txMac));
    memset(_rxMac, 0, sizeof(_rxMac));
    memset(_pendingAckMac, 0, sizeof(_pendingAckMac));
    memset(_pendingAckBitmap, 0, sizeof(_pendingAckBitmap));
    memset(&_txBegin, 0, sizeof(_txBegin));
    syncContentRxReset(&_rx);
    _retiredCount = 0;
    memset(_localMac, 0, sizeof(_localMac));
    _localName[0] = '\0';
    memset(&_show, 0, sizeof(_show));
    _show.brightness = 128;
    _show.fps = 50;
    _nextEditId = 1;
    memset(_groupKey, 0, sizeof(_groupKey));
    memset(_keyOwner, 0, sizeof(_keyOwner));
    memset(&_rtt, 0, sizeof(_rtt));
    _mux = portMUX_INITIALIZER_UNLOCKED;
  }

  bool ensureImageBuffers() {
    if (_txImage != nullptr && _rxImage != nullptr) return true;
    if (_txImage == nullptr) {
      _txImage = static_cast<uint8_t*>(allocPreferPsram(kSyncMaxStoreBytes));
      if (_txImage != nullptr) memset(_txImage, 0, kSyncMaxStoreBytes);
    }
    if (_rxImage == nullptr) {
      _rxImage = static_cast<uint8_t*>(allocPreferPsram(kSyncMaxStoreBytes));
      if (_rxImage != nullptr) memset(_rxImage, 0, kSyncMaxStoreBytes);
    }
    if (_txImage == nullptr || _rxImage == nullptr) {
      Serial.println("[SYNC] Image buffer allocation failed");
      return false;
    }
    return true;
  }

  bool begin(const char* deviceName) {
    if (!ensureImageBuffers()) {
      Serial.println("[SYNC] Mirror image copy is disabled until buffers allocate");
    }
    strncpy(_localName, deviceName, sizeof(_localName) - 1);
    _localName[sizeof(_localName) - 1] = '\0';
    WiFi.macAddress(_localMac);

    Serial.printf("[SYNC] Local MAC: %02X:%02X:%02X:%02X:%02X:%02X\n",
      _localMac[0], _localMac[1], _localMac[2],
      _localMac[3], _localMac[4], _localMac[5]);
    Serial.printf("[SYNC] Device name: %s\n", _localName);

    if (esp_now_init() != ESP_OK) {
      Serial.println("[SYNC] ESP-NOW init failed");
      return false;
    }

    _instance = this;
    esp_now_register_send_cb(onSendStatic);
    esp_now_register_recv_cb(onRecvStatic);

    esp_now_peer_info_t broadcastPeer;
    memset(&broadcastPeer, 0, sizeof(broadcastPeer));
    memset(broadcastPeer.peer_addr, 0xFF, 6);
    broadcastPeer.channel = 0;
    broadcastPeer.encrypt = false;
    if (esp_now_add_peer(&broadcastPeer) != ESP_OK) {
      Serial.println("[SYNC] Failed to add broadcast peer");
    }

    loadPersisted();
    if (syncKeyIsZero(_groupKey)) freshGroupKey();
    else if (hasPairedSlot()) _keyLocked = true;
    _roleWasLeader = leaderUnlocked();
    if (_show.stateSeq > 0) {
      _authoritative = true;
      enqueueShowApply(_show);
    }
    Serial.printf("[SYNC] ESP-NOW initialized, peers=%d seq=%lu role=%s\n",
      _peerCount, (unsigned long)_show.stateSeq, roleName());
    return true;
  }

  void loop() {
    if (_persistRequested) {
      _persistRequested = false;
      if (!savePersisted()) _persistRequested = true;
    }

    drainOut();
    drainApply();
    applyPendingContentAck();
    drainContentApply();
    pumpContentTx();

    // Clear after the queue drains, so a clock packet queued while this poi
    // was still the follower cannot land on the Teensy after it becomes leader.
    bool leader = isLeader();
    if (leader && !_roleWasLeader) {
      _timeOffset = 0;
      if (_onSyncTime) _onSyncTime(0);
    }
    _roleWasLeader = leader;

    unsigned long now = millis();
    if (_windowArmed && !pairingWindowIsOpen(now, _windowDeadline, true)) {
      _windowArmed = false;
    }
    if (now - _lastHeartbeat >= kSyncHeartbeatMs) {
      _lastHeartbeat = now;
      sendHeartbeat();
      checkPeerTimeouts();
    }

    if (_syncMode == SYNC_MIRROR && leader && hasOnlinePeer() &&
        (_timeSyncSoon || now - _lastTimeSync >= kSyncTimePeriodMs)) {
      _timeSyncSoon = false;
      _lastTimeSync = now;
      sendTimePing();
      sendTimeSync();
      // Refresh the leader Teensy latch too. A Teensy reboot clears its
      // offset, and the leader clock is this ESP32's millis().
      if (_onSyncTime) _onSyncTime(_timeOffset);
    }
  }

  void setSyncMode(SyncMode mode) {
    HeartbeatPayload hb;
    SyncShowState applied;
    bool sendHb = false;
    bool applyLocal = false;
    bool clearClockNow = false;
    portENTER_CRITICAL(&_mux);
    _syncMode = mode;
    if (mode != SYNC_MIRROR) {
      _timeOffset = 0;
      clearClockNow = true;
      // Storage copies keep running. Only the mirrored show sequence stops.
      _txNeedSeq = false;
      _catchUpContent = false;
      if (_txKind == kSyncContentKindSequence) {
        _txPhase = TX_IDLE;
        _txRestart = false;
      }
    } else if (leaderUnlocked()) {
      _catchUpContent = true;
    }
    if (mode == SYNC_MIRROR && leaderUnlocked()) {
      if (_show.stateSeq != 0xFFFFFFFFu) _show.stateSeq++;
      applied = _show;
      applyLocal = true;
      sendHb = hasPairedSlot();
      if (sendHb) fillHeartbeat(&hb, true);
    } else {
      _lastAppliedSeq = 0;
    }
    portEXIT_CRITICAL(&_mux);
    Serial.printf("[SYNC] Sync mode: %s\n", mode == SYNC_MIRROR ? "MIRROR" : "INDEPENDENT");
    if (clearClockNow && _onSyncTime) _onSyncTime(0);
    if (applyLocal) enqueueShowApply(applied);
    if (sendHb) {
      uint8_t broadcastAddr[6];
      memset(broadcastAddr, 0xFF, 6);
      sendMessage(broadcastAddr, MSG_HEARTBEAT, (uint8_t*)&hb, sizeof(hb));
    }
    savePersisted();
  }

  SyncMode getSyncMode() const { return _syncMode; }

  void startPairing() {
    unsigned long now = millis();
    _windowArmed = true;
    _windowDeadline = now + kSyncPairingWindowMs;
    Serial.println("[SYNC] Pairing window open (30 s)");

    PairPayload payload;
    uint8_t broadcastAddr[6];
    memset(broadcastAddr, 0xFF, 6);
    fillPairPayload(&payload, 0);
    sendMessage(broadcastAddr, MSG_PAIR_REQUEST, (uint8_t*)&payload, sizeof(payload));
  }

  void unpairAll() {
    uint8_t macs[MAX_SYNC_PEERS][6];
    int n = 0;
    portENTER_CRITICAL(&_mux);
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state == PEER_PAIRED) {
        memcpy(macs[n], _peers[i].mac, 6);
        n++;
      }
    }
    portEXIT_CRITICAL(&_mux);
    for (int i = 0; i < n; i++) sendMessage(macs[i], MSG_UNPAIR, nullptr, 0);
    portENTER_CRITICAL(&_mux);
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state == PEER_PAIRED) {
        rememberRetiredLocked(_peers[i].mac, _peers[i].recvCounter);
      }
    }
    _peerCount = 0;
    memset(_peers, 0, sizeof(_peers));
    _lastAppliedSeq = 0;
    _txPhase = TX_IDLE;
    _txNeedImage = false;
    _txNeedSeq = false;
    _catchUpContent = false;
    _txRestart = false;
    portEXIT_CRITICAL(&_mux);
    for (int i = 0; i < n; i++) esp_now_del_peer(macs[i]);
    clearClock();
    freshGroupKey();
    savePersisted();
    Serial.println("[SYNC] All peers unpaired");
  }

  void unpairPeer(int index) {
    uint8_t mac[6];
    bool wasPaired = false;
    portENTER_CRITICAL(&_mux);
    if (index < 0 || index >= _peerCount) {
      portEXIT_CRITICAL(&_mux);
      return;
    }
    memcpy(mac, _peers[index].mac, 6);
    wasPaired = _peers[index].state == PEER_PAIRED;
    portEXIT_CRITICAL(&_mux);
    if (wasPaired) sendMessage(mac, MSG_UNPAIR, nullptr, 0);
    portENTER_CRITICAL(&_mux);
    int idx = findPeer(mac);
    if (idx >= 0) retirePeerLocked(idx);
    if (_txPhase != TX_IDLE) _txRestart = true;
    portEXIT_CRITICAL(&_mux);
    if (wasPaired) esp_now_del_peer(mac);
    if (!hasPairedSlot()) {
      clearClock();
      freshGroupKey();
    }
    savePersisted();
    Serial.printf("[SYNC] Peer %d unpaired\n", index);
  }

  void broadcastModeChange(uint8_t mode, uint8_t index) {
    editLocalShow([mode, index](SyncShowState& show) {
      show.mode = mode;
      show.index = index;
    });
  }

  void broadcastPattern(uint8_t idx, uint8_t type,
                        uint8_t r1, uint8_t g1, uint8_t b1,
                        uint8_t r2, uint8_t g2, uint8_t b2,
                        uint8_t speed) {
    editLocalShow([idx, type, r1, g1, b1, r2, g2, b2, speed](SyncShowState& show) {
      show.mode = 2;
      show.index = idx;
      show.patternIndex = idx;
      show.patternType = type;
      show.r1 = r1;
      show.g1 = g1;
      show.b1 = b1;
      show.r2 = r2;
      show.g2 = g2;
      show.b2 = b2;
      show.speed = speed;
      show.hasPattern = 1;
    });
  }

  void broadcastBankCue(const uint8_t* payload, uint8_t len) {
    if (payload == nullptr || len == 0 || len > 42) return;
    if (_syncMode == SYNC_INDEPENDENT) return;
    broadcastToPeers(MSG_BANK_CUE, payload, len);
  }

  void broadcastBrightness(uint8_t brightness) {
    uint8_t clamped = clampBrightness(brightness);
    editLocalShow([clamped](SyncShowState& show) {
      show.brightness = clamped;
    });
  }

  void broadcastFrameRate(uint16_t fps) {
    editLocalShow([fps](SyncShowState& show) {
      show.fps = fps;
    });
  }

  void sendPeerModeChange(int peerIndex, uint8_t mode, uint8_t index) {
    if (!pairedIndex(peerIndex)) return;
    ModePayload payload = { mode, index };
    sendMessage(_peers[peerIndex].mac, MSG_SET_MODE, (uint8_t*)&payload, sizeof(payload));
  }

  void sendPeerPattern(int peerIndex, uint8_t idx, uint8_t type,
                       uint8_t r1, uint8_t g1, uint8_t b1,
                       uint8_t r2, uint8_t g2, uint8_t b2,
                       uint8_t speed) {
    if (!pairedIndex(peerIndex)) return;
    PatternPayload payload = { idx, type, r1, g1, b1, r2, g2, b2, speed };
    sendMessage(_peers[peerIndex].mac, MSG_SET_PATTERN, (uint8_t*)&payload, sizeof(payload));
  }

  void sendPeerBrightness(int peerIndex, uint8_t brightness) {
    if (!pairedIndex(peerIndex)) return;
    BrightnessPayload payload = { clampBrightness(brightness) };
    sendMessage(_peers[peerIndex].mac, MSG_SET_BRIGHTNESS, (uint8_t*)&payload, sizeof(payload));
  }

  void sendPeerFrameRate(int peerIndex, uint16_t fps) {
    if (!pairedIndex(peerIndex)) return;
    FrameRatePayload payload = { fps };
    sendMessage(_peers[peerIndex].mac, MSG_SET_FRAMERATE, (uint8_t*)&payload, sizeof(payload));
  }

  void onModeChange(SyncModeChangeCallback cb) { _onModeChange = cb; }
  void onPattern(SyncPatternCallback cb) { _onPattern = cb; }
  void onBrightness(SyncBrightnessCallback cb) { _onBrightness = cb; }
  void onFrameRate(SyncFrameRateCallback cb) { _onFrameRate = cb; }
  void onSyncTime(SyncTimeCallback cb) { _onSyncTime = cb; }
  void onPeerUpdate(SyncPeerUpdateCallback cb) { _onPeerUpdate = cb; }
  void onImage(SyncImageCallback cb) { _onImage = cb; }
  void onSequence(SyncSequenceCallback cb) { _onSequence = cb; }
  void onBankCue(SyncBankCueCallback cb) { _onBankCue = cb; }
  void onFile(SyncFileCallback cb) { _onFile = cb; }
  void onStoreOp(SyncStoreOpCallback cb) { _onStoreOp = cb; }

  void copyLocalMac(uint8_t out[6]) const {
    if (out) memcpy(out, _localMac, 6);
  }

  bool pairedPeerMac(uint8_t out[6], bool onlineOnly) const {
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state != PEER_PAIRED) continue;
      if (onlineOnly && !_peers[i].online) continue;
      if (out) memcpy(out, _peers[i].mac, 6);
      return true;
    }
    return false;
  }

  bool contentIdle() const { return _txPhase == TX_IDLE && !_txNeedImage && !_txNeedFile; }
  bool contentFailed() const { return _contentFailed; }
  uint8_t contentFailedKind() const { return _contentFailedKind; }
  void clearContentFailed() {
    _contentFailed = false;
    _contentFailedKind = 0;
  }

  bool sendStoreOp(const uint8_t* payload, uint8_t len) {
    uint8_t mac[6];
    if (!payload || len == 0 || len > kSyncMaxPayload) return false;
    if (!pairedPeerMac(mac, true)) return false;
    sendMessage(mac, MSG_STORE_OP, payload, len);
    return true;
  }

  // Cache the scaled RGB (row 0 is LED 0) and send it to every paired peer
  // under the same stem. Show is set only when this upload should also
  // change the follower picture, which mirror mode does.
  bool mirrorImage(uint8_t slot, uint16_t width, uint16_t height,
                   const uint8_t* rgb, uint32_t rgbLen,
                   const char* id, bool show) {
    if (!rgb || slot > 127 || !id || !syncContentIdOk(id, (uint8_t)strlen(id))) return false;
    if (width < 1 || height < 1 || width > kSyncImageMaxWidth ||
        height > kSyncImageMaxHeight) {
      return false;
    }
    uint32_t expect = (uint32_t)width * (uint32_t)height * 3u;
    if (rgbLen != expect || rgbLen > kSyncMaxImageBytes) return false;
    if (!ensureImageBuffers()) return false;
    if (_txPhase != TX_IDLE) return false;
    memcpy(_txImage, rgb, rgbLen);
    _txImageSlot = slot;
    _txImageWidth = width;
    _txImageHeight = height;
    _txImageLen = rgbLen;
    strncpy(_txImageId, id, sizeof(_txImageId) - 1);
    _txImageId[sizeof(_txImageId) - 1] = '\0';
    _txImageShow = show;
    _txImageValid = true;
    _imageCachePending = false;
    clearContentFailed();
    if (!hasPairedPeer()) return true;
    startContentTx(kSyncContentKindImage);
    return true;
  }

  bool publishFile(uint8_t kind, const char* name, const uint8_t* bytes, uint32_t len) {
    if (!bytes || !name || len == 0 || len > kSyncMaxStoreBytes) return false;
    if (!syncContentIdOk(name, (uint8_t)strlen(name))) return false;
    if (!ensureImageBuffers()) return false;
    if (_txPhase != TX_IDLE || _txNeedImage) return false;
    memcpy(_txImage, bytes, len);
    _txFileKind = kind;
    strncpy(_txFileName, name, sizeof(_txFileName) - 1);
    _txFileName[sizeof(_txFileName) - 1] = '\0';
    _txFileLen = len;
    _txFileValid = true;
    clearContentFailed();
    if (!hasPairedPeer()) return true;
    startContentTx(kSyncContentKindFile);
    return _txNeedFile || _txPhase != TX_IDLE || !hasPairedPeer();
  }

  bool mirrorSequence(const uint8_t* payload, uint8_t len) {
    if (!syncSequencePayloadValid(payload, len)) return false;
    _txPhase = TX_IDLE;
    memcpy(_txSeq, payload, len);
    _txSeqLen = len;
    _txSeqValid = true;
    _seqCachePending = false;
    if (_syncMode != SYNC_MIRROR || !hasPairedSlot()) return true;
    startContentTx(kSyncContentKindSequence);
    return true;
  }

  int getPeerCount() const { return _peerCount; }

  bool hasPairedPeer() const {
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state == PEER_PAIRED && _peers[i].online) return true;
    }
    return false;
  }

  const SyncPeer* getPeer(int index) const {
    if (index < 0 || index >= _peerCount) return nullptr;
    return &_peers[index];
  }

  int32_t getTimeOffset() const { return _timeOffset; }
  void setAutoPair(bool enabled) { _autoPairEnabled = enabled; }
  bool getAutoPair() const { return _autoPairEnabled; }
  const uint8_t* getLocalMac() const { return _localMac; }
  const char* getLocalName() const { return _localName; }

  void setLocalName(const char* name) {
    strncpy(_localName, name, sizeof(_localName) - 1);
    _localName[sizeof(_localName) - 1] = '\0';
  }

  // Kept so older callers still compile. The canonical show is updated by
  // the broadcast helpers and by an adopted leader heartbeat, not by this
  // periodic copy of the sketch defaults.
  void setLocalState(uint8_t mode, uint8_t index, uint8_t brightness, uint16_t fps) {
    (void)mode;
    (void)index;
    (void)brightness;
    (void)fps;
  }

  bool isLeader() const { return leaderUnlocked(); }

  const char* roleName() const {
    if (!hasPairedSlot()) return "solo";
    return leaderUnlocked() ? "leader" : "follower";
  }

  bool sendsClock() const {
    return _syncMode == SYNC_MIRROR && hasPairedSlot() && leaderUnlocked();
  }

  uint32_t getStateSeq() const { return _show.stateSeq; }
  uint32_t getLastAppliedSeq() const { return _lastAppliedSeq; }
  const SyncShowState& getShow() const { return _show; }

  bool pairingWindowOpen() const {
    return pairingWindowIsOpen(millis(), _windowDeadline, _windowArmed);
  }

  uint32_t pairingWindowRemainingMs() const {
    return ::pairingWindowRemainingMs(millis(), _windowDeadline, _windowArmed);
  }

private:
  static ESPNowSync* _instance;

  enum ApplyKind : uint8_t {
    APPLY_MODE = 1,
    APPLY_PATTERN = 2,
    APPLY_BRIGHTNESS = 3,
    APPLY_FRAMERATE = 4,
    APPLY_TIME = 5,
    APPLY_SHOW = 6,
    APPLY_BANK_CUE = 7
  };

  enum ContentTxPhase : uint8_t {
    TX_IDLE = 0,
    TX_BEGIN = 1,
    TX_CHUNKS = 2,
    TX_WAIT_ACK = 3
  };

  struct ApplyEvent {
    ApplyKind kind;
    SyncShowState show;
    int32_t timeOffset;
    uint8_t bankLen;
    uint8_t bankPayload[42];
  };

  struct OutPacket {
    uint8_t mac[6];
    uint8_t type;
    uint8_t len;
    uint8_t data[64];
    bool broadcast;
  };

  SyncPeer _peers[MAX_SYNC_PEERS];
  int _peerCount;
  SyncRetiredRecord _retired[MAX_SYNC_PEERS];
  int _retiredCount = 0;
  SyncMode _syncMode;
  uint8_t _seq;
  unsigned long _lastHeartbeat;
  unsigned long _lastTimeSync;
  uint8_t _localMac[6];
  char _localName[32];
  int32_t _timeOffset;
  bool _autoPairEnabled;
  SyncShowState _show;
  uint8_t _groupKey[kSyncAuthKeyLen];
  uint8_t _keyOwner[6];
  bool _keyLocked = false;
  uint32_t _sendCounter = 0;
  uint32_t _nextEditId = 1;
  uint32_t _lastAppliedSeq = 0;
  bool _authoritative = false;
  bool _windowArmed = false;
  uint32_t _windowDeadline = 0;
  bool _roleWasLeader = false;
  bool _timeSyncSoon = false;
  bool _persistRequested = false;
  SyncRttAverage _rtt;
  portMUX_TYPE _mux;

  ApplyEvent _applyQ[8];
  int _applyHead = 0;
  int _applyCount = 0;
  OutPacket _outQ[12];
  int _outHead = 0;
  int _outCount = 0;

  SyncModeChangeCallback _onModeChange;
  SyncPatternCallback _onPattern;
  SyncBrightnessCallback _onBrightness;
  SyncFrameRateCallback _onFrameRate;
  SyncTimeCallback _onSyncTime;
  SyncPeerUpdateCallback _onPeerUpdate;
  SyncImageCallback _onImage;
  SyncSequenceCallback _onSequence;
  SyncBankCueCallback _onBankCue;
  SyncFileCallback _onFile;
  SyncStoreOpCallback _onStoreOp;

  uint8_t* _txImage;
  uint8_t* _rxImage;
  uint8_t _txSeq[kSyncMaxSeqBytes];
  uint8_t _rxSeq[kSyncMaxSeqBytes];
  uint8_t _txImageSlot = 0;
  uint16_t _txImageWidth = 0;
  uint16_t _txImageHeight = 0;
  uint32_t _txImageLen = 0;
  char _txImageId[32] = {0};
  bool _txImageShow = false;
  uint8_t _txFileKind = 0;
  char _txFileName[32] = {0};
  uint32_t _txFileLen = 0;
  bool _txFileValid = false;
  bool _txNeedFile = false;
  bool _contentFailed = false;
  uint8_t _contentFailedKind = 0;
  volatile bool _fileReady = false;
  volatile bool _fileApplied = false;
  uint8_t _txSeqLen = 0;
  bool _txImageValid = false;
  bool _txSeqValid = false;
  uint8_t _rxSeqLen = 0;
  uint16_t _nextTransferId = 1;
  ContentTxPhase _txPhase = TX_IDLE;
  uint8_t _txKind = 0;
  uint8_t _txPeerCursor = 0;
  uint8_t _txMac[6];
  SyncContentBegin _txBegin;
  uint8_t _txAcked[kSyncContentBitmapBytes];
  uint8_t _txRetries = 0;
  uint16_t _txChunkCursor = 0;
  unsigned long _txLastSend = 0;
  bool _txNeedImage = false;
  bool _txNeedSeq = false;
  bool _catchUpContent = false;
  SyncContentRx _rx;
  uint8_t _rxMac[6];
  volatile bool _imageReady = false;
  volatile bool _seqReady = false;
  volatile bool _imageApplied = false;
  volatile bool _seqApplied = false;
  volatile bool _imageCachePending = false;
  volatile bool _seqCachePending = false;
  volatile bool _txRestart = false;
  bool _pendingAckValid = false;
  uint8_t _pendingAckMac[6];
  uint16_t _pendingAckTransferId = 0;
  uint8_t _pendingAckBitmap[kSyncContentBitmapBytes];
  SyncAuthMatch _rxAuthMatch = SYNC_AUTH_NONE;

  bool leaderUnlocked() const {
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state != PEER_PAIRED) continue;
      if (syncMacCompare(_peers[i].mac, _localMac) < 0) return false;
    }
    return true;
  }

  bool senderIsLeaderUnlocked(const uint8_t* sender) const {
    uint8_t macs[MAX_SYNC_PEERS * 6];
    uint8_t paired[MAX_SYNC_PEERS];
    for (int i = 0; i < _peerCount; i++) {
      memcpy(macs + (i * 6), _peers[i].mac, 6);
      paired[i] = _peers[i].state == PEER_PAIRED ? 1 : 0;
    }
    return syncSenderIsClockLeader(sender, _localMac, macs, paired, _peerCount);
  }

  bool hasPairedSlot() const {
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state == PEER_PAIRED) return true;
    }
    return false;
  }

  bool hasOnlinePeer() const { return hasPairedPeer(); }

  bool pairedIndex(int index) const {
    return index >= 0 && index < _peerCount && _peers[index].state == PEER_PAIRED;
  }

  void clearClock() {
    _timeOffset = 0;
    if (_onSyncTime) _onSyncTime(0);
  }

  void freshGroupKey() {
    uint8_t key[kSyncAuthKeyLen];
    do {
      for (int i = 0; i < 4; i++) {
        uint32_t word = esp_random();
        memcpy(key + (i * 4), &word, 4);
      }
    } while (syncKeyIsZero(key));
    portENTER_CRITICAL(&_mux);
    memcpy(_groupKey, key, kSyncAuthKeyLen);
    memcpy(_keyOwner, _localMac, 6);
    _keyLocked = false;
    // Keep the send counter. Zeroing it made a later pair with a poi that
    // still had this MAC stall, and catching up from the cleartext pair
    // frame let a spoof jump the counter until the real peer rejected us.
    _persistRequested = true;
    portEXIT_CRITICAL(&_mux);
  }

  void fillPairPayload(PairPayload* payload, uint8_t accepted) {
    memset(payload, 0, sizeof(*payload));
    portENTER_CRITICAL(&_mux);
    memcpy(payload->mac, _localMac, 6);
    syncCopyName(payload->name, (int)sizeof(payload->name), _localName);
    memcpy(payload->groupKey, _groupKey, kSyncAuthKeyLen);
    memcpy(payload->keyOwner, _keyOwner, 6);
    payload->keyLocked = _keyLocked ? 1 : 0;
    portEXIT_CRITICAL(&_mux);
    payload->accepted = accepted;
  }

  void adoptAdvertisedKey(bool already, const PairPayload& incoming) {
    portENTER_CRITICAL(&_mux);
    if (already && _keyLocked) {
      portEXIT_CRITICAL(&_mux);
      return;
    }
    uint8_t chosen[kSyncAuthKeyLen];
    uint8_t owner[6];
    syncChooseGroupKey(_keyLocked, _keyOwner, _groupKey, incoming.keyLocked != 0,
                       incoming.keyOwner, incoming.groupKey, chosen, owner);
    memcpy(_groupKey, chosen, kSyncAuthKeyLen);
    memcpy(_keyOwner, owner, 6);
    if (hasPairedSlot() && !syncKeyIsZero(_groupKey)) _keyLocked = true;
    _persistRequested = true;
    portEXIT_CRITICAL(&_mux);
  }

  void fillHeartbeat(HeartbeatPayload* payload, bool authoritative) {
    memset(payload, 0, sizeof(*payload));
    payload->version = kSyncHeartbeatVersion;
    payload->flags = authoritative ? kSyncHeartbeatFlagAuthoritative : 0;
    payload->mode = _show.mode;
    payload->index = _show.index;
    payload->brightness = clampBrightness(_show.brightness);
    payload->fps = _show.fps;
    payload->stateSeq = _show.stateSeq;
    payload->patternIndex = _show.patternIndex;
    payload->patternType = _show.patternType;
    payload->r1 = _show.r1;
    payload->g1 = _show.g1;
    payload->b1 = _show.b1;
    payload->r2 = _show.r2;
    payload->g2 = _show.g2;
    payload->b2 = _show.b2;
    payload->speed = _show.speed;
    payload->hasPattern = _show.hasPattern ? 1 : 0;
    payload->syncMode = (uint8_t)_syncMode;
    payload->uptimeMs = millis();
    syncCopyName(payload->name, (int)sizeof(payload->name), _localName);
  }

  void showFromHeartbeat(const HeartbeatPayload* hb, SyncShowState* show) {
    memset(show, 0, sizeof(*show));
    show->mode = hb->mode;
    show->index = hb->index;
    show->brightness = clampBrightness(hb->brightness);
    show->fps = hb->fps;
    show->stateSeq = hb->stateSeq;
    show->patternIndex = hb->patternIndex;
    show->patternType = hb->patternType;
    show->r1 = hb->r1;
    show->g1 = hb->g1;
    show->b1 = hb->b1;
    show->r2 = hb->r2;
    show->g2 = hb->g2;
    show->b2 = hb->b2;
    show->speed = hb->speed;
    show->hasPattern = hb->hasPattern ? 1 : 0;
  }

  // The mutator runs while the show lock is held. It may only write the show.
  // Independent mode leaves the canonical show alone, so returning to mirror
  // does not propose those edits as if they were the mirrored show.
  template <typename Mutator>
  void editLocalShow(Mutator mutate) {
    if (_syncMode != SYNC_MIRROR) return;
    HeartbeatPayload hb;
    ShowProposePayload proposePayload;
    bool sendHb = false;
    bool propose = false;
    uint8_t macs[MAX_SYNC_PEERS][6];
    int macCount = 0;
    portENTER_CRITICAL(&_mux);
    mutate(_show);
    syncClampShowBrightness(&_show);
    _authoritative = true;
    if (leaderUnlocked()) {
      if (_show.stateSeq != 0xFFFFFFFFu) _show.stateSeq++;
      sendHb = _syncMode == SYNC_MIRROR && hasPairedSlot();
      if (sendHb) fillHeartbeat(&hb, true);
    } else {
      _nextEditId++;
      if (_nextEditId == 0) _nextEditId = 1;
      propose = _syncMode == SYNC_MIRROR && hasPairedSlot();
      if (propose) {
        fillPropose(&proposePayload, _nextEditId);
        macCount = copyPairedMacs(macs);
      }
    }
    portEXIT_CRITICAL(&_mux);
    savePersisted();
    if (sendHb) {
      uint8_t broadcastAddr[6];
      memset(broadcastAddr, 0xFF, 6);
      sendMessage(broadcastAddr, MSG_HEARTBEAT, (uint8_t*)&hb, sizeof(hb));
    } else if (propose) {
      for (int i = 0; i < macCount; i++) {
        enqueueOut(macs[i], MSG_SHOW_PROPOSE, (uint8_t*)&proposePayload, sizeof(proposePayload), false);
      }
    }
  }

  void fillPropose(ShowProposePayload* payload, uint32_t editId) {
    memset(payload, 0, sizeof(*payload));
    payload->editId = editId;
    payload->mode = _show.mode;
    payload->index = _show.index;
    payload->brightness = _show.brightness;
    payload->fps = _show.fps;
    payload->patternIndex = _show.patternIndex;
    payload->patternType = _show.patternType;
    payload->r1 = _show.r1;
    payload->g1 = _show.g1;
    payload->b1 = _show.b1;
    payload->r2 = _show.r2;
    payload->g2 = _show.g2;
    payload->b2 = _show.b2;
    payload->speed = _show.speed;
    payload->hasPattern = _show.hasPattern ? 1 : 0;
  }

  int copyPairedMacs(uint8_t macs[MAX_SYNC_PEERS][6]) {
    int n = 0;
    for (int i = 0; i < _peerCount && n < MAX_SYNC_PEERS; i++) {
      if (_peers[i].state != PEER_PAIRED) continue;
      memcpy(macs[n], _peers[i].mac, 6);
      n++;
    }
    return n;
  }

  void sendPropose(uint32_t editId) {
    ShowProposePayload payload;
    uint8_t macs[MAX_SYNC_PEERS][6];
    int macCount = 0;
    portENTER_CRITICAL(&_mux);
    fillPropose(&payload, editId);
    macCount = copyPairedMacs(macs);
    portEXIT_CRITICAL(&_mux);
    for (int i = 0; i < macCount; i++) {
      enqueueOut(macs[i], MSG_SHOW_PROPOSE, (uint8_t*)&payload, sizeof(payload), false);
    }
  }

  // peerIdx < 0 is a direct SET from a peer. A propose passes the peer slot
  // and its edit id, and a repeat of that id is ignored so it cannot revert
  // a newer local edit.
  template <typename Patch>
  void leaderPatch(Patch patch, int peerIdx, uint32_t editId) {
    HeartbeatPayload payload;
    SyncShowState applied;
    bool applyLocal = false;
    bool share = false;
    portENTER_CRITICAL(&_mux);
    if (_syncMode != SYNC_MIRROR || !leaderUnlocked()) {
      portEXIT_CRITICAL(&_mux);
      return;
    }
    if (peerIdx >= 0) {
      if (peerIdx >= _peerCount || !leaderAdoptsFollowerEdit(editId, _peers[peerIdx].lastEditId)) {
        portEXIT_CRITICAL(&_mux);
        return;
      }
      _peers[peerIdx].lastEditId = editId;
    }
    SyncShowState next = _show;
    patch(next);
    next.brightness = clampBrightness(next.brightness);
    next.stateSeq = _show.stateSeq;
    bool contentChanged = !syncShowContentEqual(next, _show);
    if (contentChanged) {
      _show = next;
      applied = _show;
      applyLocal = true;
    }
    if (contentChanged || peerIdx >= 0) {
      if (_show.stateSeq != 0xFFFFFFFFu) _show.stateSeq++;
      _persistRequested = true;
      fillHeartbeat(&payload, true);
      share = true;
    }
    portEXIT_CRITICAL(&_mux);
    if (applyLocal) enqueueShowApply(applied);
    if (share) {
      uint8_t broadcastAddr[6];
      memset(broadcastAddr, 0xFF, 6);
      enqueueOut(broadcastAddr, MSG_HEARTBEAT, (uint8_t*)&payload, sizeof(payload), true);
    }
  }

  void sendMessage(const uint8_t* mac, uint8_t msgType, const uint8_t* payload, uint8_t payloadLen) {
    bool auth = syncMessageNeedsAuth(msgType);
    uint8_t key[kSyncAuthKeyLen];
    uint8_t senderMac[6];
    uint32_t counter = 0;
    uint8_t seq = 0;
    portENTER_CRITICAL(&_mux);
    memcpy(senderMac, _localMac, 6);
    if (auth) {
      if (syncKeyIsZero(_groupKey)) {
        portEXIT_CRITICAL(&_mux);
        Serial.printf("[SYNC] Dropped send 0x%02X (no group key)\n", msgType);
        return;
      }
      _sendCounter++;
      if (_sendCounter == 0) _sendCounter = 1;
      counter = _sendCounter;
      if ((counter & 0xFFu) == 0) _persistRequested = true;
      memcpy(key, _groupKey, kSyncAuthKeyLen);
    }
    seq = _seq++;
    portEXIT_CRITICAL(&_mux);

    uint8_t buf[250];
    buf[0] = SYNC_MAGIC_0;
    buf[1] = SYNC_MAGIC_1;
    buf[2] = msgType;
    buf[3] = seq;
    int n = payloadLen;
    if (n < 0) n = 0;
    int header = 4;
    if (auth) {
      syncPersistWriteU32(buf + 4, counter);
      header = 8;
    }
    int maxPayload = 250 - header - (auth ? kSyncAuthTagLen : 0);
    if (n > maxPayload) n = maxPayload;
    if (payload && n > 0) memcpy(buf + header, payload, (size_t)n);
    int frameLen = header + n;
    if (auth) {
      uint8_t tag[kSyncAuthTagLen];
      syncAuthTagForSender(key, senderMac, mac, buf, (size_t)frameLen, tag);
      memcpy(buf + frameLen, tag, kSyncAuthTagLen);
      frameLen += kSyncAuthTagLen;
    }
    esp_err_t result = esp_now_send(mac, buf, (size_t)frameLen);
    if (result != ESP_OK) {
      Serial.printf("[SYNC] Send failed (type 0x%02X): %d\n", msgType, result);
    }
  }

  void broadcastToPeers(uint8_t msgType, const uint8_t* payload, uint8_t payloadLen) {
    uint8_t macs[MAX_SYNC_PEERS][6];
    int n = 0;
    portENTER_CRITICAL(&_mux);
    for (int i = 0; i < _peerCount && n < MAX_SYNC_PEERS; i++) {
      if (_peers[i].state == PEER_PAIRED && _peers[i].online) {
        memcpy(macs[n], _peers[i].mac, 6);
        n++;
      }
    }
    portEXIT_CRITICAL(&_mux);
    for (int i = 0; i < n; i++) sendMessage(macs[i], msgType, payload, payloadLen);
  }

  bool enqueueOut(const uint8_t* mac, uint8_t type, const uint8_t* payload, uint8_t len, bool broadcast) {
    if (len > sizeof(_outQ[0].data)) return false;
    portENTER_CRITICAL(&_mux);
    if (_outCount >= (int)(sizeof(_outQ) / sizeof(_outQ[0]))) {
      portEXIT_CRITICAL(&_mux);
      Serial.println("[SYNC] Outbound queue full");
      return false;
    }
    int idx = (_outHead + _outCount) % (int)(sizeof(_outQ) / sizeof(_outQ[0]));
    OutPacket* pkt = &_outQ[idx];
    memcpy(pkt->mac, mac, 6);
    pkt->type = type;
    pkt->len = len;
    pkt->broadcast = broadcast;
    if (len > 0 && payload) memcpy(pkt->data, payload, len);
    _outCount++;
    portEXIT_CRITICAL(&_mux);
    return true;
  }

  void drainOut() {
    for (;;) {
      OutPacket pkt;
      portENTER_CRITICAL(&_mux);
      if (_outCount == 0) {
        portEXIT_CRITICAL(&_mux);
        break;
      }
      pkt = _outQ[_outHead];
      _outHead = (_outHead + 1) % (int)(sizeof(_outQ) / sizeof(_outQ[0]));
      _outCount--;
      portEXIT_CRITICAL(&_mux);
      sendMessage(pkt.mac, pkt.type, pkt.data, pkt.len);
    }
  }

  bool enqueueApply(const ApplyEvent& ev) {
    portENTER_CRITICAL(&_mux);
    int cap = (int)(sizeof(_applyQ) / sizeof(_applyQ[0]));
    if (ev.kind == APPLY_SHOW || ev.kind == APPLY_TIME) {
      for (int n = 0; n < _applyCount; n++) {
        int idx = (_applyHead + n) % cap;
        if (_applyQ[idx].kind == ev.kind) {
          _applyQ[idx] = ev;
          portEXIT_CRITICAL(&_mux);
          return true;
        }
      }
    }
    if (_applyCount >= cap) {
      portEXIT_CRITICAL(&_mux);
      return false;
    }
    int idx = (_applyHead + _applyCount) % cap;
    _applyQ[idx] = ev;
    _applyCount++;
    portEXIT_CRITICAL(&_mux);
    return true;
  }

  bool enqueueShowApply(const SyncShowState& show) {
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_SHOW;
    ev.show = show;
    ev.show.brightness = clampBrightness(show.brightness);
    return enqueueApply(ev);
  }

  void drainApply() {
    for (;;) {
      ApplyEvent ev;
      portENTER_CRITICAL(&_mux);
      if (_applyCount == 0) {
        portEXIT_CRITICAL(&_mux);
        break;
      }
      ev = _applyQ[_applyHead];
      _applyHead = (_applyHead + 1) % (int)(sizeof(_applyQ) / sizeof(_applyQ[0]));
      _applyCount--;
      portEXIT_CRITICAL(&_mux);
      dispatchApply(ev);
    }
  }

  void dispatchApply(const ApplyEvent& ev) {
    switch (ev.kind) {
      case APPLY_MODE:
        if (_onModeChange) _onModeChange(ev.show.mode, ev.show.index);
        break;
      case APPLY_PATTERN:
        if (_onPattern) {
          _onPattern(ev.show.patternIndex, ev.show.patternType,
                     ev.show.r1, ev.show.g1, ev.show.b1,
                     ev.show.r2, ev.show.g2, ev.show.b2, ev.show.speed);
        }
        break;
      case APPLY_BRIGHTNESS:
        if (_onBrightness) _onBrightness(ev.show.brightness);
        break;
      case APPLY_FRAMERATE:
        if (_onFrameRate) _onFrameRate(ev.show.fps);
        break;
      case APPLY_TIME:
        if (ev.timeOffset != 0 && leaderUnlocked()) break;
        if (_onSyncTime) _onSyncTime(ev.timeOffset);
        break;
      case APPLY_SHOW:
        if (ev.show.hasPattern && _onPattern) {
          _onPattern(ev.show.patternIndex, ev.show.patternType,
                     ev.show.r1, ev.show.g1, ev.show.b1,
                     ev.show.r2, ev.show.g2, ev.show.b2, ev.show.speed);
        }
        if (_onModeChange) _onModeChange(ev.show.mode, ev.show.index);
        if (_onBrightness) _onBrightness(ev.show.brightness);
        if (_onFrameRate && ev.show.fps > 0) _onFrameRate(ev.show.fps);
        break;
      case APPLY_BANK_CUE:
        if (_onBankCue) _onBankCue(ev.bankPayload, ev.bankLen);
        break;
      default:
        break;
    }
  }

  void sendHeartbeat() {
    HeartbeatPayload payload;
    portENTER_CRITICAL(&_mux);
    bool authoritative = _syncMode == SYNC_MIRROR && _show.stateSeq > 0 &&
                         hasPairedSlot() && leaderUnlocked();
    fillHeartbeat(&payload, authoritative);
    portEXIT_CRITICAL(&_mux);
    uint8_t broadcastAddr[6];
    memset(broadcastAddr, 0xFF, 6);
    sendMessage(broadcastAddr, MSG_HEARTBEAT, (uint8_t*)&payload, sizeof(payload));
  }

  void sendTimePing() {
    TimePingPayload payload;
    payload.token = millis();
    broadcastToPeers(MSG_TIME_PING, (uint8_t*)&payload, sizeof(payload));
  }

  void sendTimeSync() {
    SyncTimePayload payload;
    payload.masterMillis = millis();
    payload.rttHalfMs = rttAverageHalfMs(&_rtt);
    broadcastToPeers(MSG_SYNC_TIME, (uint8_t*)&payload, sizeof(payload));
  }

  void checkPeerTimeouts() {
    unsigned long now = millis();
    uint8_t dropMacs[MAX_SYNC_PEERS][6];
    int dropCount = 0;
    SyncPeer updates[MAX_SYNC_PEERS];
    int updateCount = 0;
    portENTER_CRITICAL(&_mux);
    for (int i = 0; i < _peerCount; i++) {
      if (_peers[i].state == PEER_PAIRED) {
        bool wasOnline = _peers[i].online;
        bool heard = _peers[i].lastSeen != 0 &&
                     (now - _peers[i].lastSeen < kSyncPeerTimeoutMs);
        _peers[i].online = heard;
        if (wasOnline && !_peers[i].online) {
          updates[updateCount++] = _peers[i];
        }
      }
      if (_peers[i].state == PEER_PAIR_SENT && now - _peers[i].lastSeen > kSyncPairingWindowMs) {
        memcpy(dropMacs[dropCount], _peers[i].mac, 6);
        dropCount++;
        for (int j = i; j < _peerCount - 1; j++) _peers[j] = _peers[j + 1];
        _peerCount--;
        memset(&_peers[_peerCount], 0, sizeof(SyncPeer));
        i--;
      }
    }
    portEXIT_CRITICAL(&_mux);
    for (int i = 0; i < dropCount; i++) esp_now_del_peer(dropMacs[i]);
    for (int i = 0; i < updateCount; i++) {
      Serial.printf("[SYNC] Peer '%s' went offline\n", updates[i].name);
    }
    for (int i = 0; i < updateCount; i++) {
      if (_onPeerUpdate) _onPeerUpdate(&updates[i]);
    }
  }

  int findPeer(const uint8_t* mac) const {
    for (int i = 0; i < _peerCount; i++) {
      if (memcmp(_peers[i].mac, mac, 6) == 0) return i;
    }
    return -1;
  }

  int addPeerSlot(const uint8_t* mac) {
    int idx = findPeer(mac);
    if (idx >= 0) {
      _peers[idx].recvCounter = syncRecvCounterForRejoin(
          _peers[idx].recvCounter, retiredCounterLocked(mac));
      _retiredCount = syncRetiredForget(_retired, _retiredCount, mac);
      return idx;
    }
    if (_peerCount >= MAX_SYNC_PEERS) return -1;
    idx = _peerCount++;
    memset(&_peers[idx], 0, sizeof(SyncPeer));
    memcpy(_peers[idx].mac, mac, 6);
    _peers[idx].recvCounter = retiredCounterLocked(mac);
    _retiredCount = syncRetiredForget(_retired, _retiredCount, mac);
    return idx;
  }

  uint32_t retiredCounterLocked(const uint8_t* mac) const {
    for (int i = 0; i < _retiredCount; i++) {
      if (memcmp(_retired[i].mac, mac, 6) == 0) return _retired[i].counter;
    }
    return 0;
  }

  void rememberRetiredLocked(const uint8_t* mac, uint32_t counter) {
    for (int i = 0; i < _retiredCount; i++) {
      if (memcmp(_retired[i].mac, mac, 6) != 0) continue;
      _retired[i].counter = syncRecvCounterForRejoin(_retired[i].counter, counter);
      return;
    }
    if (_retiredCount >= MAX_SYNC_PEERS) {
      for (int i = 0; i < _retiredCount - 1; i++) _retired[i] = _retired[i + 1];
      _retiredCount--;
    }
    memcpy(_retired[_retiredCount].mac, mac, 6);
    _retired[_retiredCount].counter = counter;
    _retiredCount++;
  }

  // Caller holds _mux. Keep this MAC's receive counter even when it was the
  // last peer. A missed unpair leaves the other poi on the old key, and the
  // next pair adopts that key. Clearing the counter would make a captured
  // frame new again.
  void retirePeerLocked(int idx) {
    uint8_t mac[6];
    uint32_t counter = _peers[idx].recvCounter;
    memcpy(mac, _peers[idx].mac, 6);
    for (int i = idx; i < _peerCount - 1; i++) _peers[i] = _peers[i + 1];
    _peerCount--;
    memset(&_peers[_peerCount], 0, sizeof(SyncPeer));
    _lastAppliedSeq = 0;
    rememberRetiredLocked(mac, counter);
    if (_txPhase != TX_IDLE) _txRestart = true;
  }

  void registerESPNowPeer(const uint8_t* mac) {
    if (esp_now_is_peer_exist(mac)) return;
    esp_now_peer_info_t peerInfo;
    memset(&peerInfo, 0, sizeof(peerInfo));
    memcpy(peerInfo.peer_addr, mac, 6);
    peerInfo.channel = 0;
    peerInfo.encrypt = false;
    if (esp_now_add_peer(&peerInfo) != ESP_OK) {
      Serial.println("[SYNC] Failed to register ESP-NOW peer");
    }
  }

  void handleMessage(const uint8_t* mac, const uint8_t* data, int len) {
    if (len < 4) return;
    if (data[0] != SYNC_MAGIC_0 || data[1] != SYNC_MAGIC_1) return;
    if (memcmp(mac, _localMac, 6) == 0) return;

    uint8_t msgType = data[2];
    const uint8_t* payload = data + 4;
    int payloadLen = len - 4;
    _rxAuthMatch = SYNC_AUTH_NONE;
    if (syncMessageNeedsAuth(msgType)) {
      if (len < 8 + kSyncAuthTagLen) return;
      uint8_t key[kSyncAuthKeyLen];
      uint8_t localMac[6];
      portENTER_CRITICAL(&_mux);
      memcpy(key, _groupKey, kSyncAuthKeyLen);
      memcpy(localMac, _localMac, 6);
      portEXIT_CRITICAL(&_mux);
      if (syncKeyIsZero(key)) return;
      size_t frameLen = (size_t)(len - kSyncAuthTagLen);
      _rxAuthMatch = syncAuthMatchDest(key, mac, localMac, data, frameLen,
                                       data + frameLen);
      if (_rxAuthMatch == SYNC_AUTH_NONE) {
        Serial.println("[SYNC] Rejected packet (bad tag)");
        return;
      }
      uint32_t counter = syncPersistReadU32(data + 4);
      // Re-find under the lock. unpairPeer runs on loop() and can shift the
      // table between the WiFi callback's lookup and this write.
      bool paired = false;
      bool newer = false;
      portENTER_CRITICAL(&_mux);
      int idx = findPeer(mac);
      if (idx >= 0 && _peers[idx].state == PEER_PAIRED) {
        paired = true;
        newer = syncCounterNewer(counter, _peers[idx].recvCounter);
        if (newer) {
          _peers[idx].recvCounter = counter;
          if (msgType != MSG_HEARTBEAT || (counter & 0xFFu) == 0) _persistRequested = true;
        }
      }
      portEXIT_CRITICAL(&_mux);
      if (!paired) return;
      if (!newer) {
        Serial.println("[SYNC] Rejected packet (replay)");
        return;
      }
      payload = data + 8;
      payloadLen = len - 8 - kSyncAuthTagLen;
    }

    switch (msgType) {
      case MSG_PAIR_REQUEST:
        handlePairRequest(mac, payload, payloadLen);
        break;
      case MSG_PAIR_RESPONSE:
        handlePairResponse(mac, payload, payloadLen);
        break;
      case MSG_UNPAIR:
        handleUnpair(mac);
        break;
      case MSG_SET_MODE:
        handleSetMode(mac, payload, payloadLen);
        break;
      case MSG_SET_PATTERN:
        handleSetPattern(mac, payload, payloadLen);
        break;
      case MSG_SET_BRIGHTNESS:
        handleSetBrightness(mac, payload, payloadLen);
        break;
      case MSG_SET_FRAMERATE:
        handleSetFrameRate(mac, payload, payloadLen);
        break;
      case MSG_BANK_CUE:
        handleBankCue(mac, payload, payloadLen);
        break;
      case MSG_HEARTBEAT:
        handleHeartbeat(mac, payload, payloadLen);
        break;
      case MSG_SHOW_PROPOSE:
        handleShowPropose(mac, payload, payloadLen);
        break;
      case MSG_SYNC_TIME:
        handleSyncTime(mac, payload, payloadLen);
        break;
      case MSG_TIME_PING:
        handleTimePing(mac, payload, payloadLen);
        break;
      case MSG_TIME_PONG:
        handleTimePong(mac, payload, payloadLen);
        break;
      case MSG_CONTENT_BEGIN:
        handleContentBegin(mac, payload, payloadLen);
        break;
      case MSG_CONTENT_CHUNK:
        handleContentChunk(mac, payload, payloadLen);
        break;
      case MSG_CONTENT_ACK:
        handleContentAck(mac, payload, payloadLen);
        break;
      case MSG_STORE_OP:
        handleStoreOp(mac, payload, payloadLen);
        break;
      default:
        break;
    }
  }

  void rememberPeer(int idx, const char* name) {
    syncCopyName(_peers[idx].name, (int)sizeof(_peers[idx].name), name);
    _peers[idx].state = PEER_PAIRED;
    _peers[idx].lastSeen = millis();
    _peers[idx].online = true;
  }

  void handlePairRequest(const uint8_t* mac, const uint8_t* payload, int len) {
    if (len < (int)sizeof(PairPayload)) return;
    PairPayload req;
    memcpy(&req, payload, sizeof(req));
    req.name[sizeof(req.name) - 1] = '\0';

    bool window = pairingWindowIsOpen(millis(), _windowDeadline, _windowArmed);
    if (!acceptUnauthenticatedPair(window, _autoPairEnabled)) {
      Serial.printf("[SYNC] Pair request from '%s' rejected (window closed)\n", req.name);
      return;
    }

    registerESPNowPeer(mac);
    bool already = false;
    int idx = -1;
    portENTER_CRITICAL(&_mux);
    int existing = findPeer(mac);
    if (existing >= 0 && _peers[existing].state == PEER_PAIRED) already = true;
    idx = addPeerSlot(mac);
    if (idx >= 0) {
      rememberPeer(idx, req.name);
      _lastAppliedSeq = 0;
    }
    portEXIT_CRITICAL(&_mux);
    if (idx < 0) {
      Serial.println("[SYNC] No peer slots available");
      return;
    }
    adoptAdvertisedKey(already, req);
    _timeSyncSoon = leaderUnlocked() && _syncMode == SYNC_MIRROR;
    if (syncLeaderSendsContentCatchUp(_syncMode == SYNC_MIRROR, leaderUnlocked())) {
      _catchUpContent = true;
    }

    PairPayload resp;
    fillPairPayload(&resp, 1);
    enqueueOut(mac, MSG_PAIR_RESPONSE, (uint8_t*)&resp, sizeof(resp), false);
    Serial.printf("[SYNC] Paired with '%s'\n", _peers[idx].name);
    if (_onPeerUpdate) {
      SyncPeer copy = _peers[idx];
      _onPeerUpdate(&copy);
    }
  }

  void handlePairResponse(const uint8_t* mac, const uint8_t* payload, int len) {
    if (len < (int)sizeof(PairPayload)) return;
    PairPayload resp;
    memcpy(&resp, payload, sizeof(resp));
    resp.name[sizeof(resp.name) - 1] = '\0';
    if (!resp.accepted) {
      Serial.printf("[SYNC] Pair rejected by '%s'\n", resp.name);
      return;
    }
    bool window = pairingWindowIsOpen(millis(), _windowDeadline, _windowArmed);
    if (!acceptUnauthenticatedPair(window, _autoPairEnabled)) {
      Serial.println("[SYNC] Pair response ignored (window closed)");
      return;
    }

    registerESPNowPeer(mac);
    bool already = false;
    int idx = -1;
    portENTER_CRITICAL(&_mux);
    int existing = findPeer(mac);
    if (existing >= 0 && _peers[existing].state == PEER_PAIRED) already = true;
    idx = addPeerSlot(mac);
    if (idx >= 0) {
      rememberPeer(idx, resp.name);
      _lastAppliedSeq = 0;
    }
    portEXIT_CRITICAL(&_mux);
    if (idx < 0) return;
    adoptAdvertisedKey(already, resp);
    _timeSyncSoon = leaderUnlocked() && _syncMode == SYNC_MIRROR;
    if (syncLeaderSendsContentCatchUp(_syncMode == SYNC_MIRROR, leaderUnlocked())) {
      _catchUpContent = true;
    }
    Serial.printf("[SYNC] Pair accepted by '%s'\n", _peers[idx].name);
    if (_onPeerUpdate) {
      SyncPeer copy = _peers[idx];
      _onPeerUpdate(&copy);
    }
  }

  void handleUnpair(const uint8_t* mac) {
    char name[32];
    name[0] = '\0';
    bool found = false;
    bool noneLeft = false;
    portENTER_CRITICAL(&_mux);
    int idx = findPeer(mac);
    if (idx >= 0) {
      found = true;
      syncCopyName(name, (int)sizeof(name), _peers[idx].name);
      retirePeerLocked(idx);
      _persistRequested = true;
      noneLeft = !hasPairedSlot();
    }
    portEXIT_CRITICAL(&_mux);
    if (!found) return;
    Serial.printf("[SYNC] Unpair from '%s'\n", name);
    esp_now_del_peer(mac);
    if (noneLeft) {
      _timeOffset = 0;
      ApplyEvent ev;
      memset(&ev, 0, sizeof(ev));
      ev.kind = APPLY_TIME;
      ev.timeOffset = 0;
      enqueueApply(ev);
      freshGroupKey();
    }
  }

  bool senderPaired(const uint8_t* mac, int* idxOut) {
    portENTER_CRITICAL(&_mux);
    int idx = findPeer(mac);
    if (idx < 0 || _peers[idx].state != PEER_PAIRED) {
      portEXIT_CRITICAL(&_mux);
      return false;
    }
    _peers[idx].lastSeen = millis();
    _peers[idx].online = true;
    if (idxOut) *idxOut = idx;
    portEXIT_CRITICAL(&_mux);
    return true;
  }

  void handleSetMode(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (len < (int)sizeof(ModePayload)) return;
    ModePayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    portENTER_CRITICAL(&_mux);
    if (idx < _peerCount) {
      _peers[idx].currentMode = incoming.mode;
      _peers[idx].currentIndex = incoming.index;
    }
    portEXIT_CRITICAL(&_mux);

    // Mirror show changes travel on the heartbeat and on MSG_SHOW_PROPOSE.
    // Independent mode applies only a unicast peercmd. A broadcast MSG_SET_*
    // is ignored so it cannot override a poi running its own show.
    if (!syncAcceptSetCommand(_syncMode == SYNC_INDEPENDENT, _rxAuthMatch)) return;
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_MODE;
    ev.show.mode = incoming.mode;
    ev.show.index = incoming.index;
    enqueueApply(ev);
  }

  void handleSetPattern(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (len < (int)sizeof(PatternPayload)) return;
    PatternPayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    if (!syncAcceptSetCommand(_syncMode == SYNC_INDEPENDENT, _rxAuthMatch)) return;
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_PATTERN;
    ev.show.patternIndex = incoming.index;
    ev.show.patternType = incoming.type;
    ev.show.r1 = incoming.r1;
    ev.show.g1 = incoming.g1;
    ev.show.b1 = incoming.b1;
    ev.show.r2 = incoming.r2;
    ev.show.g2 = incoming.g2;
    ev.show.b2 = incoming.b2;
    ev.show.speed = incoming.speed;
    enqueueApply(ev);
  }

  void handleBankCue(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (payload == nullptr || len < 1 || len > 42) return;
    if (!syncAcceptSetCommand(_syncMode == SYNC_INDEPENDENT, _rxAuthMatch)) return;
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_BANK_CUE;
    ev.bankLen = (uint8_t)len;
    memcpy(ev.bankPayload, payload, (size_t)len);
    enqueueApply(ev);
  }

  void handleSetBrightness(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (len < (int)sizeof(BrightnessPayload)) return;
    uint8_t brightness = clampBrightness(payload[0]);
    portENTER_CRITICAL(&_mux);
    if (idx < _peerCount) _peers[idx].brightness = brightness;
    portEXIT_CRITICAL(&_mux);
    if (!syncAcceptSetCommand(_syncMode == SYNC_INDEPENDENT, _rxAuthMatch)) return;
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_BRIGHTNESS;
    ev.show.brightness = brightness;
    enqueueApply(ev);
  }

  void handleSetFrameRate(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (len < (int)sizeof(FrameRatePayload)) return;
    FrameRatePayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    if (!syncAcceptSetCommand(_syncMode == SYNC_INDEPENDENT, _rxAuthMatch)) return;
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_FRAMERATE;
    ev.show.fps = incoming.fps;
    enqueueApply(ev);
  }

  void handleShowPropose(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (len < (int)sizeof(ShowProposePayload)) return;
    if (_syncMode != SYNC_MIRROR || !leaderUnlocked()) return;
    ShowProposePayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    ShowProposePayload fields = incoming;
    leaderPatch([fields](SyncShowState& show) {
      show.mode = fields.mode;
      show.index = fields.index;
      show.brightness = fields.brightness;
      show.fps = fields.fps;
      show.patternIndex = fields.patternIndex;
      show.patternType = fields.patternType;
      show.r1 = fields.r1;
      show.g1 = fields.g1;
      show.b1 = fields.b1;
      show.r2 = fields.r2;
      show.g2 = fields.g2;
      show.b2 = fields.b2;
      show.speed = fields.speed;
      show.hasPattern = fields.hasPattern ? 1 : 0;
    }, idx, fields.editId);
  }

  void handleHeartbeat(const uint8_t* mac, const uint8_t* payload, int len) {
    if (len < (int)sizeof(HeartbeatPayload)) return;
    HeartbeatPayload hb;
    memcpy(&hb, payload, sizeof(hb));
    hb.name[sizeof(hb.name) - 1] = '\0';
    if (hb.version != kSyncHeartbeatVersion) return;

    SyncPeer backOnline;
    bool notify = false;
    bool paired = false;
    bool fromLeader = false;
    portENTER_CRITICAL(&_mux);
    int idx = findPeer(mac);
    if (idx >= 0) {
      _peers[idx].lastSeen = millis();
      bool wasOffline = !_peers[idx].online;
      _peers[idx].online = true;
      _peers[idx].currentMode = hb.mode;
      _peers[idx].currentIndex = hb.index;
      _peers[idx].brightness = clampBrightness(hb.brightness);
      syncCopyName(_peers[idx].name, (int)sizeof(_peers[idx].name), hb.name);
      paired = _peers[idx].state == PEER_PAIRED;
      fromLeader = paired && senderIsLeaderUnlocked(mac);
      if (wasOffline) {
        backOnline = _peers[idx];
        notify = true;
        if (leaderUnlocked() && _syncMode == SYNC_MIRROR) _timeSyncSoon = true;
        if (syncLeaderSendsContentCatchUp(_syncMode == SYNC_MIRROR, leaderUnlocked())) {
          _catchUpContent = true;
        }
      }
    }
    portEXIT_CRITICAL(&_mux);
    if (notify) {
      Serial.printf("[SYNC] Peer '%s' back online\n", backOnline.name);
      if (_onPeerUpdate) _onPeerUpdate(&backOnline);
    }

    if (!paired || !fromLeader) return;
    if ((hb.flags & kSyncHeartbeatFlagAuthoritative) == 0) return;
    if (_syncMode != SYNC_MIRROR) return;

    SyncShowState incoming;
    showFromHeartbeat(&hb, &incoming);
    SyncShowDecision decision = SYNC_SHOW_IGNORE;
    uint32_t resendEdit = 0;
    uint32_t previousApplied = 0;
    portENTER_CRITICAL(&_mux);
    bool differs = !syncShowContentEqual(incoming, _show);
    decision = syncDecideShowHeartbeat(
        true, true, incoming.stateSeq, _lastAppliedSeq, differs);
    if (decision == SYNC_SHOW_RESEND_LOCAL && _nextEditId == 0) decision = SYNC_SHOW_APPLY;
    if (decision == SYNC_SHOW_APPLY) {
      previousApplied = _lastAppliedSeq;
      _show = incoming;
      _lastAppliedSeq = incoming.stateSeq;
      _authoritative = true;
      _persistRequested = true;
      incoming = _show;
    } else if (decision == SYNC_SHOW_RESEND_LOCAL) {
      resendEdit = _nextEditId;
    }
    portEXIT_CRITICAL(&_mux);
    if (decision == SYNC_SHOW_APPLY && !enqueueShowApply(incoming)) {
      portENTER_CRITICAL(&_mux);
      if (_lastAppliedSeq == incoming.stateSeq && syncShowContentEqual(_show, incoming)) {
        _lastAppliedSeq = previousApplied;
      }
      portEXIT_CRITICAL(&_mux);
    } else if (decision == SYNC_SHOW_RESEND_LOCAL && resendEdit != 0) {
      sendPropose(resendEdit);
    }
  }

  void handleSyncTime(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (_syncMode != SYNC_MIRROR) return;
    if (!senderIsLeaderUnlocked(mac)) return;
    if (len < (int)sizeof(SyncTimePayload)) return;
    SyncTimePayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    _timeOffset = followerClockOffsetMs(incoming.masterMillis, millis(), incoming.rttHalfMs);
    ApplyEvent ev;
    memset(&ev, 0, sizeof(ev));
    ev.kind = APPLY_TIME;
    ev.timeOffset = _timeOffset;
    enqueueApply(ev);
  }

  void handleTimePing(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (len < (int)sizeof(TimePingPayload)) return;
    if (leaderUnlocked()) return;
    TimePingPayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    enqueueOut(mac, MSG_TIME_PONG, (uint8_t*)&incoming, sizeof(incoming), false);
  }

  const uint8_t* contentBytes() const {
    if (_txKind == kSyncContentKindSequence) return _txSeq;
    return _txImage;
  }

  uint32_t contentLen() const {
    if (_txKind == kSyncContentKindSequence) return _txSeqLen;
    if (_txKind == kSyncContentKindFile) return _txFileLen;
    return _txImageLen;
  }

  void fillContentBegin(uint8_t kind) {
    memset(&_txBegin, 0, sizeof(_txBegin));
    _txBegin.transferId = _nextTransferId++;
    if (_nextTransferId == 0) _nextTransferId = 1;
    _txBegin.kind = kind;
    if (kind == kSyncContentKindSequence) {
      _txBegin.slot = _txSeq[0];
      _txBegin.width = 0;
      _txBegin.height = 0;
      _txBegin.totalBytes = _txSeqLen;
      _txBegin.crc32 = syncCrc32(_txSeq, _txSeqLen);
    } else if (kind == kSyncContentKindFile) {
      if (_txImage == nullptr) return;
      _txBegin.slot = _txFileKind;
      _txBegin.totalBytes = _txFileLen;
      _txBegin.crc32 = syncCrc32(_txImage, _txFileLen);
      _txBegin.idLen = (uint8_t)strlen(_txFileName);
      memcpy(_txBegin.id, _txFileName, _txBegin.idLen);
      _txBegin.id[_txBegin.idLen] = '\0';
    } else {
      if (_txImage == nullptr) return;
      _txBegin.slot = _txImageSlot;
      _txBegin.width = _txImageWidth;
      _txBegin.height = _txImageHeight;
      _txBegin.totalBytes = _txImageLen;
      _txBegin.crc32 = syncCrc32(_txImage, _txImageLen);
      _txBegin.flags = _txImageShow ? kSyncContentFlagShow : 0;
      _txBegin.idLen = (uint8_t)strlen(_txImageId);
      memcpy(_txBegin.id, _txImageId, _txBegin.idLen);
      _txBegin.id[_txBegin.idLen] = '\0';
    }
    _txBegin.chunkCount = syncChunkCount(_txBegin.totalBytes);
  }

  bool nextContentPeer(uint8_t* macOut) {
    for (int i = _txPeerCursor; i < _peerCount; i++) {
      if (_peers[i].state != PEER_PAIRED) continue;
      memcpy(macOut, _peers[i].mac, 6);
      _txPeerCursor = (uint8_t)(i + 1);
      return true;
    }
    return false;
  }

  void startContentTx(uint8_t kind) {
    if (!hasPairedSlot()) return;
    if (kind == kSyncContentKindSequence && _syncMode != SYNC_MIRROR) return;
    if (kind == kSyncContentKindImage && (!_txImageValid || _txImage == nullptr)) return;
    if (kind == kSyncContentKindSequence && !_txSeqValid) return;
    if (kind == kSyncContentKindFile && (!_txFileValid || _txImage == nullptr)) return;
    if (kind == kSyncContentKindImage) _txNeedImage = true;
    if (kind == kSyncContentKindSequence) _txNeedSeq = true;
    if (kind == kSyncContentKindFile) _txNeedFile = true;
    if (_txPhase != TX_IDLE) return;
    beginNextContentTx();
  }

  void beginNextContentTx() {
    if (_catchUpContent) {
      _catchUpContent = false;
      if (syncLeaderSendsContentCatchUp(_syncMode == SYNC_MIRROR, leaderUnlocked())) {
        if (_txSeqValid) _txNeedSeq = true;
      }
    }
    uint8_t kind = 0;
    if (_txNeedImage && _txImageValid) kind = kSyncContentKindImage;
    else if (_txNeedFile && _txFileValid) kind = kSyncContentKindFile;
    else if (_txNeedSeq && _txSeqValid && _syncMode == SYNC_MIRROR) kind = kSyncContentKindSequence;
    else {
      _txPhase = TX_IDLE;
      return;
    }
    _txKind = kind;
    fillContentBegin(kind);
    _txPeerCursor = 0;
    if (!nextContentPeer(_txMac)) {
      if (kind == kSyncContentKindImage) _txNeedImage = false;
      else if (kind == kSyncContentKindFile) _txNeedFile = false;
      else _txNeedSeq = false;
      _txPhase = TX_IDLE;
      return;
    }
    syncBitmapClear(_txAcked, kSyncContentBitmapBytes);
    _txRetries = 0;
    _txChunkCursor = 0;
    _txPhase = TX_BEGIN;
    _txLastSend = 0;
  }

  void sendContentBegin() {
    uint8_t payload[kSyncContentBeginLen + 31];
    syncContentPackBegin(payload, _txBegin);
    sendMessage(_txMac, MSG_CONTENT_BEGIN, payload, syncContentBeginPackedLen(_txBegin));
    _txLastSend = millis();
  }

  void sendContentChunk(uint16_t index) {
    uint8_t payload[kSyncMaxPayload];
    uint8_t dataLen = syncChunkDataLen(_txBegin.totalBytes, index);
    const uint8_t* bytes = contentBytes();
    if (dataLen == 0 || bytes == nullptr) return;
    syncPersistWriteU16(payload, _txBegin.transferId);
    syncPersistWriteU16(payload + 2, index);
    memcpy(payload + 4, bytes + syncChunkOffset(index), dataLen);
    sendMessage(_txMac, MSG_CONTENT_CHUNK, payload, (uint8_t)(4 + dataLen));
  }

  void sendContentAck(const uint8_t* mac) {
    uint8_t payload[kSyncContentAckLen];
    syncContentPackAck(payload, _rx.begin.transferId, _rx.bitmap);
    enqueueOut(mac, MSG_CONTENT_ACK, payload, kSyncContentAckLen, false);
  }

  void finishContentPeer() {
    syncBitmapClear(_txAcked, kSyncContentBitmapBytes);
    _txRetries = 0;
    _txChunkCursor = 0;
    if (nextContentPeer(_txMac)) {
      _txPhase = TX_BEGIN;
      _txLastSend = 0;
      return;
    }
    if (_txKind == kSyncContentKindImage) _txNeedImage = false;
    else if (_txKind == kSyncContentKindFile) {
      _txNeedFile = false;
      _txFileValid = false;
    } else _txNeedSeq = false;
    _txPhase = TX_IDLE;
    beginNextContentTx();
  }

  void pumpContentTx() {
    if (_txRestart) {
      _txRestart = false;
      if (_txKind == kSyncContentKindImage) _txNeedImage = _txImageValid;
      else if (_txKind == kSyncContentKindFile) _txNeedFile = _txFileValid;
      else if (_txKind == kSyncContentKindSequence) _txNeedSeq = _txSeqValid;
      _txPhase = TX_IDLE;
    }
    if (_txPhase == TX_IDLE) {
      commitContentCache();
      releaseContentRxIfDone();
      if (_catchUpContent || _txNeedImage || _txNeedFile || _txNeedSeq) beginNextContentTx();
      return;
    }
    unsigned long now = millis();
    if (_txPhase == TX_BEGIN) {
      if (_txLastSend == 0 || now - _txLastSend >= kSyncContentAckWaitMs) {
        if (_txLastSend != 0) {
          _txRetries++;
          if (_txRetries > kSyncContentMaxRetries) {
            Serial.println("[SYNC] Content begin timed out");
            _contentFailed = true;
            _contentFailedKind = _txKind;
            finishContentPeer();
            return;
          }
        }
        sendContentBegin();
      }
      return;
    }
    if (_txPhase == TX_CHUNKS) {
      uint8_t sent = 0;
      while (sent < kSyncContentChunksPerLoop && _txChunkCursor < _txBegin.chunkCount) {
        if (!syncBitmapTest(_txAcked, kSyncContentBitmapBytes, _txChunkCursor)) {
          sendContentChunk(_txChunkCursor);
          sent++;
        }
        _txChunkCursor++;
      }
      if (_txChunkCursor >= _txBegin.chunkCount) {
        _txPhase = TX_WAIT_ACK;
        _txLastSend = now;
      }
      return;
    }
    if (_txPhase == TX_WAIT_ACK) {
      if (syncBitmapComplete(_txAcked, kSyncContentBitmapBytes, _txBegin.chunkCount)) {
        finishContentPeer();
        return;
      }
      if (now - _txLastSend >= kSyncContentAckWaitMs) {
        _txRetries++;
        if (_txRetries > kSyncContentMaxRetries) {
          Serial.println("[SYNC] Content transfer timed out");
          _contentFailed = true;
          _contentFailedKind = _txKind;
          finishContentPeer();
          return;
        }
        _txChunkCursor = 0;
        _txPhase = TX_CHUNKS;
      }
    }
  }

  bool contentRxHeld() const {
    return _imageReady || _seqReady || _fileReady;
  }

  void commitContentCache() {
    if (_txPhase != TX_IDLE) return;
    if (_imageCachePending) {
      if (_txImage == nullptr || _rxImage == nullptr) {
        _imageCachePending = false;
      } else {
        memcpy(_txImage, _rxImage, _rx.begin.totalBytes);
        _txImageSlot = _rx.begin.slot;
        _txImageWidth = _rx.begin.width;
        _txImageHeight = _rx.begin.height;
        _txImageLen = _rx.begin.totalBytes;
        _txImageValid = true;
        _imageCachePending = false;
        if (syncReceivedContentShouldSend() && _syncMode == SYNC_MIRROR && hasPairedSlot()) {
          _txNeedImage = true;
        }
      }
    }
    if (_seqCachePending) {
      memcpy(_txSeq, _rxSeq, _rxSeqLen);
      _txSeqLen = _rxSeqLen;
      _txSeqValid = true;
      _seqCachePending = false;
      if (syncReceivedContentShouldSend() && _syncMode == SYNC_MIRROR && hasPairedSlot()) {
        _txNeedSeq = true;
      }
    }
  }

  void releaseContentRxIfDone() {
    if (_imageReady && _imageApplied && !_imageCachePending) {
      _imageReady = false;
      _imageApplied = false;
    }
    if (_seqReady && _seqApplied && !_seqCachePending) {
      _seqReady = false;
      _seqApplied = false;
    }
    if (_fileReady && _fileApplied) {
      _fileReady = false;
      _fileApplied = false;
    }
  }

  void drainContentApply() {
    if (_imageReady && !_imageApplied) {
      bool applied = true;
      if (_onImage && _rxImage != nullptr) {
        applied = _onImage(_rx.begin.slot, _rx.begin.width, _rx.begin.height, _rxImage,
                           _rx.begin.totalBytes, _rx.begin.id,
                           (_rx.begin.flags & kSyncContentFlagShow) != 0);
      } else if (_rxImage == nullptr) {
        applied = false;
      }
      if (applied) {
        _imageApplied = true;
      }
    }
    if (_fileReady && !_fileApplied) {
      bool applied = true;
      if (_onFile && _rxImage != nullptr) {
        applied = _onFile(_rx.begin.slot, _rx.begin.id, _rxImage, _rx.begin.totalBytes);
      } else if (_rxImage == nullptr) {
        applied = false;
      }
      if (applied) _fileApplied = true;
    }
    if (_seqReady && !_seqApplied) {
      bool applied = true;
      if (_onSequence) applied = _onSequence(_rxSeq, _rxSeqLen);
      if (applied) _seqApplied = true;
    }
    commitContentCache();
    releaseContentRxIfDone();
  }

  void handleContentBegin(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (_rxAuthMatch != SYNC_AUTH_UNICAST) return;
    SyncContentBegin begin;
    if (!syncContentUnpackBegin(payload, len, &begin)) return;
    if (begin.kind == kSyncContentKindSequence) {
      if (!syncAcceptMirrorContent(_syncMode == SYNC_MIRROR)) return;
    } else if (!syncAcceptStorageContent(true)) {
      return;
    }
    bool sameSender = syncMacEqual(mac, _rxMac);
    bool sameTransfer = _rx.active && begin.transferId == _rx.begin.transferId;
    SyncContentBeginDecision decision =
        syncDecideContentBegin(contentRxHeld(), _rx.active != 0, sameSender, sameTransfer);
    if (decision == SYNC_CONTENT_BEGIN_REJECT) return;
    if (decision == SYNC_CONTENT_BEGIN_REACK) {
      sendContentAck(mac);
      return;
    }
    if ((begin.kind == kSyncContentKindImage || begin.kind == kSyncContentKindFile) &&
        !ensureImageBuffers()) {
      return;
    }
    if (!syncContentRxStart(&_rx, begin)) return;
    memcpy(_rxMac, mac, 6);
    if (begin.kind == kSyncContentKindSequence) memset(_rxSeq, 0, begin.totalBytes);
    else memset(_rxImage, 0, begin.totalBytes);
    sendContentAck(mac);
  }

  void handleContentChunk(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (_rx.begin.kind == kSyncContentKindSequence &&
        !syncAcceptMirrorContent(_syncMode == SYNC_MIRROR)) {
      return;
    }
    if (_rxAuthMatch != SYNC_AUTH_UNICAST) return;
    if (!syncAcceptContentChunk(_rx.active != 0, syncMacEqual(mac, _rxMac))) return;
    if (len < 5) return;
    uint16_t transferId = syncPersistReadU16(payload);
    uint16_t chunkIndex = syncPersistReadU16(payload + 2);
    const uint8_t* chunk = payload + 4;
    uint8_t chunkLen = (uint8_t)(len - 4);
    uint8_t* dest = _rx.begin.kind == kSyncContentKindSequence ? _rxSeq : _rxImage;
    uint32_t cap = _rx.begin.kind == kSyncContentKindSequence ? kSyncMaxSeqBytes
                                                             : kSyncMaxStoreBytes;
    if (dest == nullptr) return;
    if (!syncContentRxTakeChunk(&_rx, dest, cap, transferId, chunkIndex, chunk, chunkLen)) {
      return;
    }
    sendContentAck(mac);
    if (!syncBitmapComplete(_rx.bitmap, kSyncContentBitmapBytes, _rx.begin.chunkCount)) {
      return;
    }
    if (!syncContentRxComplete(&_rx, dest)) {
      Serial.println("[SYNC] Content CRC mismatch");
      syncContentRxReset(&_rx);
      return;
    }
    if (_rx.begin.kind == kSyncContentKindSequence) {
      _rxSeqLen = (uint8_t)_rx.begin.totalBytes;
      if (!syncSequencePayloadValid(_rxSeq, _rxSeqLen) || _rxSeq[0] != _rx.begin.slot) {
        Serial.println("[SYNC] Sequence payload rejected");
        syncContentRxReset(&_rx);
        return;
      }
    }
    if (_rx.begin.kind == kSyncContentKindImage) {
      _imageReady = true;
      _imageApplied = false;
      _imageCachePending = false;
    } else if (_rx.begin.kind == kSyncContentKindFile) {
      _fileReady = true;
      _fileApplied = false;
    } else {
      _seqReady = true;
      _seqApplied = false;
      _seqCachePending = true;
    }
    _rx.active = 0;
  }

  void handleContentAck(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (_rxAuthMatch != SYNC_AUTH_UNICAST) return;
    uint16_t transferId = 0;
    uint8_t bitmap[kSyncContentBitmapBytes];
    if (!syncContentUnpackAck(payload, len, &transferId, bitmap)) return;
    portENTER_CRITICAL(&_mux);
    if (_pendingAckValid && syncMacEqual(mac, _pendingAckMac) &&
        transferId == _pendingAckTransferId) {
      for (uint8_t i = 0; i < kSyncContentBitmapBytes; i++) {
        _pendingAckBitmap[i] = (uint8_t)(_pendingAckBitmap[i] | bitmap[i]);
      }
    } else {
      memcpy(_pendingAckMac, mac, 6);
      _pendingAckTransferId = transferId;
      memcpy(_pendingAckBitmap, bitmap, kSyncContentBitmapBytes);
      _pendingAckValid = true;
    }
    portEXIT_CRITICAL(&_mux);
  }

  void handleStoreOp(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (_rxAuthMatch != SYNC_AUTH_UNICAST) return;
    if (!payload || len < 1 || len > (int)kSyncMaxPayload) return;
    if (_onStoreOp) _onStoreOp(mac, payload, (uint8_t)len);
  }

  void applyPendingContentAck() {
    uint8_t mac[6];
    uint8_t bitmap[kSyncContentBitmapBytes];
    uint16_t transferId = 0;
    portENTER_CRITICAL(&_mux);
    if (!_pendingAckValid) {
      portEXIT_CRITICAL(&_mux);
      return;
    }
    memcpy(mac, _pendingAckMac, 6);
    memcpy(bitmap, _pendingAckBitmap, kSyncContentBitmapBytes);
    transferId = _pendingAckTransferId;
    _pendingAckValid = false;
    portEXIT_CRITICAL(&_mux);
    if (_txPhase == TX_IDLE) return;
    if (!syncMacEqual(mac, _txMac)) return;
    if (transferId != _txBegin.transferId) return;
    if (_txPhase == TX_BEGIN) {
      _txPhase = TX_CHUNKS;
      _txChunkCursor = 0;
      _txRetries = 0;
    }
    for (uint8_t i = 0; i < kSyncContentBitmapBytes; i++) {
      _txAcked[i] = (uint8_t)(_txAcked[i] | bitmap[i]);
    }
  }

  void handleTimePong(const uint8_t* mac, const uint8_t* payload, int len) {
    int idx = 0;
    if (!senderPaired(mac, &idx)) return;
    if (!leaderUnlocked()) return;
    if (len < (int)sizeof(TimePingPayload)) return;
    TimePingPayload incoming;
    memcpy(&incoming, payload, sizeof(incoming));
    uint32_t now = millis();
    if (!rttSampleAcceptable(incoming.token, now)) return;
    rttAveragePush(&_rtt, (uint16_t)(now - incoming.token));
  }

  void loadPersisted() {
    Preferences prefs;
    if (!prefs.begin("poi_sync", true)) return;
    uint8_t buf[kSyncPersistSize];
    size_t got = prefs.getBytes("blob", buf, sizeof(buf));
    uint8_t retiredBuf[kSyncRetiredSize];
    size_t retiredGot = prefs.getBytes("retired", retiredBuf, sizeof(retiredBuf));
    prefs.end();
    if (got != kSyncPersistSize && got != kSyncPersistSizeV3) return;

    SyncPersistImage image;
    if (!syncPersistUnpack(buf, got, &image)) {
      Serial.println("[SYNC] Saved pairing ignored (bad version)");
      return;
    }
    if (image.syncMode > SYNC_INDEPENDENT) image.syncMode = SYNC_MIRROR;
    _syncMode = (SyncMode)image.syncMode;
    _show = image.show;
    _show.stateSeq = image.stateSeq;
    _show.brightness = clampBrightness(_show.brightness);
    _nextEditId = image.nextEditId == 0 ? 1 : image.nextEditId;
    memcpy(_groupKey, image.groupKey, kSyncAuthKeyLen);
    memcpy(_keyOwner, image.keyOwner, 6);
    _sendCounter = syncSendCounterAfterBoot(image.sendCounter);
    _persistRequested = true;
    _peerCount = 0;
    memset(_peers, 0, sizeof(_peers));
    _retiredCount = 0;
    memset(_retired, 0, sizeof(_retired));
    for (uint8_t i = 0; i < image.retiredCount && i < kSyncMaxPeers; i++) {
      rememberRetiredLocked(image.retired[i].mac, image.retired[i].counter);
    }
    // Version 3 kept these counters in a second key. A version 4 blob already
    // carries them, so a leftover key must not replace the counters in it.
    if (buf[1] == 3 && retiredGot == kSyncRetiredSize) {
      SyncRetiredRecord rows[kSyncMaxPeers];
      uint8_t n = 0;
      if (syncRetiredUnpack(retiredBuf, retiredGot, rows, &n)) {
        for (uint8_t i = 0; i < n; i++) rememberRetiredLocked(rows[i].mac, rows[i].counter);
      }
    }
    int restored = 0;
    for (uint8_t i = 0; i < image.peerCount && i < MAX_SYNC_PEERS; i++) {
      if (!image.peers[i].paired) {
        rememberRetiredLocked(image.peers[i].mac, image.peers[i].recvCounter);
        continue;
      }
      int idx = addPeerSlot(image.peers[i].mac);
      if (idx < 0) break;
      rememberPeer(idx, image.peers[i].name);
      _peers[idx].online = false;
      _peers[idx].lastSeen = 0;
      _peers[idx].recvCounter = syncRecvCounterForRejoin(
          _peers[idx].recvCounter, image.peers[i].recvCounter);
      registerESPNowPeer(image.peers[i].mac);
      restored++;
    }
    Serial.printf("[SYNC] Restored %d paired peer(s), seq %lu\n",
      restored, (unsigned long)_show.stateSeq);
  }

  bool savePersisted() {
    SyncPersistImage image;
    memset(&image, 0, sizeof(image));
    portENTER_CRITICAL(&_mux);
    image.syncMode = (uint8_t)_syncMode;
    image.stateSeq = _show.stateSeq;
    image.nextEditId = _nextEditId;
    image.show = _show;
    memcpy(image.groupKey, _groupKey, kSyncAuthKeyLen);
    memcpy(image.keyOwner, _keyOwner, 6);
    image.sendCounter = _sendCounter;
    for (int i = 0; i < _peerCount && image.peerCount < kSyncMaxPeers; i++) {
      if (_peers[i].state != PEER_PAIRED) continue;
      SyncPersistPeer* peer = &image.peers[image.peerCount];
      memcpy(peer->mac, _peers[i].mac, 6);
      syncCopyName(peer->name, kSyncPeerNameLen, _peers[i].name);
      peer->recvCounter = _peers[i].recvCounter;
      peer->paired = 1;
      image.peerCount++;
    }
    for (int i = 0; i < _retiredCount && image.retiredCount < kSyncMaxPeers; i++) {
      image.retired[image.retiredCount] = _retired[i];
      image.retiredCount++;
    }
    portEXIT_CRITICAL(&_mux);
    image.show.brightness = clampBrightness(image.show.brightness);
    uint8_t buf[kSyncPersistSize];
    if (!syncPersistPack(buf, sizeof(buf), image)) return false;
    Preferences prefs;
    if (!prefs.begin("poi_sync", false)) {
      Serial.println("[SYNC] Preferences open failed");
      return false;
    }
    size_t wrote = prefs.putBytes("blob", buf, sizeof(buf));
    if (wrote == sizeof(buf)) prefs.remove("retired");
    prefs.end();
    if (wrote != sizeof(buf)) {
      Serial.println("[SYNC] Preferences write failed");
      return false;
    }
    return true;
  }

  static void onSendStatic(const uint8_t* mac_addr, esp_now_send_status_t status) {
    (void)mac_addr;
    (void)status;
  }

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 0, 0)
  static void onRecvStatic(const esp_now_recv_info_t* info, const uint8_t* data, int len) {
    if (_instance && info) _instance->handleMessage(info->src_addr, data, len);
  }
#else
  static void onRecvStatic(const uint8_t* mac_addr, const uint8_t* data, int len) {
    if (_instance) _instance->handleMessage(mac_addr, data, len);
  }
#endif
};

ESPNowSync* ESPNowSync::_instance = nullptr;

#endif
