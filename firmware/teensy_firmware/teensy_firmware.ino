/*
 * Nebula Poi - Teensy 4.1 Firmware
 * 
 * This firmware clocks 32 frames. Two 144 LEDs/m strips share
 * data and clock, so both show that same frame. APA102 is the default
 * chipset. POI_LED_SK9822 selects SK9822 (see LedChipset.h). The back strip is a
 * horizontal mirror. See AGENTS.md.
 * Level shift is one SN74AHCT125 quad buffer (two channels, data and clock), so the default
 * sacrificial-LED count is 0 and all 32 LEDs display. The count stays
 * runtime-configurable (web UI / command 0x09 / EEPROM) for a fallback build
 * that still darkens the first LEDs and uses a MOSFET shifter instead.
 * Communicates with the ESP32-S3 via Serial1 using binary 0xFF...0xFE frames.
 *
 * Hardware:
 * - Teensy 4.1 with 2x 8MB PSRAM soldered. setup() halts if PSRAM is missing.
 * - Two clocked strips, 144 LEDs/m, 5050, 32 LEDs each, tied to the same
 *   data and clock. APA102 unless POI_LED_SK9822 is set. COLOR_ORDER BGR
 *   (verify on first power-up; many strips are BRG — if a known red looks
 *   blue, change COLOR_ORDER)
 * - Optional MAX9814 on A0, powered from 3.3V
 * - ESP32-S3 on Serial1 (RX1=0, TX1=1)
 * - INA219 on I2C0 (SDA pin 18, SCL pin 19, address 0x40)
 * - GY-521 (MPU-6050) on the same I2C0 bus, address 0x68 (AD0 low),
 *   VCC 3.3 V. Spin rate retimes image columns. A missing chip leaves
 *   the frameDelay gate unchanged.
 * - D24V50F5 EN from pin 2, open-drain low to shut the buck off. High-Z at boot.
 * - microSD in the built-in slot (SD_SUPPORT is enabled)
 */

#include <FastLED.h>
#include <EEPROM.h>
#include "UartFrame.h"
#include "PovImageScale.h"
#include "PovImageFile.h"
#include "FrameRate.h"
#include "ImageSlots.h"
#include "ImageCatalog.h"
#include "ImageStoreLogic.h"
#include "SequenceStore.h"
#include "BankPlaylist.h"
#include "BankFile.h"
#include "StoreCommit.h"
#include "StarterImages.h"
#include "PatternAutoCycle.h"
#include "SyncClock.h"
#include "FireSim.h"
#include "AudioSense.h"
#include "DefaultShow.h"
#include "ColorFade.h"

// Teensy 4.1 PSRAM support - declare external_psram_size if not already declared
#ifdef ARDUINO_TEENSY41
  #ifndef external_psram_size
    extern "C" uint32_t external_psram_size;
  #endif
#endif

// SD Card Support - Enabled: 64GB microSD card installed in Teensy 4.1 built-in slot
#define SD_SUPPORT

#ifdef SD_SUPPORT
  #include <SD.h>
  #include <SPI.h>
#endif

// LED Configuration
// Physical strip length is 32. Sacrificial count defaults to 0 because data and
// clock go through two channels of one SN74AHCT125 quad buffer (VCC=5V, those OEs to GND). A saved EEPROM
// config (magic 0xA5) overrides this default. POST /api/hardware/leds on the
// ESP32 sends command 0x09 and stores the new count.
// Frames clocked on the shared data/clock pair. Two strips of 32 see
// the same frames. Do not raise this to 64.
#define NUM_LEDS 32
static_assert(NUM_LEDS == 32, "NUM_LEDS must be 32 — one frame, two parallel strips");
#define DATA_PIN 11
#define CLOCK_PIN 13
#include "LedChipset.h"
#if defined(POI_LED_SK9822)
static_assert(kLedChipset == kLedChipsetSk9822, "SK9822 build selects the SK9822 controller");
static_assert(kLedSpiMhz == kSk9822SpiMhz, "SK9822 build uses the SK9822 clock");
#else
static_assert(kLedChipset == kLedChipsetApa102, "default build selects APA102");
static_assert(kLedSpiMhz == kApa102SpiMhz, "default build keeps the APA102 clock");
#endif
// BGR is the FastLED channel order for this build. Confirm with a solid red
// on first power-up. Swap to BRG if red and blue are exchanged.
#define COLOR_ORDER BGR
#define DEFAULT_NUM_LEDS 32         // Physical LEDs total
#define DEFAULT_SACRIFICIAL_LEDS 0  // 0 = all 32 display. >0 darkens LEDs 0..N-1.
// g_displayLeds and g_displayLedStart are runtime variables initialized in setup().

// Audio Input Configuration (optional MAX9814)
// Power the module from Teensy 3.3V so OUT stays inside the ADC range. A0 is
// the audio input. Gain: open = 60dB, GND = 50dB, VDD = 40dB.
// Output is biased at VDD/2 (~1.65V).
#define AUDIO_PIN A0         // Analog input from MAX9814 OUT
#define AUDIO_SAMPLES 64     // Samples for running average
#define AUDIO_NOISE_FLOOR 50 // Minimum threshold to filter ambient noise

// INA219 and GY-521 share Wire (I2C0). Both headers use these pin numbers.
#define BATTERY_I2C_SDA_PIN 18
#define BATTERY_I2C_SCL_PIN 19
#define GYRO_I2C_SDA_PIN 18
#define GYRO_I2C_SCL_PIN 19
static_assert(BATTERY_I2C_SDA_PIN == 18, "INA219 SDA stays on Teensy pin 18");
static_assert(BATTERY_I2C_SCL_PIN == 19, "INA219 SCL stays on Teensy pin 19");
static_assert(GYRO_I2C_SDA_PIN == BATTERY_I2C_SDA_PIN, "GY-521 shares I2C0 SDA with the INA219");
static_assert(GYRO_I2C_SCL_PIN == BATTERY_I2C_SCL_PIN, "GY-521 shares I2C0 SCL with the INA219");
// D24V50F5 EN. Pin 2 is free: not UART (0/1), not strip data/clock (11/13),
// not the SPI MISO that sits with that clock (12), not I2C (18/19), not A0.
// The SD socket uses the back pads (42-47), not this pin.
#define BUCK_EN_PIN 2
static_assert(BUCK_EN_PIN != 0 && BUCK_EN_PIN != 1, "buck EN must not use the ESP32 UART");
static_assert(BUCK_EN_PIN != DATA_PIN && BUCK_EN_PIN != CLOCK_PIN, "buck EN must not use the LED data or clock pins");
static_assert(BUCK_EN_PIN != 12, "buck EN must not use SPI MISO next to the LED clock");
static_assert(BUCK_EN_PIN != BATTERY_I2C_SDA_PIN && BUCK_EN_PIN != BATTERY_I2C_SCL_PIN, "buck EN must not use I2C");
static_assert(BUCK_EN_PIN != 14, "buck EN must not use the MAX9814 input");
// Caps applied on top of the requested brightness. Not a pack disconnect.
static const uint8_t kLowBatteryBrightnessCap = 80;
static const uint8_t kCriticalBatteryBrightnessCap = 32;
static const uint32_t kCriticalBlinkPeriodMs = 2000;
static const uint32_t kCriticalBlinkDarkMs = 120;

#include "BatteryMonitor.h"
#include "BuckBoardMode.h"
#include "LedPower.h"
#include "SpinSensor.h"
static_assert(kLowBatteryBrightnessCap <= MAX_BRIGHTNESS, "low-pack cap is under the LED budget");
static_assert(kCriticalBatteryBrightnessCap <= MAX_BRIGHTNESS, "critical-pack cap is under the LED budget");

// Communication
#define SERIAL_BAUD 115200
#define TEENSY_UART_RX_PIN 0   // DO NOT CHANGE: ESP32-S3 serial link
#define TEENSY_UART_TX_PIN 1   // DO NOT CHANGE: ESP32-S3 serial link
static_assert(TEENSY_UART_RX_PIN == 0, "TEENSY_UART_RX_PIN must remain 0 for ESP32-S3 serial link");
static_assert(TEENSY_UART_TX_PIN == 1, "TEENSY_UART_TX_PIN must remain 1 for ESP32-S3 serial link");
#define ESP32_SERIAL Serial1

// Display Configuration
// IMAGE_HEIGHT is the compile-time array dimension (= NUM_LEDS = max possible display height).
// g_displayLeds (runtime variable, loaded from EEPROM) controls how many rows are displayed.
#ifdef ARDUINO_TEENSY41
  // 2x 8MB PSRAM is required. setup() halts when external_psram_size is 0.
  // These sizes are the PSRAM build, not a no-PSRAM fallback.
  // Sequence items store the image index in 7 bits, so the array stops at
  // slot 127. Slots 128 and above cannot be selected from the ESP32 API.
  #define MAX_IMAGES 128
  #define IMAGE_MAX_WIDTH 400
#else
  // Not a supported poi target. Kept so the file can still be parsed off a Teensy 4.1.
  #define MAX_IMAGES 10
  #define IMAGE_MAX_WIDTH 200
#endif
#define IMAGE_HEIGHT 32  // Compile-time array dimension (max = NUM_LEDS)
#ifdef ARDUINO_TEENSY41
static_assert(IMAGE_MAX_WIDTH == kPovImageMaxWidth, "image width cap");
static_assert(MAX_IMAGES == kMaxImageSlots, "PSRAM slots match the 7-bit sequence index");
#endif
static_assert(IMAGE_HEIGHT == kPovImageHeight, "image height is the 32-pixel strip");
#define MAX_PATTERNS 20
static_assert(MAX_PATTERNS == kPatternSlotCount, "auto-cycle walks every pattern slot");
#define MAX_SEQUENCES 5
static_assert(MAX_SEQUENCES == kMaxSequences, "sequence slot count");
static_assert(MAX_PATTERNS == kMaxSequencePatternIndex + 1, "pattern index in a sequence item");
const uint8_t kPatternSpeedDivisor = 20;

#ifdef SD_SUPPORT
  // SD Card Configuration - 64GB microSD installed
  #define SD_IMAGE_DIR "/poi_images"
  #define SD_PATTERN_DIR "/poi_patterns"
  #define SD_SEQUENCE_DIR "/poi_sequences"
  #define SD_SEQUENCE_FILE "/poi_sequences/default.seq"
  #define SD_SEQUENCE_TMP "/poi_sequences/default.tmp"
  #define SD_SEQUENCE_BAK "/poi_sequences/default.bak"
  #define MAX_FILENAME_LEN 32
  #define MAX_SD_FILES 100   // 64GB card can hold thousands; 100 files visible in UI
  #define MAX_FILEPATH_LEN 64
#endif

// LED Array
CRGB leds[NUM_LEDS];

// Runtime LED display configuration — loaded from EEPROM in setup()
uint8_t g_displayLeds = DEFAULT_NUM_LEDS - DEFAULT_SACRIFICIAL_LEDS;
uint8_t g_displayLedStart = DEFAULT_SACRIFICIAL_LEDS;
// Pattern state that must reset when LED config changes
uint8_t g_cometPos = DEFAULT_SACRIFICIAL_LEDS;
uint8_t g_wipePos  = DEFAULT_SACRIFICIAL_LEDS;

// Image storage structure
// Note: With PSRAM, pixels array can be much larger (IMAGE_MAX_WIDTH x IMAGE_HEIGHT)
struct POVImage {
  uint16_t width;   // Changed to uint16_t to support IMAGE_MAX_WIDTH up to 400
  uint16_t height;  // Changed to uint16_t for consistency
  CRGB pixels[IMAGE_MAX_WIDTH][IMAGE_HEIGHT];  // Max size based on PSRAM availability
  bool active;
};

void serviceImagePreload();
void startImagePreload(const char* id);
bool loadImageIdInto(const char* id, POVImage& dest);
bool showImageId(const char* id);
bool showImageSlot(uint8_t slot);
void refreshImageCatalog();
bool persistImageToSd(const char* id, const POVImage& img);
bool persistPlayImageToSd(const char* id);
void installStarterImages();
void recoverBankFile();
void handleBankFileCommand(const uint8_t* payload, uint16_t dataLen);
void handleStoreFileCommand(const uint8_t* payload, uint16_t dataLen);
static void storeRecoverPath(const char* path);
static void storeRecoverInterrupted(const char* dirPath);
void startDefaultShow();
void stopDefaultShow();
void serviceDefaultShow();

// Pattern structure
// Pattern types (0-19):
//   Basic:  0=rainbow, 1=wave, 2=gradient, 3=sparkle, 4=fire, 5=comet
//           6=breathing, 7=strobe, 8=meteor, 9=wipe, 10=plasma
//   Audio (MAX9814): 11=VU meter, 12=pulse, 13=rainbow, 14=center burst, 15=sparkle
//   Extra:  16=split spin, 17=theater chase, 18=retro strobe (temporal color interleaving)
//           19=color fade (smooth random solid color across the whole strip)
struct Pattern {
  uint8_t type;   // Pattern type (0-19), see types above
  CRGB color1;    // Primary color for pattern
  CRGB color2;    // Secondary color for pattern
  uint8_t speed;  // Animation speed (1-255): higher = faster animation
                  //   Typical: 20-40 slow, 50-80 medium, 100+ fast
                  //   For strobe: controls flash rate
                  //   For sparkle: controls sparkle density
  bool active;    // Whether this pattern slot is in use
};

// Sequence structure. Bounds and the SEQ1 file layout live in SequenceStore.h.
typedef SequenceRecord Sequence;

// Storage arrays
// EXTMEM places these large arrays in external PSRAM (if installed)
// Without PSRAM, they will be in regular RAM (may cause issues if too large)
#ifdef ARDUINO_TEENSY41
EXTMEM POVImage images[MAX_IMAGES];
#else
POVImage images[MAX_IMAGES];
#endif
Pattern patterns[MAX_PATTERNS];
Sequence sequences[MAX_SEQUENCES];

// Display state
uint8_t currentMode = 0;  // 0=idle, 1=image, 2=pattern, 3=sequence, 4=live
uint8_t currentIndex = 0;
// Slot shown while mode 2 index is 0xFF. currentIndex stays 0xFF so status
// still reports auto-cycle. 0xFF here means no active pattern slot.
uint8_t g_autoCycleSlot = kPatternAutoCycleNone;
uint32_t lastUpdate = 0;
uint32_t frameDelay = 20;  // 50 FPS default
uint16_t currentColumn = 0;
bool displaying = false;

// Requested brightness. The battery warning may show a lower value.
uint8_t g_userBrightness = 128;
BatteryMonitor g_battery;
SpinSensor g_spin;
// Column gate in microseconds, used only while g_spin.columnPeriodUs() is non-zero.
uint32_t lastColumnUs = 0;

// Pattern 4 fire. Physics steps at kFireStepPeriodMs, not at the display
// refresh. Heat ignites at g_displayLedStart (handle / bottom) and drifts
// toward the tip. See FireSim.h and Mark Kriegsman's Fire2012.
uint8_t g_fireHeat[NUM_LEDS];
FireRng g_fireRng;
uint32_t g_fireLastStepMs = 0;
bool g_fireStarted = false;
AudioSense g_audio;

// Multi-poi sync time offset (in milliseconds), latched from UART 0x08
// When synced with a peer, this offset adjusts pattern timing so both poi
// animate in phase. Positive means peer clock is ahead of ours.
int32_t syncTimeOffset = 0;

// Sequence state tracking
uint8_t currentSequenceItem = 0;
uint32_t sequenceStartTime = 0;
bool sequencePlaying = false;

// Bank playlist entry state (UART 0x18). Saved banks live on the Teensy
// SD card; the ESP32 owns the entry clock and cues one entry at a time.
// Generated entries render by type from g_bankPattern so a user pattern
// slot is not overwritten. Image entries name a file stem and load into
// g_sdPlay. See BankPlaylist.h.
bool g_bankActive = false;
bool g_bankPaused = false;
uint8_t g_bankEntryKind = kBankEntryBlackout;
uint8_t g_bankEntryRef = 0;
uint8_t g_bankEntryIndex = 0;
uint8_t g_bankEntryCount = 0;
uint32_t g_bankEntryDurationMs = 0;
Pattern g_bankPattern = {0, CRGB::Red, CRGB::Blue, 50, false};
char g_bankImageId[kImageIdMaxLen + 1] = {0};

// Next image upload slot (default 0; set via command 0x0B before command 0x02).
// Sequence slots 5-127 map to the sorted SD catalog. 0x0C can name the
// file stem the next upload writes. Both reset after the next 0x02.
uint8_t g_nextImageSlot = 0;
char g_nextImageId[kImageIdMaxLen + 1] = {0};

// SD images are the source of truth. PSRAM keeps the picture on the
// strip (g_sdPlay) and the next bank image (g_sdPreload) so a cue can
// swap without waiting on the card. Demo slots 0-4 stay in images[].
#ifdef ARDUINO_TEENSY41
EXTMEM POVImage g_sdPlay;
EXTMEM POVImage g_sdPreload;
#else
POVImage g_sdPlay;
POVImage g_sdPreload;
#endif
bool g_displayFromSdPlay = false;
char g_sdPlayId[kImageIdMaxLen + 1] = {0};
char g_sdPreloadId[kImageIdMaxLen + 1] = {0};
char g_imageCatalog[kImageCatalogMax][kImageIdMaxLen + 1];
uint8_t g_imageCatalogCount = 0;

// Default / fallback show. Runs on the Teensy with or without the ESP32.
bool g_defaultShowActive = false;
bool g_defaultShowColorFade = false;
int g_defaultShowIndex = -1;
uint32_t g_defaultShowDeadlineMs = 0;
uint32_t g_defaultShowCatalogMs = 0;
ColorFadeState g_colorFade = {};
Pattern g_defaultFadePattern = {kColorFadePatternType, CRGB::White, CRGB::Black, 50, true};

// SD card initialization state
#ifdef SD_SUPPORT
bool sdInitialized = false;
#endif

// Live mode buffer
CRGB liveBuffer[NUM_LEDS];  // Sized at NUM_LEDS (max); g_displayLeds entries are used

// Retro Strobe (pattern type 18) — temporal color interleaving
// strobeMicros: duration of each phase in microseconds (default 300μs → ~3333 Hz show rate)
// Controls the apparent 'width' of bars and gaps when poi is spinning.
#define RETRO_STROBE_PATTERN_TYPE 18
uint16_t strobeMicros = 300;

// Serial command buffer
// A full strip image is IMAGE_MAX_WIDTH (400) × IMAGE_HEIGHT (32) × 3 = 38,400 bytes.
// The frame around it is 9 bytes. 80,000 leaves room for that frame. Height above
// 32 is rejected in receiveImage() and is not written into pixels[][].
// With PSRAM (16MB installed): buffer placed in EXTMEM; without PSRAM: reduced buffer
#ifdef ARDUINO_TEENSY41
  #define CMD_BUFFER_SIZE 80000
  EXTMEM uint8_t cmdBuffer[CMD_BUFFER_SIZE];
#else
  #define CMD_BUFFER_SIZE 6400
  uint8_t cmdBuffer[CMD_BUFFER_SIZE];
#endif
uint32_t cmdBufferIndex = 0;
UartCommandParser g_uartParser;

// ── LED Config EEPROM Persistence ─────────────────────────────────────────
// Layout: addr 0 = magic (0xA5), addr 1 = numLeds, addr 2 = sacrificialLeds
#define LED_CFG_EEPROM_ADDR 0
#define LED_CFG_MAGIC 0xA5

void loadLEDConfig() {
  if (EEPROM.read(LED_CFG_EEPROM_ADDR) == LED_CFG_MAGIC) {
    uint8_t n = EEPROM.read(LED_CFG_EEPROM_ADDR + 1);
    uint8_t s = EEPROM.read(LED_CFG_EEPROM_ADDR + 2);
    if (n >= 2 && n <= NUM_LEDS && s < n) {
      g_displayLedStart = s;
      g_displayLeds = n - s;
      Serial.printf("LED config (EEPROM): %u physical, %u sacrificial → %u display (LED %u–%u)\n",
                    n, s, g_displayLeds, g_displayLedStart,
                    g_displayLedStart + g_displayLeds - 1);
      return;
    }
  }
  // Defaults
  g_displayLeds    = DEFAULT_NUM_LEDS - DEFAULT_SACRIFICIAL_LEDS;
  g_displayLedStart = DEFAULT_SACRIFICIAL_LEDS;
  Serial.printf("LED config (default): %u display LEDs (LED %u–%u)\n",
                g_displayLeds, g_displayLedStart,
                g_displayLedStart + g_displayLeds - 1);
}

void saveLEDConfig(uint8_t numLeds, uint8_t sacrificial) {
  EEPROM.update(LED_CFG_EEPROM_ADDR,     LED_CFG_MAGIC);
  EEPROM.update(LED_CFG_EEPROM_ADDR + 1, numLeds);
  EEPROM.update(LED_CFG_EEPROM_ADDR + 2, sacrificial);
  Serial.printf("LED config saved: %u physical, %u sacrificial\n", numLeds, sacrificial);
}

void applyBatteryBrightness() {
  if (g_battery.cutoffLatched()) {
    FastLED.setBrightness(0);
    return;
  }
  uint8_t cap = 255;
  if (g_battery.isCritical()) cap = kCriticalBatteryBrightnessCap;
  else if (g_battery.isLow()) cap = kLowBatteryBrightnessCap;
  const uint8_t requested = clampBrightness(g_userBrightness);
  const uint8_t applied = (requested < cap) ? requested : cap;
  FastLED.setBrightness(applied);
}

#include "SelfTestRunner.h"

bool batteryBlinkDark() {
  if (!g_battery.isCritical()) return false;
  return (millis() % kCriticalBlinkPeriodMs) < kCriticalBlinkDarkMs;
}

void sendBatteryReport() {
  // 0xFF 0xBE flags v_hi v_lo i_hi i_lo percent rt_hi rt_lo 0xFE
  // flags: bit0 sample valid, bit1 low, bit2 critical, bit3 pack looks like 3S
  //        bit4 cutoff debounce in progress, bit5 cutoff latched
  uint8_t flags = 0;
  uint16_t centiVolts = 0;
  int16_t milliAmps = 0;
  uint8_t pct = 0;
  int16_t runtimeMin = -1;
  if (g_battery.hasSample()) {
    flags |= 0x01;
    if (g_battery.isLow()) flags |= 0x02;
    if (g_battery.isCritical()) flags |= 0x04;
    if (g_battery.packPresent()) flags |= 0x08;
    if (g_battery.cutoffPending()) flags |= 0x10;
    if (g_battery.cutoffLatched()) flags |= 0x20;
    const float volts = g_battery.voltage();
    const float amps = g_battery.current();
    int centi = (int)(volts * 100.0f + 0.5f);
    if (centi < 0) centi = 0;
    if (centi > 65535) centi = 65535;
    centiVolts = (uint16_t)centi;
    float ma = amps * 1000.0f;
    if (ma > 32767.0f) ma = 32767.0f;
    if (ma < -32768.0f) ma = -32768.0f;
    milliAmps = (int16_t)ma;
    float percent = g_battery.percent() + 0.5f;
    if (percent < 0.0f) percent = 0.0f;
    if (percent > 100.0f) percent = 100.0f;
    pct = (uint8_t)percent;
    const int runtime = g_battery.runtimeMinutes();
    runtimeMin = (runtime < -1) ? -1 : (int16_t)runtime;
  }
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xBE);
  ESP32_SERIAL.write(flags);
  ESP32_SERIAL.write((uint8_t)(centiVolts >> 8));
  ESP32_SERIAL.write((uint8_t)(centiVolts & 0xFF));
  ESP32_SERIAL.write((uint8_t)((uint16_t)milliAmps >> 8));
  ESP32_SERIAL.write((uint8_t)((uint16_t)milliAmps & 0xFF));
  ESP32_SERIAL.write(pct);
  ESP32_SERIAL.write((uint8_t)((uint16_t)runtimeMin >> 8));
  ESP32_SERIAL.write((uint8_t)((uint16_t)runtimeMin & 0xFF));
  ESP32_SERIAL.write(0xFE);
}

static uint16_t batteryCenti(float volts) {
  int centi = (int)(volts * 100.0f + 0.5f);
  if (centi < 0) centi = 0;
  if (centi > 65535) centi = 65535;
  return (uint16_t)centi;
}

static uint16_t eepromRead16(int addr) {
  return (uint16_t)EEPROM.read(addr) | ((uint16_t)EEPROM.read(addr + 1) << 8);
}

static void eepromWrite16(int addr, uint16_t value) {
  EEPROM.update(addr, (uint8_t)(value & 0xFF));
  EEPROM.update(addr + 1, (uint8_t)(value >> 8));
}

// Battery limits live past the LED record at addresses 0-2.
// 16 magic, 17 version, 18 warn cV, 20 critical cV, 22 cutoff cV,
// 24 cutoff enabled, 25 capacity mAh. Little-endian uint16s.
#define BATT_CFG_EEPROM_ADDR 16
#define BATT_CFG_MAGIC 0xB1
#define BATT_CFG_VERSION 1

void loadBatteryConfig() {
  if (EEPROM.read(BATT_CFG_EEPROM_ADDR) != BATT_CFG_MAGIC) return;
  if (EEPROM.read(BATT_CFG_EEPROM_ADDR + 1) != BATT_CFG_VERSION) return;
  const float warn = eepromRead16(BATT_CFG_EEPROM_ADDR + 2) / 100.0f;
  const float critical = eepromRead16(BATT_CFG_EEPROM_ADDR + 4) / 100.0f;
  const float cutoff = eepromRead16(BATT_CFG_EEPROM_ADDR + 6) / 100.0f;
  const bool enabled = EEPROM.read(BATT_CFG_EEPROM_ADDR + 8) != 0;
  const float capacity = eepromRead16(BATT_CFG_EEPROM_ADDR + 9);
  if (!g_battery.setLimits(warn, critical, cutoff, enabled, capacity)) {
    Serial.println("Battery config in EEPROM rejected; compile-time defaults kept");
  }
}

void saveBatteryConfig() {
  EEPROM.update(BATT_CFG_EEPROM_ADDR, BATT_CFG_MAGIC);
  EEPROM.update(BATT_CFG_EEPROM_ADDR + 1, BATT_CFG_VERSION);
  eepromWrite16(BATT_CFG_EEPROM_ADDR + 2, batteryCenti(g_battery.lowVolts()));
  eepromWrite16(BATT_CFG_EEPROM_ADDR + 4, batteryCenti(g_battery.criticalVolts()));
  eepromWrite16(BATT_CFG_EEPROM_ADDR + 6, batteryCenti(g_battery.cutoffVolts()));
  EEPROM.update(BATT_CFG_EEPROM_ADDR + 8, g_battery.cutoffEnabled() ? 1 : 0);
  eepromWrite16(BATT_CFG_EEPROM_ADDR + 9, (uint16_t)(g_battery.capacityMah() + 0.5f));
}

void sendBatteryConfig() {
  const uint16_t warn = batteryCenti(g_battery.lowVolts());
  const uint16_t critical = batteryCenti(g_battery.criticalVolts());
  const uint16_t cutoff = batteryCenti(g_battery.cutoffVolts());
  const uint16_t capacity = (uint16_t)(g_battery.capacityMah() + 0.5f);
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xB1);
  ESP32_SERIAL.write((uint8_t)(warn >> 8));
  ESP32_SERIAL.write((uint8_t)(warn & 0xFF));
  ESP32_SERIAL.write((uint8_t)(critical >> 8));
  ESP32_SERIAL.write((uint8_t)(critical & 0xFF));
  ESP32_SERIAL.write((uint8_t)(cutoff >> 8));
  ESP32_SERIAL.write((uint8_t)(cutoff & 0xFF));
  ESP32_SERIAL.write(g_battery.cutoffEnabled() ? (uint8_t)1 : (uint8_t)0);
  ESP32_SERIAL.write((uint8_t)(capacity >> 8));
  ESP32_SERIAL.write((uint8_t)(capacity & 0xFF));
  ESP32_SERIAL.write(0xFE);
}

// Spin settings live past the battery record (addresses 16-26).
// 32 magic 0xC6, 33 version 2, 34 sync, 35 auto pitch, 36 radius cm,
// 37 column pitch in centidegrees, 39 minimum rate in deg/s.
// Little-endian uint16s. Magic 0xC5 (degrees per image) is ignored,
// so an old record falls back to the leash defaults.
#define SPIN_CFG_EEPROM_ADDR 32
#define SPIN_CFG_MAGIC 0xC6
#define SPIN_CFG_VERSION 2

static int16_t clampInt16(float value) {
  if (value >= 0.0f) value += 0.5f;
  else value -= 0.5f;
  if (value > 32767.0f) return 32767;
  if (value < -32768.0f) return -32768;
  return (int16_t)value;
}

void loadSpinConfig() {
  if (EEPROM.read(SPIN_CFG_EEPROM_ADDR) != SPIN_CFG_MAGIC) return;
  if (EEPROM.read(SPIN_CFG_EEPROM_ADDR + 1) != SPIN_CFG_VERSION) return;
  const bool enabled = EEPROM.read(SPIN_CFG_EEPROM_ADDR + 2) != 0;
  const bool autoPitch = EEPROM.read(SPIN_CFG_EEPROM_ADDR + 3) != 0;
  const uint8_t radius = EEPROM.read(SPIN_CFG_EEPROM_ADDR + 4);
  const uint16_t centi = eepromRead16(SPIN_CFG_EEPROM_ADDR + 5);
  const uint16_t minRate = eepromRead16(SPIN_CFG_EEPROM_ADDR + 7);
  if (!g_spin.setConfig(enabled, autoPitch, radius, centi, minRate)) {
    Serial.println("Spin config in EEPROM rejected; compile-time defaults kept");
  }
}

void saveSpinConfig() {
  EEPROM.update(SPIN_CFG_EEPROM_ADDR, SPIN_CFG_MAGIC);
  EEPROM.update(SPIN_CFG_EEPROM_ADDR + 1, SPIN_CFG_VERSION);
  EEPROM.update(SPIN_CFG_EEPROM_ADDR + 2, g_spin.syncEnabled() ? 1 : 0);
  EEPROM.update(SPIN_CFG_EEPROM_ADDR + 3, g_spin.autoPitch() ? 1 : 0);
  EEPROM.update(SPIN_CFG_EEPROM_ADDR + 4, g_spin.radiusCm());
  eepromWrite16(SPIN_CFG_EEPROM_ADDR + 5, g_spin.columnCentideg());
  eepromWrite16(SPIN_CFG_EEPROM_ADDR + 7, g_spin.minRateDegPerSec());
}

void sendSpinReport() {
  // 0xFF 0xBF flags axis dps_hi dps_lo rpm10_hi rpm10_lo rev100_hi rev100_lo 0xFE
  // flags: bit0 chip configured, bit1 fresh sample, bit2 sync enabled, bit3 tracking
  uint8_t flags = 0;
  int16_t dps = 0;
  int16_t rpm10 = 0;
  int16_t rev100 = 0;
  if (g_spin.isPresent()) {
    flags |= 0x01;
    if (g_spin.hasFreshSample()) flags |= 0x02;
    if (g_spin.syncEnabled()) flags |= 0x04;
    if (g_spin.tracking()) flags |= 0x08;
    const float rate = g_spin.rateDegPerSec();
    dps = clampInt16(rate);
    rpm10 = clampInt16(rate * (10.0f / 6.0f));
    rev100 = clampInt16(rate * (100.0f / 360.0f));
  }
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xBF);
  ESP32_SERIAL.write(flags);
  ESP32_SERIAL.write(g_spin.axis());
  ESP32_SERIAL.write((uint8_t)((uint16_t)dps >> 8));
  ESP32_SERIAL.write((uint8_t)((uint16_t)dps & 0xFF));
  ESP32_SERIAL.write((uint8_t)((uint16_t)rpm10 >> 8));
  ESP32_SERIAL.write((uint8_t)((uint16_t)rpm10 & 0xFF));
  ESP32_SERIAL.write((uint8_t)((uint16_t)rev100 >> 8));
  ESP32_SERIAL.write((uint8_t)((uint16_t)rev100 & 0xFF));
  ESP32_SERIAL.write(0xFE);
}

void sendSpinConfig() {
  // Effective pitch: the auto value when auto is on, otherwise the manual one.
  const uint16_t centi = g_spin.effectiveColumnCentideg();
  const uint16_t minRate = g_spin.minRateDegPerSec();
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xB2);
  ESP32_SERIAL.write(g_spin.syncEnabled() ? (uint8_t)1 : (uint8_t)0);
  ESP32_SERIAL.write(g_spin.autoPitch() ? (uint8_t)1 : (uint8_t)0);
  ESP32_SERIAL.write(g_spin.radiusCm());
  ESP32_SERIAL.write((uint8_t)(centi >> 8));
  ESP32_SERIAL.write((uint8_t)(centi & 0xFF));
  ESP32_SERIAL.write((uint8_t)(minRate >> 8));
  ESP32_SERIAL.write((uint8_t)(minRate & 0xFF));
  ESP32_SERIAL.write(g_spin.axis());
  ESP32_SERIAL.write(0xFE);
}

// Width of the image whose columns are on the strip right now.
// Patterns, live frames, and an empty slot return 0 so the frameDelay
// gate stays in charge.
uint16_t activeImageWidth() {
  uint8_t index = currentIndex;
  bool image = false;
  if (currentMode == 1) {
    image = true;
  } else if (currentMode == 3 && currentIndex < MAX_SEQUENCES && sequences[currentIndex].active && sequences[currentIndex].count > 0) {
    const uint8_t item = sequences[currentIndex].items[currentSequenceItem];
    if ((item & 0x80) == 0) {
      image = true;
      index = item & 0x7F;
    }
  }
  if (g_displayFromSdPlay) {
    return g_sdPlay.active ? g_sdPlay.width : 0;
  }
  if (!image || index >= MAX_IMAGES || !images[index].active) return 0;
  return images[index].width;
}

void serviceDisplay() {
  // Width 0 means this mode is not an image, so the frame-rate gate stays.
  // The period itself does not use the width: columns tile at a fixed angle.
  const uint32_t periodUs = (activeImageWidth() > 0) ? g_spin.columnPeriodUs() : 0;
  if (periodUs > 0) {
    const uint32_t nowUs = micros();
    if ((uint32_t)(nowUs - lastColumnUs) >= periodUs) {
      lastColumnUs = nowUs;
      lastUpdate = millis();
      updateDisplay();
    }
    return;
  }
  if (millis() - lastUpdate >= frameDelay) {
    lastUpdate = millis();
    lastColumnUs = micros();
    updateDisplay();
  }
}

void sendCutoffNotice() {
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xBC);
  ESP32_SERIAL.write(0x01);
  ESP32_SERIAL.write(0xFE);
}

bool g_buckHeldOff = false;

void holdBuckCutoff() {
  FastLED.clear();
  FastLED.setBrightness(0);
  FastLED.show();
  if (g_buckHeldOff) return;
  sendCutoffNotice();
  ESP32_SERIAL.flush();
  delay(30);
  // Breadboard (default): drive only low. The regulator's 100k pull-up to
  // VIN keeps EN on while this pin is high-Z. Driving high would fight
  // that 12 V node.
  // Carrier v1 (POI_BOARD_CARRIER_V1): drive high. Pin 2 reaches the EN
  // latch through 47k, and HIGH turns the latch on, which pulls EN low.
  pinMode(BUCK_EN_PIN, OUTPUT);
  digitalWrite(BUCK_EN_PIN, buckCutoffDrive() == kBuckPinHigh ? HIGH : LOW);
  g_buckHeldOff = true;
  if (kBuckCarrierLatch) {
    Serial.println("Carrier v1 EN latch: pin 2 high; buck off until the pack is switched off for about 5 s");
  } else {
    Serial.println("D24V50F5 EN low on pin 2; cutoff latched until power cycle");
  }
}

void setup() {
  if (buckBootDrive() == kBuckPinLow) {
    // Carrier v1: drive the latch input LOW so the latch stays off.
    pinMode(BUCK_EN_PIN, OUTPUT);
    digitalWrite(BUCK_EN_PIN, LOW);
  } else {
    // Breadboard: INPUT_DISABLE leaves the pad high-Z with the keeper off, so the
    // D24V50F5's 100 kΩ pull-up to VIN holds EN on through reset.
    pinMode(BUCK_EN_PIN, INPUT_DISABLE);
  }

  // Initialize Serial for debugging
  Serial.begin(115200);
  while (!Serial && millis() < 3000);
  Serial.println("Teensy 4.1 Nebula Poi Initializing...");
  
  // Check for PSRAM (Teensy 4.1 only)
  // EXTMEM arrays (images[], cmdBuffer[]) are placed in external PSRAM by the linker.
  // Accessing them without PSRAM physically installed causes a hard fault, so we halt
  // here with a clear diagnostic if PSRAM is not detected.
  #ifdef ARDUINO_TEENSY41
    uint32_t psram_size = external_psram_size;
    Serial.print("PSRAM detected: ");
    if (psram_size > 0) {
      Serial.print(psram_size / (1024*1024));
      Serial.println(" MB");
      Serial.print("Image capacity: ");
      Serial.print(MAX_IMAGES);
      Serial.print(" images at ");
      Serial.print(IMAGE_MAX_WIDTH);
      Serial.print("x");
      Serial.print(IMAGE_HEIGHT);
      Serial.println(" max");
      uint32_t extmem_used = (uint32_t)sizeof(images) + sizeof(cmdBuffer);
      Serial.print("EXTMEM usage: ~");
      Serial.print(extmem_used / (1024 * 1024));
      Serial.print(" MB of ");
      Serial.print(psram_size / (1024 * 1024));
      Serial.println(" MB PSRAM");
    } else {
      Serial.println("NONE");
      Serial.println("FATAL: This firmware requires PSRAM (2x 8MB chips on Teensy 4.1 upgrade pads).");
      Serial.println("The image array and command buffer are placed in external RAM (EXTMEM).");
      Serial.println("Accessing them without PSRAM installed will cause a hard fault.");
      Serial.println("See docs/PSRAM_INSTALLATION.md for installation instructions.");
      Serial.println("Halting.");
      while (true) {
        delay(1000);  // Halt in low-power manner — firmware cannot run safely without PSRAM
      }
    }
  #endif
  
  // Initialize ESP32 Serial
  ESP32_SERIAL.begin(SERIAL_BAUD);
  uartParserInit(&g_uartParser, cmdBuffer, CMD_BUFFER_SIZE, kUartFrameIdleTimeoutMs);
  
  // Initialize FastLED
  loadLEDConfig();
  // 32 LEDs are 140 bytes (start + 32 frames + end). APA102 leaves the
  // clock off this call, so FastLED's APA102 default (6 MHz, about 187 µs)
  // still applies. SK9822 passes 12 MHz (about 93 µs), FastLED's SK9822
  // default. A 0.66 deg column at 720 deg/s is about 917 µs, so either
  // shift finishes inside the column. See LedChipset.h.
#if defined(POI_LED_SK9822)
  FastLED.addLeds<LED_TYPE, DATA_PIN, CLOCK_PIN, COLOR_ORDER, DATA_RATE_MHZ(kSk9822SpiMhz)>(leds, NUM_LEDS);
#else
  FastLED.addLeds<LED_TYPE, DATA_PIN, CLOCK_PIN, COLOR_ORDER>(leds, NUM_LEDS);
#endif
  // Default FastLED model is 16/11/15 mA (about 42 mA white). APA102 and
  // SK9822 builds both use 20 mA per channel, 60 mA white, which is 100 mW
  // per channel at 5 V. MAX_BRIGHTNESS stays 199.
  // Dark current stays 5 mW (1 mA). FASTLED_BUDGET_MILLIAMPS is half of
  // LED_MAX_CURRENT_MA because show() only counts the 32 frames it clocks
  // and both strips draw that frame. FastLED also holds back its Teensy
  // baseline (about 100 mA), so the LED share is a little under 3000 mA.
  FastLED.setPowerModel(PowerModelRGB(100, 100, 100, 5));
  FastLED.setMaxPowerInVoltsAndMilliamps(5, FASTLED_BUDGET_MILLIAMPS);
  g_userBrightness = 128;
  FastLED.setBrightness(g_userBrightness);
  FastLED.clear();
  FastLED.show();

  // Missing INA219 is normal on the bench supply. Do not halt.
  if (g_battery.begin()) {
    Serial.println("INA219 at 0x40, 0.1 ohm shunt, 1300 mAh 3S");
  } else {
    Serial.println("INA219 not found at 0x40; battery monitor off");
  }
  loadBatteryConfig();

  // Missing GY-521 keeps the frameDelay column gate. Do not halt.
  if (g_spin.begin()) {
    Serial.print("GY-521 at 0x68, spin axis ");
    Serial.print(g_spin.axisName());
    Serial.println(", ±2000 dps");
  } else {
    Serial.println("GY-521 not found at 0x68; column timing stays fixed");
  }
  loadSpinConfig();

  fireClearHeat(g_fireHeat, NUM_LEDS);
  fireRngSeed(&g_fireRng, (uint32_t)micros() ^ 0xC0FFEE01u);
  g_fireLastStepMs = 0;
  g_fireStarted = false;
  audioSenseInit(&g_audio);
  
  // Initialize storage
  initStorage();
  
  // Initialize SD card (if enabled)
  #ifdef SD_SUPPORT
    initSDCard();
  #endif
  
  // Startup animation, then the SD shuffle or the color-fade fallback.
  startupAnimation();
  startDefaultShow();
  
  Serial.println("Teensy 4.1 Nebula Poi Ready!");
  Serial.println("Commands: IMAGE, PATTERN, SEQUENCE, LIVE, STATUS");
  #ifdef SD_SUPPORT
    Serial.println("SD Card support: ENABLED");
  #else
    Serial.println("SD Card support: DISABLED");
  #endif
}

void fillPatternActiveFlags(uint8_t* active) {
  for (uint8_t i = 0; i < MAX_PATTERNS; i++) {
    active[i] = patterns[i].active ? 1 : 0;
  }
}

uint8_t patternDisplayIndex() {
  if (!patternAutoCycleRequested(currentMode, currentIndex)) return currentIndex;
  return g_autoCycleSlot;
}

// The pattern actually on the strip: a bank generated entry renders
// from g_bankPattern (by type), everything else from its slot.
Pattern* effectivePattern() {
  if (currentMode != 2) return nullptr;
  if (g_defaultShowActive && g_defaultShowColorFade) {
    return &g_defaultFadePattern;
  }
  if (g_bankActive && g_bankEntryKind == kBankEntryGenerated) {
    return &g_bankPattern;
  }
  const uint8_t playIndex = patternDisplayIndex();
  if (playIndex >= MAX_PATTERNS || !patterns[playIndex].active) return nullptr;
  return &patterns[playIndex];
}

void clearBankEntry() {
  g_bankActive = false;
  g_bankPaused = false;
  g_bankPattern.active = false;
}

void stopDefaultShow() {
  g_defaultShowActive = false;
  g_defaultShowColorFade = false;
}

void beginDefaultColorFade() {
  g_defaultShowActive = true;
  g_defaultShowColorFade = true;
  g_defaultShowIndex = -1;
  g_displayFromSdPlay = false;
  currentMode = 2;
  currentIndex = kColorFadePatternType;
  colorFadeBegin(&g_colorFade, millis(), (uint32_t)micros() ^ 0xA5A5u);
  Serial.println("Default show: color fade (no SD images)");
}

void showDefaultCatalogIndex(int index) {
  if (index < 0 || index >= g_imageCatalogCount) {
    beginDefaultColorFade();
    return;
  }
  g_defaultShowActive = true;
  g_defaultShowColorFade = false;
  g_defaultShowIndex = index;
  currentMode = 1;
  currentIndex = (uint8_t)(kFirstUserImageSlot + index);
  currentColumn = 0;
  if (!showImageId(g_imageCatalog[index])) {
    Serial.print("Default show: failed to load ");
    Serial.println(g_imageCatalog[index]);
  }
  g_defaultShowDeadlineMs = millis() + kDefaultShowHoldMs;
  const int preload = defaultShowPreloadIndex(index, g_imageCatalogCount,
                                              (uint32_t)micros() ^ (uint32_t)millis());
  if (preload >= 0 && preload != index) {
    startImagePreload(g_imageCatalog[preload]);
  }
  Serial.print("Default show: ");
  Serial.print(g_imageCatalog[index]);
  Serial.println(" for 30 s");
}

void startDefaultShow() {
  clearBankEntry();
  sequencePlaying = false;
  refreshImageCatalog();
  if (g_imageCatalogCount == 0) {
    beginDefaultColorFade();
    return;
  }
  const int first = defaultShowNextIndex(-1, g_imageCatalogCount,
                                         (uint32_t)micros() ^ (uint32_t)millis());
  showDefaultCatalogIndex(first);
}

void serviceDefaultShow() {
  if (!g_defaultShowActive) return;
  if (g_defaultShowColorFade) {
    // A missing card stays on the fade. Recheck the catalog about
    // once a second so a card inserted later can start the shuffle
    // without scanning SD on every display loop.
    if ((int32_t)(millis() - g_defaultShowCatalogMs) >= 1000) {
      g_defaultShowCatalogMs = millis();
      refreshImageCatalog();
    }
    if (g_imageCatalogCount > 0) {
      const int first = defaultShowNextIndex(-1, g_imageCatalogCount,
                                             (uint32_t)micros() ^ (uint32_t)millis());
      showDefaultCatalogIndex(first);
    }
    return;
  }
  if ((int32_t)(millis() - g_defaultShowDeadlineMs) < 0) return;
  refreshImageCatalog();
  if (g_imageCatalogCount == 0) {
    beginDefaultColorFade();
    return;
  }
  // The catalog is sorted, so an insert or delete can move the picture
  // that is showing. Find it again by stem before the next random pick.
  int current = imageCatalogFind(g_imageCatalog, g_imageCatalogCount, g_sdPlayId);
  g_defaultShowIndex = current;
  const int next = defaultShowNextIndex(current, g_imageCatalogCount,
                                        (uint32_t)micros() ^ (uint32_t)millis());
  showDefaultCatalogIndex(next);
}

uint32_t patternAutoCycleNowMs() {
  return syncClockNowMs(millis(), syncTimeOffset);
}

void startPatternAutoCycle() {
  uint8_t active[MAX_PATTERNS];
  fillPatternActiveFlags(active);
  g_autoCycleSlot = patternAutoCycleSlotAtTime(
      active, MAX_PATTERNS, patternAutoCycleNowMs(), kPatternAutoCycleDwellMs);
}

void servicePatternAutoCycle() {
  if (!patternAutoCycleRequested(currentMode, currentIndex)) return;
  uint8_t active[MAX_PATTERNS];
  fillPatternActiveFlags(active);
  g_autoCycleSlot = patternAutoCycleSlotAtTime(
      active, MAX_PATTERNS, patternAutoCycleNowMs(), kPatternAutoCycleDwellMs);
}

void loop() {
  // Process serial commands from ESP32
  processSerialCommands();
  g_selfTest.pollUsb();

  // One INA219 register per call, about once a second. Skipped work is a
  // couple of microseconds. A missing chip retries every 5 s.
  g_battery.poll(millis());
  // The self-test ticks before the cutoff return so a latched pack can
  // still finish the report. The runner never drives BUCK_EN_PIN.
  if (g_selfTest.running()) {
    g_selfTest.tick(millis());
  }
  if (g_battery.cutoffLatched()) {
    holdBuckCutoff();
    return;
  }
  if (g_selfTest.running()) {
    g_spin.poll(millis(), g_battery.i2cBusy());
    return;
  }
  applyBatteryBrightness();

  // Critical pack: 120 ms dark every 2 s. The cutoff path above is the shutdown.
  if (batteryBlinkDark()) {
    FastLED.clear();
    FastLED.show();
    g_spin.poll(millis(), g_battery.i2cBusy());
    return;
  }

  servicePatternAutoCycle();
  serviceImagePreload();
  serviceDefaultShow();

  // One MAX9814 sample about every 2 ms, independent of the display gate.
  // A missing mic stays at level 0 after the noise floor and quiet-window
  // checks, so fire falls back to gyro and pattern speed.
  {
    const uint32_t nowMs = millis();
    if (audioSenseSampleDue(nowMs, g_audio.lastSampleMs, g_audio.haveSample)) {
      audioSensePush(&g_audio, (uint16_t)analogRead(AUDIO_PIN), nowMs);
    }
    Pattern* showing = effectivePattern();
    const bool showingFire = showing != nullptr && showing->active &&
                             showing->type == 4;
    if (!showingFire) g_audio.beat = false;
  }

  // Retro Strobe (pattern 18) needs >1500 Hz FastLED.show() rate.
  // Bypass the normal frameDelay gate and use microsecond-precision timing.
  // The gyro stays off this path so an I2C read cannot stretch a 300 µs phase.
  // Auto-cycle uses the slot currently on the strip, not the 0xFF index.
  {
    Pattern* showing = effectivePattern();
    if (showing != nullptr && showing->active &&
        showing->type == RETRO_STROBE_PATTERN_TYPE) {
      displayRetroStrobe();
      return;
    }
  }

  // Image columns follow the gyro when columnPeriodUs() is non-zero.
  // Every other mode, a missing chip, sync off, or a rate under the
  // minimum keeps the frameDelay millisecond gate above.
  serviceDisplay();
  g_spin.poll(millis(), g_battery.i2cBusy());
}

void serviceImagePreload();
void startImagePreload(const char* id);
bool loadImageIdInto(const char* id, POVImage& dest);
bool showImageId(const char* id);
bool showImageSlot(uint8_t slot);
void refreshImageCatalog();
bool persistImageToSd(const char* id, const POVImage& img);
bool persistPlayImageToSd(const char* id);
void installStarterImages();
void recoverBankFile();

void initStorage() {
  // Clear all storage
  for (int i = 0; i < MAX_IMAGES; i++) {
    images[i].active = false;
    images[i].width = 0;
    images[i].height = 0;
  }
  g_sdPlay.active = false;
  g_sdPlay.width = 0;
  g_sdPlay.height = 0;
  g_sdPreload.active = false;
  g_sdPreload.width = 0;
  g_sdPreload.height = 0;
  g_displayFromSdPlay = false;
  g_sdPlayId[0] = '\0';
  g_sdPreloadId[0] = '\0';
  g_imageCatalogCount = 0;
  
  for (int i = 0; i < MAX_PATTERNS; i++) {
    patterns[i].active = false;
    patterns[i].type = 0;
    patterns[i].speed = 50;
  }
  
  for (int i = 0; i < MAX_SEQUENCES; i++) {
    sequences[i].active = false;
    sequences[i].count = 0;
    sequences[i].loop = false;
  }
  
  // Initialize with default patterns
  patterns[0].active = true;
  patterns[0].type = 0;  // Rainbow
  patterns[0].color1 = CRGB::Red;
  patterns[0].color2 = CRGB::Blue;
  patterns[0].speed = 50;
  
  patterns[1].active = true;
  patterns[1].type = 4;  // Fire
  patterns[1].color1 = CRGB::OrangeRed;
  patterns[1].color2 = CRGB::Yellow;
  patterns[1].speed = 120;
  
  patterns[2].active = true;
  patterns[2].type = 5;  // Comet
  patterns[2].color1 = CRGB::Cyan;
  patterns[2].color2 = CRGB::Blue;
  patterns[2].speed = 80;
  
  patterns[3].active = true;
  patterns[3].type = 6;  // Breathing
  patterns[3].color1 = CRGB::Purple;
  patterns[3].color2 = CRGB::Black;
  patterns[3].speed = 60;
  
  patterns[4].active = true;
  patterns[4].type = 10;  // Plasma
  patterns[4].color1 = CRGB::Green;
  patterns[4].color2 = CRGB::Magenta;
  patterns[4].speed = 40;

  patterns[5].active = true;
  patterns[5].type = 16;  // Split Spin
  patterns[5].color1 = CRGB::Blue;
  patterns[5].color2 = CRGB::Red;
  patterns[5].speed = 70;

  patterns[6].active = true;
  patterns[6].type = 17;  // Theater Chase
  patterns[6].color1 = CRGB::White;
  patterns[6].color2 = CRGB::Black;
  patterns[6].speed = 90;

  patterns[19].active = true;
  patterns[19].type = kColorFadePatternType;  // Color fade
  patterns[19].color1 = CRGB::White;
  patterns[19].color2 = CRGB::Black;
  patterns[19].speed = 50;
  
  // Initialize with default demo images
  createDemoImages();
  
  // Initialize with default demo sequence
  createDemoSequence();
}

// Create default POV images
// These are real display-ready images sized for g_displayLeds LEDs.
// Each image is wider than tall (typical for POV), so when the poi
// spins it traces a detailed ring of light.
void createDemoImages() {
  const int W0 = 64;   // smiley width
  const int W1 = 100;  // rainbow width
  const int W2 = 64;   // heart width
  const int W3 = 80;   // starburst width
  const int W4 = 100;  // nebula spiral width
  const int H  = IMAGE_HEIGHT;  // 32

  // ── Image 0: Smiley Face (64×32) ──────────────────────────
  images[0].active = true;
  images[0].width  = W0;
  images[0].height = H;
  for (int x = 0; x < W0; x++)
    for (int y = 0; y < H; y++)
      images[0].pixels[x][y] = CRGB::Black;

  float cx0 = W0 / 2.0;
  float cy0 = H / 2.0;
  float r0  = min(W0, H) / 2.0 - 1.0;
  for (int x = 0; x < W0; x++) {
    for (int y = 0; y < H; y++) {
      float dx = x - cx0;
      float dy = y - cy0;
      float d  = sqrt(dx * dx + dy * dy);
      // Filled yellow circle
      if (d <= r0) {
        images[0].pixels[x][y] = CRGB(255, 200, 0);  // warm yellow
      }
      // Dark outline
      if (d > r0 - 1.2 && d <= r0) {
        images[0].pixels[x][y] = CRGB(180, 140, 0);
      }
    }
  }
  // Eyes (dark circles)
  float eyeR = 2.5;
  float leyX = cx0 - 7, leyY = cy0 - 4;
  float reyX = cx0 + 7, reyY = cy0 - 4;
  for (int x = 0; x < W0; x++) {
    for (int y = 0; y < H; y++) {
      float dl = sqrt((x - leyX) * (x - leyX) + (y - leyY) * (y - leyY));
      float dr = sqrt((x - reyX) * (x - reyX) + (y - reyY) * (y - reyY));
      if (dl <= eyeR || dr <= eyeR)
        images[0].pixels[x][y] = CRGB(60, 40, 0);
    }
  }
  // Smile arc
  for (int x = (int)(cx0 - 9); x <= (int)(cx0 + 9); x++) {
    if (x < 0 || x >= W0) continue;
    float t = (x - cx0) / 9.0;
    int y = (int)(cy0 + 4 + 4.0 * t * t);
    for (int dy = 0; dy <= 1; dy++) {
      if (y + dy >= 0 && y + dy < H)
        images[0].pixels[x][y + dy] = CRGB(60, 40, 0);
    }
  }
  Serial.println("Default image 0: Smiley Face (64x32)");

  // ── Image 1: Full Rainbow Spectrum (100×32) ──────────────
  images[1].active = true;
  images[1].width  = W1;
  images[1].height = H;
  for (int x = 0; x < W1; x++) {
    uint8_t hue = (uint8_t)(x * 255L / W1);
    for (int y = 0; y < H; y++) {
      // Smooth vertical brightness fade: full at centre, dimmer at edges
      uint8_t val = 255 - abs(y - (int)(H / 2.0)) * 8;
      if (val < 80) val = 80;
      images[1].pixels[x][y] = CHSV(hue, 240, val);
    }
  }
  Serial.println("Default image 1: Rainbow Spectrum (100x32)");

  // ── Image 2: Heart (64×32) ───────────────────────────────
  images[2].active = true;
  images[2].width  = W2;
  images[2].height = H;
  for (int x = 0; x < W2; x++)
    for (int y = 0; y < H; y++)
      images[2].pixels[x][y] = CRGB::Black;

  float cxH = W2 / 2.0;
  float cyH = H / 2.0;
  for (int x = 0; x < W2; x++) {
    for (int y = 0; y < H; y++) {
      // Parametric heart: map pixel to normalised coordinates
      float nx = (x - cxH) / 14.0;
      // Negate y and shift the centre. The heart is drawn straight into
      // the display buffer. displayImage() does not flip this bitmap.
      float ny = -(y - cyH + 2) / 14.0;
      float eq = (nx * nx + ny * ny - 1.0);
      eq = eq * eq * eq - nx * nx * ny * ny * ny;
      if (eq <= 0.0) {
        // Distance from centre for gradient
        float d = sqrt(nx * nx + ny * ny);
        uint8_t r = 255;
        uint8_t g = (uint8_t)max(0.0, 40.0 - d * 40.0);
        uint8_t b = (uint8_t)max(0.0, 60.0 - d * 50.0);
        images[2].pixels[x][y] = CRGB(r, g, b);
      }
    }
  }
  Serial.println("Default image 2: Heart (64x32)");

  // Bitmap art only. atan2 is inside the picture, not a polar map of the
  // strip around LED 0. Display still tiles this bitmap. See AGENTS.md.
  // ── Image 3: Starburst (80×32) ──────────────────────────
  images[3].active = true;
  images[3].width  = W3;
  images[3].height = H;
  float cx3 = W3 / 2.0;
  float cy3 = H / 2.0;
  for (int x = 0; x < W3; x++) {
    for (int y = 0; y < H; y++) {
      float dx = x - cx3;
      float dy = y - cy3;
      float angle = atan2(dy, dx);
      float dist  = sqrt(dx * dx + dy * dy);
      // 8 rays modulated by angle
      float ray = (sin(angle * 8.0) + 1.0) * 0.5;
      float brightness = ray * max(0.0, 1.0 - dist / 18.0);
      uint8_t hue = (uint8_t)((angle / 6.2832 + 0.5) * 255);
      uint8_t val = (uint8_t)(brightness * 255);
      images[3].pixels[x][y] = CHSV(hue, 200, val);
    }
  }
  Serial.println("Default image 3: Starburst (80x32)");

  // ── Image 4: Nebula Spiral (100×32) ─────────────────────
  images[4].active = true;
  images[4].width  = W4;
  images[4].height = H;
  float cx4 = W4 / 2.0;
  float cy4 = H / 2.0;
  for (int x = 0; x < W4; x++) {
    for (int y = 0; y < H; y++) {
      float dx = x - cx4;
      float dy = y - cy4;
      float angle = atan2(dy, dx);
      float dist  = sqrt(dx * dx + dy * dy);
      // Spiral arms
      float spiral = sin(angle * 3.0 - dist * 0.4);
      float glow   = max(0.0, 1.0 - dist / 20.0);
      float v = (spiral * 0.5 + 0.5) * glow;
      uint8_t hue = (uint8_t)(180 + angle * 20 + dist * 3);
      uint8_t sat = 180 + (uint8_t)(glow * 75);
      uint8_t val = (uint8_t)(v * 255);
      images[4].pixels[x][y] = CHSV(hue, sat, val);
    }
  }
  Serial.println("Default image 4: Nebula Spiral (100x32)");
}

// Create demo sequence
void createDemoSequence() {
  // Sequence 0: Cycle through all default images and patterns
  sequences[0].active = true;
  sequences[0].count = 7;
  sequences[0].loop = true;
  
  // Item 0: Smiley face image for 3 seconds
  sequences[0].items[0] = 0;  // Image 0
  sequences[0].durations[0] = 3000;
  
  // Item 1: Rainbow pattern for 2 seconds (bit 7 set = pattern)
  sequences[0].items[1] = 0x80 | 0;  // Pattern 0 (rainbow)
  sequences[0].durations[1] = 2000;
  
  // Item 2: Heart image for 3 seconds
  sequences[0].items[2] = 2;  // Image 2
  sequences[0].durations[2] = 3000;
  
  // Item 3: Fire pattern for 2 seconds (bit 7 set = pattern)
  sequences[0].items[3] = 0x80 | 1;  // Pattern 1 (fire)
  sequences[0].durations[3] = 2000;
  
  // Item 4: Starburst image for 3 seconds
  sequences[0].items[4] = 3;  // Image 3
  sequences[0].durations[4] = 3000;
  
  // Item 5: Rainbow spectrum image for 3 seconds
  sequences[0].items[5] = 1;  // Image 1
  sequences[0].durations[5] = 3000;
  
  // Item 6: Nebula spiral image for 3 seconds
  sequences[0].items[6] = 4;  // Image 4
  sequences[0].durations[6] = 3000;
  
  Serial.println("Default sequence created: Image/Pattern cycle");
}

void startupAnimation() {
  // Rainbow sweep startup animation (only active display LEDs)
  for (int hue = 0; hue < 256; hue += 4) {
    for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
      leds[i] = CHSV(hue + ((i - g_displayLedStart) * 8), 255, 255);
    }
    FastLED.show();
    delay(10);
  }
  FastLED.clear();
  FastLED.show();
}

void processSerialCommands() {
  const uint32_t now = millis();
  if (uartParserIdle(&g_uartParser, now) == kUartParseTimeout) {
    Serial.println("WARNING: UART frame timed out, waiting for 0xFF");
    cmdBufferIndex = 0;
  }

  while (ESP32_SERIAL.available()) {
    const uint8_t byte = ESP32_SERIAL.read();
    const UartParseEvent event = uartParserFeed(&g_uartParser, byte, millis());
    cmdBufferIndex = g_uartParser.filled;

    if (event == kUartParseTooBig) {
      Serial.println("WARNING: Command frame exceeds buffer, resyncing");
      cmdBufferIndex = g_uartParser.filled;
      continue;
    }
    if (event == kUartParseResync) {
      Serial.println("WARNING: UART frame trailer mismatch, resyncing");
      cmdBufferIndex = g_uartParser.filled;
      continue;
    }
    if (event != kUartParseReady) continue;

    // receiveImage() still reads cmdBufferIndex as the byte count.
    cmdBufferIndex = g_uartParser.filled;
    parseCommand();
    uartParserReset(&g_uartParser);
    cmdBufferIndex = 0;
  }
}

// UART 0x18 bank entry / transport. Payload layout and validation
// live in BankPlaylist.h. The ESP32 owns the entry clock; this
// switches the display to the cued entry. Image entries load the
// named SD file. A matching preload swaps in without a second read.
bool handleBankCommand(const uint8_t* payload, uint16_t dataLen) {
  if (!bankEntryPayloadValid(payload, dataLen)) return false;
  const uint8_t sub = payload[0];
  if (sub == kBankCmdPause) {
    if (!g_bankActive) return false;
    g_bankPaused = true;
    return true;
  }
  if (sub == kBankCmdResume) {
    if (!g_bankActive) return false;
    g_bankPaused = false;
    return true;
  }
  if (sub == kBankCmdStop) {
    clearBankEntry();
    sequencePlaying = false;
    startDefaultShow();
    return true;
  }
  if (sub == kBankCmdPreload) {
    const uint8_t idLen = payload[1];
    char id[kImageIdMaxLen + 1];
    memcpy(id, payload + 2, idLen);
    id[idLen] = '\0';
    if (strcmp(id, g_sdPlayId) == 0 && g_sdPlay.active) return true;
    if (strcmp(id, g_sdPreloadId) == 0 && g_sdPreload.active) return true;
    if (!loadImageIdInto(id, g_sdPreload)) return false;
    strncpy(g_sdPreloadId, id, kImageIdMaxLen);
    g_sdPreloadId[kImageIdMaxLen] = '\0';
    return true;
  }
  // Entry cue (also solo quick-access: index 0, count 1).
  stopDefaultShow();
  g_bankActive = true;
  g_bankPaused = false;
  g_bankEntryKind = payload[1];
  g_bankEntryRef = payload[8];
  g_bankEntryIndex = payload[2];
  g_bankEntryCount = payload[3];
  g_bankEntryDurationMs = ((uint32_t)payload[4] << 24) |
                          ((uint32_t)payload[5] << 16) |
                          ((uint32_t)payload[6] << 8) | payload[7];
  sequencePlaying = false;
  g_autoCycleSlot = kPatternAutoCycleNone;
  g_bankImageId[0] = '\0';
  if (g_bankEntryKind == kBankEntryBlackout) {
    currentMode = 0;
    currentIndex = 0;
    g_bankPattern.active = false;
    g_displayFromSdPlay = false;
    FastLED.clear();
  } else if (g_bankEntryKind == kBankEntryImage) {
    const uint8_t idLen = payload[9];
    memcpy(g_bankImageId, payload + 10, idLen);
    g_bankImageId[idLen] = '\0';
    currentMode = 1;
    currentIndex = 0;
    currentColumn = 0;
    g_bankPattern.active = false;
    if (!showImageId(g_bankImageId)) {
      Serial.print("Bank image missing: ");
      Serial.println(g_bankImageId);
    }
  } else {
    // Generated by type, with the same defaults the web UI used for
    // Fire (orange/yellow, speed 120). No user pattern slot is touched.
    currentMode = 2;
    currentIndex = g_bankEntryRef;
    g_displayFromSdPlay = false;
    g_bankPattern.type = g_bankEntryRef;
    g_bankPattern.active = true;
    g_bankPattern.speed = 50;
    g_bankPattern.color1 = CRGB::Red;
    g_bankPattern.color2 = CRGB::Blue;
    if (g_bankEntryRef == kColorFadePatternType) {
      colorFadeBegin(&g_colorFade, millis(), (uint32_t)micros() ^ 0xC0FFEEu);
    } else if (g_bankEntryRef == 4) {  // Fire
      g_bankPattern.color1 = CRGB::OrangeRed;
      g_bankPattern.color2 = CRGB::Yellow;
      g_bankPattern.speed = 120;
    } else if (g_bankEntryRef == 11) {  // VU meter
      g_bankPattern.color1 = CRGB::Green;
      g_bankPattern.color2 = CRGB::Red;
    } else if (g_bankEntryRef == 15) {  // Audio sparkle
      g_bankPattern.color1 = CRGB::White;
      g_bankPattern.color2 = CRGB::Blue;
    }
  }
  Serial.printf("Bank entry %u/%u kind=%u ref=%u dur=%lu\n",
                (unsigned)(g_bankEntryIndex + 1), (unsigned)g_bankEntryCount,
                (unsigned)g_bankEntryKind, (unsigned)g_bankEntryRef,
                (unsigned long)g_bankEntryDurationMs);
  return true;
}

void parseCommand() {
  if (cmdBuffer[0] != 0xFF) return;
  
  uint8_t cmd = cmdBuffer[1];
  
  // Note: dataLen interpretation depends on command type
  // For image command (0x02), bytes 2-3 are 16-bit length
  // For other commands, byte 2 is 8-bit length
  uint16_t dataLen = cmdBuffer[2];  // Used for simple commands
  
  switch (cmd) {
    case 0x01:  // Set mode
      if (dataLen >= 2) {
        uint8_t newMode = cmdBuffer[3];
        uint8_t newIndex = cmdBuffer[4];
        const bool restartAutoCycle = patternAutoCycleShouldRestart(
            currentMode, currentIndex, newMode, newIndex);
        
        // Reset sequence state when changing modes
        if (newMode != currentMode || newIndex != currentIndex) {
          sequencePlaying = false;
          currentSequenceItem = 0;
          sequenceStartTime = 0;
        }
        
        // A plain mode command takes the display over from any bank
        // entry the ESP32 clock was cueing.
        clearBankEntry();
        stopDefaultShow();
        currentMode = newMode;
        currentIndex = newIndex;
        if (newMode == 1) {
          showImageSlot(newIndex);
        } else {
          g_displayFromSdPlay = false;
          if (newMode == 2 && newIndex < MAX_PATTERNS &&
              patterns[newIndex].active &&
              patterns[newIndex].type == kColorFadePatternType) {
            colorFadeBegin(&g_colorFade, millis(), (uint32_t)micros() ^ 0xC0FFEEu);
          }
        }
        if (restartAutoCycle) {
          startPatternAutoCycle();
        } else if (!patternAutoCycleRequested(currentMode, currentIndex)) {
          g_autoCycleSlot = kPatternAutoCycleNone;
        }
        Serial.print("Mode set to: ");
        Serial.println(currentMode);
      }
      sendAck(cmd);
      break;
      
    case 0x02:  // Upload image (uses 16-bit length in bytes 2-3)
      // Store only. A rejected frame or a silent store must not stop
      // the default show or replace the picture already on the strip.
      // A later 0x01 or 0x24 takes the display over when the upload
      // is meant to be shown.
      receiveImage();
      sendAck(cmd);
      break;
      
    case 0x03:  // Upload pattern
      clearBankEntry();
      stopDefaultShow();
      receivePattern();
      sendAck(cmd);
      break;
      
    case 0x04:  // Upload sequence
      clearBankEntry();
      stopDefaultShow();
      receiveSequence();
      sendAck(cmd);
      break;
      
    case 0x05:  // Live frame data
      clearBankEntry();
      stopDefaultShow();
      receiveLiveFrame();
      break;
      
    case 0x06:  // Set brightness
      if (dataLen >= 1) {
        g_userBrightness = clampBrightness(cmdBuffer[3]);
        applyBatteryBrightness();
        Serial.print("Brightness set to: ");
        Serial.println(g_userBrightness);
      }
      sendAck(cmd);
      break;
      
    case 0x07:  // Set frame rate (uint16_t FPS, big-endian)
      if (dataLen >= 2) {
        // Two-byte protocol: FPS as uint16_t big-endian, clamped to 10–1000.
        uint16_t fps = ((uint16_t)cmdBuffer[3] << 8) | cmdBuffer[4];
        fps = clampFrameRateFps((int32_t)fps);
        frameDelay = frameDelayMsFromFps(fps);
        Serial.print("Frame rate set to: ");
        Serial.print(fps);
        Serial.print(" FPS (delay=");
        Serial.print(frameDelay);
        Serial.println("ms)");
      } else if (dataLen == 1) {
        // Legacy 1-byte protocol: raw delay in ms, clamped to 1–100.
        frameDelay = clampLegacyFrameDelayMs(cmdBuffer[3]);
        Serial.print("Frame delay set to: ");
        Serial.println(frameDelay);
      }
      sendAck(cmd);
      break;

    case 0x08:  // Synced millisecond clock (multi-poi phase alignment)
      if (dataLen >= 4) {
        const int32_t receivedMs = ((int32_t)cmdBuffer[3] << 24) |
                                   ((int32_t)cmdBuffer[4] << 16) |
                                   ((int32_t)cmdBuffer[5] << 8) |
                                   (int32_t)cmdBuffer[6];
        // Latch against this Teensy's millis(). Payload 0 clears the offset.
        syncTimeOffset = syncClockLatchOffset(receivedMs, millis());
        Serial.print("Sync clock set to: ");
        Serial.print(receivedMs);
        Serial.print(" ms (offset ");
        Serial.print(syncTimeOffset);
        Serial.println(" ms)");
      }
      sendAck(cmd);
      break;

    case 0x09:  // Set LED config: [numLeds:1][sacrificialLeds:1]
      if (dataLen >= 2) {
        uint8_t newN = cmdBuffer[3];
        uint8_t newS = cmdBuffer[4];
        if (newN >= 2 && newN <= NUM_LEDS && newS < newN) {
          g_displayLedStart = newS;
          g_displayLeds     = newN - newS;
          g_cometPos = g_displayLedStart;
          g_wipePos  = g_displayLedStart;
          saveLEDConfig(newN, newS);
          FastLED.clear();
          FastLED.show();
          Serial.printf("LED config applied: %u display LEDs starting at LED %u\n",
                        g_displayLeds, g_displayLedStart);
        } else {
          Serial.println("LED config rejected: values out of range");
        }
      }
      sendAck(cmd);
      break;

    case 0x0A:  // Get LED config → [0xFF][0xBD][numLeds][sacrificialLeds][displayLeds][0xFE]
      {
        uint8_t numLeds = (uint8_t)(g_displayLedStart + g_displayLeds);
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xBD);
        ESP32_SERIAL.write(numLeds);
        ESP32_SERIAL.write(g_displayLedStart);  // = sacrificialLeds
        ESP32_SERIAL.write(g_displayLeds);
        ESP32_SERIAL.write(0xFE);
      }
      break;

    case 0x0B:  // Set next image upload slot: [slotIndex:1]
      // Sequence slots still exist. The next 0x02 also writes the SD
      // file named by 0x0C, or a generated stem when 0x0C was omitted.
      if (dataLen >= 1) {
        uint8_t reqSlot = cmdBuffer[3];
        if (reqSlot < MAX_IMAGES) {
          g_nextImageSlot = reqSlot;
          Serial.printf("Next image upload slot set to: %u\n", g_nextImageSlot);
        } else {
          Serial.println("Set slot rejected: index out of range");
        }
      }
      sendAck(cmd);
      break;

    case 0x0C:  // Set next image upload id: [idLen][id]
      if (dataLen >= 1) {
        const uint8_t idLen = cmdBuffer[3];
        if (idLen > 0 && dataLen == (uint16_t)(1u + idLen) &&
            imageIdIsValid((const char*)&cmdBuffer[4], idLen)) {
          memcpy(g_nextImageId, &cmdBuffer[4], idLen);
          g_nextImageId[idLen] = '\0';
        } else {
          g_nextImageId[0] = '\0';
          Serial.println("Set image id rejected");
        }
      }
      sendAck(cmd);
      break;

    case 0x10:  // Status request
      sendStatus();
      break;

    case 0x11:  // Battery report
      sendBatteryReport();
      break;

    case 0x12:  // Battery limits
      sendBatteryConfig();
      break;

    case 0x13:  // Set battery limits: warn, critical, cutoff (centivolts BE), enabled, mAh BE
      if (dataLen >= 9) {
        const float warn = (((uint16_t)cmdBuffer[3] << 8) | cmdBuffer[4]) / 100.0f;
        const float critical = (((uint16_t)cmdBuffer[5] << 8) | cmdBuffer[6]) / 100.0f;
        const float cutoff = (((uint16_t)cmdBuffer[7] << 8) | cmdBuffer[8]) / 100.0f;
        const bool enabled = cmdBuffer[9] != 0;
        const float capacity = ((uint16_t)cmdBuffer[10] << 8) | cmdBuffer[11];
        if (g_battery.setLimits(warn, critical, cutoff, enabled, capacity)) {
          saveBatteryConfig();
          sendAck(cmd);
        } else {
          Serial.println("Battery limits rejected");
          ESP32_SERIAL.write(0xFF);
          ESP32_SERIAL.write(0xAB);
          ESP32_SERIAL.write(cmd);
          ESP32_SERIAL.write(0xFE);
        }
      } else {
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xAB);
        ESP32_SERIAL.write(cmd);
        ESP32_SERIAL.write(0xFE);
      }
      break;

    case 0x14:  // Spin report
      sendSpinReport();
      break;

    case 0x15:  // Spin settings
      sendSpinConfig();
      break;

    case 0x17:  // Bring-up self-test. Payload is one token byte. No 0xAA ack.
      g_selfTest.start(dataLen >= 1 ? cmdBuffer[3] : 0, true);
      break;

    case 0x18:  // Bank playlist entry / transport (BankPlaylist.h)
      if (handleBankCommand(&cmdBuffer[3], dataLen)) {
        sendAck(cmd);
      } else {
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xAB);
        ESP32_SERIAL.write(cmd);
        ESP32_SERIAL.write(0xFE);
      }
      break;

    case 0x25:  // Paired storage file access
      #ifdef SD_SUPPORT
      handleStoreFileCommand(&cmdBuffer[3], dataLen);
      #else
      ESP32_SERIAL.write(0xFF);
      ESP32_SERIAL.write(0xAB);
      ESP32_SERIAL.write(cmd);
      ESP32_SERIAL.write(0xFE);
      #endif
      break;

    case 0x19:  // Bank file on SD (BankFile.h)
      #ifdef SD_SUPPORT
      handleBankFileCommand(&cmdBuffer[3], dataLen);
      #else
      ESP32_SERIAL.write(0xFF);
      ESP32_SERIAL.write(0xAB);
      ESP32_SERIAL.write(cmd);
      ESP32_SERIAL.write(0xFE);
      #endif
      break;

    case 0x16:  // Set spin settings: enabled, auto, radius, centideg BE, min rate BE
      if (dataLen >= 7) {
        const bool enabled = cmdBuffer[3] != 0;
        const bool autoPitch = cmdBuffer[4] != 0;
        const uint8_t radius = cmdBuffer[5];
        const uint16_t centi = ((uint16_t)cmdBuffer[6] << 8) | cmdBuffer[7];
        const uint16_t minRate = ((uint16_t)cmdBuffer[8] << 8) | cmdBuffer[9];
        if (g_spin.setConfig(enabled, autoPitch, radius, centi, minRate)) {
          saveSpinConfig();
          sendAck(cmd);
        } else {
          Serial.println("Spin settings rejected");
          ESP32_SERIAL.write(0xFF);
          ESP32_SERIAL.write(0xAB);
          ESP32_SERIAL.write(cmd);
          ESP32_SERIAL.write(0xFE);
        }
      } else {
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xAB);
        ESP32_SERIAL.write(cmd);
        ESP32_SERIAL.write(0xFE);
      }
      break;
      
    #ifdef SD_SUPPORT
    case 0x20:  // Save image to SD
      saveImageToSD();
      break;
      
    case 0x21:  // List SD images
      listSDImages();
      break;
      
    case 0x22:  // Delete image from SD
      deleteSDImage();
      break;
      
    case 0x23:  // SD card info
      sendSDInfo();
      break;
      
    case 0x24:  // Load image from SD
      loadImageFromSD();
      break;
      
    case 0x30:  // Pattern preset commands (save/load/list/delete)
      handlePatternSDCommand();
      break;
    #endif
      
    default:
      Serial.println("Unknown command");
      break;
  }
}

bool receiveImage() {
  // Parse image header from command buffer
  // Protocol: 0xFF 0x02 dataLen_high dataLen_low width_low width_high height_low height_high [RGB data...] 0xFE
  // Updated to support 16-bit width/height values
  uint16_t dataLen = (cmdBuffer[2] << 8) | cmdBuffer[3];
  uint16_t srcWidth = cmdBuffer[4] | (cmdBuffer[5] << 8);   // 16-bit width
  uint16_t srcHeight = cmdBuffer[6] | (cmdBuffer[7] << 8);  // 16-bit height
  
  // Use g_nextImageSlot (set by command 0x0B) then reset to 0 for the next upload.
  // This allows the ESP32 to direct images into specific slots for multi-image sequences.
  uint8_t imgIndex = g_nextImageSlot;
  g_nextImageSlot = 0;  // Reset so a forgotten 0x0B defaults back to slot 0
  
  // Header is 8 bytes, then RGB, then the trailer. Max stored image is 400*32*3.
  uint32_t expectedBytes = 8 + ((uint32_t)srcWidth * (uint32_t)srcHeight * 3) + 1;
  
  if (imgIndex >= MAX_IMAGES) {
    Serial.println("Error: Invalid image index");
    return false;
  }
  
  if (cmdBufferIndex < expectedBytes) {
    Serial.print("Warning: Incomplete image data. Expected ");
    Serial.print(expectedBytes);
    Serial.print(", got ");
    Serial.println(cmdBufferIndex);
    // Continue anyway with what we have
  }
  
  Serial.print("Receiving image, source size: ");
  Serial.print(srcWidth);
  Serial.print("x");
  Serial.print(srcHeight);
  Serial.print(" (buffer has ");
  Serial.print(cmdBufferIndex);
  Serial.println(" bytes)");

  // The array is [IMAGE_MAX_WIDTH][IMAGE_HEIGHT]. The ESP32 scales uploads
  // to at most 400×32 and writes row 0 as the bottom of the picture
  // (scalePovImageRow). This function stores that order. A second flip
  // here would turn every web upload upside down. A frame that is still
  // too tall or too wide is dropped so the write cannot walk into the
  // next column.
  if (srcWidth == 0 || srcHeight == 0 ||
      srcWidth > IMAGE_MAX_WIDTH || srcHeight > IMAGE_HEIGHT) {
    Serial.print("Image rejected: ");
    Serial.print(srcWidth);
    Serial.print("x");
    Serial.print(srcHeight);
    Serial.print(" does not fit ");
    Serial.print(IMAGE_MAX_WIDTH);
    Serial.print("x");
    Serial.println(IMAGE_HEIGHT);
    return false;
  }

  Serial.print("Storing image at: ");
  Serial.print(srcWidth);
  Serial.print("x");
  Serial.println(srcHeight);

  // Demo slots 0-4 stay in images[]. A user upload lands in the preload
  // buffer and, when the card is present, on SD as native .pov. The
  // picture already on the strip stays in g_sdPlay until a show command.
  if (imgIndex >= kDemoImageSlotCount) cancelImagePreload();
  POVImage& dest = (imgIndex < kDemoImageSlotCount) ? images[imgIndex] : g_sdPreload;
  dest.width = srcWidth;
  dest.height = srcHeight;
  dest.active = true;

  // Read pixel data directly
  uint32_t pixelCount = (uint32_t)srcWidth * srcHeight;
  for (uint32_t i = 0; i < pixelCount; i++) {
    uint32_t bufferPos = 8 + i * 3;  // 8-byte header
    uint16_t x = i % srcWidth;
    uint16_t y = i / srcWidth;
    if (x >= IMAGE_MAX_WIDTH || y >= IMAGE_HEIGHT) continue;
    // Ensure we have all 3 bytes for this pixel
    if (bufferPos + 2 < (uint32_t)(cmdBufferIndex - 1)) { // -1 for end marker
      dest.pixels[x][y] = CRGB(
        cmdBuffer[bufferPos],
        cmdBuffer[bufferPos + 1],
        cmdBuffer[bufferPos + 2]
      );
    } else {
      dest.pixels[x][y] = CRGB::Black;
    }
  }

  char saveId[kImageIdMaxLen + 1];
  saveId[0] = '\0';
  if (g_nextImageId[0] != '\0') {
    strncpy(saveId, g_nextImageId, kImageIdMaxLen);
    saveId[kImageIdMaxLen] = '\0';
  } else if (imgIndex >= kDemoImageSlotCount) {
    snprintf(saveId, sizeof(saveId), "slot%u", (unsigned)imgIndex);
  }
  g_nextImageId[0] = '\0';

  if (imgIndex >= kDemoImageSlotCount) {
    strncpy(g_sdPreloadId, saveId[0] ? saveId : "upload", kImageIdMaxLen);
    g_sdPreloadId[kImageIdMaxLen] = '\0';
  }

  #ifdef SD_SUPPORT
  if (sdInitialized && saveId[0] != '\0') {
    persistImageToSd(saveId, dest);
    refreshImageCatalog();
  } else if (!sdInitialized) {
    Serial.println("SD card missing; upload kept in RAM only");
  }
  #endif

  // If this stem is already on the strip, refresh those pixels. A
  // different stem stays off the display until 0x01 or 0x24.
  if (imgIndex >= kDemoImageSlotCount && g_displayFromSdPlay &&
      saveId[0] != '\0' && strcmp(g_sdPlayId, saveId) == 0) {
    memcpy(&g_sdPlay, &dest, sizeof(POVImage));
  }
  
  Serial.println("Image received and processed successfully");
  return true;
}

void receivePattern() {
  uint8_t patIndex = cmdBuffer[3];
  
  if (patIndex >= MAX_PATTERNS) return;
  
  patterns[patIndex].active = true;
  patterns[patIndex].type = cmdBuffer[4];
  patterns[patIndex].color1 = CRGB(cmdBuffer[5], cmdBuffer[6], cmdBuffer[7]);
  patterns[patIndex].color2 = CRGB(cmdBuffer[8], cmdBuffer[9], cmdBuffer[10]);
  patterns[patIndex].speed = cmdBuffer[11];
  if (patterns[patIndex].type == kColorFadePatternType) {
    colorFadeBegin(&g_colorFade, millis(), (uint32_t)micros() ^ 0xC0FFEEu);
  }
  
  Serial.print("Pattern ");
  Serial.print(patIndex);
  Serial.println(" received");
  
  // Persist updated pattern set to SD so it survives power cycles
  #ifdef SD_SUPPORT
  if (sdInitialized) {
    savePatternPreset("default");
  }
  #endif
}

#ifdef SD_SUPPORT
void saveSequencesToSD();
#endif

void receiveSequence() {
  const uint8_t dataLen = cmdBuffer[2];
  const uint8_t* payload = &cmdBuffer[3];
  if (!sequencePayloadValid(payload, dataLen)) {
    Serial.println("Sequence rejected: index, count, length, or item out of range");
    return;
  }

  uint8_t seqIndex = payload[0];
  if (!sequenceApplyPayload(&sequences[seqIndex], payload, dataLen)) {
    Serial.println("Sequence rejected while applying payload");
    return;
  }

  Serial.print("Sequence ");
  Serial.print(seqIndex);
  Serial.println(" received");

  #ifdef SD_SUPPORT
  if (sdInitialized) {
    saveSequencesToSD();
  }
  #endif
}

void receiveLiveFrame() {
  // Receive live frame data for immediate display (g_displayLeds * 3 bytes RGB)
  for (int i = 0; i < g_displayLeds && (3 + (i + 1) * 3 - 1) < CMD_BUFFER_SIZE; i++) {
    liveBuffer[i] = CRGB(cmdBuffer[3 + i * 3], cmdBuffer[4 + i * 3], cmdBuffer[5 + i * 3]);
  }
}

void updateDisplay() {
  
  switch (currentMode) {
    case 0:  // Idle - off
      FastLED.clear();
      break;
      
    case 1:  // Display image
      displayImage();
      break;
      
    case 2:  // Display pattern
      displayPattern();
      break;
      
    case 3:  // Display sequence
      displaySequence();
      break;
      
    case 4:  // Live mode
      displayLive();
      break;
  }
  
  FastLED.show();
}

POVImage* displayedImage() {
  if (g_displayFromSdPlay) {
    return g_sdPlay.active ? &g_sdPlay : nullptr;
  }
  if (currentIndex >= MAX_IMAGES || !images[currentIndex].active) return nullptr;
  return &images[currentIndex];
}

void displayImage() {
  POVImage* shown = displayedImage();
  if (shown == nullptr) {
    FastLED.clear();
    return;
  }
  
  POVImage& img = *shown;

  // Leash poi: one column of this bitmap, then the next. The hand is the
  // center, not LED 0. nextImageColumn wraps at img.width so the picture
  // tiles. It is not scaled to 360 degrees and not polar-mapped.
  // See "Spin geometry: leash poi, do not assume hub rotation" in AGENTS.md.

  // Ensure sacrificial LEDs (indices 0..g_displayLedStart-1) stay black
  if (g_displayLedStart > 0) {
    for (int i = 0; i < g_displayLedStart; i++) {
      leds[i] = CRGB::Black;
    }
  }
  // Row 0 of the bitmap is the bottom of the picture (LED 0 when the
  // sacrificial count is 0). Uploads are flipped once in scalePovImageRow
  // before they get here. The built-in demos are drawn in this order.
  for (int i = 0; i < g_displayLeds; i++) {
    leds[i + g_displayLedStart] = (i < img.height) ? img.pixels[currentColumn][i] : CRGB::Black;
  }
  
  currentColumn = nextImageColumn(currentColumn, img.width);
}

void displayPattern() {
  Pattern* effective = effectivePattern();
  if (effective == nullptr || !effective->active) {
    FastLED.clear();
    return;
  }

  Pattern& pat = *effective;
  // Use millis-based time with sync offset so paired poi animate in phase.
  // Dividing by frameDelay approximates the old frame-counter behavior
  // while being clock-aligned across devices.
  uint32_t patternTime = (uint32_t)((int32_t)millis() + syncTimeOffset) / max((uint32_t)1, frameDelay);
  
  switch (pat.type) {
    case 0:  // Rainbow
      for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
        uint8_t hue = (patternTime * pat.speed / 10 + (i - g_displayLedStart) * 255 / g_displayLeds) % 256;
        leds[i] = CHSV(hue, 255, 255);
      }
      break;
      
    case 1:  // Wave
      for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
        uint8_t brightness = (sin8(patternTime * pat.speed / 10 + (i - g_displayLedStart) * 255 / g_displayLeds));
        leds[i] = pat.color1;
        leds[i].nscale8(brightness);
      }
      break;
      
    case 2:  // Gradient - scrolling blend between two colors
      {
        uint32_t gradMillis = (uint32_t)((int32_t)millis() + syncTimeOffset);
        // Use 8-bit math so the phase wraps naturally and avoids 32-bit overflow
        uint8_t timeOffset = (uint8_t)((uint8_t)(gradMillis / 500u) * pat.speed);
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          // sin8 gives a smooth 0-255 wave that wraps naturally (no hard snap)
          uint8_t phase = (uint8_t)((i - g_displayLedStart) * 255 / g_displayLeds) + timeOffset;
          leds[i] = blend(pat.color1, pat.color2, sin8(phase));
        }
      }
      break;
      
    case 3:  // Sparkle
      if (random8() < pat.speed) {
        leds[random8(g_displayLedStart, g_displayLedStart + g_displayLeds)] = pat.color1;
      }
      fadeToBlackBy(leds + g_displayLedStart, g_displayLeds, 20);
      break;
      
    case 4:  // Fire - heat rises from the handle (LED 0) toward the tip
      {
        // Fire2012 by Mark Kriegsman / FastLED. Gyro spin and MAX9814
        // energy modulate cooling and sparking. See FireSim.h.
        const uint32_t nowMs = millis();
        if (fireStepDue(nowMs, g_fireLastStepMs, g_fireStarted)) {
          const float absRate = g_spin.hasFreshSample()
                                    ? ((g_spin.rateDegPerSec() < 0.0f)
                                           ? -g_spin.rateDegPerSec()
                                           : g_spin.rateDegPerSec())
                                    : 0.0f;
          const uint8_t spinAmount =
              fireSpinAmount(absRate, g_spin.hasFreshSample());
          const uint8_t audioAmount = audioSenseLevel(&g_audio, nowMs);
          const bool beat = audioSenseConsumeBeat(&g_audio, nowMs);
          const uint8_t cooling = fireCooling(spinAmount, audioAmount);
          const uint8_t sparking =
              fireSparking(pat.speed, spinAmount, audioAmount, beat);
          fireStep(g_fireHeat, NUM_LEDS, g_displayLedStart, g_displayLeds,
                   cooling, sparking, beat, &g_fireRng);
          g_fireLastStepMs = nowMs;
          g_fireStarted = true;
        }
        const int displayEnd = g_displayLedStart + g_displayLeds;
        for (int i = 0; i < g_displayLedStart; i++) {
          leds[i] = CRGB::Black;
        }
        for (int i = g_displayLedStart; i < displayEnd; i++) {
          leds[i] = HeatColor(g_fireHeat[i]);
        }
      }
      break;
      
    case 5:  // Comet - single bright head with fading tail
      {
        const int displayEnd = g_displayLedStart + g_displayLeds;
        static int8_t direction = 1;
        fadeToBlackBy(leds + g_displayLedStart, g_displayLeds, 60);  // Fade creates tail
        g_cometPos += direction;
        if (g_cometPos >= displayEnd - 1 || g_cometPos <= g_displayLedStart) {
          direction = -direction;
        }
        leds[g_cometPos] = pat.color1;
        int8_t tailPos = g_cometPos - direction;
        if (tailPos >= g_displayLedStart && tailPos < displayEnd) {
          leds[tailPos] = pat.color1;
          leds[tailPos].nscale8(128);
        }
      }
      break;
      
    case 6:  // Breathing - smooth pulse on/off
      {
        uint8_t breath = beatsin8(pat.speed / 4, 20, 255);
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          leds[i] = pat.color1;
          leds[i].nscale8(breath);
        }
      }
      break;
      
    case 7:  // Strobe - quick flashes using wall-clock time
      {
        static bool strobeOn = false;
        static uint32_t lastStrobeMs = 0;
        uint32_t strobeDelayMs = map(pat.speed, 1, 255, 500, 10);
        uint32_t nowMs = (uint32_t)((int32_t)millis() + syncTimeOffset);
        if (nowMs - lastStrobeMs >= strobeDelayMs) {
          strobeOn = !strobeOn;
          lastStrobeMs = nowMs;
        }
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          leds[i] = strobeOn ? pat.color1 : CRGB::Black;
        }
      }
      break;
      
    case 8:  // Meteor - falling with random decay
      {
        const int displayEnd = g_displayLedStart + g_displayLeds;
        // 255 is used as a sentinel for "not initialized yet"
        static uint8_t meteorPos = 255;
        if (meteorPos == 255 || meteorPos < g_displayLedStart || meteorPos >= displayEnd) {
          meteorPos = (uint8_t)(displayEnd - 1);
        }
        // Fade all display LEDs randomly for sparkly tail
        for (int i = g_displayLedStart; i < displayEnd; i++) {
          if (random8() < 80) {
            leds[i].fadeToBlackBy(64);
          }
        }
        // Draw meteor head
        for (int i = 0; i < 4; i++) {
          int16_t pos = (int16_t)meteorPos - i;
          if (pos >= g_displayLedStart && pos < displayEnd) {
            leds[pos] = pat.color1;
            leds[pos].nscale8(255 - (i * 60));
          }
        }
        if (meteorPos <= g_displayLedStart) {
          meteorPos = (uint8_t)(displayEnd - 1);
        } else {
          meteorPos--;
        }
      }
      break;
      
    case 9:  // Color Wipe - progressive fill then clear
      {
        const int displayEnd = g_displayLedStart + g_displayLeds;
        static bool filling = true;
        // Clamp g_wipePos in case the display range changed at runtime (via cmd 0x09)
        if (g_wipePos < g_displayLedStart || g_wipePos >= displayEnd) {
          g_wipePos = g_displayLedStart;
        }
        leds[g_wipePos] = filling ? pat.color1 : CRGB::Black;
        g_wipePos++;
        if (g_wipePos >= displayEnd) {
          g_wipePos = g_displayLedStart;
          filling = !filling;
        }
      }
      break;
      
    case 10:  // Plasma - organic color mixing
      for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
        uint8_t idx = i - g_displayLedStart;
        uint8_t hue = sin8(idx * 10 + patternTime * pat.speed / 20) + 
                      sin8(idx * 15 - patternTime * pat.speed / 15) +
                      sin8(patternTime * pat.speed / 10);
        leds[i] = CHSV(hue, 255, 255);
      }
      break;
      
    case 11:  // Music Reactive - VU meter style with beat detection (MAX9814)
      {
        static uint16_t audioSamples[AUDIO_SAMPLES];
        static uint8_t sampleIndex = 0;
        static uint8_t peakLevel = 0;
        static uint8_t peakDecay = 0;
        static uint8_t beatHue = 0;
        
        // Read audio sample from MAX9814
        uint16_t rawSample = analogRead(AUDIO_PIN);
        audioSamples[sampleIndex] = rawSample;
        sampleIndex = (sampleIndex + 1) % AUDIO_SAMPLES;
        
        // Calculate average and peak
        uint32_t sum = 0;
        uint16_t maxVal = 0;
        for (int i = 0; i < AUDIO_SAMPLES; i++) {
          sum += audioSamples[i];
          if (audioSamples[i] > maxVal) maxVal = audioSamples[i];
        }
        uint16_t avg = sum / AUDIO_SAMPLES;
        
        // Calculate audio level (0-255)
        int16_t level = abs((int16_t)rawSample - (int16_t)avg);
        level = constrain(level - AUDIO_NOISE_FLOOR, 0, 512);
        uint8_t audioLevel = map(level, 0, 512, 0, 255);
        
        // Beat detection - sudden increase in level
        if (audioLevel > peakLevel + 30) {
          beatHue += 32;  // Shift color on beat
        }
        
        // Update peak with decay
        if (audioLevel > peakLevel) {
          peakLevel = audioLevel;
          peakDecay = 0;
        } else {
          peakDecay++;
          if (peakDecay > 5) {
            peakLevel = qsub8(peakLevel, 3);
          }
        }
        
        // Map audio level to number of LEDs to light
        uint8_t ledsToLight = map(audioLevel, 0, 255, 0, g_displayLeds);
        
        // Draw VU meter with color gradient (display LEDs)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          uint8_t ledIndex = i - g_displayLedStart;
          if (ledIndex < ledsToLight) {
            // Gradient from green to yellow to red based on position
            uint8_t hue;
            if (ledIndex < g_displayLeds / 3) {
              hue = 96;  // Green
            } else if (ledIndex < 2 * g_displayLeds / 3) {
              hue = 64;  // Yellow
            } else {
              hue = 0;   // Red
            }
            // Add beat color shift
            hue = (hue + beatHue) % 256;
            leds[i] = CHSV(hue, 255, 255);
          } else {
            leds[i].fadeToBlackBy(50);  // Smooth fade
          }
        }
        
        // Draw peak indicator
        uint8_t peakPos = map(peakLevel, 0, 255, g_displayLedStart, g_displayLedStart + g_displayLeds - 1);
        if (peakPos >= g_displayLedStart && peakPos < g_displayLedStart + g_displayLeds) {
          leds[peakPos] = CRGB::White;
        }
      }
      break;
      
    case 12:  // Music Pulse - whole strip pulses with beat (MAX9814)
      {
        static uint16_t audioSamples[AUDIO_SAMPLES];
        static uint8_t sampleIndex = 0;
        static uint8_t pulseVal = 0;
        static uint8_t lastLevel = 0;
        
        // Read audio sample from MAX9814
        uint16_t rawSample = analogRead(AUDIO_PIN);
        audioSamples[sampleIndex] = rawSample;
        sampleIndex = (sampleIndex + 1) % AUDIO_SAMPLES;
        
        // Calculate average
        uint32_t sum = 0;
        for (int i = 0; i < AUDIO_SAMPLES; i++) sum += audioSamples[i];
        uint16_t avg = sum / AUDIO_SAMPLES;
        
        // Calculate audio level
        int16_t level = abs((int16_t)rawSample - (int16_t)avg);
        level = constrain(level - AUDIO_NOISE_FLOOR, 0, 512);
        uint8_t audioLevel = map(level, 0, 512, 0, 255);
        
        // Beat detection - pulse up on beat
        if (audioLevel > lastLevel + 20 && audioLevel > 100) {
          pulseVal = 255;
        }
        lastLevel = audioLevel;
        
        // Apply pulse to display LEDs
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          leds[i] = pat.color1;
          leds[i].nscale8(pulseVal);
        }
        
        // Decay pulse
        pulseVal = scale8(pulseVal, 220);
      }
      break;
      
    case 13:  // Music Rainbow - audio controls rainbow speed (MAX9814)
      {
        static uint16_t audioSamples[AUDIO_SAMPLES];
        static uint8_t sampleIndex = 0;
        static uint16_t rainbowOffset = 0;
        
        // Read audio sample from MAX9814
        uint16_t rawSample = analogRead(AUDIO_PIN);
        audioSamples[sampleIndex] = rawSample;
        sampleIndex = (sampleIndex + 1) % AUDIO_SAMPLES;
        
        // Calculate average
        uint32_t sum = 0;
        for (int i = 0; i < AUDIO_SAMPLES; i++) sum += audioSamples[i];
        uint16_t avg = sum / AUDIO_SAMPLES;
        
        // Calculate audio level
        int16_t level = abs((int16_t)rawSample - (int16_t)avg);
        level = constrain(level - AUDIO_NOISE_FLOOR, 0, 512);
        uint8_t audioLevel = map(level, 0, 512, 0, 255);
        
        // Audio level controls rainbow speed
        rainbowOffset += map(audioLevel, 0, 255, 1, 20);
        
        // Draw rainbow with audio-controlled speed (display LEDs)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          uint8_t hue = (rainbowOffset / 4 + (i - g_displayLedStart) * 255 / g_displayLeds) % 256;
          uint8_t brightness = constrain(audioLevel + 50, 50, 255);
          leds[i] = CHSV(hue, 255, brightness);
        }
      }
      break;
      
    case 14:  // Music Center - expands from center based on audio (MAX9814)
      {
        static uint16_t audioSamples[AUDIO_SAMPLES];
        static uint8_t sampleIndex = 0;
        
        // Read audio sample from MAX9814
        uint16_t rawSample = analogRead(AUDIO_PIN);
        audioSamples[sampleIndex] = rawSample;
        sampleIndex = (sampleIndex + 1) % AUDIO_SAMPLES;
        
        // Calculate average
        uint32_t sum = 0;
        for (int i = 0; i < AUDIO_SAMPLES; i++) sum += audioSamples[i];
        uint16_t avg = sum / AUDIO_SAMPLES;
        
        // Calculate audio level
        int16_t level = abs((int16_t)rawSample - (int16_t)avg);
        level = constrain(level - AUDIO_NOISE_FLOOR, 0, 512);
        uint8_t audioLevel = map(level, 0, 512, 0, 255);
        
        // Map level to expansion from center
        uint8_t expansion = map(audioLevel, 0, 255, 0, g_displayLeds / 2);
        uint8_t center = g_displayLedStart + g_displayLeds / 2;
        
        // Fade all display LEDs first
        fadeToBlackBy(leds + g_displayLedStart, g_displayLeds, 80);
        
        // Draw expanding from center (display LEDs)
        for (int i = 0; i <= expansion; i++) {
          uint8_t hue = patternTime * pat.speed / 20 + i * 10;
          if (center + i < g_displayLedStart + g_displayLeds) leds[center + i] = CHSV(hue, 255, 255);
          if ((int16_t)center - i >= g_displayLedStart) leds[center - i] = CHSV(hue, 255, 255);
        }
      }
      break;
      
    case 15:  // Music Sparkle - sparkles intensity based on audio (MAX9814)
      {
        static uint16_t audioSamples[AUDIO_SAMPLES];
        static uint8_t sampleIndex = 0;
        
        // Read audio sample from MAX9814
        uint16_t rawSample = analogRead(AUDIO_PIN);
        audioSamples[sampleIndex] = rawSample;
        sampleIndex = (sampleIndex + 1) % AUDIO_SAMPLES;
        
        // Calculate average
        uint32_t sum = 0;
        for (int i = 0; i < AUDIO_SAMPLES; i++) sum += audioSamples[i];
        uint16_t avg = sum / AUDIO_SAMPLES;
        
        // Calculate audio level
        int16_t level = abs((int16_t)rawSample - (int16_t)avg);
        level = constrain(level - AUDIO_NOISE_FLOOR, 0, 512);
        uint8_t audioLevel = map(level, 0, 512, 0, 255);
        
        // Fade existing display LEDs
        fadeToBlackBy(leds + g_displayLedStart, g_displayLeds, 40);
        
        // Add sparkles based on audio level (display LEDs)
        uint8_t numSparkles = map(audioLevel, 0, 255, 0, 8);
        for (int s = 0; s < numSparkles; s++) {
          uint8_t pos = random8(g_displayLedStart, g_displayLedStart + g_displayLeds);
          uint8_t hue = patternTime * 2 + random8(64);  // Shifting colors
          leds[pos] = CHSV(hue, 255, 255);
        }
      }
      break;

    case 16:  // Split Spin - rotating two-color halves
      {
        uint8_t offset = (patternTime * pat.speed / kPatternSpeedDivisor) % g_displayLeds;
        uint8_t splitPoint = g_displayLeds / 2;
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          uint8_t pos = ((i - g_displayLedStart) + offset) % g_displayLeds;
          leds[i] = (pos < splitPoint) ? pat.color1 : pat.color2;
        }
      }
      break;

    case 17:  // Theater Chase - dotted chase with background
      {
        uint8_t chaseOffset = (patternTime * pat.speed / kPatternSpeedDivisor) % 3;
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
          uint8_t phase = ((i - g_displayLedStart) + chaseOffset) % 3;
          leds[i] = (phase == 0) ? pat.color1 : pat.color2;
        }
      }
      break;

    case kColorFadePatternType:  // Color fade — whole strip, one RGB
      colorFadeStep(&g_colorFade, millis(), (uint32_t)micros() ^ (uint32_t)millis());
      for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++) {
        leds[i] = CRGB(g_colorFade.curR, g_colorFade.curG, g_colorFade.curB);
      }
      break;

    case RETRO_STROBE_PATTERN_TYPE:  // Retro Strobe — delegated to displayRetroStrobe()
      // Note: In Pattern mode (currentMode==2), loop() bypasses updateDisplay() entirely
      // for this pattern to achieve >1500 Hz. When called from Sequence mode, it still
      // works but is capped at the normal frameDelay rate (acceptable fallback).
      displayRetroStrobe();
      return;  // displayRetroStrobe() calls FastLED.show() itself
      
    default:
      FastLED.clear();
      break;
  }
}

// ── Retro Strobe (pattern type 18) — Temporal Color Interleaving ──────────
// High-speed state machine that cycles through individual color components
// separated by black gap frames. At rest the rapid flashing blends into a
// single perceived color (white for RGB mode, mixed for dual-color mode).
// When spun, POV reveals distinct solid bars of each component color.
//
// Sub-mode selection via the 'speed' byte:
//   speed >= 128  →  RGB (White) mode:  R → Black → G → Black → B → Black  (6 phases)
//   speed <  128  →  Dual-Color mode:   Color A → Black → Color B → Black   (4 phases)
// The lower 7 bits of speed encode the strobeMicros timing:
//   strobeMicros = (speed & 0x7F) * 5 + 100   (range 100–735 μs)
//   Default speed 168 (RGB) or 40 (Dual) → 300 μs → 3333 Hz show rate.
void displayRetroStrobe() {
  static uint32_t lastStrobeUs = 0;
  static uint8_t  strobePhase  = 0;
  static uint8_t  lastSpeed    = 0xFF; // sentinel so first call always decodes

  uint32_t now = micros();
  if (now - lastStrobeUs < strobeMicros) return;
  lastStrobeUs = now;

  Pattern* effective = effectivePattern();
  if (effective == nullptr || !effective->active) {
    FastLED.clear();
    FastLED.show();
    return;
  }
  Pattern& pat = *effective;

  // Only re-decode timing when the speed byte actually changes
  if (pat.speed != lastSpeed) {
    lastSpeed = pat.speed;
    strobeMicros = (uint16_t)(pat.speed & 0x7F) * 5 + 100;
    // Reset phase to avoid stale values when switching between RGB (6) and Dual (4) modes
    strobePhase = 0;
    // Ensure sacrificial LEDs are black whenever config changes
    for (int i = 0; i < g_displayLedStart; i++) {
      leds[i] = CRGB::Black;
    }
  }

  bool rgbMode = (pat.speed & 0x80) != 0;

  if (rgbMode) {
    // RGB (White) mode — 6-phase cycle: R, Black, G, Black, B, Black
    switch (strobePhase) {
      case 0:  // Red
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB(255, 0, 0);
        break;
      case 1:  // Black (gap)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB::Black;
        break;
      case 2:  // Green
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB(0, 255, 0);
        break;
      case 3:  // Black (gap)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB::Black;
        break;
      case 4:  // Blue
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB(0, 0, 255);
        break;
      case 5:  // Black (gap)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB::Black;
        break;
    }
    strobePhase = (strobePhase + 1) % 6;
  } else {
    // Dual-Color mode — 4-phase cycle: Color A, Black, Color B, Black
    switch (strobePhase) {
      case 0:  // Color A
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = pat.color1;
        break;
      case 1:  // Black (gap)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB::Black;
        break;
      case 2:  // Color B
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = pat.color2;
        break;
      case 3:  // Black (gap)
        for (int i = g_displayLedStart; i < g_displayLedStart + g_displayLeds; i++)
          leds[i] = CRGB::Black;
        break;
    }
    strobePhase = (strobePhase + 1) % 4;
  }

  FastLED.show();
}

void displaySequence() {
  // Get current sequence
  if (currentIndex >= MAX_SEQUENCES || !sequences[currentIndex].active) {
    FastLED.clear();
    return;
  }
  
  Sequence& seq = sequences[currentIndex];
  const uint8_t itemCount = sequencePlaybackCount(seq.count);
  
  // Check if sequence has items
  if (itemCount == 0) {
    FastLED.clear();
    return;
  }
  
  // Initialize sequence playback on first call or mode switch
  if (!sequencePlaying) {
    currentSequenceItem = 0;
    sequenceStartTime = millis();
    sequencePlaying = true;
    Serial.print("Starting sequence ");
    Serial.print(currentIndex);
    Serial.print(", items: ");
    Serial.println(itemCount);
  }

  if (currentSequenceItem >= itemCount) {
    currentSequenceItem = 0;
  }
  
  // Check if current item duration has elapsed
  uint32_t elapsedTime = millis() - sequenceStartTime;
  if (elapsedTime >= seq.durations[currentSequenceItem]) {
    // Move to next item
    currentSequenceItem++;
    sequenceStartTime = millis();
    
    Serial.print("Sequence item ");
    Serial.print(currentSequenceItem);
    Serial.print(" of ");
    Serial.println(itemCount);
    
    // Check if sequence is complete
    if (currentSequenceItem >= itemCount) {
      if (seq.loop) {
        // Loop back to start
        currentSequenceItem = 0;
        Serial.println("Sequence looping...");
      } else {
        // Sequence complete, stop playing
        sequencePlaying = false;
        currentSequenceItem = itemCount - 1;  // Stay on last item
        Serial.println("Sequence complete");
      }
    }
  }
  
  // Get the current item index
  uint8_t itemIndex = seq.items[currentSequenceItem];
  
  // Determine if item is an image or pattern (MSB indicates type)
  // Bit 7: 0 = image, 1 = pattern
  bool isPattern = (itemIndex & 0x80) != 0;
  uint8_t actualIndex = itemIndex & 0x7F;  // Remove type bit
  
  // Display current item
  if (isPattern) {
    // Display pattern
    if (actualIndex < MAX_PATTERNS && patterns[actualIndex].active) {
      // Temporarily set currentIndex for pattern display
      uint8_t savedIndex = currentIndex;
      currentIndex = actualIndex;
      displayPattern();
      currentIndex = savedIndex;
    } else {
      FastLED.clear();
    }
  } else {
    // Display image. Demo slots stay in RAM. User slots load the
    // matching catalog file into g_sdPlay when the item changes.
    static uint8_t loadedSequenceSlot = 0xFF;
    if (actualIndex < kDemoImageSlotCount && images[actualIndex].active) {
      g_displayFromSdPlay = false;
      uint8_t savedIndex = currentIndex;
      currentIndex = actualIndex;
      displayImage();
      currentIndex = savedIndex;
    } else if (actualIndex >= kFirstUserImageSlot) {
      if (loadedSequenceSlot != actualIndex || !g_sdPlay.active) {
        showImageSlot(actualIndex);
        loadedSequenceSlot = actualIndex;
      }
      g_displayFromSdPlay = true;
      displayImage();
    } else {
      FastLED.clear();
    }
  }
}

void displayLive() {
  // Display the live buffer (g_displayLeds LEDs starting at g_displayLedStart)
  for (int i = 0; i < g_displayLeds; i++) {
    leds[i + g_displayLedStart] = liveBuffer[i];
  }
}

void sendAck(uint8_t cmd) {
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xAA);  // ACK
  ESP32_SERIAL.write(cmd);
  ESP32_SERIAL.write(0xFE);
}

void sendStatus() {
  // Response frame (6 bytes total):
  //   0xFF 0xBB mode index sd_present 0xFE
  // ESP32 checkTeensyConnection() must read and validate the trailing 0xFE.
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xBB);  // Status response
  ESP32_SERIAL.write(currentMode);
  ESP32_SERIAL.write(currentIndex);
  #ifdef SD_SUPPORT
  ESP32_SERIAL.write(sdInitialized ? (uint8_t)1 : (uint8_t)0);
  #else
  ESP32_SERIAL.write((uint8_t)0);
  #endif
  ESP32_SERIAL.write(0xFE);
}

// ==================== SD CARD FUNCTIONS ====================
#ifdef SD_SUPPORT

void autoLoadImagesFromSD();
void autoLoadPatternPreset();
void autoLoadSequencesFromSD();
void saveSequencesToSD();
bool loadSequencesFromSD();
bool loadPovImageFile(File& file, POVImage& dest);
bool writeNativePov(const char* path, const POVImage& img);
void handleBankFileCommand(const uint8_t* payload, uint16_t dataLen);

// Incremental preload of the next bank image. A full 400x32 read can
// take tens of milliseconds; doing it between columns keeps the strip
// moving. The cue itself still loads immediately when the preload missed.
struct ImagePreloadJob {
  bool active;
  File file;
  PovFileLayout layout;
  uint32_t nextPixel;
  uint32_t pixelCount;
  char id[kImageIdMaxLen + 1];
} g_preloadJob = {};

void cancelImagePreload() {
  if (g_preloadJob.active) {
    g_preloadJob.file.close();
  }
  g_preloadJob.active = false;
  g_preloadJob.nextPixel = 0;
  g_preloadJob.pixelCount = 0;
  g_preloadJob.id[0] = '\0';
}

bool openPovLayout(File& file, PovFileLayout* layout) {
  uint8_t header[kPov1HeaderBytes];
  for (uint8_t i = 0; i < 4; i++) {
    int b = file.read();
    if (b < 0) return false;
    header[i] = (uint8_t)b;
  }
  PovFileKind kind = povFileIdentify(header, 4, IMAGE_MAX_WIDTH, IMAGE_HEIGHT, layout);
  if (kind == kPovFilePov1Header) {
    for (uint8_t i = 4; i < kPov1HeaderBytes; i++) {
      int b = file.read();
      if (b < 0) return false;
      header[i] = (uint8_t)b;
    }
    kind = povFileIdentify(header, kPov1HeaderBytes, IMAGE_MAX_WIDTH, IMAGE_HEIGHT, layout);
  }
  if (kind != kPovFilePov1 && kind != kPovFileNative) return false;
  const uint32_t pixelBytes = (uint32_t)layout->width * (uint32_t)layout->height * 3u;
  const uint32_t headerBytes = (kind == kPovFilePov1) ? (uint32_t)kPov1HeaderBytes : 4u;
  return (uint32_t)file.size() >= headerBytes + pixelBytes;
}

// Read one .pov into dest. POV1 is row-major and top-first; rows
// are reversed so row 0 in memory is the bottom of the picture. A file
// this sketch saved is column-major and already in that order.
bool loadPovImageFile(File& file, POVImage& dest) {
  PovFileLayout layout;
  if (!openPovLayout(file, &layout)) return false;

  dest.active = false;
  dest.width = layout.width;
  dest.height = layout.height;

  const uint32_t count = (uint32_t)layout.width * (uint32_t)layout.height;
  for (uint32_t i = 0; i < count; i++) {
    int r = file.read();
    int g = file.read();
    int b = file.read();
    if (r < 0 || g < 0 || b < 0) {
      dest.active = false;
      return false;
    }
    uint16_t x = 0;
    uint16_t y = 0;
    if (!povFilePixelCoord(layout, i, &x, &y)) {
      dest.active = false;
      return false;
    }
    dest.pixels[x][y].r = (uint8_t)r;
    dest.pixels[x][y].g = (uint8_t)g;
    dest.pixels[x][y].b = (uint8_t)b;
  }

  dest.active = true;
  return true;
}

bool writeNativePov(const char* path, const POVImage& img) {
  if (!sdInitialized || path == 0 || !img.active) return false;
  if (SD.exists(path) && !SD.remove(path)) return false;
  File file = SD.open(path, FILE_WRITE);
  if (!file) return false;
  file.write((uint8_t)(img.width & 0xFF));
  file.write((uint8_t)((img.width >> 8) & 0xFF));
  file.write((uint8_t)(img.height & 0xFF));
  file.write((uint8_t)((img.height >> 8) & 0xFF));
  for (int x = 0; x < img.width; x++) {
    for (int y = 0; y < img.height; y++) {
      file.write(img.pixels[x][y].r);
      file.write(img.pixels[x][y].g);
      file.write(img.pixels[x][y].b);
    }
  }
  file.close();
  return true;
}

void imagePathForId(const char* id, char* path, size_t pathCap) {
  snprintf(path, pathCap, "%s/%s.pov", SD_IMAGE_DIR, id);
}

static void storeRecoverInterrupted(const char* dirPath) {
  if (!dirPath || !SD.exists(dirPath)) return;
  File dir = SD.open(dirPath);
  if (!dir) return;
  while (true) {
    File entry = dir.openNextFile();
    if (!entry) break;
    String name = entry.name();
    entry.close();
    if (!name.endsWith(".bak")) continue;
    String current = name.substring(0, name.length() - 4);
    char bakPath[80];
    char curPath[72];
    snprintf(bakPath, sizeof(bakPath), "%s/%s", dirPath, name.c_str());
    snprintf(curPath, sizeof(curPath), "%s/%s", dirPath, current.c_str());
    const bool currentExists = SD.exists(curPath);
    const bool bakExists = SD.exists(bakPath);
    if (storeCommitShouldDropBak(currentExists, bakExists)) {
      SD.remove(bakPath);
    } else if (storeCommitShouldRestore(currentExists, bakExists)) {
      SD.rename(bakPath, curPath);
    }
  }
  dir.close();
}

void refreshImageCatalog() {
  g_imageCatalogCount = 0;
  if (!sdInitialized) return;
  storeRecoverInterrupted(SD_IMAGE_DIR);
  File dir = SD.open(SD_IMAGE_DIR);
  if (!dir) return;
  while (true) {
    File entry = dir.openNextFile();
    if (!entry) break;
    char stem[kImageIdMaxLen + 1];
    const bool ok = !entry.isDirectory() &&
                    imageStemFromFilename(entry.name(), stem, sizeof(stem));
    entry.close();
    if (ok) imageCatalogInsert(g_imageCatalog, &g_imageCatalogCount, kImageCatalogMax, stem);
  }
  dir.close();
}

bool persistImageToSd(const char* id, const POVImage& img) {
  if (!sdInitialized || !imageIdIsValidCString(id) || !img.active) return false;
  char path[MAX_FILEPATH_LEN];
  imagePathForId(id, path, sizeof(path));
  if (!writeNativePov(path, img)) {
    Serial.print("Failed to write ");
    Serial.println(path);
    return false;
  }
  Serial.print("Saved image ");
  Serial.println(path);
  return true;
}

bool persistPlayImageToSd(const char* id) {
  return persistImageToSd(id, g_sdPlay);
}

bool loadImageIdInto(const char* id, POVImage& dest) {
  if (!imageIdIsValidCString(id)) return false;
  if (!sdInitialized) {
    // Missing card: a RAM-only upload can still be shown by id.
    if (g_sdPlay.active && strcmp(id, g_sdPlayId) == 0 && &dest != &g_sdPlay) {
      memcpy(&dest, &g_sdPlay, sizeof(POVImage));
      return dest.active;
    }
    return g_sdPlay.active && strcmp(id, g_sdPlayId) == 0;
  }
  char path[MAX_FILEPATH_LEN];
  imagePathForId(id, path, sizeof(path));
  File file = SD.open(path, FILE_READ);
  if (!file) return false;
  PovFileLayout layout;
  File probe = SD.open(path, FILE_READ);
  const bool identified = probe && openPovLayout(probe, &layout);
  const bool wasPov1 = identified && layout.kind == kPovFilePov1;
  if (probe) probe.close();
  const bool ok = loadPovImageFile(file, dest);
  file.close();
  if (ok && wasPov1) {
    // Convert interchange POV1 files to the native column-major layout
    // so the next load is a straight copy into display order.
    writeNativePov(path, dest);
  }
  return ok;
}

void startImagePreload(const char* id) {
  cancelImagePreload();
  if (!sdInitialized || !imageIdIsValidCString(id)) return;
  if (g_sdPlay.active && strcmp(g_sdPlayId, id) == 0) return;
  char path[MAX_FILEPATH_LEN];
  imagePathForId(id, path, sizeof(path));
  File file = SD.open(path, FILE_READ);
  if (!file) return;
  PovFileLayout layout;
  if (!openPovLayout(file, &layout)) {
    file.close();
    return;
  }
  g_preloadJob.file = file;
  g_preloadJob.layout = layout;
  g_preloadJob.nextPixel = 0;
  g_preloadJob.pixelCount = (uint32_t)layout.width * (uint32_t)layout.height;
  strncpy(g_preloadJob.id, id, kImageIdMaxLen);
  g_preloadJob.id[kImageIdMaxLen] = '\0';
  g_preloadJob.active = true;
  g_sdPreload.active = false;
  g_sdPreloadId[0] = '\0';
}

bool showImageId(const char* id) {
  if (!imageIdIsValidCString(id)) return false;
  if (g_preloadJob.active) cancelImagePreload();
  if (g_sdPlay.active && strcmp(g_sdPlayId, id) == 0) {
    g_displayFromSdPlay = true;
    return true;
  }
  if (g_sdPreload.active && strcmp(g_sdPreloadId, id) == 0) {
    // POVImage is ~38 KB. Copy in place; a stack temporary would overflow.
    memcpy(&g_sdPlay, &g_sdPreload, sizeof(POVImage));
    strncpy(g_sdPlayId, g_sdPreloadId, sizeof(g_sdPlayId));
    g_sdPlayId[kImageIdMaxLen] = '\0';
    g_sdPreload.active = false;
    g_sdPreloadId[0] = '\0';
    g_displayFromSdPlay = g_sdPlay.active;
    currentColumn = 0;
    return g_sdPlay.active;
  }
  if (!loadImageIdInto(id, g_sdPlay)) {
    g_sdPlay.active = false;
    g_displayFromSdPlay = true;
    return false;
  }
  strncpy(g_sdPlayId, id, kImageIdMaxLen);
  g_sdPlayId[kImageIdMaxLen] = '\0';
  g_displayFromSdPlay = true;
  currentColumn = 0;
  return true;
}

bool showImageSlot(uint8_t slot) {
  if (slot < kDemoImageSlotCount) {
    g_displayFromSdPlay = false;
    return images[slot].active;
  }
  const int catalogIndex = imageCatalogIndexForSlot(slot);
  if (catalogIndex < 0 || catalogIndex >= g_imageCatalogCount) {
    g_displayFromSdPlay = true;
    g_sdPlay.active = false;
    return false;
  }
  return showImageId(g_imageCatalog[catalogIndex]);
}

void serviceImagePreload() {
  if (!g_preloadJob.active) return;
  const uint8_t kPixelsPerTick = 64;
  for (uint8_t n = 0; n < kPixelsPerTick && g_preloadJob.nextPixel < g_preloadJob.pixelCount; n++) {
    int r = g_preloadJob.file.read();
    int g = g_preloadJob.file.read();
    int b = g_preloadJob.file.read();
    if (r < 0 || g < 0 || b < 0) {
      cancelImagePreload();
      g_sdPreload.active = false;
      return;
    }
    uint16_t x = 0;
    uint16_t y = 0;
    if (!povFilePixelCoord(g_preloadJob.layout, g_preloadJob.nextPixel, &x, &y)) {
      cancelImagePreload();
      g_sdPreload.active = false;
      return;
    }
    g_sdPreload.pixels[x][y].r = (uint8_t)r;
    g_sdPreload.pixels[x][y].g = (uint8_t)g;
    g_sdPreload.pixels[x][y].b = (uint8_t)b;
    g_preloadJob.nextPixel++;
  }
  if (g_preloadJob.nextPixel >= g_preloadJob.pixelCount) {
    g_sdPreload.active = true;
    strncpy(g_sdPreloadId, g_preloadJob.id, kImageIdMaxLen);
    g_sdPreloadId[kImageIdMaxLen] = '\0';
    const bool convert = g_preloadJob.layout.kind == kPovFilePov1;
    char path[MAX_FILEPATH_LEN];
    imagePathForId(g_preloadJob.id, path, sizeof(path));
    cancelImagePreload();
    if (convert) writeNativePov(path, g_sdPreload);
  }
}

bool writeStarterImage(uint8_t index) {
  char id[kImageIdMaxLen + 1];
  if (!starterImageId(index, id, sizeof(id))) return false;
  char path[MAX_FILEPATH_LEN];
  imagePathForId(id, path, sizeof(path));
  if (SD.exists(path)) return true;
  g_sdPreload.width = kStarterColumns;
  g_sdPreload.height = kStarterLeds;
  g_sdPreload.active = true;
  for (uint16_t x = 0; x < kStarterColumns; x++) {
    for (uint16_t y = 0; y < kStarterLeds; y++) {
      const StarterRgb px = starterPatternPixel(index, x, y);
      g_sdPreload.pixels[x][y] = CRGB(px.r, px.g, px.b);
    }
  }
  const bool ok = writeNativePov(path, g_sdPreload);
  g_sdPreload.active = false;
  return ok;
}

void installStarterImages() {
  if (!sdInitialized) return;
  uint8_t wrote = 0;
  for (uint8_t i = 0; i < kStarterImageCount; i++) {
    if (writeStarterImage(i)) wrote++;
  }
  Serial.print("Starter images ready: ");
  Serial.println(wrote);
}

bool bankFileLooksValid(const char* path) {
  File file = SD.open(path, FILE_READ);
  if (!file) return false;
  const uint32_t size = (uint32_t)file.size();
  file.close();
  return size > 2 && size <= kBankFileMaxBytes;
}

void recoverBankFile() {
  if (!sdInitialized) return;
  if (!SD.exists(kBankDir)) SD.mkdir(kBankDir);
  storeRecoverPath(kBankFile);
  if (bankFileLooksValid(kBankFile)) {
    if (SD.exists(kBankTmp)) SD.remove(kBankTmp);
    if (SD.exists(kBankBak)) SD.remove(kBankBak);
    return;
  }
  const char* source = nullptr;
  if (bankFileLooksValid(kBankTmp)) source = kBankTmp;
  else if (bankFileLooksValid(kBankBak)) source = kBankBak;
  if (!source) return;
  if (SD.exists(kBankFile)) SD.remove(kBankFile);
  if (SD.rename(source, kBankFile)) {
    Serial.println("recoverBanks: restored banks.json");
  }
  if (SD.exists(kBankTmp)) SD.remove(kBankTmp);
  if (SD.exists(kBankBak)) SD.remove(kBankBak);
}

uint8_t g_bankWriteBuf[kBankFileMaxBytes];
uint16_t g_bankWriteLen = 0;
uint16_t g_bankWriteGot = 0;

void sendBankFileChunk(uint16_t offset, uint8_t maxLen) {
  recoverBankFile();
  File file = SD.open(kBankFile, FILE_READ);
  uint16_t total = 0;
  uint8_t chunk[kBankChunkMax];
  uint8_t chunkLen = 0;
  if (file) {
    total = (uint16_t)file.size();
    if (offset < total) {
      file.seek(offset);
      const uint16_t remain = (uint16_t)(total - offset);
      chunkLen = (uint8_t)((remain < maxLen) ? remain : maxLen);
      file.read(chunk, chunkLen);
    }
    file.close();
  }
  const uint8_t payloadLen = (uint8_t)(5u + chunkLen);
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xC5);
  ESP32_SERIAL.write(payloadLen);
  ESP32_SERIAL.write((uint8_t)(total >> 8));
  ESP32_SERIAL.write((uint8_t)(total & 0xFF));
  ESP32_SERIAL.write((uint8_t)(offset >> 8));
  ESP32_SERIAL.write((uint8_t)(offset & 0xFF));
  ESP32_SERIAL.write(chunkLen);
  if (chunkLen) ESP32_SERIAL.write(chunk, chunkLen);
  ESP32_SERIAL.write(0xFE);
}

bool commitBankFile() {
  if (!sdInitialized) return false;
  if (!SD.exists(kBankDir)) SD.mkdir(kBankDir);
  if (SD.exists(kBankTmp) && !SD.remove(kBankTmp)) return false;
  File file = SD.open(kBankTmp, FILE_WRITE);
  if (!file) return false;
  const size_t wrote = file.write(g_bankWriteBuf, g_bankWriteLen);
  file.close();
  if (wrote != g_bankWriteLen) {
    SD.remove(kBankTmp);
    return false;
  }
  if (SD.exists(kBankBak) && !SD.remove(kBankBak)) {
    SD.remove(kBankTmp);
    return false;
  }
  if (SD.exists(kBankFile) && !SD.rename(kBankFile, kBankBak)) {
    SD.remove(kBankTmp);
    return false;
  }
  if (!SD.rename(kBankTmp, kBankFile)) {
    if (SD.exists(kBankBak)) SD.rename(kBankBak, kBankFile);
    if (SD.exists(kBankTmp)) SD.remove(kBankTmp);
    return false;
  }
  if (SD.exists(kBankBak)) SD.remove(kBankBak);
  return true;
}

void handleBankFileCommand(const uint8_t* payload, uint16_t dataLen) {
  if (payload == 0 || dataLen < 1 || !sdInitialized) {
    ESP32_SERIAL.write(0xFF);
    ESP32_SERIAL.write(0xAB);
    ESP32_SERIAL.write(0x19);
    ESP32_SERIAL.write(0xFE);
    return;
  }
  const uint8_t op = payload[0];
  if (op == kBankFileOpRead) {
    if (!bankFileReadPayloadValid(payload, (uint8_t)dataLen)) {
      ESP32_SERIAL.write(0xFF);
      ESP32_SERIAL.write(0xAB);
      ESP32_SERIAL.write(0x19);
      ESP32_SERIAL.write(0xFE);
      return;
    }
    sendBankFileChunk(bankFileReadOffset(payload), bankFileReadMax(payload));
    return;
  }
  if (op == kBankFileOpWriteBegin && dataLen >= 3) {
    const uint16_t len = (uint16_t)(((uint16_t)payload[1] << 8) | payload[2]);
    g_bankWriteGot = 0;
    if (!bankFileWriteLenValid(len)) {
      g_bankWriteLen = 0;
      ESP32_SERIAL.write(0xFF);
      ESP32_SERIAL.write(0xAB);
      ESP32_SERIAL.write(0x19);
      ESP32_SERIAL.write(0xFE);
      return;
    }
    g_bankWriteLen = len;
    sendAck(0x19);
    return;
  }
  if (op == kBankFileOpWriteChunk && dataLen >= 3) {
    const uint16_t offset = (uint16_t)(((uint16_t)payload[1] << 8) | payload[2]);
    const uint8_t n = (uint8_t)(dataLen - 3);
    if (!bankFileChunkFits(offset, n, g_bankWriteLen)) {
      ESP32_SERIAL.write(0xFF);
      ESP32_SERIAL.write(0xAB);
      ESP32_SERIAL.write(0x19);
      ESP32_SERIAL.write(0xFE);
      return;
    }
    memcpy(g_bankWriteBuf + offset, payload + 3, n);
    if ((uint16_t)(offset + n) > g_bankWriteGot) g_bankWriteGot = (uint16_t)(offset + n);
    sendAck(0x19);
    return;
  }
  if (op == kBankFileOpWriteCommit) {
    if (g_bankWriteGot != g_bankWriteLen || !commitBankFile()) {
      ESP32_SERIAL.write(0xFF);
      ESP32_SERIAL.write(0xAB);
      ESP32_SERIAL.write(0x19);
      ESP32_SERIAL.write(0xFE);
      return;
    }
    sendAck(0x19);
    return;
  }
  if (op == kBankFileOpInstallStarters) {
    installStarterImages();
    refreshImageCatalog();
    sendAck(0x19);
    return;
  }
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xAB);
  ESP32_SERIAL.write(0x19);
  ESP32_SERIAL.write(0xFE);
}

static const uint32_t kStoreFileMaxBytes = 38404;
static const uint8_t kStoreChunkMax = 200;
EXTMEM uint8_t g_storeWriteBuf[kStoreFileMaxBytes];
uint8_t g_storeWriteKind = 0;
char g_storeWriteName[32];
uint16_t g_storeWriteLen = 0;
uint16_t g_storeWriteGot = 0;

static void storeReject() {
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xAB);
  ESP32_SERIAL.write(0x25);
  ESP32_SERIAL.write(0xFE);
}

static uint32_t storeCrc32(const uint8_t* data, uint32_t len) {
  uint32_t crc = 0xFFFFFFFFu;
  for (uint32_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      const uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
      crc = (crc >> 1) ^ (0xEDB88320u & mask);
    }
  }
  return ~crc;
}

static bool storeNameOk(uint8_t kind, const char* name, uint8_t len) {
  if (!name || len == 0 || len > 31) return false;
  if (kind == 3) return len == 5 && memcmp(name, "banks", 5) == 0;
  if (kind == 4) return len == 7 && memcmp(name, "default", 7) == 0;
  if (kind == 5) return len == 8 && memcmp(name, "manifest", 8) == 0;
  if (kind != 1 && kind != 2) return false;
  for (uint8_t i = 0; i < len; i++) {
    const char c = name[i];
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok) return false;
  }
  return true;
}

static void storeBakPath(const char* path, char* bak, size_t cap) {
  snprintf(bak, cap, "%s.bak", path);
}

static void storeRecoverPath(const char* path) {
  char bak[72];
  storeBakPath(path, bak, sizeof(bak));
  const bool currentExists = SD.exists(path);
  const bool bakExists = SD.exists(bak);
  if (storeCommitShouldDropBak(currentExists, bakExists)) {
    SD.remove(bak);
    return;
  }
  if (storeCommitShouldRestore(currentExists, bakExists)) {
    SD.rename(bak, path);
  }
}

static bool storeRemoveStoredFile(const char* path) {
  char bak[72];
  char tmp[72];
  storeBakPath(path, bak, sizeof(bak));
  snprintf(tmp, sizeof(tmp), "%s.sync", path);
  // Backup first. A missing live file with a leftover backup is restored as
  // an interrupted commit, which would undo the delete.
  if (SD.exists(bak) && !SD.remove(bak)) return false;
  if (SD.exists(path) && !SD.remove(path)) return false;
  if (SD.exists(tmp)) SD.remove(tmp);
  return storeDeleteFinished(SD.exists(path), SD.exists(bak));
}

static bool storePathFor(uint8_t kind, const char* name, char* path, size_t cap) {
  if (kind == 1) snprintf(path, cap, "%s/%s.pov", SD_IMAGE_DIR, name);
  else if (kind == 2) snprintf(path, cap, "%s/%s.pat", SD_PATTERN_DIR, name);
  else if (kind == 3) snprintf(path, cap, "%s", kBankFile);
  else if (kind == 4) snprintf(path, cap, "%s", SD_SEQUENCE_FILE);
  else if (kind == 5) snprintf(path, cap, "/poi_sync/manifest.bin");
  else return false;
  return true;
}

static bool storeReadName(const uint8_t* payload, uint16_t dataLen, uint16_t* pos,
                          uint8_t* kind, char* name) {
  if (*pos + 2 > dataLen) return false;
  *kind = payload[(*pos)++];
  const uint8_t n = payload[(*pos)++];
  if (n == 0 || n > 31 || (uint16_t)(*pos + n) > dataLen) return false;
  memcpy(name, payload + *pos, n);
  name[n] = '\0';
  *pos = (uint16_t)(*pos + n);
  return storeNameOk(*kind, name, n);
}

static void storeSendChunk(uint8_t kind, const char* name, uint16_t offset, uint8_t maxLen) {
  char path[64];
  if (!storePathFor(kind, name, path, sizeof(path))) {
    storeReject();
    return;
  }
  storeRecoverPath(path);
  if (maxLen == 0 || maxLen > kStoreChunkMax) maxLen = kStoreChunkMax;
  uint16_t total = 0;
  uint8_t chunk[kStoreChunkMax];
  uint8_t chunkLen = 0;
  File file = SD.open(path, FILE_READ);
  if (file) {
    const uint32_t size = (uint32_t)file.size();
    total = size > 65535u ? 65535u : (uint16_t)size;
    if (offset < total) {
      file.seek(offset);
      const uint16_t remain = (uint16_t)(total - offset);
      chunkLen = (uint8_t)((remain < maxLen) ? remain : maxLen);
      file.read(chunk, chunkLen);
    }
    file.close();
  }
  const uint8_t payloadLen = (uint8_t)(5u + chunkLen);
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xC6);
  ESP32_SERIAL.write(payloadLen);
  ESP32_SERIAL.write((uint8_t)(total >> 8));
  ESP32_SERIAL.write((uint8_t)(total & 0xFF));
  ESP32_SERIAL.write((uint8_t)(offset >> 8));
  ESP32_SERIAL.write((uint8_t)(offset & 0xFF));
  ESP32_SERIAL.write(chunkLen);
  if (chunkLen) ESP32_SERIAL.write(chunk, chunkLen);
  ESP32_SERIAL.write(0xFE);
}

static void storeSendStat(uint8_t kind, const char* name) {
  char path[64];
  if (!storePathFor(kind, name, path, sizeof(path))) {
    storeReject();
    return;
  }
  storeRecoverPath(path);
  uint16_t total = 0;
  uint32_t crc = 0;
  File file = SD.open(path, FILE_READ);
  if (file) {
    const uint32_t size = (uint32_t)file.size();
    if (size > 0 && size <= kStoreFileMaxBytes) {
      total = (uint16_t)size;
      uint32_t got = 0;
      while (got < size) {
        const uint32_t n = file.read(g_storeWriteBuf + got, size - got);
        if (n == 0) break;
        got += n;
      }
      if (got == size) crc = storeCrc32(g_storeWriteBuf, size);
      else total = 0;
    }
    file.close();
  }
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xC6);
  ESP32_SERIAL.write((uint8_t)6);
  ESP32_SERIAL.write((uint8_t)(total >> 8));
  ESP32_SERIAL.write((uint8_t)(total & 0xFF));
  ESP32_SERIAL.write((uint8_t)(crc >> 24));
  ESP32_SERIAL.write((uint8_t)(crc >> 16));
  ESP32_SERIAL.write((uint8_t)(crc >> 8));
  ESP32_SERIAL.write((uint8_t)(crc));
  ESP32_SERIAL.write(0xFE);
}

void handleStoreFileCommand(const uint8_t* payload, uint16_t dataLen) {
  if (!payload || dataLen < 1 || !sdInitialized) {
    storeReject();
    return;
  }
  const uint8_t op = payload[0];
  uint16_t pos = 1;
  uint8_t kind = 0;
  char name[32];
  if (op == 1) {
    if (!storeReadName(payload, dataLen, &pos, &kind, name) || (uint16_t)(pos + 3) > dataLen) {
      storeReject();
      return;
    }
    const uint16_t offset = (uint16_t)(((uint16_t)payload[pos] << 8) | payload[pos + 1]);
    storeSendChunk(kind, name, offset, payload[pos + 2]);
    return;
  }
  if (op == 9) {
    if (!storeReadName(payload, dataLen, &pos, &kind, name)) {
      storeReject();
      return;
    }
    storeSendStat(kind, name);
    return;
  }
  if (op == 2) {
    if (!storeReadName(payload, dataLen, &pos, &kind, name) || (uint16_t)(pos + 2) > dataLen) {
      storeReject();
      return;
    }
    const uint16_t len = (uint16_t)(((uint16_t)payload[pos] << 8) | payload[pos + 1]);
    g_storeWriteGot = 0;
    if (len == 0 || len > kStoreFileMaxBytes ||
        (kind == 3 && !bankFileWriteLenValid(len))) {
      g_storeWriteLen = 0;
      storeReject();
      return;
    }
    g_storeWriteKind = kind;
    strncpy(g_storeWriteName, name, sizeof(g_storeWriteName) - 1);
    g_storeWriteName[sizeof(g_storeWriteName) - 1] = '\0';
    g_storeWriteLen = len;
    sendAck(0x25);
    return;
  }
  if (op == 3) {
    if (dataLen < 4 || g_storeWriteLen == 0) {
      storeReject();
      return;
    }
    const uint16_t offset = (uint16_t)(((uint16_t)payload[1] << 8) | payload[2]);
    const uint8_t n = payload[3];
    if (n == 0 || (uint16_t)(4 + n) > dataLen ||
        (uint32_t)offset + n > g_storeWriteLen) {
      storeReject();
      return;
    }
    memcpy(g_storeWriteBuf + offset, payload + 4, n);
    if ((uint16_t)(offset + n) > g_storeWriteGot) g_storeWriteGot = (uint16_t)(offset + n);
    sendAck(0x25);
    return;
  }
  if (op == 4) {
    if (g_storeWriteLen == 0 || g_storeWriteGot != g_storeWriteLen) {
      storeReject();
      return;
    }
    char path[64];
    char tmp[72];
    if (!storePathFor(g_storeWriteKind, g_storeWriteName, path, sizeof(path))) {
      storeReject();
      return;
    }
    if (g_storeWriteKind == 5 && !SD.exists("/poi_sync")) SD.mkdir("/poi_sync");
    if (g_storeWriteKind == 1 && !SD.exists(SD_IMAGE_DIR)) SD.mkdir(SD_IMAGE_DIR);
    if (g_storeWriteKind == 2 && !SD.exists(SD_PATTERN_DIR)) SD.mkdir(SD_PATTERN_DIR);
    if (g_storeWriteKind == 4 && !SD.exists(SD_SEQUENCE_DIR)) SD.mkdir(SD_SEQUENCE_DIR);
    snprintf(tmp, sizeof(tmp), "%s.sync", path);
    if (SD.exists(tmp)) SD.remove(tmp);
    File file = SD.open(tmp, FILE_WRITE);
    if (!file) {
      storeReject();
      return;
    }
    const size_t wrote = file.write(g_storeWriteBuf, g_storeWriteLen);
    file.close();
    if (wrote != g_storeWriteLen) {
      SD.remove(tmp);
      storeReject();
      return;
    }
    storeRecoverPath(path);
    char bak[72];
    storeBakPath(path, bak, sizeof(bak));
    const bool hadCurrent = SD.exists(path);
    bool movedToBak = false;
    if (hadCurrent) {
      if (SD.exists(bak) && !SD.remove(bak)) {
        SD.remove(tmp);
        storeReject();
        return;
      }
      if (!SD.rename(path, bak)) {
        SD.remove(tmp);
        storeReject();
        return;
      }
      movedToBak = true;
    }
    const bool installed = SD.rename(tmp, path);
    bool restored = false;
    if (!installed && movedToBak) restored = SD.rename(bak, path);
    if (!installed || !storeCommitKeepsPrevious(hadCurrent, movedToBak, installed, restored)) {
      if (SD.exists(tmp)) SD.remove(tmp);
      storeReject();
      return;
    }
    if (movedToBak && SD.exists(bak)) SD.remove(bak);
    if (g_storeWriteKind == 1) refreshImageCatalog();
    g_storeWriteLen = 0;
    sendAck(0x25);
    return;
  }
  if (op == 5) {
    if (!storeReadName(payload, dataLen, &pos, &kind, name)) {
      storeReject();
      return;
    }
    char path[64];
    if (!storePathFor(kind, name, path, sizeof(path)) || !storeRemoveStoredFile(path)) {
      storeReject();
      return;
    }
    if (kind == 1) refreshImageCatalog();
    sendAck(0x25);
    return;
  }
  if (op == 6) {
    if (dataLen < 3) {
      storeReject();
      return;
    }
    const uint8_t fromLen = payload[1];
    if (fromLen == 0 || fromLen > 31 || (uint16_t)(2 + fromLen + 1) > dataLen) {
      storeReject();
      return;
    }
    char from[32];
    memcpy(from, payload + 2, fromLen);
    from[fromLen] = '\0';
    const uint8_t toLen = payload[2 + fromLen];
    if (toLen == 0 || toLen > 31 || (uint16_t)(3 + fromLen + toLen) > dataLen) {
      storeReject();
      return;
    }
    char to[32];
    memcpy(to, payload + 3 + fromLen, toLen);
    to[toLen] = '\0';
    if (!storeNameOk(1, from, fromLen) || !storeNameOk(1, to, toLen)) {
      storeReject();
      return;
    }
    char src[64];
    char dst[64];
    storePathFor(1, from, src, sizeof(src));
    storePathFor(1, to, dst, sizeof(dst));
    if (!SD.exists(src) || SD.exists(dst) || !SD.rename(src, dst)) {
      storeReject();
      return;
    }
    if (strcmp(g_sdPlayId, from) == 0) {
      strncpy(g_sdPlayId, to, kImageIdMaxLen);
      g_sdPlayId[kImageIdMaxLen] = '\0';
    }
    refreshImageCatalog();
    sendAck(0x25);
    return;
  }
  storeReject();
}

void initSDCard() {
  Serial.print("Initializing SD card...");
  
  if (!SD.begin(BUILTIN_SDCARD)) {
    Serial.println("Failed!");
    Serial.println("Check that SD card is inserted");
    sdInitialized = false;
    return;
  }
  
  Serial.println("OK");
  sdInitialized = true;
  
  // Create image directory if it doesn't exist
  if (!SD.exists(SD_IMAGE_DIR)) {
    Serial.print("Creating directory: ");
    Serial.println(SD_IMAGE_DIR);
    SD.mkdir(SD_IMAGE_DIR);
  }
  
  // Create pattern directory if it doesn't exist
  if (!SD.exists(SD_PATTERN_DIR)) {
    Serial.print("Creating directory: ");
    Serial.println(SD_PATTERN_DIR);
    SD.mkdir(SD_PATTERN_DIR);
  }

  if (!SD.exists(SD_SEQUENCE_DIR)) {
    Serial.print("Creating directory: ");
    Serial.println(SD_SEQUENCE_DIR);
    SD.mkdir(SD_SEQUENCE_DIR);
  }

  if (!SD.exists(kBankDir)) {
    Serial.print("Creating directory: ");
    Serial.println(kBankDir);
    SD.mkdir(kBankDir);
  }
  
  Serial.println("SD Card: Ready");

  recoverBankFile();
  
  // Catalog the card. Pixel data stays on SD until a slot or bank
  // entry asks for it, so boot does not stall on every file.
  // Starter pictures are optional and are not written unless asked.
  autoLoadImagesFromSD();
  
  // Auto-load saved pattern preset from SD into RAM
  autoLoadPatternPreset();

  // Auto-load saved sequences. A missing file leaves the demo sequence.
  autoLoadSequencesFromSD();
}

// Scan /poi_images into the sorted catalog. Pixels stay on the card
// until showImageId() or a sequence slot asks for them.
void autoLoadImagesFromSD() {
  if (!sdInitialized) return;
  refreshImageCatalog();
  Serial.print("autoLoadImages: ");
  Serial.print(g_imageCatalogCount);
  Serial.println(" image(s) catalogued on SD");
}

// Auto-load the "default" pattern preset from SD on boot so patterns
// survive power cycles without requiring a manual load from the web UI.
void autoLoadPatternPreset() {
  if (!sdInitialized) return;
  
  char filepath[MAX_FILEPATH_LEN];
  snprintf(filepath, sizeof(filepath), "%s/default.pat", SD_PATTERN_DIR);
  
  if (!SD.exists(filepath)) {
    Serial.println("autoLoadPattern: no default.pat, skipping");
    return;
  }
  
  if (loadPatternPreset("default")) {
    Serial.println("autoLoadPattern: default preset restored from SD");
  } else {
    Serial.println("autoLoadPattern: failed to load default.pat");
  }
}

bool sequenceFileHasRecordSize(const char* path) {
  File file = SD.open(path, FILE_READ);
  if (!file) return false;
  const bool ok = ((uint32_t)file.size() == kSequenceFileBytes);
  file.close();
  return ok;
}

void recoverSequenceFile() {
  storeRecoverPath(SD_SEQUENCE_FILE);
  if (sequenceFileHasRecordSize(SD_SEQUENCE_FILE)) {
    if (SD.exists(SD_SEQUENCE_TMP)) SD.remove(SD_SEQUENCE_TMP);
    if (SD.exists(SD_SEQUENCE_BAK)) SD.remove(SD_SEQUENCE_BAK);
    return;
  }

  const char* source = nullptr;
  if (sequenceFileHasRecordSize(SD_SEQUENCE_TMP)) {
    source = SD_SEQUENCE_TMP;
  } else if (sequenceFileHasRecordSize(SD_SEQUENCE_BAK)) {
    source = SD_SEQUENCE_BAK;
  }
  if (!source) return;

  if (SD.exists(SD_SEQUENCE_FILE) && !SD.remove(SD_SEQUENCE_FILE)) {
    Serial.println("recoverSequences: failed to drop an incomplete default.seq");
    return;
  }
  if (!SD.rename(source, SD_SEQUENCE_FILE)) {
    Serial.println("recoverSequences: failed to restore default.seq");
    return;
  }
  Serial.println("recoverSequences: restored default.seq");
  if (SD.exists(SD_SEQUENCE_TMP)) SD.remove(SD_SEQUENCE_TMP);
  if (SD.exists(SD_SEQUENCE_BAK)) SD.remove(SD_SEQUENCE_BAK);
}

void autoLoadSequencesFromSD() {
  if (!sdInitialized) return;

  recoverSequenceFile();

  if (!SD.exists(SD_SEQUENCE_FILE)) {
    Serial.println("autoLoadSequences: no default.seq, keeping the demo sequence");
    return;
  }

  if (loadSequencesFromSD()) {
    Serial.println("autoLoadSequences: sequences restored from SD");
  } else {
    Serial.println("autoLoadSequences: failed to load default.seq");
  }
}

void saveSequencesToSD() {
  if (!sdInitialized) return;

  if (!SD.exists(SD_SEQUENCE_DIR)) {
    SD.mkdir(SD_SEQUENCE_DIR);
  }

  recoverSequenceFile();

  uint8_t fileBytes[kSequenceFileBytes];
  uint32_t written = 0;
  if (!sequenceSerialize(sequences, MAX_SEQUENCES, fileBytes, sizeof(fileBytes), &written)) {
    Serial.println("saveSequences: serialize failed");
    return;
  }

  // Write the new record beside the current file. Teensy FILE_WRITE appends,
  // so a leftover temp file is removed before this open.
  if (SD.exists(SD_SEQUENCE_TMP) && !SD.remove(SD_SEQUENCE_TMP)) {
    Serial.println("saveSequences: failed to clear default.tmp");
    return;
  }

  File file = SD.open(SD_SEQUENCE_TMP, FILE_WRITE);
  if (!file) {
    Serial.println("saveSequences: failed to create default.tmp");
    return;
  }
  const size_t wrote = file.write(fileBytes, written);
  file.close();
  if (wrote != written) {
    SD.remove(SD_SEQUENCE_TMP);
    Serial.println("saveSequences: short write");
    return;
  }

  // Keep the last good record until the new file is in place.
  if (SD.exists(SD_SEQUENCE_BAK) && !SD.remove(SD_SEQUENCE_BAK)) {
    SD.remove(SD_SEQUENCE_TMP);
    Serial.println("saveSequences: failed to clear default.bak");
    return;
  }
  if (SD.exists(SD_SEQUENCE_FILE) && !SD.rename(SD_SEQUENCE_FILE, SD_SEQUENCE_BAK)) {
    SD.remove(SD_SEQUENCE_TMP);
    Serial.println("saveSequences: failed to keep the previous default.seq");
    return;
  }
  if (!SD.rename(SD_SEQUENCE_TMP, SD_SEQUENCE_FILE)) {
    if (SD.exists(SD_SEQUENCE_BAK)) {
      SD.rename(SD_SEQUENCE_BAK, SD_SEQUENCE_FILE);
    }
    if (SD.exists(SD_SEQUENCE_TMP)) SD.remove(SD_SEQUENCE_TMP);
    Serial.println("saveSequences: failed to install default.seq");
    return;
  }
  if (SD.exists(SD_SEQUENCE_BAK)) {
    SD.remove(SD_SEQUENCE_BAK);
  }
  Serial.println("Sequences saved to /poi_sequences/default.seq");
}

bool loadSequencesFromSD() {
  File file = SD.open(SD_SEQUENCE_FILE, FILE_READ);
  if (!file) {
    Serial.println("loadSequences: failed to open default.seq");
    return false;
  }

  if ((uint32_t)file.size() != kSequenceFileBytes) {
    Serial.println("loadSequences: default.seq size is not a SEQ1 record");
    file.close();
    return false;
  }

  uint8_t fileBytes[kSequenceFileBytes];
  const int got = file.read(fileBytes, kSequenceFileBytes);
  file.close();
  if (got != (int)kSequenceFileBytes) {
    Serial.println("loadSequences: short read");
    return false;
  }

  SequenceRecord loaded[MAX_SEQUENCES];
  if (!sequenceDeserialize(fileBytes, kSequenceFileBytes, loaded, MAX_SEQUENCES)) {
    Serial.println("loadSequences: default.seq is not a valid SEQ1 file");
    return false;
  }

  for (int i = 0; i < MAX_SEQUENCES; i++) {
    sequences[i] = loaded[i];
  }
  return true;
}

void saveImageToSD() {
  // Protocol: 0xFF 0x20 len filename_len [filename] img_index 0xFE
  // Save the specified image slot to SD card with given filename
  
  uint8_t filenameLen = cmdBuffer[3];
  if (filenameLen == 0 || filenameLen > MAX_FILENAME_LEN) {
    Serial.println("Invalid filename length");
    sendAck(0x20);
    return;
  }
  
  // Extract filename
  char filename[MAX_FILENAME_LEN + 1];
  memcpy(filename, &cmdBuffer[4], filenameLen);
  filename[filenameLen] = '\0';
  
  // Get image index
  uint8_t imgIndex = cmdBuffer[4 + filenameLen];
  
  POVImage* src = nullptr;
  if (imgIndex < kDemoImageSlotCount && images[imgIndex].active) {
    src = &images[imgIndex];
  } else if (g_sdPlay.active) {
    src = &g_sdPlay;
  }
  if (src == nullptr) {
    Serial.println("Invalid image index");
    sendAck(0x20);
    return;
  }

  char stem[kImageIdMaxLen + 1];
  if (!imageStemFromFilename(filename, stem, sizeof(stem))) {
    Serial.println("Invalid image id");
    sendAck(0x20);
    return;
  }
  
  char filepath[MAX_FILEPATH_LEN];
  imagePathForId(stem, filepath, sizeof(filepath));
  
  Serial.print("Saving image to: ");
  Serial.println(filepath);

  if (!writeNativePov(filepath, *src)) {
    Serial.println("Failed to create file");
    sendAck(0x20);
    return;
  }
  refreshImageCatalog();
  Serial.println("Image saved successfully");
  sendAck(0x20);
}

void loadImageFromSD() {
  // Protocol: 0xFF 0x24 dataLen [filenameLen] [filename] [imgIndex] 0xFE
  // Load image from SD card into the specified slot
  // cmdBuffer[3] = filenameLen, cmdBuffer[4..] = filename bytes
  
  uint8_t filenameLen = cmdBuffer[3];
  if (filenameLen == 0 || filenameLen > MAX_FILENAME_LEN) {
    Serial.println("Invalid filename length");
    sendAck(0x24);
    return;
  }
  
  // Extract filename from cmdBuffer[4] onwards
  char filename[MAX_FILENAME_LEN + 1];
  memcpy(filename, &cmdBuffer[4], filenameLen);
  filename[filenameLen] = '\0';
  
  uint8_t imgIndex = cmdBuffer[4 + filenameLen];
  (void)imgIndex;

  char stem[kImageIdMaxLen + 1];
  if (!imageStemFromFilename(filename, stem, sizeof(stem))) {
    Serial.println("Invalid image id");
    sendAck(0x24);
    return;
  }
  
  Serial.print("Loading image from SD: ");
  Serial.println(stem);

  if (!showImageId(stem)) {
    Serial.println("Image load failed");
    sendAck(0x24);
    return;
  }
  currentMode = 1;
  currentIndex = imgIndex;
  clearBankEntry();
  stopDefaultShow();
  Serial.print("Image loaded successfully (");
  Serial.print(g_sdPlay.width);
  Serial.print("x");
  Serial.print(g_sdPlay.height);
  Serial.println(")");
  sendAck(0x24);
}

void listSDImages() {
  // Protocol: 0xFF 0x21 0 0xFE
  // Response: 0xFF 0xCC count [name1_len name1 ...] 0xFE
  // Names are sorted stems so slot 5 is catalog[0].
  
  Serial.println("Listing SD images...");
  refreshImageCatalog();
  
  Serial.print("Found ");
  Serial.print(g_imageCatalogCount);
  Serial.println(" images");
  
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xCC);
  ESP32_SERIAL.write(g_imageCatalogCount);
  
  for (uint8_t i = 0; i < g_imageCatalogCount; i++) {
    uint8_t nameLen = (uint8_t)strlen(g_imageCatalog[i]);
    ESP32_SERIAL.write(nameLen);
    ESP32_SERIAL.write(g_imageCatalog[i], nameLen);
  }
  
  ESP32_SERIAL.write(0xFE);
}

void deleteSDImage() {
  // Protocol: 0xFF 0x22 dataLen [filenameLen] [filename] 0xFE
  // cmdBuffer[3] = filenameLen, cmdBuffer[4..] = filename bytes
  
  uint8_t filenameLen = cmdBuffer[3];
  if (filenameLen == 0 || filenameLen > MAX_FILENAME_LEN) {
    Serial.println("Invalid filename length");
    ESP32_SERIAL.write(0xFF);
    ESP32_SERIAL.write(0xAB);
    ESP32_SERIAL.write(0x22);
    ESP32_SERIAL.write(0xFE);
    return;
  }
  
  // Extract filename from cmdBuffer[4] onwards
  char filename[MAX_FILENAME_LEN + 1];
  memcpy(filename, &cmdBuffer[4], filenameLen);
  filename[filenameLen] = '\0';
  char stem[kImageIdMaxLen + 1];
  if (!imageStemFromFilename(filename, stem, sizeof(stem))) {
    ESP32_SERIAL.write(0xFF);
    ESP32_SERIAL.write(0xAB);
    ESP32_SERIAL.write(0x22);
    ESP32_SERIAL.write(0xFE);
    return;
  }
  
  // Build full path
  char filepath[MAX_FILEPATH_LEN];
  snprintf(filepath, sizeof(filepath), "%s/%s.pov", SD_IMAGE_DIR, stem);
  
  Serial.print("Deleting image: ");
  Serial.println(filepath);
  
  if (storeRemoveStoredFile(filepath)) {
    Serial.println("Image deleted successfully");
    refreshImageCatalog();
    sendAck(0x22);
  } else {
    Serial.println("Failed to delete image");
    ESP32_SERIAL.write(0xFF);
    ESP32_SERIAL.write(0xAB);
    ESP32_SERIAL.write(0x22);
    ESP32_SERIAL.write(0xFE);
  }
}

void sendSDInfo() {
  // Protocol: 0xFF 0x23 0 0xFE
  // Response: 0xFF 0xDD [present:1][totalSpace:8][freeSpace:8] 0xFE
  
  Serial.println("Sending SD card info...");
  
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xDD);  // SD info response marker
  
  // Get card info using Teensy SD library methods
  uint64_t totalSpace = SD.totalSize();
  uint64_t usedSpace = SD.usedSize();
  bool present = (totalSpace > 0);
  uint64_t freeSpace = present ? (totalSpace - usedSpace) : 0;
  
  // Present flag
  ESP32_SERIAL.write(present ? (uint8_t)1 : (uint8_t)0);
  
  // Total space (8 bytes, big-endian)
  for (int i = 7; i >= 0; i--) {
    ESP32_SERIAL.write((uint8_t)((totalSpace >> (i * 8)) & 0xFF));
  }
  
  // Free space (8 bytes, big-endian)
  for (int i = 7; i >= 0; i--) {
    ESP32_SERIAL.write((uint8_t)((freeSpace >> (i * 8)) & 0xFF));
  }
  
  ESP32_SERIAL.write(0xFE);
  
  Serial.print("SD Info: present=");
  Serial.print(present);
  Serial.print(" total=");
  Serial.print((uint32_t)(totalSpace / 1048576));
  Serial.print("MB free=");
  Serial.print((uint32_t)(freeSpace / 1048576));
  Serial.println("MB");
}

// ==================== PATTERN PRESET FUNCTIONS ====================
#define PATTERN_FILE_MAGIC 0x50415431  // "PAT1" in hex

bool savePatternPreset(const char* presetName) {
  // Save all active patterns to a preset file
  
  // Create pattern directory if it doesn't exist
  if (!SD.exists(SD_PATTERN_DIR)) {
    SD.mkdir(SD_PATTERN_DIR);
  }
  
  // Build full path
  char filepath[MAX_FILEPATH_LEN];
  snprintf(filepath, sizeof(filepath), "%s/%s.pat", SD_PATTERN_DIR, presetName);
  
  Serial.print("Saving pattern preset to: ");
  Serial.println(filepath);
  
  // Open file for writing
  File file = SD.open(filepath, FILE_WRITE);
  if (!file) {
    Serial.println("Failed to create pattern file");
    return false;
  }
  
  // Write magic number
  uint32_t magic = PATTERN_FILE_MAGIC;
  file.write((uint8_t*)&magic, sizeof(magic));
  
  // Write number of patterns
  file.write(MAX_PATTERNS);
  
  // Write each pattern
  for (int i = 0; i < MAX_PATTERNS; i++) {
    Pattern& pat = patterns[i];
    file.write(pat.active ? 1 : 0);
    file.write(pat.type);
    file.write(pat.color1.r);
    file.write(pat.color1.g);
    file.write(pat.color1.b);
    file.write(pat.color2.r);
    file.write(pat.color2.g);
    file.write(pat.color2.b);
    file.write(pat.speed);
  }
  
  file.close();
  Serial.println("Pattern preset saved successfully");
  return true;
}

bool loadPatternPreset(const char* presetName) {
  // Load patterns from a preset file
  
  // Build full path
  char filepath[MAX_FILEPATH_LEN];
  snprintf(filepath, sizeof(filepath), "%s/%s.pat", SD_PATTERN_DIR, presetName);
  
  Serial.print("Loading pattern preset from: ");
  Serial.println(filepath);
  
  // Open file for reading
  File file = SD.open(filepath, FILE_READ);
  if (!file) {
    Serial.println("Failed to open pattern file");
    return false;
  }
  
  // Validate minimum file size: magic(4) + patCount(1) = 5 bytes (0 patterns is valid)
  const uint32_t MIN_FILE_SIZE = 4 + 1;
  if ((uint32_t)file.size() < MIN_FILE_SIZE) {
    Serial.println("Pattern file too short");
    file.close();
    return false;
  }
  
  // Read and verify magic number
  uint32_t magic = 0;
  if (file.read((uint8_t*)&magic, sizeof(magic)) != (int)sizeof(magic)) {
    Serial.println("Failed to read pattern file magic");
    file.close();
    return false;
  }
  if (magic != PATTERN_FILE_MAGIC) {
    Serial.println("Invalid pattern file format");
    file.close();
    return false;
  }
  
  // Read number of patterns
  int patCountRaw = file.read();
  if (patCountRaw < 0) {
    Serial.println("Failed to read pattern count");
    file.close();
    return false;
  }
  uint8_t patCount = (uint8_t)patCountRaw;
  
  // Validate that the file holds all declared patterns (9 bytes each)
  uint32_t requiredSize = 4UL + 1UL + (uint32_t)patCount * 9UL;
  if ((uint32_t)file.size() < requiredSize) {
    Serial.println("Pattern file truncated");
    file.close();
    return false;
  }
  
  // Read each pattern (up to our MAX_PATTERNS)
  for (int i = 0; i < patCount && i < MAX_PATTERNS; i++) {
    Pattern& pat = patterns[i];
    int fActive = file.read(), fType = file.read();
    int fR1 = file.read(), fG1 = file.read(), fB1 = file.read();
    int fR2 = file.read(), fG2 = file.read(), fB2 = file.read();
    int fSpeed = file.read();
    if (fActive < 0 || fType < 0 || fR1 < 0 || fG1 < 0 || fB1 < 0 ||
        fR2 < 0 || fG2 < 0 || fB2 < 0 || fSpeed < 0) {
      Serial.println("Short read while loading pattern fields");
      file.close();
      return false;
    }
    pat.active  = (fActive != 0);
    pat.type    = (uint8_t)fType;
    pat.color1.r = (uint8_t)fR1;
    pat.color1.g = (uint8_t)fG1;
    pat.color1.b = (uint8_t)fB1;
    pat.color2.r = (uint8_t)fR2;
    pat.color2.g = (uint8_t)fG2;
    pat.color2.b = (uint8_t)fB2;
    pat.speed   = (uint8_t)fSpeed;
  }
  
  file.close();
  Serial.println("Pattern preset loaded successfully");
  return true;
}

void listPatternPresets() {
  // List all pattern preset files on SD card
  storeRecoverInterrupted(SD_PATTERN_DIR);
  
  if (!SD.exists(SD_PATTERN_DIR)) {
    Serial.println("No pattern presets directory");
    ESP32_SERIAL.write(0xFF);
    ESP32_SERIAL.write(0xCD);
    ESP32_SERIAL.write((uint8_t)0);
    ESP32_SERIAL.write(0xFE);
    return;
  }
  
  File root = SD.open(SD_PATTERN_DIR);
  if (!root) {
    Serial.println("Failed to open pattern directory");
    return;
  }
  
  char filenames[MAX_SD_FILES][MAX_FILENAME_LEN];
  int count = 0;
  
  while (count < MAX_SD_FILES) {
    File entry = root.openNextFile();
    if (!entry) break;
    
    String name = entry.name();
    if (name.endsWith(".pat")) {
      // Remove extension and store
      name = name.substring(0, name.length() - 4);
      strncpy(filenames[count], name.c_str(), MAX_FILENAME_LEN - 1);
      filenames[count][MAX_FILENAME_LEN - 1] = '\0';
      count++;
      Serial.print("Found preset: ");
      Serial.println(filenames[count - 1]);
    }
    entry.close();
  }
  root.close();
  
  Serial.print("Total pattern presets: ");
  Serial.println(count);
  
  // Send list to ESP32 — framing: 0xFF 0xCD [count][nameLen][name...]...0xFE
  // (0xFF prefix so readTeensyResponse(0xCD,...) on the ESP32 can find it)
  ESP32_SERIAL.write(0xFF);
  ESP32_SERIAL.write(0xCD);  // Pattern list response
  ESP32_SERIAL.write(count);
  
  for (int i = 0; i < count; i++) {
    uint8_t nameLen = strlen(filenames[i]);
    ESP32_SERIAL.write(nameLen);
    ESP32_SERIAL.write(filenames[i], nameLen);
  }
  
  ESP32_SERIAL.write(0xFE);
}

void handlePatternSDCommand() {
  // Protocol for pattern commands:
  // Save: 0xFF 0x30 len 0x01 name_len [name] 0xFE
  // Load: 0xFF 0x30 len 0x02 name_len [name] 0xFE
  // List: 0xFF 0x30 len 0x03 0xFE
  // Delete: 0xFF 0x30 len 0x04 name_len [name] 0xFE
  
  uint8_t subCmd = cmdBuffer[3];
  
  switch (subCmd) {
    case 0x01: {  // Save
      uint8_t nameLen = cmdBuffer[4];
      if (nameLen == 0 || nameLen >= MAX_FILENAME_LEN) {
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xAB);
        ESP32_SERIAL.write(0x30);
        ESP32_SERIAL.write(0xFE);
        break;
      }
      {
        char name[MAX_FILENAME_LEN];
        memcpy(name, &cmdBuffer[5], nameLen);
        name[nameLen] = '\0';
        if (!savePatternPreset(name)) {
          ESP32_SERIAL.write(0xFF);
          ESP32_SERIAL.write(0xAB);
          ESP32_SERIAL.write(0x30);
          ESP32_SERIAL.write(0xFE);
          break;
        }
      }
      sendAck(0x30);
      break;
    }
    case 0x02: {  // Load
      uint8_t nameLen = cmdBuffer[4];
      if (nameLen > 0 && nameLen < MAX_FILENAME_LEN) {
        char name[MAX_FILENAME_LEN];
        memcpy(name, &cmdBuffer[5], nameLen);
        name[nameLen] = '\0';
        loadPatternPreset(name);
      }
      sendAck(0x30);
      break;
    }
    case 0x03:  // List
      listPatternPresets();
      break;
    case 0x04: {  // Delete
      uint8_t nameLen = cmdBuffer[4];
      if (nameLen == 0 || nameLen >= MAX_FILENAME_LEN) {
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xAB);
        ESP32_SERIAL.write(0x30);
        ESP32_SERIAL.write(0xFE);
        break;
      }
      char name[MAX_FILENAME_LEN];
      memcpy(name, &cmdBuffer[5], nameLen);
      name[nameLen] = '\0';
      char filepath[MAX_FILEPATH_LEN];
      snprintf(filepath, sizeof(filepath), "%s/%s.pat", SD_PATTERN_DIR, name);
      if (!storeRemoveStoredFile(filepath)) {
        ESP32_SERIAL.write(0xFF);
        ESP32_SERIAL.write(0xAB);
        ESP32_SERIAL.write(0x30);
        ESP32_SERIAL.write(0xFE);
        break;
      }
      Serial.print("Deleted pattern preset: ");
      Serial.println(name);
      sendAck(0x30);
      break;
    }
    default:
      Serial.println("Unknown pattern SD command");
      sendAck(0x30);
  }
}

#else

void serviceImagePreload() {}
void startImagePreload(const char* id) {
  (void)id;
}
void cancelImagePreload() {}
bool loadImageIdInto(const char* id, POVImage& dest) {
  (void)id;
  (void)dest;
  return false;
}
bool showImageId(const char* id) {
  (void)id;
  return false;
}
bool showImageSlot(uint8_t slot) {
  g_displayFromSdPlay = false;
  return slot < MAX_IMAGES && images[slot].active;
}
void refreshImageCatalog() {}
bool persistImageToSd(const char* id, const POVImage& img) {
  (void)id;
  (void)img;
  return false;
}
bool persistPlayImageToSd(const char* id) {
  (void)id;
  return false;
}
void installStarterImages() {}
void recoverBankFile() {}
#endif  // SD_SUPPORT
