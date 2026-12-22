#pragma once

#include <memory>
#include <string>
#include <vector>

#include "univision/common/error/status.h"
#include "univision/detection/decoder.h"

namespace uniice::vision::detection {

class IDetector {
 public:
  virtual ~IDetector() = default;
  virtual core::Status Detect(const core::ImageFrame& frame,
                              std::vector<core::Detection>* result) = 0;
};

// 单线程使用。默认构造后调用 Load 或 Configure，重新加载失败时保留原模型。
class Detector final : public IDetector {
 public:
  Detector() = default;
  // 自定义组件在构造时完成校验，失败时抛出 std::invalid_argument。
  Detector(std::unique_ptr<inference::Engine> engine,
           std::shared_ptr<const image::ITensorProcessor> processor,
           std::unique_ptr<IYoloDecoder> decoder,
           float score = 0.25f, float iou = 0.45f);

  core::Status Load(const std::string& backend, const std::string& model,
                    float score = 0.25f, float iou = 0.45f,
                    const std::string& preprocess = "auto");
  core::Status Configure(std::unique_ptr<inference::Engine> engine,
                         float score, float iou);
  core::Status Detect(const core::ImageFrame& frame,
                      std::vector<core::Detection>* result) override;

 private:
  std::unique_ptr<inference::Engine> engine_;
  std::shared_ptr<const image::ITensorProcessor> processor_;
  std::unique_ptr<IYoloDecoder> decoder_;
  int width_ = 0;
  int height_ = 0;
  std::size_t output_elements_ = 0;
};

}  // namespace uniice::vision::detection
