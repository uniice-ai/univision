#include "univision/inference/image.h"

#include <algorithm>
#include <cmath>

#include <gtest/gtest.h>
#include <opencv2/imgproc.hpp>

namespace uniice::vision::inference {
namespace {

// 同一块带偏移与跨行填充的输入反复借还。归还后马上覆盖，检查上次输出独立。
TEST(CudaImage, MatchesOpenCvAfterImmediateBufferReuse) {
  constexpr int kCols = 113;
  constexpr int kRows = 71;
  constexpr int kStride = kCols * 3 + 13;
  constexpr int kOffset = 5;
  core::BufferPool pool(1, kOffset + kStride * kRows);
  double max_error = 0;
  for (int iteration = 0; iteration < 32; ++iteration) {
    auto buffer = pool.TryAcquire();
    ASSERT_TRUE(buffer);
    cv::Mat input(kRows, kCols, CV_8UC3, buffer->data() + kOffset, kStride);
    cv::RNG rng(iteration + 1);
    rng.fill(input, cv::RNG::UNIFORM, 0, 256);
    core::ImageFrame frame;
    frame.width = kCols;
    frame.height = kRows;
    frame.format = core::PixelFormat::kRgb8;
    frame.planes.push_back({kOffset, kStride, kStride * kRows});
    frame.buffer = buffer;
    const int side = iteration % 2 ? 160 : 64;
    const int rows = std::round(static_cast<double>(side) * kRows / kCols);
    cv::Mat reference;
    cv::resize(input, reference, {side, rows});
    const auto result = Prepare(frame, side, side);

    frame.buffer.reset();
    buffer.reset();
    auto recycled = pool.TryAcquire();
    ASSERT_TRUE(recycled);
    std::fill_n(recycled->data(), recycled->size(), 0);
    ASSERT_EQ(result.rgb.size(), 3u * side * side);
    ASSERT_EQ(result.top, (side - rows) / 2);
    for (int y = 0; y < side; ++y) {
      const int row = y - result.top;
      for (int x = 0; x < side; ++x) {
        for (int c = 0; c < 3; ++c) {
          const int expected = row < 0 || row >= rows
                                   ? 114 : reference.at<cv::Vec3b>(row, x)[c];
          const float actual = result.rgb[(c * side + y) * side + x];
          if (!std::isfinite(actual)) FAIL() << "nonfinite tensor";
          max_error = std::max(max_error, std::abs(actual * 255.0 - expected));
        }
      }
    }
  }
  RecordProperty("max_error_rgb8", std::to_string(max_error));
  // OpenCV 定点系数与浮点插值允许一个 RGB8 量化级的舍入偏差。
  EXPECT_LE(max_error, 1.0001);
}

}  // namespace
}  // namespace uniice::vision::inference
