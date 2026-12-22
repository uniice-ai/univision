#pragma once

#include <opencv2/core.hpp>

#include "univision/common/types/image_frame.h"

namespace uniice::vision::image::internal {

// 仅用于同步只读操作。BGR 输入借用帧内存，视图不能比原帧活得更久。
cv::Mat ReadBgr(const core::ImageFrame& frame);

}  // namespace uniice::vision::image::internal
