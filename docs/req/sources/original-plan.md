建议将 **UniVision** 定位为 uniice.ai 旗下的开源跨平台嵌入式视觉感知框架，具备独立运行的 C++ 核心库，同时提供完整的 ROS 2 集成能力。

可视化部分完全可以同时支持**带检测框的 ROS 2 Topic 发布和 RTSP 视频推流**，并且建议将绘制、编码、推流分别解耦，避免重复绘制及网络异常影响正常感知。

下面是我建议的整体架构方案。

# UniVision 总体设计方案

**uniice.ai / univision**

> An open-source, cross-platform embedded vision framework for real-time camera acquisition, AI inference, object tracking and intelligent event detection.

## 一、项目定位

### 1.1 核心功能

| 功能模块 | 功能描述 |
|---|---|
| 相机采集 | V4L2、多相机并发采集、时间戳、异常恢复 |
| 图像处理 | OpenCV、CUDA、RGA 硬件加速 |
| 模型推理 | ONNX Runtime、TensorRT、RKNN |
| 目标检测 | YOLOv8 目标检测 |
| 目标跟踪 | ByteTrack 多目标跟踪 |
| 感知事件 | ROI、目标数量、区域入侵、业务规则组合 |
| 可视化 | 检测框、类别、置信度、轨迹、ROI 绘制 |
| 视频推流 | H.264/H.265 编码及 RTSP 推流 |
| ROS 2 集成 | Topic、Component、Launch、参数配置 |
| 系统诊断 | FPS、延迟、丢帧、资源占用、运行状态 |
| 日志管理 | spdlog、异步日志、文件滚动、等级控制 |

### 1.2 技术选型

| 类别 | 技术选型 |
|---|---|
| 开发语言 | C++17、Python |
| 操作系统 | Linux |
| 构建系统 | CMake ≥ 3.22 |
| ROS | ROS 2 Humble |
| ROS 构建 | ament_cmake、colcon |
| 图像采集 | Linux V4L2 |
| 图像处理 | OpenCV 4.x |
| 硬件加速 | CUDA、RGA |
| 日志 | spdlog |
| 配置管理 | yaml-cpp |
| 主模型 | YOLOv8n、YOLOv8s |
| 推理引擎 | ONNX Runtime、TensorRT、RKNN |
| 目标跟踪 | ByteTrack |
| 视频处理 | GStreamer |
| RTSP 服务 | MediaMTX |
| 单元测试 | GoogleTest |
| 性能测试 | Google Benchmark |
| 部署 | Docker、Docker Compose |

### 1.3 平台支持

| 平台 | 推理引擎 | 图像加速 | 编码方式 | 优先级 |
|---|---|---|---|---|
| x86_64 CPU | ONNX Runtime | OpenCV | 软件编码 | P0 |
| x86_64 NVIDIA | TensorRT | CUDA | NVENC | P0 |
| Jetson Orin | TensorRT | CUDA、VIC | 硬件编码，视型号而定 | P1 |
| RK3588 | RKNN | RGA | MPP | P1 |
| RV1126B | RKNN | 厂商 SDK | 厂商硬件编码 | P2 |
| 地平线 | BPU | 厂商 SDK | 厂商硬件编码 | P2 |

---

# 二、总体架构

建议采用**分层架构、面向对象设计、接口抽象、依赖注入、组件化部署**。

整个系统划分为五层。

```mermaid
flowchart TB
    subgraph L5["应用层 Application"]
        A1[ROS 2 Nodes]
        A2[Standalone Application]
        A3[Examples / Benchmarks]
    end

    subgraph L4["业务编排层 Pipeline"]
        B1[Camera Pipeline]
        B2[Perception Pipeline]
        B3[Event Pipeline]
        B4[Visualization Pipeline]
    end

    subgraph L3["功能模块层 Modules"]
        C1[Camera]
        C2[Image Processing]
        C3[Detection]
        C4[Tracking]
        C5[Event]
        C6[Visualization]
        C7[Streaming]
    end

    subgraph L2["硬件与运行时适配层 Backend"]
        D1[V4L2]
        D2[OpenCV / CUDA / RGA]
        D3[ONNX / TensorRT / RKNN]
        D4[GStreamer / Encoder]
    end

    subgraph L1["基础组件层 Core"]
        E1[Logging]
        E2[Buffer]
        E3[Concurrency]
        E4[Configuration]
        E5[Metrics / Types]
    end

    L5 --> L4
    L4 --> L3
    L3 --> L2
    L2 --> L1
    L3 --> L1
```

### 核心设计原则

1. 所有业务模块均可脱离 ROS 2 独立运行。
2. ROS 2 只负责通信、配置接入与节点生命周期管理。
3. 各模块通过抽象接口交互。
4. 硬件 SDK 封装在对应后端内部。
5. 每个模块具备独立的编译和测试能力。
6. 业务模块之间避免循环依赖。
7. 通过配置文件选择硬件后端。
8. 可视化和推流异常不影响感知链路。
9. 核心数据结构保持平台无关。
10. 默认支持 CPU 环境运行。

---

# 三、系统运行数据流

这是项目最核心的一条业务链路。

```mermaid
flowchart TD
    A[Camera Device] --> B[V4L2 Camera]
    B --> C[Frame Dispatch]

    C --> D[Raw Image Publisher]
    C --> E[Image Preprocessor]
    C --> F[Frame Cache]

    E --> G[Inference Engine]
    G --> H[YOLO Decoder]
    H --> I[Detection Result]

    I --> J[Detection Publisher]
    I --> K[ByteTrack]

    K --> L[Tracking Publisher]
    K --> M[Event Manager]
    I --> M

    M --> N[Trigger Publisher]

    F --> O[Frame Synchronizer]
    I --> O
    K --> O

    O --> P[Overlay Renderer]

    P --> Q[Annotated Image Publisher]
    P --> R[Video Encoder]

    R --> S[RTSP Publisher]
    S --> T[MediaMTX]
```

其中：

- 相机模块只负责生产图像。
- 检测模块只负责生成检测结果。
- 跟踪模块只负责目标关联。
- 事件模块只负责业务判定。
- 可视化模块只负责图像绘制。
- 推流模块只负责视频编码及传输。

这样任何一个模块均可以独立替换。

---

# 四、仓库目录规划

建议采用 **Monorepo 单仓库、多模块、多 ROS 2 Package** 的管理方式。

初期不需要拆分多个 Git 子仓库。

```text
univision/
├── CMakeLists.txt
├── CMakePresets.json
├── README.md
├── README_CN.md
├── LICENSE
├── CHANGELOG.md
├── CONTRIBUTING.md
├── AGENTS.md
├── VERSION
│
├── cmake/
│   ├── Dependencies.cmake
│   ├── Options.cmake
│   ├── FindTensorRT.cmake
│   ├── FindRKNN.cmake
│   └── FindRGA.cmake
│
├── modules/
│   ├── univision_core/
│   ├── univision_camera/
│   ├── univision_image/
│   ├── univision_inference/
│   ├── univision_detection/
│   ├── univision_tracking/
│   ├── univision_event/
│   ├── univision_visualization/
│   ├── univision_stream/
│   └── univision_pipeline/
│
├── ros2/
│   ├── univision_msgs/
│   ├── univision_bridge/
│   ├── univision_camera_ros/
│   ├── univision_detection_ros/
│   ├── univision_tracking_ros/
│   ├── univision_event_ros/
│   ├── univision_visualization_ros/
│   ├── univision_stream_ros/
│   └── univision_bringup/
│
├── apps/
│   ├── camera_demo/
│   ├── detection_demo/
│   ├── tracking_demo/
│   └── univision_app/
│
├── configs/
│   ├── camera/
│   ├── detection/
│   ├── tracking/
│   ├── event/
│   ├── visualization/
│   ├── stream/
│   └── platform/
│
├── models/
│   ├── README.md
│   ├── export/
│   ├── conversion/
│   └── calibration/
│
├── third_party/
│   ├── README.md
│   └── licenses/
│
├── docker/
│   ├── x86/
│   ├── jetson/
│   ├── rockchip/
│   └── compose/
│
├── scripts/
│   ├── setup.sh
│   ├── build.sh
│   ├── test.sh
│   └── run.sh
│
├── tests/
├── benchmarks/
├── examples/
├── docs/
│   ├── architecture/
│   ├── development/
│   ├── deployment/
│   └── benchmark/
│
└── .github/
    └── workflows/
```

每个 C++ 模块内部遵循统一的目录规范。

```text
univision_camera/
├── CMakeLists.txt
├── README.md
├── include/
│   └── univision/
│       └── camera/
│           ├── camera.hpp
│           ├── camera_config.hpp
│           ├── camera_interface.hpp
│           └── camera_manager.hpp
├── src/
│   ├── camera.cpp
│   ├── camera_manager.cpp
│   └── v4l2/
│       ├── v4l2_camera.cpp
│       ├── v4l2_device.cpp
│       └── v4l2_buffer.cpp
├── tests/
└── examples/
```

---

# 五、各模块详细设计

## 5.1 univision_core

基础组件库，供其他所有模块使用。

**不依赖 ROS 2、OpenCV、CUDA、TensorRT、RKNN 等业务和硬件 SDK。**

```text
univision_core/
├── include/univision/core/
│   ├── log/
│   │   ├── logger.hpp
│   │   └── log_config.hpp
│   ├── memory/
│   │   ├── buffer.hpp
│   │   ├── buffer_pool.hpp
│   │   └── memory_type.hpp
│   ├── concurrency/
│   │   ├── bounded_queue.hpp
│   │   ├── ring_buffer.hpp
│   │   └── thread_pool.hpp
│   ├── config/
│   │   └── config_loader.hpp
│   ├── time/
│   │   ├── timestamp.hpp
│   │   └── stopwatch.hpp
│   ├── metrics/
│   │   ├── fps_counter.hpp
│   │   └── latency_stats.hpp
│   ├── types/
│   │   ├── image_frame.hpp
│   │   └── pixel_format.hpp
│   └── status/
│       ├── status.hpp
│       └── error_code.hpp
└── src/
```

### 日志模块

采用 [spdlog](https://github.com/gabime/spdlog)，支持异步日志和滚动文件。spdlog 官方提供异步线程池、队列及多种日志输出方式。[GitHub](https://github.com/gabime/spdlog/wiki/Asynchronous-logging?utm_source=chatgpt.com)

建议封装统一的 `Logger`，内部使用 PIMPL 隐藏 spdlog 实现。

业务模块调用方式：

```cpp
UV_LOG_INFO("Camera {} initialized", camera_id);

UV_LOG_DEBUG("Frame sequence: {}", sequence);

UV_LOG_WARN("Frame dropped: {}", count);

UV_LOG_ERROR("Failed to open device: {}", device);
```

配置文件：

```yaml
logging:
  level: info
  asynchronous: true
  queue_size: 8192
  worker_threads: 1

  console:
    enabled: true
    color: true

  file:
    enabled: true
    directory: ./logs
    max_size_mb: 20
    max_files: 10

  modules:
    camera: info
    inference: info
    detection: info
    tracking: warn
    stream: info
```

建议支持：

- TRACE、DEBUG、INFO、WARN、ERROR、CRITICAL。
- 控制台彩色输出。
- 按进程生成日志文件。
- 模块独立日志等级。
- 日志文件大小及数量限制。
- 重复日志限频。
- 异步队列溢出统计。
- 程序退出时安全 Flush。

日志初始化和销毁由应用层统一管理，避免多个动态库重复初始化全局线程池。

### 基础组件设计原则

`univision_core` 不要变成所有公共代码的堆放目录。

例如：

- `ImageFrame` 可以放入 Core。
- `DetectionResult` 放在 Detection 的公共接口。
- `TrackResult` 放在 Tracking。
- `EventTrigger` 放在 Event。
- `Tensor` 放在 Inference。

按照数据归属划分模块。

---

## 5.2 univision_camera

相机采集模块。

### 类设计

```mermaid
classDiagram
    class ICamera {
        <<interface>>
        +Open()
        +Start()
        +Stop()
        +Close()
        +GetStatus()
    }

    class V4L2Camera
    class VideoFileCamera
    class MockCamera
    class CameraManager
    class CameraFactory
    class V4L2Device
    class V4L2BufferPool

    ICamera <|.. V4L2Camera
    ICamera <|.. VideoFileCamera
    ICamera <|.. MockCamera

    CameraManager o-- ICamera
    CameraFactory ..> ICamera

    V4L2Camera *-- V4L2Device
    V4L2Camera *-- V4L2BufferPool
```

### 核心接口

```cpp
namespace uniice::vision::camera {

class ICamera {
public:
    using FrameCallback =
        std::function<void(FrameConstPtr)>;

    virtual ~ICamera() = default;

    virtual Status Open(
        const CameraConfig& config) = 0;

    virtual Status Start(
        FrameCallback callback) = 0;

    virtual Status Stop() = 0;

    virtual Status Close() = 0;

    virtual CameraStatus GetStatus() const = 0;
};

}
```

### V4L2 实现

主要支持：

- 设备能力查询。
- 图像格式枚举。
- 分辨率及帧率配置。
- MMAP 内存映射。
- Buffer 入队与出队。
- Poll 超时检测。
- 多路相机并发采集。
- 相机热插拔恢复。
- 时间戳及序列号管理。
- 曝光和增益控制。

### 生命周期管理

```mermaid
stateDiagram-v2
    [*] --> Closed
    Closed --> Opened: Open
    Opened --> Streaming: Start
    Streaming --> Opened: Stop
    Opened --> Closed: Close
    Streaming --> Error: Capture failure
    Error --> Recovering: Retry
    Recovering --> Streaming: Success
    Recovering --> Error: Failed
    Error --> Closed: Close
    Recovering --> Closed: Shutdown
```

### 相机 Buffer 生命周期

这是整个项目中需要重点设计的部分。

V4L2 的采集队列通过 `DQBUF` 和 `QBUF` 管理 Buffer 所有权。Buffer 重新入队后，应用层不能继续将其作为稳定图像数据读取。[The Linux Kernel documentation](https://docs.kernel.org/userspace-api/media/v4l/mmap.html?utm_source=chatgpt.com)

建议支持两种模式：

| 模式 | 实现 | 适用场景 |
|---|---|---|
| Copy Mode | 将采集数据复制到应用层缓冲池，立即归还驱动 Buffer | 第一版稳定实现 |
| Loaned Mode | 通过 RAII 管理驱动 Buffer 的借用与归还 | 后续性能优化 |

第一版建议优先完成 Copy Mode，第二版再引入 DMA-BUF 和零拷贝。

---

## 5.3 univision_image

图像处理模块，负责统一不同平台的图像处理接口。

| 功能 | OpenCV | CUDA | RGA |
|---|---|---|---|
| Resize | 支持 | 支持 | 支持 |
| Crop | 支持 | 支持 | 支持 |
| Letterbox | 支持 | 支持 | 支持 |
| Color Convert | 支持 | 支持 | 支持 |
| Normalize | 支持 | 支持 | 按平台能力适配 |
| HWC/CHW | 支持 | 支持 | 按平台能力适配 |

类设计：

```cpp
class IImageProcessor {
public:
    virtual ~IImageProcessor() = default;

    virtual Status Resize(
        const ImageFrame& src,
        ImageFrame& dst,
        const Size& size) = 0;

    virtual Status ConvertColor(
        const ImageFrame& src,
        ImageFrame& dst,
        PixelFormat format) = 0;

    virtual Status Letterbox(
        const ImageFrame& src,
        ImageFrame& dst,
        LetterboxInfo& info) = 0;
};
```

具体实现：

```cpp
class OpenCVProcessor;
class CudaProcessor;
class RgaProcessor;
```

YOLO 特有的归一化参数、输入 Tensor 排布规则由检测模块指定，通用图像模块只提供处理能力。

---

## 5.4 univision_inference

这是整个项目的核心竞争力之一。

统一管理不同平台的推理引擎。

```mermaid
classDiagram
    class IInferenceEngine {
        <<interface>>
        +LoadModel()
        +Infer()
        +GetInputInfo()
        +GetOutputInfo()
        +Unload()
    }

    class OnnxRuntimeEngine
    class TensorRTEngine
    class RknnEngine
    class HorizonEngine
    class EngineFactory

    IInferenceEngine <|.. OnnxRuntimeEngine
    IInferenceEngine <|.. TensorRTEngine
    IInferenceEngine <|.. RknnEngine
    IInferenceEngine <|.. HorizonEngine

    EngineFactory ..> IInferenceEngine
```

### 接口设计

```cpp
class IInferenceEngine {
public:
    virtual ~IInferenceEngine() = default;

    virtual Status LoadModel(
        const EngineConfig& config) = 0;

    virtual Status Infer(
        const std::vector<Tensor>& inputs,
        std::vector<Tensor>& outputs) = 0;

    virtual std::vector<TensorInfo>
        GetInputInfo() const = 0;

    virtual std::vector<TensorInfo>
        GetOutputInfo() const = 0;

    virtual Status Unload() = 0;
};
```

推理模块只关注：

- 模型加载。
- 输入输出 Tensor。
- 内存分配。
- 推理执行。
- 硬件运行时管理。

**推理引擎不需要知道当前执行的是 YOLO、分类模型还是分割模型。**

### 后端独立编译

```cmake
option(UNIVISION_WITH_ONNX "Enable ONNX Runtime" ON)
option(UNIVISION_WITH_TENSORRT "Enable TensorRT" OFF)
option(UNIVISION_WITH_RKNN "Enable RKNN" OFF)
option(UNIVISION_WITH_RGA "Enable RGA" OFF)
option(UNIVISION_WITH_CUDA "Enable CUDA" OFF)
```

例如在 RK3588 上编译时，完全不需要安装 TensorRT 和 CUDA。

---

## 5.5 univision_detection

目标检测算法模块。

第一阶段主模型为 YOLOv8n，兼容 YOLOv8s。

```text
univision_detection/
├── include/univision/detection/
│   ├── detector_interface.hpp
│   ├── detection_result.hpp
│   ├── detector_factory.hpp
│   └── yolo_detector.hpp
└── src/
    ├── yolo/
    │   ├── yolo_detector.cpp
    │   ├── yolo_preprocessor.cpp
    │   ├── yolo_decoder.cpp
    │   ├── yolo_rknn_decoder.cpp
    │   └── yolo_onnx_decoder.cpp
    └── utils/
        ├── nms.cpp
        └── bbox.cpp
```

### 依赖注入设计

```cpp
class YoloDetector final : public IDetector {
public:
    YoloDetector(
        std::unique_ptr<IInferenceEngine> engine,
        std::shared_ptr<IImageProcessor> processor,
        std::unique_ptr<IYoloDecoder> decoder);

    Status Detect(
        const ImageFrame& frame,
        DetectionResult& result) override;

private:
    std::unique_ptr<IInferenceEngine> engine_;
    std::shared_ptr<IImageProcessor> processor_;
    std::unique_ptr<IYoloDecoder> decoder_;
};
```

通过构造函数注入具体实现。

```cpp
auto detector = std::make_unique<YoloDetector>(
    std::make_unique<TensorRTEngine>(),
    std::make_shared<CudaProcessor>(),
    std::make_unique<YoloOnnxDecoder>()
);
```

RK 平台则替换为：

```cpp
auto detector = std::make_unique<YoloDetector>(
    std::make_unique<RknnEngine>(),
    std::make_shared<RgaProcessor>(),
    std::make_unique<YoloRknnDecoder>()
);
```

要求初始化阶段检查模型输出布局与 Decoder 是否兼容。

这样可以避免在 YOLO 业务逻辑中大量使用平台条件判断。

---

## 5.6 univision_tracking

目标跟踪模块。

第一阶段采用 ByteTrack。

输入：

- 检测框。
- 目标类别。
- 置信度。
- 图像时间戳。
- 相机 ID。

输出：

- Track ID。
- 目标位置。
- 跟踪状态。
- 运动轨迹。
- 目标持续时间。

```cpp
class ITracker {
public:
    virtual ~ITracker() = default;

    virtual Status Update(
        const DetectionResult& detections,
        TrackingResult& tracks) = 0;

    virtual void Reset() = 0;
};
```

后续可以扩展：

- SORT。
- DeepSORT。
- BoT-SORT。

每路相机独立维护 Tracker 实例，避免不同相机之间的目标 ID 相互干扰。

---

## 5.7 univision_event

这个模块建议作为 UniVision 的特色功能重点开发。

很多 YOLO 开源项目完成检测、绘框就结束了。我们可以进一步支持面向实际业务的事件判定。

### 支持的事件类型

| 事件名称 | 说明 |
|---|---|
| ObjectAppear | 指定目标出现 |
| ObjectDisappear | 指定目标消失 |
| RegionEnter | 进入指定区域 |
| RegionExit | 离开指定区域 |
| RegionStay | 区域滞留 |
| LineCrossing | 越线检测 |
| ObjectCount | 目标数量超限 |
| ObjectLost | 跟踪目标丢失 |
| CompositeEvent | 多条件组合 |

### 类设计

```mermaid
classDiagram
    class IEventRule {
        <<interface>>
        +Evaluate()
        +Reset()
    }

    class RegionRule
    class CountRule
    class StayRule
    class LineCrossRule
    class CompositeRule
    class EventManager

    IEventRule <|.. RegionRule
    IEventRule <|.. CountRule
    IEventRule <|.. StayRule
    IEventRule <|.. LineCrossRule
    IEventRule <|.. CompositeRule

    EventManager o-- IEventRule
    CompositeRule o-- IEventRule
```

### YAML 规则配置

例如定义一个行人进入危险区域事件。

```yaml
events:
  - id: 1001
    name: pedestrian_intrusion
    enabled: true

    source: front_camera

    conditions:
      operator: AND

      rules:
        - type: class_filter
          classes: [person]

        - type: confidence
          minimum: 0.65

        - type: region_enter
          region: danger_zone

        - type: object_count
          minimum: 1

    trigger:
      consecutive_frames: 3
      cooldown_ms: 5000
      mode: rising_edge
```

支持：

- 连续多帧确认。
- 上升沿触发。
- 持续满足条件不重复触发。
- 事件冷却时间。
- AND、OR 组合。
- 多区域配置。

区域进入需要将区域占用状态与前一时刻进行比较，连续帧确认作用于持续状态，最后再生成进入事件，避免瞬时条件无法满足连续帧要求。

事件模块只生成事件结果，是否录制视频、保存图片或上传云端，由外部消费者决定。

---

# 六、可视化与 RTSP 推流设计

这是你提到的重点，我建议拆分为两个独立模块。

- `univision_visualization`
- `univision_stream`

## 6.1 univision_visualization

负责将感知结果绘制到图像。

支持：

- Bounding Box。
- 类别名称。
- Confidence。
- Track ID。
- 运动轨迹。
- ROI 区域。
- 越线检测线段。
- 事件告警。
- FPS。
- 端到端延迟。

绘制接口：

```cpp
class IRenderer {
public:
    virtual ~IRenderer() = default;

    virtual Status Render(
        const ImageFrame& image,
        const OverlayData& overlay,
        ImageFrame& output) = 0;
};
```

建议采用图层组合设计。

```mermaid
flowchart TD
    A[Original Image] --> B[Overlay Renderer]

    C[Detection Layer] --> B
    D[Tracking Layer] --> B
    E[ROI Layer] --> B
    F[Event Layer] --> B
    G[Statistics Layer] --> B

    B --> H[Annotated Image]
    H --> I[ROS 2 Publisher]
    H --> J[RTSP Stream]
    H --> K[Local Display]
    H --> L[Image Snapshot]
```

原始图像保持只读，绘制结果输出到独立缓冲区，避免污染原始采集数据。

### 可视化配置

```yaml
visualization:
  enabled: true

  renderer: opencv

  draw:
    bounding_box: true
    class_name: true
    confidence: true
    track_id: true
    trajectory: true
    roi: true
    event: true
    fps: true
    latency: true

  style:
    line_width: 2
    font_scale: 0.6

  output:
    ros_image: true
    compressed_image: false
    local_display: false
```

## 6.2 图像与检测结果同步

这里要重点处理一个工程问题。

相机采集可能为 30 FPS，YOLO 推理可能只有 15 FPS。如果直接使用最新图像绘制上一帧检测结果，运动目标的框就会出现错位。

建议设计 `FrameSynchronizer`。

```mermaid
sequenceDiagram
    participant C as Camera
    participant F as FrameCache
    participant D as Detector
    participant V as Visualization

    C->>F: 保存 Frame 100
    C->>D: 提交 Frame 100
    C->>F: 保存 Frame 101
    C->>F: 保存 Frame 102
    D->>V: 返回 Frame 100 检测结果
    V->>F: 查询 Frame 100
    F-->>V: 返回对应原图
    V->>V: 绘制检测结果
```

采用以下字段关联：

```cpp
struct FrameKey {
    uint32_t camera_id;
    uint64_t sequence;
    uint64_t timestamp_ns;
};
```

支持三种同步策略：

| 同步模式 | 适用场景 |
|---|---|
| Exact | 精确匹配原始图像，默认模式 |
| Latest | 低延迟预览，允许有限时间差 |
| Drop | 无法匹配时直接丢弃当前结果 |

FrameCache 必须设置最大容量和超时时间，避免长期运行内存增长。跨 ROS 2 标准消息传递时优先通过同源 `header.stamp` 和相机标识关联，必要时扩展序列号。

---

## 6.3 univision_stream

视频编码及网络推流模块。

建议使用：

**GStreamer + MediaMTX。**

GStreamer 支持通过 `appsrc` 接收应用程序提供的图像数据，MediaMTX 官方也提供 GStreamer 作为 RTSP Client 发布视频流的方案。[gstreamer.freedesktop.org](https://gstreamer.freedesktop.org/documentation/app/appsrc.html?gi-language=c\&utm_source=chatgpt.com)

### 推流架构

```mermaid
flowchart LR
    A[Annotated Image] --> B[Frame Queue]
    B --> C[GStreamer appsrc]
    C --> D[Video Encoder]
    D --> E[RTSP Client]
    E --> F[MediaMTX]
    F --> G[VLC]
    F --> H[RTSP Client]
    F --> I[WebRTC Viewer]
```

### 支持的编码后端

| 平台 | 编码后端 | 编码格式 |
|---|---|---|
| CPU | x264enc | H.264 |
| NVIDIA GPU | nvh264enc | H.264 |
| Jetson | nvv4l2h264enc | H.264 |
| Jetson | nvv4l2h265enc | H.265 |
| RK3588 | mpph264enc | H.264 |
| RK3588 | mpph265enc | H.265 |

具体插件及硬件能力需要在目标设备上检查，尤其是不同 Jetson 型号和 Rockchip BSP。

### 独立接口

```cpp
class IVideoEncoder {
public:
    virtual ~IVideoEncoder() = default;

    virtual Status Open(
        const EncoderConfig& config) = 0;

    virtual Status Encode(
        FrameConstPtr frame) = 0;

    virtual Status Close() = 0;
};
```

```cpp
class IStreamPublisher {
public:
    virtual ~IStreamPublisher() = default;

    virtual Status Connect(
        const StreamConfig& config) = 0;

    virtual Status Publish(
        EncodedPacketConstPtr packet) = 0;

    virtual void Disconnect() = 0;
};
```

第一版可以通过 GStreamer 单条 Pipeline 实现编码与推流，在上层保留独立的输出接口。

### 推流配置

```yaml
stream:
  enabled: true

  source: annotated

  encoder:
    backend: auto
    codec: h264
    width: 1280
    height: 720
    fps: 25
    bitrate_kbps: 2500
    gop: 25

  rtsp:
    enabled: true
    url: rtsp://127.0.0.1:8554/univision/front
    transport: tcp
    reconnect: true
    reconnect_interval_ms: 3000

  queue:
    capacity: 3
    overflow_policy: drop_oldest
```

最终可以提供两路视频：

| 视频流 | 地址 |
|---|---|
| 原始视频 | `rtsp://<ip>:8554/univision/front/raw` |
| 带框视频 | `rtsp://<ip>:8554/univision/front/annotated` |

按需开启，避免默认占用两路编码资源。

---

# 七、面向对象与模块解耦设计

这是我认为项目架构中最重要的部分。

## 7.1 模块依赖关系

```mermaid
flowchart BT
    CORE[univision_core]

    CAM[Camera] --> CORE
    IMG[Image] --> CORE
    INF[Inference] --> CORE
    STREAM[Stream] --> CORE

    DET[Detection] --> IMG
    DET --> INF

    TRACK[Tracking] --> DT[Detection Types]
    EVENT[Event] --> TT[Tracking Types]
    EVENT --> DT

    VIS[Visualization] --> IMG
    VIS --> DT
    VIS --> TT

    PIPE[Pipeline] --> CAM
    PIPE --> DET
    PIPE --> TRACK
    PIPE --> EVENT
    PIPE --> VIS
    PIPE --> STREAM

    ROS[ROS 2 Adapters] --> PIPE
```

这里的 `Detection Types`、`Tracking Types` 建议采用独立的 CMake INTERFACE Target，共享数据结构，无须链接完整算法库。

### 明确禁止的依赖

| 模块 | 不应直接依赖 |
|---|---|
| Core | ROS 2、CUDA、OpenCV、业务算法 |
| Camera | Detection、Tracking、RTSP |
| Inference | YOLO、Tracking、ROS 2 |
| Detection | 具体相机、RTSP、ROS 2 |
| Tracking | 具体推理引擎、相机 |
| Event | TensorRT、RKNN、ROS 2 |
| Visualization | 具体相机驱动、RTSP 服务 |
| Stream | YOLO、Tracking、Event |

## 7.2 推荐采用的设计模式

| 设计模式 | 使用场景 |
|---|---|
| 工厂模式 Factory | 创建 Camera、Engine、Tracker |
| 策略模式 Strategy | 预处理、后处理、编码方式 |
| 适配器模式 Adapter | CUDA、RKNN、TensorRT SDK |
| 依赖注入 DI | 检测器注入推理引擎 |
| 观察者模式 Observer | 图像与结果分发 |
| 组合模式 Composite | 事件规则及可视化图层 |
| PIMPL | 隐藏第三方 SDK 实现 |
| RAII | V4L2、GPU 内存、线程资源 |
| 状态模式 State | 相机生命周期、推流重连 |

只有存在实际替换需求的模块才使用虚接口，普通工具类和数据结构保持简单。

---

# 八、线程模型与内存管理

## 8.1 线程设计

```mermaid
flowchart TD
    A[Capture Thread] --> B[Frame Dispatcher]

    B --> C[Inference Queue]
    B --> D[Raw Publish Queue]
    B --> E[Frame Cache]

    C --> F[Inference Worker]
    F --> G[Tracking Worker]
    G --> H[Event Worker]

    F --> I[Visualization Queue]
    G --> I
    E --> J[Render Worker]
    I --> J

    J --> K[Image Publish Queue]
    J --> L[Stream Queue]

    L --> M[Encoder Worker]
    M --> N[RTSP Worker]
```

以上为逻辑执行单元，轻量任务可以合并线程，避免线程数量过多。

建议所有异步模块采用有界队列。

| 队列 | 默认容量 | 满载策略 |
|---|---:|---|
| 相机采集 | 4 | 丢弃最旧帧 |
| 推理输入 | 2 | 丢弃最旧帧 |
| 跟踪输入 | 4 | 保持时间顺序并记录缺帧 |
| 可视化 | 2 | 丢弃最旧帧 |
| RTSP 编码输入 | 3 | 丢弃最旧帧 |
| 事件输出 | 128 | 持久化或重试并告警 |
| 日志队列 | 8192 | 按等级设置溢出策略 |

目标是实时业务始终优先处理较新的图像，避免推理速度不足导致延迟不断累积。

## 8.2 统一图像数据结构

```cpp
enum class MemoryType {
    HOST,
    PINNED,
    CUDA_DEVICE,
    DMA_BUF
};

enum class PixelFormat {
    UNKNOWN,
    RGB8,
    BGR8,
    GRAY8,
    NV12,
    NV21,
    YUYV,
    MJPEG
};
```

```cpp
struct ImagePlane {
    size_t offset;
    size_t stride;
    size_t size;
};
```

```cpp
struct ImageFrame {
    uint32_t camera_id = 0;

    uint64_t sequence = 0;
    uint64_t timestamp_ns = 0;

    uint32_t width = 0;
    uint32_t height = 0;

    PixelFormat format = PixelFormat::UNKNOWN;

    std::shared_ptr<const Buffer> buffer;

    std::vector<ImagePlane> planes;
};
```

```cpp
using FrameConstPtr =
    std::shared_ptr<const ImageFrame>;
```

正式实现时，Buffer 需要封装不同内存类型的句柄、所有权、释放回调及同步机制。

同时区分：

- 传感器采集时间。
- 系统时间。
- 单调时钟时间。

避免直接使用不同时钟域的时间戳计算延迟。

---

# 九、ROS 2 系统设计

## 9.1 节点设计

| Node | 功能 |
|---|---|
| `camera_node` | 相机驱动及图像发布 |
| `detection_node` | YOLO 目标检测 |
| `tracking_node` | 多目标跟踪 |
| `event_node` | 感知事件判定 |
| `visualization_node` | 感知结果绘制 |
| `stream_node` | 视频编码及推流 |
| `diagnostics_node` | 系统状态汇总 |

每个节点支持独立进程启动，同时支持 `rclcpp_components` 组合部署。

ROS 2 支持在指定条件下通过进程内通信减少消息复制，实际是否实现零拷贝取决于消息所有权、订阅关系及发布方式。[docs.ros.org](https://docs.ros.org/en/humble/Tutorials/Demos/Intra-Process-Communication.html?utm_source=chatgpt.com)

## 9.2 Topic 规划

| Topic | 消息类型 | 发布模块 |
|---|---|---|
| `/univision/front/image_raw` | sensor_msgs/Image | Camera |
| `/univision/front/camera_info` | sensor_msgs/CameraInfo | Camera |
| `/univision/front/detections` | vision_msgs/Detection2DArray | Detection |
| `/univision/front/tracks` | vision_msgs/Detection2DArray | Tracking |
| `/univision/front/image_annotated` | sensor_msgs/Image | Visualization |
| `/univision/front/image_annotated/compressed` | sensor_msgs/CompressedImage | Image Transport |
| `/univision/event/trigger` | univision_msgs/EventTrigger | Event |
| `/diagnostics` | diagnostic_msgs/DiagnosticArray | Diagnostics |

### 推荐 QoS

| 数据类型 | Reliability | Depth |
|---|---|---:|
| 原始图像 | Best Effort | 2 |
| 带框图像 | Best Effort | 2 |
| 检测结果 | Best Effort | 5 |
| 跟踪结果 | Best Effort | 5 |
| 事件触发 | Reliable | 50 |
| 系统状态 | Reliable | 10 |

用于实时感知的数据优先保证时效性，事件消息优先保证交付。ROS 2 QoS 配置需要保持发布端与订阅端兼容。[docs.ros.org](https://docs.ros.org/en/humble/Concepts/Intermediate/About-Quality-of-Service-Settings.html?utm_source=chatgpt.com)

事件如果要求断线后不丢失，还需要额外实现持久化和确认机制。

## 9.3 自定义事件消息

```text
# EventTrigger.msg

std_msgs/Header header

string event_id
string event_name

string camera_id
string rule_id

uint8 event_type
uint8 severity

uint64 trigger_timestamp_ns

string[] track_ids
string[] class_names

float32 confidence

string metadata_json
```

建议标准数据优先复用 ROS 2 现有消息，业务特有的事件再使用自定义消息。

---

# 十、运行及部署模式

建议支持三种模式。

## 模式一：Standalone

完全不依赖 ROS 2。

```bash
./univision_app \
    --config configs/platform/x86.yaml
```

支持：

- 相机采集。
- YOLO 推理。
- 目标跟踪。
- 事件判定。
- RTSP 推流。

## 模式二：ROS 2 独立节点

适合开发、调试和模块替换。

```bash
ros2 launch univision_bringup camera.launch.py

ros2 launch univision_bringup detection.launch.py

ros2 launch univision_bringup visualization.launch.py

ros2 launch univision_bringup stream.launch.py
```

## 模式三：ROS 2 Component

适合嵌入式设备部署。

```bash
ros2 launch univision_bringup pipeline.launch.py \
    platform:=jetson \
    use_intra_process:=true \
    enable_tracking:=true \
    enable_rtsp:=true
```

以上命令为规划中的目标使用方式。

### Docker 部署

建议默认两个容器。

```mermaid
flowchart LR
    A[Camera Device] --> B

    subgraph B[UniVision Container]
        C[Camera]
        D[Perception]
        E[Visualization]
        F[GStreamer]
        C --> D
        D --> E
        E --> F
    end

    F --> G[MediaMTX Container]
    G --> H[RTSP Client]
    G --> I[WebRTC Viewer]
    D --> J[External ROS 2]
```

MediaMTX 单独部署，重启流媒体服务不影响相机采集和感知运行。

---

# 十一、开源项目参考清单

| 模块 | 参考项目 | 使用方式 |
|---|---|---|
| 日志 | [spdlog](https://github.com/gabime/spdlog) | 直接依赖并封装 |
| YAML | [yaml-cpp](https://github.com/jbeder/yaml-cpp) | 直接依赖 |
| V4L2 | [ros2_v4l2_camera](https://gitlab.com/boldhearts/ros2_v4l2_camera) | 参考实现 |
| 相机格式 | [usb_cam](https://github.com/ros-drivers/usb_cam) | 参考实现 |
| OpenCV | [opencv](https://github.com/opencv/opencv) | 直接依赖 |
| YOLO | [ultralytics](https://github.com/ultralytics/ultralytics) | 模型训练与导出参考 |
| ONNX | [onnxruntime](https://github.com/microsoft/onnxruntime) | SDK 集成 |
| TensorRT | [NVIDIA/TensorRT](https://github.com/NVIDIA/TensorRT) | SDK 集成 |
| TensorRT YOLO | [YOLOv8-TensorRT-CPP](https://github.com/cyrusbehr/YOLOv8-TensorRT-CPP) | 参考实现 |
| RKNN | [rknn_model_zoo](https://github.com/airockchip/rknn_model_zoo) | 参考实现 |
| RKNN SDK | [rknn-toolkit2](https://github.com/airockchip/rknn-toolkit2) | SDK 集成 |
| 目标跟踪 | [ByteTrack](https://github.com/ifzhang/ByteTrack) | 算法参考 |
| ROS 消息 | [vision_msgs](https://github.com/ros-perception/vision_msgs) | 直接依赖 |
| 视频推流 | [GStreamer](https://gstreamer.freedesktop.org/) | SDK 集成 |
| RTSP 服务 | [MediaMTX](https://github.com/bluenviron/mediamtx) | 独立服务 |
| 测试 | [GoogleTest](https://github.com/google/googletest) | 直接依赖 |

开源前还需要分别审查第三方代码、模型权重和 SDK 的许可证及分发要求。

---

# 十二、版本开发路线

建议分阶段开发，每个阶段均具备独立运行和验收能力。

| 版本 | 开发内容 | 验收目标 |
|---|---|---|
| **v0.1.0** | Core | 日志、配置、队列、BufferPool、单元测试 |
| **v0.2.0** | Camera | V4L2 单路、多路采集及 ROS 2 发布 |
| **v0.3.0** | Image + Detection | OpenCV、YOLOv8、ONNX Runtime |
| **v0.4.0** | Visualization | 绘制检测框、发布带框 Topic |
| **v0.5.0** | Stream | GStreamer、RTSP、MediaMTX |
| **v0.6.0** | NVIDIA | TensorRT、CUDA、Jetson 适配 |
| **v0.7.0** | Rockchip | RKNN、RGA、RK3588 适配 |
| **v0.8.0** | Tracking | ByteTrack、多目标跟踪 |
| **v0.9.0** | Event | 事件规则组合及 Trigger 发布 |
| **v1.0.0** | 正式发布 | 多平台测试、Docker、文档及性能报告 |

---

# 十三、项目性能验收指标

建议将下面这些作为项目研发目标，实际结果通过测试报告给出。

| 指标 | 目标 |
|---|---|
| 单相机采集 | 1080P@30FPS |
| 多相机采集 | 4 路并发，硬件带宽满足时 |
| 相机稳定性 | 连续运行 24 小时 |
| 相机异常恢复 | 设备恢复可用后 3 秒内重新采集 |
| 图像队列 | 有界、无持续积压 |
| 推理性能 | 分平台测量 P50/P95/P99 |
| 端到端延迟 | 分平台测量 |
| RTSP 推流 | 720P/1080P 可配置 |
| RTSP 断线 | 自动重连 |
| 内存占用 | 无持续增长 |
| 事件触发 | 支持防重复、连续帧确认 |
| 可移植性 | 无 GPU/NPU SDK 时可编译 CPU 版本 |

---

# 十四、最终架构建议

我建议 UniVision 最终确定为 **10 个 C++ 核心模块，加一层 ROS 2 适配层**。

| 模块 | 职责 |
|---|---|
| `univision_core` | 基础组件、spdlog、内存管理、并发 |
| `univision_camera` | 相机驱动 |
| `univision_image` | 图像处理 |
| `univision_inference` | 硬件推理引擎 |
| `univision_detection` | YOLO 检测算法 |
| `univision_tracking` | 目标跟踪 |
| `univision_event` | 感知事件判定 |
| `univision_visualization` | 图像绘制 |
| `univision_stream` | 视频编码及推流 |
| `univision_pipeline` | 模块组装与业务编排 |

C++ 命名空间统一采用：

```cpp
namespace uniice::vision::core {}
namespace uniice::vision::camera {}
namespace uniice::vision::image {}
namespace uniice::vision::inference {}
namespace uniice::vision::detection {}
namespace uniice::vision::tracking {}
namespace uniice::vision::event {}
namespace uniice::vision::visualization {}
namespace uniice::vision::stream {}
namespace uniice::vision::pipeline {}
```

**整个项目最重要的设计目标是让相机、推理、算法、可视化、通信和硬件平台能够独立演进。**

最终用户既可以只使用 UniVision 的 V4L2 相机驱动，也可以单独使用推理引擎，或者一键启动完整的视觉感知系统。

这样既具备开源项目的复用价值，也能够充分体现 C++ 软件架构、嵌入式开发、AI 部署以及工程化交付能力。