#!/usr/bin/env bash
# 仓库根执行。宿主机只编排 Docker，源码与 SDK 只读挂载。
set -euo pipefail
mode=${1:-process}
[[ "$mode" == process || "$mode" == component ]] || exit 2
image=univision:ros2-amd64
media_image=bluenviron/mediamtx:1@sha256:59e43552f3be43695b70c19424dc2a42fcec18075f88d91561a24ac5d70a586c
server=univision_test_rosmedia_amd64
client=univision_test_rosclient_amd64
pipeline=univision_test_ros2_amd64
network=univision_test_rosstream_net
out=$(mktemp -d "$PWD/build/ros2/stream-${mode}.XXXXXX")
echo "Output: $out"
containers=()
cleanup() {
  for id in "${containers[@]}"; do
    docker logs "$id" > "$out/$id.log" 2>&1 || true
    docker rm -f "$id" >/dev/null || true
  done
  docker network rm "$network" >/dev/null || true
}
docker network create --internal "$network" >/dev/null
trap cleanup EXIT
common=(--network "$network" --user "$(id -u):$(id -g)" -e HOME=/tmp
        -v "$PWD/test/ros2:/workspace/test/ros2:ro" -v "$out:/run-test" -w /run-test)

# 1. 所有生成物写入本次测试专用目录。
docker run --rm --name "$client" "${common[@]}" "$image" bash -ec '
  c++ -std=c++17 /workspace/test/ros2/stream_client.cc -o client $(pkg-config --cflags --libs opencv4)'
id=$(docker run -d --name "$server" --network "$network" --network-alias media \
  -v "$PWD/media_server/mediamtx:/mediamtx:ro" \
  -v "$PWD/media_server/mediamtx.yml:/mediamtx.yml:ro" "$media_image")
containers+=("$id")
id=$(docker run -d --name "$pipeline" "${common[@]}" \
  -v "$PWD/build/ros2/install:/workspace/build/ros2/install:ro" \
  -v "$PWD/build/sdk:/workspace/build/sdk:ro" -e ROS_LOCALHOST_ONLY=1 \
  -e MODE="$mode" "$image" bash -ec '
    source /opt/ros/humble/setup.bash
    source /workspace/build/ros2/install/setup.bash
    export LD_LIBRARY_PATH=/workspace/build/sdk/onnxruntime-linux-x64-1.20.1/lib:$LD_LIBRARY_PATH
    env --default-signal=INT ros2 launch /workspace/test/ros2/stream.launch.py mode:="$MODE" > launch.log 2>&1 &
    launch=$!
    trap "kill -INT $launch || true" EXIT
    python3 /workspace/test/ros2/stream_source.py
    kill -INT "$launch"
    wait "$launch"
    trap - EXIT')
containers+=("$id")
id=$(docker run -d --name "$client" "${common[@]}" "$image" ./client)
containers+=("$id")

# 2. 仅在解码三张带框图以后中断媒体服务，期间感知与客户端均不重启。
wait_marker() {
  for ((attempt=0; attempt<160; attempt++)); do
    if [[ -s "$out/$1" ]]; then return; fi
    if [[ $(docker inspect -f '{{.State.Running}}' "$client") != true ]]; then
      docker logs "$client" >&2
      return 1
    fi
    sleep 0.25
  done
  echo "Timeout: $1" >&2
  return 1
}
wait_marker before
docker stop --time 3 "$server" >/dev/null
cp "$out/progress" "$out/down"
sleep 3
cp "$out/progress" "$out/resume"
docker start "$server" >/dev/null

# 3. 校验客户端重连、节点输出及 Launch 正常退出。
[[ $(timeout 45 docker wait "$client") == 0 ]]
[[ $(timeout 25 docker wait "$pipeline") == 0 ]]
docker logs "$pipeline"
