# 微调 YOLOv8 并接入 UniVision

从仓库根目录执行。需要已有的 `univision:dev-cpu-amd64` 镜像。训练环境使用 [Ultralytics 8.3.228 源码](../third_libs/ultralytics)及其 [AGPL-3.0 许可](../third_libs/ultralytics/LICENSE)。上游代码和权重保留各自许可，分发前核对适用条款。只加载来源可信的 PT 文件。

## 准备容器和权重

```bash
docker build -f docker/Dockerfile.yolo -t univision:dev-yolo-cpu-amd64 .
docker run --rm --name univision_dev_cpu_amd64 -u "$(id -u):$(id -g)" \
  -v "$PWD:/workspace" univision:dev-yolo-cpu-amd64 bash univision_yolo/prepare.sh
docker run --rm -it --network none --name univision_test_cpu_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/workspace" univision:dev-yolo-cpu-amd64 bash
```

准备脚本下载并校验 `model/yolov8n.pt`。已有文件校验失败时停止。以下 Python 和测试命令在容器的 /workspace 中执行。RTX 可尝试构建时加 `--build-arg TORCH_VARIANT=cu128` 并改用独立的 RTX 标签和容器名，运行时加 `--gpus all`，PT 训练和预测指定 `--device 0`。当前 ONNX Runtime 包使用 CPU。

## 数据与训练

把数据放在 `dataset/parts/` 下。图片存入 `images/train/`、`images/val/`，对应标注存入 `labels/train/`、`labels/val/`。例如 `images/train/a.jpg` 对应 `labels/train/a.txt`。一个框一行，依次为从 0 开始的类别 ID 和按原图宽高归一化的中心 x、中心 y、宽、高，例如 `0 0.5 0.5 0.3 0.2`。背景图用空标签文件，每组至少一个有效框。允许框架在标签目录旁写入缓存。

在 `dataset/parts/data.yaml` 中填写以下内容。path 相对 YAML 文件解析。

```yaml
path: .
train: images/train
val: images/val
names: [bolt, nut]
```

```bash
python3 -m univision_yolo.train --data dataset/parts/data.yaml --name parts01 \
  --epochs 50 --batch 8 --imgsz 640 --device cpu --workers 0 --seed 0
run=model/my_train/parts01
python3 -m univision_yolo.export --weights "$run/weights/best.pt" --name parts01-export
python3 -m univision_yolo.predict --weights model/my_train/parts01-export/model.onnx \
  --source dataset/parts/images/val --name parts01-val --conf 0.25 --iou 0.45
```

每个命令使用独立名称，目录已存在时拒绝覆盖。训练目录含 data.yaml、args.yaml、results.csv、weights/best.pt 和 weights/last.pt。可用 `--weights` 指定其他本地检测 PT 权重。预测可直接加载 best.pt，支持单图、视频和非递归目录。静态 ONNX 预测的 `--imgsz` 应与导出一致，默认 640。预测目录内的 predictions.jsonl 每帧一行，含原图像素坐标 xyxy、类别及置信度。visualizations 保存标注图片或无音轨 MP4。

## C++ 接入与复验

复制 [目录回放配置](../config/directory.yaml)，把 source.path 改为 dataset/parts/images/val，model 改为 model/my_train/parts01-export/model.onnx。按同目录 classes.txt 更新事件类别和名称，第 1 行对应 ID 0。按[部署说明](../docs/wiki/deployment.md)挂载模型和数据。检查 processed、dropped 和实际检测框。

```bash
python3 -m unittest discover -s test/yolo -v
bash test/yolo/smoke.sh
```

冒烟测试生成 6 张合成图片，完成一轮训练、导出和两种格式预测。最后一行是实验名，C++ 回放时使用 dataset/实验名/images/val 和 model/my_train/实验名-export/model.onnx。数据和实验结果留在本地，不随 Git 提交。
