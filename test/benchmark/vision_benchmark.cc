#include "univision/detection/detector.h"

#include <sys/resource.h>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <exception>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgcodecs.hpp>

namespace {
using uniice::vision::core::Buffer;
using uniice::vision::core::Detection;
using uniice::vision::core::ImageFrame;
using uniice::vision::core::PixelFormat;
using uniice::vision::detection::Detector;
using Clock = std::chrono::steady_clock;

int ParseCount(std::string_view text, int minimum) {
  int value = 0;
  const char* end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, value);
  if (result.ec != std::errc{} || result.ptr != end || value < minimum) {
    throw std::invalid_argument("invalid iteration count");
  }
  return value;
}

ImageFrame ReadImage(const char* path) {
  const cv::Mat image = cv::imread(path, cv::IMREAD_COLOR);
  if (image.empty()) throw std::runtime_error("cannot decode input image");
  const auto stride = image.cols * image.elemSize();
  auto buffer = std::make_shared<Buffer>(stride * image.rows);
  cv::Mat target(image.rows, image.cols, CV_8UC3, buffer->data(), stride);
  image.copyTo(target);
  ImageFrame frame;
  frame.width = image.cols;
  frame.height = image.rows;
  frame.format = PixelFormat::kBgr8;
  frame.planes.push_back({0, stride, buffer->size()});
  frame.buffer = std::move(buffer);
  return frame;
}

// 最近秩法。样本量为 100 时 P99 取升序排列的第 99 个样本。
double Percentile(const std::vector<double>& sorted, int percent) {
  const auto rank = (static_cast<uint64_t>(sorted.size()) * percent + 99) / 100;
  return sorted.at(rank - 1);
}

void Run(char** argv) {
  // 1. 只解码一次。加载、解码和预热均不计入单帧延迟。
  const int warmup = ParseCount(argv[4], 0);
  const int iterations = ParseCount(argv[5], 1);
  const auto frame = ReadImage(argv[1]);
  Detector detector;
  const auto loaded = detector.Load(argv[3], argv[2]);
  if (!loaded.ok()) throw std::runtime_error(loaded.message);
  std::vector<Detection> boxes;
  auto detect = [&] {
    const auto status = detector.Detect(frame, &boxes);
    if (!status.ok()) throw std::runtime_error(status.message);
  };
  for (int i = 0; i < warmup; ++i) detect();

  // 2. 串行同步测量完整 Detect，包含预处理、推理、输出回传和 NMS。
  std::vector<double> latency;
  latency.reserve(iterations);
  std::size_t min_count = boxes.max_size();
  std::size_t max_count = 0;
  const auto start = Clock::now();
  for (int i = 0; i < iterations; ++i) {
    const auto before = Clock::now();
    detect();
    const std::chrono::duration<double, std::milli> elapsed = Clock::now() - before;
    latency.push_back(elapsed.count());
    min_count = std::min(min_count, boxes.size());
    max_count = std::max(max_count, boxes.size());
  }
  const std::chrono::duration<double> total = Clock::now() - start;

  // 3. Linux 进程峰值 RSS 包括模型初始化和预热，不包括 GPU 显存。
  rusage usage{};
  if (getrusage(RUSAGE_SELF, &usage) != 0) throw std::runtime_error("getrusage failed");
  std::sort(latency.begin(), latency.end());
  std::cout << std::fixed << std::setprecision(3)
            << "backend=" << argv[3] << " width=" << frame.width
            << " height=" << frame.height << " warmup=" << warmup
            << " iterations=" << iterations
            << " p50_ms=" << Percentile(latency, 50)
            << " p95_ms=" << Percentile(latency, 95)
            << " p99_ms=" << Percentile(latency, 99)
            << " fps=" << iterations / total.count()
            << " detections_min=" << min_count
            << " detections_max=" << max_count
            << " peak_rss_kib=" << usage.ru_maxrss << '\n';
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 6) {
    std::cerr << "usage: vision_benchmark IMAGE MODEL BACKEND WARMUP ITERATIONS\n";
    return 2;
  }
  try {
    Run(argv);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "benchmark failed: " << error.what() << '\n';
    return 1;
  }
}
