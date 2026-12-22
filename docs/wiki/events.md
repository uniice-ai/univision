# 将事件写入本地文件

独立程序默认保留事件摘要日志。在 [replay.yaml](../../config/replay.yaml) 中取消 event_output 的注释即可开启本地事件文件。要单独关闭事件 INFO 日志，可按下例修改配置，保留原有 channels。

```yaml
logging:
  level: info
  modules:
    event: warn
    pipeline: info
    stream: warn

event_output:
  path: /events/trigger.jsonl
  capacity: 128
```

- event_output 与 channels 同级，path 必填，必须以 .jsonl 结尾。相对路径从进程工作目录解析。capacity 可省略，范围为 1 至 65536。
- 预先创建可读写的父目录。生产容器默认 UID 10001，运行时将持久目录挂载到 /events，例如在 [Docker 命令](deployment.md)中加入 `-v "$PWD/events:/events:rw"`。仅在首次触发时打开文件，没有触发时不会创建空文件。
- 按行读取 UTF-8 JSON。camera_id、session_id、sequence、timestamp_ns、clock_domain 标识输入帧。rule_id、name、event_type、severity 表示规则及等级。track_id、class_id、class_name、confidence 表示目标。纯计数事件使用 track_id 0 和 class_id −1。不同进程启动后的会话号可能复用，跨运行去重须另存运行标识。
- 文件持续追加。业务数据与滚动日志分开管理，日志仍最多 20 个文件、每个 10 MiB。按数据保留策略定期归档事件文件，建议停机后归档。避免多个独立进程写同一路径。

## 失败时怎样处理

发现队列满载告警时检查存储延迟和可用空间。满载会阻塞事件生产者，可能增加相机帧淘汰。最终写入失败时进程返回非零，检查 event 模块日志中的 pending 和 uncertain，核对目标文件权限、空间、锁及最后一行。遇到残缺行先备份，再人工核实最后一个事件。修复后重启程序。

正常停机会排空队列。异常退出可能丢失内存中的事件，当前没有跨进程补发和端到端去重。对外部订阅者的通知见 [ROS 2 事件说明](../../ros2/README.md)。

## 只在指定区域人数达标时告警

在开发容器的仓库根目录运行 `deploy/univision/bin/univision config/region-count.yaml`。需要已构建的 ONNX 后端、model/yolov8n.onnx、dataset/images/bus.jpg 和可写的 build 目录。每次运行向 build/region-count.jsonl 追加一条 left_crowd 事件。样图左侧有两名高分行人，右侧只有一名，两区阈值都是 2。

```yaml
- {type: object_count, region: left, minimum: 2}
```

region 引用 rules.regions 中按原图像素定义的多边形。轨迹末点在边界上算入区域，只有框与区域相交不一定算入。重叠区域独立计数，同一人可能同时计入两区。若只想在同一区域连续三帧达标时触发，可在事件的 conditions 同级增加 `trigger: {consecutive_frames: 3}`，并使用连续视频输入。详见[完整配置](../../config/region-count.yaml)。
