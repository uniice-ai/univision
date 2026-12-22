#include "univision/analytics/tracking/tracker.h"

#include <algorithm>

#include <gtest/gtest.h>

#include "test/analytics/fixtures.h"

namespace uniice::vision::analytics {
namespace {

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
  auto tracker = MakeByteTracker();
  auto frame = tracker->Update(Key(1), {Box(0), Box(16)});
  ASSERT_EQ(frame.tracks.size(), 2u);
  tracker->Update(Key(2), {Box(12), Box(4)});
  frame = tracker->Update(Key(3), {Box(8)});
  ASSERT_EQ(frame.tracks.size(), 2u);
  EXPECT_NE(frame.tracks[0].state, frame.tracks[1].state);
  frame = tracker->Update(Key(4), {Box(4), Box(12)});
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
  auto tracker = MakeByteTracker();
  EXPECT_TRUE(tracker->Update(Key(1), {Box(1, 0.3f)}).tracks.empty());
  EXPECT_FALSE(tracker->Update(Key(1), {}).accepted);
  EXPECT_FALSE(tracker->Update(Key(2, 1, 1), {}).accepted);
  EXPECT_FALSE(tracker->Update(Key(2), {Box(3, 1.1f)}).accepted);
  EXPECT_TRUE(tracker->Update(Key(2), {Box(1)}).accepted);
  auto frame = tracker->Update(Key(3), {Box(2, 0.2f)});
  ASSERT_EQ(frame.tracks.size(), 1u);
  EXPECT_EQ(frame.tracks.front().trajectory.size(), 2u);
  EXPECT_TRUE(tracker->Update(Key(1, 2), {}).tracks.empty());
  EXPECT_FALSE(tracker->Update(Key(4), {}).accepted);
}

}  // namespace
}  // namespace uniice::vision::analytics
