#include "univision/pipeline/stream.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <string>
#include <thread>

#include <gtest/gtest.h>
#include <opencv2/core.hpp>
#include <opencv2/core/version.hpp>
#include <opencv2/videoio.hpp>

extern "C" {
#include <libavformat/avformat.h>
}

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

// RTSP 控制连接始终使用 TCP 8554，媒体包另选 TCP 或 UDP。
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

// 用小块黑白像素写入生产序号。读取块中心，避开有损压缩引起的边缘失真。
constexpr int kBits = 24;
constexpr int kBlock = 16;

cv::Mat MakeFrame(cv::Size size, int level, int sequence) {
  cv::Mat frame(size, CV_8UC3, cv::Scalar::all(level));
  // 平移固定纹理，避开顶部序号。整帧平均亮度仍用于区分重启前后的画面。
  cv::RNG rng(42);
  const int x = (sequence * 4) % (size.width - 192);
  auto patch = frame(cv::Rect(x, size.height - 192, 192, 192));
  rng.fill(patch, cv::RNG::UNIFORM, 0, 256);
  for (int bit = 0; bit < kBits; ++bit) {
    auto block = frame(cv::Rect(bit * kBlock, 0, kBlock, kBlock));
    block.setTo(cv::Scalar::all((sequence >> bit) & 1 ? 240 : 16));
  }
  return frame;
}

// 队列允许丢旧帧，因此要求序号单调递增，允许跳号。
void VerifySequence(const std::string& url, cv::Size size, int level,
                    int* previous) {
  const auto deadline = Clock::now() + 30s;
  do {
    // OpenCV 的 rtsp_transport 由外部脚本设置。旧版由测试进程总超时兜底。
#if CV_VERSION_MAJOR > 4 || (CV_VERSION_MAJOR == 4 && CV_VERSION_MINOR >= 6)
    cv::VideoCapture reader(url, cv::CAP_FFMPEG,
                            {cv::CAP_PROP_OPEN_TIMEOUT_MSEC, 10000,
                             cv::CAP_PROP_READ_TIMEOUT_MSEC, 8000});
#else
    cv::VideoCapture reader(url, cv::CAP_FFMPEG);
#endif
    cv::Mat frame;
    int count = 0;
    while (Clock::now() < deadline && reader.read(frame)) {
      ASSERT_EQ(frame.size(), size);
      ASSERT_EQ(frame.type(), CV_8UC3);
      if (std::abs(cv::mean(frame)[0] - level) >= 12) continue;
      int sequence = 0;
      for (int bit = 0; bit < kBits; ++bit) {
        const cv::Rect center(bit * kBlock + 4, 4, 8, 8);
        if (cv::mean(frame(center))[0] > 128) sequence |= 1 << bit;
      }
      ASSERT_GT(sequence, *previous);
      std::cout << "level=" << level << " sequence=" << sequence << std::endl;
      *previous = sequence;
      if (++count == 3) return;
    }
    std::this_thread::sleep_for(500ms);
  } while (Clock::now() < deadline);
  FAIL() << "No fresh frames at level " << level;
}

// 每次重连都从探测结束后的首个关键帧开始独立计时，RTSP 新会话允许重置时间戳。
void VerifyTiming(const std::string& url, const std::string& transport,
                  cv::Size size, bool hevc, int gop) {
  auto deadline = Clock::now() + 12s;
  // 从申请资源起就接管所有权，断言失败时同时释放字典、包和会话。
  struct Input {
    AVFormatContext* context = avformat_alloc_context();
    AVDictionary* options = nullptr;
    AVPacket* packet = av_packet_alloc();
    ~Input() {
      av_packet_free(&packet);
      avformat_close_input(&context);
      av_dict_free(&options);
    }
  } input;
  auto*& context = input.context;
  ASSERT_NE(context, nullptr);
  ASSERT_NE(input.packet, nullptr);
  context->interrupt_callback = {
      [](void* opaque) -> int {
        return Clock::now() >= *static_cast<Clock::time_point*>(opaque);
      },
      &deadline};
  ASSERT_GE(av_dict_set(&input.options, "rtsp_transport", transport.c_str(), 0), 0);
  ASSERT_GE(avformat_open_input(&context, url.c_str(), nullptr, &input.options), 0);
  ASSERT_EQ(av_dict_get(input.options, "rtsp_transport", nullptr, 0), nullptr);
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
  uint64_t payload_bytes = 0;
  int frames = 0;
  int64_t first = 0;
  int64_t previous = 0;
  while (keyframes < 3 && frames <= 2 * gop) {
    auto* packet = input.packet;
    av_packet_unref(packet);
    ASSERT_GE(av_read_frame(context, packet), 0);
    if (packet->flags & AV_PKT_FLAG_KEY) {
      ASSERT_EQ(frames, keyframes * gop);
      ++keyframes;
    }
    if (keyframes == 0) continue;
    // 左闭右开，第三个关键帧只给出时间终点，不计入前两个 GOP 的负载。
    ASSERT_GT(packet->size, 0);
    if (keyframes < 3) payload_bytes += static_cast<uint64_t>(packet->size);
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
  ASSERT_GT(seconds, 0.0);
  ASSERT_GT(payload_bytes, 0u);
  const double kbps = payload_bytes * 8.0 / (seconds * 1000.0);
  const double fps = (frames - 1) / seconds;
  std::cout << (hevc ? "HEVC " : "H264 ") << size << " transport=" << transport
            << " GOP=" << gop
            << " frames=" << frames
            << " pts_span_s=" << seconds << " fps=" << fps
            << " payload_bytes=" << payload_bytes << " video_kbps=" << kbps
            << std::endl;
  EXPECT_NEAR(fps, 15.0, 1.0);
}

class StreamIntegration : public testing::TestWithParam<cv::Size> {};

TEST_P(StreamIntegration, ReconnectsAfterMediaServerRestart) {
  const char* host = std::getenv("UNIVISION_TEST_MEDIAMTX_HOST");
  if (!host || !*host) GTEST_SKIP() << "requires a disposable MediaMTX server";
  const char* requested = std::getenv("UNIVISION_TEST_TRANSPORT");
  const std::string transport = requested ? requested : "tcp";
  ASSERT_TRUE(transport == "tcp" || transport == "udp")
      << "UNIVISION_TEST_TRANSPORT must be tcp or udp";
  ASSERT_TRUE(WaitForServer(host, true));
  const auto size = GetParam();
  const char* selected = std::getenv("UNIVISION_TEST_ENCODER");
  const std::string encoder = selected ? selected : "x264enc";
  const bool hevc = encoder == "hevc_nvenc";
  const auto id = encoder + "_" + std::to_string(size.height);
  const auto url = std::string("rtsp://") + host + ":8554/univision/" + id;
  const bool custom = size.height == 720;
  const int gop = custom ? 10 : 15;
  std::unique_ptr<Stream> publisher;
  // TCP 1080p 保留旧构造入口，UDP 1080p 只替换传输协议。
  if (custom || transport == "udp") {
    StreamConfig config;
    config.url = url;
    config.width = size.width;
    config.height = size.height;
    config.fps = 15;
    config.encoder = encoder;
    config.transport = transport;
    if (custom) {
      config.bitrate_kbps = 1800;
      config.gop = gop;
      config.capacity = 2;
      config.reconnect_interval_ms = 500;
    }
    publisher = std::make_unique<Stream>(config);
  } else {
    publisher = std::make_unique<Stream>(url, size.width, size.height, 15, encoder);
  }

  // 1. 独立生产者持续推送。主线程真实拉流，收到首帧并验证时序后通知外部重启服务。
  std::atomic<int> level{40};
  std::thread producer([&] {
    int sequence = 0;
    while (const int value = level.load()) {
      publisher->Push(MakeFrame(size, value, ++sequence));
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

  int previous = 0;
  ASSERT_NO_FATAL_FAILURE(VerifySequence(url, size, 40, &previous));
  ASSERT_NO_FATAL_FAILURE(VerifyTiming(url, transport, size, hevc, gop));
  std::cout << "UNIVISION_RESTART_READY " << id << std::endl;

  // 2. 观察真实断开，再恢复同一发布实例并确认新的画面。
  ASSERT_TRUE(WaitForServer(host, false));
  level = 200;
  std::cout << "UNIVISION_SERVER_DOWN " << id << std::endl;
  ASSERT_TRUE(WaitForServer(host, true));
  ASSERT_NO_FATAL_FAILURE(VerifySequence(url, size, 200, &previous));
  ASSERT_NO_FATAL_FAILURE(VerifyTiming(url, transport, size, hevc, gop));
}

INSTANTIATE_TEST_SUITE_P(Resolution, StreamIntegration,
                         testing::Values(cv::Size(1280, 720), cv::Size(1920, 1080)),
                         [](const testing::TestParamInfo<cv::Size>& info) {
                           return "Height" + std::to_string(info.param.height);
                         });

}  // namespace
}  // namespace uniice::vision::pipeline
