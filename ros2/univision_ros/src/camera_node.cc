#include "camera_node.h"

#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>

#include <diagnostic_msgs/msg/diagnostic_status.hpp>
#include <diagnostic_msgs/msg/key_value.hpp>
#include <rclcpp_components/register_node_macro.hpp>

#include "conversions.h"
#include "univision/image/opencv.h"

namespace uniice::vision::ros {
namespace {

// ROS 整数是 64 位。未指定时保留驱动当前设置，不能将合法增益 0 当作未设置。
std::optional<int> DeviceControl(rclcpp::Node& node, const std::string& name) {
  node.declare_parameter(name, rclcpp::ParameterType::PARAMETER_INTEGER);
  rclcpp::Parameter parameter;
  if (!node.get_parameter(name, parameter)) return std::nullopt;
  const auto value = parameter.as_int();
  if (value < std::numeric_limits<int>::min() ||
      value > std::numeric_limits<int>::max()) {
    throw std::invalid_argument(name + " exceeds device control range");
  }
  return static_cast<int>(value);
}

camera::ReplayKind ReplayType(const std::string& type) {
  if (type == "image") return camera::ReplayKind::kImage;
  if (type == "directory") return camera::ReplayKind::kDirectory;
  if (type == "video") return camera::ReplayKind::kVideo;
  throw std::invalid_argument("source_type must be device, directory, image or video");
}

}  // namespace

CameraNode::CameraNode(const rclcpp::NodeOptions& options)
    : CameraNode(options, camera::MakeV4L2Camera()) {}

CameraNode::CameraNode(const rclcpp::NodeOptions& options,
                       std::unique_ptr<camera::ICamera> camera)
    : Node("camera_node", options), camera_(std::move(camera)) {
  // 1. 先验证有符号参数，避免负值被转换成无符号尺寸。
  camera::CameraConfig config;
  config.device = declare_parameter("device", config.device);
  const auto type = declare_parameter<std::string>("source_type", "device");
  const auto path = declare_parameter<std::string>("source_path", "");
  if (!path.empty()) config.device = path;
  const int id = declare_parameter<int>("camera_id", 0);
  const int width = declare_parameter<int>("width", 640);
  const int height = declare_parameter<int>("height", 480);
  const int fps = declare_parameter<int>("fps", 30);
  const auto format = declare_parameter<std::string>("format", "yuyv");
  config.exposure_100us = DeviceControl(*this, "exposure_100us");
  config.gain = DeviceControl(*this, "gain");
  if (type != "device" && (config.exposure_100us || config.gain)) {
    throw std::invalid_argument("exposure_100us and gain require a device input");
  }
  if (config.exposure_100us && *config.exposure_100us <= 0) {
    throw std::invalid_argument("exposure_100us must be positive");
  }
  frame_id_ = declare_parameter<std::string>("frame_id", "front_optical");
  if (id < 0 || frame_id_.empty() || config.device.empty() ||
      fps <= 0 || fps > 1000) {
    throw std::invalid_argument("invalid camera parameters");
  }

  // 2. 先创建所有发布端，再允许采集线程交付只读帧。
  calibration_ = std::make_unique<camera_info_manager::CameraInfoManager>(
      this, frame_id_, declare_parameter<std::string>("camera_info_url", ""));
  const auto qos = rclcpp::QoS(2).best_effort();
  raw_ = create_publisher<Image>("image_raw", qos);
  info_ = create_publisher<sensor_msgs::msg::CameraInfo>("camera_info", qos);
  frames_ = create_publisher<Frame>("internal/frames", qos);

  // 3. 文件回放由执行器逐帧驱动，保留原始尺寸，不走实时采集的淘汰队列。
  if (type != "device") {
    replay_ = std::make_unique<camera::Replay>(ReplayType(type), config.device, id, fps);
    discovery_deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    replay_timer_ = create_wall_timer(
        std::chrono::nanoseconds(1000000000 / fps), [this] { ReplayNext(); });
    return;
  }

  // 4. 只有设备输入才校验 V4L2 的格式和分辨率。
  if (!camera_ || width <= 0 || width > 16384 || height <= 0 || height > 16384 ||
      (format == "yuyv" && width % 2) || (format != "yuyv" && format != "mjpeg")) {
    throw std::invalid_argument("invalid camera parameters");
  }
  config.camera_id = id;
  config.width = width;
  config.height = height;
  config.fps = fps;
  config.format = format == "mjpeg" ? core::PixelFormat::kMjpeg
                                     : core::PixelFormat::kYuyv;
  // 5. 独立墙钟定时器在设备断流时仍能汇报诊断。先创建 ROS 资源，
  // 避免工作线程启动后因构造失败而遗留无法回收的线程。
  diagnostic_name_ = "univision/capture/" + std::to_string(id);
  diagnostics_ = create_publisher<diagnostic_msgs::msg::DiagnosticArray>(
      "/diagnostics", rclcpp::QoS(10));
  diagnostic_timer_ = create_wall_timer(
      std::chrono::seconds(1), [this] { PublishDiagnostics(); });
  auto status = camera_->Open(config);
  if (!status.ok()) throw std::runtime_error(status.message);
  try {
    status = camera_->Start([this](core::FrameConstPtr frame) {
      if (!frame) return;
      if (pending_.Push({std::move(frame), now()}) == core::PushResult::kDroppedOldest) {
        ++evicted_;
      }
    });
    if (!status.ok()) throw std::runtime_error(status.message);
    worker_ = std::thread(&CameraNode::PublishLoop, this);
  } catch (...) {
    camera_->Close();
    pending_.Stop();
    throw;
  }
}

CameraNode::~CameraNode() {
  if (replay_timer_) {
    replay_timer_->cancel();
    return;
  }
  // 先取消诊断采样，再停止生产、排空队列并等待发布线程退出。
  diagnostic_timer_->cancel();
  camera_->Close();
  pending_.Stop();
  worker_.join();
}

void CameraNode::PublishDiagnostics() {
  using Status = diagnostic_msgs::msg::DiagnosticStatus;
  diagnostic_msgs::msg::DiagnosticArray message;
  message.header.stamp = now();
  auto& status = message.status.emplace_back();
  status.name = diagnostic_name_;
  status.hardware_id = frame_id_;

  // 1. 当前状态决定诊断等级，恢复后不因历史断流计数保持告警。
  switch (camera_->GetStatus()) {
    case camera::CameraStatus::kStreaming:
      status.level = Status::OK;
      status.message = "streaming";
      break;
    case camera::CameraStatus::kRecovering:
      status.level = Status::WARN;
      status.message = "recovering";
      break;
    case camera::CameraStatus::kError:
      status.level = Status::ERROR;
      status.message = "error";
      break;
    case camera::CameraStatus::kOpened:
      status.level = Status::WARN;
      status.message = "opened";
      break;
    case camera::CameraStatus::kClosed:
      status.level = Status::ERROR;
      status.message = "closed";
      break;
  }

  // 2. 设备累计计数与发布队列分别采样，无需等待取帧回调或占用图像缓冲。
  const auto add = [&](const char* key, uint64_t value) {
    auto& item = status.values.emplace_back();
    item.key = key;
    item.value = std::to_string(value);
  };
  const auto stats = camera_->GetStats();
  add("session_id", stats.session_id);
  add("delivered", stats.delivered);
  add("invalid_frames", stats.invalid_frames);
  add("invalid_sequence", stats.invalid_sequence);
  add("pool_exhausted", stats.pool_exhausted);
  add("disconnects", stats.disconnects);
  add("reconnects", stats.reconnects);
  add("last_recovery_ms", stats.last_recovery_ms);
  add("queue_size", pending_.size());
  add("queue_high_watermark", pending_.high_watermark());
  add("queue_evicted", evicted_.load());
  add("publish_errors", publish_errors_.load());
  diagnostics_->publish(message);
}

void CameraNode::ReplayNext() {
  // 1. 首帧等待图像订阅者。只等待一次，避免短目录在节点发现期间被读完。
  if (!replay_started_) {
    const bool ready = raw_->get_subscription_count() ||
                       raw_->get_intra_process_subscription_count() ||
                       frames_->get_subscription_count() ||
                       frames_->get_intra_process_subscription_count();
    if (!ready && std::chrono::steady_clock::now() < discovery_deadline_) return;
    if (!ready) RCLCPP_WARN(get_logger(), "Starting replay without image subscribers");
    replay_started_ = true;
  }

  // 2. 每次定时回调只拉取一帧。读完或异常仅停止本路，保留组件宿主。
  try {
    auto frame = replay_->Next();
    if (frame) {
      Publish({std::move(frame), now()});
      return;
    }
    RCLCPP_INFO(get_logger(), "Replay complete, skipped=%lu", replay_->skipped());
  } catch (const std::exception&) {
    RCLCPP_ERROR(get_logger(), "Replay failed, stopping this input");
  }
  replay_timer_->cancel();
  replay_.reset();
}

void CameraNode::PublishLoop() {
  while (auto capture = pending_.WaitPop()) {
    try {
      Publish(*capture);
    } catch (const std::exception& error) {
      ++publish_errors_;
      RCLCPP_WARN_THROTTLE(get_logger(), *get_clock(), 5000,
                           "camera frame rejected: %s", error.what());
    }
  }
  RCLCPP_INFO(get_logger(), "camera queue_evicted=%lu", evicted_.load());
}

void CameraNode::Publish(const Capture& capture) {
  // 1. ROS 时间取采集回调入口，独立保留设备时间戳和时钟域。
  const auto& frame = *capture.frame;
  Frame out;
  out.key = ToMessage(frame.key);
  std_msgs::msg::Header header;
  header.stamp = capture.received;
  header.frame_id = frame_id_;
  out.image = ToImage(image::CopyBgr(frame), header);

  // 2. 不同分辨率的标定不可直接复用。K[0] 为零表示无有效内参。
  auto info = calibration_->getCameraInfo();
  if (info.width != frame.width || info.height != frame.height) {
    info = sensor_msgs::msg::CameraInfo{};
  }
  info.width = frame.width;
  info.height = frame.height;
  info.header = header;
  info_->publish(info);
  raw_->publish(out.image);
  frames_->publish(out);
}

}  // namespace uniice::vision::ros

RCLCPP_COMPONENTS_REGISTER_NODE(uniice::vision::ros::CameraNode)
