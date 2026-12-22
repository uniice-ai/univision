#include "univision/analytics/analytics.h"

#include <utility>

namespace uniice::vision::analytics {

struct Engine::Impl {
  Impl(const std::string& yaml, uint32_t max_missing)
      : tracker(MakeByteTracker(max_missing)), rules(yaml) {}

  std::unique_ptr<ITracker> tracker;
  EventRules rules;
};

Engine::Engine(const std::string& yaml, uint32_t max_missing)
    : impl_(std::make_unique<Impl>(yaml, max_missing)) {}

Engine::~Engine() = default;

const Regions& Engine::regions() const { return impl_->rules.regions(); }

void Engine::Reset() {
  impl_->tracker->Reset();
  impl_->rules.Reset();
}

Result Engine::Update(const core::FrameKey& key,
                      const std::vector<core::Detection>& boxes) {
  // 1. 被跟踪器拒绝的帧不参与规则判定。
  auto result = impl_->tracker->Update(key, boxes);
  if (!result.accepted) return result;
  // 2. 转移轨迹所有权，避免复制多目标历史点。
  return impl_->rules.Update(key, std::move(result.tracks));
}

}  // namespace uniice::vision::analytics
