#include "univision/camera/camera.h"

#include <array>
#include <chrono>
#include <future>
#include <memory>
#include <utility>

#include "gtest/gtest.h"
#include "univision/camera/source.h"

namespace uniice::vision::camera {
namespace {

using namespace std::chrono_literals;

// 每次建连只提供一帧后断流，新会话复用同一驱动序号。
class DisconnectingSource final : public internal::Source {
 public:
  core::Status Configure(const CameraConfig& config) override {
    id_ = config.camera_id;
    ++configurations;
    last_config = config;
    return {};
  }
  bool StreamOn() override {
    available_ = true;
    return true;
  }
  bool Read(std::uint64_t session, core::FrameConstPtr* frame) override {
    if (!std::exchange(available_, false)) return false;
    auto image = std::make_shared<core::ImageFrame>();
    image->key = {id_, session, 0, 0, core::ClockDomain::kUnknown};
    auto buffer = std::make_shared<core::Buffer>(1);
    buffer->data()[0] = static_cast<uint8_t>(session);
    image->buffer = std::move(buffer);
    *frame = std::move(image);
    return true;
  }
  void Reset() override { available_ = false; }
  // 只在控制线程 Stop 并回收采集线程后读取。
  int configurations = 0;
  CameraConfig last_config;

 private:
  std::uint32_t id_ = 0;
  bool available_ = false;
};

TEST(CameraTest, ReapplyRequestedControlsOnReconnect) {
  std::promise<void> resumed;
  auto ready = resumed.get_future();
  auto source = std::make_unique<DisconnectingSource>();
  auto* observer = source.get();
  auto camera = internal::MakeCamera(std::move(source));
  CameraConfig request;
  request.exposure_100us = 0;
  EXPECT_FALSE(camera->Open(request).ok());
  EXPECT_EQ(observer->configurations, 0);

  request.exposure_100us = 50;
  request.gain = 0;
  ASSERT_TRUE(camera->Open(request).ok());
  ASSERT_TRUE(camera->Start([&](auto frame) {
    if (frame->key.session_id == 2) resumed.set_value();
  }).ok());
  EXPECT_EQ(ready.wait_for(3s), std::future_status::ready);
  ASSERT_TRUE(camera->Stop().ok());
  EXPECT_GE(observer->configurations, 2);
  EXPECT_EQ(observer->last_config.exposure_100us, 50);
  EXPECT_EQ(observer->last_config.gain, 0);
}

TEST(CameraTest, RejectsBadStateAndInvalidFormat) {
  auto camera = MakeV4L2Camera();
  EXPECT_FALSE(camera->Start([](auto) {}).ok());
  CameraConfig config;
  config.width = 641;
  EXPECT_FALSE(camera->Open(config).ok());
  config.width = 640;
  config.device = "/dev/null";
  EXPECT_FALSE(camera->Open(config).ok());
  EXPECT_EQ(camera->GetStatus(), CameraStatus::kClosed);
  EXPECT_TRUE(camera->Close().ok());
}

TEST(CameraTest, ReconnectIsIndependentOfOtherCameraCallback) {
  std::promise<void> entered;
  auto ready = entered.get_future();
  std::promise<void> unblock;
  auto gate = unblock.get_future().share();
  std::promise<core::FrameConstPtr> recovered;
  auto result = recovered.get_future();

  auto slow = internal::MakeCamera(std::make_unique<DisconnectingSource>());
  auto fast = internal::MakeCamera(std::make_unique<DisconnectingSource>());
  ASSERT_TRUE(slow->Open({}).ok());
  CameraConfig config;
  config.camera_id = 7;
  ASSERT_TRUE(fast->Open(config).ok());
  EXPECT_FALSE(fast->Open(config).ok());
  EXPECT_FALSE(fast->Start({}).ok());
  ASSERT_TRUE(slow->Start([&](auto frame) {
    if (frame->key.session_id == 1) {
      entered.set_value();
      gate.wait_for(5s);
    }
  }).ok());
  EXPECT_EQ(ready.wait_for(1s), std::future_status::ready);
  EXPECT_TRUE(fast->Start([&](auto frame) {
    if (frame->key.session_id == 2) recovered.set_value(frame);
  }).ok());
  auto status = result.wait_for(2s);
  unblock.set_value();
  EXPECT_TRUE(slow->Close().ok());
  EXPECT_TRUE(fast->Stop().ok());
  EXPECT_TRUE(fast->Stop().ok());
  EXPECT_EQ(fast->GetStatus(), CameraStatus::kOpened);
  ASSERT_EQ(status, std::future_status::ready);
  auto frame = result.get();
  EXPECT_EQ(frame->key.camera_id, 7u);
  EXPECT_EQ(frame->key.sequence, 0u);
  EXPECT_TRUE(fast->Start([](auto) {}).ok());
  EXPECT_TRUE(fast->Close().ok());
}

TEST(CameraTest, FourChannelsKeepOldFramesAcrossIndependentReconnects) {
  using Frame = core::FrameConstPtr;
  std::array<std::promise<Frame>, 4> initial;
  std::array<std::promise<Frame>, 4> recovered;
  std::array<std::unique_ptr<ICamera>, 4> cameras;
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  // 1. 四个独立模拟设备同时进入断流恢复，两个会话均从序号零开始。
  for (size_t i = 0; i < cameras.size(); ++i) {
    cameras[i] = internal::MakeCamera(std::make_unique<DisconnectingSource>());
    CameraConfig config;
    config.camera_id = i;
    ASSERT_TRUE(cameras[i]->Open(config).ok());
    ASSERT_TRUE(cameras[i]->Start([&, i](Frame frame) {
      if (frame->key.session_id == 1) initial[i].set_value(frame);
      if (frame->key.session_id == 2) recovered[i].set_value(frame);
    }).ok());
  }
  // 2. 共享同一截止时间，避免逐路等待掩盖恢复延迟。
  for (size_t i = 0; i < cameras.size(); ++i) {
    auto ready = recovered[i].get_future();
    ASSERT_EQ(ready.wait_until(deadline), std::future_status::ready);
    ASSERT_TRUE(cameras[i]->Close().ok());
    auto old = initial[i].get_future().get();
    auto current = ready.get();
    EXPECT_EQ(old->key.camera_id, i);
    EXPECT_EQ(current->key.camera_id, i);
    EXPECT_EQ(old->key.sequence, current->key.sequence);
    EXPECT_EQ(old->buffer->data()[0], 1);
    EXPECT_EQ(current->buffer->data()[0], 2);
    EXPECT_NE(old->buffer, current->buffer);
  }
}

}  // namespace
}  // namespace uniice::vision::camera
