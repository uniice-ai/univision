#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>

#include "univision/camera/camera.h"

namespace uniice::vision::pipeline {

// 仅对跟踪器接受的帧统计缺号。它与缓冲池耗尽、队列淘汰可能重叠。
class SequenceGaps {
 public:
  void Observe(const core::FrameKey& key);
  uint64_t missing() const { return missing_; }

 private:
  std::optional<core::FrameKey> previous_;
  uint64_t missing_ = 0;
};

void ReportCapture(uint32_t id, const camera::CameraStats& stats,
                   std::size_t depth, std::size_t peak, uint64_t evicted);

}  // namespace uniice::vision::pipeline
