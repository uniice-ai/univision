#include "univision/camera/replay.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

#include <opencv2/imgcodecs.hpp>
#include <opencv2/videoio.hpp>

namespace uniice::vision::camera {
namespace {
namespace fs = std::filesystem;
constexpr double kDefaultFps = 30;

bool ImageExtension(const fs::path& file) {
  auto ext = file.extension().string();
  for (char& c : ext) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  }
  constexpr std::string_view kImages[] = {
      ".jpg", ".jpeg", ".jpe", ".png", ".bmp", ".webp", ".tif", ".tiff",
      ".ppm", ".pgm", ".pbm", ".pnm", ".jp2", ".exr", ".hdr"};
  return std::find(std::begin(kImages), std::end(kImages), ext) != std::end(kImages);
}

// 不把任意文本交给 FFmpeg 自动探测，避免把含远端地址的播放列表当成本地视频。
bool IsMjpeg(const fs::path& path) {
  auto ext = path.extension().string();
  for (auto& c : ext) {
    if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
  }
  if (ext != ".mjpeg" && ext != ".mjpg") return false;
  std::ifstream input(path, std::ios::binary);
  return input.get() == 0xff && input.get() == 0xd8;
}

bool HasVideoHeader(const fs::path& path) {
  std::ifstream file(path, std::ios::binary);
  std::array<char, 192> header{};
  file.read(header.data(), header.size());
  const std::string_view data(header.data(), file.gcount());
  if (data.size() < 12) return false;
  const auto magic = data.substr(0, 4);
  const auto box = data.substr(4, 4);
  return (magic == "RIFF" && data.substr(8, 4) == "AVI ") ||
         box == "ftyp" || box == "moov" || box == "mdat" || box == "wide" ||
         magic == "\x1a\x45\xdf\xa3" || magic == "OggS" ||
         data.substr(0, 3) == "FLV" ||
         (data.size() > 188 && data[0] == 'G' && data[188] == 'G') ||
         (data[0] == 0 && data[1] == 0 &&
          (data[2] == 1 || (data[2] == 0 && data[3] == 1)));
}

bool Valid(const cv::Mat& frame) {
  return !frame.empty() && frame.type() == CV_8UC3 &&
         frame.cols <= 16384 && frame.rows <= 16384;
}

cv::Mat ReadImage(const fs::path& path) {
  try {
    return cv::imread(path.string(), cv::IMREAD_COLOR | cv::IMREAD_IGNORE_ORIENTATION);
  } catch (const cv::Exception&) {
    return {};
  }
}
}  // namespace

struct Replay::Impl {
  Impl(ReplayKind kind, const std::string& path, std::uint32_t id,
       std::uint32_t fps)
      : camera_id(id), rate(fps ? fps : kDefaultFps) {
    // 1. 只接受本地路径。转换为绝对路径，防止带冒号的文件名被当作协议。
    if (path.empty() || path.find('\0') != std::string::npos ||
        path.find("://") != std::string::npos || path.rfind("//", 0) == 0) {
      throw std::invalid_argument("expected a local replay path");
    }
    if (fps > 1000) throw std::invalid_argument("invalid replay frame rate");
    const auto source = fs::absolute(path);
    if (kind == ReplayKind::kAuto && fs::is_directory(source)) {
      kind = ReplayKind::kDirectory;
    }

    // 2. 目录仅记录本层的普通文件，不追踪目录内符号链接，也不预载全部图像。
    if (kind == ReplayKind::kDirectory) {
      if (!fs::is_directory(source)) throw std::invalid_argument("expected directory");
      for (const auto& entry : fs::directory_iterator(source)) {
        if (fs::is_regular_file(entry.symlink_status()) &&
            (ImageExtension(entry.path()) || cv::haveImageReader(entry.path().string()))) {
          files.push_back(entry.path());
        }
      }
      std::sort(files.begin(), files.end());
    } else {
      if (!fs::is_regular_file(source)) throw std::invalid_argument("expected file");
      const bool mjpeg = IsMjpeg(source);
      const bool image = !mjpeg && cv::haveImageReader(source.string());
      if (kind == ReplayKind::kImage || (kind == ReplayKind::kAuto && image)) {
        files.push_back(source);
      } else {
        if (image || (!mjpeg && !HasVideoHeader(source)) ||
            !video.open(source.string(), cv::CAP_FFMPEG)) {
          throw std::runtime_error("cannot open local video");
        }
        const double native = video.get(cv::CAP_PROP_FPS);
        if (!fps && std::isfinite(native) && native > 0 &&
            native <= 1000) {
          rate = native;
        }
      }
    }
    // 3. 初始化阶段拒绝空目录、全部损坏的图片和无可解码视频帧的文件。
    first = Read();
    if (first.empty()) throw std::runtime_error("no valid replay frames");
  }

  cv::Mat Read() {
    if (video.isOpened()) {
      cv::Mat frame;
      if (!video.read(frame)) {
        video.release();
        return {};
      }
      if (!Valid(frame)) throw std::runtime_error("invalid video frame");
      return frame;
    }
    while (cursor < files.size()) {
      auto frame = ReadImage(files[cursor++]);
      if (Valid(frame)) return frame;
      ++skipped;
    }
    return {};
  }

  std::uint32_t camera_id;
  double rate;
  std::uint64_t sequence = 0;
  std::uint64_t skipped = 0;
  std::size_t cursor = 0;
  std::vector<fs::path> files;
  cv::VideoCapture video;
  cv::Mat first;
};

Replay::Replay(ReplayKind kind, const std::string& path, std::uint32_t camera_id,
               std::uint32_t fps)
    try : impl_(std::make_unique<Impl>(kind, path, camera_id, fps)) {
} catch (const fs::filesystem_error&) {
  throw std::runtime_error("cannot access local replay input");
} catch (const cv::Exception&) {
  throw std::runtime_error("cannot initialize replay decoder");
}

Replay::~Replay() = default;

std::uint32_t Replay::fps() const {
  return static_cast<std::uint32_t>(std::max(1.0, std::round(impl_->rate)));
}

std::uint64_t Replay::skipped() const { return impl_->skipped; }

core::FrameConstPtr Replay::Next() {
  // 1. 优先消费预读帧。只给成功解码的图像分配连续序号。
  cv::Mat image;
  try {
    image = impl_->first.empty() ? impl_->Read() : std::move(impl_->first);
  } catch (const cv::Exception&) {
    throw std::runtime_error("cannot decode replay frame");
  }
  if (image.empty()) return nullptr;

  // 2. 逐行复制，隔离解码器复用的缓存和行尾填充。
  const std::size_t stride = image.cols * 3u;
  auto buffer = std::make_shared<core::Buffer>(stride * image.rows);
  for (int row = 0; row < image.rows; ++row) {
    std::memcpy(buffer->data() + row * stride, image.ptr(row), stride);
  }
  auto frame = std::make_shared<core::ImageFrame>();
  frame->width = image.cols;
  frame->height = image.rows;
  frame->format = core::PixelFormat::kBgr8;
  frame->planes = {{0, stride, buffer->size()}};
  frame->buffer = std::move(buffer);

  // 3. 每次从总帧数计算虚拟时间，避免累加帧周期的舍入误差。
  const auto timestamp = impl_->sequence * 1000000000.0L / impl_->rate;
  if (timestamp >= std::numeric_limits<std::uint64_t>::max()) {
    throw std::overflow_error("replay timestamp out of range");
  }
  frame->key = {impl_->camera_id, 1, impl_->sequence++,
                static_cast<std::uint64_t>(timestamp), core::ClockDomain::kSensor};
  frame->receive_monotonic_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(
      std::chrono::steady_clock::now().time_since_epoch()).count();
  return frame;
}

}  // namespace uniice::vision::camera
