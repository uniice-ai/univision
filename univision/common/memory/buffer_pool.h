#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace uniice::vision::core {

// 首版仅管理固定长度的主机内存。借出后生产者负责填充有效字节。
class Buffer {
 public:
  explicit Buffer(std::size_t bytes) : bytes_(bytes) {}
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;

  std::uint8_t* data() { return bytes_.data(); }
  const std::uint8_t* data() const { return bytes_.data(); }
  std::size_t size() const { return bytes_.size(); }

 private:
  std::vector<std::uint8_t> bytes_;
};

class BufferPool {
 public:
  // 容量与单块字节数必须为正，否则抛出 std::invalid_argument。
  BufferPool(std::size_t capacity, std::size_t bytes);
  BufferPool(const BufferPool&) = delete;
  BufferPool& operator=(const BufferPool&) = delete;

  // 可并发借用。池耗尽返回空指针，不等待，不清空历史内容。
  // 最后一个引用释放时归还，池已销毁时直接释放。
  [[nodiscard]] std::shared_ptr<Buffer> TryAcquire();
  std::size_t available() const;

 private:
  struct State;
  std::shared_ptr<State> state_;
};

}  // namespace uniice::vision::core
