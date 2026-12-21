/*
 * MAX9814 level and beat tracker for the Teensy A0 input.
 *
 * The optional mic is already the audio path for patterns 11–15: analog
 * samples on A0, noise floor AUDIO_NOISE_FLOOR, 10-bit ADC. This header
 * keeps a running window, an energy level, and a beat flag so pattern 4
 * can modulate fire without depending on the display refresh. There is
 * no FFT and no phone-side audio UART in this tree, so "bass" here is
 * the smoothed AC energy of that same MAX9814 stream.
 *
 * A missing mic, a stuck DC bias, or a window that never leaves the
 * noise floor reports level 0 and no beat. Fire then runs on the gyro
 * and the pattern speed alone.
 *
 * No Arduino types. The sketch calls analogRead and passes the sample.
 */

#ifndef AUDIO_SENSE_H
#define AUDIO_SENSE_H

#include <stdint.h>

static const uint8_t kAudioSenseSamples = 64;
static const uint16_t kAudioSenseNoiseFloor = 50;
static const uint16_t kAudioSenseLevelSpan = 512;
static const uint32_t kAudioSenseSamplePeriodMs = 2;
static const uint32_t kAudioSenseStaleMs = 300;
static const uint8_t kAudioSenseBeatJump = 30;
static const uint8_t kAudioSensePeakDecayHold = 5;
static const uint8_t kAudioSensePeakDecayStep = 3;

struct AudioSense {
  uint16_t samples[kAudioSenseSamples];
  uint8_t index;
  uint8_t filled;
  uint8_t level;
  uint8_t peak;
  uint8_t peakHold;
  bool beat;
  bool haveSample;
  bool haveActive;
  uint32_t lastSampleMs;
  uint32_t lastActiveMs;
};

inline void audioSenseInit(AudioSense* audio) {
  if (audio == 0) return;
  for (uint8_t i = 0; i < kAudioSenseSamples; i++) audio->samples[i] = 0;
  audio->index = 0;
  audio->filled = 0;
  audio->level = 0;
  audio->peak = 0;
  audio->peakHold = 0;
  audio->beat = false;
  audio->haveSample = false;
  audio->haveActive = false;
  audio->lastSampleMs = 0;
  audio->lastActiveMs = 0;
}

inline bool audioSenseSampleDue(uint32_t nowMs, uint32_t lastSampleMs, bool haveSample) {
  if (!haveSample) return true;
  return (uint32_t)(nowMs - lastSampleMs) >= kAudioSenseSamplePeriodMs;
}

inline uint16_t audioSenseAbsDiff(uint16_t a, uint16_t b) {
  return (a > b) ? (uint16_t)(a - b) : (uint16_t)(b - a);
}

inline void audioSensePush(AudioSense* audio, uint16_t raw, uint32_t nowMs) {
  if (audio == 0) return;

  audio->samples[audio->index] = raw;
  audio->index = (uint8_t)((audio->index + 1u) % kAudioSenseSamples);
  if (audio->filled < kAudioSenseSamples) audio->filled++;
  audio->haveSample = true;
  audio->lastSampleMs = nowMs;

  uint32_t sum = 0;
  uint16_t minVal = 0xFFFF;
  uint16_t maxVal = 0;
  const uint8_t n = audio->filled;
  for (uint8_t i = 0; i < n; i++) {
    const uint16_t sample = audio->samples[i];
    sum += sample;
    if (sample < minVal) minVal = sample;
    if (sample > maxVal) maxVal = sample;
  }
  const uint16_t avg = (n == 0) ? raw : (uint16_t)(sum / n);
  const uint16_t peakToPeak = (maxVal > minVal) ? (uint16_t)(maxVal - minVal) : 0;

  uint16_t ac = audioSenseAbsDiff(raw, avg);
  if (ac > kAudioSenseNoiseFloor) {
    ac = (uint16_t)(ac - kAudioSenseNoiseFloor);
  } else {
    ac = 0;
  }
  if (ac > kAudioSenseLevelSpan) ac = kAudioSenseLevelSpan;
  const uint8_t level = (uint8_t)(((uint32_t)ac * 255u) / kAudioSenseLevelSpan);

  const bool windowQuiet = peakToPeak <= kAudioSenseNoiseFloor;
  audio->level = windowQuiet ? 0 : level;

  // Latch the beat until the fire step consumes it. Audio is sampled
  // faster than the 16 ms fire gate, so a later quiet sample must not
  // erase a spike that arrived between steps.
  if (!windowQuiet && audio->level > (uint8_t)(audio->peak + kAudioSenseBeatJump)) {
    audio->beat = true;
  }

  if (audio->level > audio->peak) {
    audio->peak = audio->level;
    audio->peakHold = 0;
  } else if (audio->peakHold < 255) {
    audio->peakHold++;
    if (audio->peakHold > kAudioSensePeakDecayHold) {
      audio->peak = (audio->peak > kAudioSensePeakDecayStep)
                        ? (uint8_t)(audio->peak - kAudioSensePeakDecayStep)
                        : 0;
    }
  }

  if (audio->level > 0) {
    audio->haveActive = true;
    audio->lastActiveMs = nowMs;
  }
}

inline bool audioSenseActive(const AudioSense* audio, uint32_t nowMs) {
  if (audio == 0 || !audio->haveSample) return false;
  if ((uint32_t)(nowMs - audio->lastSampleMs) > kAudioSenseStaleMs) return false;
  if (audio->level > 0) return true;
  if (!audio->haveActive) return false;
  return (uint32_t)(nowMs - audio->lastActiveMs) <= kAudioSenseStaleMs;
}

inline uint8_t audioSenseLevel(const AudioSense* audio, uint32_t nowMs) {
  if (!audioSenseActive(audio, nowMs)) return 0;
  return audio->level;
}

inline bool audioSenseConsumeBeat(AudioSense* audio, uint32_t nowMs) {
  if (audio == 0 || !audioSenseActive(audio, nowMs) || !audio->beat) return false;
  audio->beat = false;
  return true;
}

#endif
