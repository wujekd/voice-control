# Pitch-adaptive Tone evaluation

## Decision

Use the whole-recording median voiced fundamental F0. Set the low shelf to **clamp(1.20 × F0, 180, 360) Hz for Warm** and **clamp(1.20 × F0, 220, 360) Hz for Crisp**. No movement below 150 Hz on Warm or 183.3 Hz on Crisp. The 360 Hz ceiling limits spill into the low mids above 300 Hz F0. The highest measured median was 244.7 Hz, so the upper limit is a conservative guard tested synthetically.

The original 180 Hz shelf delivers half its 3 dB gain at 180 Hz and much less above it. At 244.7 Hz the old and new **Tone-only** responses in dB were

| Position | Shelf Hz | F0 | 2 F0 | 3 F0 |
|---|---:|---:|---:|---:|
| Warm before |180|+0.685|+0.055|+0.011|
| Warm after |293.6|+2.020|+0.349|+0.076|
| Crisp before |220|−0.593|−0.059|−0.011|
| Crisp after |293.6|−1.011|−0.172|−0.037|

The gain and Q remain +3/−1.5 dB and 0.7071. The 7 kHz −2 dB and 6 kHz +4 dB shelves are unchanged. Tone gain still scales with knob position. No bell or gain increase was needed. A wider boost buys more fundamental consistency at the expense of excess lower-harmonic energy.

## Evidence and model selection

Body means the change from Neutral in 80–350 Hz energy relative to 800–3500 Hz. Low mids use 350–800 Hz relative to the same anchor. These ratios reduce sensitivity to output gain. They are proxies for perceived balance. They cannot establish listener preference or eliminate differences in the source spectra. SD is the sample standard deviation across recordings.

The first screen applied the calculated biquad power response to each training recording's Neutral chain spectrum. It estimates the low shelf alone before rerendering through nonlinear processing. Each Warm candidate had a 180 Hz floor and 410 Hz screening ceiling. P75 is the 75th percentile of voiced frames. The hybrid scales 1.5 F0 by 0.90–1.10 according to the denoised 150–400 versus 500–3500 Hz mean power difference.

| Training screen, maximum Warm | Mean body dB | Body SD | F0 gain SD | Max low mids dB |
|---|---:|---:|---:|---:|
| Original |1.18|0.42|0.90|0.06|
| 1.15 F0 |1.58|0.14|0.39|0.17|
| **1.20 F0** |1.64|0.18|0.33|0.20|
| Geometric midpoint of F0 and 2 F0 |1.84|0.37|0.15|0.35|
| 1.45 F0 |1.87|0.39|0.13|0.37|
| 1.40 P75 |2.02|0.38|0.10|0.48|
| Hybrid |1.92|0.43|0.12|0.55|
| 1.40 F0, Q 0.8 |1.93|0.45|0.16|0.23|
| 1.70 F0 |2.07|0.45|0.03|0.57|

1.15 gave slightly less spread in Warm body. 1.20 gave more consistent fundamental gain, roughly 2 dB at F0, and a tighter Crisp body spread in the ratio sweep. It also kept training low-mid change near 0.2 dB or less. The steeper shelf did not improve body consistency. The selected ratio is a compromise, not a universal optimum.

## Full-chain results

All ten complete pairs from build/pairs/source, with the original six training and four validation assignments. The strongest comparison candidate by F0 consistency was also rendered at 1.70 F0 with legacy floors and a 450 Hz cap.

| Maximum Warm | Original body mean ± SD | Adaptive | 1.70 F0 |
|---|---:|---:|---:|
| Training |1.14 ± 0.40|1.58 ± 0.16|2.00 ± 0.43|
| Validation |1.14 ± 0.26|1.52 ± 0.23|1.92 ± 0.55|
| All pairs |1.14 ± 0.33|1.56 ± 0.18|1.97 ± 0.46|

| Recording | Set | F0 Hz | Warm Hz | Body before dB | After dB |
|---|---|---:|---:|---:|---:|
| f7_script2 | train |245|294|0.54|1.71|
| f4_script5 | train |213|256|0.85|1.75|
| f1_script2 | valid |211|253|0.79|1.65|
| f2_script5 | valid |194|233|1.10|1.77|
| f8_script2 | train |190|228|1.07|1.66|
| m10_script3 | train |127|180|1.31|1.31|
| m6_script4 | valid |121|180|1.28|1.28|
| m3_script3 | train |110|180|1.56|1.56|
| m5_script3 | valid |100|180|1.38|1.38|
| m9_script3 | train |99|180|1.52|1.52|
| f4 conference room | extra |224|268|0.80|1.81|
| f8 conference room | extra |206|247|0.82|1.55|
| m8 excerpt | extra |148|180|1.59|1.59|
| m9 excerpt | extra |94|180|1.71|1.71|
| Original ASMR | extra |134|180|1.09|1.09|

The five higher voices moved from +0.87 to +1.71 dB on average. The lower five stayed at +1.41 dB. The gap reversed and shrank. The four validation recordings showed modest improvement at full Warm, with slightly higher SD at half Warm (0.12 to 0.13). Both validation high voices now respond more strongly than either low voice. A larger listening panel would be needed to call that perceptually equal.

| All pairs | Body before ± SD | After ± SD | Adaptive 60–120 | 120–200 | 200–350 | 350–500 | 500–800 |
|---|---:|---:|---:|---:|---:|---:|---:|
| Warm 100% |1.14 ± .33|1.56 ± .18|2.47|1.68|.70|−.15|−.30|
| Warm 50% |.56 ± .16|.77 ± .10|1.25|.85|.36|−.06|−.14|
| Neutral |0|0|0|0|0|0|0|
| Crisp 50% |−.39 ± .07|−.43 ± .03|−.65|−.49|−.24|.01|.06|
| Crisp 100% |−.77 ± .14|−.86 ± .06|−1.30|−.98|−.49|.01|.11|

Band columns are absolute energy changes in dB from Neutral, including dynamics and output gain. At maximum Warm, adaptive LUFS rose 0.13–0.56 LU and sample peaks fell 0.02–0.79 dB. Maximum Crisp lowered loudness 0.05–0.24 LU and raised peaks 0.01–0.40 dB. On f7, isolated body rose 1.73 dB and full chain 1.71 dB. Its 200–350 Hz increase went from 1.72 isolated to 1.53 dB in the chain. The high-pass and Auto-EQ precede Tone, so their linear responses cancel in a per-frequency comparison. They shape the spectrum that drives compression. The observed difference also includes denoising and level control.

The professional mixes give context. At Neutral the ten outputs ranged from −0.76 to +1.34 dB in relative low mids versus their references. At maximum Warm that became −0.60 to +1.48 dB. The largest low-mid increase versus Neutral was +0.22 dB, compared with +0.68 for the wider candidate. Listen especially to f2, already full at Neutral, and m10, whose unchanged Warm setting exceeds reference body by 4.40 dB. Avoid treating the reference as an extreme Tone target.

## Implementation and verification

ProcessingEngine already runs energy-gated YIN on dry and denoised audio during load. Tone reuses the same sorted frames, preferring the denoised result and retaining the dry estimate if detection fails. It requires a valid median, 16 voiced frames, at least 20% voiced coverage and P75/P25 no higher than 1.6. Otherwise both legacy shelves remain. These conservative heuristics address sparse or widely split pitch. They cannot identify every speaker or distinguish sustained tonal noise from speech. No playback tracking occurs. Auto-EQ retains its own pitch and measurement windows. Old projects retain settings and refresh their versioned analysis cache. Non-neutral high voices will sound different when reopened.

Both chains and SpectrumView consume fullEqBands. Preview and export match exactly in the EQ regression fixture. Their existing downstream loudness and limiter strategies differ, so this does not assert sample-identical live and exported masters. The CLI uses the same placement on dry audio. Neutral was byte-identical before and after on 34 inputs for both paths. All five lower paired voices also matched byte-for-byte at all five full-chain positions. Release CTest passed DSP, export safety, media roundtrip and bundled denoise. Tests cover synthetic pitch, bounds, spread, sparse estimates, high shelves, 201 knob steps and Intensity independence.

## Reproduction and listening

The previous final.cpp used the production chain at Neutral, final.sh linked whatever was in build/rc, evaluate.py reused cached features, and bands.py used other band edges. The takes directory retained cached results. This run rebuilt the current core and preserved a baseline executable before changing production. It used the complete clean and produced sources, the DAPS and Voice references WAVs, the ten eqreview inputs, and the complete original ASMR. Some extras overlap or duplicate excerpts and are excluded from paired statistics.

The 34 inputs × 3 methods × 5 positions × 2 paths yielded 1,020 renders. Inputs were converted to stereo 48 kHz float. Isolated EQ used dry audio. Full renders used fresh DeepFilterNet output blended at 75% control, fixed cleanup, 10% Intensity, 85 Hz high-pass, noise-aware Auto-EQ strength 0.6, both compressors, de-essing, loudness and limiting. Welch power uses an 8192-sample Hann window with 50% overlap. In measurements.csv, delta columns compare against each path's Neutral, b columns begin at the named lower edge, peak is sample dBFS, air is 5–14 kHz relative to the anchor, and the harmonic gains describe Tone alone. Voiced fraction measures coverage of energy-qualified frames.

Open build/tone/review/index.html locally with its adjacent scripts. Start on f7 at maximum Warm and press A/B during a sustained vowel. Compare 50%, then f4 in the conference room, f2, and m9. Excerpts start seven seconds in for recordings longer than 25 seconds, otherwise at zero. Stereo excerpts use gated K-weighted matching to a common per-take target of −21 LUFS or quieter for headroom. The player starts all sources on one Web Audio clock and crossfades gain on selection. A muted headless browser check verified switching, decoding and reference availability. No formal subjective listening scores were collected.

To rerun from the project root on Apple Silicon with the Release libraries and local recordings present, run `bash research/tone/reproduce.sh`. This creates build/tone-replay and needs about 40 GB, ffmpeg, Python, NumPy, pandas, SciPy and SoundFile. The replay uses the current zero-pitch fallback for the old algorithm. The original measurements used the pre-change binary.
