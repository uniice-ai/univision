#pragma once

#include <cstdint>
#include <string_view>

namespace uniice::vision::core {

using FaultCode = std::uint32_t;
enum class FaultLevel { kWarn, kError, kFailure, kFault };

struct FaultCodeParts {
  std::uint8_t project;
  std::uint8_t submodule;
  std::uint16_t id;
};

struct FaultCodeDefinition {
  FaultCode code;
  FaultLevel level;
  std::string_view name;
  std::string_view reason;
  std::string_view suggestion;
};

}  // namespace uniice::vision::core
