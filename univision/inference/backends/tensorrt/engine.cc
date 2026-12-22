#include "univision/inference/static_engine.h"

#include <atomic>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

#include <NvInfer.h>
#include <cuda_runtime_api.h>

namespace uniice::vision::inference {
namespace {

void Check(cudaError_t status) {
  if (status != cudaSuccess) throw std::runtime_error(cudaGetErrorString(status));
}

struct Logger final : nvinfer1::ILogger {
  void log(Severity severity, const char*) noexcept override {
    // 仅记录错误级别，避免传播第三方日志中的模型路径。
    if (severity <= Severity::kERROR) failed = true;
  }
  std::atomic<bool> failed{false};
};

struct DeviceFree {
  void operator()(void* data) const noexcept { cudaFree(data); }
};

struct DeviceBuffer {
  explicit DeviceBuffer(const TensorInfo& tensor)
      : bytes(Elements(tensor.shape) * sizeof(float)) {
    void* address = nullptr;
    Check(cudaMalloc(&address, bytes));
    data.reset(address);
  }

  std::size_t bytes;
  std::unique_ptr<void, DeviceFree> data;
};

struct Stream {
  cudaStream_t handle = nullptr;
  ~Stream() {
    if (handle) {
      cudaStreamSynchronize(handle);
      cudaStreamDestroy(handle);
    }
  }
};

Shape ReadShape(const nvinfer1::ICudaEngine& engine, const char* name) {
  const auto dims = engine.getTensorShape(name);
  if (dims.nbDims <= 0 ||
      engine.getTensorDataType(name) != nvinfer1::DataType::kFLOAT ||
      engine.getTensorFormat(name) != nvinfer1::TensorFormat::kLINEAR ||
      engine.getTensorLocation(name) != nvinfer1::TensorLocation::kDEVICE) {
    throw std::invalid_argument("expected linear FP32 device tensor");
  }
  return Shape(dims.d, dims.d + dims.nbDims);
}

class TensorRtEngine final : public StaticEngine {
 public:
  explicit TensorRtEngine(const std::string& path) {
    // 1. 仅加载由受信工具按目标 GPU 与运行时生成的静态引擎。
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    const auto bytes = file.tellg();
    if (bytes <= 0 || bytes > 2147483648LL) throw std::runtime_error("invalid plan");
    std::vector<char> plan(static_cast<std::size_t>(bytes));
    if (!file.seekg(0).read(plan.data(), bytes)) throw std::runtime_error("read plan");
    runtime_.reset(nvinfer1::createInferRuntime(logger_));
    if (!runtime_) throw std::runtime_error("TensorRT runtime creation failed");
    engine_.reset(runtime_->deserializeCudaEngine(plan.data(), plan.size()));
    if (!engine_) throw std::runtime_error("incompatible TensorRT plan");

    // 2. 输入和输出可能交错枚举。各组保持引擎声明顺序，先校验再分配显存。
    std::vector<TensorInfo> inputs, outputs;
    for (int i = 0; i < engine_->getNbIOTensors(); ++i) {
      const char* name = engine_->getIOTensorName(i);
      if (!name || !*name) throw std::invalid_argument("missing TensorRT tensor name");
      switch (engine_->getTensorIOMode(name)) {
        case nvinfer1::TensorIOMode::kINPUT:
          inputs.push_back({name, ReadShape(*engine_, name)});
          break;
        case nvinfer1::TensorIOMode::kOUTPUT:
          outputs.push_back({name, ReadShape(*engine_, name)});
          break;
        default:
          throw std::invalid_argument("unexpected TensorRT tensor mode");
      }
    }
    SetBindings(std::move(inputs), std::move(outputs));

    // 3. 静态形状只需绑定一次，后续每次推理复用同一组设备地址。
    Check(cudaStreamCreateWithFlags(&stream_.handle, cudaStreamNonBlocking));
    context_.reset(engine_->createExecutionContext());
    if (!context_) throw std::runtime_error("TensorRT context creation failed");
    Bind(Inputs(), &src_);
    Bind(Outputs(), &dst_);
    if (logger_.failed) throw std::runtime_error("TensorRT initialization failed");
  }

 private:
  void Bind(const std::vector<TensorInfo>& tensors,
            std::vector<DeviceBuffer>* buffers) {
    buffers->reserve(tensors.size());
    for (const auto& tensor : tensors) {
      auto& buffer = buffers->emplace_back(tensor);
      if (!context_->setTensorAddress(tensor.name.c_str(), buffer.data.get())) {
        throw std::runtime_error("TensorRT binding failed");
      }
    }
  }

  void Execute(const std::vector<const float*>& inputs,
               const std::vector<float*>& outputs) override {
    // 1. 基类已按名称重排主机指针，按注册顺序在同一流提交传输和计算。
    const auto stream = stream_.handle;
    try {
      for (std::size_t i = 0; i < src_.size(); ++i) {
        Check(cudaMemcpyAsync(src_[i].data.get(), inputs[i], src_[i].bytes,
                              cudaMemcpyHostToDevice, stream));
      }
      if (!context_->enqueueV3(stream)) throw std::runtime_error("enqueueV3 failed");
      for (std::size_t i = 0; i < dst_.size(); ++i) {
        Check(cudaMemcpyAsync(outputs[i], dst_[i].data.get(), dst_[i].bytes,
                              cudaMemcpyDeviceToHost, stream));
      }
      Check(cudaStreamSynchronize(stream));
    } catch (...) {
      // 2. 中途失败也必须等已提交的工作结束，防止异步访问已归还的主机内存。
      cudaStreamSynchronize(stream);
      throw;
    }
  }

  // 按声明逆序释放：先同步销毁流，再销毁执行上下文，最后回收绑定显存和引擎。
  Logger logger_;
  std::unique_ptr<nvinfer1::IRuntime> runtime_;
  std::unique_ptr<nvinfer1::ICudaEngine> engine_;
  std::vector<DeviceBuffer> src_, dst_;
  std::unique_ptr<nvinfer1::IExecutionContext> context_;
  Stream stream_;
};
}  // namespace

std::unique_ptr<Engine> LoadTensorRt(const std::string& model) {
  return std::make_unique<TensorRtEngine>(model);
}
}  // namespace uniice::vision::inference
