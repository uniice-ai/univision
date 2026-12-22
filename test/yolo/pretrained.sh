#!/usr/bin/env bash
# 在断网训练镜像中复验本地权重的导出和推理。每次使用全新实验名。
set -euo pipefail
model=${1:-yolov8n}
case "$model" in
    yolov8n|yolov8s) ;;
    *) echo "Usage: bash test/yolo/pretrained.sh [yolov8n|yolov8s]" >&2; exit 2 ;;
esac
name="$model-$(date +%s)-$$"
run="model/my_train/$name"
python3 -m univision_yolo.export --weights "model/$model.pt" --name "$name"
for weights in "model/$model.pt" "$run/model.onnx"; do
    python3 -m univision_yolo.predict --weights "$weights" \
        --source dataset/images/bus.jpg --name "$name-${weights##*.}"
done
python3 test/yolo/compare.py "$run-pt" "$run-onnx"
echo "$run/model.onnx"
