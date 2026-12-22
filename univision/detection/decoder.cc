#include "univision/detection/decoder.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace uniice::vision::detection {
namespace {
using core::Detection;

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

class YoloV8Decoder final : public IYoloDecoder {
 public:
  void Configure(int width, int height, const inference::Shape& output,
                 float score, float iou) override {
    // 三层检测头每个网格输出一个候选。拒绝将 [1,300,6] 误读为 296 类。
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        width % 32 || height % 32) {
      throw std::invalid_argument("expected H and W divisible by 32 and <= 16384");
    }
    const int candidates = (height / 32) * (width / 32) * (16 + 4 + 1);
    if (output.size() != 3 || output[0] != 1 || output[1] <= 4 ||
        output[1] > 4096 || output[2] != candidates) {
      throw std::invalid_argument("expected YOLOv8 [1,4+C,N] with strides 8/16/32");
    }
    classes_ = output[1] - 4;
    anchors_ = candidates;
    score_ = score;
    iou_ = iou;
  }

  std::vector<Detection> Decode(const core::ImageFrame& frame,
                                const image::Letterbox& input,
                                const std::vector<float>& data) const override {
    // 1. 校验输出长度，再按类别通道访问候选。
    if (!anchors_ || data.size() != static_cast<std::size_t>(classes_ + 4) * anchors_) {
      throw std::invalid_argument("unexpected output size");
    }
    // 2. 从中心坐标恢复原图边界。填充区内的框裁剪后丢弃。
    const auto x = [&](float v) {
      return std::clamp((v - input.left) / input.width, 0.f, 1.f) * frame.width;
    };
    const auto y = [&](float v) {
      return std::clamp((v - input.top) / input.height, 0.f, 1.f) * frame.height;
    };
    std::vector<Detection> boxes;
    for (int i = 0; i < anchors_; ++i) {
      const auto at = [&](int channel) {
        return data[static_cast<std::size_t>(channel) * anchors_ + i];
      };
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
    // 3. 按类别抑制高度重叠的框。
    Suppress(&boxes, iou_);
    return boxes;
  }

 private:
  int classes_ = 0;
  int anchors_ = 0;
  float score_ = 0;
  float iou_ = 0;
};

}  // namespace

std::unique_ptr<IYoloDecoder> MakeYoloV8Decoder() {
  return std::make_unique<YoloV8Decoder>();
}

}  // namespace uniice::vision::detection
