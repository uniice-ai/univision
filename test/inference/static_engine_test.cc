#include "univision/inference/static_engine.h"

#include <stdexcept>
#include <utility>

#include <gtest/gtest.h>

namespace uniice::vision::inference {
namespace {

class Probe final : public StaticEngine {
 public:
  using StaticEngine::SetBindings;
  int runs = 0;

 private:
  void Execute(const std::vector<const float*>& in,
               const std::vector<float*>& out) override {
    ++runs;
    out[0][0] = in[0][0] - in[1][0];
  }
};

TEST(StaticEngine, RejectsBadNamesAndSizesBeforeRegistering) {
  Probe engine;
  const std::vector<TensorInfo> valid{{"x", {1}}};
  for (const std::vector<TensorInfo>& bad :
       std::vector<std::vector<TensorInfo>>{
           {}, {{"", {1}}}, {{"x", {2}}, {"x", {1}}},
           {{"x", {1, -1}}}, {{"x", {67108864}}, {"y", {1}}}}) {
    EXPECT_THROW(engine.SetBindings(bad, valid), std::invalid_argument);
    EXPECT_THROW(engine.SetBindings(valid, bad), std::invalid_argument);
  }
  engine.SetBindings(valid, valid);
  EXPECT_THROW(engine.SetBindings(valid, valid), std::logic_error);
}

TEST(StaticEngine, ReordersByNameAndRejectsIncompleteRequests) {
  Probe engine;
  engine.SetBindings({{"a", {1}}, {"b", {1}}}, {{"difference", {1}}});
  Tensor a{{"a", {1}}, {7}};
  Tensor b{{"b", {1}}, {2}};
  EXPECT_THROW(engine.Run({7}), std::invalid_argument);
  EXPECT_THROW(engine.InputShape(), std::invalid_argument);
  EXPECT_THROW(engine.Infer({a}), std::invalid_argument);
  EXPECT_THROW(engine.Infer({a, a}), std::invalid_argument);
  auto invalid = b;
  invalid.info.name = "other";
  EXPECT_THROW(engine.Infer({a, invalid}), std::invalid_argument);
  invalid = b;
  invalid.info.shape = {1, 1};
  EXPECT_THROW(engine.Infer({a, invalid}), std::invalid_argument);
  invalid = b;
  invalid.values.clear();
  EXPECT_THROW(engine.Infer({a, invalid}), std::invalid_argument);
  EXPECT_EQ(engine.runs, 0);
  const auto first = engine.Infer({b, a});
  b.values[0] = 8;
  const auto second = engine.Infer({a, b});
  EXPECT_EQ(engine.runs, 2);
  EXPECT_EQ(first.at(0).values.at(0), 5);
  EXPECT_EQ(second.at(0).values.at(0), -1);
}

class LegacyEngine final : public Engine {
 public:
  Shape InputShape() const override { return {1}; }
  Shape OutputShape() const override { return {1}; }
  std::vector<float> Run(const std::vector<float>& input) override { return input; }
};

TEST(StaticEngine, AdaptsExistingSingleTensorImplementations) {
  LegacyEngine engine;
  Tensor input{engine.GetInputInfo().at(0), {42}};
  auto result = engine.Infer({input});
  EXPECT_EQ(result.at(0).info.name, "output");
  EXPECT_EQ(result.at(0).values.at(0), 42);
  input.values.clear();
  EXPECT_THROW(engine.Infer({input}), std::invalid_argument);
}

}  // namespace
}  // namespace uniice::vision::inference
