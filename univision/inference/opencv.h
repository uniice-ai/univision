#pragma once

#include <opencv2/core.hpp>

#include "univision/common/types/image_frame.h"

namespace uniice::vision::inference {

// 仅 OpenCV 构建提供。返回独立的 BGR 副本，允许下游原地绘制。
cv::Mat CopyBgr(const core::ImageFrame& frame);

}  // namespace uniice::vision::inference
