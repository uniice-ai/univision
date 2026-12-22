#!/usr/bin/env bash
# 宿主仅编排容器，输入只读挂载，失败时保留本次证据。
set -euo pipefail
cd "$(dirname "$0")/../.."
if [[ $# -lt 1 || $# -gt 2 || ! $1 =~ ^[a-zA-Z0-9_-]+$ ]]; then
    echo "Usage: bash scripts/acceptance/scenes.sh CASE [cpu|rtx]" >&2
    exit 2
fi
scene=$1
platform=${2-cpu}
options=()
case "$platform" in
    cpu) backend=onnx; model=model/yolov8n.onnx ;;
    rtx) backend=tensorrt; model=model/yolov8n.engine; options=(--gpus all) ;;
    *) echo "Expected cpu or rtx" >&2; exit 2 ;;
esac
image=${UNIVISION_TEST_IMAGE:-univision:dev-cpu-amd64}
image_id=$(docker image inspect "$image" --format '{{.Id}}')
docker run --rm -i --network none "${options[@]}" --name "univision_test_${platform}_amd64" \
    -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/workspace:ro" \
    -v "$PWD/build:/workspace/build" -w /workspace "$image_id" \
    bash -es -- "$scene" "$backend" "$model" "$image_id" <<'RUN'
set -eo pipefail
source scripts/rtx_env.sh
export LD_LIBRARY_PATH="$PWD/deploy/univision/lib:$PWD/build/sdk/onnxruntime-linux-x64-1.20.1/lib:$LD_LIBRARY_PATH"
base=dataset/scenes/$1
mkdir -p build/acceptance
run=$(mktemp -d "build/acceptance/$1-$2-XXXXXXXX")
echo "Evidence: $run"
exec > >(tee "$run/run.log") 2>&1
trap 'echo "$?" > "$run/exit-code"' EXIT
printf 'image=%s backend=%s arch=%s\n' "$4" "$2" "$(uname -m)"
if [[ "$2" == tensorrt ]]; then nvidia-smi --query-gpu=name,driver_version --format=csv; fi
cp "$base/rules.yaml" "$base/truth.jsonl" "$run/"
sha256sum "$base/video.mp4" "$run/rules.yaml" "$run/truth.jsonl" "$3" \
    scripts/acceptance/{replay.cc,score.py,scenes.sh} deploy/univision/lib/libunivision_*.so > "$run/sha256"
g++ -O2 -std=c++17 -I. scripts/acceptance/replay.cc -Ldeploy/univision/lib \
    -lunivision_replay -lunivision_detection -lunivision_analytics -o "$run/replay"
timeout 600 "$run/replay" "$base/video.mp4" "$run/rules.yaml" "$2" "$3" "$run/actual.jsonl"
python3 scripts/acceptance/score.py "$run/truth.jsonl" "$run/actual.jsonl" | tee "$run/report.json"
RUN
