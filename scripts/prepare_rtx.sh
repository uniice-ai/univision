#!/usr/bin/env bash
# Ubuntu 22.04 amd64 开发容器。仅解压厂商包，不修改系统安装状态。
set -euo pipefail
root=$PWD
work=$root/build/nvidia
mkdir -p "$work"
cd "$work"
base=https://developer.download.nvidia.com/compute/cuda/repos/ubuntu2204/x86_64
while read -r sha package; do
  if [[ ! -f "$package" ]]; then
    curl --proto '=https' -fSL --retry 3 "$base/$package" -o "$package.part"
    echo "$sha  $package.part" | sha256sum -c -
    mv "$package.part" "$package"
  fi
  echo "$sha  $package" | sha256sum -c -
  dpkg-deb -x "$package" sdk
done < "$root/scripts/rtx.sha256"
echo 'CUDA Version 12.9.79' >sdk/usr/local/cuda-12.9/version.txt
