#pragma once

#include <memory>

#include "univision/analytics/tracking/types.h"

namespace uniice::vision::analytics {

class ITracker {
 public:
  virtual ~ITracker() = default;
  virtual Result Update(const core::FrameKey& key,
                        const std::vector<core::Detection>& boxes) = 0;
  virtual void Reset() = 0;
};

std::unique_ptr<ITracker> MakeByteTracker(uint32_t max_missing = 30);

}  // namespace uniice::vision::analytics
