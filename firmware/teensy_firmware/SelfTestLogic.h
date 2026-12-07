/*
 * Bring-up self-test results. No Arduino types, so the native tests can
 * run the pass/fail rules. The Teensy sketch fills a SelfTestReport and
 * the ESP32 decodes the same 24 bytes.
 *
 * The self-test must not drive BUCK_EN_PIN. buckDriven stays 0 unless a
 * caller admits that it did, and that admission fails the run.
 * ledBrightness must stay at or under MAX_BRIGHTNESS.
 */

#ifndef SELF_TEST_LOGIC_H
#define SELF_TEST_LOGIC_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "LedPower.h"

static const uint8_t kSelfTestCommand = 0x17;
static const uint8_t kSelfTestMarker = 0xB4;
static const uint8_t kSelfTestPayloadBytes = 24;
static const uint8_t kSelfTestInaAddress = 0x40;
static const uint8_t kSelfTestGyroAddress = 0x68;
static const uint8_t kSelfTestWhoAmI = 0x68;
// One-LED walk, then red, green, and blue. Well under the 199 cap.
static const uint8_t kSelfTestBrightness = 16;

// INA219 bus range is 32 V. 0.50 V to 26.00 V rejects an open or a
// saturated register and still accepts a 5 V bench feed on the shunt.
static const int16_t kSelfTestBusMinCentiVolts = 50;
static const int16_t kSelfTestBusMaxCentiVolts = 2600;
// 0.1 ohm shunt, PGA ±320 mV, about ±3.2 A.
static const int16_t kSelfTestCurrentLimitMa = 3200;
static const int16_t kSelfTestShuntLimitMv = 320;

static const uint8_t kSelfTestPending = 0;
static const uint8_t kSelfTestPass = 1;
static const uint8_t kSelfTestFail = 2;

static_assert(kSelfTestBrightness <= MAX_BRIGHTNESS, "self-test brightness is under the cap");
static_assert((FULL_WHITE_MILLIAMPS * kSelfTestBrightness) / 255u <= LED_MAX_CURRENT_MA,
              "self-test full white stays under 3 A");
static_assert(kSelfTestPayloadBytes == 24, "self-test payload fits in one length byte");

struct SelfTestReport {
  bool running;
  uint8_t i2cIna;
  uint8_t i2cGyro;
  uint8_t ina;
  int16_t busCentiVolts;
  int16_t currentMa;
  int16_t shuntMv;
  uint8_t whoAmI;
  uint8_t gyro;
  int16_t gyroZDps10;
  uint8_t led;
  uint8_t ledBrightness;
  uint8_t uart;
  uint8_t sd;
  uint16_t cutoffCentiVolts;
  bool cutoffEnabled;
  bool cutoffLatched;
  bool buckDriven;
  uint8_t token;
};

inline bool selfTestInaReadingSane(int16_t busCentiVolts, int16_t currentMa, int16_t shuntMv) {
  if (busCentiVolts < kSelfTestBusMinCentiVolts || busCentiVolts > kSelfTestBusMaxCentiVolts) return false;
  if (currentMa < -kSelfTestCurrentLimitMa || currentMa > kSelfTestCurrentLimitMa) return false;
  if (shuntMv < -kSelfTestShuntLimitMv || shuntMv > kSelfTestShuntLimitMv) return false;
  return true;
}

inline bool selfTestWhoAmIMatches(uint8_t who) {
  return who == kSelfTestWhoAmI;
}

inline bool selfTestBrightnessLegal(uint8_t brightness) {
  return brightness <= MAX_BRIGHTNESS && fullWhiteMilliAmps(brightness) <= LED_MAX_CURRENT_MA;
}

inline bool selfTestPassed(const SelfTestReport& report) {
  if (report.running || report.buckDriven) return false;
  if (!selfTestBrightnessLegal(report.ledBrightness)) return false;
  return report.i2cIna == kSelfTestPass
      && report.i2cGyro == kSelfTestPass
      && report.ina == kSelfTestPass
      && report.gyro == kSelfTestPass
      && report.led == kSelfTestPass
      && report.uart == kSelfTestPass
      && report.sd == kSelfTestPass;
}

inline void encodeSelfTestReport(const SelfTestReport& report, uint8_t out[kSelfTestPayloadBytes]) {
  out[0] = report.running ? 1 : 0;
  if (report.running) out[1] = kSelfTestPending;
  else out[1] = selfTestPassed(report) ? kSelfTestPass : kSelfTestFail;
  out[2] = report.i2cIna;
  out[3] = report.i2cGyro;
  out[4] = report.ina;
  out[5] = (uint8_t)((uint16_t)report.busCentiVolts >> 8);
  out[6] = (uint8_t)report.busCentiVolts;
  out[7] = (uint8_t)((uint16_t)report.currentMa >> 8);
  out[8] = (uint8_t)report.currentMa;
  out[9] = (uint8_t)((uint16_t)report.shuntMv >> 8);
  out[10] = (uint8_t)report.shuntMv;
  out[11] = report.whoAmI;
  out[12] = report.gyro;
  out[13] = (uint8_t)((uint16_t)report.gyroZDps10 >> 8);
  out[14] = (uint8_t)report.gyroZDps10;
  out[15] = report.led;
  out[16] = report.ledBrightness;
  out[17] = report.uart;
  out[18] = report.sd;
  out[19] = (uint8_t)(report.cutoffCentiVolts >> 8);
  out[20] = (uint8_t)report.cutoffCentiVolts;
  out[21] = (uint8_t)((report.cutoffEnabled ? 1 : 0) | (report.cutoffLatched ? 2 : 0));
  out[22] = report.buckDriven ? 1 : 0;
  out[23] = report.token;
}

inline bool decodeSelfTestReport(const uint8_t* in, size_t len, SelfTestReport& report) {
  if (in == 0 || len < kSelfTestPayloadBytes) return false;
  report.running = in[0] == 1;
  report.i2cIna = in[2];
  report.i2cGyro = in[3];
  report.ina = in[4];
  report.busCentiVolts = (int16_t)(((uint16_t)in[5] << 8) | in[6]);
  report.currentMa = (int16_t)(((uint16_t)in[7] << 8) | in[8]);
  report.shuntMv = (int16_t)(((uint16_t)in[9] << 8) | in[10]);
  report.whoAmI = in[11];
  report.gyro = in[12];
  report.gyroZDps10 = (int16_t)(((uint16_t)in[13] << 8) | in[14]);
  report.led = in[15];
  report.ledBrightness = in[16];
  report.uart = in[17];
  report.sd = in[18];
  report.cutoffCentiVolts = (uint16_t)(((uint16_t)in[19] << 8) | in[20]);
  report.cutoffEnabled = (in[21] & 1) != 0;
  report.cutoffLatched = (in[21] & 2) != 0;
  report.buckDriven = in[22] == 1;
  report.token = in[23];
  return true;
}

inline const char* selfTestWord(uint8_t step) {
  if (step == kSelfTestPass) return "PASS";
  if (step == kSelfTestFail) return "FAIL";
  return "WAIT";
}

inline const char* selfTestFoundWord(uint8_t step) {
  if (step == kSelfTestPass) return "found";
  if (step == kSelfTestFail) return "missing";
  return "not-run";
}

// Writes the human-readable lines, separated by newlines, and a trailing NUL.
// Returns the number of characters, not counting the NUL.
inline int formatSelfTestLines(const SelfTestReport& report, char* out, size_t cap) {
  if (out == 0 || cap == 0) return 0;
  out[0] = 0;
  char line[160];
  int used = 0;

  const uint8_t i2cStep = (report.i2cIna == kSelfTestPass && report.i2cGyro == kSelfTestPass)
      ? kSelfTestPass
      : ((report.i2cIna == kSelfTestPending || report.i2cGyro == kSelfTestPending)
             ? kSelfTestPending
             : kSelfTestFail);
  snprintf(line, sizeof(line), "SELFTEST i2c %s 0x%02X %s, 0x%02X %s\n",
           selfTestWord(i2cStep), kSelfTestInaAddress, selfTestFoundWord(report.i2cIna),
           kSelfTestGyroAddress, selfTestFoundWord(report.i2cGyro));
  used += snprintf(out + used, cap - (size_t)used, "%s", line);

  const int busAbs = report.busCentiVolts < 0 ? -report.busCentiVolts : report.busCentiVolts;
  const int shuntAbs = report.shuntMv < 0 ? -report.shuntMv : report.shuntMv;
  snprintf(line, sizeof(line), "SELFTEST ina %s %s%d.%02d V, %d mA, shunt %s%d mV\n",
           selfTestWord(report.ina),
           report.busCentiVolts < 0 ? "-" : "",
           busAbs / 100, busAbs % 100,
           (int)report.currentMa,
           report.shuntMv < 0 ? "-" : "",
           shuntAbs);
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);

  const int zAbs = report.gyroZDps10 < 0 ? -report.gyroZDps10 : report.gyroZDps10;
  snprintf(line, sizeof(line), "SELFTEST gyro %s WHO_AM_I 0x%02X, Z %s%d.%d deg/s\n",
           selfTestWord(report.gyro), report.whoAmI,
           report.gyroZDps10 < 0 ? "-" : "",
           zAbs / 10, zAbs % 10);
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);

  if (report.led == kSelfTestFail && report.cutoffLatched) {
    snprintf(line, sizeof(line), "SELFTEST led FAIL skipped, cutoff latched, brightness %u\n",
             (unsigned)report.ledBrightness);
  } else {
    snprintf(line, sizeof(line), "SELFTEST led %s walk 32 then RGB at brightness %u\n",
             selfTestWord(report.led), (unsigned)report.ledBrightness);
  }
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);

  if (report.uart == kSelfTestPass) {
    snprintf(line, sizeof(line), "SELFTEST uart PASS echoed token %u\n", (unsigned)report.token);
  } else if (report.uart == kSelfTestFail) {
    snprintf(line, sizeof(line), "SELFTEST uart FAIL no ping received\n");
  } else {
    snprintf(line, sizeof(line), "SELFTEST uart WAIT\n");
  }
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);

  snprintf(line, sizeof(line), "SELFTEST sd %s %s\n",
           selfTestWord(report.sd),
           report.sd == kSelfTestPass ? "directory read" : (report.sd == kSelfTestFail ? "card not read" : "not run"));
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);

  snprintf(line, sizeof(line),
           "SELFTEST buck %s self-test %s pin 2, cutoff %u.%02u V, %s, %s\n",
           report.buckDriven ? "FAIL" : "PASS",
           report.buckDriven ? "drove" : "did not drive",
           (unsigned)(report.cutoffCentiVolts / 100),
           (unsigned)(report.cutoffCentiVolts % 100),
           report.cutoffEnabled ? "cutoff enabled" : "cutoff disabled",
           report.cutoffLatched ? "latched" : "not latched");
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);

  if (report.running) {
    snprintf(line, sizeof(line), "SELFTEST RUNNING\n");
  } else {
    snprintf(line, sizeof(line), "SELFTEST DONE %s\n", selfTestPassed(report) ? "PASS" : "FAIL");
  }
  if ((size_t)used < cap) used += snprintf(out + used, cap - (size_t)used, "%s", line);
  if ((size_t)used >= cap) {
    out[cap - 1] = 0;
    return (int)cap - 1;
  }
  return used;
}

#endif
