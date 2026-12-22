#include "univision/common/config/config.h"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <initializer_list>
#include <set>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace uniice::vision::core {
namespace {

void CheckMap(const YAML::Node& node,
              std::initializer_list<std::string_view> keys) {
  if (!node.IsMap()) throw std::invalid_argument("expected mapping");
  std::set<std::string> seen;
  for (const auto& item : node) {
    const auto key = item.first.as<std::string>();
    if (!seen.insert(key).second ||
        (keys.size() && std::find(keys.begin(), keys.end(), key) == keys.end())) {
      throw std::invalid_argument("duplicate or unknown key");
    }
  }
}

LogLevel ParseLevel(const YAML::Node& node) {
  static const std::map<std::string, LogLevel> levels = {
      {"trace", LogLevel::kTrace}, {"debug", LogLevel::kDebug},
      {"info", LogLevel::kInfo}, {"warn", LogLevel::kWarn},
      {"error", LogLevel::kError}, {"critical", LogLevel::kCritical}};
  const auto it = levels.find(node.as<std::string>());
  if (it == levels.end()) throw std::invalid_argument("invalid log level");
  return it->second;
}

template <typename T>
void Read(const YAML::Node& node, const char* key, T& value) {
  const auto field = node[key];
  if (!field) return;
  if (!field.IsScalar()) throw std::invalid_argument(std::string(key) + ": expected scalar");
  if constexpr (std::is_same_v<T, std::size_t>) {
    if (field.Scalar().find_first_not_of("0123456789") != std::string::npos) {
      throw std::invalid_argument(std::string(key) + ": expected unsigned integer");
    }
  }
  value = field.as<T>();
}

LogConfig Parse(const YAML::Node& log) {
  CheckMap(log, {"name", "level", "asynchronous", "queue_size", "worker_threads",
                 "flush_interval_seconds", "console", "file", "modules"});
  LogConfig config;
  Read(log, "name", config.name);
  if (log["level"]) config.level = ParseLevel(log["level"]);
  Read(log, "asynchronous", config.asynchronous);
  Read(log, "queue_size", config.queue_size);
  Read(log, "worker_threads", config.worker_threads);
  Read(log, "flush_interval_seconds", config.flush_interval_seconds);
  if (const auto console = log["console"]) {
    CheckMap(console, {"enabled", "color"});
    Read(console, "enabled", config.console_enabled);
    Read(console, "color", config.color);
  }
  if (const auto file = log["file"]) {
    CheckMap(file, {"enabled", "directory", "fallback_directory", "max_size_mb",
                    "max_files"});
    Read(file, "enabled", config.file_enabled);
    Read(file, "directory", config.directory);
    Read(file, "fallback_directory", config.fallback_directory);
    Read(file, "max_size_mb", config.max_size_mb);
    Read(file, "max_files", config.max_files);
  }
  if (const auto modules = log["modules"]) {
    CheckMap(modules, {});
    for (const auto& entry : modules) {
      config.modules.emplace(entry.first.as<std::string>(), ParseLevel(entry.second));
    }
  }
  return config;
}

}  // namespace

Status LoadLogConfig(const std::string& path, LogConfig& output) {
  try {
    const auto root = YAML::LoadFile(path);
    if (!root.IsMap() || !root["logging"]) {
      return {ErrorCode::kInvalidConfig, "Missing logging section"};
    }
    std::size_t sections = 0;
    for (const auto& item : root) {
      if (item.first.as<std::string>() == "logging") ++sections;
    }
    if (sections != 1) return {ErrorCode::kInvalidConfig, "Duplicate logging section"};
    auto config = Parse(root["logging"]);
    if (!config.IsValid()) {
      return {ErrorCode::kInvalidConfig, "Invalid logging settings"};
    }
    output = std::move(config);
    return {};
  } catch (const YAML::BadFile&) {
    return {ErrorCode::kIoError, "Cannot open configuration file"};
  } catch (const YAML::Exception&) {
    // 避免将原始配置内容带入日志。
    return {ErrorCode::kInvalidConfig, "Invalid YAML or field type"};
  } catch (const std::invalid_argument& error) {
    return {ErrorCode::kInvalidConfig, error.what()};
  }
}

}  // namespace uniice::vision::core
