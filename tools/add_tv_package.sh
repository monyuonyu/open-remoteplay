#!/bin/bash
# Fire TV 用のパッケージを、作って、下書きのリリースに足す。
set -euo pipefail
cd "$(dirname "$0")/.."
version=$(cat VERSION)
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
[ "$(gh release view "v$version" --json isDraft -q .isDraft)" = true ] || { echo "v$version は下書きではない" >&2; exit 1; }
made=$work/open-remoteplay-$version-firetv.vpkg
tools/make_tv_package.sh "$work"
gh release download "v$version" -p SHA256SUMS -D "$work"
(cd "$work" && grep -v firetv SHA256SUMS > sums || true; sha256sum "$(basename "$made")" >> sums; mv sums SHA256SUMS)
gh release upload "v$version" "$made" "$work/SHA256SUMS" --clobber
