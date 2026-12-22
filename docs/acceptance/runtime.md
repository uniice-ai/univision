# A4、A5、A10 运行测试

以下为后续复验方案。按[部署指南](../wiki/deployment.md)和 [Humble 接入](../../ros2/README.md)准备隔离测试环境。单次只启动一种模式，使用同一路已授权输入。每次运行新建目录，保存镜像 ID、架构、输入格式、模型与配置摘要、版本、起止 UTC 时间和异常时间线。禁止将凭据和原始画面写入报告。

## A4 · 跨主机带框图像

1. 两台主机同步系统时钟，记录测试前后同步误差。关闭模拟时间，使用相同 ROS_DOMAIN_ID，在隔离网络验证 DDS 发现。发送端启用精确匹配，接收端 Humble 容器内执行下列命令。目录须可写。
2. 对比同机与跨机两份 CSV。按时间窗口统计行数、delay_ms 的 P50/P95/P99 和 image_bytes 总和乘 8 除以窗口秒数。该值只含图像负载。延迟起点是采集端收到图像，终点是订阅回调，不含曝光。无帧、空图、时间倒退到发送之前时脚本失败。时钟误差足以影响判定时结果无效。
3. 对照发送端诊断的发布计数与接收数，结合带宽预算和场景时延上限判定。另用同机 sync.py 复核缓存淘汰与帧匹配，跨机时延无法证明帧匹配正确。

```bash
source /opt/ros/humble/setup.bash
source deploy/univision/ros2/setup.bash
mkdir -p build/acceptance/A4
python3 scripts/acceptance/latency.py /univision/front/image_annotated 60 build/acceptance/A4/remote.csv
python3 test/ros2/sync.py
```

## A5 · 重复重连

在宿主机仓库根用 Bash 编排隔离 Docker 测试。以下示例每轮复用同一对测试容器验证两种分辨率，各轮退出后释放。硬件编码按[码率复验](../design/DES-0030.md)指定。每一轮验证重连后解码、亮度、序号、GOP 和 PTS。任何非零退出、缺轮次或 GLib 严重错误均失败。重复重启覆盖会话恢复，同一发布进程持续运行另按 A10 观察。

```bash
set -e
out=$(mktemp -d build/A5-XXXXXXXX)
for round in {1..20}; do
  bash test/pipeline/rtsp_restart.sh >"$out/$round.log" 2>&1
done
```

## A10 · 三种部署方式的压力与长稳

| 测试项 | 目标容器内启动命令 | 功能证据 |
| --- | --- | --- |
| 独立程序 | deploy/univision/bin/univision config/camera.yaml | 采集、处理、丢弃和退出统计 |
| Humble 独立进程 | ros2 launch univision_ros pipeline.launch.py model:="$PWD/model/yolov8n.onnx" mode:=process | 各节点诊断、图像订阅与事件 |
| Humble 组件 | 同上，改用 mode:=component | 组件容器、话题和事件与独立进程对照 |

先在开发容器中按对应平台设置动态库路径，ROS 模式另加载上述两个 setup.bash。三种模式分次使用同一相机和相同参数。每组先以设备支持的帧率采集，再单独增加慢订阅者或提高输入速率至设备上限，恢复基线后核对队列释放。长稳组固定负载。宿主机另开终端对正在运行的测试容器执行以下命令，按实际模式替换容器名、秒数和输出目录。

```bash
bash scripts/acceptance/resources.sh univision_test_cpu_amd64 86400 build/acceptance/A10/standalone
```

脚本每约 10 秒保存 Docker CPU、内存、网络和进程统计，发现容器退出、重启或 OOM 时失败。同步归档应用每秒诊断，ROS 可在另一接收容器运行 A4 脚本。监测完成后正常停止程序，确认设备可重新打开。剔除预热窗口，按小时比较内存低点、队列峰值、丢帧、实际 FPS 和延迟分位数。持续增长且卸载负载后不回落、无新帧、队列越界、资源未释放或超出预先约定的业务预算均须调查。采样脚本正常退出只说明采样结束。
