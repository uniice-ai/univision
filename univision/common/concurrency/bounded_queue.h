#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>
#include <vector>

namespace uniice::vision::core {

enum class PushResult { kAccepted, kDroppedOldest, kStopped };

// 多生产者、多消费者帧队列。满时淘汰最旧项，生产者不等待空间。
// 所有者销毁前必须 Stop 并等待所有调用方退出。
template <typename T>
class BoundedQueue {
  static_assert(std::is_nothrow_move_constructible_v<T>);

 public:
  explicit BoundedQueue(std::size_t capacity) : slots_(capacity) {
    if (capacity == 0) throw std::invalid_argument("Queue capacity is zero");
  }

  [[nodiscard]] PushResult Push(T item) {
    // 保留被淘汰项至解锁后再释放，避免持锁归还缓冲。
    std::optional<T> retired;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (stopped_) return PushResult::kStopped;
      if (size_ == slots_.size()) {
        retired.emplace(std::move(*slots_[head_]));
        Advance();
      }
      slots_[(head_ + size_) % slots_.size()].emplace(std::move(item));
      ++size_;
      if (size_ > high_watermark_) high_watermark_ = size_;
    }
    ready_.notify_one();
    return retired ? PushResult::kDroppedOldest : PushResult::kAccepted;
  }

  // 停止后排空已接收项，再返回 nullopt。
  std::optional<T> WaitPop() {
    std::unique_lock<std::mutex> lock(mutex_);
    ready_.wait(lock, [this] { return stopped_ || size_ != 0; });
    if (size_ == 0) return std::nullopt;
    auto item = std::move(slots_[head_]);
    Advance();
    return item;
  }

  // 超时或停止且排空时返回空值，供控制线程检查退出条件。
  std::optional<T> WaitPopFor(std::chrono::milliseconds timeout) {
    std::unique_lock<std::mutex> lock(mutex_);
    ready_.wait_for(lock, timeout, [this] { return stopped_ || size_ != 0; });
    if (size_ == 0) return std::nullopt;
    auto item = std::move(slots_[head_]);
    Advance();
    return item;
  }

  void Stop() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopped_ = true;
    }
    ready_.notify_all();
  }

  std::size_t size() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_;
  }

  // 在入队临界区更新，避免消费者先于采样线程取走瞬时峰值。
  std::size_t high_watermark() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return high_watermark_;
  }

 private:
  void Advance() {
    slots_[head_].reset();
    head_ = (head_ + 1) % slots_.size();
    --size_;
  }

  mutable std::mutex mutex_;
  std::condition_variable ready_;
  std::vector<std::optional<T>> slots_;
  std::size_t head_ = 0;
  std::size_t size_ = 0;
  std::size_t high_watermark_ = 0;
  bool stopped_ = false;
};

}  // namespace uniice::vision::core
