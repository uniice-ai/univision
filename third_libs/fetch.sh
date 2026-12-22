#!/usr/bin/env bash
# 在容器内运行。按清单恢复归档及解压目录，已有目录不覆盖。
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p archives
work=$(mktemp -d .fetch.XXXXXXXX)
trap 'rm -rf "$work"' EXIT

fetch() {
  local name=$1 version=$2 sha=$3 url=$4 archive=$5
  local path="archives/$archive"
  echo "$name $version"
  if [[ ! -f "$path" ]]; then
    curl --proto '=https' --fail --location --retry 3 --connect-timeout 20 \
      --output "$work/archive" "$url"
    echo "$sha  $work/archive" | sha256sum -c -
    mv "$work/archive" "$path"
  fi
  echo "$sha  $path" | sha256sum -c -
  local target="$name"
  if [[ $name == mediamtx ]]; then target=../media_server/mediamtx; fi
  mkdir -p "$target"
  tar --no-same-owner --skip-old-files --strip-components=1 -xf "$path" -C "$target"
}

for manifest in common.tsv inference.tsv; do
  while IFS=$'\t' read -r name version sha url archive; do
    if [[ $# == 0 || " $* " == *" $name "* ]]; then
      fetch "$name" "$version" "$sha" "$url" "$archive"
    fi
  done < "$manifest"
done
