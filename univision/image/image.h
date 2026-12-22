#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "univision/common/types/image_frame.h"

namespace uniice::vision::image {

// 保存舍入后的真实缩放尺寸，奇数余量放到右侧和下侧。
struct Letterbox {
  int left;
  int top;
  int width;
  int height;
  std::vector<float> rgb;
};

// 填充与有效像素统一乘以正的有限系数 scale，通道顺序始终为 RGB。
struct TensorOptions {
  std::uint8_t fill;
  float scale;
  bool channels_first;  // true 输出 CHW，false 输出 HWC。
};

class ITensorProcessor {
 public:
  virtual ~ITensorProcessor() = default;
  virtual Letterbox Prepare(const core::ImageFrame& frame, int width, int height,
                            const TensorOptions& options) const = 0;
};

// auto 选择编译时启用的加速器，否则使用 CPU。显式指定不可用后端时抛出异常。
std::shared_ptr<const ITensorProcessor> MakeTensorProcessor(const std::string& backend);

// 兼容原入口，使用 auto、114 灰度填充和 [0, 1] CHW。
Letterbox Prepare(const core::ImageFrame& frame, int width, int height);

}  // namespace uniice::vision::image
