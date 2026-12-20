/*
 * Single owner of the ESP32 UART to the Teensy.
 *
 * HTTP handlers, BLE, ESP-NOW apply paths, and the periodic status poll all
 * used to write Serial2 on their own. A BLE callback could interleave with
 * an HTTP frame. Every write and every request/response exchange now takes
 * this recursive mutex, so one frame finishes before the next starts.
 *
 * Command routes wait for the Teensy ack (0xAA) or reject (0xAB). Live
 * frames (0x05) have no ack; sendLive() returns after the UART write so
 * POST /api/live stays responsive. After a timeout the writer holds the
 * session for a short grace and discards a late matching ack, so a retry
 * cannot treat that late ack as its own success. commandForward() accepts
 * only the ack, reject, or data marker for the command just written.
 */

#ifndef TEENSY_UART_H
#define TEENSY_UART_H

#include <Arduino.h>
#include "UartFrame.h"
#include "psram_buf.h"

static const size_t kTeensyUartFrameBufSize = 4100;

enum TeensyAckResult {
  kTeensyAckOk = 0,
  kTeensyAckTimeout = 1,
  kTeensyAckRejected = 2,
  kTeensyAckBusy = 3
};

class TeensyUart {
public:
  TeensyUart();

  void begin(HardwareSerial& serial);

  bool beginSession(uint32_t timeoutMs = 1000);
  void endSession();

  bool writeCommand(uint8_t cmd, const uint8_t* payload, uint8_t len);
  bool writeImageHeader(uint16_t pixelBytes, uint16_t width, uint16_t height);
  bool writeBytes(const uint8_t* data, size_t len);
  bool writeTrailer();

  TeensyAckResult waitAck(uint8_t cmd, uint32_t timeoutMs = 400);
  bool readReply(uint8_t marker, uint8_t* payload, size_t maxLen, size_t& payloadLen,
                 uint32_t timeoutMs, int expectedPayload = -1);
  bool readAnyReply(uint8_t* frame, size_t maxLen, size_t& frameLen, uint32_t timeoutMs);
  bool readCommandReply(uint8_t cmd, const uint8_t* payload, uint8_t len,
                        uint8_t* frame, size_t maxLen, size_t& frameLen, uint32_t timeoutMs);

  TeensyAckResult commandAck(uint8_t cmd, const uint8_t* payload, uint8_t len,
                             uint32_t timeoutMs = 400);
  bool commandReply(uint8_t cmd, const uint8_t* payload, uint8_t len,
                    uint8_t marker, uint8_t* out, size_t maxLen, size_t& outLen,
                    uint32_t timeoutMs, int expectedPayload = -1);

  bool sendLive(const uint8_t* rgb, uint8_t len);
  bool commandForward(uint8_t cmd, const uint8_t* payload, uint8_t len,
                      uint8_t* frame, size_t maxLen, size_t& frameLen,
                      uint32_t timeoutMs);

  bool takeCutoffNotice();

private:
  HardwareSerial* serial_;
  SemaphoreHandle_t mutex_;
  bool cutoffNotice_;
  UartAckGate ackGate_;
  uint8_t* frameBuf_;

  bool ensureFrameBuf();
  void drainRxUnlocked();
  void discardLateAckUnlocked(uint8_t cmd, uint32_t graceMs);
  void discardLateRxUnlocked(uint32_t graceMs);
  bool writeUnlocked(const uint8_t* data, size_t len);
  bool readByteUnlocked(uint8_t& byte, uint32_t startMs, uint32_t timeoutMs);
  bool noteReplyUnlocked(UartReplyParser& parser);
};

extern TeensyUart g_teensyUart;

#endif
