#include "capture_stats.h"

#include <gtest/gtest.h>

namespace uniice::vision::camera::test {
namespace {
using namespace std::chrono_literals;

TEST(CaptureStats, CountsOnlyWithinSessionAndHandlesSequenceWrap) {
  CaptureStats stats;
  const CaptureStats::Time start{};
  stats.Add({3, 1, UINT32_MAX}, 12, start);
  stats.Add({3, 1, 0}, 13, start + 10ms);
  stats.Add({3, 1, 3}, 14, start + 40ms);
  stats.Add({3, 2, 0}, 15, start + 300ms);
  EXPECT_EQ(stats.frames, 4u);
  EXPECT_EQ(stats.bytes, 54u);
  EXPECT_EQ(stats.missing, 2u);
  EXPECT_EQ(stats.reconnects, 1u);
  EXPECT_DOUBLE_EQ(stats.Fps(), 10);
  EXPECT_DOUBLE_EQ(stats.max_gap_s, 0.26);
  EXPECT_DOUBLE_EQ(stats.Silence(start + 500ms), 0.2);
}

TEST(CaptureStats, RejectsStaleFramesWithoutMovingBaseline) {
  CaptureStats stats;
  const CaptureStats::Time start{};
  EXPECT_EQ(stats.Fps(), 0);
  stats.Add({3, 2, 5}, 12, start);
  stats.Add({3, 2, 5}, 12, start);
  stats.Add({3, 2, 4}, 12, start);
  stats.Add({4, 2, 6}, 12, start);
  stats.Add({3, 1, 6}, 12, start);
  stats.Add({3, 2, 6}, 12, start - 1ms);
  stats.Add({3, 2, 6}, 12, start + 1s);
  EXPECT_EQ(stats.invalid, 5u);
  EXPECT_EQ(stats.missing, 0u);
  EXPECT_EQ(stats.frames, 2u);
  EXPECT_DOUBLE_EQ(stats.Fps(), 1);
}
}  // namespace
}  // namespace uniice::vision::camera::test
