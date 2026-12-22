#include "univision/inference/engine.h"

#include <cmath>
#include <cstring>
#include <stdexcept>

#include <rknn_api.h>

namespace uniice::vision::inference {
namespace {
void Check(int status) {
  if (status != RKNN_SUCC) {
    throw std::runtime_error("RKNN status " + std::to_string(status));
  }
}

struct Context {
  rknn_context handle{};
  ~Context() { if (handle) rknn_destroy(handle); }
};

class RknnEngine final : public Engine {
 public:
  explicit RknnEngine(const std::string& path) {
    // 转换时使用已归一化 RGB 输入，模型内部不能再次除以 255。
    auto& ctx = context_.handle;
    Check(rknn_init(&ctx, const_cast<char*>(path.c_str()), 0, 0, nullptr));
    rknn_input_output_num io{};
    Check(rknn_query(ctx, RKNN_QUERY_IN_OUT_NUM, &io, sizeof(io)));
    if (io.n_input != 1 || io.n_output != 1) {
      throw std::invalid_argument("RKNN expects one input and one output");
    }
    rknn_tensor_attr src{}, dst{};
    Check(rknn_query(ctx, RKNN_QUERY_INPUT_ATTR, &src, sizeof(src)));
    Check(rknn_query(ctx, RKNN_QUERY_OUTPUT_ATTR, &dst, sizeof(dst)));
    // 三维输出允许无图像布局标记，但不能把分块或通道后置数据当成连续通道。
    if (src.n_dims != 4 || dst.n_dims != 3 ||
        (dst.fmt != RKNN_TENSOR_NCHW && dst.fmt != RKNN_TENSOR_UNDEFINED)) {
      throw std::invalid_argument("unsupported RKNN tensor layout");
    }
    for (const auto* attr : {&src, &dst}) {
      if (attr->qnt_type == RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC &&
          (!std::isfinite(attr->scale) || attr->scale <= 0)) {
        throw std::invalid_argument("invalid RKNN quantization scale");
      }
    }
    if (src.fmt == RKNN_TENSOR_NHWC) {
      in_ = {src.dims[0], src.dims[3], src.dims[1], src.dims[2]};
    } else if (src.fmt == RKNN_TENSOR_NCHW) {
      in_.assign(src.dims, src.dims + 4);
    } else {
      throw std::invalid_argument("unsupported RKNN input");
    }
    out_.assign(dst.dims, dst.dims + 3);
    if (Elements(in_) != src.n_elems || Elements(out_) != dst.n_elems) {
      throw std::invalid_argument("inconsistent RKNN element count");
    }
  }

  Shape InputShape() const override { return in_; }
  Shape OutputShape() const override { return out_; }

  std::vector<float> Run(const std::vector<float>& input) override {
    if (input.size() != Elements(in_)) throw std::invalid_argument("input size");
    auto ctx = context_.handle;
    rknn_input src{};
    src.type = RKNN_TENSOR_FLOAT32;
    src.fmt = RKNN_TENSOR_NCHW;
    src.buf = const_cast<float*>(input.data());
    src.size = input.size() * sizeof(float);
    std::vector<float> result(Elements(out_));
    rknn_output dst{};
    dst.want_float = 1;
    // 1. 由运行库分配反量化输出，模型原始字节数不代表转换后的 FP32 长度。
    dst.is_prealloc = 0;
    Check(rknn_inputs_set(ctx, 1, &src));
    Check(rknn_run(ctx, nullptr));
    Check(rknn_outputs_get(ctx, 1, &dst, nullptr));
    // 2. 仅复制完整张量。先归还运行库缓冲，再报告长度错误。
    const auto bytes = result.size() * sizeof(float);
    const bool valid = dst.buf != nullptr && dst.size == bytes;
    if (valid) std::memcpy(result.data(), dst.buf, bytes);
    Check(rknn_outputs_release(ctx, 1, &dst));
    if (!valid) throw std::runtime_error("unexpected RKNN float output size");
    return result;
  }

 private:
  Context context_;
  Shape in_, out_;
};
}  // namespace

std::unique_ptr<Engine> LoadRknn(const std::string& model) {
  return std::make_unique<RknnEngine>(model);
}
}  // namespace uniice::vision::inference
