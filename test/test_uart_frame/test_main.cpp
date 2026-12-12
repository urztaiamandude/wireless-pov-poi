#include <unity.h>

#include "UartFrame.h"

static const uint32_t kCap = 80000;

void testPatternColorFeIsNotTheTrailer() {
  // Blue of color1 is 254. The real trailer is the 13th byte.
  const uint8_t frame[] = {
      0xFF, 0x03, 0x09,
      0x00, 0x01, 0xFE, 0x00, 0x00,
      0x00, 0x00, 0xFF, 0x32,
      0xFE};
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 6, kCap));
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 12, kCap));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartCommandFrameStatus(frame, 13, kCap));
  TEST_ASSERT_EQUAL_UINT32(13, uartCommandFrameLength(frame, 13));
  TEST_ASSERT_EQUAL_UINT8(0xFE, frame[5]);
  TEST_ASSERT_EQUAL_UINT8(0xFE, frame[12]);
}

void testImagePixelFeIsNotTheTrailer() {
  // One RGB pixel whose blue byte is 0xFE. Length is the pixel bytes only.
  const uint8_t frame[] = {
      0xFF, 0x02, 0x00, 0x03,
      0x01, 0x00, 0x01, 0x00,
      0xAA, 0xBB, 0xFE,
      0xFE};
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 3, kCap));
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 11, kCap));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartCommandFrameStatus(frame, 12, kCap));
  TEST_ASSERT_EQUAL_UINT32(12, uartCommandFrameLength(frame, 4));
}

void testLiveFrameFeIsNotTheTrailer() {
  // Two LEDs, second blue byte is 0xFE. LEN is 6.
  const uint8_t frame[] = {
      0xFF, 0x05, 0x06,
      0x01, 0x02, 0x03,
      0x04, 0x05, 0xFE,
      0xFE};
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 9, kCap));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartCommandFrameStatus(frame, 10, kCap));
  TEST_ASSERT_EQUAL_UINT32(10, uartCommandFrameLength(frame, 3));
}

void testSpinSettingFeStillUsesLength() {
  // 0x16 payload is 7 bytes. A centidegree low byte of 0xFE used to end the frame.
  const uint8_t frame[] = {
      0xFF, 0x16, 0x07,
      0x01, 0x01, 60, 0x00, 0xFE, 0x00, 180,
      0xFE};
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 8, kCap));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartCommandFrameStatus(frame, 11, kCap));
  TEST_ASSERT_EQUAL_UINT32(11, uartCommandFrameLength(frame, 3));
}

void testBrightnessFrameIsUnchanged() {
  const uint8_t frame[] = {0xFF, 0x06, 0x01, 199, 0xFE};
  TEST_ASSERT_EQUAL(kUartFrameReady, uartCommandFrameStatus(frame, 5, kCap));
  TEST_ASSERT_EQUAL_UINT32(5, uartCommandFrameLength(frame, 3));
  TEST_ASSERT_EQUAL_UINT8(199, frame[3]);
}

void testEmptyStatusFrameIsFourBytes() {
  const uint8_t frame[] = {0xFF, 0x10, 0x00, 0xFE};
  TEST_ASSERT_EQUAL(kUartNeedMore, uartCommandFrameStatus(frame, 3, kCap));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartCommandFrameStatus(frame, 4, kCap));
}

void testOversizedLengthIsRejected() {
  const uint8_t frame[] = {0xFF, 0x03, 200, 0x00};
  TEST_ASSERT_EQUAL(kUartTooBig, uartCommandFrameStatus(frame, 3, 20));
}

void testImageLongerThanTheBufferIsRejected() {
  const uint8_t frame[] = {0xFF, 0x02, 0x01, 0x00, 0x00};
  // 9 + 256 = 265, which does not fit in a 64-byte cap.
  TEST_ASSERT_EQUAL(kUartTooBig, uartCommandFrameStatus(frame, 4, 64));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testPatternColorFeIsNotTheTrailer);
  RUN_TEST(testImagePixelFeIsNotTheTrailer);
  RUN_TEST(testLiveFrameFeIsNotTheTrailer);
  RUN_TEST(testSpinSettingFeStillUsesLength);
  RUN_TEST(testBrightnessFrameIsUnchanged);
  RUN_TEST(testEmptyStatusFrameIsFourBytes);
  RUN_TEST(testOversizedLengthIsRejected);
  RUN_TEST(testImageLongerThanTheBufferIsRejected);
  return UNITY_END();
}
