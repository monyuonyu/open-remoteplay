#!/bin/sh
# Builds the part of FFmpeg that the desktop app needs, to be linked into it:
# so it runs without FFmpeg, or with another version of it, on the computer.
#   tools/build_ffmpeg.sh FOLDER   then  PKG_CONFIG_PATH=FOLDER/lib/pkgconfig cmake ...
set -eu
version=8.0.1
sum=05ee0b03119b45c0bdb4df654b96802e909e0a752f72e4fe3794f487229e5a41
prefix=$1
mkdir -p "$prefix"
prefix=$(cd "$prefix" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
curl -fsSL --retry 5 --retry-all-errors -o ffmpeg.tar.xz "https://ffmpeg.org/releases/ffmpeg-$version.tar.xz"
echo "$sum  ffmpeg.tar.xz" | shasum -a 256 -c -
tar xf ffmpeg.tar.xz
cd "ffmpeg-$version"
if [ "$(uname)" = Darwin ]; then
  hardware="--enable-videotoolbox --enable-hwaccel=hevc_videotoolbox,h264_videotoolbox"
  cores=$(sysctl -n hw.ncpu)
else
  hardware="--enable-vaapi --enable-hwaccel=hevc_vaapi,h264_vaapi"
  cores=$(nproc)
fi
# Only what's free under the LGPL is in it.
# shellcheck disable=SC2086
./configure --prefix="$prefix" --enable-static --disable-shared --enable-pic --disable-everything --disable-autodetect \
  --disable-programs --disable-doc --disable-network --disable-avdevice --disable-avformat --disable-avfilter \
  --disable-swscale --disable-swresample --enable-decoder=hevc,h264 $hardware || { tail -30 ffbuild/config.log; exit 1; }
make -j"$cores"
make install
cp COPYING.LGPLv2.1 "$prefix/"
