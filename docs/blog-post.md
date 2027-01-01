> **Historical draft.** This describes the earlier streaming prototype. See the [audio processing guide](audio-processing-architecture.md) for the current desktop implementation.

# The Idea

Cleaning up voice audio usually means opening a DAW, hunting for the right plugins, dialing in an EQ curve, a compressor, a de-esser, a limiter, and a noise-reduction pass, then rendering and muxing the result back into your video. That's a lot of ceremony for a talking-head clip or a podcast episode.

Most one-click "enhance voice" tools go the other way: a single black-box button, no control, and noise reduction that smears the voice into something underwater.

The middle ground is a fixed, opinionated voice chain that already knows the right stage order, sets its own parameters from the actual audio, and still lets you steer the few things that matter — how much noise to remove, how hard to push it, and the tone. You drop in a file, hear the cleaned voice within a second of pressing play, add backing music if you want, and export.

# The System

Voice Control is a desktop app for cleaning up voice in videos and recordings. It loads a video or audio file, extracts the voice, runs it through a neural denoiser and a full mastering-style chain, previews everything live, and exports either enhanced audio or the original video with the new audio muxed back in.

<!-- Planned illustration: system overview (images/gui.png) -->

The DSP is portable C++ with zero platform dependencies (`core/`, namespace `vc`), reusable from the CLI, the GUI, or a backend. The desktop app is JUCE and is pure glue: it owns the decoded audio, drives FFmpeg, turns UI controls into parameters, and calls into the core. The core never depends on JUCE; the UI never reimplements DSP.

```mermaid
flowchart LR
    SRC["Source file<br/>video or audio"] -->|FFmpeg decode| ORIG["original buffer<br/>48 kHz"]
    ORIG --> ANA["Analyse<br/>LUFS, peak, spectrum, pitch"]
    ORIG --> DENO["Background denoise<br/>DeepFilterNet3"]
    ORIG --> BLEND{{"blend<br/>(1-a)·dry + a·denoised"}}
    DENO --> BLEND
    ANA --> CHAIN
    BLEND --> CHAIN["Voice chain<br/>8 stages"]
    CHAIN --> MIX{{"+ backing music"}}
    MIX --> OUT["export<br/>audio or muxed video"]
```

Conceptually the whole result is just:

```
result = VoiceChain( blend(original, denoised, amount) ) + music
```

## Two Chains

There are two implementations of the same chain, same stage order.

`VoiceChain` is the offline, authoritative renderer used by `process()` and export. It can do things live code can't — the loudness stage measures the whole file and applies one exact corrective gain, and the limiter is a zero-latency design (more on that below).

`LiveVoiceChain` is the real-time preview that runs on the audio thread. It's allocation-free, processes block by block, and picks up parameter changes without ever blocking the audio thread — the message thread pushes new `ChainParams` behind a mutex, sets a dirty flag, and the audio thread swaps them in between blocks. Loudness there is a single cached gain measured once off-thread rather than the offline two-pass, and the limiter is a causal look-ahead version that adds a little latency.

So you get an accurate live preview, and export is bit-for-bit the offline chain rather than a recording of the preview.

## Noise Reduction

Noise reduction runs DeepFilterNet3 natively, in-process, through the project's Rust `deep_filter` C API — no Python at runtime, no shelling out to a preprocessing tool.

<!-- Planned illustration: denoise streaming (images/denoise.png) -->

The naive approach is to denoise the whole file at load and make you wait. Instead a background worker (`DenoiseStreamer`) denoises progressively, hop by hop (480 samples at 48 kHz), and prioritizes whichever region the playhead is in. You press play, the worker jumps to the playhead, and denoise engages within a moment — it runs faster than real time, so it stays ahead of playback and backfills the rest of the file behind you.

```mermaid
sequenceDiagram
    participant UI as Playback
    participant DS as DenoiseStreamer
    participant DFN as DeepFilterNet3

    UI->>DS: setPlayheadFrame(f)
    DS->>DS: nextHopToFill near f
    DS->>DFN: processHop(480 samples)
    DFN-->>DS: denoised hop
    DS->>DS: mark hop valid (atomic, release)
    UI-->>DS: read denoised[hop] (acquire)
    Note over DS: backfill remaining hops when idle
```

A few details that make it actually work:

- **Per-hop validity.** Each hop has an atomic flag published with release / read with acquire, so playback only ever blends in a hop once every one of its samples is visible — no torn reads across the thread boundary.
- **Lookahead compensation.** DeepFilterNet3 has 3 hops (30 ms) of algorithmic lookahead. Denoised hop `g` is produced by feeding input hop `g + 3`, which keeps the denoised signal time-aligned with the dry signal. Without that, partial-blend amounts would comb-filter. The 3-hop figure was measured, not guessed (`tests/DenoiseCalib.cpp`).
- **Seek warmup.** After a jump, a handful of hops are fed and discarded to flush the model's internal buffers and let its normalization re-adapt, so you don't hear a swell where you landed.
- **On-disk cache.** When the full-file pass finishes, the denoised audio is written to disk. Reload the same file and denoising is skipped entirely.

Denoising isn't a stage in the chain — the denoised buffer is produced out of band, then blended with the dry original *before* the chain runs. The noise-reduction slider is that blend amount (with a slight perceptual curve), so 0 is the raw file and 1 is fully denoised, and everything between is a real crossfade you can hear move.

## Deciding the EQ

The chain sets its own EQ. At load, the app computes a long-term average spectrum of the whole file (Welch's method — averaged overlapping windowed FFTs) and derives a wide corrective curve from it: shelves and broad bells only, no surgical notches. It balances the low, low-mid, presence, and air regions against the speech core band, favouring low-end control.

Two things make it smarter than a fixed curve:

- **Pitch tracking.** A detected voice fundamental (F0) moves the low shelf and low-mid bell to track the actual speaker instead of assuming a male range. If pitch detection fails or it isn't speech, it falls back to fixed frequencies.
- **Noise awareness.** Once the denoised profile is ready, the EQ is recomputed from the *denoised* voice so it targets vocal correction, while the *dry* spectrum constrains boosts that would otherwise amplify background noise when you pull the noise slider down.

On top of that sits a manual tone control (warm ↔ natural ↔ crisp), applied as offsets over the auto-EQ.

## The Chain Itself

Eight stages, fixed order:

```mermaid
flowchart LR
    IN["blended input"] --> PG["pre-gain<br/>calibrate + intensity"]
    PG --> HP["high-pass<br/>rumble"]
    HP --> EQ["EQ<br/>auto + tone"]
    EQ --> FC["fast comp<br/>peak control"]
    FC --> GC["glue comp<br/>density"]
    GC --> DE["de-esser<br/>sibilance"]
    DE --> LN["loudness<br/>LUFS target"]
    LN --> LM["limiter<br/>ceiling"]
```

Three of the stages:

**De-esser.** Split-band: the signal is split at ~6 kHz where `high = x − lowpass(x)`, so the bands sum back to the original exactly when nothing is being reduced. Only the sibilance band gets ducked, so de-essing never dulls the body of the voice. The detector is stereo-linked so the image stays put.

**Loudness.** Proper LUFS normalization following ITU-R BS.1770 / EBU R128 — K-weighting, 400 ms blocks at 75% overlap, absolute and relative gating. Offline it's two-pass: measure the whole file, apply one gain. Live it's a single cached gain derived from the measured integrated loudness, so the preview lands on the same target without a second pass.

**Limiter.** The offline limiter is a zero-latency brick wall. It computes a per-sample gain that never exceeds what the ceiling allows, then slew-limits that gain both forward (release) *and backward* (attack) — the backward pass lets gain start dropping before a peak arrives, so the ceiling is mathematically guaranteed with no added latency and no clicks. The live version can't see the future, so it uses a causal look-ahead limiter with a small latency instead.

## Backing Music

There's a simple one-lane music timeline — not a DAW. You drop in clips and get start time, drag positioning, edge resizing, slip, gain, and fade in/out, all drawn and edited directly on the waveform.

<!-- Planned illustration: music timeline (images/timeline.png) -->

The voice lane above it draws a blend of the dry and denoised waveform peaks that follows the noise-reduction slider, so the picture tracks what you actually hear as you move it.

There's also a sidechain ducker (voice keys the music down) with a look-ahead delay so the duck starts just before the voice transient, and a blend that morphs from full-band ducking to mid-band-only — a dynamic-EQ-style duck that lets the music's lows and highs through. It isn't wired into the main flow yet.

## Export

FFmpeg is kept behind a thin wrapper so the core stays codec-free. Decode goes to a 48 kHz float WAV; on export, an audio source is transcoded to whatever the output extension implies, and a video source has its video stream copied untouched with the freshly rendered audio muxed in. Export waits for the full-file denoise pass to finish first, then runs the authoritative offline chain — so what you export is exact, not a capture of the live preview.

## What Exists Now

- Load video or audio, extract and preview the voice
- Native in-process DeepFilterNet3 denoise, streamed playhead-first, with an on-disk cache
- Live blend between original and denoised
- Full eight-stage voice chain with self-tuning, pitch-aware, noise-aware auto-EQ
- Real-time preview with a live spectrum and gain-reduction meters
- One-lane music timeline with per-clip gain and fades
- Export to audio, or mux back into the source video
- Portable C++ core reusable from a CLI, plus a JUCE desktop build packaged for macOS

Next:
- wire up music ducking
- broaden platform support beyond macOS
