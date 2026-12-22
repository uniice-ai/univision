#include <chrono>
#include <thread>
#include <iostream>

#include <opencv2/core.hpp>
#include <opencv2/imgproc.hpp>
#include <opencv2/videoio.hpp>

namespace {

// 固定 bus.jpg 中绿色像素很少，带框画面应额外出现大量绿色线条。
int CountGreen(const cv::Mat& image) {
  cv::Mat mask;
  cv::inRange(image, cv::Scalar(25, 170, 45), cv::Scalar(125, 255, 145), mask);
  return cv::countNonZero(mask);
}

// MediaMTX 启动与两个推流线程重新注册的时间不同，只有建立连接允许重试。
bool Subscribe(const char* url, cv::VideoCapture* reader) {
  for (int attempt = 0; attempt < 20; ++attempt) {
    if (reader->open(url, cv::CAP_FFMPEG)) return true;
    std::this_thread::sleep_for(std::chrono::milliseconds(250));
  }
  return false;
}

}  // namespace

int main() {
  // 1. 两个订阅保持同时打开，交替读取，防止只验证了单路启动。
  cv::VideoCapture raw, annotated;
  if (!Subscribe("rtsp://media:8554/raw", &raw) ||
      !Subscribe("rtsp://media:8554/annotated", &annotated)) return 4;
  for (int i = 0; i < 15; ++i) {
    cv::Mat first, second;
    if (!raw.read(first) || !annotated.read(second)) return 1;
    if (first.size() != cv::Size(810, 1080) || second.size() != first.size()) return 2;

    // 2. 检查原图没有混入框线，且另一路确实经过绘制。
    const int original = CountGreen(first);
    const int overlay = CountGreen(second);
    std::cout << "pair=" << i << " raw_green=" << original
              << " annotated_green=" << overlay << std::endl;
    if (original > 500 || overlay < original + 1000) return 3;
  }
}
