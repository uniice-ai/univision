# UniVision 项目文档

2026-12-22 首次归档。本文档涵盖采集、推理、跟踪、事件检测与视频输出。开发验证以 [develop 任务记录](../TODO.md) 为准，发布范围以版本档案为准。

[版本档案](releases/README.md) · [变更记录](../CHANGELOG.md)

[当前流水线](wiki/pipeline.md) · [容器部署](wiki/deployment.md) · [验证记录](validation.md) · [按测试项归档](acceptance/README.md)

[启动参数与别名](design/DES-0032.md) · [启动需求](req/REQ-0032.md)

| 阅读目的 | 入口 |
| --- | --- |
| 微调 YOLO 并部署 | [需求拆分](req/REQ-0016.md) · [设计](design/DES-0016.md) · [操作指南](../univision_yolo/README.md) |
| 独立链接跟踪、事件、绘制和推流 | [模块边界](req/REQ-0017.md) · [链接与输入约定](design/DES-0017.md) |
| 排查帧号回绕与模型输出不匹配 | [需求](req/REQ-0018.md) · [校验策略](design/DES-0018.md) |
| 保存与排查独立模式事件 | [使用说明](wiki/events.md) · [需求拆分](req/REQ-0019.md) · [设计](design/DES-0019.md) |
| 定位采集丢帧与断流 | [需求](req/REQ-0020.md) · [诊断口径](design/DES-0020.md) |
| 同时使用 CPU 与 CUDA 预处理 | [配置](wiki/image.md) · [需求](req/REQ-0021.md) · [组件接入](design/DES-0021.md) |
| 接入多输入与多输出模型 | [需求](req/REQ-0022.md) · [绑定示例](design/DES-0022.md) |
| 使用 CUDA 处理主机图像 | [需求](req/REQ-0023.md) · [实现与验证](design/DES-0023.md) |
| 测量四路 1080p 离线吞吐量 | [需求](req/REQ-0024.md) · [复现方法](design/DES-0024.md) |
| 验证 RTSP 的 TCP 与 UDP 重连 | [需求](req/REQ-0025.md) · [复现方法](design/DES-0025.md) |
| 排查 RTSP 断线时的 GLib 断言 | [需求](req/REQ-0026.md) · [原因及回归方法](design/DES-0026.md) |
| 核对 PT、ONNX 与 TensorRT 检测框 | [需求](req/REQ-0027.md) · [逐框验证](design/DES-0027.md) |
| 验证自训 YOLO 在 CPU 与 RTX 的部署结果 | [需求](req/REQ-0028.md) · [训练与 C++ 回放](design/DES-0028.md) |
| 按区域统计目标和告警 | [需求](req/REQ-0029.md) · [示例](wiki/events.md) · [设计](design/DES-0029.md) |
| RTSP 重启前后视频码率 | [需求](req/REQ-0030.md) · [设计与复验](design/DES-0030.md) |
| 核对最初建议与示例 | [用户提供的实施计划原文](req/sources/original-plan.md)，2026-12-22 收到，未标版本 |
| 查目标、边界和验收证据 | [REQ-0001 总体需求](req/REQ-0001.md) |
| 复现相机稳定性验证 | [无设备检查与实机长测](wiki/camera-soak.md) |
| 使用图像、推理和检测库 | [模块接口和迁移](wiki/image.md) |
| 查模块接口和设计取舍 | [DES-0001 总体设计提案](design/DES-0001.md) |
| 独立日志 | [REQ-0002](req/REQ-0002.md) · [DES-0002](design/DES-0002.md) |
| 故障记录 | [REQ-0003](req/REQ-0003.md) · [DES-0003](design/DES-0003.md) · [故障码速查](wiki/fault_codes.md) |
| 仓库布局与产物 | [REQ-0004](req/REQ-0004.md) · [DES-0004](design/DES-0004.md) |
| 版本维护与查询 | [版本模块](../univision/version/README.md) · [REQ-0005](req/REQ-0005.md) · [DES-0005](design/DES-0005.md) |
| 固定容量环形缓冲区 | [使用指南](wiki/ring_buffer.md) · [REQ-0006](req/REQ-0006.md) · [DES-0006](design/DES-0006.md) |
| 查开发顺序和退出条件 | [开发路线图](roadmap.md) |
| 查平台、候选依赖及环境缺项 | [依赖与 Docker 环境](dependencies/README.md) |
| 更新进度和查实际变更 | [任务清单](../TODO.md) · [变更记录](../CHANGELOG.md) |

原文第 1、13 章对应需求，第 2–10、14 章对应设计，第 11 章对应依赖，第 12 章对应路线图。原文作为来源快照保留，后续调整在对应正文追加修订依据。以 A1–A10 关联任务和验证证据。当前实现及限制见本页顶部链接。

## [通用技术笔记](notes/README.md)

## 感知流水线子需求
- A2 [多路相机](req/REQ-0007.md) · [设计](design/DES-0007.md)
- A3 [CPU 检测](req/REQ-0008.md) · [设计](design/DES-0008.md)
- A4 [帧同步与绘制](req/REQ-0009.md) · [设计](design/DES-0009.md)
- A5 [实时推流](req/REQ-0010.md) · [设计](design/DES-0010.md)
- A6 [NVIDIA 加速](req/REQ-0011.md) · [设计](design/DES-0011.md)
- A7 [RK3588 加速](req/REQ-0012.md) · [设计](design/DES-0012.md)
- A8 [多目标跟踪](req/REQ-0013.md) · [设计](design/DES-0013.md)
- A9 [事件检测](req/REQ-0014.md) · [设计](design/DES-0014.md)
- A10 [交付与复现](req/REQ-0015.md) · [设计](design/DES-0015.md)
