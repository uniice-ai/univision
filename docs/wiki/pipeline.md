# 感知流水线

按需接入单个模块时可查[链接目标和外部轨迹约定](../design/DES-0017.md)。
每路相机独占一个采集线程、推理会话和跟踪状态。独立运行时以 `channels` 数组配置多路输入，示例见 [camera.yaml](../../config/camera.yaml) 与 [replay.yaml](../../config/replay.yaml)。

1. V4L2 单平面 MMAP 采集后复制到主机池，再归还驱动。每次重连递增 session。队列最多保留两帧，满时淘汰旧帧。文件回放按声明帧率合成时间戳并尽快处理，不做实时限速。
2. Detector 接收单帧，先按比例缩放和补边，再将 RGB NCHW 交给指定后端。输出为 FP32 单头 `[1,4+C,N]`。按类别抑制重叠框后映回原图左上角坐标系，单位为像素。
3. Engine 按相机、会话、序号、纳秒时间戳和时钟域检查时序。简化 ByteTrack 以高低分两轮匹配，采用中心点卡尔曼预测，宽高来自最近观测。失踪目标保留状态，最多保存 64 个轨迹点。重连清空轨迹和事件历史。
4. 规则先筛选类别、置信度和来源，再计算区域、数量、越线或生命周期条件。组合支持 AND、OR。连续确认按帧计，滞留和冷却按毫秒计。跳帧清除连续确认进度。独立进程写事件日志，ROS 2 另发 EventTrigger。
5. 仅对要求快照或推流的帧生成独立 BGR 画布。同步模式持有原帧直至返回，ROS 2 模式按帧键精确配对，缓存上限为每侧 8 项，匹配期限 500 毫秒。推流队列最多 3 帧，连接故障采用 1 至 30 秒退避。

## 选择输入源

每路使用一种输入配置。路径相对于容器内程序的工作目录。以下三项可直接替换通道中的 source 行，完整样例包含模型与阈值设置。

| 输入 | 通道字段 | 完整示例 |
| --- | --- | --- |
| 实时相机 | `source: {type: device, path: /dev/video0}` | [camera.yaml](../../config/camera.yaml) |
| 图片目录 | `source: {type: directory, path: dataset/images}` | [directory.yaml](../../config/directory.yaml) |
| 本地视频 | `source: {type: video, path: dataset/vtest.avi}` | [video.yaml](../../config/video.yaml) |

- 图片目录只处理当前层的普通文件，按文件名字节顺序升序处理，10.png 排在 2.png 前。忽略子目录、符号链接和非图片。通过 OpenCV 判断无扩展名图片，记录常见图片格式的损坏文件数 skipped_images。空目录或全部不可解码时启动失败。
- 支持常见 AVI、MP4、MOV、MKV、WebM 和 MJPEG 文件，具体解码能力取决于容器内的 FFmpeg。独立模式不主动限速，虚拟时间按 fps 计算；未设置时优先取视频声明的帧率，图片默认每秒 30 帧。视频或目录读完一次即结束该通道。snapshot 只导出首张带框图，所有有效输入帧都会进入感知流程。
- 单图可用 `source: {type: image, path: dataset/images/bus.jpg}`。旧版 file、device 字段仍有效，不能与 source 混用。实时设备必须由 Docker 映射，读取目录和视频无需设备权限。

## 通道配置

| 字段 | 语义 |
| --- | --- |
| id | 相机数字 ID，同一进程不可重复 |
| source | type 与 path 指定输入；设备支持 yuyv 或 mjpeg |
| width、height、fps | 默认 640、480、30。相机按声明采集，视频推流按声明尺寸缩放 |
| backend、model | onnx、tensorrt 或 rknn，文件路径相对运行目录 |
| score_threshold、iou_threshold | 最低检测分数及同类别 NMS 的 IoU 阈值，范围 [0,1]，缺省 0.25 和 0.45 |
| snapshot | 可选，只尝试写首张带框图片。失败时记录 snapshot failed 并继续感知，不重试。多通道使用不同输出文件 |
| rtsp、encoder | 可选，推送到独立服务。默认 x264enc，还支持 nvh264enc、nvv4l2h264enc、nvv4l2h265enc、mpph264enc 和 mpph265enc，取决于已安装插件 |
| rules | 内嵌规则。省略时无事件。区域使用原图坐标 |

以下配置放在单路的 rules 下。更多示例见[规则测试](../../test/analytics/analytics_test.cc)。

```yaml
regions:
  door: [[100, 80], [400, 80], [400, 450], [100, 450]]
events:
  - id: 2
    name: person_in_door
    trigger: {mode: rising_edge, consecutive_frames: 3, cooldown_ms: 5000}
    conditions:
      operator: AND
      rules:
        - {type: class_filter, classes: [0]}
        - {type: region_stay, region: door, duration_ms: 1000}
```

硬件 SDK 只在对应 CMake 选项开启时进入构建。Jetson 需使用目标 JetPack 的 TensorRT 10 和多媒体插件。RK3588 使用 UNIVISION_WITH_RKNN 和 UNIVISION_WITH_RGA，当前 RGA 为主机内存同步缩放，RKNN 需单头输出，未覆盖任意量化模型或 DMA-BUF 零拷贝。两类板卡均未验证。

### 每路可视化与延迟

通道内的 `visualization` 支持 `enabled` 和 `renderer: opencv`。在 `draw` 下分别设置 bounding_box、class_name、confidence、track_id、trajectory、roi、event、fps、latency。后两项默认关闭，使回放截图可复现。通过 `style.font_scale` 和 `style.line_width` 调整文字和线宽。

每 5 秒和退出时输出最近 512 个样本的 P50、P95、P99。延迟从本地收到帧开始，回放从解码完成开始，到处理和输出入队结束，不含网络传输。queue_evicted 记录队列淘汰，invalid_order 记录乱序。

### 轨迹保留

每路独立设置 `max_missing`，默认允许漏检 30 帧，设为 0 表示首次漏检立即移除。按帧序号差计算，队列淘汰的帧也计入。轨迹标识由相机、会话和 ID 共同确定。例见[双路隔离测试](../../test/analytics/analytics_test.cc)。上限为 2 时，第 1 帧建轨，第 4 帧重新观测可保留原 ID。若第 4 帧仍未观测到目标，则输出一次移除记录。

### 独立推流配置

旧版 `rtsp` 和 `encoder` 字段继续采用通道尺寸与帧率。需要单独控制编码时，在通道下改用 `stream` 映射。双路输出使用 `streams` 列表。三种写法互斥。以下配置放在同一相机条目内，仅在明确需要对外发布画面时启用。

```yaml
streams:
  - source: raw
    encoder: {backend: auto, codec: h264, width: 640, height: 360, fps: 15}
    rtsp: {url: "rtsp://media:8554/front/raw"}
  - enabled: true
    source: annotated
    encoder:
      backend: x264enc
      codec: h264
      width: 1280
      height: 720
      fps: 25
      bitrate_kbps: 2500
      gop: 25
    rtsp:
      enabled: true
      url: rtsp://media:8554/front/annotated
      transport: tcp
      reconnect: true
      reconnect_interval_ms: 3000
    queue: {capacity: 3, overflow_policy: drop_oldest}
```

1. 未配置输出时不创建编码会话。raw 为参与当前处理的未标注图像，仍受感知处理速度限制。annotated 与快照共用绘制结果。单通道中每种来源最多配置一路，地址不能重复。
2. 新配置默认使用 1280×720、25 FPS，帧率是发送上限，不会补帧。宽高必须是正偶数。auto 选择 x264enc。RTX 可指定 h264_nvenc 或 hevc_nvenc，后者对应 h265。显式指定编码器时不自动切换后端。
3. 码率单位为 kbit/s。gop 为帧数，0 表示按帧率取一秒。软件 x264 和 RTX NVENC 使用上述参数。Jetson 和 RK 的目标码率转为 bit/s，GOP 映射到 I 帧间隔。板端需核对插件属性和实际输出。
4. 传输可选 tcp、udp。队列容量 1 至 64，满时淘汰最旧项。重连间隔为 0 时采用 1 至 30 秒指数退避，正数为固定毫秒数。关闭重连后，网络故障将终止该输出并释放队列，其他输出继续处理。

### 事件输出字段

在单条事件的 id、name 同级可选填 `event_type` 和 `severity`，两者均接受 0 到 255 的整数，缺省为 0，表示未指定。具体编号由业务方约定。仅对关联轨迹的事件保存最近一次有效检测的类别和置信度。纯计数事件不虚构轨迹或类别。

在 rules 下声明 `classes: {person: 0}` 后，类别 0 的事件携带 person。没有映射时使用十进制类别编号，同一编号配置多个名称时使用第一个名称。C++ Event 增加字段后须重新编译依赖它的库和调用方。ROS 2 消息定义保持不变。

## 曝光与增益

在 [camera.yaml](../../config/camera.yaml) 的设备通道中，控制参数与 fps 同级。以下值仅说明单位，实际范围和步长取决于相机。

```yaml
channels:
  - id: 0
    source: {type: device, path: /dev/video0}
    exposure_100us: 50
    gain: 0
    backend: onnx
    model: model/yolov8n.onnx
```

50 表示手动曝光 5 毫秒。gain 使用驱动单位，0 会写入设备。未设置的控制项保持设备状态。参数在打开和重连时应用，关闭时不主动还原。请勿在图片或视频输入中指定这两个字段。

## 事件规则配置检查

事件配置根节点仅接受 sources、classes、regions 和 events。单条事件可以使用 id、name、enabled、source、event_type、severity、conditions 和 trigger。条件组合由 operator 与 rules 组成。

| 条件类型 | 除 type 外可用字段 |
| --- | --- |
| class_filter | classes |
| confidence | minimum |
| object_count | minimum，另可选 region，省略时统计全图 |
| region_enter、region_exit | region |
| region_stay | region、duration_ms |
| line_crossing | line、direction |
| object_appear、object_lost、object_disappear | 无 |

trigger 只支持 mode、consecutive_frames、cooldown_ms。默认使用 rising_edge，确认帧数为 1，冷却为 0 毫秒。越线和消失为瞬时事件，确认帧数必须为 1。连续确认设为 3 时，持续满足四帧只在第三帧触发。冷却期间被抑制的上升沿不会在冷却结束后补发。

升级时请检查字段拼写，删除重复键，并把自定义备注改为 YAML 注释。未知字段可能导致启动失败。禁用事件仍需唯一编号，内部触发和条件配置在启用时校验。
