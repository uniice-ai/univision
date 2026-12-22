# 实时推流怎样限制积压

适用 GStreamer 1.20 及以上的实时预览。2026-12-22 核对接口，以下为工程推导，未做网络压测。

摄像头每秒产生 30 帧，编码器只能处理 20 帧时，若完全不丢帧，一分钟后就会积压约 600 帧。增加缓存会推迟溢出，也会让观众看到更早的画面。

1. 先划分可丢弃的数据。预览可以在编码前丢弃旧原始帧。随意删除已编码的参考帧会影响后续解码。需要完整归档的录像应独立设计吞吐和持久化策略。
2. 检查每一层队列。应用的有界队列无法约束 appsrc 内部缓存。可用 `max-buffers=2 leaky-type=downstream block=false`，配合单独的发布线程。下游 queue 的帧数、字节和时间限制以先到者为准。
3. 断开接收端，分别观察生产计数、队列水位和输出帧龄。若队列很浅但帧龄持续上升，继续查编码器和接收端缓存。用同一单调时钟计算本地耗时，跨主机需要额外的时钟同步证据。

接口依据见 [appsrc 属性与版本](https://gstreamer.freedesktop.org/documentation/app/appsrc.html) 和 [queue 限制与泄漏策略](https://gstreamer.freedesktop.org/documentation/coreelements/queue.html)。示例为自写参数，未转载第三方代码。升级插件后重新核对属性。
