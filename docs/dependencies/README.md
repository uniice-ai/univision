# 候选依赖与 Docker 环境

2026-12-22，依据[原案第 1、11 章](../req/sources/original-plan.md)和 [DES-0001](../design/DES-0001.md)整理。主仓已有 CMake 和 Docker 配置。下表汇总规划输入，当前配置信息见文末，实测范围见[验证记录](../validation.md)。未标版本者均待选定，来源列为拟获取渠道。

| 名称 | 版本约束 | 用途及阶段 | 来源 | 平台 |
| --- | --- | --- | --- | --- |
| Linux | 待定 | 容器基础系统与宿主内核 | 发行版及板卡厂商 | 全部 |
| C++ 编译器 | C++17 | 构建核心库 | 发行版工具链 | 全部 |
| CMake | ≥ 3.22 | 构建 | 发行版或上游 | 全部 |
| Python | 待定 | 开发工具 | 发行版 | 开发镜像 |
| Docker | 待定 | 构建与容器运行 | 官方发行渠道 | 宿主 |
| Docker Compose | 待定 | 多服务编排 | Docker 官方插件 | 宿主 |
| fmt | 8.1.1 | 日志格式化 | libfmt-dev、libfmt8 | linux/amd64 |
| spdlog | 1.9.2 | Core 运行日志 | 上游发行包 | 全部 |
| yaml-cpp | 0.7.0 | 配置及事件规则 | 上游发行包 | 全部 |
| GoogleTest | 1.11.0 | 单元测试 | 上游发行包 | 测试镜像 |
| Google Benchmark | 1.6.1 | 性能测试 | 上游发行包 | 测试镜像 |
| V4L2 | 随内核核对 | 相机接口 | Linux 内核及用户态头文件 | Linux |
| OpenCV | 4.x | 图像处理 | 发行版或上游 | CPU 基线 |
| ONNX Runtime | 1.20.1 | 推理 | 上游 SDK | x86_64 CPU 优先 |
| YOLOv8n | [COCO FP32](../../model/README.md) | 检测模型 | 授权权重及导出产物 | 按后端转换 |
| CUDA | 12.9 | 图像加速 | NVIDIA SDK | NVIDIA |
| TensorRT | 10.16.1.11 | 推理 | NVIDIA SDK | NVIDIA |
| NVENC | 待定 | 编码 | NVIDIA 驱动及 SDK | 按型号核对 |
| VIC | 待定 | 图像处理 | Jetson 平台包 | Jetson |
| RKNN | 待定 | 模型转换及运行 | Rockchip 工具包和运行库 | 转换端与板端分开 |
| RGA | 待定 | 图像加速 | Rockchip SDK | RK3588 |
| MPP | 待定 | 编码 | Rockchip SDK | RK3588 |
| GStreamer | 1.20.x | 编码、推流 | 发行版及厂商插件 | 按平台 |
| MediaMTX | 1.21.3 | RTSP 服务 | 上游镜像 | 独立容器 |
| ROS 2 | Humble | 可选通信及组件 | ROS 发行包 | 适配镜像 |
| ament_cmake | 随 ROS 发行版核对 | ROS 包构建 | ROS 发行包 | 适配镜像 |
| colcon | 待定 | 工作区构建 | ROS 工具包 | 适配镜像 |
| vision_msgs | 待定 | 检测和跟踪消息 | ROS 发行包 | 适配镜像 |
| sensor_msgs | 待定 | 图像和相机信息 | ROS 发行包 | 适配镜像 |
| diagnostic_msgs | 待定 | 诊断 | ROS 发行包 | 适配镜像 |
| std_msgs | 待定 | 事件消息头 | ROS 发行包 | 适配镜像 |
| rclcpp_components | 待定 | 节点组合 | ROS 发行包 | 适配镜像 |
| image_transport | 待定 | 压缩图像通信 | ROS 发行包 | 适配镜像 |

ByteTrack 为算法参考，使用已导出的 YOLOv8n 权重，无需训练。其他参考实现见原案第 11 章。引入前分别检查第三方代码、模型、SDK、编解码插件及镜像再分发许可，登记来源、版本和摘要。保留直接与间接依赖解析清单，变更时检查调用方、镜像及回归范围。

## 平台与复现条件

- P0 为 x86_64 CPU 与 x86_64 NVIDIA，P1 为 Jetson Orin 与 RK3588（ARM64），P2 为 RV1126B 与地平线候选平台。P2 的工具链、BPU 或厂商运行库和编码支持待核实。
- A1 起所有构建、测试与运行使用 Docker。拟用主仓根作为上下文，排除密钥和宿主构建树。开发镜像保留诊断工具，测试镜像增加样本及测试依赖，生产镜像只携带目标产物和必要运行库。区分构建机及目标架构，固定基础镜像版本、摘要和软件包版本。
- 仅映射所需相机与加速设备。核对宿主内核、驱动、容器运行时和 SDK 匹配关系。配置和模型只读挂载，日志、报告与构建产物单独导出。MediaMTX 独立启动，分别用有效帧、感知结果和客户端可解码视频确认就绪。

## 实际环境

开发和发布镜像基于 Ubuntu 22.04 amd64，固定基础镜像摘要。Ubuntu 安全更新包仍随软件源变化。见[开发镜像](../../docker/Dockerfile.dev)、[运行镜像](../../docker/Dockerfile.runtime)与[组合配置](../../docker/compose.yaml)。开发、测试和生产分别使用 univision_dev、univision_test 和 univision_prod 前缀，追加平台及架构。生产镜像使用 UID 10001，仅从构建阶段复制 bin、lib、config，权重另挂载。

[源码清单](../../third_libs/README.md)按上游版本提供 13 份源码。ROS 2 仅使用安装好的 Humble 及对应组件包，见[ROS 2 说明](../../ros2/README.md)。ONNX Runtime 1.20.1 由 [CPU 准备脚本](../../scripts/prepare_cpu.sh)校验 SDK，TensorRT 10.16.1.11 和 CUDA 12.9 由 [RTX 脚本](../../scripts/prepare_rtx.sh)按 [SHA-256 清单](../../scripts/rtx.sha256)解包。使用前核对厂商许可。

## 版本信息

[版本模块](../../univision/version/README.md) 随主仓维护，采用目录内的 MIT 许可。开发镜像中 Bash、Git 和基础命令行工具供手动生成快照使用。CMake 仅依赖源码和可选快照，发布阶段不复制 Git 仓库。主程序静态链接版本组件，文件摘要查询依赖 Linux /proc/self/exe。发布镜像入口固定为 ./bin/univision，默认配置路径可由 -v 替换。

## A1 直接依赖和许可

开发与测试共用 amd64 镜像 `univision:dev-cpu-amd64`。以下为其 dpkg 实测版本。上游源码版本、地址与 SHA-256 见[清单](../../third_libs/common.tsv)。表内列主库许可，具体文件保留上游声明。

| 库 | Ubuntu 22.04 开发包版本 | 上游许可 |
| --- | --- | --- |
| fmt | 8.1.1+ds1-2 | [MIT 及嵌入例外](../../third_libs/fmt/LICENSE.rst) |
| spdlog | 1:1.9.2+ds-0.2 | [MIT](../../third_libs/spdlog/LICENSE) |
| yaml-cpp | 0.7.0+dfsg-8build1 | [MIT](../../third_libs/yaml-cpp/LICENSE) |
| GoogleTest | 1.11.0-3 | [BSD-3-Clause](../../third_libs/googletest/LICENSE) |
| Google Benchmark | 1.6.1-1 | [Apache-2.0](../../third_libs/benchmark/LICENSE) |

开发与测试使用同一基础镜像摘要。选择 UNIVISION_SOURCE_DEPS 时五个库均从主仓的固定源码编译，运行镜像不包含测试和基准。系统传递依赖随安全更新变化。

FFmpeg 4.4.2 源码及许可位于 [third_libs/ffmpeg](../../third_libs/ffmpeg)，归档校验值见 [common.tsv](../../third_libs/common.tsv)。RTX 编码使用 Ubuntu 22.04 的 libavcodec-dev、libavutil-dev 和 libswscale-dev，客户端探测还需要 libavformat-dev。具体编解码许可取决于实际分发的构建选项。
