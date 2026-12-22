#pragma once

#include <stdexcept>

#include <yaml-cpp/yaml.h>

#include "univision/camera/camera.h"

namespace uniice::vision::pipeline::internal {

// 在打开设备前检查通道参数。设备支持的范围与步长由 V4L2 驱动判定。
inline void ReadDeviceOptions(const YAML::Node& node, camera::CameraConfig& config) {
  const auto format = node["format"] ? node["format"].as<std::string>() : "yuyv";
  if (format == "mjpeg") {
    config.format = core::PixelFormat::kMjpeg;
  } else if (format == "yuyv" && config.width % 2 == 0) {
    config.format = core::PixelFormat::kYuyv;
  } else {
    throw std::invalid_argument("invalid camera format or width");
  }

  // 未指定时不写控制项。增益零和未配置是两种不同的请求。
  if (const auto exposure = node["exposure_100us"]) {
    config.exposure_100us = exposure.as<int>();
    if (*config.exposure_100us <= 0) {
      throw std::invalid_argument("exposure_100us must be positive");
    }
  }
  if (const auto gain = node["gain"]) config.gain = gain.as<int>();
}

}  // namespace uniice::vision::pipeline::internal
