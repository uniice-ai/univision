# CHANGELOG

本文档按版本记录 `UniVision` 的重要变更。各阶段的验收结果和已知限制见[版本档案](docs/releases/README.md)。

[v1.0.0] - 2026-12-22

Add:
1. 增加 V4L2 设备只读枚举，按像素格式报告分辨率和帧率。
2. 新增 YOLO 检测数据校验、微调、图片与视频推理和静态 ONNX 导出，实验产物保存在 `model/my_train/`。
3. 将跟踪、事件、绘制和推流拆为独立动态库，支持直接对外部轨迹执行事件规则。
4. 增加 YOLOv8s 权重准备和两种预训练模型的 PT、ONNX、C++ 回放核对脚本。
5. 支持独立模式按配置追加 JSONL 事件文件，提供有界队列、失败重试和退出排空。
6. 增加设备采集统计、断流恢复耗时、跟踪缺号和队列峰值，ROS 2 实时相机节点按秒发布诊断。
7. 检测器支持注入预处理器、推理引擎和解码器。独立通道与 ROS 2 可分别选择预处理，RTX 发布镜像增加 CUDA 张量转换。
8. ONNX Runtime 和 TensorRT 支持按名称绑定多个静态 FP32 输入和输出，保留单张量接口。
9. CUDA 图像处理器支持裁剪、缩放、等比填充和颜色转换，BGR 输入可同步只读借用。
10. 增加四路 1080p 离线回放测试，逐路核对帧序号、检测、跟踪和事件，并采样进程内存。
11. RTSP 重启测试可指定 UDP，服务端、发布端和两个接收探针统一使用所选传输协议。
12. 增加 YOLOv8n 逐框对照测试，覆盖 CPU、CUDA 预处理与 ONNX Runtime、TensorRT 的四种组合。
13. 增加 CPU 和 RTX 训练到 C++ 检测的自动化验证，逐图对照 PT、ONNX 和本机生成的 TensorRT 引擎。
14. object_count 支持按指定区域统计活跃目标，保留全图计数和多条件组合。
15. RTSP 重启测试分别报告服务重启前后的编码视频字节数和平均码率。
16. 增加相机、板端、实景真值、跨机延迟和容器资源验收脚本。
17. 独立程序支持 univision_app --config，Humble 新增分模块启动入口及无需跟踪的检测框绘制。

Fix:
1. 修复 V4L2 帧号回绕后跟踪器持续拒帧的问题，过滤重复和迟到的驱动缓冲。
2. 校验 YOLOv8 三层网格候选数，拒绝将常见内置 NMS 输出当作原始检测头。
3. 分离普通与高等级异步日志队列，避免普通消息挤掉错误日志。修复流水线、事件和推流模块未使用各自日志级别的问题。
4. 修复独立推流测试链接旧库和缺少 OpenCV 视频依赖的问题。双路软件编码测试在 CUDA 构建中也可使用 CPU 预处理。
5. 由推流线程统一回收断开的 RTSP 会话，避免 GStreamer 内部重连与 RTP 发送并发访问旧连接。重启测试遇到 GLib 严重错误时失败。
6. 对齐 CUDA 与 OpenCV 的 8 位双线性缩放舍入方式，修复框数量一致但坐标或分数超差的问题。

Docs:
1. 补充[设备能力查询与短测方法](docs/wiki/camera-soak.md)和[720p MJPEG 实测记录](docs/validation.md)。
2. 补充 [YOLO 需求拆分](docs/req/REQ-0016.md)、[训练与部署指南](univision_yolo/README.md)和 CPU 回放结果。
3. 增加[模块链接与外部轨迹接入说明](docs/design/DES-0017.md)，补充 ROS 2 启用 ONNX 后的测试环境。
4. 补充[帧号回绕和检测头校验策略](docs/design/DES-0018.md)。
5. 增加[预训练模型复验步骤和容差](univision_yolo/README.md)。
6. 补充[独立模式事件配置与失败处理](docs/wiki/events.md)及[异步日志保护策略](docs/design/DES-0019.md)。
7. 补充[采集诊断指标口径](docs/design/DES-0020.md)和[720p 采集与推理短测记录](docs/validation.md)。
8. 补充[预处理配置](docs/wiki/image.md)和[检测器组件接入示例](docs/design/DES-0021.md)。
9. 补充[多张量推理示例](docs/design/DES-0022.md)和跨后端验证方法。
10. 增加 [CUDA 图像接口示例](docs/wiki/image.md)和[像素对照测试说明](docs/design/DES-0023.md)。
11. 增加[四路回放复现步骤](docs/design/DES-0024.md)和 [CPU、RTX 测量结果](docs/validation.md)。
12. 补充 [RTSP 断线重连测试指南](docs/design/DES-0025.md)和传输协议选择方法。
13. 记录 [RTSP 断线时的调用栈、会话处理与复验方法](docs/design/DES-0026.md)。
14. 记录 [PyTorch 参考框生成方法](docs/design/DES-0027.md)、模型摘要和最大绝对误差。
15. 补充 [RTX 训练镜像构建与自训模型验证命令](univision_yolo/README.md)。
16. 增加[区域计数配置和告警示例](docs/wiki/events.md)。
17. 补充[视频码率测量与复验方法](docs/design/DES-0030.md)。
18. 按 A1 至 A10 [归档测试方案、实测证据和判据](docs/acceptance/README.md)。
19. 补充 [Humble 启动示例与故障排查](ros2/README.md#分模块启动与排查)。

---

[v1.0.0-rc] - 2026-12-22

Add:
1. 新增原图与带框 RTSP 双路订阅测试，覆盖 CPU 软件编码和 RTX 硬件编码。
2. 增加双路断流恢复测试，检查停服期间的检测序号和重连后的两路画面。
3. 在 media_server 中提供 MediaMTX v1.21.3 的 Linux amd64 可执行文件和运行配置，源码保留在 third_libs/mediamtx。
4. 增加 CPU 与 RTX 发布镜像检查，记录软件包、动态库、模型和配置摘要，验证非 root 只读回放。
5. 独立程序和 ROS 2 支持按设备设置手动曝光与增益，重连时重新应用。
6. ROS 2 两段事件输出增加独立的有界队列、超时重试与满载告警。
7. 新增 ROS 2 tracks/state 话题，发布轨迹生命周期和持续时间，支持设置 max_missing。

Fix:
1. 修复 Jetson 和 RK 编码器忽略目标码率和 GOP 的问题，统一示例中的媒体服务名。
2. 修复快照写入失败导致所有通道退出的问题，单路画面准备失败时继续处理其他推流输出。
3. 固定 amd64 发布镜像直接安装的软件包版本，移除运行时不需要的静态库。
4. 修复事件规则字段拼错时按默认值提前触发的问题，启动时拒绝未知字段和重复键。

Docs:
1. 补充[双路推流验证结果与复现步骤](docs/validation.md)。
2. 增加 [MediaMTX 启动与源码恢复说明](media_server/README.md)。
3. 补充[发布镜像复核步骤](docs/wiki/deployment.md)与[容器验收笔记](docs/notes/linux/runtime-evidence.md)。
4. 增加 [ROS 2 事件收包和 DDS 确认时序对照](ros2/README.md)与复现脚本。
5. 汇总[候选版升级步骤和逐阶段验收范围](docs/releases/v1.0.0-rc.md)。

---

[v1.0.0-beta] - 2026-12-22

Add:
1. ROS 2 相机节点支持通过 Launch 设置分辨率、帧率和 YUYV、MJPEG 格式，采用两帧队列独立发布。
2. 新增相机话题 QoS、标定、时间戳及异常输入的进程内测试。
3. 新增 [camera_soak 和 Docker 启动脚本](test/camera/soak.sh)，按会话统计帧率、有效载荷、缺帧、重连和进程常驻内存。
4. 支持按通道单独配置原图和带框 RTSP 输出、编码尺寸、码率、GOP、队列容量与重连策略。
5. 支持按事件配置 event_type 与 severity，保留事件触发时的类别名、编号和置信度。
6. 拆分图像、推理与检测库，增加裁剪、缩放、颜色转换和 NV12、NV21 双平面处理。
7. 支持用配置文件选择实时设备、单层图片目录和视频，示例数据放入 dataset，权重保留在 model。

Fix:
1. 打开相机前检查参数，丢弃截短图像并继续处理后续有效帧。

Docs:
1. 补充[相机发布与标定说明](ros2/README.md)及[验证范围](docs/validation.md)。
2. 补充 [V4L2 采集稳定性验证方法](docs/wiki/camera-soak.md)。
3. 补充[双路推流配置](docs/wiki/pipeline.md)和 [ROS 2 启动参数](ros2/README.md)。
4. 说明[图像处理接口与链接迁移](docs/wiki/image.md)。
5. 增加[输入源配置示例](docs/wiki/pipeline.md)及[回放需求与验收](docs/req/REQ-0007.md)。
6. 汇总 [Beta 验证结果和已知限制](docs/releases/v1.0.0-beta.md)。

---

[v1.0.0-alpha] - 2026-12-22

Add:
1. 新增连续回放检查，核对逐帧检测和轨迹、事件去重、延迟、丢帧与 RSS。

Fix:
1. Linux ROS 2 节点在链接时检查未解析符号，提前发现旧对象引用过期接口的问题。
2. 将 Jetson 与 RK3588 配置纳入 Docker 构建上下文。

Docs:
1. 增加[贡献流程](CONTRIBUTING.md)、[发布检查表](docs/releases/checklist.md)与[资源采样记录](docs/validation.md)。
2. 记录[多平台集成预览的验证结果和兼容限制](docs/releases/v1.0.0-alpha.md)。

---

[v0.9.0-beta] - 2026-12-22

Add:
1. 增加越线、停留、冷却和重新触发的逐帧回归测试。

Fix:
1. 修复相邻反向越线漏报与触碰延长线误报。
2. 修复不符合筛选条件的帧累积停留时间、已确认滞留在跳帧后重复告警。

Docs:
1. 补充[规则快照与预期事件序列](docs/validation.md)。
2. 记录[事件触发与去重的验证结果和兼容限制](docs/releases/v0.9.0-beta.md)。

---

[v0.8.0-beta] - 2026-12-22

Add:
1. 支持按通道设置 ByteTrack 的 max_missing，按帧序号差回收丢失轨迹。
2. 增加双路同 ID、漏检边界、单次移除和旧会话迟到测试。

Docs:
1. 补充[跟踪参数和逐帧示例](docs/wiki/pipeline.md)。
2. 记录[多目标跟踪与轨迹生命周期的验证结果和兼容限制](docs/releases/v0.8.0-beta.md)。

---

[v0.7.0-alpha] - 2026-12-22

Add:
1. 提供 RK3588 模型转换脚本及 Jetson、RK3588 相机配置样例。

Fix:
1. 校验 RKNN 输出布局、反量化长度和比例，按 RGA 行跨度要求分配缓冲区。

Docs:
1. 说明 [ARM64 模型输入、板端构建和编码插件](docs/wiki/deployment.md)。
2. 记录[ARM64 平台适配的验证结果和兼容限制](docs/releases/v0.7.0-alpha.md)。

---

[v0.6.0-beta] - 2026-12-22

Add:
1. 新增 CUDA 图像预处理内核，融合双线性缩放、填充、归一化和通道重排。
2. 增加单缓冲区循环复用测试，核对 GPU 回传完成后的数据与 OpenCV 参考值。

Docs:
1. 更新 [RTX 构建步骤](docs/wiki/deployment.md)和[推理基准](docs/validation.md)。
2. 记录[RTX 图像加速与推理的验证结果和兼容限制](docs/releases/v0.6.0-beta.md)。

---

[v0.5.0-beta] - 2026-12-22

Add:
1. 支持以 720p 和 1080p 输出 RTSP，覆盖 CPU H.264 和 RTX H.264、HEVC 编码。
2. 增加客户端时间戳、关键帧间隔和媒体服务重启测试。

Fix:
1. 通过 FFmpeg 调用 NVENC，解决 GStreamer 1.20 编码预设与 RTX 5060 不兼容的问题。

Docs:
1. 补充 [ROS 2 双输出联调步骤](ros2/README.md)。
2. 记录[实时推流与断线恢复的验证结果和兼容限制](docs/releases/v0.5.0-beta.md)。

---

[v0.4.0-beta] - 2026-12-22

Add:
1. ROS 2 可视化节点按相机、采集会话和帧序号匹配图像与检测结果，支持限时预览和过期丢弃。相关实现见 [frame_sync.h](ros2/univision_ros/src/frame_sync.h)。
2. 支持按通道配置检测框、类别、置信度、轨迹、区域和事件标记。`Boxes` 消息新增图像尺寸和轨迹字段，升级时需同时重新编译发布端和订阅端。
3. 新增处理延迟统计，按最近 512 个样本输出 P50、P95 和 P99。
4. 新增帧同步测试，覆盖跨相机同序号、重连、检测迟到和慢订阅者。

Docs:
1. 补充[可视化配置和延迟统计说明](docs/wiki/pipeline.md)。
2. 补充 [ROS 2 Humble 帧同步测试步骤](ros2/README.md)和[阶段验证结果](docs/releases/v0.4.0-beta.md)。

---

## v0.3.0-beta · CPU 图像与推理（功能预览，2026-12-22）

- add: 支持 RGB 预处理、ONNX Runtime、YOLOv8n 解码、类内 NMS 和双路回放。
- add: 每路可设置 `score_threshold` 和 `iou_threshold`，默认 0.25 和 0.45。启动时拒绝无效类型和越界值。
- docs: 在流水线指南中说明每路检测阈值的配置方法。

运行前按[模型说明](model/README.md) 获取预训练模型。仅支持固定单输入和单输出模型，单张图片回归无法证明泛化精度。 [发布说明](docs/releases/v0.3.0-beta.md) · [A3 验收](docs/req/REQ-0008.md)

## v0.2.0-beta · 多路相机采集（功能预览，2026-12-22）

- add: 支持 V4L2 单平面复制、独立采集线程和断流重试，提供 ROS 2 Humble 相机节点。
- test: 增加四路断流恢复用例，同时持有重连前后的帧，核对设备、会话与缓冲归属。

使用设备需显式映射。缺少 1080p 30 FPS、四路物理设备、真实断线恢复和 24 小时长稳证据，暂不发布正式版。 [发布说明](docs/releases/v0.2.0-beta.md) · [A2 验收](docs/req/REQ-0007.md)

## v0.1.0 · 工程基础与 Core（正式版，2026-12-22）

- add: 建立 C++17 分层构建、CPU 开发和测试环境、统一部署目录及版本查询。
- add: 提供独立异步日志、故障码、YAML 配置、只读图像帧、有界队列、缓冲池和环形缓冲区。
- fix: 同一目录下同名日志流最多保留 20 个文件，当前文件计入配额，单文件最多 10 MiB。超长记录标记截断。

旧配置的 max_size_mb 超过 10 或 max_files 超过 20 时会被拒绝。正式支持范围限于 Core，主仓已有的感知模块按后续阶段验收。 [发布说明](docs/releases/v0.1.0.md) · [A1 验收](docs/req/REQ-0001.md)
