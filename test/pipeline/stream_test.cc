#include "univision/pipeline/stream.h"

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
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
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;
  const bool connected = connect(fd, addresses->ai_addr, addresses->ai_addrlen) == 0;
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

// 解码后的亮度允许 H.264 有损误差，重连前后用不同灰度排除缓存旧帧。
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

class StreamIntegration : public testing::TestWithParam<cv::Size> {};

TEST_P(StreamIntegration, ReconnectsAfterMediaServerRestart) {
  const char* host = std::getenv("UNIVISION_TEST_MEDIAMTX_HOST");
  if (!host || !*host) GTEST_SKIP() << "requires a disposable MediaMTX server";
  ASSERT_TRUE(WaitForServer(host, true));
  const std::string url = std::string("rtsp://") + host + ":8554/univision/test";
  const auto size = GetParam();
  Stream publisher(url, size.width, size.height, 15);

  // 1. 独立生产者持续推送。主线程真实拉流，收到首帧后通知外部重启服务。
  std::atomic<int> level{40};
  std::thread producer([&] {
    while (const int value = level.load()) {
      publisher.Push(cv::Mat(size, CV_8UC3, cv::Scalar::all(value)));
      std::this_thread::sleep_for(66ms);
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
  std::cout << "UNIVISION_RESTART_READY" << std::endl;

  // 2. 观察真实断开，再恢复同一发布实例并确认新的画面。
  ASSERT_TRUE(WaitForServer(host, false));
  level = 200;
  std::cout << "UNIVISION_SERVER_DOWN" << std::endl;
  ASSERT_TRUE(WaitForServer(host, true));
  ASSERT_TRUE(ReadLevel(url, size, 200));
}

INSTANTIATE_TEST_SUITE_P(Resolution, StreamIntegration,
                         testing::Values(cv::Size(1280, 720), cv::Size(1920, 1080)),
                         [](const testing::TestParamInfo<cv::Size>& info) {
                           return "Height" + std::to_string(info.param.height);
                         });

}  // namespace
}  // namespace uniice::vision::pipeline
