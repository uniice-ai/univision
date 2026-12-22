# ROS 2 Humble 适配

两个独立 ament 包。主程序无需 ROS。以下命令仅供已配置的 Linux amd64 开发容器使用，工作目录为仓库根。依赖 Humble、colcon、camera_info_manager、vision_msgs、diagnostic_msgs、rclcpp_components、launch_ros、OpenCV 4、GStreamer、核心 C++ 依赖和所选推理 SDK。运行时需映射已获授权的相机设备，挂载模型和标定文件。容器验证范围见文末。

```bash
source /opt/ros/humble/setup.bash
colcon --log-base build/ros-log build --base-paths ros2 \
  --build-base build/ros2 --install-base deploy/univision/ros2 \
  --cmake-args -DUNIVISION_WITH_ONNX=ON -Dfastcdr_DIR=/opt/ros/humble/lib/cmake/fastcdr
source deploy/univision/ros2/setup.bash
ros2 launch univision_ros pipeline.launch.py model:=/models/yolo.onnx mode:=component
```

改为 `mode:=process` 启动独立进程。指定 `url:=rtsp://mediamtx:8554/front` 开启带框流。RTX 用 `-DUNIVISION_WITH_TENSORRT=ON` 构建，启动时传 `backend:=tensorrt` 和对应 engine 路径。每路独立指定 namespace、device、camera_id、frame_id，camera_info_url 指向标定文件。rules 参数为 YAML 字符串，默认空规则。也可单独运行 `ros2 run univision_ros camera_node --ros-args -r __ns:=/univision/front`。其余可执行文件为 detection_node、tracking_node、event_node、visualization_node、stream_node、diagnostics_node。

| 默认命名空间下的话题 | 类型 | QoS |
| --- | --- | --- |
| image_raw、image_annotated | sensor_msgs/Image，BGR8 | Best Effort 2 |
| image_annotated/compressed | sensor_msgs/CompressedImage，JPEG | Best Effort 2 |
| camera_info | sensor_msgs/CameraInfo | Best Effort 2 |
| detections、tracks | vision_msgs/Detection2DArray | Best Effort 5 |
| /univision/event/trigger | univision_msgs/EventTrigger | Reliable 50 |
| /diagnostics | diagnostic_msgs/DiagnosticArray | Reliable 10 |

- 相机默认 YUYV、640×480、30 FPS。标定缺失或尺寸不符时 K 为零。Header 为采集端收到帧时的 ROS 时间，frame_id 为光学坐标系。internal/frames、internal/detections、internal/tracks 分别携带帧键与标准消息，原始时间为采集时钟纳秒。关联时校验相机、会话、序号、时间戳、时钟域及 Header，缓存各 8 项，最大配对等待 500 ms。组件保留必要复制。
- 跟踪节点在同一状态机中计算事件，internal/events 可靠传给事件节点生成事件 ID 并汇总。未配置类别名映射时 class_names 使用十进制类别编号，event_type 与 severity 的零值表示未指定。Reliable 不提供断线持久化。诊断每秒检查原图与轨迹，超过两秒未收到则标记 STALE。
- 每路各节点应同时重启，进程重建会使设备会话号重新计数。验收时核对两种部署下同一帧的 Header、原图像素坐标、轨迹 ID 和事件 ID，并验证断流重连不会跨会话绘制。
- 项目使用 MIT 许可。ROS 包维护邮箱仍为占位，发布到包索引前须补齐。

## 诊断与重试

- image_raw 和 tracks 每秒报告实际窗口平均接收频率 `fps`，以及按本地单调时钟计算的末次接收距今毫秒数 `last_receive_age_ms`。未接收时为 -1。此指标仅反映接收活动，不能推算采集到发布的延迟。
- diagnostics_process 统计诊断进程的 `rss_mib` 和按单核折算的 `cpu_percent_one_core`，多线程时可超过 100%。组件部署覆盖同一进程内全部节点，独立部署只覆盖诊断节点。读取失败时返回 WARN。
- 推流初始化或提交异常时丢弃当前帧并记录阶段和尺寸，退避 1、2、4 秒直至最大 30 秒，到期收到新帧时重建。恢复提交后清零退避，异步 RTSP 断线另由底层推流管线重连。

## 容器验证记录

2026-12-22，Linux amd64，Ubuntu 22.04.5，Humble，镜像 `univision:ros2-amd64`，ID 前缀 `d08c5161dbdb`。基础镜像另装了不兼容的 Fast CDR，首次构建生成的 C++ 消息出现 `getState` 缺失，指定上文的 fastcdr_DIR 后两个包均完成 Release 构建。该次构建未启用推理 SDK。

在隔离网络、`ROS_LOCALHOST_ONLY=1` 下，独立运行 tracking_node、visualization_node、event_node，对相同帧键的 100×100 黑图及类别 1 的单框检测重复发布 10 次，收到 1 张带绘制像素的图和 1 个目标出现事件。组件容器另行成功加载 VisualizationNode 和 TrackingNode，启动文件可列出参数。未覆盖真机、模型推理、推流或完整多节点长稳。

追加验证中，两个包重新编译成功，两个离线测试均通过。另将 DiagnosticsNode 和 StreamNode 加载到同一组件容器，向空推流地址提交 12 张 2×2 BGR8 图，日志依次报告 1 秒和 2 秒重试，两个节点均保持可查询。

## 不接硬件复现烟测

先在宿主机准备 `univision:dev-cpu-amd64`，再从仓库根构建并测试。此路径只使用合成检测消息，无需模型或推理 SDK。Dockerfile 使用已验证的 ROS 直接依赖版本和签名公钥摘要，软件源轮换后可能需要重新核实这些版本。可设置构建参数 ROS_MIRROR、ROS_KEY_URL 指定可信镜像。ROS 适配镜像默认不含 ONNX Runtime，文首推理命令需额外提供 SDK。

```bash
docker build -t univision:ros2-amd64 - < docker/Dockerfile.ros2
docker run --rm --name univision_test_ros2_amd64 --network none \
  -v "$PWD:/workspace" -u "$(id -u):$(id -g)" -e HOME=/tmp \
  univision:ros2-amd64 bash -ec '
    source /opt/ros/humble/setup.bash
    MAKEFLAGS=-j4 colcon --log-base build/ros2/log build --base-paths ros2 \
      --build-base build/ros2/build --install-base build/ros2/install \
      --cmake-args -DCMAKE_BUILD_TYPE=Release \
        -Dfastcdr_DIR=/opt/ros/humble/lib/cmake/fastcdr
    source build/ros2/install/setup.bash
    python3 test/ros2/smoke.py
  '
```

烟测返回成功时打印 `OK`。ROS 图发现超时、重复发布、空白输出、事件类型或采集键不匹配都会使测试失败。上述实测使用本地 Ubuntu Jammy 开发镜像派生环境。以仓库 CPU 镜像为基础的 Dockerfile 已静态核对，尚未独立重建。
