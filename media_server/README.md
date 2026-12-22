# MediaMTX 媒体服务

[mediamtx](mediamtx) 是 Linux amd64 可执行文件，来自 [Compose](../docker/compose.yaml) 中按摘要锁定的官方镜像，版本 v1.21.3。[运行配置](mediamtx.yml) 初始值与上游一致，可独立修改。随附 [MIT 许可](LICENSE)。完整源码保存在 [third_libs/mediamtx](../third_libs/mediamtx/)。

二进制 SHA-256 为 `bfa372a169751bbf6da2ebddcbcd2f7d3ab3dca3cc553022162eda36fe03e73d`。不能直接在 ARM64 上运行。

## 运行

在仓库根目录使用 [Compose](../docker/compose.yaml) 启动独立服务。容器使用按摘要固定的上游镜像，启动时只读挂载本目录中的可执行文件和配置文件。修改配置后需要重启服务。

```bash
docker compose -f docker/compose.yaml --profile stream up -d media
docker compose -f docker/compose.yaml --profile stream logs media
docker compose -f docker/compose.yaml --profile stream stop media
```

同一 Compose 网络内使用 `rtsp://media:8554/front/raw`。宿主机使用 `rtsp://127.0.0.1:8554/front/raw` 并选择 TCP。路径与[推流配置](../docs/wiki/pipeline.md)保持一致。默认配置允许匿名发布和读取，端口仅映射到宿主机回环地址。对外部署前应配置认证并限制网络访问范围。

## 恢复与验证

在开发容器内运行 `bash third_libs/fetch.sh mediamtx`。脚本按[依赖清单](../third_libs/common.tsv)校验归档，向 third_libs/mediamtx 解压缺失源码文件，保留已有文件。此操作不会修改运行目录。压缩包缓存在 third_libs/archives 下。

[双路回归](../test/pipeline/rtsp_restart.sh)和 [ROS 2 推流测试](../test/ros2/stream.sh)使用独立测试容器并读取同一配置。前者会重启自己的 MediaMTX 容器，详见[验证记录](../docs/validation.md)。
