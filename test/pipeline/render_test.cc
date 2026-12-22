#include "univision/pipeline/render.h"
#include "univision/analytics/analytics.h"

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

TEST(Render, IndependentLayersAndLineGeometry) {
  core::ImageFrame frame;
  frame.width = 240;
  frame.height = 100;
  frame.format = core::PixelFormat::kBgr8;
  frame.buffer = std::make_shared<core::Buffer>(72000);
  frame.planes = {{0, 720, 72000}};
  analytics::Engine engine(R"(
events:
  - id: 1
    name: crossed
    conditions:
      operator: AND
      rules: [{type: line_crossing, line: [[0,90],[120,90]]}]
)");
  RenderOptions options;
  Overlay overlay{30, 10, {{frame.key, 1, 8, "crossed"}}};
  options.enabled = false;
  EXPECT_EQ(cv::norm(Render(frame, {}, engine.regions(), options, overlay)), 0);
  options.enabled = true;
  options.fps = options.latency = true;
  auto image = Render(frame, {}, engine.regions(), options, overlay);
  EXPECT_GT(image.at<cv::Vec3b>(90, 60)[0], 0);
  for (int row = 0; row < 3; ++row) {
    EXPECT_GT(cv::norm(image.rowRange(19 * row, 19 * (row + 1))), 0);
  }
  options.line_width = 0;
  EXPECT_THROW(Render(frame, {}, {}, options), std::invalid_argument);
}

}  // namespace
}  // namespace uniice::vision::pipeline
