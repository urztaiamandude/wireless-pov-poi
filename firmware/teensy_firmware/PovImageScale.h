/*
 * Fit a raw RGB image to the 32-pixel strip before it is stored.
 * No Arduino types. The ESP32 upload handler and the host test share this.
 *
 * Height becomes 32 and width scales by the same factor, so the aspect
 * ratio holds. Width is capped at 400. When that cap binds, height shrinks
 * with the same scale instead of stretching the picture. The Teensy pixel
 * array is 400 by 32; povImageFitsStrip is the check that refuses anything
 * larger before a write.
 */

#ifndef POV_IMAGE_SCALE_H
#define POV_IMAGE_SCALE_H

#include <stdint.h>

static const uint16_t kPovImageMaxWidth = 400;
static const uint16_t kPovImageHeight = 32;

// 400 * 32 * 3 = 38400, which fits the 16-bit image length on the UART.
static_assert(kPovImageMaxWidth * kPovImageHeight * 3u <= 65535u,
              "scaled RGB must fit the 16-bit image length");

struct PovImageSize {
  uint16_t width;
  uint16_t height;
};

inline bool povImageFitsStrip(uint16_t width, uint16_t height) {
  return width >= 1 && height >= 1 &&
         width <= kPovImageMaxWidth && height <= kPovImageHeight;
}

// Round half up. A zero source side returns 0×0, which does not fit the strip.
inline PovImageSize fitPovImageSize(uint16_t srcWidth, uint16_t srcHeight) {
  PovImageSize out;
  out.width = 0;
  out.height = 0;
  if (srcWidth == 0 || srcHeight == 0) return out;

  uint32_t width = ((uint32_t)kPovImageHeight * srcWidth + srcHeight / 2u) / srcHeight;
  if (width < 1u) width = 1u;
  uint32_t height = kPovImageHeight;
  if (width > kPovImageMaxWidth) {
    const uint32_t uncapped = width;
    width = kPovImageMaxWidth;
    height = ((uint32_t)kPovImageHeight * kPovImageMaxWidth + uncapped / 2u) / uncapped;
    if (height < 1u) height = 1u;
    if (height > kPovImageHeight) height = kPovImageHeight;
  }
  out.width = (uint16_t)width;
  out.height = (uint16_t)height;
  return out;
}

// One output row, nearest neighbor. dstRow must hold dstWidth * 3 bytes.
//
// src is top-first, the order a canvas or PNG uses. dstY 0 is the bottom
// of the picture: the Teensy stores that row at pixels[column][0] and
// displayImage() copies it to LED 0. Sampling
// sy = srcHeight-1-(srcHeight*dstY/dstHeight) is the one vertical flip
// for every POST /api/image. Callers leave the buffer top-first. The
// on-device page's Flip Vertical checkbox flips before this, so checking
// it turns the picture upside down relative to a correct upload.
inline void scalePovImageRow(
    const uint8_t* src, uint16_t srcWidth, uint16_t srcHeight,
    uint8_t* dstRow, uint16_t dstWidth, uint16_t dstHeight, uint16_t dstY) {
  if (src == 0 || dstRow == 0) return;
  if (srcWidth == 0 || srcHeight == 0 || dstWidth == 0 || dstHeight == 0) return;
  if (dstY >= dstHeight) return;

  uint32_t srcRow = ((uint32_t)srcHeight * dstY) / dstHeight;
  if (srcRow >= srcHeight) srcRow = (uint32_t)srcHeight - 1u;
  uint16_t sy = (uint16_t)((srcHeight - 1u) - srcRow);

  for (uint16_t x = 0; x < dstWidth; x++) {
    uint16_t sx = (uint16_t)(((uint32_t)x * srcWidth) / dstWidth);
    if (sx >= srcWidth) sx = (uint16_t)(srcWidth - 1);
    const uint8_t* sp = src + ((uint32_t)sy * srcWidth + sx) * 3u;
    uint8_t* dp = dstRow + (uint32_t)x * 3u;
    dp[0] = sp[0];
    dp[1] = sp[1];
    dp[2] = sp[2];
  }
}

#endif
