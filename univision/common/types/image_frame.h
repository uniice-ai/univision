#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include "univision/common/memory/buffer_pool.h"

namespace uniice::vision::core {

enum class ClockDomain { kUnknown, kSensor, kSystem, kMonotonic };
enum class PixelFormat {
  kUnknown, kRgb8, kBgr8, kGray8, kNv12, kNv21, kYuyv, kMjpeg
};
enum class MemoryType { kHost };

// 所有偏移、行跨度和有效长度均以字节为单位。
struct ImagePlane {
  std::size_t offset = 0;
  std::size_t stride = 0;
  std::size_t size = 0;
};

// 每次重连递增 session_id。时间戳仅在同一时钟域且同源时可比较。
struct FrameKey {
  std::uint32_t camera_id = 0;
  std::uint64_t session_id = 0;
  std::uint64_t sequence = 0;
  std::uint64_t timestamp_ns = 0;
  ClockDomain clock_domain = ClockDomain::kUnknown;
};

struct ImageFrame {
  FrameKey key;
  std::uint64_t receive_monotonic_ns = 0;
  std::uint32_t width = 0;
  std::uint32_t height = 0;
  PixelFormat format = PixelFormat::kUnknown;
  MemoryType memory_type = MemoryType::kHost;
  std::shared_ptr<const Buffer> buffer;
  std::vector<ImagePlane> planes;

  // 只检查存储范围，具体格式的尺寸及平面约束由采集适配器校验。
  bool HasValidPlaneBounds() const {
    if (!buffer || planes.empty()) return false;
    for (const auto& plane : planes) {
      if (plane.size == 0 || plane.offset > buffer->size() ||
          plane.size > buffer->size() - plane.offset) {
        return false;
      }
    }
    return true;
  }
};

// 发布后生产者不得继续通过可写别名修改帧或缓冲。
using FrameConstPtr = std::shared_ptr<const ImageFrame>;

}  // namespace uniice::vision::core
