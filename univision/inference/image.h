#pragma once

#include "univision/image/image.h"

// 兼容早期推理调用方，新代码直接使用 univision::image 目标。
namespace uniice::vision::inference {
using image::Letterbox;
using image::Prepare;
}  // namespace uniice::vision::inference
