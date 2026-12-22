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
