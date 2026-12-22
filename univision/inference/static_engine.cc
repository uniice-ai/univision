#include "univision/inference/static_engine.h"

#include <map>
#include <set>
#include <stdexcept>
#include <utility>

namespace uniice::vision::inference {
namespace {

// 每侧所有张量合计不超过原单张量上限。输入与输出允许同名，如恒等映射。
void CheckBindings(const std::vector<TensorInfo>& bindings) {
  if (bindings.empty()) throw std::invalid_argument("missing model bindings");
  std::size_t available = kMaxElements;
  std::set<std::string> names;
  for (const auto& info : bindings) {
    if (info.name.empty() || info.name.find('\0') != std::string::npos ||
        !names.insert(info.name).second) {
      throw std::invalid_argument("invalid or duplicate tensor name");
    }
    const auto count = Elements(info.shape);
    if (count > available) throw std::invalid_argument("aggregate tensor size limit");
    available -= count;
  }
}

void CheckInput(const TensorInfo& expected, const Tensor& actual) {
  if (actual.info.name != expected.name || actual.info.shape != expected.shape ||
      actual.values.size() != Elements(expected.shape)) {
    throw std::invalid_argument("input tensor does not match model");
  }
}

const Shape& SingleShape(const std::vector<TensorInfo>& bindings) {
  if (bindings.size() != 1) throw std::invalid_argument("expected a single tensor");
  return bindings.front().shape;
}

}  // namespace

// 兼容仅实现旧接口的后端。旧接口没有提供张量名称，使用约定的默认名称。
std::vector<TensorInfo> Engine::GetInputInfo() const {
  return {{"input", InputShape()}};
}

std::vector<TensorInfo> Engine::GetOutputInfo() const {
  return {{"output", OutputShape()}};
}

std::vector<Tensor> Engine::Infer(const std::vector<Tensor>& inputs) {
  const auto expected = GetInputInfo();
  const auto outputs = GetOutputInfo();
  if (inputs.size() != 1 || expected.size() != 1 || outputs.size() != 1) {
    throw std::invalid_argument("single tensor adapter requires one input and output");
  }
  CheckInput(expected.front(), inputs.front());
  const auto count = Elements(outputs.front().shape);
  auto values = Run(inputs.front().values);
  if (values.size() != count) throw std::runtime_error("unexpected output size");
  std::vector<Tensor> result;
  result.push_back({outputs.front(), std::move(values)});
  return result;
}

void StaticEngine::SetBindings(std::vector<TensorInfo> inputs,
                               std::vector<TensorInfo> outputs) {
  if (!inputs_.empty()) throw std::logic_error("model bindings already initialized");
  CheckBindings(inputs);
  CheckBindings(outputs);
  inputs_ = std::move(inputs);
  outputs_ = std::move(outputs);
}

Shape StaticEngine::InputShape() const { return SingleShape(inputs_); }
Shape StaticEngine::OutputShape() const { return SingleShape(outputs_); }

std::vector<float> StaticEngine::Run(const std::vector<float>& input) {
  // 检测器热路径直接传递数据地址，不复制大张量或进行名称查找。
  if (input.size() != Elements(SingleShape(inputs_))) {
    throw std::invalid_argument("invalid input size");
  }
  std::vector<float> output(Elements(SingleShape(outputs_)));
  Execute({input.data()}, {output.data()});
  return output;
}

std::vector<Tensor> StaticEngine::Infer(const std::vector<Tensor>& inputs) {
  // 1. 完整验证所有输入后才进入后端。调用顺序不必与模型声明一致。
  if (inputs.empty() || inputs.size() != inputs_.size()) {
    throw std::invalid_argument("invalid input count");
  }
  std::map<std::string, const Tensor*> by_name;
  for (const auto& tensor : inputs) {
    if (!by_name.emplace(tensor.info.name, &tensor).second) {
      throw std::invalid_argument("duplicate input tensor");
    }
  }
  std::vector<const float*> sources;
  for (const auto& info : inputs_) {
    const auto it = by_name.find(info.name);
    if (it == by_name.end()) throw std::invalid_argument("missing input tensor");
    CheckInput(info, *it->second);
    sources.push_back(it->second->values.data());
  }

  // 2. 输出所有权归调用者，后续推理不会复用或覆盖这些缓冲。
  std::vector<Tensor> result;
  result.reserve(outputs_.size());
  std::vector<float*> destinations;
  for (const auto& info : outputs_) {
    result.push_back({info, std::vector<float>(Elements(info.shape))});
    destinations.push_back(result.back().values.data());
  }
  Execute(sources, destinations);
  return result;
}

}  // namespace uniice::vision::inference
