#pragma once

#include "univision/common/types/image_frame.h"

namespace uniice::vision::inference {

// 保存舍入后的真实缩放尺寸，奇数余量放到右侧和下侧。
struct Letterbox {
  int left;
  int top;
  int width;
  int height;
  std::vector<float> rgb;
};

Letterbox Prepare(const core::ImageFrame& frame, int width, int height);

}  // namespace uniice::vision::inference
