#pragma once

#include <cstddef>
#include <cstdint>

#include "univision/image/image.h"

namespace uniice::vision::image {

// 接收主机 RGB8 视图。返回前保证所有流操作完成，调用方可立即归还帧。
void PrepareCuda(const std::uint8_t* rgb, std::size_t stride, int cols, int rows,
                 int width, int height, const TensorOptions& options,
                 Letterbox* output);

}  // namespace uniice::vision::image
