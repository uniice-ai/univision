#include "univision/inference/image.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

#ifdef UV_OPENCV
#include "univision/inference/opencv.h"
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#endif
#ifdef UV_CUDA
#include "univision/inference/backends/cuda/letterbox.h"
#endif
#ifdef UV_RGA
#include <im2d.h>
#endif

namespace uniice::vision::inference {
namespace {
using core::ImageFrame;
using core::PixelFormat;

const std::uint8_t* CheckPlane(const ImageFrame& src, int channels) {
  const auto& p = src.planes.front();
  const auto row = static_cast<std::size_t>(src.width) * channels;
  if (p.stride < row || p.size < row || src.height - 1 > (p.size - row) / p.stride) {
    throw std::invalid_argument("truncated image plane");
  }
  return src.buffer->data() + p.offset;
}

#ifdef UV_OPENCV
cv::Mat ReadRgb(const ImageFrame& src) {
  const auto& p = src.planes.front();
  cv::Mat rgb;
  if (src.format == PixelFormat::kMjpeg) {
    if (p.size > 64 * 1024 * 1024) throw std::invalid_argument("oversized jpeg");
    const auto* data = src.buffer->data() + p.offset;
    cv::Mat bytes(1, static_cast<int>(p.size), CV_8U, const_cast<uint8_t*>(data));
    auto bgr = cv::imdecode(bytes, cv::IMREAD_COLOR | cv::IMREAD_IGNORE_ORIENTATION);
    if (bgr.empty() || bgr.cols != static_cast<int>(src.width) ||
        bgr.rows != static_cast<int>(src.height)) {
      throw std::invalid_argument("invalid jpeg dimensions");
    }
    cv::cvtColor(bgr, rgb, cv::COLOR_BGR2RGB);
    return rgb;
  }
  int channels = 3;
  int code = cv::COLOR_BGR2RGB;
  switch (src.format) {
    case PixelFormat::kYuyv:
      if (src.width % 2) throw std::invalid_argument("odd YUYV width");
      channels = 2;
      code = cv::COLOR_YUV2RGB_YUY2;
      break;
    case PixelFormat::kGray8:
      channels = 1;
      code = cv::COLOR_GRAY2RGB;
      break;
    case PixelFormat::kBgr8:
    case PixelFormat::kRgb8:
      break;
    default:
      throw std::invalid_argument("unsupported image format");
  }
  // OpenCV 的外部内存视图要求非 const 指针，此处仅作只读输入。
  const auto* data = CheckPlane(src, channels);
  cv::Mat raw(src.height, src.width, CV_8UC(channels),
              const_cast<uint8_t*>(data), p.stride);
  if (src.format == PixelFormat::kRgb8) return raw;
  cv::cvtColor(raw, rgb, code);
  return rgb;
}

#ifndef UV_CUDA
cv::Mat Resize(const cv::Mat& rgb, int width, int height) {
  cv::Mat dst(height, width, CV_8UC3);
#ifdef UV_RGA
  const auto packed = rgb.isContinuous() ? rgb : rgb.clone();
  auto input = wrapbuffer_virtualaddr(packed.data, rgb.cols, rgb.rows, RK_FORMAT_RGB_888);
  auto output = wrapbuffer_virtualaddr(dst.data, width, height, RK_FORMAT_RGB_888);
  if (imresize(input, output) != IM_STATUS_SUCCESS) {
    throw std::runtime_error("RGA resize failed");
  }
#else
  cv::resize(rgb, dst, dst.size());
#endif
  return dst;
}
#endif
#endif
}  // namespace

#ifdef UV_OPENCV
cv::Mat CopyBgr(const ImageFrame& frame) {
  if (!frame.HasValidPlaneBounds() || frame.planes.size() != 1 ||
      !frame.width || !frame.height || frame.width > 16384 || frame.height > 16384) {
    throw std::invalid_argument("invalid frame");
  }
  cv::Mat bgr;
  cv::cvtColor(ReadRgb(frame), bgr, cv::COLOR_RGB2BGR);
  return bgr;
}
#endif

Letterbox Prepare(const ImageFrame& src, int width, int height) {
  // 1. 限制尺寸并检查跨度，保留实际缩放尺寸用于反变换。
  if (!src.HasValidPlaneBounds() || src.planes.size() != 1 || !src.width ||
      !src.height || src.width > 16384 || src.height > 16384 ||
      width <= 0 || height <= 0 || width > 16384 || height > 16384) {
    throw std::invalid_argument("invalid image dimensions or planes");
  }
  const double scale = std::min(double(width) / src.width, double(height) / src.height);
  const int w = std::max(1, static_cast<int>(std::round(scale * src.width)));
  const int h = std::max(1, static_cast<int>(std::round(scale * src.height)));
  const int area = width * height;
  Letterbox image{(width - w) / 2, (height - h) / 2, w, h,
                  std::vector<float>(3 * area, 114.f / 255)};
#ifdef UV_CUDA
  // 2. 保留输入视图到 CUDA 流完成，线程间不共享设备工作区。
  const auto rgb = ReadRgb(src);
  PrepareCuda(rgb.data, rgb.step, rgb.cols, rgb.rows, width, height, &image);
#else
  // 2. 选择编译期图像后端。无 SDK 时使用最近邻缩放。
#ifdef UV_OPENCV
  const auto resized = Resize(ReadRgb(src), w, h);
#else
  const bool gray = src.format == PixelFormat::kGray8;
  if (!gray && src.format != PixelFormat::kRgb8 && src.format != PixelFormat::kBgr8) {
    throw std::invalid_argument("format requires OpenCV");
  }
  const int channels = gray ? 1 : 3;
  const auto* data = CheckPlane(src, channels);
#endif
  // 3. 交错通道转 RGB CHW，归一化到 [0,1]。
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int offset = (y + image.top) * width + x + image.left;
#ifdef UV_OPENCV
      const auto* pixel = resized.ptr<uint8_t>(y) + 3 * x;
      for (int c = 0; c < 3; ++c) image.rgb[c * area + offset] = pixel[c] / 255.f;
#else
      const auto* pixel = data + (y * src.height / h) * src.planes[0].stride +
                          (x * src.width / w) * channels;
      for (int c = 0; c < 3; ++c) {
        const int index = gray ? 0 : (src.format == PixelFormat::kRgb8 ? c : 2 - c);
        image.rgb[c * area + offset] = pixel[index] / 255.f;
      }
#endif
    }
  }
#endif
  return image;
}

}  // namespace uniice::vision::inference
