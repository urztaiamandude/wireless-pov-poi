#include <unity.h>

#include "PovImageFile.h"
#include "PovImageScale.h"

void testSquareScalesToTheStrip() {
  const PovImageSize fitted = fitPovImageSize(100, 100);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.width);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.height);
  TEST_ASSERT_TRUE(povImageFitsStrip(fitted.width, fitted.height));
}

void testWideAspectKeepsTheRatio() {
  const PovImageSize fitted = fitPovImageSize(200, 100);
  TEST_ASSERT_EQUAL_UINT16(64, fitted.width);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.height);
}

void testTallImageShrinksWidth() {
  const PovImageSize fitted = fitPovImageSize(64, 128);
  TEST_ASSERT_EQUAL_UINT16(16, fitted.width);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.height);
}

void testWidthCapShrinksHeight() {
  // 1000/32 = 31.25. Capping width at 400 scales height to round(32 * 400/1000) = 13.
  const PovImageSize fitted = fitPovImageSize(1000, 32);
  TEST_ASSERT_EQUAL_UINT16(400, fitted.width);
  TEST_ASSERT_EQUAL_UINT16(13, fitted.height);
  TEST_ASSERT_TRUE(povImageFitsStrip(fitted.width, fitted.height));
}

void testAlreadyStripSizedIsUnchanged() {
  const PovImageSize fitted = fitPovImageSize(96, 32);
  TEST_ASSERT_EQUAL_UINT16(96, fitted.width);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.height);
}

void testSmallImageScalesUp() {
  const PovImageSize fitted = fitPovImageSize(8, 8);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.width);
  TEST_ASSERT_EQUAL_UINT16(32, fitted.height);
}

void testZeroSizeDoesNotFit() {
  const PovImageSize fitted = fitPovImageSize(0, 40);
  TEST_ASSERT_FALSE(povImageFitsStrip(fitted.width, fitted.height));
  TEST_ASSERT_FALSE(povImageFitsStrip(0, 32));
  TEST_ASSERT_FALSE(povImageFitsStrip(401, 32));
  TEST_ASSERT_FALSE(povImageFitsStrip(32, 33));
  TEST_ASSERT_FALSE(povImageFitsStrip(400, 64));
}

void testNearestNeighborKeepsFeByte() {
  const uint8_t src[] = {
      10, 20, 0xFE,
      30, 40, 50};
  uint8_t row[6];
  scalePovImageRow(src, 2, 1, row, 2, 1, 0);
  TEST_ASSERT_EQUAL_UINT8(10, row[0]);
  TEST_ASSERT_EQUAL_UINT8(20, row[1]);
  TEST_ASSERT_EQUAL_UINT8(0xFE, row[2]);
  TEST_ASSERT_EQUAL_UINT8(30, row[3]);
  TEST_ASSERT_EQUAL_UINT8(40, row[4]);
  TEST_ASSERT_EQUAL_UINT8(50, row[5]);
}

void testNearestNeighborSamplesSourceRows() {
  // Two rows, top then bottom. One output row is the bottom source row,
  // because output row 0 is the bottom LED.
  const uint8_t src[] = {
      1, 2, 3,
      9, 9, 9};
  uint8_t row[3];
  scalePovImageRow(src, 1, 2, row, 1, 1, 0);
  TEST_ASSERT_EQUAL_UINT8(9, row[0]);
  TEST_ASSERT_EQUAL_UINT8(9, row[1]);
  TEST_ASSERT_EQUAL_UINT8(9, row[2]);
}

void testScalePutsTheTopSourceRowOnTheLastOutputRow() {
  // Column of two pixels: red on top, blue on the bottom.
  const uint8_t src[] = {
      255, 0, 0,
      0, 0, 255};
  uint8_t bottom[3];
  uint8_t top[3];
  scalePovImageRow(src, 1, 2, bottom, 1, 2, 0);
  scalePovImageRow(src, 1, 2, top, 1, 2, 1);
  TEST_ASSERT_EQUAL_UINT8(0, bottom[0]);
  TEST_ASSERT_EQUAL_UINT8(0, bottom[1]);
  TEST_ASSERT_EQUAL_UINT8(255, bottom[2]);
  TEST_ASSERT_EQUAL_UINT8(255, top[0]);
  TEST_ASSERT_EQUAL_UINT8(0, top[1]);
  TEST_ASSERT_EQUAL_UINT8(0, top[2]);
}

void testPov1HeaderAndBottomRow() {
  // 2x2 POV1. File row 0 is red (the top). File row 1 is blue (the bottom).
  const uint8_t header[20] = {
      0x31, 0x56, 0x4F, 0x50,
      1, 0, 0, 0,
      2, 0,
      2, 0,
      12, 0, 0, 0,
      0, 0, 0, 0};
  PovFileLayout layout;
  TEST_ASSERT_EQUAL(kPovFilePov1Header,
                    povFileIdentify(header, 4, 400, 32, &layout));
  TEST_ASSERT_EQUAL(kPovFilePov1,
                    povFileIdentify(header, 20, 400, 32, &layout));
  TEST_ASSERT_EQUAL_UINT16(2, layout.width);
  TEST_ASSERT_EQUAL_UINT16(2, layout.height);

  uint16_t x = 9;
  uint16_t y = 9;
  // pixel 0 is the top-left of the file → memory row 1 (the top LED).
  TEST_ASSERT_TRUE(povFilePixelCoord(layout, 0, &x, &y));
  TEST_ASSERT_EQUAL_UINT16(0, x);
  TEST_ASSERT_EQUAL_UINT16(1, y);
  // pixel 2 is the bottom-left of the file → memory row 0 (LED 0).
  TEST_ASSERT_TRUE(povFilePixelCoord(layout, 2, &x, &y));
  TEST_ASSERT_EQUAL_UINT16(0, x);
  TEST_ASSERT_EQUAL_UINT16(0, y);
}

void testNativeFileKeepsColumnOrder() {
  const uint8_t header[4] = {2, 0, 2, 0};
  PovFileLayout layout;
  TEST_ASSERT_EQUAL(kPovFileNative,
                    povFileIdentify(header, 4, 400, 32, &layout));
  uint16_t x = 0;
  uint16_t y = 0;
  // Column-major: index 0 is (0,0), index 1 is (0,1), index 2 is (1,0).
  TEST_ASSERT_TRUE(povFilePixelCoord(layout, 1, &x, &y));
  TEST_ASSERT_EQUAL_UINT16(0, x);
  TEST_ASSERT_EQUAL_UINT16(1, y);
  TEST_ASSERT_TRUE(povFilePixelCoord(layout, 2, &x, &y));
  TEST_ASSERT_EQUAL_UINT16(1, x);
  TEST_ASSERT_EQUAL_UINT16(0, y);
}

void testPov1RejectsABadSize() {
  uint8_t header[20] = {
      0x31, 0x56, 0x4F, 0x50,
      1, 0, 0, 0,
      2, 0,
      2, 0,
      0, 0, 0, 0,
      0, 0, 0, 0};
  PovFileLayout layout;
  TEST_ASSERT_EQUAL(kPovFileInvalid,
                    povFileIdentify(header, 20, 400, 32, &layout));
}

int main(int argc, char** argv) {
  (void)argc;
  (void)argv;
  UNITY_BEGIN();
  RUN_TEST(testSquareScalesToTheStrip);
  RUN_TEST(testWideAspectKeepsTheRatio);
  RUN_TEST(testTallImageShrinksWidth);
  RUN_TEST(testWidthCapShrinksHeight);
  RUN_TEST(testAlreadyStripSizedIsUnchanged);
  RUN_TEST(testSmallImageScalesUp);
  RUN_TEST(testZeroSizeDoesNotFit);
  RUN_TEST(testNearestNeighborKeepsFeByte);
  RUN_TEST(testNearestNeighborSamplesSourceRows);
  RUN_TEST(testScalePutsTheTopSourceRowOnTheLastOutputRow);
  RUN_TEST(testPov1HeaderAndBottomRow);
  RUN_TEST(testNativeFileKeepsColumnOrder);
  RUN_TEST(testPov1RejectsABadSize);
  return UNITY_END();
}
