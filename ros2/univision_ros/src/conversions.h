#pragma once

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string>
#include <vector>

#include <opencv2/imgproc.hpp>
#include <univision_msgs/msg/boxes.hpp>
#include <univision_msgs/msg/event_trigger.hpp>
#include <univision_msgs/msg/frame.hpp>
#include <univision_msgs/msg/track_state_array.hpp>

#include "univision/analytics/analytics.h"

namespace uniice::vision::ros {

using Boxes = univision_msgs::msg::Boxes;
using Frame = univision_msgs::msg::Frame;
using Key = univision_msgs::msg::FrameKey;
using Trigger = univision_msgs::msg::EventTrigger;
using Image = sensor_msgs::msg::Image;
using Array = vision_msgs::msg::Detection2DArray;

inline core::FrameKey ToKey(const Key& key) {
  return {key.camera_id, key.session_id, key.sequence, key.timestamp_ns,
          static_cast<core::ClockDomain>(key.clock_domain)};
}

inline Key ToMessage(const core::FrameKey& key) {
  Key msg;
  msg.camera_id = key.camera_id;
  msg.session_id = key.session_id;
  msg.sequence = key.sequence;
  msg.timestamp_ns = key.timestamp_ns;
  msg.clock_domain = static_cast<uint8_t>(key.clock_domain);
  return msg;
}

inline Image ToImage(const cv::Mat& bgr, const std_msgs::msg::Header& header) {
  Image image;
  image.header = header;
  image.encoding = "bgr8";
  image.width = bgr.cols;
  image.height = bgr.rows;
  image.step = image.width * 3;
  image.data.resize(size_t{image.step} * image.height);
  bgr.copyTo(cv::Mat(bgr.rows, bgr.cols, CV_8UC3, image.data.data()));
  return image;
}

inline bool Valid(const Image& image) {
  return image.encoding == "bgr8" && image.width && image.height &&
         image.width <= 16384 && image.height <= 16384 &&
         image.step >= image.width * 3 &&
         image.data.size() == uint64_t{image.step} * image.height;
}

// ROS 消息的生存期独立于算法内部的只读缓冲，显式复制后再发布。
inline core::ImageFrame ToFrame(const Frame& input) {
  const auto& image = input.image;
  auto buffer = std::make_shared<core::Buffer>(image.data.size());
  std::copy(image.data.begin(), image.data.end(), buffer->data());
  core::ImageFrame frame;
  frame.key = ToKey(input.key);
  frame.width = image.width;
  frame.height = image.height;
  frame.format = core::PixelFormat::kBgr8;
  frame.buffer = buffer;
  frame.planes.push_back({0, image.step, image.data.size()});
  return frame;
}

// 兼容 vision_msgs 的嵌套 Point2D 和早期 geometry_msgs/Pose2D。
template <typename Pose>
auto Center(Pose& pose, int) -> decltype((pose.position)) {
  return pose.position;
}

template <typename Pose>
Pose& Center(Pose& pose, long) {
  return pose;
}

inline void SetDetection(vision_msgs::msg::Detection2D& det,
                         const core::Detection& box, const std::string& id) {
  det.id = id;
  Center(det.bbox.center, 0).x = box.x + box.width / 2;
  Center(det.bbox.center, 0).y = box.y + box.height / 2;
  det.bbox.size_x = box.width;
  det.bbox.size_y = box.height;
  auto& label = det.results.emplace_back().hypothesis;
  label.class_id = std::to_string(box.class_id);
  label.score = box.score;
}

inline void Append(Array* array, const core::Detection& box,
                   const std::string& id = {}) {
  auto& det = array->detections.emplace_back();
  det.header = array->header;
  SetDetection(det, box, id);
}

inline univision_msgs::msg::TrackPath ToPath(const analytics::Track& track) {
  univision_msgs::msg::TrackPath path;
  path.track_id = track.id;
  path.xy.reserve(track.trajectory.size() * 2);
  for (const auto& point : track.trajectory) {
    path.xy.push_back(point.x);
    path.xy.push_back(point.y);
  }
  return path;
}

// 独立状态话题保留丢失和移除记录，不向当前观测话题注入旧坐标。
inline univision_msgs::msg::TrackStateArray ToStates(
    const Boxes& input, const std::vector<analytics::Track>& tracks) {
  using State = univision_msgs::msg::TrackState;
  univision_msgs::msg::TrackStateArray result;
  result.header = input.boxes.header;
  result.key = input.key;
  result.tracks.reserve(tracks.size());
  for (const auto& track : tracks) {
    auto& state = result.tracks.emplace_back();
    state.path = ToPath(track);
    state.duration_ns = track.duration_ns;
    SetDetection(state.last_detection, track.box, std::to_string(track.id));
    switch (track.state) {
      case analytics::State::kActive:
        state.state = State::ACTIVE;
        state.last_detection.header = result.header;
        break;
      case analytics::State::kLost:
        state.state = State::LOST;
        break;
      case analytics::State::kRemoved:
        state.state = State::REMOVED;
        break;
    }
  }
  return result;
}

template <typename T>
bool Parse(const std::string& value, T* result) {
  auto end = value.data() + value.size();
  auto parsed = std::from_chars(value.data(), end, *result);
  return parsed.ec == std::errc{} && parsed.ptr == end;
}

inline bool Decode(const vision_msgs::msg::Detection2D& det,
                   core::Detection* box) {
  if (det.results.empty()) return false;
  const auto& label = det.results.front().hypothesis;
  box->width = det.bbox.size_x;
  box->height = det.bbox.size_y;
  box->x = Center(det.bbox.center, 0).x - box->width / 2;
  box->y = Center(det.bbox.center, 0).y - box->height / 2;
  box->score = label.score;
  return Parse(label.class_id, &box->class_id) && box->class_id >= 0 &&
         box->score >= 0 && box->score <= 1 && box->width > 0 &&
         box->height > 0 && std::isfinite(box->x + box->width) &&
         std::isfinite(box->y + box->height);
}

}  // namespace uniice::vision::ros
