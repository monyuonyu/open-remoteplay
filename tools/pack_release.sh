#!/bin/bash
# CI が作ったものを、配る名前と形にそろえる。使い方: tools/pack_release.sh 受け取った所 出す所
set -euo pipefail
cd "$(dirname "$0")/.."
made=$(realpath "$1"); mkdir -p "$2"; out=$(realpath "$2")
name=open-remoteplay-$(cat VERSION)
papers=(LICENSE LICENSES THIRD-PARTY.md README.md README.ja.md)

computer() {  # 名前 受け取ったもの 縮め方
    local folder=$out/$name-$1
    rm -rf "$folder"; cp -r "$made/$2" "$folder"
    cp -r "${papers[@]}" "$folder/"
    [ "$1" = windows-x64 ] || chmod +x "$folder/open-remoteplay"* 2>/dev/null || true
    if [ "$3" = zip ]; then (cd "$out" && zip -qry "$name-$1.zip" "$name-$1")
    else tar -C "$out" -czf "$out/$name-$1.tar.gz" "$name-$1"; fi
    rm -rf "$folder"
}
computer windows-x64 open-remoteplay-Windows zip
computer macos-arm64 open-remoteplay-macOS zip
computer linux-x64 open-remoteplay-Linux tar
cp "$made"/open-remoteplay-ios/*.ipa "$out/$name-ios-unsigned.ipa"
apk=$(ls "$made"/open-remoteplay-android/*.apk 2>/dev/null || true)
if [ -n "$apk" ]; then cp "$apk" "$out/$name-android.apk"
else echo "署名した APK がない（鍵が登録されていない）ので、Android は入れない" >&2; fi
(cd "$out" && sha256sum "$name"-* > SHA256SUMS)
ls -l "$out"
