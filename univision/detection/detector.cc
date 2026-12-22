#include "univision/detection/detector.h"

#include <stdexcept>
#include <utility>

namespace uniice::vision::detection {
using core::ErrorCode;

Detector::Detector(std::unique_ptr<inference::Engine> engine,
                   std::shared_ptr<const image::ITensorProcessor> processor,
                   std::unique_ptr<IYoloDecoder> decoder, float score, float iou)
    : engine_(std::move(engine)), processor_(std::move(processor)),
      decoder_(std::move(decoder)) {
  // 1. 校验共用约束，具体检测头的输出形状由解码器负责。
  if (!engine_ || !processor_ || !decoder_ ||
      !(score >= 0 && score <= 1 && iou >= 0 && iou <= 1)) {
    throw std::invalid_argument("invalid detector components or thresholds");
  }
  const auto input = engine_->InputShape();
  const auto output = engine_->OutputShape();
  inference::Elements(input);
  output_elements_ = inference::Elements(output);
  if (input.size() != 4 || input[0] != 1 || input[1] != 3 ||
      input[2] > 16384 || input[3] > 16384 || output.empty()) {
    throw std::invalid_argument("expected [1,3,H,W] and nonempty output");
  }
  // 2. 完成模型与解码器的匹配后才允许推理。
  height_ = input[2];
  width_ = input[3];
  decoder_->Configure(width_, height_, output, score, iou);
}

core::Status Detector::Load(const std::string& backend, const std::string& model,
                            float score, float iou, const std::string& preprocess) {
  if (model.empty()) return {ErrorCode::kInvalidConfig, "empty model path"};
  try {
    auto processor = image::MakeTensorProcessor(preprocess);
    auto engine = inference::LoadEngine(backend, model);
    if (!engine) {
      return {ErrorCode::kInvalidConfig, "unavailable backend: " + backend};
    }
    *this = Detector(std::move(engine), std::move(processor), MakeYoloV8Decoder(),
                     score, iou);
    return {};
  } catch (const std::invalid_argument& e) {
    return {ErrorCode::kInvalidConfig, e.what()};
  } catch (const std::exception& e) {
    return {ErrorCode::kIoError, e.what()};
  }
}

core::Status Detector::Configure(std::unique_ptr<inference::Engine> engine,
                                 float score, float iou) {
  try {
    *this = Detector(std::move(engine), image::MakeTensorProcessor("auto"),
                     MakeYoloV8Decoder(), score, iou);
    return {};
  } catch (const std::exception& e) {
    return {ErrorCode::kInvalidConfig, e.what()};
  }
}

core::Status Detector::Detect(const core::ImageFrame& frame,
                              std::vector<core::Detection>* result) {
  if (!result) return {ErrorCode::kInvalidConfig, "null result"};
  result->clear();
  if (!engine_) return {ErrorCode::kInvalidConfig, "model not loaded"};
  try {
    // 1. YOLO 使用填充值 114、RGB 平面排列及 [0,1] 归一化。
    constexpr image::TensorOptions options{114, 1.f / 255, true};
    const auto input = processor_->Prepare(frame, width_, height_, options);
    if (input.rgb.size() != 3ULL * width_ * height_ ||
        input.left < 0 || input.top < 0 || input.width <= 0 || input.height <= 0 ||
        input.width > width_ - input.left || input.height > height_ - input.top) {
      return {ErrorCode::kIoError, "invalid preprocessor result"};
    }
    // 2. 推理引擎不得改变约定的静态输出长度。
    const auto data = engine_->Run(input.rgb);
    if (data.size() != output_elements_) {
      return {ErrorCode::kIoError, "unexpected output size"};
    }
    // 3. 解码成功后一次性交付原图坐标下的结果。
    *result = decoder_->Decode(frame, input, data);
    return {};
  } catch (const std::exception& e) {
    return {ErrorCode::kIoError, e.what()};
  }
}

}  // namespace uniice::vision::detection
