# YOLOv8n 目标检测模型

在挂载仓库的开发容器中，从仓库根目录执行以下命令。需要 curl 和 sha256sum。

```sh
sh model/download.sh
```

脚本下载固定版本的预训练 ONNX 文件，校验成功后写入 `model/yolov8n.onnx`。文件已存在时只校验。校验失败会返回非零状态并保留原文件，请先核对本地文件来源和用途。无需训练或加载 Python 权重。

| 项目 | 值 |
| --- | --- |
| 来源 | Hugging Face 第三方镜像 [webml/yolov8n](https://huggingface.co/webml/yolov8n/blob/85bc8d7ab30d4065a41909d756c42819b67b4388/onnx/yolov8n.onnx) |
| 文件长度 | 12,823,574 字节 |
| SHA-256 | `190ba5f1e61411a001683e349d6b2cdb0804c0dc67a5e34cd8ff6fd00ee54b4d` |
| ONNX 元数据 | Ultralytics 8.2.66，COCO 80 类，opset 17 |
| 输入 | `images`，float32，固定形状 `[1,3,640,640]`，RGB 通道，像素归一化至 [0,1] |
| 输出 | `output0`，float32，固定形状 `[1,84,8400]`，前四个通道为框中心及宽高，其余为类别分数，需要后处理 |

文件内嵌许可为 [AGPL-3.0](https://www.gnu.org/licenses/agpl-3.0.html)，参见 [Ultralytics 许可说明](https://ultralytics.com/license) 和 [对应版本源代码](https://github.com/ultralytics/ultralytics/tree/v8.2.66)。模型单独获取，使用和分发前请核对适用的许可条款。摘要来自该镜像的 Git LFS 记录，校验范围仅为与固定版本的字节一致性。

[YOLO 工具](../univision_yolo/README.md)默认从 yolov8n.pt 微调。my_train/ 下按实验名保存自训权重、指标、预测和导出结果。上述文件均留在本地。
