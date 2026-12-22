#pragma once

#include "univision/common/fault/fault_code_parts.h"

namespace uniice::vision::core {
namespace fault_codes {

inline constexpr auto kConfigReadFailed = MakeFaultCode(FaultModule::kCore, 1);
inline constexpr auto kConfigInvalid = MakeFaultCode(FaultModule::kCore, 2);
inline constexpr auto kLoggingInitFailed = MakeFaultCode(FaultModule::kCore, 3);
inline constexpr auto kLogDirectoryUnavailable = MakeFaultCode(FaultModule::kCore, 4);
inline constexpr auto kLogWriteFailed = MakeFaultCode(FaultModule::kCore, 5);
inline constexpr auto kLogQueueOverflow = MakeFaultCode(FaultModule::kCore, 6);
inline constexpr auto kBufferPoolExhausted = MakeFaultCode(FaultModule::kCore, 7);
inline constexpr auto kBufferAllocationFailed = MakeFaultCode(FaultModule::kCore, 8);
inline constexpr auto kQueueOverflow = MakeFaultCode(FaultModule::kCore, 9);
inline constexpr auto kInvalidFrame = MakeFaultCode(FaultModule::kCore, 10);
inline constexpr auto kInvalidArgument = MakeFaultCode(FaultModule::kCore, 11);
inline constexpr auto kInternalException = MakeFaultCode(FaultModule::kCore, 12);
inline constexpr auto kUnknownCoreFault =
    MakeFaultCode(FaultModule::kCore, kUnknownLocalCode);

}  // namespace fault_codes

// 只读目录。返回的定义具有静态存储期，未登记时返回空指针。
class FaultCodeCatalog {
 public:
  const FaultCodeDefinition* FindFaultCode(FaultCode code) const noexcept;
};

const FaultCodeCatalog& ProjectFaultCodeCatalog() noexcept;
// 未登记时返回 code 为 0 的通用定义。输出日志时保留调用方原始编号。
const FaultCodeDefinition& GetFaultCodeInfo(FaultCode code) noexcept;

}  // namespace uniice::vision::core
