#include "univision/common/fault/fault_log.h"

namespace uniice::vision::core::detail {
namespace {

std::string_view LevelName(FaultLevel level) noexcept {
  switch (level) {
    case FaultLevel::kWarn: return "WARN";
    case FaultLevel::kError: return "ERROR";
    case FaultLevel::kFailure: return "FAILURE";
    case FaultLevel::kFault: return "FAULT";
  }
  return "ERROR";
}

}  // namespace

LogLevel FaultLogLevel(FaultLevel level) noexcept {
  switch (level) {
    case FaultLevel::kWarn: return LogLevel::kWarn;
    case FaultLevel::kError:
    case FaultLevel::kFailure: return LogLevel::kError;
    case FaultLevel::kFault: return LogLevel::kCritical;
  }
  return LogLevel::kError;
}

std::string FormatFaultRecord(FaultCode code, const FaultCodeDefinition& info,
                              std::string_view detail) {
  auto record = fmt::format(
      "fault_code={} fault_level={} name=\"{}\" reason=\"{}\" suggestion=\"{}\"",
      FormatFaultCode(code), LevelName(info.level), info.name, info.reason,
      info.suggestion);
  if (!detail.empty()) {
    record += " detail=";
    // 控制字符不能拆分日志行或注入终端控制序列。
    for (unsigned char ch : detail) {
      record += (ch < 0x20 || ch == 0x7f) ? ' ' : static_cast<char>(ch);
    }
  }
  return record;
}

}  // namespace uniice::vision::core::detail
