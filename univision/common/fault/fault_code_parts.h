#pragma once

#include <stdexcept>
#include <string>

#include "univision/common/fault/fault_code_types.h"

namespace uniice::vision::core {

namespace fault_codes {
inline constexpr FaultCode kProject = 1;
inline constexpr FaultCode kSubmodule = 1;
inline constexpr FaultCode kSegmentSize = 1000;
inline constexpr FaultCode kUnknownLocalCode = 999;
}  // namespace fault_codes

// 已分配编号不可重排或复用。低 16 位最多容纳 64 个完整业务段。
enum class FaultModule : std::uint16_t {
  kCore = 1,
  kCamera = 2,
  kImage = 3,
  kInference = 4,
  kDetection = 5,
  kTracking = 6,
  kEvent = 7,
  kVisualization = 8,
  kStream = 9,
  kPipeline = 10,
  kRos2 = 11,
  kRuntime = 12,
};

constexpr FaultCode MakeFaultCode(FaultModule module, std::uint32_t local_code) {
  using namespace fault_codes;
  if (module < FaultModule::kCore || module > FaultModule::kRuntime ||
      local_code == 0 || local_code >= kSegmentSize) {
    throw std::invalid_argument("invalid fault module or local code");
  }
  const auto id = static_cast<FaultCode>(module) * kSegmentSize + local_code;
  return (kProject << 24) | (kSubmodule << 16) | id;
}

constexpr FaultCodeParts SplitFaultCode(FaultCode code) {
  return {static_cast<std::uint8_t>(code >> 24),
          static_cast<std::uint8_t>(code >> 16),
          static_cast<std::uint16_t>(code)};
}

std::string FormatFaultCode(FaultCode code);

}  // namespace uniice::vision::core
