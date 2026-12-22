#!/usr/bin/env bash
# 在 rtsp_restart.sh 创建的隔离客户端内运行。
set -euo pipefail
encoder=$1
codec=h264
if [[ $encoder == hevc_nvenc ]]; then codec=h265; fi
export LD_LIBRARY_PATH="$PWD/$UNIVISION_TEST_DEPLOY/lib:$LD_LIBRARY_PATH"
work=$(mktemp -d)
mkdir "$work/images"
cp dataset/images/bus.jpg "$work/images/0.jpg"
# 1. 硬链接复用同一份样图，使两个解码器有时间接入。
for ((i=1; i<3000; ++i)); do
  ln "$work/images/0.jpg" "$work/images/$i.jpg"
done
g++ -std=c++17 test/pipeline/dual_probe.cc -o "$work/probe" $(pkg-config --cflags --libs opencv4)
cat >"$work/input.yaml" <<YAML
logging: {name: dual, file: {enabled: false}, level: info, console: {enabled: true}}
channels:
  - id: 0
    source: {type: directory, path: $work/images}
    model: model/yolov8n.onnx
    backend: onnx
    streams:
      - source: raw
        encoder: &encoder {backend: $encoder, codec: $codec, width: 810, height: 1080, fps: 15, gop: 10}
        rtsp: {url: rtsp://media:8554/raw, transport: tcp}
      - source: annotated
        encoder: *encoder
        rtsp: {url: rtsp://media:8554/annotated, transport: tcp}
YAML

# 2. 使用真实主程序，读取完成后验证感知进程正常退出。
"$UNIVISION_TEST_DEPLOY/bin/univision" "$work/input.yaml" &
publisher=$!
trap 'kill -TERM "$publisher" 2>/dev/null || true' EXIT
sleep 3
timeout 35 "$work/probe"
kill -TERM "$publisher"
wait "$publisher"
trap - EXIT
