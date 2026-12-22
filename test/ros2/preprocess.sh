#!/usr/bin/env bash
# 在已加载工作区的 Humble 容器中用本地文件验证两种启动方式，不访问设备。
set -euo pipefail
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
for mode in process component; do
  timeout --foreground --preserve-status --signal=INT --kill-after=5 30 \
    ros2 launch univision_ros pipeline.launch.py mode:="$mode" \
    namespace:="/check_$mode" source_type:=image source_path:="$PWD/dataset/images/bus.jpg" \
    model:="$PWD/model/yolov8n.onnx" preprocess:=cpu >"$work/launch.log" 2>&1 &
  launcher=$!
  found=false
  for attempt in {1..10}; do
    if ! kill -0 "$launcher" 2>/dev/null; then break; fi
    if timeout 4 ros2 param get "/check_$mode/detection_node" preprocess 2>/dev/null \
        | grep -Fxq 'String value is: cpu'; then
      found=true
      break
    fi
    sleep 0.5
  done
  kill -INT "$launcher" 2>/dev/null || true
  status=0
  wait "$launcher" || status=$?
  cat "$work/launch.log"
  if [[ $status != 0 && $status != 130 ]] || grep -Eq "process has died|Failed to load node" "$work/launch.log"; then
    exit 1
  fi
  if [[ "$found" != true ]]; then
    echo "Failed to read preprocess for $mode" >&2
    exit 1
  fi
  echo "PASS $mode preprocess=cpu"
done
