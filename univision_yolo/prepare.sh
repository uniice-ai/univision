#!/usr/bin/env bash
# 从 Ultralytics v8.3.0 资产下载，校验完成前不替换用户的权重。
set -euo pipefail
cd "$(dirname "$0")/../model"
model=${1:-yolov8n}
case "$model" in
    yolov8n) digest=f59b3d833e2ff32e194b5bb8e08d211dc7c5bdf144b90d2c8412c47ccfc83b36 ;;
    yolov8s) digest=1f47a78bf100391c2a140b7ac73a1caae18c32779be7d310658112f7ac9aa78a ;;
    *) echo "Usage: bash univision_yolo/prepare.sh [yolov8n|yolov8s]" >&2; exit 2 ;;
esac
verify() {
    printf '%s  %s\n' "$digest" "$1" | sha256sum --check
}
if [[ -e "$model.pt" ]]; then
    verify "$model.pt"
    exit
fi
temp=$(mktemp ".$model.XXXXXXXX")
trap 'rm -f "$temp"' EXIT
curl --proto '=https' --fail --location --retry 3 --connect-timeout 25 \
    --speed-limit 1024 --speed-time 60 -o "$temp" \
    "https://github.com/ultralytics/assets/releases/download/v8.3.0/$model.pt"
verify "$temp"
ln "$temp" "$model.pt"
