#include "univision/pipeline/pipeline.h"

#include <atomic>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <csignal>
#include <cstring>
#include <set>
#include <thread>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>
#include <yaml-cpp/yaml.h>

#include "univision/camera/camera.h"
#include "univision/common/concurrency/bounded_queue.h"
#include "univision/common/log/log.h"
#include "univision/inference/detector.h"
#include "univision/pipeline/render.h"
#include "univision/pipeline/stream.h"

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;
std::atomic<bool> interrupted{false};
static_assert(std::atomic<bool>::is_always_lock_free);
void Interrupt(int) { interrupted = true; }

// 每路实例独占推理会话和规则状态，不跨路比较时间戳。
class Channel {
 public:
  explicit Channel(const YAML::Node& node)
      : engine_(node["rules"] ? YAML::Dump(node["rules"]) : "events: []") {
    camera_.camera_id = node["id"].as<uint32_t>();
    camera_.fps = node["fps"].as<unsigned>(30);
    camera_.width = node["width"].as<unsigned>(640);
    camera_.height = node["height"].as<unsigned>(480);
    if (!camera_.fps || camera_.fps > 1000 || !camera_.width || !camera_.height ||
        camera_.width > 16384 || camera_.height > 16384) {
      throw std::invalid_argument("invalid dimensions");
    }
    if (bool(node["file"]) == bool(node["device"])) {
      throw std::invalid_argument("select one input");
    }
    if (node["file"]) {
      file_ = node["file"].as<std::string>();
      if (file_.empty()) throw std::invalid_argument("empty file");
    } else {
      camera_.device = node["device"].as<std::string>();
      auto format = node["format"].as<std::string>("yuyv");
      if (format == "mjpeg") camera_.format = core::PixelFormat::kMjpeg;
      else if (format != "yuyv") throw std::invalid_argument("invalid format");
    }
    // 阈值越界或 YAML 类型错误应使启动失败，禁止悄悄使用默认值。
    const float score = node["score_threshold"] ? node["score_threshold"].as<float>() : 0.25f;
    const float iou = node["iou_threshold"] ? node["iou_threshold"].as<float>() : 0.45f;
    auto status = detector_.Load(node["backend"].as<std::string>("onnx"),
                                 node["model"].as<std::string>(), score, iou);
    if (!status.ok()) throw std::invalid_argument("model load failed");
    if (node["rtsp"]) {
      stream_ = std::make_unique<Stream>(
          node["rtsp"].as<std::string>(), camera_.width, camera_.height,
          camera_.fps, node["encoder"].as<std::string>("x264enc"));
    }
    snapshot_ = node["snapshot"].as<std::string>("");
  }

  void Run() {
    if (!file_.empty()) Replay();
    else Capture();
    LOG_INFO("camera={} processed={} dropped={}", camera_.camera_id,
             processed_, dropped_.load());
  }

 private:
  void Process(const core::ImageFrame& frame) {
    // 1. 同步持有这一帧直到分析结束，避免按最近时间误配其他帧。
    std::vector<core::Detection> boxes;
    const auto begin = std::chrono::steady_clock::now();
    if (!detector_.Detect(frame, &boxes).ok()) {
      throw std::runtime_error("inference failed");
    }
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now() - begin);
    const auto& key = frame.key;
    const auto result = engine_.Update(key, boxes);
    if (!result.accepted) {
      ++dropped_;
      return;
    }
    ++processed_;
    LOG_DEBUG("camera={} session={} seq={} detections={} tracks={} detect_us={}",
              key.camera_id, key.session_id, key.sequence, boxes.size(),
              result.tracks.size(), elapsed.count());
    // 2. 事件带完整来源，显示与推流共享同一幅带框图。
    for (const auto& event : result.events) {
      LOG_INFO("camera={} session={} seq={} time_ns={} domain={} rule={} track={}",
               key.camera_id, key.session_id, key.sequence, key.timestamp_ns,
               static_cast<int>(key.clock_domain), event.rule_id, event.track_id);
    }
    if (!stream_ && snapshot_.empty()) return;
    auto output = Render(frame, result.tracks, engine_.regions());
    if (!snapshot_.empty()) {
      if (!cv::imwrite(snapshot_, output)) throw std::runtime_error("snapshot failed");
      snapshot_.clear();
    }
    if (stream_) {
      cv::resize(output, output, cv::Size(camera_.width, camera_.height));
      stream_->Push(std::move(output));
    }
  }

  void Replay() {
    // 回放使用配置帧率的虚拟时间，处理快慢不会改变规则窗口。
    cv::VideoCapture video(file_, cv::CAP_FFMPEG);
    cv::Mat image;
    uint64_t index = 0;
    while (!interrupted && video.read(image)) {
      if (image.type() != CV_8UC3) throw std::runtime_error("expected BGR");
      const size_t stride = image.cols * 3ULL;
      auto buffer = std::make_shared<core::Buffer>(stride * image.rows);
      for (int y = 0; y < image.rows; ++y) {
        std::memcpy(buffer->data() + stride * y, image.ptr(y), stride);
      }
      core::ImageFrame frame;
      frame.key = {camera_.camera_id, 1, index, index * 1000000000ULL / camera_.fps,
                   core::ClockDomain::kSensor};
      frame.width = image.cols;
      frame.height = image.rows;
      frame.format = core::PixelFormat::kBgr8;
      frame.planes = {{0, stride, buffer->size()}};
      frame.buffer = std::move(buffer);
      Process(frame);
      ++index;
    }
    if (!index && !interrupted) throw std::runtime_error("empty replay");
  }

  void Capture() {
    // 1. 回调只传递只读引用。设备析构先于队列，异常路径也会停止采集。
    core::BoundedQueue<core::FrameConstPtr> queue(2);
    auto device = camera::MakeV4L2Camera();
    if (!device->Open(camera_).ok() ||
        !device->Start([&](auto frame) {
          if (queue.Push(std::move(frame)) == core::PushResult::kDroppedOldest) {
            ++dropped_;
          }
        }).ok()) throw std::runtime_error("camera start failed");
    // 2. 即使持续断流也定期检查退出信号。
    while (!interrupted) {
      if (device->GetStatus() == camera::CameraStatus::kError) {
        throw std::runtime_error("capture failed");
      }
      if (auto frame = queue.WaitPopFor(100ms)) Process(**frame);
    }
    device->Close();
    queue.Stop();
  }

  camera::CameraConfig camera_;
  std::string file_, snapshot_;
  analytics::Engine engine_;
  inference::Detector detector_;
  std::unique_ptr<Stream> stream_;
  std::atomic<uint64_t> dropped_{0};
  uint64_t processed_ = 0;
};
}  // namespace

int Run(const std::string& path) {
  if (path.empty()) return 0;
  std::vector<std::pair<uint32_t, std::unique_ptr<Channel>>> channels_to_start;
  std::vector<std::thread> workers;
  std::atomic<bool> failed{false};
  interrupted = false;
  auto previous_int = std::signal(SIGINT, Interrupt);
  auto previous_term = std::signal(SIGTERM, Interrupt);
  try {
    const auto root = YAML::LoadFile(path);
    const auto channels = root["channels"];
    if (channels) {
      if (!channels.IsSequence() || !channels.size()) {
        throw std::invalid_argument("expected channels");
      }
      std::set<uint32_t> ids;
      for (const auto& node : channels) {
        auto id = node["id"].as<uint32_t>();
        if (!ids.insert(id).second) throw std::invalid_argument("duplicate id");
        channels_to_start.emplace_back(id, std::make_unique<Channel>(node));
      }
      // 所有配置和模型就绪后才启动采集，避免部分配置失败时提前产生输出。
      for (auto& entry : channels_to_start) {
        const auto id = entry.first;
        workers.emplace_back([&, id, task = std::move(entry.second)] {
          try {
            task->Run();
          } catch (...) {
            LOG_ERROR("camera={} processing failed", id);
            failed = true;
            interrupted = true;
          }
        });
      }
    }
  } catch (...) {
    LOG_ERROR("Pipeline initialization failed, check channels, model and plugins");
    interrupted = true;
    failed = true;
  }
  for (auto& worker : workers) worker.join();
  std::signal(SIGINT, previous_int);
  std::signal(SIGTERM, previous_term);
  return failed ? 1 : 0;
}

}  // namespace uniice::vision::pipeline
