#pragma once

#include <cstdio>
#include <string>
#include <utility>

#include "univision/common/fault/fault_codes.h"
#include "univision/common/log/log.h"

namespace uniice::vision::core::detail {

// 列表初始化允许末尾逗号，使 C++17 的单参数宏也能延迟求值。
struct FaultDetail {
  FaultDetail() = default;
  template <typename... Args>
  explicit FaultDetail(fmt::format_string<Args...> pattern, Args&&... args)
      : text(fmt::format(pattern, std::forward<Args>(args)...)) {}
  std::string text;
};

LogLevel FaultLogLevel(FaultLevel level) noexcept;
std::string FormatFaultRecord(FaultCode code, const FaultCodeDefinition& info,
                              std::string_view detail);

template <typename Format>
void LogFault(FaultCode code, std::string_view module, Format format) noexcept {
  const auto& info = GetFaultCodeInfo(code);
  const auto record = [&]() {
    try {
      return FormatFaultRecord(code, info, format().text);
    } catch (...) {
      return FormatFaultRecord(code, info, "format_error");
    }
  };
  if (Logger::IsInitialized()) {
    Logger::Log(FaultLogLevel(info.level), module, record);
    return;
  }
  // 启动失败及关闭后的统计只能走 stderr，不在这里初始化日志系统。
  try {
    std::fprintf(stderr, "[%.*s] %s\n", static_cast<int>(module.size()),
                 module.data(), record().c_str());
  } catch (...) {
    std::fprintf(stderr, "fault_code=0x%08X\n", static_cast<unsigned>(code));
  }
}

}  // namespace uniice::vision::core::detail

// 额外上下文只允许传入已脱敏字段。
#define UV_DETAIL_LOG_FAULT(code, ...)                                    \
  ::uniice::vision::core::detail::LogFault(                               \
      (code), UNIVISION_LOG_MODULE, [&]() {                               \
        return ::uniice::vision::core::detail::FaultDetail{__VA_ARGS__};  \
      })
#define UV_LOG_FAULT(...) UV_DETAIL_LOG_FAULT(__VA_ARGS__, )

#ifndef UNIVISION_LOG_DISABLE_SHORT_MACROS
#ifdef LOG_FAULT
#error "Conflicting LOG_FAULT. Define UNIVISION_LOG_DISABLE_SHORT_MACROS and use UV_LOG_FAULT."
#else
#define LOG_FAULT(...) UV_LOG_FAULT(__VA_ARGS__)
#endif
#endif
