#include <unity.h>
#include <string.h>

#include "UartFrame.h"

static const uint32_t kCap = 80000;

static UartParseEvent feedAll(UartCommandParser* parser, const uint8_t* bytes, uint32_t count, uint32_t startMs) {
  UartParseEvent last = kUartParseNone;
  for (uint32_t i = 0; i < count; i++) {
    last = uartParserFeed(parser, bytes[i], startMs + i);
    if (last == kUartParseReady) return last;
  }
  return last;
}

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

void testDroppedStartByteIsIgnoredUntilNextMarker() {
  uint8_t buf[32];
  UartCommandParser parser;
  uartParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);
  const uint8_t junk[] = {0x06, 0x01, 199, 0xFE};
  TEST_ASSERT_EQUAL(kUartParseNone, feedAll(&parser, junk, sizeof(junk), 0));
  TEST_ASSERT_EQUAL_UINT32(0, parser.filled);

  const uint8_t frame[] = {0xFF, 0x06, 0x01, 199, 0xFE};
  TEST_ASSERT_EQUAL(kUartParseReady, feedAll(&parser, frame, sizeof(frame), 10));
  TEST_ASSERT_EQUAL_UINT8(199, parser.buf[3]);
}

void testDroppedTrailerRecoversTheNextFrame() {
  uint8_t buf[32];
  UartCommandParser parser;
  uartParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);

  // Brightness frame missing its trailer, then a complete mode frame.
  const uint8_t stream[] = {
      0xFF, 0x06, 0x01, 199,
      0xFF, 0x01, 0x02, 0x01, 0x05, 0xFE};
  UartParseEvent event = kUartParseNone;
  bool sawReady = false;
  for (uint32_t i = 0; i < sizeof(stream); i++) {
    event = uartParserFeed(&parser, stream[i], i);
    if (event == kUartParseReady) {
      sawReady = true;
      break;
    }
  }
  TEST_ASSERT_TRUE(sawReady);
  TEST_ASSERT_EQUAL_UINT8(0x01, parser.buf[1]);
  TEST_ASSERT_EQUAL_UINT8(0x05, parser.buf[4]);
}

void testDroppedPayloadByteDoesNotKeepABadFrame() {
  uint8_t buf[32];
  UartCommandParser parser;
  uartParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);

  // Mode frame missing the index byte. The parser must not treat the
  // leftover trailer as a finished command.
  const uint8_t broken[] = {0xFF, 0x01, 0x02, 0x01, 0xFE};
  UartParseEvent last = feedAll(&parser, broken, sizeof(broken), 0);
  TEST_ASSERT_NOT_EQUAL(kUartParseReady, last);

  const uint8_t next[] = {0xFF, 0x06, 0x01, 80, 0xFE};
  TEST_ASSERT_EQUAL(kUartParseReady, feedAll(&parser, next, sizeof(next), 20));
  TEST_ASSERT_EQUAL_UINT8(0x06, parser.buf[1]);
  TEST_ASSERT_EQUAL_UINT8(80, parser.buf[3]);
}

void testIdleTimeoutClearsAPartialFrame() {
  uint8_t buf[32];
  UartCommandParser parser;
  uartParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);
  TEST_ASSERT_EQUAL(kUartParseNone, uartParserFeed(&parser, 0xFF, 0));
  TEST_ASSERT_EQUAL(kUartParseNone, uartParserFeed(&parser, 0x06, 1));
  TEST_ASSERT_EQUAL(kUartParseTimeout, uartParserIdle(&parser, 1 + kUartFrameIdleTimeoutMs + 1));
  TEST_ASSERT_EQUAL_UINT32(0, parser.filled);

  const uint8_t frame[] = {0xFF, 0x10, 0x00, 0xFE};
  TEST_ASSERT_EQUAL(kUartParseReady, feedAll(&parser, frame, sizeof(frame), 100));
}

void testInvalidLengthResyncsOnTheNextStartMarker() {
  uint8_t buf[16];
  UartCommandParser parser;
  uartParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);
  // Length 200 cannot fit in a 16-byte buffer.
  TEST_ASSERT_EQUAL(kUartParseNone, uartParserFeed(&parser, 0xFF, 0));
  TEST_ASSERT_EQUAL(kUartParseNone, uartParserFeed(&parser, 0x03, 1));
  TEST_ASSERT_EQUAL(kUartParseTooBig, uartParserFeed(&parser, 200, 2));

  const uint8_t frame[] = {0xFF, 0x06, 0x01, 40, 0xFE};
  TEST_ASSERT_EQUAL(kUartParseReady, feedAll(&parser, frame, sizeof(frame), 10));
}

void testAckAndRejectFramesAreCounted() {
  TEST_ASSERT_EQUAL_UINT32(4, uartFixedReplyFrameLength(0xAA));
  TEST_ASSERT_EQUAL_UINT32(4, uartFixedReplyFrameLength(0xAB));
  TEST_ASSERT_EQUAL_INT(1, uartFixedReplyPayloadLength(0xAA));
  TEST_ASSERT_TRUE(uartCommandSendsAck(0x06));
  TEST_ASSERT_FALSE(uartCommandSendsAck(0x05));
  TEST_ASSERT_FALSE(uartCommandSendsAck(0x11));

  const uint8_t ack[] = {0xFF, 0xAA, 0x06, 0xFE};
  TEST_ASSERT_TRUE(uartAckMatches(ack, 4, 0x06));
  TEST_ASSERT_FALSE(uartAckMatches(ack, 4, 0x01));
  const uint8_t reject[] = {0xFF, 0xAB, 0x13, 0xFE};
  TEST_ASSERT_TRUE(uartRejectMatches(reject, 4, 0x13));
}

void testReplyParserKeepsPayloadFe() {
  uint8_t buf[32];
  UartReplyParser parser;
  uartReplyParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);
  // Spin report whose deg/s low byte is 0xFE.
  const uint8_t frame[] = {0xFF, 0xBF, 0x01, 0x02, 0x00, 0xFE, 0x00, 0x10, 0x00, 0x20, 0xFE};
  UartParseEvent last = kUartParseNone;
  for (uint32_t i = 0; i < sizeof(frame); i++) {
    last = uartReplyParserFeed(&parser, frame[i], i);
  }
  TEST_ASSERT_EQUAL(kUartParseReady, last);
  TEST_ASSERT_EQUAL_UINT8(0xFE, parser.buf[5]);
  TEST_ASSERT_EQUAL_UINT32(11, uartFixedReplyFrameLength(0xBF));
}

void testReplyParserAckThenStatus() {
  uint8_t buf[32];
  UartReplyParser parser;
  uartReplyParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);
  const uint8_t ack[] = {0xFF, 0xAA, 0x06, 0xFE};
  UartParseEvent last = kUartParseNone;
  for (uint32_t i = 0; i < sizeof(ack); i++) last = uartReplyParserFeed(&parser, ack[i], i);
  TEST_ASSERT_EQUAL(kUartParseReady, last);
  TEST_ASSERT_TRUE(uartAckMatches(parser.buf, parser.filled, 0x06));
  uartReplyParserReset(&parser);

  const uint8_t status[] = {0xFF, 0xBB, 0x01, 0x02, 0x01, 0xFE};
  for (uint32_t i = 0; i < sizeof(status); i++) last = uartReplyParserFeed(&parser, status[i], 10 + i);
  TEST_ASSERT_EQUAL(kUartParseReady, last);
  TEST_ASSERT_EQUAL_UINT8(0xBB, parser.marker);
}

void testBleNotifyDropsAckCommandByte() {
  const uint8_t ack[] = {0xFF, 0xAA, 0x06, 0xFE};
  uint8_t notify[8];
  TEST_ASSERT_EQUAL_UINT32(3, uartReplyToBleNotify(ack, 4, notify, sizeof(notify)));
  TEST_ASSERT_EQUAL_UINT8(0xD0, notify[0]);
  TEST_ASSERT_EQUAL_UINT8(0xAA, notify[1]);
  TEST_ASSERT_EQUAL_UINT8(0xD1, notify[2]);

  const uint8_t reject[] = {0xFF, 0xAB, 0x13, 0xFE};
  TEST_ASSERT_EQUAL_UINT32(3, uartReplyToBleNotify(reject, 4, notify, sizeof(notify)));
  TEST_ASSERT_EQUAL_UINT8(0xAB, notify[1]);
  TEST_ASSERT_EQUAL_UINT8(0xD1, notify[2]);
}

void testBleNotifyKeepsStatusAndBatteryPayload() {
  uint8_t notify[16];
  const uint8_t status[] = {0xFF, 0xBB, 0x01, 0x02, 0x01, 0xFE};
  TEST_ASSERT_EQUAL_UINT32(6, uartReplyToBleNotify(status, 6, notify, sizeof(notify)));
  TEST_ASSERT_EQUAL_UINT8(0xBB, notify[1]);
  TEST_ASSERT_EQUAL_UINT8(0x01, notify[2]);
  TEST_ASSERT_EQUAL_UINT8(0x02, notify[3]);
  TEST_ASSERT_EQUAL_UINT8(0x01, notify[4]);
  TEST_ASSERT_EQUAL_UINT8(0xD1, notify[5]);

  const uint8_t battery[] = {0xFF, 0xBE, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0xFE};
  TEST_ASSERT_EQUAL_UINT32(11, uartReplyToBleNotify(battery, 11, notify, sizeof(notify)));
  TEST_ASSERT_EQUAL_UINT8(0xBE, notify[1]);
  TEST_ASSERT_EQUAL_UINT8(0x08, notify[9]);
  TEST_ASSERT_EQUAL_UINT8(0xD1, notify[10]);
}

void testReplyMustMatchTheCommand() {
  const uint8_t brightnessAck[] = {0xFF, 0xAA, 0x06, 0xFE};
  const uint8_t modeAck[] = {0xFF, 0xAA, 0x01, 0xFE};
  const uint8_t status[] = {0xFF, 0xBB, 0x01, 0x02, 0x01, 0xFE};
  const uint8_t battery[] = {0xFF, 0xBE, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0xFE};
  const uint8_t reject[] = {0xFF, 0xAB, 0x13, 0xFE};
  const uint8_t listCmd = 0x03;
  const uint8_t saveCmd = 0x01;
  const uint8_t patternList[] = {0xFF, 0xCD, 0x00, 0xFE};
  const uint8_t patternAck[] = {0xFF, 0xAA, 0x30, 0xFE};

  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x06, 0, 0, brightnessAck, 4));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x06, 0, 0, modeAck, 4));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x06, 0, 0, status, 6));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x10, 0, 0, status, 6));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x10, 0, 0, brightnessAck, 4));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x11, 0, 0, battery, 11));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x11, 0, 0, status, 6));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x13, 0, 0, reject, 4));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x16, 0, 0, reject, 4));
  TEST_ASSERT_EQUAL_UINT8(0xCD, uartCommandDataMarker(0x30, &listCmd, 1));
  TEST_ASSERT_EQUAL_UINT8(0, uartCommandDataMarker(0x30, &saveCmd, 1));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x30, &listCmd, 1, patternList, 4));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x30, &saveCmd, 1, patternList, 4));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x30, &saveCmd, 1, patternAck, 4));
  TEST_ASSERT_EQUAL_UINT8(0, uartCommandDataMarker(0x05, 0, 0));
}

void testBankFileReadReplyIsCountedAndBelongsToRead() {
  const uint8_t readReq[] = {0, 0, 0, 200};
  const uint8_t writeReq[] = {1, 0, 10};
  const uint8_t frame[] = {0xFF, 0xC5, 0x06, 0x00, 0x02, 0x00, 0x00, 0x01, 0x7B, 0xFE};
  TEST_ASSERT_EQUAL_UINT8(0xC5, uartCommandDataMarker(0x19, readReq, 4));
  TEST_ASSERT_EQUAL_UINT8(0, uartCommandDataMarker(0x19, writeReq, 3));
  TEST_ASSERT_EQUAL_UINT32(10, uartCountedReplyFrameLength(frame, sizeof(frame)));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartReplyFrameStatus(frame, sizeof(frame), 64));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x19, readReq, 4, frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x19, writeReq, 3, frame, sizeof(frame)));
  uint8_t ble[16];
  const uint32_t n = uartReplyToBleNotify(frame, sizeof(frame), ble, sizeof(ble));
  TEST_ASSERT_EQUAL_UINT32(9, n);
  TEST_ASSERT_EQUAL_UINT8(0xD0, ble[0]);
  TEST_ASSERT_EQUAL_UINT8(0xC5, ble[1]);
  TEST_ASSERT_EQUAL_UINT8(0x00, ble[2]);
  TEST_ASSERT_EQUAL_UINT8(0xD1, ble[8]);
}

void testStoreFileReadReplyIsCounted() {
  const uint8_t readReq[] = {1, 1, 4, 's', 't', 'a', 'r', 0, 0, 200};
  const uint8_t writeReq[] = {2, 1, 4, 's', 't', 'a', 'r', 0, 10};
  const uint8_t frame[] = {0xFF, 0xC6, 0x06, 0x00, 0x02, 0x00, 0x00, 0x01, 0x7B, 0xFE};
  TEST_ASSERT_EQUAL_UINT8(0xC6, uartCommandDataMarker(0x25, readReq, sizeof(readReq)));
  TEST_ASSERT_EQUAL_UINT8(0, uartCommandDataMarker(0x25, writeReq, sizeof(writeReq)));
  TEST_ASSERT_EQUAL_UINT32(10, uartCountedReplyFrameLength(frame, sizeof(frame)));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartReplyFrameStatus(frame, sizeof(frame), 64));
  TEST_ASSERT_EQUAL_INT(1, uartReplyBelongsToCommand(0x25, readReq, sizeof(readReq), frame, sizeof(frame)));
  TEST_ASSERT_EQUAL_INT(0, uartReplyBelongsToCommand(0x25, writeReq, sizeof(writeReq), frame, sizeof(frame)));
}

void testNameListLongerThanBleCommandBufferStillFitsUart() {
  // A list reply can exceed the 1024-byte BLE command buffer. The UART
  // parser cap is 4100, and the frame is still sized by the name lengths.
  uint8_t frame[1200];
  uint32_t pos = 0;
  frame[pos++] = 0xFF;
  frame[pos++] = 0xCC;
  frame[pos++] = 40;
  for (uint8_t i = 0; i < 40; i++) {
    frame[pos++] = 28;
    for (uint8_t j = 0; j < 28; j++) frame[pos++] = (uint8_t)('a' + (i % 26));
  }
  frame[pos++] = 0xFE;
  TEST_ASSERT_TRUE(pos > 1024);
  TEST_ASSERT_EQUAL_UINT32(pos, uartNameListFrameLength(frame, pos, 4100));
  TEST_ASSERT_EQUAL(kUartFrameReady, uartReplyFrameStatus(frame, pos, 4100));
  TEST_ASSERT_EQUAL(kUartTooBig, uartReplyFrameStatus(frame, pos, 1024));
}

void testLateAckAfterTimeoutIsDiscardedOnce() {
  UartAckGate gate;
  uartAckGateInit(&gate);
  uartAckGateTimeout(&gate, 0x06);

  const uint8_t lateAck[] = {0xFF, 0xAA, 0x06, 0xFE};
  TEST_ASSERT_EQUAL_INT(1, uartAckGateDiscardLate(&gate, lateAck, 4));
  TEST_ASSERT_EQUAL_UINT8(kUartAckGateNone, gate.discardCmd);

  // The retry's own ack is not discarded.
  TEST_ASSERT_EQUAL_INT(0, uartAckGateDiscardLate(&gate, lateAck, 4));
  TEST_ASSERT_TRUE(uartAckMatches(lateAck, 4, 0x06));

  uartAckGateTimeout(&gate, 0x06);
  const uint8_t otherAck[] = {0xFF, 0xAA, 0x01, 0xFE};
  TEST_ASSERT_EQUAL_INT(0, uartAckGateDiscardLate(&gate, otherAck, 4));
  TEST_ASSERT_EQUAL_UINT8(0x06, gate.discardCmd);
}

void testNameListReplyUsesLengthsNotTheFirstFe() {
  uint8_t buf[64];
  UartReplyParser parser;
  uartReplyParserInit(&parser, buf, sizeof(buf), kUartFrameIdleTimeoutMs);
  // One name "A\xFE" so a payload 0xFE is not the trailer.
  const uint8_t frame[] = {0xFF, 0xCC, 0x01, 0x02, 'A', 0xFE, 0xFE};
  UartParseEvent last = kUartParseNone;
  for (uint32_t i = 0; i < sizeof(frame); i++) {
    last = uartReplyParserFeed(&parser, frame[i], i);
    if (i + 1 < sizeof(frame)) TEST_ASSERT_EQUAL(kUartParseNone, last);
  }
  TEST_ASSERT_EQUAL(kUartParseReady, last);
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
  RUN_TEST(testDroppedStartByteIsIgnoredUntilNextMarker);
  RUN_TEST(testDroppedTrailerRecoversTheNextFrame);
  RUN_TEST(testDroppedPayloadByteDoesNotKeepABadFrame);
  RUN_TEST(testIdleTimeoutClearsAPartialFrame);
  RUN_TEST(testInvalidLengthResyncsOnTheNextStartMarker);
  RUN_TEST(testAckAndRejectFramesAreCounted);
  RUN_TEST(testReplyParserKeepsPayloadFe);
  RUN_TEST(testReplyParserAckThenStatus);
  RUN_TEST(testNameListReplyUsesLengthsNotTheFirstFe);
  RUN_TEST(testBleNotifyDropsAckCommandByte);
  RUN_TEST(testBleNotifyKeepsStatusAndBatteryPayload);
  RUN_TEST(testLateAckAfterTimeoutIsDiscardedOnce);
  RUN_TEST(testReplyMustMatchTheCommand);
  RUN_TEST(testBankFileReadReplyIsCountedAndBelongsToRead);
  RUN_TEST(testStoreFileReadReplyIsCounted);
  RUN_TEST(testNameListLongerThanBleCommandBufferStillFitsUart);
  return UNITY_END();
}
