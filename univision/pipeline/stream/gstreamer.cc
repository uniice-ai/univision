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

std::string EncoderChain(const std::string& encoder, int fps) {
  // 仅拼接白名单中的插件及数值，地址通过属性单独设置。
  if (encoder == "x264enc") {
    return "video/x-raw,format=I420 ! x264enc tune=zerolatency "
           "speed-preset=veryfast bitrate=2500 key-int-max=" + std::to_string(fps);
  }
  if (encoder == "nvh264enc") {
    // RTX 使用 NV12 输入。禁用 B 帧和前瞻，关键帧间隔约一秒，单位为帧。
    return "video/x-raw,format=NV12 ! nvh264enc bitrate=2500 rc-mode=cbr "
           "zerolatency=true bframes=0 rc-lookahead=0 gop-size=" +
           std::to_string(fps);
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
  Impl(const std::string& address, int w, int h, int rate, const std::string& encoder)
      : url(address), width(w), height(h), fps(rate) {
    if (w <= 0 || h <= 0 || w % 2 || h % 2 || rate <= 0 ||
        static_cast<gsize>(w) > (G_MAXINT - 3) / 3 ||
        GST_ROUND_UP_4(static_cast<gsize>(w) * 3) > G_MAXSIZE / h ||
        (url.rfind("rtsp://", 0) != 0 && url.rfind("rtsps://", 0) != 0) ||
        url.find_first_not_of('/', url.find(':') + 1) == std::string::npos ||
        url.find_first_of("\r\n ") != std::string::npos ||
        url.find('\0') != std::string::npos) {
      throw std::invalid_argument("invalid stream parameters");
    }
    if (!gst_init_check(nullptr, nullptr, nullptr)) {
      throw std::runtime_error("GStreamer initialization failed");
    }
    const bool hevc =
        encoder == "hevc_nvenc" || encoder.find("265") != std::string::npos;
    const std::string parser = hevc ? "h265parse" : "h264parse";
    const auto caps = ",width=" + std::to_string(w) + ",height=" +
                      std::to_string(h) + ",framerate=" + std::to_string(rate) + "/1";
    std::string chain;
#ifdef UV_FFMPEG_NVENC
    if (encoder == "h264_nvenc" || encoder == "hevc_nvenc") {
      nvenc = std::make_unique<NvEncoder>(w, h, rate, hevc);
      chain = hevc ? "video/x-h265" : "video/x-h264";
      chain += ",stream-format=byte-stream,alignment=au" + caps;
    }
#endif
    if (chain.empty()) {
      chain = "video/x-raw,format=BGR" + caps + " ! videoconvert ! " +
              EncoderChain(encoder, rate);
    }
    description = "appsrc name=frames is-live=true format=time "
                  "block=false max-buffers=2 max-bytes=0 leaky-type=downstream ! " +
                  chain + " ! " + parser +
                  " config-interval=-1 ! rtspclientsink name=publisher protocols=tcp "
                  "latency=100 tcp-timeout=3000000";
    // 构造期报告缺失插件；首次收到图像后才连接网络。
    auto initial = std::make_unique<Session>(description, url);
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
    auto delay = 1s;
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
        if (!session) session = std::make_unique<Session>(description, url);
        if (session->Healthy()) {
          if (frame.empty() || session->Full()) continue;
          const bool first = !playing;
          if (!playing) {
            started = Clock::now();
            playing = session->Start();
          }
          // 从本帧开始时间限速，避免把拷贝耗时重复计入帧间隔。
          const auto submitted = Clock::now();
          if (playing && session->Submit(Prepare(frame, first), fps)) {
            next = submitted + std::chrono::nanoseconds(GST_SECOND / fps);
            if (Clock::now() - started > 10s) delay = 1s;
            continue;
          }
        }
      } catch (const std::runtime_error&) {
        // 插件重新创建失败也走可中断的退避流程。
      }
      // 3. 不记录地址或插件原始错误，避免泄露推流凭据。
      UV_LOG_WARN("RTSP disconnected, retry in {} s", delay.count());
      session.reset();
      playing = false;
      std::unique_lock<std::mutex> lock(mutex);
      if (ready.wait_for(lock, delay, [&] { return stopping; })) return;
      delay = std::min(delay * 2, 30s);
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
  const std::string url;
  const int width, height, fps;
  std::string description;
  std::mutex mutex;
  std::condition_variable ready;
  std::deque<cv::Mat> queue;
  bool stopping = false;
  std::thread worker;
};

Stream::Stream(const std::string& url, int width, int height, int fps,
               const std::string& encoder)
    : impl_(std::make_unique<Impl>(url, width, height, fps, encoder)) {}

Stream::~Stream() = default;

void Stream::Push(cv::Mat bgr) {
  if (bgr.empty() || bgr.type() != CV_8UC3 || bgr.cols != impl_->width ||
      bgr.rows != impl_->height) {
    throw std::invalid_argument("stream requires matching BGR8 frames");
  }
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->queue.size() == 3) impl_->queue.pop_front();
    impl_->queue.push_back(std::move(bgr));
  }
  impl_->ready.notify_one();
}

}  // namespace uniice::vision::pipeline
