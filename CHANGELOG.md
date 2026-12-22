# UniVision 变更记录

按[开发路线](docs/roadmap.md)中的交付阶段倒序记录。版本由 [version.h](univision/version/version.h) 定义。每个标签指向包含版本源、变更记录和独立说明的同一个提交。

## Unreleased

早期合入主干的功能按各阶段实际验收范围归档。尚未正式发布的模块及验收缺口见[任务清单](TODO.md)和[验证记录](docs/validation.md)。预发布标签只代表相应里程碑的测试版本。

## v0.3.0-beta · CPU 图像与推理（功能预览，2026-12-22）

- add: 以 dff4173d、5960233f、aeef976c 为基础，交付 RGB 预处理、ONNX Runtime、YOLOv8n 解码、类内 NMS 和双路回放。
- add: 每路可设置 score_threshold 和 iou_threshold，默认 0.25 和 0.45。启动时拒绝无效类型和越界值。
- docs: 在流水线指南中说明每路检测阈值的配置方法。

运行前按 model/README.md 获取预训练模型。仅支持固定单输入和单输出模型，单张图片回归无法证明泛化精度。 [发布说明](docs/releases/v0.3.0-beta.md) · [A3 验收](docs/req/REQ-0008.md)

## v0.2.0-beta · 多路相机采集（功能预览，2026-12-22）

- add: 将 69994f8e 的 V4L2 单平面复制、独立采集线程、断流重试与 5ad80e85 的 Humble 相机节点纳入 A2。
- test: 增加四路断流恢复用例，同时持有重连前后的帧，核对设备、会话与缓冲归属。

使用设备需显式映射。缺少 1080p 30 FPS、四路物理设备、真实断线恢复和 24 小时长稳证据，暂不发布正式版。 [发布说明](docs/releases/v0.2.0-beta.md) · [A2 验收](docs/req/REQ-0007.md)

## v0.1.0 · 工程基础与 Core（正式版，2026-12-22）

- add: 建立 C++17 分层构建、CPU 开发和测试环境、统一部署目录及版本查询。
- add: 提供独立异步日志、故障码、YAML 配置、只读图像帧、有界队列、缓冲池和环形缓冲区。
- fix: 同一目录下同名日志流最多保留 20 个文件，当前文件计入配额，单文件最多 10 MiB。超长记录标记截断。

旧配置的 max_size_mb 超过 10 或 max_files 超过 20 时会被拒绝。正式支持范围限于 Core，主仓已有的感知模块按后续阶段验收。 [发布说明](docs/releases/v0.1.0.md) · [A1 验收](docs/req/REQ-0001.md)
