#!/bin/bash
set -euo pipefail
export MACOSX_DEPLOYMENT_TARGET=13.0
root="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$root/build/media"
cd "$root/build/media"
fetch() {
    local file=${1##*/}
    if [[ ! -f $file ]]; then
        curl -fLSs "$1" -o "$file.part"
        mv "$file.part" "$file"
    fi
    echo "$2  $file" | shasum -a 256 -c -
}
fetch https://ffmpeg.org/releases/ffmpeg-7.1.6.tar.xz d1406dea139dba8b99409d78222272fe25fe30cc5dad7e11c70874f45e4ed17f
fetch https://downloads.sourceforge.net/project/lame/lame/3.100/lame-3.100.tar.gz ddfe36cab873794038ae2c1210557ad34857a4b6bdc515785d1da9e175b1da1e
fetch https://ftp.osuosl.org/pub/xiph/releases/opus/opus-1.5.2.tar.gz 65c1d2f78b9f2fb20082c38cbe47c951ad5839345876e46941612ee87f9a7ce1
work=$(mktemp -d "$PWD/work.XXXXXX")
cd "$work"
prefix="$work/local"
jobs=${JOBS:-8}
tar xf ../lame-3.100.tar.gz
tar xf ../opus-1.5.2.tar.gz
tar xf ../ffmpeg-7.1.6.tar.xz
(cd lame-3.100 && ./configure --prefix="$prefix" --disable-shared --disable-frontend --build="$(uname -m | sed s/arm64/aarch64/)-apple-darwin" && make -j"$jobs" && make install)
(cd opus-1.5.2 && ./configure --prefix="$prefix" --disable-shared --disable-extra-programs --disable-doc && make -j"$jobs" && make install)
export PKG_CONFIG_LIBDIR="$prefix/lib/pkgconfig"
(cd ffmpeg-7.1.6 && ./configure --prefix="$prefix" --disable-autodetect --disable-network --disable-doc --disable-debug --disable-ffplay --disable-ffprobe --disable-gpl --disable-nonfree --enable-zlib --enable-videotoolbox --enable-libopus --enable-libmp3lame --extra-cflags="-I$prefix/include" --extra-ldflags="-L$prefix/lib" && make -j"$jobs" ffmpeg)
mkdir notices
cp ffmpeg-7.1.6/COPYING.LGPLv2.1 notices/FFmpeg-LGPL.txt
cp lame-3.100/COPYING notices/LAME-LGPL.txt
cp opus-1.5.2/COPYING notices/Opus.txt
cp "$root/scripts/build-media.sh" .
cp build-media.sh notices/
tar czf media-source.tar.gz build-media.sh -C .. lame-3.100.tar.gz opus-1.5.2.tar.gz ffmpeg-7.1.6.tar.xz
cp ffmpeg-7.1.6/ffmpeg media-source.tar.gz ..
cp -R notices ..
