#pragma once

#include <cstddef>
#include <cstdint>

#include "univision/image/processor.h"

namespace uniice::vision::image {

// 调用方校验两个矩形和缓冲区范围。bgr 指向原图首像素，stride 单位为字节。
// 将 source 缩放至 content，其余区域填充 fill。同步返回紧密 BGR8/RGB8/Gray8。
void TransformCuda(const std::uint8_t* bgr, std::size_t stride, Region source,
                   Size canvas, Region content, std::uint8_t fill,
                   core::PixelFormat format, std::uint8_t* output);

}  // namespace uniice::vision::image
