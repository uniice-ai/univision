# 2026-12-22 · Linux amd64 验证记录

对照[需求矩阵](req/REQ-0001.md)。以下均为 Docker 内的开发验证，尚未达到全平台发布条件。复现入口见 [CPU](../README.md)、[RTX](wiki/deployment.md) 和 [ROS 2 Humble](../ros2/README.md)。

## 环境

| 镜像 | 本机 ID 前缀 | 用途 |
| --- | --- | --- |
| univision:local-amd64 | ff868b9da298 | 初期 Ubuntu 22.04 派生测试环境，GPU 对比、相机短测 |
| univision:dev-cpu-amd64 | 50a48985f79f | 仓库开发镜像，纯 CPU、公共库源码构建及 RTX 复测 |
| univision:ros2-amd64 | 9fac911261e7 | Humble 安装包与节点验证 |
| univision:prod-cpu-amd64 | 516a411dc491 | 非特权 CPU 回放 |
| univision:prod-rtx-amd64 | 6cd1bff2dfb5 | 非特权 GPU 回放 |

开发机为 i7-13700HX、24 逻辑 CPU 和 NVIDIA GeForce RTX 5060 Laptop GPU，驱动 595.80。OpenCV 4.5.4 在 CPU 上预处理，ONNX Runtime 1.20.1 与 TensorRT 10.16.1.11 使用同一 [YOLOv8n](../model/README.md)。引擎使用 CUDA 12.9、FP32、关闭 TF32、构建优化级别 1。镜像在本机生成，未上传镜像仓库。

## 分项证据

| 范围 | 实测结果 | 限制 |
| --- | --- | --- |
| A1 | 基础配置 10/10 CTest 通过，启用双路模型回放后 CPU + TensorRT 为 12/12，覆盖重复 ID、第二路模型缺失及事件隔离。从 Git 导出源码并启用双路 CPU 回放后为 11/11。仅日志模式 1/1，示例及两个基准参数均跑通 | 短时基准不作长稳结论 |
| A2 | /dev/video0，640×480 YUYV，申请 30 FPS，断网且只读映射工作区。各约 10 秒含启动，CPU 处理 273 帧、RTX 270 帧，应用队列均未丢帧，SIGINT 正常退出。未保存视频或照片 | 设备侧丢帧未统计。多路隔离及断流用模拟源测试。缺四路、1080p 和 24 小时实测 |
| A3、A4 | 同一 810×1080 bus.jpg 得到 5 个检测、4 条活跃轨迹、3 个行人出现事件。开发环境 CPU 与 RTX 两张带框 JPEG 按字节一致。测试覆盖填充行、原图不变、ROI、无效平面、跟踪丢失 | 单图不能证明精度或复杂时序下的效果 |
| A5 | [隔离网络重启测试](../test/pipeline/rtsp_restart.sh)使用 MediaMTX 1.21.3、x264enc、15 FPS、TCP。720p 与 1080p 均在真实停止和重启服务后读到新画面，核对灰度由 40 变为 200 且分辨率正确 | 用例耗时分别为 11.886、11.063 秒，包含初始化和读流。未测硬件编码和 ROS 同步输出 |
| A6 | 固定 MT19937 种子 123 的单个 RGB 张量，705600 个输出中坐标最大绝对差 0.0010376 像素，分数差 1.37454e-7。另验证 ReduceMean 引擎和空白帧 | CUDA 和 NVENC 见下方追加实验，Jetson 未测 |
| A7 | 已写 RKNN、RGA 和 MPP 编码插件选择代码 | 未做板端构建与运行 |
| A8、A9 | 轨迹、重复输入、重连、规则与组合触发测试通过。Humble 离线重复输入 10 次仅收到一张带框图和一个事件 | 未做真实密集人群 ID 连续性评测 |
| A10 | 两个生产镜像在禁网测试容器完成回放。ROS 两个包编译成功，进程测试 2/2，组件加载与故障隔离实测通过。Humble 四节点通过 Fast DDS 共享内存传输 bus.jpg，得到 5 框、4 条轨迹、3 个行人事件和 1 张带框图 | 未进行完整多节点长稳、生产部署或跨设备回归 |

## 离线 Detect 基准

同一 bus.jpg 解码一次，每个后端在独立进程中预热 10 次，再同步执行 100 次。包含预处理、推理、回传、解码检测框和 NMS，排除图片解码、初始化、绘制和网络。分位数采用最近秩法。进程峰值 RSS 包含初始化，不含显存。每次均输出 5 个框。

| 后端 | P50 ms | P95 ms | P99 ms | 每秒处理次数 | 峰值 RSS KiB |
| --- | ---: | ---: | ---: | ---: | ---: |
| CPU | 38.495 | 41.707 | 42.168 | 25.622 | 344880 |
| RTX | 7.973 | 8.554 | 9.101 | 123.974 | 416484 |

持续回放和进程显存采样见下方 A10。实机端到端延迟与长时内存趋势仍待测量。上述数据不能直接作为相机帧率。

## 日志配额回归

在 univision:dev-cpu-amd64 的仅日志和完整 CPU 模式分别通过 1/1、11/11 项测试。连续初始化 21 次并写入超长记录后同名文件数为 20，最大文件为 10,485,760 字节。单文件配额下能继续轮转，其他进程锁定配额时新实例走备用目录。直接配置和 YAML 均拒绝 11 MiB 或 21 个文件。

## A5 · 媒体服务重启

amd64 容器使用 [RTSP 重启脚本](../test/pipeline/rtsp_restart.sh) 发送合成帧。x264enc、RTX 5060 的 h264_nvenc 和 hevc_nvenc 分别以 1280×720 和 1920×1080 运行，共六组通过。每组重启前后各采样连续 31 帧，PTS 严格递增，GOP 15，实测 14.9352–14.9858 FPS。配置目标 2500 kbps，未测实际码率。HEVC 中途接入曾提示参考帧缺失，收到关键帧后恢复。

[Humble 双输出实验](../ros2/README.md)分别以五个独立进程和组件容器运行。两轮均输入 163 张合成图及对应检测，输出 163 组轨迹和 163 张带框图。服务停机期间帧 50–78 连续，客户端重连后解码到 135–137 帧。未接入真实相机或模型。

## A6 · CUDA 图像预处理

使用 univision:dev-cpu-amd64 映射 RTX 5060，CUDA 12.9、TensorRT 10.16，启用[部署示例](wiki/deployment.md)中的 CUDA 编译选项。CTest 12 项通过，包括单缓冲池连续 32 次复用、与 OpenCV 比较 RGB8 误差不超过 1.0001，以及两种推理引擎回放。

单路 810×1080 bus.jpg，YOLOv8n TensorRT 引擎，预热 10 次后串行调用 Detect 100 次。每次 5 框，P50/P95/P99 为 4.742/5.027/6.796 ms，205.772 次/秒，进程峰值 RSS 416472 KiB。该测量不包括相机、跟踪和输出，RSS 不包含显存。

## A9 · 事件序列

[规则快照与输入轨迹](../test/analytics/event_regression_test.cc)按帧号对应毫秒构造。逐帧收集实际触发帧，和下表完整序列比较，同时核对规则 ID、轨迹 ID 与输入是否被接受。

| 输入 | 期望触发帧 |
| --- | --- |
| 连续正反越线，无冷却 / 冷却 2 ms | 2、3 / 仅 2 |
| 经过延长线 / 经端点穿过 / 触线返回 | 无 / 3 / 无 |
| 滞留确认前、确认后各跳一帧 | 5 |
| 第 5 帧离开后重新进入 | 3、8 |
| 第 1、2 帧或仅第 2 帧低于置信度阈值 | 5 |

## A10 · 持续回放与资源采样

在开发镜像构建完成后，于相应的测试容器内运行下列命令之一。使用单路 810×1080 bus.jpg 重复拼成 600 帧 MJPEG。容器内每 100 ms 读取被测进程的 VmRSS。RTX 另用 nvidia-smi 每 250 ms 采集该进程显存，采样峰值 188 MiB。

```bash
python3 test/pipeline/resource_replay.py onnx
python3 test/pipeline/resource_replay.py tensorrt
```

| 平台 | 最后 512 帧 FPS | 本地处理 P50 / P95 / P99（ms） | RSS 中间采样 / 最后采样 / 采样峰值（KiB） |
| --- | ---: | --- | --- |
| CPU ONNX Runtime | 22.26 | 39.168 / 45.243 / 49.659 | 198840 / 198840 / 198840 |
| RTX CUDA + TensorRT | 130.18 | 5.138 / 5.901 / 6.518 | 447888 / 447952 / 447952 |

两次均处理 600 帧，丢帧为 0。每帧 5 个检测和 4 条轨迹，整段只触发 3 次行人出现。首帧写快照，其余帧不绘图。本地处理从解码后计时，包含输入复制、检测、跟踪和事件判断。回放不按实时时钟限速。CPU 测量期间另有 ROS 构建负载，结果仅供复现实验参考。短测无法证明 24 小时内存稳定性。

ROS 2 在切换源码快照后曾混用旧节点对象和新绘制库。使用 colcon 的 `--cmake-clean-first` 重新编译，Humble 断网容器中 CTest 1/1、同步 1/1、烟测 2/2、ONNX 回放 1/1 通过。Linux 节点增加链接期未解析符号检查。

## UV-009 · Humble 相机发布

Linux amd64 的 univision:ros2-amd64 容器断网运行。模拟 ICamera 交付带偏移和行填充的 2×2 YUYV 帧，以及 8×8 JPEG。订阅三个真实发布端，检查 Best Effort、Keep Last 2、BGR 通道顺序、标定匹配与失配、ROS 消息头和独立单调采集键。另验证非法参数不打开设备、截短平面不发布、下一帧恢复和析构关闭。相机节点与同步 CTest 均通过。未据此推断物理相机帧率、标定精度或跨机 DDS 质量。

## UV-010 · 采集统计工具

在 univision:dev-cpu-amd64 的无硬件 SDK 配置下，9 项 CTest 通过。模拟序列覆盖 32 位驱动序号回绕、缺帧、重连、不同相机、重复与乱序输入。以 /dev/null 验证无效设备报错退出。上述结果不覆盖[实体设备长测](wiki/camera-soak.md)。

2026-12-22 在无设备映射的断网容器中执行 `bash test/camera/soak.sh --check`。隔离构建和相机 CTest 1/1 通过。按当前验证范围暂缓 24 小时实机长测，UV-010 保持待验收。

## A5 · 独立编码参数回归

使用 `UNIVISION_TEST_ENCODERS=x264enc,h264_nvenc,hevc_nvenc bash test/pipeline/rtsp_restart.sh`，同一客户端与 MediaMTX 容器依次运行六组。720p 配置 1800 kbit/s、GOP 10、容量 2、重试 500 ms，1080p 通过原构造接口配置 GOP 15。三种编码器重启前后均解码到各三张序号递增的合成帧。每段按两个 GOP 测量，PTS 严格递增，14.9318–14.9854 FPS。

H.264 NVENC 的 720p 断连期间出现一次 GLib-GIO 套接字及输出流断言，随后恢复并通过序号检查。原因尚未确认。未验证实际码率、UDP 传输及板端编码。双路配置解析、冲突拒绝、旧配置兼容在 CPU 和 RTX 测试中通过。

## v1.0.0-alpha · 发布镜像复验

发布合并提交 7564b12b474a。两个本地镜像均在禁网、UID 10001、模型只读的环境中运行，版本查询与 Git 提交号一致。每个镜像各处理 1 帧，5 个检测、4 条轨迹、3 个事件、0 丢帧。镜像未上传。以下为本轮构建的本地镜像摘要，页面顶部为早期开发验证记录。

| 镜像 | 构建摘要 |
| --- | --- |
| univision:prod-cpu-amd64 | sha256:dd673a85fa9c0f68fdc579f4fafc108b9e0d190d714fcf5ba1ecfaf65c1b55e5 |
| univision:prod-rtx-amd64 | sha256:9b782b389e2dfb3675f4d71baedcc3ccad69a330a14fc9b8ce7b5f4dc9558fd2 |

## UV-064 · 可配置输入源

在 amd64 容器内用同一份 OpenCV vtest.avi 运行[视频配置](../config/video.yaml)，CPU ONNX Runtime 与 RTX TensorRT 均顺序处理 795 帧，应用丢帧为 0。每个后端另外读入仅含 bus.jpg 的示例目录，均处理 1 帧。测试使用本地文件，不映射实时设备。

CPU 13/13 和 RTX 14/14 项 CTest 通过。目录测试同时放入不同尺寸、无扩展名、损坏、非图片和子目录文件，验证文件名顺序及不递归读取。视频测试覆盖 12.5 FPS 的 AVI、显式帧率覆盖与三帧 MJPEG。Humble 2/2 项 CTest 通过，包括目录回放的实际订阅和停止定时器后节点仍存活，另通过同步、烟测和模型回放。开发分支还验证了独立图像库、NV12 与 NV21 两平面的颜色、跨度和边界。

## 2026-12-22 · UV-022 原图和带框 RTSP 同时订阅

在 amd64 的 `univision:dev-cpu-amd64` 和脚本锁定的 MediaMTX 镜像中，使用内部 Docker 网络和 TCP。主程序通过 ONNX Runtime 反复处理 dataset/images/bus.jpg，分别向 raw、annotated 发布 810×1080 H.264，发送上限 15 FPS。两个解码器同时保持连接，各读取 15 帧。每对图像均检查尺寸，原图绿色像素不超过 500，带框图至少多 1000 个。此判据仅针对固定样图，不验证逐帧时间同步。

| 构建与编码 | 读取帧对 | 主程序处理帧 | 应用丢帧 |
| --- | ---: | ---: | ---: |
| CPU 预处理、x264enc | 15 | 174 | 0 |
| CUDA 预处理、h264_nvenc | 15 | 190 | 0 |

运行前按[回放说明](wiki/pipeline.md)准备模型与样图。默认使用 deploy/univision，可通过 UNIVISION_TEST_DEPLOY 指向仓库内另一套构建产物。以下两条分别使用纯 CPU 和 RTX 构建。启用 CUDA 预处理的程序即使选择 ONNX 也需要 GPU 映射，首次未映射时推理失败。测试脚本根据编码器选择映射。

```bash
UNIVISION_TEST_DUAL=1 bash test/pipeline/rtsp_restart.sh
UNIVISION_TEST_DUAL=1 UNIVISION_TEST_ENCODER=h264_nvenc bash test/pipeline/rtsp_restart.sh
```

双路模式验证并发发布与订阅。去掉 UNIVISION_TEST_DUAL 可独立复验单路断网重连。

### UV-025 双路断流恢复追加验证

相同命令现在会在第一轮解码后停止 MediaMTX，确认停服后读取两次检测序号，间隔三秒，要求序号递增并出现重连日志。重启服务后用新客户端再次验证 15 对图像。主程序始终保持运行，最终要求正常退出且应用丢帧为零。每路重试间隔 500 ms。

2026-12-22 在上述环境实测，CPU 停服期间检测序号从 166 增至 242，共处理 408 帧。RTX 从 192 增至 277，共处理 468 帧。两组在服务重启前后各解码 15 对图像，应用丢帧均为零。该测试使用离线输入，不能代替实机采集或证明每个发送帧都已到达客户端。

### UV-022 · MediaMTX 目录迁移复验

2026-12-22，amd64 Docker 中确认固定镜像报告 v1.21.3。开发容器内使用缓存归档恢复至空目录，SHA-256 校验通过，解压内容与 [third_libs/mediamtx](../third_libs/mediamtx/) 逐文件一致。Compose 配置解析通过。

只读挂载仓库配置后 CPU 双路重连测试共处理 375 帧，应用丢帧为零，停服期间检测序号 146 至 216。Humble 进程模式下输入、跟踪和标注各 167 帧，停服期间序号 54 至 81，重启前解码 23 至 25，重启后解码 139 至 141。重新发布路径就绪前客户端短暂返回 404，重试成功。

目录修正后，源码和恢复脚本与迁移前提交 `afe78326` 一致。Compose、独立程序及 ROS 2 测试均只读挂载 [amd64 程序和配置](../media_server/README.md)。双路测试处理 405 帧，应用丢帧为零，停服期间检测序号从 162 增至 238。Humble 进程模式输入、跟踪和标注各 163 帧，断流前解码 21 至 23，恢复后解码 135 至 137。

### 2026-12-22 · UV-025 可选快照故障隔离

在 amd64 开发镜像 univision:dev-cpu-amd64 中，修复前对不存在的目录写快照导致进程退出码为 1。修复后，CPU 13/13、RTX 14/14 项 CTest 通过。ONNX 与 TensorRT 回放分别注入不存在的目录和不支持的图片后缀，每次只产生一次快照告警，本路完成两帧推理，另一路输出的快照与正常样本一致。

CPU 双路推流回归同时注入快照写失败与 MediaMTX 重启。主程序共处理 337 帧，应用丢帧为零。停服期间检测序号从 120 增至 189，重启前后各解码 15 对画面。未注入内存分配或画面缩放失败。

### 2026-12-22 · UV-048 amd64 发布镜像检查

以应用提交 `485f556e9bdb`、本次 Dockerfile 和直接依赖锁构建本地候选镜像。下表为本机 Docker ID，未上传镜像，未覆盖已有发布标签。

| 平台 | 本地镜像 ID | 模型回放 |
| --- | --- | --- |
| CPU | `sha256:e609a34bec5386fab58d546eba4e424e1839378544cc4a11a8a67ef4542a373d` | ONNX Runtime |
| RTX | `sha256:43ebfb606656fce8c7ce38d873aeae5d2d291f14ac8797647d7f20fdf9fb9fbf` | TensorRT |

两者均通过 [verify.sh](../test/release/verify.sh)，每次得到 5 个检测框、4 条轨迹、3 个事件及非空快照，单独通过原入口 -v 核对提交。旧版 CPU 镜像因残留静态库被拒绝，给新镜像传入错误的预期提交同样被拒绝。首次只读运行未提供可写日志目录，尽管产生检测结果，程序仍报告日志故障并返回非零状态。为 logs 挂载 UID 10001 专用 tmpfs 后通过。

CPU 与 RTX 使用独立的 build/check-cpu.log 和 build/check-rtx.log 保存本地清单。上述结果只覆盖离线回放，正式发布需按最终提交重新构建并保留对应清单。

### 2026-12-22 · UV-006、UV-009 曝光与增益

amd64 Docker 开发环境中 CPU 13/13、RTX 14/14 项 CTest 通过。模拟设备断流后第二次配置仍收到曝光 50 和增益 0。配置测试覆盖未指定、零增益、无效曝光、整数溢出和文件输入误用。Humble 容器通过 2/2 项 CTest、启动参数列表检查与独立进程模型回放。模拟相机核对正、负及零增益的参数传递。本次未映射真实设备，具体驱动支持范围与实际曝光效果待实机核验。

### 2026-12-22 · UV-041、UV-045 事件配置与连续帧确认

旧版在 trigger 中误写 `consecutive_frame: 3` 时，单张 bus.jpg 首帧触发 3 个事件。修复后，同样的拼写错误导致初始化失败，其他通道未提前输出快照。正确使用 `consecutive_frames: 3` 时，四帧 MJPEG 回放只在序号 2 触发 3 个事件，应用丢帧为零。

amd64 Docker 开发容器 CPU 13/13、RTX 14/14 项 CTest 通过，包含 ONNX Runtime 和 TensorRT 回放。ROS 2 Humble 容器通过 2/2 项 CTest 及独立进程模型回放，正常单图规则仍输出 3 个行人事件。

### 2026-12-22 · UV-044 事件队列与延迟订阅

amd64 的 univision:ros2-amd64 容器中，Humble 两个包完成构建。CTest 3/3、进程烟测 3/3、模型回放 1/1 通过。补充进程内通信测试后 event_outbox_test 连续执行 10 次均通过。测试包括第 129 条拒绝、发布异常后有序重试、过期释放、停止打断等待和进程内延迟订阅。

进程测试先确认 EventNode 已记录待发事件，等待至少 350 毫秒再建立订阅并发布下一条，接收序号为 41、42，完整事件 ID 匹配，继续观察 500 毫秒未发现重复。最初使用上游 wait_for_all_acked 等待两秒超时，同次节点日志已显示事件进入待发队列。后续直接以节点待发日志确认测试前提，未查明 DDS 确认超时原因，不据此宣称业务端已确认或断线无损。

### 2026-12-22 · UV-044 DDS 确认超时对照

在断网的 univision:ros2-amd64 容器内，Humble 使用 rmw_fastrtps_cpp 6.2.11 和 Fast DDS 2.6.12。通过 [event_ack.py](../test/ros2/event_ack.py) 顺序发送四条可靠事件，独立事件节点转发，测试进程用同一单调时钟记录收到回传事件和观察到上游确认的时间。第二组对测试进程及其子进程加载 [200 毫秒心跳配置](../test/ros2/heartbeat_200ms.xml)。

| 配置 | 依次收到事件的耗时（毫秒） | 依次观察到上游确认的耗时（毫秒） |
| --- | --- | --- |
| 默认 | 0.7、0.6、0.8、1.0 | 11.0、2989.5、2994.8、2981.1 |
| 200 毫秒 | 0.6、0.8、0.8、1.0 | 10.9、187.2、196.8、186.6 |

两组均收到全部事件且 ID 顺序一致。后续确认耗时随心跳周期变化，复现了两秒确认期限早于实际确认的情况。原失败没有抓取协议报文，不能证明该次故障的唯一原因。生产配置未更改。六秒是测试超时，不能作为生产交付保证。

### 2026-12-22 · UV-039、UV-040 轨迹状态

amd64 Docker 中 CPU 13/13、RTX 14/14 项 CTest 通过。新增快速交叉序列以两个宽 10 像素的框从横坐标 0 和 48 相向移动，每帧移动 6 像素，输入帧号为 1、2、3、6、7，按位置排序。第 6 帧顺序互换后，ID 1 仍向右，ID 2 仍向左，轨迹长度仅累计真实观测。

Humble 容器重新构建两个包，CTest 3/3、进程烟测 3/3、模型回放 1/1 通过。[独立跟踪节点测试](../test/ros2/track_state.py)以 max_missing=1 输入 8 帧模拟检测。首次丢失后恢复原 ID，持续时间 200 毫秒。再次丢失后仅出现一次移除，重连后路径与持续时间归零重建。两个话题的当前帧 Header 一致，旧话题始终只发布活动目标。该验证不代表真实拥挤场景的跟踪准确率。

### 2026-12-22 · UV-010 设备能力与 720p 短测

在 amd64 的 univision:dev-cpu-amd64 断网容器中，只读枚举 /dev/video0。驱动公布的 MJPG 和 YUYV 最高尺寸均为 1280×720，该尺寸下 MJPG 支持 30、15 FPS，YUYV 支持 10 FPS。没有 1920×1080 模式。采集前后两次枚举完全一致。无设备检查通过，/dev/null 如预期返回枚举错误。

按[采样步骤](wiki/camera-soak.md)单路申请 1280×720 MJPEG、30 FPS、10 秒，不保存、解码或外发图像。含启动与关闭耗时 10.1926 秒，收到 283 帧，首末回调间平均 29.8466 FPS，驱动序号缺口 1，无效帧 0，重连 0，最大回调间隔 36.35 毫秒，有效载荷 35.66 Mbit/s，结束时进程 RSS 3704 KiB。序号缺口的具体原因未确定。当前结果不能证明零丢帧、1080p 采集、四路带宽或 24 小时稳定性。

## A11 · YOLO CPU 工作流（2026-12-22）

amd64 断网容器 `univision:dev-yolo-cpu-amd64`，Ultralytics 8.3.228、PyTorch 2.8.0+cpu、ONNX Runtime 1.20.1。按[指南](../univision_yolo/README.md)复现。

- 11 项单元测试通过，覆盖数据分组、标注、路径和重复实验名。预训练 YOLOv8n 在 bus.jpg 检出行人。3 帧 MJPEG 输入生成 3 条 JSONL 和非空 MP4。
- [冒烟脚本](../test/yolo/smoke.sh)用 4 张训练图、2 张验证图，96×96、batch 2、1 轮，生成 best.pt、last.pt 和单类 ONNX。PT 与 ONNX 预测各输出 2 条记录。
- `univision:prod-cpu-amd64` 挂载导出模型和验证目录，C++ 回放 processed=2、dropped=0、skipped_images=0。合成数据只验证接口。本轮仅验证 CPU，后续 RTX 结果见下方自训模型逐框验证。

## 模块独立性与组合回放（2026-12-22）

[UV-069 至 UV-072](req/REQ-0017.md) 在 amd64 容器验证。平台共用 deploy 输出目录，使用独立构建目录，先完成 CPU 测试再构建 RTX。

| 镜像 | 构建与验证 | 结果 |
| --- | --- | --- |
| univision:dev-cpu-amd64 | Release、OpenCV、ONNX、双路回放 | CPU CTest 20/20 |
| univision:dev-cpu-amd64 映射 RTX 5060 | 增加 CUDA 12.9、架构 120、TensorRT | RTX CTest 21/21，含两种后端回放 |
| univision:ros2-amd64 | Humble、ONNX Runtime 1.20.1，断网安装和回放 | CTest 3/3，同步测试通过，bus.jpg 输出 5 框、4 轨迹、3 事件和 1 张标注图 |

- 跟踪和规则分别只链接对应算法库进行测试。独立规则覆盖外部轨迹、乱序、会话重置和非法快照。
- 四项 ELF 直接依赖检查通过。将组合库当作跟踪库提交给检查脚本时，脚本检出对跟踪库的依赖并按预期失败。
- Humble 初次复验未设置外部 ONNX SDK 的库路径，camera_node_test 无法加载 libonnxruntime.so.1。按[更新后的环境设置](../ros2/README.md)复测通过。

## 输入边界复验（2026-12-22）

- 模块拆分提交 24ff4ef0105a 在 amd64 的 univision:check-cpu-amd64 和 univision:check-rtx-amd64 均通过 [发布镜像检查](../test/release/verify.sh)，确认四个新库随镜像交付。关闭 OpenCV 和所有推理后端，仅构建 tracking 与 event 测试，两个库的单测和依赖检查共 4/4。Humble 节点启动、轨迹状态及事件确认复测通过。
- UV-073 使用 univision:dev-cpu-amd64 模拟重复、迟到、半圈边界、多次回绕和启流重置。按[短测命令](wiki/camera-soak.md)用 /dev/video0 采集 1280×720 MJPEG 10 秒，共 283 帧，首末帧间 29.83 FPS，序号缺口 1，非法帧 0，重连 0。只记录统计，未在硬件上等待回绕。
- UV-074 在 univision:dev-cpu-amd64 完成 CPU 20/20 和映射 RTX 5060 后的 21/21 CTest，包含错误布局、加载失败保留旧模型、矩形网格和真实权重回放。univision:dev-yolo-cpu-amd64 的 13 项 Python 测试通过。重新训练并导出单类 96×96 模型后，C++ CPU 回放处理两帧，无丢帧。

Humble 在同一修复分支重建后，CTest 3/3、帧同步与 ONNX 节点回放通过。

## UV-075 · 真实模型回归（2026-12-22）

输入为 bus.jpg，模型输入 640×640。univision:dev-yolo-cpu-amd64 中 YOLOv8n、YOLOv8s 的 PT 和静态 FP32 ONNX 各有 5 个框匹配，按[指南](../univision_yolo/README.md)使用 1 像素和 0.001 置信度容差。univision:check-cpu-amd64（bc088eb404d1）分别检出 5 个目标，均处理 1 帧、丢弃 0 帧，快照非空。首次运行只读根文件系统时缺少可写日志目录，补充独立临时挂载后两种模型均通过。该结果仅覆盖固定样图和 CPU ONNX 后端。

同一提交的 CPU 和 RTX 检查镜像也通过原有发布脚本，分别使用默认 YOLOv8n ONNX 和 TensorRT 引擎。

## 独立模式事件与日志（2026-12-22）

[UV-076 至 UV-078](req/REQ-0019.md) 在 Linux amd64 断网容器验证。使用 univision:dev-cpu-amd64，Release、OpenCV、ONNX、测试与回放开启。CPU 系统依赖和 UNIVISION_SOURCE_DEPS=ON 两种构建各 20/20。映射 RTX 5060 并开启 TensorRT、CUDA 后 21/21。univision:ros2-amd64 中 Humble CTest 3/3、帧同步及 ONNX 回放通过。

- [双路回放](../test/pipeline/replay.py)将 event 日志设为 error，仍取得 6 条 JSON 记录。再次运行连续确认场景追加 3 条，原有记录不变。缺失父目录、错误字段和容量验证失败时程序非零退出。
- [队列测试](../test/pipeline/event_output_test.cc)覆盖临时失败后按序提交、满载等待、消费者失败时唤醒、重试耗尽、残缺尾行与特殊字符。未模拟物理断电。
- [日志测试](../test/common/log/log_test.cc)在轮转阻塞时注入普通消息与刷新请求，确认 4 条高等级消息均保留。单独压满高等级队列后，关闭仍可查询溢出计数。

## UV-079 至 UV-081 · 采集诊断（2026-12-22）

[设备和消费端统计定义](design/DES-0020.md)。Linux amd64，断网 Docker，univision:dev-cpu-amd64，CPU 20/20、映射 RTX 5060 后 21/21。使用 univision:ros2-amd64 验证 Humble CTest 3/3、帧同步与 ONNX 节点回放。

- 模拟采集注入两次坏帧、一次过期序号、一次池耗尽，首次重新启流后仍无有效帧。后续会话交付首帧时才累计一次恢复。另验主动停启不误计。ROS 2 模拟相机在无新图像时仍可观测 recovering、streaming 和 error，验证队列淘汰、发布错误与水位。
- [采集短测](wiki/camera-soak.md)映射 /dev/video0，1280×720 MJPEG，目标 30 FPS，10 秒内交付 282 帧，首末帧间 29.84 FPS。序号缺口 1，设备拒绝、池耗尽和重连均为 0。
- 独立程序的第二次实机短测使用相同采集参数、CUDA 12.9、YOLOv8n TensorRT，未启用绘制、保存和推流。进程启动后 10 秒发 SIGINT，正常退出。交付与处理均为 268 帧，窗口 29.87 FPS，队列峰值 1，淘汰 0，设备拒绝和跟踪拒绝均为 0，序号缺口 1。队列等待 P95 为 0.131 ms，接收至本地处理完成 P50/P95/P99 为 10.334/13.841/13.969 ms，未包含传感器曝光和驱动接收前的时延。
- 两次均未保存或外发画面。序号缺口不能单凭这些计数归因。尚未实测热插拔恢复、1080p、多相机并发和 24 小时稳定性。

## UV-082 至 UV-084 · 预处理与检测组件（2026-12-22）

Linux amd64，断网 univision:dev-cpu-amd64 容器，CMake Release。最小配置关闭 OpenCV 和推理 SDK，CTest 13/13。CPU OpenCV + ONNX Runtime 20/20，RTX 5060 映射 GPU 并启用 CUDA 12.9、TensorRT 和 ONNX Runtime 后 21/21。

- [组件测试](../test/inference/components_test.cc)通过替换引擎、张量处理器和解码器验证不同输出布局。无效有效区和张量长度会在调用引擎前失败。既有回归核对默认网格、NMS 和加载失败后继续使用原模型。
- [双路回放](../test/pipeline/replay.py)在 RTX 上分别用 ONNX 和 TensorRT 处理 bus.jpg，同一进程显式选择 CPU、CUDA 两种预处理，两路各检出 5 框、4 轨迹。CPU 构建显式选择 cuda 被拒绝。未验证 Jetson 或 RK。
- univision:ros2-amd64 的 Humble CTest 3/3、帧同步和 ONNX 回放通过。[启动测试](../test/ros2/preprocess.sh)读回两种部署中的 preprocess=cpu。首次测试重复转发 SIGINT，改用 timeout --foreground 后独立节点和组件容器均正常退出。未提供标定文件，出现默认标定缺失提示，未验证相机内参。

## 多张量推理

Linux amd64 Docker 内最小构建 14/14、CPU 22/22、RTX 25/25。ONNX Runtime 与 TensorRT 均通过双输入双输出数值检查和 YOLO 回放，TensorRT 测试先转换同一份 ONNX。ROS 2 Humble 3/3，同步与回放脚本通过。详见[复现方法](design/DES-0022.md)。

## CUDA 通用图像处理

Linux amd64 Docker 使用 univision:dev-cpu-amd64，CPU 22/22、RTX 25/25。RTX 挂载 CUDA SDK 和 GPU，架构 120。确认 CudaProcessor 四项用例全部执行，覆盖带偏移的 BGR 原始跨度、ROI、颜色、元数据、缩放、奇数填充和错误输入。ONNX Runtime 与 TensorRT 回放通过。未测设备常驻路径或加速比。见[验证方法](design/DES-0023.md)。

## 四路 1080p 离线回放

[复现命令及口径](design/DES-0024.md)。Linux amd64，断网 univision:dev-cpu-amd64，i7-13700HX，RTX 5060 Laptop GPU。两次均使用 YOLOv8n，每路 120 帧重复 MJPEG，开启跟踪和事件文件，不绘图、不推流。各路序号连续、处理 120 帧、丢弃 0 帧，每帧 5 个检测和 4 条轨迹，每路 3 个行人出现事件。

| 平台 | 进程耗时（秒） | 整进程 FPS | RSS 采样次数 | RSS 采样峰值（KiB） |
| --- | ---: | ---: | ---: | ---: |
| CPU ONNX Runtime | 29.092 | 16.50 | 290 | 504348 |
| RTX CUDA + TensorRT | 4.224 | 113.64 | 42 | 620600 |

| 平台和通道 | 窗口 FPS | 检测 P50 / P95 / P99（μs） | 解码后处理 P50 / P95 / P99（μs） |
| --- | ---: | --- | --- |
| CPU 0 | 4.30 | 207535 / 351871 / 459771 | 207570 / 352019 / 459810 |
| CPU 1 | 4.22 | 232684 / 481238 / 557558 | 232772 / 481271 / 557599 |
| CPU 2 | 4.66 | 181567 / 287473 / 555085 | 181605 / 287525 / 555137 |
| CPU 3 | 4.85 | 187466 / 264555 / 311678 | 187502 / 267669 / 311997 |
| RTX 0 | 33.30 | 18027 / 21981 / 22794 | 18046 / 22000 / 22811 |
| RTX 1 | 33.47 | 17691 / 21600 / 22849 | 17710 / 21678 / 22867 |
| RTX 2 | 33.30 | 17909 / 22505 / 24299 | 17926 / 22526 / 24326 |
| RTX 3 | 33.28 | 17119 / 22659 / 24486 | 17146 / 22685 / 24520 |

启用四路测试后 CPU CTest 23/23、RTX 27/27。两端原单路脚本各回放 8 帧通过。另用合成日志验证检查器拒绝缺帧、串行回放、重复事件和重复帧号。文件按需读取，未验证物理相机带宽、定频输入丢帧率或长期内存趋势。

## RTSP 传输协议与重连

[复现步骤](design/DES-0025.md)。Linux amd64，univision:dev-cpu-amd64，RTX 5060 Laptop GPU，内部 Docker 网络，MediaMTX 1.21.3。开始时复现了 CMake 推流测试缺失 VideoCapture 链接依赖。补齐 opencv_videoio 后 CPU 和 RTX 均可编译，配置单测通过。无媒体服务的 CPU CTest 显式跳过重连用例。

在服务端限定 UDP 的条件下，三个编码器的两个分辨率均通过真实停服与重启。每个数值为接收端两个完整 GOP 的 PTS 帧率，依次为重启前和重启后，单位 FPS。

| 编码器 | 1280×720，GOP 10 | 1920×1080，GOP 15 |
| --- | ---: | ---: |
| x264enc | 14.9683 / 14.9744 | 14.9748 / 14.9694 |
| h264_nvenc | 14.9909 / 14.9699 | 14.9755 / 14.9569 |
| hevc_nvenc | 14.9718 / 14.9783 | 14.9701 / 14.9767 |

另以 x264enc 在无 GPU 映射的客户端验证 UDP 双路发布。首次使用自动预处理时，带 CUDA 的构建在首帧失败。测试显式使用 CPU 后，原图和带框订阅均在服务恢复后重新解码，停服 3 秒间处理序号从 175 增至 257，退出时处理 443 帧、应用丢弃 0 帧。未测网络损伤、实际码率或板端编码。

TCP 默认路径在 x264enc 上通过两组重连验证，720p 为 14.9688 / 14.9688 FPS，1080p 为 14.9732 / 14.9759 FPS。1080p 停服时记录到 GLib-GIO-CRITICAL，涉及 g_socket_get_timeout、g_socket_set_timeout 和 g_output_stream_writev。与先前 H.264 NVENC 的断线现象相似，本次也出现在软件编码路径。进程未退出且重连后序号和时间戳通过。尚未定位根因，不能认定该异常已修复。

## RTSP 会话生命周期修复复验

[原因与复现方法](design/DES-0026.md)。Linux amd64，univision:dev-cpu-amd64，MediaMTX 1.21.3，RTX 5060 Laptop GPU，内部网络。修复前六组 TCP 测试的重连断言都通过，但采集到 16 条 GLib-GIO-CRITICAL，调用栈包含 RTP 发送和 gst_rtsp_connection_send_messages_usec。

修复后开启 G_DEBUG=fatal-criticals，TCP 的 x264enc、h264_nvenc、hevc_nvenc 分别以 720p 和 1080p 重启，六组通过。UDP 的 x264enc 两种尺寸也通过。八组均未再出现 GLib 严重错误，重启前后测得 14.9271 至 14.9832 FPS。HEVC 接收端接入时仍有缺少参考帧的提示，修复前也存在，随后能解码出递增帧序号。此轮未测试丢包网络或长期重连。

CPU CTest 23 项通过，RTX 27 项通过，均含新增的消息分类单测。两者各跳过一项依赖外部服务的测试，上述八组由独立编排脚本执行。

## YOLOv8n 原图检测框对照

[复现步骤](design/DES-0027.md)。Linux amd64 断网容器，univision:dev-yolo-cpu-amd64 生成 PT 参考，univision:dev-cpu-amd64 运行 C++。RTX 5060 Laptop GPU，TensorRT FP32，输入为静态 640×640。两张图共 8 个参考框，分别为 5 个和 3 个。

| 文件 | SHA-256 |
| --- | --- |
| bus.jpg | `c02019c4979c191eb739ddd944445ef408dad5679acab6fd520ef9d434bfbc63` |
| zidane.jpg | `16d73869e3267a7d4ed00de8e860833bd1657c1b252e94c0c348277adc7b6edb` |
| yolov8n.pt | `f59b3d833e2ff32e194b5bb8e08d211dc7c5bdf144b90d2c8412c47ccfc83b36` |
| yolov8n.onnx | `190ba5f1e61411a001683e349d6b2cdb0804c0dc67a5e34cd8ff6fd00ee54b4d` |
| yolov8n.engine（本机） | `4a2f6839ece0431c91fc9464f3c22f9cbb178ea4dfc3608b4f7a61de3ae626a8` |
| yolov8n.jsonl | `605afffae2f0721e148b29101a5ca438716d7ea605c59962445a1686ecd74417` |

修复前使用 CUDA 预处理时，两个后端都能检测到公交车图片中的 5 个框，但无法在原有容差内完整匹配 PT 结果。改用分步定点舍入后，每个后端分别使用 CPU 和 CUDA 预处理均通过，按测试输出精度记录的最大绝对误差如下。

| 推理后端 | 样本 | 坐标（像素） | 置信度 |
| --- | --- | ---: | ---: |
| ONNX Runtime | bus.jpg | 0.000122070 | 5.66244e-7 |
| ONNX Runtime | zidane.jpg | 0.000106812 | 9.83477e-7 |
| TensorRT | bus.jpg | 0.000213623 | 6.85453e-7 |
| TensorRT | zidane.jpg | 0.000122070 | 7.74860e-7 |

最小构建 14 项、CPU 24 项、RTX 31 项通过。CPU、RTX 各跳过一项依赖外部 MediaMTX 的测试。覆盖 5 个匹配器单测、CUDA 两种通道布局、带偏移行跨度和缓冲区复用。参考框来自模型输出，不能用于评估业务集准确率。

## 自训模型逐框验证

[复现方法](../univision_yolo/README.md)和[测试设计](design/DES-0028.md)。Linux amd64 断网容器，设备为 i7-13700HX 和 RTX 5060 Laptop GPU。训练镜像 univision:dev-yolo-cpu-amd64（75a1a073b584）及 univision:dev-yolo-rtx-amd64（66897ad16359），Ultralytics 8.3.228，RTX 使用 PyTorch 2.8.0+cu128。C++ 工具在 univision:dev-cpu-amd64 中运行。

两个实验各完成 1 轮，损失为有限值。RTX 日志报告 CUDA:0 和 GPU 显存使用量，args.yaml 记录设备 0。两端均生成 best.pt、last.pt、单类静态 ONNX 和 classes.txt。PT 与 Python ONNX 每张图匹配 1 个框。下表为 C++ 对同一实验 PT 结果的两图最大绝对误差。

| 训练设备与实验 | C++ 后端 | 坐标（像素） | 置信度 |
| --- | --- | ---: | ---: |
| CPU smoke-1797934930-1 | ONNX Runtime | 0.0000152588 | 5.86733e-8 |
| CPU smoke-1797934930-1 | TensorRT | 0.0000305176 | 2.42144e-8 |
| RTX smoke-1797935180-1 | ONNX Runtime | 0.023201 | 7.79517e-7 |
| RTX smoke-1797935180-1 | TensorRT | 0.0232086 | 7.51577e-7 |

CPU 训练后的 TensorRT 检查由 RTX 开发容器额外执行。RTX 训练的 ONNX 和本机引擎还分别挂载到 b8e4b80e 的 CPU 与 RTX 运行镜像，两端各处理 2 图，跳过和丢弃均为 0，写出快照。每图检测 1 个低分框，未形成活跃轨迹。合成样本的 0.005 阈值只用于验证非空框传递，不据此判断业务精度。

Python 单测 13 项通过，预训练单图对照仍匹配 5 框。无 GPU 时请求 RTX 和使用旧实验的空预测均被拒绝。C++ CPU 24 项、RTX 31 项通过，各跳过 1 项需要外部媒体服务的测试。

## 区域计数与告警

Linux amd64 Docker，univision:dev-cpu-amd64 和 univision:ros2-amd64。最小构建 14 项、CPU 24 项、RTX 31 项通过，CPU 和 RTX 各跳过一项需要外部服务的 RTSP 重启测试。新增 5 个 RegionCount 用例。ONNX Runtime 与 TensorRT 回放 bus.jpg，左右区域阈值均为 2，仅左区产生一条规则 101 事件，轨迹号 0。Humble CTest 3/3、同步和四节点回放通过，3 条个人事件与 1 条区域事件共享原帧键，区域事件不携带轨迹和类别列表。详见[区域计数设计](design/DES-0029.md)。

## A5 · TCP 视频码率复验

Linux amd64，univision:dev-cpu-amd64，RTX 5060，隔离网络内的 MediaMTX。按[复验方法](design/DES-0030.md)执行，六组均通过重启与解码检查。每次采两个完整 GOP，720p 为 20 个帧间隔，1080p 为 30 个，帧率范围 14.95–14.98 FPS。以下单位为 kbit/s。

| 编码器 | 分辨率 | 配置 | 重启前 | 重启后 |
| --- | --- | ---: | ---: | ---: |
| x264enc | 720p | 1800 | 820.7 | 823.3 |
| x264enc | 1080p | 2500 | 608.1 | 571.9 |
| h264_nvenc | 720p | 1800 | 1796.6 | 1797.3 |
| h264_nvenc | 1080p | 2500 | 2494.5 | 2495.2 |
| hevc_nvenc | 720p | 1800 | 734.5 | 744.0 |
| hevc_nvenc | 1080p | 2500 | 569.9 | 570.0 |

在固定纹理平移的合成画面中，x264 和 HEVC 的短时均值低于目标。结果仅包含解复用后的视频负载，不推算实际链路带宽或长期表现。

## 分项验收工具短测

[按项索引](acceptance/README.md)区分本期交付与后续现场指标。Linux amd64，断网 Docker 容器。

- univision:dev-cpu-amd64 内检查四个 Bash 入口语法，独立编译 camera_soak 和场景探针。以 bus.jpg 在容器临时目录生成两帧 MP4，ONNX Runtime 回放成功。初次使用自动预处理会在无 GPU 映射的 CUDA 构建中失败，改为显式选择 CPU 后复验通过。
- 独立构造两帧、一个目标、两次事件的评分输入，身份一致时通过，第二帧更换轨迹 ID 时按预期失败。该输入仅验证评分逻辑。
- univision:ros2-amd64 内使用 Humble 合成单像素图像，接收端生成带时间戳、延迟和字节数的 CSV。无发布者时返回非零退出码并报告 received=0。

本次没有运行多路、长稳、压力、跨机、真实现场或板端任务。平台与容器资源脚本仅检查语法，未验证完整现场编排。

## A10 · 启动入口复验

Linux amd64 断网容器。univision:dev-cpu-amd64 中独立构建命令行程序，版本和配置 CTest 3/3。univision:ros2-amd64 使用 Humble、ONNX Runtime 1.20.1，三个包构建完成，CTest 3/3，sync.py 和 replay.py 通过。bringup.py 的入口检查和无轨迹绘制两项通过。launch_replay.py 使用 vtest.avi 分别在 process 和 component 运行，关闭跟踪、进程内通信和推流。两个命名空间均收到带框图像，未发现跟踪、事件或推流节点。未提供相机标定文件，未验证内参。
