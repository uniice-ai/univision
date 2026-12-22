#pragma once

#include <memory>
#include <vector>

#include "univision/common/types/detection.h"
#include "univision/image/image.h"
#include "univision/inference/engine.h"

namespace uniice::vision::detection {

// 每个检测器独占解码器。Configure 校验模型布局，失败时抛出 invalid_argument。
class IYoloDecoder {
 public:
  virtual ~IYoloDecoder() = default;
  virtual void Configure(int width, int height, const inference::Shape& output,
                         float score, float iou) = 0;
  virtual std::vector<core::Detection> Decode(
      const core::ImageFrame& frame, const image::Letterbox& input,
      const std::vector<float>& data) const = 0;
};

// YOLOv8n/s 的 P3、P4、P5 检测头，静态 FP32 [1,4+C,N]，不含 NMS。
std::unique_ptr<IYoloDecoder> MakeYoloV8Decoder();

}  // namespace uniice::vision::detection
