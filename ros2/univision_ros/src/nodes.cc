#include "conversions.h"

#include <chrono>
#include <deque>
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
    out.boxes.header = input.boxes.header;
    for (const auto& track : result.tracks) {
      if (track.state == analytics::State::kActive) {
        Append(&out.boxes, track.box, std::to_string(track.id));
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

// 可视化按完整采集键匹配，两个 Topic 的任一侧都可先到。
class VisualizationNode final : public rclcpp::Node {
 public:
  explicit VisualizationNode(const Options& options)
      : Node("visualization_node", options) {
    annotated_ = create_publisher<Image>("image_annotated", kImages);
    compressed_ = create_publisher<Compressed>("image_annotated/compressed", kImages);
    frames_ = create_subscription<Frame>("internal/frames", kImages,
        [this](Frame::ConstSharedPtr frame) {
          if (!Valid(frame->image)) return;
          auto boxes = Find(pending_boxes_, frame->key);
          if (boxes) Draw(*frame, *boxes);
          else Store(pending_frames_, frame);
        });
    tracks_ = create_subscription<Boxes>("internal/tracks", kResults,
        [this](Boxes::ConstSharedPtr boxes) {
          auto frame = Find(pending_frames_, boxes->key);
          if (frame) Draw(*frame, *boxes);
          else Store(pending_boxes_, boxes);
        });
  }

 private:
  template <typename T>
  using Queue = std::deque<std::pair<Clock::time_point, std::shared_ptr<const T>>>;

  template <typename T>
  void Store(Queue<T>& queue, std::shared_ptr<const T> item) {
    if (queue.size() == 8) queue.pop_front();
    queue.emplace_back(Clock::now(), std::move(item));
  }

  template <typename T>
  std::shared_ptr<const T> Find(Queue<T>& queue, const Key& key) {
    auto now = Clock::now();
    while (!queue.empty() && now - queue.front().first > 500ms) queue.pop_front();
    for (auto it = queue.begin(); it != queue.end(); ++it) {
      if (it->second->key == key) {
        auto item = it->second;
        queue.erase(it);
        return item;
      }
    }
    return {};
  }

  void Draw(const Frame& frame, const Boxes& boxes) {
    if (frame.image.header != boxes.boxes.header) return;
    if (frame.key.session_id < session_ ||
        (frame.key.session_id == session_ && frame.key.sequence <= sequence_)) {
      return;
    }
    std::vector<analytics::Track> tracks;
    for (const auto& det : boxes.boxes.detections) {
      auto& track = tracks.emplace_back();
      if (!Parse(det.id, &track.id) || !Decode(det, &track.box)) return;
      track.state = analytics::State::kActive;
    }
    // 唯一一次绘制，JPEG 与推流复用同一带框图像。
    auto image = pipeline::Render(ToFrame(frame), tracks);
    if (image.empty()) return;
    session_ = frame.key.session_id;
    sequence_ = frame.key.sequence;
    annotated_->publish(ToImage(image, frame.image.header));
    if (compressed_->get_subscription_count()) {
      Compressed msg;
      msg.header = frame.image.header;
      msg.format = "bgr8; jpeg compressed bgr8";
      if (cv::imencode(".jpg", image, msg.data)) compressed_->publish(msg);
    }
  }

  uint64_t session_ = 0;
  uint64_t sequence_ = 0;
  Queue<Frame> pending_frames_;
  Queue<Boxes> pending_boxes_;
  Publisher<Image> annotated_;
  Publisher<Compressed> compressed_;
  Subscription<Frame> frames_;
  Subscription<Boxes> tracks_;
};

class StreamNode final : public rclcpp::Node {
 public:
  explicit StreamNode(const Options& options) : Node("stream_node", options) {
    auto url = declare_parameter<std::string>("url", "");
    auto fps = declare_parameter<int>("fps", 30);
    auto encoder = declare_parameter<std::string>("encoder", "x264enc");
    input_ = create_subscription<Image>("image_annotated", kImages,
        [this, url, fps, encoder](const Image& image) {
          if (!Valid(image)) return;
          if (!stream_) {
            stream_ = std::make_unique<pipeline::Stream>(
                url, image.width, image.height, fps, encoder);
          }
          cv::Mat view(image.height, image.width, CV_8UC3,
                       const_cast<uint8_t*>(image.data.data()), image.step);
          stream_->Push(view.clone());
        });
  }

 private:
  std::unique_ptr<pipeline::Stream> stream_;
  Subscription<Image> input_;
};

class DiagnosticsNode final : public rclcpp::Node {
 public:
  explicit DiagnosticsNode(const Options& options)
      : Node("diagnostics_node", options) {
    reports_ = create_publisher<Report>("/diagnostics", rclcpp::QoS(10).reliable());
    images_ = create_subscription<Image>("image_raw", kImages,
        [this](const Image&) { last_image_ = Clock::now(); });
    tracks_ = create_subscription<Array>("tracks", kResults,
        [this](const Array&) { last_track_ = Clock::now(); });
    timer_ = create_wall_timer(1s, [this] {
      Report report;
      report.header.stamp = now();
      AddStatus(&report, "image_raw", last_image_);
      AddStatus(&report, "tracks", last_track_);
      reports_->publish(report);
    });
  }

 private:
  void AddStatus(Report* report, const std::string& topic, Clock::time_point last) {
    auto& item = report->status.emplace_back();
    item.name = std::string(get_namespace()) + "/" + topic;
    item.hardware_id = get_namespace();
    bool stale = last == Clock::time_point{} || Clock::now() - last > 2s;
    item.level = stale ? item.STALE : item.OK;
    item.message = stale ? "No recent messages" : "Receiving";
  }

  Clock::time_point last_image_{};
  Clock::time_point last_track_{};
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
