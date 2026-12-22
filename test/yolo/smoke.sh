#!/usr/bin/env bash
set -euo pipefail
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
python3 -m univision_yolo.train --data "$data/data.yaml" --name "$name" --epochs 1 --imgsz 96 --batch 2
python3 -m univision_yolo.export --weights "$root/weights/best.pt" --name "$name-export" --imgsz 96
grep -qx square "$root-export/classes.txt"
for weights in "$root/weights/best.pt" "$root-export/model.onnx"; do
    output="$name-${weights##*.}"
    python3 -m univision_yolo.predict --weights "$weights" --source "$data/images/val" --name "$output" --imgsz 96
    test "$(wc -l <"model/my_train/$output/predictions.jsonl")" -eq 2
done
echo "$name"
