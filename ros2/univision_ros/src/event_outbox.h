#pragma once

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>

#include <rclcpp/rclcpp.hpp>
#include <univision_msgs/msg/event_trigger.hpp>

namespace uniice::vision::ros {

// 每个发布端独占一个工作线程。发布成功表示已提交到 ROS，不代表业务端已确认。
class EventOutbox {
 public:
  using Message = univision_msgs::msg::EventTrigger;
  using Send = std::function<bool(const Message&)>;
  using Duration = std::chrono::milliseconds;

  explicit EventOutbox(rclcpp::Logger logger, Send send,
                       Duration lifetime = Duration(5000),
                       Duration retry = Duration(100))
      : logger_(std::move(logger)), send_(std::move(send)), lifetime_(lifetime),
        retry_(retry), worker_(&EventOutbox::Run, this) {}

  ~EventOutbox() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    ready_.notify_one();
    worker_.join();
    if (!queue_.empty()) {
      RCLCPP_WARN(logger_, "Event shutdown pending=%zu", queue_.size());
    }
  }

  bool Push(Message message) {
    std::unique_lock<std::mutex> lock(mutex_);
    if (queue_.size() == kCapacity) {
      // 保留正在重试的队首及已有顺序，拒绝新事件并按累计次数限频告警。
      const auto rejected = ++rejected_;
      lock.unlock();
      if (rejected == 1 || rejected % kCapacity == 0) {
        RCLCPP_ERROR(logger_, "Event queue full, rejected=%zu", rejected);
      }
      return false;
    }
    queue_.push_back({std::move(message), Clock::now() + lifetime_});
    lock.unlock();
    ready_.notify_one();
    return true;
  }

 private:
  using Clock = std::chrono::steady_clock;
  static constexpr size_t kCapacity = 128;
  struct Pending {
    Message message;
    Clock::time_point deadline;
  };

  void Run() {
    std::unique_lock<std::mutex> lock(mutex_);
    bool retrying = false;
    size_t expired = 0;
    while (true) {
      ready_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (stopping_) return;
      // 1. 每条消息从入队时开始计时，排队等待不会延长有效期。
      const auto& head = queue_.front();
      if (Clock::now() >= head.deadline) {
        queue_.pop_front();
        ++expired;
        if (expired == 1 || expired % kCapacity == 0) {
          RCLCPP_ERROR(logger_, "Event delivery expired=%zu", expired);
        }
        continue;
      }
      // 2. 只有本线程弹出队首，deque 尾部追加保持已有引用有效。
      //    发布可能受 DDS 背压影响，解锁后执行以免阻塞跟踪回调。
      lock.unlock();
      bool sent = false;
      try {
        sent = send_(head.message);
      } catch (const std::exception&) {
        // 与订阅端暂时不可用一样限时重试，不记录消息内容。
      }
      if (!sent && !retrying) RCLCPP_WARN(logger_, "Event delivery pending, retrying");
      if (sent && retrying) RCLCPP_INFO(logger_, "Event delivery resumed");
      retrying = !sent;
      lock.lock();
      // 3. 失败不越过队首。停止可打断等待，后来事件不会提前触发重试。
      if (sent) {
        queue_.pop_front();
      } else {
        ready_.wait_until(lock, std::min(head.deadline, Clock::now() + retry_),
                          [this] { return stopping_; });
      }
    }
  }

  rclcpp::Logger logger_;
  Send send_;
  Duration lifetime_;
  Duration retry_;
  std::mutex mutex_;
  std::condition_variable ready_;
  std::deque<Pending> queue_;
  size_t rejected_ = 0;
  bool stopping_ = false;
  std::thread worker_;
};

inline std::unique_ptr<EventOutbox> MakeEventOutbox(rclcpp::Node& node,
                                                    const char* topic) {
  auto publisher = node.create_publisher<EventOutbox::Message>(
      topic, rclcpp::QoS(50).reliable());
  return std::make_unique<EventOutbox>(node.get_logger(), [publisher](const auto& msg) {
    if (!publisher->get_subscription_count() &&
        !publisher->get_intra_process_subscription_count()) return false;
    publisher->publish(msg);
    return true;
  });
}

}  // namespace uniice::vision::ros
