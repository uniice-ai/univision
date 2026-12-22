# 第三方源码归档

在 Docker 开发容器中，从仓库根目录执行 `bash third_libs/fetch.sh`。仅需公共库时执行以下命令。

```sh
bash third_libs/fetch.sh fmt spdlog yaml-cpp googletest benchmark
cmake -S . -B build -G Ninja -DUNIVISION_SOURCE_DEPS=ON -DUNIVISION_BUILD_TESTS=ON
```

[公共及媒体清单](common.tsv)和[推理清单](inference.tsv)依次记录目录名、版本、SHA-256、上游地址和压缩包文件名。归档放在 `archives/`，去掉顶层目录后解压到同名库目录。脚本复查压缩包，保留已有解压目录，不验证本地编辑。全部恢复需要数 GB 空间。解压后的源码和许可文件随主仓提交。压缩包、厂商预编译组件、部分模型和测试素材仅在本地保留。运行脚本可补齐缺失文件。发布镜像不打包源码。

[MediaMTX 源码](mediamtx/)与其他依赖一起归档。可执行文件和运行配置见 [media_server](../media_server/README.md)。

CMake 开关覆盖 fmt、spdlog、yaml-cpp、GoogleTest 和 Benchmark。其他源码供核对和独立构建，默认链接容器中安装的 OpenCV、GStreamer 和所选 SDK。ROS 2 直接使用系统和容器安装的 Humble，不维护上游 ROS 源码。源码快照不含 Git 子模块及系统传递依赖。

TensorRT OSS v10.16 公开头对应 10.16.0.72，实测 SDK 为 10.16.1.11，禁止混用。CUDA、TensorRT 核心、RKNN、RGA 的厂商二进制组件需按相应协议获取。RKNN 2.3.2 的 rknpu2 示例附带的 aarch64 MPP 目录内 librockchip_mpp.so 和 .so.1 链接异常，不作为链接输入。各源码许可见对应目录的上游声明。权重另见[模型说明](../model/README.md)。
