#include "univision/camera/source.h"

#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <utility>

#include "univision/camera/linux/sequence.h"

namespace uniice::vision::camera {
namespace {

using core::ErrorCode;
using core::PixelFormat;
using internal::Rejection;
using Clock = std::chrono::steady_clock;

struct Format {
  PixelFormat pixel;
  std::uint32_t fourcc;
  unsigned bytes_per_pixel;
};

constexpr Format kFormats[] = {
    {PixelFormat::kYuyv, V4L2_PIX_FMT_YUYV, 2},
    {PixelFormat::kMjpeg, V4L2_PIX_FMT_MJPEG, 0},
    {PixelFormat::kBgr8, V4L2_PIX_FMT_BGR24, 3},
    {PixelFormat::kRgb8, V4L2_PIX_FMT_RGB24, 3},
    {PixelFormat::kGray8, V4L2_PIX_FMT_GREY, 1},
};

struct Mapping {
  void* address;
  std::size_t length;
};

v4l2_buffer CaptureBuffer() {
  v4l2_buffer buffer{};
  buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  buffer.memory = V4L2_MEMORY_MMAP;
  return buffer;
}

class V4L2Source final : public internal::Source {
 public:
  ~V4L2Source() override { Reset(); }

  core::Status Configure(const CameraConfig& config) override {
    const Format* format = nullptr;
    for (const auto& candidate : kFormats) {
      if (candidate.pixel == config.format) format = &candidate;
    }
    if (!format || (config.format == PixelFormat::kYuyv && config.width % 2)) {
      return {ErrorCode::kInvalidConfig, "Unsupported camera format or width"};
    }
    config_ = config;
    fd_ = open(config.device.c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
    v4l2_capability info{};
    if (fd_ < 0 || !Control(VIDIOC_QUERYCAP, &info)) {
      return {ErrorCode::kIoError, "Cannot open or query V4L2 device"};
    }
    auto caps = (info.capabilities & V4L2_CAP_DEVICE_CAPS)
                    ? info.device_caps : info.capabilities;
    if (!(caps & V4L2_CAP_VIDEO_CAPTURE) || !(caps & V4L2_CAP_STREAMING) ||
        !SetFormat(*format) || !SetControls()) {
      return {ErrorCode::kIoError, "V4L2 format, rate or control unavailable"};
    }
    if (!MapBuffers()) {
      return {ErrorCode::kIoError, "V4L2 buffer mapping failed"};
    }
    return {};
  }

  bool StreamOn() override {
    for (unsigned i = 0; i < mappings_.size(); ++i) {
      auto buffer = CaptureBuffer();
      buffer.index = i;
      if (!Control(VIDIOC_QBUF, &buffer)) return false;
    }
    streaming_ = Control(VIDIOC_STREAMON, &type_);
    if (streaming_) sequence_.Reset();
    last_frame_ = Clock::now();
    return streaming_;
  }

  bool Read(std::uint64_t session, core::FrameConstPtr* frame) override {
    // 1. 短轮询限制退出延迟，持续无帧时触发重连。
    if (Clock::now() - last_frame_ > std::chrono::milliseconds(1500)) {
      return false;
    }
    pollfd event{fd_, POLLIN, 0};
    int ready = poll(&event, 1, 100);
    if (ready <= 0) return ready == 0 || errno == EINTR;
    if (!(event.revents & POLLIN)) return false;
    auto buffer = CaptureBuffer();
    if (!Control(VIDIOC_DQBUF, &buffer)) return errno == EAGAIN;
    if (buffer.index >= mappings_.size()) {
      Reject(Rejection::kInvalidFrame);
      return false;
    }

    // 2. 复制和拒绝共用归还路径。归还失败时丢弃已复制的帧并重建设备。
    auto copied = CopyFrame(session, buffer);
    if (!Control(VIDIOC_QBUF, &buffer)) return false;
    *frame = std::move(copied);
    return true;
  }

  void Reset() override {
    if (streaming_) Control(VIDIOC_STREAMOFF, &type_);
    streaming_ = false;
    for (auto mapping : mappings_) munmap(mapping.address, mapping.length);
    mappings_.clear();
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
    pool_.reset();
  }

 private:
  core::FrameConstPtr CopyFrame(std::uint64_t session, const v4l2_buffer& buffer) {
    // 1. 完整性、序号和池容量分开检查，一帧只记一个拒绝原因。
    const Mapping& mapping = mappings_[buffer.index];
    if ((buffer.flags & V4L2_BUF_FLAG_ERROR) || !buffer.bytesused ||
        buffer.bytesused < min_size_ || buffer.bytesused > mapping.length ||
        buffer.bytesused > size_ || buffer.timestamp.tv_sec < 0 ||
        buffer.timestamp.tv_usec < 0 || buffer.timestamp.tv_usec >= 1000000) {
      Reject(Rejection::kInvalidFrame);
      return {};
    }
    const auto sequence = sequence_.Extend(buffer.sequence);
    if (!sequence) {
      Reject(Rejection::kInvalidSequence);
      return {};
    }
    // 2. 池耗尽时驱动仍在产帧，更新超时基准，避免误判设备断流。
    last_frame_ = Clock::now();
    auto bytes = pool_->TryAcquire();
    if (!bytes) {
      Reject(Rejection::kPoolExhausted);
      return {};
    }
    std::memcpy(bytes->data(), mapping.address, buffer.bytesused);
    auto image = std::make_shared<core::ImageFrame>();
    image->key = {config_.camera_id, session, *sequence,
                  buffer.timestamp.tv_sec * 1000000000ULL +
                      buffer.timestamp.tv_usec * 1000ULL,
                  (buffer.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK) ==
                          V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC
                      ? core::ClockDomain::kMonotonic
                      : core::ClockDomain::kUnknown};
    image->receive_monotonic_ns =
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            last_frame_.time_since_epoch()).count();
    image->width = config_.width;
    image->height = config_.height;
    image->format = config_.format;
    image->buffer = std::move(bytes);
    image->planes.push_back({0, stride_, buffer.bytesused});
    return image;
  }

  bool Control(unsigned long request, void* value) {
    int result;
    do {
      result = ioctl(fd_, request, value);
    } while (result < 0 && errno == EINTR);
    return result >= 0;
  }

  bool SetFormat(const Format& format) {
    v4l2_fmtdesc item{};
    item.type = type_;
    while (Control(VIDIOC_ENUM_FMT, &item)) {
      if (item.pixelformat == format.fourcc) break;
      ++item.index;
    }
    if (item.pixelformat != format.fourcc) return false;

    v4l2_format desc{};
    desc.type = type_;
    auto& pixel = desc.fmt.pix;
    pixel.width = config_.width;
    pixel.height = config_.height;
    pixel.pixelformat = format.fourcc;
    pixel.field = V4L2_FIELD_NONE;
    // 拒绝驱动静默改尺寸或像素格式，避免下游错误解释数据。
    if (!Control(VIDIOC_S_FMT, &desc) || pixel.width != config_.width ||
        pixel.height != config_.height || pixel.pixelformat != format.fourcc ||
        pixel.field != V4L2_FIELD_NONE || !pixel.sizeimage) return false;
    stride_ = pixel.bytesperline;
    size_ = pixel.sizeimage;
    min_size_ = 1;
    if (format.bytes_per_pixel) {
      if (stride_ / format.bytes_per_pixel < config_.width ||
          stride_ > size_ / config_.height) return false;
      min_size_ = stride_ * config_.height;
    }
    return true;
  }

  bool SetControls() {
    v4l2_streamparm params{};
    params.type = type_;
    auto& interval = params.parm.capture.timeperframe;
    interval = {1, config_.fps};
    if (!Control(VIDIOC_S_PARM, &params) || !interval.numerator ||
        std::uint64_t{interval.numerator} * config_.fps != interval.denominator) {
      return false;
    }
    if (config_.exposure_100us) {
      v4l2_control mode{V4L2_CID_EXPOSURE_AUTO, V4L2_EXPOSURE_MANUAL};
      v4l2_control value{V4L2_CID_EXPOSURE_ABSOLUTE, *config_.exposure_100us};
      if (!Control(VIDIOC_S_CTRL, &mode) || !Control(VIDIOC_S_CTRL, &value)) {
        return false;
      }
    }
    if (config_.gain) {
      v4l2_control gain{V4L2_CID_GAIN, *config_.gain};
      return Control(VIDIOC_S_CTRL, &gain);
    }
    return true;
  }

  bool MapBuffers() {
    v4l2_requestbuffers request{};
    request.count = 4;
    request.type = type_;
    request.memory = V4L2_MEMORY_MMAP;
    if (!Control(VIDIOC_REQBUFS, &request) || request.count < 2) return false;
    mappings_.reserve(request.count);
    for (unsigned i = 0; i < request.count; ++i) {
      auto buffer = CaptureBuffer();
      buffer.index = i;
      if (!Control(VIDIOC_QUERYBUF, &buffer) || buffer.length < size_) return false;
      void* ptr = mmap(nullptr, buffer.length, PROT_READ | PROT_WRITE,
                       MAP_SHARED, fd_, buffer.m.offset);
      if (ptr == MAP_FAILED) return false;
      mappings_.push_back({ptr, buffer.length});
    }
    pool_ = std::make_unique<core::BufferPool>(request.count, size_);
    return true;
  }

  int fd_ = -1;
  v4l2_buf_type type_ = V4L2_BUF_TYPE_VIDEO_CAPTURE;
  bool streaming_ = false;
  CameraConfig config_;
  internal::SequenceExtender sequence_;
  Clock::time_point last_frame_;
  std::size_t stride_ = 0;
  std::size_t size_ = 0;
  std::size_t min_size_ = 0;
  std::vector<Mapping> mappings_;
  std::unique_ptr<core::BufferPool> pool_;
};

}  // namespace

std::unique_ptr<ICamera> MakeV4L2Camera() {
  return internal::MakeCamera(std::make_unique<V4L2Source>());
}

}  // namespace uniice::vision::camera
