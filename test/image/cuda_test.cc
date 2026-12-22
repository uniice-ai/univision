#include "univision/image/processor.h"

#include <algorithm>
#include <limits>
#include <memory>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace uniice::vision::image {
namespace {
using core::ImageFrame;
using core::PixelFormat;

// 非零偏移、行间填充、末行无填充。三通道取不同梯度，便于辨认通道和步长错误。
ImageFrame MakeRgbFrame() {
  ImageFrame frame;
  frame.key = {7, 2, 5, 1000, core::ClockDomain::kSensor};
  frame.receive_monotonic_ns = 1200;
  frame.width = 5;
  frame.height = 3;
  frame.format = PixelFormat::kRgb8;
  frame.planes = {{3, 19, 53}};
  auto bytes = std::make_shared<core::Buffer>(56);
  std::fill_n(bytes->data(), bytes->size(), 255);
  for (int y = 0; y < 3; ++y) {
    for (int x = 0; x < 5; ++x) {
      auto* rgb = bytes->data() + 3 + y * 19 + x * 3;
      rgb[0] = 150 + x * 10;
      rgb[1] = 60 + y * 20;
      rgb[2] = 10 + x + y;
    }
  }
  frame.buffer = bytes;
  return frame;
}

void ExpectEquivalent(const ImageFrame& src, const ImageFrame& expected,
                      const ImageFrame& actual, int tolerance = 0) {
  EXPECT_EQ(actual.key.camera_id, src.key.camera_id);
  EXPECT_EQ(actual.key.session_id, src.key.session_id);
  EXPECT_EQ(actual.key.sequence, src.key.sequence);
  EXPECT_EQ(actual.key.timestamp_ns, src.key.timestamp_ns);
  EXPECT_EQ(actual.key.clock_domain, src.key.clock_domain);
  EXPECT_EQ(actual.receive_monotonic_ns, src.receive_monotonic_ns);
  EXPECT_EQ(actual.memory_type, core::MemoryType::kHost);
  EXPECT_NE(actual.buffer, src.buffer);
  ASSERT_EQ(actual.width, expected.width);
  ASSERT_EQ(actual.height, expected.height);
  ASSERT_EQ(actual.format, expected.format);
  ASSERT_TRUE(actual.HasValidPlaneBounds());
  ASSERT_EQ(actual.planes.size(), 1u);
  const auto& plane = actual.planes.front();
  const auto row_bytes = expected.planes.front().stride;
  ASSERT_GE(plane.stride, row_bytes);
  ASSERT_GE(plane.size, row_bytes);
  ASSERT_LE(actual.height - 1, (plane.size - row_bytes) / plane.stride);
  // 只比较有效像素，允许 CUDA 与 CPU 输出使用不同的行对齐。
  for (size_t y = 0; y < actual.height; ++y) {
    const auto* row = actual.buffer->data() + plane.offset + y * plane.stride;
    const auto* reference = expected.buffer->data() + y * row_bytes;
    for (size_t i = 0; i < row_bytes; ++i) {
      ASSERT_NEAR(row[i], reference[i], tolerance) << "row=" << y << " byte=" << i;
    }
  }
}

TEST(CudaProcessor, CropsBorrowedBgrWithOriginalPitch) {
  auto src = MakeRgbFrame();
  src.format = PixelFormat::kBgr8;
  const Region roi{2, 1, {3, 2}};
  const auto crop = MakeCudaProcessor()->Crop(src, roi);
  ExpectEquivalent(src, MakeOpenCvProcessor()->Crop(src, roi), crop);
  // 直接核对原始偏移和末行末像素，避免两个后端共享同一读取错误。
  ASSERT_EQ(crop.buffer->size(), 18u);
  EXPECT_EQ(crop.buffer->data()[0], 170);
  EXPECT_EQ(crop.buffer->data()[17], 16);
}

TEST(CudaProcessor, CropAndColorPreserveSourceAndMetadata) {
  const auto cpu = MakeOpenCvProcessor();
  const auto gpu = MakeCudaProcessor();
  const auto src = MakeRgbFrame();
  const auto* data = src.buffer->data();
  const std::vector<uint8_t> before(data, data + src.buffer->size());

  // 裁剪到右下边界，首像素对应原图 (3, 1)，输出应为 BGR。
  const Region roi{3, 1, {2, 2}};
  const auto crop = gpu->Crop(src, roi);
  ASSERT_NO_FATAL_FAILURE(ExpectEquivalent(src, cpu->Crop(src, roi), crop));
  const auto* pixel = crop.buffer->data() + crop.planes.front().offset;
  EXPECT_EQ(pixel[0], 14);
  EXPECT_EQ(pixel[1], 80);
  EXPECT_EQ(pixel[2], 180);
  for (auto format : {PixelFormat::kBgr8, PixelFormat::kRgb8, PixelFormat::kGray8}) {
    const auto converted = gpu->ConvertColor(src, format);
    ExpectEquivalent(src, cpu->ConvertColor(src, format), converted,
                     format == PixelFormat::kGray8 ? 1 : 0);
  }
  EXPECT_TRUE(std::equal(before.begin(), before.end(), data));
  // 后续转换不能覆盖已经返回的裁剪结果。
  ExpectEquivalent(src, cpu->Crop(src, roi), crop);
}

TEST(CudaProcessor, ResizeAndLetterboxAgreeWithinOneLevel) {
  const auto cpu = MakeOpenCvProcessor();
  const auto gpu = MakeCudaProcessor();
  const auto src = MakeRgbFrame();
  for (Size size : {Size{2, 2}, Size{9, 7}, Size{1, 1}}) {
    ExpectEquivalent(src, cpu->Resize(src, size), gpu->Resize(src, size), 1);
  }

  // 分别出现纵向和横向奇数余量，多出的一行或一列放在下侧或右侧。
  constexpr uint8_t kFill = 37;
  for (Size size : {Size{10, 9}, Size{8, 3}}) {
    const auto expected = cpu->Letterbox(src, size, kFill);
    const auto actual = gpu->Letterbox(src, size, kFill);
    ASSERT_NO_FATAL_FAILURE(ExpectEquivalent(src, expected.frame, actual.frame, 1));
    const auto& content = actual.content;
    EXPECT_EQ(content.x, expected.content.x);
    EXPECT_EQ(content.y, expected.content.y);
    EXPECT_EQ(content.size.width, expected.content.size.width);
    EXPECT_EQ(content.size.height, expected.content.size.height);
    const auto& plane = actual.frame.planes.front();
    for (int y = 0; y < size.height; ++y) {
      for (int x = 0; x < size.width; ++x) {
        if (x >= content.x && x < content.x + content.size.width &&
            y >= content.y && y < content.y + content.size.height) continue;
        const auto* pixel = actual.frame.buffer->data() + plane.offset +
                            y * plane.stride + x * 3;
        for (int c = 0; c < 3; ++c) EXPECT_EQ(pixel[c], kFill);
      }
    }
  }
}

TEST(CudaProcessor, RejectsInvalidGeometryFormatAndTruncatedInput) {
  const auto gpu = MakeCudaProcessor();
  auto src = MakeRgbFrame();
  EXPECT_THROW(gpu->Resize(src, {0, 3}), std::invalid_argument);
  EXPECT_THROW(gpu->Letterbox(src, {5, -1}, 0), std::invalid_argument);
  EXPECT_THROW(gpu->Crop(src, {-1, 0, {1, 1}}), std::invalid_argument);
  EXPECT_THROW(gpu->Crop(src, {4, 1, {2, 2}}), std::invalid_argument);
  EXPECT_THROW(gpu->Crop(src, {std::numeric_limits<int>::max(), 0, {1, 1}}),
               std::invalid_argument);
  EXPECT_THROW(gpu->ConvertColor(src, PixelFormat::kMjpeg), std::invalid_argument);
  --src.planes[0].size;
  EXPECT_THROW(gpu->Resize(src, {3, 3}), std::invalid_argument);
  src.buffer.reset();
  EXPECT_THROW(gpu->ConvertColor(src, PixelFormat::kBgr8), std::invalid_argument);
}

}  // namespace
}  // namespace uniice::vision::image
