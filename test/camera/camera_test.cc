#include "univision/camera/camera.h"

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
    *frame = std::move(image);
    return true;
  }
  void Reset() override { available_ = false; }

 private:
  std::uint32_t id_ = 0;
  bool available_ = false;
};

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

}  // namespace
}  // namespace uniice::vision::camera
