#pragma once

#include <array>
#include <cassert>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>

namespace uniice::vision::core {

// 保存最近 N 项，按从旧到新的顺序访问。并发读写由调用方同步。
// 元素被移除或覆盖后，指向该元素的引用失效。
template <typename T, std::size_t N>
class RingBuffer {
  static_assert(N > 0, "RingBuffer capacity must be positive");

 public:
  void push_back(const T& item) { emplace_back(item); }
  void push_back(T&& item) { emplace_back(std::move(item)); }

  template <typename... Args>
  T& emplace_back(Args&&... args) {
    if (!full()) return Append(std::forward<Args>(args)...);

    // 参数可能引用即将被覆盖的队首，先构造新值再释放旧值。
    // 若二次构造抛异常，已移除队首，其余 N-1 项仍可访问。
    T pending(std::forward<Args>(args)...);
    pop_front();
    return Append(std::move_if_noexcept(pending));
  }

  void pop_front(std::size_t n = 1) noexcept {
    while (n > 0 && !empty()) {
      buffer_[head_].reset();
      head_ = (head_ + 1) % N;
      --size_;
      --n;
    }
  }

  T& operator[](std::size_t i) noexcept {
    assert(i < size_);
    return *buffer_[(head_ + i) % N];
  }

  const T& operator[](std::size_t i) const noexcept {
    assert(i < size_);
    return *buffer_[(head_ + i) % N];
  }

  T& at(std::size_t i) {
    if (i >= size_) throw std::out_of_range("RingBuffer index out of range");
    return (*this)[i];
  }

  const T& at(std::size_t i) const {
    if (i >= size_) throw std::out_of_range("RingBuffer index out of range");
    return (*this)[i];
  }

  T& front() { return at(0); }
  const T& front() const { return at(0); }
  T& back() { return at(size_ - 1); }
  const T& back() const { return at(size_ - 1); }

  std::size_t size() const noexcept { return size_; }
  constexpr std::size_t capacity() const noexcept { return N; }
  bool empty() const noexcept { return size_ == 0; }
  bool full() const noexcept { return size_ == N; }
  void clear() noexcept { pop_front(size_); }

 private:
  template <typename... Args>
  T& Append(Args&&... args) {
    auto& slot = buffer_[(head_ + size_) % N];
    T& item = slot.emplace(std::forward<Args>(args)...);
    ++size_;
    return item;
  }

  std::array<std::optional<T>, N> buffer_{};
  std::size_t head_ = 0;  // 最旧元素的物理下标。
  std::size_t size_ = 0;
};

}  // namespace uniice::vision::core
