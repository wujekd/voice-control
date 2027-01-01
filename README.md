# Voice Control

Voice Control is a desktop tool for cleaning up voice audio in videos and
recordings, then exporting a polished result.

It is aimed at creators who want a fast workflow for talking-head videos,
voiceovers, courses, podcasts, reels, and similar content without opening a full
DAW or video editor.

## What It Does

- Loads video or audio files.
- Extracts and previews the voice track.
- Runs DeepFilterNet3 during loading and caches the denoised audio for reuse.
- Lets you smoothly blend between the original and denoised audio.
- Applies a voice cleanup chain:
  - high-pass filtering;
  - auto-EQ;
  - tone shaping;
  - compression;
  - de-essing;
  - loudness normalization;
  - limiting.
- Adapts the Tone low shelf to the recording's pitch and compensates for
  compression as Intensity changes.
- Shows a live spectrum, gain-reduction meters and a waveform that responds
  to Intensity and Noise Reduction. Bypass shows the original signal.
- Adds backing music on a simple timeline.
- Supports multiple music clips with:
  - start time;
  - drag positioning;
  - edge resizing;
  - volume;
  - fade in;
  - fade out.
- Exports enhanced audio, or muxes enhanced audio back into the original video.

## Release target

Version 0.1.1 targets Apple Silicon Macs running macOS 13 or later.
The desktop app bundles its media helper and DeepFilterNet3 model.
Keep original format copies video and replaces the audio. Choosing MP4
explicitly encodes H.264 with VideoToolbox and AAC audio. WebM uses Opus.
The app confirms replacement of existing exports and refuses to replace
the source recording or a backing track. The CLI refuses existing outputs.

## Project Layout

```text
core/          Portable voice DSP engine
desktop-juce/  JUCE desktop app
video/         FFmpeg wrapper for extract/export
app/           CLI entry point
tests/         DSP, export, media and denoising checks
research/      Noise-removal and Tone experiments and listening tools
```

## Build and test on Apple Silicon

Install Xcode command line tools, CMake, Python 3, pkg-config, an official
Rust toolchain (tested with Rust 1.95.0) and cargo-c. Use the official Rust
standard library to avoid linking Homebrew runtime objects built for a
newer macOS. Run these commands from the repository root in a normal
macOS login session with VideoToolbox access.

```sh
scripts/bootstrap.sh
scripts/build-media.sh
cmake -S . -B build/rc -DCMAKE_BUILD_TYPE=Release
cmake --build build/rc -j 6 --target voice-control-app voice-control vc-dsp-tests vc-export-tests vc-denoise-smoke
ctest --test-dir build/rc --output-on-failure
```

Bootstrap pins JUCE 8.0.13 and imports the project's DeepFilterNet commit
from scripts/deepfilter.bundle over upstream v0.5.6. Use bootstrap before
submodule updates on a fresh checkout. The bundle contains Cargo.lock
and the C API threshold and mask changes. Inspect the patch with
`git -C third_party/DeepFilterNet show HEAD`.

The media build verifies the FFmpeg, LAME and Opus source checksums and
creates build/media/media-source.tar.gz. Use a fresh build directory
when migrating from the previous Homebrew bundle.

The app is built at
`build/rc/voice-control-app_artefacts/Release/Voice Control.app`.
The tests cover DSP behavior, atomic export replacement, media round trips
and native denoising with the model from the app. The test clip is one
second of generated black frames and a sine tone.

## Distribution

After release approval, `scripts/package-macos.sh build/rc voicecontrol-notary`
signs a staging copy, repeats the tests, includes the matching codec sources,
creates a signed DMG in dist, submits it to Apple, staples the accepted ticket
and checks Gatekeeper. This requires a Developer ID Application certificate
and a notarytool keychain profile. It refuses to overwrite an existing DMG.
Distribute the complete image with its source archive and notices.

Before public distribution verify the applicable JUCE licensing terms and
model rights. Test on a clean macOS 13 Mac without development dependencies,
including playback, export, saving and reopening a project, and long files.

## CLI Usage

The CLI can process a video with the portable voice chain:

```sh
PATH="$PWD/build/media:$PATH" ./build/rc/voice-control input.mp4 output.mp4 balanced natural
```

Presets:

```text
light | balanced | strong
```

Tone:

```text
natural | warm | crisp
```

## DSP documentation and research

The [audio processing guide](docs/audio-processing-architecture.md) covers
the preview and export paths, controls and analysis cache. The
[Tone evaluation](research/tone/README.md) includes the measured results
and instructions for reproducing the listening comparison. Recordings and
generated reports stay under the ignored `build/` directory.

### Denoise research

Noise-removal experiments live in:

```text
research/noise_removal
```

To review the DeepFilterNet3 experiments in a browser, run

```sh
python3 research/noise_removal/tools/listening_review/server.py \
  --experiment research/noise_removal/experiments/denoise_deepfilternet
```

Then open:

```text
http://127.0.0.1:8765
```

## Licensing

See [third-party notices](docs/third-party.md). This repository does not
grant a license to the application's own source code.
