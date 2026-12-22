#pragma once

#include <cmath>

#include "univision/analytics/tracking/types.h"

namespace uniice::vision::analytics::internal {

// 独立运行的跟踪与事件模块使用相同验序条件。换会话后允许重新计时。
inline bool Advances(const core::FrameKey& previous, const core::FrameKey& next) {
  if (next.camera_id != previous.camera_id) return false;
  if (next.session_id != previous.session_id) {
    return next.session_id > previous.session_id;
  }
  return next.clock_domain == previous.clock_domain &&
         next.sequence > previous.sequence &&
         next.timestamp_ns >= previous.timestamp_ns;
}

inline bool ValidBox(const core::Detection& box) {
  return box.class_id >= 0 && box.score >= 0 && box.score <= 1 &&
         box.width > 0 && box.height > 0 &&
         std::isfinite(box.x + box.width) && std::isfinite(box.y + box.height);
}

}  // namespace uniice::vision::analytics::internal
