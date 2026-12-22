#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "univision/common/error/status.h"
#include "univision/common/types/image_frame.h"

namespace uniice::vision::camera {

struct CameraConfig {
  std::uint32_t camera_id = 0;
  std::string device = "/dev/video0";
  std::uint32_t width = 640;
  std::uint32_t height = 480;
  std::uint32_t fps = 30;
  core::PixelFormat format = core::PixelFormat::kYuyv;
  // 未设置时保留设备状态。曝光为 100 微秒的正整数倍，增益使用驱动原始单位。
  std::optional<int> exposure_100us;
  std::optional<int> gain;
};

enum class CameraStatus { kClosed, kOpened, kStreaming, kRecovering, kError };

// 同一实例跨 Stop、Close 累计。一次断流期间可多次尝试，首个有效帧才算恢复。
struct CameraStats {
  std::uint64_t delivered = 0;
  std::uint64_t invalid_frames = 0;
  std::uint64_t invalid_sequence = 0;
  std::uint64_t pool_exhausted = 0;
  std::uint64_t disconnects = 0;
  std::uint64_t reconnects = 0;
  std::uint64_t last_recovery_ms = 0;
  std::uint64_t session_id = 0;
};

// 每台设备由一个实例独占，控制操作由同一外部线程串行调用。
// 回调在该设备的采集线程执行，只应转交帧，不可调用控制操作或销毁实例。
class ICamera {
 public:
  using FrameCallback = std::function<void(core::FrameConstPtr)>;
  virtual ~ICamera() = default;
  virtual core::Status Open(const CameraConfig& config) = 0;
  virtual core::Status Start(FrameCallback callback) = 0;
  virtual core::Status Stop() = 0;
  virtual core::Status Close() = 0;
  virtual CameraStatus GetStatus() const = 0;
  // 可从其他线程或帧回调读取快照，未实现统计的外部相机返回全零。
  virtual CameraStats GetStats() const { return {}; }
};

std::unique_ptr<ICamera> MakeV4L2Camera();

}  // namespace uniice::vision::camera
