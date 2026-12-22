#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

#include "univision/common/types/detection.h"

namespace uniice::vision::testing {

struct BoxError {
  double pixels;
  double confidence;
};

// 比较原图四条边与置信度。多个合法匹配并存时，报告实际选中的完整匹配误差。
inline BoxError CompareBoxes(const std::vector<core::Detection>& expected,
                             const std::vector<core::Detection>& actual,
                             double max_pixels, double max_confidence) {
  // 1. 在建立匹配关系之前检查双方数据，防止 NaN 绕过容差判断。
  if (!std::isfinite(max_pixels) || max_pixels < 0 ||
      !std::isfinite(max_confidence) || max_confidence < 0) {
    throw std::runtime_error("invalid box comparison tolerance");
  }
  const auto count = expected.size();
  if (count != actual.size()) throw std::runtime_error("detection count mismatch");
  const auto valid = [](const core::Detection& box) {
    return box.class_id >= 0 && std::isfinite(box.x) && std::isfinite(box.y) &&
           std::isfinite(box.width) && box.width > 0 &&
           std::isfinite(box.height) && box.height > 0 &&
           box.score >= 0 && box.score <= 1;
  };
  if (!std::all_of(expected.begin(), expected.end(), valid) ||
      !std::all_of(actual.begin(), actual.end(), valid)) {
    throw std::runtime_error("invalid detection");
  }
  const auto error = [&](std::size_t i, std::size_t j) {
    const auto& a = expected[i];
    const auto& b = actual[j];
    const double dx = static_cast<double>(a.x) - b.x;
    const double dy = static_cast<double>(a.y) - b.y;
    const double dw = static_cast<double>(a.width) - b.width;
    const double dh = static_cast<double>(a.height) - b.height;
    return BoxError{std::max({std::abs(dx), std::abs(dy),
                              std::abs(dx + dw), std::abs(dy + dh)}),
                    std::abs(static_cast<double>(a.score) - b.score)};
  };

  // 2. 广度优先寻找增广路径。即便某候选已被占用，也可为原框另找匹配。
  // owner[j] 是实际框 j 对应的期望框，count 表示未匹配。
  std::vector<std::size_t> owner(count, count), match(count, count);
  for (std::size_t root = 0; root < count; ++root) {
    std::vector<std::size_t> pending{root};
    std::vector<std::size_t> parent(count, count);
    std::size_t free_box = count;
    for (std::size_t k = 0; k < pending.size() && free_box == count; ++k) {
      const auto i = pending[k];
      for (std::size_t j = 0; j < count; ++j) {
        if (parent[j] != count || expected[i].class_id != actual[j].class_id) continue;
        const auto diff = error(i, j);
        if (diff.pixels > max_pixels || diff.confidence > max_confidence) continue;
        parent[j] = i;
        if (owner[j] == count) {
          free_box = j;
          break;
        }
        pending.push_back(owner[j]);
      }
    }
    if (free_box == count) {
      throw std::runtime_error("no matching detection within tolerance");
    }
    while (free_box != count) {
      const auto i = parent[free_box];
      owner[free_box] = i;
      std::swap(match[i], free_box);
    }
  }

  // 3. 仅统计最终匹配的误差，增广途中被替换的候选不参与统计。
  BoxError worst{};
  for (std::size_t j = 0; j < count; ++j) {
    const auto diff = error(owner[j], j);
    worst.pixels = std::max(worst.pixels, diff.pixels);
    worst.confidence = std::max(worst.confidence, diff.confidence);
  }
  return worst;
}

}  // namespace uniice::vision::testing
