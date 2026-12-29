#include <unity.h>

#include "SequenceStore.h"

static void fillSample(SequenceRecord* sequences) {
  for (uint8_t i = 0; i < kMaxSequences; i++) sequenceRecordClear(&sequences[i]);
  sequences[0].active = true;
  sequences[0].loop = true;
  sequences[0].count = 2;
  sequences[0].items[0] = 0;
  sequences[0].durations[0] = 3000;
  sequences[0].items[1] = (uint8_t)(kSequenceItemPatternFlag | 1);
  sequences[0].durations[1] = 2000;
  sequences[1].active = true;
  sequences[1].loop = false;
  sequences[1].count = 1;
  sequences[1].items[0] = 127;
  sequences[1].durations[0] = 1500;
}

void testPayloadRejectsBadIndexCountAndPattern() {
  uint8_t payload[] = {1, 1, 1, 5, 0x07, 0xD0};
  TEST_ASSERT_TRUE(sequencePayloadValid(payload, 6));

  payload[0] = 5;
  TEST_ASSERT_FALSE(sequencePayloadValid(payload, 6));
  payload[0] = 1;

  payload[1] = 0;
  TEST_ASSERT_FALSE(sequencePayloadValid(payload, 6));
  payload[1] = 11;
  TEST_ASSERT_FALSE(sequencePayloadValid(payload, 6));
  payload[1] = 1;

  payload[3] = (uint8_t)(kSequenceItemPatternFlag | 19);
  TEST_ASSERT_TRUE(sequencePayloadValid(payload, 6));
  payload[3] = (uint8_t)(kSequenceItemPatternFlag | 20);
  TEST_ASSERT_FALSE(sequencePayloadValid(payload, 6));
  payload[3] = 5;

  TEST_ASSERT_FALSE(sequencePayloadValid(payload, 5));
}

void testApplyPayloadStoresClampedDurations() {
  SequenceRecord seq;
  sequenceRecordClear(&seq);
  uint8_t payload[] = {2, 2, 0, 7, 0x00, 0x10, 0x80, 0x01, 0xF4};
  TEST_ASSERT_TRUE(sequenceApplyPayload(&seq, payload, 9));
  TEST_ASSERT_TRUE(seq.active);
  TEST_ASSERT_FALSE(seq.loop);
  TEST_ASSERT_EQUAL_UINT8(2, seq.count);
  TEST_ASSERT_EQUAL_UINT8(7, seq.items[0]);
  TEST_ASSERT_EQUAL_UINT16(100, seq.durations[0]);  // 16 ms raised to 100
  TEST_ASSERT_EQUAL_UINT8(0x80, seq.items[1]);
  TEST_ASSERT_EQUAL_UINT16(500, seq.durations[1]);
}

void testSerializeRoundTrip() {
  SequenceRecord original[kMaxSequences];
  SequenceRecord loaded[kMaxSequences];
  fillSample(original);

  uint8_t file[kSequenceFileBytes];
  uint32_t written = 0;
  TEST_ASSERT_TRUE(sequenceSerialize(original, kMaxSequences, file, sizeof(file), &written));
  TEST_ASSERT_EQUAL_UINT32(kSequenceFileBytes, written);
  TEST_ASSERT_EQUAL_UINT8('S', file[0]);
  TEST_ASSERT_EQUAL_UINT8('E', file[1]);
  TEST_ASSERT_EQUAL_UINT8('Q', file[2]);
  TEST_ASSERT_EQUAL_UINT8('1', file[3]);

  TEST_ASSERT_TRUE(sequenceDeserialize(file, written, loaded, kMaxSequences));
  TEST_ASSERT_TRUE(loaded[0].active);
  TEST_ASSERT_TRUE(loaded[0].loop);
  TEST_ASSERT_EQUAL_UINT8(2, loaded[0].count);
  TEST_ASSERT_EQUAL_UINT8(0, loaded[0].items[0]);
  TEST_ASSERT_EQUAL_UINT16(3000, loaded[0].durations[0]);
  TEST_ASSERT_EQUAL_UINT8(0x81, loaded[0].items[1]);
  TEST_ASSERT_EQUAL_UINT16(2000, loaded[0].durations[1]);
  TEST_ASSERT_TRUE(loaded[1].active);
  TEST_ASSERT_FALSE(loaded[1].loop);
  TEST_ASSERT_EQUAL_UINT8(127, loaded[1].items[0]);
  TEST_ASSERT_FALSE(loaded[2].active);
}

void testDeserializeRejectsBadMagicAndCount() {
  SequenceRecord sequences[kMaxSequences];
  fillSample(sequences);
  uint8_t file[kSequenceFileBytes];
  uint32_t written = 0;
  TEST_ASSERT_TRUE(sequenceSerialize(sequences, kMaxSequences, file, sizeof(file), &written));

  file[0] = 'X';
  TEST_ASSERT_FALSE(sequenceDeserialize(file, written, sequences, kMaxSequences));
  file[0] = 'S';

  file[4] = 4;
  TEST_ASSERT_FALSE(sequenceDeserialize(file, written, sequences, kMaxSequences));
  file[4] = kMaxSequences;

  TEST_ASSERT_FALSE(sequenceDeserialize(file, written - 1, sequences, kMaxSequences));
}

void testPlaybackCountNeverExceedsTen() {
  TEST_ASSERT_EQUAL_UINT8(0, sequencePlaybackCount(0));
  TEST_ASSERT_EQUAL_UINT8(10, sequencePlaybackCount(10));
  TEST_ASSERT_EQUAL_UINT8(10, sequencePlaybackCount(11));
  TEST_ASSERT_EQUAL_UINT8(10, sequencePlaybackCount(255));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testPayloadRejectsBadIndexCountAndPattern);
  RUN_TEST(testApplyPayloadStoresClampedDurations);
  RUN_TEST(testSerializeRoundTrip);
  RUN_TEST(testDeserializeRejectsBadMagicAndCount);
  RUN_TEST(testPlaybackCountNeverExceedsTen);
  return UNITY_END();
}
