#include "univision/image/processor.h"
#include "univision/image/opencv.h"

#include <gtest/gtest.h>

#include <limits>
#include <stdexcept>

namespace uniice::vision::image {
namespace {

TEST(ImageProcessor, DrawingCopyCannotModifyBorrowedBgr) {
  core::ImageFrame src;
  src.format = core::PixelFormat::kBgr8;
  src.width = src.height = 1;
  src.planes = {{0, 3, 3}};
  auto bytes = std::make_shared<core::Buffer>(3);
  bytes->data()[0] = 42;
  src.buffer = bytes;
  auto canvas = CopyBgr(src);
  canvas.data[0] = 0;
  EXPECT_EQ(bytes->data()[0], 42);
}

TEST(ImageProcessor, GeometryAndFrameOwnership) {
  core::ImageFrame src;
  src.key = {7, 2, 5, 1000, core::ClockDomain::kSensor};
  src.receive_monotonic_ns = 1200;
  src.format = core::PixelFormat::kRgb8;
  src.width = 3;
  src.height = 2;
  src.planes = {{0, 10, 19}};
  auto bytes = std::make_shared<core::Buffer>(19);
  bytes->data()[13] = 255;
  src.buffer = bytes;

  auto processor = MakeOpenCvProcessor();
  auto roi = processor->Crop(src, {1, 1, {1, 1}});
  EXPECT_EQ(roi.buffer->data()[2], 255);
  EXPECT_NE(roi.buffer, src.buffer);
  EXPECT_EQ(roi.key.sequence, 5u);
  EXPECT_EQ(roi.receive_monotonic_ns, 1200u);
  EXPECT_EQ(processor->Resize(roi, {2, 4}).buffer->size(), 24u);
  auto gray = processor->ConvertColor(roi, core::PixelFormat::kGray8);
  EXPECT_EQ(gray.buffer->size(), 1u);
  EXPECT_EQ(gray.buffer->data()[0], 76);
  auto padded = processor->Letterbox(src, {6, 7}, 114);
  EXPECT_EQ(padded.content.y, 1);
  EXPECT_EQ(padded.content.size.height, 4);
  EXPECT_EQ(padded.frame.buffer->data()[0], 114);
  EXPECT_THROW(processor->Crop(src, {std::numeric_limits<int>::max(), 0, {1, 1}}),
               std::invalid_argument);
  EXPECT_THROW(processor->Resize(src, {0, 4}), std::invalid_argument);
}

}  // namespace
}  // namespace uniice::vision::image
