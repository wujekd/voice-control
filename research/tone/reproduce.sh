#!/bin/bash
# Run from the repository root with a Release build in build/rc.
set -eu
mkdir build/tone-replay
cd build/tone-replay
src=../../research/tone
c++ -O3 -std=c++17 -I../../core "$src/denoise.cpp" ../rc/libvc_denoise.a ../rc/libvc_core.a ../rc/rust-target/aarch64-apple-darwin/release/libdeepfilter.a -liconv -o denoise
python3 "$src/prepare.py"
# Instrument a separate copy of YIN to export the voiced distribution.
cat > distribution.cpp <<'CPP'
#include "WavIo.h"
#include <iostream>
CPP
sed '/std::sort(f0s.begin(), f0s.end());/a\
    for(auto x:f0s)std::cout<<x<<" ";
' ../../core/PitchDetector.cpp >> distribution.cpp
cat >> distribution.cpp <<'CPP'
int main(int,char** argv){
    std::string id=argv[1];
    if(!vc::PitchDetector::detectFundamental(vc::readWav(id+"-den.wav")).valid)
        vc::PitchDetector::detectFundamental(vc::readWav(id+".wav"));
}
CPP
for name in distribution.cpp "$src/render.cpp"; do
    c++ -O3 -std=c++17 -I../../core "$name" ../rc/libvc_core.a -o "$(basename "$name" .cpp)"
done
xargs -P 4 -n1 sh -ec './distribution "$0" > "$0.pitch"; for m in old wide new; do ./render "$0" "$m"; done' < keys
python3 -B "$src/report.py"
python3 -B "$src/metrics.py"
