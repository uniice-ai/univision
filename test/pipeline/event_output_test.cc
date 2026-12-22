#include "univision/pipeline/event/outbox.h"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <string>
#include <vector>

#include <gtest/gtest.h>
#include <yaml-cpp/yaml.h>

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;

analytics::Event Sample(uint64_t number) {
  return {{4, 3, number, 42, core::ClockDomain::kSensor}, 5, 9,
          "行人\n\"经过\"\\", 2, 1, 0, .75f, "A\tB"};
}

TEST(EventOutput, RetryPreservesOrderAndFinishDrains) {
  std::vector<uint64_t> calls;
  EventOutbox outbox(2, [&](const auto& event) {
    calls.push_back(event.key.sequence);
    return calls.size() == 1 ? Delivery::kRetry : Delivery::kCommitted;
  });
  ASSERT_TRUE(outbox.Push(Sample(1)));
  ASSERT_TRUE(outbox.Push(Sample(2)));
  EXPECT_TRUE(outbox.Finish());
  EXPECT_FALSE(outbox.Push(Sample(3)));
  EXPECT_EQ(calls, (std::vector<uint64_t>{1, 1, 2}));
}

TEST(EventOutput, InFlightRecordOccupiesCapacityAndFailureWakesProducer) {
  std::promise<void> entered;
  std::promise<void> release;
  auto resume = release.get_future();
  EventOutbox outbox(1, [&](const auto&) {
    entered.set_value();
    resume.wait();
    return Delivery::kUncertain;
  });
  EXPECT_TRUE(outbox.Push(Sample(1)));
  EXPECT_EQ(entered.get_future().wait_for(3s), std::future_status::ready);
  auto next = std::async(std::launch::async, [&] { return outbox.Push(Sample(2)); });
  EXPECT_EQ(next.wait_for(20ms), std::future_status::timeout);
  release.set_value();
  EXPECT_FALSE(next.get());
  EXPECT_FALSE(outbox.Finish());
  EXPECT_TRUE(outbox.Failed());
}

TEST(EventOutput, PermanentFailureStopsAfterThreeAttempts) {
  int attempts = 0;
  EventOutbox outbox(128, [&](const auto&) {
    ++attempts;
    return Delivery::kRetry;
  });
  ASSERT_TRUE(outbox.Push(Sample(1)));
  EXPECT_FALSE(outbox.Finish());
  EXPECT_EQ(attempts, 3);
}

TEST(EventOutput, EscapesTextAndRejectsIncompleteTail) {
  const std::string path = "escape.jsonl";
  std::filesystem::remove(path);
  auto config = YAML::Load("event_output: {path: escape.jsonl}");
  auto outbox = MakeEventOutbox(config);
  ASSERT_TRUE(outbox->Push(Sample(1)));
  ASSERT_TRUE(outbox->Finish());
  std::ifstream input(path);
  std::string line;
  ASSERT_TRUE(std::getline(input, line));
  const auto event = YAML::Load(line);
  EXPECT_EQ(event["name"].as<std::string>(), Sample(1).name);
  EXPECT_EQ(event["class_name"].as<std::string>(), Sample(1).class_name);
  EXPECT_FALSE(std::getline(input, line));

  std::ofstream(path, std::ios::app) << "{";
  const auto size = std::filesystem::file_size(path);
  outbox = MakeEventOutbox(config);
  ASSERT_TRUE(outbox->Push(Sample(2)));
  EXPECT_FALSE(outbox->Finish());
  EXPECT_EQ(std::filesystem::file_size(path), size);
  std::filesystem::remove(path);
}

TEST(EventOutput, RejectsAmbiguousOptions) {
  EXPECT_FALSE(MakeEventOutbox(YAML::Load("channels: []")));
  for (const char* invalid : {"null", "{}", "{path: a.txt}",
                              "{path: a.jsonl, capacity: 0}",
                              "{path: a.jsonl, capacity: 65537}",
                              "{path: a.jsonl, capacity: bad}",
                              "{path: a.jsonl, path: b.jsonl}",
                              "{path: a.jsonl, other: 1}"}) {
    EXPECT_THROW(MakeEventOutbox(YAML::Load(std::string("event_output: ") + invalid)),
                 std::exception);
  }
}

}  // namespace
}  // namespace uniice::vision::pipeline
