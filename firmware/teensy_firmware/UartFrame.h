/*
 * Length-sized UART frames between the ESP32 and the Teensy.
 * No Arduino types. The host test and processSerialCommands() share this.
 *
 * Wire format stays 0xFF CMD LEN DATA 0xFE. LEN is the payload size the
 * sender already writes. 0xFE is the trailer and is read only after those
 * payload bytes, so a pixel, a color, or any other payload byte of 0xFE
 * does not end the frame. There is no extra checksum byte: existing tools
 * and docs/PROTOCOLS.md keep this layout.
 *
 * Every command except image upload uses one length byte:
 *   0xFF CMD LEN DATA[LEN] 0xFE
 *   total = 4 + LEN
 *
 * Image upload (0x02) uses a 16-bit pixel-byte count (high byte first).
 * That count is the RGB payload only. The four dimension bytes sit between
 * the length and the pixels and are not included in it:
 *   0xFF 0x02 len_hi len_lo width_lo width_hi height_lo height_hi RGB[len] 0xFE
 *   total = 9 + len
 *
 * A dropped start, length, payload, or trailer byte used to leave the next
 * frame sitting in a half-read buffer. The parser below times out a stalled
 * frame, rejects a length that cannot fit, and hunts for the next 0xFF
 * instead of treating leftover payload as a new command.
 */

#ifndef UART_FRAME_H
#define UART_FRAME_H

#include <stdint.h>
#include <string.h>

static const uint8_t kUartFrameStart = 0xFF;
static const uint8_t kUartFrameEnd = 0xFE;
static const uint8_t kUartCmdUploadImage = 0x02;
static const uint8_t kUartAckMarker = 0xAA;
static const uint8_t kUartRejectMarker = 0xAB;
static const uint8_t kUartCutoffMarker = 0xBC;

// Idle gap that ends a partial frame. One byte at 115200 is under 0.1 ms.
// 50 ms is long enough for a scheduling stall and short enough that the
// next command is not swallowed as payload.
static const uint32_t kUartFrameIdleTimeoutMs = 50;

enum UartFrameStatus {
  kUartNeedMore = 0,
  kUartTooBig = 1,
  kUartFrameReady = 2
};

enum UartParseEvent {
  kUartParseNone = 0,
  kUartParseReady = 1,
  kUartParseTimeout = 2,
  kUartParseResync = 3,
  kUartParseTooBig = 4
};

// 0 until the length bytes have arrived. Does not apply the buffer cap.
inline uint32_t uartCommandFrameLength(const uint8_t* buf, uint32_t filled) {
  if (buf == 0 || filled < 3 || buf[0] != kUartFrameStart) return 0;
  if (buf[1] == kUartCmdUploadImage) {
    if (filled < 4) return 0;
    const uint32_t pixels = ((uint32_t)buf[2] << 8) | buf[3];
    return 9u + pixels;
  }
  return 4u + (uint32_t)buf[2];
}

// kUartNeedMore while the length is still unknown or the body is short.
// kUartTooBig when the length field asks for more than maxSize bytes.
// kUartFrameReady once filled covers the whole frame, trailer included.
inline UartFrameStatus uartCommandFrameStatus(const uint8_t* buf, uint32_t filled, uint32_t maxSize) {
  if (buf == 0 || filled < 3 || buf[0] != kUartFrameStart) return kUartNeedMore;
  if (buf[1] == kUartCmdUploadImage && filled < 4) return kUartNeedMore;
  const uint32_t frameLen = uartCommandFrameLength(buf, filled);
  if (frameLen < 4u || frameLen > maxSize) return kUartTooBig;
  if (filled < frameLen) return kUartNeedMore;
  return kUartFrameReady;
}

// Fixed Teensy replies. 0 means the payload is a name list and has to be
// walked (0xCC, 0xCD) or the marker is unknown.
inline uint32_t uartFixedReplyFrameLength(uint8_t marker) {
  switch (marker) {
    case 0xAA: return 4;   // ack: cmd
    case 0xAB: return 4;   // reject: cmd
    case 0xBB: return 6;   // status: mode, index, sd
    case 0xBC: return 4;   // cutoff notice: 0x01
    case 0xBD: return 6;   // LED config: num, sacrificial, display
    case 0xBE: return 11;  // battery: 8 payload bytes
    case 0xB1: return 12;  // battery limits: 9 payload bytes
    case 0xBF: return 11;  // spin: 8 payload bytes
    case 0xB2: return 11;  // spin settings: 8 payload bytes
    case 0xB4: return 28;  // self-test: length byte 24, then 24 bytes
    case 0xDD: return 20;  // SD info: present, total[8], free[8]
    default: return 0;
  }
}

inline int uartFixedReplyPayloadLength(uint8_t marker) {
  const uint32_t frameLen = uartFixedReplyFrameLength(marker);
  if (frameLen < 3) return -1;
  return (int)(frameLen - 3u);
}

struct UartCommandParser {
  uint8_t* buf;
  uint32_t cap;
  uint32_t filled;
  uint32_t lastByteMs;
  uint32_t idleTimeoutMs;
  uint8_t haveByte;
};

inline void uartParserInit(UartCommandParser* parser, uint8_t* buf, uint32_t cap, uint32_t idleTimeoutMs) {
  if (parser == 0) return;
  parser->buf = buf;
  parser->cap = cap;
  parser->filled = 0;
  parser->lastByteMs = 0;
  parser->idleTimeoutMs = idleTimeoutMs;
  parser->haveByte = 0;
}

inline void uartParserReset(UartCommandParser* parser) {
  if (parser == 0) return;
  parser->filled = 0;
  parser->haveByte = 0;
}

// Hunt for the next 0xFF. fromIndex 1 skips the start byte of a frame whose
// trailer was wrong, so a dropped trailer can still recover the next command
// when that command's 0xFF is already in the buffer.
inline void uartParserResyncFrom(UartCommandParser* parser, uint32_t fromIndex) {
  if (parser == 0 || parser->buf == 0) return;
  uint32_t start = parser->filled;
  for (uint32_t i = fromIndex; i < parser->filled; i++) {
    if (parser->buf[i] == kUartFrameStart) {
      start = i;
      break;
    }
  }
  if (start >= parser->filled) {
    parser->filled = 0;
    parser->haveByte = 0;
    return;
  }
  const uint32_t kept = parser->filled - start;
  if (start > 0) memmove(parser->buf, parser->buf + start, kept);
  parser->filled = kept;
  parser->haveByte = 1;
}

inline void uartParserResync(UartCommandParser* parser) {
  uartParserResyncFrom(parser, 1);
}

inline UartParseEvent uartParserEvaluate(UartCommandParser* parser) {
  if (parser == 0 || parser->buf == 0) return kUartParseNone;
  if (parser->filled == 0) return kUartParseNone;
  if (parser->buf[0] != kUartFrameStart) {
    uartParserResyncFrom(parser, 0);
    return parser->filled > 0 ? kUartParseResync : kUartParseNone;
  }

  const UartFrameStatus status = uartCommandFrameStatus(parser->buf, parser->filled, parser->cap);
  if (status == kUartNeedMore) return kUartParseNone;
  if (status == kUartTooBig) {
    uartParserResync(parser);
    return kUartParseTooBig;
  }

  const uint32_t frameLen = uartCommandFrameLength(parser->buf, parser->filled);
  if (frameLen > 0 && parser->buf[frameLen - 1] == kUartFrameEnd) return kUartParseReady;

  uartParserResync(parser);
  return kUartParseResync;
}

inline UartParseEvent uartParserFeed(UartCommandParser* parser, uint8_t byte, uint32_t nowMs) {
  if (parser == 0 || parser->buf == 0 || parser->cap == 0) return kUartParseNone;

  if (parser->filled > 0 && parser->haveByte &&
      (nowMs - parser->lastByteMs) > parser->idleTimeoutMs) {
    uartParserReset(parser);
  }

  parser->lastByteMs = nowMs;
  parser->haveByte = 1;

  if (parser->filled == 0) {
    if (byte != kUartFrameStart) return kUartParseNone;
    parser->buf[parser->filled++] = byte;
    return kUartParseNone;
  }

  if (parser->filled >= parser->cap) {
    uartParserResync(parser);
    if (parser->filled == 0 && byte == kUartFrameStart) {
      parser->buf[parser->filled++] = byte;
    }
    return kUartParseTooBig;
  }

  parser->buf[parser->filled++] = byte;
  UartParseEvent event = uartParserEvaluate(parser);
  // A resync can leave a complete next frame already in the buffer.
  while (event == kUartParseResync || event == kUartParseTooBig) {
    const UartParseEvent next = uartParserEvaluate(parser);
    if (next == kUartParseNone) return event;
    event = next;
  }
  return event;
}

inline UartParseEvent uartParserIdle(UartCommandParser* parser, uint32_t nowMs) {
  if (parser == 0 || parser->filled == 0 || !parser->haveByte) return kUartParseNone;
  if ((nowMs - parser->lastByteMs) <= parser->idleTimeoutMs) return kUartParseNone;
  uartParserReset(parser);
  return kUartParseTimeout;
}

// Reply collector for the ESP32. Fixed markers are sized. Name lists
// (0xCC, 0xCD) are walked as count, then len+name, then the trailer.
struct UartReplyParser {
  uint8_t* buf;
  uint32_t cap;
  uint32_t filled;
  uint32_t lastByteMs;
  uint32_t idleTimeoutMs;
  uint8_t haveByte;
  uint8_t marker;
};

inline void uartReplyParserInit(UartReplyParser* parser, uint8_t* buf, uint32_t cap, uint32_t idleTimeoutMs) {
  if (parser == 0) return;
  parser->buf = buf;
  parser->cap = cap;
  parser->filled = 0;
  parser->lastByteMs = 0;
  parser->idleTimeoutMs = idleTimeoutMs;
  parser->haveByte = 0;
  parser->marker = 0;
}

inline void uartReplyParserReset(UartReplyParser* parser) {
  if (parser == 0) return;
  parser->filled = 0;
  parser->haveByte = 0;
  parser->marker = 0;
}

inline uint32_t uartNameListFrameLength(const uint8_t* buf, uint32_t filled, uint32_t cap) {
  // 0xFF marker count [len name]... 0xFE
  if (buf == 0 || filled < 4) return 0;
  const uint8_t count = buf[2];
  uint32_t pos = 3;
  for (uint8_t i = 0; i < count; i++) {
    if (pos >= filled) return 0;
    const uint8_t nameLen = buf[pos];
    pos += 1u + (uint32_t)nameLen;
    if (pos + 1u > cap) return cap + 1u;
  }
  return pos + 1u;
}

// 0xC5 is a counted bank-file chunk: 0xFF 0xC5 LEN DATA[LEN] 0xFE.
inline uint32_t uartCountedReplyFrameLength(const uint8_t* buf, uint32_t filled) {
  if (buf == 0 || filled < 3) return 0;
  return 4u + (uint32_t)buf[2];
}

inline UartFrameStatus uartReplyFrameStatus(const uint8_t* buf, uint32_t filled, uint32_t maxSize) {
  if (buf == 0 || filled < 2 || buf[0] != kUartFrameStart) return kUartNeedMore;
  const uint8_t marker = buf[1];
  uint32_t frameLen = uartFixedReplyFrameLength(marker);
  if (frameLen == 0) {
    if (marker == 0xC5 || marker == 0xC6) {
      frameLen = uartCountedReplyFrameLength(buf, filled);
      if (frameLen == 0) return kUartNeedMore;
    } else if (marker != 0xCC && marker != 0xCD) {
      return kUartTooBig;
    } else {
      frameLen = uartNameListFrameLength(buf, filled, maxSize);
      if (frameLen == 0) return kUartNeedMore;
    }
  }
  if (frameLen < 3u || frameLen > maxSize) return kUartTooBig;
  if (filled < frameLen) return kUartNeedMore;
  return kUartFrameReady;
}

inline UartParseEvent uartReplyParserFeed(UartReplyParser* parser, uint8_t byte, uint32_t nowMs) {
  if (parser == 0 || parser->buf == 0 || parser->cap == 0) return kUartParseNone;

  if (parser->filled > 0 && parser->haveByte &&
      (nowMs - parser->lastByteMs) > parser->idleTimeoutMs) {
    uartReplyParserReset(parser);
  }

  parser->lastByteMs = nowMs;
  parser->haveByte = 1;

  if (parser->filled == 0) {
    if (byte != kUartFrameStart) return kUartParseNone;
    parser->buf[parser->filled++] = byte;
    return kUartParseNone;
  }

  if (parser->filled >= parser->cap) {
    uartReplyParserReset(parser);
    if (byte == kUartFrameStart) parser->buf[parser->filled++] = byte;
    return kUartParseTooBig;
  }

  parser->buf[parser->filled++] = byte;
  if (parser->filled >= 2) parser->marker = parser->buf[1];

  const UartFrameStatus status = uartReplyFrameStatus(parser->buf, parser->filled, parser->cap);
  if (status == kUartNeedMore) return kUartParseNone;
  if (status == kUartTooBig) {
    uartReplyParserReset(parser);
    if (byte == kUartFrameStart) parser->buf[parser->filled++] = byte;
    return kUartParseTooBig;
  }

  uint32_t frameLen = uartFixedReplyFrameLength(parser->marker);
  if (frameLen == 0 && (parser->marker == 0xC5 || parser->marker == 0xC6)) {
    frameLen = uartCountedReplyFrameLength(parser->buf, parser->filled);
  }
  if (frameLen == 0) frameLen = uartNameListFrameLength(parser->buf, parser->filled, parser->cap);
  if (frameLen > 0 && parser->buf[frameLen - 1] == kUartFrameEnd) return kUartParseReady;

  uartReplyParserReset(parser);
  if (byte == kUartFrameStart) parser->buf[parser->filled++] = byte;
  return kUartParseResync;
}

inline UartParseEvent uartReplyParserIdle(UartReplyParser* parser, uint32_t nowMs) {
  if (parser == 0 || parser->filled == 0 || !parser->haveByte) return kUartParseNone;
  if ((nowMs - parser->lastByteMs) <= parser->idleTimeoutMs) return kUartParseNone;
  uartReplyParserReset(parser);
  return kUartParseTimeout;
}

inline bool uartCommandSendsAck(uint8_t cmd) {
  switch (cmd) {
    case 0x01:
    case 0x02:
    case 0x03:
    case 0x04:
    case 0x06:
    case 0x07:
    case 0x08:
    case 0x09:
    case 0x0B:
    case 0x0C:
    case 0x13:
    case 0x16:
    case 0x18:
    case 0x20:
    case 0x22:
    case 0x24:
    case 0x25:
      return true;
    case 0x30:
      return true;
    default:
      return false;
  }
}

// Data marker the Teensy sends for this command, or 0 when the reply is an
// ack/reject, or when the command has no reply (live 0x05).
inline uint8_t uartCommandDataMarker(uint8_t cmd, const uint8_t* payload, uint8_t payloadLen) {
  switch (cmd) {
    case 0x0A: return 0xBD;
    case 0x10: return 0xBB;
    case 0x11: return 0xBE;
    case 0x12: return 0xB1;
    case 0x14: return 0xBF;
    case 0x15: return 0xB2;
    case 0x17: return 0xB4;
    case 0x19:
      if (payload != 0 && payloadLen >= 1 && payload[0] == 0) return 0xC5;
      return 0;
    case 0x25:
      // Read and stat reply with a counted chunk. Writes ack.
      if (payload != 0 && payloadLen >= 1 && (payload[0] == 1 || payload[0] == 9)) return 0xC6;
      return 0;
    case 0x21: return 0xCC;
    case 0x23: return 0xDD;
    case 0x30:
      if (payload != 0 && payloadLen >= 1 && payload[0] == 0x03) return 0xCD;
      return 0;
    default: return 0;
  }
}

inline bool uartAckMatches(const uint8_t* frame, uint32_t filled, uint8_t cmd) {
  return frame != 0 && filled >= 4 && frame[0] == kUartFrameStart &&
         frame[1] == kUartAckMarker && frame[2] == cmd && frame[3] == kUartFrameEnd;
}

inline bool uartRejectMatches(const uint8_t* frame, uint32_t filled, uint8_t cmd) {
  return frame != 0 && filled >= 4 && frame[0] == kUartFrameStart &&
         frame[1] == kUartRejectMarker && frame[2] == cmd && frame[3] == kUartFrameEnd;
}

// 1 when this complete reply is the ack, reject, or data marker for cmd.
// A late reply from an earlier command does not match.
inline int uartReplyBelongsToCommand(uint8_t cmd, const uint8_t* payload, uint8_t payloadLen,
                                     const uint8_t* frame, uint32_t frameLen) {
  if (frame == 0 || frameLen < 3 || frame[0] != kUartFrameStart) return 0;
  if (uartAckMatches(frame, frameLen, cmd) || uartRejectMatches(frame, frameLen, cmd)) return 1;
  const uint8_t marker = uartCommandDataMarker(cmd, payload, payloadLen);
  return (marker != 0 && frame[1] == marker) ? 1 : 0;
}

// Length of a complete Teensy reply already in buf, or 0 if it is not complete.
inline uint32_t uartReplyFrameLength(const uint8_t* buf, uint32_t filled, uint32_t cap) {
  if (uartReplyFrameStatus(buf, filled, cap) != kUartFrameReady) return 0;
  const uint8_t marker = buf[1];
  uint32_t frameLen = uartFixedReplyFrameLength(marker);
  if (frameLen == 0 && (marker == 0xC5 || marker == 0xC6)) {
    frameLen = uartCountedReplyFrameLength(buf, filled);
  }
  if (frameLen == 0) frameLen = uartNameListFrameLength(buf, filled, cap);
  return frameLen;
}

// BLE notify from a complete Teensy reply, matching docs/BLE_PROTOCOL.md.
// Ack and reject are four bytes with no length field, so the notify is
// D0 AA D1 or D0 AB D1. 0xB4 drops its length byte. Other counted replies
// have no length byte: D0 marker payload D1. Name lists keep count and names.
inline uint32_t uartReplyToBleNotify(const uint8_t* frame, uint32_t frameLen,
                                     uint8_t* out, uint32_t outCap) {
  if (frame == 0 || out == 0 || frameLen < 3 || outCap < 3) return 0;
  if (frame[0] != kUartFrameStart || frame[frameLen - 1] != kUartFrameEnd) return 0;
  const uint8_t marker = frame[1];
  out[0] = 0xD0;
  out[1] = marker;
  if (marker == kUartAckMarker || marker == kUartRejectMarker) {
    out[2] = 0xD1;
    return 3;
  }
  uint32_t payloadStart = 2;
  if (marker == 0xB4 || marker == 0xC5 || marker == 0xC6) payloadStart = 3;
  if (frameLen < payloadStart + 1u) return 0;
  const uint32_t payloadLen = frameLen - payloadStart - 1u;
  if (3u + payloadLen > outCap) return 0;
  if (payloadLen > 0) memcpy(out + 2, frame + payloadStart, payloadLen);
  out[2 + payloadLen] = 0xD1;
  return 3u + payloadLen;
}

// After a command timeout, a matching ack can still be on the wire. Hold that
// command id until the late ack is discarded, so a retry does not treat it as
// its own success. 0xFF means nothing is waiting to be discarded.
static const uint8_t kUartAckGateNone = 0xFF;

struct UartAckGate {
  uint8_t discardCmd;
};

inline void uartAckGateInit(UartAckGate* gate) {
  if (gate == 0) return;
  gate->discardCmd = kUartAckGateNone;
}

inline void uartAckGateTimeout(UartAckGate* gate, uint8_t cmd) {
  if (gate == 0) return;
  gate->discardCmd = cmd;
}

inline void uartAckGateClear(UartAckGate* gate) {
  if (gate == 0) return;
  gate->discardCmd = kUartAckGateNone;
}

// 1 if this frame is the late ack or reject and should be dropped.
inline int uartAckGateDiscardLate(UartAckGate* gate, const uint8_t* frame, uint32_t filled) {
  if (gate == 0 || gate->discardCmd == kUartAckGateNone) return 0;
  if (uartAckMatches(frame, filled, gate->discardCmd) ||
      uartRejectMatches(frame, filled, gate->discardCmd)) {
    gate->discardCmd = kUartAckGateNone;
    return 1;
  }
  return 0;
}

#endif
