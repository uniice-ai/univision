#include "capture_stats.h"

#include <charconv>
#include <chrono>
#include <csignal>
#include <fstream>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include "univision/camera/camera.h"

namespace uniice::vision::camera::test {
namespace {
using namespace std::chrono_literals;
using Clock = CaptureStats::Clock;
using Seconds = CaptureStats::Seconds;
volatile std::sig_atomic_t cancelled = 0;

void Cancel(int) { cancelled = 1; }

unsigned Positive(std::string_view text, unsigned maximum) {
  unsigned value = 0;
  const auto* end = text.data() + text.size();
  auto parsed = std::from_chars(text.data(), end, value);
  if (parsed.ec != std::errc{} || parsed.ptr != end || !value || value > maximum) {
    throw std::invalid_argument("invalid numeric argument");
  }
  return value;
}

long ResidentKiB() {
  std::ifstream status("/proc/self/status");
  std::string field;
  while (status >> field) {
    long value;
    if (field == "VmRSS:" && status >> value) return value;
    std::getline(status, field);
  }
  return -1;
}

void Report(const CaptureStats& stats, const CameraStats& device,
            Clock::time_point start,
            Clock::time_point now) {
  const double elapsed = Seconds(now - start).count();
  std::cout << "elapsed_s=" << elapsed << " frames=" << stats.frames
            << " fps=" << stats.Fps() << " missing=" << stats.missing
            << " invalid=" << stats.invalid << " reconnects=" << stats.reconnects
            << " delivered=" << device.delivered
            << " invalid_frames=" << device.invalid_frames
            << " invalid_sequence=" << device.invalid_sequence
            << " pool_exhausted=" << device.pool_exhausted
            << " disconnects=" << device.disconnects
            << " last_recovery_ms=" << device.last_recovery_ms
            << " payload_mbps=" << (elapsed > 0 ? stats.bytes * 8e-6 / elapsed : 0)
            << " max_gap_s=" << stats.max_gap_s
            << " silence_s=" << (stats.frames ? stats.Silence(now) : elapsed)
            << " rss_kib=" << ResidentKiB() << std::endl;
}

int Run(const CameraConfig& config, std::chrono::seconds duration) {
  // 1. 不保存任何图像，采集线程只更新定长统计。设备先于回调依赖析构。
  CaptureStats stats;
  std::mutex lock;
  auto camera = MakeV4L2Camera();
  auto status = camera->Open(config);
  if (!status.ok()) throw std::runtime_error(status.message);
  const auto start = Clock::now();
  status = camera->Start([&](core::FrameConstPtr frame) {
    const auto now = Clock::now();
    std::lock_guard<std::mutex> guard(lock);
    if (!frame || !frame->HasValidPlaneBounds() || frame->width != config.width ||
        frame->height != config.height || frame->format != config.format) {
      ++stats.invalid;
      return;
    }
    stats.Add(frame->key, frame->planes.front().size, now);
  });
  if (!status.ok()) throw std::runtime_error(status.message);

  // 2. 计时采用单调时钟。只在复制统计快照时持锁，输出慢不阻塞采集。
  auto next = start + 60s;
  while (!cancelled && Clock::now() < start + duration &&
         camera->GetStatus() != CameraStatus::kError) {
    if (Clock::now() >= next) {
      CaptureStats snapshot;
      {
        std::lock_guard<std::mutex> guard(lock);
        snapshot = stats;
      }
      Report(snapshot, camera->GetStats(), start, Clock::now());
      next += 60s;
    }
    std::this_thread::sleep_for(100ms);
  }

  // 3. 先停止生产者，再读取最终计数；提前退出和尾部失联不能报成功。
  const bool completed = !cancelled && Clock::now() >= start + duration &&
                         camera->GetStatus() == CameraStatus::kStreaming;
  const auto closed = camera->Close();
  const auto end = Clock::now();
  Report(stats, camera->GetStats(), start, end);
  if (cancelled) return 130;
  return completed && closed.ok() && camera->GetStatus() == CameraStatus::kClosed &&
                 stats.frames && !stats.invalid && stats.Silence(end) <= 3
             ? 0 : 1;
}
}  // namespace
}  // namespace uniice::vision::camera::test

int main(int argc, char** argv) {
  using namespace uniice::vision;
  if (argc != 7) {
    std::cerr << "usage: camera_soak DEVICE WIDTH HEIGHT FPS yuyv|mjpeg SECONDS\n";
    return 2;
  }
  try {
    camera::CameraConfig config;
    config.device = argv[1];
    config.width = camera::test::Positive(argv[2], 16384);
    config.height = camera::test::Positive(argv[3], 16384);
    config.fps = camera::test::Positive(argv[4], 1000);
    const std::string_view format = argv[5];
    if (format == "mjpeg") config.format = core::PixelFormat::kMjpeg;
    else if (format != "yuyv") throw std::invalid_argument("invalid format");
    const auto duration = std::chrono::seconds(camera::test::Positive(argv[6], 604800));
    std::signal(SIGINT, camera::test::Cancel);
    std::signal(SIGTERM, camera::test::Cancel);
    return camera::test::Run(config, duration);
  } catch (const std::exception& error) {
    std::cerr << "camera_soak: " << error.what() << '\n';
    return 1;
  }
}
