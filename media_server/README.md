# MediaMTX 媒体服务

[mediamtx](mediamtx/) 保存 v1.21.3 上游完整源码、[默认配置](mediamtx/mediamtx.yml)和 [MIT 许可](mediamtx/LICENSE)。仓库只保存一份源码，原路径 third_libs/mediamtx 通过相对符号链接兼容。

## 运行

在仓库根目录使用 [Compose](../docker/compose.yaml) 启动独立服务。容器使用按摘要固定的上游镜像，启动时只读挂载本目录中的配置文件。修改配置后需要重启服务。

```bash
docker compose -f docker/compose.yaml --profile stream up -d media
docker compose -f docker/compose.yaml --profile stream logs media
docker compose -f docker/compose.yaml --profile stream stop media
```

同一 Compose 网络内使用 `rtsp://media:8554/front/raw`。宿主机使用 `rtsp://127.0.0.1:8554/front/raw` 并选择 TCP。路径与[推流配置](../docs/wiki/pipeline.md)保持一致。默认配置允许匿名发布和读取，端口仅映射到宿主机回环地址。对外部署前应配置认证并限制网络访问范围。

## 恢复与验证

在开发容器内运行 `bash third_libs/fetch.sh mediamtx`。脚本按[依赖清单](../third_libs/common.tsv)校验归档，向 media_server/mediamtx 解压缺失文件，保留已有文件。压缩包缓存在 third_libs/archives 下。

[双路回归](../test/pipeline/rtsp_restart.sh)和 [ROS 2 推流测试](../test/ros2/stream.sh)使用独立测试容器并读取同一配置。前者会重启自己的 MediaMTX 容器，详见[验证记录](../docs/validation.md)。
