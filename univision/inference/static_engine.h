#pragma once

#include "univision/inference/engine.h"

namespace uniice::vision::inference {

// 静态后端共享输入校验和输出分配。模型加载时只注册一次，运行中不改变绑定。
class StaticEngine : public Engine {
 public:
  Shape InputShape() const final;
  Shape OutputShape() const final;
  std::vector<float> Run(const std::vector<float>& input) final;
  std::vector<TensorInfo> GetInputInfo() const final { return inputs_; }
  std::vector<TensorInfo> GetOutputInfo() const final { return outputs_; }
  std::vector<Tensor> Infer(const std::vector<Tensor>& inputs) final;

 protected:
  void SetBindings(std::vector<TensorInfo> inputs, std::vector<TensorInfo> outputs);
  const std::vector<TensorInfo>& Inputs() const { return inputs_; }
  const std::vector<TensorInfo>& Outputs() const { return outputs_; }

  // 指针只在本次调用内有效。按注册顺序执行，返回或抛出前结束全部异步访问。
  virtual void Execute(const std::vector<const float*>& inputs,
                       const std::vector<float*>& outputs) = 0;

 private:
  std::vector<TensorInfo> inputs_;
  std::vector<TensorInfo> outputs_;
};

}  // namespace uniice::vision::inference
