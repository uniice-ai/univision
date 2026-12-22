#include "univision/image/processor.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#include <opencv2/imgproc.hpp>

#include "univision/image/bgr_view.h"
#ifdef UV_CUDA
#include "univision/image/cuda/transform.h"
#endif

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

Region Full(Size size) { return {0, 0, size}; }

Region Full(const cv::Mat& pixels) {
  return Full(Size{pixels.cols, pixels.rows});
}

cv::Rect Rectangle(Region region) {
  return {region.x, region.y, region.size.width, region.size.height};
}

// 后端只负责读取指定区域并写满输出画布，帧所有权由公共层管理。
using Transform = void (*)(const cv::Mat&, Region, Size, Region, uint8_t,
                           PixelFormat, uint8_t*);

void TransformOpenCv(const cv::Mat& bgr, Region source, Size canvas,
                     Region content, uint8_t fill, PixelFormat format,
                     uint8_t* output) {
  const auto input = bgr(Rectangle(source));
  const int type = format == PixelFormat::kGray8 ? CV_8UC1 : CV_8UC3;
  cv::Mat result(canvas.height, canvas.width, type, output);
  if (format == PixelFormat::kRgb8 || format == PixelFormat::kGray8) {
    cv::cvtColor(input, result, format == PixelFormat::kRgb8 ? cv::COLOR_BGR2RGB
                                                           : cv::COLOR_BGR2GRAY);
    return;
  }
  if (content.size.width != canvas.width || content.size.height != canvas.height) {
    result.setTo(cv::Scalar::all(fill));
  }
  auto target = result(Rectangle(content));
  if (input.size() == target.size()) {
    input.copyTo(target);
  } else {
    cv::resize(input, target, target.size());
  }
}

class ImageProcessor final : public IImageProcessor {
 public:
  explicit ImageProcessor(Transform transform) : transform_(transform) {}

  ImageFrame Resize(const ImageFrame& src, Size size) const override {
    CheckSize(size);
    const auto bgr = internal::ReadBgr(src);
    return Apply(src, bgr, Full(bgr), size, Full(size));
  }

  ImageFrame Crop(const ImageFrame& src, Region roi) const override {
    CheckSize(roi.size);
    const auto bgr = internal::ReadBgr(src);
    if (roi.x < 0 || roi.y < 0 || roi.x > bgr.cols - roi.size.width ||
        roi.y > bgr.rows - roi.size.height) {
      throw std::invalid_argument("crop outside image");
    }
    return Apply(src, bgr, roi, roi.size, Full(roi.size));
  }

  ImageFrame ConvertColor(const ImageFrame& src, PixelFormat format) const override {
    if (format != PixelFormat::kRgb8 && format != PixelFormat::kGray8 &&
        format != PixelFormat::kBgr8) {
      throw std::invalid_argument("unsupported output format");
    }
    const auto bgr = internal::ReadBgr(src);
    const auto region = Full(bgr);
    return Apply(src, bgr, region, region.size, region, 0, format);
  }

  PaddedFrame Letterbox(const ImageFrame& src, Size size, uint8_t fill) const override {
    // 1. 两个后端共用取整规则，奇数余量分配到右边和下边。
    CheckSize(size);
    const auto bgr = internal::ReadBgr(src);
    const double scale = std::min(double(size.width) / bgr.cols,
                                  double(size.height) / bgr.rows);
    const int width = std::max(1, static_cast<int>(std::round(bgr.cols * scale)));
    const int height = std::max(1, static_cast<int>(std::round(bgr.rows * scale)));
    const Region content{(size.width - width) / 2, (size.height - height) / 2,
                         {width, height}};
    // 2. 返回实际写入的区域，便于将检测坐标还原到原图。
    return {Apply(src, bgr, Full(bgr), size, content, fill), content};
  }

 private:
  ImageFrame Apply(const ImageFrame& src, const cv::Mat& bgr, Region source,
                   Size canvas, Region content, uint8_t fill = 0,
                   PixelFormat format = PixelFormat::kBgr8) const {
    // 1. 后端直接写入独立的紧密缓冲，失败时不发布半帧。
    const size_t stride = canvas.width * (format == PixelFormat::kGray8 ? 1u : 3u);
    auto storage = std::make_shared<core::Buffer>(stride * canvas.height);
    transform_(bgr, source, canvas, content, fill, format, storage->data());

    // 2. 保留采集标识和时钟信息，重新描述输出平面。
    ImageFrame output;
    output.key = src.key;
    output.receive_monotonic_ns = src.receive_monotonic_ns;
    output.width = canvas.width;
    output.height = canvas.height;
    output.format = format;
    output.planes = {{0, stride, storage->size()}};
    output.buffer = std::move(storage);
    return output;
  }

  Transform transform_;
};
}  // namespace

std::unique_ptr<IImageProcessor> MakeOpenCvProcessor() {
  return std::make_unique<ImageProcessor>(TransformOpenCv);
}

#ifdef UV_CUDA
std::unique_ptr<IImageProcessor> MakeCudaProcessor() {
  return std::make_unique<ImageProcessor>(
      [](const cv::Mat& bgr, Region source, Size canvas, Region content,
         uint8_t fill, PixelFormat format, uint8_t* output) {
        TransformCuda(bgr.data, bgr.step, source, canvas, content, fill, format,
                      output);
      });
}
#endif
}  // namespace uniice::vision::image
