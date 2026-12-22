#!/usr/bin/env bash
# 宿主机只编排 Docker，两个容器共用同一个导出模型。
set -euo pipefail
cd "$(dirname "$0")/../.."
model=${1:-yolov8n}
runtime=${2:-univision:prod-cpu-amd64}
case "$model" in
    yolov8n|yolov8s) ;;
    *) echo "Usage: bash test/yolo/verify.sh [yolov8n|yolov8s] [runtime]" >&2; exit 2 ;;
esac
result=$(docker run --rm --network none --name univision_test_cpu_amd64 \
    -u "$(id -u):$(id -g)" -e OMP_NUM_THREADS=2 -e MKL_NUM_THREADS=2 \
    -v "$PWD:/workspace" univision:dev-yolo-cpu-amd64 \
    bash test/yolo/pretrained.sh "$model") || { echo "$result" >&2; exit 1; }
echo "$result"
path=$(tail -1 <<<"$result")
count=$(sed -n 's/^matched=//p' <<<"$result")
[[ $path =~ ^model/my_train/yolov8[ns]-[0-9]+-[0-9]+/model.onnx$ ]]
[[ $count =~ ^[1-9][0-9]*$ ]]

docker run --rm -i --network none --read-only --name univision_test_cpu_amd64 \
    --tmpfs /deploy/univision/build:mode=1777 --tmpfs /tmp:mode=1777 \
    --tmpfs /deploy/univision/logs:uid=10001,gid=10001,mode=0700 \
    -v "$PWD/model:/deploy/univision/model:ro" \
    -v "$PWD/dataset:/deploy/univision/dataset:ro" \
    --entrypoint bash "$runtime" -s -- "$path" "$count" <<'CHECK'
set -euo pipefail
sed "s|model/yolov8n.onnx|$1|" config/replay.yaml >build/check.yaml
grep -Fq "$1" build/check.yaml
timeout 60 ./bin/univision build/check.yaml 2>&1 | tee build/check.log
grep -Fq "detections=$2 tracks=" build/check.log
grep -Fq 'processed=1 dropped=0' build/check.log
test -s build/annotated.jpg
echo "PASS $1 detections=$2"
CHECK
