#include "univision/analytics/analytics.h"

#include <cstdint>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace uniice::vision::analytics {
namespace {

// 每个观测的时间戳等于帧号毫秒，检测框位置用原图中心点表达。
struct Observation {
  uint64_t sequence;
  float x = 9;
  float y = 5;
  float score = 0.9f;
};

std::vector<uint64_t> TriggerFrames(const std::string& yaml,
                                    const std::vector<Observation>& input) {
  Engine engine(yaml);
  std::vector<uint64_t> frames;
  for (const auto& item : input) {
    const core::FrameKey key{0, 1, item.sequence, item.sequence * 1000000,
                             core::ClockDomain::kSensor};
    const core::Detection box{item.x - 5, item.y - 5, 10, 10, item.score, 0};
    const auto result = engine.Update(key, {box});
    EXPECT_TRUE(result.accepted);
    EXPECT_EQ(result.tracks.size(), 1u);
    for (const auto& event : result.events) {
      EXPECT_EQ(event.track_id, 1u);
      EXPECT_EQ(event.rule_id, 7u);
      frames.push_back(event.key.sequence);
    }
  }
  return frames;
}

constexpr char kLine[] = R"(
events:
  - id: 7
    name: crossing
    conditions:
      operator: AND
      rules: [{type: line_crossing, line: [[10,4],[10,5]], direction: both}]
)";

TEST(EventRegression, AdjacentOppositeCrossingsRespectCooldown) {
  const std::vector<Observation> path{{1, 9}, {2, 11}, {3, 9}};
  EXPECT_EQ(TriggerFrames(kLine, path), (std::vector<uint64_t>{2, 3}));
  const auto cooled = std::string(kLine) + "    trigger: {cooldown_ms: 2}\n";
  EXPECT_EQ(TriggerFrames(cooled, path), (std::vector<uint64_t>{2}));
}

TEST(EventRegression, CrossingUsesActualContactWithFiniteSegment) {
  // (10,6) 在延长线上，直接连接首尾点会错误地经过端点 (10,5)。
  EXPECT_TRUE(TriggerFrames(kLine, {{1, 9}, {2, 10, 6}, {3, 11}}).empty());
  EXPECT_EQ(TriggerFrames(kLine, {{1, 9}, {2, 10}, {3, 11}}),
            (std::vector<uint64_t>{3}));
  EXPECT_TRUE(TriggerFrames(kLine, {{1, 9}, {2, 10}, {3, 9}}).empty());
}

constexpr char kStay[] = R"(
regions: {zone: [[0,0],[10,0],[10,10],[0,10]]}
events:
  - id: 7
    name: stay
    conditions:
      operator: AND
      rules:
        - {type: confidence, minimum: 0.8}
        - {type: region_stay, region: zone, duration_ms: 2}
)";

TEST(EventRegression, GapResetsPendingDwellButKeepsConfirmedDwell) {
  EXPECT_EQ(TriggerFrames(kStay, {{1}, {3}, {4}, {5}, {7}, {8}, {9}}),
            (std::vector<uint64_t>{5}));
}

TEST(EventRegression, LeavingAfterGapRearmsConfirmedDwell) {
  EXPECT_EQ(TriggerFrames(kStay, {{1}, {2}, {3}, {5, 11}, {6}, {7}, {8}}),
            (std::vector<uint64_t>{3, 8}));
}

TEST(EventRegression, UnselectedFramesDoNotAdvanceDwell) {
  EXPECT_EQ(TriggerFrames(kStay, {{1, 9, 5, 0.7f}, {2, 9, 5, 0.7f}, {3}, {4}, {5}}),
            (std::vector<uint64_t>{5}));
  EXPECT_EQ(TriggerFrames(kStay, {{1}, {2, 9, 5, 0.7f}, {3}, {4}, {5}}),
            (std::vector<uint64_t>{5}));
}

}  // namespace
}  // namespace uniice::vision::analytics
