# 变更记录

## Unreleased

- 对照 [A2–A10 子需求和设计](docs/README.md)接入 V4L2、YOLOv8、ONNX Runtime、TensorRT、简化 ByteTrack、规则引擎、可视化和 GStreamer，提供 ROS 2 Humble 节点与组件。
- 增加 CPU 和 RTX 镜像、[预训练模型](model/README.md)、[依赖源码](third_libs/README.md)、独立回放、基准与重连测试。主项目采用 MIT。
- Jetson 和 RK 仅实现可选路径，设备与长稳缺项见[验证记录](docs/validation.md)。

### 调整

- [日志配额](docs/design/DES-0002.md)改为最多 20 个文件，每个最多 10 MiB。旧配置的 max_size_mb 超过 10 时需要调整。

- 按 [REQ-0004](docs/req/REQ-0004.md) 和 [DES-0004](docs/design/DES-0004.md) 统一源码、测试及产物布局。下游头文件前缀改为 `univision/common/`，发布入口改为 `bin/univision`。已在 amd64 容器验证。

### 新增

- Core 新增 [RingBuffer](docs/wiki/ring_buffer.md)，支持固定容量覆盖、随机访问和批量移除。已接入 Core 测试源码，已通过容器测试。见 [REQ-0006](docs/req/REQ-0006.md)、[DES-0006](docs/design/DES-0006.md)。

- 主程序支持 `-v` 和 `--version`，版本定义与提交快照管理集中到 [univision/version](univision/version/README.md)。发布镜像允许直接传入版本选项。见 [REQ-0005](docs/req/REQ-0005.md)、[DES-0005](docs/design/DES-0005.md)，已通过容器测试。

- 独立日志目标、配置及统计接口，参见 [REQ-0002](docs/req/REQ-0002.md) 和 [DES-0002](docs/design/DES-0002.md)。
- 统一故障记录接口与[故障码表](docs/wiki/fault_codes.md)，覆盖完整示例的配置、日志初始化、目录降级和关闭后统计，参见 [REQ-0003](docs/req/REQ-0003.md) 和 [DES-0003](docs/design/DES-0003.md)。两项均待构建与运行验证。

- 2026-12-22 归档 UniVision [实施计划原文](docs/req/sources/original-plan.md)、[REQ-0001 总体需求](docs/req/REQ-0001.md)和 [DES-0001 设计提案](docs/design/DES-0001.md)。
- 建立[文档索引](docs/README.md)、[开发路线图](docs/roadmap.md)、[任务清单](TODO.md)及[候选依赖与 Docker 环境清单](docs/dependencies/README.md)。
