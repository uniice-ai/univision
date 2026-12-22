# 候选依赖与 Docker 环境

2026-12-22，依据[原案第 1、11 章](../req/sources/original-plan.md)和 [DES-0001](../design/DES-0001.md)整理。主仓已有 CMake 和 Docker 配置。下表汇总规划输入，当前配置信息见文末，未验证镜像和兼容性。未标版本者均待选定，来源列为拟获取渠道。

| 名称 | 版本约束 | 用途及阶段 | 来源 | 平台 |
| --- | --- | --- | --- | --- |
| Linux | 待定 | 容器基础系统与宿主内核 | 发行版及板卡厂商 | 全部 |
| C++ 编译器 | C++17 | 构建核心库 | 发行版工具链 | 全部 |
| CMake | ≥ 3.22 | 构建 | 发行版或上游 | 全部 |
| Python | 待定 | 开发工具 | 发行版 | 开发镜像 |
| Docker | 待定 | 构建与容器运行 | 官方发行渠道 | 宿主 |
| Docker Compose | 待定 | 多服务编排 | Docker 官方插件 | 宿主 |
| fmt | Debian 快照 | 日志格式化 | libfmt-dev、libfmt9 | linux/amd64 |
| spdlog | 待定 | Core 运行日志 | 上游发行包 | 全部 |
| yaml-cpp | 待定 | 配置及事件规则 | 上游发行包 | 全部 |
| GoogleTest | 待定 | 单元测试 | 上游发行包 | 测试镜像 |
| Google Benchmark | 待定 | 性能测试 | 上游发行包 | 测试镜像 |
| V4L2 | 随内核核对 | 相机接口 | Linux 内核及用户态头文件 | Linux |
| OpenCV | 4.x | 图像处理 | 发行版或上游 | CPU 基线 |
| ONNX Runtime | 待定 | 推理 | 上游 SDK | x86_64 CPU 优先 |
| YOLOv8n、YOLOv8s | 权重待定 | 检测模型 | 授权权重及导出产物 | 按后端转换 |
| CUDA | 待定 | 图像加速 | NVIDIA SDK | NVIDIA |
| TensorRT | 待定 | 推理 | NVIDIA SDK | NVIDIA |
| NVENC | 待定 | 编码 | NVIDIA 驱动及 SDK | 按型号核对 |
| VIC | 待定 | 图像处理 | Jetson 平台包 | Jetson |
| RKNN | 待定 | 模型转换及运行 | Rockchip 工具包和运行库 | 转换端与板端分开 |
| RGA | 待定 | 图像加速 | Rockchip SDK | RK3588 |
| MPP | 待定 | 编码 | Rockchip SDK | RK3588 |
| GStreamer | 插件集待定 | 编码、推流 | 发行版及厂商插件 | 按平台 |
| MediaMTX | 待定 | RTSP 服务 | 上游镜像 | 独立容器 |
| ROS 2 | Humble | 可选通信及组件 | ROS 发行包 | 适配镜像 |
| ament_cmake | 随 ROS 发行版核对 | ROS 包构建 | ROS 发行包 | 适配镜像 |
| colcon | 待定 | 工作区构建 | ROS 工具包 | 适配镜像 |
| vision_msgs | 待定 | 检测和跟踪消息 | ROS 发行包 | 适配镜像 |
| sensor_msgs | 待定 | 图像和相机信息 | ROS 发行包 | 适配镜像 |
| diagnostic_msgs | 待定 | 诊断 | ROS 发行包 | 适配镜像 |
| std_msgs | 待定 | 事件消息头 | ROS 发行包 | 适配镜像 |
| rclcpp_components | 待定 | 节点组合 | ROS 发行包 | 适配镜像 |
| image_transport | 待定 | 压缩图像通信 | ROS 发行包 | 适配镜像 |

ByteTrack 为算法参考，Ultralytics 为训练与导出参考。其他参考实现见原案第 11 章。引入前分别检查第三方代码、模型、SDK、编解码插件及镜像再分发许可，登记来源、版本和摘要。保留直接与间接依赖解析清单，变更时检查调用方、镜像及回归范围。

## 平台与复现条件

- P0 为 x86_64 CPU 与 x86_64 NVIDIA，P1 为 Jetson Orin 与 RK3588（ARM64），P2 为 RV1126B 与地平线候选平台。P2 的工具链、BPU 或厂商运行库和编码支持待核实。
- A1 起所有构建、测试与运行使用 Docker。拟用主仓根作为上下文，排除密钥和宿主构建树。开发镜像保留诊断工具，测试镜像增加样本及测试依赖，生产镜像只携带目标产物和必要运行库。区分构建机及目标架构，固定基础镜像版本、摘要和软件包版本。
- 仅映射所需相机与加速设备。核对宿主内核、驱动、容器运行时和 SDK 匹配关系。配置和模型只读挂载，日志、报告与构建产物单独导出。MediaMTX 独立启动，分别用有效帧、感知结果和客户端可解码视频确认就绪。

## Core 子需求的现有配置

[独立日志](../design/DES-0002.md)使用 C++17、spdlog 和 fmt，应用层另用 yaml-cpp。[故障记录](../design/DES-0003.md)依赖日志目标，无新增第三方运行库。仅日志构建排除 fault。以下为配置静态记录，未执行构建或部署。

- [Compose](../../docker/compose.yaml) 以主仓根为上下文，平台 linux/amd64。统一镜像名 univision。开发容器 univision_dev 与测试容器 univision_test 共享 univision:dev，将仓库挂到 /workspace。编译中间目录为 build，测试临时目录按项目约定写作 univsion_test，编译产物统一输出至 deploy/univision/，测试、示例和基准程序位于其 test/ 子目录。
- [开发镜像](../../docker/Dockerfile.dev) 使用 debian:12.10-slim 和 Debian bookworm 快照 20250401T000000Z。构建及调试工具为 build-essential、cmake、ninja-build、gdb、git，开发包为 libfmt-dev、libspdlog-dev、libyaml-cpp-dev、libgtest-dev、libbenchmark-dev。测试服务通过 CTest 读取 build，要求发现测试。
- [发布镜像](../../docker/Dockerfile.runtime) 基于开发阶段编译，从同一 Debian 基础版本与快照取得 libfmt9、libspdlog1.10、libyaml-cpp0.7。univision_release 使用 univision:release，仅复制 bin、lib、config，在 /deploy/univision 下以非特权用户启动 bin/univision，读取 config/univision.yaml。核对主程序退出状态、日志文件和标准错误后方可判断结果。
- 镜像摘要、实际解析包版本和设备端部署证据仍待补充。上述容器配置不代表其他架构或 ROS 2 已验证。

## 版本信息

[版本模块](../../univision/version/README.md) 随主仓维护，采用目录内的 MIT 许可。开发镜像中 Bash、Git 和基础命令行工具供手动生成快照使用。CMake 仅依赖源码和可选快照，发布阶段不复制 Git 仓库。主程序静态链接版本组件，文件摘要查询依赖 Linux /proc/self/exe。发布镜像入口固定为 ./bin/univision，默认配置路径可由 -v 替换。
