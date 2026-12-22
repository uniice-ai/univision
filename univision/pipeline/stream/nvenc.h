#pragma once

#include <climits>
#include <memory>
#include <stdexcept>

#include <gst/gst.h>
#include <opencv2/core.hpp>

#include "univision/pipeline/stream.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libswscale/swscale.h>
}

namespace uniice::vision::pipeline {

// FFmpeg 使用新版 NVENC 预设。每个推流线程独占一个硬件编码会话。
class NvEncoder {
 public:
  NvEncoder(const StreamConfig& config, bool hevc) {
    const auto* codec =
        avcodec_find_encoder_by_name(hevc ? "hevc_nvenc" : "h264_nvenc");
    if (!codec) throw std::runtime_error("missing FFmpeg NVENC codec");
    context_.reset(avcodec_alloc_context3(codec));
    if (!context_ || !frame_ || !packet_) throw std::bad_alloc();

    // 1. 配置的码率单位为 kbit/s，FFmpeg 使用 bit/s。GOP 单位为帧。
    const int width = config.width, height = config.height;
    context_->width = width;
    context_->height = height;
    context_->pix_fmt = AV_PIX_FMT_NV12;
    context_->time_base = {1, config.fps};
    context_->framerate = {config.fps, 1};
    context_->bit_rate = config.bitrate_kbps * 1000LL;
    context_->gop_size = config.gop;
    context_->max_b_frames = 0;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "preset", "p3", 0);
    av_dict_set(&options, "tune", "ull", 0);
    av_dict_set(&options, "rc", "cbr", 0);
    av_dict_set(&options, "zerolatency", "1", 0);
    av_dict_set(&options, "forced-idr", "1", 0);
    av_dict_set(&options, "delay", "0", 0);
    const int status = avcodec_open2(context_.get(), codec, &options);
    const bool unsupported = av_dict_count(options) != 0;
    av_dict_free(&options);
    if (status < 0 || unsupported) throw std::runtime_error("cannot open NVENC");

    // 2. OpenCV BGR 转换到可复用的 NV12 帧，行跨度由 FFmpeg 决定。
    frame_->format = AV_PIX_FMT_NV12;
    frame_->width = width;
    frame_->height = height;
    converter_.reset(sws_getContext(width, height, AV_PIX_FMT_BGR24, width,
                                    height, AV_PIX_FMT_NV12, SWS_BILINEAR,
                                    nullptr, nullptr, nullptr));
    if (!converter_ || av_frame_get_buffer(frame_.get(), 32) < 0) {
      throw std::runtime_error("cannot allocate NVENC input");
    }
  }

  // 重连时强制首帧为 IDR，避免接收端依赖上个会话中的参考帧。
  GstBuffer* Encode(const cv::Mat& image, bool first) {
    if (image.step[0] > INT_MAX) return nullptr;
    const uint8_t* planes[4] = {image.data};
    const int strides[4] = {static_cast<int>(image.step[0])};
    if (av_frame_make_writable(frame_.get()) < 0 ||
        sws_scale(converter_.get(), planes, strides, 0, image.rows,
                  frame_->data, frame_->linesize) != image.rows) {
      return nullptr;
    }
    frame_->pts = sequence_++;
    frame_->pict_type = first ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
    if (avcodec_send_frame(context_.get(), frame_.get()) < 0 ||
        avcodec_receive_packet(context_.get(), packet_.get()) < 0) {
      return nullptr;
    }
    auto* buffer = gst_buffer_new_allocate(nullptr, packet_->size, nullptr);
    if (buffer) gst_buffer_fill(buffer, 0, packet_->data, packet_->size);
    av_packet_unref(packet_.get());
    return buffer;
  }

 private:
  struct Release {
    void operator()(AVCodecContext* p) const { avcodec_free_context(&p); }
    void operator()(AVFrame* p) const { av_frame_free(&p); }
    void operator()(AVPacket* p) const { av_packet_free(&p); }
    void operator()(SwsContext* p) const { sws_freeContext(p); }
  };

  std::unique_ptr<AVCodecContext, Release> context_;
  std::unique_ptr<AVFrame, Release> frame_{av_frame_alloc()};
  std::unique_ptr<AVPacket, Release> packet_{av_packet_alloc()};
  std::unique_ptr<SwsContext, Release> converter_;
  int64_t sequence_ = 0;
};

}  // namespace uniice::vision::pipeline
