#include "univision/image/processor.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <opencv2/imgproc.hpp>

#include "univision/image/opencv.h"

namespace uniice::vision::image {
namespace {
using core::ImageFrame;
using core::PixelFormat;

void CheckSize(Size size) {
  if (size.width <= 0 || size.height <= 0 ||
      size.width > 16384 || size.height > 16384) {
    throw std::invalid_argument("invalid output size");
  }
}

ImageFrame CopyPixels(const ImageFrame& src, const cv::Mat& pixels,
                      PixelFormat format = PixelFormat::kBgr8) {
  // 将可能带偏移或行填充的视图压紧，输出不再引用输入或 OpenCV 临时内存。
  const auto stride = pixels.cols * pixels.elemSize();
  auto storage = std::make_shared<core::Buffer>(stride * pixels.rows);
  pixels.copyTo(cv::Mat(pixels.size(), pixels.type(), storage->data()));
  ImageFrame output;
  output.key = src.key;
  output.receive_monotonic_ns = src.receive_monotonic_ns;
  output.width = pixels.cols;
  output.height = pixels.rows;
  output.format = format;
  output.planes = {{0, stride, storage->size()}};
  output.buffer = std::move(storage);
  return output;
}

class OpenCvProcessor final : public IImageProcessor {
 public:
  ImageFrame Resize(const ImageFrame& src, Size size) const override {
    CheckSize(size);
    cv::Mat resized;
    cv::resize(CopyBgr(src), resized, {size.width, size.height});
    return CopyPixels(src, resized);
  }

  ImageFrame Crop(const ImageFrame& src, Region roi) const override {
    CheckSize(roi.size);
    const auto bgr = CopyBgr(src);
    if (roi.x < 0 || roi.y < 0 || roi.x > bgr.cols - roi.size.width ||
        roi.y > bgr.rows - roi.size.height) {
      throw std::invalid_argument("crop outside image");
    }
    return CopyPixels(src, bgr(cv::Rect(roi.x, roi.y, roi.size.width, roi.size.height)));
  }

  ImageFrame ConvertColor(const ImageFrame& src, PixelFormat format) const override {
    auto pixels = CopyBgr(src);
    if (format == PixelFormat::kRgb8) {
      cv::cvtColor(pixels, pixels, cv::COLOR_BGR2RGB);
    } else if (format == PixelFormat::kGray8) {
      cv::cvtColor(pixels, pixels, cv::COLOR_BGR2GRAY);
    } else if (format != PixelFormat::kBgr8) {
      throw std::invalid_argument("unsupported output format");
    }
    return CopyPixels(src, pixels, format);
  }

  PaddedFrame Letterbox(const ImageFrame& src, Size size, uint8_t fill) const override {
    // 1. 先求实际取整后的有效区域，奇数余量分配到右边和下边。
    CheckSize(size);
    const auto bgr = CopyBgr(src);
    const double scale = std::min(double(size.width) / bgr.cols,
                                  double(size.height) / bgr.rows);
    const int width = std::max(1, static_cast<int>(std::round(bgr.cols * scale)));
    const int height = std::max(1, static_cast<int>(std::round(bgr.rows * scale)));
    const int x = (size.width - width) / 2;
    const int y = (size.height - height) / 2;
    // 2. 在输出画布上的目标区域缩放，保持源图不变。
    cv::Mat canvas(size.height, size.width, CV_8UC3, cv::Scalar::all(fill));
    auto content = canvas(cv::Rect(x, y, width, height));
    cv::resize(bgr, content, content.size());
    return {CopyPixels(src, canvas), {x, y, {width, height}}};
  }
};
}  // namespace

std::unique_ptr<IImageProcessor> MakeOpenCvProcessor() {
  return std::make_unique<OpenCvProcessor>();
}
}  // namespace uniice::vision::image
