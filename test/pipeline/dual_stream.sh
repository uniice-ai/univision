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
logging: {name: dual, file: {enabled: false}, level: debug, console: {enabled: true}}
channels:
  - id: 0
    source: {type: directory, path: $work/images}
    model: model/yolov8n.onnx
    backend: onnx
    # 即使使用带 CUDA 的构建，软件编码测试也不依赖 GPU 映射。
    preprocess: cpu
    snapshot: $work/absent/first.jpg
    streams:
      - source: raw
        encoder: &encoder {backend: $encoder, codec: $codec, width: 810, height: 1080, fps: 15, gop: 10}
        rtsp: {url: rtsp://media:8554/raw, transport: $UNIVISION_TEST_TRANSPORT, reconnect_interval_ms: 500}
      - source: annotated
        encoder: *encoder
        rtsp: {url: rtsp://media:8554/annotated, transport: $UNIVISION_TEST_TRANSPORT, reconnect_interval_ms: 500}
YAML

# 2. 同一进程贯穿整个测试。仅输出故障、阶段计数和退出摘要。
log="$work/publisher.log"
"$UNIVISION_TEST_DEPLOY/bin/univision" "$work/input.yaml" >"$log" 2>&1 &
publisher=$!
cleanup_publisher() {
  kill -TERM "$publisher" 2>/dev/null || true
  grep -v 'detect_us=' "$log" || true
}
trap cleanup_publisher EXIT

wait_signal() {
  for ((attempt=0; attempt<150; ++attempt)); do
    kill -0 "$publisher" || return 1
    if [[ -f /tmp/"$1" ]]; then return 0; fi
    sleep 0.1
  done
  echo "Missing signal: $1" >&2
  return 1
}

last_sequence() {
  sed -n 's/.* session=1 seq=\([0-9]*\) detections=5 tracks=4 .*/\1/p' "$log" | tail -1
}

# 3. 新建订阅前等待发布端就绪，解码或画面校验失败时立即退出。
timeout 20 "$work/probe"
echo DUAL_READY
wait_signal server_down
start=$(last_sequence)
sleep 3
end=$(last_sequence)
echo "offline seq_start=$start seq_end=$end"
[[ -n $start && -n $end ]] && (( end > start )) || exit 1
grep -q 'RTSP disconnected' "$log"
echo DUAL_OFFLINE_VERIFIED

# 4. 重启后重新建立两个解码器，避免把旧缓冲区当成恢复证据。
wait_signal server_started
timeout 20 "$work/probe"
kill -TERM "$publisher"
wait "$publisher"
trap - EXIT
grep -v 'detect_us=' "$log"
grep -q 'processed=[1-9][0-9]* dropped=0$' "$log"
grep -q "camera=0 snapshot failed" "$log"
