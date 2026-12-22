#!/usr/bin/env bash
# 只在权重缺失时下载，校验成功后才发布，保留用户已有文件。
set -euo pipefail
cd "$(dirname "$0")/../model"
digest=f59b3d833e2ff32e194b5bb8e08d211dc7c5bdf144b90d2c8412c47ccfc83b36
verify() {
    printf '%s  %s\n' "$digest" "$1" | sha256sum --check
}
if [[ -e yolov8n.pt ]]; then
    verify yolov8n.pt
    exit
fi
temp=$(mktemp .yolov8n.XXXXXXXX)
trap 'rm -f "$temp"' EXIT
curl -fL --retry 3 https://github.com/ultralytics/assets/releases/download/v8.3.0/yolov8n.pt -o "$temp"
verify "$temp"
ln "$temp" yolov8n.pt
