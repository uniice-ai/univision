# 按测试项归档

[原始验收矩阵](../req/REQ-0001.md) · [实测记录](../validation.md) · [交付口径](../req/REQ-0031.md)

单路采集跑通即可。压力、稳定性、实景和特殊硬件项目交付可执行方案与脚本即可完成本期工作。下表分开列示已有结果与后续可选复验。设备能力、稳定性和业务指标以对应环境实测为准。

| 项目 | 已有验证 | 复验入口 |
| --- | --- | --- |
| A1 基础组件 | 最小构建 14 项通过 | [构建与 CTest](../../README.md) |
| A2 相机 | 单路 V4L2 CPU、RTX 及 720p 短测 | [1080p、多路、24 小时、拔插和标定](camera.md) |
| A3 检测 | YOLOv8n 跨后端逐框对照 | [真实录像和人工标注](scenes.md) |
| A4 可视化 | 精确帧匹配、过期和慢订阅者 | [跨主机图像延迟与负载](runtime.md#a4--跨主机带框图像) |
| A5 推流 | 六组 TCP 重连、码率与解码 | [重复重连](runtime.md#a5--重复重连) |
| A6 NVIDIA | RTX 推理、预处理与编码 | [RTX 与 Jetson](platforms.md) |
| A7 Rockchip | RKNN、RGA 和 MPP 静态接入 | [板端转换、回放和编码](platforms.md) |
| A8 跟踪 | 交叉、遮挡与会话隔离 | [真实目标轨迹](scenes.md) |
| A9 事件 | 规则、去重和区域统计 | [现场正例、负例与再次触发](scenes.md) |
| A10 部署 | 独立程序、Humble 进程和组件短测 | [压力与资源趋势](runtime.md) · [发布检查](../releases/checklist.md) |

后续每次复验按测试项、平台和批次保留证据。记录命令、镜像摘要、提交号、输入规格及摘要、预期、实测、偏差和结论。脚本产生的本地报告保留原始路径，归档摘要链接到相应批次。涉及真实业务的原片和标注仅在授权环境保管。

## 测试者首次执行

1. 从仓库根按 [CPU 快速开始](../../README.md#运行第一张图片)准备开发镜像、模型和数据。先跑不依赖设备的 CTest，确认 build/annotated.jpg 存在。需要外部媒体服务的用例可能跳过，单独运行 A5 脚本。若出现动态库或模型加载错误，检查当前构建平台、容器内路径和 SDK 版本。
2. 相机按 [A2](camera.md)先枚举再任选设备支持的模式短测。当前交付只要求一路出帧。遇到权限问题检查授权设备映射与设备组，不使用特权容器。
3. NVIDIA 及板端按 [A6/A7](platforms.md)准备匹配工具链。避免不同平台在同一目录同时编译。Humble 按[三个包的安装步骤](../../ros2/README.md)准备环境，在容器根工作区执行下列离线检查。

```bash
source /opt/ros/humble/setup.bash
source deploy/univision/ros2/setup.bash
export LD_LIBRARY_PATH="$PWD/build/sdk/onnxruntime-linux-x64-1.20.1/lib:$LD_LIBRARY_PATH"
python3 test/ros2/bringup.py
python3 test/ros2/launch_replay.py
python3 test/ros2/sync.py
python3 test/ros2/replay.py
```

每条命令应以 OK 结束。发现超时时检查 ROS_DOMAIN_ID、命名空间和是否加载了本构建的工作区。若只有视频回放失败，确认 dataset/vtest.avi、model/yolov8n.onnx 可读，且构建开启 ONNX。最后按[发布核对](../releases/v1.0.0.md)执行运行镜像验证。未配置的设备项注明未执行及原因。
