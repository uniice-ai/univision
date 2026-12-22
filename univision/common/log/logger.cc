#include "univision/common/log/logger.h"

#include <spdlog/async_logger.h>
#include <spdlog/details/periodic_worker.h>
#include <spdlog/details/thread_pool.h>
#include <spdlog/sinks/stdout_color_sinks.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <mutex>
#include <vector>

#include "univision/common/log/rotating_sink.h"

namespace uniice::vision::core {
namespace {

using Clock = std::chrono::steady_clock;
using Level = spdlog::level::level_enum;

bool ValidLevel(LogLevel level) {
  return level >= LogLevel::kTrace && level <= LogLevel::kCritical;
}

bool ValidName(std::string_view name) {
  return !name.empty() && name.size() <= 128 &&
         name.find_first_not_of("abcdefghijklmnopqrstuvwxyz"
                                "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-") ==
             std::string_view::npos;
}

struct Repeat {
  Clock::time_point start;
  LogLevel level = LogLevel::kTrace;
  std::string message;
  std::uint64_t count = 0;
};

// 仅本组件持有线程池。后台回调不获取前台锁，不调用全局 spdlog API。
class LogImpl {
 public:
  explicit LogImpl(const LogConfig& options)
      : config(options), level(options.level), modules(options.modules) {
    std::vector<spdlog::sink_ptr> sinks;
    if (config.file_enabled && !Open(config.directory, sinks)) {
      if (Open(config.fallback_directory, sinks)) {
        stats.fallback_directory = true;
      } else {
        stats.stderr_only = true;
        std::fputs("UniVision: file logging unavailable, using stderr\n", stderr);
        sinks.push_back(std::make_shared<spdlog::sinks::stderr_color_sink_mt>());
      }
    }
    if (config.console_enabled && !stats.stderr_only) {
      sinks.push_back(std::make_shared<spdlog::sinks::stdout_color_sink_mt>(
          config.color ? spdlog::color_mode::automatic : spdlog::color_mode::never));
    }
    if (config.asynchronous) {
      // 1. 两池均满时只覆盖本池最旧消息，避免普通日志挤掉错误或阻塞业务。
      // 共用线程安全的出口，文件数和字节预算不变。跨池不保证落盘顺序。
      constexpr std::size_t kMaxErrorQueue = 256;
      auto make_async = [&](std::size_t size, std::size_t workers, auto& target) {
        target = std::make_shared<spdlog::details::thread_pool>(size, workers);
        return std::make_shared<spdlog::async_logger>(
            config.name, sinks.begin(), sinks.end(), target,
            spdlog::async_overflow_policy::overrun_oldest);
      };
      backend = make_async(config.queue_size, config.worker_threads, pool);
      error_backend = make_async(std::min(config.queue_size, kMaxErrorQueue),
                                 1, error_pool);
      // 2. 错误线程写完即刷新，不向保护队列插入可能覆盖错误的刷新指令。
      error_backend->set_level(spdlog::level::err);
      error_backend->flush_on(spdlog::level::err);
      error_backend->set_error_handler([this](const std::string&) { ++write_errors; });
    } else {
      backend = std::make_shared<spdlog::logger>(config.name, sinks.begin(), sinks.end());
    }
    backend->set_level(spdlog::level::trace);
    backend->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%t] [%^%l%$] %v");
    backend->set_error_handler([this](const std::string&) { ++write_errors; });
    timer = std::make_unique<spdlog::details::periodic_worker>(
        [this] { FlushSinks(); }, std::chrono::seconds(config.flush_interval_seconds));
  }

  ~LogImpl() { Stop(); }

  // 前台已摘除实例，不再有生产者。保留两个日志器直到后台线程全部退出。
  void Stop() noexcept {
    if (!backend) return;
    timer.reset();
    stats.overruns = Overruns();
    error_pool.reset();
    pool.reset();
    error_backend.reset();
    for (const auto& [module, repeat] : repeats) {
      if (!repeat.count) continue;
      try {
        // 池已退出，使用同步日志实例发送剩余摘要。
        spdlog::logger summary("summary", backend->sinks().begin(),
                               backend->sinks().end());
        summary.set_error_handler([this](const std::string&) { ++write_errors; });
        summary.warn("[{}] suppressed={}", module, repeat.count);
      } catch (...) {
        ++errors;
      }
    }
    FlushSinks();
    backend.reset();
  }

  LogStats Snapshot() const {
    auto result = stats;
    result.write_errors = write_errors.load();
    result.errors = errors.load() + result.write_errors;
    result.overruns = Overruns();
    return result;
  }

  // 返回是否需要在解锁后额外输出应急消息。
  bool Submit(LogLevel severity, std::string_view module, const std::string& text) {
    const auto now = Clock::now();
    // 每模块只保留最近一条短告警，避免把视频帧或长消息长期留在内存。
    if (severity >= LogLevel::kWarn && text.size() <= 1024) {
      auto& last = repeats[std::string(module)];
      if (last.level == severity && last.message == text &&
          now - last.start < std::chrono::seconds(1)) {
        ++last.count;
        ++stats.suppressed;
        return false;
      }
      if (last.count) backend->warn("[{}] suppressed={}", module, last.count);
      last = {now, severity, text, 0};
    }
    const auto& target = severity >= LogLevel::kError && error_backend
                             ? error_backend : backend;
    target->log(static_cast<Level>(severity), "[{}] {}", module, text);
    if (severity >= LogLevel::kError && !stats.stderr_only &&
        now >= next_emergency) {
      next_emergency = now + std::chrono::seconds(1);
      return true;
    }
    return false;
  }

  const LogConfig config;
  LogLevel level;
  decltype(LogConfig::modules) modules;
  std::atomic<std::uint64_t> errors{0};
  std::atomic<std::uint64_t> write_errors{0};
  std::shared_ptr<spdlog::logger> backend;

 private:
  std::uint64_t Overruns() const {
    if (!pool) return stats.overruns;
    return pool->overrun_counter() + error_pool->overrun_counter();
  }

  bool Open(const std::string& path, std::vector<spdlog::sink_ptr>& sinks) {
    if (path.empty()) return false;
    try {
      sinks.push_back(std::make_shared<RotatingSink>(
          path, config.name, config.max_size_mb * LogConfig::kMiB, config.max_files));
      return true;
    } catch (const std::exception&) {
      ++errors;
      return false;
    }
  }

  void FlushSinks() noexcept {
    for (const auto& sink : backend->sinks()) {
      try {
        sink->flush();
      } catch (...) {
        ++write_errors;
      }
    }
  }

  LogStats stats;
  std::map<std::string, Repeat> repeats;
  Clock::time_point next_emergency{};
  std::shared_ptr<spdlog::details::thread_pool> pool;
  std::shared_ptr<spdlog::details::thread_pool> error_pool;
  std::shared_ptr<spdlog::logger> error_backend;
  std::unique_ptr<spdlog::details::periodic_worker> timer;
};

struct State {
  std::mutex lifecycle;
  std::mutex mutex;
  std::unique_ptr<LogImpl> active;
  std::uint64_t generation = 0;
  LogStats previous;
};

State& Global() {
  static State state;
  return state;
}

}  // namespace

bool LogConfig::IsValid() const {
  return ValidName(name) && ValidLevel(level) && (console_enabled || file_enabled) &&
         queue_size > 0 && queue_size <= 1048576 && worker_threads > 0 &&
         worker_threads <= 64 && flush_interval_seconds > 0 &&
         max_size_mb > 0 && max_size_mb <= kMaxFileMiB &&
         max_files > 0 && max_files <= kMaxFiles &&
         (!file_enabled || (!directory.empty() &&
                            directory.find('\0') == std::string::npos &&
                            fallback_directory.find('\0') == std::string::npos)) &&
         std::all_of(modules.begin(), modules.end(), [](const auto& entry) {
           return ValidName(entry.first) && ValidLevel(entry.second);
         });
}

bool Logger::Init(const LogConfig& config) {
  if (!config.IsValid()) return false;
  auto& state = Global();
  std::lock_guard lifecycle(state.lifecycle);
  std::lock_guard lock(state.mutex);
  if (state.active) return state.active->config == config;
  try {
    state.active = std::make_unique<LogImpl>(config);
    ++state.generation;
    return true;
  } catch (const std::exception&) {
    return false;
  }
}

void Logger::Shutdown() {
  auto& state = Global();
  std::lock_guard lifecycle(state.lifecycle);
  std::unique_ptr<LogImpl> old;
  {
    std::lock_guard lock(state.mutex);
    old = std::move(state.active);
  }
  if (!old) return;
  old->Stop();
  std::lock_guard lock(state.mutex);
  state.previous = old->Snapshot();
}

bool Logger::IsInitialized() {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  return state.active != nullptr;
}

void Logger::Flush() {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  if (state.active) state.active->backend->flush();
}

bool Logger::SetLevel(LogLevel level) {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  if (!state.active || !ValidLevel(level)) return false;
  state.active->level = level;
  return true;
}

bool Logger::SetModuleLevel(std::string_view module, LogLevel level) {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  if (!state.active || !ValidLevel(level) || !ValidName(module)) return false;
  state.active->modules[std::string(module)] = level;
  return true;
}

LogStats Logger::GetStats() {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  return state.active ? state.active->Snapshot() : state.previous;
}

std::uint64_t Logger::Enabled(LogLevel level, std::string_view module) {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  if (!state.active || !ValidLevel(level) || !ValidName(module)) return 0;
  const auto& modules = state.active->modules;
  const auto it = modules.find(module);
  const auto threshold = it == modules.end() ? state.active->level : it->second;
  return level >= threshold ? state.generation : 0;
}

void Logger::Write(std::uint64_t generation, LogLevel level,
                   std::string_view module, const std::string& message) {
  auto& state = Global();
  {
    std::lock_guard lock(state.mutex);
    if (!state.active || state.generation != generation ||
        !state.active->Submit(level, module, message)) {
      return;
    }
  }
  std::fprintf(stderr, "[%s] [%.*s] %.1024s\n",
               level == LogLevel::kCritical ? "CRITICAL" : "ERROR",
               static_cast<int>(module.size()), module.data(), message.c_str());
}

void Logger::RecordError(std::uint64_t generation) {
  auto& state = Global();
  std::lock_guard lock(state.mutex);
  if (state.active && state.generation == generation) ++state.active->errors;
}

}  // namespace uniice::vision::core
