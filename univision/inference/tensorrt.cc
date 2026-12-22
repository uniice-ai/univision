#include "univision/inference/engine.h"

#include <atomic>
#include <fstream>
#include <stdexcept>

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

struct DeviceBuffer {
  void* data = nullptr;
  ~DeviceBuffer() { if (data) cudaFree(data); }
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

class TensorRtEngine final : public Engine {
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
    if (!engine_ || engine_->getNbIOTensors() != 2) {
      throw std::runtime_error("incompatible TensorRT plan");
    }
    // 2. 按名称绑定，避免假设输入在枚举表中的位置。
    const char* input = nullptr;
    const char* output = nullptr;
    for (int i = 0; i < 2; ++i) {
      auto name = engine_->getIOTensorName(i);
      if (engine_->getTensorIOMode(name) == nvinfer1::TensorIOMode::kINPUT) {
        input = name;
      } else {
        output = name;
      }
    }
    if (!input || !output) throw std::invalid_argument("expected one input and output");
    in_ = ReadShape(*engine_, input);
    out_ = ReadShape(*engine_, output);
    Check(cudaMalloc(&src_.data, Elements(in_) * sizeof(float)));
    Check(cudaMalloc(&dst_.data, Elements(out_) * sizeof(float)));
    Check(cudaStreamCreateWithFlags(&stream_.handle, cudaStreamNonBlocking));
    context_.reset(engine_->createExecutionContext());
    if (!context_ || !context_->setTensorAddress(input, src_.data) ||
        !context_->setTensorAddress(output, dst_.data) || logger_.failed) {
      throw std::runtime_error("TensorRT binding failed");
    }
  }

  Shape InputShape() const override { return in_; }
  Shape OutputShape() const override { return out_; }

  std::vector<float> Run(const std::vector<float>& input) override {
    if (input.size() != Elements(in_)) throw std::invalid_argument("input size");
    std::vector<float> result(Elements(out_));
    // 同一流串行拷贝与推理。异常路径也必须等待主机指针不再被使用。
    auto stream = stream_.handle;
    try {
      Check(cudaMemcpyAsync(src_.data, input.data(), input.size() * sizeof(float),
                            cudaMemcpyHostToDevice, stream));
      if (!context_->enqueueV3(stream)) throw std::runtime_error("enqueueV3 failed");
      Check(cudaMemcpyAsync(result.data(), dst_.data, result.size() * sizeof(float),
                            cudaMemcpyDeviceToHost, stream));
      Check(cudaStreamSynchronize(stream));
    } catch (...) {
      cudaStreamSynchronize(stream);
      throw;
    }
    return result;
  }

 private:
  Logger logger_;
  std::unique_ptr<nvinfer1::IRuntime> runtime_;
  std::unique_ptr<nvinfer1::ICudaEngine> engine_;
  DeviceBuffer src_, dst_;
  std::unique_ptr<nvinfer1::IExecutionContext> context_;
  Stream stream_;
  Shape in_, out_;
};
}  // namespace

std::unique_ptr<Engine> LoadTensorRt(const std::string& model) {
  return std::make_unique<TensorRtEngine>(model);
}
}  // namespace uniice::vision::inference
