#include "univision/image/cuda/letterbox.h"

#include <stdexcept>

#include <cuda_runtime.h>

#include "univision/image/cuda/transform.h"

namespace uniice::vision::image {
namespace {

void Check(cudaError_t result) {
  if (result != cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}

// 每次调用独占设备缓冲与流。异常发生时先等待读写结束，再释放内存。
template <typename T>
struct Workspace {
  cudaStream_t stream = nullptr;
  std::uint8_t* source = nullptr;
  T* destination = nullptr;
  std::size_t bytes = 0;

  Workspace() = default;
  Workspace(const Workspace&) = delete;
  Workspace& operator=(const Workspace&) = delete;
  ~Workspace() {
    if (stream) {
      cudaStreamSynchronize(stream);
      cudaStreamDestroy(stream);
    }
    if (destination) cudaFree(destination);
    if (source) cudaFree(source);
  }

  void Upload(const std::uint8_t* pixels, std::size_t stride, Size size,
              std::size_t elements) {
    // 只上传选区内的有效字节，设备端不保留原图行尾填充。
    const std::size_t row_bytes = 3 * size.width;
    bytes = elements * sizeof(T);
    Check(cudaStreamCreateWithFlags(&stream, cudaStreamNonBlocking));
    Check(cudaMalloc(&source, row_bytes * size.height));
    Check(cudaMalloc(&destination, bytes));
    Check(cudaMemcpy2DAsync(source, row_bytes, pixels, stride, row_bytes,
                            size.height, cudaMemcpyHostToDevice, stream));
  }

  void Download(T* output) const {
    Check(cudaGetLastError());
    Check(cudaMemcpyAsync(output, destination, bytes, cudaMemcpyDeviceToHost, stream));
    Check(cudaStreamSynchronize(stream));
  }
};

__device__ float Interpolate(float a, float b, float weight) {
  return a + weight * (b - a);
}

__device__ float Normalize(float value, float scale) {
  return scale == 1.f / 255 ? value / 255.f : value * scale;
}

// 对齐 OpenCV 的半像素中心映射，边界复制，保留输入的三通道顺序。
__device__ void Sample(const std::uint8_t* src, Size size, Region content,
                       int x, int y, std::uint8_t fill, std::uint8_t* pixel) {
  x -= content.x;
  y -= content.y;
  if (x < 0 || x >= content.size.width || y < 0 || y >= content.size.height) {
    pixel[0] = pixel[1] = pixel[2] = fill;
    return;
  }

  const int cols = size.width;
  const int rows = size.height;
  // 裁剪和颜色转换保持原始像素，避免大尺寸下浮点坐标的舍入误差。
  if (cols == content.size.width && rows == content.size.height) {
    const auto* input = src + (y * cols + x) * 3;
    for (int c = 0; c < 3; ++c) pixel[c] = input[c];
    return;
  }
  const float sx = fmaxf(0.f, (x + 0.5f) * cols / content.size.width - 0.5f);
  const float sy = fmaxf(0.f, (y + 0.5f) * rows / content.size.height - 0.5f);
  const int x0 = static_cast<int>(sx);
  const int y0 = static_cast<int>(sy);
  const int x1 = min(x0 + 1, cols - 1);
  const int y1 = min(y0 + 1, rows - 1);
  const auto* first = src + y0 * cols * 3;
  const auto* second = src + y1 * cols * 3;
  for (int c = 0; c < 3; ++c) {
    const float a = Interpolate(first[x0 * 3 + c], first[x1 * 3 + c], sx - x0);
    const float b = Interpolate(second[x0 * 3 + c], second[x1 * 3 + c], sx - x0);
    pixel[c] = static_cast<std::uint8_t>(roundf(Interpolate(a, b, sy - y0)));
  }
}

__global__ void ResizeAndPack(const std::uint8_t* src, Size size, Size canvas,
                              Region content, TensorOptions options, float* dst) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x;
  const int y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= canvas.width || y >= canvas.height) return;
  std::uint8_t pixel[3];
  Sample(src, size, content, x, y, options.fill, pixel);
  const int offset = (y * canvas.width + x) * (options.channels_first ? 1 : 3);
  const int channel_stride = options.channels_first ? canvas.width * canvas.height : 1;
  for (int c = 0; c < 3; ++c) {
    dst[c * channel_stride + offset] = Normalize(pixel[c], options.scale);
  }
}

__global__ void TransformBgr(const std::uint8_t* src, Size size, Size canvas,
                             Region content, std::uint8_t fill,
                             core::PixelFormat format, std::uint8_t* dst) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x;
  const int y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= canvas.width || y >= canvas.height) return;
  std::uint8_t bgr[3];
  Sample(src, size, content, x, y, fill, bgr);
  const int offset = y * canvas.width + x;
  if (format == core::PixelFormat::kGray8) {
    // BT.601 全范围亮度，使用与 OpenCV 8 位灰度转换相同的定点系数。
    dst[offset] = (3735 * bgr[0] + 19235 * bgr[1] + 9798 * bgr[2] + 16384) >> 15;
    return;
  }
  const bool rgb = format == core::PixelFormat::kRgb8;
  dst[3 * offset] = bgr[rgb ? 2 : 0];
  dst[3 * offset + 1] = bgr[1];
  dst[3 * offset + 2] = bgr[rgb ? 0 : 2];
}

}  // namespace

void PrepareCuda(const std::uint8_t* rgb, std::size_t stride, int cols, int rows,
                 int width, int height, const TensorOptions& options,
                 Letterbox* output) {
  // 1. 只传输有效行，排除采集驱动添加的填充字节。
  Workspace<float> work;
  const Size size{cols, rows};
  work.Upload(rgb, stride, size, output->rgb.size());

  // 2. 一次访存流程完成双线性缩放、填充、归一化和通道重排。
  const dim3 block(16, 16);
  const dim3 grid((width + 15) / 16, (height + 15) / 16);
  const Region content{output->left, output->top, {output->width, output->height}};
  ResizeAndPack<<<grid, block, 0, work.stream>>>(
      work.source, size, Size{width, height}, content, options, work.destination);

  // 3. 推理引擎目前只接收主机张量，完成回传后才能交接。
  work.Download(output->rgb.data());
}

void TransformCuda(const std::uint8_t* bgr, std::size_t stride, Region source,
                   Size canvas, Region content, std::uint8_t fill,
                   core::PixelFormat format, std::uint8_t* output) {
  // 1. 选区起点只偏移一次。后续每行仍使用原图跨度。
  Workspace<std::uint8_t> work;
  const auto* roi = bgr + source.y * stride + source.x * 3;
  const std::size_t channels = format == core::PixelFormat::kGray8 ? 1 : 3;
  work.Upload(roi, stride, source.size, channels * canvas.width * canvas.height);

  // 2. 单次内核完成缩放、填充和通道转换，回传完成后再释放工作区。
  const dim3 block(16, 16);
  const dim3 grid((canvas.width + 15) / 16, (canvas.height + 15) / 16);
  TransformBgr<<<grid, block, 0, work.stream>>>(
      work.source, source.size, canvas, content, fill, format, work.destination);
  work.Download(output);
}

}  // namespace uniice::vision::image
