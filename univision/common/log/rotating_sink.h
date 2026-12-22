#ifndef UNIVISION_CORE_SRC_LOG_ROTATING_SINK_H_
#define UNIVISION_CORE_SRC_LOG_ROTATING_SINK_H_

#include <cstddef>
#include <cstdio>
#include <memory>
#include <mutex>
#include <string>

#include <spdlog/sinks/base_sink.h>

namespace uniice::vision::core {

// 按格式化后的字节数轮转。超长记录截断并标记，文件末尾保留换行。
class RotatingSink final : public spdlog::sinks::base_sink<std::mutex> {
 public:
  RotatingSink(const std::string& directory, const std::string& name,
               std::size_t max_bytes, std::size_t max_files);

 private:
  void sink_it_(const spdlog::details::log_msg& message) override;
  void flush_() override;
  void Rotate();
  bool ReserveSlot(int directory_fd);

  const std::string directory_;
  const std::string name_;
  const std::size_t max_bytes_;
  const std::size_t max_files_;
  std::size_t index_ = 0;
  std::size_t bytes_ = 0;
  std::unique_ptr<std::FILE, decltype(&std::fclose)> file_{nullptr, std::fclose};
};

}  // namespace uniice::vision::core

#endif  // UNIVISION_CORE_SRC_LOG_ROTATING_SINK_H_
