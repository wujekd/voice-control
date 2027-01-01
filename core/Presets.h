#pragma once

#include "Eq.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

namespace vc {

// Parameters for the voice chain. Each stage reads its own fields; adding a
// stage (de-esser, tone EQ, ...) means adding fields here, not changing the
// chain's interface.
struct ChainParams {
    // Noise removal blend. The denoised signal is cached outside the core
    // chain, then blended with the original before EQ/compression/etc.
    double noiseReductionAmount = 1.0; // 0 = original, 1 = denoised

    // High-pass (rumble removal)
    double highpassHz = 90.0;
    double highpassQ = 0.7071;

    // Tone EQ (tonal character; independent user choice)
    Tone tone = Tone::Natural;
    double tonePitchHz = 0.0; // whole-file estimate, independent of Auto-EQ
    double toneAmount = 0.0; // -1 = warm, 0 = natural, +1 = crisp

    // Auto-EQ (wide corrective curve derived from the source spectrum).
    // `autoEqBands` is computed at load and injected here; empty = none.
    bool autoEqEnabled = true;
    std::vector<EqBand> autoEqBands;

    // De-esser (sibilance control)
    bool deEssEnabled = true;
    double deEssFreqHz = 5500.0;
    double deEssThresholdDb = -37.0;
    double deEssPresenceThresholdDb = -18.0;
    double deEssRatio = 5.0;
    double deEssAttackMs = 0.5;
    double deEssReleaseMs = 60.0;
    double deEssAmount = 1.0; // 0 to 2, unity at the midpoint
    double deEssRangeDb = 8.0;
    double extraDeEssDb = 0.0;
    double lowCutScale = 1.0; // scale negative auto-EQ moves below 500 Hz

    // Compressor (dynamics)
    bool compEnabled = true;
    double compThresholdDb = -20.0;
    double compRatio = 3.0;
    double compAttackMs = 10.0;
    double compReleaseMs = 120.0;
    double compMakeupDb = 0.0; // loudness stage handles overall level
    double compKneeDb = 6.0;

    // Calibration is the only pre-gain. Intensity offsets dynamics detectors.
    double inputCalibrationGainDb = 0.0;
    double intensityDriveDb = 0.0;
    double intensityMakeupDb = 0.0; // after dynamics, before output matching
    double targetPreChainLufs = -24.0;
    double minCalibrationGainDb = -18.0;
    double maxCalibrationGainDb = 18.0;

    // Two-stage fixed voice compression.
    bool fastCompEnabled = true;
    double fastCompThresholdDb = -18.0;
    double fastCompRatio = 10.0;
    double fastCompAttackMs = 1.5;
    double fastCompReleaseMs = 45.0;
    double fastCompMakeupDb = 0.0;
    double fastCompKneeDb = 4.0;

    bool glueCompEnabled = true;
    double glueCompThresholdDb = -24.0;
    double glueCompRatio = 2.5;
    double glueCompAttackMs = 20.0;
    double glueCompReleaseMs = 180.0;
    double glueCompMakeupDb = 0.0;
    double glueCompKneeDb = 8.0;

    double fastDetectorThreshold() const { return fastCompThresholdDb - intensityDriveDb; }
    double glueDetectorThreshold() const { return glueCompThresholdDb - intensityDriveDb; }
    double essDetectorThreshold() const { return deEssThresholdDb - intensityDriveDb; }

    // Loudness normalisation (absolute level, LUFS)
    bool loudnessEnabled = true;
    double targetLufs = -18.0;
    double loudnessAmount = 1.0;

    // Limiter (ceiling)
    bool limiterEnabled = true;
    double limiterCeilingDb = -1.0;
    double limiterAttackMs = 2.0;
    double limiterReleaseMs = 100.0;
};

// Full EQ band list a chain should apply: auto-EQ (if enabled) then tone.
inline std::vector<EqBand> fullEqBands(const ChainParams& p) {
    std::vector<EqBand> bands;
    if (p.autoEqEnabled)
        bands.insert(bands.end(), p.autoEqBands.begin(), p.autoEqBands.end());
    const auto tone = std::fabs(p.toneAmount) > 0.001
        ? toneAmountBands(p.toneAmount, p.tonePitchHz)
        : tonePresetBands(p.tone, p.tonePitchHz);
    bands.insert(bands.end(), tone.begin(), tone.end());
    return bands;
}

enum class Preset { Light, Balanced, Strong };

inline ChainParams paramsForPreset(Preset p) {
    ChainParams params;
    switch (p) {
        case Preset::Light:
            params.highpassHz = 70.0;
            params.compThresholdDb = -18.0;
            params.compRatio = 2.0;
            params.targetLufs = -16.0;
            params.deEssThresholdDb = -26.0; // gentle
            params.deEssRatio = 3.0;
            params.deEssRangeDb = 8.0;
            break;
        case Preset::Balanced:
            params.highpassHz = 90.0;
            params.compThresholdDb = -20.0;
            params.compRatio = 3.0;
            params.targetLufs = -16.0;
            params.deEssThresholdDb = -30.0;
            params.deEssRatio = 4.0;
            params.deEssRangeDb = 12.0;
            break;
        case Preset::Strong:
            params.highpassHz = 110.0;
            params.compThresholdDb = -24.0;
            params.compRatio = 4.0;
            params.targetLufs = -14.0; // a touch louder/denser
            params.deEssThresholdDb = -34.0; // aggressive
            params.deEssRatio = 6.0;
            params.deEssRangeDb = 16.0;
            break;
    }
    return params;
}

inline ChainParams fixedVoiceCleanupParams() {
    ChainParams params;
    params.highpassHz = 85.0;
    params.fastCompAttackMs = 0.3;
    params.targetLufs = -18.0;
    params.loudnessAmount = 0.5;
    params.limiterEnabled = true;
    params.limiterCeilingDb = -1.0;
    params.deEssFreqHz = 5500.0;
    params.deEssThresholdDb = -31.0;
    params.deEssPresenceThresholdDb = -18.0;
    params.deEssRatio = 5.0;
    params.deEssAttackMs = 0.5;
    params.deEssReleaseMs = 60.0;
    params.deEssRangeDb = 8.0;
    return params;
}

inline ChainParams softSpeechParams() {
    auto p = fixedVoiceCleanupParams();
    p.highpassHz = 55.0;
    p.lowCutScale = 0.45;
    p.fastCompThresholdDb = -16.5;
    p.fastCompRatio = 6.0;
    p.glueCompThresholdDb = -23.0;
    p.glueCompRatio = 2.0;
    p.deEssThresholdDb = -34.0;
    p.extraDeEssDb = 8.0;
    p.deEssAmount = 0.9;
    return p;
}

inline void scaleLowEqCuts(ChainParams& p) {
    for (auto& band : p.autoEqBands)
        if (band.freq < 500.0 && band.gainDb < 0.0)
            band.gainDb *= p.lowCutScale;
}

inline double computeCalibrationGainDb(double measuredInputLufs, const ChainParams& params) {
    if (!std::isfinite(measuredInputLufs))
        return 0.0;
    return std::clamp(params.targetPreChainLufs - measuredInputLufs,
                      params.minCalibrationGainDb,
                      params.maxCalibrationGainDb);
}

inline double intensityToDriveDb(double intensity01) {
    const double s = std::clamp(intensity01, 0.0, 1.0);
    return -6.0 + 14.0 * s;
}

inline double noiseReductionControlToBlend(double amount01) {
    const double s = std::clamp(amount01, 0.0, 1.0);
    return std::pow(s, 0.74);
}

// The desktop knob starts at 10%. Measure both ends at the default noise
// reduction setting so calibration is repeatable across projects and reloads.
constexpr double kMinimumIntensity = 0.10;
constexpr double kCalibrationNoiseReduction = 0.75;

inline double intensityFraction(double intensity) {
    return std::clamp((intensity - kMinimumIntensity) / (1.0 - kMinimumIntensity), 0.0, 1.0);
}

struct IntensityCompensation {
    double referenceLufs;
    double makeupDb;
};

inline IntensityCompensation intensityCompensation(double intensity, double lowLufs, double highLufs) {
    if (!std::isfinite(lowLufs) || !std::isfinite(highLufs))
        return {std::isfinite(lowLufs) ? lowLufs : highLufs, 0.0};
    const double t = intensityFraction(intensity);
    const double loss = lowLufs - highLufs;
    // The compressors engage progressively. Linear interpolation overestimated
    // midpoint loss by about 0.9 LU on speech. Taper the correction to zero
    // at both ends and bound its slope so makeup always increases smoothly.
    const double midpoint = std::clamp(0.20 * loss, 0.0, 0.9);
    const double change = t * loss - 4.0 * t * (1.0 - t) * midpoint;
    // Limit correction to the detector drive span, including on anomalous files.
    return {lowLufs - change, std::clamp(change, 0.0, 14.0 * (1.0 - kMinimumIntensity))};
}

inline void applyIntensity(ChainParams& params, double intensity01) {
    params.intensityMakeupDb = 0.0;
    params.intensityDriveDb = intensityToDriveDb(intensity01);
}

// Returns true and sets `out` if `name` matches a known preset.
inline bool presetFromString(const std::string& name, Preset& out) {
    if (name == "light")    { out = Preset::Light;    return true; }
    if (name == "balanced") { out = Preset::Balanced; return true; }
    if (name == "strong")   { out = Preset::Strong;   return true; }
    return false;
}

// Returns true and sets `out` if `name` matches a known tone.
inline bool toneFromString(const std::string& name, Tone& out) {
    if (name == "natural") { out = Tone::Natural; return true; }
    if (name == "warm")    { out = Tone::Warm;    return true; }
    if (name == "crisp")   { out = Tone::Crisp;   return true; }
    return false;
}

} // namespace vc
