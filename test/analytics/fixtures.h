#pragma once

#include "univision/analytics/tracking/types.h"

namespace uniice::vision::analytics {

inline core::FrameKey Key(uint64_t sequence, uint64_t session = 1, uint32_t camera = 0) {
  return {camera, session, sequence, sequence * 1000000, core::ClockDomain::kSensor};
}

inline core::Detection Box(float x, float score = 0.9f) {
  return {x, 0, 10, 10, score, 0};
}

}  // namespace uniice::vision::analytics
