#pragma once

#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>

#if __has_include(<camera_info_manager/camera_info_manager.hpp>)
#include <camera_info_manager/camera_info_manager.hpp>
#else
#include <camera_info_manager/camera_info_manager.h>
#endif
#include <diagnostic_msgs/msg/diagnostic_array.hpp>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/camera_info.hpp>
#include <sensor_msgs/msg/image.hpp>
#include <univision_msgs/msg/frame.hpp>

#include "univision/camera/camera.h"
#include "univision/camera/replay.h"
#include "univision/common/concurrency/bounded_queue.h"

namespace uniice::vision::ros {

class CameraNode final : public rclcpp::Node {
 public:
  explicit CameraNode(const rclcpp::NodeOptions& options);
  CameraNode(const rclcpp::NodeOptions& options,
             std::unique_ptr<camera::ICamera> camera);
  ~CameraNode() override;

 private:
  friend struct CameraNodeProbe;
  struct Capture {
    core::FrameConstPtr frame;
    builtin_interfaces::msg::Time received;
  };

  void PublishLoop();
  void PublishDiagnostics();
  void ReplayNext();
  void Publish(const Capture& capture);

  std::string frame_id_;
  std::unique_ptr<camera_info_manager::CameraInfoManager> calibration_;
  rclcpp::Publisher<sensor_msgs::msg::Image>::SharedPtr raw_;
  rclcpp::Publisher<sensor_msgs::msg::CameraInfo>::SharedPtr info_;
  rclcpp::Publisher<univision_msgs::msg::Frame>::SharedPtr frames_;
  core::BoundedQueue<Capture> pending_{2};
  std::atomic<uint64_t> evicted_{0};
  std::atomic<uint64_t> publish_errors_{0};
  std::string diagnostic_name_;
  rclcpp::Publisher<diagnostic_msgs::msg::DiagnosticArray>::SharedPtr diagnostics_;
  rclcpp::TimerBase::SharedPtr diagnostic_timer_;
  std::unique_ptr<camera::ICamera> camera_;
  std::thread worker_;
  std::unique_ptr<camera::Replay> replay_;
  std::chrono::steady_clock::time_point discovery_deadline_;
  bool replay_started_ = false;
  rclcpp::TimerBase::SharedPtr replay_timer_;
};

}  // namespace uniice::vision::ros
