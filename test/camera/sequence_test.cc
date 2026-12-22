#include "univision/camera/linux/sequence.h"

#include <cstdint>

#include <gtest/gtest.h>

namespace uniice::vision::camera::internal {
namespace {

constexpr std::uint64_t kCycle = std::uint64_t{1} << 32;
constexpr std::uint32_t kHalf = std::uint32_t{1} << 31;

TEST(SequenceExtenderTest, RejectsDuplicatesAndOutOfOrderWithoutAdvancing) {
  SequenceExtender sequence;
  EXPECT_EQ(sequence.Extend(17), 17u);
  EXPECT_FALSE(sequence.Extend(17));
  EXPECT_FALSE(sequence.Extend(15));
  EXPECT_FALSE(sequence.Extend(16));
  EXPECT_EQ(sequence.Extend(20), 20u);
}

TEST(SequenceExtenderTest, WrapsAndRejectsLateFramesFromPreviousCycle) {
  SequenceExtender sequence;
  EXPECT_EQ(sequence.Extend(0xffffffffu), kCycle - 1);
  EXPECT_EQ(sequence.Extend(0), kCycle);
  EXPECT_FALSE(sequence.Extend(0xffffffffu));
  EXPECT_FALSE(sequence.Extend(0));
  EXPECT_EQ(sequence.Extend(1), kCycle + 1);
}

TEST(SequenceExtenderTest, PreservesGapsAcrossMultipleWraps) {
  SequenceExtender sequence;
  EXPECT_EQ(sequence.Extend(0xfffffffdu), kCycle - 3);
  EXPECT_EQ(sequence.Extend(2), kCycle + 2);
  EXPECT_EQ(sequence.Extend(kHalf + 1), kCycle + kHalf + 1);
  EXPECT_EQ(sequence.Extend(0xfffffffeu), 2 * kCycle - 2);
  EXPECT_EQ(sequence.Extend(3), 2 * kCycle + 3);
}

TEST(SequenceExtenderTest, RejectsAmbiguousHalfCycleAndResetsForStreamOn) {
  SequenceExtender sequence;
  EXPECT_EQ(sequence.Extend(0), 0u);
  EXPECT_FALSE(sequence.Extend(kHalf));
  EXPECT_FALSE(sequence.Extend(kHalf + 1));
  EXPECT_EQ(sequence.Extend(kHalf - 1), kHalf - 1);
  sequence.Reset();
  EXPECT_EQ(sequence.Extend(1), 1u);
}

}  // namespace
}  // namespace uniice::vision::camera::internal
