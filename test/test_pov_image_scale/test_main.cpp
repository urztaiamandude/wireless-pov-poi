#include <unity.h>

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
  // Two rows. Scaling to one row reads the first source row.
  const uint8_t src[] = {
      1, 2, 3,
      9, 9, 9};
  uint8_t row[3];
  scalePovImageRow(src, 1, 2, row, 1, 1, 0);
  TEST_ASSERT_EQUAL_UINT8(1, row[0]);
  TEST_ASSERT_EQUAL_UINT8(2, row[1]);
  TEST_ASSERT_EQUAL_UINT8(3, row[2]);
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
  return UNITY_END();
}
