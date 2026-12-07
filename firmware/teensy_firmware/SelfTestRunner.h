/*
 * Hardware bring-up sequence for the Teensy sketch.
 *
 * Included from teensy_firmware.ino after the globals and after
 * applyBatteryBrightness(). This file must not call pinMode or
 * digitalWrite on BUCK_EN_PIN. The cutoff path in the sketch is the
 * only place that drives that pin low.
 */

#ifndef SELF_TEST_RUNNER_H
#define SELF_TEST_RUNNER_H

#include <string.h>

#include "SelfTestLogic.h"

void applyBatteryBrightness();

class SelfTestRunner {
public:
  bool running() const { return m_phase != PhaseIdle && m_phase != PhaseDone; }
  const SelfTestReport& report() const { return m_report; }

  void pollUsb() {
    while (Serial.available() > 0) {
      const char c = (char)Serial.read();
      if (c == '\n' || c == '\r') {
        m_usbLine[m_usbLen] = 0;
        if (strcmp(m_usbLine, "selftest") == 0) start(0, false);
        m_usbLen = 0;
      } else if ((size_t)m_usbLen + 1 < sizeof(m_usbLine)) {
        m_usbLine[m_usbLen++] = c;
      }
    }
  }

  void start(uint8_t token, bool fromUart) {
    if (running()) return;
    memset(&m_report, 0, sizeof(m_report));
    m_report.running = true;
    m_report.token = token;
    m_report.uart = fromUart ? kSelfTestPass : kSelfTestFail;
    m_report.ledBrightness = kSelfTestBrightness;
    m_report.buckDriven = false;
    m_ledIndex = 0;
    m_colorStep = 0;
    m_painted = false;
    m_phaseStartMs = millis();
    m_phase = PhaseI2c;
    publish("i2c");
  }

  void tick(uint32_t nowMs) {
    if (!running()) return;
    if (g_battery.i2cBusy() && m_phase != PhaseLed && m_phase != PhaseUart && m_phase != PhaseSd && m_phase != PhaseBuck) {
      return;
    }
    switch (m_phase) {
      case PhaseI2c:
        runI2c();
        break;
      case PhaseIna:
        runIna(nowMs);
        break;
      case PhaseGyro:
        runGyro();
        break;
      case PhaseLed:
        runLed(nowMs);
        break;
      case PhaseUart:
        publish("uart");
        m_phase = PhaseSd;
        break;
      case PhaseSd:
        runSd();
        break;
      case PhaseBuck:
        finish(nowMs);
        break;
      default:
        break;
    }
  }

private:
  enum Phase : uint8_t {
    PhaseIdle,
    PhaseI2c,
    PhaseIna,
    PhaseGyro,
    PhaseLed,
    PhaseUart,
    PhaseSd,
    PhaseBuck,
    PhaseDone
  };

  SelfTestReport m_report;
  Phase m_phase = PhaseIdle;
  uint32_t m_phaseStartMs = 0;
  uint8_t m_ledIndex = 0;
  uint8_t m_colorStep = 0;
  bool m_painted = false;
  char m_usbLine[16];
  uint8_t m_usbLen = 0;

  static bool probeAddress(uint8_t address) {
    Wire.beginTransmission(address);
    return Wire.endTransmission() == 0;
  }

  static bool readDevice(uint8_t address, uint8_t reg, uint8_t* dest, uint8_t count) {
    Wire.beginTransmission(address);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0) return false;
    if (Wire.requestFrom(address, count) != count) return false;
    for (uint8_t i = 0; i < count; i++) {
      if (Wire.available() <= 0) return false;
      dest[i] = (uint8_t)Wire.read();
    }
    return true;
  }

  void publish(const char* /*step*/) {
    char lines[700];
    formatSelfTestLines(m_report, lines, sizeof(lines));
    Serial.print(lines);
    uint8_t payload[kSelfTestPayloadBytes];
    encodeSelfTestReport(m_report, payload);
    ESP32_SERIAL.write(0xFF);
    ESP32_SERIAL.write(kSelfTestMarker);
    ESP32_SERIAL.write(kSelfTestPayloadBytes);
    ESP32_SERIAL.write(payload, kSelfTestPayloadBytes);
    ESP32_SERIAL.write(0xFE);
  }

  void runI2c() {
    const bool ina = probeAddress(kSelfTestInaAddress);
    const bool gyro = probeAddress(kSelfTestGyroAddress);
    m_report.i2cIna = ina ? kSelfTestPass : kSelfTestFail;
    m_report.i2cGyro = gyro ? kSelfTestPass : kSelfTestFail;
    Serial.print("SELFTEST i2c scan");
    for (uint8_t address = 0x03; address < 0x78; address++) {
      if (address == kSelfTestInaAddress || address == kSelfTestGyroAddress) continue;
      if (!probeAddress(address)) continue;
      Serial.print(" also 0x");
      if (address < 0x10) Serial.print("0");
      Serial.print(address, HEX);
    }
    Serial.println();
    publish("i2c");
    m_phase = PhaseIna;
    m_phaseStartMs = millis();
  }

  void runIna(uint32_t nowMs) {
    if (!g_battery.isPresent()) {
      m_report.ina = kSelfTestFail;
      publish("ina");
      m_phase = PhaseGyro;
      return;
    }
    if (!g_battery.hasSample()) {
      if (nowMs - m_phaseStartMs < 1500) return;
      m_report.ina = kSelfTestFail;
      publish("ina");
      m_phase = PhaseGyro;
      return;
    }
    int16_t shuntMv = 0;
    const bool shuntOk = g_battery.readShuntMillivolts(shuntMv);
    const float volts = g_battery.voltage();
    const float amps = g_battery.current();
    int bus = (int)(volts * 100.0f + (volts < 0 ? -0.5f : 0.5f));
    int current = (int)(amps * 1000.0f + (amps < 0 ? -0.5f : 0.5f));
    if (bus > 32767) bus = 32767;
    if (bus < -32768) bus = -32768;
    if (current > 32767) current = 32767;
    if (current < -32768) current = -32768;
    m_report.busCentiVolts = (int16_t)bus;
    m_report.currentMa = (int16_t)current;
    m_report.shuntMv = shuntOk ? shuntMv : (int16_t)(kSelfTestShuntLimitMv + 1);
    m_report.ina = (shuntOk && selfTestInaReadingSane(m_report.busCentiVolts, m_report.currentMa, m_report.shuntMv))
        ? kSelfTestPass
        : kSelfTestFail;
    publish("ina");
    m_phase = PhaseGyro;
  }

  void runGyro() {
    uint8_t who = 0;
    uint8_t raw[2] = {0, 0};
    const bool whoOk = readDevice(kSelfTestGyroAddress, MPU6050_REG_WHO_AM_I, &who, 1);
    // GYRO_ZOUT_H is two registers after the X and Y pairs.
    const bool zOk = readDevice(kSelfTestGyroAddress, (uint8_t)(MPU6050_REG_GYRO_XOUT_H + 4), raw, 2);
    m_report.whoAmI = whoOk ? who : 0;
    if (zOk) {
      const int16_t counts = (int16_t)(((uint16_t)raw[0] << 8) | raw[1]);
      m_report.gyroZDps10 = (int16_t)(((int32_t)counts * 100) / 164);
    }
    m_report.gyro = (whoOk && zOk && selfTestWhoAmIMatches(who)) ? kSelfTestPass : kSelfTestFail;
    publish("gyro");
    m_phase = PhaseLed;
    m_phaseStartMs = millis();
    m_painted = false;
  }

  void paint(const CRGB& color, int onlyIndex) {
    FastLED.setBrightness(kSelfTestBrightness);
    fill_solid(leds, NUM_LEDS, CRGB::Black);
    if (onlyIndex >= 0 && onlyIndex < NUM_LEDS) leds[onlyIndex] = color;
    else fill_solid(leds, NUM_LEDS, color);
    FastLED.show();
  }

  void runLed(uint32_t nowMs) {
    if (g_battery.cutoffLatched()) {
      FastLED.clear();
      FastLED.show();
      m_report.led = kSelfTestFail;
      m_report.ledBrightness = kSelfTestBrightness;
      publish("led");
      m_phase = PhaseUart;
      return;
    }
    const uint32_t holdMs = (m_ledIndex < NUM_LEDS) ? 40 : 180;
    if (!m_painted || (nowMs - m_phaseStartMs) >= holdMs) {
      if (m_painted) {
        if (m_ledIndex < NUM_LEDS) m_ledIndex++;
        else m_colorStep++;
      }
      m_painted = true;
      m_phaseStartMs = nowMs;
      if (m_ledIndex < NUM_LEDS) {
        paint(CRGB::White, m_ledIndex);
        return;
      }
      if (m_colorStep == 0) {
        paint(CRGB::Red, -1);
        return;
      }
      if (m_colorStep == 1) {
        paint(CRGB::Green, -1);
        return;
      }
      if (m_colorStep == 2) {
        paint(CRGB::Blue, -1);
        return;
      }
      FastLED.clear();
      FastLED.show();
      applyBatteryBrightness();
      m_report.led = selfTestBrightnessLegal(kSelfTestBrightness) ? kSelfTestPass : kSelfTestFail;
      m_report.ledBrightness = kSelfTestBrightness;
      publish("led");
      m_phase = PhaseUart;
    }
  }

  void runSd() {
#ifdef SD_SUPPORT
    bool mounted = sdInitialized;
    if (!mounted) {
      mounted = SD.begin(BUILTIN_SDCARD);
      sdInitialized = mounted;
    }
    bool read = false;
    if (mounted) {
      File root = SD.open("/");
      if (root) {
        File entry = root.openNextFile();
        if (entry) entry.close();
        root.close();
        read = true;
      }
    }
    m_report.sd = read ? kSelfTestPass : kSelfTestFail;
#else
    m_report.sd = kSelfTestFail;
#endif
    publish("sd");
    m_phase = PhaseBuck;
  }

  void finish(uint32_t nowMs) {
    (void)nowMs;
    int cutoff = (int)(g_battery.cutoffVolts() * 100.0f + 0.5f);
    if (cutoff < 0) cutoff = 0;
    if (cutoff > 65535) cutoff = 65535;
    m_report.cutoffCentiVolts = (uint16_t)cutoff;
    m_report.cutoffEnabled = g_battery.cutoffEnabled();
    m_report.cutoffLatched = g_battery.cutoffLatched();
    m_report.buckDriven = false;
    m_report.running = false;
    m_phase = PhaseDone;
    publish("done");
  }
};

static SelfTestRunner g_selfTest;

#endif
