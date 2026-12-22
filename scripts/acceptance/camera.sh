#!/usr/bin/env bash
# 同容器多设备并行采集。只挂载显式指定的设备，宿主只做 Docker 编排和报告归档。
set -euo pipefail
cd "$(dirname "$0")/../.."
if (( $# < 7 || $# > 9 )); then
  echo "Usage: bash $0 WIDTH HEIGHT FPS yuyv|mjpeg SECONDS DEVICE1 DEVICE2 [DEVICE3 [DEVICE4]]" >&2
  exit 2
fi
params=("${@:1:5}")
shift 5
options=()
declare -A seen=()
for device in "$@"; do
  if [[ ! $device =~ ^/dev/video[0-9]+$ || ! -c $device || -n ${seen[$device]:-} ]]; then
    echo "Invalid or repeated camera: $device" >&2
    exit 2
  fi
  seen[$device]=1
  options+=(--device "$device:$device:rw" --group-add "$(stat -c %g "$device")")
done

image=univision:dev-cpu-amd64
mkdir -p build/acceptance
report=$(mktemp -d "$PWD/build/acceptance/camera.XXXXXXXX")
echo "Report: $report"
docker image inspect "$image" --format '{{.Id}} {{.Os}}/{{.Architecture}}' > "$report/image.txt"
docker run --rm --pull=never --network none --name univision_test_cpu_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/src:ro" -v "$report:/report" -w /tmp \
  "${options[@]}" "$image" bash -ec '
    mkdir vision
    cd vision
    cp -r /src/{CMakeLists.txt,univision,scripts,config,test} .
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DUNIVISION_BUILD_TESTS=ON -DUNIVISION_BUILD_EXAMPLES=OFF
    cmake --build build --target camera_soak -j4

    # 1. 设备逐路创建日志，启动间不等待前一采样完成。
    params=("${@:1:5}")
    shift 5
    declare -A workers=()
    for device in "$@"; do
      log="/report/${device##*/}.log"
      printf "device=%s width=%s height=%s fps=%s format=%s duration_s=%s\n" \
        "$device" "${params[@]}" > "$log"
      deploy/univision/test/camera_soak "$device" "${params[@]}" >> "$log" 2>&1 &
      workers[$!]=$log
    done
    # 2. 汇总所有退出码，单路失败立即停止其他采样并回收。
    while (( ${#workers[@]} )); do
      code=0
      wait -n -p pid || code=$?
      echo "exit=$code" >> "${workers[$pid]}"
      unset "workers[$pid]"
      if (( code != 0 )); then
        if (( ${#workers[@]} )); then kill "${!workers[@]}" || true; fi
        wait
        exit "$code"
      fi
    done
  ' camera "${params[@]}" "$@" 2>&1 | tee "$report/build.log"
