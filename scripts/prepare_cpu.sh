#!/usr/bin/env bash
# 在仓库根目录、开发容器内运行。SDK 和样例只在校验成功后使用。
set -euo pipefail
mkdir -p build/sdk dataset/images
download() {
  local url=$1 file=$2 sha=$3
  if [[ ! -f "$file" ]]; then
    curl --fail --location --retry 3 --proto '=https' "$url" -o "$file.tmp"
    echo "$sha  $file.tmp" | sha256sum -c -
    mv "$file.tmp" "$file"
  fi
  echo "$sha  $file" | sha256sum -c -
}
download https://github.com/microsoft/onnxruntime/releases/download/v1.20.1/onnxruntime-linux-x64-1.20.1.tgz \
  build/sdk/ort.tgz 67db4dc1561f1e3fd42e619575c82c601ef89849afc7ea85a003abbac1a1a105
tar xf build/sdk/ort.tgz -C build/sdk
download https://github.com/ultralytics/assets/releases/download/v0.0.0/bus.jpg \
  dataset/images/bus.jpg c02019c4979c191eb739ddd944445ef408dad5679acab6fd520ef9d434bfbc63
# 复用已随 OpenCV 源码归档的示例，保留本地已有输入。
cp -n third_libs/opencv/samples/data/vtest.avi dataset/vtest.avi
sh model/download.sh
