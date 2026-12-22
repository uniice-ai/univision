#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#include "conversions.h"

namespace uniice::vision::ros {

// 串行使用。等待期限只比较本机单调时钟，跨帧预览只比较同源采集时钟。
class FrameSync {
 public:
  using Time = std::chrono::steady_clock::time_point;

  struct Match {
    Frame::ConstSharedPtr frame;
    Boxes::ConstSharedPtr result;
  };

  struct Counters {
    uint64_t exact = 0;
    uint64_t preview = 0;
    uint64_t expired_frames = 0;
    uint64_t expired_results = 0;
    uint64_t evicted_frames = 0;
    uint64_t evicted_results = 0;
    uint64_t session_flush = 0;
    uint64_t stale = 0;
    uint64_t unmatched = 0;
    uint64_t camera_limit = 0;
  };

  FrameSync(std::string mode, int capacity, int timeout_ms, int preview_ms)
      : mode_(std::move(mode)), capacity_(capacity), timeout_(timeout_ms),
        preview_ns_(static_cast<uint64_t>(preview_ms) * 1000000) {
    if ((mode_ != "exact" && mode_ != "drop" && mode_ != "latest") ||
        capacity < 1 || capacity > 256 || timeout_ms <= 0 ||
        (mode_ == "latest" && (preview_ms <= 0 || preview_ms > timeout_ms))) {
      throw std::invalid_argument("Invalid synchronization mode, capacity or timeout");
    }
  }

  Match ImageArrived(Frame::ConstSharedPtr frame, Time now) {
    auto* state = Select(frame->key, now);
    if (!state) return {};
    auto& queue = state->results;
    auto found = std::find_if(queue.begin(), queue.end(), [&](const auto& entry) {
      return Exact(*frame, *entry.item);
    });
    if (found != queue.end()) return Complete(*state, frame, found->item);
    Store(state->frames, frame, now, counters_.evicted_frames);
    return {};
  }

  Match ResultArrived(Boxes::ConstSharedPtr result, Time now) {
    auto* state = Select(result->key, now);
    if (!state) return {};
    Frame::ConstSharedPtr best;
    for (const auto& entry : state->frames) {
      const auto& frame = *entry.item;
      if (!Exact(frame, *result) && !Preview(frame, *result)) continue;
      if (!best || best->key.sequence < frame.key.sequence) best = entry.item;
    }
    if (best) return Complete(*state, best, result);
    if (mode_ == "exact") {
      Store(state->results, result, now, counters_.evicted_results);
    } else {
      ++counters_.unmatched;
    }
    return {};
  }

  // 定时器也调用此接口，断流以后不再需要等待下一帧才释放大图。
  void Expire(Time now) {
    for (auto& pair : cameras_) Purge(pair.second, now);
  }

  const Counters& counters() const { return counters_; }

  std::size_t pending() const {
    std::size_t count = 0;
    for (const auto& pair : cameras_) {
      count += pair.second.frames.size() + pair.second.results.size();
    }
    return count;
  }

 private:
  template <typename T>
  struct Pending {
    Time arrival;
    std::shared_ptr<const T> item;
  };

  struct Camera {
    uint64_t session = 0;
    std::optional<uint64_t> rendered;
    std::deque<Pending<Frame>> frames;
    std::deque<Pending<Boxes>> results;
  };

  static bool Exact(const Frame& frame, const Boxes& result) {
    return frame.key == result.key && frame.image.header == result.boxes.header;
  }

  bool Preview(const Frame& frame, const Boxes& result) const {
    // 相机和会话已由 Select 隔离。只将旧结果用于更新图像，禁止倒放。
    const auto& a = frame.key;
    const auto& b = result.key;
    return mode_ == "latest" && a.sequence > b.sequence &&
           a.clock_domain > 0 && a.clock_domain <= 3 &&
           a.clock_domain == b.clock_domain && a.timestamp_ns >= b.timestamp_ns &&
           a.timestamp_ns - b.timestamp_ns <= preview_ns_ &&
           frame.image.header.frame_id == result.boxes.header.frame_id &&
           frame.image.width == result.image_width &&
           frame.image.height == result.image_height;
  }

  Camera* Select(const Key& key, Time now) {
    // 1. 限制来源数量，拒绝额外相机而不淘汰旧会话的水位记录。
    if (!cameras_.count(key.camera_id) && cameras_.size() >= 8) {
      ++counters_.camera_limit;
      return nullptr;
    }
    Camera& state = cameras_[key.camera_id];
    // 2. 两侧任一方先报告新会话，都要立即清空另一侧的旧缓存。
    if (key.session_id > state.session) {
      counters_.session_flush += state.frames.size() + state.results.size();
      state = Camera{};
      state.session = key.session_id;
    }
    Purge(state, now);
    if (key.session_id < state.session ||
        (state.rendered && key.sequence <= *state.rendered)) {
      ++counters_.stale;
      return nullptr;
    }
    return &state;
  }

  void Purge(Camera& state, Time now) {
    auto expire = [&](auto& queue, uint64_t& count) {
      while (!queue.empty() && now - queue.front().arrival >= timeout_) {
        queue.pop_front();
        ++count;
      }
    };
    expire(state.frames, counters_.expired_frames);
    expire(state.results, counters_.expired_results);
  }

  template <typename T>
  void Store(std::deque<Pending<T>>& queue, std::shared_ptr<const T> item,
             Time now, uint64_t& evicted) {
    // 重传不延长等待时间，也不能用重复消息挤掉其他帧。
    for (const auto& entry : queue) {
      if (entry.item->key == item->key) {
        ++counters_.stale;
        return;
      }
    }
    if (queue.size() == capacity_) {
      queue.pop_front();
      ++evicted;
    }
    queue.push_back({now, std::move(item)});
  }

  Match Complete(Camera& state, Frame::ConstSharedPtr frame,
                 Boxes::ConstSharedPtr result) {
    // 两侧可能乱序到达，删除所有不再可能输出的帧，保留较新的待配对项。
    state.rendered = frame->key.sequence;
    auto retire = [&](auto& queue, const auto& matched) {
      auto first = std::remove_if(queue.begin(), queue.end(), [&](const auto& entry) {
        if (entry.item->key.sequence > *state.rendered) return false;
        if (entry.item != matched) ++counters_.stale;
        return true;
      });
      queue.erase(first, queue.end());
    };
    retire(state.frames, frame);
    retire(state.results, result);
    if (frame->key == result->key) ++counters_.exact;
    else ++counters_.preview;
    return {std::move(frame), std::move(result)};
  }

  const std::string mode_;
  const std::size_t capacity_;
  const std::chrono::milliseconds timeout_;
  const uint64_t preview_ns_;
  std::map<uint32_t, Camera> cameras_;
  Counters counters_;
};

}  // namespace uniice::vision::ros
