#include "univision/camera/source.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>

namespace uniice::vision::camera::internal {
namespace {

using core::ErrorCode;
using core::Status;
using Clock = std::chrono::steady_clock;

class Camera final : public ICamera {
 public:
  explicit Camera(std::unique_ptr<Source> source) : source_(std::move(source)) {}
  ~Camera() override { Close(); }

  Status Open(const CameraConfig& config) override {
    if (state_ != CameraStatus::kClosed || config.device.empty() ||
        !config.width || !config.height || !config.fps ||
        (config.exposure_100us && *config.exposure_100us <= 0)) {
      return {ErrorCode::kInvalidConfig, "Invalid camera configuration or state"};
    }
    config_ = config;
    auto status = source_->Configure(config_);
    if (!status.ok()) {
      source_->Reset();
      return status;
    }
    configured_ = true;
    state_ = CameraStatus::kOpened;
    return {};
  }

  Status Start(FrameCallback callback) override {
    if (state_ != CameraStatus::kOpened || !callback) {
      return {ErrorCode::kInvalidConfig, "Expected opened camera and callback"};
    }
    // 1. Stop 已释放设备，重新启动时按上次参数重新协商。
    if ((!configured_ && !source_->Configure(config_).ok()) ||
        !source_->StreamOn()) {
      Release();
      return {ErrorCode::kIoError, "Camera stream startup failed"};
    }
    // 2. 成功取流后再启动工作线程，失败时回滚到可重试状态。
    stopping_ = false;
    state_ = CameraStatus::kStreaming;
    try {
      worker_ = std::thread(&Camera::Capture, this, std::move(callback));
    } catch (const std::system_error& error) {
      Release();
      state_ = CameraStatus::kOpened;
      return {ErrorCode::kIoError, error.what()};
    }
    return {};
  }

  Status Stop() override {
    if (!worker_.joinable()) return {};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    wake_.notify_one();
    worker_.join();
    Release();
    state_ = CameraStatus::kOpened;
    return {};
  }

  Status Close() override {
    Stop();
    if (configured_) Release();
    state_ = CameraStatus::kClosed;
    return {};
  }

  CameraStatus GetStatus() const override { return state_.load(); }

  CameraStats GetStats() const override {
    std::lock_guard<std::mutex> lock(mutex_);
    return stats_;
  }

 private:
  void Release() {
    source_->Reset();
    configured_ = false;
  }

  // 只在锁内更新计数，设备 I/O 和外部回调均在锁外进行。
  void RecordRejection(Rejection reason) {
    switch (reason) {
      case Rejection::kInvalidFrame: ++stats_.invalid_frames; break;
      case Rejection::kInvalidSequence: ++stats_.invalid_sequence; break;
      case Rejection::kPoolExhausted: ++stats_.pool_exhausted; break;
      case Rejection::kNone: break;
    }
  }

  void Capture(FrameCallback callback) noexcept {
    // 恢复窗口只属于本次 Start，主动 Stop 后重新启动不算断流恢复。
    std::optional<Clock::time_point> disconnected;
    try {
      while (!stopping_) {
        // 1. 同一实例跨 Stop 和断线保留会话计数，允许驱动序号从零重启。
        std::uint64_t session;
        {
          std::lock_guard<std::mutex> lock(mutex_);
          session = ++stats_.session_id;
        }
        while (!stopping_) {
          core::FrameConstPtr frame;
          const bool connected = source_->Read(session, &frame);
          {
            std::lock_guard<std::mutex> lock(mutex_);
            RecordRejection(source_->TakeRejection());
            if (stopping_) return;
            // 2. 重新打开设备但未收到有效帧时，保留首次断流时间。
            if (!connected) {
              if (!disconnected) {
                disconnected = Clock::now();
                ++stats_.disconnects;
                state_ = CameraStatus::kRecovering;
              }
              break;
            }
            if (!frame) continue;
            if (disconnected) {
              stats_.last_recovery_ms =
                  std::chrono::duration_cast<std::chrono::milliseconds>(
                      Clock::now() - *disconnected).count();
              ++stats_.reconnects;
              disconnected.reset();
              state_ = CameraStatus::kStreaming;
            }
            ++stats_.delivered;
          }
          callback(std::move(frame));
        }
        if (stopping_) break;
        // 3. 只重建当前设备，等待期间允许 Stop 立即唤醒。
        do {
          source_->Reset();
          std::unique_lock<std::mutex> lock(mutex_);
          if (wake_.wait_for(lock, std::chrono::milliseconds(250),
                             [this] { return stopping_.load(); })) return;
          lock.unlock();
        } while (!source_->Configure(config_).ok() || !source_->StreamOn());
      }
    } catch (...) {
      // 回调异常不可跨越线程边界，交由控制线程检查状态并 Stop。
      source_->Reset();
      state_ = CameraStatus::kError;
    }
  }

  std::unique_ptr<Source> source_;
  CameraConfig config_;
  bool configured_ = false;
  CameraStats stats_;
  std::thread worker_;
  mutable std::mutex mutex_;
  std::condition_variable wake_;
  std::atomic<bool> stopping_{false};
  std::atomic<CameraStatus> state_{CameraStatus::kClosed};
};

}  // namespace

std::unique_ptr<ICamera> MakeCamera(std::unique_ptr<Source> source) {
  return std::make_unique<Camera>(std::move(source));
}

}  // namespace uniice::vision::camera::internal
