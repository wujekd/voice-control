#include "DeEsser.h"

#include <algorithm>
#include <cmath>

namespace vc {

void DeEsser::setDetectorDriveDb(double db) {
    // Extra S has its own absolute power gate alongside the split threshold.
    detectorPowerGain_ = std::pow(10.0, db / 10.0);
}

void DeEsser::configure(int sampleRate, double crossoverHz, double thresholdDb,
                        double ratio, double attackMs, double releaseMs, double rangeDb) {
    thresholdDb_ = thresholdDb;
    ratio_ = std::max(1.0, ratio);
    rangeDb_ = std::max(0.0, rangeDb);

    for (auto& bq : lowpass_)
        bq.setLowpass(sampleRate, crossoverHz);

    for (auto& bq : detector_)
        bq.setHighpass(sampleRate, crossoverHz);
    for (auto* filters : {&sibilanceShelf_, &secondShelf_})
        for (auto& bq : *filters)
            bq.setHighShelf(sampleRate, crossoverHz, -8.0);
    for (auto* filters : {&burstDetector_, &burstCut_, &secondBurstCut_})
        for (auto& bq : *filters)
            bq.setPeaking(sampleRate, 3450.0, -5.0, 1.3);
    baselineCoeff_ = 1.0 - std::exp(-1.0 / (0.035 * sampleRate));
    burstRelease_ = std::exp(-1.0 / (0.018 * sampleRate));
    powerCoeff_ = 1.0 - std::exp(-1.0 / (0.002 * sampleRate));
    // The default 60 ms main release gives the shelf a 50 ms release.
    const double shelfReleaseMs = releaseMs * (5.0 / 6.0);
    recoveryCoeff_ = std::exp(-1.0 / (std::max(0.1, shelfReleaseMs) * 0.001 * sampleRate));
    const double sr = static_cast<double>(sampleRate);
    attackCoeff_ = std::exp(-1.0 / (std::max(0.0001, attackMs / 1000.0) * sr));
    releaseCoeff_ = std::exp(-1.0 / (std::max(0.0001, releaseMs / 1000.0) * sr));
}

void DeEsser::reset() {
    envDb_ = 0.0;
    burstPower_ = backgroundPower_ = burstMix_ = 0;
    for (auto& bq : burstDetector_) bq.reset();
    for (auto& bq : burstCut_) bq.reset();
    for (auto& bq : secondBurstCut_) bq.reset();
    highPower_ = fullPower_ = extraDb_ = 0.0;
    for (auto& bq : detector_) bq.reset();
    for (auto& bq : sibilanceShelf_) bq.reset();
    for (auto& bq : secondShelf_) bq.reset();
    for (auto& bq : lowpass_)
        bq.reset();
    meterReductionDb_.store(0.0f, std::memory_order_relaxed);
}

void DeEsser::prepare(int sampleRate, int numChannels, double crossoverHz,
                      double thresholdDb, double ratio, double attackMs,
                      double releaseMs, double rangeDb) {
    burstDetector_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    burstCut_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    secondBurstCut_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    sibilanceShelf_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    secondShelf_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    detector_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    lowpass_.assign(static_cast<std::size_t>(numChannels), Biquad{});
    highScratch_.assign(static_cast<std::size_t>(std::max(1, numChannels)), 0.0f);
    configure(sampleRate, crossoverHz, thresholdDb, ratio, attackMs, releaseMs, rangeDb);
    reset();
}

void DeEsser::process(float* const* channels, int numChannels, int numFrames) {
    if (numChannels <= 0) return;
    const int nch = std::min(numChannels, static_cast<int>(lowpass_.size()));
    if (nch <= 0) return;

    const double T = thresholdDb_;
    const double slope = (1.0 / ratio_) - 1.0; // <= 0
    double maxReduction = 0.0;
    // Above 100%, cascade a second pass so each filter mix stays within [0, 1].
    const double first = std::min(amount_, 1.0);
    const double second = amount_ - first;
    auto shelfMix = [](double db) {
        return db > 0.0 ? (1.0 - std::pow(10.0, -db / 20.0))
                         / (1.0 - std::pow(10.0, -8.0 / 20.0)) : 0.0;
    };

    for (int i = 0; i < numFrames; ++i) {
        // Band split per channel, and find the linked high-band peak.
        double highPeak = 0.0;
        double fullPeak = 0.0;
        double detectorPeak = 0.0;
        double burstPeak = 0.0;
        for (int ch = 0; ch < nch; ++ch) {
            const float x = channels[ch][i];
            // The residual of the bell isolates its passband. Normalize by
            // the centre-frequency amplitude removed by a -5 dB bell.
            const double residual = x - burstDetector_[static_cast<std::size_t>(ch)].process(x);
            burstPeak = std::max(burstPeak, std::abs(residual) / 0.4376587);
            if (extraRangeDb_ > 0.0)
                detectorPeak = std::max(detectorPeak, std::fabs(static_cast<double>(
                    detector_[static_cast<std::size_t>(ch)].process(x))));
            const float low = lowpass_[static_cast<std::size_t>(ch)].process(x);
            const float hi = x - low;
            highScratch_[static_cast<std::size_t>(ch)] = hi;
            highPeak = std::max(highPeak, static_cast<double>(std::fabs(hi)));
            fullPeak = std::max(fullPeak, static_cast<double>(std::fabs(x)));
        }

        const double highLevelDb = 20.0 * std::log10(highPeak + 1e-12);
        const double fullLevelDb = 20.0 * std::log10(fullPeak + 1e-12);
        const double presenceDb = highLevelDb - fullLevelDb;

        const double excessDb = std::min(highLevelDb - T, presenceDb - presenceThresholdDb_);
        double gainDb = (excessDb > 0.0) ? slope * excessDb : 0.0;
        gainDb = std::max(gainDb, -rangeDb_);

        const double coeff = (gainDb < envDb_) ? attackCoeff_ : releaseCoeff_;
        envDb_ = coeff * envDb_ + (1.0 - coeff) * gainDb;
        // Require upper-mid dominance AND a sudden rise over the local
        // baseline. This lets sustained vowels pass without a permanent dip.
        fullPower_ += powerCoeff_ * (fullPeak * fullPeak - fullPower_);
        burstPower_ += powerCoeff_ * (burstPeak * burstPeak - burstPower_);
        backgroundPower_ += baselineCoeff_ * (burstPower_ - backgroundPower_);
        const double focus = std::clamp((burstPower_ / (fullPower_ + 1e-12) - 0.20) / 0.45, 0.0, 1.0);
        const double onset = std::clamp((burstPower_ / (backgroundPower_ + 1e-12) - 1.4) / 2.0, 0.0, 1.0);
        const double audible = std::clamp((burstPower_ * detectorPowerGain_ - 0.000002) / 0.000035, 0.0, 1.0);
        const double targetMix = focus * onset * audible;
        const double follow = targetMix > burstMix_ ? attackCoeff_ : burstRelease_;
        burstMix_ = follow * burstMix_ + (1.0 - follow) * targetMix;

        // The extra stage measures sustained HF energy relative to the whole
        // signal. A short power window avoids triggering on vowel zero crossings.
        if (extraRangeDb_ > 0.0) {
            highPower_ += powerCoeff_ * (detectorPeak * detectorPeak - highPower_);
            const double fraction = highPower_ / (fullPower_ + 1e-12);
            const double dominance = std::clamp((fraction - 0.10) / 0.38, 0.0, 1.0);
            const double level = std::clamp((highPower_ * detectorPowerGain_ - 0.00001) / 0.00009, 0.0, 1.0);
            const double target = extraRangeDb_ * dominance * level;
            const double smoothing = target > extraDb_ ? attackCoeff_ : recoveryCoeff_;
            extraDb_ = smoothing * extraDb_ + (1.0 - smoothing) * target;
        } else {
            extraDb_ = highPower_ = 0.0;
        }
        // Scale after detection so Amount affects quiet and loud esses alike.
        const double splitGainDb = amount_ * envDb_;
        const double shelfCutDb = amount_ * extraDb_;
        maxReduction = std::max(maxReduction, shelfCutDb - splitGainDb);

        const double g = std::pow(10.0, splitGainDb / 20.0);
        // Crossfade to a fixed shelf so the split filter's stopband does
        // not set a floor on the extra attenuation. No coefficient modulation.
        const double mix = shelfMix(first * extraDb_);
        const double secondMix = shelfMix(second * extraDb_);
        for (int ch = 0; ch < nch; ++ch) {
            const float hi = highScratch_[static_cast<std::size_t>(ch)];
            const float low = channels[ch][i] - hi;
            const float y = static_cast<float>(low + g * hi);
            channels[ch][i] = y;
            if (extraRangeDb_ > 0.0) {
                const float filtered = sibilanceShelf_[static_cast<std::size_t>(ch)].process(y);
                const float stage = static_cast<float>(y + mix * (filtered - y));
                const float more = secondShelf_[static_cast<std::size_t>(ch)].process(stage);
                channels[ch][i] = static_cast<float>(stage + secondMix * (more - stage));
            }
            const float input = channels[ch][i];
            const float softened = burstCut_[static_cast<std::size_t>(ch)].process(input);
            const float stage = static_cast<float>(input + first * burstMix_ * (softened - input));
            const float more = secondBurstCut_[static_cast<std::size_t>(ch)].process(stage);
            channels[ch][i] = static_cast<float>(stage + second * burstMix_ * (more - stage));
        }
    }

    meterReductionDb_.store(static_cast<float>(maxReduction), std::memory_order_relaxed);
}

void DeEsser::process(AudioBuffer& buffer) {
    const int channels = buffer.numChannels();
    if (channels <= 0) return;

    float* ptrs[32];
    const int n = std::min(channels, 32);
    for (int ch = 0; ch < n; ++ch)
        ptrs[ch] = buffer.channels[static_cast<std::size_t>(ch)].data();
    process(ptrs, n, static_cast<int>(buffer.numFrames()));
}

} // namespace vc
