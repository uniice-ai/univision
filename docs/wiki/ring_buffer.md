# RingBuffer 使用指南

[需求](../req/REQ-0006.md) · [设计](../design/DES-0006.md) · [源码](../../univision/common/concurrency/ring_buffer.h)

适用于只关心最近 N 项的历史数据。容量在编译期确定，必须大于零。写满后自动覆盖最旧项，调用方需要保留全部记录时应选择其他存储方式。

```cpp
#include "univision/common/concurrency/ring_buffer.h"

void Example() {
  uniice::vision::core::RingBuffer<int, 3> values;
  for (int i = 1; i <= 4; ++i) values.push_back(i);
  // 当前顺序为 2、3、4，values[0] 为 2，values.back() 为 4。
  values.pop_front(2);
  // 剩余 4。
  values.clear();
}
```

| 操作 | 行为 |
| --- | --- |
| push_back(value) | 复制或移动追加 |
| emplace_back(args...) | 用参数构造并返回新增元素的引用。满载时需要可移动或可复制的 T |
| pop_front(n) | 默认移除一项，传 0 保持不变，超过大小则清空 |
| operator[] | 从最旧项开始按零基下标访问，调用者保证下标有效，调试模式下断言 |
| at(i)、front()、back() | 支持可写及只读访问。越界或空容器访问首尾时抛出 std::out_of_range |
| size()、capacity()、empty()、full() | 查询当前数量、固定容量及空满状态 |
| clear() | 销毁全部在用元素，保留槽位供复用 |

## 缓存图像帧

同时包含 `univision/common/types/image_frame.h`。以下示例位于 `uniice::vision::core` 命名空间内。

```cpp
RingBuffer<FrameConstPtr, 30> history;
history.push_back(frame);
FrameConstPtr latest = history.back();
history.clear();
// latest 持有自己的引用，仍可读取图像帧。
```

容器不内置锁。跨线程访问时应在锁内复制共享指针，再解锁处理。不要在元素被覆盖、移除或清空后继续使用该槽位的引用。若生产者必须先借到下一块缓冲才能写入满载缓存，需要为新帧及其他消费者仍持有的帧预留池容量。
