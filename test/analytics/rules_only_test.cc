#include "univision/analytics/event/rules.h"

#include <limits>

#include <gtest/gtest.h>

namespace uniice::vision::analytics {
namespace {

// 外部轨迹不带历史点，区域判定应使用最新观测框的中心。
Track Target(uint64_t id = 42) {
  return {id, {0, 0, 8, 8, 0.9f, 3}, State::kActive, {}, 0};
}

core::FrameKey Frame(uint64_t seq, uint64_t session = 1, uint32_t camera = 5) {
  return {camera, session, seq, seq * 1000000, core::ClockDomain::kSensor};
}

constexpr char kRules[] = R"(
classes: {car: 3}
regions: {entrance: [[0,0],[10,0],[10,10],[0,10]]}
events:
  - id: 7
    name: enter
    conditions:
      operator: AND
      rules: [{type: region_enter, region: entrance}]
    trigger: {consecutive_frames: 2}
)";

TEST(RulesOnly, InvalidFramesCannotAdvanceOrReplaceSession) {
  EventRules rules(kRules);
  ASSERT_EQ(rules.regions().size(), 1u);
  ASSERT_TRUE(rules.Update(Frame(5), {Target()}).accepted);
  EXPECT_FALSE(rules.Update(Frame(5), {Target()}).accepted);
  EXPECT_FALSE(rules.Update(Frame(4), {Target()}).accepted);
  EXPECT_FALSE(rules.Update(Frame(6, 1, 9), {Target()}).accepted);
  auto key = Frame(6);
  key.clock_domain = core::ClockDomain::kSystem;
  EXPECT_FALSE(rules.Update(key, {Target()}).accepted);
  key = Frame(6);
  key.timestamp_ns = 0;
  EXPECT_FALSE(rules.Update(key, {Target()}).accepted);
  EXPECT_FALSE(rules.Update(Frame(1, 2), {Target(), Target()}).accepted);
  EXPECT_FALSE(rules.Update(Frame(6), {Target(0)}).accepted);
  auto invalid = Target();
  invalid.trajectory.push_back({0, std::numeric_limits<float>::quiet_NaN()});
  EXPECT_FALSE(rules.Update(Frame(6), {invalid}).accepted);

  // 乱序或非法快照不应清除第 5 帧的有效确认。
  const Result result = rules.Update(Frame(6), {Target()});
  ASSERT_TRUE(result.accepted);
  ASSERT_EQ(result.tracks.size(), 1u);
  ASSERT_EQ(result.events.size(), 1u);
  EXPECT_EQ(result.events[0].track_id, 42u);
  EXPECT_EQ(result.events[0].rule_id, 7u);
  EXPECT_EQ(result.events[0].class_name, "car");
  EXPECT_EQ(result.events[0].key.sequence, 6u);
}

TEST(RulesOnly, NewSessionAndExplicitResetClearConfirmation) {
  EventRules rules(kRules);
  EXPECT_TRUE(rules.Update(Frame(1), {Target()}).events.empty());
  EXPECT_TRUE(rules.Update(Frame(1, 2), {Target()}).events.empty());
  EXPECT_FALSE(rules.Update(Frame(2, 1), {Target()}).accepted);
  EXPECT_EQ(rules.Update(Frame(2, 2), {Target()}).events.size(), 1u);
  rules.Reset();
  EXPECT_TRUE(rules.Update(Frame(1, 1, 6), {Target()}).accepted);
  EXPECT_EQ(rules.Update(Frame(2, 1, 6), {Target()}).events.size(), 1u);
}

TEST(RulesOnly, MissingTrackAndFrameGapBreakConfirmation) {
  EventRules rules(kRules);
  EXPECT_TRUE(rules.Update(Frame(1), {Target()}).events.empty());
  EXPECT_TRUE(rules.Update(Frame(2), {}).events.empty());
  EXPECT_TRUE(rules.Update(Frame(3), {Target()}).events.empty());
  EXPECT_TRUE(rules.Update(Frame(5), {Target()}).events.empty());
  EXPECT_EQ(rules.Update(Frame(6), {Target()}).events.size(), 1u);
}

TEST(RulesOnly, ExplicitLossAndRemovalAreSeparateEvents) {
  EventRules rules(R"(
events:
  - id: 1
    name: lost
    conditions: {operator: AND, rules: [{type: object_lost}]}
  - id: 2
    name: removed
    conditions: {operator: AND, rules: [{type: object_disappear}]}
)");
  auto target = Target();
  ASSERT_TRUE(rules.Update(Frame(1), {target}).events.empty());
  target.state = State::kLost;
  auto result = rules.Update(Frame(2), {target});
  ASSERT_EQ(result.events.size(), 1u);
  EXPECT_EQ(result.events.front().rule_id, 1u);
  EXPECT_TRUE(rules.Update(Frame(3), {target}).events.empty());
  target.state = State::kRemoved;
  result = rules.Update(Frame(4), {target});
  ASSERT_EQ(result.events.size(), 1u);
  EXPECT_EQ(result.events.front().rule_id, 2u);
  EXPECT_TRUE(rules.Update(Frame(5), {}).events.empty());
}

}  // namespace
}  // namespace uniice::vision::analytics
