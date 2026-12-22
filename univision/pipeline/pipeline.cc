#include "univision/pipeline/pipeline.h"

#include <atomic>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <csignal>
#include <set>
#include <thread>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>
#include <yaml-cpp/yaml.h>

#include "univision/analytics/analytics.h"
#include "univision/camera/camera.h"
#include "univision/camera/replay.h"
#include "univision/common/concurrency/bounded_queue.h"
#define UNIVISION_LOG_MODULE "pipeline"
#include "univision/common/log/log.h"
#include "univision/detection/detector.h"
#include "univision/image/opencv.h"
#include "univision/pipeline/camera_options.h"
#include "univision/pipeline/diagnostics/capture.h"
#include "univision/pipeline/diagnostics/window.h"
#include "univision/pipeline/event/outbox.h"
#include "univision/pipeline/render.h"
#include "univision/pipeline/stream.h"
#include "univision/pipeline/stream/options.h"
#include "univision/pipeline/visualization/options.h"

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;
std::atomic<bool> interrupted{false};
static_assert(std::atomic<bool>::is_always_lock_free);
void Interrupt(int) { interrupted = true; }

// 每路实例独占推理会话和规则状态，不跨路比较时间戳。
class Channel {
 public:
  Channel(const YAML::Node& node, EventOutbox* events)
      : events_(events), render_(ReadRenderOptions(node)),
        engine_(node["rules"] ? YAML::Dump(node["rules"]) : "events: []",
                node["max_missing"] ? node["max_missing"].as<uint32_t>() : 30) {
    camera_.camera_id = node["id"].as<uint32_t>();
    camera_.fps = node["fps"] ? node["fps"].as<unsigned>() : 30;
    camera_.width = node["width"].as<unsigned>(640);
    camera_.height = node["height"].as<unsigned>(480);
    if (!camera_.fps || camera_.fps > 1000 || !camera_.width || !camera_.height ||
        camera_.width > 16384 || camera_.height > 16384) {
      throw std::invalid_argument("invalid dimensions");
    }
    // 1. 输入方式互斥。兼容旧版 file 与 device 配置，但不猜测冲突项。
    const auto source = node["source"];
    const int choices = int(bool(source)) + int(bool(node["file"])) +
                        int(bool(node["device"]));
    if (choices != 1) throw std::invalid_argument("select one input source");
    std::string type = node["file"] ? "auto" : "device";
    std::string path;
    if (source) {
      if (!source.IsMap() || source.size() != 2) {
        throw std::invalid_argument("expected source type and path");
      }
      type = source["type"].as<std::string>();
      path = source["path"].as<std::string>();
    } else {
      path = node[node["file"] ? "file" : "device"].as<std::string>();
    }
    if (path.empty()) throw std::invalid_argument("empty input path");

    // 2. 在启动任何通道前预读离线输入，避免其他通道已输出才发现空目录。
    if (type == "device") {
      camera_.device = path;
      internal::ReadDeviceOptions(node, camera_);
    } else {
      if (node["exposure_100us"] || node["gain"]) {
        throw std::invalid_argument("camera controls require device input");
      }
      using Kind = camera::ReplayKind;
      Kind kind = Kind::kAuto;
      if (type == "image") kind = Kind::kImage;
      else if (type == "directory") kind = Kind::kDirectory;
      else if (type == "video") kind = Kind::kVideo;
      else if (type != "auto") throw std::invalid_argument("invalid source type");
      replay_ = std::make_unique<camera::Replay>(
          kind, path, camera_.camera_id, node["fps"] ? camera_.fps : 0);
      camera_.fps = replay_->fps();
    }
    // 阈值越界或 YAML 类型错误应使启动失败，禁止悄悄使用默认值。
    const float score = node["score_threshold"] ? node["score_threshold"].as<float>() : 0.25f;
    const float iou = node["iou_threshold"] ? node["iou_threshold"].as<float>() : 0.45f;
    const auto preprocess = node["preprocess"] ? node["preprocess"].as<std::string>() : "auto";
    auto status = detector_.Load(node["backend"].as<std::string>("onnx"),
                                 node["model"].as<std::string>(), score, iou, preprocess);
    if (!status.ok()) throw std::invalid_argument("model load failed");
    for (const auto& output : ReadStreams(node, camera_.width, camera_.height, camera_.fps)) {
      outputs_.push_back({output.source, {output.config.width, output.config.height},
                          std::make_unique<Stream>(output.config)});
    }
    snapshot_ = node["snapshot"].as<std::string>("");
  }

  void Run() {
    last_report_ = Clock::now();
    if (replay_) Replay();
    else Capture();
    Report();
    LOG_INFO("camera={} processed={} dropped={}", camera_.camera_id,
             processed_, evicted_.load() + rejected_);
  }

 private:
  void Report() const {
    const auto stats = timing_.Snapshot();
    if (!stats) return;
    LOG_INFO("camera={} samples={} fps={:.2f} queue_p95_us={} "
             "detect_us_p50_p95_p99={},{},{} total_us_p50_p95_p99={},{},{} "
             "queue_evicted={} invalid_order={} missing_sequence={}",
             camera_.camera_id, stats->count, stats->fps, stats->queue.p95_us,
             stats->inference.p50_us, stats->inference.p95_us,
             stats->inference.p99_us, stats->total.p50_us, stats->total.p95_us,
             stats->total.p99_us, evicted_.load(), rejected_, gaps_.missing());
  }

  void Process(const core::ImageFrame& frame) {
    // 1. 同步持有这一帧直到分析结束，避免按最近时间误配其他帧。
    std::vector<core::Detection> boxes;
    const Clock::time_point received(std::chrono::nanoseconds(frame.receive_monotonic_ns));
    const auto begin = Clock::now();
    if (!detector_.Detect(frame, &boxes).ok()) {
      throw std::runtime_error("inference failed");
    }
    const auto detected = Clock::now();
    const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
        detected - begin);
    const auto& key = frame.key;
    const auto result = engine_.Update(key, boxes);
    if (!result.accepted) {
      ++rejected_;
      return;
    }
    ++processed_;
    gaps_.Observe(key);
    LOG_DEBUG("camera={} session={} seq={} detections={} tracks={} detect_us={}",
              key.camera_id, key.session_id, key.sequence, boxes.size(),
              result.tracks.size(), elapsed.count());
    // 2. 事件带完整来源，显示与推流共享同一幅带框图。
    for (const auto& event : result.events) {
      if (events_ && !events_->Push(event)) {
        throw std::runtime_error("event output unavailable");
      }
      LogEvent(event);
    }
    if (!outputs_.empty() || !snapshot_.empty()) Publish(frame, result, received);
    // 3. 输出完成指应用提交完毕。网络和解码耗时由客户端另测。
    const auto delivered = Clock::now();
    if (!timing_.Record({received, begin, detected, delivered})) {
      throw std::runtime_error("invalid monotonic timing");
    }
    if (delivered - last_report_ >= 5s) {
      Report();
      last_report_ = delivered;
    }
  }

  void Publish(const core::ImageFrame& frame, const analytics::Result& result,
               Clock::time_point received) {
    // 1. 快照和带框推流共享一次绘制，原图推流使用独立画布。
    cv::Mat annotated;
    auto draw = [&]() -> const cv::Mat& {
      if (annotated.empty()) {
        const double latency = std::chrono::duration<double, std::milli>(
            Clock::now() - received).count();
        annotated = Render(frame, result.tracks, engine_.regions(), render_,
                           {timing_.Fps(), latency, result.events});
      }
      return annotated;
    };
    // 2. 快照只尝试一次。OpenCV 在文件无法写入时可能返回 false，
    //    在找不到编码器时则抛出异常，两者都不能中止感知。
    if (!snapshot_.empty()) {
      bool saved = false;
      try {
        saved = cv::imwrite(snapshot_, draw());
      } catch (const std::exception&) {
        // 统一在下方记录，避免输出包含本地路径的插件异常。
      }
      snapshot_.clear();
      if (!saved) LOG_WARN("camera={} snapshot failed", camera_.camera_id);
    }
    // 3. 每路独立处理。丢弃准备失败的帧，下一帧重试，连续失败只告警一次。
    for (auto& output : outputs_) {
      try {
        cv::Mat image = output.source == StreamSource::kRaw
                            ? image::CopyBgr(frame) : draw();
        if (image.size() != output.size) cv::resize(image, image, output.size);
        output.stream->Push(std::move(image));
        output.failed = false;
      } catch (const std::exception&) {
        if (!output.failed) {
          LOG_WARN("camera={} stream={} frame preparation failed", camera_.camera_id,
                   output.source == StreamSource::kRaw ? "raw" : "annotated");
          output.failed = true;
        }
      }
    }
  }

  void Replay() {
    // 文件按顺序处理，不使用实时队列淘汰策略。
    while (!interrupted && !(events_ && events_->Failed())) {
      auto frame = replay_->Next();
      if (!frame) break;
      Process(*frame);
    }
    LOG_INFO("camera={} skipped_images={}", camera_.camera_id, replay_->skipped());
  }

  void Capture() {
    // 1. 回调只传递只读引用。设备析构先于队列，异常路径也会停止采集。
    core::BoundedQueue<core::FrameConstPtr> queue(2);
    auto device = camera::MakeV4L2Camera();
    if (!device->Open(camera_).ok() ||
        !device->Start([&](auto frame) {
          if (queue.Push(std::move(frame)) == core::PushResult::kDroppedOldest) {
            ++evicted_;
          }
        }).ok()) throw std::runtime_error("camera start failed");
    const auto report = [&] {
      ReportCapture(camera_.camera_id, device->GetStats(), queue.size(),
                    queue.high_watermark(), evicted_.load());
    };
    auto next_report = Clock::now() + 5s;
    // 2. 即使持续断流也定期检查退出信号。
    while (!interrupted && !(events_ && events_->Failed())) {
      if (device->GetStatus() == camera::CameraStatus::kError) {
        report();
        throw std::runtime_error("capture failed");
      }
      if (auto frame = queue.WaitPopFor(100ms)) Process(**frame);
      if (Clock::now() >= next_report) {
        report();
        next_report = Clock::now() + 5s;
      }
    }
    device->Close();
    report();
    queue.Stop();
  }

  camera::CameraConfig camera_;
  std::string snapshot_;
  std::unique_ptr<camera::Replay> replay_;
  EventOutbox* events_;  // Run 持有，所有通道退出后才关闭。
  RenderOptions render_;
  TimingWindow timing_;
  SequenceGaps gaps_;
  Clock::time_point last_report_{};
  analytics::Engine engine_;
  detection::Detector detector_;
  struct Output {
    StreamSource source;
    cv::Size size;
    std::unique_ptr<Stream> stream;
    bool failed = false;
  };
  std::vector<Output> outputs_;
  std::atomic<uint64_t> evicted_{0};
  uint64_t rejected_ = 0;
  uint64_t processed_ = 0;
};
}  // namespace

int Run(const std::string& path) {
  if (path.empty()) return 0;
  std::unique_ptr<EventOutbox> events;
  std::vector<std::pair<uint32_t, std::unique_ptr<Channel>>> channels_to_start;
  std::vector<std::thread> workers;
  std::atomic<bool> failed{false};
  interrupted = false;
  auto previous_int = std::signal(SIGINT, Interrupt);
  auto previous_term = std::signal(SIGTERM, Interrupt);
  try {
    const auto root = YAML::LoadFile(path);
    events = MakeEventOutbox(root);
    const auto channels = root["channels"];
    if (channels) {
      if (!channels.IsSequence() || !channels.size()) {
        throw std::invalid_argument("expected channels");
      }
      std::set<uint32_t> ids;
      for (const auto& node : channels) {
        auto id = node["id"].as<uint32_t>();
        if (!ids.insert(id).second) throw std::invalid_argument("duplicate id");
        channels_to_start.emplace_back(id, std::make_unique<Channel>(node, events.get()));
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
  if (events && !events->Finish()) failed = true;
  std::signal(SIGINT, previous_int);
  std::signal(SIGTERM, previous_term);
  return failed ? 1 : 0;
}

}  // namespace uniice::vision::pipeline
