#include "univision/analytics/analytics.h"

#include <algorithm>
#include <stdexcept>

#include <gtest/gtest.h>

namespace uniice::vision::analytics {
namespace {

core::FrameKey Key(uint64_t sequence, uint64_t session = 1, uint32_t camera = 0) {
  return {camera, session, sequence, sequence * 1000000, core::ClockDomain::kSensor};
}

core::Detection Box(float x, float score = 0.9f) {
  return {x, 0, 10, 10, score, 0};
}

TEST(Tracker, CameraIsolationAndGapBoundary) {
  auto left = MakeByteTracker(2);
  auto right = MakeByteTracker(2);
  ASSERT_TRUE(left->Update(Key(1), {Box(0)}).accepted);
  ASSERT_TRUE(right->Update(Key(1, 1, 1), {Box(50)}).accepted);

  // 1. 左路跳过两帧后恢复，右路超过上限时只发布一次移除。
  const auto recovered = left->Update(Key(4), {Box(0)});
  ASSERT_EQ(recovered.tracks.size(), 1u);
  EXPECT_EQ(recovered.tracks[0].id, 1u);
  EXPECT_EQ(recovered.tracks[0].duration_ns, 3000000u);
  const auto expired = right->Update(Key(4, 1, 1), {});
  ASSERT_EQ(expired.tracks.size(), 1u);
  EXPECT_EQ(expired.tracks[0].state, State::kRemoved);
  EXPECT_TRUE(right->Update(Key(5, 1, 1), {}).tracks.empty());

  // 2. 右路重新建轨，左路切换会话后不能接收旧会话的迟到帧。
  const auto fresh = right->Update(Key(6, 1, 1), {Box(50)});
  ASSERT_EQ(fresh.tracks.size(), 1u);
  EXPECT_EQ(fresh.tracks[0].id, 2u);
  const auto restart = left->Update(Key(1, 2), {Box(10)});
  ASSERT_EQ(restart.tracks.size(), 1u);
  EXPECT_EQ(restart.tracks[0].trajectory.size(), 1u);
  EXPECT_FALSE(left->Update(Key(5), {Box(0)}).accepted);
}

TEST(Tracker, CrossingAndOcclusion) {
  Engine engine;
  auto frame = engine.Update(Key(1), {Box(0), Box(16)});
  ASSERT_EQ(frame.tracks.size(), 2u);
  engine.Update(Key(2), {Box(12), Box(4)});
  frame = engine.Update(Key(3), {Box(8)});
  ASSERT_EQ(frame.tracks.size(), 2u);
  EXPECT_NE(frame.tracks[0].state, frame.tracks[1].state);
  frame = engine.Update(Key(4), {Box(4), Box(12)});
  ASSERT_EQ(frame.tracks.size(), 2u);
  EXPECT_EQ(frame.tracks[0].id, 1u);
  EXPECT_EQ(frame.tracks[0].box.x, 12);
  EXPECT_EQ(frame.tracks[1].id, 2u);
  EXPECT_EQ(frame.tracks[1].box.x, 4);
}

TEST(Tracker, FastCrossingWithReorderedDetectionsAndSkippedFrames) {
  // 两个 10 像素宽的目标每帧相向移动 6 像素。输入始终按位置排序，
  // 交叉后检测顺序恰好相反，不能简单地按数组下标继承 ID。
  auto tracker = MakeByteTracker(2);
  for (uint64_t sequence : {1, 2, 3, 6, 7}) {
    const float right = 6.f * (sequence - 1);
    const float left = 48.f - right;
    const auto frame = tracker->Update(
        Key(sequence), {Box(std::min(left, right)), Box(std::max(left, right))});
    ASSERT_TRUE(frame.accepted);
    ASSERT_EQ(frame.tracks.size(), 2u) << sequence;
    EXPECT_EQ(frame.tracks[0].id, 1u);
    EXPECT_EQ(frame.tracks[1].id, 2u);
    EXPECT_EQ(frame.tracks[0].box.x, right);
    EXPECT_EQ(frame.tracks[1].box.x, left);
    EXPECT_EQ(frame.tracks[0].duration_ns, (sequence - 1) * 1000000);
    EXPECT_EQ(frame.tracks[0].trajectory.size(), sequence > 3 ? sequence - 2 : sequence);
  }
}

TEST(Tracker, RejectStaleAndWrongCamera) {
  Engine engine;
  EXPECT_TRUE(engine.Update(Key(1), {Box(1, 0.3f)}).tracks.empty());
  EXPECT_FALSE(engine.Update(Key(1), {}).accepted);
  EXPECT_FALSE(engine.Update(Key(2, 1, 1), {}).accepted);
  EXPECT_FALSE(engine.Update(Key(2), {Box(3, 1.1f)}).accepted);
  EXPECT_TRUE(engine.Update(Key(2), {Box(1)}).accepted);
  auto frame = engine.Update(Key(3), {Box(2, 0.2f)});
  ASSERT_EQ(frame.tracks.size(), 1u);
  EXPECT_EQ(frame.tracks.front().trajectory.size(), 2u);
  EXPECT_TRUE(engine.Update(Key(1, 2), {}).tracks.empty());
  EXPECT_FALSE(engine.Update(Key(4), {}).accepted);
}

TEST(Events, TypedSnapshotAndCountWithoutTrack) {
  Engine engine(R"(
classes: {person: 0}
events:
  - id: 7
    name: person_seen
    event_type: 255
    severity: 3
    conditions: {operator: AND, rules: [{type: object_appear}]}
  - id: 8
    name: count
    conditions: {operator: AND, rules: [{type: object_count, minimum: 1}]}
)");
  const auto result = engine.Update(Key(1), {Box(0)});
  ASSERT_EQ(result.events.size(), 2u);
  const auto& seen = result.events[0];
  EXPECT_EQ(seen.event_type, 255);
  EXPECT_EQ(seen.severity, 3);
  EXPECT_EQ(seen.class_id, 0);
  EXPECT_EQ(seen.class_name, "person");
  EXPECT_FLOAT_EQ(seen.confidence, 0.9f);
  const auto& count = result.events[1];
  EXPECT_EQ(count.track_id, 0u);
  EXPECT_TRUE(count.class_name.empty());
  EXPECT_EQ(count.event_type, 0);
  EXPECT_EQ(count.severity, 0);
}

TEST(Events, RejectInvalidCodesBeforeProcessing) {
  for (const std::string field : {"event_type: -1", "severity: 256",
                                   "severity: bad"}) {
    auto rules = "events: [{id: 1, name: appear, " + field +
                 ", conditions: {operator: AND, rules: [{type: object_appear}]}}]";
    EXPECT_THROW((void)Engine(rules), std::invalid_argument);
  }
}

TEST(Events, ContinuousConfirmationCooldownAndReset) {
  Engine engine(R"(
classes: {person: 0}
sources: {front: 0}
regions: {zone: [[5,0],[15,0],[15,20],[5,20]]}
events:
  - id: 10
    name: enter
    source: front
    conditions:
      operator: AND
      rules:
        - {type: class_filter, classes: [person]}
        - {type: confidence, minimum: 0.6}
        - {type: object_count, minimum: 1}
        - {type: region_enter, region: zone}
    trigger: {consecutive_frames: 2, cooldown_ms: 4, mode: rising_edge}
)");
  auto step = [&](uint64_t sequence, float score = 0.8f) {
    return engine.Update(Key(sequence), {Box(0, score)}).events.size();
  };
  EXPECT_EQ(step(1), 0u);
  EXPECT_EQ(step(3), 0u);
  EXPECT_EQ(step(4), 1u);
  EXPECT_EQ(step(4), 0u);
  EXPECT_EQ(step(5, 0.4f), 0u);
  EXPECT_EQ(step(6), 0u);
  EXPECT_EQ(step(7), 0u);
  EXPECT_EQ(step(8), 0u);
  EXPECT_EQ(step(9, 0.4f), 0u);
  EXPECT_EQ(step(10), 0u);
  EXPECT_EQ(step(11), 1u);
  EXPECT_TRUE(engine.Update(Key(1, 2), {Box(0)}).events.empty());
}

TEST(Events, LostAndRemovedAreDistinct) {
  Engine engine(R"(
events:
  - id: 1
    name: lost
    conditions: {operator: AND, rules: [{type: object_lost}]}
  - id: 2
    name: gone
    conditions: {operator: OR, rules: [{type: object_disappear}]}
)", 2);
  engine.Update(Key(1), {Box(0)});
  auto frame = engine.Update(Key(2), {});
  ASSERT_EQ(frame.events.size(), 1u);
  EXPECT_EQ(frame.events.front().rule_id, 1u);
  EXPECT_TRUE(engine.Update(Key(3), {}).events.empty());
  frame = engine.Update(Key(4), {});
  ASSERT_EQ(frame.events.size(), 1u);
  EXPECT_EQ(frame.events.front().rule_id, 2u);
  EXPECT_TRUE(engine.Update(Key(5), {}).tracks.empty());
}

TEST(Events, CrossingDirectionAndDwell) {
  Engine engine(R"(
regions: {zone: [[0,0],[10,0],[10,20],[0,20]]}
events:
  - id: 1
    name: cross
    conditions:
      operator: AND
      rules: [{type: line_crossing, line: [[10,0],[10,10]], direction: negative}]
  - id: 2
    name: stay
    conditions:
      operator: OR
      rules: [{type: region_stay, region: zone, duration_ms: 1}]
  - id: 3
    name: exit
    conditions: {operator: AND, rules: [{type: region_exit, region: zone}]}
)");
  EXPECT_TRUE(engine.Update(Key(1), {Box(2)}).events.empty());
  auto frame = engine.Update(Key(2), {Box(5)});
  ASSERT_EQ(frame.events.size(), 1u);
  EXPECT_EQ(frame.events.front().rule_id, 2u);
  frame = engine.Update(Key(3), {Box(8)});
  ASSERT_EQ(frame.events.size(), 2u);
  EXPECT_EQ(frame.events[0].rule_id, 1u);
  EXPECT_EQ(frame.events[1].rule_id, 3u);
  EXPECT_TRUE(engine.Update(Key(4), {Box(11)}).events.empty());
}

TEST(Events, RejectAmbiguousRulesBeforeFirstFrame) {
  const std::string rule =
      "events: [{id: 1, name: seen, conditions: {operator: AND, "
      "rules: [{type: object_appear}]}, ";
  for (const std::string field : {
           "triger: {consecutive_frames: 3}", "enabled: true, enabled: false",
           "trigger: {consecutive_frame: 3}", "trigger: {cooldown: 500}",
           "trigger: {cooldown_ms: 100, cooldown_ms: 200}"}) {
    EXPECT_THROW((void)Engine(rule + field + "}]"), std::invalid_argument) << field;
  }
  for (const std::string config : {
           "events: []\nevents: []", "events: []\nsoures: {front: 1}",
           "events: []\nclasses: {person: 1, person: 2}",
           "events: []\nsources: {front: 0, front: 1}",
           "events: []\nregions: {a: [[0,0],[1,0],[0,1]], a: [[0,0],[2,0],[0,2]]}"}) {
    EXPECT_THROW((void)Engine(config), std::invalid_argument) << config;
  }
  for (const std::string item : {
           "type: object_appear, minimum: 2", "type: object_appear, type: object_lost",
           "type: line_crossing, line: [[0,0],[1,1]], directon: negative"}) {
    const auto yaml = "events: [{id: 1, name: test, conditions: {operator: AND, rules: [{" +
                      item + "}]}}]";
    EXPECT_THROW((void)Engine(yaml), std::invalid_argument) << item;
  }
}

TEST(Events, InvalidConfig) {
  EXPECT_THROW(Engine("events: wrong"), std::invalid_argument);
  EXPECT_THROW(Engine(R"(
events:
  - id: 2
    name: invalid
    conditions: {operator: AND, rules: [{type: region_enter, region: absent}]}
)"), std::invalid_argument);
}


TEST(Events, CountIsIsolatedByCameraAndRearmedAfterClear) {
  constexpr char kRules[] = R"(
events:
  - id: 7
    name: crowd
    conditions: {operator: AND, rules: [{type: object_count, minimum: 2}]}
)";
  Engine first(kRules), second(kRules);
  const std::vector<core::Detection> pair{Box(0), Box(20)};
  EXPECT_TRUE(first.Update(Key(1), {Box(0)}).events.empty());
  const auto frame = second.Update(Key(1, 1, 1), pair);
  ASSERT_EQ(frame.events.size(), 1u);
  EXPECT_EQ(frame.events[0].track_id, 0u);
  EXPECT_EQ(frame.events[0].key.camera_id, 1u);
  EXPECT_EQ(first.Update(Key(2), pair).events.size(), 1u);
  EXPECT_TRUE(first.Update(Key(3), pair).events.empty());
  EXPECT_TRUE(first.Update(Key(4), {}).events.empty());
  EXPECT_EQ(first.Update(Key(5), pair).events.size(), 1u);
}

}  // namespace
}  // namespace uniice::vision::analytics
