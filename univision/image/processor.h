#pragma once

#include <memory>

#include "univision/common/types/image_frame.h"

namespace uniice::vision::image {

struct Size {
  int width;
  int height;
};

struct Region {
  int x;
  int y;
  Size size;
};

struct PaddedFrame {
  core::ImageFrame frame;
  Region content;  // 有效像素矩形，不包含填充区。
};

// 输入保持只读。输出持有独立内存，保留采集键和接收时间。
// 几何操作默认输出 BGR8，裁剪使用原图像素、左闭右开坐标。
class IImageProcessor {
 public:
  virtual ~IImageProcessor() = default;
  virtual core::ImageFrame Resize(const core::ImageFrame& src, Size size) const = 0;
  virtual core::ImageFrame Crop(const core::ImageFrame& src, Region roi) const = 0;
  virtual core::ImageFrame ConvertColor(const core::ImageFrame& src,
                                        core::PixelFormat format) const = 0;
  virtual PaddedFrame Letterbox(const core::ImageFrame& src, Size size,
                                uint8_t fill) const = 0;
};

// 仅链接开启 OpenCV 的图像库时提供。无效输入抛出 std::invalid_argument。
std::unique_ptr<IImageProcessor> MakeOpenCvProcessor();

// 仅 CUDA 构建提供。输入和输出均在主机，调用返回前完成设备同步。
std::unique_ptr<IImageProcessor> MakeCudaProcessor();

}  // namespace uniice::vision::image
