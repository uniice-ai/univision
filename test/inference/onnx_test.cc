#include "univision/inference/engine.h"

#include <stdexcept>

#include <gtest/gtest.h>

namespace uniice::vision::inference {
namespace {

TEST(OnnxEngine, ReducesChannelsAndReusesSessionAfterBadInput) {
  auto engine = LoadOnnx(UV_MEAN_MODEL);
  EXPECT_EQ(engine->InputShape(), Shape({1, 3, 6, 4}));
  EXPECT_EQ(engine->OutputShape(), Shape({1, 6, 4}));
  EXPECT_THROW(engine->Run({1.f}), std::invalid_argument);

  // 三个通道分别为 i、24+i、48+i，逐像素均值应为 24+i。
  std::vector<float> input(72);
  for (std::size_t i = 0; i < input.size(); ++i) input[i] = i;
  const auto output = engine->Run(input);
  ASSERT_EQ(output.size(), 24u);
  for (std::size_t i = 0; i < output.size(); ++i) {
    EXPECT_FLOAT_EQ(output[i], 24.f + i);
  }
  EXPECT_EQ(engine->Run(std::vector<float>(72)), std::vector<float>(24));
}

}  // namespace
}  // namespace uniice::vision::inference
