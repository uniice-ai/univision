// 在独立容器读取 RTSP，无需访问 DDS 或相机。以底图序号核对恢复后的新鲜度。
#include <chrono>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include <opencv2/videoio.hpp>

namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

int Sequence(const cv::Mat& frame) {
  if (frame.size() != cv::Size(320, 240) || frame.type() != CV_8UC3) return 0;
  // 原始帧目标框位置为黑色。压缩有损，只检查绿色通道明显占优。
  auto pixel = frame.at<cv::Vec3b>(120, 120);
  if (pixel[1] < 130 || pixel[1] - pixel[2] < 40) return 0;
  int sequence = 0;
  for (int bit = 0; bit < 16; ++bit) {
    if (frame.at<cv::Vec3b>(216, 8 + bit * 16)[0] > 128) sequence |= 1 << bit;
  }
  return sequence;
}

bool Receive(std::ofstream& log, const std::string& phase, int floor) {
  // 1. 限时建立会话，首轮读取必须在媒体服务停止前成功。
  auto deadline = Clock::now() + 30s;
  const std::vector<int> options = {
      cv::CAP_PROP_OPEN_TIMEOUT_MSEC, 10000, cv::CAP_PROP_READ_TIMEOUT_MSEC, 8000};
  int count = 0;
  while (Clock::now() < deadline) {
    cv::VideoCapture reader;
    if (!reader.open("rtsp://media:8554/sync", cv::CAP_FFMPEG, options)) {
      std::this_thread::sleep_for(500ms);
      continue;
    }
    cv::Mat frame;
    while (Clock::now() < deadline && reader.read(frame)) {
      int seq = Sequence(frame);
      if (seq <= floor) continue;
      floor = seq;
      log << phase << ' ' << seq << std::endl;
      if (++count == 3) {
        std::ofstream(phase) << seq;
        if (phase == "after") return true;
        // 2. 保持同一客户端连接直至服务停止导致读取中断。
        while (Clock::now() < deadline && reader.read(frame)) {}
        return Clock::now() < deadline;
      }
    }
  }
  return false;
}
}  // namespace

int main() {
  std::ofstream log("decoded");
  if (!Receive(log, "before", 0)) return 1;
  // 3. 等待编排脚本确认停服期间的帧号，再检查新连接是否收到新图。
  int floor = 0;
  auto deadline = Clock::now() + 15s;
  while (!(std::ifstream("resume") >> floor)) {
    if (Clock::now() > deadline) return 2;
    std::this_thread::sleep_for(100ms);
  }
  return Receive(log, "after", floor) ? 0 : 3;
}
