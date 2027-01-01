---
title: Audio Processing Architecture
date_created: 2026-06-06
last_updated: 2026-06-06
owner: Voice Control
tags: audio, dsp, engine, architecture
---

# Audio Processing Architecture

Comprehensive reference for how Voice Control processes audio: the component
layout, the end-to-end pipeline, every DSP stage, and — the focus — **how
processing decisions are made** (which EQ moves, how much noise reduction, how
loud). Diagrams lead; prose explains.

The DSP is platform-agnostic and lives in [`core/`](../core) (namespace `vc`).
The JUCE desktop app in [`desktop-juce/`](../desktop-juce) is glue: it owns
decoded audio, drives FFmpeg, builds parameters from the UI, and calls into
`vc_core`. The core never depends on JUCE; the UI never reimplements DSP.

---

## 1. System overview

```mermaid
flowchart TB
    subgraph UI["desktop-juce (JUCE UI)"]
        MC["MainComponent<br/>controls → ChainParams"]
        PP["PreviewPlayer<br/>real-time audio thread"]
        SV["SpectrumView / MusicTimeline / DuckView"]
    end
    subgraph ENGINE["ProcessingEngine (glue)"]
        EG["loadMedia / process / exportTo<br/>owns decoded audio + analysis"]
        DS["DenoiseStreamer<br/>background worker"]
        CACHE[("Analysis cache<br/>JSON on disk")]
    end
    subgraph CORE["vc_core (portable DSP)"]
        VC["VoiceChain - offline"]
        LVC["LiveVoiceChain - real-time"]
        EQ["Eq: auto-EQ decisions"]
        SA["SpectrumAnalyzer"]
        DN["Denoiser<br/>DeepFilterNet3 wrapper"]
        DK["Ducker"]
    end
    subgraph EXT["External"]
        FF["FFmpeg<br/>decode / encode / mux"]
        DFN["libdeepfilter<br/>neural model"]
    end

    MC -->|"ChainParams"| EG
    MC -->|"ChainParams"| PP
    EG --> VC --> EQ
    EG --> SA
    EG --> DS --> DN --> DFN
    EG <--> CACHE
    EG -->|"decode/export"| FF
    PP --> LVC --> EQ
    PP --> DK
    PP -.reads denoised buffer.-> DS
    EG --> SV
```

Two things to hold onto from the start:

- **There are two chains.** `VoiceChain` is the offline/authoritative renderer
  (used by `process()` and export). `LiveVoiceChain` is the real-time preview on
  the audio thread. Same stage order; small deliberate differences (§7).
- **Noise reduction is not a chain stage.** The denoised signal is produced
  out-of-band by the neural model, cached, and blended with the dry original
  *before* either chain runs (§3, §5).

---

## 2. End-to-end pipeline

```mermaid
flowchart LR
    SRC["Source file<br/>video or audio"] -->|"FFmpeg decode"| ORIG["original buffer<br/>48 kHz"]
    ORIG --> ANA["Analyse:<br/>LUFS, peak,<br/>dry spectrum, F0,<br/>waveform peaks"]
    ORIG --> DENO["Load-time denoise<br/>DeepFilterNet3"]
    ANA --> EQ0["auto-EQ from<br/>dry spectrum + F0"]
    DENO --> PROF["denoised voice<br/>profile + F0"]
    PROF --> EQ1["noise-aware<br/>auto-EQ"]

    ORIG --> BLEND
    DENO --> BLEND{{"blend<br/>1-a · dry + a · denoised"}}
    EQ1 --> CHAIN
    BLEND --> CHAIN["VoiceChain<br/>8 stages"]
    CHAIN --> MIX{{"+ backing music"}}
    MIX --> OUT["after buffer"]
    OUT -->|"FFmpeg encode/mux"| FILE["exported file"]
```

The whole result is, conceptually:

```
result = VoiceChain( blend(original, denoised, amount) ) + music
```

| Phase | Where | Cost | Notes |
|---|---|---|---|
| Decode | `loadMedia` → FFmpeg | slow | always to 48 kHz WAV via temp file |
| Analyse | `loadMedia` | medium | LUFS, peak, dry spectrum, F0, peaks; cached |
| Denoise | `DenoiseStreamer` | load time | completes before playback or uses cached audio |
| Profile swap | `refreshVoiceProfileFromDenoised` | medium | re-measures spectrum from denoised |
| Render | `process` / `LiveVoiceChain` | fast | blend → chain → music |
| Export | `exportTo` | slow | waits for full denoise, then FFmpeg |

---

## 3. The signal chain (`vc::VoiceChain`)

```mermaid
flowchart LR
    IN["blended input"] --> PG["0 · pre-gain<br/>input calibration"]
    PG --> HP["1 · high-pass<br/>rumble"]
    HP --> EQ["2 · EQ<br/>auto-EQ + tone"]
    EQ --> FC["3 · fast comp<br/>peak control"]
    FC --> GC["4 · glue comp<br/>density"]
    GC --> DE["5 · de-esser<br/>sibilance"]
    DE --> LN["6 · loudness<br/>→ target LUFS"]
    LN --> LM["7 · limiter<br/>ceiling"]
    LM --> OUT["output"]

    classDef adaptive fill:#2d5,stroke:#093,color:#000
    classDef fixed fill:#ddd,stroke:#999,color:#000
    class EQ adaptive
    class PG,HP,FC,GC,DE,LN,LM fixed
```

Defined in [`core/VoiceChain.cpp`](../core/VoiceChain.cpp). Fixed stage order,
processed in place. The green stage uses the recorded spectrum and pitch.
Input calibration and loudness compensation also use whole-file measurements. Each
stage reads its own fields from one `ChainParams` struct
([`core/Presets.h`](../core/Presets.h)) — adding a stage means adding fields, not
changing the chain interface.

The blend step (`blendNoiseReduction`) runs in
[`ProcessingEngine.cpp`](../desktop-juce/ProcessingEngine.cpp) *before* the chain;
music is mixed in *after* (offline) or summed live (preview).

### Stage details

| # | Stage | Class | Key behavior |
|---|---|---|---|
| 0 | pre-gain | inline | `inputCalibrationGainDb`, linear |
| 1 | high-pass | `Biquad` | per channel, `highpassHz` (70–110), Q 0.707 |
| 2 | EQ | `EqSection` | auto-EQ bands + tone bands (§4) |
| 3 | fast comp | `Compressor` | desktop ratio 10, 0.3 ms attack, soft knee — catches peaks |
| 4 | glue comp | `Compressor` | ratio 2.5, 20 ms attack — density/glue |
| 5 | de-esser | `DeEsser` | 5.5 kHz split, Extra S and 3.45 kHz burst control |
| 6 | loudness | `LoudnessNormalizer` | BS.1770 integrated LUFS → target |
| 7 | limiter | `Limiter` | look-ahead, ceiling −1 dBFS |

**Compressor** ([`Compressor.cpp`](../core/Compressor.cpp)): linked peak detector
across channels, static soft-knee curve → dB gain reduction, branch on
attack/release coefficient, smoothed envelope. Two instances in series.

The **De-ess knob** ranges from 0% to 200% and defaults to 100%. It controls all three stages in [DeEsser.cpp](../core/DeEsser.cpp).
The split band responds to high-frequency level and its share of the whole signal.
Extra S handles sustained sibilance. A bell centred at 3.45 kHz reduces sharp
consonants by up to 5 dB at 100% or 10 dB at 200% when upper-mid energy dominates and rises quickly above
its 35 ms baseline. This stage releases in 18 ms.

The **Output knob** defaults to 50% and interpolates in dB. At 0% the output gain cancels input
calibration while retaining Intensity makeup. At 100% the desktop app targets −18 LUFS
before limiting. [LoudnessNormalizer.cpp](../core/LoudnessNormalizer.cpp) uses
K-weighting, 400 ms blocks with a 100 ms hop, a −70 LUFS absolute gate and a
−10 LU relative gate. Export measures the processed voice and caps the correction
at ±30 dB. Preview estimates the reference from cached measurements.

**Limiter** ([`Limiter.cpp`](../core/Limiter.cpp)): computes desired per-sample
gain to hold the linked peak under the ceiling, then a forward pass (release rate
limit) and backward pass (attack rate limit) so gain dips *ahead* of a peak.

---

## 4. The EQ decision engine (the heart of "how decisions are made")

[Eq.cpp](../core/Eq.cpp) calculates a fixed corrective curve for each source.

### 4.1 What gets measured

The whole-file spectrum uses overlapping 4096-sample Hann windows. Each band is
measured as average power per bin relative to the speech core. Narrow bands
containing a vocal harmonic can naturally sit well above that broad average.
The pitch estimate F0 is clamped to 80–300 Hz for the layout.

| Band | Known pitch | Fallback |
|---|---|---|
| Speech core | max(300, 1.5 × F0) to 3500 Hz | 300–3000 Hz |
| Body | 0.6–1.4 × F0 | 60–200 Hz |
| Low mids | 1.8–3.5 × F0 | 200–450 Hz |
| Warmth | 160–315 Hz | same |
| Clarity | 2500–5000 Hz | same |
| Articulation | 1250–2500 Hz | same |
| Presence | 3000–6000 Hz | same |
| Treble | 5000–10000 Hz | same |
| Air | 8000–14000 Hz | same |

### 4.2 Low and low-mid decisions

Body between +10 and +15 dB relative to the speech core needs no change.
Excess body receives up to 5 dB of shelf attenuation. Thin voices can receive
a bell boost up to 3 dB at F0 when pitch is known and both profiles contain
usable bass. The boost tapers off as F0 moves from 160 to 250 Hz to avoid
boosting the low mids. The manual high-pass remains active.

The low-mid bell cuts up to 5 dB when low mids exceed both the core by 7 dB
and articulation by 14.5 dB. It centres on 2.5 × F0 (250–900 Hz), or 320 Hz
without pitch. When reduced clarity coincides with excessive warmth, a bell at
310 Hz can remove up to 2.4 dB. Only the stronger low-mid correction is used.

### 4.3 Noise-aware EQ and peak history

Both the dry and denoised profiles must support a boost. The single-spectrum
path uses the same rules with one profile. On recordings of at least ten
seconds, the analysis also counts 100 ms blocks peaking within 1 dB of the
original file maximum. A recurring ceiling can indicate prior limiting. From
1% to 4% of blocks, automatic boosts and the associated 310 Hz cut fade to zero.
Other corrective cuts and manual Tone remain available. This heuristic can
also respond to unusually steady material.

### 4.4 Clarity and treble

A broad 2.8 kHz bell adds up to 3 dB when clarity falls below −11 dB and
presence below −12 dB relative to the speech core. The lift tapers out if
the profiles disagree by 6 dB or the clarity band is essentially empty.
Strong presence can instead trigger a 4 kHz cut. Excess treble or air can
trigger a shelf cut at 5.5 or 8 kHz. Automatic shelf boosts are disabled.

### 4.5 Tone (independent user character)

`fullEqBands()` appends Tone after Auto-EQ. Warm boosts body and softens
the top end. Crisp trims bass and adds air. Neutral adds no bands.
`toneAmountBands(amount, pitchHz)` places the low shelf at 1.2 times the
recording’s median voiced pitch, capped at 360 Hz. Warm uses a 180 Hz floor
and Crisp uses 220 Hz. Unreliable estimates use those floors. See the
[Tone evaluation](../research/tone/README.md) for measurements and thresholds.

### 4.6 Strength

The desktop app stores the corrective bands at strength 0.6 when it analyses
the voice. Tone and the manual low-frequency controls adjust this fixed curve.
Intensity changes the dynamics detectors and output makeup while leaving EQ fixed.

### 4.7 Voice fundamental (F0) detection

`vc::PitchDetector::detectFundamental` ([`core/PitchDetector.cpp`](../core/PitchDetector.cpp))
estimates the speaking pitch that drives the pitch-adaptive layout in §4.1. It
runs **YIN** per frame (difference function → cumulative mean normalized
difference → absolute threshold → parabolic interpolation) and takes the
**median F0 over voiced frames**. Frames more than 35 dB below the recording
RMS are excluded so quiet periodic residue in pauses cannot set the pitch. The CMND step plus the median make it resistant
to the octave jumps that fool raw autocorrelation/FFT-peak detection.

`ProcessingEngine` estimates F0 from the **dry** signal at load as a stop-gap,
then re-estimates from the **denoised (speech-only)** buffer once the background
pass finishes — mirroring how the auto-EQ source spectrum is upgraded. The result
is cached (`voiceFundamentalHz`, analysis cache v7). Low-confidence files (music,
noise) yield `valid = false`, leaving F0 at 0 and the auto-EQ on its fixed
fallback layout.

---

## 5. Noise reduction (blend) and the denoiser

```mermaid
flowchart TB
    subgraph BG["DenoiseStreamer worker thread"]
        SRC["original 48 kHz"] --> MONO["downmix to mono"]
        MONO --> HOPS["hop-by-hop<br/>480 samples each"]
        HOPS --> DFN["Denoiser → DeepFilterNet3"]
        DFN --> DBUF["denoised buffer<br/>+ per-hop valid flags"]
    end
    DBUF --> BLEND
    SRC --> BLEND{{"blend per sample:<br/>(1−wet)·dry + wet·den"}}
    SLIDER["NR control 0–100%"] --> MAP["noiseReductionControlToBlend<br/>wet = pow(s, 0.74)"] --> BLEND
    BLEND --> CHAIN["to VoiceChain"]
```

- The control percentage is bent through `noiseReductionControlToBlend(s) =
  s^0.74` so the dial reaches the useful range earlier; endpoints preserved.
- **This amount is currently 100 % user-chosen** — nothing measures the signal to
  set it. That's the gap the planned auto-dial fills (§10).
- [`DenoiseStreamer.cpp`](../core/DenoiseStreamer.cpp) compensates for the
  model’s three-hop lookahead to keep the two signals aligned. The desktop
  loader waits for the full recording before enabling playback.
- DeepFilterNet3 runs at 48 kHz mono, 480-sample hops, near-unlimited attenuation
  (`attenLimDb = 100`).

```mermaid
stateDiagram-v2
    [*] --> Loading
    Loading --> DryProfile: decode + analyse
    DryProfile --> Denoising: streamer.start()
    note right of DryProfile
        auto-EQ from dry spectrum
        voiceProfileUsesDenoised_ = false
    end note
    Denoising --> DenoisedProfile: full pass complete<br/>refreshVoiceProfileFromDenoised()
    note right of DenoisedProfile
        spectrum re-measured from denoised
        noise-aware auto-EQ active
        voiceProfileUsesDenoised_ = true
    end note
    DenoisedProfile --> [*]
```

---

## 6. Parameter derivation (UI controls → ChainParams)

```mermaid
flowchart TB
    NR["Noise Reduction %"] --> P_NR["noiseReductionAmount"]
    TONE["Tone slider"] --> P_TONE["toneAmount"]
    INT["Intensity %"] --> AI["applyIntensity"]
    AI --> P_DRIVE["intensityDriveDb = −6 + 14·s"]
    ANALYSIS["Voice analysis at strength 0.6"] --> AEQ["Stored corrective bands"]
    LUFS["inputLufs at load"] --> CAL["computeCalibrationGainDb"]
    CAL --> P_CAL["inputCalibrationGainDb<br/>= clamp(−24 − inputLufs, −18, +18)"]
    AEQ --> P_BANDS["autoEqBands"]
    BASE["fixedVoiceCleanupParams"] --> OUT["ChainParams"]
    P_NR --> OUT
    P_TONE --> OUT
    P_DRIVE --> OUT
    P_CAL --> OUT
    P_BANDS --> OUT
    DEESS["de-ess sliders"] --> OUT
    COMP["comp sliders"] --> OUT
```

`buildParams()` in [`MainComponent.cpp`](../desktop-juce/MainComponent.cpp)
starts from `fixedVoiceCleanupParams()` and overlays the live control values.

- **Calibration**: the file is trimmed toward `targetPreChainLufs = −24 LUFS`
  (clamped ±18 dB) so the fixed-threshold compressors behave consistently
  regardless of how hot the source was.
- **Intensity** shifts the compressor and split-band de-esser thresholds and
  scales the Extra S power detector. The detector drive is −6 + 14 × s dB
  for a normalized intensity s. Audio pre-gain remains fixed. The two calibration
  renders use 10% and 100% Intensity at the default noise reduction blend. Their
  loudness difference provides interpolated makeup after dynamics. Output Matching
  blends that compensated level toward −18 LUFS before limiting. The timeline
  interpolates gain-compensated peaks and RMS between the two measurements.
  RMS shapes the turquoise gradient, which brightens as Intensity rises.
  Bypass uses the original recording’s peaks and RMS in grey.
- **Auto-EQ** uses the stored voice profile. A denoised profile enables the
  noise-aware analysis.
- Presets (`Light/Balanced/Strong`) preset highpass, comp threshold/ratio,
  target LUFS, and de-esser aggressiveness.

---

## 7. Offline vs live chain

```mermaid
flowchart LR
    subgraph OFF["VoiceChain (offline / export)"]
        O1["block = whole file"] --> O2["Loudness:<br/>BS.1770 two-pass"] --> O3["Limiter:<br/>2-pass look-ahead"]
    end
    subgraph LIVE["LiveVoiceChain (preview)"]
        L1["block-by-block,<br/>allocation-free"] --> L2["Loudness:<br/>single cached gain"] --> L3["LiveLimiter:<br/>causal look-ahead latency"]
    end
```

Same stage order, deliberate differences
([`LiveVoiceChain.h`](../core/LiveVoiceChain.h)):

| Aspect | Offline `VoiceChain` | Live `LiveVoiceChain` |
|---|---|---|
| Granularity | whole buffer | per audio block, no allocation |
| Loudness | exact two-pass measure → gain | gain from cached calibration endpoints and target |
| Limiter | offline two-pass | causal `LiveLimiter` (adds latency) |
| Params | passed to `prepare` | pushed lock-light from message thread |
| Used by | `process()`, `exportTo()` | `PreviewPlayer` audio callback |

Preview estimates loudness from two `measureChainLoudness()` passes at load.
Export measures the current processed signal before applying gain. Both paths
apply the limiter after the loudness stage.

---

## 8. Backing music and ducking

```mermaid
flowchart LR
    CLIPS["music clips<br/>gain + fades + offset"] --> REND["render mix"]
    VOICE["processed voice"] -->|"sidechain key"| DUCK
    REND --> DUCK["Ducker"]
    DUCK --> SUM{"{+ voice"}}
    SUM --> OUTM["preview output"]
```

`Ducker` ([`Ducker.h`](../core/Ducker.h)) is a sidechain ducker: the voice keys
the music down. A look-ahead delay on the music lets the duck start just before
the voice transient. `blend` morphs full-band ducking (0) → mid-band-only
(250 Hz–4 kHz) ducking (1), so at blend 1 the music's lows and highs pass through
(dynamic-EQ-style duck):

```
out = m − (1 − g) · ( m·(1 − blend) + mid·blend )
```

> **Divergence to note:** ducking currently lives in the **live preview**
> (`PreviewPlayer` + `Ducker`). The offline `ProcessingEngine::mixMusicInto` adds
> music with gain + fades only — it does **not** duck. Export music is therefore
> not sidechain-ducked today.

---

## 9. Analysis caching

`loadMedia` caches everything reusable so a reopened file is instantly "prepared"
without re-running the model:

```mermaid
flowchart LR
    KEY["path + sizeBytes + modifiedMs<br/>+ schemaVersion"] --> VALID{"cache valid?"}
    VALID -->|"yes"| LOAD["load LUFS, peak,<br/>both spectra, F0, waveform peaks"]
    VALID -->|"no"| COMPUTE["measure + analyse + save"]
    LOAD --> READY["prepared"]
    COMPUTE --> READY
```

Schema-versioned JSON keyed by path + size + mtime
([`ProcessingEngine.cpp`](../desktop-juce/ProcessingEngine.cpp),
`kAnalysisCacheVersion`). The JSON stores derived analysis: both spectra, F0,
LUFS/peak, waveform peaks, and the **intensity loudness references** (which
otherwise cost two full offline chain renders per load). Invalidated on identity,
mtime, or schema change.

**Denoised-audio cache.** The neural denoise is the heaviest per-load cost, so
the completed denoised buffer is also persisted — as a sibling 16-bit WAV
(`<hash>.dfn-cli-defaults-v1.denoised.wav`) written by `persistDenoisedAudioIfReady()` once the
background pass finishes. On reload, when the metadata cache validates the file
identity, the WAV is read straight into the `DenoiseStreamer` via
`loadPrecomputed()` (all hops marked valid, no model run). A geometry mismatch or
missing file falls back to a fresh denoise. This is the one cache entry that
holds bulk audio rather than derived metadata.

---

## 10. Planned feature — automatic noise-reduction dial-in

Goal: instead of the user picking a noise-reduction %, **measure the separation
between voice and background and choose the amount automatically** — more
reduction when the background is loud, less (≈40–50 %) when the voice is already
clearly intelligible and only needs cleanup.

```mermaid
flowchart TB
    DRY["dry spectrum<br/>voice + background"] --> DIFF
    DEN["denoised profile<br/>voice"] --> DIFF{{"dry − denoised<br/>= estimated background"}}
    DIFF --> METRIC["separation / SNR metric<br/>weighted to non-speech bands"]
    METRIC --> MAP["saturating map → amount<br/>floor ≈40–50%, ceiling ≈90–100%"]
    MAP --> SUGGEST["suggestedNoiseReductionAmount"]
    SUGGEST -.seed once when ready.-> SLIDER["NR control"]
```

This is a sibling of `computeNoiseAwareAutoEqBands` — same dry-vs-denoised
comparison. Everything needed already exists and is cached:

| Signal | Source | Meaning |
|---|---|---|
| `drySpectrum()` | original | voice + background |
| `spectrum()` (denoised) | model output | voice |
| `inputLufs()`, `inputPeakDb()` | load measurement | overall dry level |
| `previewSpectrum(amount)` | power blend | what a chosen amount looks like |

**Design constraints / fit:**

- Keep the metric→amount mapping a pure function in `vc_core` next to
  `noiseReductionControlToBlend`; add a behavior test.
- A reliable estimate needs the *full* denoised profile (after
  `refreshVoiceProfileFromDenoised`). Offer a provisional value from the dry
  spectrum at load, refine when denoised — mirroring how auto-EQ upgrades.
- The encoder is the source of truth (`buildParams` reads the slider), so the
  cleanest first version **seeds the slider once** when analysis completes rather
  than continuously driving it.
- If derived purely from cached spectra it needs no extra persistence; storing
  the suggestion in the analysis cache (bump `kAnalysisCacheVersion`) keeps it
  stable across reopens.

**Open questions:** broadband vs band-weighted metric? floor/ceiling amounts and
curve shape? auto-apply vs suggest-and-seed? (Music is mixed after the chain, so
it shouldn't bias the voice spectra — confirm.)
