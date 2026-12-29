#include "teensy_uart.h"

#include <string.h>

TeensyUart g_teensyUart;

TeensyUart::TeensyUart()
    : serial_(nullptr), mutex_(nullptr), cutoffNotice_(false), frameBuf_(nullptr) {
  uartAckGateInit(&ackGate_);
}

bool TeensyUart::ensureFrameBuf() {
  if (frameBuf_ != nullptr) return true;
  frameBuf_ = static_cast<uint8_t*>(allocPreferPsram(kTeensyUartFrameBufSize));
  if (frameBuf_ == nullptr) {
    Serial.println("Teensy UART frame buffer allocation failed");
    return false;
  }
  return true;
}

void TeensyUart::begin(HardwareSerial& serial) {
  serial_ = &serial;
  if (mutex_ == nullptr) {
    mutex_ = xSemaphoreCreateRecursiveMutex();
  }
  ensureFrameBuf();
}

bool TeensyUart::beginSession(uint32_t timeoutMs) {
  if (mutex_ == nullptr) return false;
  return xSemaphoreTakeRecursive(mutex_, pdMS_TO_TICKS(timeoutMs)) == pdTRUE;
}

void TeensyUart::endSession() {
  if (mutex_ != nullptr) xSemaphoreGiveRecursive(mutex_);
}

bool TeensyUart::takeCutoffNotice() {
  const bool noticed = cutoffNotice_;
  cutoffNotice_ = false;
  return noticed;
}

bool TeensyUart::writeUnlocked(const uint8_t* data, size_t len) {
  if (serial_ == nullptr || data == nullptr) return false;
  return serial_->write(data, len) == len;
}

bool TeensyUart::writeCommand(uint8_t cmd, const uint8_t* payload, uint8_t len) {
  uint8_t header[3] = {kUartFrameStart, cmd, len};
  if (!writeUnlocked(header, 3)) return false;
  if (len > 0 && payload != nullptr && !writeUnlocked(payload, len)) return false;
  const uint8_t end = kUartFrameEnd;
  return writeUnlocked(&end, 1);
}

bool TeensyUart::writeImageHeader(uint16_t pixelBytes, uint16_t width, uint16_t height) {
  uint8_t header[8] = {
      kUartFrameStart,
      kUartCmdUploadImage,
      (uint8_t)((pixelBytes >> 8) & 0xFF),
      (uint8_t)(pixelBytes & 0xFF),
      (uint8_t)(width & 0xFF),
      (uint8_t)((width >> 8) & 0xFF),
      (uint8_t)(height & 0xFF),
      (uint8_t)((height >> 8) & 0xFF)};
  return writeUnlocked(header, sizeof(header));
}

bool TeensyUart::writeBytes(const uint8_t* data, size_t len) {
  if (len == 0) return true;
  return writeUnlocked(data, len);
}

bool TeensyUart::writeTrailer() {
  const uint8_t end = kUartFrameEnd;
  return writeUnlocked(&end, 1);
}

bool TeensyUart::readByteUnlocked(uint8_t& byte, uint32_t startMs, uint32_t timeoutMs) {
  while ((millis() - startMs) < timeoutMs) {
    if (serial_ != nullptr && serial_->available() > 0) {
      byte = (uint8_t)serial_->read();
      return true;
    }
    delay(0);
  }
  return false;
}

bool TeensyUart::noteReplyUnlocked(UartReplyParser& parser) {
  if (parser.marker == kUartCutoffMarker) {
    cutoffNotice_ = true;
    return true;
  }
  return false;
}

void TeensyUart::drainRxUnlocked() {
  if (serial_ == nullptr || !ensureFrameBuf()) return;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  uint32_t lastByte = start;
  // Wait out a short idle so a byte already on the wire is not left for the
  // next command. 30 ms covers a late ack that missed the previous wait.
  while ((millis() - start) < 30) {
    if (serial_->available() > 0) {
      const uint8_t byte = (uint8_t)serial_->read();
      lastByte = millis();
      const UartParseEvent event = uartReplyParserFeed(&parser, byte, lastByte);
      if (event == kUartParseReady) {
        noteReplyUnlocked(parser);
        uartAckGateDiscardLate(&ackGate_, parser.buf, parser.filled);
        uartReplyParserReset(&parser);
      }
      continue;
    }
    if ((millis() - lastByte) >= 5) break;
    delay(0);
  }
}

void TeensyUart::discardLateRxUnlocked(uint32_t graceMs) {
  if (serial_ == nullptr || !ensureFrameBuf()) return;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  uint32_t lastByte = start;
  while ((millis() - start) < graceMs) {
    if (serial_->available() > 0) {
      const uint8_t byte = (uint8_t)serial_->read();
      lastByte = millis();
      const UartParseEvent event = uartReplyParserFeed(&parser, byte, lastByte);
      if (event == kUartParseReady) {
        noteReplyUnlocked(parser);
        uartAckGateDiscardLate(&ackGate_, parser.buf, parser.filled);
        uartReplyParserReset(&parser);
      }
      continue;
    }
    if ((millis() - lastByte) >= 5 && parser.filled == 0) break;
    delay(0);
  }
}

void TeensyUart::discardLateAckUnlocked(uint8_t cmd, uint32_t graceMs) {
  uartAckGateTimeout(&ackGate_, cmd);
  if (serial_ == nullptr || !ensureFrameBuf()) return;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  while ((millis() - start) < graceMs && ackGate_.discardCmd != kUartAckGateNone) {
    uint8_t byte = 0;
    if (!readByteUnlocked(byte, start, graceMs)) break;
    const UartParseEvent event = uartReplyParserFeed(&parser, byte, millis());
    if (event != kUartParseReady) continue;
    noteReplyUnlocked(parser);
    uartAckGateDiscardLate(&ackGate_, parser.buf, parser.filled);
    uartReplyParserReset(&parser);
  }
  // Grace ended. A later retry must be allowed to accept its own ack.
  uartAckGateClear(&ackGate_);
}

TeensyAckResult TeensyUart::waitAck(uint8_t cmd, uint32_t timeoutMs) {
  if (serial_ == nullptr || !ensureFrameBuf()) return kTeensyAckTimeout;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  while ((millis() - start) < timeoutMs) {
    uint8_t byte = 0;
    if (!readByteUnlocked(byte, start, timeoutMs)) break;
    const UartParseEvent event = uartReplyParserFeed(&parser, byte, millis());
    if (event == kUartParseTimeout) continue;
    if (event != kUartParseReady) continue;
    if (noteReplyUnlocked(parser)) {
      uartReplyParserReset(&parser);
      continue;
    }
    if (uartAckMatches(parser.buf, parser.filled, cmd)) return kTeensyAckOk;
    if (uartRejectMatches(parser.buf, parser.filled, cmd)) return kTeensyAckRejected;
    uartReplyParserReset(&parser);
  }
  return kTeensyAckTimeout;
}

bool TeensyUart::readReply(uint8_t marker, uint8_t* payload, size_t maxLen, size_t& payloadLen,
                           uint32_t timeoutMs, int expectedPayload) {
  payloadLen = 0;
  if (serial_ == nullptr || payload == nullptr || !ensureFrameBuf()) return false;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  while ((millis() - start) < timeoutMs) {
    uint8_t byte = 0;
    if (!readByteUnlocked(byte, start, timeoutMs)) break;
    const UartParseEvent event = uartReplyParserFeed(&parser, byte, millis());
    if (event != kUartParseReady) continue;
    if (noteReplyUnlocked(parser)) {
      uartReplyParserReset(&parser);
      continue;
    }
    if (parser.marker != marker) {
      uartReplyParserReset(&parser);
      continue;
    }
    uint32_t frameLen = uartFixedReplyFrameLength(marker);
    if (frameLen == 0 && (marker == 0xC5 || marker == 0xC6)) {
      frameLen = uartCountedReplyFrameLength(parser.buf, parser.filled);
    }
    if (frameLen == 0) frameLen = uartNameListFrameLength(parser.buf, parser.filled, kTeensyUartFrameBufSize);
    if (frameLen < 3 || parser.buf[frameLen - 1] != kUartFrameEnd) {
      uartReplyParserReset(&parser);
      continue;
    }
    const size_t body = (size_t)(frameLen - 3u);
    if (expectedPayload >= 0 && (int)body != expectedPayload) {
      uartReplyParserReset(&parser);
      continue;
    }
    if (body > maxLen) return false;
    memcpy(payload, parser.buf + 2, body);
    payloadLen = body;
    return true;
  }
  return false;
}

bool TeensyUart::readAnyReply(uint8_t* frame, size_t maxLen, size_t& frameLen, uint32_t timeoutMs) {
  frameLen = 0;
  if (serial_ == nullptr || frame == nullptr || !ensureFrameBuf()) return false;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  while ((millis() - start) < timeoutMs) {
    uint8_t byte = 0;
    if (!readByteUnlocked(byte, start, timeoutMs)) break;
    const UartParseEvent event = uartReplyParserFeed(&parser, byte, millis());
    if (event != kUartParseReady) continue;
    if (noteReplyUnlocked(parser)) {
      uartReplyParserReset(&parser);
      continue;
    }
    const uint32_t readyLen = uartReplyFrameLength(parser.buf, parser.filled, kTeensyUartFrameBufSize);
    if (readyLen < 3) {
      uartReplyParserReset(&parser);
      continue;
    }
    // A complete frame that does not fit will not shrink on the next byte.
    if (readyLen > maxLen) return false;
    memcpy(frame, parser.buf, readyLen);
    frameLen = readyLen;
    return true;
  }
  return false;
}

bool TeensyUart::readCommandReply(uint8_t cmd, const uint8_t* payload, uint8_t len,
                                  uint8_t* frame, size_t maxLen, size_t& frameLen, uint32_t timeoutMs) {
  frameLen = 0;
  if (serial_ == nullptr || frame == nullptr || !ensureFrameBuf()) return false;
  UartReplyParser parser;
  uartReplyParserInit(&parser, frameBuf_, kTeensyUartFrameBufSize, kUartFrameIdleTimeoutMs);
  const uint32_t start = millis();
  while ((millis() - start) < timeoutMs) {
    uint8_t byte = 0;
    if (!readByteUnlocked(byte, start, timeoutMs)) break;
    const UartParseEvent event = uartReplyParserFeed(&parser, byte, millis());
    if (event != kUartParseReady) continue;
    if (noteReplyUnlocked(parser)) {
      uartReplyParserReset(&parser);
      continue;
    }
    const uint32_t readyLen = uartReplyFrameLength(parser.buf, parser.filled, kTeensyUartFrameBufSize);
    if (readyLen < 3) {
      uartReplyParserReset(&parser);
      continue;
    }
    if (readyLen > maxLen) return false;
    if (!uartReplyBelongsToCommand(cmd, payload, len, parser.buf, readyLen)) {
      uartReplyParserReset(&parser);
      continue;
    }
    memcpy(frame, parser.buf, readyLen);
    frameLen = readyLen;
    return true;
  }
  return false;
}

TeensyAckResult TeensyUart::commandAck(uint8_t cmd, const uint8_t* payload, uint8_t len,
                                      uint32_t timeoutMs) {
  if (!beginSession()) return kTeensyAckBusy;
  drainRxUnlocked();
  TeensyAckResult result = kTeensyAckTimeout;
  if (writeCommand(cmd, payload, len)) result = waitAck(cmd, timeoutMs);
  if (result == kTeensyAckTimeout) discardLateAckUnlocked(cmd, 150);
  endSession();
  return result;
}

bool TeensyUart::commandReply(uint8_t cmd, const uint8_t* payload, uint8_t len,
                              uint8_t marker, uint8_t* out, size_t maxLen, size_t& outLen,
                              uint32_t timeoutMs, int expectedPayload) {
  if (!beginSession()) return false;
  drainRxUnlocked();
  bool ok = false;
  if (writeCommand(cmd, payload, len)) {
    ok = readReply(marker, out, maxLen, outLen, timeoutMs, expectedPayload);
  }
  if (!ok) discardLateRxUnlocked(150);
  endSession();
  return ok;
}

bool TeensyUart::commandForward(uint8_t cmd, const uint8_t* payload, uint8_t len,
                                uint8_t* frame, size_t maxLen, size_t& frameLen,
                                uint32_t timeoutMs) {
  frameLen = 0;
  if (!beginSession()) return false;
  drainRxUnlocked();
  bool ok = false;
  if (writeCommand(cmd, payload, len)) {
    ok = readCommandReply(cmd, payload, len, frame, maxLen, frameLen, timeoutMs);
  }
  if (!ok && cmd != 0x05) {
    if (uartCommandSendsAck(cmd)) discardLateAckUnlocked(cmd, 150);
    else discardLateRxUnlocked(150);
  }
  endSession();
  return ok;
}

bool TeensyUart::sendLive(const uint8_t* rgb, uint8_t len) {
  if (!beginSession()) return false;
  drainRxUnlocked();
  const bool ok = writeCommand(0x05, rgb, len);
  endSession();
  return ok;
}
