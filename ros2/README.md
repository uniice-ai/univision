# ROS 2 Humble 适配

三个 ament 包，分别提供消息、节点与启动入口。主程序无需 ROS。以下命令仅供已配置的 Linux amd64 开发容器使用，工作目录为仓库根。依赖 Humble、colcon、camera_info_manager、vision_msgs、diagnostic_msgs、rclcpp_components、launch_ros、OpenCV 4、GStreamer、核心 C++ 依赖和所选推理 SDK。运行时需映射已获授权的相机设备，挂载模型和标定文件。容器验证范围见文末。

```bash
source /opt/ros/humble/setup.bash
colcon --log-base build/ros-log build --base-paths ros2 \
  --build-base build/ros2 --install-base deploy/univision/ros2 \
  --cmake-args -DUNIVISION_WITH_ONNX=ON -Dfastcdr_DIR=/opt/ros/humble/lib/cmake/fastcdr
source deploy/univision/ros2/setup.bash
ros2 launch univision_ros pipeline.launch.py model:=/models/yolo.onnx mode:=component
```

改为 `mode:=process` 启动独立进程。指定 `url:=rtsp://media:8554/front` 开启带框流。RTX 用 `-DUNIVISION_WITH_TENSORRT=ON` 构建，启动时传 `backend:=tensorrt` 和对应 engine 路径。每路独立指定 namespace、device、camera_id、frame_id，camera_info_url 指向标定文件。rules 参数为 YAML 字符串，默认空规则。也可单独运行 `ros2 run univision_ros camera_node --ros-args -r __ns:=/univision/front`。其余可执行文件为 detection_node、tracking_node、event_node、visualization_node、stream_node、diagnostics_node。

| 默认命名空间下的话题 | 类型 | QoS |
| --- | --- | --- |
| image_raw、image_annotated | sensor_msgs/Image，BGR8 | Best Effort 2 |
| image_annotated/compressed | sensor_msgs/CompressedImage，JPEG | Best Effort 2 |
| camera_info | sensor_msgs/CameraInfo | Best Effort 2 |
| detections、tracks | vision_msgs/Detection2DArray | Best Effort 5 |
| tracks/state | univision_msgs/TrackStateArray | Best Effort 5 |
| /univision/event/trigger | univision_msgs/EventTrigger | Reliable 50 |
| /diagnostics | diagnostic_msgs/DiagnosticArray | Reliable 10 |

- 相机默认 YUYV、640×480、30 FPS。标定缺失或尺寸不符时 K 为零。Header 为采集端收到帧时的 ROS 时间，frame_id 为光学坐标系。internal/frames、internal/detections、internal/tracks 分别携带帧键与标准消息，原始时间为采集时钟纳秒。关联时校验相机、会话、序号、时间戳、时钟域及 Header，缓存各 8 项，最大配对等待 500 ms。组件保留必要复制。
- 跟踪节点在同一状态机中计算事件，internal/events 可靠传给事件节点生成事件 ID 并汇总。规则中可设置 event_type 和 severity（0–255），零值表示未指定。class_names 取自 classes 映射，缺省使用十进制类别编号。计数事件的 track_ids 和 class_names 为空。Reliable 不提供断线持久化。诊断每秒检查原图与轨迹，超过两秒未收到则标记 STALE。
- 每路各节点应同时重启，进程重建会使设备会话号重新计数。验收时核对两种部署下同一帧的 Header、原图像素坐标、轨迹 ID 和事件 ID，并验证断流重连不会跨会话绘制。
- 项目使用 MIT 许可。ROS 包维护邮箱仍为占位，发布到包索引前须补齐。

## 同步与轨迹

默认每路独立命名空间。可视化节点按 camera_id 分开管理，最多接受 8 个来源，每路只保留最新 session_id。接收更高会话号时立即清空该路两侧缓存，旧会话和已输出序号不再绘制。跟踪与事件节点仍按每路独立部署。

| 启动参数 | 语义 |
| --- | --- |
| sync_mode:=exact | 默认。任一侧可先到，完整采集键与 Header 相同才配对 |
| sync_mode:=drop | 仅缓存图像。结果到达时找不到精确图像就丢弃 |
| sync_mode:=latest preview_ms:=40 | 仅预览。选取同相机、会话、frame_id、已知时钟域和尺寸下符合时间差上限的最新图像，允许精确匹配。结果先到且无合格图像时丢弃 |
| cache_capacity:=8 | 每路图像与结果各自的条数上限，范围 1 到 256。满时淘汰最早到达项 |
| timeout_ms:=500 | 按本机单调时钟计时，到达期限即失效，断流时 50 ms 周期清理。重传不延长有效期 |

latest 必须显式指定正数 preview_ms，且不超过 timeout_ms。近似匹配用底图 Header，只影响可视化与下游推流，事件仍按原始采集键计算。内部 Boxes 增加图像尺寸及按框顺序排列的 TrackPath，需同步重新构建并重启消息两端。轨迹点为原图像素中心，依次为 x、y，最多保留 64 点，绘制前校验轨迹 ID。公开 tracks 仍为 Detection2DArray。

/diagnostics 中以 /visualization_node/sync 结尾的条目按秒报告待配对总数 pending 和累计匹配次数 exact、preview。expired_frames、expired_results 表示超时，evicted_frames、evicted_results 表示容量淘汰，session_flush 表示重连清空，stale 表示重复或过旧，unmatched 表示无需等待的匹配失败，camera_limit 表示来源超限，invalid_results 表示匹配后轨迹内容非法。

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
    ctest --test-dir build/ros2/build/univision_ros --output-on-failure
    python3 test/ros2/sync.py
    python3 test/ros2/smoke.py
  '
```

烟测返回成功时打印 `OK`。ROS 图发现超时、重复发布、空白输出、事件类型或采集键不匹配都会使测试失败。上述实测使用本地 Ubuntu Jammy 开发镜像派生环境。以仓库 CPU 镜像为基础的 Dockerfile 已静态核对，尚未独立重建。

## CPU 单帧推理回放

本测试使用 Humble、Fast DDS、Python 3 + NumPy、GdkPixbuf 2 和 ONNX Runtime 1.20.1。镜像未安装 Python OpenCV 或 Pillow，脚本调用 libgdk_pixbuf-2.0.so.0 解码，复制 BGR 数据后立即释放解码对象。准备以下本地输入，在测试容器内从仓库根执行，容器需要可写的 build/ros2 以及足够的 /dev/shm 空间。

| 文件 | 实测 SHA-256 |
| --- | --- |
| dataset/images/bus.jpg | `c02019c4979c191eb739ddd944445ef408dad5679acab6fd520ef9d434bfbc63` |
| model/yolov8n.onnx | `190ba5f1e61411a001683e349d6b2cdb0804c0dc67a5e34cd8ff6fd00ee54b4d` |

```bash
source /opt/ros/humble/setup.bash
sdk="$PWD/build/sdk/onnxruntime-linux-x64-1.20.1"
MAKEFLAGS=-j4 colcon --log-base build/ros2/log build --base-paths ros2 \
  --build-base build/ros2/build --install-base build/ros2/install \
  --cmake-args -DCMAKE_BUILD_TYPE=Release -DUNIVISION_WITH_ONNX=ON \
    -DONNX_INCLUDE="$sdk/include" -DONNX_LIBRARY="$sdk/lib/libonnxruntime.so" \
    -Dfastcdr_DIR=/opt/ros/humble/lib/cmake/fastcdr
source build/ros2/install/setup.bash
export LD_LIBRARY_PATH="$sdk/lib:$LD_LIBRARY_PATH"
ctest --test-dir build/ros2/build/univision_ros --output-on-failure
python3 test/ros2/replay.py
```

在 univision:ros2-amd64 断网容器中，检测、跟踪、可视化和事件四个独立节点只接收一次测试帧。默认传输配置下未收到检测结果，测试改用同容器 Fast DDS 共享内存，每参与者配置 8 MiB，运行结束自动清理临时 XML。实测收到 5 个检测框、4 条轨迹、3 个对应不同人员轨迹的事件和 1 张绘制后图像，Header 与事件采集键核对通过。该配置仅用于本地进程间通信，未覆盖跨主机传输和相机采集。

## 合成同步验证

在相同断网镜像中以 100×100 BGR 合成 30 帧图像，每两帧注入一次滞后一帧的检测，另设一个不读取消息的图像订阅者。测试按输入序号给底图填色，并核对输出时间戳、像素、轨迹 ID、中心坐标与运动轨迹线颜色。实测输出奇数帧 1 至 29 共 15 张，精确匹配 15，近似匹配 0，旧帧 14，过期帧 1，缓存最终为空。这组数据只验证有限负载下的行为，不代表实机吞吐率。

## 同时发布带框图与 RTSP，重启媒体服务

先按上文在 build/ros2/install 安装两个 ROS 包，准备 univision:ros2-amd64 和 Compose 中固定摘要的 MediaMTX 镜像。测试需要 OpenCV 的 FFmpeg 后端、GStreamer x264enc、h264parse、rtspclientsink 和 Python NumPy。从宿主机仓库根执行以下 Docker 编排命令，两种模式按顺序运行。

```bash
test/ros2/stream.sh process
test/ros2/stream.sh component
```

脚本在专用内部网络启动三个临时容器，不映射端口或设备。ROS 容器以相同参数启动跟踪、可视化、事件、诊断与推流节点。测试源约每 100 ms 发送一张 320×240 BGR 合成图及同键单目标检测，底部的黑白块编码帧号。独立客户端用 OpenCV 解码 H.264，核对绿色框线和序号。读到前三个样本后停止 MediaMTX，等待三秒再启动。客户端在同一进程重连，检查三个新样本的序号都晚于停服结束时的 Topic 输出。

通过条件包括停服期间至少十帧连续跟踪和带框输出、重启前后六个解码样本都能对应已确认的 Topic 序号，以及 Launch 收到 SIGINT 后退出。每轮日志保存在 build/ros2/stream-模式.随机后缀 目录。脚本仅清理自己创建的容器和网络。

| Humble 部署 | 输入 / 跟踪 / 带框图 | 停服期间连续序号 | 解码样本（重启前 / 重启后） | 退出 |
| --- | --- | --- | --- | --- |
| 独立节点 | 163 / 163 / 163 | 50–78 | 19–21 / 135–137 | 五进程正常退出 |
| Component | 163 / 163 / 163 | 50–78 | 19–21 / 135–137 | 组件容器正常退出 |

以上为 Linux amd64 离线实测，样本序号随调度和编码缓冲而变。测试替代采集与检测，未接入实际相机，不据此推断推理性能、长期稳定性或外网恢复时间。

## 相机发布与标定验证

独立节点和组件共用 `width`、`height`、`fps`、`format` 参数。默认使用 640×480、30 FPS、yuyv，支持 mjpeg。YUYV 宽度须为偶数。比如在设备明确支持的情况下，可为上述 Launch 命令追加 `width:=1920 height:=1080 fps:=30 format:=mjpeg`。参数在打开设备前检查，驱动协商不成功时启动失败。

1. 采集回调记录 ROS 时间并转交只读帧。发布线程独立解码，队列最多两帧，队满时丢弃最旧项，退出时报告 queue_evicted。
2. 原图、标定及内部图像使用相同的 Header。设备时钟域和纳秒时间保存在 internal/frames 的 key 中。camera_info_url 使用容器内可读的标定文件地址，尺寸不符时按未标定发布。
3. 在前述 Humble 测试容器编译后执行 `ctest --test-dir build/ros2/build/univision_ros -R camera_node_test --output-on-failure`。该用例用模拟设备和真实的进程内订阅，不打开摄像头。

## 推流参数

Launch 的 `url` 非空才会启动推流节点。用 `stream_source:=raw` 订阅 image_raw，默认 annotated 订阅 image_annotated。通过 `stream_width` 和 `stream_height` 独立指定编码尺寸，均为 0 时跟随输入。其余参数为 stream_fps、stream_encoder、stream_bitrate_kbps、stream_gop、stream_capacity、stream_transport、stream_reconnect、stream_reconnect_interval_ms。直启 stream_node 时去掉 stream_ 前缀。需要同时发布两种来源时，以不同节点名和发布地址另启第二个 stream_node。

例如在已配置的 Launch 命令上追加 `url:=rtsp://media:8554/front/annotated stream_width:=1280 stream_height:=720 stream_fps:=15 stream_gop:=10 stream_capacity:=2 stream_reconnect_interval_ms:=500`。队列和编码选项见[推流说明](../docs/wiki/pipeline.md)。

## 回放文件

通过 `source_type:=directory source_path:=/workspace/dataset/images fps:=10` 或 `source_type:=video source_path:=/workspace/dataset/vtest.avi fps:=10` 启动回放。单图可指定 image。默认 source_type 为 device。source_path 为空时沿用 device 参数。ROS 定时器采用设置的帧率，默认 30。首帧等待图像订阅者，最多 5 秒。播放结束后仅停止回放定时器。

在 ROS 参数文件中可直接使用以下配置，保存后通过 `ros2 run univision_ros camera_node --ros-args --params-file /workspace/camera-input.yaml` 加载。

```yaml
camera_node:
  ros__parameters:
    source_type: directory
    source_path: /workspace/dataset/images
    fps: 10
```

### 设备曝光与增益

在设备输入的启动命令后追加 `exposure_100us:=50 gain:=0`，表示切换手动曝光至 5 毫秒并写入零增益。两项均可单独省略，范围和步长依设备而定。组件和独立进程使用相同的启动参数。打开或重连设备时生效，关闭时不主动还原。文件回放不接受这两项参数。

### 事件交付边界

跟踪节点的 `internal/events` 和事件节点的 `/univision/event/trigger` 各自使用容量 128 条的内存队列。话题 QoS 保持 Reliable、深度 50。两者的容量分别约束应用待发布事件和中间件消息历史。

- 没有匹配的订阅者或发布抛出异常时，工作线程每 100 毫秒重试队首。每段从入队开始最多等待 5 秒再放弃下一次尝试。先到的事件可能延迟后续事件。
- 队列满时拒绝新事件。日志中 `rejected` 表示入队拒绝，`expired` 表示超过重试窗口，`shutdown pending` 表示关闭时尚未提交。拒绝和过期按累计数量限频报告。
- 只要有一个匹配的订阅者且发布调用成功，消息即出队。后加入的订阅者没有独立补发记录。事件 ID 保留原始帧时间，业务端可据此判断时效和去重。重启后需要恢复事件的场景仍需持久化与业务确认。

### 区分 DDS 确认和事件收包

在断网的 Humble 测试容器内，加载工作区 setup.bash 后从项目根运行。默认组不设置自定义 Fast DDS 配置。第二组仅对本条命令及其子进程生效。

```bash
python3 test/ros2/event_ack.py
FASTRTPS_DEFAULT_PROFILES_FILE="$PWD/test/ros2/heartbeat_200ms.xml" python3 test/ros2/event_ack.py
```

每组依次发送四条消息。receive_ms 为从测试端发布到收到事件节点转发结果的耗时。ack_ms 为检测到上游发布者全部已确认的耗时，轮询间隔最多约 10 毫秒，调度另计。每条都要求在六秒测试期限内满足两项检查并匹配完整事件 ID。详见[测量记录](../docs/validation.md)和[确认时序笔记](../docs/notes/ros2/reliable-ack.md)。

### 轨迹状态与持续时间

重新构建 univision_msgs 和 univision_ros 后，可订阅 `tracks/state`。原 `tracks` 话题仍只包含当前有效检测。Launch 和 tracking_node 的 `max_missing` 均按输入序号计帧，默认 30，设为 0 表示无匹配即移除。

- 使用 `key.camera_id`、`key.session_id` 和 `path.track_id` 共同标识轨迹。每个新会话可重新从 1 编号。path.xy 按 x、y 交替保存最多 64 个原图中心点。
- ACTIVE 为当前观测，LOST 为临时丢失，REMOVED 在超限帧生成一次。后两种状态的 last_detection 表示最近一次有效观测，Header 为空，不可用于当前帧定位。Best Effort 订阅者可能错过单帧移除消息。
- duration_ns 为从首次到末次真实观测的纳秒差值。失踪期间不延长，恢复后包含中间的时间差。

在已加载工作区的 Humble 测试容器中执行 `python3 test/ros2/track_state.py`，逐帧对照新旧话题。

## 实时相机采集诊断

设备模式的 camera_node 每秒在 /diagnostics 发布一条 DiagnosticArray，状态名为 `univision/capture/<camera_id>`，hardware_id 沿用 frame_id。使用 `ros2 topic echo /diagnostics` 按名称筛选。设备 streaming 为 OK，recovering 为 WARN，error 为 ERROR。历史断流计数在恢复后保留。目录和视频回放不启动设备诊断定时器。

诊断包含采集拒绝原因、会话号、断流与恢复次数、末次恢复耗时、发布队列深度和峰值、淘汰及发布异常次数。详见[指标口径](../docs/design/DES-0020.md)。诊断采样无需新图像，仍依赖执行器调度。

## 选择检测预处理

DetectionNode 接受字符串参数 preprocess，可在 launch 中传入 `preprocess:=cpu`。可选值及对应构建要求见[预处理说明](../docs/wiki/image.md)。默认 auto，backend 仍单独指定推理引擎。

在加载了工作区和 ONNX Runtime 搜索路径的 Humble 容器内，从仓库根执行 `bash test/ros2/preprocess.sh`，使用 bus.jpg 检查 process、component 两种方式的参数值和退出状态。该回放不涉及真实相机内参。

## 分模块启动与排查

在仓库根目录完成上方 colcon 构建，每个终端都加载 Humble 和工作区的 setup.bash。在开发容器中按需运行以下命令，使用同一 namespace。调试时先启动下游，最后启动输入。持续输入可用已授权的相机或视频。

```bash
ros2 launch univision_bringup visualization.launch.py enable_tracking:=false
ros2 launch univision_bringup detection.launch.py model:=model/yolov8n.onnx
ros2 launch univision_bringup camera.launch.py source_type:=video source_path:=dataset/vtest.avi
ros2 launch univision_bringup stream.launch.py url:=rtsp://media:8554/front
```

上例直接绘制检测框。启用轨迹时将 visualization 的 enable_tracking 改为 true，并启动 tracking.launch.py。事件另启动 event.launch.py，规则通过 tracking 的 rules 传入。diagnostics.launch.py 的 enable_tracking 应与绘制节点一致。仅在媒体服务器可达时启动 stream。

整条流水线使用以下入口。原有 univision_ros 包的同名入口仍然可用。

```bash
ros2 launch univision_bringup pipeline.launch.py platform:=cpu mode:=component \
  source_type:=video source_path:=dataset/vtest.avi use_intra_process:=true \
  enable_tracking:=true enable_rtsp:=false
```

- platform 取 cpu、rtx、jetson、rk3588，分别默认选 ONNX、TensorRT、TensorRT、RKNN。模型默认在 model 下，文件名为 yolov8n 加对应的 .onnx、.engine、.rknn 后缀。backend 和 model 可显式覆盖。需提前构建对应后端并准备模型。
- mode 改为 process 使用独立进程。use_intra_process 只作用于组件。关闭跟踪时整条流水线省略跟踪和事件节点，绘制订阅 internal/detections，诊断统计 detections。
- enable_rtsp 缺省为 auto，整条流水线传入 url 时启用。true 未指定地址时使用 rtsp://media:8554/front，false 强制关闭。单独启动 stream 时默认启用。

使用 ros2 node list 核对节点，ros2 topic hz /univision/front/image_annotated 检查持续输出。无输出时先检查输入是否已播放结束、模型是否成功加载，以及绘制节点选择的话题是否有发布者。运行 python3 test/ros2/bringup.py 可在无相机、无模型环境验证入口安装和检测框绘制。

准备好示例视频、ONNX 模型及运行库后，执行 `python3 test/ros2/launch_replay.py`。测试分别启动组件和独立进程，必须在 15 秒内发现四个业务节点并接收带框图像。测试会主动结束自己启动的进程。
