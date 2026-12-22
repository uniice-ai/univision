// 离线真值核对探针。直接复用应用的回放、检测、跟踪和事件实现。
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "univision/analytics/analytics.h"
#include "univision/camera/replay.h"
#include "univision/detection/detector.h"

namespace {
using namespace uniice::vision;

void WriteBox(std::ostream& out, uint64_t id, const core::Detection& box) {
  out << '[' << id << ',' << box.class_id << ',' << box.x << ',' << box.y
      << ',' << box.width << ',' << box.height << ']';
}

void Replay(char** argv) {
  // 1. 每段真实录像独占会话，时间来自录像帧率，不使用处理耗时。
  camera::Replay source(camera::ReplayKind::kVideo, argv[1], 0, 0);
  std::ifstream input(argv[2]);
  if (!input) throw std::runtime_error("cannot open rules");
  const std::string yaml{std::istreambuf_iterator<char>(input),
                         std::istreambuf_iterator<char>()};
  analytics::Engine engine(yaml);
  detection::Detector detector;
  // CUDA 构建中的 CPU 基线也应能在无 GPU 映射的容器运行。
  const std::string backend = argv[3];
  const auto loaded = detector.Load(backend, argv[4], 0.25f, 0.45f,
                                    backend == "onnx" ? "cpu" : "cuda");
  if (!loaded.ok()) throw std::runtime_error(loaded.message);

  // 2. 检测框和可见轨迹分开记录。丢失、消失事件仍保留原始轨迹号。
  std::ofstream out;
  out.exceptions(std::ios::badbit | std::ios::failbit);
  out.open(argv[5]);
  out << std::setprecision(9);
  while (const auto frame = source.Next()) {
    std::vector<core::Detection> boxes;
    const auto status = detector.Detect(*frame, &boxes);
    if (!status.ok()) throw std::runtime_error(status.message);
    const auto result = engine.Update(frame->key, boxes);
    if (!result.accepted) throw std::runtime_error("frame rejected");
    out << R"({"seq":)" << frame->key.sequence
        << R"(,"timestamp_ns":)" << frame->key.timestamp_ns
        << R"(,"width":)" << frame->width << R"(,"height":)" << frame->height
        << R"(,"boxes":[)";
    for (size_t i = 0; i < boxes.size(); ++i) {
      if (i) out << ',';
      WriteBox(out, 0, boxes[i]);
    }
    out << R"(],"tracks":[)";
    bool first = true;
    for (const auto& track : result.tracks) {
      if (track.state != analytics::State::kActive) continue;
      if (!first) out << ',';
      WriteBox(out, track.id, track.box);
      first = false;
    }
    out << R"(],"events":[)";
    for (size_t i = 0; i < result.events.size(); ++i) {
      const auto& event = result.events[i];
      if (i) out << ',';
      out << '[' << event.rule_id << ',' << event.track_id << ']';
    }
    out << "]}\n";
  }
  out.close();
  if (source.skipped()) throw std::runtime_error("skipped input");
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 6) return 2;
  try {
    Replay(argv);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
  }
}
