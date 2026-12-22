#pragma once

#include <chrono>
#include <cstdint>
#include <optional>

#include "univision/common/concurrency/ring_buffer.h"

namespace uniice::vision::pipeline {

using Clock = std::chrono::steady_clock;

struct FrameTiming {
  Clock::time_point received;
  Clock::time_point inference_begin;
  Clock::time_point inference_end;
  Clock::time_point delivered;
};

struct Percentiles {
  int64_t p50_us;
  int64_t p95_us;
  int64_t p99_us;
};

struct WindowStats {
  size_t count;
  double fps;
  Percentiles queue;
  Percentiles inference;
  Percentiles total;
};

// 单路处理线程独占，保留最近 512 帧。仅接受本机 steady_clock 时间点。
class TimingWindow {
 public:
  bool Record(const FrameTiming& frame);
  double Fps() const;
  std::optional<WindowStats> Snapshot() const;

 private:
  core::RingBuffer<FrameTiming, 512> frames_;
};

}  // namespace uniice::vision::pipeline
