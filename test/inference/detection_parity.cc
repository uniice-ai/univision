// 对照 PyTorch 的原图坐标，覆盖实际 JPEG 解码、图像预处理、推理和 NMS。
#include "univision/detection/detector.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include <yaml-cpp/yaml.h>

#include "box_parity.h"

namespace {
namespace fs = std::filesystem;
using uniice::vision::core::Buffer;
using uniice::vision::core::Detection;
using uniice::vision::core::ImageFrame;
using uniice::vision::core::PixelFormat;
using uniice::vision::detection::Detector;
using uniice::vision::testing::CompareBoxes;

ImageFrame LoadJpeg(const fs::path& path, const YAML::Node& record) {
  const auto bytes = fs::file_size(path);
  if (!bytes || bytes > 64 * 1024 * 1024) throw std::runtime_error("invalid JPEG size");
  auto buffer = std::make_shared<Buffer>(bytes);
  std::ifstream input(path, std::ios::binary);
  if (!input.read(reinterpret_cast<char*>(buffer->data()), bytes)) {
    throw std::runtime_error("cannot read " + path.string());
  }
  ImageFrame frame;
  frame.width = record["width"].as<unsigned>();
  frame.height = record["height"].as<unsigned>();
  frame.format = PixelFormat::kMjpeg;
  frame.planes = {{0, bytes, bytes}};
  frame.buffer = std::move(buffer);
  return frame;
}

std::vector<Detection> ReferenceBoxes(const YAML::Node& record) {
  const auto boxes = record["detections"];
  if (!boxes.IsSequence() || !boxes.size()) throw std::runtime_error("missing reference boxes");
  std::vector<Detection> expected;
  for (const auto& box : boxes) {
    const auto p = box["xyxy"].as<std::vector<float>>();
    if (p.size() != 4) throw std::runtime_error("expected xyxy coordinates");
    expected.push_back({p[0], p[1], p[2] - p[0], p[3] - p[1],
                        box["confidence"].as<float>(), box["class_id"].as<int>()});
  }
  return expected;
}

void Verify(const fs::path& root, const std::string& backend,
            const std::string& preprocess) {
  // 1. 独立指定预处理与推理，便于定位差异来自哪个阶段。
  Detector detector;
  const auto model = backend == "onnx" ? "yolov8n.onnx" : "yolov8n.engine";
  const auto status = detector.Load(backend, (root / "model" / model).string(),
                                    0.25f, 0.45f, preprocess);
  if (!status.ok()) throw std::runtime_error(status.message);

  // 2. 使用固定的横图和竖图。缺少任一方向都不能通过。
  const auto assets = root / "third_libs/ultralytics/ultralytics/assets";
  std::ifstream records(root / "test/inference/yolov8n.jsonl");
  std::set<std::string> pending{"bus.jpg", "zidane.jpg"};
  std::string line;
  while (std::getline(records, line)) {
    const auto record = YAML::Load(line);
    const auto name = record["source"].as<std::string>();
    if (!pending.erase(name) || record["frame"].as<int>() != 0) {
      throw std::runtime_error("unexpected reference " + name);
    }
    const auto frame = LoadJpeg(assets / name, record);
    std::vector<Detection> actual;
    const auto result = detector.Detect(frame, &actual);
    if (!result.ok()) throw std::runtime_error(result.message);

    // 3. 匹配同类框，逐图输出最大误差。容差沿用 PT 与 ONNX 导出检查。
    std::cout << backend << "/" << preprocess << " " << name
              << " boxes=" << actual.size() << std::flush;
    const auto error = CompareBoxes(ReferenceBoxes(record), actual, 1.0, 0.001);
    std::cout << " max_pixels=" << error.pixels
              << " max_confidence=" << error.confidence << std::endl;
  }
  if (!records.eof() || !pending.empty()) throw std::runtime_error("incomplete reference");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 4) {
    std::cerr << "usage: detection_parity ROOT BACKEND PREPROCESS\n";
    return 2;
  }
  try {
    Verify(argv[1], argv[2], argv[3]);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << " parity failed: " << error.what() << '\n';
    return 1;
  }
}
