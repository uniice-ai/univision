#include "event_outbox.h"

#include <atomic>
#include <future>
#include <stdexcept>
#include <vector>

#include <gtest/gtest.h>

namespace uniice::vision::ros {
namespace {

using namespace std::chrono_literals;
using Message = EventOutbox::Message;

Message Event(uint64_t sequence) {
  Message msg;
  msg.key.sequence = sequence;
  return msg;
}

TEST(EventOutboxTest, LateIntraProcessReaderReceivesOriginalSequence) {
  rclcpp::init(0, nullptr);
  {
    auto options = rclcpp::NodeOptions().use_intra_process_comms(true);
    auto node = std::make_shared<rclcpp::Node>("intra_delivery", options);
    auto output = MakeEventOutbox(*node, "local_events");
    EXPECT_TRUE(output->Push(Event(17)));
    std::this_thread::sleep_for(150ms);

    std::promise<uint64_t> received;
    auto result = received.get_future();
    auto reader = node->create_subscription<Message>(
        "local_events", rclcpp::QoS(50).reliable(),
        [&](Message::ConstSharedPtr msg) { received.set_value(msg->key.sequence); });
    const auto status = rclcpp::spin_until_future_complete(node, result, 2s);
    EXPECT_EQ(status, rclcpp::FutureReturnCode::SUCCESS);
    if (status == rclcpp::FutureReturnCode::SUCCESS) EXPECT_EQ(result.get(), 17u);
  }
  rclcpp::shutdown();
}

TEST(EventOutboxTest, RetryExceptionsAndKeepOrder) {
  std::vector<uint64_t> attempts;
  std::promise<void> delivered;
  auto done = delivered.get_future();
  {
    EventOutbox output(rclcpp::get_logger("retry"), [&](const Message& msg) {
      attempts.push_back(msg.key.sequence);
      if (attempts.size() == 1) throw std::runtime_error("publish failed");
      if (attempts.size() == 2) return false;
      if (msg.key.sequence == 2) delivered.set_value();
      return true;
    }, 2s, 5ms);
    EXPECT_TRUE(output.Push(Event(1)));
    EXPECT_TRUE(output.Push(Event(2)));
    EXPECT_EQ(done.wait_for(1s), std::future_status::ready);
  }
  EXPECT_EQ(attempts, (std::vector<uint64_t>{1, 1, 1, 2}));
}

TEST(EventOutboxTest, InFlightCountsTowardCapacityAndStopInterruptsRetry) {
  std::promise<void> started;
  auto ready = started.get_future();
  auto begin = std::chrono::steady_clock::now();
  {
    EventOutbox output(rclcpp::get_logger("capacity"), [&](const Message&) {
      started.set_value();
      return false;
    }, 30s, 20s);
    EXPECT_TRUE(output.Push(Event(0)));
    ASSERT_EQ(ready.wait_for(1s), std::future_status::ready);
    for (int i = 1; i < 128; ++i) EXPECT_TRUE(output.Push(Event(i)));
    EXPECT_FALSE(output.Push(Event(128)));
    begin = std::chrono::steady_clock::now();
  }
  EXPECT_LT(std::chrono::steady_clock::now() - begin, 1s);
}

TEST(EventOutboxTest, ExpiredHeadDoesNotBlockLaterEvents) {
  std::promise<void> delivered;
  auto done = delivered.get_future();
  std::atomic<int> attempts{0};
  EventOutbox output(rclcpp::get_logger("expiry"), [&](const Message& msg) {
    if (msg.key.sequence == 1) {
      ++attempts;
      return false;
    }
    delivered.set_value();
    return true;
  }, 300ms, 10ms);
  output.Push(Event(1));
  std::this_thread::sleep_for(150ms);
  output.Push(Event(2));
  EXPECT_EQ(done.wait_for(1s), std::future_status::ready);
  EXPECT_GT(attempts.load(), 1);
}

}  // namespace
}  // namespace uniice::vision::ros
