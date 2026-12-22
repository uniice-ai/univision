#pragma once

#include <memory>
#include <string>
#include <vector>

#include "univision/common/error/status.h"
#include "univision/common/types/detection.h"
#include "univision/common/types/image_frame.h"
#include "univision/inference/engine.h"

namespace uniice::vision::detection {

// YOLOv8 非端到端导出模型。输入 RGB NCHW，输出 [1,4+C,N]。
// 单线程使用，加载失败时保留上一次成功加载的模型。
class Detector {
 public:
  core::Status Load(const std::string& backend, const std::string& model,
                    float score = 0.25f, float iou = 0.45f);
  core::Status Configure(std::unique_ptr<inference::Engine> engine,
                         float score, float iou);
  core::Status Detect(const core::ImageFrame& frame,
                      std::vector<core::Detection>* result);

 private:
  std::unique_ptr<inference::Engine> engine_;
  int width_ = 0;
  int height_ = 0;
  int classes_ = 0;
  int anchors_ = 0;
  float score_ = 0;
  float iou_ = 0;
};

}  // namespace uniice::vision::detection
