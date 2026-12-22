#include "conversions.h"
#include "frame_sync.h"

#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <utility>

#if __has_include(<camera_info_manager/camera_info_manager.hpp>)
#include <camera_info_manager/camera_info_manager.hpp>
#else
#include <camera_info_manager/camera_info_manager.h>
#endif
#include <diagnostic_msgs/msg/diagnostic_array.hpp>
#include <opencv2/imgcodecs.hpp>
#include <rclcpp/rclcpp.hpp>
#include <rclcpp_components/register_node_macro.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>

#include "univision/camera/camera.h"
#include "univision/inference/detector.h"
#include "univision/pipeline/render.h"
#include "univision/pipeline/stream.h"

namespace uniice::vision::ros {
using namespace std::chrono_literals;
using Options = rclcpp::NodeOptions;
using Info = sensor_msgs::msg::CameraInfo;
using Compressed = sensor_msgs::msg::CompressedImage;
using Report = diagnostic_msgs::msg::DiagnosticArray;
using Clock = std::chrono::steady_clock;

template <class T>
using Publisher = typename rclcpp::Publisher<T>::SharedPtr;
template <class T>
using Subscription = typename rclcpp::Subscription<T>::SharedPtr;

const auto kImages = rclcpp::QoS(2).best_effort();
const auto kResults = rclcpp::QoS(5).best_effort();
const auto kEvents = rclcpp::QoS(50).reliable();

class CameraNode final : public rclcpp::Node {
 public:
  explicit CameraNode(const Options& options) : Node("camera_node", options) {
    camera::CameraConfig config;
    config.device = declare_parameter("device", config.device);
    config.camera_id = declare_parameter<int>("camera_id", 0);
    config.width = declare_parameter<int>("width", 640);
    config.height = declare_parameter<int>("height", 480);
    config.fps = declare_parameter<int>("fps", 30);
    frame_id_ = declare_parameter<std::string>("frame_id", "front_optical");
    calibration_ = std::make_unique<camera_info_manager::CameraInfoManager>(
        this, frame_id_, declare_parameter<std::string>("camera_info_url", ""));
    raw_ = create_publisher<Image>("image_raw", kImages);
    info_ = create_publisher<Info>("camera_info", kImages);
    frames_ = create_publisher<Frame>("internal/frames", kImages);
    camera_ = camera::MakeV4L2Camera();
    auto status = camera_->Open(config);
    if (status.ok()) {
      status = camera_->Start([this](core::FrameConstPtr frame) {
        Publish(*frame);
      });
    }
    if (!status.ok()) throw std::runtime_error(status.message);
  }

  ~CameraNode() override { camera_->Close(); }

 private:
  void Publish(const core::ImageFrame& frame) {
    // 1. 驱动单调时钟不可直接当 ROS 时间，独立保留原始采集键。
    Frame out;
    out.key = ToMessage(frame.key);
    std_msgs::msg::Header header;
    header.stamp = now();
    header.frame_id = frame_id_;
    auto& plane = frame.planes.front();
    cv::Mat yuyv(frame.height, frame.width, CV_8UC2,
                 const_cast<uint8_t*>(frame.buffer->data() + plane.offset),
                 plane.stride);
    cv::Mat bgr;
    cv::cvtColor(yuyv, bgr, cv::COLOR_YUV2BGR_YUYV);
    out.image = ToImage(bgr, header);

    // 2. 禁止将不同分辨率的标定冒充当前帧内参。
    auto info = calibration_->getCameraInfo();
    if (info.width != frame.width || info.height != frame.height) info = Info{};
    info.width = frame.width;
    info.height = frame.height;
    info.header = header;
    info_->publish(info);
    raw_->publish(out.image);
    frames_->publish(out);
  }

  std::string frame_id_;
  std::unique_ptr<camera_info_manager::CameraInfoManager> calibration_;
  Publisher<Image> raw_;
  Publisher<Info> info_;
  Publisher<Frame> frames_;
  std::unique_ptr<camera::ICamera> camera_;
};

class DetectionNode final : public rclcpp::Node {
 public:
  explicit DetectionNode(const Options& options) : Node("detection_node", options) {
    auto status = detector_.Load(declare_parameter<std::string>("backend", "onnx"),
                                 declare_parameter<std::string>("model", ""));
    if (!status.ok()) throw std::runtime_error(status.message);
    detections_ = create_publisher<Array>("detections", kResults);
    keyed_ = create_publisher<Boxes>("internal/detections", kResults);
    input_ = create_subscription<Frame>("internal/frames", kImages,
        [this](const Frame& frame) {
          if (!Valid(frame.image)) return;
          std::vector<core::Detection> boxes;
          auto status = detector_.Detect(ToFrame(frame), &boxes);
          if (!status.ok()) {
            RCLCPP_ERROR(get_logger(), "%s", status.message.c_str());
            return;
          }
          Boxes out;
          out.key = frame.key;
          out.image_width = frame.image.width;
          out.image_height = frame.image.height;
          out.boxes.header = frame.image.header;
          for (const auto& box : boxes) Append(&out.boxes, box);
          detections_->publish(out.boxes);
          keyed_->publish(out);
        });
  }
 private:
  inference::Detector detector_;
  Publisher<Array> detections_;
  Publisher<Boxes> keyed_;
  Subscription<Frame> input_;
};

class TrackingNode final : public rclcpp::Node {
 public:
  explicit TrackingNode(const Options& options)
      : Node("tracking_node", options),
        engine_(declare_parameter<std::string>("rules", "events: []")) {
    tracks_ = create_publisher<Array>("tracks", kResults);
    keyed_ = create_publisher<Boxes>("internal/tracks", kResults);
    events_ = create_publisher<Trigger>("internal/events", kEvents);
    input_ = create_subscription<Boxes>("internal/detections", kResults,
        [this](const Boxes& input) { Process(input); });
  }

 private:
  void Process(const Boxes& input) {
    // 1. 拒绝损坏的整批输入，以免把解码错误误判为目标消失。
    std::vector<core::Detection> boxes;
    for (const auto& det : input.boxes.detections) {
      if (!Decode(det, &boxes.emplace_back())) return;
    }
    auto result = engine_.Update(ToKey(input.key), boxes);
    if (!result.accepted) return;

    // 2. 跟踪和规则共享同一状态，避免跨多个有损 Topic 重建 ID。
    Boxes out;
    out.key = input.key;
    out.image_width = input.image_width;
    out.image_height = input.image_height;
    out.boxes.header = input.boxes.header;
    for (const auto& track : result.tracks) {
      if (track.state == analytics::State::kActive) {
        Append(&out.boxes, track.box, std::to_string(track.id));
        auto& path = out.paths.emplace_back();
        path.track_id = track.id;
        for (const auto& point : track.trajectory) {
          path.xy.push_back(point.x);
          path.xy.push_back(point.y);
        }
      }
    }
    tracks_->publish(out.boxes);
    keyed_->publish(out);
    for (const auto& event : result.events) {
      Trigger msg;
      msg.header = out.boxes.header;
      msg.key = input.key;
      msg.event_name = event.name;
      msg.camera_id = std::to_string(event.key.camera_id);
      msg.rule_id = std::to_string(event.rule_id);
      msg.trigger_timestamp_ns = event.key.timestamp_ns;
      msg.metadata_json = "{}";
      if (event.track_id) {
        msg.track_ids.push_back(std::to_string(event.track_id));
        for (const auto& track : result.tracks) {
          if (track.id != event.track_id) continue;
          msg.class_names.push_back(std::to_string(track.box.class_id));
          msg.confidence = track.box.score;
        }
      }
      events_->publish(msg);
    }
  }

  analytics::Engine engine_;
  Publisher<Array> tracks_;
  Publisher<Boxes> keyed_;
  Publisher<Trigger> events_;
  Subscription<Boxes> input_;
};

class EventNode final : public rclcpp::Node {
 public:
  explicit EventNode(const Options& options) : Node("event_node", options) {
    output_ = create_publisher<Trigger>("/univision/event/trigger", kEvents);
    input_ = create_subscription<Trigger>("internal/events", kEvents,
        [this](const Trigger& event) {
          // 事件主键保留来源、会话、帧号和规则，计数事件不关联具体目标。
          auto msg = event;
          msg.event_id = msg.camera_id + "/" + std::to_string(msg.key.session_id)
              + "/" + std::to_string(msg.key.sequence) + "/"
              + std::to_string(msg.key.timestamp_ns) + "/" + msg.rule_id + "/"
              + (msg.track_ids.empty() ? "0" : msg.track_ids.front());
          output_->publish(msg);
        });
  }

 private:
  Publisher<Trigger> output_;
  Subscription<Trigger> input_;
};

// 同步、绘制和计时器共用默认互斥回调组，不跨线程共享可写状态。
class VisualizationNode final : public rclcpp::Node {
 public:
  explicit VisualizationNode(const Options& options)
      : Node("visualization_node", options),
        sync_(declare_parameter<std::string>("sync_mode", "exact"),
              declare_parameter<int>("cache_capacity", 8),
              declare_parameter<int>("timeout_ms", 500),
              declare_parameter<int>("preview_ms", 0)) {
    annotated_ = create_publisher<Image>("image_annotated", kImages);
    compressed_ = create_publisher<Compressed>("image_annotated/compressed", kImages);
    reports_ = create_publisher<Report>("/diagnostics", rclcpp::QoS(10).reliable());
    frames_ = create_subscription<Frame>("internal/frames", kImages,
        [this](Frame::ConstSharedPtr frame) {
          if (Valid(frame->image)) Draw(sync_.ImageArrived(frame, Clock::now()));
        });
    tracks_ = create_subscription<Boxes>("internal/tracks", kResults,
        [this](Boxes::ConstSharedPtr boxes) {
          Draw(sync_.ResultArrived(boxes, Clock::now()));
        });
    timer_ = create_wall_timer(50ms, [this] {
      auto now = Clock::now();
      sync_.Expire(now);
      if (now >= next_report_) {
        PublishStats();
        next_report_ = now + 1s;
      }
    });
  }

 private:
  void PublishStats() {
    Report report;
    report.header.stamp = now();
    auto& item = report.status.emplace_back();
    item.name = std::string(get_fully_qualified_name()) + "/sync";
    item.hardware_id = get_namespace();
    auto metric = [&](const char* key, uint64_t value) {
      auto& entry = item.values.emplace_back();
      entry.key = key;
      entry.value = std::to_string(value);
    };
    const auto& stats = sync_.counters();
    metric("pending", sync_.pending());
    metric("exact", stats.exact);
    metric("preview", stats.preview);
    metric("expired_frames", stats.expired_frames);
    metric("expired_results", stats.expired_results);
    metric("evicted_frames", stats.evicted_frames);
    metric("evicted_results", stats.evicted_results);
    metric("session_flush", stats.session_flush);
    metric("stale", stats.stale);
    metric("unmatched", stats.unmatched);
    metric("camera_limit", stats.camera_limit);
    metric("invalid_results", invalid_);
    item.level = stats.camera_limit ? item.WARN : item.OK;
    item.message = stats.camera_limit ? "Camera limit exceeded" : "Frame synchronization";
    reports_->publish(report);
  }

  static bool DecodeTracks(const Boxes& boxes, std::vector<analytics::Track>* tracks) {
    if (!boxes.paths.empty() && boxes.paths.size() != boxes.boxes.detections.size()) {
      return false;
    }
    for (const auto& det : boxes.boxes.detections) {
      auto& track = tracks->emplace_back();
      if (!Parse(det.id, &track.id) || !Decode(det, &track.box)) return false;
      track.state = analytics::State::kActive;
      if (boxes.paths.empty()) continue;
      // 轨迹来自跟踪器的原图中心点，核对 ID 再绘制，防止不同目标串线。
      const auto& path = boxes.paths[tracks->size() - 1];
      if (path.track_id != track.id || path.xy.size() % 2) return false;
      for (size_t i = 0; i < path.xy.size(); i += 2) {
        if (!std::isfinite(path.xy[i]) || !std::isfinite(path.xy[i + 1])) {
          return false;
        }
        track.trajectory.push_back({path.xy[i], path.xy[i + 1]});
      }
    }
    return true;
  }

  void Draw(const FrameSync::Match& match) {
    if (!match.frame) return;
    std::vector<analytics::Track> tracks;
    if (!DecodeTracks(*match.result, &tracks)) {
      ++invalid_;
      return;
    }
    // 唯一一次绘制，JPEG 与推流复用同一带框图像，时间戳属于底图。
    auto image = pipeline::Render(ToFrame(*match.frame), tracks);
    if (image.empty()) return;
    const auto& header = match.frame->image.header;
    annotated_->publish(ToImage(image, header));
    if (compressed_->get_subscription_count()) {
      Compressed msg;
      msg.header = header;
      msg.format = "bgr8; jpeg compressed bgr8";
      if (cv::imencode(".jpg", image, msg.data)) compressed_->publish(msg);
    }
  }

  FrameSync sync_;
  uint64_t invalid_ = 0;
  Clock::time_point next_report_ = Clock::now() + 1s;
  Publisher<Image> annotated_;
  Publisher<Compressed> compressed_;
  Publisher<Report> reports_;
  Subscription<Frame> frames_;
  Subscription<Boxes> tracks_;
  rclcpp::TimerBase::SharedPtr timer_;
};

class StreamNode final : public rclcpp::Node {
 public:
  explicit StreamNode(const Options& options)
      : Node("stream_node", options),
        url_(declare_parameter<std::string>("url", "")),
        fps_(declare_parameter<int>("fps", 30)),
        encoder_(declare_parameter<std::string>("encoder", "x264enc")) {
    input_ = create_subscription<Image>("image_annotated", kImages,
        [this](const Image& image) { Submit(image); });
  }

 private:
  void Submit(const Image& image) {
    // 1. 退避期间直接丢帧，不阻塞其他组件或积压旧图。
    if (!Valid(image) || Clock::now() < retry_at_) return;
    try {
      // 2. 尺寸改变时重新协商编码管线，底层异步网络重连由 Stream 负责。
      if (!stream_ || image.width != width_ || image.height != height_) {
        stream_.reset();
        stream_ = std::make_unique<pipeline::Stream>(
            url_, image.width, image.height, fps_, encoder_);
        width_ = image.width;
        height_ = image.height;
      }
      cv::Mat view(image.height, image.width, CV_8UC3,
                   const_cast<uint8_t*>(image.data.data()), image.step);
      stream_->Push(view.clone());
      if (failed_) RCLCPP_INFO(get_logger(), "Stream submission resumed");
      failed_ = false;
      delay_ = 1s;
    } catch (const std::exception&) {
      // 3. 错误不得逃出 executor 回调，避免泄露可能包含凭据的 URL。
      RCLCPP_WARN(get_logger(), "Stream %s failed at %ux%u; retry in %ld s",
                  stream_ ? "submission" : "initialization",
                  image.width, image.height, static_cast<long>(delay_.count()));
      stream_.reset();
      failed_ = true;
      retry_at_ = Clock::now() + delay_;
      delay_ = std::min(delay_ * 2, 30s);
    }
  }

  const std::string url_;
  const int fps_;
  const std::string encoder_;
  uint32_t width_ = 0;
  uint32_t height_ = 0;
  bool failed_ = false;
  Clock::time_point retry_at_{};
  std::chrono::seconds delay_{1};
  std::unique_ptr<pipeline::Stream> stream_;
  Subscription<Image> input_;
};

class DiagnosticsNode final : public rclcpp::Node {
 public:
  explicit DiagnosticsNode(const Options& options)
      : Node("diagnostics_node", options) {
    reports_ = create_publisher<Report>("/diagnostics", rclcpp::QoS(10).reliable());
    images_ = create_subscription<Image>("image_raw", kImages,
        [this](const Image&) { image_stats_.Observe(); });
    tracks_ = create_subscription<Array>("tracks", kResults,
        [this](const Array&) { track_stats_.Observe(); });
    timer_ = create_wall_timer(1s, [this] {
      // 同一互斥回调组串行更新。按实际窗口长度计算，避免定时器延迟造成偏差。
      const auto end = Clock::now();
      const double seconds = std::chrono::duration<double>(end - start_).count();
      if (seconds <= 0) return;
      Report report;
      report.header.stamp = now();
      AddTopic(report, "image_raw", image_stats_, end, seconds);
      AddTopic(report, "tracks", track_stats_, end, seconds);
      AddResources(report, seconds);
      start_ = end;
      reports_->publish(report);
    });
  }

 private:
  using Status = diagnostic_msgs::msg::DiagnosticStatus;

  struct TopicStats {
    Clock::time_point last{};
    uint64_t received = 0;

    void Observe() {
      last = Clock::now();
      ++received;
    }
  };

  static void Metric(Status& status, const char* name, double value) {
    auto& entry = status.values.emplace_back();
    entry.key = name;
    entry.value = std::to_string(value);
  }

  Status& AddStatus(Report& report, const char* name) {
    auto& status = report.status.emplace_back();
    std::string prefix = get_namespace();
    if (prefix.back() != '/') prefix += '/';
    status.name = prefix + name;
    status.hardware_id = get_namespace();
    return status;
  }

  void AddTopic(Report& report, const char* topic, TopicStats& stats,
                Clock::time_point end, double seconds) {
    auto& item = AddStatus(report, topic);
    const bool missing = stats.last == Clock::time_point{};
    const auto age = end - stats.last;
    const bool stale = missing || age > 2s;
    item.level = stale ? item.STALE : item.OK;
    item.message = stale ? "No recent messages" : "Receiving";
    Metric(item, "fps", stats.received / seconds);
    Metric(item, "last_receive_age_ms", missing ? -1.0 :
        std::chrono::duration<double, std::milli>(age).count());
    stats.received = 0;
  }

  static double CpuSeconds() {
    rusage usage{};
    if (getrusage(RUSAGE_SELF, &usage) != 0) return -1;
    const auto& user = usage.ru_utime;
    const auto& system = usage.ru_stime;
    return user.tv_sec + system.tv_sec + (user.tv_usec + system.tv_usec) * 1e-6;
  }

  void AddResources(Report& report, double seconds) {
    // 只统计当前进程，组合部署时包含同一容器进程里的所有组件。
    auto& item = AddStatus(report, "diagnostics_process");
    const double cpu = CpuSeconds();
    const long page_size = sysconf(_SC_PAGESIZE);
    uint64_t pages, resident;
    std::ifstream memory("/proc/self/statm");
    if (cpu < 0 || cpu_start_ < 0 || page_size <= 0 || !(memory >> pages >> resident)) {
      item.level = item.WARN;
      item.message = "Process metrics unavailable";
    } else {
      item.level = item.OK;
      item.message = "Process metrics available";
      Metric(item, "cpu_percent_one_core", 100 * (cpu - cpu_start_) / seconds);
      Metric(item, "rss_mib", resident * static_cast<double>(page_size) / 1048576);
    }
    cpu_start_ = cpu;
  }

  Clock::time_point start_ = Clock::now();
  double cpu_start_ = CpuSeconds();
  TopicStats image_stats_;
  TopicStats track_stats_;
  Publisher<Report> reports_;
  Subscription<Image> images_;
  Subscription<Array> tracks_;
  rclcpp::TimerBase::SharedPtr timer_;
};

}  // namespace uniice::vision::ros

RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::CameraNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::DetectionNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::TrackingNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::EventNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::VisualizationNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::StreamNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::DiagnosticsNode)
