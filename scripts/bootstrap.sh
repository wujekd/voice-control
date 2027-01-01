#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
juce=third_party/JUCE
df=third_party/DeepFilterNet
if [[ ! -e "$juce/.git" ]]; then
    git clone --depth 1 --branch 8.0.13 https://github.com/juce-framework/JUCE.git "$juce"
fi
[[ $(git -C "$juce" rev-parse HEAD) == 7c9d3783b127263d72bb65fe0a7e2dc8a02a7ac2 ]] || { echo 'Expected JUCE 8.0.13'; exit 1; }
# Seed the submodule with the project's one local commit over upstream v0.5.6.
if [[ ! -e "$df/.git" ]]; then
    git submodule init -- "$df"
    git clone --no-checkout --depth 1 --branch v0.5.6 https://github.com/Rikorose/DeepFilterNet.git "$df"
fi
git -C "$df" fetch "$PWD/scripts/deepfilter.bundle" HEAD
git submodule update --init --no-fetch -- "$df"
