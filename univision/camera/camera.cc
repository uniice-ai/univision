#include "univision/camera/source.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>

namespace uniice::vision::camera::internal {
namespace {

using core::ErrorCode;
using core::Status;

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

 private:
  void Release() {
    source_->Reset();
    configured_ = false;
  }

  void Capture(FrameCallback callback) noexcept {
    try {
      while (!stopping_) {
        // 1. 同一实例跨 Stop 和断线保留会话计数，允许驱动序号从零重启。
        ++session_;
        state_ = CameraStatus::kStreaming;
        while (!stopping_) {
          core::FrameConstPtr frame;
          if (!source_->Read(session_, &frame)) break;
          if (frame && !stopping_) callback(std::move(frame));
        }
        if (stopping_) break;
        // 2. 只重建当前设备，等待期间允许 Stop 立即唤醒。
        state_ = CameraStatus::kRecovering;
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
  std::uint64_t session_ = 0;
  std::thread worker_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::atomic<bool> stopping_{false};
  std::atomic<CameraStatus> state_{CameraStatus::kClosed};
};

}  // namespace

std::unique_ptr<ICamera> MakeCamera(std::unique_ptr<Source> source) {
  return std::make_unique<Camera>(std::move(source));
}

}  // namespace uniice::vision::camera::internal
