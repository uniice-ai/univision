#include "univision/common/concurrency/bounded_queue.h"
#include "univision/common/memory/buffer_pool.h"
#include "univision/common/types/image_frame.h"

#include <future>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>

#include <gtest/gtest.h>

namespace uniice::vision::core {
namespace {

TEST(CoreStorage, RejectsZeroDimensions) {
  EXPECT_THROW(BoundedQueue<int>(0), std::invalid_argument);
  EXPECT_THROW(BufferPool(0, 1), std::invalid_argument);
  EXPECT_THROW(BufferPool(1, 0), std::invalid_argument);
}

TEST(BoundedQueueTest, DropsOldestAndDrainsOnStop) {
  BoundedQueue<int> queue(2);
  EXPECT_EQ(queue.high_watermark(), 0u);
  EXPECT_EQ(queue.Push(1), PushResult::kAccepted);
  EXPECT_EQ(queue.high_watermark(), 1u);
  EXPECT_EQ(queue.Push(2), PushResult::kAccepted);
  EXPECT_EQ(queue.Push(3), PushResult::kDroppedOldest);
  EXPECT_EQ(queue.size(), 2u);
  queue.Stop();
  queue.Stop();
  EXPECT_EQ(queue.Push(4), PushResult::kStopped);
  EXPECT_EQ(queue.WaitPop(), 2);
  EXPECT_EQ(queue.WaitPop(), 3);
  EXPECT_EQ(queue.high_watermark(), 2u);
  EXPECT_FALSE(queue.WaitPop());
}

TEST(BoundedQueueTest, StopReleasesWaitingConsumers) {
  BoundedQueue<int> queue(1);
  auto wait = [&queue] { return queue.WaitPop(); };
  auto first = std::async(std::launch::async, wait);
  auto second = std::async(std::launch::async, wait);
  queue.Stop();
  EXPECT_FALSE(first.get());
  EXPECT_FALSE(second.get());
}

TEST(BufferPoolTest, EvictionReleasesOnlyQueueReference) {
  BufferPool pool(2, 32);
  BoundedQueue<FrameConstPtr> queue(1);
  auto frame = std::make_shared<ImageFrame>();
  frame->buffer = pool.TryAcquire();
  ASSERT_TRUE(frame->buffer);
  EXPECT_EQ(queue.Push(frame), PushResult::kAccepted);
  auto next = std::make_shared<ImageFrame>();
  next->buffer = pool.TryAcquire();
  ASSERT_TRUE(next->buffer);
  EXPECT_EQ(queue.Push(std::move(next)), PushResult::kDroppedOldest);
  EXPECT_FALSE(pool.TryAcquire());
  frame.reset();
  EXPECT_EQ(pool.available(), 1u);
  queue.Stop();
  EXPECT_TRUE(queue.WaitPop());
  EXPECT_EQ(pool.available(), 2u);
}

TEST(BufferPoolTest, FrameOutlivesPoolAndBoundsCheckAvoidsOverflow) {
  ImageFrame frame;
  {
    BufferPool pool(1, 32);
    auto buffer = pool.TryAcquire();
    ASSERT_TRUE(buffer);
    buffer->data()[31] = 42;
    frame.buffer = std::move(buffer);
  }
  EXPECT_EQ(frame.buffer->data()[31], 42);
  frame.planes = {{0, 8, 16}, {16, 8, 16}};
  EXPECT_TRUE(frame.HasValidPlaneBounds());
  frame.planes.back().size = std::numeric_limits<std::size_t>::max();
  EXPECT_FALSE(frame.HasValidPlaneBounds());
}

}  // namespace
}  // namespace uniice::vision::core
