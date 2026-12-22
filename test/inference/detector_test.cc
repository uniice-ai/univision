#include "univision/inference/detector.h"

#include <limits>
#include <utility>

#include <gtest/gtest.h>

namespace uniice::vision::inference {
namespace {

class FixtureEngine final : public Engine {
 public:
  FixtureEngine() : output(6 * 21) {
    // 32×32 输入有 21 个候选。前四个用于同类抑制、跨类重叠和填充区裁剪。
    const float channels[6][4] = {
        {16, 16, 16, 16}, {16, 16, 16, 0}, {32, 32, 32, 8},
        {16, 16, 16, 8}, {.8f, .9f, 0, 1}, {0, 0, .7f, 0}};
    for (int c = 0; c < 6; ++c) {
      for (int i = 0; i < 4; ++i) output[c * 21 + i] = channels[c][i];
    }
  }
  Shape InputShape() const override { return input_shape; }
  Shape OutputShape() const override { return shape; }
  std::vector<float> Run(const std::vector<float>& input) override {
    EXPECT_EQ(input.size(), 3072u);
    EXPECT_FLOAT_EQ(input.at(0), 114.f / 255);
    EXPECT_FLOAT_EQ(input.at(256), 1);
    EXPECT_FLOAT_EQ(input.at(1280), 0);
    EXPECT_FLOAT_EQ(input.at(2304), 0);
    return output;
  }
  Shape input_shape{1, 3, 32, 32};
  Shape shape{1, 6, 21};
  std::vector<float> output;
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

TEST(Detector, ValidatesGridBeforeReplacingEngine) {
  Detector detector;
  ASSERT_TRUE(detector.Configure(std::make_unique<FixtureEngine>(), .5f, .4f).ok());
  for (const Shape& shape : std::vector<Shape>{{1, 300, 6}, {1, 21, 6}, {1, 6, 20}}) {
    auto invalid = std::make_unique<FixtureEngine>();
    invalid->shape = shape;
    EXPECT_FALSE(detector.Configure(std::move(invalid), .5f, .4f).ok());
  }
  auto invalid = std::make_unique<FixtureEngine>();
  invalid->input_shape = {1, 3, 33, 32};
  EXPECT_FALSE(detector.Configure(std::move(invalid), .5f, .4f).ok());
  std::vector<core::Detection> boxes;
  ASSERT_TRUE(detector.Detect(FixtureFrame(), &boxes).ok());
  EXPECT_EQ(boxes.size(), 2u);

  auto rectangular = std::make_unique<FixtureEngine>();
  rectangular->input_shape = {1, 3, 384, 640};
  rectangular->shape = {1, 5, 5040};
  EXPECT_TRUE(detector.Configure(std::move(rectangular), .5f, .4f).ok());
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
