#!/bin/sh
# 在开发容器内运行。下载或校验失败时保留原模型。
set -eu
cd "$(dirname "$0")"
revision=85bc8d7ab30d4065a41909d756c42819b67b4388
sha256=190ba5f1e61411a001683e349d6b2cdb0804c0dc67a5e34cd8ff6fd00ee54b4d
url="https://huggingface.co/webml/yolov8n/resolve/$revision/onnx/yolov8n.onnx"

if [ -f yolov8n.onnx ]; then
  printf '%s  yolov8n.onnx\n' "$sha256" | sha256sum -c -
  exit 0
fi

tmp=$(mktemp .yolov8n.XXXXXXXX)
trap 'rm -f "$tmp"' EXIT
curl --proto '=https' --fail --silent --show-error --location \
  --connect-timeout 10 --max-time 180 --retry 3 --output "$tmp" "$url"
printf '%s  %s\n' "$sha256" "$tmp" | sha256sum -c -
chmod 644 "$tmp"
mv "$tmp" yolov8n.onnx
