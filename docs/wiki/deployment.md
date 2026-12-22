# Docker 构建与部署

先完成 [CPU 准备步骤](../../README.md)。以下命令从宿主机仓库根运行。相机参数、规则及流地址见[流水线](pipeline.md)。

## NVIDIA RTX

需要宿主机 NVIDIA 驱动和 Docker GPU 支持。以下示例按 Ubuntu 22.04 amd64、CUDA 12.9、TensorRT 10.16.1.11 组织，下载和展开 SDK 需要数 GB 磁盘空间。引擎只从可信模型生成。

```bash
docker run --rm --gpus all --name univision_dev_rtx_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/workspace" univision:dev-cpu-amd64 bash -ec '
    bash scripts/prepare_rtx.sh
    source scripts/rtx_env.sh
    cmake -S . -B build/vision -G Ninja -DUNIVISION_SOURCE_DEPS=ON \
      -DUNIVISION_WITH_OPENCV=ON -DUNIVISION_WITH_ONNX=ON \
      -DUNIVISION_WITH_TENSORRT=ON -DCUDAToolkit_ROOT=$CUDAToolkit_ROOT \
      -DCMAKE_CUDA_COMPILER="$CUDAToolkit_ROOT/bin/nvcc" \
      -DUNIVISION_WITH_CUDA=ON -DCMAKE_CUDA_ARCHITECTURES=120 \
      -DUNIVISION_BUILD_TESTS=ON -DUNIVISION_TEST_REPLAY=ON -DUNIVISION_BUILD_BENCHMARKS=ON
    cmake --build build/vision -j4
    deploy/univision/test/convert_model model/yolov8n.onnx model/yolov8n.engine'
docker run --rm --gpus all --name univision_test_rtx_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/workspace" univision:dev-cpu-amd64 bash -ec '
    source scripts/rtx_env.sh
    ctest --test-dir build/vision --output-on-failure
    sed "s/backend: onnx/backend: tensorrt/;s/yolov8n.onnx/yolov8n.engine/;s/annotated.jpg/rtx.jpg/" config/replay.yaml > build/rtx.yaml
    deploy/univision/bin/univision build/rtx.yaml
    deploy/univision/test/vision_benchmark dataset/images/bus.jpg model/yolov8n.engine tensorrt 10 100'
```

CPU 镜像默认用 CPU，启用 CUDA 时默认用 CUDA。可通过[通道配置](image.md)固定实现。上例为 RTX 5060 显式启用 CUDA 内核，其他设备需按计算能力修改架构值。内核融合缩放、填充和归一化，回传主机张量后才释放输入。启用 NVENC 时为 Docker 添加 `-e NVIDIA_DRIVER_CAPABILITIES=compute,utility,video`。不同配置写入相同的 deploy 目录，切换构建树后须清理并重建该树的目标，避免混用库。需要并行对照时用独立工作区。

## 生产镜像

```bash
docker run --rm --name univision_dev_cpu_amd64 -u "$(id -u):$(id -g)" \
  -v "$PWD:/workspace" univision:dev-cpu-amd64 bash univision/version/gen_version_info.sh
docker build -f docker/Dockerfile.runtime -t univision:prod-cpu-amd64 .
docker build -f docker/Dockerfile.runtime --build-arg PLATFORM=rtx \
  --build-context nvidia=build/nvidia/sdk/usr -t univision:prod-rtx-amd64 .
docker run --rm --network none --name univision_test_cpu_amd64 \
  --tmpfs /deploy/univision/build:mode=1777 \
  -v "$PWD/dataset:/deploy/univision/dataset:ro" \
  -v "$PWD/model:/deploy/univision/model:ro" \
  univision:prod-cpu-amd64 config/replay.yaml
```

RTX 发布镜像同时编入 CPU 与 CUDA 张量预处理。默认构建包含 75、86、89、120 的设备代码和 75 的 PTX，可用 `--build-arg RTX_CUDA_ARCHITECTURES=120` 仅面向 RTX 5060 所用架构构建。其他架构仍需自行复验。

容器 UID 为 10001。上述快照写在临时文件系统中，退出即删除。RTX 测试需要增加 `--gpus all`，改用 RTX 镜像并将 build/rtx.yaml 只读挂到 /deploy/univision/config/replay.yaml。默认 CMD 仅验证日志配置。实际服务需显式传入通道配置，并挂载只读模型和对应设备。回退时同时恢复原镜像、模型与配置。

## RTSP

Compose 的 stream 配置组提供独立的 MediaMTX，宿主仅监听回环地址 8554。同网络的发布端在通道中设置 `rtsp: rtsp://media:8554/front`。默认 x264 软件编码。客户端使用 TCP。运行 `bash test/pipeline/rtsp_restart.sh` 将在内部网络创建临时容器并实际重启测试服务。需要先构建带 OpenCV 的开发产物。

验证 UDP 时可执行 `UNIVISION_TEST_TRANSPORT=udp bash test/pipeline/rtsp_restart.sh`。测试会同时限制 MediaMTX、发布端和接收端的传输方式。详见[编码器、分辨率和双路重连验证](../design/DES-0025.md)。

## ARM64 适配预览

以下为静态接入说明。板端镜像、BSP 版本、设备节点和驱动能力尚未实测。请在匹配板端系统的 ARM64 开发容器内构建。两个示例都采用单平面 640×480 YUYV，每秒 30 帧，默认关闭推流。

- [Jetson Orin 配置](../../config/jetson.yaml)使用 TensorRT。启用 OpenCV 和 TensorRT，在目标 JetPack 环境生成引擎，避免复用 RTX 引擎。启用硬件推流前核对具体型号是否有编码单元以及 nvvidconv、nvv4l2h264enc 插件，缺少编码单元时可选 x264enc。
- [RK3588 配置](../../config/rk3588.yaml)使用 RKNN Runtime 2.3.2 与 librga 1.10.0。先在装有同版 RKNN Toolkit2 的转换容器中执行 `python3 univision_yolo/convert_rknn.py`。脚本读取已下载的 ONNX 权重，生成未做 INT8 校准的模型，拒绝覆盖已有文件。输入为已归一化 RGB FP32，形状为 [1,3,640,640]，单输出为 [1,84,8400]。不支持原始 DFL 多头输出和内置 NMS。板端容器须提供匹配的 NPU 和 RGA 驱动接口。以下命令假定头文件和动态库在系统搜索路径内。

```bash
cmake -S . -B build/rk3588 -G Ninja -DUNIVISION_WITH_OPENCV=ON \
  -DUNIVISION_WITH_RKNN=ON -DUNIVISION_WITH_RGA=ON
cmake --build build/rk3588
```

RGA 当前同步缩放主机 RGB，尚未接入多平面 DMA-BUF。MPP 路径需要 mpph264enc 或 mpph265enc 插件。板端验收应先比较同一图片的检测框与类别，再测摄像头、编码重连、内存及延迟。保留转换工具版本、模型摘要和校准数据来源，分别报告浮点及量化偏差。

## 发布镜像复核

在干净的发布提交上刷新版本快照并按上文构建。使用 [amd64 依赖锁](../../docker/runtime-amd64.lock)中的直接依赖版本。若软件源已撤下该版本，构建会失败，需审查新版本并重新验证。传递依赖及额外复制的库以实物清单为准。

```bash
bash test/release/verify.sh cpu >build/release-cpu.log
bash test/release/verify.sh rtx >build/release-rtx.log
```

[验证脚本](../../test/release/verify.sh)接受平台、可选镜像名和预期 Git 引用，默认使用当前 HEAD。保留日志和退出码，要求最后一行以 PASS 开头。它在断网、根文件系统只读、默认 UID 和 GID 为 10001 的容器里回放。日志、快照与临时文件使用独立的可写 tmpfs。检查模型推理、跟踪、事件及快照。清单记录镜像 ID、实际安装的软件包、动态库、输入、模型和配置摘要。镜像入口被替换为检查脚本，仍需单独验证默认入口、设备和网络功能。

回退时同时取回目标版本的镜像、对应的配置、依赖锁和模型。按原平台复核实际镜像 ID 与保存的清单，再用目标版本的规则验证回放结果。镜像标签可能变更，详见[容器验收笔记](../notes/linux/runtime-evidence.md)。
