#include "camera_node.h"

#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include <gtest/gtest.h>
#include <opencv2/imgcodecs.hpp>
#include <rclcpp/rclcpp.hpp>
#include <sensor_msgs/msg/camera_info.hpp>
#include <sensor_msgs/msg/image.hpp>
#include <univision_msgs/msg/frame.hpp>

#include "univision/camera/camera.h"

namespace uniice::vision::ros {

// DDS 图发现不一定提供历史深度，直接核对三个真实发布者协商后的 QoS。
struct CameraNodeProbe {
  static bool ReplayFinished(const CameraNode& node) {
    return node.replay_timer_ && node.replay_timer_->is_canceled();
  }

  static bool HasCaptureDiagnostics(const CameraNode& node) {
    return node.diagnostic_timer_ || node.diagnostics_;
  }

  static std::array<rclcpp::QoS, 3> PublisherQos(const CameraNode& node) {
    return {node.raw_->get_actual_qos(), node.info_->get_actual_qos(),
            node.frames_->get_actual_qos()};
  }
};

namespace {
using namespace std::chrono_literals;

// 测试只替换采集设备，标定、异步发布、订阅、消息转换均走实际实现。
struct Source {
  camera::CameraConfig config;
  camera::ICamera::FrameCallback deliver;
  std::vector<core::FrameConstPtr> startup;
  camera::CameraStatus state = camera::CameraStatus::kClosed;
  camera::CameraStats stats{};
  int closes = 0;
  int opens = 0;
};

class FakeCamera final : public camera::ICamera {
 public:
  explicit FakeCamera(Source& source) : source_(source) {}

  core::Status Open(const camera::CameraConfig& config) override {
    ++source_.opens;
    source_.config = config;
    source_.state = camera::CameraStatus::kOpened;
    return {};
  }

  core::Status Start(FrameCallback callback) override {
    source_.deliver = std::move(callback);
    source_.state = camera::CameraStatus::kStreaming;
    for (const auto& frame : source_.startup) source_.deliver(frame);
    return {};
  }

  core::Status Stop() override {
    source_.deliver = {};
    source_.state = camera::CameraStatus::kOpened;
    return {};
  }

  core::Status Close() override {
    Stop();
    ++source_.closes;
    source_.state = camera::CameraStatus::kClosed;
    return {};
  }

  camera::CameraStatus GetStatus() const override { return source_.state; }
  camera::CameraStats GetStats() const override { return source_.stats; }

 private:
  Source& source_;
};

std::shared_ptr<core::ImageFrame> MakeFrame() {
  // 首行黑白各一个像素，次行两个红色像素。首部偏移及两行填充必须跳过。
  constexpr std::array<uint8_t, 14> kData = {
      99, 99, 16, 128, 235, 128, 17, 17, 82, 90, 82, 240, 33, 33};
  auto buffer = std::make_shared<core::Buffer>(kData.size());
  std::copy(kData.begin(), kData.end(), buffer->data());
  auto frame = std::make_shared<core::ImageFrame>();
  frame->key = {7, 3, 99, 123456789, core::ClockDomain::kMonotonic};
  frame->format = core::PixelFormat::kYuyv;
  frame->width = frame->height = 2;
  frame->planes.push_back({2, 6, 12});
  frame->buffer = std::move(buffer);
  return frame;
}

class CameraInputTest : public testing::Test {
 protected:
  static void SetUpTestSuite() { rclcpp::init(0, nullptr); }
  static void TearDownTestSuite() { rclcpp::shutdown(); }
};

TEST_F(CameraInputTest, InvalidParametersNeverOpenTheDevice) {
  for (const auto& parameter :
       {rclcpp::Parameter("camera_id", -1), rclcpp::Parameter("width", 7),
        rclcpp::Parameter("height", -1), rclcpp::Parameter("fps", 0),
        rclcpp::Parameter("exposure_100us", 0),
        rclcpp::Parameter("exposure_100us", -1),
        rclcpp::Parameter("exposure_100us", int64_t{2147483648}),
        rclcpp::Parameter("gain", int64_t{-2147483649}),
        rclcpp::Parameter("format", "opaque"),
        rclcpp::Parameter("source_type", "unknown")}) {
    Source source;
    rclcpp::NodeOptions options;
    options.parameter_overrides({parameter});
    EXPECT_THROW(CameraNode(options, std::make_unique<FakeCamera>(source)),
                 std::invalid_argument);
    EXPECT_EQ(source.opens, 0);
  }
}

TEST_F(CameraInputTest, OptionalControlsPreserveZeroAndSignedGain) {
  for (int gain : {0, -5, 42}) {
    Source source;
    rclcpp::NodeOptions options;
    options.parameter_overrides({rclcpp::Parameter("exposure_100us", 125),
                                 rclcpp::Parameter("gain", gain)});
    CameraNode node(options, std::make_unique<FakeCamera>(source));
    EXPECT_EQ(source.opens, 1);
    EXPECT_EQ(source.config.exposure_100us, 125);
    EXPECT_EQ(source.config.gain, gain);
  }
}

TEST_F(CameraInputTest, ReportsCaptureFailuresAndRecoveryWithoutNewFrames) {
  // 1. Start 同步送入三帧，发布线程启动前容量为二的队列必定淘汰一帧。
  Source source;
  auto invalid = MakeFrame();
  invalid->planes.front().size = 1;
  source.startup = {MakeFrame(), invalid, MakeFrame()};
  source.stats.delivered = 3;
  source.stats.invalid_frames = 4;
  source.stats.invalid_sequence = 5;
  source.stats.pool_exhausted = 6;
  source.stats.disconnects = 1;
  source.stats.session_id = 3;
  rclcpp::NodeOptions options;
  options.use_intra_process_comms(true);
  options.parameter_overrides({rclcpp::Parameter("camera_id", 7),
                               rclcpp::Parameter("frame_id", "test_optical")});
  auto publisher = std::make_shared<CameraNode>(
      options, std::make_unique<FakeCamera>(source));

  // 2. 模拟设备断流。通过真实订阅验证诊断不依赖新图像或图像订阅者。
  using Array = diagnostic_msgs::msg::DiagnosticArray;
  using Status = diagnostic_msgs::msg::DiagnosticStatus;
  auto listener = std::make_shared<rclcpp::Node>("capture_listener", options);
  auto received = std::make_shared<Status>();
  auto subscription = listener->create_subscription<Array>(
      "/diagnostics", rclcpp::QoS(10), [received](Array::ConstSharedPtr message) {
        for (const auto& status : message->status) {
          if (status.name == "univision/capture/7") *received = status;
        }
      });
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(listener);
  executor.add_node(publisher);
  const auto wait_for = [&](const std::string& state) {
    const auto deadline = std::chrono::steady_clock::now() + 4s;
    while (received->message != state && std::chrono::steady_clock::now() < deadline) {
      executor.spin_once(50ms);
    }
    return received->message == state;
  };
  source.state = camera::CameraStatus::kRecovering;
  ASSERT_TRUE(wait_for("recovering"));
  EXPECT_EQ(received->level, Status::WARN);
  EXPECT_EQ(received->hardware_id, "test_optical");
  source.state = camera::CameraStatus::kError;
  ASSERT_TRUE(wait_for("error"));
  EXPECT_EQ(received->level, Status::ERROR);

  // 3. 恢复后状态回到正常，同时保留之前的采集故障和发布淘汰计数。
  source.state = camera::CameraStatus::kStreaming;
  source.stats.session_id = 4;
  source.stats.reconnects = 1;
  source.stats.last_recovery_ms = 125;
  ASSERT_TRUE(wait_for("streaming"));
  EXPECT_EQ(received->level, Status::OK);
  std::map<std::string, std::string> values;
  for (const auto& entry : received->values) {
    EXPECT_TRUE(values.emplace(entry.key, entry.value).second);
  }
  EXPECT_EQ(values["session_id"], "4");
  EXPECT_EQ(values["delivered"], "3");
  EXPECT_EQ(values["invalid_frames"], "4");
  EXPECT_EQ(values["invalid_sequence"], "5");
  EXPECT_EQ(values["pool_exhausted"], "6");
  EXPECT_EQ(values["disconnects"], "1");
  EXPECT_EQ(values["reconnects"], "1");
  EXPECT_EQ(values["last_recovery_ms"], "125");
  EXPECT_EQ(values["queue_size"], "0");
  EXPECT_EQ(values["queue_high_watermark"], "2");
  EXPECT_EQ(values["queue_evicted"], "1");
  EXPECT_EQ(values["publish_errors"], "1");
  executor.remove_node(publisher);
  publisher.reset();
  EXPECT_EQ(source.closes, 1);
  EXPECT_FALSE(source.deliver);
}

TEST_F(CameraInputTest, DirectoryPublishesTopLevelImagesOnceAfterDiscovery) {
  // 1. 构建独立测试目录，写入顺序与文件名顺序相反，子目录图片不得参与。
  char path[] = "/tmp/univision-images-XXXXXX";
  ASSERT_NE(mkdtemp(path), nullptr);
  struct TempDirectory {
    std::filesystem::path root;
    ~TempDirectory() {
      std::error_code ignored;
      std::filesystem::remove_all(root, ignored);
    }
  } directory{path};
  ASSERT_TRUE(std::filesystem::create_directory(directory.root / "nested"));
  auto write = [&](const char* name, int value) {
    const cv::Mat image(4, 7, CV_8UC3, cv::Scalar(value, 20, 30));
    return cv::imwrite((directory.root / name).string(), image);
  };
  ASSERT_TRUE(write("02.png", 22));
  ASSERT_TRUE(write("01.png", 11));
  ASSERT_TRUE(write("nested/03.png", 33));

  // 使用有效文件验证设备控制被拒绝，排除文件本身不可读造成的误判。
  for (const auto& control : {rclcpp::Parameter("exposure_100us", 1),
                              rclcpp::Parameter("gain", 0)}) {
    Source unused;
    rclcpp::NodeOptions invalid;
    invalid.parameter_overrides({
        rclcpp::Parameter("source_type", "directory"),
        rclcpp::Parameter("source_path", directory.root.string()), control});
    EXPECT_THROW(CameraNode(invalid, std::make_unique<FakeCamera>(unused)),
                 std::invalid_argument);
    EXPECT_EQ(unused.opens, 0);
  }

  // 2. 在建立订阅前先运行多个定时周期，确保短目录不会被提前消耗。
  Source source;
  rclcpp::NodeOptions options;
  options.use_intra_process_comms(true);
  options.parameter_overrides({
      rclcpp::Parameter("source_type", "directory"),
      rclcpp::Parameter("source_path", directory.root.string()),
      rclcpp::Parameter("camera_id", 9), rclcpp::Parameter("fps", 20)});
  auto publisher = std::make_shared<CameraNode>(
      options, std::make_unique<FakeCamera>(source));
  EXPECT_EQ(source.opens, 0);
  EXPECT_FALSE(CameraNodeProbe::HasCaptureDiagnostics(*publisher));
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(publisher);
  auto deadline = std::chrono::steady_clock::now() + 250ms;
  while (std::chrono::steady_clock::now() < deadline) executor.spin_once(10ms);
  ASSERT_FALSE(CameraNodeProbe::ReplayFinished(*publisher));

  // 3. 通过真实 ROS 订阅核对文件顺序、像素、原始尺寸和独立采集键。
  using Frame = univision_msgs::msg::Frame;
  std::vector<Frame::ConstSharedPtr> received;
  auto listener = std::make_shared<rclcpp::Node>("replay_listener", options);
  auto subscription = listener->create_subscription<Frame>(
      "internal/frames", rclcpp::QoS(2).best_effort(),
      [&](Frame::ConstSharedPtr msg) { received.push_back(msg); });
  executor.add_node(listener);
  deadline = std::chrono::steady_clock::now() + 3s;
  while (!CameraNodeProbe::ReplayFinished(*publisher) &&
         std::chrono::steady_clock::now() < deadline) {
    executor.spin_once(20ms);
  }
  ASSERT_TRUE(CameraNodeProbe::ReplayFinished(*publisher));
  executor.spin_some();
  ASSERT_TRUE(rclcpp::ok());
  ASSERT_EQ(received.size(), 2u);
  for (size_t i = 0; i < received.size(); ++i) {
    const auto& frame = *received[i];
    EXPECT_EQ(frame.key.camera_id, 9u);
    EXPECT_EQ(frame.image.width, 7u);
    EXPECT_EQ(frame.image.height, 4u);
    ASSERT_EQ(frame.image.data.size(), 7u * 4 * 3);
    EXPECT_EQ(frame.image.data[0], (i + 1) * 11);
  }
  EXPECT_EQ(received[1]->key.sequence, received[0]->key.sequence + 1);
  EXPECT_EQ(received[1]->key.timestamp_ns - received[0]->key.timestamp_ns,
            50000000u);
}

TEST_F(CameraInputTest, ConvertsMjpegToBgr) {
  // 1. 用单色图核对解码后的通道次序，允许 JPEG 的舍入误差。
  std::vector<uint8_t> encoded;
  ASSERT_TRUE(cv::imencode(".jpg", cv::Mat(8, 8, CV_8UC3, cv::Scalar(30, 60, 90)),
                           encoded));
  auto frame = MakeFrame();
  auto bytes = std::make_shared<core::Buffer>(encoded.size());
  std::copy(encoded.begin(), encoded.end(), bytes->data());
  frame->buffer = bytes;
  frame->format = core::PixelFormat::kMjpeg;
  frame->width = frame->height = 8;
  frame->planes = {{0, 0, encoded.size()}};

  // 2. 通过实际内部话题读取解码结果，避免直接调用转换函数。
  Source source;
  rclcpp::NodeOptions options;
  options.use_intra_process_comms(true);
  options.parameter_overrides({
      rclcpp::Parameter("format", "mjpeg"), rclcpp::Parameter("camera_id", 7),
      rclcpp::Parameter("width", 8), rclcpp::Parameter("height", 8)});
  auto publisher = std::make_shared<CameraNode>(
      options, std::make_unique<FakeCamera>(source));
  ASSERT_EQ(source.config.format, core::PixelFormat::kMjpeg);
  auto listener = std::make_shared<rclcpp::Node>("mjpeg_listener", options);
  using Frame = univision_msgs::msg::Frame;
  Frame::ConstSharedPtr received;
  auto subscription = listener->create_subscription<Frame>(
      "internal/frames", rclcpp::QoS(2).best_effort(),
      [&](Frame::ConstSharedPtr msg) { received = msg; });
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(listener);
  source.deliver(frame);
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  while (!received && std::chrono::steady_clock::now() < deadline) {
    executor.spin_once(20ms);
  }
  ASSERT_TRUE(received);
  ASSERT_EQ(received->image.data.size(), 8u * 8 * 3);
  EXPECT_EQ(received->image.encoding, "bgr8");
  for (size_t i = 0; i < received->image.data.size(); ++i) {
    EXPECT_NEAR(received->image.data[i], 30 * (1 + i % 3), 2);
  }
}

class CameraNodeTest : public testing::TestWithParam<int> {
 protected:
  static void SetUpTestSuite() { rclcpp::init(0, nullptr); }
  static void TearDownTestSuite() { rclcpp::shutdown(); }

  void SetUp() override {
    char path[] = "/tmp/univision-calibration-XXXXXX.yaml";
    int fd = mkstemps(path, 5);
    ASSERT_GE(fd, 0);
    path_ = path;
    close(fd);
    std::ofstream file(path_);
    file << "image_width: " << GetParam() << R"(
image_height: 2
camera_name: test_optical
camera_matrix:
  rows: 3
  cols: 3
  data: [120, 0, 1, 0, 121, 1, 0, 0, 1]
distortion_model: plumb_bob
distortion_coefficients:
  rows: 1
  cols: 5
  data: [0.1, 0, 0, 0, 0]
rectification_matrix:
  rows: 3
  cols: 3
  data: [1, 0, 0, 0, 1, 0, 0, 0, 1]
projection_matrix:
  rows: 3
  cols: 4
  data: [120, 0, 1, 0, 0, 121, 1, 0, 0, 0, 1, 0]
)";
    file.close();
    ASSERT_TRUE(file);
  }

  void TearDown() override {
    if (!path_.empty()) std::remove(path_.c_str());
  }

  std::string path_;
};

TEST_P(CameraNodeTest, PublishesPaddedYuyvAndRejectsTruncatedPlane) {
  // 1. 强制同一上下文中的进程内通信，不等待网络发现。
  Source source;
  rclcpp::NodeOptions options;
  options.use_intra_process_comms(true);
  options.parameter_overrides({
      rclcpp::Parameter("camera_id", 7), rclcpp::Parameter("width", 2),
      rclcpp::Parameter("height", 2), rclcpp::Parameter("fps", 15),
      rclcpp::Parameter("frame_id", "test_optical"),
      rclcpp::Parameter("camera_info_url", "file://" + path_)});
  auto publisher = std::make_shared<CameraNode>(
      options, std::make_unique<FakeCamera>(source));
  ASSERT_TRUE(source.deliver);
  EXPECT_EQ(source.config.camera_id, 7u);
  EXPECT_EQ(source.config.width, 2u);
  EXPECT_EQ(source.config.height, 2u);
  EXPECT_EQ(source.config.fps, 15u);
  EXPECT_FALSE(source.config.exposure_100us.has_value());
  EXPECT_FALSE(source.config.gain.has_value());
  for (const auto& qos : CameraNodeProbe::PublisherQos(*publisher)) {
    const auto& profile = qos.get_rmw_qos_profile();
    EXPECT_EQ(profile.reliability, RMW_QOS_POLICY_RELIABILITY_BEST_EFFORT);
    EXPECT_EQ(profile.history, RMW_QOS_POLICY_HISTORY_KEEP_LAST);
    EXPECT_EQ(profile.depth, 2u);
  }

  using Raw = sensor_msgs::msg::Image;
  using Info = sensor_msgs::msg::CameraInfo;
  using Frame = univision_msgs::msg::Frame;
  Raw::ConstSharedPtr image;
  Info::ConstSharedPtr calibration;
  Frame::ConstSharedPtr keyed;
  auto listener = std::make_shared<rclcpp::Node>("camera_listener", options);
  const auto qos = rclcpp::QoS(2).best_effort();
  auto raw_sub = listener->create_subscription<Raw>(
      "image_raw", qos, [&](Raw::ConstSharedPtr msg) { image = msg; });
  auto info_sub = listener->create_subscription<Info>(
      "camera_info", qos, [&](Info::ConstSharedPtr msg) { calibration = msg; });
  auto frame_sub = listener->create_subscription<Frame>(
      "internal/frames", qos, [&](Frame::ConstSharedPtr msg) { keyed = msg; });
  rclcpp::executors::SingleThreadedExecutor executor;
  executor.add_node(listener);
  executor.add_node(publisher);

  // 2. 底层缓冲足够但平面仅包含一行，不能读取平面声明之外的字节。
  auto truncated = MakeFrame();
  truncated->key.sequence = 98;
  truncated->planes[0].size = 6;
  source.deliver(truncated);
  auto deadline = std::chrono::steady_clock::now() + 150ms;
  while (std::chrono::steady_clock::now() < deadline) executor.spin_once(10ms);
  EXPECT_FALSE(image || calibration || keyed);

  // 3. 后续完整帧仍可发布，三个 Header 一致，传感器时钟不能冒充 ROS 时间。
  source.deliver(MakeFrame());
  deadline = std::chrono::steady_clock::now() + 3s;
  while ((!image || !calibration || !keyed) &&
         std::chrono::steady_clock::now() < deadline) {
    executor.spin_once(20ms);
  }
  ASSERT_TRUE(image && calibration && keyed);
  EXPECT_EQ(image->header, calibration->header);
  EXPECT_EQ(*image, keyed->image);
  EXPECT_EQ(image->header.frame_id, "test_optical");
  const auto stamp = rclcpp::Time(image->header.stamp).nanoseconds();
  EXPECT_GT(stamp, 0);
  EXPECT_NE(stamp, 123456789);
  EXPECT_EQ(keyed->key.camera_id, 7u);
  EXPECT_EQ(keyed->key.session_id, 3u);
  EXPECT_EQ(keyed->key.sequence, 99u);
  EXPECT_EQ(keyed->key.timestamp_ns, 123456789u);
  EXPECT_EQ(keyed->key.clock_domain,
            static_cast<uint8_t>(core::ClockDomain::kMonotonic));

  // 4. 核对通道顺序和行跨度。YUV 定点转换允许每通道一个灰度级误差。
  EXPECT_EQ(image->encoding, "bgr8");
  EXPECT_EQ(image->width, 2u);
  EXPECT_EQ(image->height, 2u);
  EXPECT_EQ(image->step, 6u);
  constexpr std::array<uint8_t, 12> kExpected = {
      0, 0, 0, 255, 255, 255, 0, 1, 255, 0, 1, 255};
  ASSERT_EQ(image->data.size(), kExpected.size());
  for (size_t i = 0; i < kExpected.size(); ++i) {
    EXPECT_NEAR(image->data[i], kExpected[i], 1) << "byte " << i;
  }
  EXPECT_EQ(calibration->width, 2u);
  EXPECT_EQ(calibration->height, 2u);
  if (GetParam() == 2) {
    EXPECT_DOUBLE_EQ(calibration->k[0], 120);
    EXPECT_DOUBLE_EQ(calibration->k[4], 121);
    EXPECT_EQ(calibration->d.size(), 5u);
  } else {
    EXPECT_DOUBLE_EQ(calibration->k[0], 0);
    EXPECT_TRUE(calibration->d.empty());
  }

  // 5. 节点销毁时关闭设备并断开采集回调。
  executor.remove_node(publisher);
  publisher.reset();
  EXPECT_EQ(source.closes, 1);
  EXPECT_FALSE(source.deliver);
}

INSTANTIATE_TEST_SUITE_P(CalibrationWidth, CameraNodeTest,
                         testing::Values(2, 4));

}  // namespace
}  // namespace uniice::vision::ros
