#include "univision/common/concurrency/ring_buffer.h"

#include <gtest/gtest.h>

#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include "univision/common/memory/buffer_pool.h"
#include "univision/common/types/image_frame.h"

namespace uniice::vision::core {
namespace {

TEST(RingBufferTest, EmptyAndCheckedAccess) {
  RingBuffer<int, 3> buffer;
  const auto& view = buffer;
  EXPECT_TRUE(view.empty());
  EXPECT_FALSE(view.full());
  EXPECT_EQ(view.capacity(), 3u);
  EXPECT_EQ(view.size(), 0u);
  EXPECT_THROW(buffer.front(), std::out_of_range);
  EXPECT_THROW(buffer.back(), std::out_of_range);
  EXPECT_THROW(view.front(), std::out_of_range);
  EXPECT_THROW(view.back(), std::out_of_range);
  EXPECT_THROW(view.at(0), std::out_of_range);
  buffer.pop_front();
  buffer.emplace_back(1) = 2;
  EXPECT_EQ(view[0], 2);
  EXPECT_THROW(buffer.at(1), std::out_of_range);
  buffer.at(0) = 3;
  EXPECT_EQ(view.at(0), 3);
}

TEST(RingBufferTest, SingleSlotCanCopyItsOwnFront) {
  RingBuffer<std::string, 1> buffer;
  buffer.emplace_back(100, 'x');
  buffer.push_back(buffer.front());
  EXPECT_EQ(buffer.back(), std::string(100, 'x'));
  buffer.push_back("next");
  EXPECT_TRUE(buffer.full());
  EXPECT_EQ(buffer.front(), "next");
}

TEST(RingBufferTest, WrapsDropsAndReusesInLogicalOrder) {
  RingBuffer<int, 3> buffer;
  const auto& view = buffer;
  for (int i = 0; i < 100; ++i) {
    buffer.push_back(i);
    EXPECT_EQ(view.back(), i);
    if (i >= 2) {
      EXPECT_TRUE(view.full());
      EXPECT_EQ(view.front(), i - 2);
      EXPECT_EQ(view[1], i - 1);
    }
  }
  buffer.pop_front(0);
  EXPECT_EQ(buffer.size(), 3u);
  buffer.pop_front(2);
  EXPECT_EQ(buffer.size(), 1u);
  buffer.push_back(100);
  EXPECT_EQ(buffer[0], 99);
  EXPECT_EQ(buffer[1], 100);
  buffer.pop_front(std::numeric_limits<std::size_t>::max());
  EXPECT_TRUE(buffer.empty());
  buffer.push_back(101);
  buffer.clear();
  buffer.push_back(102);
  EXPECT_EQ(buffer.front(), 102);
}

TEST(RingBufferTest, SupportsMoveOnlyValues) {
  RingBuffer<std::unique_ptr<int>, 2> buffer;
  auto value = std::make_unique<int>(1);
  buffer.push_back(std::move(value));
  EXPECT_FALSE(value);
  buffer.push_back(std::make_unique<int>(2));
  buffer.push_back(std::move(buffer.front()));
  EXPECT_EQ(*buffer.front(), 2);
  EXPECT_EQ(*buffer.back(), 1);
}

struct Item {
  explicit Item(int number) : value(number) {
    if (number < 0) throw std::invalid_argument("negative");
  }
  Item(const Item&) = delete;
  Item(Item&& other) : value(other.value) {
    if (value == 42) throw std::runtime_error("move failed");
  }
  int value;
};

TEST(RingBufferTest, FailedConstructionKeepsRemainingItemsUsable) {
  RingBuffer<Item, 2> buffer;
  EXPECT_THROW(buffer.emplace_back(-1), std::invalid_argument);
  EXPECT_TRUE(buffer.empty());
  buffer.emplace_back(1);
  buffer.emplace_back(2);
  EXPECT_THROW(buffer.emplace_back(-1), std::invalid_argument);
  EXPECT_EQ(buffer.front().value, 1);
  EXPECT_THROW(buffer.emplace_back(42), std::runtime_error);
  EXPECT_EQ(buffer.size(), 1u);
  EXPECT_EQ(buffer.front().value, 2);
  buffer.emplace_back(3);
  EXPECT_EQ(buffer.back().value, 3);
}

TEST(RingBufferTest, RecyclingFollowsLastFrameReference) {
  BufferPool pool(3, 32);
  RingBuffer<FrameConstPtr, 2> frames;
  auto add_frame = [&] {
    auto frame = std::make_shared<ImageFrame>();
    frame->buffer = pool.TryAcquire();
    ASSERT_TRUE(frame->buffer);
    frames.push_back(std::move(frame));
  };
  add_frame();
  add_frame();
  auto retained = frames.front();
  add_frame();
  EXPECT_EQ(pool.available(), 0u);
  retained.reset();
  EXPECT_EQ(pool.available(), 1u);
  frames.pop_front();
  EXPECT_EQ(pool.available(), 2u);
  frames.clear();
  EXPECT_EQ(pool.available(), 3u);
}

}  // namespace
}  // namespace uniice::vision::core
