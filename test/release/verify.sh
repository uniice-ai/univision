#!/usr/bin/env bash
# 宿主机仅编排 Docker 和读取 Git。每次检查固定到镜像 ID，避免标签漂移。
set -euo pipefail
cd "$(dirname "$0")/../.."
platform=${1:-cpu}
options=()
case "$platform" in
  cpu) ;;
  rtx) options=(--gpus all -e NVIDIA_DRIVER_CAPABILITIES=compute,utility,video) ;;
  *) echo "Usage: $0 cpu|rtx [image] [git-ref]" >&2; exit 2 ;;
esac
image=${2:-univision:prod-$platform-amd64}
expected=$(git rev-parse --verify "${3:-HEAD}^{commit}")
id=$(docker image inspect --format '{{.Id}}' "$image")
entry=$(docker image inspect --format '{{json .Config.Entrypoint}} {{json .Config.Cmd}}' "$id")
if [[ $entry != '["./bin/univision"] ["config/univision.yaml"]' ]]; then
  echo "Unexpected image entrypoint or command" >&2
  exit 1
fi
echo "platform=$platform image=$id expected_commit=$expected"

# 1. 保留镜像自身用户，禁用网络和根文件系统写入。回放只写临时目录。
docker run -i --rm --network none --read-only --cap-drop ALL \
  --security-opt no-new-privileges --name "univision_test_${platform}_amd64" \
  "${options[@]}" --tmpfs /deploy/univision/build:mode=1777 --tmpfs /tmp \
  --tmpfs /deploy/univision/logs:uid=10001,gid=10001,mode=0700 \
  --mount "type=bind,src=$PWD/model,dst=/deploy/univision/model,readonly" \
  --mount "type=bind,src=$PWD/dataset,dst=/deploy/univision/dataset,readonly" \
  --mount "type=bind,src=$PWD/docker/runtime-amd64.lock,dst=/runtime.lock,readonly" \
  --entrypoint /bin/bash "$id" -s -- "$platform" "${expected:0:12}" <<'CHECK'
set -euo pipefail
[[ $(id -u) == 10001 && $(id -g) == 10001 && $(dpkg --print-architecture) == amd64 ]]
[[ $PWD == /deploy/univision && ! -d test && ! -d third_libs ]]
if compgen -G 'lib/*.a' >/dev/null; then echo "Unexpected static library" >&2; exit 1; fi
./bin/univision -v | tee build/version
grep -Fxq "commit       : $2" build/version || { echo "Commit mismatch" >&2; exit 1; }

# 2. 核对直接依赖并保留完整软件包、动态库和配置清单。
while IFS='=' read -r package version; do
  installed=$(dpkg-query -W -f='${Version}' "$package")
  if [[ $installed != "$version" ]]; then
    echo "$package expected=$version installed=$installed" >&2
    exit 1
  fi
done </runtime.lock
dpkg-query -W -f='${binary:Package}=${Version}\n'
sha256sum bin/univision lib/*.so* config/*.yaml dataset/images/bus.jpg
for name in camera directory video replay region-count; do test -s "config/$name.yaml"; done
config=config/replay.yaml
if [[ $1 == rtx ]]; then
  sed 's/backend: onnx/backend: tensorrt/;s/yolov8n.onnx/yolov8n.engine/;s/preprocess: auto/preprocess: cuda/' "$config" >build/rtx.yaml
  config=build/rtx.yaml
  sha256sum model/yolov8n.engine "$config"
else
  [[ ! -e lib/libnvinfer.so.10 ]]
  sha256sum model/yolov8n.onnx
fi

# 强制使用容量为一的事件出口，验证满载等待与关机排空。
cp "$config" build/events.yaml
printf "\nevent_output: {path: build/events.jsonl, capacity: 1}\n" >>build/events.yaml
config=build/events.yaml

# 3. 检测、跟踪、事件和快照分别验收，防止可选输出失败但进程正常退出。
timeout 60 ./bin/univision "$config" 2>&1 | tee build/replay.log
grep -Fq 'detections=5 tracks=4' build/replay.log
grep -Fq 'processed=1 dropped=0' build/replay.log
[[ $(grep -c 'rule=1 track=' build/replay.log) == 3 ]]
test -s build/annotated.jpg
[[ $(wc -l <build/events.jsonl) == 3 ]]
[[ $(grep -c '"rule_id":1,' build/events.jsonl) == 3 ]]
# 4. 直接验证随镜像交付的区域计数配置，右区未达阈值不得触发。
region=config/region-count.yaml
if [[ $1 == rtx ]]; then
  sed 's/backend: onnx/backend: tensorrt/;s/yolov8n.onnx/yolov8n.engine/' "$region" >build/region.yaml
  region=build/region.yaml
fi
test -L ./bin/univision_app
timeout 60 ./bin/univision_app --config "$region"
[[ $(wc -l <build/region-count.jsonl) == 1 ]]
grep -Fq '"rule_id":101,"track_id":0,"name":"left_crowd"' build/region-count.jsonl
echo "PASS $1 $2"
CHECK
