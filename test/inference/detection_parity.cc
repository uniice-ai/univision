// 对照 PyTorch 的原图坐标，覆盖实际图像解码、预处理、推理和 NMS。
#include "univision/camera/replay.h"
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

struct Fixture {
  fs::path model;
  fs::path assets;
  fs::path reference;
  std::set<std::string> pending;
  float threshold;
};

Fixture Samples(const fs::path& root, const std::string& backend,
                const std::string& run) {
  if (backend != "onnx" && backend != "tensorrt") {
    throw std::invalid_argument("expected onnx or tensorrt");
  }
  const std::string suffix = backend == "onnx" ? ".onnx" : ".engine";
  if (run.empty()) {
    return {root / "model" / ("yolov8n" + suffix),
            root / "third_libs/ultralytics/ultralytics/assets",
            root / "test/inference/yolov8n.jsonl", {"bus.jpg", "zidane.jpg"}, 0.25f};
  }
  if (run.rfind("smoke-", 0) != 0 ||
      run.find_first_not_of("0123456789-", 6) != std::string::npos) {
    throw std::invalid_argument("invalid smoke experiment");
  }
  // 仅针对单轮合成样本降低阈值，确保空检测不能通过逐框比较。
  const auto training = root / "model/my_train";
  return {training / (run + "-export") / ("model" + suffix),
          root / "dataset" / run / "images/val",
          training / (run + "-pt") / "predictions.jsonl", {"0.png", "1.png"}, 0.005f};
}

void Verify(Fixture fixture, const std::string& backend,
            const std::string& preprocess) {
  // 1. 独立指定预处理与推理，便于定位差异来自哪个阶段。
  Detector detector;
  const auto status = detector.Load(backend, fixture.model.string(),
                                    fixture.threshold, 0.45f, preprocess);
  if (!status.ok()) throw std::runtime_error(status.message);

  // 2. 每张图必须出现一次。预训练样本保留压缩帧路径，训练样本走文件回放。
  std::ifstream records(fixture.reference);
  std::string line;
  while (std::getline(records, line)) {
    const auto record = YAML::Load(line);
    const auto name = record["source"].as<std::string>();
    if (!fixture.pending.erase(name) || record["frame"].as<int>() != 0) {
      throw std::runtime_error("unexpected reference " + name);
    }
    const auto path = fixture.assets / name;
    ImageFrame frame;
    if (path.extension() == ".jpg") {
      frame = LoadJpeg(path, record);
    } else {
      using namespace uniice::vision::camera;
      Replay replay(ReplayKind::kImage, path.string(), 0, 30);
      const auto image = replay.Next();
      if (!image || image->width != record["width"].as<unsigned>() ||
          image->height != record["height"].as<unsigned>()) {
        throw std::runtime_error("validation image mismatch");
      }
      frame = *image;
    }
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
  if (!records.eof() || !fixture.pending.empty()) {
    throw std::runtime_error("incomplete reference");
  }
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 4 && argc != 5) {
    std::cerr << "usage: detection_parity ROOT BACKEND PREPROCESS [SMOKE_RUN]\n";
    return 2;
  }
  try {
    Verify(Samples(argv[1], argv[2], argc == 5 ? argv[4] : ""), argv[2], argv[3]);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << " parity failed: " << error.what() << '\n';
    return 1;
  }
}
