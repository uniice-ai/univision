#include "univision/inference/detector.h"

#include <limits>
#include <utility>

#include <gtest/gtest.h>

namespace uniice::vision::inference {
namespace {

class FixtureEngine final : public Engine {
 public:
  Shape InputShape() const override { return {1, 3, 4, 4}; }
  Shape OutputShape() const override { return shape; }
  std::vector<float> Run(const std::vector<float>& input) override {
    EXPECT_EQ(input.size(), 48u);
    EXPECT_FLOAT_EQ(input.at(0), 114.f / 255);
    EXPECT_FLOAT_EQ(input.at(4), 1);
    EXPECT_FLOAT_EQ(input.at(20), 0);
    EXPECT_FLOAT_EQ(input.at(36), 0);
    return output;
  }
  Shape shape{1, 6, 4};
  // 两个同类重叠框，一个异类重叠框，一个只在填充区的框。
  std::vector<float> output{2, 2, 2, 2, 2, 2, 2, 0,
                            4, 4, 4, 1, 2, 2, 2, 1,
                            .8f, .9f, 0, 1, 0, 0, .7f, 0};
};

core::ImageFrame FixtureFrame() {
  core::ImageFrame frame;
  frame.width = 2;
  frame.height = 1;
  frame.format = core::PixelFormat::kBgr8;
  auto buffer = std::make_shared<core::Buffer>(9);
  buffer->data()[3] = buffer->data()[6] = 255;
  frame.buffer = buffer;
  frame.planes.push_back({1, 8, 8});
  return frame;
}

TEST(Detector, LetterboxAndClassAwareNms) {
  Detector detector;
  ASSERT_TRUE(detector.Configure(std::make_unique<FixtureEngine>(), .5f, .4f).ok());
  std::vector<core::Detection> boxes;
  ASSERT_TRUE(detector.Detect(FixtureFrame(), &boxes).ok());
  ASSERT_EQ(boxes.size(), 2u);
  EXPECT_EQ(boxes[0].class_id, 0);
  EXPECT_EQ(boxes[1].class_id, 1);
  EXPECT_FLOAT_EQ(boxes[0].score, .9f);
  EXPECT_FLOAT_EQ(boxes[0].x, 0);
  EXPECT_FLOAT_EQ(boxes[0].y, 0);
  EXPECT_FLOAT_EQ(boxes[0].width, 2);
  EXPECT_FLOAT_EQ(boxes[0].height, 1);
}

TEST(Detector, RejectsInvalidMetadata) {
  Detector detector;
  EXPECT_FALSE(detector.Load("invalid", "model").ok());
  EXPECT_FALSE(detector.Load("onnx", "absent.onnx").ok());
  for (const Shape& shape : std::vector<Shape>{{1, -1, 4}, {1, 4, 6}, {1}, {}}) {
    auto engine = std::make_unique<FixtureEngine>();
    engine->shape = shape;
    EXPECT_FALSE(detector.Configure(std::move(engine), 0, 0).ok());
  }
  EXPECT_FALSE(detector.Configure(std::make_unique<FixtureEngine>(),
                                 std::numeric_limits<float>::quiet_NaN(), 0).ok());
}

TEST(Detector, RejectsTruncatedInputAndOutputWithoutStaleResults) {
  Detector detector;
  auto engine = std::make_unique<FixtureEngine>();
  engine->output.pop_back();
  ASSERT_TRUE(detector.Configure(std::move(engine), 0, 0).ok());
  auto frame = FixtureFrame();
  std::vector<core::Detection> boxes(1);
  EXPECT_FALSE(detector.Detect(frame, &boxes).ok());
  EXPECT_TRUE(boxes.empty());
  frame.planes[0].size = 5;
  EXPECT_FALSE(detector.Detect(frame, &boxes).ok());
  EXPECT_FALSE(detector.Detect(frame, nullptr).ok());
}

}  // namespace
}  // namespace uniice::vision::inference
