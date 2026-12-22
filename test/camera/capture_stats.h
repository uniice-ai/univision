#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <optional>

#include "univision/common/types/image_frame.h"

namespace uniice::vision::camera::test {

// 每路独立统计，不能将不同相机或会话的驱动序号直接相减。
struct CaptureStats {
  using Clock = std::chrono::steady_clock;
  using Time = Clock::time_point;
  using Seconds = std::chrono::duration<double>;

  uint64_t frames = 0;
  uint64_t bytes = 0;
  uint64_t missing = 0;
  uint64_t invalid = 0;
  uint64_t reconnects = 0;
  double max_gap_s = 0;
  std::optional<core::FrameKey> previous;
  Time first{};
  Time last{};

  void Add(const core::FrameKey& key, size_t size, Time received) {
    // 1. 拒绝乱序观测，不污染下一帧的序号基准。
    if (!previous) {
      first = received;
    } else {
      if (key.camera_id != previous->camera_id || received < last ||
          key.session_id < previous->session_id) {
        ++invalid;
        return;
      }
      if (key.session_id != previous->session_id) {
        ++reconnects;
      } else {
        // V4L2 sequence 为 32 位，回绕后零仍是合法的下一帧。
        const uint32_t delta = static_cast<uint32_t>(key.sequence - previous->sequence);
        if (!delta || delta > UINT32_MAX / 2) {
          ++invalid;
          return;
        }
        missing += delta - 1;
      }
      max_gap_s = std::max(max_gap_s, Seconds(received - last).count());
    }
    // 2. 只保留元数据，帧缓冲由回调返回时释放。
    last = received;
    previous = key;
    ++frames;
    bytes += size;
  }

  double Fps() const {
    return last > first ? (frames - 1) / Seconds(last - first).count() : 0;
  }

  double Silence(Time now) const {
    return previous ? Seconds(now - last).count() : 0;
  }
};

}  // namespace uniice::vision::camera::test
