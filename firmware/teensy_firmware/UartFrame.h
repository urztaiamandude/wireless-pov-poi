/*
 * Length-sized UART frames between the ESP32 and the Teensy.
 * No Arduino types. The host test and processSerialCommands() share this.
 *
 * Wire format stays 0xFF CMD LEN DATA 0xFE. LEN is the payload size the
 * sender already writes. 0xFE is the trailer and is read only after those
 * payload bytes, so a pixel, a color, or any other payload byte of 0xFE
 * does not end the frame.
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
 */

#ifndef UART_FRAME_H
#define UART_FRAME_H

#include <stdint.h>

static const uint8_t kUartFrameStart = 0xFF;
static const uint8_t kUartFrameEnd = 0xFE;
static const uint8_t kUartCmdUploadImage = 0x02;

enum UartFrameStatus {
  kUartNeedMore = 0,
  kUartTooBig = 1,
  kUartFrameReady = 2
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

#endif
