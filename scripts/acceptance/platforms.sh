#!/usr/bin/env bash
# 复用已构建的应用和 vision_benchmark，宿主只管理 Docker 和证据目录。
set -euo pipefail
cd "$(dirname "$0")/../.."
platform=${1:-}
devices=()
case "$platform" in
  cpu) arch=amd64; backend=onnx; processor=cpu; suffix=onnx ;;
  rtx)
    arch=amd64; backend=tensorrt; processor=cuda; suffix=engine
    devices=(--gpus all -e NVIDIA_DRIVER_CAPABILITIES=compute,utility)
    ;;
  jetson)
    arch=arm64; backend=tensorrt; processor=cuda; suffix=engine
    devices=(--runtime nvidia)
    ;;
  rk3588)
    arch=arm64; backend=rknn; processor=rga; suffix=rknn
    # 节点名随 BSP 变化，调用者只传实际需要的字符设备。
    for device in "${@:2}"; do
      [[ $device == /dev/* && -c $device ]] || { echo "Invalid device" >&2; exit 2; }
      devices+=(--device "$device:$device:rw" --group-add "$(stat -c %g "$device")")
    done
    ;;
  *) echo "Usage: bash scripts/acceptance/platforms.sh cpu|rtx|jetson|rk3588 [devices...]" >&2; exit 2 ;;
esac
if [[ $platform != rk3588 && $# != 1 ]]; then exit 2; fi
image=${UNIVISION_TEST_IMAGE:-univision:dev-cpu-amd64}
if [[ $arch == arm64 && -z ${UNIVISION_TEST_IMAGE:-} ]]; then
  echo "Set UNIVISION_TEST_IMAGE to a board-specific arm64 image" >&2
  exit 2
fi

# 1. 固定本地镜像 ID。每次独立归档，失败时也保留日志和退出码。
image_id=$(docker image inspect --format '{{.Id}}' "$image")
mkdir -p build/acceptance
out=$(mktemp -d "$PWD/build/acceptance/$platform-XXXXXXXX")
echo "Evidence: $out"
printf '%s\n' "$image_id" > "$out/image.id"
trap 'printf "%s\n" "$?" > "$out/exit-code"' EXIT
docker run --rm -i --network none --platform "linux/$arch" \
  --name "univision_test_${platform}_${arch}" "${devices[@]}" \
  -u "$(id -u):$(id -g)" -e HOME=/tmp \
  -v "$PWD:/workspace:ro" -v "$out:/evidence" -w /workspace \
  "$image_id" bash -e -o pipefail -s -- "$platform" "$backend" "$processor" "$suffix" \
  2>&1 <<'CONTAINER' | tee "$out/run.log"
platform=$1
backend=$2
processor=$3
model=model/yolov8n.$4
sample=dataset/images/bus.jpg
if [[ $platform == rtx ]]; then
  source scripts/rtx_env.sh
  nvidia-smi --query-gpu=name,driver_version,memory.total --format=csv
fi
export LD_LIBRARY_PATH="$PWD/deploy/univision/lib:${LD_LIBRARY_PATH:-}"
if [[ $platform == cpu || $platform == rtx ]]; then
  export LD_LIBRARY_PATH="$PWD/build/sdk/onnxruntime-linux-x64-1.20.1/lib:$LD_LIBRARY_PATH"
fi
app=deploy/univision/bin/univision
bench=deploy/univision/test/vision_benchmark
uname -smr
"$app" --version
sha256sum "$app" "$bench" "$sample" "$model" deploy/univision/lib/libunivision_*.so \
  > /evidence/sha256.txt

# 2. 先用显式预处理后端回放，防止未编入加速器的 auto 路径被误记为硬件结果。
sed -e '/^logging:$/a\  file: {enabled: false}' \
    -e "s/backend: onnx/backend: $backend/" \
    -e "s/preprocess: auto/preprocess: $processor/" \
    -e "s|model/yolov8n.onnx|$model|" \
    -e 's|build/annotated.jpg|/evidence/annotated.jpg|' \
    config/replay.yaml > /evidence/replay.yaml
grep -q "preprocess: $processor" /evidence/replay.yaml
timeout 120 "$app" /evidence/replay.yaml 2>&1 | tee /evidence/replay.log
test -s /evidence/annotated.jpg
grep -q 'processed=1 dropped=0' /evidence/replay.log

# 3. 使用同一固定样本串行测量。检测数必须稳定且非零，跨平台精度另行核对。
timeout 300 "$bench" "$sample" "$model" "$backend" 10 100 | tee /evidence/benchmark.txt
awk '
  /^backend=/ {
    for (i = 1; i <= NF; ++i) { split($i, pair, "="); v[pair[1]] = pair[2] + 0 }
    ok = (v["iterations"] == 100 && v["detections_min"] > 0 &&
          v["detections_min"] == v["detections_max"] && v["fps"] > 0 &&
          v["p50_ms"] > 0 && v["p50_ms"] <= v["p95_ms"] &&
          v["p95_ms"] <= v["p99_ms"] && v["peak_rss_kib"] > 0)
  }
  END { exit !ok }
' /evidence/benchmark.txt
CONTAINER
