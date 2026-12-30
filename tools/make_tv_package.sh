#!/bin/bash
# 配る Fire TV 用のパッケージを作る。コミットしたものだけを、名前の出ない場所へ写して作る。
# 前のビルドの残り物も、手元のパスも入らない。使い方: tools/make_tv_package.sh 出す所
set -euo pipefail
cd "$(dirname "$0")/.."
root=$PWD; mkdir -p "$1"; out=$(realpath "$1")
[ -z "$(git status --porcelain --untracked-files=no)" ] || { echo "コミットしていない変更がある" >&2; exit 1; }
place=/var/tmp/open-remoteplay-build
rm -rf "$place"; mkdir "$place"; trap 'rm -rf "$place"' EXIT
git archive HEAD | tar -x -C "$place"
for part in mbedtls opus; do rsync -a --exclude .git "$root/third_party/$part/" "$place/third_party/$part/"; done
for part in app native; do cp -a "$root/$part/node_modules" "$place/$part/"; done
TV=none "$place/tools/tv.sh" build
package=$place/app/build/armv7-release/remoteplay_armv7.vpkg
tools/check_no_keys.sh "$package"
cp "$package" "$out/open-remoteplay-$(cat VERSION)-firetv.vpkg"
