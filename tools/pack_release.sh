#!/bin/bash
# CI が作ったものを、配る名前と形にそろえる。使い方: tools/pack_release.sh 受け取った所 出す所
set -euo pipefail
cd "$(dirname "$0")/.."
made=$(realpath "$1"); mkdir -p "$2"; out=$(realpath "$2")
name=open-remoteplay-$(cat VERSION)
for system in Windows macOS Linux; do cp "$made/open-remoteplay-$system/$name"-* "$out/"; done  # もう詰めてある
cp "$made"/open-remoteplay-ios/*.ipa "$out/$name-ios-unsigned.ipa"
apk=$made/open-remoteplay-android-release/app-release.apk
if [ -f "$apk" ]; then cp "$apk" "$out/$name-android.apk"
else echo "署名した APK がない（鍵が登録されていない）ので、Android は入れない" >&2; fi
(cd "$out" && sha256sum "$name"-* > SHA256SUMS)
ls -l "$out"
