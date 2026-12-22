#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

#include "univision/analytics/tracking/types.h"

namespace YAML {
class Node;
}

namespace uniice::vision::pipeline {

// 单消费者串行提交，多路生产者共享容量。已写入但同步结果不明时不能盲目重写。
enum class Delivery { kCommitted, kRetry, kUncertain };

class EventOutbox {
 public:
  using Writer = std::function<Delivery(const analytics::Event&)>;
  EventOutbox(std::size_t capacity, Writer writer);
  ~EventOutbox();

  // 满载时等待空位，不覆盖旧事件。返回 false 表示已关闭或出口失效。
  bool Push(const analytics::Event& event);
  // 由拥有者在所有生产者退出后调用，等待已接收事件提交。
  bool Finish();
  bool Failed() const { return failed_.load(); }

 private:
  void Drain();
  const std::size_t capacity_;
  Writer writer_;
  std::mutex mutex_;
  std::condition_variable ready_;
  std::condition_variable space_;
  std::deque<analytics::Event> pending_;
  bool closing_ = false;
  std::atomic<bool> failed_{false};
  std::thread worker_;
};

// 无论是否配置文件出口，都按 event 模块的日志级别输出摘要。
void LogEvent(const analytics::Event& event);

// 未配置 event_output 时保持原有日志输出。
std::unique_ptr<EventOutbox> MakeEventOutbox(const YAML::Node& root);

}  // namespace uniice::vision::pipeline
