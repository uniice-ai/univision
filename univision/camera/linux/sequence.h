#pragma once

#include <cstdint>
#include <limits>
#include <optional>

namespace uniice::vision::camera::internal {

// 每个设备流独占一个扩展器，假设两次有效观测间隔小于半个序号空间。
class SequenceExtender {
 public:
  void Reset() { last_.reset(); }

  [[nodiscard]] std::optional<std::uint64_t> Extend(std::uint32_t raw) {
    // 1. 首帧保留驱动原始编号。低 32 位始终等于上一次接受的驱动序号。
    if (!last_) {
      last_ = raw;
      return last_;
    }
    // 2. 无符号差值跨回绕仍保留缺帧间隔。正好半圈时方向不确定。
    const std::uint32_t delta = raw - static_cast<std::uint32_t>(*last_);
    if (delta == 0 || delta >= (std::uint32_t{1} << 31) ||
        *last_ > std::numeric_limits<std::uint64_t>::max() - delta) {
      return std::nullopt;
    }
    *last_ += delta;
    return last_;
  }

 private:
  std::optional<std::uint64_t> last_;
};

}  // namespace uniice::vision::camera::internal
