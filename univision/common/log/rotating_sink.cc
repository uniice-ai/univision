#include "univision/common/log/rotating_sink.h"

#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <ctime>
#include <filesystem>
#include <regex>
#include <stdexcept>
#include <system_error>
#include <vector>

#include <spdlog/formatter.h>

namespace uniice::vision::core {
namespace {
namespace fs = std::filesystem;

[[noreturn]] void FileError(const char* operation) {
  throw std::system_error(errno, std::generic_category(), operation);
}

struct ScopedFd {
  int fd;
  ~ScopedFd() {
    if (fd >= 0) ::close(fd);
  }
};

std::string Timestamp() {
  const auto now = std::time(nullptr);
  std::tm local{};
  char stamp[32];
  if (!::localtime_r(&now, &local) ||
      !std::strftime(stamp, sizeof(stamp), "%Y-%m-%d-%H-%M-%S", &local)) {
    throw std::runtime_error("Cannot format log timestamp");
  }
  return stamp;
}

}  // namespace

RotatingSink::RotatingSink(const std::string& directory, const std::string& name,
                           std::size_t max_bytes, std::size_t max_files)
    : directory_(directory),
      name_(name),
      max_bytes_(max_bytes),
      max_files_(max_files) {
  if (max_bytes == 0 || max_files == 0 || name.empty() ||
      name.find_first_of("/\\") != std::string::npos ||
      name.find('\0') != std::string::npos || directory.empty() ||
      directory.find('\0') != std::string::npos) {
    throw std::invalid_argument("Invalid log file settings");
  }
  fs::create_directories(directory_);
  Rotate();
}

void RotatingSink::Rotate() {
  if (file_) flush_();
  // 同一目录的创建和清理串行化，正常写入无需获取目录锁。
  ScopedFd dir{::open(directory_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC)};
  if (dir.fd < 0 || ::flock(dir.fd, LOCK_EX) < 0) FileError("lock log directory");

  const auto prefix = name_ + "_" + Timestamp() + "_" +
                      std::to_string(::getpid()) + "_";
  ScopedFd next{-1};
  do {
    const auto filename = prefix + std::to_string(index_++) + ".log";
    next.fd = ::openat(dir.fd, filename.c_str(),
                       O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0640);
  } while (next.fd < 0 && errno == EEXIST);
  if (next.fd < 0) FileError("create log file");
  if (::flock(next.fd, LOCK_EX | LOCK_NB) < 0) FileError("lock log file");

  auto* stream = ::fdopen(next.fd, "w");
  if (!stream) FileError("open log stream");
  next.fd = -1;  // 文件描述符及独占锁由 FILE 持有直至轮转或销毁。
  file_.reset(stream);
  bytes_ = 0;
  Prune(dir.fd);
}

void RotatingSink::Prune(int directory_fd) {
  static const std::regex suffix(
      R"(_[0-9]{4}(-[0-9]{2}){5}_[0-9]+_[0-9]+\.log)");
  std::vector<std::pair<fs::file_time_type, std::string>> files;
  for (const auto& entry : fs::directory_iterator(directory_)) {
    const auto filename = entry.path().filename().string();
    if (filename.compare(0, name_.size(), name_) != 0 ||
        !std::regex_match(filename.substr(name_.size()), suffix) ||
        !fs::is_regular_file(entry.symlink_status())) {
      continue;
    }
    files.emplace_back(entry.last_write_time(), filename);
  }
  if (files.size() <= max_files_) return;
  std::sort(files.begin(), files.end());
  auto excess = files.size() - max_files_;
  for (const auto& item : files) {
    // 活跃实例优先保留，即使活跃文件数暂时超过上限。
    const char* filename = item.second.c_str();
    ScopedFd candidate{::openat(directory_fd, filename,
                                O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)};
    if (candidate.fd < 0) {
      if (errno == ENOENT) continue;
      FileError("open historical log");
    }
    if (::flock(candidate.fd, LOCK_EX | LOCK_NB) < 0) {
      if (errno == EWOULDBLOCK) continue;
      FileError("lock historical log");
    }
    struct stat info {};
    if (::fstat(candidate.fd, &info) < 0) FileError("inspect historical log");
    if (!S_ISREG(info.st_mode) || info.st_nlink != 1) continue;
    if (::unlinkat(directory_fd, filename, 0) < 0) FileError("remove old log");
    if (--excess == 0) break;
  }
}

void RotatingSink::sink_it_(const spdlog::details::log_msg& message) {
  spdlog::memory_buf_t buffer;
  formatter_->format(message, buffer);
  if (bytes_ && (bytes_ >= max_bytes_ || buffer.size() > max_bytes_ - bytes_)) {
    Rotate();
  }
  const auto written = std::fwrite(buffer.data(), 1, buffer.size(), file_.get());
  bytes_ += written;
  if (written != buffer.size()) FileError("write log");
}

void RotatingSink::flush_() {
  if (std::fflush(file_.get()) != 0) FileError("flush log");
}

}  // namespace uniice::vision::core
