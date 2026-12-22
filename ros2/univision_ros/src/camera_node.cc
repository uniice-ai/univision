#include "camera_node.h"

#include <stdexcept>
#include <utility>

#include <rclcpp_components/register_node_macro.hpp>

#include "conversions.h"
#include "univision/inference/opencv.h"

namespace uniice::vision::ros {

CameraNode::CameraNode(const rclcpp::NodeOptions& options)
    : CameraNode(options, camera::MakeV4L2Camera()) {}

CameraNode::CameraNode(const rclcpp::NodeOptions& options,
                       std::unique_ptr<camera::ICamera> camera)
    : Node("camera_node", options), camera_(std::move(camera)) {
  // 1. 先验证有符号参数，避免负值被转换成无符号尺寸。
  camera::CameraConfig config;
  config.device = declare_parameter("device", config.device);
  const int id = declare_parameter<int>("camera_id", 0);
  const int width = declare_parameter<int>("width", 640);
  const int height = declare_parameter<int>("height", 480);
  const int fps = declare_parameter<int>("fps", 30);
  const auto format = declare_parameter<std::string>("format", "yuyv");
  frame_id_ = declare_parameter<std::string>("frame_id", "front_optical");
  if (!camera_ || id < 0 || frame_id_.empty() || config.device.empty() ||
      width <= 0 || width > 16384 || height <= 0 || height > 16384 ||
      fps <= 0 || fps > 1000 || (format == "yuyv" && width % 2) ||
      (format != "yuyv" && format != "mjpeg")) {
    throw std::invalid_argument("invalid camera parameters");
  }
  config.camera_id = id;
  config.width = width;
  config.height = height;
  config.fps = fps;
  config.format = format == "mjpeg" ? core::PixelFormat::kMjpeg
                                     : core::PixelFormat::kYuyv;

  // 2. 先创建所有发布端，再允许采集线程交付只读帧。
  calibration_ = std::make_unique<camera_info_manager::CameraInfoManager>(
      this, frame_id_, declare_parameter<std::string>("camera_info_url", ""));
  const auto qos = rclcpp::QoS(2).best_effort();
  raw_ = create_publisher<Image>("image_raw", qos);
  info_ = create_publisher<sensor_msgs::msg::CameraInfo>("camera_info", qos);
  frames_ = create_publisher<Frame>("internal/frames", qos);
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
  // 先停止生产，再排空队列。等待发布线程退出后才能释放 ROS 发布端。
  camera_->Close();
  pending_.Stop();
  worker_.join();
}

void CameraNode::PublishLoop() {
  while (auto capture = pending_.WaitPop()) {
    try {
      Publish(*capture);
    } catch (const std::exception& error) {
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
  out.image = ToImage(inference::CopyBgr(frame), header);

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
