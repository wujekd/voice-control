#!/bin/bash
set -euo pipefail
binary=$1
otool -L "$binary" | awk 'NR > 1 && $1 !~ /^\/usr\/lib\/|^\/System\/Library\// {print "Unexpected library", $1; exit 1}'
otool -l "$binary" | awk '$1=="minos" {found=1; if ($2+0 > 13) bad=1} END {exit (!found || bad)}'
config=$("$binary" -version)
[[ "$config" == *--disable-gpl* && "$config" == *--disable-nonfree* && "$config" != *--enable-gpl* && "$config" != *--enable-nonfree* ]]
encoders=$("$binary" -hide_banner -encoders)
for codec in libmp3lame libopus aac flac h264_videotoolbox; do
    grep -qw "$codec" <<<"$encoders" || { echo "Missing encoder $codec"; exit 1; }
done
