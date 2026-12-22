#pragma once

#include "univision/detection/detector.h"

namespace uniice::vision::inference {

// 仅供早期源码兼容，新代码请使用 detection::Detector 并链接 univision::detection。
using Detector = detection::Detector;

}  // namespace uniice::vision::inference
