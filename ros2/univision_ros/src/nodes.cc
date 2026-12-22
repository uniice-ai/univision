#include "conversions.h"
#include "event_outbox.h"
#include "frame_sync.h"

#include <sys/resource.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

#include <diagnostic_msgs/msg/diagnostic_array.hpp>
#include <opencv2/imgcodecs.hpp>
#include <rclcpp/rclcpp.hpp>
#include <rclcpp_components/register_node_macro.hpp>
#include <sensor_msgs/msg/compressed_image.hpp>

#include "univision/detection/detector.h"
#include "univision/pipeline/render.h"
#include "univision/pipeline/stream.h"

namespace uniice::vision::ros {
using namespace std::chrono_literals;
using Options = rclcpp::NodeOptions;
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

class DetectionNode final : public rclcpp::Node {
 public:
  explicit DetectionNode(const Options& options) : Node("detection_node", options) {
    auto status = detector_.Load(declare_parameter<std::string>("backend", "onnx"),
                                 declare_parameter<std::string>("model", ""),
                                 0.25f, 0.45f,
                                 declare_parameter<std::string>("preprocess", "auto"));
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
  detection::Detector detector_;
  Publisher<Array> detections_;
  Publisher<Boxes> keyed_;
  Subscription<Frame> input_;
};

class TrackingNode final : public rclcpp::Node {
 public:
  explicit TrackingNode(const Options& options)
      : Node("tracking_node", options),
        engine_(declare_parameter<std::string>("rules", "events: []"), MissingLimit()) {
    states_ = create_publisher<univision_msgs::msg::TrackStateArray>("tracks/state", kResults);
    tracks_ = create_publisher<Array>("tracks", kResults);
    keyed_ = create_publisher<Boxes>("internal/tracks", kResults);
    events_ = MakeEventOutbox(*this, "internal/events");
    input_ = create_subscription<Boxes>("internal/detections", kResults,
        [this](const Boxes& input) { Process(input); });
  }

 private:
  uint32_t MissingLimit() {
    const auto value = declare_parameter<int64_t>("max_missing", 30);
    if (value < 0 || value > std::numeric_limits<uint32_t>::max()) {
      throw std::invalid_argument("invalid max_missing");
    }
    return static_cast<uint32_t>(value);
  }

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
        out.paths.push_back(ToPath(track));
      }
    }
    tracks_->publish(out.boxes);
    keyed_->publish(out);
    if (states_->get_subscription_count() || states_->get_intra_process_subscription_count()) {
      states_->publish(ToStates(input, result.tracks));
    }
    for (const auto& event : result.events) {
      Trigger msg;
      msg.header = out.boxes.header;
      msg.key = input.key;
      msg.event_name = event.name;
      msg.event_type = event.event_type;
      msg.severity = event.severity;
      msg.camera_id = std::to_string(event.key.camera_id);
      msg.rule_id = std::to_string(event.rule_id);
      msg.trigger_timestamp_ns = event.key.timestamp_ns;
      msg.metadata_json = "{}";
      if (event.track_id) {
        msg.track_ids.push_back(std::to_string(event.track_id));
        msg.class_names.push_back(event.class_name);
        msg.confidence = event.confidence;
      }
      events_->Push(std::move(msg));
    }
  }

  analytics::Engine engine_;
  Publisher<Array> tracks_;
  Publisher<univision_msgs::msg::TrackStateArray> states_;
  Publisher<Boxes> keyed_;
  std::unique_ptr<EventOutbox> events_;
  Subscription<Boxes> input_;
};

class EventNode final : public rclcpp::Node {
 public:
  explicit EventNode(const Options& options) : Node("event_node", options) {
    output_ = MakeEventOutbox(*this, "/univision/event/trigger");
    input_ = create_subscription<Trigger>("internal/events", kEvents,
        [this](const Trigger& event) {
          // 事件主键保留来源、会话、帧号和规则，计数事件不关联具体目标。
          auto msg = event;
          msg.event_id = msg.camera_id + "/" + std::to_string(msg.key.session_id)
              + "/" + std::to_string(msg.key.sequence) + "/"
              + std::to_string(msg.key.timestamp_ns) + "/" + msg.rule_id + "/"
              + (msg.track_ids.empty() ? "0" : msg.track_ids.front());
          output_->Push(std::move(msg));
        });
  }

 private:
  std::unique_ptr<EventOutbox> output_;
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
    // 检测框没有轨迹 ID。按输入类型选择话题和绘制选项，避免伪造 ID。
    const bool tracking = declare_parameter<bool>("use_tracking", true);
    render_.track_id = tracking;
    render_.trajectory = tracking;
    tracks_ = create_subscription<Boxes>(
        tracking ? "internal/tracks" : "internal/detections", kResults,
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

  bool DecodeTracks(const Boxes& boxes, std::vector<analytics::Track>* tracks) {
    if (!boxes.paths.empty() && boxes.paths.size() != boxes.boxes.detections.size()) {
      return false;
    }
    for (const auto& det : boxes.boxes.detections) {
      auto& track = tracks->emplace_back();
      if (render_.track_id && !Parse(det.id, &track.id)) return false;
      if (!Decode(det, &track.box)) return false;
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
    auto image = pipeline::Render(ToFrame(*match.frame), tracks, {}, render_);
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
  pipeline::RenderOptions render_;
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
  explicit StreamNode(const Options& options) : Node("stream_node", options) {
    const auto source = declare_parameter<std::string>("source", "annotated");
    config_.url = declare_parameter<std::string>("url", "");
    config_.encoder = declare_parameter<std::string>("encoder", config_.encoder);
    config_.width = declare_parameter<int>("width", 0);
    config_.height = declare_parameter<int>("height", 0);
    config_.fps = declare_parameter<int>("fps", 30);
    config_.bitrate_kbps = declare_parameter<int>(
        "bitrate_kbps", config_.bitrate_kbps);
    config_.gop = declare_parameter<int>("gop", config_.gop);
    config_.capacity = declare_parameter<int>("capacity", config_.capacity);
    config_.transport = declare_parameter<std::string>(
        "transport", config_.transport);
    config_.reconnect = declare_parameter<bool>("reconnect", config_.reconnect);
    config_.reconnect_interval_ms = declare_parameter<int>(
        "reconnect_interval_ms", config_.reconnect_interval_ms);
    if (source != "raw" && source != "annotated") {
      throw std::invalid_argument("Stream source must be raw or annotated");
    }
    // 宽高均为零时跟随输入，指定输出尺寸时必须成对传入。
    if (config_.width < 0 || config_.height < 0 ||
        (config_.width == 0) != (config_.height == 0) ||
        config_.reconnect_interval_ms < 0) {
      throw std::invalid_argument("Invalid stream dimensions or retry interval");
    }
    const char* topic = source == "raw" ? "image_raw" : "image_annotated";
    input_ = create_subscription<Image>(topic, kImages,
        [this](const Image& image) { Submit(image); });
  }

 private:
  void Submit(const Image& image) {
    // 1. 退避期间直接丢帧，不阻塞其他组件或积压旧图。
    if (!Valid(image) || (failed_ && !config_.reconnect) ||
        Clock::now() < retry_at_) return;
    try {
      // 2. 只有编码输出尺寸改变才重新协商，底层异步网络重连由 Stream 负责。
      const cv::Size target = config_.width ? cv::Size(config_.width, config_.height)
                                            : cv::Size(image.width, image.height);
      if (!stream_ || target != output_) {
        stream_.reset();
        auto resolved = config_;
        resolved.width = target.width;
        resolved.height = target.height;
        stream_ = std::make_unique<pipeline::Stream>(resolved);
        output_ = target;
      }
      // 3. 图像借用 ROS 消息内存，推流队列异步消费，必须拥有独立副本。
      cv::Mat view(image.height, image.width, CV_8UC3,
                   const_cast<uint8_t*>(image.data.data()), image.step);
      cv::Mat frame;
      if (view.size() == output_) {
        frame = view.clone();
      } else {
        cv::resize(view, frame, output_);
      }
      stream_->Push(std::move(frame));
      if (failed_) RCLCPP_INFO(get_logger(), "Stream submission resumed");
      failed_ = false;
      delay_ = 1s;
    } catch (const std::exception&) {
      // 4. 不将异常传播到执行器，也不记录可能含凭据的地址。
      const char* stage = stream_ ? "submission" : "initialization";
      stream_.reset();
      failed_ = true;
      if (!config_.reconnect) {
        RCLCPP_ERROR(get_logger(), "Stream %s failed, retry disabled", stage);
        return;
      }
      const auto fixed = std::chrono::milliseconds(config_.reconnect_interval_ms);
      const auto delay = fixed.count() ? fixed : delay_;
      RCLCPP_WARN(get_logger(), "Stream %s failed at %ux%u, retry in %ld ms",
                  stage, image.width, image.height, static_cast<long>(delay.count()));
      retry_at_ = Clock::now() + delay;
      delay_ = std::min(delay_ * 2, 30s);
    }
  }

  pipeline::StreamConfig config_;
  cv::Size output_;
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
    result_topic_ = declare_parameter<bool>("use_tracking", true) ? "tracks" : "detections";
    tracks_ = create_subscription<Array>(result_topic_, kResults,
        [this](const Array&) { track_stats_.Observe(); });
    timer_ = create_wall_timer(1s, [this] {
      // 同一互斥回调组串行更新。按实际窗口长度计算，避免定时器延迟造成偏差。
      const auto end = Clock::now();
      const double seconds = std::chrono::duration<double>(end - start_).count();
      if (seconds <= 0) return;
      Report report;
      report.header.stamp = now();
      AddTopic(report, "image_raw", image_stats_, end, seconds);
      AddTopic(report, result_topic_.c_str(), track_stats_, end, seconds);
      AddResources(report, seconds);
      start_ = end;
      reports_->publish(report);
    });
  }

 private:
  using Status = diagnostic_msgs::msg::DiagnosticStatus;

  std::string result_topic_;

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

RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::DetectionNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::TrackingNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::EventNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::VisualizationNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::StreamNode)
RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::DiagnosticsNode)
