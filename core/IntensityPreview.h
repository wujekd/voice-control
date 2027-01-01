#pragma once

#include "SpectrumAnalyzer.h"

#include <algorithm>
#include <cmath>

namespace vc {

// Display-only summaries of the two calibration renders, before output gain.
struct IntensityProfile {
    static constexpr int columns = 2048;
    static constexpr int fftOrder = 10;
    static constexpr int bins = 1 << (fftOrder - 1);
    std::vector<float> peaks, rms, spectrumDb;

    bool valid() const {
        return peaks.size() == columns && rms.size() == columns && spectrumDb.size() == bins;
    }

    static IntensityProfile measure(const AudioBuffer& audio) {
        IntensityProfile result;
        const auto frames = audio.numFrames();
        if (!frames || !audio.numChannels()) return result;
        result.peaks.resize(columns);
        result.rms.resize(columns);
        const float scale = 1.0f / static_cast<float>(audio.numChannels());
        for (std::size_t x = 0; x < columns; ++x) {
            const auto begin = frames * x / columns;
            const auto end = std::max(begin + 1, frames * (x + 1) / columns);
            float peak = 0, power = 0;
            for (auto i = begin; i < end; ++i) {
                float mono = 0;
                for (const auto& ch : audio.channels) mono += ch[i];
                mono *= scale;
                peak = std::max(peak, std::abs(mono));
                power += mono * mono;
            }
            result.peaks[x] = peak;
            result.rms[x] = std::sqrt(power / static_cast<float>(end - begin));
        }
        result.spectrumDb = SpectrumAnalyzer::analyze(audio, fftOrder, 128).binDb;
        // Very short clips have no complete FFT window. Use a flat difference.
        if (result.spectrumDb.empty()) result.spectrumDb.resize(bins);
        return result;
    }
};

struct IntensityPreview {
    std::vector<float> peaks, rms;
    SpectrumResult delta;
    float calibrationWet = 0.0f;
    float intensity = 0.0f;

    // Apply each endpoint's loudness compensation before blending amplitudes.
    // The static spectrum already contains the input and EQ, so add only the
    // change from minimum drive. Never feed these estimates back into DSP.
    void update(const IntensityProfile& low, const IntensityProfile& high,
                double amount, double lowGainDb, double highGainDb, double sampleRate) {
        if (!low.valid() || !high.valid()) {
            *this = {};
            return;
        }
        const float t = static_cast<float>(std::clamp(amount, 0.0, 1.0));
        intensity = t;
        const float a = static_cast<float>(std::pow(10.0, lowGainDb / 20));
        const float b = static_cast<float>(std::pow(10.0, highGainDb / 20));
        peaks.resize(low.peaks.size());
        rms.resize(low.rms.size());
        for (std::size_t i = 0; i < peaks.size(); ++i) {
            peaks[i] = (1 - t) * (a * low.peaks[i]) + t * (b * high.peaks[i]);
            rms[i] = (1 - t) * (a * low.rms[i]) + t * (b * high.rms[i]);
        }
        delta.valid = true;
        delta.fftSize = 2 * IntensityProfile::bins;
        delta.sampleRate = sampleRate;
        delta.binDb.resize(IntensityProfile::bins);
        for (std::size_t i = 0; i < delta.binDb.size(); ++i)
            delta.binDb[i] = t * static_cast<float>(high.spectrumDb[i] - low.spectrumDb[i]
                                                    + highGainDb - lowGainDb);
    }
};

} // namespace vc
