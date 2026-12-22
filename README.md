# UniVision
An open-source, cross-platform embedded vision framework for real-time camera acquisition, AI inference, object tracking and intelligent event detection.

UniVision 是 C++17 嵌入式视觉框架。独立模式支持 V4L2 和文件回放，使用 YOLOv8 检测、简化版 ByteTrack 跟踪及 YAML 事件规则，输出带框画面与 RTSP。可选 [ROS 2 Humble](ros2/README.md) 独立节点与组件。

[版本说明](docs/releases/v1.0.0.md) · [按测试项查找脚本](docs/acceptance/README.md)

[参与开发](CONTRIBUTING.md) · [快速了解流水线](docs/wiki/pipeline.md) · [实测与限制](docs/validation.md) · [开发路线](docs/roadmap.md) · [第三方依赖](third_libs/README.md) · [MediaMTX 服务](media_server/README.md)

## 运行第一张图片

从 Linux amd64 仓库根目录执行。构建、下载 SDK、编译、测试和回放均在 Docker 中完成。脚本校验预训练模型和示例图片，无需训练。

```bash
docker build -f docker/Dockerfile.dev -t univision:dev-cpu-amd64 .
docker run --rm --name univision_dev_cpu_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/workspace" univision:dev-cpu-amd64 bash -ec '
    bash scripts/prepare_cpu.sh
    bash univision/version/gen_version_info.sh
    cmake -S . -B build/cpu -G Ninja -DUNIVISION_SOURCE_DEPS=ON \
      -DUNIVISION_BUILD_TESTS=ON -DUNIVISION_TEST_REPLAY=ON -DUNIVISION_WITH_OPENCV=ON \
      -DUNIVISION_WITH_ONNX=ON -DCMAKE_PREFIX_PATH=$PWD/build/sdk/onnxruntime-linux-x64-1.20.1
    cmake --build build/cpu -j4'
docker run --rm --name univision_test_cpu_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/workspace" univision:dev-cpu-amd64 bash -ec '
    ctest --test-dir build/cpu --no-tests=error --output-on-failure
    deploy/univision/bin/univision config/replay.yaml'
```

查看 `build/annotated.jpg`。示例规则在行人首次出现时触发。使用相机可在测试容器上增加 `--device /dev/video0 --group-add "$(stat -c %g /dev/video0)"`，将程序参数换成 [config/camera.yaml](config/camera.yaml)。按 Ctrl+C 停止。请只映射已获授权的设备。

## 输入源

每个通道通过 `source.type` 和 `source.path` 选择[实时设备](config/camera.yaml)、[图片目录](config/directory.yaml)或[本地视频](config/video.yaml)。目录只读取当前层，按文件名排序。准备脚本将示例数据放入 [dataset](dataset/README.md)，权重保存在 model 下。将上方测试命令中的 config/replay.yaml 换成 config/directory.yaml 或 config/video.yaml 即可试用。详见[输入与帧率说明](docs/wiki/pipeline.md)。

## RTX 与部署

[RTX 构建和镜像说明](docs/wiki/deployment.md)介绍如何在目标卡生成 TensorRT 引擎。不同配置共用部署路径，请勿并行构建。Jetson 和 RK3588 已提供条件编译路径，尚无板端验证。

主项目采用 [MIT](LICENSE)。第三方源码保留上游许可，[模型及其条款](model/README.md)独立管理。
## 查看版本

在开发容器的仓库根目录使用 `./deploy/univision/bin/univision -v`，在发布容器中使用 `./bin/univision -v`。也支持 `--version`。查询直接输出产品版本、提交时间、提交号及可执行文件 MD5。提交信息缺失时显示 `unknown`。

产品版本统一在 [univision/version/version.h](univision/version/version.h) 维护。发布前按[版本管理说明](univision/version/README.md)刷新主仓快照。

## 仓库布局

| 目录 | 职责 |
| --- | --- |
| [univision/](univision/) | C++17 主程序与源码目标，公共组件位于 common/ |
| [test/](test/) | common/ 单元测试、benchmark/ 性能基准、examples/ 示例 |
| [config/](config/) | 运行配置源文件 |
| [scripts/cmake/](scripts/cmake/) | 编译选项、依赖发现与测试注册 |
| [docker/](docker/) | 开发、测试和发布容器配置 |
| [docs/](docs/README.md) | 需求、设计和验收依据 |
| `build/` | CMake 构建树及中间文件 |
| `deploy/univision/` | bin/ 主程序、lib/ 库、config/ 配置副本、test/ 测试与示例程序 |

[主程序](univision/main.cc) 接受一个可选 YAML 路径。无 channels 时只检查日志配置并退出。启用 OpenCV 后可以配置多路相机或回放文件。发布镜像使用 `config/univision.yaml`。只需日志库时可开启 `UNIVISION_LOG_ONLY`，此模式不生成主程序。

公共头文件按仓库根引用，例如 `#include "univision/common/log/log.h"`。目录迁移和构建边界见 [DES-0004](docs/design/DES-0004.md)。

## 自定义检测模型

[YOLO 训练与推理指南](univision_yolo/README.md)介绍数据标注、Docker 微调、图片与视频预测以及导出 ONNX 接入 C++ 的步骤。
