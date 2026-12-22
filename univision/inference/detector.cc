#include "univision/inference/detector.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

#include "univision/inference/image.h"

namespace uniice::vision::inference {
namespace {
using core::Detection;
using core::ErrorCode;

float Overlap(const Detection& a, const Detection& b) {
  const float w = std::min(a.x + a.width, b.x + b.width) - std::max(a.x, b.x);
  const float h = std::min(a.y + a.height, b.y + b.height) - std::max(a.y, b.y);
  if (w <= 0 || h <= 0) return 0;
  return w * h / (a.width * a.height + b.width * b.height - w * h);
}

// 类别内抑制。相同分数按原始候选顺序处理，保证离线回放可复现。
void Suppress(std::vector<Detection>* boxes, float threshold) {
  std::stable_sort(boxes->begin(), boxes->end(),
                   [](const auto& a, const auto& b) { return a.score > b.score; });
  auto end = boxes->begin();
  for (const auto& box : *boxes) {
    const bool duplicate = std::any_of(boxes->begin(), end, [&](const auto& kept) {
      return kept.class_id == box.class_id && Overlap(kept, box) > threshold;
    });
    if (!duplicate) *end++ = box;
  }
  boxes->erase(end, boxes->end());
}
}  // namespace

std::size_t Elements(const Shape& shape) {
  constexpr std::size_t kMaxElements = 64 * 1024 * 1024;
  std::size_t total = 1;
  for (auto dim : shape) {
    if (dim <= 0 || static_cast<std::uint64_t>(dim) > kMaxElements / total) {
      throw std::invalid_argument("invalid or oversized static tensor");
    }
    total *= dim;
  }
  return total;
}

core::Status Detector::Load(const std::string& backend, const std::string& model,
                            float score, float iou) {
  if (model.empty()) return {ErrorCode::kInvalidConfig, "empty model path"};
  try {
#ifdef UV_ONNX
    if (backend == "onnx") return Configure(LoadOnnx(model), score, iou);
#endif
#ifdef UV_TENSORRT
    if (backend == "tensorrt") return Configure(LoadTensorRt(model), score, iou);
#endif
#ifdef UV_RKNN
    if (backend == "rknn") return Configure(LoadRknn(model), score, iou);
#endif
    (void)score;
    (void)iou;
    return {ErrorCode::kInvalidConfig, "unavailable backend: " + backend};
  } catch (const std::exception& e) {
    return {ErrorCode::kIoError, e.what()};
  }
}

core::Status Detector::Configure(std::unique_ptr<Engine> engine, float score,
                                 float iou) {
  try {
    if (!engine || !(score >= 0 && score <= 1 && iou >= 0 && iou <= 1)) {
      return {ErrorCode::kInvalidConfig, "invalid engine or thresholds"};
    }
    const auto in = engine->InputShape();
    const auto out = engine->OutputShape();
    Elements(in);
    Elements(out);
    if (in.size() != 4 || in[0] != 1 || in[1] != 3 || out.size() != 3 ||
        out[0] != 1 || out[1] <= 4 || out[1] > 4096) {
      return {ErrorCode::kInvalidConfig, "expected [1,3,H,W] and [1,4+C,N]"};
    }
    width_ = in[3];
    height_ = in[2];
    classes_ = out[1] - 4;
    anchors_ = out[2];
    score_ = score;
    iou_ = iou;
    engine_ = std::move(engine);
    return {};
  } catch (const std::exception& e) {
    return {ErrorCode::kInvalidConfig, e.what()};
  }
}

core::Status Detector::Detect(const core::ImageFrame& frame,
                              std::vector<Detection>* result) {
  if (!result) return {ErrorCode::kInvalidConfig, "null result"};
  result->clear();
  if (!engine_) return {ErrorCode::kInvalidConfig, "model not loaded"};
  try {
    // 1. 等比填充并执行同步推理，先校验输出再访问各通道。
    const auto image = Prepare(frame, width_, height_);
    const auto data = engine_->Run(image.rgb);
    if (data.size() != static_cast<std::size_t>(classes_ + 4) * anchors_) {
      return {ErrorCode::kIoError, "unexpected output size"};
    }
    // 2. 从中心坐标恢复原图边界。填充区内的框裁剪后丢弃。
    const auto x = [&](float v) {
      return std::clamp((v - image.left) / image.width, 0.f, 1.f) * frame.width;
    };
    const auto y = [&](float v) {
      return std::clamp((v - image.top) / image.height, 0.f, 1.f) * frame.height;
    };
    std::vector<Detection> boxes;
    for (int i = 0; i < anchors_; ++i) {
      const auto at = [&](int channel) { return data[channel * anchors_ + i]; };
      int label = -1;
      float best = -1;
      for (int c = 0; c < classes_; ++c) {
        const float prob = at(4 + c);
        if (prob >= score_ && prob <= 1 && prob > best) {
          label = c;
          best = prob;
        }
      }
      if (label < 0 || !std::isfinite(at(0)) || !std::isfinite(at(1)) ||
          !std::isfinite(at(2)) || !std::isfinite(at(3))) continue;
      const float left = x(at(0) - at(2) / 2);
      const float top = y(at(1) - at(3) / 2);
      const float w = x(at(0) + at(2) / 2) - left;
      const float h = y(at(1) + at(3) / 2) - top;
      if (w > 0 && h > 0) boxes.push_back({left, top, w, h, best, label});
    }
    // 3. 一次性提交筛选后的结果，异常时调用方不会读到部分结果。
    Suppress(&boxes, iou_);
    *result = std::move(boxes);
    return {};
  } catch (const std::exception& e) {
    return {ErrorCode::kIoError, e.what()};
  }
}

}  // namespace uniice::vision::inference
