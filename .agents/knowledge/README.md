# 项目知识索引

按问题检索。架构与模块先查项目入口和仓库指南，依赖查[注册表](../repositories/registry.md)，协议查权威定义，历史决策、故障和性能证据查[任务记录](../tasks/README.md)。

有长期复用价值时，由获授权的维护者按主题增加相对链接，注明适用版本、证据、最后核实日期和失效条件。已有文档仅索引，缺少来源才补充专题。故障记录区分症状、原因和复验，性能记录保留负载与环境。模块关系可用 Mermaid 流程图，跨进程交互可用时序图。来源变动时先复核，再更新或撤下索引。

## 长期信息去向

- 当前架构、模块和接口查项目 docs/wiki/，需求与方案按 REQ 和 DES 查 docs/req/ 与 docs/design/。
- 版本依据查 CHANGELOG.md 和 docs/releases/，环境依据查 docs/dependencies/。
- 故障证据查 docs/troubleshooting/。通用笔记仅在已存在时索引 docs/notes/，知识检索不自动启用 Noter。

以上为项目根相对位置。实际存在后再添加相对链接。索引行记录主题、适用版本、权威位置、核实日期和失效条件。跨版本结论需回到原文核实。

## 视觉基础

- [V4L2 缓冲区使用权](../../docs/notes/media/capture-ownership.md)适用 Linux MMAP，2026-12-22 核对内核接口。更换内存模型后复核。
- [实时推流背压](../../docs/notes/media/live-backpressure.md)适用 GStreamer 1.20 及以上，2026-12-22 核对 appsrc 和 queue。更换插件或要求无损录像时复核。

## Linux 工程

- [共享库符号与增量构建](../../docs/notes/linux/shared-library-link.md)适用 GNU ld 和 CMake 3.22，2026-12-22 核对。切换链接器或插件加载方式时复核。
- [发布容器与测试对象](../../docs/notes/linux/runtime-evidence.md)适用 Linux Docker 和 dpkg，2026-12-22 核对。

## ROS 2

- [可靠事件的确认时序](../../docs/notes/ros2/reliable-ack.md)适用 Humble 和 Fast DDS 2.6.12，2026-12-22 核对。

## 模型部署

- [检测模型部署接口](../../docs/notes/media/yolo-export.md)适用 Ultralytics 8.3.228，2026-12-22 核对。

## 本地文件交付

- [追加文件的重试边界](../../docs/notes/linux/event-delivery.md)适用 Linux 普通文件，2026-12-22 核对。

- [如何发现输入张量绑反](../../docs/notes/media/tensor-bindings.md)适用静态 FP32，2026-12-22 核对，动态形状需另验。

- [二维图像裁剪的行跨度](../../docs/notes/media/image-stride.md)适用交错三通道主机图像，2026-12-22 核对。多平面布局需逐面计算，插值规则随 OpenCV 版本复核。

- [多路回放的吞吐量](../../docs/notes/media/replay-throughput.md)适用按需解码的多通道文件，2026-12-22 核对。定频输入需另查队列。

- [RTSP 重连后的画面验证](../../docs/notes/media/rtsp-restart.md)适用可控制测试帧的 RTSP 会话，2026-12-22 核对。更换 GStreamer 版本或转码方式时需复核断线行为与画面标记。

- [自训检测模型的部署验证](../../docs/notes/media/training-parity.md)适用静态目标检测模型，2026-12-22 核对。变更前后处理或输出结构后复核。
