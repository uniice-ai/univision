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
    deploy/univision/test/vision_benchmark build/bus.jpg model/yolov8n.engine tensorrt 10 100'
```

默认用 CPU 预处理。上例为 RTX 5060 显式启用 CUDA 内核，其他设备需按计算能力修改架构值。内核融合缩放、填充和归一化，回传主机张量后才释放输入。启用 NVENC 时为 Docker 添加 `-e NVIDIA_DRIVER_CAPABILITIES=compute,utility,video`。不同配置写入相同的 deploy 目录，切换构建树后须清理并重建该树的目标，避免混用库。需要并行对照时用独立工作区。

## 生产镜像

```bash
docker build -f docker/Dockerfile.runtime -t univision:prod-cpu-amd64 .
docker build -f docker/Dockerfile.runtime --build-arg PLATFORM=rtx \
  --build-context nvidia=build/nvidia/sdk/usr -t univision:prod-rtx-amd64 .
docker run --rm --network none --name univision_test_cpu_amd64 \
  --tmpfs /deploy/univision/build:mode=1777 \
  -v "$PWD/build/bus.jpg:/deploy/univision/build/bus.jpg:ro" \
  -v "$PWD/model:/deploy/univision/model:ro" \
  univision:prod-cpu-amd64 config/replay.yaml
```

容器 UID 为 10001。上述快照写在临时文件系统中，退出即删除。RTX 测试需要增加 `--gpus all`，改用 RTX 镜像并将 build/rtx.yaml 只读挂到 /deploy/univision/config/replay.yaml。默认 CMD 仅验证日志配置。实际服务需显式传入通道配置，并挂载只读模型和对应设备。回退时同时恢复原镜像、模型与配置。

## RTSP

Compose 的 stream 配置组提供独立的 MediaMTX，宿主仅监听回环地址 8554。同网络的发布端在通道中设置 `rtsp: rtsp://media:8554/front`。默认 x264 软件编码。客户端使用 TCP。运行 `bash test/pipeline/rtsp_restart.sh` 将在内部网络创建临时容器并实际重启测试服务。需要先构建带 OpenCV 的开发产物。
