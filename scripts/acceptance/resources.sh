#!/usr/bin/env bash
# 宿主机只调用 Docker 管理接口。观察已启动的测试容器，不改变其生命周期。
set -euo pipefail
container=${1:?usage: resources.sh univision_test_NAME DURATION_SECONDS OUTPUT_DIR}
seconds=${2:?missing duration}
out=${3:?missing output directory}
[[ $container == univision_test_* && $seconds =~ ^[1-9][0-9]*$ ]] || exit 2
mkdir -p "$(dirname "$out")"
mkdir "$out"
id=$(docker inspect -f '{{.Id}}' "$container")
docker inspect -f '{{.Image}} {{.State.StartedAt}} {{.RestartCount}}' "$id" >"$out/baseline"
start=$SECONDS
while true; do
  # 1. 固定容器 ID，防止重建或自动重启造成假通过。
  docker inspect -f '{{.Image}} {{.State.StartedAt}} {{.RestartCount}}' "$id" >"$out/current"
  cmp "$out/baseline" "$out/current"
  [[ $(docker inspect -f '{{.State.Running}} {{.State.OOMKilled}}' "$id") == 'true false' ]]
  # 2. 只保存资源统计，避免收集环境变量、画面或业务日志。
  stats=$(docker stats --no-stream --format '{{json .}}' "$id")
  [[ -n $stats ]]
  printf '%s\t%s\n' "$(date -u +%FT%TZ)" "$stats" >>"$out/resources.tsv"
  remaining=$((seconds - SECONDS + start))
  if ((remaining <= 0)); then break; fi
  sleep "$((remaining < 10 ? remaining : 10))"
done
