#include "univision/analytics/analytics.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <utility>

namespace uniice::vision::analytics {
namespace {
using core::Detection;

Point Center(const Detection& box) {
  return {box.x + box.width / 2, box.y + box.height / 2};
}

bool Valid(const Detection& box) {
  return box.class_id >= 0 && box.score >= 0 && box.score <= 1 &&
         box.width > 0 && box.height > 0 &&
         std::isfinite(box.x + box.width) && std::isfinite(box.y + box.height);
}

double IoU(const Detection& a, const Detection& b) {
  const double width = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
  const double height = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
  if (width <= 0 || height <= 0) return 0;
  const double area = width * height;
  return area / (double(a.width) * a.height + double(b.width) * b.height - area);
}

// 各轴独立的匀速卡尔曼滤波，速度单位为像素/帧。
struct Axis {
  double position;
  double velocity = 0;
  double variance = 1, covariance = 0, velocity_variance = 16;

  void Predict(double gap) {
    position += velocity * gap;
    variance += gap * (2 * covariance + gap * velocity_variance) + gap;
    covariance += gap * velocity_variance;
    velocity_variance += gap;
  }

  void Correct(double measurement) {
    const double gain = 1 / (variance + 1);
    const double residual = measurement - position;
    position += variance * gain * residual;
    velocity += covariance * gain * residual;
    velocity_variance -= covariance * covariance * gain;
    variance *= gain;
    covariance *= gain;
  }
};

struct Motion {
  Track track;
  Axis x, y;
  uint64_t first_ns, last_sequence;

  Detection Predict(uint64_t gap) {
    x.Predict(gap);
    y.Predict(gap);
    Detection box = track.box;
    box.x = x.position - box.width / 2;
    box.y = y.position - box.height / 2;
    return box;
  }

  void Observe(const Detection& box, const core::FrameKey& key) {
    const Point center = Center(box);
    x.Correct(center.x);
    y.Correct(center.y);
    last_sequence = key.sequence;
    track.box = box;
    track.state = State::kActive;
    track.duration_ns = key.timestamp_ns - first_ns;
    if (track.trajectory.size() == 64) track.trajectory.erase(track.trajectory.begin());
    track.trajectory.push_back(center);
  }
};

// 匈牙利算法。每行额外提供一个空匹配列，允许保留暂未匹配的轨迹。
template <class Cost>
std::vector<size_t> Assign(size_t rows, size_t columns, Cost cost) {
  const size_t total = columns + rows;
  std::vector<double> u(rows + 1), v(total + 1);
  std::vector<size_t> owner(total + 1), parent(total + 1);
  for (size_t i = 1; i <= rows; ++i) {
    owner[0] = i;
    size_t current = 0;
    std::vector<double> distance(total + 1, std::numeric_limits<double>::infinity());
    std::vector<bool> visited(total + 1);
    do {
      visited[current] = true;
      const size_t row = owner[current];
      double delta = std::numeric_limits<double>::infinity();
      size_t next = 0;
      for (size_t j = 1; j <= total; ++j) {
        if (visited[j]) continue;
        const double value = j > columns ? 1.0 : cost(row - 1, j - 1);
        const double reduced = value - u[row] - v[j];
        if (reduced < distance[j]) {
          distance[j] = reduced;
          parent[j] = current;
        }
        if (distance[j] < delta) {
          delta = distance[j];
          next = j;
        }
      }
      for (size_t j = 0; j <= total; ++j) {
        if (visited[j]) {
          u[owner[j]] += delta;
          v[j] -= delta;
        } else {
          distance[j] -= delta;
        }
      }
      current = next;
    } while (owner[current]);
    while (current) {
      owner[current] = owner[parent[current]];
      current = parent[current];
    }
  }
  std::vector<size_t> result(rows, columns);
  for (size_t j = 1; j <= columns; ++j) {
    if (owner[j]) result[owner[j] - 1] = j - 1;
  }
  return result;
}

class ByteTracker final : public ITracker {
 public:
  explicit ByteTracker(uint32_t limit) : limit_(limit) {}

  void Reset() override {
    previous_.reset();
    motions_.clear();
    next_id_ = 1;
  }

  Result Update(const core::FrameKey& key,
                const std::vector<Detection>& boxes) override {
    // 1. 先验序再推进，拒绝的输入不改变任何状态。
    if (!std::all_of(boxes.begin(), boxes.end(), Valid)) return {};
    if (previous_) {
      if (key.camera_id != previous_->camera_id ||
          key.session_id < previous_->session_id) return {};
      if (key.session_id > previous_->session_id) {
        Reset();
      } else if (key.clock_domain != previous_->clock_domain ||
                 key.sequence <= previous_->sequence ||
                 key.timestamp_ns < previous_->timestamp_ns) {
        return {};
      }
    }
    const uint64_t gap = previous_ ? key.sequence - previous_->sequence : 1;
    previous_ = key;
    std::vector<Detection> predicted;
    std::vector<size_t> candidates;
    for (size_t i = 0; i < motions_.size(); ++i) {
      auto& motion = motions_[i];
      predicted.push_back(motion.Predict(gap));
      if (key.sequence - motion.last_sequence - 1 <= limit_) candidates.push_back(i);
    }
    // 2. 高分框可恢复丢失轨迹，低分框只能延续当前活动轨迹。
    std::vector<size_t> high, low;
    for (size_t i = 0; i < boxes.size(); ++i) {
      if (boxes[i].score >= 0.6f) high.push_back(i);
      else if (boxes[i].score >= 0.1f) low.push_back(i);
    }
    std::vector<bool> used(boxes.size());
    for (const auto* group : {&high, &low}) {
      if (group == &low) {
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(), [&](size_t i) {
          return motions_[i].track.state != State::kActive;
        }), candidates.end());
      }
      if (group->empty()) continue;
      const auto matches = Assign(candidates.size(), group->size(),
                                  [&](size_t row, size_t col) {
        const auto& a = predicted[candidates[row]];
        const auto& b = boxes[group->at(col)];
        const double overlap = IoU(a, b);
        return a.class_id == b.class_id && overlap >= (group == &high ? 0.2 : 0.5)
                   ? 1 - overlap : 2.0;
      });
      std::vector<size_t> unmatched;
      for (size_t i = 0; i < candidates.size(); ++i) {
        auto& motion = motions_[candidates[i]];
        if (matches[i] < group->size()) {
          const size_t index = group->at(matches[i]);
          motion.Observe(boxes[index], key);
          used[index] = true;
        } else {
          unmatched.push_back(candidates[i]);
        }
      }
      candidates.swap(unmatched);
    }
    // 3. 新轨迹只从高分观测创建。移除记录只发布一次。
    for (size_t i : high) {
      if (used[i]) continue;
      const auto center = Center(boxes[i]);
      motions_.push_back({{next_id_++, boxes[i], State::kActive, {center}, 0},
                          {center.x}, {center.y}, key.timestamp_ns, key.sequence});
    }
    Result result;
    result.accepted = true;
    for (auto& motion : motions_) {
      const auto missing = key.sequence - motion.last_sequence;
      if (missing) motion.track.state = missing > limit_ ? State::kRemoved : State::kLost;
      result.tracks.push_back(motion.track);
    }
    motions_.erase(std::remove_if(motions_.begin(), motions_.end(), [](const Motion& m) {
      return m.track.state == State::kRemoved;
    }), motions_.end());
    return result;
  }

 private:
  uint32_t limit_;
  std::optional<core::FrameKey> previous_;
  std::vector<Motion> motions_;
  uint64_t next_id_ = 1;
};
}  // namespace

std::unique_ptr<ITracker> MakeByteTracker(uint32_t max_missing) {
  return std::make_unique<ByteTracker>(max_missing);
}
}  // namespace uniice::vision::analytics
