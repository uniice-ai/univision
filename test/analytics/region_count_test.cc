#include "univision/analytics/event/rules.h"

#include <cstdint>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

namespace uniice::vision::analytics {
namespace {

const std::string kRegions = R"(
classes: {car: 3}
regions:
  left: [[0,0],[10,0],[10,10],[0,10]]
  right: [[20,0],[30,0],[30,10],[20,10]]
events:
)";

Track Car(uint64_t id, float center_x) {
  return {id, {center_x - 2, 3, 4, 4, 0.9f, 3}, State::kActive, {}, 0};
}

// 纯计数每条规则每帧最多产生一条事件，不能借用某条轨迹的 ID。
std::vector<uint64_t> CountEvents(EventRules& rules, uint64_t sequence,
                                  std::vector<Track> tracks) {
  const core::FrameKey key{1, 1, sequence, sequence * 1000000,
                           core::ClockDomain::kSensor};
  const auto result = rules.Update(key, std::move(tracks));
  EXPECT_TRUE(result.accepted);
  std::vector<uint64_t> ids;
  for (const auto& event : result.events) {
    EXPECT_EQ(event.track_id, 0u);
    ids.push_back(event.rule_id);
  }
  return ids;
}

TEST(RegionCount, UsesLatestPointOrBoxCenterIncludingEdges) {
  EventRules rules(kRegions + R"(
  - id: 1
    name: left
    conditions: {operator: AND, rules: [{type: object_count, minimum: 2, region: left}]}
  - id: 2
    name: full
    conditions: {operator: AND, rules: [{type: object_count, minimum: 2}]}
)");
  // 1. 右侧框只有一部分与左区相交，框中心在外，仅全图计数达标。
  const auto edge = Car(1, 10);
  auto moving = Car(2, 11);
  EXPECT_EQ(CountEvents(rules, 1, {edge, moving}), (std::vector<uint64_t>{2}));
  // 2. 最新点在左区顶点，优先于框中心和历史点。
  moving.trajectory = {{25, 5}, {0, 0}};
  EXPECT_EQ(CountEvents(rules, 2, {edge, moving}), (std::vector<uint64_t>{1}));
  // 3. 轨迹离开后重新进入，只有区域事件重新触发。
  moving = Car(2, 5);
  moving.trajectory = {{5, 5}, {25, 5}};
  EXPECT_TRUE(CountEvents(rules, 3, {edge, moving}).empty());
  moving.trajectory.clear();
  EXPECT_EQ(CountEvents(rules, 4, {edge, moving}), (std::vector<uint64_t>{1}));
}

TEST(RegionCount, FiltersBeforeConfirmingAndRearmsAfterClear) {
  EventRules rules(kRegions + R"(
  - id: 3
    name: cars
    conditions:
      operator: AND
      rules:
        - {type: class_filter, classes: [car]}
        - {type: confidence, minimum: 0.8}
        - {type: object_count, region: left, minimum: 2}
    trigger: {consecutive_frames: 2}
)");
  const auto first = Car(1, 4);
  auto second = Car(2, 6);
  second.box.score = 0.8f;
  auto other = Car(3, 5);
  other.box.class_id = 4;
  auto weak = Car(4, 5);
  weak.box.score = 0.7f;
  auto lost = Car(5, 5);
  lost.state = State::kLost;
  auto removed = Car(6, 5);
  removed.state = State::kRemoved;
  const std::vector<Track> pair{first, second};
  EXPECT_TRUE(CountEvents(rules, 1, pair).empty());
  const std::vector<Track> filtered{first, other, weak, lost, removed, Car(7, 25)};
  EXPECT_TRUE(CountEvents(rules, 2, filtered).empty());
  EXPECT_TRUE(CountEvents(rules, 3, pair).empty());
  EXPECT_EQ(CountEvents(rules, 4, pair), (std::vector<uint64_t>{3}));
  EXPECT_TRUE(CountEvents(rules, 5, pair).empty());
  EXPECT_TRUE(CountEvents(rules, 6, {first}).empty());
  EXPECT_TRUE(CountEvents(rules, 7, pair).empty());
  EXPECT_EQ(CountEvents(rules, 8, pair), (std::vector<uint64_t>{3}));
}

TEST(RegionCount, EachConditionHasItsOwnRegionAndThreshold) {
  EventRules rules(kRegions + R"(
  - id: 4
    name: both
    conditions:
      operator: AND
      rules:
        - {type: object_count, region: left, minimum: 1}
        - {type: object_count, region: right, minimum: 2}
  - id: 5
    name: either
    conditions:
      operator: OR
      rules:
        - {type: object_count, region: left, minimum: 1}
        - {type: object_count, region: right, minimum: 2}
)");
  const auto left = Car(1, 5);
  const auto right = Car(2, 25);
  const auto extra = Car(3, 26);
  EXPECT_TRUE(CountEvents(rules, 1, {right}).empty());
  EXPECT_EQ(CountEvents(rules, 2, {left, right}), (std::vector<uint64_t>{5}));
  EXPECT_EQ(CountEvents(rules, 3, {left, right, extra}), (std::vector<uint64_t>{4}));
  EXPECT_TRUE(CountEvents(rules, 4, {}).empty());
  EXPECT_EQ(CountEvents(rules, 5, {right, extra}), (std::vector<uint64_t>{5}));
}

TEST(RegionCount, CombinedEntryKeepsEnteringTrackId) {
  EventRules rules(kRegions + R"(
  - id: 6
    name: entry
    conditions:
      operator: AND
      rules:
        - {type: region_enter, region: left}
        - {type: object_count, region: right, minimum: 1}
)");
  const auto entering = Car(42, 5);
  const auto waiting = Car(43, 25);
  EXPECT_TRUE(rules.Update({1, 1, 1, 1000}, {entering}).events.empty());
  EXPECT_TRUE(rules.Update({1, 1, 2, 2000}, {Car(42, 15), waiting}).events.empty());
  const auto result = rules.Update({1, 1, 3, 3000}, {entering, waiting});
  ASSERT_EQ(result.events.size(), 1u);
  EXPECT_EQ(result.events[0].rule_id, 6u);
  EXPECT_EQ(result.events[0].track_id, 42u);
  EXPECT_TRUE(rules.Update({1, 1, 4, 4000}, {entering, waiting}).events.empty());
}

TEST(RegionCount, InvalidRegionNeverFallsBackToWholeImage) {
  const auto prefix = kRegions + R"(
  - id: 7
    name: invalid
    conditions:
      operator: AND
      rules:
        - type: object_count
          minimum: 1
          region: )";
  for (const auto* value : {"missing", "''", "null", ""}) {
    EXPECT_THROW(EventRules{prefix + value}, std::invalid_argument) << value;
  }
}

}  // namespace
}  // namespace uniice::vision::analytics
