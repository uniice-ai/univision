#!/usr/bin/env bash
# 宿主只编排 Docker。训练和 C++ 回放依次复用同一容器名。
set -euo pipefail
cd "$(dirname "$0")/../.."
platform=${1:-cpu}
gpu=()
case "$platform" in
    cpu) ;;
    rtx) gpu=(--gpus all) ;;
    *) echo "Usage: bash test/yolo/verify_training.sh [cpu|rtx]" >&2; exit 2 ;;
esac
container="univision_test_${platform}_amd64"
common=(--rm --network none --name "$container" -u "$(id -u):$(id -g)" "${gpu[@]}")
tools=(detection_parity)
if [[ $platform == rtx ]]; then tools+=(convert_model); fi
for tool in "${tools[@]}"; do
    if [[ ! -x deploy/univision/test/$tool ]]; then
        echo "Missing $tool. Build the C++ replay tests and examples first." >&2
        exit 2
    fi
done

# 1. 仅允许写入数据和实验目录，避免训练缓存或日志污染源码。
mkdir -p dataset model/my_train
train_output=$(docker run "${common[@]}" -e OMP_NUM_THREADS=2 -e MKL_NUM_THREADS=2 \
    -v "$PWD:/workspace:ro" -v "$PWD/dataset:/workspace/dataset" \
    -v "$PWD/model/my_train:/workspace/model/my_train" \
    "univision:dev-yolo-$platform-amd64" bash test/yolo/smoke.sh "$platform") || {
    echo "$train_output" >&2
    exit 1
}
echo "$train_output"
run=$(tail -1 <<<"$train_output")
[[ $run =~ ^smoke-[0-9]+-[0-9]+$ ]]
export_dir="$PWD/model/my_train/$run-export"

# 2. C++ 始终对照 PT 参考框。仅在 RTX 上从本次 ONNX 构建本机引擎。
docker run "${common[@]}" -v "$PWD:/workspace:ro" \
    -v "$export_dir:/workspace/model/my_train/$run-export" \
    univision:dev-cpu-amd64 bash -ec '
        source scripts/rtx_env.sh
        tools=deploy/univision/test
        "$tools/detection_parity" "$PWD" onnx cpu "$1"
        if [[ $2 == rtx ]]; then
            out="model/my_train/$1-export"
            "$tools/convert_model" "$out/model.onnx" "$out/model.engine"
            "$tools/detection_parity" "$PWD" tensorrt cuda "$1"
        fi
    ' verify-training "$run" "$platform"
echo "PASS $platform $run"
