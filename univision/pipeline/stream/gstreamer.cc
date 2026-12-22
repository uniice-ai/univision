#include "univision/pipeline/stream.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

#include <gst/app/gstappsrc.h>

#ifdef UV_FFMPEG_NVENC
#include "univision/pipeline/stream/nvenc.h"
#endif

#define UNIVISION_LOG_DISABLE_SHORT_MACROS
#include "univision/common/log/log.h"

namespace uniice::vision::pipeline {
namespace {
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

StreamConfig Validate(StreamConfig config) {
  // 在创建插件、分配缓冲区之前检查尺寸、运行参数和队列上限。
  const int w = config.width, h = config.height;
  if (w <= 0 || h <= 0 || w % 2 || h % 2 || w > 16384 || h > 16384 ||
      GST_ROUND_UP_4(static_cast<gsize>(w) * 3) > G_MAXSIZE / h) {
    throw std::invalid_argument("invalid stream dimensions");
  }
  if (config.gop == 0) config.gop = config.fps;
  if (config.fps <= 0 || config.fps > 1000 ||
      config.gop <= 0 || config.gop > 10000 || config.bitrate_kbps <= 0 ||
      config.bitrate_kbps > 1000000 || config.capacity <= 0 ||
      config.capacity > 64 || config.reconnect_interval_ms < 0 ||
      config.reconnect_interval_ms > 600000) {
    throw std::invalid_argument("invalid stream parameters");
  }
  const auto& url = config.url;
  const bool secure = url.rfind("rtsps://", 0) == 0;
  const auto host = secure ? 8u : 7u;
  if ((!secure && url.rfind("rtsp://", 0) != 0) ||
      url.size() <= host || url.find_first_of("/?#:", host) == host ||
      url.find_first_of("\r\n\t ") != std::string::npos ||
      url.find('\0') != std::string::npos ||
      (config.transport != "tcp" && config.transport != "udp")) {
    throw std::invalid_argument("invalid RTSP endpoint or transport");
  }
  return config;
}

std::string EncoderChain(const StreamConfig& config) {
  // 仅拼接白名单中的插件及数值，地址通过属性单独设置。
  const auto& encoder = config.encoder;
  const auto bitrate = std::to_string(config.bitrate_kbps);
  const auto gop = std::to_string(config.gop);
  if (encoder == "x264enc") {
    return "video/x-raw,format=I420 ! x264enc tune=zerolatency "
           "speed-preset=veryfast bitrate=" + bitrate + " key-int-max=" + gop;
  }
  if (encoder == "nvh264enc") {
    // RTX 使用 NV12 输入，禁用 B 帧和前瞻。关键帧间隔单位为帧。
    return "video/x-raw,format=NV12 ! nvh264enc bitrate=" + bitrate +
           " rc-mode=cbr zerolatency=true bframes=0 rc-lookahead=0 gop-size=" + gop;
  }
  if (encoder == "mpph264enc" || encoder == "mpph265enc") {
    return "video/x-raw,format=NV12 ! " + encoder;
  }
  if (encoder == "nvv4l2h264enc" || encoder == "nvv4l2h265enc") {
    return "video/x-raw,format=I420 ! nvvidconv ! "
           "video/x-raw(memory:NVMM),format=NV12 ! " + encoder;
  }
  throw std::invalid_argument("unsupported stream encoder");
}

struct Unref {
  void operator()(gpointer object) const { gst_object_unref(object); }
};
using Element = std::unique_ptr<GstElement, Unref>;

// 每次重连重新创建管线，防止复用上次会话中的数据、时钟与错误消息。
class Session {
 public:
  Session(const std::string& description, const std::string& url) {
    GError* error = nullptr;
    pipeline_.reset(gst_parse_launch(description.c_str(), &error));
    if (error || !pipeline_ || !GST_IS_PIPELINE(pipeline_.get())) {
      g_clear_error(&error);
      throw std::runtime_error("check GStreamer encoder and RTSP plugins");
    }
    auto* bin = GST_BIN(pipeline_.get());
    source_.reset(gst_bin_get_by_name(bin, "frames"));
    Element output(gst_bin_get_by_name(bin, "publisher"));
    bus_.reset(gst_element_get_bus(pipeline_.get()));
    if (!source_ || !output || !bus_) throw std::runtime_error("invalid RTSP pipeline");
    g_object_set(output.get(), "location", url.c_str(), nullptr);
  }

  ~Session() { gst_element_set_state(pipeline_.get(), GST_STATE_NULL); }

  bool Start() {
    return gst_element_set_state(pipeline_.get(), GST_STATE_PLAYING) !=
           GST_STATE_CHANGE_FAILURE;
  }

  // 先跳过原始输入，避免丢弃已编码的参考帧导致接收端花屏。
  bool Full() const {
    return gst_app_src_get_current_level_buffers(GST_APP_SRC(source_.get())) >= 2;
  }

  bool Healthy() {
    while (auto* message = gst_bus_pop(bus_.get())) {
      const auto type = GST_MESSAGE_TYPE(message);
      gst_message_unref(message);
      if (type == GST_MESSAGE_ERROR || type == GST_MESSAGE_EOS) return false;
    }
    return true;
  }

  static GstBuffer* CopyBgr(const cv::Mat& frame) {
    // BGR 行跨度按 GStreamer 默认规则对齐至四字节，兼容非连续 ROI。
    const gsize bytes = static_cast<gsize>(frame.cols) * 3;
    const gsize stride = GST_ROUND_UP_4(bytes);
    auto* buffer = gst_buffer_new_allocate(nullptr, stride * frame.rows, nullptr);
    if (!buffer) return nullptr;
    GstMapInfo map{};
    if (!gst_buffer_map(buffer, &map, GST_MAP_WRITE)) {
      gst_buffer_unref(buffer);
      return nullptr;
    }
    for (int row = 0; row < frame.rows; ++row) {
      auto* dst = map.data + row * stride;
      std::memcpy(dst, frame.ptr(row), bytes);
      std::memset(dst + bytes, 0, stride - bytes);
    }
    gst_buffer_unmap(buffer, &map);
    return buffer;
  }

  bool Submit(GstBuffer* buffer, int fps) {
    if (!buffer) return false;
    // 每条会话建立独立时间原点，发布时钟与采集时钟不能混用。
    const auto now = Clock::now();
    if (!origin_) origin_ = now;
    GST_BUFFER_PTS(buffer) =
        std::chrono::duration_cast<std::chrono::nanoseconds>(now - *origin_).count();
    GST_BUFFER_DTS(buffer) = GST_BUFFER_PTS(buffer);
    GST_BUFFER_DURATION(buffer) = GST_SECOND / fps;
    // appsrc 在所有返回路径接管 buffer，包括下游断线时。
    return gst_app_src_push_buffer(GST_APP_SRC(source_.get()), buffer) == GST_FLOW_OK;
  }

 private:
  std::optional<Clock::time_point> origin_;
  Element pipeline_;
  Element source_;
  std::unique_ptr<GstBus, Unref> bus_;
};
}  // namespace

struct Stream::Impl {
  explicit Impl(const StreamConfig& settings) : config(Validate(settings)) {
    if (!gst_init_check(nullptr, nullptr, nullptr)) {
      throw std::runtime_error("GStreamer initialization failed");
    }
    const auto& encoder = config.encoder;
    const bool hevc =
        encoder == "hevc_nvenc" || encoder.find("265") != std::string::npos;
    const std::string parser = hevc ? "h265parse" : "h264parse";
    const auto caps = ",width=" + std::to_string(config.width) +
                      ",height=" + std::to_string(config.height) +
                      ",framerate=" + std::to_string(config.fps) + "/1";
    std::string chain;
#ifdef UV_FFMPEG_NVENC
    if (encoder == "h264_nvenc" || encoder == "hevc_nvenc") {
      nvenc = std::make_unique<NvEncoder>(config, hevc);
      chain = hevc ? "video/x-h265" : "video/x-h264";
      chain += ",stream-format=byte-stream,alignment=au" + caps;
    }
#endif
    if (chain.empty()) {
      chain = "video/x-raw,format=BGR" + caps + " ! videoconvert ! " +
              EncoderChain(config);
    }
    description = "appsrc name=frames is-live=true format=time "
                  "block=false max-buffers=2 max-bytes=0 leaky-type=downstream ! " +
                  chain + " ! " + parser +
                  " config-interval=-1 ! rtspclientsink name=publisher protocols=" +
                  config.transport + " latency=100 tcp-timeout=3000000";
    // 构造期报告缺失插件；首次收到图像后才连接网络。
    auto initial = std::make_unique<Session>(description, config.url);
    worker = std::thread(&Impl::Run, this, std::move(initial));
  }

  ~Impl() {
    {
      std::lock_guard<std::mutex> lock(mutex);
      stopping = true;
    }
    ready.notify_one();
    worker.join();
  }

  void Run(std::unique_ptr<Session> session) {
    const bool backoff = config.reconnect_interval_ms == 0;
    auto delay = backoff ? 1000ms
                         : std::chrono::milliseconds(config.reconnect_interval_ms);
    auto started = Clock::now();
    auto next = started;
    bool playing = false;
    while (true) {
      // 1. 即使输入暂停，也定期排查异步错误并释放失效连接。
      cv::Mat frame;
      {
        std::unique_lock<std::mutex> lock(mutex);
        ready.wait_for(lock, 100ms, [&] { return stopping || !queue.empty(); });
        if (stopping) return;
        if (!queue.empty()) {
          if (ready.wait_until(lock, next, [&] { return stopping; })) return;
          frame = std::move(queue.front());
          queue.pop_front();
        }
      }
      // 2. 锁外建立连接与推送，按单调时钟限制实际发送频率。
      try {
        if (!session) session = std::make_unique<Session>(description, config.url);
        if (session->Healthy()) {
          if (frame.empty() || session->Full()) continue;
          const bool first = !playing;
          if (!playing) {
            started = Clock::now();
            playing = session->Start();
          }
          // 从本帧开始时间限速，避免把拷贝耗时重复计入帧间隔。
          const auto submitted = Clock::now();
          if (playing && session->Submit(Prepare(frame, first), config.fps)) {
            next = submitted + std::chrono::nanoseconds(GST_SECOND / config.fps);
            if (backoff && Clock::now() - started > 10s) delay = 1000ms;
            continue;
          }
        }
      } catch (const std::runtime_error&) {
        // 插件重新创建失败也走可中断的退避流程。
      }
      // 3. 禁用重连时关闭输入并释放积压帧，后续 Push 不再持有图像。
      if (!config.reconnect) {
        std::deque<cv::Mat> discarded;
        {
          std::lock_guard<std::mutex> lock(mutex);
          stopping = true;
          discarded.swap(queue);
        }
        UV_LOG_WARN("RTSP disconnected, reconnect disabled");
        return;
      }
      // 4. 不记录地址或插件原始错误，避免泄露推流凭据。
      UV_LOG_WARN("RTSP disconnected, retry in {} ms", delay.count());
      session.reset();
      playing = false;
      std::unique_lock<std::mutex> lock(mutex);
      if (ready.wait_for(lock, delay, [&] { return stopping; })) return;
      if (backoff) delay = std::min(delay * 2, 30000ms);
      while (queue.size() > 1) queue.pop_front();
    }
  }

  GstBuffer* Prepare(const cv::Mat& frame, bool first) {
#ifdef UV_FFMPEG_NVENC
    if (nvenc) return nvenc->Encode(frame, first);
#else
    (void)first;
#endif
    return Session::CopyBgr(frame);
  }

#ifdef UV_FFMPEG_NVENC
  std::unique_ptr<NvEncoder> nvenc;
#endif
  const StreamConfig config;
  std::string description;
  std::mutex mutex;
  std::condition_variable ready;
  std::deque<cv::Mat> queue;
  bool stopping = false;
  std::thread worker;
};

Stream::Stream(const StreamConfig& config)
    : impl_(std::make_unique<Impl>(config)) {}

Stream::Stream(const std::string& url, int width, int height, int fps,
               const std::string& encoder)
    : Stream(StreamConfig{url, width, height, fps, encoder}) {}

Stream::~Stream() = default;

void Stream::Push(cv::Mat bgr) {
  const auto& config = impl_->config;
  if (bgr.empty() || bgr.type() != CV_8UC3 || bgr.cols != config.width ||
      bgr.rows != config.height) {
    throw std::invalid_argument("stream requires matching BGR8 frames");
  }
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->stopping) return;
    if (impl_->queue.size() == static_cast<size_t>(config.capacity)) {
      impl_->queue.pop_front();
    }
    impl_->queue.push_back(std::move(bgr));
  }
  impl_->ready.notify_one();
}

}  // namespace uniice::vision::pipeline
