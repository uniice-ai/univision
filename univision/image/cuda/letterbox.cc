#include "univision/image/cuda/letterbox.h"

#include <stdexcept>

#include <cuda_runtime.h>

namespace uniice::vision::image {
namespace {

void Check(cudaError_t result) {
  if (result != cudaSuccess) throw std::runtime_error(cudaGetErrorString(result));
}

// 每次调用独占设备缓冲与流。异常发生时先等待读写结束，再释放内存。
struct Workspace {
  cudaStream_t stream = nullptr;
  std::uint8_t* source = nullptr;
  float* tensor = nullptr;

  Workspace() = default;
  Workspace(const Workspace&) = delete;
  Workspace& operator=(const Workspace&) = delete;
  ~Workspace() {
    if (stream) {
      cudaStreamSynchronize(stream);
      cudaStreamDestroy(stream);
    }
    if (tensor) cudaFree(tensor);
    if (source) cudaFree(source);
  }
};

__device__ float Interpolate(float a, float b, float weight) {
  return a + weight * (b - a);
}

__device__ float Normalize(float value, float scale) {
  return scale == 1.f / 255 ? value / 255.f : value * scale;
}

// 对齐 OpenCV 的半像素中心映射，边界复制，插值后先舍入到 RGB8 再归一化。
__global__ void ResizeAndPack(const std::uint8_t* src, int cols, int rows,
                              int width, int height, int left, int top,
                              int w, int h, TensorOptions options, float* dst) {
  const int x = blockIdx.x * blockDim.x + threadIdx.x;
  const int y = blockIdx.y * blockDim.y + threadIdx.y;
  if (x >= width || y >= height) return;
  const int area = width * height;
  const int offset = (y * width + x) * (options.channels_first ? 1 : 3);
  const int channel_stride = options.channels_first ? area : 1;
  if (x < left || x >= left + w || y < top || y >= top + h) {
    for (int c = 0; c < 3; ++c) {
      dst[c * channel_stride + offset] = Normalize(options.fill, options.scale);
    }
    return;
  }

  const float sx = fmaxf(0.f, (x - left + 0.5f) * cols / w - 0.5f);
  const float sy = fmaxf(0.f, (y - top + 0.5f) * rows / h - 0.5f);
  const int x0 = static_cast<int>(sx);
  const int y0 = static_cast<int>(sy);
  const int x1 = min(x0 + 1, cols - 1);
  const int y1 = min(y0 + 1, rows - 1);
  const auto* first = src + y0 * cols * 3;
  const auto* second = src + y1 * cols * 3;
  for (int c = 0; c < 3; ++c) {
    const float a = Interpolate(first[x0 * 3 + c], first[x1 * 3 + c], sx - x0);
    const float b = Interpolate(second[x0 * 3 + c], second[x1 * 3 + c], sx - x0);
    dst[c * channel_stride + offset] =
        Normalize(roundf(Interpolate(a, b, sy - y0)), options.scale);
  }
}

}  // namespace

void PrepareCuda(const std::uint8_t* rgb, std::size_t stride, int cols, int rows,
                 int width, int height, const TensorOptions& options,
                 Letterbox* output) {
  // 1. 只传输有效行，排除采集驱动添加的填充字节。
  Workspace work;
  const std::size_t row_bytes = 3 * cols;
  const auto bytes = output->rgb.size() * sizeof(float);
  Check(cudaStreamCreateWithFlags(&work.stream, cudaStreamNonBlocking));
  Check(cudaMalloc(&work.source, row_bytes * rows));
  Check(cudaMalloc(&work.tensor, bytes));
  Check(cudaMemcpy2DAsync(work.source, row_bytes, rgb, stride, row_bytes, rows,
                          cudaMemcpyHostToDevice, work.stream));

  // 2. 一次访存流程完成双线性缩放、填充、归一化和通道重排。
  const dim3 block(16, 16);
  const dim3 grid((width + 15) / 16, (height + 15) / 16);
  ResizeAndPack<<<grid, block, 0, work.stream>>>(
      work.source, cols, rows, width, height, output->left, output->top,
      output->width, output->height, options, work.tensor);
  Check(cudaGetLastError());

  // 3. 推理引擎目前只接收主机张量，完成回传后才能交接。
  Check(cudaMemcpyAsync(output->rgb.data(), work.tensor, bytes,
                        cudaMemcpyDeviceToHost, work.stream));
  Check(cudaStreamSynchronize(work.stream));
}

}  // namespace uniice::vision::image
