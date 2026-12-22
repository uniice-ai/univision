#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "univision/common/types/image_frame.h"

namespace uniice::vision::camera {

enum class ReplayKind { kImage, kDirectory, kVideo, kAuto };

// 单线程本地回放。构造时预读首帧，输入不可用或无有效帧时抛出异常。
// 不按墙钟等待，调用者可自行控制消费速度。
class Replay {
 public:
  Replay(ReplayKind kind, const std::string& path, std::uint32_t camera_id,
         std::uint32_t fps);
  ~Replay();

  // 返回的 BGR8 帧独立持有存储，读完后始终返回空指针。
  core::FrameConstPtr Next();

  // 供整数配置使用。自动帧率模式下，帧时间戳仍按原始小数帧率计算。
  std::uint32_t fps() const;
  // 已跳过的损坏图片数量，不包含目录中的非图像文件。
  std::uint64_t skipped() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace uniice::vision::camera
