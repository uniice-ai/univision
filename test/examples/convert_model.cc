// 在目标 GPU 上把已校验的 ONNX 文件转为静态 TensorRT 引擎。
#include <fstream>
#include <iostream>
#include <memory>

#include <NvInfer.h>
#include <NvOnnxParser.h>

namespace {
class Logger final : public nvinfer1::ILogger {
 public:
  void log(Severity level, const char* message) noexcept override {
    if (level <= Severity::kWARNING) std::cerr << message << '\n';
  }
};
}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: convert_model input.onnx output.engine\n";
    return 2;
  }
  // 1. 解析器和网络必须保持存活，直到序列化完成。
  Logger logger;
  std::unique_ptr<nvinfer1::IBuilder> builder(nvinfer1::createInferBuilder(logger));
  if (!builder) return 1;
  std::unique_ptr<nvinfer1::INetworkDefinition> network(builder->createNetworkV2(0));
  std::unique_ptr<nvinfer1::IBuilderConfig> config(builder->createBuilderConfig());
  if (!network || !config) return 1;
  std::unique_ptr<nvonnxparser::IParser> parser(
      nvonnxparser::createParser(*network, logger));
  if (!parser || !parser->parseFromFile(argv[1], 2)) return 1;
  // 2. 禁用 TF32 便于和 CPU 对照。引擎只在兼容设备与 SDK 上复用。
  config->clearFlag(nvinfer1::BuilderFlag::kTF32);
  config->setBuilderOptimizationLevel(1);
  std::unique_ptr<nvinfer1::IHostMemory> plan(
      builder->buildSerializedNetwork(*network, *config));
  if (!plan) return 1;
  std::ofstream output(argv[2], std::ios::binary);
  output.write(static_cast<const char*>(plan->data()), plan->size());
  output.close();
  return output ? 0 : 1;
}
