#include <string.h>

#include <unity.h>

#include "SelfTestLogic.h"

static SelfTestReport passingReport() {
  SelfTestReport report;
  memset(&report, 0, sizeof(report));
  report.i2cIna = kSelfTestPass;
  report.i2cGyro = kSelfTestPass;
  report.ina = kSelfTestPass;
  report.busCentiVolts = 1182;
  report.currentMa = 460;
  report.shuntMv = 46;
  report.whoAmI = kSelfTestWhoAmI;
  report.gyro = kSelfTestPass;
  report.gyroZDps10 = 12;
  report.led = kSelfTestPass;
  report.ledBrightness = kSelfTestBrightness;
  report.uart = kSelfTestPass;
  report.sd = kSelfTestPass;
  report.cutoffCentiVolts = 900;
  report.cutoffEnabled = true;
  report.cutoffLatched = false;
  report.buckDriven = false;
  report.token = 42;
  return report;
}

void testExpectedAddressesAndWhoAmI() {
  TEST_ASSERT_EQUAL_UINT8(0x40, kSelfTestInaAddress);
  TEST_ASSERT_EQUAL_UINT8(0x68, kSelfTestGyroAddress);
  TEST_ASSERT_TRUE(selfTestWhoAmIMatches(0x68));
  TEST_ASSERT_FALSE(selfTestWhoAmIMatches(0x70));
  TEST_ASSERT_FALSE(selfTestWhoAmIMatches(0x69));
}

void testInaWindow() {
  TEST_ASSERT_TRUE(selfTestInaReadingSane(50, 0, 0));
  TEST_ASSERT_TRUE(selfTestInaReadingSane(500, 10, 1));
  TEST_ASSERT_TRUE(selfTestInaReadingSane(2600, 3200, 320));
  TEST_ASSERT_TRUE(selfTestInaReadingSane(1182, -3200, -320));
  TEST_ASSERT_FALSE(selfTestInaReadingSane(49, 0, 0));
  TEST_ASSERT_FALSE(selfTestInaReadingSane(2601, 0, 0));
  TEST_ASSERT_FALSE(selfTestInaReadingSane(1182, 3201, 0));
  TEST_ASSERT_FALSE(selfTestInaReadingSane(1182, 0, 321));
  TEST_ASSERT_FALSE(selfTestInaReadingSane(1182, 0, -321));
}

void testBrightnessCap() {
  TEST_ASSERT_EQUAL_UINT8(16, kSelfTestBrightness);
  TEST_ASSERT_TRUE(selfTestBrightnessLegal(kSelfTestBrightness));
  TEST_ASSERT_TRUE(selfTestBrightnessLegal(MAX_BRIGHTNESS));
  TEST_ASSERT_FALSE(selfTestBrightnessLegal(MAX_BRIGHTNESS + 1));
  TEST_ASSERT_TRUE(fullWhiteMilliAmps(kSelfTestBrightness) <= LED_MAX_CURRENT_MA);
  TEST_ASSERT_TRUE(fullWhiteMilliAmps(MAX_BRIGHTNESS) <= LED_MAX_CURRENT_MA);
}

void testOverallRequiresEveryStepAndAnUntouchedBuck() {
  SelfTestReport report = passingReport();
  TEST_ASSERT_TRUE(selfTestPassed(report));

  report.running = true;
  TEST_ASSERT_FALSE(selfTestPassed(report));
  report.running = false;

  report.buckDriven = true;
  TEST_ASSERT_FALSE(selfTestPassed(report));
  report.buckDriven = false;

  report.ledBrightness = 255;
  TEST_ASSERT_FALSE(selfTestPassed(report));
  report.ledBrightness = kSelfTestBrightness;

  report.i2cIna = kSelfTestFail;
  TEST_ASSERT_FALSE(selfTestPassed(report));
  report.i2cIna = kSelfTestPass;

  report.gyro = kSelfTestFail;
  TEST_ASSERT_FALSE(selfTestPassed(report));
  report.gyro = kSelfTestPass;

  report.uart = kSelfTestFail;
  TEST_ASSERT_FALSE(selfTestPassed(report));
}

void testFrameRoundTripKeepsNegativeReadingsAndToken() {
  SelfTestReport report = passingReport();
  report.currentMa = -1500;
  report.shuntMv = -150;
  report.gyroZDps10 = -20000;
  report.token = 0xFE;
  report.cutoffLatched = true;

  uint8_t frame[kSelfTestPayloadBytes];
  encodeSelfTestReport(report, frame);
  TEST_ASSERT_EQUAL_UINT8(0xFE, frame[23]);
  TEST_ASSERT_EQUAL_UINT8(kSelfTestPass, frame[1]);

  SelfTestReport decoded;
  memset(&decoded, 0, sizeof(decoded));
  TEST_ASSERT_TRUE(decodeSelfTestReport(frame, kSelfTestPayloadBytes, decoded));
  TEST_ASSERT_EQUAL_INT16(-1500, decoded.currentMa);
  TEST_ASSERT_EQUAL_INT16(-150, decoded.shuntMv);
  TEST_ASSERT_EQUAL_INT16(-20000, decoded.gyroZDps10);
  TEST_ASSERT_EQUAL_UINT8(0xFE, decoded.token);
  TEST_ASSERT_TRUE(decoded.cutoffEnabled);
  TEST_ASSERT_TRUE(decoded.cutoffLatched);
  TEST_ASSERT_FALSE(decoded.buckDriven);
  TEST_ASSERT_TRUE(selfTestPassed(decoded));
}

void testLinesNamePassFailAndTheBuck() {
  SelfTestReport report = passingReport();
  char text[800];
  formatSelfTestLines(report, text, sizeof(text));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST i2c PASS 0x40 found, 0x68 found"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST ina PASS 11.82 V, 460 mA, shunt 46 mV"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST gyro PASS WHO_AM_I 0x68, Z 1.2 deg/s"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST led PASS walk 32 then RGB at brightness 16"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST uart PASS echoed token 42"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST sd PASS directory read"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST buck PASS self-test did not drive pin 2, cutoff 9.00 V, cutoff enabled, not latched"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST DONE PASS"));

  report.i2cGyro = kSelfTestFail;
  report.buckDriven = true;
  report.uart = kSelfTestFail;
  formatSelfTestLines(report, text, sizeof(text));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST i2c FAIL 0x40 found, 0x68 missing"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST uart FAIL no ping received"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST buck FAIL self-test drove pin 2"));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST DONE FAIL"));

  report.led = kSelfTestFail;
  report.cutoffLatched = true;
  report.ledBrightness = kSelfTestBrightness;
  formatSelfTestLines(report, text, sizeof(text));
  TEST_ASSERT_NOT_NULL(strstr(text, "SELFTEST led FAIL skipped, cutoff latched, brightness 16"));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testExpectedAddressesAndWhoAmI);
  RUN_TEST(testInaWindow);
  RUN_TEST(testBrightnessCap);
  RUN_TEST(testOverallRequiresEveryStepAndAnUntouchedBuck);
  RUN_TEST(testFrameRoundTripKeepsNegativeReadingsAndToken);
  RUN_TEST(testLinesNamePassFailAndTheBuck);
  return UNITY_END();
}
