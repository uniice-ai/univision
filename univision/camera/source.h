#pragma once

#include <utility>

#include "univision/camera/camera.h"

namespace uniice::vision::camera::internal {

enum class Rejection { kNone, kInvalidFrame, kInvalidSequence, kPoolExhausted };

// 每次建连都要重新协商设备参数，Reset 必须能回收部分初始化的资源。
class Source {
 public:
  virtual ~Source() = default;
  virtual core::Status Configure(const CameraConfig& config) = 0;
  virtual bool StreamOn() = 0;
  // 返回 false 表示断流，true 且帧为空表示本轮未取得有效帧。
  virtual bool Read(std::uint64_t session, core::FrameConstPtr* frame) = 0;
  virtual void Reset() = 0;

  // 仅采集线程在每次 Read 后读取一次。归还驱动缓冲失败时也保留拒绝原因。
  Rejection TakeRejection() {
    return std::exchange(rejection_, Rejection::kNone);
  }

 protected:
  void Reject(Rejection reason) { rejection_ = reason; }

 private:
  Rejection rejection_ = Rejection::kNone;
};

std::unique_ptr<ICamera> MakeCamera(std::unique_ptr<Source> source);

}  // namespace uniice::vision::camera::internal
