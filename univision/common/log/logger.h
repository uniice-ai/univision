#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include "univision/common/log/log_config.h"

namespace uniice::vision::core {

struct LogStats {
  std::uint64_t overruns = 0;
  std::uint64_t suppressed = 0;
  std::uint64_t errors = 0;
  bool fallback_directory = false;
  bool stderr_only = false;
  // errors 的子集，统计后端写入和刷新失败，排除初始化目录降级。
  std::uint64_t write_errors = 0;
};

// 应用统一管理进程内实例。Shutdown 等待已入队的消息处理完毕。
class Logger final {
 public:
  Logger() = delete;
  static bool Init(const LogConfig& config = {});
  static void Shutdown();
  static bool IsInitialized();
  static void Flush();
  static bool SetLevel(LogLevel level);
  static bool SetModuleLevel(std::string_view module, LogLevel level);
  static LogStats GetStats();

  // 先过滤，再在锁外求值。代号防止重启前的消息进入新实例。
  template <typename Format>
  static void Log(LogLevel level, std::string_view module, Format format) noexcept {
    const auto generation = Enabled(level, module);
    if (!generation) return;
    try {
      Write(generation, level, module, format());
    } catch (...) {
      RecordError(generation);
    }
  }

 private:
  static std::uint64_t Enabled(LogLevel level, std::string_view module);
  static void Write(std::uint64_t generation, LogLevel level,
                    std::string_view module, const std::string& message);
  static void RecordError(std::uint64_t generation);
};

}  // namespace uniice::vision::core
