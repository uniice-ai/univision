#include "univision/pipeline/render.h"

#include <gtest/gtest.h>

#include "univision/common/concurrency/bounded_queue.h"
#include "univision/pipeline/stream.h"

namespace uniice::vision::pipeline {
namespace {

TEST(Render, PaddedRowsAndImmutableInput) {
  core::ImageFrame frame;
  frame.width = frame.height = 32;
  frame.format = core::PixelFormat::kRgb8;
  auto storage = std::make_shared<core::Buffer>(3201);
  storage->data()[1] = 255;
  frame.buffer = storage;
  frame.planes = {{1, 100, 3200}};
  analytics::Track track{42, {4, 4, 20, 20, 0.9f, 0},
                         analytics::State::kActive, {}, 0};
  auto image = Render(frame, {track});
  EXPECT_EQ(image.at<cv::Vec3b>(0, 0)[2], 255);
  EXPECT_GT(image.at<cv::Vec3b>(4, 4)[1], 0);
  track.state = analytics::State::kLost;
  EXPECT_EQ(Render(frame, {track}).at<cv::Vec3b>(4, 4)[1], 0);
  EXPECT_EQ(storage->data()[1 + 4 * 100 + 4 * 3 + 1], 0);
  analytics::Engine engine("regions: {gate: [[4,4],[20,4],[20,20]]}\nevents: []");
  EXPECT_GT(Render(frame, {}, engine.regions()).at<cv::Vec3b>(4, 4)[0], 0);
  frame.planes[0].size = 3195;
  EXPECT_THROW(Render(frame, {}), std::invalid_argument);
}

TEST(Stream, RejectsUntrustedPipelineFragments) {
  EXPECT_THROW(Stream("rtsp://localhost/test", 320, 240, 15, "x264enc ! filesink"),
               std::invalid_argument);
}

TEST(CaptureQueue, TimeoutDoesNotStopFutureFrames) {
  core::BoundedQueue<int> queue(1);
  using namespace std::chrono_literals;
  EXPECT_FALSE(queue.WaitPopFor(1ms));
  EXPECT_EQ(queue.Push(1), core::PushResult::kAccepted);
  EXPECT_EQ(queue.Push(2), core::PushResult::kDroppedOldest);
  queue.Stop();
  EXPECT_EQ(queue.WaitPopFor(1ms), 2);
  EXPECT_FALSE(queue.WaitPopFor(1ms));
}

}  // namespace
}  // namespace uniice::vision::pipeline
