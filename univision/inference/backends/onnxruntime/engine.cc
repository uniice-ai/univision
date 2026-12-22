#include "univision/inference/engine.h"

#include <stdexcept>

#include <onnxruntime_cxx_api.h>

namespace uniice::vision::inference {
namespace {
class OnnxEngine final : public Engine {
 public:
  explicit OnnxEngine(const std::string& path)
      : session_(env_, path.c_str(), Ort::SessionOptions{}) {
    if (session_.GetInputCount() != 1 || session_.GetOutputCount() != 1) {
      throw std::invalid_argument("expected one ONNX input and one output");
    }
    Ort::AllocatorWithDefaultOptions allocator;
    input_ = session_.GetInputNameAllocated(0, allocator).get();
    output_ = session_.GetOutputNameAllocated(0, allocator).get();
    in_ = Read(session_.GetInputTypeInfo(0));
    out_ = Read(session_.GetOutputTypeInfo(0));
  }

  Shape InputShape() const override { return in_; }
  Shape OutputShape() const override { return out_; }

  std::vector<float> Run(const std::vector<float>& input) override {
    if (input.size() != Elements(in_)) throw std::invalid_argument("input size");
    // 直接绑定调用方输入和本次输出，同步 Run 返回前两者一直有效。
    auto cpu = Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
    auto src = Ort::Value::CreateTensor<float>(cpu, const_cast<float*>(input.data()),
                                              input.size(), in_.data(), in_.size());
    std::vector<float> result(Elements(out_));
    auto dst = Ort::Value::CreateTensor<float>(cpu, result.data(), result.size(),
                                              out_.data(), out_.size());
    const char* from = input_.c_str();
    const char* to = output_.c_str();
    session_.Run(Ort::RunOptions{nullptr}, &from, &src, 1, &to, &dst, 1);
    return result;
  }

 private:
  static Shape Read(const Ort::TypeInfo& type) {
    auto tensor = type.GetTensorTypeAndShapeInfo();
    if (tensor.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
      throw std::invalid_argument("ONNX requires float32");
    }
    return tensor.GetShape();
  }

  Ort::Env env_{ORT_LOGGING_LEVEL_ERROR, "univision"};
  Ort::Session session_;
  std::string input_, output_;
  Shape in_, out_;
};
}  // namespace

std::unique_ptr<Engine> LoadOnnx(const std::string& model) {
  return std::make_unique<OnnxEngine>(model);
}
}  // namespace uniice::vision::inference
