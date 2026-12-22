#include "univision/pipeline/diagnostics/capture.h"
#include "univision/pipeline/diagnostics/window.h"

#include <gtest/gtest.h>

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;

TEST(SequenceGaps, CountsOnlyWithinOneSessionAndKeepsLatestSequence) {
  SequenceGaps gaps;
  core::FrameKey key{};
  key.sequence = 42;
  gaps.Observe(key);
  key.sequence = 45;
  gaps.Observe(key);
  EXPECT_EQ(gaps.missing(), 2u);
  key.sequence = 43;
  gaps.Observe(key);
  key.sequence = 46;
  gaps.Observe(key);
  EXPECT_EQ(gaps.missing(), 2u);
  ++key.session_id;
  key.sequence = 99;
  gaps.Observe(key);
  key.sequence = 101;
  gaps.Observe(key);
  EXPECT_EQ(gaps.missing(), 3u);
}

TEST(TimingWindow, EmptyAndInvertedClocks) {
  TimingWindow window;
  const Clock::time_point start{};
  EXPECT_FALSE(window.Record({start, start, start + 1ms, start}));
  EXPECT_FALSE(window.Snapshot());
  EXPECT_TRUE(window.Record({start, start + 1ms, start + 3ms, start + 4ms}));
  EXPECT_FALSE(window.Record({start, start, start, start + 2ms}));
  const auto stats = window.Snapshot();
  ASSERT_TRUE(stats);
  EXPECT_EQ(stats->count, 1u);
  EXPECT_EQ(stats->fps, 0);
  EXPECT_EQ(stats->queue.p95_us, 1000);
  EXPECT_EQ(stats->inference.p50_us, 2000);
  EXPECT_EQ(stats->total.p99_us, 4000);
}

TEST(TimingWindow, OverwritesOldestAndUsesNearestRank) {
  TimingWindow window;
  Clock::time_point end{};
  // 第一帧为长尾样本，后续 512 帧应当完全覆盖它。
  ASSERT_TRUE(window.Record({end - 1s, end, end, end}));
  for (int i = 1; i <= 512; ++i) {
    end += 20ms;
    const auto begin = end - std::chrono::microseconds(i);
    ASSERT_TRUE(window.Record({begin, begin, end, end}));
  }
  const auto stats = window.Snapshot();
  ASSERT_TRUE(stats);
  EXPECT_EQ(stats->count, 512u);
  EXPECT_DOUBLE_EQ(stats->fps, 50);
  EXPECT_EQ(stats->total.p50_us, 256);
  EXPECT_EQ(stats->total.p95_us, 487);
  EXPECT_EQ(stats->total.p99_us, 507);
}

}  // namespace
}  // namespace uniice::vision::pipeline
