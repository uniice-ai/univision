#include "univision/pipeline/event/outbox.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>

#include <fmt/format.h>
#include <yaml-cpp/yaml.h>

namespace uniice::vision::pipeline {
namespace {

struct File {
  int fd;
  ~File() {
    if (fd >= 0) close(fd);
  }
};

// 规则名和类别名来自 YAML，保留 UTF-8，转义控制字符以保证每条事件只有一行。
std::string Escape(const std::string& text) {
  std::string out;
  for (unsigned char c : text) {
    if (c < 32) {
      out += fmt::format("\\u{:04x}", c);
    } else {
      if (c == '"' || c == '\\') out += '\\';
      out += static_cast<char>(c);
    }
  }
  return out;
}

std::string Serialize(const analytics::Event& event) {
  const auto& key = event.key;
  if (!std::isfinite(event.confidence)) throw std::invalid_argument("invalid confidence");
  return fmt::format(
      R"({{"camera_id":{},"session_id":{},"sequence":{},"timestamp_ns":{},)"
      R"("clock_domain":{},"rule_id":{},"track_id":{},"name":"{}",)"
      R"("event_type":{},"severity":{},"class_id":{},"class_name":"{}","confidence":{}}})"
      "\n",
      key.camera_id, key.session_id, key.sequence, key.timestamp_ns,
      static_cast<int>(key.clock_domain), event.rule_id, event.track_id,
      Escape(event.name), event.event_type, event.severity, event.class_id,
      Escape(event.class_name), event.confidence);
}

Delivery Append(const std::string& path, const analytics::Event& event) {
  const auto line = Serialize(event);
  // 1. 只写普通文件。每条记录重新打开，允许运维在记录之间重命名归档。
  File file{open(path.c_str(), O_CREAT | O_RDWR | O_APPEND | O_NOFOLLOW |
                                  O_CLOEXEC | O_NONBLOCK, 0600)};
  if (file.fd < 0 || flock(file.fd, LOCK_EX | LOCK_NB) != 0) return Delivery::kRetry;
  struct stat info {};
  if (fstat(file.fd, &info) != 0 || !S_ISREG(info.st_mode)) return Delivery::kRetry;
  // 2. 拒绝在残缺行后追加。上次崩溃留下的尾部交给使用者检查。
  if (info.st_size) {
    char tail;
    if (pread(file.fd, &tail, 1, info.st_size - 1) != 1 || tail != '\n') {
      return Delivery::kRetry;
    }
  }
  ssize_t count;
  do {
    count = write(file.fd, line.data(), line.size());
  } while (count < 0 && errno == EINTR);
  if (count <= 0) return Delivery::kRetry;
  // 3. 部分写或同步失败时无法确认结果，不覆盖原数据，也不自动重放。
  if (static_cast<std::size_t>(count) != line.size() || fdatasync(file.fd) != 0) {
    return Delivery::kUncertain;
  }
  return Delivery::kCommitted;
}

}  // namespace

std::unique_ptr<EventOutbox> MakeEventOutbox(const YAML::Node& root) {
  const auto node = root["event_output"];
  if (!node) return nullptr;
  std::size_t sections = 0;
  for (const auto& item : root) {
    if (item.first.as<std::string>() == "event_output") ++sections;
  }
  if (sections != 1 || !node.IsMap()) throw std::invalid_argument("invalid event_output");
  std::set<std::string> keys;
  for (const auto& pair : node) {
    const auto key = pair.first.as<std::string>();
    if ((key != "path" && key != "capacity") || !keys.insert(key).second) {
      throw std::invalid_argument("unexpected event_output key");
    }
  }
  const auto path = node["path"].as<std::string>();
  if (path.find('\0') != std::string::npos ||
      std::filesystem::path(path).extension() != ".jsonl") {
    throw std::invalid_argument("expected .jsonl event path");
  }
  const auto capacity = node["capacity"] ? node["capacity"].as<std::size_t>() : 128;
  return std::make_unique<EventOutbox>(capacity, [path](const analytics::Event& event) {
    return Append(path, event);
  });
}

}  // namespace uniice::vision::pipeline
