#include "univision/pipeline/event/outbox.h"

#include <chrono>
#include <stdexcept>
#include <utility>

#define UNIVISION_LOG_MODULE "event"
#include "univision/common/log/log.h"

namespace uniice::vision::pipeline {

void LogEvent(const analytics::Event& event) {
  const auto& key = event.key;
  UV_LOG_INFO("camera={} session={} seq={} time_ns={} domain={} type={} severity={} rule={} track={}",
              key.camera_id, key.session_id, key.sequence, key.timestamp_ns,
              static_cast<int>(key.clock_domain), event.event_type, event.severity,
              event.rule_id, event.track_id);
}

EventOutbox::EventOutbox(std::size_t capacity, Writer writer)
    : capacity_(capacity), writer_(std::move(writer)) {
  if (!capacity_ || capacity_ > 65536 || !writer_) {
    throw std::invalid_argument("invalid event output capacity or writer");
  }
  worker_ = std::thread(&EventOutbox::Drain, this);
}

EventOutbox::~EventOutbox() { Finish(); }

bool EventOutbox::Push(const analytics::Event& event) {
  std::unique_lock lock(mutex_);
  if (!closing_ && pending_.size() == capacity_) {
    UV_LOG_WARN("event queue full capacity={} camera={} seq={}", capacity_,
                event.key.camera_id, event.key.sequence);
    space_.wait(lock, [this] { return closing_ || pending_.size() < capacity_; });
  }
  if (closing_) return false;
  pending_.push_back(event);
  ready_.notify_one();
  return true;
}

bool EventOutbox::Finish() {
  {
    std::lock_guard lock(mutex_);
    closing_ = true;
  }
  space_.notify_all();
  ready_.notify_one();
  if (worker_.joinable()) worker_.join();
  return !failed_;
}

void EventOutbox::Drain() {
  using namespace std::chrono_literals;
  for (;;) {
    // 1. 队首在确认提交前仍占容量。生产者只向 deque 尾部追加，引用保持有效。
    std::unique_lock lock(mutex_);
    ready_.wait(lock, [this] { return closing_ || !pending_.empty(); });
    if (pending_.empty()) return;
    const auto& event = pending_.front();
    lock.unlock();

    // 2. 文件操作和退避均不持队列锁。只有明确未提交的记录可以重试。
    Delivery result = Delivery::kUncertain;
    for (int attempt = 1; attempt <= 3; ++attempt) {
      try {
        result = writer_(event);
      } catch (...) {
        result = Delivery::kUncertain;
      }
      if (result != Delivery::kRetry || attempt == 3) break;
      UV_LOG_WARN("event write retry={} camera={} seq={} rule={}", attempt,
                  event.key.camera_id, event.key.sequence, event.rule_id);
      std::this_thread::sleep_for(50ms * attempt);
    }

    // 3. 永久失败时唤醒全部生产者，并将错误传递给主线程。
    lock.lock();
    if (result != Delivery::kCommitted) {
      failed_ = closing_ = true;
      UV_LOG_ERROR("event output failed pending={} uncertain={} camera={} "
                   "session={} seq={} rule={} track={}",
                   pending_.size(), result == Delivery::kUncertain,
                   event.key.camera_id, event.key.session_id, event.key.sequence,
                   event.rule_id, event.track_id);
      space_.notify_all();
      return;
    }
    pending_.pop_front();
    space_.notify_one();
  }
}

}  // namespace uniice::vision::pipeline
