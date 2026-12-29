/*
 * Nebula Poi - ESP32 Firmware
 * 
 * This firmware creates a WiFi Access Point with a web portal for controlling
 * the Nebula Poi. It communicates with the Teensy 4.1 via Serial to send
 * images, patterns, and sequences.
 * 
 * Features:
 * - WiFi Access Point mode
 * - BLE support via Nordic UART Service
 * - Image/pattern/sequence management
 * - Serial communication with Teensy
 * - REST API for web UI and integrations
 * - ESP-NOW multi-poi synchronization (mirror + independent modes)
 */

#include <WiFi.h>
#include <WebServer.h>
#include <ESPmDNS.h>
#include <SPIFFS.h>
#include <Preferences.h>
#include <ArduinoJson.h>

// BLE support
#ifdef BLE_ENABLED
#include "src/ble_bridge.h"
#endif

// ESP-NOW multi-poi sync
#include "src/espnow_sync.h"
#include "SpinGeometry.h"
#include "PovImageScale.h"
#include "LedPower.h"
#include "SelfTestLogic.h"
#include "FrameRate.h"
#include "ImageSlots.h"
#include "ImageCatalog.h"
#include "SequenceStore.h"
#include "BankPlaylist.h"
#include "BankFile.h"
#include "DefaultShow.h"
#include "ColorFade.h"
#include "SyncClock.h"
#include "UartFrame.h"
#include "src/teensy_uart.h"
#include "src/psram_buf.h"
#include "src/StorageSync.h"
static_assert(180 <= MAX_BRIGHTNESS, "powersave brightness cap is under the LED budget");
static_assert(80 <= MAX_BRIGHTNESS, "ultrasave brightness cap is under the LED budget");

// Forward declarations for PlatformIO compilation
void setupWiFi();
void setupWebServer();
void checkTeensyConnection();
void handleRoot();
void handleStatus();
void handleBattery();
void handleGetBatteryConfig();
void handleSetBatteryConfig();
void handleSpin();
void handleGetSpinConfig();
void handleSetSpinConfig();
void handleGetSelfTest();
void handleRunSelfTest();
void pollSelfTestUsb();
void handleSetMode();
void handleSetBrightness();
void handleSetFrameRate();
void handlePowerMode();
void handleUploadPattern();
void handleUploadImage();
void handleUploadSequence();
void handleGetBanks();
void handleCreateBank();
void handleSaveBank();
void handleDeleteBank();
void handlePlayBank();
void handleBankControl();
void handleBankSolo();
void handleInstallStarters();
void handleLiveFrame();
void handleSDList();
void handleSDDelete();
void handleSDRename();
void handleStorageSync();
void handleSDInfo();
void handleSDLoad();
void handleSDPatternList();
void handleSDPatternSave();
void handleSDPatternLoad();
void handleManifest();
void handleServiceWorker();
void handleNotFound();
void sendFile(const char* path, const char* contentType);
void sendTeensyAckFailure(TeensyAckResult result);
bool teensyAckOrFail(uint8_t cmd, const uint8_t* payload, uint8_t len, uint32_t timeoutMs = 400);
void noteCutoffFromUart();

// Sync function declarations (legacy HTTP sync)
void handleSyncStatus();
void handleSyncDiscover();
void handleSyncData();
void handleDeviceConfig();
void handleDeviceConfigUpdate();
void handleGetLEDConfig();
void handleSetLEDConfig();
void handleWifiStatus();
void handleWifiScan();
void handleWifiConnect();
void handleWifiDisconnect();
void saveWifiStaConfig(const String& ssid, const String& pass);
void discoverPeers();
String getDeviceId();
void loadDeviceConfig();
void saveDeviceConfig();

// ESP-NOW multi-poi sync declarations
void setupESPNowSync();
void handleMultiPoiStatus();
void handleMultiPoiPair();
void handleMultiPoiUnpair();
void handleMultiPoiSyncMode();
void handleMultiPoiPeerCmd();
void applyModeToTeensy(uint8_t mode, uint8_t index);
void applyPatternToTeensy(uint8_t idx, uint8_t type, uint8_t r1, uint8_t g1, uint8_t b1, uint8_t r2, uint8_t g2, uint8_t b2, uint8_t speed);
void applyBrightnessToTeensy(uint8_t brightness);
void applyFrameRateToTeensy(uint16_t fps);
void applySyncTimeToTeensy(int32_t offsetMs);
bool applyImageToTeensy(uint8_t slot, uint16_t width, uint16_t height,
                        const uint8_t* rgb, uint32_t rgbLen,
                        const char* id, bool show);
bool applySequenceToTeensy(const uint8_t* payload, uint8_t len);
void applyBankCueToTeensy(const uint8_t* payload, uint8_t len);

// WiFi Configuration
const char* ssid = "POV-POI-WiFi";
const char* password = "povpoi123";

// Serial Configuration
#define TEENSY_SERIAL Serial2
#define SERIAL_BAUD 115200
#define SERIAL_TX_PIN 17  // DO NOT CHANGE: Teensy serial link
#define SERIAL_RX_PIN 16  // DO NOT CHANGE: Teensy serial link
static_assert(SERIAL_TX_PIN == 17, "SERIAL_TX_PIN must remain 17 for Teensy serial link");
static_assert(SERIAL_RX_PIN == 16, "SERIAL_RX_PIN must remain 16 for Teensy serial link");
const uint8_t kMaxPatternIndex = 19;

// Keep these in sync with firmware/teensy_firmware/BatteryMonitor.h.
// They describe the reading; the Teensy is what measures the pack.
// Keep these in sync with firmware/teensy_firmware/BatteryMonitor.h and BUCK_EN_PIN.
const int kBatteryCapacityMah = 1300;
const float kBatteryLowVolts = 10.5f;
const float kBatteryCriticalVolts = 9.6f;
const float kBatteryCutoffVolts = 9.0f;
const float kBatteryShuntOhms = 0.1f;
const float kBatteryPackPresentVolts = 6.0f;
const int kBatteryCutoffDebounceMs = 3000;
const uint8_t kTeensyBuckEnPin = 2;
bool g_packCutoffNotice = false;

// Keep these in sync with firmware/teensy_firmware/SpinSensor.h.
const bool kSpinSyncEnabled = true;
const bool kSpinAutoPitch = true;
const int kSpinRadiusCm = 60;
const int kSpinRadiusMin = 10;
const int kSpinRadiusMax = 150;
const int kSpinMinRateDps = 180;
const int kSpinAxisIndex = 2;
const int kSpinFullScaleDps = 2000;
// Centidegree limits, column clamps, and kSpinLedPitchMm (1000/144 mm)
// come from SpinGeometry.h. Do not declare a second pitch.
const int kSpinMinRateMin = 30;
const int kSpinMinRateMax = 1500;

static const char* spinAxisName(uint8_t axis) {
  if (axis == 0) return "X";
  if (axis == 1) return "Y";
  return "Z";
}

// Raw upload buffer. 400×64 RGB is 76,800 bytes. handleUploadImage scales
// whatever fits in that buffer down to the 32-pixel strip (PovImageScale.h)
// before the UART frame. The Teensy array is 400×32.
#define MAX_IMAGE_WIDTH 400
static_assert(MAX_IMAGE_WIDTH == kPovImageMaxWidth, "upload width cap matches the strip");
#define MAX_IMAGE_HEIGHT 64
#define MAX_SD_FILENAME_LEN 32  // Must match Teensy MAX_FILENAME_LEN

// HTTP upload staging lives in PSRAM. These used to be static DRAM arrays
// (76,800 + 38,400 bytes) and left too little internal heap for Wi-Fi.
static const size_t kUploadImageBytes = (size_t)MAX_IMAGE_WIDTH * MAX_IMAGE_HEIGHT * 3;
static const size_t kScaledImageBytes = (size_t)kPovImageMaxWidth * kPovImageHeight * 3;
static uint8_t* g_uploadImageBuffer = nullptr;
static uint8_t* g_scaledImageBuffer = nullptr;

static bool ensureUploadBuffers() {
  if (g_uploadImageBuffer == nullptr) {
    g_uploadImageBuffer = static_cast<uint8_t*>(allocPreferPsram(kUploadImageBytes));
  }
  if (g_scaledImageBuffer == nullptr) {
    g_scaledImageBuffer = static_cast<uint8_t*>(allocPreferPsram(kScaledImageBytes));
  }
  if (g_uploadImageBuffer == nullptr || g_scaledImageBuffer == nullptr) {
    Serial.println("Image upload buffer allocation failed");
    return false;
  }
  return true;
}

// Sync Configuration
#define AUTO_SYNC_ENABLED false
#define AUTO_SYNC_INTERVAL 30000  // 30 seconds
#define PEER_DISCOVERY_INTERVAL 60000  // 60 seconds
#define PEER_TIMEOUT 120000  // 2 minutes

// Web Server
WebServer server(80);

// Preferences for persistent storage
Preferences preferences;

// BLE Bridge
#ifdef BLE_ENABLED
BLEBridge* bleBridge = nullptr;
#endif

// Device configuration
struct DeviceConfig {
  String deviceId;
  String deviceName;
  String syncGroup;
  bool autoSync;
  unsigned long syncInterval;
} deviceConfig;

// Hardware LED configuration (persisted in Preferences under namespace "povpoi")
struct LEDHardwareConfig {
  uint8_t numLeds;         // Total physical LEDs on strip (default: 32)
  uint8_t sacrificialLeds; // LEDs kept dark for a fallback shifter. Default 0 (SN74AHCT125 quad buffer).
  // Derived:
  uint8_t displayLeds()    const { return numLeds - sacrificialLeds; }
  uint8_t displayLedStart() const { return sacrificialLeds; }
} hwLEDConfig = { 32, 0 };

// WiFi STA (client) credentials - saved to Preferences, used to connect to existing network
String staSsid = "";
String staPassword = "";
// mDNS hostname (e.g. "povpoi-a1b2c3") set once in setup(), reused across handlers
String mdnsHostname = "";
// Set to true only when MDNS.begin() succeeds; used to guard mdnsName in /api/wifi/status
bool mdnsStarted = false;

// Peer device structure
struct PeerDevice {
  String deviceId;
  String deviceName;
  String ipAddress;
  unsigned long lastSeen;
  bool online;
};

// Maximum peers (legacy HTTP sync)
#define MAX_PEERS 5
#define MAX_SCAN_RESULTS 20
PeerDevice peers[MAX_PEERS];
int peerCount = 0;

// ESP-NOW multi-poi sync
ESPNowSync espNowSync;
bool _syncCommandInProgress = false;  // Prevents echo loops when applying peer commands

// System state
struct SystemState {
  uint8_t currentMode;
  uint8_t currentIndex;
  uint8_t brightness;
  uint16_t frameRate;
  uint8_t cachedFrameDelay;  // Cached value: 1000 / frameRate (for legacy compat)
  bool connected;
  unsigned long lastSync;
  unsigned long lastDiscovery;
  bool sdCardPresent;
  uint8_t powerMode;  // 0=performance, 1=balanced, 2=powersave, 3=ultrasave
  uint8_t imageCount;  // Number of uploaded images (tracked locally)
  // Next slot for image uploads (wraps 5..MAX_IMAGES-1, preserving preloaded images 0-4)
  uint8_t nextImageSlot;
} state;


// ============================================================================
// BANK PLAYLISTS
// Saved banks are editable playlists of SD image ids and generated
// patterns. They persist on the Teensy SD card (/poi_banks/banks.json)
// so reflashing ESP32 SPIFFS cannot wipe them. This ESP32 owns the
// playback clock for a selected bank: each entry is cued with UART
// 0x18 and mirrored to a paired poi. When no bank is selected, the
// Teensy runs its own default show (SD shuffle or color fade) even if
// this ESP32 is absent.
// ============================================================================

JsonDocument g_banksDoc;       // {"banks":[...]}
JsonDocument g_playbackDoc;    // snapshot of the bank being played
bool g_banksLoaded = false;
uint8_t* g_bankFileBuf = nullptr;
struct BankPlayback {
  bool active = false;
  bool paused = false;
  bool solo = false;
  String bankId;
  String bankName;
  uint8_t index = 0;
  uint32_t deadlineMs = 0;
  uint32_t remainingMs = 0;
  uint32_t entryDurationMs = 0;
  // Live overrides, seeded from the bank at load; session-only.
  bool randomMode = false;
  bool loop = true;
  uint32_t intervalMs = kBankDefaultIntervalMs;
} g_bankPlayback;

static bool ensureBankFileBuf() {
  if (g_bankFileBuf != nullptr) return true;
  g_bankFileBuf = static_cast<uint8_t*>(allocPreferPsram(kBankFileMaxBytes + 1));
  return g_bankFileBuf != nullptr;
}

static bool readBanksFromTeensy() {
  if (!ensureBankFileBuf()) return false;
  uint16_t offset = 0;
  uint16_t total = 0;
  while (true) {
    uint8_t req[4] = {kBankFileOpRead, (uint8_t)(offset >> 8), (uint8_t)(offset & 0xFF), kBankChunkMax};
    uint8_t reply[8 + kBankChunkMax];
    size_t replyLen = 0;
    if (!g_teensyUart.commandReply(0x19, req, 4, 0xC5, reply, sizeof(reply), replyLen, 800)) {
      return false;
    }
    if (replyLen < 6) return false;
    total = (uint16_t)(((uint16_t)reply[1] << 8) | reply[2]);
    const uint16_t gotOffset = (uint16_t)(((uint16_t)reply[3] << 8) | reply[4]);
    const uint8_t chunkLen = reply[5];
    if (gotOffset != offset || (size_t)(6 + chunkLen) > replyLen) return false;
    if ((uint32_t)offset + chunkLen > kBankFileMaxBytes) return false;
    if (chunkLen) memcpy(g_bankFileBuf + offset, reply + 6, chunkLen);
    offset = (uint16_t)(offset + chunkLen);
    if (offset >= total) break;
    if (chunkLen == 0) break;
  }
  g_bankFileBuf[offset] = 0;
  if (total == 0) {
    g_banksDoc.clear();
    g_banksDoc["banks"].to<JsonArray>();
    return true;
  }
  DeserializationError err = deserializeJson(g_banksDoc, g_bankFileBuf, offset);
  return !err && g_banksDoc["banks"].is<JsonArray>();
}

static bool saveBanks() {
  if (!ensureBankFileBuf()) return false;
  const size_t n = serializeJson(g_banksDoc, g_bankFileBuf, kBankFileMaxBytes);
  if (n == 0 || n > kBankFileMaxBytes) return false;
  uint8_t begin[3] = {kBankFileOpWriteBegin, (uint8_t)(n >> 8), (uint8_t)(n & 0xFF)};
  if (g_teensyUart.commandAck(0x19, begin, 3, 800) != kTeensyAckOk) return false;
  uint16_t offset = 0;
  while (offset < n) {
    const uint8_t chunk = (uint8_t)min((size_t)kBankChunkMax, n - offset);
    uint8_t payload[3 + kBankChunkMax];
    payload[0] = kBankFileOpWriteChunk;
    payload[1] = (uint8_t)(offset >> 8);
    payload[2] = (uint8_t)(offset & 0xFF);
    memcpy(payload + 3, g_bankFileBuf + offset, chunk);
    if (g_teensyUart.commandAck(0x19, payload, (uint8_t)(3 + chunk), 800) != kTeensyAckOk) {
      return false;
    }
    offset = (uint16_t)(offset + chunk);
  }
  uint8_t commit[1] = {kBankFileOpWriteCommit};
  return g_teensyUart.commandAck(0x19, commit, 1, 1500) == kTeensyAckOk;
}

static String normalizeBank(JsonObject bank);

static void loadBanks() {
  if (readBanksFromTeensy()) {
    for (JsonObject bank : g_banksDoc["banks"].as<JsonArray>()) {
      normalizeBank(bank);
    }
    g_banksLoaded = true;
    Serial.printf("[BANKS] Loaded %u saved banks from SD\n",
                  (unsigned)g_banksDoc["banks"].as<JsonArray>().size());
    return;
  }
  g_banksDoc.clear();
  g_banksDoc["banks"].to<JsonArray>();
  g_banksLoaded = false;
  Serial.println("[BANKS] SD banks unavailable; default show stays on the Teensy");
}

static JsonObject findBank(const String& id) {
  for (JsonObject bank : g_banksDoc["banks"].as<JsonArray>()) {
    if (id == (bank["id"] | "")) return bank;
  }
  return JsonObject();
}

static uint8_t bankEntryKindCode(const char* kind) {
  if (kind && strcmp(kind, "image") == 0) return kBankEntryImage;
  if (kind && strcmp(kind, "generated") == 0) return kBankEntryGenerated;
  return kBankEntryBlackout;
}

// Validate and normalize a bank object in place. Returns "" or an error.
static String normalizeBank(JsonObject bank) {
  String name = bank["name"] | "";
  name.trim();
  if (name.length() == 0) name = "Untitled bank";
  if (name.length() > 48) name = name.substring(0, 48);
  bank["name"] = name;
  // One bank type. Older files may still carry kind standard/show;
  // drop it so the saved playlist is just a default duration plus
  // optional per-entry overrides.
  bank.remove("kind");
  uint32_t interval = bank["intervalMs"] | (int)kBankDefaultIntervalMs;
  bank["intervalMs"] = (int)bankClampDurationMs(interval);
  String mode = bank["mode"] | "in-order";
  if (mode != "in-order" && mode != "random") return "mode must be in-order or random";
  bank["mode"] = mode;
  if (!bank["loop"].is<bool>()) bank["loop"] = true;
  JsonArray entries = bank["entries"].as<JsonArray>();
  if (entries.isNull()) {
    entries = bank["entries"].to<JsonArray>();
  }
  if (entries.size() > kBankMaxEntries) return "too many entries (max 32)";
  for (JsonObject entry : entries) {
    String entryKind = entry["kind"] | "";
    if (entryKind != "image" && entryKind != "generated" && entryKind != "blackout") {
      return "entry kind must be image, generated, or blackout";
    }
    int ref = entry["ref"] | 0;
    if (entryKind == "image") {
      const char* id = entry["id"] | "";
      if (!imageIdIsValidCString(id)) return "image entry needs a stable SD id";
    } else if (!bankEntryRefValid(bankEntryKindCode(entryKind.c_str()), ref)) {
      return "entry ref out of range";
    }
    if (entry["durationMs"].is<int>()) {
      entry["durationMs"] = (int)bankClampDurationMs(entry["durationMs"].as<int>());
    } else {
      // No override: the entry follows the bank default, including
      // after that default is changed.
      entry.remove("durationMs");
    }
  }
  return "";
}

static uint32_t bankHoldMs(JsonObject bank, JsonObject entry) {
  (void)bank;
  const uint32_t fallback = g_bankPlayback.intervalMs;
  if (entry["durationMs"].is<int>()) {
    return bankEntryDurationMs(fallback, 1, (uint32_t)entry["durationMs"].as<int>());
  }
  return bankClampDurationMs(fallback);
}

static bool ensureBanksReady() {
  if (!g_banksLoaded) loadBanks();
  return g_banksLoaded;
}

bool storageBanksReload() {
  g_banksLoaded = false;
  loadBanks();
  return g_banksLoaded;
}

bool storageBanksRewriteImage(const char* from, const char* to) {
  if (!from || !to || !ensureBanksReady()) return false;
  bool changed = false;
  for (JsonObject bank : g_banksDoc["banks"].as<JsonArray>()) {
    for (JsonObject entry : bank["entries"].as<JsonArray>()) {
      const char* id = entry["id"] | "";
      if (strcmp(id, from) == 0) {
        entry["id"] = to;
        changed = true;
      }
    }
  }
  if (!changed) return true;
  return saveBanks();
}

#include "src/storage_runtime.h"

static void sendBanksUnavailable() {
  server.send(503, "application/json",
              "{\"error\":\"SD banks unavailable; insert a card on the Teensy\"}");
}

// Cue one entry to the Teensy (UART 0x18) and mirror it to a paired
// poi through the existing ESP-NOW show state.
static bool sendBankPayload(const uint8_t* payload, uint8_t len) {
  if (g_teensyUart.commandAck(0x18, payload, len, 800) != kTeensyAckOk) {
    noteCutoffFromUart();
    return false;
  }
  noteCutoffFromUart();
  if (!_syncCommandInProgress) espNowSync.broadcastBankCue(payload, len);
  return true;
}

static bool sendBankEntry(JsonObject entry, uint8_t index, uint8_t count,
                          uint32_t durationMs) {
  const uint8_t kind = bankEntryKindCode(entry["kind"] | "blackout");
  const uint8_t ref = (uint8_t)(entry["ref"] | 0);
  const char* id = entry["id"] | "";
  const uint8_t idLen = (kind == kBankEntryImage) ? (uint8_t)strlen(id) : 0;
  uint8_t payload[kBankEntryHeaderBytes + kImageIdMaxLen];
  const uint8_t n = bankBuildEntryPayload(payload, sizeof(payload), kind, ref,
                                          index, count, durationMs, id, idLen);
  if (n == 0 || !sendBankPayload(payload, n)) return false;
  if (kind == kBankEntryBlackout) {
    state.currentMode = 0;
    state.currentIndex = 0;
  } else if (kind == kBankEntryImage) {
    state.currentMode = 1;
    state.currentIndex = 0;
  } else {
    state.currentMode = 2;
    state.currentIndex = ref;
  }
  return true;
}

static bool startBankEntry(uint8_t index) {
  JsonObject bank = g_playbackDoc.as<JsonObject>();
  JsonArray entries = bank["entries"].as<JsonArray>();
  if (index >= entries.size()) return false;
  JsonObject entry = entries[index].as<JsonObject>();
  const uint32_t durationMs = bankHoldMs(bank, entry);
  if (!sendBankEntry(entry, index, (uint8_t)entries.size(), durationMs)) {
    return false;
  }
  g_bankPlayback.index = index;
  g_bankPlayback.entryDurationMs = durationMs;
  g_bankPlayback.deadlineMs = millis() + durationMs;
  g_bankPlayback.remainingMs = durationMs;
  return true;
}

// Stop the local playback clock. sendStop also tells the Teensy to go
// black; callers that are about to send their own mode command pass
// false so the display switches straight to the new thing.
static void cancelBankPlayback(bool sendStop) {
  if (!g_bankPlayback.active) return;
  g_bankPlayback.active = false;
  g_bankPlayback.paused = false;
  g_bankPlayback.solo = false;
  if (sendStop) {
    uint8_t payload[1] = {kBankCmdStop};
    sendBankPayload(payload, 1);
  }
}

static void serviceBankPlayback() {
  if (!g_bankPlayback.active || g_bankPlayback.paused || g_bankPlayback.solo) return;
  if ((int32_t)(millis() - g_bankPlayback.deadlineMs) < 0) return;
  JsonObject bank = g_playbackDoc.as<JsonObject>();
  const uint8_t count = (uint8_t)bank["entries"].as<JsonArray>().size();
  int next = g_bankPlayback.randomMode
      ? bankRandomIndex(g_bankPlayback.index, count, esp_random())
      : bankNextIndexInOrder(g_bankPlayback.index, count, g_bankPlayback.loop);
  if (next < 0) {
    // Non-looping bank finished: stop on blackout.
    cancelBankPlayback(true);
    return;
  }
  if (!startBankEntry((uint8_t)next)) {
    // Teensy did not ack; retry shortly instead of spinning on UART.
    g_bankPlayback.deadlineMs = millis() + 1000;
  }
}

static void writePlaybackJson(JsonObject out) {
  out["active"] = g_bankPlayback.active;
  out["paused"] = g_bankPlayback.paused;
  out["solo"] = g_bankPlayback.solo;
  out["bankId"] = g_bankPlayback.bankId;
  out["bankName"] = g_bankPlayback.bankName;
  out["index"] = (int)g_bankPlayback.index;
  JsonObject bank = g_playbackDoc.as<JsonObject>();
  out["count"] = g_bankPlayback.active
      ? (int)bank["entries"].as<JsonArray>().size() : 0;
  out["entryDurationMs"] = (int)g_bankPlayback.entryDurationMs;
  uint32_t remaining = 0;
  if (g_bankPlayback.active && !g_bankPlayback.solo) {
    remaining = g_bankPlayback.paused
        ? g_bankPlayback.remainingMs
        : (uint32_t)max((int32_t)0, (int32_t)(g_bankPlayback.deadlineMs - millis()));
  }
  out["remainingMs"] = (int)remaining;
  out["mode"] = g_bankPlayback.randomMode ? "random" : "in-order";
  out["loop"] = g_bankPlayback.loop;
  out["intervalMs"] = (int)g_bankPlayback.intervalMs;
  if (g_bankPlayback.active) {
    JsonObject entry = bank["entries"].as<JsonArray>()[g_bankPlayback.index];
    out["entryName"] = entry["name"] | "";
  }
}

static void sendBanksJson() {
  JsonDocument doc;
  doc["banks"] = g_banksDoc["banks"];
  writePlaybackJson(doc["playback"].to<JsonObject>());
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleGetBanks() {
  if (!g_banksLoaded) loadBanks();
  sendBanksJson();
}

static bool parseJsonBody(JsonDocument& doc) {
  if (!server.hasArg("plain") || deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return false;
  }
  return true;
}

void handleCreateBank() {
  if (!ensureBanksReady()) {
    sendBanksUnavailable();
    return;
  }
  JsonDocument body;
  if (!parseJsonBody(body)) return;
  JsonArray banks = g_banksDoc["banks"].as<JsonArray>();
  if (banks.size() >= kBankMaxBanks) {
    server.send(400, "application/json", "{\"error\":\"too many banks (max 16)\"}");
    return;
  }
  JsonObject bank = banks.add<JsonObject>();
  bank["id"] = "bank-" + String(millis(), HEX) + "-" + String(esp_random() & 0xFFFF, HEX);
  bank["name"] = body["name"] | "New bank";
  bank["intervalMs"] = (int)kBankDefaultIntervalMs;
  bank["mode"] = "in-order";
  bank["loop"] = true;
  bank["version"] = 1;
  bank["entries"].to<JsonArray>();
  String error = normalizeBank(bank);
  if (!_syncCommandInProgress && !storagePrepareLocalChange(kStoreKindBanks, "banks")) {
    banks.remove(banks.size() - 1);
    server.send(500, "application/json", "{\"error\":\"could not record bank sync\"}");
    return;
  }
  if (error.length() > 0 || !saveBanks()) {
    banks.remove(banks.size() - 1);
    server.send(500, "application/json", "{\"error\":\"could not save bank\"}");
    return;
  }
  if (!_syncCommandInProgress && !storageAfterLocalChange(kStoreKindBanks, "banks", false)) {
    banks.remove(banks.size() - 1);
    saveBanks();
    g_storageLoaded = false;
    storageLoadManifest();
    server.send(500, "application/json", "{\"error\":\"could not record bank sync\"}");
    return;
  }
  JsonDocument doc;
  doc["status"] = "ok";
  doc["bank"] = bank;
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSaveBank() {
  if (!ensureBanksReady()) {
    sendBanksUnavailable();
    return;
  }
  JsonDocument body;
  if (!parseJsonBody(body)) return;
  JsonObject incoming = body["bank"].as<JsonObject>();
  if (incoming.isNull()) {
    server.send(400, "application/json", "{\"error\":\"bank object required\"}");
    return;
  }
  String id = incoming["id"] | "";
  JsonObject existing = findBank(id);
  if (existing.isNull()) {
    server.send(404, "application/json", "{\"error\":\"bank not found\"}");
    return;
  }
  // Validate on a copy so a bad edit cannot corrupt the saved bank.
  JsonDocument copy;
  copy.set(incoming);
  String error = normalizeBank(copy.as<JsonObject>());
  if (error.length() > 0) {
    server.send(400, "application/json", "{\"error\":\"" + error + "\"}");
    return;
  }
  const int version = (existing["version"] | 1) + 1;
  JsonDocument previous;
  previous.set(g_banksDoc);
  if (!_syncCommandInProgress && !storagePrepareLocalChange(kStoreKindBanks, "banks")) {
    server.send(500, "application/json", "{\"error\":\"could not record bank sync\"}");
    return;
  }
  existing.set(copy.as<JsonObject>());
  existing["id"] = id;
  existing["version"] = version;
  if (!saveBanks()) {
    g_banksDoc.set(previous);
    server.send(500, "application/json", "{\"error\":\"could not save bank\"}");
    return;
  }
  if (!_syncCommandInProgress && !storageAfterLocalChange(kStoreKindBanks, "banks", false)) {
    g_banksDoc.set(previous);
    saveBanks();
    g_storageLoaded = false;
    storageLoadManifest();
    server.send(500, "application/json", "{\"error\":\"could not record bank sync\"}");
    return;
  }
  JsonDocument doc;
  doc["status"] = "ok";
  doc["bank"] = existing;
  writePlaybackJson(doc["playback"].to<JsonObject>());
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleDeleteBank() {
  if (!ensureBanksReady()) {
    sendBanksUnavailable();
    return;
  }
  JsonDocument body;
  if (!parseJsonBody(body)) return;
  String id = body["id"] | "";
  JsonArray banks = g_banksDoc["banks"].as<JsonArray>();
  for (size_t i = 0; i < banks.size(); i++) {
    if (id == (banks[i]["id"] | "")) {
      const bool wasPlaying = g_bankPlayback.active && g_bankPlayback.bankId == id;
      JsonDocument previous;
      previous.set(g_banksDoc);
      if (!_syncCommandInProgress && !storagePrepareLocalChange(kStoreKindBanks, "banks")) {
        server.send(500, "application/json", "{\"error\":\"could not record bank sync\"}");
        return;
      }
      banks.remove(i);
      if (!saveBanks()) {
        g_banksDoc.set(previous);
        server.send(500, "application/json", "{\"error\":\"could not save banks\"}");
        return;
      }
      if (!_syncCommandInProgress && !storageAfterLocalChange(kStoreKindBanks, "banks", false)) {
        g_banksDoc.set(previous);
        saveBanks();
        g_storageLoaded = false;
        storageLoadManifest();
        server.send(500, "application/json", "{\"error\":\"could not record bank sync\"}");
        return;
      }
      if (wasPlaying) cancelBankPlayback(true);
      sendBanksJson();
      return;
    }
  }
  server.send(404, "application/json", "{\"error\":\"bank not found\"}");
}

void handlePlayBank() {
  if (!ensureBanksReady()) {
    sendBanksUnavailable();
    return;
  }
  JsonDocument body;
  if (!parseJsonBody(body)) return;
  JsonObject bank = findBank(body["id"] | "");
  if (bank.isNull()) {
    server.send(404, "application/json", "{\"error\":\"bank not found\"}");
    return;
  }
  if (bank["entries"].as<JsonArray>().size() == 0) {
    server.send(400, "application/json", "{\"error\":\"bank is empty\"}");
    return;
  }
  // Snapshot: edits while playing save to the bank, not this playback.
  g_playbackDoc.clear();
  g_playbackDoc.set(bank);
  g_bankPlayback.active = true;
  g_bankPlayback.paused = false;
  g_bankPlayback.solo = false;
  g_bankPlayback.bankId = bank["id"] | "";
  g_bankPlayback.bankName = bank["name"] | "";
  g_bankPlayback.randomMode = String(bank["mode"] | "in-order") == "random";
  g_bankPlayback.loop = bank["loop"] | true;
  g_bankPlayback.intervalMs =
      bankClampDurationMs(bank["intervalMs"] | (int)kBankDefaultIntervalMs);
  const uint8_t count = (uint8_t)bank["entries"].as<JsonArray>().size();
  const uint8_t first = g_bankPlayback.randomMode
      ? (uint8_t)(esp_random() % count) : 0;
  if (!startBankEntry(first)) {
    g_bankPlayback.active = false;
    server.send(504, "application/json",
                "{\"error\":\"Teensy did not acknowledge the command\"}");
    return;
  }
  sendBanksJson();
}

void handleBankControl() {
  JsonDocument body;
  if (!parseJsonBody(body)) return;
  String action = body["action"] | "";
  if (action == "stop") {
    cancelBankPlayback(true);
    sendBanksJson();
    return;
  }
  if (!g_bankPlayback.active) {
    server.send(400, "application/json", "{\"error\":\"no bank is playing\"}");
    return;
  }
  // Live overrides apply from the next entry boundary.
  if (body["mode"].is<const char*>()) {
    g_bankPlayback.randomMode = String(body["mode"] | "in-order") == "random";
  }
  if (body["loop"].is<bool>()) g_bankPlayback.loop = body["loop"];
  if (body["intervalMs"].is<int>()) {
    g_bankPlayback.intervalMs = bankClampDurationMs(body["intervalMs"].as<int>());
  }
  JsonObject bank = g_playbackDoc.as<JsonObject>();
  const uint8_t count = (uint8_t)bank["entries"].as<JsonArray>().size();
  if (action == "pause" && !g_bankPlayback.paused) {
    g_bankPlayback.remainingMs =
        (uint32_t)max((int32_t)0, (int32_t)(g_bankPlayback.deadlineMs - millis()));
    g_bankPlayback.paused = true;
    uint8_t payload[1] = {kBankCmdPause};
    sendBankPayload(payload, 1);
  } else if (action == "resume" && g_bankPlayback.paused) {
    g_bankPlayback.paused = false;
    g_bankPlayback.deadlineMs = millis() + g_bankPlayback.remainingMs;
    uint8_t payload[1] = {kBankCmdResume};
    sendBankPayload(payload, 1);
  } else if (action == "next" || action == "prev") {
    int next = -1;
    if (action == "next") {
      next = g_bankPlayback.randomMode
          ? bankRandomIndex(g_bankPlayback.index, count, esp_random())
          : bankNextIndexInOrder(g_bankPlayback.index, count, true);
    } else {
      next = bankPrevIndexInOrder(g_bankPlayback.index, count, true);
    }
    g_bankPlayback.paused = false;
    if (next < 0 || !startBankEntry((uint8_t)next)) {
      server.send(504, "application/json",
                  "{\"error\":\"Teensy did not acknowledge the command\"}");
      return;
    }
  } else if (action != "pause" && action != "resume" && action != "settings") {
    server.send(400, "application/json", "{\"error\":\"unknown action\"}");
    return;
  }
  sendBanksJson();
}

// Quick access: play one generated/blackout pattern solo, outside a bank.
void handleBankSolo() {
  JsonDocument body;
  if (!parseJsonBody(body)) return;
  JsonObject entry = body["entry"].as<JsonObject>();
  const char* kind = entry["kind"] | "";
  const bool imageOk = strcmp(kind, "image") == 0 &&
                       imageIdIsValidCString(entry["id"] | "");
  const bool otherOk = strcmp(kind, "image") != 0 &&
                       bankEntryRefValid(bankEntryKindCode(kind), entry["ref"] | -1);
  if (entry.isNull() || (!imageOk && !otherOk)) {
    server.send(400, "application/json", "{\"error\":\"valid entry required\"}");
    return;
  }
  g_playbackDoc.clear();
  JsonObject bank = g_playbackDoc.to<JsonObject>();
  JsonArray entries = bank["entries"].to<JsonArray>();
  entries.add(entry);
  g_bankPlayback.active = true;
  g_bankPlayback.paused = false;
  g_bankPlayback.solo = true;
  g_bankPlayback.bankId = "";
  g_bankPlayback.bankName = entry["name"] | "Quick access";
  g_bankPlayback.randomMode = false;
  g_bankPlayback.loop = true;
  g_bankPlayback.intervalMs = kBankDefaultIntervalMs;
  if (!startBankEntry(0)) {
    g_bankPlayback.active = false;
    server.send(504, "application/json",
                "{\"error\":\"Teensy did not acknowledge the command\"}");
    return;
  }
  sendBanksJson();
}

void setup() {
  // Initialize Serial for debugging
  Serial.begin(115200);
  delay(1000);
  Serial.println("\n\nESP32 Nebula Poi Controller Starting...");
  logMemoryHeadroom("boot");
  
  // Initialize Teensy Serial. All later writes go through g_teensyUart.
  TEENSY_SERIAL.begin(SERIAL_BAUD, SERIAL_8N1, SERIAL_RX_PIN, SERIAL_TX_PIN);
  g_teensyUart.begin(TEENSY_SERIAL);
  ensureUploadBuffers();
  espNowSync.ensureImageBuffers();
  logMemoryHeadroom("after staging buffers");
  
  // Initialize SPIFFS for web files
  if (!SPIFFS.begin(true)) {
    Serial.println("SPIFFS Mount Failed");
    return;
  }
  Serial.println("SPIFFS Mounted");
  loadBanks();
  
  // Load device configuration
  loadDeviceConfig();
  Serial.print("Device ID: ");
  Serial.println(deviceConfig.deviceId);
  Serial.print("Device Name: ");
  Serial.println(deviceConfig.deviceName);
  
  // Initialize BLE Bridge (before WiFi to avoid conflicts)
  #ifdef BLE_ENABLED
  bleBridge = new BLEBridge(&g_teensyUart);
  bleBridge->setup();
  Serial.println("BLE Bridge initialized");
  logMemoryHeadroom("after BLE");
  #endif
  
  // Initialize WiFi Access Point
  setupWiFi();
  logMemoryHeadroom("after WiFi");

  // Initialize ESP-NOW multi-poi sync (must be after WiFi init)
  setupESPNowSync();
  logMemoryHeadroom("after ESP-NOW");

  // Initialize web server
  setupWebServer();
  logMemoryHeadroom("after web server");

  // Initialize mDNS
  mdnsHostname = "povpoi-" + deviceConfig.deviceId.substring(deviceConfig.deviceId.length() - 6);
  mdnsHostname.replace(":", "");
  if (MDNS.begin(mdnsHostname.c_str())) {
    mdnsStarted = true;
    Serial.printf("mDNS responder started: http://%s.local\n", mdnsHostname.c_str());
    // Add service for discovery - advertises on both AP and STA interfaces
    MDNS.addService("povpoi", "tcp", 80);
    MDNS.addServiceTxt("povpoi", "tcp", "deviceId", deviceConfig.deviceId.c_str());
    MDNS.addServiceTxt("povpoi", "tcp", "deviceName", deviceConfig.deviceName.c_str());
  }
  
  // Initialize system state
  state.currentMode = 0;
  state.currentIndex = 0;
  state.brightness = 128;
  state.frameRate = 50;
  state.cachedFrameDelay = cachedFrameDelayFromFps(state.frameRate);
  state.connected = false;
  state.lastSync = 0;
  state.lastDiscovery = 0;
  state.sdCardPresent = false;
  state.powerMode = 1;  // Start in balanced mode (matches JS default)
  state.imageCount = 0;
  state.nextImageSlot = 5;  // Start uploads at slot 5 (0-4 are preloaded demo images)
  
  Serial.println("ESP32 Nebula Poi Controller Ready!");
  Serial.print("IP Address: ");
  Serial.println(WiFi.softAPIP());
  logMemoryHeadroom("ready");
}

void loop() {
  // Handle BLE communications
  #ifdef BLE_ENABLED
  if (bleBridge) {
    bleBridge->loop();
  }
  #endif
  
  server.handleClient();
  serviceBankPlayback();
  pollSelfTestUsb();

  // ESP-NOW sync loop (heartbeats, time sync, peer timeouts)
  espNowSync.loop();
  storageLoop();

  // Check Teensy connection periodically
  static unsigned long lastCheck = 0;
  if (millis() - lastCheck > 5000) {
    lastCheck = millis();
    checkTeensyConnection();
    // Keep sync heartbeat state up to date
    espNowSync.setLocalState(state.currentMode, state.currentIndex,
                             state.brightness, state.frameRate);
  }
  
  // Periodic peer discovery
  if (millis() - state.lastDiscovery > PEER_DISCOVERY_INTERVAL) {
    state.lastDiscovery = millis();
    discoverPeers();
  }
  
}

void onWiFiEvent(WiFiEvent_t event) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      Serial.printf("STA connected! IP: %s (network: %s)\n",
                     WiFi.localIP().toString().c_str(), staSsid.c_str());
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      if (staSsid.length() > 0) {
        Serial.println("STA disconnected, reconnecting...");
        WiFi.begin(staSsid.c_str(), staPassword.c_str());
      } else {
        Serial.println("STA disconnected; reconnect skipped (no configured STA credentials).");
      }
      break;
    default:
      break;
  }
}

void setupWiFi() {
  Serial.println("Starting Access Point (AP+STA)...");
  
  WiFi.onEvent(onWiFiEvent);
  
  // AP+STA: AP for direct connection (POV-POI-WiFi), STA to connect to existing network
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP(ssid, password);
  
  // Configure AP IP (192.168.4.1 is default)
  IPAddress local_IP(192, 168, 4, 1);
  IPAddress gateway(192, 168, 4, 1);
  IPAddress subnet(255, 255, 255, 0);
  WiFi.softAPConfig(local_IP, gateway, subnet);
  
  Serial.print("AP IP address: ");
  Serial.println(WiFi.softAPIP());
  Serial.print("AP SSID: ");
  Serial.println(ssid);
  
  // If we have saved STA credentials, try to connect to that network (non-blocking)
  if (staSsid.length() > 0) {
    Serial.printf("Connecting to saved network: %s\n", staSsid.c_str());
    WiFi.begin(staSsid.c_str(), staPassword.c_str());
  }
}

void setupWebServer() {
  // Main page
  server.on("/", HTTP_GET, handleRoot);
  
  // API endpoints
  server.on("/api/status", HTTP_GET, handleStatus);
  server.on("/api/battery", HTTP_GET, handleBattery);
  server.on("/api/battery/config", HTTP_GET, handleGetBatteryConfig);
  server.on("/api/battery/config", HTTP_POST, handleSetBatteryConfig);
  server.on("/api/spin", HTTP_GET, handleSpin);
  server.on("/api/spin/config", HTTP_GET, handleGetSpinConfig);
  server.on("/api/spin/config", HTTP_POST, handleSetSpinConfig);
  server.on("/api/selftest", HTTP_GET, handleGetSelfTest);
  server.on("/api/selftest", HTTP_POST, handleRunSelfTest);
  server.on("/api/mode", HTTP_POST, handleSetMode);
  server.on("/api/brightness", HTTP_POST, handleSetBrightness);
  server.on("/api/framerate", HTTP_POST, handleSetFrameRate);
  server.on("/api/power/mode", HTTP_POST, handlePowerMode);
  server.on("/api/pattern", HTTP_POST, handleUploadPattern);
  server.on("/api/sequence", HTTP_POST, handleUploadSequence);
  server.on("/api/banks", HTTP_GET, handleGetBanks);
  server.on("/api/banks/create", HTTP_POST, handleCreateBank);
  server.on("/api/banks/save", HTTP_POST, handleSaveBank);
  server.on("/api/banks/delete", HTTP_POST, handleDeleteBank);
  server.on("/api/banks/play", HTTP_POST, handlePlayBank);
  server.on("/api/banks/control", HTTP_POST, handleBankControl);
  server.on("/api/banks/solo", HTTP_POST, handleBankSolo);
  server.on("/api/sd/starters", HTTP_POST, handleInstallStarters);
  server.on("/api/image", HTTP_POST, 
    []() { 
      // Final response sent in handleUploadImage after upload completes
    },
    handleUploadImage);
  server.on("/api/live", HTTP_POST, handleLiveFrame);
  
  // Sync API endpoints
  server.on("/api/sync/status", HTTP_GET, handleSyncStatus);
  server.on("/api/sync/discover", HTTP_POST, handleSyncDiscover);
  server.on("/api/sync/data", HTTP_GET, handleSyncData);
  
  // Device configuration endpoints
  server.on("/api/device/config", HTTP_GET, handleDeviceConfig);
  server.on("/api/device/config", HTTP_POST, handleDeviceConfigUpdate);
  server.on("/api/hardware/leds", HTTP_GET,  handleGetLEDConfig);
  server.on("/api/hardware/leds", HTTP_POST, handleSetLEDConfig);
  
  // WiFi network (STA) configuration - connect to existing network for web UI access
  server.on("/api/wifi/status", HTTP_GET, handleWifiStatus);
  server.on("/api/wifi/scan", HTTP_GET, handleWifiScan);
  server.on("/api/wifi/connect", HTTP_POST, handleWifiConnect);
  server.on("/api/wifi/disconnect", HTTP_POST, handleWifiDisconnect);

  // ESP-NOW multi-poi sync endpoints
  // Future UI controls, not built on this page: pairing-window countdown,
  // leader/follower/solo role, and the show sequence number. GET
  // /api/multipoi/status already returns them.
  server.on("/api/multipoi/status", HTTP_GET, handleMultiPoiStatus);
  server.on("/api/multipoi/pair", HTTP_POST, handleMultiPoiPair);
  server.on("/api/multipoi/unpair", HTTP_POST, handleMultiPoiUnpair);
  server.on("/api/multipoi/syncmode", HTTP_POST, handleMultiPoiSyncMode);
  server.on("/api/multipoi/peercmd", HTTP_POST, handleMultiPoiPeerCmd);
  
  // SD card management endpoints
  server.on("/api/sd/list", HTTP_GET, handleSDList);
  server.on("/api/sd/info", HTTP_GET, handleSDInfo);
  server.on("/api/sd/delete", HTTP_POST, handleSDDelete);
  server.on("/api/sd/rename", HTTP_POST, handleSDRename);
  server.on("/api/sd/load", HTTP_POST, handleSDLoad);
  server.on("/api/storage/sync", HTTP_GET, handleStorageSync);
  server.on("/api/sd/pattern/list", HTTP_GET, handleSDPatternList);
  server.on("/api/sd/pattern/save", HTTP_POST, handleSDPatternSave);
  server.on("/api/sd/pattern/load", HTTP_POST, handleSDPatternLoad);
  
  // PWA support
  server.on("/manifest.json", HTTP_GET, handleManifest);
  server.on("/sw.js", HTTP_GET, handleServiceWorker);
  
  server.onNotFound(handleNotFound);
  
  server.enableCORS(true);
  server.begin();
  Serial.println("Web server started");
}

static const char rootPage[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="en">
<head>
    <meta charset="UTF-8">
    <meta name="viewport" content="width=device-width, initial-scale=1.0, maximum-scale=1.0, user-scalable=no">
    <meta name="theme-color" content="#0f172a">
    <meta name="mobile-web-app-capable" content="yes">
    <meta name="apple-mobile-web-app-capable" content="yes">
    <meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
    <meta name="apple-mobile-web-app-title" content="Nebula Poi">
    <link rel="manifest" href="/manifest.json">
    <title>Nebula Poi Controller</title>
    <style>
        *{margin:0;padding:0;box-sizing:border-box}
        body{font-family:'Segoe UI',system-ui,-apple-system,sans-serif;background:#020617;color:#e2e8f0;min-height:100vh;font-size:14px;line-height:1.5;overflow-x:hidden}
        .app{display:flex;flex-direction:column;min-height:100vh}

        /* Top Navigation */
        .topnav{background:#0f172a;border-bottom:1px solid #1e293b;padding:0;position:sticky;top:0;z-index:50;overflow-x:auto;-webkit-overflow-scrolling:touch}
        .topnav-inner{display:flex;align-items:center;min-width:max-content}
        .brand{padding:12px 20px;display:flex;align-items:center;gap:10px;border-right:1px solid #1e293b;flex-shrink:0}
        .brand-icon{width:28px;height:28px;background:linear-gradient(135deg,#06b6d4,#a855f7);border-radius:8px;display:flex;align-items:center;justify-content:center;font-size:14px;font-weight:900;color:#fff}
        .brand h1{font-size:16px;font-weight:800;background:linear-gradient(90deg,#06b6d4,#a855f7);-webkit-background-clip:text;-webkit-text-fill-color:transparent;white-space:nowrap}
        .brand sub{font-size:9px;color:#475569;font-family:monospace;display:block}
        .nav-tabs{display:flex;gap:0;flex:1}
        .nav-tab{padding:14px 18px;color:#64748b;font-size:11px;font-weight:700;text-transform:uppercase;letter-spacing:.08em;cursor:pointer;border:none;background:none;white-space:nowrap;transition:all .2s;border-bottom:2px solid transparent;position:relative}
        .nav-tab:hover{color:#cbd5e1;background:rgba(30,41,59,.5)}
        .nav-tab.active{color:#06b6d4;border-bottom-color:#06b6d4;background:rgba(6,182,212,.05)}
        .status-dot{position:absolute;top:10px;right:10px;width:6px;height:6px;border-radius:50%;background:#ef4444}
        .status-dot.on{background:#22c55e;animation:pulse 2s infinite}
        @keyframes pulse{0%,100%{opacity:1}50%{opacity:.4}}

        /* Main Content */
        .main{flex:1;padding:16px;max-width:900px;margin:0 auto;width:100%}
        .tab-content{display:none;animation:fadeIn .3s ease}
        .tab-content.active{display:block}
        @keyframes fadeIn{from{opacity:0;transform:translateY(8px)}to{opacity:1;transform:none}}

        /* Cards */
        .card{background:#0f172a;border:1px solid #1e293b;border-radius:16px;padding:20px;margin-bottom:16px}
        .card-header{display:flex;align-items:center;justify-content:space-between;margin-bottom:16px}
        .card-title{font-size:11px;font-weight:800;text-transform:uppercase;letter-spacing:.1em;color:#64748b;display:flex;align-items:center;gap:8px}
        .card-title .dot{width:8px;height:8px;border-radius:50%}
        h2{font-size:13px;font-weight:800;text-transform:uppercase;letter-spacing:.1em;color:#94a3b8;margin-bottom:14px}

        /* Status Banner */
        .status-banner{display:flex;gap:12px;flex-wrap:wrap;margin-bottom:16px}
        .stat-chip{background:#1e293b;border:1px solid #334155;border-radius:10px;padding:10px 16px;flex:1;min-width:120px;display:flex;flex-direction:column;gap:2px}
        .stat-label{font-size:9px;font-weight:800;text-transform:uppercase;letter-spacing:.12em;color:#64748b}
        .stat-value{font-size:16px;font-weight:800;color:#e2e8f0;font-family:monospace}
        .stat-value.ok{color:#22c55e}
        .stat-value.err{color:#ef4444}
        .stat-value.cyan{color:#06b6d4}

        /* LED Preview */
        .led-strip{display:flex;gap:3px;padding:12px;background:#000;border-radius:12px;border:1px solid #1e293b;overflow-x:auto}
        .led{width:18px;height:36px;border-radius:4px;background:#111827;transition:background .15s;flex-shrink:0}

        /* Controls */
        .ctrl{margin-bottom:16px}
        .ctrl label{display:flex;justify-content:space-between;align-items:center;font-size:11px;font-weight:700;color:#94a3b8;text-transform:uppercase;letter-spacing:.08em;margin-bottom:8px}
        .ctrl label span{color:#06b6d4;font-family:monospace;font-size:13px}
        input[type=range]{-webkit-appearance:none;width:100%;height:6px;background:#1e293b;border-radius:3px;outline:none;cursor:pointer}
        input[type=range]::-webkit-slider-thumb{-webkit-appearance:none;width:22px;height:22px;border-radius:50%;background:#06b6d4;cursor:pointer;border:2px solid #0f172a;box-shadow:0 0 8px rgba(6,182,212,.4)}
        input[type=range]::-moz-range-thumb{width:22px;height:22px;border-radius:50%;background:#06b6d4;cursor:pointer;border:2px solid #0f172a}
        select,input[type=number],input[type=file]{width:100%;padding:10px 14px;background:#0f172a;border:1px solid #334155;border-radius:10px;color:#e2e8f0;font-size:14px;outline:none;transition:border .2s}
        select:focus,input[type=number]:focus{border-color:#06b6d4}
        input[type=color]{width:100%;height:48px;border:1px solid #334155;border-radius:10px;background:#0f172a;cursor:pointer;padding:4px}

        /* Buttons */
        .btn{display:inline-flex;align-items:center;justify-content:center;gap:8px;padding:12px 20px;border:none;border-radius:12px;font-size:12px;font-weight:700;text-transform:uppercase;letter-spacing:.06em;cursor:pointer;transition:all .2s;min-height:44px;width:100%;color:#fff}
        .btn:active{transform:scale(.97)}
        .btn-primary{background:linear-gradient(135deg,#06b6d4,#a855f7)}
        .btn-primary:hover{box-shadow:0 4px 20px rgba(6,182,212,.3)}
        .btn-green{background:#16a34a}
        .btn-green:hover{background:#22c55e}
        .btn-red{background:#dc2626}
        .btn-red:hover{background:#ef4444}
        .btn-slate{background:#334155;color:#e2e8f0}
        .btn-slate:hover{background:#475569}
        .btn-sm{padding:8px 14px;font-size:11px;min-height:36px;border-radius:8px}
        .btn-ghost{background:transparent;border:1px solid #334155;color:#94a3b8}
        .btn-ghost:hover{border-color:#64748b;color:#e2e8f0}
        .btn-icon{width:auto;padding:8px 12px}

        /* Pattern Grid */
        .pgrid{display:grid;grid-template-columns:repeat(auto-fill,minmax(100px,1fr));gap:8px}
        .pbtn{padding:14px 8px;background:#1e293b;border:1px solid #334155;color:#cbd5e1;cursor:pointer;border-radius:10px;transition:all .2s;font-size:12px;font-weight:600;text-align:center;min-height:44px}
        .pbtn:hover{border-color:#06b6d4;background:rgba(6,182,212,.1);color:#06b6d4;transform:translateY(-1px)}
        .pbtn.active{border-color:#06b6d4;background:rgba(6,182,212,.15);color:#06b6d4;box-shadow:0 0 12px rgba(6,182,212,.2)}
        .pbtn-audio{background:linear-gradient(135deg,var(--g1),var(--g2));border:none;color:#fff;font-weight:700}
        .pbtn-audio:hover{transform:translateY(-2px);box-shadow:0 4px 16px rgba(0,0,0,.3)}

        /* Two-column layout */
        .grid2{display:grid;grid-template-columns:1fr 1fr;gap:12px}
        .grid3{display:grid;grid-template-columns:repeat(3,1fr);gap:8px}
        .flex-row{display:flex;gap:10px}
        .flex-1{flex:1}

        /* Canvas */
        .draw-canvas{width:100%;height:200px;border:1px solid #334155;border-radius:12px;background:#000;cursor:crosshair;touch-action:none}

        /* Checkbox */
        .chk{display:flex;align-items:center;gap:8px;font-size:13px;color:#94a3b8;cursor:pointer}
        .chk input{width:18px;height:18px;accent-color:#06b6d4;cursor:pointer}

        /* Sync Section */
        .sync-info{background:#1e293b;border:1px solid #334155;border-radius:10px;padding:14px;margin-bottom:14px;font-size:13px;color:#94a3b8}
        .sync-info strong{color:#e2e8f0}
        .peer-item{display:flex;justify-content:space-between;align-items:center;padding:10px 14px;margin:6px 0;background:#1e293b;border-radius:10px;border-left:3px solid var(--pc,#64748b)}
        .peer-item .name{font-weight:700;color:#e2e8f0;font-size:13px}
        .peer-item .meta{font-size:11px;color:#64748b}
        .peer-panel{background:#1e293b;border:1px solid #334155;border-radius:12px;padding:16px;margin-bottom:12px}
        .peer-panel .peer-title{font-weight:700;color:#a855f7;margin-bottom:10px;font-size:13px}

        /* SD Card */
        .sd-file{display:flex;justify-content:space-between;align-items:center;padding:10px 14px;margin:4px 0;background:#1e293b;border-radius:8px}
        .sd-file .fname{flex:1;font-size:13px;color:#cbd5e1;font-family:monospace}
        .sd-file .actions{display:flex;gap:6px}

        /* Toast / Notification */
        .toast{position:fixed;bottom:20px;left:50%;transform:translateX(-50%);background:#1e293b;border:1px solid #334155;border-radius:12px;padding:12px 24px;font-size:13px;color:#e2e8f0;box-shadow:0 8px 32px rgba(0,0,0,.5);z-index:100;display:none;animation:slideUp .3s ease}
        @keyframes slideUp{from{opacity:0;transform:translate(-50%,20px)}to{opacity:1;transform:translate(-50%,0)}}

        /* PWA Install */
        #installButton{display:none;position:fixed;bottom:20px;right:20px;z-index:60;background:#16a34a;color:#fff;border:none;padding:12px 20px;border-radius:50px;box-shadow:0 4px 16px rgba(0,0,0,.4);cursor:pointer;font-weight:700;font-size:13px;min-height:auto;width:auto}

        /* Scrollbar */
        ::-webkit-scrollbar{width:6px;height:6px}
        ::-webkit-scrollbar-track{background:#0f172a}
        ::-webkit-scrollbar-thumb{background:#334155;border-radius:3px}

        /* Responsive */
        @media(max-width:640px){
            .topnav-inner{padding-right:8px}
            .brand{padding:10px 14px}
            .brand h1{font-size:14px}
            .nav-tab{padding:12px 12px;font-size:10px}
            .main{padding:10px}
            .card{padding:14px;border-radius:12px}
            .pgrid{grid-template-columns:repeat(2,1fr)}
            .grid2{grid-template-columns:1fr}
            .status-banner{flex-direction:column}
            .stat-chip{min-width:auto}
        }
    </style>
</head>
<body>
<div class="app">
    <!-- PWA Install -->
    <button id="installButton">Install App</button>

    <!-- Top Navigation -->
    <nav class="topnav">
        <div class="topnav-inner">
            <div class="brand">
                <div class="brand-icon">N</div>
                <div><h1>Nebula Poi</h1><sub>ESP32-S3 | POV-POI-WiFi</sub></div>
            </div>
            <div class="nav-tabs" id="nav-tabs">
                <button class="nav-tab active" data-tab="dashboard">Dashboard<span class="status-dot" id="conn-dot"></span></button>
                <button class="nav-tab" data-tab="patterns">Patterns</button>
                <button class="nav-tab" data-tab="imagelab">Image Lab</button>
                <button class="nav-tab" data-tab="livedraw">Live Draw</button>
                <button class="nav-tab" data-tab="sync">Multi-Poi</button>
                <button class="nav-tab" data-tab="sdcard">SD Card</button>
                <button class="nav-tab" data-tab="settings">Settings</button>
            </div>
        </div>
    </nav>

    <div class="main">
        <!-- ===== DASHBOARD TAB ===== -->
        <div class="tab-content active" id="tab-dashboard">
            <!-- Status Banner -->
            <div class="status-banner">
                <div class="stat-chip">
                    <div class="stat-label">Connection</div>
                    <div class="stat-value" id="conn-status">--</div>
                </div>
                <div class="stat-chip">
                    <div class="stat-label">Mode</div>
                    <div class="stat-value cyan" id="mode-display">Idle</div>
                </div>
                <div class="stat-chip">
                    <div class="stat-label">Brightness</div>
                    <div class="stat-value" id="bright-display">128</div>
                </div>
                <div class="stat-chip">
                    <div class="stat-label">FPS</div>
                    <div class="stat-value" id="fps-display">50</div>
                </div>
                <div class="stat-chip">
                    <div class="stat-label">Battery</div>
                    <div class="stat-value" id="battery-display">--</div>
                </div>
                <div class="stat-chip">
                    <div class="stat-label">Spin</div>
                    <div class="stat-value" id="spin-display">--</div>
                </div>
            </div>

            <div class="card" id="battery-card">
                <div class="card-title"><span class="dot" style="background:#22c55e"></span> Pack limits</div>
                <p id="battery-note" style="color:#94a3b8;font-size:12px;margin-bottom:10px">Warning caps brightness. Cutoff blanks the LEDs and holds the buck off until a power cycle. A reading under 6 V is not a pack.</p>
                <div class="grid2" style="margin-bottom:10px">
                    <label style="font-size:11px;color:#94a3b8">Warn V<input id="bat-warn" type="number" min="6.01" max="12.6" step="0.01" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px"></label>
                    <label style="font-size:11px;color:#94a3b8">Critical V<input id="bat-crit" type="number" min="6.01" max="12.6" step="0.01" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px"></label>
                    <label style="font-size:11px;color:#94a3b8">Cutoff V<input id="bat-cut" type="number" min="6.01" max="12.6" step="0.01" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px"></label>
                    <label style="font-size:11px;color:#94a3b8">Capacity mAh<input id="bat-mah" type="number" min="100" max="20000" step="1" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px"></label>
                </div>
                <label style="display:flex;align-items:center;gap:8px;font-size:12px;margin-bottom:10px"><input id="bat-en" type="checkbox"> Cutoff enabled (Teensy pin 2, buck EN)</label>
                <button class="btn btn-primary" onclick="saveBatteryConfig()">Save pack limits</button>
                <p id="bat-msg" style="font-size:12px;margin-top:8px;color:#94a3b8"></p>
            </div>

            <div class="card" id="spin-card">
                <div class="card-title"><span class="dot" style="background:#38bdf8"></span> Spin timing</div>
                <p id="spin-note" style="color:#94a3b8;font-size:12px;margin-bottom:10px">Each image column keeps a fixed angle, and the picture tiles around the circle. It is not stretched to fill one revolution. Under the minimum rate, or with no sensor, the frame-rate slider stays in charge. Axis Z assumes the board is parallel to the spin plane.</p>
                <div id="spin-readout" style="font-family:ui-monospace,monospace;font-size:18px;color:#e2e8f0;margin-bottom:8px">--</div>
                <div class="grid2" style="margin-bottom:10px">
                    <label style="font-size:11px;color:#94a3b8">Radius (cm)<input id="spin-radius" type="number" min="10" max="150" step="1" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px" oninput="applyAutoPitch()"></label>
                    <label style="font-size:11px;color:#94a3b8">Degrees / column<input id="spin-deg" type="number" min="0.2" max="10" step="0.01" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px"></label>
                    <label style="font-size:11px;color:#94a3b8">Min rate (deg/s)<input id="spin-min" type="number" min="30" max="1500" step="1" style="width:100%;margin-top:4px;padding:8px;background:#020617;color:#e2e8f0;border:1px solid #334155;border-radius:8px"></label>
                </div>
                <label style="display:flex;align-items:center;gap:8px;font-size:12px;margin-bottom:8px"><input id="spin-auto" type="checkbox" onchange="applyAutoPitch()"> Auto: one column equals the LED pitch at this radius</label>
                <label style="display:flex;align-items:center;gap:8px;font-size:12px;margin-bottom:10px"><input id="spin-en" type="checkbox"> Match column timing to spin speed</label>
                <p id="spin-axis" style="font-size:11px;color:#64748b;margin-bottom:10px"></p>
                <button class="btn btn-primary" onclick="saveSpinConfig()">Save spin settings</button>
                <p id="spin-msg" style="font-size:12px;margin-top:8px;color:#94a3b8"></p>
            </div>

            <div class="card" id="selftest-card">
                <div class="card-title"><span class="dot" style="background:#f59e0b"></span> Bring-up self-test</div>
                <p style="color:#94a3b8;font-size:12px;margin-bottom:10px">Checks the I2C chips, the shunt, the gyro, a dim LED walk, the UART, and the SD card. It does not drive pin 2, and the walk stays at brightness 16.</p>
                <button class="btn btn-primary" id="selftest-btn" onclick="runSelfTest()">Run self-test</button>
                <pre id="selftest-out" style="margin-top:10px;white-space:pre-wrap;font-size:11px;color:#e2e8f0;font-family:ui-monospace,monospace">Not run.</pre>
            </div>

            <!-- LED Preview -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#a855f7"></span> LED Preview</div>
                <div class="led-strip" id="led-preview"></div>
            </div>

            <!-- Quick Actions -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#06b6d4"></span> Quick Actions</div>
                <div class="grid2" style="margin-bottom:14px">
                    <button class="btn btn-green" onclick="quickAction('play')">PLAY</button>
                    <button class="btn btn-red" onclick="quickAction('stop')">STOP</button>
                </div>
                <button class="btn btn-slate" onclick="quickAction('random')">Synced Pattern Cycle</button>
            </div>

            <!-- Mode & Index -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#f59e0b"></span> Display Mode</div>
                <div class="ctrl">
                    <label>Mode</label>
                    <select id="mode-select" onchange="changeMode()">
                        <option value="0">Idle (Off)</option>
                        <option value="1">Image Display</option>
                        <option value="2" selected>Pattern Display</option>
                        <option value="3">Sequence</option>
                        <option value="4">Live Mode</option>
                    </select>
                </div>
                <div class="ctrl">
                    <label>Content Index <span id="idx-display">0</span></label>
                    <div style="display:flex;gap:6px;align-items:center">
                        <button class="btn btn-slate" style="padding:6px 12px;flex-shrink:0" onclick="prevImage()">&#9664;</button>
                        <input type="number" id="content-index" min="0" max="17" value="0" onchange="changeContentIndex()" style="flex:1">
                        <button class="btn btn-slate" style="padding:6px 12px;flex-shrink:0" onclick="nextImage()">&#9654;</button>
                    </div>
                </div>
                <div style="padding:10px;background:#1e293b;border-radius:8px;font-size:12px;color:#64748b;margin-top:4px">
                    Images: 0=Smiley, 1=Rainbow, 2=Heart | Patterns: 0-19 | Sequences: 0=Demo Mix
                </div>
            </div>

            <!-- Brightness & Frame Rate -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#eab308"></span> System Controls</div>
                <div class="ctrl">
                    <label>Brightness <span id="brightness-value">128</span></label>
                    <input type="range" id="brightness" min="0" max="199" value="128" oninput="updateBrightness(this.value)">
                </div>
                <div class="ctrl">
                    <label>Frame Rate <span id="framerate-value">50</span> FPS</label>
                    <input type="range" id="framerate" min="10" max="1000" value="50" oninput="updateFrameRate(this.value)">
                </div>
            </div>

            <!-- Power Mode -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#22c55e"></span> Power Mode</div>
                <div style="font-size:11px;color:#64748b;margin-bottom:10px">Balance performance vs. battery life</div>
                <div class="grid2">
                    <button id="pm-performance" class="btn btn-slate" onclick="setPowerMode('performance')">&#9889; Performance</button>
                    <button id="pm-balanced" class="btn btn-slate" onclick="setPowerMode('balanced')">&#9876; Balanced</button>
                    <button id="pm-powersave" class="btn btn-slate" onclick="setPowerMode('powersave')">&#127807; Power Save</button>
                    <button id="pm-ultrasave" class="btn btn-slate" onclick="setPowerMode('ultrasave')">&#128337; Ultra Save</button>
                </div>
                <div id="pm-desc" style="padding:8px 10px;background:#1e293b;border-radius:8px;font-size:11px;color:#64748b;margin-top:8px">Select a power mode above</div>
            </div>
        </div>

        <!-- ===== PATTERNS TAB ===== -->
        <div class="tab-content" id="tab-patterns">
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#06b6d4"></span> Visual Patterns</div>
                <div class="pgrid" id="pattern-grid">
                    <button class="pbtn" data-pattern="0" onclick="setPattern(0)">Rainbow</button>
                    <button class="pbtn" data-pattern="1" onclick="setPattern(1)">Wave</button>
                    <button class="pbtn" data-pattern="2" onclick="setPattern(2)">Gradient</button>
                    <button class="pbtn" data-pattern="3" onclick="setPattern(3)">Sparkle</button>
                    <button class="pbtn" data-pattern="4" onclick="setPattern(4)">Fire</button>
                    <button class="pbtn" data-pattern="5" onclick="setPattern(5)">Comet</button>
                    <button class="pbtn" data-pattern="6" onclick="setPattern(6)">Breathing</button>
                    <button class="pbtn" data-pattern="7" onclick="setPattern(7)">Strobe</button>
                    <button class="pbtn" data-pattern="8" onclick="setPattern(8)">Meteor</button>
                    <button class="pbtn" data-pattern="9" onclick="setPattern(9)">Wipe</button>
                    <button class="pbtn" data-pattern="10" onclick="setPattern(10)">Plasma</button>
                    <button class="pbtn" data-pattern="16" onclick="setPattern(16)">Split Spin</button>
                    <button class="pbtn" data-pattern="17" onclick="setPattern(17)">Theater Chase</button>
                </div>
            </div>

            <div class="card">
                <div class="card-title"><span class="dot" style="background:#ec4899"></span> Audio Reactive</div>
                <div style="font-size:11px;color:#64748b;margin-bottom:10px">Requires MAX9814 microphone on Teensy pin A0</div>
                <div class="pgrid">
                    <button class="pbtn pbtn-audio" data-pattern="11" onclick="setPattern(11)" style="--g1:#00ff88;--g2:#ff0088">VU Meter</button>
                    <button class="pbtn pbtn-audio" data-pattern="12" onclick="setPattern(12)" style="--g1:#ff0088;--g2:#00ff88">Pulse</button>
                    <button class="pbtn pbtn-audio" data-pattern="13" onclick="setPattern(13)" style="--g1:#ff0000;--g2:#0000ff">Audio Rainbow</button>
                    <button class="pbtn pbtn-audio" data-pattern="14" onclick="setPattern(14)" style="--g1:#8800ff;--g2:#ff8800">Center Burst</button>
                    <button class="pbtn pbtn-audio" data-pattern="15" onclick="setPattern(15)" style="--g1:#ffff00;--g2:#ff00ff">Audio Sparkle</button>
                </div>
            </div>

            <div class="card">
                <div class="card-title"><span class="dot" style="background:#f59e0b"></span> Pattern Settings</div>
                <div class="grid2">
                    <div class="ctrl">
                        <label>Color 1</label>
                        <input type="color" id="color1" value="#ff0000">
                    </div>
                    <div class="ctrl">
                        <label>Color 2</label>
                        <input type="color" id="color2" value="#0000ff">
                    </div>
                </div>
                <div class="ctrl">
                    <label>Speed <span id="speed-value">50</span></label>
                    <input type="range" id="pattern-speed" min="1" max="255" value="50" oninput="updateSpeed(this.value)">
                </div>
            </div>
        </div>

        <!-- ===== IMAGE LAB TAB ===== -->
        <div class="tab-content" id="tab-imagelab">
            <!-- Upload Section -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#ec4899"></span> Image Upload</div>
                <div class="ctrl">
                    <label>Select Image</label>
                    <input type="file" id="image-upload" accept="image/*">
                </div>
                <div style="margin-bottom:12px">
                    <label class="chk"><input type="checkbox" id="aspect-ratio-lock" checked> Lock Aspect Ratio</label>
                </div>
                <div class="grid2">
                    <div class="ctrl">
                        <label>Width (px)</label>
                        <input type="number" id="image-width" min="1" max="400" value="32" oninput="updateImageDimensions('width')">
                    </div>
                    <div class="ctrl">
                        <label>Height (px)</label>
                        <input type="number" id="image-height" min="1" max="32" value="32" readonly>
                    </div>
                </div>
                <div class="flex-row" style="margin-bottom:14px">
                    <label class="chk" title="Off shows the picture upright: the top of the image is LED 31. On flips that result."><input type="checkbox" id="flip-vertical"> Flip Vertical</label>
                    <label class="chk"><input type="checkbox" id="flip-horizontal"> Flip Horizontal</label>
                </div>
                <div class="ctrl" style="margin-bottom:8px">
                    <label style="font-size:11px;font-weight:700;color:#94a3b8;text-transform:uppercase;letter-spacing:.08em;display:block;margin-bottom:4px">Image step duration (ms)</label>
                    <input type="number" id="seq-image-dur" value="3000" min="100" step="100" style="width:100%;padding:8px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#e2e8f0;font-size:13px;outline:none" title="Duration when used in a sequence">
                </div>
                <div class="grid2">
                    <button class="btn btn-primary" onclick="uploadImage()">Upload &amp; Display</button>
                    <button class="btn btn-slate" onclick="addImageToSequence()">+ Add to Sequence</button>
                </div>
            </div>

            <!-- Procedural Generator -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#a855f7"></span> Procedural Generator</div>
                <div class="grid2" style="margin-bottom:14px">
                    <button class="btn btn-slate" id="btn-organic" onclick="setGenType('organic')" style="border:1px solid #06b6d4">Organic</button>
                    <button class="btn btn-slate" id="btn-geometric" onclick="setGenType('geometric')">Geometric</button>
                </div>
                <div class="ctrl">
                    <label>Complexity <span id="complexity-val">8</span></label>
                    <input type="range" id="gen-complexity" min="1" max="25" value="8" oninput="document.getElementById('complexity-val').textContent=this.value">
                </div>
                <div class="grid2">
                    <button class="btn btn-slate" onclick="generateArt()">Generate</button>
                    <button class="btn btn-slate" onclick="rollColors()">Roll Colors</button>
                </div>
                <canvas id="gen-canvas" style="width:100%;margin-top:14px;border-radius:8px;border:1px solid #1e293b;display:none"></canvas>
                <button class="btn btn-primary" onclick="uploadGenerated()" style="margin-top:12px;display:none" id="btn-upload-gen">Upload Generated Image</button>
            </div>

            <!-- Image Preview -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#22c55e"></span> Preview</div>
                <div id="img-preview-box" style="background:#000;border-radius:12px;border:1px solid #1e293b;min-height:80px;display:flex;align-items:center;justify-content:center;overflow:hidden">
                    <span style="color:#334155;font-size:12px">No image loaded</span>
                </div>
                <div id="img-dimensions" style="margin-top:8px;font-size:11px;color:#64748b;font-family:monospace;text-align:center"></div>
            </div>

            <!-- Sequence Builder -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#f59e0b"></span> Sequence Builder</div>
                <div style="font-size:12px;color:#64748b;margin-bottom:12px">Build a custom sequence of images and patterns, then deploy it to the hardware.</div>

                <!-- Add pattern to sequence -->
                <div style="margin-bottom:14px">
                    <label style="font-size:11px;font-weight:700;color:#94a3b8;text-transform:uppercase;letter-spacing:.08em;display:block;margin-bottom:6px">Add Pattern Step</label>
                    <div style="display:flex;gap:8px;flex-wrap:wrap;margin-bottom:8px">
                        <select id="seq-pattern-select" style="flex:1;padding:8px 12px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#e2e8f0;font-size:13px;outline:none">
                            <option value="0">Rainbow</option>
                            <option value="1">Wave</option>
                            <option value="2">Gradient</option>
                            <option value="3">Sparkle</option>
                            <option value="4">Fire</option>
                            <option value="5">Comet</option>
                            <option value="6">Breathing</option>
                            <option value="7">Strobe</option>
                            <option value="8">Meteor</option>
                            <option value="9">Wipe</option>
                            <option value="10">Plasma</option>
                            <option value="11">VU Meter</option>
                            <option value="12">Pulse</option>
                            <option value="13">Audio Rainbow</option>
                            <option value="14">Center Burst</option>
                            <option value="15">Audio Sparkle</option>
                            <option value="16">Split Spin</option>
                            <option value="17">Theater Chase</option>
                        </select>
                        <input type="number" id="seq-pattern-dur" value="2000" min="100" step="100" style="width:80px;padding:8px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#e2e8f0;font-size:13px;outline:none" title="Duration ms">
                        <button class="btn btn-slate btn-sm btn-icon" onclick="addPatternStepToSequence()" style="white-space:nowrap">+ Pattern</button>
                    </div>
                </div>

                <!-- Sequence timeline -->
                <div id="seq-timeline" style="max-height:220px;overflow-y:auto;margin-bottom:12px">
                    <div id="seq-empty" style="text-align:center;color:#475569;font-size:12px;padding:16px;border:1px dashed #1e293b;border-radius:8px">Sequence empty — add images or patterns above.</div>
                </div>

                <!-- Playback controls -->
                <div id="seq-controls" style="display:none;margin-bottom:12px">
                    <label style="font-size:11px;font-weight:700;color:#94a3b8;text-transform:uppercase;letter-spacing:.08em;display:block;margin-bottom:6px">Sequence Options</label>
                    <label class="chk" style="margin-bottom:10px"><input type="checkbox" id="seq-loop" checked> Loop sequence</label>
                </div>

                <div class="grid2">
                    <button class="btn btn-red btn-sm" onclick="clearSequence()">Clear</button>
                    <button class="btn btn-primary" onclick="deploySequence()" id="btn-deploy-seq">Deploy to Hardware</button>
                </div>
                <div id="seq-status" style="margin-top:10px;font-size:12px;color:#64748b;text-align:center;min-height:16px"></div>
            </div>
        </div>

        <!-- ===== LIVE DRAW TAB ===== -->
        <div class="tab-content" id="tab-livedraw">
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#f97316"></span> Live Draw Mode</div>
                <div style="font-size:12px;color:#64748b;margin-bottom:12px">Draw on the canvas below. Colors are sampled and sent to the LEDs in real-time.</div>
                <canvas id="live-canvas" class="draw-canvas" width="320" height="200"></canvas>
                <div class="grid2" style="margin-top:12px">
                    <div class="ctrl">
                        <label>Brush Color</label>
                        <input type="color" id="draw-color" value="#ff0000">
                    </div>
                    <div class="ctrl">
                        <label>Brush Size <span id="brush-size-val">5</span></label>
                        <input type="range" id="brush-size" min="1" max="30" value="5" oninput="document.getElementById('brush-size-val').textContent=this.value">
                    </div>
                </div>
                <button class="btn btn-red" onclick="clearCanvas()">Clear Canvas</button>
            </div>
        </div>

        <!-- ===== MULTI-POI SYNC TAB ===== -->
        <div class="tab-content" id="tab-sync">
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#a855f7"></span> Multi-Poi Sync</div>
                <div class="sync-info">
                    <div>This Poi: <strong><span id="sync-local-name">--</span></strong></div>
                    <div>Sync Mode: <strong><span id="sync-mode-display">Mirror</span></strong></div>
                    <div>Paired: <strong><span id="sync-paired-status">No peers</span></strong></div>
                </div>

                <h2>Sync Mode</h2>
                <div class="grid2" style="margin-bottom:12px">
                    <button class="btn" id="btn-mirror" onclick="setSyncMode('mirror')" style="background:#06b6d4">Mirror</button>
                    <button class="btn btn-slate" id="btn-independent" onclick="setSyncMode('independent')">Independent</button>
                </div>
                <div style="font-size:12px;color:#64748b;margin-bottom:16px">
                    <strong>Mirror:</strong> Both poi show the same thing.
                    <strong>Independent:</strong> Control each poi separately.
                </div>

                <h2>Pairing</h2>
                <div class="grid2" style="margin-bottom:16px">
                    <button class="btn btn-green" onclick="pairPoi()">Pair</button>
                    <button class="btn btn-red" onclick="unpairPoi()">Unpair All</button>
                </div>

                <h2>Peers</h2>
                <div id="sync-peer-list">
                    <div style="text-align:center;color:#475569;font-size:12px;padding:12px">No paired poi found. Tap Pair to discover.</div>
                </div>

                <div id="independent-controls" style="display:none;margin-top:16px;border-top:1px solid #334155;padding-top:16px">
                    <h2>Peer Controls</h2>
                    <div id="peer-control-panels"></div>
                </div>
            </div>
        </div>

        <!-- ===== SD CARD TAB ===== -->
        <div class="tab-content" id="tab-sdcard">
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#f59e0b"></span> SD Card Storage</div>
                <div class="sync-info" style="margin-bottom:14px">
                    <div>Status: <strong><span id="sd-status-text">Checking...</span></strong></div>
                    <div id="sd-info" style="margin-top:4px;font-size:12px;color:#64748b"></div>
                </div>
                <button class="btn btn-slate" onclick="refreshSDList()" style="margin-bottom:14px">Refresh File List</button>
                <div id="sd-file-list" style="max-height:300px;overflow-y:auto">
                    <div style="text-align:center;color:#475569;font-size:12px;padding:12px">No files loaded</div>
                </div>
            </div>
        </div>

        <!-- ===== SETTINGS TAB ===== -->
        <div class="tab-content" id="tab-settings">
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#06b6d4"></span> Device Configuration</div>
                <div class="ctrl">
                    <label>Device Name</label>
                    <input type="text" id="cfg-device-name" style="width:100%;padding:10px 14px;background:#0f172a;border:1px solid #334155;border-radius:10px;color:#e2e8f0;font-size:14px;outline:none" placeholder="Nebula Poi">
                </div>
                <div class="ctrl">
                    <label>Sync Group</label>
                    <input type="text" id="cfg-sync-group" style="width:100%;padding:10px 14px;background:#0f172a;border:1px solid #334155;border-radius:10px;color:#e2e8f0;font-size:14px;outline:none" placeholder="default">
                </div>
                <div style="margin-bottom:14px">
                    <label class="chk"><input type="checkbox" id="cfg-auto-sync"> Enable Auto Sync</label>
                </div>
                <button class="btn btn-primary" onclick="saveConfig()">Save Configuration</button>
                <div id="cfg-status" style="margin-top:10px;font-size:12px;color:#64748b;text-align:center"></div>
            </div>

            <!-- ===== WiFi Manager ===== -->
            <div class="card">
                <div class="card-title"><span class="dot" style="background:#22c55e"></span> WiFi Network</div>

                <!-- Direct access AP - always on -->
                <div style="margin-bottom:12px;padding:10px 14px;background:#0f172a;border:1px solid #1e293b;border-radius:10px">
                    <div style="font-size:10px;font-weight:700;letter-spacing:.08em;color:#475569;margin-bottom:6px;text-transform:uppercase">Direct Access (always available)</div>
                    <div style="display:flex;align-items:center;gap:8px">
                        <span style="width:8px;height:8px;border-radius:50%;background:#22c55e;flex-shrink:0"></span>
                        <span style="font-family:monospace;font-size:13px;color:#06b6d4">POV-POI-WiFi</span>
                        <span style="margin-left:auto;font-family:monospace;font-size:12px;color:#94a3b8">192.168.4.1</span>
                    </div>
                    <div style="margin-top:4px;font-size:11px;color:#475569">Connect to this network, then open <span style="color:#94a3b8">http://192.168.4.1</span></div>
                </div>

                <!-- Router / home network STA status -->
                <div style="margin-bottom:12px;padding:10px 14px;background:#0f172a;border:1px solid #1e293b;border-radius:10px">
                    <div style="font-size:10px;font-weight:700;letter-spacing:.08em;color:#475569;margin-bottom:6px;text-transform:uppercase">Router / Home Network</div>
                    <div style="display:flex;align-items:center;gap:8px">
                        <span id="wifi-sta-dot" style="width:8px;height:8px;border-radius:50%;background:#475569;flex-shrink:0"></span>
                        <span id="wifi-sta-text" style="font-family:monospace;font-size:13px;color:#94a3b8">Not connected</span>
                        <span id="wifi-sta-ip" style="margin-left:auto;font-family:monospace;font-size:12px;color:#94a3b8"></span>
                    </div>
                    <div id="wifi-mdns-row" style="margin-top:4px;font-size:11px;color:#475569;display:none">mDNS: <span id="wifi-mdns" style="color:#a855f7;font-family:monospace"></span> &mdash; reachable on both networks</div>
                </div>

                <!-- Connect form -->
                <div id="wifi-connect-form">
                    <div class="ctrl">
                        <label>Network SSID</label>
                        <div style="display:flex;gap:8px">
                            <input type="text" id="wifi-ssid-input" style="flex:1;padding:10px 14px;background:#0f172a;border:1px solid #334155;border-radius:10px;color:#e2e8f0;font-size:14px;outline:none" placeholder="Router network name">
                            <button id="wifi-scan-btn" class="btn" style="padding:0 16px;background:#1e293b;color:#94a3b8;font-size:13px;white-space:nowrap" onclick="scanWifi()">Scan</button>
                        </div>
                        <select id="wifi-scan-list" style="display:none;width:100%;margin-top:8px;padding:10px 14px;background:#0f172a;border:1px solid #334155;border-radius:10px;color:#e2e8f0;font-size:14px;outline:none" onchange="if(this.value)document.getElementById('wifi-ssid-input').value=this.value">
                            <option value="">-- select a network --</option>
                        </select>
                    </div>
                    <div class="ctrl">
                        <label>Password</label>
                        <div style="position:relative">
                            <input type="password" id="wifi-pass-input" style="width:100%;padding:10px 44px 10px 14px;background:#0f172a;border:1px solid #334155;border-radius:10px;color:#e2e8f0;font-size:14px;outline:none" placeholder="WiFi password (leave blank if open)">
                            <button onclick="toggleWifiPass()" style="position:absolute;right:10px;top:50%;transform:translateY(-50%);background:none;border:none;color:#64748b;cursor:pointer;font-size:12px;padding:4px 6px" id="wifi-pass-eye">show</button>
                        </div>
                    </div>
                    <button class="btn btn-primary" onclick="connectWifi()" style="width:100%">Connect to Network</button>
                </div>

                <!-- Disconnect button (visible when STA is connected) -->
                <button id="wifi-disconnect-btn" class="btn" style="display:none;width:100%;margin-top:8px;background:#1e293b;color:#ef4444;border:1px solid rgba(239,68,68,0.25)" onclick="disconnectWifi()">Disconnect from Router</button>

                <div id="wifi-status-msg" style="margin-top:10px;font-size:12px;color:#64748b;text-align:center;min-height:18px"></div>
            </div>

            <div class="card">
                <div class="card-title"><span class="dot" style="background:#a855f7"></span> Hardware Info</div>
                <div style="font-family:monospace;font-size:12px;color:#94a3b8;line-height:2">
                    <div>Platform: <span style="color:#06b6d4">ESP32-S3 N16R8</span></div>
                    <div>Flash: <span style="color:#06b6d4">16MB</span></div>
                    <div>PSRAM: <span style="color:#06b6d4">8MB</span></div>
                    <div>WiFi SSID: <span style="color:#06b6d4">POV-POI-WiFi</span></div>
                    <div>IP Address: <span style="color:#06b6d4">192.168.4.1</span></div>
                    <div>Serial Baud: <span style="color:#06b6d4">115200</span></div>
                    <div>LEDs: <span style="color:#06b6d4">32x APA102 or SK9822 (SPI)</span></div>
                    <div>UART TX: <span style="color:#06b6d4">GPIO17</span> | RX: <span style="color:#06b6d4">GPIO16</span></div>
                    <div id="cfg-device-id" style="color:#64748b">Device ID: --</div>
                </div>
            </div>

            <div class="card">
                <div class="card-title"><span class="dot" style="background:#ef4444"></span> Display Engine</div>
                <div style="background:#000;border:1px solid #1e293b;border-radius:10px;padding:14px;font-family:monospace;font-size:11px;color:#94a3b8;line-height:1.8">
                    <div style="color:#475569">// Teensy 4.1 Hardware Allocation</div>
                    <div style="color:#06b6d4">#define NUM_LEDS 32</div>
                    <div style="color:#06b6d4">CRGB leds[NUM_LEDS];</div>
                    <div style="color:#a855f7">FastLED.addLeds&lt;APA102, 11, 13&gt;(leds, NUM_LEDS);</div>
                    <div style="color:#475569">// SK9822 build uses SK9822 at the same pins</div>
                    <div style="color:#475569">// Modes: 0=Idle 1=Image 2=Pattern 3=Sequence 4=Live</div>
                    <div style="color:#475569">// Patterns: 0-10 Basic | 11-15 Audio | 16-17 Advanced</div>
                </div>
            </div>
        </div>
    </div>

    <!-- Toast notification -->
    <div class="toast" id="toast"></div>
</div>
    
    <script>
    const NUM_LEDS=32;
    const DISPLAY_LEDS=32;
    const DISPLAY_LED_START=0;
    const POV_MAX_WIDTH=400;
    let currentMode=2,currentPattern=0,brightness=128,originalImageAspectRatio=1.0;
    let originalImageWidth=0,originalImageHeight=0;

    // Same integer fit as fitPovImageSize: height 32, width keeps the ratio,
    // and a width over 400 shrinks the height too.
    function fitPovSize(srcW, srcH) {
        if (!(srcW > 0) || !(srcH > 0)) return {width: 1, height: DISPLAY_LEDS};
        let width = Math.floor((DISPLAY_LEDS * srcW + Math.floor(srcH / 2)) / srcH);
        if (width < 1) width = 1;
        let height = DISPLAY_LEDS;
        if (width > POV_MAX_WIDTH) {
            const uncapped = width;
            width = POV_MAX_WIDTH;
            height = Math.floor((DISPLAY_LEDS * POV_MAX_WIDTH + Math.floor(uncapped / 2)) / uncapped);
            if (height < 1) height = 1;
            if (height > DISPLAY_LEDS) height = DISPLAY_LEDS;
        }
        return {width: width, height: height};
    }

    function applyImageSizeFields(size) {
        document.getElementById('image-width').value = size.width;
        document.getElementById('image-height').value = size.height;
    }
    let currentSyncMode='mirror',syncPeers=[];
    let genType='organic',colorSeed=Math.random();
    const MODES=['Idle','Image','Pattern','Sequence','Live'];
    let previewMode=0,previewIndex=0,previewStartMs=Date.now();

    // ===== Tab Navigation =====
    document.querySelectorAll('.nav-tab').forEach(tab=>{
        tab.addEventListener('click',()=>{
            document.querySelectorAll('.nav-tab').forEach(t=>t.classList.remove('active'));
            document.querySelectorAll('.tab-content').forEach(c=>c.classList.remove('active'));
            tab.classList.add('active');
            document.getElementById('tab-'+tab.dataset.tab).classList.add('active');
            if(tab.dataset.tab==='settings')loadWifiStatus();
        });
    });

    // ===== Toast =====
    function showToast(msg,duration){
        const t=document.getElementById('toast');
        t.textContent=msg;t.style.display='block';
        clearTimeout(t._tid);
        t._tid=setTimeout(()=>{t.style.display='none'},duration||2500);
    }

    // ===== LED Preview =====
    function initLEDPreview(){
        const c=document.getElementById('led-preview');c.innerHTML='';
        for(let i=DISPLAY_LED_START;i<NUM_LEDS;i++){const d=document.createElement('div');d.className='led';d.id='led-'+i;c.appendChild(d)}
    }
    function hsvToRgb(h,s,v){
        let r=0,g=0,b=0;
        const i=Math.floor(h*6);
        const f=h*6-i;
        const p=v*(1-s);
        const q=v*(1-f*s);
        const t=v*(1-(1-f)*s);
        switch(i%6){
            case 0:r=v;g=t;b=p;break;
            case 1:r=q;g=v;b=p;break;
            case 2:r=p;g=v;b=t;break;
            case 3:r=p;g=q;b=v;break;
            case 4:r=t;g=p;b=v;break;
            case 5:r=v;g=p;b=q;break;
        }
        return {r:Math.round(r*255),g:Math.round(g*255),b:Math.round(b*255)};
    }
    function setLEDPreview(i,r,g,b){
        const d=document.getElementById('led-'+i);
        if(d){const s=brightness/255;d.style.background='rgb('+Math.round(r*s)+','+Math.round(g*s)+','+Math.round(b*s)+')'}
    }
    function updateLEDPreviewFromStatus(mode,index){
        previewMode=Number(mode)||0;
        previewIndex=Number(index)||0;
    }
    function animateLEDPreview(){
        const t=(Date.now()-previewStartMs)/1000;
        for(let i=DISPLAY_LED_START;i<NUM_LEDS;i++){
            let r=28,g=28,b=34;
            if(previewMode===1){
                // Image mode: cyan scan bar moving up/down the strip.
                const pulse=0.5+0.5*Math.sin((i*0.55)+(t*3.6));
                r=20+30*pulse;g=110+145*pulse;b=140+110*pulse;
            }else if(previewMode===2){
                // Pattern mode: animate by selected pattern index.
                const patternGroup=previewIndex%6;
                if(patternGroup===0){
                    const rgb=hsvToRgb((((i*7)+(t*80)+(previewIndex*11))%256)/256,1,1);
                    r=rgb.r;g=rgb.g;b=rgb.b;
                }else if(patternGroup===1){
                    const wave=0.5+0.5*Math.sin((i*0.7)+(t*5.2));
                    r=45+210*wave;g=20+60*wave;b=120+120*(1-wave);
                }else if(patternGroup===2){
                    const cool=0.5+0.5*Math.sin((i*0.35)+(t*2.8));
                    r=30+40*cool;g=65+120*cool;b=115+120*cool;
                }else if(patternGroup===3){
                    const sparkle=Math.random()>0.94?1:0.22;
                    r=35+220*sparkle;g=35+190*sparkle;b=55+210*sparkle;
                }else if(patternGroup===4){
                    const heat=0.5+0.5*Math.sin((i*1.1)+(t*7.2));
                    r=140+110*heat;g=15+120*(heat*heat);b=8+16*heat;
                }else{
                    const p=(i+t*10)%NUM_LEDS;
                    const dist=Math.abs(p-(NUM_LEDS/2));
                    const comet=Math.max(0,1-(dist/8));
                    r=35+220*comet;g=70+150*comet;b=130+90*comet;
                }
            }else if(previewMode===3){
                // Sequence mode: chasing amber dots.
                const chase=((i+Math.floor(t*12))%8===0)?1:0.16;
                r=140+115*chase;g=60+140*chase;b=18+35*chase;
            }else if(previewMode===4){
                // Live mode: high-energy cyan/pink oscillation.
                const osc=0.5+0.5*Math.sin((i*1.2)+(t*10));
                r=40+180*(1-osc);g=95+130*osc;b=150+95*(1-osc);
            }
            setLEDPreview(i,r,g,b);
        }
        requestAnimationFrame(animateLEDPreview);
    }

    // ===== Status Polling =====
    async function updateStatus(){
        try{
            const res=await fetch('/api/status');
            const d=await res.json();
            const connected=d.connected;
            document.getElementById('conn-status').textContent=connected?'Connected':'Disconnected';
            document.getElementById('conn-status').className='stat-value '+(connected?'ok':'err');
            document.getElementById('conn-dot').className='status-dot'+(connected?' on':'');
            document.getElementById('mode-display').textContent=MODES[d.mode]||'Unknown';
            currentMode=d.mode;
            brightness=d.brightness!==undefined?d.brightness:brightness;
            document.getElementById('bright-display').textContent=brightness;
            document.getElementById('fps-display').textContent=d.framerate;
            document.getElementById('mode-select').value=String(d.mode);
            document.getElementById('content-index').value=d.index;
            document.getElementById('idx-display').textContent=d.index;
            document.getElementById('brightness').value=brightness;
            document.getElementById('brightness-value').textContent=brightness;
            document.getElementById('framerate').value=d.framerate;
            document.getElementById('framerate-value').textContent=d.framerate;
            if(d.mode===2){currentPattern=d.index;updatePatternActiveState()}
            updateLEDPreviewFromStatus(d.mode,d.index);
            if(d.powerMode!==undefined){
                const pmNames=['performance','balanced','powersave','ultrasave'];
                const pmName=pmNames[d.powerMode]||'balanced';
                if(pmName!==currentPowerMode){
                    currentPowerMode=pmName;
                    ['performance','balanced','powersave','ultrasave'].forEach(m=>{
                        const btn=document.getElementById('pm-'+m);
                        if(btn)btn.style.border=m===pmName?'2px solid #22c55e':'';
                    });
                    const desc=document.getElementById('pm-desc');
                    if(desc)desc.textContent=PM_LABELS[pmName]||pmName;
                }
            }
            if(d.sdCardPresent!==undefined){
                const st=document.getElementById('sd-status-text');
                st.textContent=d.sdCardPresent?'Present':'Not Present';
                st.style.color=d.sdCardPresent?'#22c55e':'#ef4444';
            }
        }catch(e){
            document.getElementById('conn-status').textContent='Error';
            document.getElementById('conn-status').className='stat-value err';
            document.getElementById('conn-dot').className='status-dot';
        }
    }

    function updatePatternActiveState(){
        document.querySelectorAll('.pbtn[data-pattern]').forEach(btn=>{
            const p=parseInt(btn.getAttribute('data-pattern'),10);
            btn.classList.toggle('active',p===currentPattern);
        });
    }

    // ===== Quick Actions =====
    async function quickAction(action){
        let mode=0,index=0;
        if(action==='play'){mode=3;index=0}
        else if(action==='stop'){mode=0;index=0}
        else if(action==='random'){mode=2;index=Math.floor(Math.random()*11)}
        await fetch('/api/mode',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({mode,index})});
        showToast(action.toUpperCase()+' sent');
        updateStatus();
    }

    // ===== Mode & Controls =====
    async function changeMode(){
        const mode=document.getElementById('mode-select').value;
        const index=document.getElementById('content-index').value;
        var m=parseInt(mode),idx=parseInt(index);
        if(isNaN(m))m=0;if(isNaN(idx))idx=0;
        currentMode=m;
        await fetch('/api/mode',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({mode:currentMode,index:idx})});
        updateStatus();
    }
    async function changeContentIndex(){await changeMode()}

    function updateBrightness(value){
        var v=parseInt(value);if(isNaN(v))return;v=Math.max(0,Math.min(199,v));
        document.getElementById('brightness-value').textContent=v;
        document.getElementById('bright-display').textContent=v;
        brightness=v;
        fetch('/api/brightness',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({brightness:v})});
    }
    function updateFrameRate(value){
        var v=parseInt(value);if(isNaN(v))return;v=Math.max(10,Math.min(1000,v));
        document.getElementById('framerate-value').textContent=v;
        document.getElementById('fps-display').textContent=v;
        fetch('/api/framerate',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({framerate:v})});
    }

    // ===== Image Navigation =====
    async function prevImage(){
        const el=document.getElementById('content-index');
        el.value=Math.max(0,parseInt(el.value||'0')-1);
        await changeContentIndex();
    }
    async function nextImage(){
        const el=document.getElementById('content-index');
        const maxVal=parseInt(el.max)||17;
        el.value=Math.min(maxVal,parseInt(el.value||'0')+1);
        await changeContentIndex();
    }

    // ===== Power Mode =====
    const PM_LABELS={performance:'240 MHz — max brightness & FPS',balanced:'160 MHz — default settings',powersave:'80 MHz — reduced FPS & brightness cap',ultrasave:'80 MHz — minimum FPS & dim output (WiFi minimum)'};
    const PM_FPS={performance:1000,balanced:60,powersave:30,ultrasave:15};
    const PM_BRIGHT={performance:255,balanced:255,powersave:180,ultrasave:80};
    let currentPowerMode='balanced';
    async function setPowerMode(mode){
        currentPowerMode=mode;
        ['performance','balanced','powersave','ultrasave'].forEach(m=>{
            const btn=document.getElementById('pm-'+m);
            if(btn)btn.style.border=m===mode?'2px solid #22c55e':'';
        });
        const desc=document.getElementById('pm-desc');
        if(desc)desc.textContent=PM_LABELS[mode]||mode;
        try{
            await fetch('/api/power/mode',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({mode})});
            showToast('Power mode: '+mode);
            const frEl=document.getElementById('framerate');
            if(frEl){frEl.value=PM_FPS[mode];updateFrameRate(PM_FPS[mode]);}
            const bEl=document.getElementById('brightness');
            if(bEl&&parseInt(bEl.value)>PM_BRIGHT[mode]){bEl.value=PM_BRIGHT[mode];updateBrightness(PM_BRIGHT[mode]);}
        }catch(e){showToast('Power mode failed')}
    }

    // ===== Patterns =====
    async function setPattern(type){
        currentPattern=type;updatePatternActiveState();
        const c1=document.getElementById('color1').value;
        const c2=document.getElementById('color2').value;
        const speed=document.getElementById('pattern-speed').value;
        await fetch('/api/pattern',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({index:type,type:type,color1:hexToRgb(c1),color2:hexToRgb(c2),speed:parseInt(speed)})});
        document.getElementById('content-index').value=type;
        document.getElementById('mode-select').value='2';
        await changeMode();
    }
    function updateSpeed(value){
        document.getElementById('speed-value').textContent=value;
        if(currentMode===2)setPattern(currentPattern);
    }
    function hexToRgb(hex){
        const r=/^#?([a-f\d]{2})([a-f\d]{2})([a-f\d]{2})$/i.exec(hex);
        return r?{r:parseInt(r[1],16),g:parseInt(r[2],16),b:parseInt(r[3],16)}:{r:0,g:0,b:0};
    }

    // ===== Image Upload =====
    document.getElementById('image-upload').addEventListener('change',function(e){
        if(e.target.files.length>0){
            const file=e.target.files[0];
            const reader=new FileReader();
            reader.onload=function(event){
                const img=new Image();
                img.onload=function(){
                    originalImageWidth=img.width;
                    originalImageHeight=img.height;
                    originalImageAspectRatio=img.height/img.width;
                    if(document.getElementById('aspect-ratio-lock').checked){
                        applyImageSizeFields(fitPovSize(img.width, img.height));
                    } else {
                        document.getElementById('image-height').value=DISPLAY_LEDS;
                    }
                    // Show preview
                    const box=document.getElementById('img-preview-box');
                    box.innerHTML='<img src="'+event.target.result+'" style="max-width:100%;max-height:200px;image-rendering:pixelated">';
                    document.getElementById('img-dimensions').textContent=img.width+'x'+img.height+' (original)';
                };
                img.src=event.target.result;
            };
            reader.readAsDataURL(file);
        }
    });

    function updateImageDimensions(changedField){
        const lock=document.getElementById('aspect-ratio-lock').checked;
        const hI=document.getElementById('image-height');
        if(lock && originalImageWidth > 0 && originalImageHeight > 0){
            applyImageSizeFields(fitPovSize(originalImageWidth, originalImageHeight));
        } else if(!lock){
            hI.value=DISPLAY_LEDS;
        }
    }

    // Rasterize to raw RGB, top row first. mode 'sequence' sizes each file
    // from its own aspect ratio. mode 'upload' does that when the lock is
    // on, and otherwise uses the Width box at the full strip height.
    // Flip Vertical runs here, before scalePovImageRow flips again, so the
    // checkbox is an extra flip. Default off is upright.
    function rasterizeDrawable(src, srcW, srcH, mode){
        let size;
        if(mode==='sequence' || document.getElementById('aspect-ratio-lock').checked){
            size=fitPovSize(srcW, srcH);
        }else{
            let tW=parseInt(document.getElementById('image-width').value)||32;
            tW=Math.min(POV_MAX_WIDTH, Math.max(1, tW));
            size={width:tW, height:DISPLAY_LEDS};
        }
        const tW=size.width, tH=size.height;
        const fV=document.getElementById('flip-vertical').checked;
        const fH=document.getElementById('flip-horizontal').checked;
        const cv=document.createElement('canvas');
        cv.width=tW; cv.height=tH;
        const cx=cv.getContext('2d');
        cx.save();
        if(fH){cx.translate(tW,0); cx.scale(-1,1);}
        cx.imageSmoothingEnabled=false;
        cx.drawImage(src,0,0,tW,tH);
        cx.restore();
        let iD=cx.getImageData(0,0,tW,tH);
        if(fV){
            const fl=cx.createImageData(tW,tH);
            for(let y=0;y<tH;y++)for(let x=0;x<tW;x++){
                const s=(y*tW+x)*4, d=((tH-1-y)*tW+x)*4;
                fl.data[d]=iD.data[s]; fl.data[d+1]=iD.data[s+1];
                fl.data[d+2]=iD.data[s+2]; fl.data[d+3]=iD.data[s+3];
            }
            iD=fl;
        }
        const px=iD.data;
        const rgb=new Uint8Array(tW*tH*3);
        let ri=0;
        for(let i=0;i<px.length;i+=4){rgb[ri++]=px[i]; rgb[ri++]=px[i+1]; rgb[ri++]=px[i+2];}
        return {width:tW, height:tH, data:rgb};
    }

    async function uploadImage(){
        const fI=document.getElementById('image-upload');
        if(!fI.files.length){showToast('Select an image first');return}
        try{
            const d=await convertImageToPOVFormat(fI.files[0]);
            const blob=new Blob([d.data],{type:'application/octet-stream'});
            const fd=new FormData();
            fd.append('file',blob,'image_'+d.width+'x'+d.height+'.rgb');
            const res=await fetch('/api/image',{method:'POST',body:fd});
            if(res.ok){
                showToast('Image uploaded! ('+d.width+'x'+d.height+')');
                document.getElementById('mode-select').value='1';
                await changeMode();
            }else{showToast('Upload failed: '+res.statusText)}
        }catch(e){showToast('Upload failed: '+e.message)}
    }

    async function convertImageToPOVFormat(file){
        return new Promise((resolve,reject)=>{
            const img=new Image();const reader=new FileReader();
            reader.onload=(e)=>{
                img.onload=()=>{
                    try{
                        resolve(rasterizeDrawable(img, img.width, img.height, 'upload'));
                    }catch(err){reject(err)}
                };
                img.onerror=reject;img.src=e.target.result;
            };
            reader.onerror=reject;reader.readAsDataURL(file);
        });
    }

    // ===== Procedural Art Generator =====
    function setGenType(type){
        genType=type;
        document.getElementById('btn-organic').style.border=type==='organic'?'1px solid #06b6d4':'1px solid #334155';
        document.getElementById('btn-geometric').style.border=type==='geometric'?'1px solid #a855f7':'1px solid #334155';
    }
    function rollColors(){colorSeed=Math.random();generateArt()}
    function generateArt(){
        const cv=document.getElementById('gen-canvas');const cx=cv.getContext('2d');
        const ledCount=DISPLAY_LEDS;
        const complexity=parseInt(document.getElementById('gen-complexity').value)||8;
        const tH=Math.min(Math.max(ledCount,1),32);
        let tW=Math.min(tH*4,400);
        // Strip is 32 tall and at most 400 wide (400*32*3 = 38400 bytes).
        while(tW>1&&tW*tH*3>38400)tW--;
        cv.width=tW;cv.height=tH;cv.style.display='block';
        cx.fillStyle='#000';cx.fillRect(0,0,tW,tH);
        const hueStart=colorSeed*360;
        if(genType==='organic'){
            for(let i=0;i<complexity;i++){
                const xOff=Math.random()*tW,freq=.01+Math.random()*.04;
                const amp=tH/4+Math.random()*tH/2;
                const hue=(hueStart+i*(360/complexity))%360;
                cx.beginPath();cx.strokeStyle='hsla('+hue+',90%,60%,0.7)';
                cx.lineWidth=2+Math.random()*8;
                for(let x=0;x<=tW;x++){
                    const y=tH/2+Math.sin(x*freq+xOff)*amp+Math.cos(x*freq*.5)*(amp*.3);
                    x===0?cx.moveTo(x,y):cx.lineTo(x,y);
                }
                cx.stroke();
            }
        }else{
            const cols=Math.max(4,Math.floor(complexity*2));
            const cellSize=tW/cols;const rows=Math.floor(tH/cellSize)||1;
            for(let x=0;x<cols;x++)for(let y=0;y<rows;y++){
                if(Math.random()>.4){
                    const hue=(hueStart+Math.random()*60)%360;
                    cx.fillStyle='hsla('+hue+',90%,50%,0.9)';
                    const px=x*cellSize,py=y*cellSize,size=cellSize*(.5+Math.random()*.4);
                    const shape=Math.floor(Math.random()*3);
                    if(shape===0)cx.fillRect(px+(cellSize-size)/2,py+(cellSize-size)/2,size,size);
                    else if(shape===1){cx.beginPath();cx.arc(px+cellSize/2,py+cellSize/2,size/2,0,Math.PI*2);cx.fill()}
                    else{cx.strokeStyle=cx.fillStyle;cx.lineWidth=3;cx.beginPath();cx.moveTo(px,py);cx.lineTo(px+cellSize,py+cellSize);cx.stroke()}
                }
            }
        }
        document.getElementById('btn-upload-gen').style.display='block';
        const box=document.getElementById('img-preview-box');
        box.innerHTML='<img src="'+cv.toDataURL()+'" style="max-width:100%;image-rendering:pixelated">';
        document.getElementById('img-dimensions').textContent=tW+'x'+tH+' (generated)';
        showToast('Pattern generated: '+genType);
    }

    async function uploadGenerated(){
        const cv=document.getElementById('gen-canvas');
        if(!cv.width)return;
        const tW=cv.width,tH=cv.height;
        const payloadSize=tW*tH*3;
        // Strip height is 32. Width stays proportional and is capped at 400.
        if(tW<1||tH<1||tW>400||tH>32||payloadSize>400*32*3){
            showToast('Image too large to upload (max 400x32)');return;
        }
        const cx=cv.getContext('2d');
        const iD=cx.getImageData(0,0,tW,tH);const px=iD.data;
        const rgb=new Uint8Array(payloadSize);let ri=0;
        for(let i=0;i<px.length;i+=4){rgb[ri++]=px[i];rgb[ri++]=px[i+1];rgb[ri++]=px[i+2]}
        const blob=new Blob([rgb],{type:'application/octet-stream'});
        const fd=new FormData();fd.append('file',blob,'image_'+tW+'x'+tH+'.rgb');
        try{
            const res=await fetch('/api/image',{method:'POST',body:fd});
            if(res.ok){
                showToast('Generated image uploaded! ('+tW+'x'+tH+')');
                document.getElementById('mode-select').value='1';await changeMode();
            }else showToast('Upload failed');
        }catch(e){showToast('Upload error: '+e.message)}
    }

    // ===== Sequence Builder =====
    // seqItems: [{kind:'image'|'pattern', name:String, file:File|null, patternId:Number, duration:Number}]
    let seqItems=[];
    const SEQ_PATTERN_NAMES=['Rainbow','Wave','Gradient','Sparkle','Fire','Comet','Breathing',
        'Strobe','Meteor','Wipe','Plasma','VU Meter','Pulse','Audio Rainbow','Center Burst',
        'Audio Sparkle','Split Spin','Theater Chase'];

    function renderSeqTimeline(){
        const tl=document.getElementById('seq-timeline');
        const em=document.getElementById('seq-empty');
        const ctrl=document.getElementById('seq-controls');
        if(seqItems.length===0){
            em.style.display='block';ctrl.style.display='none';
            tl.innerHTML='';tl.appendChild(em);return;
        }
        em.style.display='none';ctrl.style.display='block';
        let html='';
        seqItems.forEach((it,i)=>{
            const icon=it.kind==='pattern'?'&#9889;':'&#128444;';
            html+='<div class="sd-file" style="background:#1e293b;border-radius:8px;margin-bottom:6px">'
                +'<span style="font-size:18px;margin-right:8px">'+icon+'</span>'
                +'<span class="fname">'+it.name+'</span>'
                +'<span style="font-family:monospace;font-size:11px;color:#64748b;margin-right:8px">'+it.duration+'ms</span>'
                +'<div class="actions">'
                +'<button class="btn btn-slate btn-sm btn-icon" onclick="removeSeqItem('+i+')" style="padding:4px 8px">&#10005;</button>'
                +'</div></div>';
        });
        tl.innerHTML=html;
    }
    function removeSeqItem(i){seqItems.splice(i,1);renderSeqTimeline();}

    function addPatternStepToSequence(){
        const pid=parseInt(document.getElementById('seq-pattern-select').value)||0;
        const dur=parseInt(document.getElementById('seq-pattern-dur').value)||2000;
        seqItems.push({kind:'pattern',name:'Pattern: '+SEQ_PATTERN_NAMES[pid],file:null,patternId:pid,duration:Math.max(100,dur)});
        renderSeqTimeline();
        showToast('Pattern added to sequence');
    }

    // pendingUploadFile: the file selected in the image upload input that can also be queued
    function addImageToSequence(){
        const fi=document.getElementById('image-upload');
        if(!fi.files||!fi.files[0]){showToast('Select an image file first');return;}
        const f=fi.files[0];
        const dur=parseInt(document.getElementById('seq-image-dur').value)||3000;
        seqItems.push({kind:'image',name:f.name,file:f,patternId:0,duration:Math.max(100,dur)});
        renderSeqTimeline();
        showToast('Image queued in sequence');
    }

    function clearSequence(){seqItems=[];renderSeqTimeline();document.getElementById('seq-status').textContent='';}

    async function deploySequence(){
        if(seqItems.length===0){showToast('Sequence is empty');return;}
        const btn=document.getElementById('btn-deploy-seq');
        btn.disabled=true;
        const setSeqStatus=t=>{document.getElementById('seq-status').textContent=t;};
        setSeqStatus('Uploading images...');
        const hwItems=[];
        let errors=0;
        for(const it of seqItems){
            if(it.kind==='pattern'){
                hwItems.push({kind:'pattern',index:it.patternId,duration:it.duration});
                continue;
            }
            // Upload image file
            if(!it.file){errors++;continue;}
            try{
                const bmp=await createImageBitmap(it.file);
                const raster=rasterizeDrawable(bmp, bmp.width, bmp.height, 'sequence');
                if(bmp.close)bmp.close();
                const tW=raster.width, tH=raster.height;
                const blob=new Blob([raster.data],{type:'application/octet-stream'});
                const fd=new FormData();fd.append('file',blob,'image_'+tW+'x'+tH+'.rgb');
                const res=await fetch('/api/image',{method:'POST',body:fd});
                if(res.ok){
                    const j=await res.json();
                    hwItems.push({kind:'image',index:j.slot||5,duration:it.duration});
                }else{errors++;}
            }catch(e){errors++;}
        }
        if(hwItems.length===0){setSeqStatus('No items to deploy ('+errors+' error(s))');btn.disabled=false;return;}
        setSeqStatus('Pushing sequence to Teensy...');
        try{
            const loop=document.getElementById('seq-loop').checked;
            const res=await fetch('/api/sequence',{
                method:'POST',
                headers:{'Content-Type':'application/json'},
                body:JSON.stringify({index:1,loop:loop,items:hwItems})
            });
            if(res.ok){
                // Start sequence playback (mode=3, index=1)
                await fetch('/api/mode',{method:'POST',headers:{'Content-Type':'application/json'},
                    body:JSON.stringify({mode:3,index:1})});
                const errTxt=errors>0?' ('+errors+' error(s))':'';
                setSeqStatus('Sequence deployed! ('+hwItems.length+' items'+errTxt+')');
                showToast('Sequence playing!');
            }else{
                setSeqStatus('Failed to push sequence. Check connection.');
            }
        }catch(e){setSeqStatus('Error: '+e.message);}
        btn.disabled=false;
    }

    // ===== Live Draw =====
    const canvas=document.getElementById('live-canvas');
    const ctx=canvas.getContext('2d');
    let isDrawing=false;

    canvas.addEventListener('mousedown',startDrawing);
    canvas.addEventListener('mousemove',draw);
    canvas.addEventListener('mouseup',stopDrawing);
    canvas.addEventListener('mouseleave',stopDrawing);
    canvas.addEventListener('touchstart',(e)=>{e.preventDefault();startDrawing(e.touches[0])});
    canvas.addEventListener('touchmove',(e)=>{e.preventDefault();draw(e.touches[0])});
    canvas.addEventListener('touchend',stopDrawing);

    function startDrawing(e){isDrawing=true;draw(e)}
    function stopDrawing(){isDrawing=false;sendLiveFrame()}
    function draw(e){
        if(!isDrawing)return;
        const rect=canvas.getBoundingClientRect();
        const scaleX=canvas.width/rect.width;
        const scaleY=canvas.height/rect.height;
        const x=(e.clientX-rect.left)*scaleX;
        const y=(e.clientY-rect.top)*scaleY;
        const brushSize=parseInt(document.getElementById('brush-size').value)||5;
        ctx.fillStyle=document.getElementById('draw-color').value;
        ctx.beginPath();ctx.arc(x,y,brushSize,0,Math.PI*2);ctx.fill();
    }
    function clearCanvas(){ctx.clearRect(0,0,canvas.width,canvas.height);sendLiveFrame()}
    function sendLiveFrame(){
        const cw=canvas.width,ch=canvas.height,midY=Math.floor(ch/2);
        const pixels=[];
        for(let i=DISPLAY_LED_START;i<NUM_LEDS;i++){
            const col=i-DISPLAY_LED_START;
            const x=Math.min(cw-1,Math.floor(col*(cw/NUM_LEDS)+(cw/NUM_LEDS)/2));
            const p=ctx.getImageData(x,midY,1,1).data;
            pixels.push({r:p[0],g:p[1],b:p[2]});
            setLEDPreview(i,p[0],p[1],p[2]);
        }
        fetch('/api/live',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({pixels:pixels})});
    }

    // ===== SD Card =====
    async function refreshSDList(){
        try{
            const res=await fetch('/api/sd/list');const d=await res.json();
            const list=document.getElementById('sd-file-list');
            if(d.files&&d.files.length>0){
                list.innerHTML='';
                d.files.forEach(f=>{
                    const el=document.createElement('div');el.className='sd-file';
                    const nameSpan=document.createElement('span');nameSpan.className='fname';nameSpan.textContent=f;
                    const actions=document.createElement('div');actions.className='actions';
                    const loadBtn=document.createElement('button');loadBtn.className='btn btn-green btn-sm btn-icon';loadBtn.textContent='Load';loadBtn.addEventListener('click',()=>loadSDImage(f));
                    const delBtn=document.createElement('button');delBtn.className='btn btn-red btn-sm btn-icon';delBtn.textContent='Delete';delBtn.addEventListener('click',()=>deleteSDImage(f));
                    actions.appendChild(loadBtn);actions.appendChild(delBtn);
                    el.appendChild(nameSpan);el.appendChild(actions);
                    list.appendChild(el);
                });
            }else{list.innerHTML='<div style="text-align:center;color:#475569;font-size:12px;padding:12px">No images on SD card</div>'}
        }catch(e){document.getElementById('sd-file-list').innerHTML='<div style="text-align:center;color:#ef4444;font-size:12px;padding:12px">Error loading list</div>'}
    }
    async function loadSDImage(f){
        try{
            const res=await fetch('/api/sd/load',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({filename:f})});
            if(res.ok){const d=await res.json();showToast('Loaded: '+f+(typeof d.slot==='number'?' (slot '+d.slot+')':''));document.getElementById('mode-select').value='1';if(typeof d.slot==='number'){const idx=document.getElementById('content-index');if(idx)idx.value=String(d.slot);}await changeMode();updateStatus()}
            else showToast('Load failed');
        }catch(e){showToast('Error: '+e.message)}
    }
    async function deleteSDImage(f){
        if(!confirm('Delete '+f+'?'))return;
        try{
            const res=await fetch('/api/sd/delete',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({filename:f})});
            if(res.ok){showToast('Deleted: '+f);refreshSDList()}else showToast('Delete failed');
        }catch(e){showToast('Error: '+e.message)}
    }
    async function updateSDStatus(){
        try{
            const res=await fetch('/api/sd/info');const d=await res.json();
            const st=document.getElementById('sd-status-text');
            const info=document.getElementById('sd-info');
            if(d.present){
                st.textContent='Present';st.style.color='#22c55e';
                info.innerHTML='Total: '+(d.totalSpace/(1024*1024)).toFixed(1)+' MB | Free: '+(d.freeSpace/(1024*1024)).toFixed(1)+' MB';
            }else{st.textContent='Not Present';st.style.color='#ef4444';info.innerHTML=''}
        }catch(e){document.getElementById('sd-status-text').textContent='Error';document.getElementById('sd-status-text').style.color='#ef4444'}
    }

    // ===== Multi-Poi Sync =====
    async function updateSyncStatus(){
        try{
            const res=await fetch('/api/multipoi/status');const d=await res.json();
            document.getElementById('sync-local-name').textContent=d.localName||'--';
            currentSyncMode=d.syncMode||'mirror';
            document.getElementById('sync-mode-display').textContent=currentSyncMode==='mirror'?'Mirror':'Independent';
            const bM=document.getElementById('btn-mirror'),bI=document.getElementById('btn-independent');
            if(currentSyncMode==='mirror'){bM.style.background='#06b6d4';bM.className='btn';bI.style.background='';bI.className='btn btn-slate'}
            else{bI.style.background='#a855f7';bI.className='btn';bM.style.background='';bM.className='btn btn-slate'}
            document.getElementById('independent-controls').style.display=currentSyncMode==='independent'?'block':'none';
            syncPeers=d.peers||[];
            const pairedCount=syncPeers.filter(p=>p.state===3&&p.online).length;
            document.getElementById('sync-paired-status').textContent=pairedCount>0?pairedCount+' peer(s) online':'No peers';
            const peerList=document.getElementById('sync-peer-list');
            if(syncPeers.length===0){peerList.innerHTML='<div style="text-align:center;color:#475569;font-size:12px;padding:12px">No paired poi found. Tap Pair to discover.</div>'}
            else{
                let html='';
                syncPeers.forEach((peer,i)=>{
                    const stN=['None','Discovering','Requesting','Paired'];
                    const pc=peer.online?'#22c55e':'#ef4444';
                    const st=peer.online?'Online':'Offline';
                    html+='<div class="peer-item" style="--pc:'+pc+'"><div><span class="name">'+(peer.name||'Unknown')+'</span><br><span class="meta">'+st+' | '+stN[peer.state]+'</span></div>';
                    html+='<button class="btn btn-red btn-sm btn-icon" onclick="unpairSingle('+i+')" style="width:auto">Unpair</button></div>';
                });
                peerList.innerHTML=html;
            }
            if(currentSyncMode==='independent')renderPeerControls();
        }catch(e){console.error('Sync error:',e)}
    }

    function renderPeerControls(){
        const c=document.getElementById('peer-control-panels');
        const online=syncPeers.filter(p=>p.state===3&&p.online);
        if(online.length===0){c.innerHTML='<div style="text-align:center;color:#475569;font-size:12px">No online peers</div>';return}
        let html='';
        syncPeers.forEach((peer,i)=>{
            if(peer.state!==3||!peer.online)return;
            html+='<div class="peer-panel"><div class="peer-title">'+(peer.name||'Peer '+i)+'</div>';
            html+='<div class="ctrl"><label style="font-size:12px">Mode</label><select id="peer-mode-'+i+'" style="width:100%;padding:8px;background:#0f172a;border:1px solid #334155;border-radius:8px;color:#e2e8f0" onchange="sendPeerMode('+i+')">';
            html+='<option value="0">Idle</option><option value="1">Image</option><option value="2">Pattern</option><option value="3">Sequence</option></select></div>';
            html+='<div class="ctrl"><label style="font-size:12px">Quick Pattern</label><div class="grid3">';
            [{t:0,n:'Rainbow'},{t:4,n:'Fire'},{t:5,n:'Comet'},{t:6,n:'Breathe'},{t:10,n:'Plasma'},{t:3,n:'Sparkle'},{t:16,n:'Split'},{t:17,n:'Chase'},{t:7,n:'Strobe'}].forEach(p=>{
                html+='<button class="btn btn-sm" style="background:#a855f7;width:auto" onclick="sendPeerPattern('+i+','+p.t+')">'+p.n+'</button>';
            });
            html+='</div></div>';
            html+='<div class="ctrl"><label style="font-size:12px">Brightness <span id="peer-bv-'+i+'">'+(peer.brightness||128)+'</span></label>';
            html+='<input type="range" min="0" max="199" value="'+(peer.brightness||128)+'" oninput="sendPeerBrightness('+i+',this.value);document.getElementById(\'peer-bv-'+i+'\').textContent=this.value"></div>';
            html+='</div>';
        });
        c.innerHTML=html;
    }

    async function setSyncMode(mode){
        try{await fetch('/api/multipoi/syncmode',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({mode:mode})});currentSyncMode=mode;updateSyncStatus()}catch(e){console.error(e)}
    }
    async function pairPoi(){try{await fetch('/api/multipoi/pair',{method:'POST'});showToast('Pairing...');setTimeout(updateSyncStatus,2000)}catch(e){console.error(e)}}
    async function unpairPoi(){try{await fetch('/api/multipoi/unpair',{method:'POST'});updateSyncStatus()}catch(e){console.error(e)}}
    async function unpairSingle(i){try{await fetch('/api/multipoi/unpair',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({index:i})});updateSyncStatus()}catch(e){console.error(e)}}
    async function sendPeerMode(i){
        const mode=parseInt(document.getElementById('peer-mode-'+i).value);
        try{await fetch('/api/multipoi/peercmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({peer:i,cmd:'mode',mode:mode,index:0})})}catch(e){console.error(e)}
    }
    async function sendPeerPattern(i,type){
        const c1=hexToRgb(document.getElementById('color1').value),c2=hexToRgb(document.getElementById('color2').value);
        const speed=parseInt(document.getElementById('pattern-speed').value);
        try{await fetch('/api/multipoi/peercmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({peer:i,cmd:'pattern',index:0,type:type,color1:c1,color2:c2,speed:speed})})}catch(e){console.error(e)}
    }
    async function sendPeerBrightness(i,b){
        try{await fetch('/api/multipoi/peercmd',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({peer:i,cmd:'brightness',brightness:parseInt(b)})})}catch(e){console.error(e)}
    }

    // ===== Settings =====
    async function loadConfig(){
        try{
            const res=await fetch('/api/device/config');const d=await res.json();
            document.getElementById('cfg-device-name').value=d.deviceName||'';
            document.getElementById('cfg-sync-group').value=d.syncGroup||'';
            document.getElementById('cfg-auto-sync').checked=d.autoSync||false;
            document.getElementById('cfg-device-id').textContent='Device ID: '+(d.deviceId||'--');
        }catch(e){}
    }
    async function saveConfig(){
        const body={
            deviceName:document.getElementById('cfg-device-name').value,
            syncGroup:document.getElementById('cfg-sync-group').value,
            autoSync:document.getElementById('cfg-auto-sync').checked
        };
        try{
            const res=await fetch('/api/device/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(body)});
            document.getElementById('cfg-status').textContent=res.ok?'Configuration saved!':'Save failed';
            document.getElementById('cfg-status').style.color=res.ok?'#22c55e':'#ef4444';
            showToast(res.ok?'Config saved':'Save failed');
        }catch(e){document.getElementById('cfg-status').textContent='Error: '+e.message;document.getElementById('cfg-status').style.color='#ef4444'}
    }

    // ===== WiFi Manager =====
    let _wifiPollTimer=null;

    async function loadWifiStatus(){
        try{
            const res=await fetch('/api/wifi/status');
            const d=await res.json();
            const dot=document.getElementById('wifi-sta-dot');
            const txt=document.getElementById('wifi-sta-text');
            const ip=document.getElementById('wifi-sta-ip');
            const disBtn=document.getElementById('wifi-disconnect-btn');
            const form=document.getElementById('wifi-connect-form');
            const mdnsRow=document.getElementById('wifi-mdns-row');
            const mdnsEl=document.getElementById('wifi-mdns');
            if(d.staConnected){
                dot.style.background='#22c55e';
                txt.textContent=d.savedSsid||'Connected';
                txt.style.color='#22c55e';
                ip.textContent=d.staIp;
                disBtn.style.display='block';
                form.style.display='none';
            }else{
                dot.style.background='#475569';
                txt.textContent=d.savedSsid?'Not connected ('+d.savedSsid+' saved)':'Not connected';
                txt.style.color='#94a3b8';
                ip.textContent='';
                disBtn.style.display='none';
                form.style.display='block';
                if(d.savedSsid&&!document.getElementById('wifi-ssid-input').value){
                    document.getElementById('wifi-ssid-input').value=d.savedSsid;
                }
            }
            if(d.staConnected && d.mdnsName){
                mdnsEl.textContent='http://'+d.mdnsName+'.local';
                mdnsRow.style.display='block';
            }else{
                mdnsRow.style.display='none';
                mdnsEl.textContent='';
            }
            return d;
        }catch(e){return null;}
    }

    async function scanWifi(){
        const btn=document.getElementById('wifi-scan-btn');
        const list=document.getElementById('wifi-scan-list');
        btn.textContent='Scanning...';
        btn.disabled=true;
        list.style.display='none';
        try{
            let d=null;
            let retries=0;
            const MAX_RETRIES=8;
            while(retries<MAX_RETRIES){
                const res=await fetch('/api/wifi/scan');
                d=await res.json();
                if(!d.scanning)break;
                retries++;
                await new Promise(r=>setTimeout(r,1500));
            }
            if(d&&!d.scanning&&d.networks&&d.networks.length>0){
                list.innerHTML='<option value="">-- select a network --</option>';
                d.networks.forEach(n=>{
                    const opt=document.createElement('option');
                    opt.value=n.ssid;
                    const bars=n.rssi>-60?'[####]':n.rssi>-75?'[###.]':n.rssi>-85?'[##..]':'[#...]';
                    opt.textContent=n.ssid+'  '+bars+(n.secure?'  [lock]':'');
                    list.appendChild(opt);
                });
                list.style.display='block';
                showToast('Found '+d.networks.length+' networks');
            }else{
                showToast('No networks found');
            }
        }catch(e){showToast('Scan failed');}
        btn.textContent='Scan';
        btn.disabled=false;
    }

    async function connectWifi(){
        const ssid=document.getElementById('wifi-ssid-input').value.trim();
        const pass=document.getElementById('wifi-pass-input').value;
        if(!ssid){showToast('Enter a network name');return;}
        const msg=document.getElementById('wifi-status-msg');
        msg.textContent='Connecting...';
        msg.style.color='#f59e0b';
        try{
            await fetch('/api/wifi/connect',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({ssid,password:pass})});
            let attempts=0;
            if(_wifiPollTimer)clearInterval(_wifiPollTimer);
            _wifiPollTimer=setInterval(async()=>{
                attempts++;
                try{
                    const res=await fetch('/api/wifi/status');
                    const d=await res.json();
                    if(!!d.staConnected){
                        clearInterval(_wifiPollTimer);_wifiPollTimer=null;
                        await loadWifiStatus();
                        msg.textContent='Connected to network!';
                        msg.style.color='#22c55e';
                        showToast('Connected to '+ssid);
                    }else if(attempts>=10){
                        clearInterval(_wifiPollTimer);_wifiPollTimer=null;
                        msg.textContent='Connection timed out. Check credentials.';
                        msg.style.color='#ef4444';
                    }else{
                        msg.textContent='Connecting... ('+attempts+'/10)';
                    }
                }catch(e){
                    if(attempts>=10){
                        clearInterval(_wifiPollTimer);_wifiPollTimer=null;
                        msg.textContent='Connection timed out. Check credentials.';
                        msg.style.color='#ef4444';
                    }else{
                        msg.textContent='Connecting... ('+attempts+'/10)';
                    }
                }
            },1500);
        }catch(e){msg.textContent='Connection request failed. Please try again.';msg.style.color='#ef4444';}
    }

    async function disconnectWifi(){
        try{
            await fetch('/api/wifi/disconnect',{method:'POST'});
            document.getElementById('wifi-ssid-input').value='';
            document.getElementById('wifi-pass-input').value='';
            document.getElementById('wifi-status-msg').textContent='';
            await loadWifiStatus();
            showToast('Disconnected from router network');
        }catch(e){}
    }

    function toggleWifiPass(){
        const inp=document.getElementById('wifi-pass-input');
        const btn=document.getElementById('wifi-pass-eye');
        if(inp.type==='password'){inp.type='text';btn.textContent='hide';}
        else{inp.type='password';btn.textContent='show';}
    }

    // ===== PWA =====
    let deferredPrompt;
    window.addEventListener('beforeinstallprompt',(e)=>{
        e.preventDefault();deferredPrompt=e;
        const btn=document.getElementById('installButton');btn.style.display='block';
        btn.addEventListener('click',async()=>{
            if(deferredPrompt){deferredPrompt.prompt();const{outcome}=await deferredPrompt.userChoice;deferredPrompt=null;btn.style.display='none'}
        });
    });
    if('serviceWorker' in navigator){navigator.serviceWorker.register('/sw.js').catch(()=>{})}

    // ===== Initialize =====
    initLEDPreview();
    animateLEDPreview();
    updateStatus();
    async function updateBattery(){
        try{
            const res=await fetch('/api/battery');
            const b=await res.json();
            const el=document.getElementById('battery-display');
            if(!el)return;
            if(b.cutoffLatched){
                el.textContent='Cutoff';
                el.className='stat-value err';
                return;
            }
            if(!b.present){
                el.textContent='No sensor';
                el.className='stat-value';
                return;
            }
            if(!b.pack){
                el.textContent='No pack';
                el.className='stat-value';
                return;
            }
            if(b.cutoffPending){
                el.textContent='Shutoff';
                el.className='stat-value err';
                return;
            }
            const volts=Number(b.voltage);
            const pct=Math.round(Number(b.percent));
            el.textContent=volts.toFixed(1)+'V '+pct+'%';
            el.className='stat-value '+(b.critical||b.low?'err':'ok');
        }catch(e){
            const el=document.getElementById('battery-display');
            if(el){el.textContent='--';el.className='stat-value';}
        }
    }

    function batteryLimitsOk(warn, crit, cut, mah){
        if(!(warn>6 && warn<=12.6 && crit>6 && crit<=12.6 && cut>6 && cut<=12.6)) return 'Each voltage must be above 6 V and at most 12.6 V.';
        if(!(cut<crit && crit<warn)) return 'Cutoff must be below critical, and critical below the warning.';
        if(!(mah>=100 && mah<=20000)) return 'Capacity must be from 100 to 20000 mAh.';
        return '';
    }
    async function loadBatteryConfig(){
        try{
            const res=await fetch('/api/battery/config');
            const c=await res.json();
            if(!res.ok) return;
            document.getElementById('bat-warn').value=Number(c.warnVoltage).toFixed(2);
            document.getElementById('bat-crit').value=Number(c.criticalVoltage).toFixed(2);
            document.getElementById('bat-cut').value=Number(c.cutoffVoltage).toFixed(2);
            document.getElementById('bat-mah').value=c.capacityMah;
            document.getElementById('bat-en').checked=!!c.cutoffEnabled;
        }catch(e){}
    }
    async function saveBatteryConfig(){
        const warn=Number(document.getElementById('bat-warn').value);
        const crit=Number(document.getElementById('bat-crit').value);
        const cut=Number(document.getElementById('bat-cut').value);
        const mah=Number(document.getElementById('bat-mah').value);
        const msg=document.getElementById('bat-msg');
        const why=batteryLimitsOk(warn, crit, cut, mah);
        if(why){ msg.textContent=why; msg.style.color='#f87171'; return; }
        try{
            const res=await fetch('/api/battery/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({
                warnVoltage:warn, criticalVoltage:crit, cutoffVoltage:cut, cutoffEnabled:document.getElementById('bat-en').checked, capacityMah:mah
            })});
            const body=await res.json();
            msg.textContent=res.ok?'Saved on the Teensy.':(body.error||'Rejected');
            msg.style.color=res.ok?'#4ade80':'#f87171';
        }catch(e){
            msg.textContent='No reply from the poi.';
            msg.style.color='#f87171';
        }
    }

    function columnDegrees(cm){
        const deg=(1000/144)/(cm*10)*(180/Math.PI);
        return Math.round(deg*100)/100;
    }
    function applyAutoPitch(){
        const auto=document.getElementById('spin-auto');
        const deg=document.getElementById('spin-deg');
        if(!auto||!deg) return;
        deg.disabled=auto.checked;
        if(!auto.checked) return;
        const cm=Number(document.getElementById('spin-radius').value);
        if(cm>=10 && cm<=150) deg.value=columnDegrees(cm).toFixed(2);
    }
    function spinLimitsOk(centi, minRate, radius){
        if(!(radius>=10 && radius<=150)) return 'Spin radius must be from 10 to 150 cm.';
        if(!(centi>=20 && centi<=1000)) return 'Degrees per column must be from 0.2 to 10.';
        if(!(minRate>=30 && minRate<=1500)) return 'Minimum rate must be from 30 to 1500 deg/s.';
        return '';
    }
    async function updateSpin(){
        try{
            const res=await fetch('/api/spin');
            const s=await res.json();
            const el=document.getElementById('spin-display');
            const readout=document.getElementById('spin-readout');
            if(!el||!readout)return;
            if(!s.present){
                el.textContent='No gyro';
                el.className='stat-value';
                readout.textContent='No GY-521. Column timing stays on the frame rate.';
                return;
            }
            const rpm=Math.abs(Number(s.rpm));
            const rev=Math.abs(Number(s.revPerSec));
            const text=rev.toFixed(2)+' rev/s · '+rpm.toFixed(0)+' RPM';
            el.textContent=s.tracking?rpm.toFixed(0)+' RPM':'fixed';
            el.className='stat-value '+(s.tracking?'ok':'');
            readout.textContent=text+(s.tracking?' · columns tracking spin':' · fixed column timing');
        }catch(e){
            const el=document.getElementById('spin-display');
            if(el){el.textContent='--';el.className='stat-value';}
        }
    }
    async function loadSpinConfig(){
        try{
            const res=await fetch('/api/spin/config');
            const c=await res.json();
            if(!res.ok) return;
            document.getElementById('spin-radius').value=c.radiusCm;
            document.getElementById('spin-deg').value=Number(c.degreesPerColumn).toFixed(2);
            document.getElementById('spin-min').value=c.minRateDegPerSec;
            document.getElementById('spin-en').checked=!!c.syncEnabled;
            document.getElementById('spin-auto').checked=!!c.autoPitch;
            applyAutoPitch();
            const axis=document.getElementById('spin-axis');
            const pitch=(typeof c.ledPitchMm==='number')?c.ledPitchMm.toFixed(2):'6.94';
            if(axis) axis.textContent='Gyro axis '+c.axis+' (index '+c.axisIndex+'), full scale ±'+c.fullScaleDps+' deg/s. LED pitch '+pitch+' mm. The image repeats; it is not stretched around the circle.';
        }catch(e){}
    }
    function showSelfTest(body){
        const out=document.getElementById('selftest-out');
        if(!out) return;
        if(body&&Array.isArray(body.lines)&&body.lines.length){
            out.textContent=body.lines.join('\n');
            out.style.color=body.pass?'#4ade80':'#f87171';
        }else if(body&&body.error){
            out.textContent=body.error;
            out.style.color='#f87171';
        }else{
            out.textContent='Not run.';
            out.style.color='#e2e8f0';
        }
    }
    async function loadSelfTest(){
        try{
            const res=await fetch('/api/selftest');
            showSelfTest(await res.json());
        }catch(e){}
    }
    async function runSelfTest(){
        const btn=document.getElementById('selftest-btn');
        const out=document.getElementById('selftest-out');
        if(btn) btn.disabled=true;
        if(out){out.textContent='Running...';out.style.color='#e2e8f0';}
        try{
            const res=await fetch('/api/selftest',{method:'POST'});
            showSelfTest(await res.json());
        }catch(e){
            if(out){out.textContent='No reply from the poi.';out.style.color='#f87171';}
        }
        if(btn) btn.disabled=false;
    }
    async function saveSpinConfig(){
        const radius=Math.round(Number(document.getElementById('spin-radius').value));
        const deg=Number(document.getElementById('spin-deg').value);
        const centi=Math.round(deg*100);
        const minRate=Math.round(Number(document.getElementById('spin-min').value));
        const msg=document.getElementById('spin-msg');
        const why=spinLimitsOk(centi, minRate, radius);
        if(why){ msg.textContent=why; msg.style.color='#f87171'; return; }
        try{
            const res=await fetch('/api/spin/config',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({
                syncEnabled:document.getElementById('spin-en').checked,
                autoPitch:document.getElementById('spin-auto').checked,
                radiusCm:radius,
                degreesPerColumn:centi/100,
                minRateDegPerSec:minRate
            })});
            const body=await res.json();
            msg.textContent=res.ok?'Saved on the Teensy.':(body.error||'Rejected');
            msg.style.color=res.ok?'#4ade80':'#f87171';
        }catch(e){
            msg.textContent='No reply from the poi.';
            msg.style.color='#f87171';
        }
    }

    setInterval(updateStatus,2000);
    updateBattery();
    loadBatteryConfig();
    setInterval(updateBattery,2000);
    updateSpin();
    loadSpinConfig();
    loadSelfTest();
    setInterval(updateSpin,2000);
    updateSDStatus();refreshSDList();
    setInterval(updateSDStatus,5000);
    setInterval(refreshSDList,10000);
    updateSyncStatus();
    setInterval(updateSyncStatus,3000);
    loadConfig();
    loadWifiStatus();
    </script>
</body>
</html>
)rawliteral";

void handleRoot() {
  // Prefer SPIFFS index.html (uploaded via uploadfs from webui/dist)
  if (SPIFFS.exists("/index.html")) {
    File file = SPIFFS.open("/index.html", "r");
    if (file) {
      server.streamFile(file, "text/html");
      file.close();
      return;
    }
  }
  // Fallback to embedded root page
  size_t len = strlen_P(rootPage);
  server.setContentLength(len);
  server.send(200, "text/html", "");
  const size_t chunkSize = 1024;
  for (size_t i = 0; i < len; i += chunkSize) {
    char buf[chunkSize + 1];
    size_t n = min(chunkSize, len - i);
    memcpy_P(buf, rootPage + i, n);
    buf[n] = 0;
    server.sendContent(buf, n);
  }
}

void handleStatus() {
  // Use ArduinoJson for efficient JSON serialization
  JsonDocument doc;
  doc["connected"] = state.connected;
  doc["mode"] = state.currentMode;
  doc["index"] = state.currentIndex;
  doc["brightness"] = state.brightness;
  doc["framerate"] = state.frameRate;
  doc["sdCardPresent"] = state.sdCardPresent;
  doc["powerMode"] = state.powerMode;
  doc["count"] = state.imageCount > 0 ? state.imageCount : 10;  // Default: Teensy MAX_IMAGES without PSRAM
  
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleBattery() {
  // Teensy command 0x11. Reply marker 0xBE, 8 payload bytes, then 0xFE.
  uint8_t buffer[16];
  size_t bytesRead = 0;
  JsonDocument doc;
  doc["shuntOhms"] = kBatteryShuntOhms;
  doc["buckEnPin"] = kTeensyBuckEnPin;

  if (g_teensyUart.commandReply(0x11, nullptr, 0, 0xBE, buffer, sizeof(buffer), bytesRead, 300, 8) && bytesRead >= 8) {
    noteCutoffFromUart();
    const uint8_t flags = buffer[0];
    const uint16_t centiVolts = ((uint16_t)buffer[1] << 8) | buffer[2];
    const int16_t milliAmps = (int16_t)(((uint16_t)buffer[3] << 8) | buffer[4]);
    const uint8_t pct = buffer[5];
    const int16_t runtimeMin = (int16_t)(((uint16_t)buffer[6] << 8) | buffer[7]);
    const bool present = (flags & 0x01) != 0;
    const float volts = centiVolts / 100.0f;
    const float amps = milliAmps / 1000.0f;
    const bool pack = present && ((flags & 0x08) != 0) && volts >= kBatteryPackPresentVolts;
    doc["present"] = present;
    doc["pack"] = pack;
    doc["voltage"] = present ? volts : 0;
    doc["current"] = present ? amps : 0;
    doc["power"] = present ? (volts * amps) : 0;
    doc["percent"] = present ? pct : 0;
    doc["runtimeMinutes"] = present ? runtimeMin : -1;
    doc["low"] = pack && ((flags & 0x02) != 0);
    doc["critical"] = pack && ((flags & 0x04) != 0);
    doc["cutoffPending"] = (flags & 0x10) != 0;
    doc["cutoffLatched"] = ((flags & 0x20) != 0) || g_packCutoffNotice;
  } else {
    doc["present"] = false;
    doc["pack"] = false;
    doc["voltage"] = 0;
    doc["current"] = 0;
    doc["power"] = 0;
    doc["percent"] = 0;
    doc["runtimeMinutes"] = -1;
    doc["low"] = false;
    doc["critical"] = false;
    doc["cutoffPending"] = false;
    noteCutoffFromUart();
    doc["cutoffLatched"] = g_packCutoffNotice;
    doc["error"] = "no battery reading";
  }

  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

static int batteryCenti(float volts) {
  return (int)(volts * 100.0f + 0.5f);
}

static bool batteryConfigAccepted(float warn, float critical, float cutoff, float capacity) {
  const int warnCenti = batteryCenti(warn);
  const int criticalCenti = batteryCenti(critical);
  const int cutoffCenti = batteryCenti(cutoff);
  if (warnCenti < 601 || warnCenti > 1260) return false;
  if (criticalCenti < 601 || criticalCenti > 1260) return false;
  if (cutoffCenti < 601 || cutoffCenti > 1260) return false;
  if (!(cutoffCenti < criticalCenti && criticalCenti < warnCenti)) return false;
  if (capacity < 100.0f || capacity > 20000.0f) return false;
  return true;
}

static void writeBatteryConfigJson(JsonDocument& doc, float warn, float critical, float cutoff, bool enabled, int capacity, bool fromTeensy) {
  doc["warnVoltage"] = warn;
  doc["criticalVoltage"] = critical;
  doc["cutoffVoltage"] = cutoff;
  doc["cutoffEnabled"] = enabled;
  doc["capacityMah"] = capacity;
  doc["shuntOhms"] = kBatteryShuntOhms;
  doc["cutoffDebounceMs"] = kBatteryCutoffDebounceMs;
  doc["buckEnPin"] = kTeensyBuckEnPin;
  doc["fromTeensy"] = fromTeensy;
}

void handleGetBatteryConfig() {
  uint8_t buffer[16];
  size_t bytesRead = 0;
  JsonDocument doc;
  float warn = kBatteryLowVolts;
  float critical = kBatteryCriticalVolts;
  float cutoff = kBatteryCutoffVolts;
  bool enabled = true;
  int capacity = kBatteryCapacityMah;
  bool fromTeensy = false;
  if (g_teensyUart.commandReply(0x12, nullptr, 0, 0xB1, buffer, sizeof(buffer), bytesRead, 300, 9) && bytesRead >= 9) {
    noteCutoffFromUart();
    warn = (((uint16_t)buffer[0] << 8) | buffer[1]) / 100.0f;
    critical = (((uint16_t)buffer[2] << 8) | buffer[3]) / 100.0f;
    cutoff = (((uint16_t)buffer[4] << 8) | buffer[5]) / 100.0f;
    enabled = buffer[6] != 0;
    capacity = ((uint16_t)buffer[7] << 8) | buffer[8];
    fromTeensy = true;
  }
  writeBatteryConfigJson(doc, warn, critical, cutoff, enabled, capacity, fromTeensy);
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSetBatteryConfig() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }
  if (doc["warnVoltage"].isNull() || doc["criticalVoltage"].isNull() || doc["cutoffVoltage"].isNull()
      || doc["cutoffEnabled"].isNull() || doc["capacityMah"].isNull()) {
    server.send(400, "application/json", "{\"error\":\"warnVoltage, criticalVoltage, cutoffVoltage, cutoffEnabled, and capacityMah are required\"}");
    return;
  }
  const float warn = doc["warnVoltage"].as<float>();
  const float critical = doc["criticalVoltage"].as<float>();
  const float cutoff = doc["cutoffVoltage"].as<float>();
  const float capacity = doc["capacityMah"].as<float>();
  bool enabled = false;
  if (doc["cutoffEnabled"].is<bool>()) enabled = doc["cutoffEnabled"].as<bool>();
  else enabled = doc["cutoffEnabled"].as<int>() != 0;
  if (!batteryConfigAccepted(warn, critical, cutoff, capacity)) {
    server.send(400, "application/json", "{\"error\":\"Voltages must be above 6 V and at most 12.6 V, with cutoff below critical below warn. Capacity is 100 to 20000 mAh.\"}");
    return;
  }

  const uint16_t warnCenti = (uint16_t)batteryCenti(warn);
  const uint16_t criticalCenti = (uint16_t)batteryCenti(critical);
  const uint16_t cutoffCenti = (uint16_t)batteryCenti(cutoff);
  const uint16_t capacityMah = (uint16_t)(capacity + 0.5f);
  uint8_t payload[9] = {
    (uint8_t)(warnCenti >> 8), (uint8_t)(warnCenti & 0xFF),
    (uint8_t)(criticalCenti >> 8), (uint8_t)(criticalCenti & 0xFF),
    (uint8_t)(cutoffCenti >> 8), (uint8_t)(cutoffCenti & 0xFF),
    enabled ? (uint8_t)1 : (uint8_t)0,
    (uint8_t)(capacityMah >> 8), (uint8_t)(capacityMah & 0xFF)
  };
  const TeensyAckResult ack = g_teensyUart.commandAck(0x13, payload, 9, 400);
  noteCutoffFromUart();
  if (ack == kTeensyAckRejected) {
    server.send(400, "application/json", "{\"error\":\"Teensy rejected the pack limits\"}");
    return;
  }
  if (ack != kTeensyAckOk) {
    sendTeensyAckFailure(ack);
    return;
  }
  JsonDocument reply;
  writeBatteryConfigJson(reply, warnCenti / 100.0f, criticalCenti / 100.0f, cutoffCenti / 100.0f, enabled, capacityMah, true);
  String response;
  serializeJson(reply, response);
  server.send(200, "application/json", response);
}

static bool spinConfigAccepted(int radiusCm, int centi, int minRate) {
  if (radiusCm < kSpinRadiusMin || radiusCm > kSpinRadiusMax) return false;
  if (centi < kSpinColumnCentidegMin || centi > kSpinColumnCentidegMax) return false;
  if (minRate < kSpinMinRateMin || minRate > kSpinMinRateMax) return false;
  return true;
}

static bool jsonBool(JsonVariant value) {
  if (value.is<bool>()) return value.as<bool>();
  return value.as<int>() != 0;
}

static void writeSpinJson(JsonDocument& doc, uint8_t flags, uint8_t axis, int degPerSec, int rpmTenths, int revHundredths, bool fromTeensy) {
  const bool present = fromTeensy && ((flags & 0x01) != 0);
  doc["present"] = present;
  doc["sample"] = present && ((flags & 0x02) != 0);
  doc["syncEnabled"] = present && ((flags & 0x04) != 0);
  doc["tracking"] = present && ((flags & 0x08) != 0);
  doc["axis"] = spinAxisName(axis);
  doc["axisIndex"] = axis;
  doc["degPerSec"] = present ? degPerSec : 0;
  doc["rpm"] = present ? (rpmTenths / 10.0f) : 0;
  doc["revPerSec"] = present ? (revHundredths / 100.0f) : 0;
  doc["fullScaleDps"] = kSpinFullScaleDps;
}

void handleSpin() {
  // Teensy command 0x14. Reply marker 0xBF, 8 payload bytes, then 0xFE.
  uint8_t buffer[16];
  size_t bytesRead = 0;
  JsonDocument doc;
  if (g_teensyUart.commandReply(0x14, nullptr, 0, 0xBF, buffer, sizeof(buffer), bytesRead, 300, 8) && bytesRead >= 8) {
    noteCutoffFromUart();
    const uint8_t flags = buffer[0];
    const uint8_t axis = buffer[1];
    const int16_t dps = (int16_t)(((uint16_t)buffer[2] << 8) | buffer[3]);
    const int16_t rpm10 = (int16_t)(((uint16_t)buffer[4] << 8) | buffer[5]);
    const int16_t rev100 = (int16_t)(((uint16_t)buffer[6] << 8) | buffer[7]);
    writeSpinJson(doc, flags, axis, dps, rpm10, rev100, true);
  } else {
    writeSpinJson(doc, 0, kSpinAxisIndex, 0, 0, 0, false);
    doc["error"] = "no spin reading";
  }

  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

static void writeSpinConfigJson(JsonDocument& doc, bool enabled, bool autoPitch, int radiusCm, int centi, int minRate, uint8_t axis, bool fromTeensy) {
  doc["syncEnabled"] = enabled;
  doc["autoPitch"] = autoPitch;
  doc["radiusCm"] = radiusCm;
  doc["degreesPerColumn"] = centi / 100.0;
  doc["minRateDegPerSec"] = minRate;
  doc["ledPitchMm"] = ((int)(kSpinLedPitchMm * 100.0f + 0.5f)) / 100.0;
  doc["axis"] = spinAxisName(axis);
  doc["axisIndex"] = axis;
  doc["fullScaleDps"] = kSpinFullScaleDps;
  doc["columnMinUs"] = kSpinColumnMinUs;
  doc["columnMaxUs"] = kSpinColumnMaxUs;
  doc["fromTeensy"] = fromTeensy;
}

void handleGetSpinConfig() {
  uint8_t buffer[16];
  size_t bytesRead = 0;
  JsonDocument doc;
  bool enabled = kSpinSyncEnabled;
  bool autoPitch = kSpinAutoPitch;
  int radius = kSpinRadiusCm;
  int centi = columnCentidegForRadius(kSpinRadiusCm);
  int minRate = kSpinMinRateDps;
  uint8_t axis = kSpinAxisIndex;
  bool fromTeensy = false;
  if (g_teensyUart.commandReply(0x15, nullptr, 0, 0xB2, buffer, sizeof(buffer), bytesRead, 300, 8) && bytesRead >= 8) {
    noteCutoffFromUart();
    enabled = buffer[0] != 0;
    autoPitch = buffer[1] != 0;
    radius = buffer[2];
    centi = ((uint16_t)buffer[3] << 8) | buffer[4];
    minRate = ((uint16_t)buffer[5] << 8) | buffer[6];
    axis = buffer[7];
    fromTeensy = true;
  }
  writeSpinConfigJson(doc, enabled, autoPitch, radius, centi, minRate, axis, fromTeensy);
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSetSpinConfig() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }
  if (doc["syncEnabled"].isNull() || doc["autoPitch"].isNull() || doc["radiusCm"].isNull() || doc["degreesPerColumn"].isNull() || doc["minRateDegPerSec"].isNull()) {
    server.send(400, "application/json", "{\"error\":\"syncEnabled, autoPitch, radiusCm, degreesPerColumn, and minRateDegPerSec are required\"}");
    return;
  }
  const int radius = (int)(doc["radiusCm"].as<float>() + 0.5f);
  const int centi = (int)(doc["degreesPerColumn"].as<float>() * 100.0f + 0.5f);
  const int minRate = (int)(doc["minRateDegPerSec"].as<float>() + 0.5f);
  const bool enabled = jsonBool(doc["syncEnabled"]);
  const bool autoPitch = jsonBool(doc["autoPitch"]);
  if (!spinConfigAccepted(radius, centi, minRate)) {
    server.send(400, "application/json", "{\"error\":\"Radius must be from 10 to 150 cm. Degrees per column must be from 0.2 to 10. Minimum rate must be from 30 to 1500 deg/s.\"}");
    return;
  }
  const int effective = autoPitch ? columnCentidegForRadius(radius) : centi;

  uint8_t payload[7] = {
    enabled ? (uint8_t)1 : (uint8_t)0,
    autoPitch ? (uint8_t)1 : (uint8_t)0,
    (uint8_t)radius,
    (uint8_t)((centi >> 8) & 0xFF),
    (uint8_t)(centi & 0xFF),
    (uint8_t)((minRate >> 8) & 0xFF),
    (uint8_t)(minRate & 0xFF)
  };
  const TeensyAckResult ack = g_teensyUart.commandAck(0x16, payload, 7, 400);
  noteCutoffFromUart();
  if (ack == kTeensyAckRejected) {
    server.send(400, "application/json", "{\"error\":\"Teensy rejected the spin settings\"}");
    return;
  }
  if (ack != kTeensyAckOk) {
    sendTeensyAckFailure(ack);
    return;
  }
  JsonDocument reply;
  writeSpinConfigJson(reply, enabled, autoPitch, radius, effective, minRate, kSpinAxisIndex, true);
  String response;
  serializeJson(reply, response);
  server.send(200, "application/json", response);
}

void handleSetMode() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");

    JsonDocument doc;
    if (deserializeJson(doc, body)) {
      server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
      return;
    }
    cancelBankPlayback(false);  // valid display command takes over
    if (doc["mode"].is<int>()) {
      state.currentMode = doc["mode"].as<uint8_t>();
    }
    if (doc["index"].is<int>()) {
      state.currentIndex = doc["index"].as<uint8_t>();
    }
    
    uint8_t payload[2] = {state.currentMode, state.currentIndex};
    if (!teensyAckOrFail(0x01, payload, 2)) return;

    // Broadcast to paired peers via ESP-NOW (mirror mode)
    if (!_syncCommandInProgress) {
      espNowSync.broadcastModeChange(state.currentMode, state.currentIndex);
    }

    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
  }
}

void handleSetBrightness() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc["brightness"].is<int>()) {
      server.send(400, "application/json", "{\"error\":\"Invalid data\"}");
      return;
    }
    state.brightness = clampBrightness(doc["brightness"].as<int>());

    if (!teensyAckOrFail(0x06, &state.brightness, 1)) return;

    // Broadcast to paired peers via ESP-NOW (mirror mode)
    if (!_syncCommandInProgress) {
      espNowSync.broadcastBrightness(state.brightness);
    }

    server.send(200, "application/json", "{\"status\":\"ok\"}");
    return;
  }
  server.send(400, "application/json", "{\"error\":\"Invalid data\"}");
}

void handleSetFrameRate() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc["framerate"].is<int>()) {
      server.send(400, "application/json", "{\"error\":\"Invalid data\"}");
      return;
    }
    const int requested = doc["framerate"].as<int>();
    state.frameRate = clampFrameRateFps(requested);
    state.cachedFrameDelay = cachedFrameDelayFromFps(state.frameRate);

    // Send FPS to Teensy via 2-byte protocol (Teensy clamps again)
    uint16_t fps = state.frameRate;
    uint8_t payload[2] = {(uint8_t)(fps >> 8), (uint8_t)(fps & 0xFF)};
    if (!teensyAckOrFail(0x07, payload, 2)) return;

    // Broadcast to paired peers via ESP-NOW (mirror mode)
    if (!_syncCommandInProgress) {
      espNowSync.broadcastFrameRate(state.frameRate);
    }

    JsonDocument resp;
    resp["status"] = "ok";
    resp["framerate"] = (int)state.frameRate;
    resp["requested"] = requested;
    resp["clamped"] = requested != (int)state.frameRate;
    String respStr;
    serializeJson(resp, respStr);
    server.send(200, "application/json", respStr);
    return;
  }
  server.send(400, "application/json", "{\"error\":\"Invalid data\"}");
}

void handlePowerMode() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");
    int idx = body.indexOf("\"mode\":");
    if (idx != -1) {
      int start = idx + 7;
      while (start < (int)body.length() && (body[start] == ' ' || body[start] == '"')) start++;
      String modeStr = body.substring(start);
      modeStr = modeStr.substring(0, modeStr.indexOf('"'));

      uint8_t cpuMhz = 160;
      uint16_t fpsLimit = 60;
      uint8_t brightnessLimit = MAX_BRIGHTNESS;

      if (modeStr == "performance") {
        state.powerMode = 0;
        cpuMhz = 240; fpsLimit = 1000; brightnessLimit = MAX_BRIGHTNESS;
      } else if (modeStr == "balanced") {
        state.powerMode = 1;
        cpuMhz = 160; fpsLimit = 60; brightnessLimit = MAX_BRIGHTNESS;
      } else if (modeStr == "powersave") {
        state.powerMode = 2;
        cpuMhz = 80; fpsLimit = 30; brightnessLimit = 180;
      } else if (modeStr == "ultrasave") {
        state.powerMode = 3;
        cpuMhz = 80; fpsLimit = 15; brightnessLimit = 80;  // 80 MHz is minimum with WiFi active
      } else {
        server.send(400, "application/json", "{\"error\":\"Unknown mode\"}");
        return;
      }

      setCpuFrequencyMhz(cpuMhz);

      state.frameRate = clampFrameRateFps(fpsLimit);
      state.cachedFrameDelay = cachedFrameDelayFromFps(state.frameRate);
      // Send FPS to Teensy via 2-byte protocol
      uint16_t fps = state.frameRate;
      uint8_t fpsPayload[2] = {(uint8_t)(fps >> 8), (uint8_t)(fps & 0xFF)};
      if (!teensyAckOrFail(0x07, fpsPayload, 2)) return;
      if (!_syncCommandInProgress) {
        espNowSync.broadcastFrameRate(state.frameRate);
      }

      if (brightnessLimit < state.brightness) {
        state.brightness = brightnessLimit;
        if (!teensyAckOrFail(0x06, &state.brightness, 1)) return;
        if (!_syncCommandInProgress) {
          espNowSync.broadcastBrightness(state.brightness);
        }
      }

      server.send(200, "application/json", "{\"status\":\"ok\",\"mode\":\"" + modeStr + "\",\"cpu_mhz\":" + String(cpuMhz) + ",\"framerate\":" + String(fpsLimit) + ",\"max_brightness\":" + String(brightnessLimit) + "}");
      return;
    }
  }
  server.send(400, "application/json", "{\"error\":\"No data\"}");
}

void handleUploadPattern() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");

    // Parse JSON using ArduinoJson
    // Expected format:
    // {
    //   "index": N,
    //   "type": N,
    //   "color1": {"r":R,"g":G,"b":B},
    //   "color2": {"r":R,"g":G,"b":B},
    //   "speed": N
    // }
    JsonDocument doc;
    if (deserializeJson(doc, body)) {
      server.send(400, "application/json", "{\"error\":\"No data\"}");
      return;
    }
    cancelBankPlayback(false);  // valid display command takes over

    uint8_t type  = doc["type"]  | 0;
    uint8_t index = doc["index"] | 0;
    uint8_t speed = doc["speed"] | 50;
    uint8_t r1 = doc["color1"]["r"] | 255;
    uint8_t g1 = doc["color1"]["g"] | 0;
    uint8_t b1 = doc["color1"]["b"] | 0;
    uint8_t r2 = doc["color2"]["r"] | 0;
    uint8_t g2 = doc["color2"]["g"] | 0;
    uint8_t b2 = doc["color2"]["b"] | 255;

    // Clamp both index and type to supported pattern range (0-19)
    if (index > kMaxPatternIndex) {
      index = kMaxPatternIndex;
    }
    if (type > kMaxPatternIndex) {
      type = kMaxPatternIndex;
    }

    // Send pattern to Teensy (simple protocol)
    // Data format expected by Teensy:
    // [index][type][r1][g1][b1][r2][g2][b2][speed]  (9 bytes)
    uint8_t payload[9] = {index, type, r1, g1, b1, r2, g2, b2, speed};
    if (!teensyAckOrFail(0x03, payload, 9)) return;

    // Broadcast to paired peers via ESP-NOW (mirror mode)
    if (!_syncCommandInProgress) {
      espNowSync.broadcastPattern(index, type, r1, g1, b1, r2, g2, b2, speed);
    }
    // Note: pattern auto-save to SD "default" preset is handled on the Teensy
    // side in receivePattern() when SD is initialized, to avoid duplicate writes.

    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
  }
}

void handleUploadSequence() {
  // POST /api/sequence
  // Sends a user-defined sequence to the Teensy for hardware playback.
  //
  // Request JSON:
  //   {
  //     "index":  <1-4>,        // sequence slot on Teensy (1-4; 0 reserved for demo)
  //     "loop":   <true|false>, // whether to loop (default true)
  //     "items": [              // up to 10 items
  //       { "kind": "image",   "index": <0-127>, "duration": <ms> },
  //       { "kind": "pattern", "index": <0-19>,  "duration": <ms> }
  //     ]
  //   }
  //
  // Teensy command 0x04 payload:
  //   [seqIndex][itemCount][loop][item0][dur0_h][dur0_l]...[itemN][durN_h][durN_l]
  //   item byte: bit7=0 → image index (0-127), bit7=1 → pattern index (0-19)
  //   Image indices are limited to 7 bits (0-127) because bit 7 encodes the kind.

  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }

  String body = server.arg("plain");
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }
  uint8_t seqIndex = doc["index"] | 1;  // default slot 1
  // Slot 0 is reserved for the preloaded demo sequence; user slots are 1-4.
  if (seqIndex == 0) {
    server.send(400, "application/json", "{\"error\":\"index 0 is reserved for the demo sequence\"}");
    return;
  }
  if (seqIndex >= kMaxSequences) {       // Teensy MAX_SEQUENCES = 5 (valid: 1-4)
    server.send(400, "application/json", "{\"error\":\"index out of range (1-4)\"}");
    return;
  }

  bool loop = doc["loop"] | true;

  JsonArray items = doc["items"].as<JsonArray>();
  if (items.isNull() || items.size() == 0) {
    server.send(400, "application/json", "{\"error\":\"items array required\"}");
    return;
  }

  uint8_t itemCount = 0;
  const uint8_t kMaxSeqItems = kMaxSequenceItems;
  uint8_t itemBytes[kMaxSeqItems];
  uint8_t durHi[kMaxSeqItems];
  uint8_t durLo[kMaxSeqItems];

  for (JsonObject item : items) {
    if (itemCount >= kMaxSeqItems) break;

    String kind = item["kind"] | String("image");
    // Parse index as signed int to catch negative values and values > 255 before casting.
    int idx = item["index"] | 0;
    uint16_t dur = item["duration"] | 2000;
    if (dur < kSequenceDurationMinMs) dur = kSequenceDurationMinMs;

    uint8_t itemByte;
    if (kind == "pattern") {
      // Pattern index must be 0-19 (Teensy MAX_PATTERNS-1)
      if (idx < 0 || idx > kMaxPatternIndex) {
        server.send(400, "application/json", "{\"error\":\"pattern index out of range (0-19)\"}");
        return;
      }
      itemByte = 0x80 | ((uint8_t)idx & 0x7F); // bit 7 = pattern
    } else {
      // Image index must fit in 7 bits (0-127); bit 7 is reserved for the kind flag.
      // Upload slots are also capped at 127 to match this constraint.
      if (!imageSlotIsValid(idx)) {
        server.send(400, "application/json", "{\"error\":\"image index out of range (0-127)\"}");
        return;
      }
      itemByte = (uint8_t)idx & 0x7F;  // bit 7 = 0 → image
    }

    itemBytes[itemCount] = itemByte;
    durHi[itemCount]     = (uint8_t)(dur >> 8);
    durLo[itemCount]     = (uint8_t)(dur & 0xFF);
    itemCount++;
  }

  cancelBankPlayback(false);  // valid display command takes over

  // dataLen = seqIndex(1) + itemCount(1) + loop(1) + items(itemCount*3)
  uint8_t dataLen = 3 + itemCount * 3;
  uint8_t payload[3 + 10 * 3];
  payload[0] = seqIndex;
  payload[1] = itemCount;
  payload[2] = loop ? (uint8_t)1 : (uint8_t)0;
  for (uint8_t i = 0; i < itemCount; i++) {
    payload[3 + i * 3] = itemBytes[i];
    payload[4 + i * 3] = durHi[i];
    payload[5 + i * 3] = durLo[i];
  }
  if (!_syncCommandInProgress && state.sdCardPresent &&
      !storagePrepareLocalChange(kStoreKindSequence, "default")) {
    server.send(500, "application/json", "{\"error\":\"could not record sequence sync\"}");
    return;
  }
  if (!teensyAckOrFail(0x04, payload, dataLen)) return;
  if (!_syncCommandInProgress && state.sdCardPresent &&
      !storageAfterLocalChange(kStoreKindSequence, "default", false)) {
    g_storageNeedScan = true;
    server.send(500, "application/json", "{\"error\":\"could not record sequence sync\"}");
    return;
  }

  uint8_t seqPayload[3 + (kMaxSeqItems * 3)];
  seqPayload[0] = seqIndex;
  seqPayload[1] = itemCount;
  seqPayload[2] = loop ? (uint8_t)1 : (uint8_t)0;
  for (uint8_t i = 0; i < itemCount; i++) {
    seqPayload[3 + (i * 3)] = itemBytes[i];
    seqPayload[4 + (i * 3)] = durHi[i];
    seqPayload[5 + (i * 3)] = durLo[i];
  }
  if (!_syncCommandInProgress) {
    espNowSync.mirrorSequence(seqPayload, dataLen);
  }

  Serial.printf("[SEQ] Uploaded sequence %u (%u items, loop=%u) to Teensy\n",
                seqIndex, itemCount, (unsigned)loop);

  JsonDocument resp;
  resp["status"]    = "ok";
  resp["seqIndex"]  = (int)seqIndex;
  resp["itemCount"] = (int)itemCount;
  String respStr;
  serializeJson(resp, respStr);
  server.send(200, "application/json", respStr);
}

void handleUploadImage() {
  // Handle image upload from web interface
  // Images are pre-converted to RGB data by the web interface
  // Format: raw RGB bytes (width * height * 3)
  // Filename encodes dimensions: image_WxH.rgb
  
  HTTPUpload& upload = server.upload();
  static size_t bufferIndex = 0;
  static bool uploadRejected = false;
  static uint16_t imageWidth = 32;
  static uint16_t imageHeight = 32;
  static const size_t MAX_UPLOAD_BYTES = kUploadImageBytes;
  
  if (upload.status == UPLOAD_FILE_START) {
    Serial.printf("Upload Start: %s\n", upload.filename.c_str());
    bufferIndex = 0;
    uploadRejected = false;
    if (!ensureUploadBuffers()) {
      uploadRejected = true;
      return;
    }
    
    // Parse dimensions from filename (format: image_WxH.rgb)
    String fname = upload.filename;
    int underscoreIdx = fname.indexOf('_');
    int xIdx = fname.indexOf('x', underscoreIdx);
    int dotIdx = fname.indexOf('.', xIdx);
    if (underscoreIdx != -1 && xIdx != -1) {
      long parsedW = fname.substring(underscoreIdx + 1, xIdx).toInt();
      long parsedH = (dotIdx != -1)
          ? fname.substring(xIdx + 1, dotIdx).toInt()
          : fname.substring(xIdx + 1).toInt();
      // The raw buffer is the limit. Height above 32 is scaled later, not rejected.
      const uint32_t maxPixels = MAX_UPLOAD_BYTES / 3;
      if (parsedW < 1 || parsedH < 1 || parsedW > 65535 || parsedH > 65535 ||
          (uint32_t)parsedW > maxPixels / (uint32_t)parsedH) {
        Serial.printf("Upload rejected: declared dimensions %ldx%ld do not fit the %u-byte buffer\n",
                      parsedW, parsedH, (unsigned)MAX_UPLOAD_BYTES);
        uploadRejected = true;
        return;
      }
      imageWidth = (uint16_t)parsedW;
      imageHeight = (uint16_t)parsedH;
    }
    // Reject if declared payload would overflow buffer
    uint32_t declaredBytes = (uint32_t)imageWidth * (uint32_t)imageHeight * 3u;
    if (imageWidth < 1 || declaredBytes > MAX_UPLOAD_BYTES) {
      Serial.printf("Upload rejected: declared payload %u bytes exceeds buffer %u bytes\n",
                    declaredBytes, (unsigned)MAX_UPLOAD_BYTES);
      uploadRejected = true;
      return;
    }
    Serial.printf("Parsed dimensions: %dx%d\n", imageWidth, imageHeight);
    
  } else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadRejected || g_uploadImageBuffer == nullptr) return;
    // Reject if received data would overflow buffer
    if (bufferIndex + upload.currentSize > MAX_UPLOAD_BYTES) {
      Serial.printf("Upload rejected: received data exceeds buffer (%u bytes)\n",
                    (unsigned)(bufferIndex + upload.currentSize));
      uploadRejected = true;
      return;
    }
    
    memcpy(g_uploadImageBuffer + bufferIndex, upload.buf, upload.currentSize);
    bufferIndex += upload.currentSize;
    
    Serial.printf("Upload Write: %d bytes (total: %u)\n", upload.currentSize, (unsigned)bufferIndex);
    
  } else if (upload.status == UPLOAD_FILE_END) {
    if (uploadRejected) {
      server.send(413, "application/json", "{\"error\":\"Image dimensions exceed firmware limits\"}");
      return;
    }
    Serial.printf("Upload End: %u bytes\n", (unsigned)bufferIndex);
    
    // Use dimensions parsed from filename. Drop a partial trailing row.
    if (imageWidth < 1) {
      server.send(400, "application/json", "{\"error\":\"Image width is missing\"}");
      return;
    }
    uint32_t rowBytes = (uint32_t)imageWidth * 3u;
    uint32_t rows = bufferIndex / rowBytes;
    if (rows < imageHeight) imageHeight = (uint16_t)rows;
    if (imageHeight < 1) {
      server.send(400, "application/json", "{\"error\":\"Image data is shorter than one row\"}");
      return;
    }

    // Scale to the 32-pixel strip. Width follows the aspect ratio and
    // stays within 400. When that cap binds, height shrinks. scalePovImageRow
    // also puts the bottom of this top-first buffer on row 0 (LED 0).
    const PovImageSize fitted = fitPovImageSize(imageWidth, imageHeight);
    if (!povImageFitsStrip(fitted.width, fitted.height)) {
      server.send(400, "application/json", "{\"error\":\"Image could not be scaled to the strip\"}");
      return;
    }
    const uint32_t pixelBytes = (uint32_t)fitted.width * fitted.height * 3u;
    Serial.printf("Detected image: %ux%u, scaled to %ux%u (%u bytes)\n",
                  imageWidth, imageHeight, fitted.width, fitted.height, (unsigned)pixelBytes);
    
    // Assign an image slot and tell Teensy which slot to store this image in.
    // Slots 0-4 are reserved for preloaded demo images; user uploads start at 5.
    // Image indices are limited to 127 because the Teensy sequence protocol packs
    // the kind flag into bit 7 of the item byte, leaving only 7 bits (0-127) for the index.
    // Optional form fields: slot=<0-127> stores into that exact slot
    // show=0 stores without
    // switching the display or auto-saving to SD.
    const bool showImage = server.arg("show") != "0";
    uint8_t assignedSlot = defaultSdLoadSlot(state.nextImageSlot);
    if (server.hasArg("slot")) {
      const int requestedSlot = server.arg("slot").toInt();
      if (!imageSlotIsValid(requestedSlot)) {
        server.send(400, "application/json", "{\"error\":\"slot out of range (0-127)\"}");
        return;
      }
      assignedSlot = (uint8_t)requestedSlot;
    } else {
      // Advance to next slot; wrap back to 5 (preserving demo images 0-4)
      state.nextImageSlot = nextUserImageSlot(assignedSlot);
    }
    char imageId[kImageIdMaxLen + 1];
    if (server.hasArg("id") && imageIdIsValidCString(server.arg("id").c_str())) {
      strncpy(imageId, server.arg("id").c_str(), kImageIdMaxLen);
      imageId[kImageIdMaxLen] = '\0';
    } else {
      snprintf(imageId, sizeof(imageId), "up%05lu", (unsigned long)(millis() % 100000));
    }

    if (state.sdCardPresent && !_syncCommandInProgress &&
        !storagePrepareLocalChange(kStoreKindImage, imageId)) {
      server.send(500, "application/json", "{\"error\":\"could not record image sync\"}");
      return;
    }

    if (!g_teensyUart.beginSession(2000)) {
      server.send(503, "application/json", "{\"error\":\"Teensy UART is busy\"}");
      return;
    }

    // Send "set upload slot" command 0x0B to Teensy before the image
    if (g_teensyUart.commandAck(0x0B, &assignedSlot, 1, 400) != kTeensyAckOk) {
      g_teensyUart.endSession();
      server.send(504, "application/json", "{\"error\":\"Teensy did not acknowledge the command\"}");
      return;
    }
    uint8_t idPayload[1 + kImageIdMaxLen];
    const uint8_t imageIdLen = (uint8_t)strlen(imageId);
    idPayload[0] = imageIdLen;
    memcpy(idPayload + 1, imageId, imageIdLen);
    if (g_teensyUart.commandAck(0x0C, idPayload, (uint8_t)(1 + imageIdLen), 400) != kTeensyAckOk) {
      g_teensyUart.endSession();
      server.send(504, "application/json", "{\"error\":\"Teensy did not acknowledge the command\"}");
      return;
    }

    // Send image data to Teensy for processing.
    // 0xFF 0x02 len_hi len_lo width_lo width_hi height_lo height_hi RGB 0xFE
    // len is the RGB byte count only. The length sizes the frame, so a
    // pixel value of 0xFE is data, not the trailer.
    // Keep the scaled frame so mirror mode can copy the same bytes over ESP-NOW.
    bool imageOk = g_teensyUart.writeImageHeader((uint16_t)pixelBytes, fitted.width, fitted.height);
    if (!ensureUploadBuffers()) imageOk = false;
    for (uint16_t y = 0; imageOk && y < fitted.height; y++) {
      scalePovImageRow(g_uploadImageBuffer, imageWidth, imageHeight,
                       g_scaledImageBuffer + ((uint32_t)y * fitted.width * 3u),
                       fitted.width, fitted.height, y);
      imageOk = g_teensyUart.writeBytes(g_scaledImageBuffer + ((uint32_t)y * fitted.width * 3u),
                                        (size_t)fitted.width * 3u);
    }
    imageOk = imageOk && g_teensyUart.writeTrailer() &&
              g_teensyUart.waitAck(0x02, 2000) == kTeensyAckOk;
    if (!imageOk) {
      g_teensyUart.endSession();
      server.send(504, "application/json", "{\"error\":\"Teensy did not acknowledge the command\"}");
      return;
    }
    if (showImage) cancelBankPlayback(false);

    Serial.printf("Image forwarded to Teensy (slot %u, id %s)\n", assignedSlot, imageId);
    if (!_syncCommandInProgress) {
      const bool showPeer = showImage && espNowSync.getSyncMode() == SYNC_MIRROR;
      if (!espNowSync.mirrorImage(assignedSlot, fitted.width, fitted.height,
                                  g_scaledImageBuffer, pixelBytes, imageId, showPeer)) {
        g_storageState = kStorageFailed;
      }
      if (state.sdCardPresent && !storageAfterLocalChange(kStoreKindImage, imageId, false)) {
        if (!storageAfterLocalChange(kStoreKindImage, imageId, false)) {
          g_storageNeedScan = true;
          g_teensyUart.endSession();
          server.send(500, "application/json", "{\"error\":\"could not record image sync\"}");
          return;
        }
      }
    }
    
    // Track uploaded images
    if (state.imageCount < 255) state.imageCount++;
    
    // 0x02 only stores. show=0 leaves the current picture and the
    // default show alone. A shown user image is loaded by stem, because
    // sequence slots follow the sorted catalog and can point at a
    // different file after the upload.
    if (showImage) {
      state.currentMode = 1;
      state.currentIndex = assignedSlot;
      if (assignedSlot >= kFirstUserImageSlot) {
        uint8_t loadPayload[2 + kImageIdMaxLen];
        loadPayload[0] = imageIdLen;
        memcpy(loadPayload + 1, imageId, imageIdLen);
        loadPayload[1 + imageIdLen] = assignedSlot;
        if (g_teensyUart.commandAck(0x24, loadPayload, (uint8_t)(2 + imageIdLen), 2000) != kTeensyAckOk) {
          g_teensyUart.endSession();
          server.send(504, "application/json", "{\"error\":\"Teensy did not acknowledge the command\"}");
          return;
        }
      } else {
        uint8_t modePayload[2] = {state.currentMode, state.currentIndex};
        if (g_teensyUart.commandAck(0x01, modePayload, 2, 400) != kTeensyAckOk) {
          g_teensyUart.endSession();
          server.send(504, "application/json", "{\"error\":\"Teensy did not acknowledge the command\"}");
          return;
        }
      }
      if (!_syncCommandInProgress) {
        espNowSync.broadcastModeChange(state.currentMode, state.currentIndex);
      }
    }
    
    // The Teensy writes /poi_images/<id>.pov during 0x02 when the card
    // is present. A missing card keeps the upload in RAM only.
    if (state.sdCardPresent) {
      Serial.print("Image stored on SD as ");
      Serial.print(imageId);
      Serial.println(".pov");
    } else {
      Serial.println("SD card not present - upload kept in RAM only");
    }
    g_teensyUart.endSession();
    noteCutoffFromUart();
    
    // Return the assigned slot so callers (e.g. sequence builder) know where to find it
    JsonDocument resp;
    resp["status"] = "ok";
    resp["slot"] = (int)assignedSlot;
    resp["id"] = imageId;
    resp["width"] = (int)fitted.width;
    resp["height"] = (int)fitted.height;
    resp["sync"] = storageSyncStateName();
    String respStr;
    serializeJson(resp, respStr);
    server.send(200, "application/json", respStr);
  } else if (upload.status == UPLOAD_FILE_ABORTED) {
    Serial.println("Upload aborted");
    server.send(500, "application/json", "{\"error\":\"Upload aborted\"}");
  }
}

void handleLiveFrame() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");

    // Use fixed-size buffer (max 32 display LEDs * 3 bytes each) to avoid VLA
    const int ledCount = hwLEDConfig.displayLeds();  // Runtime display LED count
    const int kMaxLEDs = 32;  // Matches Teensy NUM_LEDS
    uint8_t rgb[kMaxLEDs * 3];
    memset(rgb, 0, sizeof(rgb));

    JsonDocument doc;
    cancelBankPlayback(false);  // valid live frame takes over
    if (deserializeJson(doc, body) == DeserializationError::Ok) {
      JsonArray pixels = doc["pixels"].as<JsonArray>();
      int led = 0;
      for (JsonObject pixel : pixels) {
        if (led >= ledCount) break;
        rgb[led * 3 + 0] = pixel["r"] | 0;
        rgb[led * 3 + 1] = pixel["g"] | 0;
        rgb[led * 3 + 2] = pixel["b"] | 0;
        led++;
      }
    }

    // Live frames are high-rate. The Teensy does not ack 0x05, so this
    // returns after the UART write instead of waiting for a reply.
    if (!g_teensyUart.sendLive(rgb, (uint8_t)(ledCount * 3))) {
      server.send(503, "application/json", "{\"error\":\"Teensy UART is busy\"}");
      return;
    }

    server.send(200, "application/json", "{\"status\":\"ok\"}");
  } else {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
  }
}

SelfTestReport g_selfTestReport;
bool g_selfTestRan = false;

static String selfTestJson(bool ran) {
  if (!ran) {
    return "{\"ran\":false,\"running\":false,\"pass\":null,\"buckDriven\":false,\"lines\":[]}";
  }
  const SelfTestReport& report = g_selfTestReport;
  char lines[700];
  formatSelfTestLines(report, lines, sizeof(lines));
  String json = "{\"ran\":true,\"running\":";
  json += report.running ? "true" : "false";
  json += ",\"pass\":";
  if (report.running) json += "null";
  else json += selfTestPassed(report) ? "true" : "false";
  json += ",\"token\":";
  json += report.token;
  json += ",\"buckDriven\":";
  json += report.buckDriven ? "true" : "false";
  json += ",\"cutoffVolts\":";
  json += String(report.cutoffCentiVolts / 100.0f, 2);
  json += ",\"cutoffEnabled\":";
  json += report.cutoffEnabled ? "true" : "false";
  json += ",\"cutoffLatched\":";
  json += report.cutoffLatched ? "true" : "false";
  json += ",\"brightness\":";
  json += report.ledBrightness;
  json += ",\"whoAmI\":";
  json += report.whoAmI;
  json += ",\"busVolts\":";
  json += String(report.busCentiVolts / 100.0f, 2);
  json += ",\"currentMa\":";
  json += report.currentMa;
  json += ",\"shuntMv\":";
  json += report.shuntMv;
  json += ",\"gyroZDps\":";
  json += String(report.gyroZDps10 / 10.0f, 1);
  json += ",\"lines\":[";
  bool first = true;
  const char* cursor = lines;
  while (*cursor) {
    const char* nl = strchr(cursor, '\n');
    const int count = nl ? (int)(nl - cursor) : (int)strlen(cursor);
    if (count > 0) {
      if (!first) json += ",";
      first = false;
      json += "\"";
      for (int i = 0; i < count; i++) json += cursor[i];
      json += "\"";
    }
    if (!nl) break;
    cursor = nl + 1;
  }
  json += "]}";
  return json;
}

static bool runSelfTestBlocking(uint8_t token) {
  if (!g_teensyUart.beginSession(2000)) return false;
  if (!g_teensyUart.writeCommand(kSelfTestCommand, &token, 1)) {
    g_teensyUart.endSession();
    return false;
  }
  const unsigned long start = millis();
  while (millis() - start < 8000) {
    uint8_t buffer[40];
    size_t bytesRead = 0;
    if (!g_teensyUart.readReply(kSelfTestMarker, buffer, sizeof(buffer), bytesRead, 400, 1 + kSelfTestPayloadBytes)) {
      continue;
    }
    if (bytesRead < (size_t)(1 + kSelfTestPayloadBytes) || buffer[0] != kSelfTestPayloadBytes) continue;
    if (!decodeSelfTestReport(buffer + 1, kSelfTestPayloadBytes, g_selfTestReport)) continue;
    g_selfTestRan = true;
    if (!g_selfTestReport.running) {
      if (g_selfTestReport.token != token) g_selfTestReport.uart = kSelfTestFail;
      g_teensyUart.endSession();
      noteCutoffFromUart();
      return true;
    }
  }
  g_teensyUart.endSession();
  noteCutoffFromUart();
  return false;
}

void handleGetSelfTest() {
  server.send(200, "application/json", selfTestJson(g_selfTestRan));
}

void handleRunSelfTest() {
  uint8_t token = (uint8_t)(millis() & 0xFF);
  if (token == 0) token = 1;
  if (!runSelfTestBlocking(token)) {
    server.send(504, "application/json", "{\"ran\":false,\"running\":false,\"pass\":false,\"error\":\"no self-test result from the Teensy\",\"lines\":[]}");
    return;
  }
  char lines[700];
  formatSelfTestLines(g_selfTestReport, lines, sizeof(lines));
  Serial.print(lines);
  server.send(200, "application/json", selfTestJson(true));
}

void pollSelfTestUsb() {
  static char line[16];
  static uint8_t length = 0;
  while (Serial.available() > 0) {
    const char c = (char)Serial.read();
    if (c == '\n' || c == '\r') {
      line[length] = 0;
      if (strcmp(line, "selftest") == 0) {
        uint8_t token = (uint8_t)(millis() & 0xFF);
        if (token == 0) token = 1;
        if (!runSelfTestBlocking(token)) {
          Serial.println("SELFTEST FAIL no reply from the Teensy");
        } else {
          char lines[700];
          formatSelfTestLines(g_selfTestReport, lines, sizeof(lines));
          Serial.print(lines);
        }
      }
      length = 0;
    } else if (length + 1 < sizeof(line)) {
      line[length++] = c;
    }
  }
}

void handleSDList() {
  if (!state.sdCardPresent) {
    server.send(200, "application/json", "{\"error\":\"SD card not present\",\"files\":[]}");
    return;
  }
  
  // Teensy protocol: 0x21 = list SD images
  uint8_t buffer[2048];
  size_t bytesRead = 0;

  if (g_teensyUart.commandReply(0x21, nullptr, 0, 0xCC, buffer, sizeof(buffer), bytesRead, 500) && bytesRead > 0) {
    noteCutoffFromUart();
    if (bytesRead > 0) {
      uint8_t count = buffer[0];
      
      // Use ArduinoJson for efficient array building
      JsonDocument doc;
      JsonArray files = doc["files"].to<JsonArray>();
      
      size_t pos = 1;
      for (uint8_t i = 0; i < count && pos < bytesRead; i++) {
        uint8_t nameLen = buffer[pos++];
        if (pos + nameLen <= bytesRead) {
          char filename[64];
          for (uint8_t j = 0; j < nameLen && j < 63; j++) {
            filename[j] = (char)buffer[pos++];
          }
          filename[nameLen < 63 ? nameLen : 63] = '\0';
          files.add(filename);
        }
      }
      
      String response;
      serializeJson(doc, response);
      server.send(200, "application/json", response);
      return;
    }
  }
  
  server.send(200, "application/json", "{\"error\":\"Failed to read response\",\"files\":[]}");
}

void handleSDInfo() {
  // Current Teensy protocol has no dedicated SD info command.
  // Return best-effort info from cached status polling to avoid sending
  // an invalid opcode that could trigger an unintended operation.
  JsonDocument doc;
  doc["present"] = state.sdCardPresent;
  doc["totalSpace"] = 0;
  doc["freeSpace"] = 0;
  doc["spaceAvailable"] = false;
  doc["note"] = "Space metrics unavailable on this firmware";
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSDDelete() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");

    // Parse JSON: {"filename":"name.pov"}
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc["filename"].is<const char*>()) {
      server.send(400, "application/json", "{\"error\":\"Missing filename\"}");
      return;
    }

    String filename = doc["filename"].as<String>();
    filename.trim();
    if (filename.endsWith(".pov")) {
      filename.remove(filename.length() - 4);
    }
    int slash = filename.lastIndexOf('/');
    if (slash >= 0 && slash < (int)filename.length() - 1) {
      filename = filename.substring(slash + 1);
    }
    size_t rawLen = filename.length();
    uint8_t filenameLen = (uint8_t)min(rawLen, (size_t)MAX_SD_FILENAME_LEN);

    // Teensy protocol: 0x22 = delete SD image
    // Payload: [filename_len][filename_bytes...]
    uint8_t payload[1 + MAX_SD_FILENAME_LEN];
    payload[0] = filenameLen;
    memcpy(payload + 1, filename.c_str(), filenameLen);
    if (!_syncCommandInProgress && !storagePrepareLocalChange(kStoreKindImage, filename.c_str())) {
      server.send(500, "application/json", "{\"error\":\"could not record image delete\"}");
      return;
    }
    if (!_syncCommandInProgress && !storageDeleteLocal(kStoreKindImage, filename.c_str())) {
      server.send(500, "application/json", "{\"error\":\"image delete did not finish\"}");
      return;
    }
    if (_syncCommandInProgress && !teensyAckOrFail(0x22, payload, (uint8_t)(filenameLen + 1), 2000)) return;

    JsonDocument resp;
    resp["status"] = "ok";
    resp["sync"] = storageSyncStateName();
    String out;
    serializeJson(resp, out);
    server.send(200, "application/json", out);
  } else {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
  }
}

void handleSDRename() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) ||
      !doc["from"].is<const char*>() || !doc["to"].is<const char*>()) {
    server.send(400, "application/json", "{\"error\":\"from and to are required\"}");
    return;
  }
  String from = doc["from"].as<String>();
  String to = doc["to"].as<String>();
  from.trim();
  to.trim();
  if (from.endsWith(".pov")) from.remove(from.length() - 4);
  if (to.endsWith(".pov")) to.remove(to.length() - 4);
  if (!imageIdIsValidCString(from.c_str()) || !imageIdIsValidCString(to.c_str())) {
    server.send(400, "application/json", "{\"error\":\"Invalid image id\"}");
    return;
  }
  if (!storageRenameLocal(from.c_str(), to.c_str())) {
    server.send(500, "application/json", "{\"error\":\"rename failed\"}");
    return;
  }
  JsonDocument resp;
  resp["status"] = "ok";
  resp["sync"] = storageSyncStateName();
  String out;
  serializeJson(resp, out);
  server.send(200, "application/json", out);
}

void handleStorageSync() {
  JsonDocument doc;
  doc["sync"] = storageSyncStateName();
  String out;
  serializeJson(doc, out);
  server.send(200, "application/json", out);
}

void handleSDLoad() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");

    // Parse JSON: {"filename":"name.pov"} or {"filename":"name.pov","slot":N}
    JsonDocument doc;
    if (deserializeJson(doc, body) || !doc["filename"].is<const char*>()) {
      server.send(400, "application/json", "{\"error\":\"Missing filename\"}");
      return;
    }

    String filename = doc["filename"].as<String>();
    filename.trim();
    if (filename.endsWith(".pov")) {
      filename.remove(filename.length() - 4);
    }
    int slash = filename.lastIndexOf('/');
    if (slash >= 0 && slash < (int)filename.length() - 1) {
      filename = filename.substring(slash + 1);
    }
    size_t rawLen = filename.length();
    uint8_t filenameLen = (uint8_t)min(rawLen, (size_t)MAX_SD_FILENAME_LEN);

    // Optional target PSRAM slot. Omitted slot uses the next user slot
    // (5–127) and never silently overwrites demo slot 0.
    uint8_t targetSlot = defaultSdLoadSlot(state.nextImageSlot);
    if (!doc["slot"].isNull()) {
      if (!doc["slot"].is<int>()) {
        server.send(400, "application/json", "{\"error\":\"slot must be an integer 0-127\"}");
        return;
      }
      int reqSlot = doc["slot"].as<int>();
      if (!imageSlotIsValid(reqSlot)) {
        server.send(400, "application/json", "{\"error\":\"slot out of range (0-127)\"}");
        return;
      }
      targetSlot = (uint8_t)reqSlot;
    } else {
      state.nextImageSlot = nextUserImageSlot(targetSlot);
    }

    // Teensy protocol: 0x24 = load SD image into slot
    // Payload: [filename_len][filename_bytes...][imgIndex]
    uint8_t payload[2 + MAX_SD_FILENAME_LEN];
    payload[0] = filenameLen;
    memcpy(payload + 1, filename.c_str(), filenameLen);
    payload[1 + filenameLen] = targetSlot;
    if (!teensyAckOrFail(0x24, payload, (uint8_t)(filenameLen + 2), 2000)) return;
    cancelBankPlayback(false);

    // Switch to image mode after loading
    state.currentMode = 1;
    state.currentIndex = targetSlot;
    uint8_t modePayload[2] = {state.currentMode, state.currentIndex};
    if (!teensyAckOrFail(0x01, modePayload, 2)) return;

    JsonDocument resp;
    resp["status"] = "ok";
    resp["slot"] = (int)targetSlot;
    String respStr;
    serializeJson(resp, respStr);
    server.send(200, "application/json", respStr);
  } else {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
  }
}

// ── Pattern Preset SD Handlers ────────────────────────────────────────────────

// GET /api/sd/pattern/list
// Returns: {"presets":["name1","name2",...]}
// Returns true if every character of name is in [A-Za-z0-9_-].
// Used by pattern-preset handlers to prevent path-traversal via '/' or '..'.
static bool isValidPresetName(const String& name) {
  // Pattern files and paired storage names are at most 31 characters.
  if (name.length() == 0 || name.length() > 31) return false;
  for (size_t i = 0; i < name.length(); i++) {
    char c = name[i];
    if (!isalnum(c) && c != '_' && c != '-') return false;
  }
  return true;
}

void handleInstallStarters() {
  uint8_t payload[1] = {kBankFileOpInstallStarters};
  if (!teensyAckOrFail(0x19, payload, 1, 20000)) return;
  g_storageNeedScan = true;
  if (!storageScanCard()) {
    server.send(500, "application/json", "{\"error\":\"SD scan failed\",\"sync\":\"failed\"}");
    return;
  }
  JsonDocument doc;
  doc["status"] = "ok";
  doc["sync"] = storageSyncStateName();
  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleSDPatternList() {
  if (!state.sdCardPresent) {
    server.send(200, "application/json", "{\"error\":\"SD card not present\",\"presets\":[]}");
    return;
  }

  // Teensy cmd 0x30 sub-cmd 0x03: list pattern presets
  // Response marker 0xCD: [count][nameLen][name...]...0xFE
  const uint8_t listCmd = 0x03;
  // Buffer sized for worst-case payload: MAX_SD_FILES(100) × (1 + MAX_FILENAME_LEN(32)) + 1 count byte ≈ 3301 bytes.
  // Use 4096 to avoid truncation that would leave the 0xFE terminator in the UART RX buffer.
  uint8_t buffer[4096];
  size_t bytesRead = 0;
  if (g_teensyUart.commandReply(0x30, &listCmd, 1, 0xCD, buffer, sizeof(buffer), bytesRead, 1000)) {
    noteCutoffFromUart();
    JsonDocument doc;
    JsonArray presets = doc["presets"].to<JsonArray>();
    if (bytesRead > 0) {
      uint8_t count = buffer[0];
      size_t pos = 1;
      for (uint8_t i = 0; i < count && pos < bytesRead; i++) {
        uint8_t nameLen = buffer[pos++];
        if (pos + nameLen <= bytesRead) {
          char name[64];
          uint8_t copyLen = nameLen < 63 ? nameLen : 63;
          memcpy(name, &buffer[pos], copyLen);
          name[copyLen] = '\0';
          pos += nameLen;
          presets.add(name);
        }
      }
    }
    String response;
    serializeJson(doc, response);
    server.send(200, "application/json", response);
  } else {
    server.send(200, "application/json", "{\"error\":\"Failed to read response\",\"presets\":[]}");
  }
}

// POST /api/sd/pattern/save  body: {"name":"presetname"}
void handleSDPatternSave() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }
  if (!state.sdCardPresent) {
    server.send(503, "application/json", "{\"error\":\"SD card not present\"}");
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) || !doc["name"].is<const char*>()) {
    server.send(400, "application/json", "{\"error\":\"Missing name\"}");
    return;
  }

  String presetName = doc["name"].as<String>();
  presetName.trim();
  if (!isValidPresetName(presetName)) {
    server.send(400, "application/json", "{\"error\":\"Invalid name (use A-Z a-z 0-9 _ -)\"}");
    return;
  }

  uint8_t nameLen = (uint8_t)presetName.length();
  // Teensy cmd 0x30 sub-cmd 0x01: save preset
  uint8_t payload[2 + MAX_SD_FILENAME_LEN];
  payload[0] = 0x01;
  payload[1] = nameLen;
  memcpy(payload + 2, presetName.c_str(), nameLen);
  if (!_syncCommandInProgress && !storagePrepareLocalChange(kStoreKindPattern, presetName.c_str())) {
    server.send(500, "application/json", "{\"error\":\"could not record pattern sync\"}");
    return;
  }
  if (!teensyAckOrFail(0x30, payload, (uint8_t)(2 + nameLen), 2000)) return;
  if (!_syncCommandInProgress && !storageAfterLocalChange(kStoreKindPattern, presetName.c_str(), false)) {
    g_storageNeedScan = true;
    server.send(500, "application/json", "{\"error\":\"could not record pattern sync\"}");
    return;
  }

  JsonDocument resp;
  resp["status"] = "ok";
  resp["sync"] = storageSyncStateName();
  String out;
  serializeJson(resp, out);
  server.send(200, "application/json", out);
}

// POST /api/sd/pattern/load  body: {"name":"presetname"}
void handleSDPatternLoad() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }
  if (!state.sdCardPresent) {
    server.send(503, "application/json", "{\"error\":\"SD card not present\"}");
    return;
  }

  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain")) || !doc["name"].is<const char*>()) {
    server.send(400, "application/json", "{\"error\":\"Missing name\"}");
    return;
  }

  String presetName = doc["name"].as<String>();
  presetName.trim();
  if (!isValidPresetName(presetName)) {
    server.send(400, "application/json", "{\"error\":\"Invalid name (use A-Z a-z 0-9 _ -)\"}");
    return;
  }

  uint8_t nameLen = (uint8_t)presetName.length();
  // Teensy cmd 0x30 sub-cmd 0x02: load preset
  uint8_t payload[2 + MAX_SD_FILENAME_LEN];
  payload[0] = 0x02;
  payload[1] = nameLen;
  memcpy(payload + 2, presetName.c_str(), nameLen);
  if (!teensyAckOrFail(0x30, payload, (uint8_t)(2 + nameLen), 2000)) return;

  server.send(200, "application/json", "{\"status\":\"ok\"}");
}

void handleManifest() {
  String manifest = R"rawliteral({
  "name": "Nebula Poi Control",
  "short_name": "Nebula Poi",
  "description": "Wireless Nebula Poi Control Interface",
  "start_url": "/",
  "display": "standalone",
  "background_color": "#020617",
  "theme_color": "#0f172a",
  "icons": [
    {
      "src": "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'%3E%3Crect width='100' height='100' rx='20' fill='%230f172a'/%3E%3Ccircle cx='50' cy='50' r='30' fill='url(%23g)'/%3E%3Cdefs%3E%3ClinearGradient id='g' x1='0' y1='0' x2='1' y2='1'%3E%3Cstop offset='0' stop-color='%2306b6d4'/%3E%3Cstop offset='1' stop-color='%23a855f7'/%3E%3C/linearGradient%3E%3C/defs%3E%3Ctext x='50' y='58' font-size='28' font-weight='bold' text-anchor='middle' fill='white'%3EN%3C/text%3E%3C/svg%3E",
      "sizes": "192x192",
      "type": "image/svg+xml",
      "purpose": "any maskable"
    },
    {
      "src": "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 100 100'%3E%3Crect width='100' height='100' rx='20' fill='%230f172a'/%3E%3Ccircle cx='50' cy='50' r='30' fill='url(%23g)'/%3E%3Cdefs%3E%3ClinearGradient id='g' x1='0' y1='0' x2='1' y2='1'%3E%3Cstop offset='0' stop-color='%2306b6d4'/%3E%3Cstop offset='1' stop-color='%23a855f7'/%3E%3C/linearGradient%3E%3C/defs%3E%3Ctext x='50' y='58' font-size='28' font-weight='bold' text-anchor='middle' fill='white'%3EN%3C/text%3E%3C/svg%3E",
      "sizes": "512x512",
      "type": "image/svg+xml",
      "purpose": "any maskable"
    }
  ]
})rawliteral";
  
  server.send(200, "application/json", manifest);
}

void handleServiceWorker() {
  String sw = R"rawliteral(
const CACHE_NAME = 'pov-poi-v1';
const urlsToCache = [
  '/',
  '/manifest.json'
];

self.addEventListener('install', (event) => {
  event.waitUntil(
    caches.open(CACHE_NAME)
      .then((cache) => {
        return cache.addAll(urlsToCache);
      })
  );
});

self.addEventListener('fetch', (event) => {
  event.respondWith(
    caches.match(event.request)
      .then((response) => {
        if (response) {
          return response;
        }
        return fetch(event.request);
      })
  );
});

self.addEventListener('activate', (event) => {
  event.waitUntil(
    caches.keys().then((cacheNames) => {
      return Promise.all(
        cacheNames.map((cacheName) => {
          if (cacheName !== CACHE_NAME) {
            return caches.delete(cacheName);
          }
        })
      );
    })
  );
});
)rawliteral";
  
  server.send(200, "application/javascript", sw);
}

static const char* getContentType(const String& path) {
  if (path.endsWith(".html")) return "text/html";
  if (path.endsWith(".css"))  return "text/css";
  if (path.endsWith(".js"))   return "application/javascript";
  if (path.endsWith(".json")) return "application/json";
  if (path.endsWith(".png"))  return "image/png";
  if (path.endsWith(".svg"))  return "image/svg+xml";
  if (path.endsWith(".ico"))  return "image/x-icon";
  return "application/octet-stream";
}

void handleNotFound() {
  String path = server.uri();
  if (SPIFFS.exists(path)) {
    File file = SPIFFS.open(path, "r");
    if (file) {
      server.streamFile(file, getContentType(path));
      file.close();
      return;
    }
  }
  server.send(404, "text/plain", "Not Found");
}

void sendFile(const char* path, const char* contentType) {
  if (SPIFFS.exists(path)) {
    File file = SPIFFS.open(path, "r");
    server.streamFile(file, contentType);
    file.close();
  } else {
    server.send(404, "text/plain", "File Not Found");
  }
}

void noteCutoffFromUart() {
  if (g_teensyUart.takeCutoffNotice()) g_packCutoffNotice = true;
}

void sendTeensyAckFailure(TeensyAckResult result) {
  if (result == kTeensyAckRejected) {
    server.send(400, "application/json", "{\"error\":\"Teensy rejected the command\"}");
    return;
  }
  if (result == kTeensyAckBusy) {
    server.send(503, "application/json", "{\"error\":\"Teensy UART is busy\"}");
    return;
  }
  server.send(504, "application/json", "{\"error\":\"Teensy did not acknowledge the command\"}");
}

bool teensyAckOrFail(uint8_t cmd, const uint8_t* payload, uint8_t len, uint32_t timeoutMs) {
  const TeensyAckResult result = g_teensyUart.commandAck(cmd, payload, len, timeoutMs);
  noteCutoffFromUart();
  if (result == kTeensyAckOk) return true;
  sendTeensyAckFailure(result);
  return false;
}

void checkTeensyConnection() {
  static bool lastConnected = false;
  static unsigned long lastDisconnectLog = 0;

  // Request status from Teensy
  // Format: 0xFF 0xBB mode index sd_present 0xFE
  uint8_t statusPayload[8];
  size_t statusLen = 0;
  if (g_teensyUart.commandReply(0x10, nullptr, 0, 0xBB, statusPayload, sizeof(statusPayload), statusLen, 100, 3) &&
      statusLen >= 3) {
    noteCutoffFromUart();
    state.currentMode = statusPayload[0];
    state.currentIndex = statusPayload[1];
    state.sdCardPresent = (statusPayload[2] != 0);
    state.connected = true;
    if (!lastConnected) {
      Serial.println("[LINK] Teensy connection established");
      if (!g_banksLoaded) loadBanks();
    }
    lastConnected = true;
    return;
  }
  state.connected = false;
  state.sdCardPresent = false;
  if (lastConnected) {
    Serial.println("[LINK] Teensy connection lost");
    lastConnected = false;
    lastDisconnectLog = millis();
  } else if (millis() - lastDisconnectLog > 15000) {
    Serial.println("[LINK] Waiting for Teensy response...");
    lastDisconnectLog = millis();
  }
}

// ============================================================================
// ESP-NOW MULTI-POI SYNC IMPLEMENTATION
// ============================================================================

void setupESPNowSync() {
  String name = deviceConfig.deviceName;
  if (name.length() == 0) name = "Nebula Poi";

  if (!espNowSync.begin(name.c_str())) {
    Serial.println("[SYNC] ESP-NOW setup failed!");
    return;
  }

  // Register callbacks - these fire when a paired peer sends us a command
  espNowSync.onModeChange([](uint8_t mode, uint8_t index) {
    applyModeToTeensy(mode, index);
  });

  espNowSync.onPattern([](uint8_t idx, uint8_t type,
                          uint8_t r1, uint8_t g1, uint8_t b1,
                          uint8_t r2, uint8_t g2, uint8_t b2,
                          uint8_t speed) {
    applyPatternToTeensy(idx, type, r1, g1, b1, r2, g2, b2, speed);
  });

  espNowSync.onBrightness([](uint8_t brightness) {
    applyBrightnessToTeensy(brightness);
  });

  espNowSync.onFrameRate([](uint16_t fps) {
    applyFrameRateToTeensy(fps);
  });

  espNowSync.onSyncTime([](int32_t offsetMs) {
    applySyncTimeToTeensy(offsetMs);
  });

  espNowSync.onPeerUpdate([](const SyncPeer* peer) {
    Serial.printf("[SYNC] Peer update: '%s' online=%d state=%d\n",
      peer->name, peer->online, peer->state);
  });

  espNowSync.onImage([](uint8_t slot, uint16_t width, uint16_t height,
                        const uint8_t* rgb, uint32_t rgbLen,
                        const char* id, bool show) {
    return applyImageToTeensy(slot, width, height, rgb, rgbLen, id, show);
  });
  espNowSync.onFile([](uint8_t kind, const char* name, const uint8_t* bytes, uint32_t len) {
    return storageApplyRemoteFile(kind, name, bytes, len);
  });
  espNowSync.onStoreOp([](const uint8_t* mac, const uint8_t* payload, uint8_t len) {
    storageOnStoreOp(mac, payload, len);
  });

  espNowSync.onSequence([](const uint8_t* payload, uint8_t len) {
    return applySequenceToTeensy(payload, len);
  });

  espNowSync.onBankCue([](const uint8_t* payload, uint8_t len) {
    applyBankCueToTeensy(payload, len);
  });

  Serial.println("[SYNC] ESP-NOW multi-poi sync ready");
}

// Apply commands received from a paired peer to the local Teensy
// The _syncCommandInProgress flag prevents the web handler broadcasts
// from echoing the command back to the peer that sent it.

void applyModeToTeensy(uint8_t mode, uint8_t index) {
  cancelBankPlayback(false);  // peer show takes over
  _syncCommandInProgress = true;
  state.currentMode = mode;
  state.currentIndex = index;
  uint8_t payload[2] = {mode, index};
  g_teensyUart.commandAck(0x01, payload, 2);
  noteCutoffFromUart();
  Serial.printf("[SYNC] Applied mode=%d index=%d from peer\n", mode, index);
  _syncCommandInProgress = false;
}

void applyPatternToTeensy(uint8_t idx, uint8_t type,
                          uint8_t r1, uint8_t g1, uint8_t b1,
                          uint8_t r2, uint8_t g2, uint8_t b2,
                          uint8_t speed) {
  cancelBankPlayback(false);  // peer show takes over
  _syncCommandInProgress = true;
  uint8_t patternPayload[9] = {idx, type, r1, g1, b1, r2, g2, b2, speed};
  g_teensyUart.commandAck(0x03, patternPayload, 9);

  // Also set mode to pattern display
  state.currentMode = 2;
  state.currentIndex = idx;
  uint8_t modePayload[2] = {state.currentMode, state.currentIndex};
  g_teensyUart.commandAck(0x01, modePayload, 2);
  noteCutoffFromUart();

  Serial.printf("[SYNC] Applied pattern type=%d from peer\n", type);
  _syncCommandInProgress = false;
}

void applyBrightnessToTeensy(uint8_t brightness) {
  _syncCommandInProgress = true;
  brightness = clampBrightness(brightness);
  state.brightness = brightness;
  g_teensyUart.commandAck(0x06, &brightness, 1);
  noteCutoffFromUart();
  Serial.printf("[SYNC] Applied brightness=%d from peer\n", brightness);
  _syncCommandInProgress = false;
}

void applyFrameRateToTeensy(uint16_t fps) {
  _syncCommandInProgress = true;
  state.frameRate = clampFrameRateFps((int32_t)fps);
  state.cachedFrameDelay = cachedFrameDelayFromFps(state.frameRate);
  fps = state.frameRate;
  // Send FPS to Teensy via 2-byte protocol
  uint8_t payload[2] = {(uint8_t)(fps >> 8), (uint8_t)(fps & 0xFF)};
  g_teensyUart.commandAck(0x07, payload, 2);
  noteCutoffFromUart();
  Serial.printf("[SYNC] Applied fps=%d from peer\n", fps);
  _syncCommandInProgress = false;
}

bool applyImageToTeensy(uint8_t slot, uint16_t width, uint16_t height,
                        const uint8_t* rgb, uint32_t rgbLen,
                        const char* id, bool show) {
  // Drop a body the strip cannot store. Returning true releases the receive
  // buffer. A busy writer or a missing ack returns false so loop() retries.
  if (!rgb || !imageSlotIsValid(slot) || width == 0 || height == 0 ||
      rgbLen != (uint32_t)width * (uint32_t)height * 3u || rgbLen > 65535u ||
      !id || !imageIdIsValidCString(id)) {
    return true;
  }
  _syncCommandInProgress = true;
  g_storageApplying = true;
  if (!g_teensyUart.beginSession(50)) {
    _syncCommandInProgress = false;
    g_storageApplying = false;
    return false;
  }
  bool ok = false;
  const uint8_t idLen = (uint8_t)strlen(id);
  uint8_t idPayload[1 + 31];
  idPayload[0] = idLen;
  memcpy(idPayload + 1, id, idLen);
  if (g_teensyUart.commandAck(0x0C, idPayload, (uint8_t)(1 + idLen), 400) == kTeensyAckOk &&
      g_teensyUart.commandAck(0x0B, &slot, 1, 400) == kTeensyAckOk) {
    bool imageOk = g_teensyUart.writeImageHeader((uint16_t)rgbLen, width, height);
    imageOk = imageOk && g_teensyUart.writeBytes(rgb, rgbLen);
    imageOk = imageOk && g_teensyUart.writeTrailer();
    ok = imageOk && g_teensyUart.waitAck(0x02, 2000) == kTeensyAckOk;
  }
  if (ok && show) {
    uint8_t loadPayload[2 + 31];
    loadPayload[0] = idLen;
    memcpy(loadPayload + 1, id, idLen);
    loadPayload[1 + idLen] = slot;
    ok = g_teensyUart.commandAck(0x24, loadPayload, (uint8_t)(2 + idLen), 2000) == kTeensyAckOk;
  }
  g_teensyUart.endSession();
  noteCutoffFromUart();
  if (ok) {
    state.nextImageSlot = syncNextImageSlotAfterStore(state.nextImageSlot, slot);
    storageAfterLocalChange(kStoreKindImage, id, false);
    Serial.printf("[SYNC] Stored image %s slot=%u %ux%u from peer\n", id, slot, width, height);
  }
  g_storageApplying = false;
  _syncCommandInProgress = false;
  return ok;
}

void applyBankCueToTeensy(const uint8_t* payload, uint8_t len) {
  if (!bankEntryPayloadValid(payload, len)) return;
  cancelBankPlayback(false);
  _syncCommandInProgress = true;
  g_teensyUart.commandAck(0x18, payload, len, 800);
  noteCutoffFromUart();
  Serial.println("[SYNC] Applied bank cue from peer");
  _syncCommandInProgress = false;
}

bool applySequenceToTeensy(const uint8_t* payload, uint8_t len) {
  if (!syncSequencePayloadValid(payload, len)) return true;
  cancelBankPlayback(false);  // peer sequence takes over
  _syncCommandInProgress = true;
  const TeensyAckResult result = g_teensyUart.commandAck(0x04, payload, len, 400);
  noteCutoffFromUart();
  if (result == kTeensyAckOk) {
    Serial.printf("[SYNC] Applied sequence %u from peer\n", payload[0]);
  }
  _syncCommandInProgress = false;
  return result == kTeensyAckOk || result == kTeensyAckRejected;
}

void applySyncTimeToTeensy(int32_t offsetMs) {
  // Send the ESP32 synced millisecond clock. The Teensy latches
  // offset = received - teensyMillis, so pattern phase and auto-cycle
  // follow this clock even when the Teensy and ESP32 uptimes differ.
  // Payload 0 clears the latch. Protocol: 0xFF 0x08 4 [clock_bytes:4] 0xFE
  int32_t clockMs = 0;
  const bool mirrorClock = espNowSync.getSyncMode() == SYNC_MIRROR &&
      (espNowSync.sendsClock() || !espNowSync.isLeader());
  if (mirrorClock) {
    clockMs = syncClockWireMs((int32_t)millis(), offsetMs);
  }
  uint8_t payload[4] = {
    (uint8_t)(clockMs >> 24),
    (uint8_t)(clockMs >> 16),
    (uint8_t)(clockMs >> 8),
    (uint8_t)(clockMs & 0xFF)
  };
  g_teensyUart.commandAck(0x08, payload, 4);
  noteCutoffFromUart();
}

// REST API endpoints for multi-poi control

void handleMultiPoiStatus() {
  // Update local state in sync object
  espNowSync.setLocalState(state.currentMode, state.currentIndex,
                           state.brightness, state.frameRate);

  // Use ArduinoJson for efficient JSON serialization
  JsonDocument doc;
  doc["syncMode"] = (espNowSync.getSyncMode() == SYNC_MIRROR ? "mirror" : "independent");
  doc["localName"] = espNowSync.getLocalName();

  // Local MAC
  const uint8_t* mac = espNowSync.getLocalMac();
  char macStr[18];
  snprintf(macStr, sizeof(macStr), "%02X:%02X:%02X:%02X:%02X:%02X",
    mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  doc["localMac"] = macStr;
  doc["hasPairedPeer"] = espNowSync.hasPairedPeer();
  doc["autoPair"] = espNowSync.getAutoPair();
  doc["role"] = espNowSync.roleName();
  doc["isLeader"] = espNowSync.isLeader();
  doc["sendsClock"] = espNowSync.sendsClock();
  doc["stateSeq"] = espNowSync.getStateSeq();
  doc["lastAppliedSeq"] = espNowSync.getLastAppliedSeq();
  doc["pairingWindowMs"] = kSyncPairingWindowMs;
  doc["pairingWindowOpen"] = espNowSync.pairingWindowOpen();
  doc["pairingWindowRemainingMs"] = espNowSync.pairingWindowRemainingMs();
  const SyncShowState& show = espNowSync.getShow();
  doc["showMode"] = show.mode;
  doc["showIndex"] = show.index;
  doc["showBrightness"] = show.brightness;
  doc["showFps"] = show.fps;

  JsonArray peers = doc["peers"].to<JsonArray>();
  for (int i = 0; i < espNowSync.getPeerCount(); i++) {
    const SyncPeer* peer = espNowSync.getPeer(i);
    if (!peer) continue;
    
    JsonObject peerObj = peers.add<JsonObject>();
    char peerMac[18];
    snprintf(peerMac, sizeof(peerMac), "%02X:%02X:%02X:%02X:%02X:%02X",
      peer->mac[0], peer->mac[1], peer->mac[2],
      peer->mac[3], peer->mac[4], peer->mac[5]);
    
    peerObj["name"] = peer->name;
    peerObj["mac"] = peerMac;
    peerObj["state"] = peer->state;
    peerObj["online"] = peer->online;
    peerObj["mode"] = peer->currentMode;
    peerObj["index"] = peer->currentIndex;
    peerObj["brightness"] = peer->brightness;
  }

  String response;
  serializeJson(doc, response);
  server.send(200, "application/json", response);
}

void handleMultiPoiPair() {
  espNowSync.startPairing();
  String body = "{\"status\":\"ok\",\"message\":\"Pairing window open\",\"windowMs\":";
  body += kSyncPairingWindowMs;
  body += "}";
  server.send(200, "application/json", body);
}

void handleMultiPoiUnpair() {
  if (server.hasArg("plain")) {
    String body = server.arg("plain");
    JsonDocument doc;
    if (deserializeJson(doc, body) == DeserializationError::Ok && doc["index"].is<int>()) {
      int peerIdx = doc["index"].as<int>();
      espNowSync.unpairPeer(peerIdx);
      server.send(200, "application/json", "{\"status\":\"ok\"}");
      return;
    }
  }
  // No index specified - unpair all
  espNowSync.unpairAll();
  server.send(200, "application/json", "{\"status\":\"ok\",\"message\":\"All peers unpaired\"}");
}

void handleMultiPoiSyncMode() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }

  String body = server.arg("plain");
  JsonDocument doc;
  if (deserializeJson(doc, body) || doc["mode"].isNull()) {
    server.send(400, "application/json", "{\"error\":\"Missing mode\"}");
    return;
  }

  // Accept both string ("mirror"/"independent") and numeric (0/1) mode values
  JsonVariant modeVar = doc["mode"];
  bool isMirror = false, isIndependent = false;
  if (modeVar.is<const char*>()) {
    String modeStr = modeVar.as<String>();
    isMirror = (modeStr == "mirror");
    isIndependent = (modeStr == "independent");
  } else {
    int modeNum = modeVar.as<int>();
    isMirror = (modeNum == 0);
    isIndependent = (modeNum == 1);
  }

  if (isMirror) {
    espNowSync.setSyncMode(SYNC_MIRROR);
  } else if (isIndependent) {
    espNowSync.setSyncMode(SYNC_INDEPENDENT);
  } else {
    server.send(400, "application/json", "{\"error\":\"Invalid mode (use mirror or independent)\"}");
    return;
  }

  server.send(200, "application/json",
    "{\"status\":\"ok\",\"syncMode\":\"" +
    String(espNowSync.getSyncMode() == SYNC_MIRROR ? "mirror" : "independent") + "\"}");
}

void handleMultiPoiPeerCmd() {
  // Send a command to a specific peer (used in independent mode)
  // JSON: {"peer": 0, "cmd": "mode", "mode": 2, "index": 0}
  //       {"peer": 0, "cmd": "pattern", "type": 0, "color1":{"r":255,"g":0,"b":0}, "color2":{"r":0,"g":0,"b":255}, "speed": 50, "index": 0}
  //       {"peer": 0, "cmd": "brightness", "brightness": 200}
  //       {"peer": 0, "cmd": "framerate", "framerate": 60}
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }

  String body = server.arg("plain");
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }

  int peerIdx = doc["peer"] | -1;
  if (peerIdx == -1) {
    server.send(400, "application/json", "{\"error\":\"Missing peer index\"}");
    return;
  }

  if (!doc["cmd"].is<const char*>()) {
    server.send(400, "application/json", "{\"error\":\"Missing cmd\"}");
    return;
  }
  String cmd = doc["cmd"].as<String>();

  if (cmd == "mode") {
    uint8_t mode  = doc["mode"]  | 0;
    uint8_t index = doc["index"] | 0;
    espNowSync.sendPeerModeChange(peerIdx, mode, index);
  }
  else if (cmd == "pattern") {
    uint8_t type  = doc["type"]          | 0;
    uint8_t speed = doc["speed"]         | 50;
    uint8_t idx   = doc["index"]         | 0;
    uint8_t r1    = doc["color1"]["r"]   | 255;
    uint8_t g1    = doc["color1"]["g"]   | 0;
    uint8_t b1    = doc["color1"]["b"]   | 0;
    uint8_t r2    = doc["color2"]["r"]   | 0;
    uint8_t g2    = doc["color2"]["g"]   | 0;
    uint8_t b2    = doc["color2"]["b"]   | 255;
    espNowSync.sendPeerPattern(peerIdx, idx, type, r1, g1, b1, r2, g2, b2, speed);
  }
  else if (cmd == "brightness") {
    uint8_t brightness = clampBrightness(doc["brightness"] | 128);
    espNowSync.sendPeerBrightness(peerIdx, brightness);
  }
  else if (cmd == "framerate") {
    uint16_t fps = clampFrameRateFps(doc["framerate"] | 50);
    espNowSync.sendPeerFrameRate(peerIdx, fps);
  }
  else {
    server.send(400, "application/json", "{\"error\":\"Unknown cmd\"}");
    return;
  }

  server.send(200, "application/json", "{\"status\":\"ok\"}");
}

// ============================================================================
// LEGACY PEER-TO-PEER SYNC IMPLEMENTATION (HTTP/mDNS)
// ============================================================================

// Load device configuration from preferences
void loadDeviceConfig() {
  preferences.begin("povpoi", false);
  
  // Generate device ID from MAC address if not set
  String macAddr = WiFi.macAddress();
  deviceConfig.deviceId = preferences.getString("deviceId", macAddr);
  if (deviceConfig.deviceId.length() == 0) {
    deviceConfig.deviceId = macAddr;
    preferences.putString("deviceId", deviceConfig.deviceId);
  }
  
  // Load device name (default: "POV Poi" + last 4 chars of MAC)
  String defaultName = "POV Poi " + deviceConfig.deviceId.substring(deviceConfig.deviceId.length() - 5);
  deviceConfig.deviceName = preferences.getString("deviceName", defaultName);
  
  // Load sync group
  deviceConfig.syncGroup = preferences.getString("syncGroup", "");
  
  // Load auto-sync settings
  deviceConfig.autoSync = preferences.getBool("autoSync", AUTO_SYNC_ENABLED);
  deviceConfig.syncInterval = preferences.getULong("syncInterval", AUTO_SYNC_INTERVAL);
  
  // Load saved WiFi STA (client) credentials for connecting to existing network
  // STA credentials must be configured via web UI; empty defaults disable STA until set.
  staSsid = preferences.getString("sta_ssid", "");
  staPassword = preferences.getString("sta_password", "");

  // Load LED hardware config
  hwLEDConfig.numLeds        = (uint8_t)preferences.getUInt("hw_numLeds",  32);
  hwLEDConfig.sacrificialLeds = (uint8_t)preferences.getUInt("hw_sacLeds",   0);
  // Clamp to valid range
  if (hwLEDConfig.numLeds < 2 || hwLEDConfig.numLeds > 32) hwLEDConfig.numLeds = 32;
  if (hwLEDConfig.sacrificialLeds >= hwLEDConfig.numLeds) hwLEDConfig.sacrificialLeds = 0;

  preferences.end();
}

// Save device configuration
void saveDeviceConfig() {
  preferences.begin("povpoi", false);
  preferences.putString("deviceId", deviceConfig.deviceId);
  preferences.putString("deviceName", deviceConfig.deviceName);
  preferences.putString("syncGroup", deviceConfig.syncGroup);
  preferences.putBool("autoSync", deviceConfig.autoSync);
  preferences.putULong("syncInterval", deviceConfig.syncInterval);
  preferences.end();
}

// Get device ID
String getDeviceId() {
  return deviceConfig.deviceId;
}

// Discover peer devices using mDNS
void discoverPeers() {
  Serial.println("Discovering peers...");
  
  int n = MDNS.queryService("povpoi", "tcp");
  Serial.printf("Found %d POV Poi devices\n", n);
  
  for (int i = 0; i < n && peerCount < MAX_PEERS; i++) {
    String peerId = MDNS.txt(i, "deviceId");
    
    // Skip self
    if (peerId == deviceConfig.deviceId) {
      continue;
    }
    
    // Check if peer already exists
    bool exists = false;
    int peerIndex = -1;
    for (int j = 0; j < peerCount; j++) {
      if (peers[j].deviceId == peerId) {
        exists = true;
        peerIndex = j;
        break;
      }
    }
    
    if (exists) {
      // Update existing peer
      peers[peerIndex].deviceName = MDNS.txt(i, "deviceName");
      peers[peerIndex].ipAddress = MDNS.IP(i).toString();
      peers[peerIndex].lastSeen = millis();
      peers[peerIndex].online = true;
      Serial.printf("Updated peer: %s (%s)\n", peers[peerIndex].deviceName.c_str(), peers[peerIndex].ipAddress.c_str());
    } else {
      // Add new peer
      peers[peerCount].deviceId = peerId;
      peers[peerCount].deviceName = MDNS.txt(i, "deviceName");
      peers[peerCount].ipAddress = MDNS.IP(i).toString();
      peers[peerCount].lastSeen = millis();
      peers[peerCount].online = true;
      peerCount++;
      Serial.printf("Added peer: %s (%s)\n", peers[peerCount-1].deviceName.c_str(), peers[peerCount-1].ipAddress.c_str());
    }
  }
  
  // Mark peers as offline if not seen recently
  for (int i = 0; i < peerCount; i++) {
    if (millis() - peers[i].lastSeen > PEER_TIMEOUT) {
      peers[i].online = false;
    }
  }
}

// Handle sync status request
void handleSyncStatus() {
  String json = "{";
  json += "\"deviceId\":\"" + deviceConfig.deviceId + "\",";
  json += "\"deviceName\":\"" + deviceConfig.deviceName + "\",";
  json += "\"syncGroup\":\"" + deviceConfig.syncGroup + "\",";
  json += "\"autoSync\":" + String(deviceConfig.autoSync ? "true" : "false") + ",";
  json += "\"syncInterval\":" + String(deviceConfig.syncInterval) + ",";
  json += "\"peers\":[";
  
  for (int i = 0; i < peerCount; i++) {
    if (i > 0) json += ",";
    json += "{";
    json += "\"deviceId\":\"" + peers[i].deviceId + "\",";
    json += "\"deviceName\":\"" + peers[i].deviceName + "\",";
    json += "\"ipAddress\":\"" + peers[i].ipAddress + "\",";
    json += "\"lastSeen\":" + String(peers[i].lastSeen) + ",";
    json += "\"online\":" + String(peers[i].online ? "true" : "false");
    json += "}";
  }
  
  json += "]}";
  server.send(200, "application/json", json);
}

// Handle peer discovery request
void handleSyncDiscover() {
  discoverPeers();
  
  String json = "{";
  json += "\"status\":\"ok\",";
  json += "\"peersFound\":" + String(peerCount) + ",";
  json += "\"peers\":[";
  
  for (int i = 0; i < peerCount; i++) {
    if (i > 0) json += ",";
    json += "{";
    json += "\"deviceId\":\"" + peers[i].deviceId + "\",";
    json += "\"deviceName\":\"" + peers[i].deviceName + "\",";
    json += "\"ipAddress\":\"" + peers[i].ipAddress + "\"";
    json += "}";
  }
  
  json += "]}";
  server.send(200, "application/json", json);
}

// Handle sync data request (GET)
void handleSyncData() {
  String json = "{";
  json += "\"deviceId\":\"" + deviceConfig.deviceId + "\",";
  json += "\"deviceName\":\"" + deviceConfig.deviceName + "\",";
  // Image listing (built-in demo images)
  json += "\"images\":[";
  json += "{\"id\":0,\"name\":\"Smiley Face\"},";
  json += "{\"id\":1,\"name\":\"Rainbow Gradient\"},";
  json += "{\"id\":2,\"name\":\"Heart\"}";
  json += "],";
  // Pattern listing (built-in patterns)
  json += "\"patterns\":[";
  json += "{\"id\":0,\"name\":\"Rainbow\"},";
  json += "{\"id\":1,\"name\":\"Wave\"},";
  json += "{\"id\":2,\"name\":\"Gradient\"},";
  json += "{\"id\":3,\"name\":\"Sparkle\"},";
  json += "{\"id\":4,\"name\":\"Fire\"},";
  json += "{\"id\":5,\"name\":\"Comet\"},";
  json += "{\"id\":6,\"name\":\"Breathing\"},";
  json += "{\"id\":7,\"name\":\"Strobe\"},";
  json += "{\"id\":8,\"name\":\"Meteor\"},";
  json += "{\"id\":9,\"name\":\"Wipe\"},";
  json += "{\"id\":10,\"name\":\"Plasma\"},";
  json += "{\"id\":11,\"name\":\"VU Meter\"},";
  json += "{\"id\":12,\"name\":\"Pulse\"},";
  json += "{\"id\":13,\"name\":\"Audio Rainbow\"},";
  json += "{\"id\":14,\"name\":\"Center Burst\"},";
  json += "{\"id\":15,\"name\":\"Audio Sparkle\"},";
  json += "{\"id\":16,\"name\":\"Split Spin\"},";
  json += "{\"id\":17,\"name\":\"Theater Chase\"}";
  json += "],";

  json += "\"settings\":{";
  json += "\"brightness\":" + String(state.brightness) + ",";
  json += "\"framerate\":" + String(state.frameRate) + ",";
  json += "\"mode\":" + String(state.currentMode) + ",";
  json += "\"index\":" + String(state.currentIndex) + ",";
  json += "\"timestamp\":" + String(millis());
  json += "}}";
  
  server.send(200, "application/json", json);
}

// Handle device configuration request (GET)
void handleDeviceConfig() {
  String json = "{";
  json += "\"deviceId\":\"" + deviceConfig.deviceId + "\",";
  json += "\"deviceName\":\"" + deviceConfig.deviceName + "\",";
  json += "\"syncGroup\":\"" + deviceConfig.syncGroup + "\",";
  json += "\"autoSync\":" + String(deviceConfig.autoSync ? "true" : "false") + ",";
  json += "\"syncInterval\":" + String(deviceConfig.syncInterval);
  json += "}";
  
  server.send(200, "application/json", json);
}

// Handle device configuration update (POST)
void handleDeviceConfigUpdate() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }

  String body = server.arg("plain");

  // Parse and update configuration using ArduinoJson
  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }

  if (doc["deviceName"].is<const char*>()) {
    deviceConfig.deviceName = doc["deviceName"].as<String>();
  }
  if (doc["syncGroup"].is<const char*>()) {
    deviceConfig.syncGroup = doc["syncGroup"].as<String>();
  }
  if (doc["autoSync"].is<bool>()) {
    deviceConfig.autoSync = doc["autoSync"].as<bool>();
  }

  // Save configuration
  saveDeviceConfig();

  String json = "{";
  json += "\"status\":\"ok\",";
  json += "\"message\":\"Configuration updated\"";
  json += "}";

  server.send(200, "application/json", json);
}

// Save WiFi STA credentials to Preferences and optionally start connection
void saveWifiStaConfig(const String& ssid, const String& pass) {
  staSsid = ssid;
  staPassword = pass;
  preferences.begin("povpoi", false);
  preferences.putString("sta_ssid", staSsid);
  preferences.putString("sta_password", staPassword);
  preferences.end();
}

// GET /api/wifi/status - WiFi AP + STA status for settings UI
void handleWifiStatus() {
  bool staConnected = (WiFi.status() == WL_CONNECTED);

  JsonDocument doc;
  doc["apIp"] = WiFi.softAPIP().toString();
  doc["apSsid"] = ssid;
  doc["staConnected"] = staConnected;
  doc["staIp"] = staConnected ? WiFi.localIP().toString() : "";
  doc["savedSsid"] = staSsid;
  if (mdnsStarted) {
    doc["mdnsName"] = mdnsHostname;
  }

  String json;
  serializeJson(doc, json);
  server.send(200, "application/json", json);
}

// GET /api/wifi/scan - Scan for nearby WiFi networks (async, non-blocking)
void handleWifiScan() {
  int16_t n = WiFi.scanComplete();

  // Start a new async scan if no scan is running or previous failed
  if (n == WIFI_SCAN_FAILED) {
    WiFi.scanNetworks(true, true);  // async, include hidden networks
    JsonDocument doc;
    doc["scanning"] = true;
    String json;
    serializeJson(doc, json);
    server.send(200, "application/json", json);
    return;
  }

  // Scan still in progress - tell client to retry
  if (n == WIFI_SCAN_RUNNING) {
    JsonDocument doc;
    doc["scanning"] = true;
    String json;
    serializeJson(doc, json);
    server.send(200, "application/json", json);
    return;
  }

  // n >= 0: scan complete - return results (clamped to MAX_SCAN_RESULTS)
  int count = min((int)n, MAX_SCAN_RESULTS);
  JsonDocument doc;
  doc["scanning"] = false;
  JsonArray networks = doc["networks"].to<JsonArray>();
  for (int i = 0; i < count; i++) {
    JsonObject net = networks.add<JsonObject>();
    net["ssid"] = WiFi.SSID(i);
    net["rssi"] = WiFi.RSSI(i);
    net["secure"] = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
  }
  WiFi.scanDelete();

  String json;
  serializeJson(doc, json);
  server.send(200, "application/json", json);
}

// POST /api/wifi/connect - Save SSID/password and connect to network (body: {"ssid":"...", "password":"..."})
void handleWifiConnect() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }

  String body = server.arg("plain");
  JsonDocument doc;
  if (deserializeJson(doc, body) || !doc["ssid"].is<const char*>()) {
    server.send(400, "application/json", "{\"error\":\"Missing ssid\"}");
    return;
  }

  String newSsid = doc["ssid"].as<String>();
  newSsid.trim();

  if (newSsid.length() == 0) {
    server.send(400, "application/json", "{\"error\":\"SSID cannot be empty\"}");
    return;
  }

  String newPass = doc["password"] | "";

  saveWifiStaConfig(newSsid, newPass);
  WiFi.begin(newSsid.c_str(), newPass.c_str());

  String json = "{";
  json += "\"status\":\"ok\",";
  json += "\"message\":\"Connecting to network. Check /api/wifi/status for result.\"";
  json += "}";

  server.send(200, "application/json", json);
}

// POST /api/wifi/disconnect - Disconnect from STA and clear saved credentials
void handleWifiDisconnect() {
  WiFi.disconnect(true);
  staSsid = "";
  staPassword = "";
  preferences.begin("povpoi", false);
  preferences.remove("sta_ssid");
  preferences.remove("sta_password");
  preferences.end();
  
  String json = "{";
  json += "\"status\":\"ok\",";
  json += "\"message\":\"Disconnected and credentials cleared\"";
  json += "}";
  
  server.send(200, "application/json", json);
}

// GET /api/hardware/leds — return current LED hardware config
void handleGetLEDConfig() {
  JsonDocument doc;
  doc["numLeds"]         = hwLEDConfig.numLeds;
  doc["sacrificialLeds"] = hwLEDConfig.sacrificialLeds;
  doc["displayLeds"]     = hwLEDConfig.displayLeds();
  doc["displayLedStart"] = hwLEDConfig.displayLedStart();
  String json;
  serializeJson(doc, json);
  server.send(200, "application/json", json);
}

// POST /api/hardware/leds — update LED hardware config and notify Teensy
void handleSetLEDConfig() {
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"No data\"}");
    return;
  }
  JsonDocument doc;
  if (deserializeJson(doc, server.arg("plain"))) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }

  uint8_t newNum = doc["numLeds"].is<uint8_t>()         ? doc["numLeds"].as<uint8_t>()         : hwLEDConfig.numLeds;
  uint8_t newSac = doc["sacrificialLeds"].is<uint8_t>() ? doc["sacrificialLeds"].as<uint8_t>() : hwLEDConfig.sacrificialLeds;

  // Validate — clamp to what the Teensy firmware supports (NUM_LEDS = 32)
  if (newNum < 2 || newNum > 32 || newSac >= newNum) {
    server.send(400, "application/json", "{\"error\":\"numLeds must be 2-32 and sacrificialLeds must be less than numLeds\"}");
    return;
  }

  hwLEDConfig.numLeds         = newNum;
  hwLEDConfig.sacrificialLeds = newSac;

  // Persist
  preferences.begin("povpoi", false);
  preferences.putUInt("hw_numLeds",  newNum);
  preferences.putUInt("hw_sacLeds",  newSac);
  preferences.end();

  // Forward to Teensy (command 0x09): [numLeds:1][sacrificialLeds:1]
  uint8_t cfg[2] = { newNum, newSac };
  if (!teensyAckOrFail(0x09, cfg, 2)) return;

  JsonDocument resp;
  resp["status"]         = "ok";
  resp["numLeds"]        = hwLEDConfig.numLeds;
  resp["sacrificialLeds"]= hwLEDConfig.sacrificialLeds;
  resp["displayLeds"]    = hwLEDConfig.displayLeds();
  resp["displayLedStart"]= hwLEDConfig.displayLedStart();
  String json;
  serializeJson(resp, json);
  server.send(200, "application/json", json);
}
