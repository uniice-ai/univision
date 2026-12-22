#include "test/inference/box_parity.h"

#include <limits>
#include <stdexcept>

#include <gtest/gtest.h>

namespace uniice::vision::testing {
namespace {

core::Detection Box(float x, int label = 0) {
  return {x, 2, 10, 8, 0.75f, label};
}

TEST(BoxParity, EmptyAndReorderedSets) {
  const auto empty = CompareBoxes({}, {}, 0, 0);
  EXPECT_EQ(empty.pixels, 0);
  EXPECT_EQ(empty.confidence, 0);
  const auto result = CompareBoxes({Box(0), Box(5, 1)}, {Box(5, 1), Box(0)}, 0, 0);
  EXPECT_EQ(result.pixels, 0);
  EXPECT_EQ(result.confidence, 0);
}

TEST(BoxParity, ReassignsContestedCandidate) {
  // x=1 能匹配两个实际框，但 x=0 只能匹配第一个。
  const auto result = CompareBoxes({Box(1), Box(0)}, {Box(0), Box(2)}, 1, 0);
  EXPECT_EQ(result.pixels, 1);
  EXPECT_THROW(CompareBoxes({Box(0), Box(0)}, {Box(0), Box(2)}, 1, 0),
               std::runtime_error);
}

TEST(BoxParity, ChecksCornersAndConfidenceIndependently) {
  auto moved = Box(1);
  moved.width += 2;
  auto changed = Box(5, 1);
  changed.score -= 0.125f;
  const auto result = CompareBoxes({Box(0), Box(5, 1)}, {changed, moved}, 3, 0.125);
  EXPECT_EQ(result.pixels, 3);
  EXPECT_EQ(result.confidence, 0.125);
  EXPECT_THROW(CompareBoxes({Box(0)}, {moved}, 2, 0), std::runtime_error);
  EXPECT_THROW(CompareBoxes({Box(5, 1)}, {changed}, 0, 0.1), std::runtime_error);
}

TEST(BoxParity, RejectsMissingExtraOrWrongClass) {
  EXPECT_THROW(CompareBoxes({Box(0)}, {}, 0, 0), std::runtime_error);
  EXPECT_THROW(CompareBoxes({}, {Box(0)}, 0, 0), std::runtime_error);
  EXPECT_THROW(CompareBoxes({Box(0)}, {Box(0, 1)}, 0, 0), std::runtime_error);
}

TEST(BoxParity, RejectsInvalidInputsEvenWhenIdentical) {
  auto invalid = Box(std::numeric_limits<float>::quiet_NaN());
  EXPECT_THROW(CompareBoxes({invalid}, {invalid}, 1, 1), std::runtime_error);
  invalid = Box(0);
  invalid.score = std::numeric_limits<float>::infinity();
  EXPECT_THROW(CompareBoxes({Box(0)}, {invalid}, 1, 1), std::runtime_error);
  invalid = Box(0);
  invalid.width = 0;
  EXPECT_THROW(CompareBoxes({invalid}, {invalid}, 1, 1), std::runtime_error);
  invalid = Box(0);
  invalid.height = -1;
  EXPECT_THROW(CompareBoxes({invalid}, {invalid}, 1, 1), std::runtime_error);
  EXPECT_THROW(CompareBoxes({}, {}, -1, 0), std::runtime_error);
  EXPECT_THROW(CompareBoxes({}, {}, 0, std::numeric_limits<double>::quiet_NaN()),
               std::runtime_error);
}

}  // namespace
}  // namespace uniice::vision::testing
