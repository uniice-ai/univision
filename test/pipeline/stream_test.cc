#include "univision/pipeline/stream.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cmath>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include <gtest/gtest.h>
#include <opencv2/core.hpp>
#include <opencv2/videoio.hpp>

extern "C" {
#include <libavformat/avformat.h>
}

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

// 测试专用 MediaMTX，使用默认 TCP 端口。服务停止后容器名可能暂时无法解析。
bool Listening(const char* host) {
  addrinfo hints{};
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  addrinfo* addresses = nullptr;
  if (getaddrinfo(host, "8554", &hints, &addresses) != 0) return false;
  std::unique_ptr<addrinfo, decltype(&freeaddrinfo)> owner(addresses, freeaddrinfo);
  const int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
  if (fd < 0) return false;
  bool connected = connect(fd, addresses->ai_addr, addresses->ai_addrlen) == 0;
  // 容器停止时 DNS 可能短暂保留旧地址，限制 SYN 等待时间。
  if (!connected && errno == EINPROGRESS) {
    pollfd pending{fd, POLLOUT, 0};
    int error = 0;
    socklen_t length = sizeof(error);
    connected = poll(&pending, 1, 500) > 0 &&
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) == 0 &&
                error == 0;
  }
  close(fd);
  return connected;
}

bool WaitForServer(const char* host, bool expected) {
  const auto deadline = Clock::now() + 20s;
  do {
    if (Listening(host) == expected) return true;
    std::this_thread::sleep_for(200ms);
  } while (Clock::now() < deadline);
  return false;
}

// 解码后的亮度允许 H.264、H.265 有损误差，重连前后用不同灰度排除缓存旧帧。
bool ReadLevel(const std::string& url, cv::Size size, int level) {
  const auto deadline = Clock::now() + 30s;
  do {
    cv::VideoCapture reader(url, cv::CAP_FFMPEG);
    cv::Mat frame;
    while (Clock::now() < deadline && reader.read(frame)) {
      if (frame.size() == size && frame.type() == CV_8UC3 &&
          std::abs(cv::mean(frame)[0] - level) < 12) return true;
    }
    std::this_thread::sleep_for(500ms);
  } while (Clock::now() < deadline);
  return false;
}

// 每次重连都从探测结束后的首个关键帧开始独立计时，RTSP 新会话允许重置时间戳。
void VerifyTiming(const std::string& url, cv::Size size, bool hevc) {
  AVFormatContext* context = avformat_alloc_context();
  ASSERT_NE(context, nullptr);
  auto deadline = Clock::now() + 12s;
  context->interrupt_callback = {
      [](void* opaque) -> int {
        return Clock::now() >= *static_cast<Clock::time_point*>(opaque);
      },
      &deadline};
  AVDictionary* options = nullptr;
  av_dict_set(&options, "rtsp_transport", "tcp", 0);
  const int opened = avformat_open_input(&context, url.c_str(), nullptr, &options);
  av_dict_free(&options);
  ASSERT_GE(opened, 0);
  struct Input {
    AVFormatContext* context;
    AVPacket* packet;
    ~Input() {
      av_packet_free(&packet);
      avformat_close_input(&context);
    }
  } input{context, av_packet_alloc()};
  ASSERT_NE(input.packet, nullptr);
  // 只统计流信息探测完成后的实时包，排除 FFmpeg 为探测分辨率缓存的包。
  context->flags |= AVFMT_FLAG_NOBUFFER;
  ASSERT_GE(avformat_find_stream_info(context, nullptr), 0);
  ASSERT_EQ(context->nb_streams, 1u);
  const auto* stream = context->streams[0];
  ASSERT_EQ(stream->codecpar->codec_id, hevc ? AV_CODEC_ID_HEVC : AV_CODEC_ID_H264);
  ASSERT_EQ(stream->codecpar->width, size.width);
  ASSERT_EQ(stream->codecpar->height, size.height);

  // 取两个完整 GOP，核对关键帧间隔、帧率和逐帧 PTS。
  int keyframes = 0;
  int frames = 0;
  int64_t first = 0;
  int64_t previous = 0;
  while (keyframes < 3 && frames <= 30) {
    auto* packet = input.packet;
    av_packet_unref(packet);
    ASSERT_GE(av_read_frame(context, packet), 0);
    if (packet->flags & AV_PKT_FLAG_KEY) {
      ASSERT_EQ(frames, keyframes * 15);
      ++keyframes;
    }
    if (keyframes == 0) continue;
    ASSERT_NE(packet->pts, AV_NOPTS_VALUE);
    if (frames == 0) {
      first = packet->pts;
    } else {
      ASSERT_GT(packet->pts, previous);
    }
    previous = packet->pts;
    ++frames;
  }
  ASSERT_EQ(keyframes, 3);
  const double seconds = (previous - first) * av_q2d(stream->time_base);
  const double fps = (frames - 1) / seconds;
  std::cout << (hevc ? "HEVC " : "H264 ") << size << " GOP=15 frames=" << frames
            << " pts_span_s=" << seconds << " fps=" << fps << std::endl;
  EXPECT_NEAR(fps, 15.0, 1.0);
}


class StreamIntegration : public testing::TestWithParam<cv::Size> {};

TEST_P(StreamIntegration, ReconnectsAfterMediaServerRestart) {
  const char* host = std::getenv("UNIVISION_TEST_MEDIAMTX_HOST");
  if (!host || !*host) GTEST_SKIP() << "requires a disposable MediaMTX server";
  ASSERT_TRUE(WaitForServer(host, true));
  const std::string url = std::string("rtsp://") + host + ":8554/univision/test";
  const auto size = GetParam();
  const char* encoder = std::getenv("UNIVISION_TEST_ENCODER");
  const bool hevc = encoder && std::string(encoder) == "hevc_nvenc";
  Stream publisher(url, size.width, size.height, 15, encoder ? encoder : "x264enc");

  // 1. 独立生产者持续推送。主线程真实拉流，收到首帧并验证时序后通知外部重启服务。
  std::atomic<int> level{40};
  std::thread producer([&] {
    while (const int value = level.load()) {
      publisher.Push(cv::Mat(size, CV_8UC3, cv::Scalar::all(value)));
      std::this_thread::sleep_for(50ms);
    }
  });
  struct StopProducer {
    std::atomic<int>& value;
    std::thread& worker;
    ~StopProducer() {
      value = 0;
      worker.join();
    }
  } stop{level, producer};

  ASSERT_TRUE(ReadLevel(url, size, 40));
  ASSERT_NO_FATAL_FAILURE(VerifyTiming(url, size, hevc));
  std::cout << "UNIVISION_RESTART_READY" << std::endl;

  // 2. 观察真实断开，再恢复同一发布实例并确认新的画面。
  ASSERT_TRUE(WaitForServer(host, false));
  level = 200;
  std::cout << "UNIVISION_SERVER_DOWN" << std::endl;
  ASSERT_TRUE(WaitForServer(host, true));
  ASSERT_TRUE(ReadLevel(url, size, 200));
  ASSERT_NO_FATAL_FAILURE(VerifyTiming(url, size, hevc));
}

INSTANTIATE_TEST_SUITE_P(Resolution, StreamIntegration,
                         testing::Values(cv::Size(1280, 720), cv::Size(1920, 1080)),
                         [](const testing::TestParamInfo<cv::Size>& info) {
                           return "Height" + std::to_string(info.param.height);
                         });

}  // namespace
}  // namespace uniice::vision::pipeline
