#pragma once

#include "SpectrumAnalyzer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vc {

// Positive dB = attenuation. Empty bands have no meaningful ratio.
struct BandChange {
    float db = 0;
    bool valid = false;
};
struct SibilanceReading {
    BandChange lower, upper, combined;
    float lowerShare = 0.0f; // fraction of removed power in the 2.5-6 kHz band
};

// Single audio producer, single UI consumer. Keep matched, unmodified samples
// either side of the de-esser. An overloaded UI may miss readings, never audio.
class SibilanceMeter {
    struct Frame {
        float before[2], after[2];
        int rate;
    };
    static constexpr unsigned capacity = 32768;
    std::vector<Frame> frames_{capacity};
    std::atomic<unsigned> published_{0}, consumed_{0};
    unsigned pending_ = 0;
    SibilanceReading last_;
    unsigned lastEnd_ = 0;

public:
    // Audio thread. Capture the same portion of each block even if the UI
    // releases more space between calls. No allocation, locks or FFT here.
    void before(float* const* audio, int channels, int count, int rate) {
        const auto start = published_.load(std::memory_order_relaxed);
        const auto free = capacity - (start - consumed_.load(std::memory_order_acquire));
        pending_ = std::min(free, static_cast<unsigned>(count));
        for (unsigned i = 0; i < pending_; ++i) {
            auto& frame = frames_[(start + i) % capacity];
            frame.before[0] = audio[0][i];
            frame.before[1] = audio[channels > 1 ? 1 : 0][i];
            frame.rate = rate;
        }
    }

    void after(float* const* audio, int channels) {
        const auto start = published_.load(std::memory_order_relaxed);
        for (unsigned i = 0; i < pending_; ++i) {
            auto& frame = frames_[(start + i) % capacity];
            frame.after[0] = audio[0][i];
            frame.after[1] = audio[channels > 1 ? 1 : 0][i];
        }
        published_.store(start + pending_, std::memory_order_release);
    }

    // UI thread. Sum channel powers (never waveforms) so opposite-polarity
    // stereo does not disappear. Use roughly 43 ms at common device rates.
    SibilanceReading read(bool audible) {
        const auto end = published_.load(std::memory_order_acquire);
        const auto begin = consumed_.load(std::memory_order_relaxed);
        if (!audible || begin == end) {
            consumed_.store(end, std::memory_order_release);
            lastEnd_ = end;
            return last_ = {};
        }
        if (end == lastEnd_) return last_;
        lastEnd_ = end;
        const int rate = frames_[(end - 1) % capacity].rate;
        const int order = rate > 96000 ? 13 : rate > 48000 ? 12 : 11;
        const unsigned n = 1u << order;
        if (end - begin < n) return last_ = {};
        const auto start = end - n;
        AudioBuffer block;
        block.sampleRate = rate;
        block.channels.resize(1, std::vector<float>(n));
        double power[2][2] = {};
        for (int side = 0; side < 2; ++side) {
            for (int ch = 0; ch < 2; ++ch) {
                for (unsigned i = 0; i < n; ++i) {
                    const auto& f = frames_[(start + i) % capacity];
                    block.channels[0][i] = side ? f.after[ch] : f.before[ch];
                }
                const auto spec = SpectrumAnalyzer::analyze(block, order);
                for (unsigned k = 1; k < n / 2; ++k) {
                    const double hz = static_cast<double>(k) * rate / n;
                    if (hz >= 2500 && hz < 10000)
                        power[side][hz < 6000 ? 0 : 1] += spec.binPower[k] / n;
                }
            }
        }
        consumed_.store(start, std::memory_order_release);
        auto change = [](double input, double output) -> BandChange {
            // One-sided FFT power summed over two channels equals mean-square.
            if (input < 1e-7) return {}; // below -70 dBFS
            output = std::max(1e-15, output);
            return {static_cast<float>(10 * std::log10(input / output)), true};
        };
        // Add powers before converting to dB. The two bands are parallel,
        // so their individual dB changes cannot be added like serial gains.
        const double lower = std::max(0.0, power[0][0] - power[1][0]);
        const double upper = std::max(0.0, power[0][1] - power[1][1]);
        return last_ = {change(power[0][0], power[1][0]),
                        change(power[0][1], power[1][1]),
                        change(power[0][0] + power[0][1], power[1][0] + power[1][1]),
                        lower + upper > 0 ? static_cast<float>(lower / (lower + upper)) : 0.0f};
    }
};
} // namespace vc
