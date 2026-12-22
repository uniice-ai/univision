#include "univision/common/memory/buffer_pool.h"

#include <mutex>
#include <stdexcept>
#include <utility>

namespace uniice::vision::core {

struct BufferPool::State {
  std::mutex mutex;
  std::vector<std::unique_ptr<Buffer>> free;
};

BufferPool::BufferPool(std::size_t capacity, std::size_t bytes)
    : state_(std::make_shared<State>()) {
  if (capacity == 0 || bytes == 0) {
    throw std::invalid_argument("BufferPool dimensions must be positive");
  }
  state_->free.reserve(capacity);
  for (std::size_t i = 0; i < capacity; ++i) {
    state_->free.push_back(std::make_unique<Buffer>(bytes));
  }
}

std::shared_ptr<Buffer> BufferPool::TryAcquire() {
  std::unique_ptr<Buffer> item;
  {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->free.empty()) return {};
    item = std::move(state_->free.back());
    state_->free.pop_back();
  }
  // 控制块分配失败也会调用归还逻辑，因此在锁外构造。
  auto recycle = [weak = std::weak_ptr<State>(state_)](Buffer* ptr) noexcept {
    std::unique_ptr<Buffer> owned(ptr);
    if (auto state = weak.lock()) {
      std::lock_guard<std::mutex> lock(state->mutex);
      state->free.push_back(std::move(owned));
    }
  };
  return std::shared_ptr<Buffer>(item.release(), recycle);
}

std::size_t BufferPool::available() const {
  std::lock_guard<std::mutex> lock(state_->mutex);
  return state_->free.size();
}

}  // namespace uniice::vision::core
