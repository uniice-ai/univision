// 只枚举单平面 V4L2 设备能力。不要在探测期间协商格式或启动取流。
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <cerrno>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <system_error>

namespace {

bool Query(int fd, unsigned long operation, void* item) {
  while (ioctl(fd, operation, item) < 0) {
    if (errno == EINTR) continue;
    if (errno == EINVAL) return false;  // 枚举到末尾，或驱动未提供该项。
    throw std::system_error(errno, std::generic_category(), "V4L2 enumeration");
  }
  return true;
}

void PrintRate(v4l2_fract interval) {
  if (!interval.numerator || !interval.denominator) {
    throw std::runtime_error("invalid frame interval");
  }
  // 保留精确分数，避免将 30000/1001 误判为 30 FPS。
  std::cout << interval.denominator << '/' << interval.numerator;
}

void PrintIntervals(int fd, const v4l2_frmsizeenum& size) {
  v4l2_frmivalenum interval{};
  interval.pixel_format = size.pixel_format;
  interval.width = size.discrete.width;
  interval.height = size.discrete.height;
  while (Query(fd, VIDIOC_ENUM_FRAMEINTERVALS, &interval)) {
    if (interval.type != V4L2_FRMIVAL_TYPE_DISCRETE) {
      std::cout << " fps_range=";
      PrintRate(interval.stepwise.max);
      std::cout << "..";
      PrintRate(interval.stepwise.min);
      if (interval.type == V4L2_FRMIVAL_TYPE_STEPWISE) {
        const auto step = interval.stepwise.step;
        std::cout << " interval_step_s=" << step.numerator << '/' << step.denominator;
      }
      return;
    }
    std::cout << (interval.index ? "," : " fps=");
    PrintRate(interval.discrete);
    ++interval.index;
  }
  if (!interval.index) std::cout << " fps=unknown";
}

void ListModes(int fd) {
  // 1. 只查询视频采集节点，元数据节点不能作为另一台摄像头计数。
  v4l2_fmtdesc format{};
  format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  while (Query(fd, VIDIOC_ENUM_FMT, &format)) {
    const uint32_t code = format.pixelformat;
    std::cout << "format=";
    for (int i = 0; i < 4; ++i) std::cout << static_cast<char>(code >> (8 * i));
    std::cout << '\n';

    // 2. 离散尺寸逐一枚举帧间隔，连续或步进尺寸只报告范围。
    v4l2_frmsizeenum size{};
    size.pixel_format = code;
    while (Query(fd, VIDIOC_ENUM_FRAMESIZES, &size)) {
      if (size.type != V4L2_FRMSIZE_TYPE_DISCRETE) {
        const auto& range = size.stepwise;
        std::cout << "  range=" << range.min_width << 'x' << range.min_height
                  << ".." << range.max_width << 'x' << range.max_height
                  << " step=" << range.step_width << 'x' << range.step_height << '\n';
        break;
      }
      std::cout << "  size=" << size.discrete.width << 'x' << size.discrete.height;
      PrintIntervals(fd, size);
      std::cout << '\n';
      ++size.index;
    }
    if (!size.type) std::cout << "  size=unknown\n";
    ++format.index;
  }
  if (!format.index) throw std::runtime_error("no single-plane capture formats");
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: camera_modes DEVICE\n";
    return 2;
  }
  const int fd = open(argv[1], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
  try {
    if (fd < 0) throw std::system_error(errno, std::generic_category(), "open");
    ListModes(fd);
  } catch (const std::exception& error) {
    if (fd >= 0) close(fd);
    std::cerr << "camera_modes: " << error.what() << '\n';
    return 1;
  }
  close(fd);
}
