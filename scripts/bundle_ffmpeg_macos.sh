#!/bin/bash
set -euo pipefail
media=$1
res=$2
root="$(cd "$(dirname "$0")/.." && pwd)"
[[ -x "$media/ffmpeg" ]] || { echo "Run scripts/build-media.sh first" >&2; exit 1; }
[[ ! -d "$res/lib" ]] || { echo "Legacy Homebrew libraries found. Use a fresh build directory."; exit 1; }
"$root/scripts/check-media.sh" "$media/ffmpeg"
mkdir -p "$res/models" "$res/notices"
cp "$media/ffmpeg" "$res/ffmpeg"
cp "$media/notices/"* "$res/notices/"
cp "$root/third_party/DeepFilterNet/models/DeepFilterNet3_onnx.tar.gz" "$res/models/"
cp "$root/third_party/DeepFilterNet/LICENSE-MIT" "$res/notices/DeepFilterNet.txt"
cp "$root/third_party/JUCE/LICENSE.md" "$res/notices/JUCE.md"
cp "$root/docs/third-party.md" "$res/notices/"
python3 "$root/scripts/rust-notices.py" "$res/notices/Rust-dependencies.txt"
/usr/libexec/PlistBuddy -c 'Set :LSMinimumSystemVersion 13.0' "$res/../Info.plist" 2>/dev/null ||
    /usr/libexec/PlistBuddy -c 'Add :LSMinimumSystemVersion string 13.0' "$res/../Info.plist"
