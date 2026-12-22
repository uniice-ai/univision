#include "univision/camera/replay.h"

#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

#include <gtest/gtest.h>
#include <opencv2/imgcodecs.hpp>
#include <opencv2/videoio.hpp>

namespace uniice::vision::camera {
namespace {
namespace fs = std::filesystem;

class ReplayTest : public testing::Test {
 protected:
  void SetUp() override {
    // 使用 CTest 工作目录下的独占子目录，并发测试不会互相覆盖。
    char pattern[] = "replay-XXXXXX";
    ASSERT_NE(mkdtemp(pattern), nullptr);
    root_ = pattern;
  }

  void TearDown() override {
    if (root_.empty()) return;
    std::error_code error;
    fs::remove_all(root_, error);
    EXPECT_FALSE(error) << error.message();
  }

  std::string File(const std::string& name) const {
    return (root_ / name).string();
  }

  fs::path root_;
};

void CheckFrame(const core::FrameConstPtr& frame, std::uint64_t sequence,
                std::uint64_t timestamp, int width, int height) {
  ASSERT_TRUE(frame);
  EXPECT_EQ(frame->key.camera_id, 7u);
  EXPECT_EQ(frame->key.session_id, 1u);
  EXPECT_EQ(frame->key.sequence, sequence);
  EXPECT_EQ(frame->key.timestamp_ns, timestamp);
  EXPECT_EQ(frame->key.clock_domain, core::ClockDomain::kSensor);
  EXPECT_GT(frame->receive_monotonic_ns, 0u);
  EXPECT_EQ(frame->format, core::PixelFormat::kBgr8);
  EXPECT_EQ(frame->width, static_cast<unsigned>(width));
  EXPECT_EQ(frame->height, static_cast<unsigned>(height));
  ASSERT_TRUE(frame->HasValidPlaneBounds());
  ASSERT_EQ(frame->planes.size(), 1u);
  EXPECT_EQ(frame->planes[0].offset, 0u);
  EXPECT_EQ(frame->planes[0].stride, width * 3u);
  EXPECT_EQ(frame->planes[0].size, width * height * 3u);
}

TEST_F(ReplayTest, DirectorySortsNamesAndSkipsInvalidOrNestedEntries) {
  // 逆序创建，文件名 10 排在 2 之前。相同画面采用两种尺寸。
  const cv::Scalar color(12, 34, 56);
  ASSERT_TRUE(cv::imwrite(File("2.png"), cv::Mat(4, 6, CV_8UC3, color)));
  ASSERT_TRUE(cv::imwrite(File("10.PNG"), cv::Mat(8, 12, CV_8UC3, color)));
  ASSERT_TRUE(cv::imwrite(File("3.png"), cv::Mat(2, 3, CV_8UC3, color)));
  fs::rename(File("3.png"), File("3"));
  std::ofstream(File("0.jpg")) << "damaged image";
  std::ofstream(File("11.png")) << "damaged image";
  std::ofstream(File("notes.txt")) << "not an image";
  fs::create_directory(File("nested"));
  fs::copy_file(File("2.png"), File("nested/1.png"));

  for (auto kind : {ReplayKind::kDirectory, ReplayKind::kAuto}) {
    Replay source(kind, root_.string(), 7, 0);
    EXPECT_EQ(source.fps(), 30u);
    ASSERT_NO_FATAL_FAILURE(CheckFrame(source.Next(), 0, 0, 12, 8));
    ASSERT_NO_FATAL_FAILURE(CheckFrame(source.Next(), 1, 33333333, 6, 4));
    ASSERT_NO_FATAL_FAILURE(CheckFrame(source.Next(), 2, 66666666, 3, 2));
    EXPECT_FALSE(source.Next());
    EXPECT_FALSE(source.Next());
    EXPECT_EQ(source.skipped(), 2u);
  }
}

TEST_F(ReplayTest, SingleImageOutlivesReaderAndPreservesBgr) {
  const auto file = File("color.png");
  ASSERT_TRUE(cv::imwrite(file, cv::Mat(3, 5, CV_8UC3, cv::Scalar(15, 32, 91))));
  for (auto kind : {ReplayKind::kImage, ReplayKind::kAuto}) {
    core::FrameConstPtr retained;
    {
      Replay source(kind, file, 7, 25);
      EXPECT_EQ(source.fps(), 25u);
      retained = source.Next();
      EXPECT_FALSE(source.Next());
      EXPECT_EQ(source.skipped(), 0u);
    }
    ASSERT_NO_FATAL_FAILURE(CheckFrame(retained, 0, 0, 5, 3));
    EXPECT_EQ(retained->buffer->data()[0], 15);
    EXPECT_EQ(retained->buffer->data()[1], 32);
    EXPECT_EQ(retained->buffer->data()[2], 91);
  }
  EXPECT_THROW(Replay(ReplayKind::kVideo, file, 7, 0), std::exception);
  EXPECT_THROW(Replay(ReplayKind::kDirectory, file, 7, 0), std::exception);
}

TEST_F(ReplayTest, RejectsEmptyOrInvalidLocalSources) {
  EXPECT_THROW(Replay(ReplayKind::kDirectory, root_.string(), 7, 0), std::exception);
  EXPECT_THROW(Replay(ReplayKind::kAuto, "", 7, 0), std::exception);
  EXPECT_THROW(Replay(ReplayKind::kAuto, File("absent"), 7, 0), std::exception);
  EXPECT_THROW(Replay(ReplayKind::kVideo, "rtsp://example.invalid/camera", 7, 0),
               std::exception);
  std::ofstream(File("broken.jpg")) << "invalid";
  EXPECT_THROW(Replay(ReplayKind::kImage, File("broken.jpg"), 7, 0), std::exception);
  EXPECT_THROW(Replay(ReplayKind::kAuto, root_.string(), 7, 0), std::exception);
}

TEST_F(ReplayTest, VideoUsesFractionalRateUnlessOverridden) {
  // 1. 本地生成 12.5 fps 的视频。用灰度区分帧，并容忍 MJPG 有损编码。
  const auto file = File("sample.avi");
  const int codec = cv::VideoWriter::fourcc('M', 'J', 'P', 'G');
  cv::VideoWriter writer(file, cv::CAP_FFMPEG, codec, 12.5, cv::Size(64, 48));
  ASSERT_TRUE(writer.isOpened());
  for (int level : {30, 100, 170}) {
    writer.write(cv::Mat(48, 64, CV_8UC3, cv::Scalar::all(level)));
  }
  writer.release();

  // 2. 源时间戳保留小数帧率，显式配置覆盖帧率。保留首帧检查解码器复用。
  for (unsigned fps : {0u, 25u}) {
    Replay source(fps ? ReplayKind::kAuto : ReplayKind::kVideo, file, 7, fps);
    EXPECT_EQ(source.fps(), fps ? 25u : 13u);
    const auto period = fps ? 40000000u : 80000000u;
    auto first = source.Next();
    ASSERT_NO_FATAL_FAILURE(CheckFrame(first, 0, 0, 64, 48));
    for (unsigned i = 1; i < 3; ++i) {
      const auto current = source.Next();
      ASSERT_NO_FATAL_FAILURE(CheckFrame(current, i, i * period, 64, 48));
      EXPECT_NE(current->buffer, first->buffer);
      EXPECT_GE(current->receive_monotonic_ns, first->receive_monotonic_ns);
      EXPECT_NEAR(current->buffer->data()[0], 30 + 70 * i, 5);
    }
    EXPECT_FALSE(source.Next());
    EXPECT_FALSE(source.Next());
    EXPECT_NEAR(first->buffer->data()[0], 30, 5);
  }
}

}  // namespace
}  // namespace uniice::vision::camera
