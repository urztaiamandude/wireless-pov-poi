/*
 * Sequence bounds and the on-card SEQ1 layout. No Arduino types.
 * The Teensy sketch, receiveSequence(), and the host test share this.
 *
 * UART 0x04 payload:
 *   seqIndex, count, loop, then count triples of
 *   (item, duration_hi, duration_lo).
 * Item bit 7: 0 = image index 0–127, 1 = pattern index 0–18.
 * count is 1–10. seqIndex is 0–4.
 *
 * File /poi_sequences/default.seq:
 *   magic "SEQ1" little-endian, sequence count, then for each slot
 *   active, loop, count, 10 item bytes, 10 little-endian uint16 durations.
 */

#ifndef SEQUENCE_STORE_H
#define SEQUENCE_STORE_H

#include <stdint.h>
#include <string.h>

static const uint8_t kMaxSequences = 5;
static const uint8_t kMaxSequenceItems = 10;
static const uint8_t kMaxSequencePatternIndex = 18;
static const uint8_t kSequenceItemIndexMask = 0x7F;
static const uint8_t kSequenceItemPatternFlag = 0x80;
static const uint16_t kSequenceDurationMinMs = 100;
static const uint32_t kSequenceFileMagic = 0x31514553u;  // "SEQ1" little-endian
static const uint32_t kSequenceRecordBytes = 3u + (uint32_t)kMaxSequenceItems +
                                            ((uint32_t)kMaxSequenceItems * 2u);
static const uint32_t kSequenceFileBytes = 4u + 1u +
                                          ((uint32_t)kMaxSequences * kSequenceRecordBytes);

struct SequenceRecord {
  uint8_t items[kMaxSequenceItems];
  uint16_t durations[kMaxSequenceItems];
  uint8_t count;
  bool active;
  bool loop;
};

inline void sequenceRecordClear(SequenceRecord* seq) {
  if (seq == 0) return;
  memset(seq, 0, sizeof(*seq));
}

inline bool sequenceItemIsValid(uint8_t item) {
  if ((item & kSequenceItemPatternFlag) != 0) {
    return (item & kSequenceItemIndexMask) <= kMaxSequencePatternIndex;
  }
  return true;  // image index is already 0–127 after the 7-bit field
}

inline uint16_t sequenceDurationFromBytes(uint8_t hi, uint8_t lo) {
  uint16_t duration = (uint16_t)(((uint16_t)hi << 8) | lo);
  if (duration < kSequenceDurationMinMs) duration = kSequenceDurationMinMs;
  return duration;
}

// payload is the 0x04 DATA bytes. dataLen is LEN.
inline bool sequencePayloadValid(const uint8_t* payload, uint16_t dataLen) {
  if (payload == 0 || dataLen < 3) return false;
  const uint8_t seqIndex = payload[0];
  const uint8_t count = payload[1];
  if (seqIndex >= kMaxSequences) return false;
  if (count == 0 || count > kMaxSequenceItems) return false;
  const uint16_t need = (uint16_t)(3u + (uint16_t)count * 3u);
  if (dataLen < need) return false;
  for (uint8_t i = 0; i < count; i++) {
    if (!sequenceItemIsValid(payload[3 + i * 3])) return false;
  }
  return true;
}

inline bool sequenceApplyPayload(SequenceRecord* seq, const uint8_t* payload, uint16_t dataLen) {
  if (seq == 0 || !sequencePayloadValid(payload, dataLen)) return false;
  sequenceRecordClear(seq);
  seq->count = payload[1];
  seq->loop = payload[2] != 0;
  seq->active = true;
  for (uint8_t i = 0; i < seq->count; i++) {
    seq->items[i] = payload[3 + i * 3];
    seq->durations[i] = sequenceDurationFromBytes(payload[4 + i * 3], payload[5 + i * 3]);
  }
  return true;
}

inline uint8_t sequencePlaybackCount(uint8_t count) {
  if (count > kMaxSequenceItems) return kMaxSequenceItems;
  return count;
}

inline void sequenceWriteU16Le(uint8_t* dest, uint16_t value) {
  dest[0] = (uint8_t)(value & 0xFF);
  dest[1] = (uint8_t)((value >> 8) & 0xFF);
}

inline uint16_t sequenceReadU16Le(const uint8_t* src) {
  return (uint16_t)src[0] | ((uint16_t)src[1] << 8);
}

inline bool sequenceSerialize(const SequenceRecord* sequences, uint8_t sequenceCount,
                              uint8_t* out, uint32_t outCap, uint32_t* written) {
  if (sequences == 0 || out == 0 || written == 0) return false;
  if (sequenceCount != kMaxSequences) return false;
  if (outCap < kSequenceFileBytes) return false;

  out[0] = (uint8_t)(kSequenceFileMagic & 0xFF);
  out[1] = (uint8_t)((kSequenceFileMagic >> 8) & 0xFF);
  out[2] = (uint8_t)((kSequenceFileMagic >> 16) & 0xFF);
  out[3] = (uint8_t)((kSequenceFileMagic >> 24) & 0xFF);
  out[4] = kMaxSequences;

  uint32_t offset = 5;
  for (uint8_t s = 0; s < kMaxSequences; s++) {
    const SequenceRecord& seq = sequences[s];
    const uint8_t count = sequencePlaybackCount(seq.count);
    out[offset++] = seq.active ? 1 : 0;
    out[offset++] = seq.loop ? 1 : 0;
    out[offset++] = count;
    for (uint8_t i = 0; i < kMaxSequenceItems; i++) {
      out[offset++] = (i < count) ? seq.items[i] : 0;
    }
    for (uint8_t i = 0; i < kMaxSequenceItems; i++) {
      const uint16_t duration = (i < count) ? seq.durations[i] : 0;
      sequenceWriteU16Le(&out[offset], duration);
      offset += 2;
    }
  }

  *written = offset;
  return offset == kSequenceFileBytes;
}

inline bool sequenceDeserialize(const uint8_t* in, uint32_t inLen,
                                SequenceRecord* sequences, uint8_t sequenceCount) {
  if (in == 0 || sequences == 0) return false;
  if (sequenceCount != kMaxSequences) return false;
  if (inLen < kSequenceFileBytes) return false;

  const uint32_t magic = (uint32_t)in[0] | ((uint32_t)in[1] << 8) |
                         ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
  if (magic != kSequenceFileMagic) return false;
  if (in[4] != kMaxSequences) return false;

  uint32_t offset = 5;
  SequenceRecord parsed[kMaxSequences];
  for (uint8_t s = 0; s < kMaxSequences; s++) {
    sequenceRecordClear(&parsed[s]);
    parsed[s].active = in[offset++] != 0;
    parsed[s].loop = in[offset++] != 0;
    parsed[s].count = in[offset++];
    if (parsed[s].count > kMaxSequenceItems) return false;
    for (uint8_t i = 0; i < kMaxSequenceItems; i++) {
      parsed[s].items[i] = in[offset++];
    }
    for (uint8_t i = 0; i < kMaxSequenceItems; i++) {
      parsed[s].durations[i] = sequenceReadU16Le(&in[offset]);
      offset += 2;
    }
    if (parsed[s].active) {
      if (parsed[s].count == 0 || parsed[s].count > kMaxSequenceItems) return false;
      for (uint8_t i = 0; i < parsed[s].count; i++) {
        if (!sequenceItemIsValid(parsed[s].items[i])) return false;
        if (parsed[s].durations[i] < kSequenceDurationMinMs) {
          parsed[s].durations[i] = kSequenceDurationMinMs;
        }
      }
    }
  }

  for (uint8_t s = 0; s < kMaxSequences; s++) {
    sequences[s] = parsed[s];
  }
  return true;
}

#endif
