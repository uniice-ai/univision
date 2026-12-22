#pragma once

#include <memory>
#include <string>
#include <vector>

#include "univision/analytics/tracking/types.h"

namespace uniice::vision::analytics {

// 每路相机独占一个规则实例。配置错误抛出 std::invalid_argument。
class EventRules {
 public:
  explicit EventRules(const std::string& yaml = "events: []");
  ~EventRules();
  const Regions& regions() const;

  // 每帧传入完整轨迹快照，ID 非零且帧内唯一。缺省轨迹释放其状态，
  // 短暂遮挡请显式传 kLost，消失事件需传 kRemoved。无历史点时用框中心。
  // 乱序或无效输入返回 accepted=false，不影响先前已确认的状态。
  Result Update(const core::FrameKey& key, std::vector<Track> tracks);
  void Reset();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace uniice::vision::analytics
