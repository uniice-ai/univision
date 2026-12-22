#include "univision/image/image.h"
#include "univision/image/opencv.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>

#include <gtest/gtest.h>

namespace uniice::vision::image {
namespace {
using core::ImageFrame;
using core::PixelFormat;

constexpr int kWidth = 32;
constexpr int kHeight = 16;
constexpr int kArea = kWidth * kHeight;

// 亮度和色度使用不同步长，末行均省略填充，平面间保留空隙。
ImageFrame MakeFrame(PixelFormat format) {
  ImageFrame frame;
  frame.width = kWidth;
  frame.height = kHeight;
  frame.format = format;
  frame.planes = {{3, 40, 15 * 40 + kWidth}, {647, 48, 7 * 48 + kWidth}};
  const auto& y = frame.planes[0];
  const auto& uv = frame.planes[1];
  auto storage = std::make_shared<core::Buffer>(uv.offset + uv.size);
  // BT.601 限幅红色，交换 UV 后应得到同样的颜色。
  for (int row = 0; row < kHeight; ++row) {
    std::fill_n(storage->data() + y.offset + row * y.stride, kWidth, 82);
  }
  for (int row = 0; row < kHeight / 2; ++row) {
    auto* line = storage->data() + uv.offset + row * uv.stride;
    for (int col = 0; col < kWidth; col += 2) {
      line[col] = format == PixelFormat::kNv12 ? 90 : 240;
      line[col + 1] = format == PixelFormat::kNv12 ? 240 : 90;
    }
  }
  frame.buffer = storage;
  return frame;
}

TEST(Yuv, PaddedPlanesProduceRedCanvasAndRgbTensor) {
  for (const auto format : {PixelFormat::kNv12, PixelFormat::kNv21}) {
    const auto frame = MakeFrame(format);
    auto canvas = CopyBgr(frame);
    ASSERT_EQ(canvas.type(), CV_8UC3);
    ASSERT_EQ(canvas.size(), cv::Size(kWidth, kHeight));
    const auto pixel = canvas.at<cv::Vec3b>(kHeight - 1, kWidth - 1);
    EXPECT_LE(pixel[0], 2);
    EXPECT_LE(pixel[1], 2);
    EXPECT_GE(pixel[2], 253);
    canvas.setTo(cv::Scalar::all(0));
    const auto tensor = Prepare(frame, kWidth, kHeight);
    ASSERT_EQ(tensor.rgb.size(), 3u * kArea);
    for (int i = 0; i < kArea; ++i) {
      EXPECT_NEAR(tensor.rgb[i], 1.f, 2.f / 255);
      EXPECT_NEAR(tensor.rgb[i + kArea], 0.f, 2.f / 255);
      EXPECT_NEAR(tensor.rgb[i + 2 * kArea], 0.f, 2.f / 255);
    }
  }
}

void ExpectInvalid(const ImageFrame& frame) {
  EXPECT_THROW(CopyBgr(frame), std::invalid_argument);
  EXPECT_THROW(Prepare(frame, kWidth, kHeight), std::invalid_argument);
}

TEST(Yuv, RejectsTruncatedOverlappingAndMissingPlanes) {
  for (const auto format : {PixelFormat::kNv12, PixelFormat::kNv21}) {
    const auto valid = MakeFrame(format);
    for (int plane : {0, 1}) {
      auto frame = valid;
      --frame.planes[plane].size;
      ExpectInvalid(frame);
      frame = valid;
      frame.planes[plane].stride = kWidth - 1;
      ExpectInvalid(frame);
      frame = valid;
      frame.planes[plane].offset = std::numeric_limits<std::size_t>::max();
      ExpectInvalid(frame);
    }
    auto frame = valid;
    frame.planes[1].offset = frame.planes[0].offset + frame.planes[0].size - 1;
    ExpectInvalid(frame);
    frame = valid;
    --frame.width;
    ExpectInvalid(frame);
    frame = valid;
    --frame.height;
    ExpectInvalid(frame);
    frame = valid;
    frame.planes.pop_back();
    ExpectInvalid(frame);
  }
}

TEST(CopyBgr, DrawingOnBgrCanvasCannotOverwriteInput) {
  ImageFrame frame;
  frame.width = 1;
  frame.height = 1;
  frame.format = PixelFormat::kBgr8;
  frame.planes = {{1, 3, 3}};
  auto buffer = std::make_shared<core::Buffer>(4);
  buffer->data()[1] = 17;
  frame.buffer = buffer;
  auto canvas = CopyBgr(frame);
  EXPECT_EQ(canvas.at<cv::Vec3b>(0, 0)[0], 17);
  canvas.setTo(cv::Scalar::all(0));
  EXPECT_EQ(frame.buffer->data()[1], 17);
}

TEST(TensorProcessor, AppliesScaleAndFillToBothLayouts) {
  ImageFrame frame;
  frame.width = 2;
  frame.height = 1;
  frame.format = PixelFormat::kBgr8;
  frame.planes = {{0, 6, 6}};
  auto buffer = std::make_shared<core::Buffer>(6);
  for (int i = 0; i < 6; ++i) buffer->data()[i] = 2 * (i + 1);
  frame.buffer = buffer;

  // 目标画布多出的一行位于下方，填充色与原始像素使用相同缩放因子。
  const auto cpu = MakeTensorProcessor("cpu");
  const auto chw = cpu->Prepare(frame, 2, 2, {18, 0.5f, true});
  const auto hwc = cpu->Prepare(frame, 2, 2, {18, 0.5f, false});
  EXPECT_EQ(chw.rgb, (std::vector<float>{3, 6, 9, 9, 2, 5, 9, 9, 1, 4, 9, 9}));
  EXPECT_EQ(hwc.rgb, (std::vector<float>{3, 2, 1, 6, 5, 4, 9, 9, 9, 9, 9, 9}));
}

TEST(TensorProcessor, RejectsUnknownBackendAndInvalidScale) {
  EXPECT_THROW(MakeTensorProcessor(""), std::invalid_argument);
  EXPECT_THROW(MakeTensorProcessor("gpu"), std::invalid_argument);
  const auto frame = MakeFrame(PixelFormat::kNv12);
  const auto cpu = MakeTensorProcessor("cpu");
  for (float scale : {0.f, -1.f, std::numeric_limits<float>::infinity(),
                      std::numeric_limits<float>::quiet_NaN(),
                      std::numeric_limits<float>::max()}) {
    EXPECT_THROW(cpu->Prepare(frame, kWidth, kHeight, {114, scale, true}),
                 std::invalid_argument);
  }
}

}  // namespace
}  // namespace uniice::vision::image
