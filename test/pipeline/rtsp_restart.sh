#!/usr/bin/env bash
# 在宿主机执行。仅依赖已构建的 deploy/univision/lib 和本地 Docker 镜像。
set -euo pipefail
cd "$(dirname "$0")/../.."
image=${UNIVISION_TEST_IMAGE:-univision:dev-cpu-amd64}
transport=${UNIVISION_TEST_TRANSPORT:-tcp}
case "$transport" in
  tcp|udp) ;;
  *) echo "Use tcp or udp for UNIVISION_TEST_TRANSPORT" >&2; exit 2 ;;
esac
# 可批量传入 UNIVISION_TEST_ENCODERS=x264enc,h264_nvenc,hevc_nvenc。
batch=${UNIVISION_TEST_ENCODERS:-${UNIVISION_TEST_ENCODER:-x264enc}}
if [[ ${UNIVISION_TEST_DUAL:-0} == 1 && $batch == *[[:space:],]* ]]; then
  echo "Dual stream test requires one encoder" >&2
  exit 2
fi
read -r -a encoders <<< "${batch//,/ }"
if (( ${#encoders[@]} == 0 )); then echo "Missing encoder" >&2; exit 2; fi
options=()
declare -A seen=()
for encoder in "${encoders[@]}"; do
  case "$encoder" in
    x264enc) ;;
    nvh264enc|h264_nvenc|hevc_nvenc)
      options=(--gpus all -e NVIDIA_DRIVER_CAPABILITIES=compute,video,utility) ;;
    *) echo "Use x264enc, nvh264enc, h264_nvenc or hevc_nvenc" >&2; exit 2 ;;
  esac
  if [[ -n ${seen[$encoder]:-} ]]; then echo "Duplicate encoder: $encoder" >&2; exit 2; fi
  seen[$encoder]=1
done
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
  -e MTX_RTSPTRANSPORTS="$transport" \
  -v "$PWD/media_server/mediamtx:/mediamtx:ro" \
  -v "$PWD/media_server/mediamtx.yml:/mediamtx.yml:ro" \
  --name univision_test_mediamtx_amd64 "$media_image")

wait_marker() {
  local i
  for ((i=0; i<120; ++i)); do
    if docker logs "$client" 2>&1 | grep -Fx "$1"; then return; fi
    if [[ $(docker inspect -f '{{.State.Running}}' "$client") != true ]]; then break; fi
    sleep 1
  done
  echo "Missing marker: $1" >&2
  return 1
}

# 1. 工作区只读。整个批次共用同一客户端容器，只编译一次测试程序。
client=$(docker run -d --network "$network" --name univision_test_nvenc_amd64 \
    "${options[@]}" \
    -u "$(id -u):$(id -g)" -v "$PWD:/workspace:ro" -w /workspace \
    -e UNIVISION_TEST_DUAL="${UNIVISION_TEST_DUAL:-0}" \
    -e UNIVISION_TEST_DEPLOY="${UNIVISION_TEST_DEPLOY:-deploy/univision}" \
    --ulimit core=0 -e G_DEBUG=fatal-criticals \
    -e HOME=/tmp -e UNIVISION_TEST_MEDIAMTX_HOST=media \
    -e UNIVISION_TEST_TRANSPORT="$transport" \
    -e "OPENCV_FFMPEG_CAPTURE_OPTIONS=rtsp_transport;$transport" \
    "$image" bash -ec '
      source scripts/rtx_env.sh
      export LD_LIBRARY_PATH="$PWD/$UNIVISION_TEST_DEPLOY/lib:$PWD/build/sdk/onnxruntime-linux-x64-1.20.1/lib:$LD_LIBRARY_PATH"
      if [[ $UNIVISION_TEST_DUAL == 1 ]]; then
        exec timeout 80 bash test/pipeline/dual_stream.sh "$1"
      fi
      g++ -std=c++17 -I. test/pipeline/stream_test.cc -o /tmp/stream_test \
        -L"$UNIVISION_TEST_DEPLOY/lib" -lunivision_stream $(pkg-config --libs --cflags opencv4 libavformat libavcodec libavutil) \
        -lgtest_main -lgtest -pthread
      for encoder in "$@"; do
        export UNIVISION_TEST_ENCODER="$encoder"
        timeout 240 /tmp/stream_test --gtest_fail_fast
      done
    ' stream-batch "${encoders[@]}")

if [[ ${UNIVISION_TEST_DUAL:-0} == 1 ]]; then
  wait_marker DUAL_READY
  docker stop -t 2 "$server" >/dev/null
  docker exec "$client" touch /tmp/server_down
  wait_marker DUAL_OFFLINE_VERIFIED
  docker start "$server" >/dev/null
  docker exec "$client" touch /tmp/server_started
  status=$(docker wait "$client")
  exit "$status"
fi

# 2. 每个用例独立重启同一服务。带编码器和高度的标记避免命中历史日志。
for encoder in "${encoders[@]}"; do
  for height in 720 1080; do
    id="${encoder}_$height"
    wait_marker "UNIVISION_RESTART_READY $id"
    docker stop -t 2 "$server" >/dev/null
    wait_marker "UNIVISION_SERVER_DOWN $id"
    docker start "$server" >/dev/null
  done
done

# 3. 等待最后一个用例完成重连后的序号、PTS 和 GOP 检查。
status=$(docker wait "$client")
if [[ $status != 0 ]]; then exit 1; fi
