#pragma once

#include <stdexcept>
#include <string>

#include "univision/pipeline/stream.h"

namespace uniice::vision::pipeline::internal {

// 输入已通过 Stream 的范围检查，gop 已按帧率展开。
inline std::string EncoderChain(const StreamConfig& config) {
  // 仅拼接白名单中的插件及数值，地址通过属性单独设置。
  const auto& encoder = config.encoder;
  const auto bitrate = std::to_string(config.bitrate_kbps);
  // 板端插件使用 bit/s，配置上限为 1,000,000 kbit/s。
  const auto bits_per_second = std::to_string(config.bitrate_kbps * 1000);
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
    return "video/x-raw,format=NV12 ! " + encoder + " bps=" +
           bits_per_second + " gop=" + gop;
  }
  if (encoder == "nvv4l2h264enc" || encoder == "nvv4l2h265enc") {
    return "video/x-raw,format=I420 ! nvvidconv ! "
           "video/x-raw(memory:NVMM),format=NV12 ! " + encoder +
           " bitrate=" + bits_per_second + " iframeinterval=" + gop;
  }
  throw std::invalid_argument("unsupported stream encoder");
}

}  // namespace uniice::vision::pipeline::internal
