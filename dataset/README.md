# 本地测试数据

本目录只跟踪当前说明。临时下载的图片、视频和测试数据留在本机，模型权重放在 [model](../model/README.md)。请按数据来源的许可使用素材。

在开发容器内运行 `bash scripts/prepare_cpu.sh`，脚本从 [Ultralytics Assets](https://github.com/ultralytics/assets/releases/download/v0.0.0/bus.jpg) 下载示例至 `dataset/images/bus.jpg`，校验 SHA-256 后供回放使用。

- [图片目录配置](../config/directory.yaml)只读取 images 当前层，按文件名升序处理，忽略子目录和符号链接。
- [视频配置](../config/video.yaml)默认读取 `dataset/vtest.avi`，可把路径改为自己的本地视频。准备脚本从仓库内的 OpenCV 示例目录复制视频，不覆盖已有文件。
- [单图配置](../config/replay.yaml)用于固定模型结果回归。
