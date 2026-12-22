# V4L2 采集稳定性验证

适用 Linux 单平面 V4L2。工具只持有当前回调的只读帧，累计定长统计，不解码或保存画面。每 60 秒和结束时各输出一次。默认 CTest 不访问摄像头。

## 单路

先确认设备授权、可用格式和占用时段。按 [CPU 构建步骤](../../README.md)开启 `UNIVISION_BUILD_TESTS`。以下是 1080p MJPEG 30 FPS 的 24 小时验收示例，需设备实际支持。仅映射已确认的设备，测试容器断网。先在仓库根创建日志目录，使用独立文件保留每轮统计。

```bash
mkdir -p build
docker run --rm --network none --name univision_test_cpu_amd64 \
  --device /dev/video0 --group-add "$(stat -c %g /dev/video0)" \
  -u "$(id -u):$(id -g)" -v "$PWD:/workspace:ro" \
  univision:dev-cpu-amd64 deploy/univision/test/camera_soak \
  /dev/video0 1920 1080 30 mjpeg 86400 >"build/soak-$(date +%s).txt"
```

参数依次为设备、宽、高、FPS、像素格式和秒数。格式可取 yuyv 或 mjpeg。工具要求驱动协商值与指定值一致。不要在正在运行的测试中重建同一目录内的产物。

## 判读

- fps 以首末回调的单调时钟间隔和帧数计算。payload_mbps 为有效载荷平均吞吐，不含总线开销。rss_kib 取自进程自身的 VmRSS。比较预热后的时间序列，并核对停止后设备能否重新打开。
- missing 仅统计同一会话内的 V4L2 序号缺口，支持 32 位序号回绕。invalid 包括重复、倒序、尺寸或格式错误。reconnects 统计观察到的会话切换。
- max_gap_s 为最大帧间隔，silence_s 为距离最后一帧的秒数。拔插测试还需独立记录设备恢复可用时刻与第一帧到达时刻，不能将包含离线时间的帧间隔当作恢复耗时。
- 无帧、无效输入、提前退出、最终状态异常、结束时超过 3 秒无帧或关闭失败会返回非零。正常退出只证明采样完成。还需对照[验收矩阵](../req/REQ-0001.md)核对持续时间、实际帧率、缺帧、内存趋势和恢复时间。

## 四路

在同一测试容器中显式映射四台独立相机，分别以其设备路径并行启动四个采样进程。记录每路配置、USB 控制器、帧数与吞吐。不要将同一物理设备暴露的多个节点计为多台相机。模拟源测试只覆盖逻辑隔离与重连，不代表总线带宽。
