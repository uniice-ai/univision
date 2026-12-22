#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace uniice::vision::inference {

using Shape = std::vector<std::int64_t>;
inline constexpr std::size_t kMaxElements = 64 * 1024 * 1024;

// 统一主机侧契约为静态稠密 FP32，形状按模型声明的维度顺序排列。
struct TensorInfo {
  std::string name;
  Shape shape;
};

struct Tensor {
  TensorInfo info;
  std::vector<float> values;
};

// Run 用于单输入单输出模型，其他模型使用 Infer。同步返回后可复用内存。
// 每个工作线程独占一个实例，析构即卸载模型。
class Engine {
 public:
  virtual ~Engine() = default;
  virtual Shape InputShape() const = 0;
  virtual Shape OutputShape() const = 0;
  virtual std::vector<float> Run(const std::vector<float>& input) = 0;

  // 多输入按名称匹配，返回顺序与 GetOutputInfo 一致。旧单张量实现可沿用默认适配。
  virtual std::vector<TensorInfo> GetInputInfo() const;
  virtual std::vector<TensorInfo> GetOutputInfo() const;
  virtual std::vector<Tensor> Infer(const std::vector<Tensor>& inputs);
};

// 对无效维度、动态维度和过大的张量抛出异常。
std::size_t Elements(const Shape& shape);

// 后端未知或未编译时返回空指针。已启用后端的模型加载异常由调用方处理。
std::unique_ptr<Engine> LoadEngine(const std::string& backend,
                                   const std::string& model);

std::unique_ptr<Engine> LoadOnnx(const std::string& model);
std::unique_ptr<Engine> LoadTensorRt(const std::string& model);
std::unique_ptr<Engine> LoadRknn(const std::string& model);

}  // namespace uniice::vision::inference
