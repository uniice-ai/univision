#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "univision/common/types/detection.h"
#include "univision/common/types/image_frame.h"

namespace uniice::vision::analytics {

struct Point {
  float x, y;
};

// 绘制几何使用原图像素，两个点表示线段，三个及以上表示闭合区域。
using Regions = std::vector<std::vector<Point>>;

enum class State { kActive, kLost, kRemoved };

struct Track {
  uint64_t id;
  core::Detection box;  // 最近一次观测，丢失时不输出预测框。
  State state;
  std::vector<Point> trajectory;  // 原图中心点，最多保留 64 次观测。
  uint64_t duration_ns;
};

struct Event {
  core::FrameKey key;
  uint64_t rule_id, track_id;  // 纯计数规则的轨迹号为零。
  std::string name;
  uint8_t event_type = 0;
  uint8_t severity = 0;
  int class_id = -1;  // 计数事件没有单一类别或置信度。
  float confidence = 0;
  std::string class_name;
};

struct Result {
  bool accepted = false;
  std::vector<Track> tracks;
  std::vector<Event> events;
};

class ITracker {
 public:
  virtual ~ITracker() = default;
  virtual Result Update(const core::FrameKey& key,
                        const std::vector<core::Detection>& boxes) = 0;
  virtual void Reset() = 0;
};

std::unique_ptr<ITracker> MakeByteTracker(uint32_t max_missing = 30);

// 每路相机独占一个实例，串行输入。切换会话时同时清空规则和运动状态。
class Engine {
 public:
  explicit Engine(const std::string& yaml = "events: []",
                  uint32_t max_missing = 30);
  ~Engine();
  const Regions& regions() const;
  Result Update(const core::FrameKey& key,
                const std::vector<core::Detection>& boxes);
  void Reset();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace uniice::vision::analytics
