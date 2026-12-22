#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace uniice::vision::inference {

using Shape = std::vector<std::int64_t>;

// 单输入、单输出、静态稠密 float32 张量。Run 同步完成后方可复用内存。
// 每个工作线程独占一个实例，析构即卸载模型。
class Engine {
 public:
  virtual ~Engine() = default;
  virtual Shape InputShape() const = 0;
  virtual Shape OutputShape() const = 0;
  virtual std::vector<float> Run(const std::vector<float>& input) = 0;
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
