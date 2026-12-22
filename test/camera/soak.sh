#!/usr/bin/env bash
# 宿主只编排 Docker。--check 不映射设备，实测必须指定相机和时长。
set -euo pipefail
cd "$(dirname "$0")/../.."
image=univision:dev-cpu-amd64
options=()
if [[ $# == 1 && $1 == --check ]]; then
  mode=check
elif [[ $# == 2 && $1 == --list && $2 =~ ^/dev/video[0-9]+$ && -c $2 ]]; then
  mode=list
  options=(--device "$2:$2:r" --group-add "$(stat -c %g "$2")")
elif [[ $# == 6 && $1 =~ ^/dev/video[0-9]+$ && -c $1 ]]; then
  mode=capture
  options=(--device "$1" --group-add "$(stat -c %g "$1")")
else
  echo "Usage: $0 --check | --list DEVICE | /dev/videoN WIDTH HEIGHT FPS yuyv|mjpeg SECONDS" >&2
  exit 2
fi

# 1. 独立构建，防止其他开发任务切换 CPU、RTX 时覆盖测试产物。
mkdir -p build
report=$(mktemp "build/soak-$mode.XXXXXXXX.txt")
echo "Report: $report"
docker run --rm --pull=never --network none --name univision_test_cpu_amd64 \
  -u "$(id -u):$(id -g)" -v "$PWD:/src:ro" -w /tmp "${options[@]}" \
  "$image" bash -ec '
    mkdir vision
    cd vision
    cp -r /src/{CMakeLists.txt,univision,scripts,config,test} .
    cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DUNIVISION_BUILD_TESTS=ON -DUNIVISION_BUILD_EXAMPLES=OFF
    cmake --build build --target camera_modes camera_soak univision_camera_test -j4
    ctest --test-dir build --no-tests=error --output-on-failure -R "^univision_camera_test$"

    # 2. 无设备检查到此结束。实测接管进程以便直接接收停止信号。
    if [[ $1 == --list ]]; then exec deploy/univision/test/camera_modes "$2"; fi
    if [[ $1 == --check ]]; then
      status=0
      deploy/univision/test/camera_modes /dev/null || status=$?
      test "$status" = 1
      exit 0
    fi
    printf "device=%s width=%s height=%s fps=%s format=%s duration_s=%s\n" "$@"
    exec deploy/univision/test/camera_soak "$@"
  ' camera-soak "$@" 2>&1 | tee "$report"
