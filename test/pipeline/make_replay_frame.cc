#include <algorithm>
#include <exception>
#include <filesystem>
#include <iostream>
#include <stdexcept>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

namespace {
constexpr int kWidth = 1920;
constexpr int kHeight = 1080;

void MakeReplayFrame(const char* input, const char* output) {
  // 1. 确保使用 JPEG 编码，避免覆盖原始回放样本。
  const auto extension = std::filesystem::path(output).extension();
  if (extension != ".jpg" && extension != ".jpeg" &&
      extension != ".JPG" && extension != ".JPEG") {
    throw std::invalid_argument("output must be a JPEG file");
  }
  if (std::filesystem::exists(output) && std::filesystem::equivalent(input, output)) {
    throw std::invalid_argument("input and output must be different files");
  }
  const auto source = cv::imread(input, cv::IMREAD_COLOR);
  if (source.empty()) throw std::runtime_error("cannot decode input image");

  // 2. 等比缩放后居中，奇数余量留在右侧或下侧。极窄图像至少保留一个像素。
  const double scale = std::min(static_cast<double>(kWidth) / source.cols,
                                static_cast<double>(kHeight) / source.rows);
  const int width = std::max(1, cvRound(source.cols * scale));
  const int height = std::max(1, cvRound(source.rows * scale));
  cv::Mat canvas(kHeight, kWidth, CV_8UC3, cv::Scalar::all(114));
  const cv::Rect area((kWidth - width) / 2, (kHeight - height) / 2, width, height);
  cv::Mat destination = canvas(area);
  cv::resize(source, destination, area.size(), 0, 0,
             scale < 1 ? cv::INTER_AREA : cv::INTER_LINEAR);

  // 3. 写入后从磁盘重新解码，确认回放使用的是完整的 1080p 彩色帧。
  if (!cv::imwrite(output, canvas, {cv::IMWRITE_JPEG_QUALITY, 95})) {
    throw std::runtime_error("cannot write JPEG");
  }
  const auto decoded = cv::imread(output, cv::IMREAD_COLOR);
  if (decoded.size() != cv::Size(kWidth, kHeight) || decoded.type() != CV_8UC3) {
    throw std::runtime_error("output is not a decodable 1920x1080 color image");
  }
}
}  // namespace

int main(int argc, char** argv) {
  if (argc != 3) {
    std::cerr << "usage: make_replay_frame input.jpg output.jpg\n";
    return 2;
  }
  try {
    MakeReplayFrame(argv[1], argv[2]);
    return 0;
  } catch (const std::exception& error) {
    std::cerr << "make_replay_frame: " << error.what() << '\n';
    return 1;
  }
}
