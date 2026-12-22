#include "univision/inference/engine.h"

#include <stdexcept>

namespace uniice::vision::inference {

std::size_t Elements(const Shape& shape) {
  constexpr std::size_t kMaxElements = 64 * 1024 * 1024;
  std::size_t total = 1;
  for (auto dim : shape) {
    // 先检查乘法上界，避免不可信模型的维度乘积溢出。
    if (dim <= 0 || static_cast<std::uint64_t>(dim) > kMaxElements / total) {
      throw std::invalid_argument("invalid or oversized static tensor");
    }
    total *= dim;
  }
  return total;
}

std::unique_ptr<Engine> LoadEngine(const std::string& backend,
                                   const std::string& model) {
  // 按编译选项分派，保持所有 SDK 关闭时也能构建和注入测试引擎。
#ifdef UV_ONNX
  if (backend == "onnx") return LoadOnnx(model);
#endif
#ifdef UV_TENSORRT
  if (backend == "tensorrt") return LoadTensorRt(model);
#endif
#ifdef UV_RKNN
  if (backend == "rknn") return LoadRknn(model);
#endif
  (void)backend;
  (void)model;
  return nullptr;
}

}  // namespace uniice::vision::inference
