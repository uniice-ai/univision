#include "frame_sync.h"

#include <gtest/gtest.h>

namespace uniice::vision::ros {
namespace {

using namespace std::chrono_literals;
const FrameSync::Time kStart{};

Frame::SharedPtr ImageFor(uint64_t sequence, uint32_t camera = 0,
                          uint64_t session = 1) {
  auto frame = std::make_shared<Frame>();
  frame->key.camera_id = camera;
  frame->key.session_id = session;
  frame->key.sequence = sequence;
  frame->key.timestamp_ns = sequence * 10000000;
  frame->key.clock_domain = 3;
  frame->image.width = 640;
  frame->image.height = 480;
  frame->image.header.frame_id = "optical";
  frame->image.header.stamp.nanosec = frame->key.timestamp_ns;
  return frame;
}

Boxes::SharedPtr ResultFor(const Frame::SharedPtr& frame) {
  auto result = std::make_shared<Boxes>();
  result->key = frame->key;
  result->boxes.header = frame->image.header;
  result->image_width = frame->image.width;
  result->image_height = frame->image.height;
  return result;
}

TEST(FrameSync, SameSequenceIndependentCamerasAndSessions) {
  FrameSync sync("exact", 2, 100, 0);
  auto left = ImageFor(5, 0);
  auto right = ImageFor(5, 1);
  EXPECT_FALSE(sync.ResultArrived(ResultFor(left), kStart).frame);
  EXPECT_FALSE(sync.ImageArrived(right, kStart).frame);
  EXPECT_EQ(sync.ImageArrived(left, kStart).frame, left);
  EXPECT_EQ(sync.ResultArrived(ResultFor(right), kStart).frame, right);
  EXPECT_FALSE(sync.ImageArrived(ImageFor(6), kStart).frame);
  auto restarted = ImageFor(0, 0, 2);
  sync.ResultArrived(ResultFor(restarted), kStart);
  EXPECT_EQ(sync.counters().session_flush, 1u);
  EXPECT_FALSE(sync.ResultArrived(ResultFor(ImageFor(6)), kStart).frame);
  EXPECT_EQ(sync.ImageArrived(restarted, kStart).frame, restarted);
  EXPECT_EQ(sync.counters().exact, 3u);
  EXPECT_EQ(sync.pending(), 0u);
}

TEST(FrameSync, RejectsHeaderClockAndTimestampMismatch) {
  FrameSync sync("exact", 4, 100, 0);
  auto frame = ImageFor(3);
  sync.ImageArrived(frame, kStart);
  auto wrong = ResultFor(frame);
  wrong->boxes.header.frame_id = "other";
  EXPECT_FALSE(sync.ResultArrived(wrong, kStart).frame);
  wrong = ResultFor(frame);
  wrong->key.clock_domain = 2;
  EXPECT_FALSE(sync.ResultArrived(wrong, kStart).frame);
  wrong = ResultFor(frame);
  ++wrong->key.timestamp_ns;
  EXPECT_FALSE(sync.ResultArrived(wrong, kStart).frame);
  EXPECT_EQ(sync.ResultArrived(ResultFor(frame), kStart).frame, frame);
  EXPECT_FALSE(sync.ImageArrived(frame, kStart).frame);
  EXPECT_EQ(sync.pending(), 0u);
}

TEST(FrameSync, CapacityAndExpirationIncludeBothSides) {
  FrameSync sync("exact", 2, 100, 0);
  for (int i = 1; i <= 20; ++i) {
    sync.ImageArrived(ImageFor(i), kStart);
    sync.ResultArrived(ResultFor(ImageFor(i, 1)), kStart);
    ASSERT_LE(sync.pending(), 4u);
  }
  EXPECT_EQ(sync.counters().evicted_frames, 18u);
  EXPECT_EQ(sync.counters().evicted_results, 18u);
  sync.Expire(kStart + 99ms);
  EXPECT_EQ(sync.pending(), 4u);
  EXPECT_FALSE(sync.ResultArrived(ResultFor(ImageFor(20)), kStart + 100ms).frame);
  sync.Expire(kStart + 200ms);
  EXPECT_EQ(sync.counters().expired_frames, 2u);
  EXPECT_EQ(sync.counters().expired_results, 3u);
  EXPECT_EQ(sync.pending(), 0u);
}

TEST(FrameSync, DropNeverBuffersAnUnmatchedResult) {
  FrameSync sync("drop", 2, 100, 0);
  auto frame = ImageFor(2);
  sync.ResultArrived(ResultFor(frame), kStart);
  EXPECT_EQ(sync.pending(), 0u);
  EXPECT_EQ(sync.counters().unmatched, 1u);
  EXPECT_FALSE(sync.ImageArrived(frame, kStart).frame);
  EXPECT_EQ(sync.ResultArrived(ResultFor(frame), kStart).frame, frame);
}

TEST(FrameSync, LatestRequiresExplicitTimeBoundAndCompatibleGeometry) {
  EXPECT_THROW(FrameSync("latest", 2, 100, 0), std::invalid_argument);
  FrameSync sync("latest", 4, 100, 20);
  auto frame = ImageFor(5);
  sync.ImageArrived(frame, kStart);
  auto older = ResultFor(ImageFor(2));
  EXPECT_FALSE(sync.ResultArrived(older, kStart).frame);
  auto different_size = ResultFor(ImageFor(3));
  different_size->image_width = 320;
  EXPECT_FALSE(sync.ResultArrived(different_size, kStart).frame);
  auto boundary = ResultFor(ImageFor(3));
  EXPECT_EQ(sync.ResultArrived(boundary, kStart).frame, frame);
  EXPECT_EQ(sync.counters().preview, 1u);
  EXPECT_EQ(sync.counters().unmatched, 2u);
}

TEST(FrameSync, LatestPrefersNewestCompatibleFrameButNeverCrossesClockDomains) {
  FrameSync sync("latest", 8, 100, 30);
  auto newest = ImageFor(4);
  sync.ImageArrived(ImageFor(2), kStart);
  sync.ImageArrived(newest, kStart);
  sync.ImageArrived(ImageFor(3), kStart);
  auto wrong = ResultFor(ImageFor(1));
  wrong->key.clock_domain = 1;
  EXPECT_FALSE(sync.ResultArrived(wrong, kStart).frame);
  EXPECT_EQ(sync.ResultArrived(ResultFor(ImageFor(2)), kStart).frame, newest);
  EXPECT_EQ(sync.pending(), 0u);
  EXPECT_EQ(sync.counters().preview, 1u);
}

TEST(FrameSync, DuplicateDoesNotExtendDeadlineOrReplaceCamera) {
  FrameSync sync("exact", 1, 100, 0);
  for (uint32_t camera = 0; camera < 9; ++camera) {
    sync.ImageArrived(ImageFor(0, camera), kStart);
  }
  EXPECT_EQ(sync.pending(), 8u);
  EXPECT_EQ(sync.counters().camera_limit, 1u);
  sync.ImageArrived(ImageFor(0), kStart + 90ms);
  sync.Expire(kStart + 100ms);
  EXPECT_EQ(sync.pending(), 0u);
  EXPECT_EQ(sync.counters().expired_frames, 8u);
}

}  // namespace
}  // namespace uniice::vision::ros
