#pragma once

#include <map>
#include <string>

#include <opencv2/core.hpp>

#include "univision/analytics/tracking/types.h"

namespace uniice::vision::pipeline {

// 默认不叠加随运行时间变化的文字，便于帧级回归测试。
struct RenderOptions {
  bool enabled = true;
  bool bounding_box = true;
  bool class_name = true;
  bool confidence = true;
  bool track_id = true;
  bool trajectory = true;
  bool roi = true;
  bool event = true;
  bool fps = false;
  bool latency = false;
  int line_width = 2;
  double font_scale = 0.5;
  std::map<int, std::string> classes;

  bool ValidStyle() const {
    return line_width >= 1 && line_width <= 32 && font_scale > 0 && font_scale <= 10;
  }
};

struct Overlay {
  double fps = 0;
  double latency_ms = 0;
  std::vector<analytics::Event> events;
};

cv::Mat Render(const core::ImageFrame& frame,
               const std::vector<analytics::Track>& tracks,
               const analytics::Regions& regions = {},
               const RenderOptions& options = {},
               const Overlay& overlay = {});

}  // namespace uniice::vision::pipeline
