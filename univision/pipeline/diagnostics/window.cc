#include "univision/pipeline/diagnostics/window.h"

#include <algorithm>
#include <vector>

namespace uniice::vision::pipeline {
namespace {

int64_t Micros(Clock::duration elapsed) {
  return std::chrono::duration_cast<std::chrono::microseconds>(elapsed).count();
}

Percentiles Summarize(std::vector<int64_t>& samples) {
  std::sort(samples.begin(), samples.end());
  // 最近秩法。调用者保证非空，单样本时各分位均返回该样本。
  const auto at = [&](size_t percentile) {
    return samples[(samples.size() * percentile + 99) / 100 - 1];
  };
  return {at(50), at(95), at(99)};
}

}  // namespace

bool TimingWindow::Record(const FrameTiming& frame) {
  if (frame.received > frame.inference_begin ||
      frame.inference_begin > frame.inference_end ||
      frame.inference_end > frame.delivered ||
      (!frames_.empty() && frames_.back().delivered > frame.delivered)) {
    return false;
  }
  frames_.push_back(frame);
  return true;
}

double TimingWindow::Fps() const {
  if (frames_.size() < 2) return 0;
  const auto interval = frames_.back().delivered - frames_.front().delivered;
  const double seconds = std::chrono::duration<double>(interval).count();
  return seconds > 0 ? (frames_.size() - 1) / seconds : 0;
}

std::optional<WindowStats> TimingWindow::Snapshot() const {
  if (frames_.empty()) return std::nullopt;
  std::vector<int64_t> queue, inference, total;
  for (size_t i = 0; i < frames_.size(); ++i) {
    const auto& frame = frames_[i];
    queue.push_back(Micros(frame.inference_begin - frame.received));
    inference.push_back(Micros(frame.inference_end - frame.inference_begin));
    total.push_back(Micros(frame.delivered - frame.received));
  }
  return WindowStats{frames_.size(), Fps(), Summarize(queue),
                     Summarize(inference), Summarize(total)};
}

}  // namespace uniice::vision::pipeline
