#include "univision/detection/detector.h"

#include <stdexcept>
#include <utility>

#include <gtest/gtest.h>

namespace uniice::vision::detection {
namespace {

// 非 YOLOv8 网格的替身，验证通用检测流程不假定固定输出形状。
class TestEngine final : public inference::Engine {
 public:
  inference::Shape InputShape() const override { return {1, 3, 4, 6}; }
  inference::Shape OutputShape() const override { return {1, 2}; }
  std::vector<float> Run(const std::vector<float>& input) override {
    ++calls;
    EXPECT_EQ(input.size(), 72u);
    return {input.front(), input.back()};
  }
  int calls = 0;
};

class TestProcessor final : public image::ITensorProcessor {
 public:
  image::Letterbox Prepare(const core::ImageFrame&, int width, int height,
                           const image::TensorOptions& options) const override {
    EXPECT_EQ(width, 6);
    EXPECT_EQ(height, 4);
    EXPECT_EQ(options.fill, 114);
    EXPECT_FLOAT_EQ(options.scale, 1.f / 255);
    EXPECT_TRUE(options.channels_first);
    return {left, 0, 4, 4, std::vector<float>(elements, .75f)};
  }
  int left = 1;
  std::size_t elements = 72;
};

class TestDecoder final : public IYoloDecoder {
 public:
  void Configure(int width, int height, const inference::Shape& output,
                 float score, float iou) override {
    EXPECT_EQ(width, 6);
    EXPECT_EQ(height, 4);
    EXPECT_EQ(output, (inference::Shape{1, 2}));
    EXPECT_FLOAT_EQ(score, .3f);
    EXPECT_FLOAT_EQ(iou, .6f);
  }

  std::vector<core::Detection> Decode(const core::ImageFrame& frame,
                                      const image::Letterbox& input,
                                      const std::vector<float>& data) const override {
    EXPECT_EQ(frame.key.sequence, 9u);
    EXPECT_EQ(input.left, 1);
    EXPECT_EQ(data, (std::vector<float>{.75f, .75f}));
    return {{0, 0, 2, 2, data.at(0), 7}};
  }
};

TEST(DetectorComponents, DelegatesModelLayoutAndChecksProcessorBeforeRunning) {
  auto processor = std::make_shared<TestProcessor>();
  auto engine = std::make_unique<TestEngine>();
  auto* probe = engine.get();
  std::unique_ptr<IDetector> detector = std::make_unique<Detector>(
      std::move(engine), processor, std::make_unique<TestDecoder>(), .3f, .6f);
  core::ImageFrame frame;
  frame.key.sequence = 9;
  std::vector<core::Detection> boxes;
  ASSERT_TRUE(detector->Detect(frame, &boxes).ok());
  ASSERT_EQ(boxes.size(), 1u);
  EXPECT_EQ(boxes[0].class_id, 7);
  processor->left = 3;
  EXPECT_FALSE(detector->Detect(frame, &boxes).ok());
  EXPECT_TRUE(boxes.empty());
  processor->left = 1;
  processor->elements = 71;
  EXPECT_FALSE(detector->Detect(frame, &boxes).ok());
  EXPECT_EQ(probe->calls, 1);
}

TEST(DetectorComponents, RejectsMissingComponentsAndIncompatibleHeads) {
  auto processor = std::make_shared<TestProcessor>();
  EXPECT_THROW(Detector(nullptr, processor, MakeYoloV8Decoder()), std::invalid_argument);
  EXPECT_THROW(Detector(std::make_unique<TestEngine>(), nullptr, MakeYoloV8Decoder()),
               std::invalid_argument);
  EXPECT_THROW(Detector(std::make_unique<TestEngine>(), processor, nullptr),
               std::invalid_argument);
  EXPECT_THROW(Detector(std::make_unique<TestEngine>(), processor, MakeYoloV8Decoder()),
               std::invalid_argument);
}

}  // namespace
}  // namespace uniice::vision::detection
