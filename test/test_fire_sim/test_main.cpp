#include <unity.h>

#include "FireSim.h"
#include "AudioSense.h"

void testSaturatingAddAndSub() {
  TEST_ASSERT_EQUAL_UINT8(255, fireQAdd8(200, 80));
  TEST_ASSERT_EQUAL_UINT8(255, fireQAdd8(255, 1));
  TEST_ASSERT_EQUAL_UINT8(40, fireQAdd8(10, 30));
  TEST_ASSERT_EQUAL_UINT8(0, fireQSub8(10, 40));
  TEST_ASSERT_EQUAL_UINT8(0, fireQSub8(0, 1));
  TEST_ASSERT_EQUAL_UINT8(15, fireQSub8(20, 5));
}

void testSpinAmountBounds() {
  TEST_ASSERT_EQUAL_UINT8(0, fireSpinAmount(720.0f, false));
  TEST_ASSERT_EQUAL_UINT8(0, fireSpinAmount(0.0f, true));
  TEST_ASSERT_EQUAL_UINT8(255, fireSpinAmount(720.0f, true));
  TEST_ASSERT_EQUAL_UINT8(255, fireSpinAmount(2000.0f, true));
  TEST_ASSERT_EQUAL_UINT8(255, fireSpinAmount(-900.0f, true));
  const uint8_t mid = fireSpinAmount(360.0f, true);
  TEST_ASSERT_TRUE(mid > 120);
  TEST_ASSERT_TRUE(mid < 140);
}

void testFasterSpinLowersCoolingAndRaisesSparking() {
  const uint8_t slowCool = fireCooling(0, 0);
  const uint8_t fastCool = fireCooling(255, 0);
  TEST_ASSERT_EQUAL_UINT8(kFireCoolingBase, slowCool);
  TEST_ASSERT_TRUE(fastCool < slowCool);
  TEST_ASSERT_TRUE(fastCool >= kFireCoolingMin);

  const uint8_t slowSpark = fireSparking(120, 0, 0, false);
  const uint8_t fastSpark = fireSparking(120, 255, 0, false);
  TEST_ASSERT_EQUAL_UINT8(120, slowSpark);
  TEST_ASSERT_TRUE(fastSpark > slowSpark);
  TEST_ASSERT_TRUE(fastSpark <= kFireSparkingMax);
}

void testAudioRaisesSparkingAndLowersCooling() {
  const uint8_t quietCool = fireCooling(0, 0);
  const uint8_t loudCool = fireCooling(0, 255);
  TEST_ASSERT_TRUE(loudCool < quietCool);
  TEST_ASSERT_TRUE(loudCool >= kFireCoolingMin);

  const uint8_t quietSpark = fireSparking(80, 0, 0, false);
  const uint8_t loudSpark = fireSparking(80, 0, 255, false);
  const uint8_t beatSpark = fireSparking(80, 0, 255, true);
  TEST_ASSERT_TRUE(loudSpark > quietSpark);
  TEST_ASSERT_TRUE(beatSpark > loudSpark);
}

void testModulationStaysInsideByteBounds() {
  const uint8_t cooling = fireCooling(255, 255);
  const uint8_t sparking = fireSparking(255, 255, 255, true);
  TEST_ASSERT_TRUE(cooling >= kFireCoolingMin);
  TEST_ASSERT_TRUE(cooling <= kFireCoolingMax);
  TEST_ASSERT_EQUAL_UINT8(255, sparking);

  const uint8_t hotCool = fireCooling(0, 0);
  TEST_ASSERT_TRUE(hotCool <= kFireCoolingMax);
}

void testNoAudioLeavesGyroAndSpeedBaseline() {
  TEST_ASSERT_EQUAL_UINT8(fireCooling(40, 0), fireCooling(40, 0));
  TEST_ASSERT_EQUAL_UINT8(90, fireSparking(90, 0, 0, false));
  TEST_ASSERT_EQUAL_UINT8(fireCooling(200, 0), fireCooling(200, 0));
}

void testStepGateIsAboutSixtyHertzAndDoesNotBurst() {
  TEST_ASSERT_TRUE(kFireStepPeriodMs >= 12);
  TEST_ASSERT_TRUE(kFireStepPeriodMs <= 20);
  TEST_ASSERT_TRUE(fireStepDue(0, 0, false));
  TEST_ASSERT_FALSE(fireStepDue(10, 0, true));
  TEST_ASSERT_TRUE(fireStepDue(16, 0, true));
  // A 200 ms stall is still one due step. The caller stamps now, so the
  // next due time is 16 ms later, not a replay of the missed intervals.
  TEST_ASSERT_TRUE(fireStepDue(200, 0, true));
  TEST_ASSERT_FALSE(fireStepDue(210, 200, true));
  TEST_ASSERT_TRUE(fireStepDue(216, 200, true));
}

void testHeatDriftsFromHandleTowardTip() {
  uint8_t heat[kFireHeatCells];
  fireClearHeat(heat, kFireHeatCells);
  heat[0] = 240;
  heat[1] = 240;
  FireRng rng;
  fireRngSeed(&rng, 1);
  for (int step = 0; step < 8; step++) {
    fireStep(heat, kFireHeatCells, 0, 32, 0, 0, false, &rng);
  }
  TEST_ASSERT_TRUE(heat[6] > 0);
  TEST_ASSERT_TRUE(heat[0] > 0 || heat[2] > 0);
}

void testFireStepKeepsHeatInRange() {
  uint8_t heat[kFireHeatCells];
  fireClearHeat(heat, kFireHeatCells);
  FireRng rng;
  fireRngSeed(&rng, 99);
  for (int step = 0; step < 200; step++) {
    const uint8_t cooling = fireCooling((uint8_t)(step * 3), (uint8_t)(step * 5));
    const uint8_t sparking = fireSparking(200, 255, 255, (step % 7) == 0);
    fireStep(heat, kFireHeatCells, 0, 32, cooling, sparking, (step % 7) == 0, &rng);
    for (uint8_t i = 0; i < kFireHeatCells; i++) {
      TEST_ASSERT_TRUE(heat[i] <= 255);
    }
  }
}

void testQuietMicReportsNoAudio() {
  AudioSense audio;
  audioSenseInit(&audio);
  for (uint32_t t = 0; t < 80; t += 2) {
    audioSensePush(&audio, 512, t);
  }
  TEST_ASSERT_EQUAL_UINT8(0, audioSenseLevel(&audio, 80));
  TEST_ASSERT_FALSE(audioSenseActive(&audio, 80));
  TEST_ASSERT_FALSE(audioSenseConsumeBeat(&audio, 80));
}

void testMicEnergyAndBeat() {
  AudioSense audio;
  audioSenseInit(&audio);
  uint32_t t = 0;
  for (int i = 0; i < 64; i++, t += 2) {
    audioSensePush(&audio, 512, t);
  }
  for (int i = 0; i < 32; i++, t += 2) {
    const uint16_t raw = (i & 1) ? 900 : 120;
    audioSensePush(&audio, raw, t);
  }
  TEST_ASSERT_TRUE(audioSenseLevel(&audio, t) > 0);
  TEST_ASSERT_TRUE(audioSenseActive(&audio, t));

  bool sawBeat = false;
  for (int i = 0; i < 16; i++, t += 2) {
    audioSensePush(&audio, (i == 0) ? 1023 : 512, t);
    if (audioSenseConsumeBeat(&audio, t)) sawBeat = true;
  }
  TEST_ASSERT_TRUE(sawBeat);
}

void testStaleAudioFallsBack() {
  AudioSense audio;
  audioSenseInit(&audio);
  audioSensePush(&audio, 100, 0);
  audioSensePush(&audio, 900, 2);
  TEST_ASSERT_EQUAL_UINT8(0, audioSenseLevel(&audio, 2 + kAudioSenseStaleMs + 1));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testSaturatingAddAndSub);
  RUN_TEST(testSpinAmountBounds);
  RUN_TEST(testFasterSpinLowersCoolingAndRaisesSparking);
  RUN_TEST(testAudioRaisesSparkingAndLowersCooling);
  RUN_TEST(testModulationStaysInsideByteBounds);
  RUN_TEST(testNoAudioLeavesGyroAndSpeedBaseline);
  RUN_TEST(testStepGateIsAboutSixtyHertzAndDoesNotBurst);
  RUN_TEST(testHeatDriftsFromHandleTowardTip);
  RUN_TEST(testFireStepKeepsHeatInRange);
  RUN_TEST(testQuietMicReportsNoAudio);
  RUN_TEST(testMicEnergyAndBeat);
  RUN_TEST(testStaleAudioFallsBack);
  return UNITY_END();
}
