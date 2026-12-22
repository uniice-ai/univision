# A6/A7 异构平台测试与证据归档

对应 [REQ-0001 A6、A7](../req/REQ-0001.md) 和 [原案第十三节](../req/sources/original-plan.md)。本页归档测试方案，未在本次归档中执行测试。Jetson Orin 和 RK3588 的板端结果待实机验证。RTX 离线测量不能替代板端结论。

## 运行条件和入口

每个平台使用独立工作区，按 [Docker 部署](../wiki/deployment.md) 在目标架构开发容器中构建。开启 Release、`UNIVISION_BUILD_BENCHMARKS=ON`、`UNIVISION_WITH_OPENCV=ON`。使用相同版本的 `dataset/images/bus.jpg` 和 YOLOv8n ONNX 权重。测试镜像须有 Bash、GNU coreutils、awk、sed、grep 及所有已链接的动态库。脚本只使用本地镜像，不构建、不拉取、不连接网络。

| 平台 | 构建开关与设备条件 | 模型准备 |
|---|---|---|
| CPU amd64 | ONNX 开启，CUDA、TensorRT、RKNN、RGA 关闭 | `model/yolov8n.onnx` |
| RTX amd64 | TensorRT、CUDA 开启，匹配 GPU 计算能力。按部署文档准备 SDK 与 NVIDIA Container Toolkit | 在该 GPU 上用 `convert_model` 生成 `model/yolov8n.engine` |
| Jetson Orin arm64 | JetPack、TensorRT 10、CUDA 及对应 NVIDIA 容器运行时。按实际架构编译内核 | 使用板端工具重新生成同名引擎，禁止复制 RTX 计划 |
| RK3588 arm64 | RKNN、RGA 开启。记录 BSP、NPU 驱动、RKNN Runtime 和 librga 版本，按板端节点实际权限映射 | 在匹配的 Toolkit2 容器中运行 [转换脚本](../../univision_yolo/convert_rknn.py)，生成 `model/yolov8n.rknn` |

在各自主机的仓库根目录单独执行以下相应命令。板端镜像标签和设备路径为示例，须替换为现场已验证的值。仅在有对应硬件测试授权时运行。

```bash
scripts/acceptance/platforms.sh cpu
scripts/acceptance/platforms.sh rtx
UNIVISION_TEST_IMAGE=univision:dev-jetson-arm64 scripts/acceptance/platforms.sh jetson
UNIVISION_TEST_IMAGE=univision:dev-rk3588-arm64 scripts/acceptance/platforms.sh rk3588 /dev/dri/renderD129 /dev/rga
```

[脚本](../../scripts/acceptance/platforms.sh)创建 `univision_test_<platform>_<arch>` 容器，先运行指定预处理器的单帧回放，再调用 [vision_benchmark](../../test/benchmark/vision_benchmark.cc)。基准使用构建时的默认加速器，故 CPU 基线务必使用纯 CPU 构建。预热 10 帧，再对同一张解码后的 BGR 图串行执行 100 次 Detect。P50、P95、P99 使用最近秩法，单位毫秒。测量包含预处理、推理、输出回传和 NMS，不含模型加载、文件解码、跟踪、绘制或网络传输。

## 验收矩阵

| 编号 | 方案 | 预期与失败判据 |
|---|---|---|
| UV-026、031 | 记录设备型号、架构、镜像 ID、驱动和运行库版本、加速器节点权限及模型摘要 | 运行时可加载本机引擎和目标处理器。缺设备或 SDK 时记阻塞，不能改用软件实现报通过 |
| UV-027、032 | 核对固定 FP32 输入 `[1,3,640,640]`、RGB 范围 0–1、输出 `[1,84,8400]`。对相同输入和阈值，按类别及原图位置匹配 CPU 与各平台检测框，记录漏检、额外框、IoU 和分数差。浮点与量化模型分开报告，附校准集摘要 | 当前公交样例 CPU 对照为 5 个框。结果为空、重复运行数量不稳、类别不符或超出事前约定的偏差范围均失败。只有图片与数量时，精度项保持待核验 |
| UV-028、033 | 对同一输入分别指定 cpu 和 cuda 或 rga，比较 [预处理](../wiki/image.md) 的有效矩形、填充边界、色序与张量。用带行填充的输入重复借还，检查缓冲归还后输出 | 映射和通道一致，无跨帧覆盖。CUDA 对照采用 [现有测试](../../test/inference/cuda_image_test.cc) 的容差。RGA 另记对齐、转换和偏差。当前主机同步路径不覆盖 DMA-BUF 零拷贝 |
| UV-029、034 | RTX 另执行下方重启脚本。板端在独立媒体网络按 [Jetson](../../config/jetson.yaml) 或 [RK3588](../../config/rk3588.yaml) 配置发布，确认实际插件后分别验证 720p、1080p 拉流与重启 | 重连前后图像可解码、分辨率正确、会话内 PTS 递增、关键帧间隔符合配置。无法恢复或感知线程阻塞均失败。无编码单元及插件缺失分别记录，软件编码结果单列 |
| UV-030、035 | 各平台相同负载重复基准，记录频率策略、温度、并发负载及原始分位数。持续采集时另测队列、丢帧、端到端延迟、RSS 与 GPU/NPU 内存趋势 | 自动检查处理 1 帧、丢帧 0、标注图存在、100 次检测数稳定且非零、分位数有序、吞吐和峰值 RSS 为正。持续积压、内存持续增长或超时均失败。原案未指定统一推理毫秒阈值，按平台分别报告 |

RTX 编码验证沿用 [RTSP 重启脚本](../../test/pipeline/rtsp_restart.sh)，需要 GPU 视频能力和独立 MediaMTX 测试镜像。板端编码器不在该脚本的支持列表中，不能直接套用。

```bash
set -o pipefail
: "${EVIDENCE:?先设置本次 RTX 证据目录}"
UNIVISION_TEST_ENCODERS=h264_nvenc,hevc_nvenc bash test/pipeline/rtsp_restart.sh 2>&1 | tee "$EVIDENCE/rtsp.log"
```

## 证据归档

每次运行打印新建的 `build/acceptance/<平台>-XXXXXXXX/` 路径。将环境变量 `EVIDENCE` 设为该次路径后再添加独立测试记录。保留 `image.id`、`sha256.txt`、`replay.yaml`、`replay.log`、`annotated.jpg`、`benchmark.txt`、`run.log` 与 `exit-code`。异常中断时保留已有文件和缺项原因，禁止用后一次运行补齐。

报告还须附提交号、构建参数、转换命令、源权重摘要、硬件与驱动清单、逐框对照表、编码重启日志和长稳采样记录。峰值 RSS 包含初始化和预热，不能代替显存、NPU 内存或长稳曲线。退出码 0 仅表示自动回放和基准检查通过，其他矩阵项逐项标记通过、失败、阻塞或未执行。归档前检查日志和配置，移除凭据与私有地址。
