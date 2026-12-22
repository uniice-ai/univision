#pragma once

#include <memory>
#include <string>

#include <opencv2/core/mat.hpp>

namespace uniice::vision::pipeline {

struct StreamConfig {
  std::string url;
  int width = 1280;
  int height = 720;
  int fps = 25;
  std::string encoder = "x264enc";
  int bitrate_kbps = 2500;
  int gop = 0;  // 零表示按帧率取约一秒。
  int capacity = 3;
  bool reconnect = true;
  int reconnect_interval_ms = 0;  // 零表示指数退避。
  std::string transport = "tcp";
};

// 独立的 RTSP 发布端。每个实例独占一条编码管线及其网络会话。
class Stream {
 public:
  explicit Stream(const StreamConfig& config);
  Stream(const std::string& url, int width, int height, int fps,
         const std::string& encoder = "x264enc");
  ~Stream();

  // 共享 OpenCV 持有的图像内存。调用后所有别名必须只读。
  // 借用外部缓冲区时调用者应先 clone()。
  void Push(cv::Mat bgr);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace uniice::vision::pipeline
