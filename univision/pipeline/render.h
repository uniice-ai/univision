#pragma once

#include <opencv2/core.hpp>

#include "univision/analytics/analytics.h"

namespace uniice::vision::pipeline {

cv::Mat Render(const core::ImageFrame& frame,
               const std::vector<analytics::Track>& tracks);

}  // namespace uniice::vision::pipeline
