# 相机验收记录与复测步骤

对应 [A2 验收矩阵](../req/REQ-0001.md)、[UV-006 至 UV-010](../../TODO.md) 和 [UV-079 统计](../design/DES-0020.md)。以下为历史证据与后续台架操作说明。本次归档未接入新设备或执行采集。

## 证据边界

| 项目 | 已有证据 | 结论 |
| --- | --- | --- |
| 单路 V4L2 | /dev/video0，640×480 YUYV，申请 30 FPS，约 10 秒 CPU 处理 273 帧、RTX 270 帧，应用队列无淘汰 | 两条处理链短测可用，含启动耗时 |
| 720p MJPEG | 申请 30 FPS，10 秒采集 282 帧，首末帧间 29.84 FPS，序号缺口 1。另一次 RTX TensorRT 处理 268 帧，窗口 29.87 FPS，接收至本地处理完成 P95 13.841 ms | 非零缺口原因未定，延迟不含曝光和驱动接收前时间 |
| 1080p、四路 | 当前设备枚举最高 1280×720，MJPG 支持 30 FPS，YUYV 支持 10 FPS。已有四路模拟及离线回放 | 缺支持目标模式的相机和物理多路证据 |
| 24 小时、拔插 | 模拟断流测试验证重试、首帧恢复及会话隔离 | 缺实机长稳、恢复可用后 3 秒内有效帧的时间线 |
| 标定 | Humble 模拟源验证标定尺寸一致时转发内参，失配时清空，三个 Header 一致 | 已覆盖消息契约，未测真实镜头内参精度 |

原始记录见[验证汇总](../validation.md)中 A2、UV-073、UV-079 和相机节点测试。历史短测无图像留存。不同采集批次的帧数与丢帧计数不可合并。

## 复测条件

在仓库根使用 Linux amd64 和 `univision:dev-cpu-amd64`，工作区挂载为只读。只在允许占用的测试设备上运行，记录镜头编号、设备节点、USB 控制器、总线速率及所测版本。每次只启动一组测试，避免容器重名和设备争用。下列路径均为示例，实际使用前逐个核对。脚本只统计帧，不保存画面。

### 1. 无设备与单路基线

```bash
bash test/camera/soak.sh --check
bash test/camera/soak.sh --list /dev/video0
bash test/camera/soak.sh /dev/video0 1280 720 30 mjpeg 10
```

第一步应完成相机单测并拒绝 /dev/null。以枚举和实际协商确认格式、尺寸和帧率，第二步无匹配模式则改用有能力的设备。短测要求收到有效帧、退出码 0、关闭后能再次采集。记录 fps、missing、invalid、invalid_frames、invalid_sequence、pool_exhausted、disconnects、max_gap_s，异常逐项追查。字段解释见[采集手册](../wiki/camera-soak.md)。

### 2. 单路 1080p 与四路并发

```bash
for d in /dev/video0 /dev/video2 /dev/video4 /dev/video6; do
  bash test/camera/soak.sh --list "$d" || break
done
bash test/camera/soak.sh /dev/video0 1920 1080 30 mjpeg 60
bash scripts/acceptance/camera.sh 1920 1080 30 mjpeg 60 \
  /dev/video0 /dev/video2 /dev/video4 /dev/video6
```

确认四个节点均来自独立物理设备并且带宽允许后再运行末条命令。[并行脚本](../../scripts/acceptance/camera.sh)支持 2 至 4 路，同一容器中每路独立进程，任一路失败则整组失败。要求每路完成指定时长，核对实测帧率与 30 FPS 目标、序号缺口、载荷带宽和静默间隔。采样工具不判断画面身份，另用不同标识板依次遮挡各镜头，在对应 ROS 命名空间核对原图及 internal/frames 的 camera_id；错路、重复映射或其他相机随之中断均判失败。未做身份核对只记录并发采集结果。

### 3. 24 小时连续采集

```bash
bash test/camera/soak.sh /dev/video0 1920 1080 30 mjpeg 86400
bash test/camera/soak.sh /dev/video0 1920 1080 30 mjpeg 10
```

保留每分钟统计和最终一行。检查 elapsed_s 至少 86400、运行无异常退出、无失联、实际帧率和缺帧趋势、预热后 rss_kib 是否持续增长，第二条命令复核设备释放。提前停止、关闭失败、终止前长时间无帧或复开失败均不能通过。记录缺帧及异常内存增长的原因；脚本退出 0 不等于性能达标。

### 4. 物理拔插恢复

```bash
bash test/camera/soak.sh /dev/video0 1280 720 30 mjpeg 180
```

1. 另行安排可拔插台架，在同一单调时钟下记录驱动设备恢复可用和第一帧交付时刻。先等首个分钟报告确认持续出帧，再断开目标设备，待进入恢复状态后接回原端口。不要重启采样程序。
2. 核对设备节点和容器映射是否仍指向同一设备，disconnects 与 reconnects 应增加，恢复后帧数应持续增长。地址变化导致映射失效要保留失败记录。
3. 验收差值为首个有效帧交付时刻减去驱动恢复可用时刻，须不超过 3 秒。last_recovery_ms 从检测到断流开始计时，包含离线等待；分钟摘要不能定位恢复可用瞬间。没有独立时间线时只判定是否恢复，不签署 3 秒指标。跨会话串帧、无恢复或实测超时为失败。

### 5. ROS 2 标定

按 [Humble 构建说明](../../ros2/README.md)生成 build/ros2 下的包，在已配置的 ROS 测试容器执行。

```bash
source /opt/ros/humble/setup.bash
source build/ros2/install/setup.bash
ctest --test-dir build/ros2/build/univision_ros -R '^camera_node_test$' \
  --no-tests=error --output-on-failure
```

[模拟测试](../../test/ros2/camera_node_test.cc)应覆盖标定匹配、失配及消息头。实机复核时仅显式映射授权设备和只读标定文件。在同一断网测试容器两个终端分别运行发布与订阅命令，完成后 SIGINT 停止节点。

```bash
ros2 run univision_ros camera_node --ros-args -p device:=/dev/video0 \
  -p width:=1280 -p height:=720 -p format:=mjpeg -p fps:=30 \
  -p frame_id:=front_optical -p camera_info_url:=file:///calibration/front.yaml
ros2 topic echo /camera_info sensor_msgs/msg/CameraInfo --qos-reliability best_effort --once
```

对照镜头、标定文件、尺寸和 K、D、R、P，再用不同尺寸的标定复测，后者 K[0] 应为 0。错配仍发布有效内参、原图与标定头部不一致均失败。光学校准精度需另附标定板尺寸、拍摄条件、重投影误差和项目允许范围。

## 归档

单路脚本在 build 下生成 soak-模式.随机后缀.txt；并行结果在 build/acceptance/camera.随机后缀/ 下按节点分文件，含镜像 ID 和构建日志。保留失败与首次异常，按测试日期、版本、设备别名分类归档命令、退出码、摘要、标定校验值及拔插时间线。将脱敏结论和证据索引追加至[验证汇总](../validation.md)，明确通过、失败、未测或条件不足。公开仓库不提交原始图像、设备序列号和未脱敏日志。
