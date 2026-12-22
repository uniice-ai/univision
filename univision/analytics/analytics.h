#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "univision/analytics/event/rules.h"
#include "univision/analytics/tracking/tracker.h"

namespace uniice::vision::analytics {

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
