#include "univision/inference/engine.h"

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
    if (src.n_dims != 4 || dst.n_dims != 3 || dst.fmt == RKNN_TENSOR_NHWC) {
      throw std::invalid_argument("unsupported RKNN tensor layout");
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
    dst.is_prealloc = 1;
    dst.buf = result.data();
    dst.size = result.size() * sizeof(float);
    // 请求运行库完成布局转换及输出反量化，及时归还运行库资源。
    Check(rknn_inputs_set(ctx, 1, &src));
    Check(rknn_run(ctx, nullptr));
    Check(rknn_outputs_get(ctx, 1, &dst, nullptr));
    Check(rknn_outputs_release(ctx, 1, &dst));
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
