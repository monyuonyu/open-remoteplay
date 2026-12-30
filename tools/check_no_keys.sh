#!/bin/bash
# Fire TV 用のパッケージに、登録の鍵が入っていないことを確かめる。開けなければ失敗にする。
set -euo pipefail
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
tar --zstd -xf "$1" -C "$work"
[ -n "$(find "$work" -name '*.so' -print -quit)" ] || { echo "パッケージの中身が思ったものと違う" >&2; exit 1; }
if [ -n "$(find "$work" -name setup -print -quit)" ] || grep -rqaE '^(regist|session)-key: [0-9a-f]{4}' "$work"; then
    echo "登録の鍵が入っている" >&2; exit 1
fi
