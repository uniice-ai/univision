// 两个真实后端复用同一张计算图，按名称检查结果和模型元数据。
#include "univision/inference/engine.h"

#include <iostream>
#include <map>
#include <stdexcept>

namespace {
using namespace uniice::vision::inference;

void Verify(Engine& engine) {
  // 1. 不依赖后端枚举顺序。输入和输出各自的名称在同一侧唯一。
  const auto inputs = engine.GetInputInfo();
  const auto outputs = engine.GetOutputInfo();
  if (inputs.size() != 2 || outputs.size() != 2) {
    throw std::runtime_error("expected two inputs and two outputs");
  }
  std::map<std::string, std::vector<float>> data{
      {"left", {3, -1, 8}}, {"right", {2, 2, 4}}};
  const std::map<std::string, std::vector<float>> expected{
      {"sum", {5, 1, 12}}, {"difference", {1, -3, 4}}};
  std::vector<Tensor> request;
  for (auto it = inputs.rbegin(); it != inputs.rend(); ++it) {
    if (it->shape != Shape{1, 3}) throw std::runtime_error("input shape");
    request.push_back({*it, data.at(it->name)});
  }
  // 2. 连续调用，验证命名结果和先前输出的生命周期。
  const auto result = engine.Infer(request);
  request.front().values[0] += 1;
  const auto updated = engine.Infer(request);
  for (std::size_t i = 0; i < outputs.size(); ++i) {
    const auto& tensor = result.at(i);
    if (tensor.info.name != outputs[i].name || tensor.info.shape != Shape{1, 3} ||
        tensor.values != expected.at(tensor.info.name) ||
        tensor.values.front() == updated.at(i).values.front()) {
      throw std::runtime_error("unexpected tensor " + tensor.info.name);
    }
  }
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  try {
    auto engine = uniice::vision::inference::LoadEngine(argv[1], argv[2]);
    if (!engine) throw std::runtime_error("backend not available");
    Verify(*engine);
    return 0;
  } catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
  }
}
