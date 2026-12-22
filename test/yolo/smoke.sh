#!/usr/bin/env bash
set -euo pipefail
if [[ $# -gt 1 || ! ${1-cpu} =~ ^(cpu|rtx)$ ]]; then
    echo "Usage: bash test/yolo/smoke.sh [cpu|rtx]" >&2
    exit 2
fi

# 1. RTX 路径先实际分配显存并完成计算，设备不可用时禁止退回 CPU。
device=cpu
if [[ ${1-cpu} == rtx ]]; then
    device=0
    python3 - <<'PY'
import torch

if not torch.cuda.is_available() or torch.ones(1, device="cuda:0").item() != 1:
    raise SystemExit("CUDA device 0 is not usable")
print("CUDA:", torch.cuda.get_device_name(0))
PY
fi

# 2. 每次生成独立的合成数据集，训练一轮并核对实际保存的参数与损失。
name="smoke-$(date +%s)-$$"
data=dataset/$name
root=model/my_train/$name
python3 - "$data" <<'PY'
from pathlib import Path
import sys
from PIL import Image, ImageDraw

base = Path(sys.argv[1])
base.mkdir()
(base / "data.yaml").write_text("path: .\ntrain: images/train\nval: images/val\nnames: [square]\n")
for split, count in (("train", 4), ("val", 2)):
    for folder in ("images", "labels"):
        (base / folder / split).mkdir(parents=True)
    for i in range(count):
        image = Image.new("RGB", (96, 96), (i * 20, 30 if split == "val" else 0, 0))
        ImageDraw.Draw(image).rectangle((24, 24, 71, 71), fill="white")
        image.save(base / "images" / split / f"{i}.png")
        (base / "labels" / split / f"{i}.txt").write_text("0 0.5 0.5 0.5 0.5\n")
PY
python3 -m univision_yolo.train --data "$data/data.yaml" --name "$name" \
    --epochs 1 --imgsz 96 --batch 2 --device "$device"
python3 - "$root" "$device" <<'PY'
import csv
import math
from pathlib import Path
import sys

import yaml

run = Path(sys.argv[1])
args = yaml.safe_load((run / "args.yaml").read_text(encoding="utf-8"))
expected = {"cpu"} if sys.argv[2] == "cpu" else {"0", "cuda:0"}
if str(args.get("device")) not in expected:
    raise SystemExit(f"Unexpected training device: {args.get('device')}")
with (run / "results.csv").open(encoding="utf-8", newline="") as stream:
    rows = list(csv.DictReader(stream, skipinitialspace=True))
if len(rows) != 1 or int(rows[0]["epoch"]) != 1:
    raise SystemExit("Expected one completed training epoch")
for field in ("train/box_loss", "train/cls_loss", "train/dfl_loss"):
    if not math.isfinite(float(rows[0][field])):
        raise SystemExit(f"Invalid training metric: {field}")
PY

# 3. PT 沿用训练设备，ONNX 的导出和预测统一在 CPU 完成。
python3 -m univision_yolo.export --weights "$root/weights/best.pt" \
    --name "$name-export" --imgsz 96 --device cpu
test -s "$root-export/model.onnx"
grep -qx square "$root-export/classes.txt"
# 合成样本仅训练一轮，0.005 只用于验证非空检测框传递，不作为业务阈值。
for weights in "$root/weights/best.pt" "$root-export/model.onnx"; do
    output="$name-${weights##*.}"
    predict_device=cpu
    if [[ $weights == *.pt ]]; then predict_device=$device; fi
    python3 -m univision_yolo.predict --weights "$weights" --source "$data/images/val" \
        --name "$output" --imgsz 96 --device "$predict_device" --conf 0.005
done
python3 test/yolo/compare.py "$root-pt" "$root-onnx" --smoke
echo "$name"
