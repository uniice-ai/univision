#include "univision/inference/static_engine.h"

#include <stdexcept>
#include <utility>

#include <onnxruntime_cxx_api.h>

namespace uniice::vision::inference {
namespace {

TensorInfo ReadBinding(const Ort::AllocatedStringPtr& name,
                       const Ort::TypeInfo& type) {
  if (!name || type.GetONNXType() != ONNX_TYPE_TENSOR) {
    throw std::invalid_argument("ONNX requires named dense tensors");
  }
  const auto tensor = type.GetTensorTypeAndShapeInfo();
  if (tensor.GetElementType() != ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) {
    throw std::invalid_argument("ONNX requires float32");
  }
  // 名称由 ORT 分配，必须在临时对象销毁前复制到引擎持有的字符串中。
  return {name.get(), tensor.GetShape()};
}

// 名称和数据只在一次同步调用期间借用，Ort::Value 不接管主机内存。
struct Bindings {
  template <typename Pointer>
  Bindings(const Ort::MemoryInfo& cpu, const std::vector<TensorInfo>& infos,
           const std::vector<Pointer>& buffers) {
    names.reserve(infos.size());
    values.reserve(infos.size());
    for (std::size_t i = 0; i < infos.size(); ++i) {
      const auto& shape = infos[i].shape;
      names.push_back(infos[i].name.c_str());
      // ORT 的外部缓冲接口统一接收可写指针，Run 只读输入张量。
      values.push_back(Ort::Value::CreateTensor<float>(
          cpu, const_cast<float*>(buffers[i]), Elements(shape), shape.data(),
          shape.size()));
    }
  }

  std::vector<const char*> names;
  std::vector<Ort::Value> values;
};

class OnnxEngine final : public StaticEngine {
 public:
  explicit OnnxEngine(const std::string& path)
      : session_(env_, path.c_str(), Ort::SessionOptions{}) {
    // 1. 按模型声明顺序读取所有输入和输出，不依赖业务模型的节点名。
    Ort::AllocatorWithDefaultOptions allocator;
    std::vector<TensorInfo> inputs, outputs;
    const auto input_count = session_.GetInputCount();
    const auto output_count = session_.GetOutputCount();
    for (std::size_t i = 0; i < input_count; ++i) {
      inputs.push_back(ReadBinding(session_.GetInputNameAllocated(i, allocator),
                                   session_.GetInputTypeInfo(i)));
    }
    for (std::size_t i = 0; i < output_count; ++i) {
      outputs.push_back(ReadBinding(session_.GetOutputNameAllocated(i, allocator),
                                    session_.GetOutputTypeInfo(i)));
    }
    // 2. 由共享层统一检查名称、静态形状和总元素上限。
    SetBindings(std::move(inputs), std::move(outputs));
  }

 private:
  void Execute(const std::vector<const float*>& inputs,
               const std::vector<float*>& outputs) override {
    // 共享层已按注册顺序排列指针，直接绑定输入和预分配的输出。
    const Bindings src(cpu_, Inputs(), inputs);
    Bindings dst(cpu_, Outputs(), outputs);
    session_.Run(Ort::RunOptions{nullptr}, src.names.data(), src.values.data(),
                 src.values.size(), dst.names.data(), dst.values.data(),
                 dst.values.size());
  }

  Ort::Env env_{ORT_LOGGING_LEVEL_ERROR, "univision"};
  Ort::Session session_;
  Ort::MemoryInfo cpu_ =
      Ort::MemoryInfo::CreateCpu(OrtArenaAllocator, OrtMemTypeDefault);
};

}  // namespace

std::unique_ptr<Engine> LoadOnnx(const std::string& model) {
  return std::make_unique<OnnxEngine>(model);
}
}  // namespace uniice::vision::inference
