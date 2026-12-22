#pragma once

#include <cstddef>
#include <map>
#include <string>
#include <tuple>

namespace uniice::vision::core {

enum class LogLevel { kTrace, kDebug, kInfo, kWarn, kError, kCritical };

// 日志库只接受值对象，配置文件由应用层解析。
struct LogConfig {
  std::string name = "univision";
  LogLevel level = LogLevel::kInfo;
  bool asynchronous = true;
  std::size_t queue_size = 8192;
  std::size_t worker_threads = 1;
  int flush_interval_seconds = 3;
  bool console_enabled = true;
  bool color = true;
  bool file_enabled = true;
  std::string directory = "./logs";
  std::string fallback_directory = "./temp_logs";
  std::size_t max_size_mb = 20;
  std::size_t max_files = 10;
  std::map<std::string, LogLevel, std::less<>> modules;

  bool IsValid() const;
  bool operator==(const LogConfig& other) const {
    const auto fields = [](const LogConfig& c) {
      return std::tie(c.name, c.level, c.asynchronous, c.queue_size,
                      c.worker_threads, c.flush_interval_seconds,
                      c.console_enabled, c.color, c.file_enabled, c.directory,
                      c.fallback_directory, c.max_size_mb, c.max_files, c.modules);
    };
    return fields(*this) == fields(other);
  }
};

}  // namespace uniice::vision::core
