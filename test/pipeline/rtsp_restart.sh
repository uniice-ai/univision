#!/usr/bin/env bash
# 在宿主机执行。仅依赖已构建的 deploy/univision/lib 和本地 Docker 镜像。
set -euo pipefail
cd "$(dirname "$0")/../.."
image=${UNIVISION_TEST_IMAGE:-univision:dev-cpu-amd64}
encoder=${UNIVISION_TEST_ENCODER:-x264enc}
options=()
case "$encoder" in
  x264enc) ;;
  nvh264enc|h264_nvenc|hevc_nvenc) options=(--gpus all -e NVIDIA_DRIVER_CAPABILITIES=compute,video,utility) ;;
  *) echo "Use x264enc, nvh264enc, h264_nvenc or hevc_nvenc" >&2; exit 2 ;;
esac
media_image=bluenviron/mediamtx@sha256:59e43552f3be43695b70c19424dc2a42fcec18075f88d91561a24ac5d70a586c
network=
server=
client=

# 只回收当前脚本成功创建的容器和网络。
cleanup() {
  if [[ -n $client ]]; then
    docker logs "$client" || true
    docker rm -f "$client" >/dev/null || true
  fi
  if [[ -n $server ]]; then docker rm -f "$server" >/dev/null || true; fi
  if [[ -n $network ]]; then docker network rm "$network" >/dev/null || true; fi
}
trap cleanup EXIT
network=$(docker network create --internal univision_test_stream_net)
server=$(docker run -d --network "$network" --network-alias media \
  --name univision_test_mediamtx_amd64 "$media_image")

wait_marker() {
  for ((i=0; i<60; ++i)); do
    if docker logs "$client" 2>&1 | grep -Fx "$1"; then return; fi
    if [[ $(docker inspect -f '{{.State.Running}}' "$client") != true ]]; then break; fi
    sleep 1
  done
  echo "Missing marker: $1" >&2
  return 1
}

for height in 720 1080; do
  # 工作区只读，测试程序与插件缓存均位于临时容器内。
  client=$(docker run -d --network "$network" --name univision_test_nvenc_amd64 \
    "${options[@]}" -e "UNIVISION_TEST_ENCODER=$encoder" \
    -u "$(id -u):$(id -g)" -v "$PWD:/workspace:ro" -w /workspace \
    -e HOME=/tmp -e UNIVISION_TEST_MEDIAMTX_HOST=media \
    -e 'OPENCV_FFMPEG_CAPTURE_OPTIONS=rtsp_transport;tcp' \
    -e "GTEST_FILTER=*/Height$height" "$image" bash -ec '
      source scripts/rtx_env.sh
      export LD_LIBRARY_PATH="$PWD/deploy/univision/lib:$PWD/build/sdk/onnxruntime-linux-x64-1.20.1/lib:$LD_LIBRARY_PATH"
      g++ -std=c++17 -I. test/pipeline/stream_test.cc -o /tmp/stream_test \
        -Ldeploy/univision/lib -lunivision_pipeline $(pkg-config --libs --cflags opencv4 libavformat libavcodec libavutil) \
        -lgtest_main -lgtest -pthread
      exec timeout 120 /tmp/stream_test
    ')
  wait_marker UNIVISION_RESTART_READY
  docker stop -t 2 "$server" >/dev/null
  wait_marker UNIVISION_SERVER_DOWN
  docker start "$server" >/dev/null
  status=$(docker wait "$client")
  if [[ $status != 0 ]]; then exit 1; fi
  docker logs "$client"
  docker rm "$client" >/dev/null
  client=
done
