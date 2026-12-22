#include "univision/image/image.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <string>

#ifdef UV_OPENCV
#include "univision/image/bgr_view.h"
#include "univision/image/opencv.h"
#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#endif
#ifdef UV_CUDA
#include "univision/image/cuda/letterbox.h"
#endif
#ifdef UV_RGA
#include <im2d.h>
#endif

namespace uniice::vision::image {
namespace {
using core::ImageFrame;
using core::PixelFormat;

enum class Backend { kCpu, kCuda, kRga };

class TensorProcessor final : public ITensorProcessor {
 public:
  explicit TensorProcessor(Backend backend) : backend_(backend) {}
  Letterbox Prepare(const ImageFrame& src, int width, int height,
                    const TensorOptions& options) const override;

 private:
  const Backend backend_;
};

bool IsSemiPlanar(PixelFormat format) {
  return format == PixelFormat::kNv12 || format == PixelFormat::kNv21;
}

void CheckRows(const core::ImagePlane& p, std::size_t row, std::size_t rows) {
  // 最后一行只要求有效像素，不要求尾部填充。用除法避免行跨度乘法溢出。
  if (p.stride < row || p.size < row || rows - 1 > (p.size - row) / p.stride) {
    throw std::invalid_argument("truncated image plane");
  }
}

void CheckFrame(const ImageFrame& src) {
  const bool planar = IsSemiPlanar(src.format);
  if (!src.width || !src.height || src.width > 16384 || src.height > 16384 ||
      src.memory_type != core::MemoryType::kHost || !src.HasValidPlaneBounds() ||
      src.planes.size() != (planar ? 2u : 1u)) {
    throw std::invalid_argument("invalid image dimensions or planes");
  }
  if (!planar) return;

  // 两平面共用一个缓冲区。偏移与跨度独立，不能从亮度平面大小推算色度起点。
  const auto& y = src.planes[0];
  const auto& uv = src.planes[1];
  if (src.width % 2 || src.height % 2 ||
      (y.offset < uv.offset + uv.size && uv.offset < y.offset + y.size)) {
    throw std::invalid_argument("invalid YUV420 dimensions or overlapping planes");
  }
  CheckRows(y, src.width, src.height);
  CheckRows(uv, src.width, src.height / 2);
}

#ifndef UV_OPENCV
// 无 SDK 路径沿用 OpenCV 的 BT.601 限幅约定。每个色度样本覆盖 2×2 像素。
void ReadYuv(const ImageFrame& src, int x, int y, std::uint8_t* rgb) {
  const auto& luma = src.planes[0];
  const auto& chroma = src.planes[1];
  const auto* data = src.buffer->data();
  const int value = data[luma.offset + y * luma.stride + x];
  const auto* pair = data + chroma.offset + (y / 2) * chroma.stride + (x / 2) * 2;
  const bool vu = src.format == PixelFormat::kNv21;
  const int u = pair[vu ? 1 : 0] - 128;
  const int v = pair[vu ? 0 : 1] - 128;
  const int light = 298 * std::max(0, value - 16);
  const auto clamp = [](int channel) {
    return std::clamp((channel + 128) / 256, 0, 255);
  };
  rgb[0] = clamp(light + 409 * v);
  rgb[1] = clamp(light - 100 * u - 208 * v);
  rgb[2] = clamp(light + 516 * u);
}
#else
// OpenCV 的外部视图需要可写指针，此处只将其作为转换输入。
cv::Mat View(const ImageFrame& src, int plane, int rows, int cols, int type) {
  const auto& p = src.planes[plane];
  auto* data = const_cast<std::uint8_t*>(src.buffer->data() + p.offset);
  return cv::Mat(rows, cols, type, data, rows == 1 ? 0 : p.stride);
}

// 格式相同时只读借用输入，调用方若要绘制需先复制。
cv::Mat ReadColor(const ImageFrame& src, PixelFormat target) {
  const auto& p = src.planes.front();
  const bool bgr = target == PixelFormat::kBgr8;
  cv::Mat result;
  if (IsSemiPlanar(src.format)) {
    const auto y = View(src, 0, src.height, src.width, CV_8UC1);
    const auto uv = View(src, 1, src.height / 2, src.width / 2, CV_8UC2);
    const int code = src.format == PixelFormat::kNv12
                         ? (bgr ? cv::COLOR_YUV2BGR_NV12 : cv::COLOR_YUV2RGB_NV12)
                         : (bgr ? cv::COLOR_YUV2BGR_NV21 : cv::COLOR_YUV2RGB_NV21);
    cv::cvtColorTwoPlane(y, uv, result, code);
    return result;
  }
  if (src.format == PixelFormat::kMjpeg) {
    if (p.size > 64 * 1024 * 1024) throw std::invalid_argument("oversized jpeg");
    const auto bytes = View(src, 0, 1, static_cast<int>(p.size), CV_8U);
    auto decoded = cv::imdecode(bytes, cv::IMREAD_COLOR | cv::IMREAD_IGNORE_ORIENTATION);
    if (decoded.empty() || decoded.cols != static_cast<int>(src.width) ||
        decoded.rows != static_cast<int>(src.height)) {
      throw std::invalid_argument("invalid jpeg dimensions");
    }
    if (bgr) return decoded;
    cv::cvtColor(decoded, result, cv::COLOR_BGR2RGB);
    return result;
  }
  int channels = 3;
  int code = cv::COLOR_BGR2RGB;
  switch (src.format) {
    case PixelFormat::kYuyv:
      if (src.width % 2) throw std::invalid_argument("odd YUYV width");
      channels = 2;
      code = bgr ? cv::COLOR_YUV2BGR_YUY2 : cv::COLOR_YUV2RGB_YUY2;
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
  CheckRows(p, src.width * channels, src.height);
  const auto raw = View(src, 0, src.height, src.width, CV_8UC(channels));
  if (src.format == target) return raw;
  cv::cvtColor(raw, result, code);
  return result;
}

#ifdef UV_RGA
cv::Mat ResizeRga(const cv::Mat& rgb, int width, int height) {
  // 1. RGB888 按 16 像素对齐行跨度，保留有效宽度以免改变坐标映射。
  const auto stride = [](int cols) { return (cols + 15) / 16 * 16; };
  cv::Mat packed = rgb;
  if (rgb.step != 3u * stride(rgb.cols) || rgb.cols != stride(rgb.cols) ||
      reinterpret_cast<std::uintptr_t>(rgb.data) % 16 != 0) {
    packed = cv::Mat(rgb.rows, stride(rgb.cols), CV_8UC3, cv::Scalar::all(0));
    rgb.copyTo(packed.colRange(0, rgb.cols));
  }
  cv::Mat aligned(height, stride(width), CV_8UC3);
  const auto input = wrapbuffer_virtualaddr_t(
      packed.data, rgb.cols, rgb.rows, packed.cols, packed.rows, RK_FORMAT_RGB_888);
  const auto output = wrapbuffer_virtualaddr_t(
      aligned.data, width, height, aligned.cols, aligned.rows, RK_FORMAT_RGB_888);

  // 2. 先核对当前硬件的尺寸和缩放范围，再同步执行。检查和执行成功码不同。
  const auto check = imcheck_t(input, output, {}, {}, {}, {}, 0);
  if (check != IM_STATUS_NOERROR) {
    throw std::runtime_error(std::string("RGA imcheck: ") + imStrError_t(check));
  }
  const auto status = imresize(input, output);
  if (status != IM_STATUS_SUCCESS) {
    throw std::runtime_error(std::string("RGA resize: ") + imStrError_t(status));
  }
  // 3. 返回持有底层缓冲的视图，后续按实际行跨度逐行读取。
  return aligned.colRange(0, width);
}
#endif
#endif

Letterbox TensorProcessor::Prepare(const ImageFrame& src, int width, int height,
                                   const TensorOptions& options) const {
  // 1. 限制尺寸并检查跨度，保留实际缩放尺寸用于反变换。
  CheckFrame(src);
  if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
    throw std::invalid_argument("invalid image dimensions or planes");
  }
  if (!(options.scale > 0 && options.scale * 255.0 <= std::numeric_limits<float>::max())) {
    throw std::invalid_argument("invalid tensor scale");
  }
  const double scale = std::min(double(width) / src.width, double(height) / src.height);
  const int w = std::max(1, static_cast<int>(std::round(scale * src.width)));
  const int h = std::max(1, static_cast<int>(std::round(scale * src.height)));
  const int area = width * height;
  // 默认路径保留逐像素除法的舍入行为，避免改变既有检测阈值附近的结果。
  const auto normalize = [&](float value) {
    return options.scale == 1.f / 255 ? value / 255.f : value * options.scale;
  };
  Letterbox image{(width - w) / 2, (height - h) / 2, w, h,
                  std::vector<float>(3 * area, normalize(options.fill))};
  // 2. 仅在实例指定的后端执行缩放。无 SDK 的 CPU 路径使用最近邻插值。
#ifdef UV_OPENCV
  const auto rgb = ReadColor(src, PixelFormat::kRgb8);
  cv::Mat resized;
  switch (backend_) {
    case Backend::kCpu:
      if (rgb.cols == w && rgb.rows == h) {
        resized = rgb;
      } else {
        cv::resize(rgb, resized, {w, h});
      }
      break;
#ifdef UV_CUDA
    case Backend::kCuda:
      PrepareCuda(rgb.data, rgb.step, rgb.cols, rgb.rows, width, height, options, &image);
      return image;
#endif
#ifdef UV_RGA
    case Backend::kRga:
      resized = ResizeRga(rgb, w, h);
      break;
#endif
    default:
      throw std::logic_error("unavailable image backend");
  }
#else
  const bool gray = src.format == PixelFormat::kGray8;
  const bool planar = IsSemiPlanar(src.format);
  if (!gray && !planar && src.format != PixelFormat::kRgb8 &&
      src.format != PixelFormat::kBgr8) {
    throw std::invalid_argument("format requires OpenCV");
  }
  const int channels = gray ? 1 : 3;
  if (!planar) CheckRows(src.planes[0], src.width * channels, src.height);
  const auto* data = src.buffer->data() + src.planes[0].offset;
#endif
  // 3. 按模型约定写入张量，通道步长决定 RGB 是平面还是交错排列。
  const int channel_stride = options.channels_first ? area : 1;
  const int pixel_stride = options.channels_first ? 1 : 3;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const int offset = (y + image.top) * width + x + image.left;
#ifdef UV_OPENCV
      const auto* pixel = resized.ptr<uint8_t>(y) + 3 * x;
#else
      const int sx = x * src.width / w;
      const int sy = y * src.height / h;
      std::uint8_t pixel[3];
      if (planar) {
        ReadYuv(src, sx, sy, pixel);
      } else {
        const auto* raw = data + sy * src.planes[0].stride + sx * channels;
        for (int c = 0; c < 3; ++c) {
          const int index = gray ? 0 : (src.format == PixelFormat::kRgb8 ? c : 2 - c);
          pixel[c] = raw[index];
        }
      }
#endif
      for (int c = 0; c < 3; ++c) {
        image.rgb[offset * pixel_stride + c * channel_stride] = normalize(pixel[c]);
      }
    }
  }
  return image;
}

}  // namespace

#ifdef UV_OPENCV
cv::Mat internal::ReadBgr(const ImageFrame& frame) {
  CheckFrame(frame);
  return ReadColor(frame, PixelFormat::kBgr8);
}

cv::Mat CopyBgr(const ImageFrame& frame) {
  auto pixels = internal::ReadBgr(frame);
  return frame.format == PixelFormat::kBgr8 ? pixels.clone() : pixels;
}
#endif

std::shared_ptr<const ITensorProcessor> MakeTensorProcessor(const std::string& backend) {
#ifdef UV_CUDA
  if (backend == "auto" || backend == "cuda") {
    return std::make_shared<TensorProcessor>(Backend::kCuda);
  }
#endif
#ifdef UV_RGA
  if (backend == "auto" || backend == "rga") {
    return std::make_shared<TensorProcessor>(Backend::kRga);
  }
#endif
  if (backend == "auto" || backend == "cpu") {
    return std::make_shared<TensorProcessor>(Backend::kCpu);
  }
  throw std::invalid_argument("unknown or unavailable tensor processor");
}

Letterbox Prepare(const ImageFrame& src, int width, int height) {
  static const auto processor = MakeTensorProcessor("auto");
  return processor->Prepare(src, width, height, {114, 1.f / 255, true});
}

}  // namespace uniice::vision::image
