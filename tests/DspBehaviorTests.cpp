#include "AudioBuffer.h"
#include "Ducker.h"
#include "Eq.h"
#include "LoudnessNormalizer.h"
#include "PitchDetector.h"
#include "Presets.h"
#include "SpectrumAnalyzer.h"
#include "SibilanceMeter.h"
#include "VoiceChain.h"
#include "LiveVoiceChain.h"
#include "IntensityPreview.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
#include <vector>

namespace {

vc::AudioBuffer makeVoiceLike(double gain, int sampleRate = 48000, double seconds = 2.0) {
    vc::AudioBuffer b;
    b.sampleRate = sampleRate;
    const std::size_t frames = static_cast<std::size_t>(seconds * sampleRate);
    b.channels.assign(1, std::vector<float>(frames, 0.0f));

    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const double body = std::sin(2.0 * 3.14159265358979323846 * 180.0 * t);
        const double presence = 0.35 * std::sin(2.0 * 3.14159265358979323846 * 900.0 * t);
        const double envelope = 0.55 + 0.45 * std::sin(2.0 * 3.14159265358979323846 * 2.3 * t);
        b.channels[0][i] = static_cast<float>((body + presence) * envelope * gain);
    }

    return b;
}

vc::AudioBuffer makeSibilantVoice(double gain, int sampleRate = 48000, double seconds = 2.0) {
    auto b = makeVoiceLike(gain, sampleRate, seconds);
    const std::size_t frames = b.numFrames();

    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const double phase = std::fmod(t, 0.5);
        if (phase < 0.08) {
            const double burst = std::sin(2.0 * 3.14159265358979323846 * 7200.0 * t);
            const double env = std::sin(3.14159265358979323846 * phase / 0.08);
            b.channels[0][i] += static_cast<float>(burst * env * gain * 1.2);
        }
    }

    return b;
}

double measureLufs(const vc::AudioBuffer& b) {
    vc::LoudnessNormalizer meter;
    meter.prepare(b.sampleRate, 0.0);
    return meter.measureIntegratedLufs(b);
}

double peakAbs(const vc::AudioBuffer& b) {
    double peak = 0.0;
    for (const auto& ch : b.channels)
        for (float s : ch)
            peak = std::max(peak, static_cast<double>(std::fabs(s)));
    return peak;
}

vc::SpectrumResult makeRelativeSpectrum(double lowRel, double mudRel, double presRel, double airRel) {
    vc::SpectrumResult s;
    s.sampleRate = 48000.0;
    s.fftSize = 4096;
    s.valid = true;
    const int bins = s.fftSize / 2;
    s.binPower.assign(static_cast<std::size_t>(bins), 1.0);
    s.binDb.assign(static_cast<std::size_t>(bins), 0.0f);

    auto setBand = [&](double f1, double f2, double relDb) {
        const double binHz = s.sampleRate / s.fftSize;
        const int lo = std::max(1, static_cast<int>(std::floor(f1 / binHz)));
        const int hi = std::min(bins - 1, static_cast<int>(std::ceil(f2 / binHz)));
        const double power = std::pow(10.0, relDb / 10.0);
        for (int k = lo; k <= hi; ++k) {
            s.binPower[static_cast<std::size_t>(k)] = power;
            s.binDb[static_cast<std::size_t>(k)] = static_cast<float>(relDb);
        }
    };

    setBand(60.0, 200.0, lowRel);
    setBand(200.0, 450.0, mudRel);
    setBand(2500.0, 6000.0, presRel);
    setBand(6000.0, 14000.0, airRel);
    return s;
}

bool expect(bool condition, const std::string& message) {
    if (!condition)
        std::cerr << "FAIL: " << message << "\n";
    return condition;
}

// A harmonic-rich periodic tone (decaying harmonics) at the given fundamental —
// a stand-in for a voiced speech segment with a clear pitch.
vc::AudioBuffer makeHarmonicTone(double f0Hz, double gain = 0.3,
                                 int harmonics = 8, int sampleRate = 48000,
                                 double seconds = 1.5) {
    vc::AudioBuffer b;
    b.sampleRate = sampleRate;
    const std::size_t frames = static_cast<std::size_t>(seconds * sampleRate);
    b.channels.assign(1, std::vector<float>(frames, 0.0f));
    const double twoPi = 2.0 * 3.14159265358979323846;
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        double s = 0.0;
        for (int h = 1; h <= harmonics; ++h)
            s += (1.0 / h) * std::sin(twoPi * f0Hz * h * t);
        b.channels[0][i] = static_cast<float>(s * gain);
    }
    return b;
}

// A tone whose 2nd harmonic dominates the fundamental — the classic octave trap
// that fools naive autocorrelation/FFT-peak pitch detectors.
vc::AudioBuffer makeOctaveTrap(double f0Hz, double gain = 0.3,
                               int sampleRate = 48000, double seconds = 1.5) {
    vc::AudioBuffer b;
    b.sampleRate = sampleRate;
    const std::size_t frames = static_cast<std::size_t>(seconds * sampleRate);
    b.channels.assign(1, std::vector<float>(frames, 0.0f));
    const double twoPi = 2.0 * 3.14159265358979323846;
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / sampleRate;
        const double fund = 0.4 * std::sin(twoPi * f0Hz * t);
        const double second = 1.0 * std::sin(twoPi * 2.0 * f0Hz * t);
        const double third = 0.6 * std::sin(twoPi * 3.0 * f0Hz * t);
        b.channels[0][i] = static_cast<float>((fund + second + third) * gain);
    }
    return b;
}

vc::AudioBuffer makeWhiteNoise(double gain = 0.2, int sampleRate = 48000,
                               double seconds = 1.5) {
    vc::AudioBuffer b;
    b.sampleRate = sampleRate;
    const std::size_t frames = static_cast<std::size_t>(seconds * sampleRate);
    b.channels.assign(1, std::vector<float>(frames, 0.0f));
    std::uint32_t state = 0x12345678u;
    for (std::size_t i = 0; i < frames; ++i) {
        state = state * 1664525u + 1013904223u; // LCG
        const double r = (state >> 8) / static_cast<double>(1u << 24) - 0.5;
        b.channels[0][i] = static_cast<float>(r * 2.0 * gain);
    }
    return b;
}

// Frequency of the first band of the given type in a band list (0 if absent).
double bandFreq(const std::vector<vc::EqBand>& bands, vc::EqBand::Type type) {
    for (const auto& b : bands)
        if (b.type == type)
            return b.freq;
    return 0.0;
}

// A boomy fundamental plus a strong second harmonic. A flat low-pass
// plateau also raises the anchor, obscuring the harmonic we want to test.
vc::SpectrumResult makeLowHeavySpectrum() {
    auto s = makeRelativeSpectrum(0, 0, -11, -23);
    for (size_t i = 1; i < s.binPower.size(); ++i) {
        const double hz = i * s.sampleRate / s.fftSize;
        const double db = hz < 295 ? 32 : hz < 750 ? 18 : s.binDb[i];
        s.binPower[i] = std::pow(10.0, db / 10.0);
        s.binDb[i] = static_cast<float>(db);
    }
    return s;
}

// Drives a single-channel Ducker with a steady tone (the "music") and a
// constant-amplitude voice key, then returns the RMS of the second half of the
// output (past the detector/filter settling transient).
double duckedToneRms(double freqHz, double blend, double keyAmp, double maxReductionDb) {
    constexpr double kPi = 3.14159265358979323846;
    constexpr int sr = 48000;
    constexpr int N = sr; // 1 second
    vc::Ducker d;
    d.prepare(sr, 1);
    d.setMaxReductionDb(maxReductionDb);
    d.setLookAheadMs(0.0);
    d.setBlend(blend);

    std::vector<float> music(N), key(N);
    for (int i = 0; i < N; ++i) {
        music[static_cast<std::size_t>(i)] = static_cast<float>(std::sin(2.0 * kPi * freqHz * i / sr));
        key[static_cast<std::size_t>(i)] = static_cast<float>(keyAmp);
    }
    for (int s = 0; s < N; s += 512) {
        const int n = std::min(512, N - s);
        float* ch[1] = { music.data() + s };
        d.process(ch, 1, n, key.data() + s);
    }
    double sum = 0.0;
    int count = 0;
    for (int i = N / 2; i < N; ++i) {
        sum += static_cast<double>(music[static_cast<std::size_t>(i)]) * music[static_cast<std::size_t>(i)];
        ++count;
    }
    return std::sqrt(sum / std::max(1, count));
}

} // namespace

int main() {
    bool ok = true;

    auto quiet = makeVoiceLike(0.03);
    auto hot = makeVoiceLike(0.6);

    auto quietParams = vc::fixedVoiceCleanupParams();
    auto hotParams = vc::fixedVoiceCleanupParams();

    quietParams.inputCalibrationGainDb = vc::computeCalibrationGainDb(measureLufs(quiet), quietParams);
    hotParams.inputCalibrationGainDb = vc::computeCalibrationGainDb(measureLufs(hot), hotParams);

    ok &= expect(quietParams.inputCalibrationGainDb > 0.0,
                 "quiet source should receive positive calibration gain");
    ok &= expect(hotParams.inputCalibrationGainDb < 0.0,
                 "hot source should receive negative calibration gain");

    auto level = [&](double amount, bool live, double reference) {
        auto p = vc::fixedVoiceCleanupParams();
        p.fastCompEnabled = p.glueCompEnabled = p.deEssEnabled = p.limiterEnabled = false;
        p.loudnessEnabled = amount >= 0;
        p.loudnessAmount = amount;
        p.inputCalibrationGainDb = p.loudnessEnabled ? 6.0 : 0.0;
        auto audio = quiet;
        if (live) {
            vc::LiveVoiceChain chain;
            chain.prepare(audio.sampleRate, 1);
            chain.setParams(p);
            chain.setInputLoudness(reference + 6.0);
            float* channel = audio.channels.front().data();
            chain.process(&channel, 1, static_cast<int>(audio.numFrames()));
        } else {
            vc::VoiceChain chain;
            chain.prepare(audio.sampleRate, 1, p);
            chain.process(audio);
        }
        return measureLufs(audio);
    };
    const double reference = level(-1, false, 0);
    for (bool live : {false, true}) {
        for (double amount : {0.0, 0.5, 1.0}) {
            const double expected = reference + amount * (-18.0 - reference);
            ok &= expect(std::abs(level(amount, live, reference) - expected) < 0.05,
                         "Output match interpolates in dB from unity to -18 LUFS");
        }
    }

    ok &= expect(quietParams.loudnessAmount == 0.5 && quietParams.deEssAmount == 1.0,
                 "Voice cleanup starts at 50% matching and 100% de-essing");
    auto lowIntensity = quiet;
    auto highIntensity = quiet;
    auto lowParams = quietParams;
    auto highParams = quietParams;
    // Compare intensity endpoints with full loudness matching selected.
    lowParams.loudnessAmount = highParams.loudnessAmount = 1.0;
    vc::applyIntensity(lowParams, 0.0);
    vc::applyIntensity(highParams, 1.0);

    ok &= expect(std::fabs(lowParams.deEssRangeDb - highParams.deEssRangeDb) < 1e-9,
                 "intensity should not change de-esser range");
    ok &= expect(highParams.essDetectorThreshold() < lowParams.essDetectorThreshold()
                 && highParams.fastDetectorThreshold() < lowParams.fastDetectorThreshold()
                 && highParams.glueDetectorThreshold() < lowParams.glueDetectorThreshold(),
                 "Intensity lowers only the dynamics thresholds");
    auto eqOnly = [&](double intensity, double tone, bool live) {
        auto p = vc::fixedVoiceCleanupParams();
        p.autoEqBands = {{vc::EqBand::Type::LowShelf, 180, -3.0}};
        p.toneAmount = tone;
        p.tonePitchHz = 250;
        p.fastCompEnabled = p.glueCompEnabled = p.deEssEnabled = false;
        p.loudnessEnabled = p.limiterEnabled = false;
        vc::applyIntensity(p, intensity);
        auto audio = quiet;
        if (live) {
            vc::LiveVoiceChain chain;
            chain.prepare(audio.sampleRate, 1);
            chain.setParams(p);
            float* ch = audio.channels.front().data();
            chain.process(&ch, 1, static_cast<int>(audio.numFrames()));
        } else {
            vc::VoiceChain chain;
            chain.prepare(audio.sampleRate, 1, p);
            chain.process(audio);
        }
        return audio.channels.front();
    };
    for (bool live : {false, true}) {
        const auto neutral = eqOnly(0.1, 0, live);
        ok &= expect(neutral == eqOnly(1, 0, live),
                     "Intensity leaves EQ and audio gain unchanged without dynamics");
        ok &= expect(neutral != eqOnly(0.1, 0.6, live), "Tone still changes EQ");
    }
    ok &= expect(std::fabs(vc::noiseReductionControlToBlend(0.5) - 0.6) < 0.02,
                 "noise reduction control should reach the useful range earlier");
    ok &= expect(vc::noiseReductionControlToBlend(0.0) == 0.0
                 && vc::noiseReductionControlToBlend(1.0) == 1.0,
                 "noise reduction control should preserve its endpoints");

    vc::VoiceChain lowChain;
    lowChain.prepare(lowIntensity.sampleRate, lowIntensity.numChannels(), lowParams);
    lowChain.process(lowIntensity);

    vc::VoiceChain highChain;
    highChain.prepare(highIntensity.sampleRate, highIntensity.numChannels(), highParams);
    highChain.process(highIntensity);

    ok &= expect(highChain.fastCompReductionDb() >= lowChain.fastCompReductionDb(),
                 "higher intensity should not reduce fast compressor activity");
    ok &= expect(highChain.glueCompReductionDb() >= lowChain.glueCompReductionDb(),
                 "higher intensity should not reduce glue compressor activity");
    ok &= expect(peakAbs(highIntensity) <= 0.92,
                 "limiter should keep peaks below about -1 dBFS");

    const double lowLufs = measureLufs(lowIntensity);
    const double highLufs = measureLufs(highIntensity);
    ok &= expect(std::fabs(lowLufs - highLufs) < 2.0,
                 "low and high intensity should remain roughly loudness matched");

    // Compare the actual endpoints with calibration, including the default
    // partial output matching setting that previously lost half the makeup.
    {
        auto calibration = [&](double intensity) {
            auto p = quietParams;
            vc::applyIntensity(p, intensity);
            p.loudnessEnabled = p.limiterEnabled = false;
            auto signal = quiet;
            vc::VoiceChain chain;
            chain.prepare(signal.sampleRate, 1, p);
            chain.process(signal);
            return measureLufs(signal);
        };
        const double lo = calibration(vc::kMinimumIntensity);
        const double hi = calibration(1);
        ok &= expect(lo - hi > 1, "Intensity test exercises real compression loss");
        auto rendered = [&](double intensity, double matching, bool live) {
            auto p = quietParams;
            vc::applyIntensity(p, intensity);
            const auto compensation = vc::intensityCompensation(intensity, lo, hi);
            p.intensityMakeupDb = compensation.makeupDb;
            p.loudnessAmount = matching;
            auto signal = quiet;
            if (live) {
                vc::LiveVoiceChain chain;
                chain.prepare(signal.sampleRate, 1);
                chain.setParams(p);
                chain.setInputLoudness(compensation.referenceLufs);
                float* channel = signal.channels.front().data();
                chain.process(&channel, 1, static_cast<int>(signal.numFrames()));
            } else {
                vc::VoiceChain chain;
                chain.prepare(signal.sampleRate, 1, p);
                chain.process(signal);
            }
            return measureLufs(signal);
        };
        for (bool live : {false, true}) {
            for (double match : {0., .5, 1.}) {
                const double expected = (lo - quietParams.inputCalibrationGainDb) * (1 - match)
                                      + quietParams.targetLufs * match;
                for (double intensity : {vc::kMinimumIntensity, 1.})
                    ok &= expect(std::abs(rendered(intensity, match, live) - expected) < .15,
                                 "Intensity compensation is independent of Output Matching");
            }
        }
        double last = 0;
        for (int step = 10; step <= 100; ++step) {
            auto gain = vc::intensityCompensation(step / 100., lo, hi);
            ok &= expect(gain.makeupDb >= last && std::abs(gain.referenceLufs + gain.makeupDb - lo) < 1e-6,
                         "Interpolated compensation stays monotonic and restores the reference");
            last = gain.makeupDb;
        }
        ok &= expect(vc::intensityCompensation(1, lo, -INFINITY).makeupDb == 0
                     && vc::intensityCompensation(1, lo, lo).makeupDb == 0
                     && vc::intensityCompensation(1, lo, lo - 60).makeupDb < 13,
                     "Silence, no loss and extreme measurements cannot create runaway gain");
    }

    auto sibilant = makeSibilantVoice(0.08);
    auto deEssParams = vc::fixedVoiceCleanupParams();
    deEssParams.inputCalibrationGainDb = vc::computeCalibrationGainDb(measureLufs(sibilant), deEssParams);
    vc::applyIntensity(deEssParams, 1.0);

    vc::VoiceChain deEssChain;
    deEssChain.prepare(sibilant.sampleRate, sibilant.numChannels(), deEssParams);
    deEssChain.process(sibilant);

    ok &= expect(deEssChain.requestedDeEssPeakDb() > 2.0f,
                 "sibilant source should visibly trigger the de-esser");

    auto essLevel = [](bool live, double amount, double frequency) {
        auto p = vc::fixedVoiceCleanupParams();
        p.loudnessEnabled = p.limiterEnabled = p.fastCompEnabled = p.glueCompEnabled = false;
        p.deEssAmount = amount;
        p.extraDeEssDb = 8;
        vc::AudioBuffer b;
        b.sampleRate = 48000;
        b.channels.resize(1, std::vector<float>(4800));
        auto& samples = b.channels.front();
        for (size_t i = 0; i < samples.size(); ++i)
            samples[i] = static_cast<float>(0.12 * std::sin(6.283185307 * frequency * i / 48000));
        if (live) {
            vc::LiveVoiceChain chain;
            chain.prepare(b.sampleRate, 1);
            chain.setParams(p);
            float* ch = samples.data();
            chain.process(&ch, 1, static_cast<int>(samples.size()));
        } else {
            vc::VoiceChain chain;
            chain.prepare(b.sampleRate, 1, p);
            chain.process(b);
        }
        double energy = 0;
        for (int i = 240; i < 720; ++i)
            energy += samples[i] * samples[i];
        return 10 * std::log10(energy);
    };
    for (bool live : {false, true})
        for (double hz : {3450.0, 8500.0})
            ok &= expect(essLevel(live, 2, hz) < essLevel(live, 1, hz) - 2,
                         "200% reduces consonants and sibilance more than 100%");

    // Meter the signal, independently of the gain requested by either stage.
    // Inverted stereo would cancel if the detector summed waveforms.
    for (const int rate : {44100, 48000, 96000}) {
        vc::SibilanceMeter meter;
        float left[256], right[256];
        float* audio[] = {left, right};
        auto feed = [&](int start, float lower, float upper) {
            for (int i = 0; i < 256; ++i) {
                const double t = (start + i) * 6.283185307179586 / rate;
                left[i] = static_cast<float>(lower * std::sin(5000 * t) + upper * std::sin(8000 * t));
                right[i] = -left[i];
            }
        };
        vc::SibilanceReading reading;
        for (int block = 0; block < 160; ++block) {
            feed(block * 256, 0.1f, 0.1f);
            meter.before(audio, 2, 256, rate);
            feed(block * 256, 0.05f, 0.025f);
            meter.after(audio, 2);
            if (block % 8 == 7) reading = meter.read(true);
        }
        ok &= expect(reading.lower.valid && std::abs(reading.lower.db - 6.0206) < 0.01
                  && reading.upper.valid && std::abs(reading.upper.db - 12.0412) < 0.01,
                     "De-ess meter measures separate stereo band changes across callback boundaries");
        ok &= expect(reading.combined.valid
                     && std::abs(reading.combined.db - 10.0 * std::log10(6.4)) < 0.01
                     && std::abs(reading.lowerShare - 4.0 / 9.0) < 0.001,
                     "Stacked meter combines band powers and partitions the removed energy");
        ok &= expect(!meter.read(false).upper.valid, "Bypass clears the de-ess display");
        for (int block = 0; block < 16; ++block) {
            feed(block * 256, 0.0f, 0.1f);
            meter.before(audio, 2, 256, rate);
            meter.after(audio, 2);
        }
        reading = meter.read(true);
        ok &= expect(!reading.lower.valid && reading.upper.valid && std::abs(reading.upper.db) < 0.001,
                     "De-ess meter distinguishes an empty band from unchanged signal");
    }

    auto speech = vc::softSpeechParams();
    // Measure both stages separately after a sustained burst, then again
    // after 30 ms of silence. Compare envelopes, not the spectral meter.
    for (bool shelf : {false, true}) {
        auto burst = [&](double amount, double release) {
            vc::DeEsser ess;
            ess.prepare(48000, 1, 5500, -34, 5, 0.5, release, shelf ? 0 : 8);
            ess.setAmount(amount);
            ess.setExtraReduction(shelf ? 8 : 0);
            std::vector<float> signal(4800);
            for (size_t i = 0; i < signal.size(); ++i)
                signal[i] = static_cast<float>(0.3 * std::sin(6.283185307 * 8500 * i / 48000));
            float* channel = signal.data();
            ess.process(&channel, 1, 4800);
            const auto peak = ess.requestedPeakDb();
            std::fill(signal.begin(), signal.end(), 0.0f);
            ess.process(&channel, 1, 1440);
            ess.process(&channel, 1, 1);
            return std::make_pair(peak, ess.requestedPeakDb());
        };
        const auto full = burst(1.0, speech.deEssReleaseMs);
        const auto eased = burst(speech.deEssAmount, speech.deEssReleaseMs);
        const auto faster = burst(speech.deEssAmount, 30.0);
        ok &= expect(full.first > 5 && std::abs(eased.first / full.first - 0.9) < 0.001,
                     "Soft speech scales each de-esser envelope by 90 percent");
        ok &= expect(speech.deEssReleaseMs == 60.0 && faster.second < eased.second * 0.85,
                     "Soft speech uses the standard release and responds to a faster setting");
    }
    speech.autoEqBands = {{vc::EqBand::Type::LowShelf, 135, -4},
                          {vc::EqBand::Type::Peak, 330, 2},
                          {vc::EqBand::Type::Peak, 4000, -3}};
    vc::scaleLowEqCuts(speech);
    ok &= expect(std::abs(speech.autoEqBands[0].gainDb + 1.8) < 1e-6
                 && speech.autoEqBands[1].gainDb == 2 && speech.autoEqBands[2].gainDb == -3,
                 "Soft speech only scales low-frequency cuts");
    auto extraReduction = [](double frequency, double extra) {
        vc::DeEsser ess;
        ess.prepare(48000, 1, 5500, -30, 5, 0.5, 60, 8);
        ess.setExtraReduction(extra);
        vc::AudioBuffer b;
        b.channels.resize(1, std::vector<float>(4800));
        for (size_t i = 0; i < b.numFrames(); ++i)
            b.channels[0][i] = static_cast<float>(0.12 * std::sin(6.283185307 * frequency * i / 48000));
        ess.process(b);
        double energy = 0;
        for (size_t i = 2400; i < b.numFrames(); ++i)
            energy += b.channels[0][i] * b.channels[0][i];
        return 10 * std::log10(energy);
    };
    ok &= expect(extraReduction(8500, speech.extraDeEssDb) < extraReduction(8500, 0) - 3,
                 "Extra S attenuates sustained sibilance");
    ok &= expect(std::abs(extraReduction(200, 5) - extraReduction(200, 0)) < 0.01,
                 "Extra S preserves low vocal fundamentals");

    auto burstLevel = [](double frequency, double amount, int offset) {
        vc::DeEsser ess;
        ess.prepare(48000, 1, 5500, -30, 5, 0.5, 60, 0);
        ess.setAmount(amount);
        std::vector<float> signal(12000);
        for (size_t i = 0; i < signal.size(); ++i)
            signal[i] = static_cast<float>(0.12 * std::sin(6.283185307 * frequency * i / 48000));
        float* ch = signal.data();
        ess.process(&ch, 1, static_cast<int>(signal.size()));
        double energy = 0;
        for (int i = offset; i < offset + 480; ++i)
            energy += signal[i] * signal[i];
        return 10 * std::log10(energy);
    };
    ok &= expect(burstLevel(3450, 1, 240) < burstLevel(3450, 0, 240) - 2,
                 "De-ess amount controls upper-mid consonant attacks");
    ok &= expect(std::abs(burstLevel(3450, 1, 9600) - burstLevel(3450, 0, 9600)) < 0.05,
                 "Consonant reduction releases on sustained audio");
    ok &= expect(std::abs(burstLevel(200, 1, 240) - burstLevel(200, 0, 240)) < 0.05,
                 "Consonant reduction preserves the fundamental");

    const auto dull = makeRelativeSpectrum(-2, -1, -16, -30);
    const auto harsh = makeRelativeSpectrum(-2, -1, 0, -5);
    const auto balanced = makeRelativeSpectrum(-2, -1, -11.3, -41);
    auto correction = [](const std::vector<vc::EqBand>& bands, double hz) {
        for (const auto& band : bands)
            if (std::abs(band.freq - hz) < 1.0) return band.gainDb;
        return 0.0;
    };
    const auto dullEq = vc::computeNoiseAwareAutoEqBands(dull, dull, 0.6);
    ok &= expect(correction(dullEq, 2800) > 2.0 && correction(dullEq, 2800) <= 3.0
                 && correction(dullEq, 8000) == 0,
                 "Dull voice gets focused clarity without a high shelf boost");
    ok &= expect(correction(vc::computeNoiseAwareAutoEqBands(dull, harsh, 1), 2800) == 0,
                 "Harsh dry audio prevents a boost");
    ok &= expect(correction(vc::computeAutoEqBands(balanced), 2800) == 0,
                 "Balanced presence with missing air requires no boost");
    for (double hz : {4000.0, 8000.0})
        ok &= expect(correction(vc::computeAutoEqBands(harsh), hz) < 0
                     && correction(vc::computeNoiseAwareAutoEqBands(harsh, harsh), hz) < 0,
                     "Harsh voice receives upper-frequency cuts");
    auto limited = dull;
    limited.nearPeakFraction = 0.06;
    ok &= expect(correction(vc::computeNoiseAwareAutoEqBands(dull, limited, 1), 2800) == 0,
                 "Repeated dry peaks suppress automatic presence enhancement");
    auto recurring = makeHarmonicTone(150.0, 0.1, 3, 8000, 10.0);
    ok &= expect(vc::SpectrumAnalyzer::analyze(recurring).nearPeakFraction > 0.99,
                 "Peak density detects a recurrent ceiling");
    recurring.channels[0][100] = 0.95f;
    ok &= expect(std::abs(vc::SpectrumAnalyzer::analyze(recurring).nearPeakFraction - 0.01) < 1e-6,
                 "An isolated high peak does not indicate limiting");

    // Display profiles reuse the calibration signal without changing it.
    {
        auto source = makeHarmonicTone(250, .4, 3, 48000, 2);
        const auto original = source.channels;
        const auto low = vc::IntensityProfile::measure(source);
        ok &= expect(low.valid() && original == source.channels,
                     "Sparse display measurements preserve the calibration audio");
        for (auto& sample : source.channels[0]) sample *= .5f;
        const auto high = vc::IntensityProfile::measure(source);
        vc::IntensityPreview preview;
        preview.update(low, high, 0, 0, 0, 48000);
        ok &= expect(preview.peaks == low.peaks && preview.rms == low.rms
                     && preview.delta.dbAt(250) == 0,
                     "Minimum Intensity preserves the reference display");
        preview.update(low, high, .5, 0, 0, 48000);
        ok &= expect(std::abs(preview.peaks[0] - .75 * low.peaks[0]) < 1e-6
                     && std::abs(preview.rms[0] - .75 * low.rms[0]) < 1e-6
                     && std::abs(preview.delta.dbAt(250) + 3.01) < .02,
                     "Midpoint follows lower peaks and RMS along with spectral changes");
        preview.update(low, high, 1, 0, 20 * std::log10(2.), 48000);
        ok &= expect(preview.peaks == low.peaks && preview.rms == low.rms
                     && std::abs(preview.delta.dbAt(250)) < .01,
                     "Output compensation applies to both displays");
        auto denser = low;
        denser.peaks[0] = .8f * low.peaks[0];
        denser.rms[0] = .75f * low.peaks[0];
        denser.peaks[1] = 1.3f * low.peaks[1];
        denser.rms[1] = 1.2f * low.rms[1];
        for (int step = 0; step <= 10; ++step) {
            const double t = step / 10.0;
            preview.update(low, denser, t, 0, 0, 48000);
            ok &= expect(std::abs(preview.peaks[0] - (1 - .2 * t) * low.peaks[0]) < 1e-6
                         && std::abs(preview.peaks[1] - (1 + .3 * t) * low.peaks[1]) < 1e-6
                         && std::abs(preview.rms[1] - (1 + .2 * t) * low.rms[1]) < 1e-6
                         && preview.rms[0] <= preview.peaks[0]
                         && std::abs(preview.intensity - t) < 1e-6,
                         "Compression can reduce transients and raise quieter sections independently");
        }
        source.channels[0].assign(10, 0);
        const auto shortClip = vc::IntensityProfile::measure(source);
        preview.update(shortClip, shortClip, .75, 0, 0, 48000);
        ok &= expect(shortClip.valid() && preview.peaks.back() == 0
                     && preview.rms.front() == 0 && preview.delta.dbAt(500) == 0,
                     "Short silent clips have a stable flat preview");
        preview.update({}, high, 1, 0, 0, 48000);
        ok &= expect(preview.peaks.empty() && !preview.delta.valid,
                     "Missing cache data clears the previous file's display");
    }

    // ---- Voice fundamental (pitch) detection ----
    const auto malePitch = vc::PitchDetector::detectFundamental(makeHarmonicTone(120.0));
    ok &= expect(malePitch.valid && std::fabs(malePitch.f0Hz - 120.0) < 4.0,
                 "YIN should detect a 120 Hz fundamental within a few Hz");

    const auto femalePitch = vc::PitchDetector::detectFundamental(makeHarmonicTone(220.0));
    ok &= expect(femalePitch.valid && std::fabs(femalePitch.f0Hz - 220.0) < 6.0,
                 "YIN should detect a 220 Hz fundamental within a few Hz");

    const auto trapPitch = vc::PitchDetector::detectFundamental(makeOctaveTrap(150.0));
    ok &= expect(trapPitch.valid && std::fabs(trapPitch.f0Hz - 150.0) < 8.0,
                 "YIN should track the true fundamental despite a dominant 2nd harmonic (no octave jump)");

    const auto noisePitch = vc::PitchDetector::detectFundamental(makeWhiteNoise());
    ok &= expect(!noisePitch.valid,
                 "white noise should not yield a confident fundamental");

    // ---- Recording-wide Tone placement ----
    for (double hz : {85., 160., 250., 320.}) {
        const auto estimate = vc::PitchDetector::detectFundamental(makeHarmonicTone(hz));
        const double f = vc::tonePitchHz(estimate);
        const auto warm = vc::toneAmountBands(-1, f);
        const auto crisp = vc::tonePresetBands(vc::Tone::Crisp, f);
        ok &= expect(std::abs(f - hz) < 2
                     && std::abs(warm.front().freq - std::clamp(1.2 * hz, 180., 360.)) < 2
                     && std::abs(crisp.front().freq - std::clamp(1.2 * hz, 220., 360.)) < 2,
                     "Tone follows reliable pitch within each shelf's bounds");
        ok &= expect(vc::toneAmountBands(0, f).empty() && warm.back().freq == 7000
                     && warm.back().gainDb == -2 && crisp.back().freq == 6000
                     && crisp.back().gainDb == 4, "Neutral bypasses Tone and air is unchanged");
    }
    for (const vc::PitchResult bad : {vc::PitchResult{}, {true, 220, .12, 50, 200, 240},
                                     {true, 220, .8, 10, 200, 240},
                                     {true, 200, .7, 80, 110, 250}}) {
        ok &= expect(vc::tonePitchHz(bad) == 0 && vc::toneAmountBands(-1, vc::tonePitchHz(bad))[0].freq == 180
                     && vc::toneAmountBands(1, vc::tonePitchHz(bad))[0].freq == 220,
                     "Sparse, unvoiced or widely split pitch retains fixed shelves");
    }
    for (double t : {-1., -.5, 0., .5, 1.}) {
        ok &= expect(eqOnly(.1, t, true) == eqOnly(.1, t, false)
                     && eqOnly(.1, t, false) == eqOnly(1, t, false),
                     "Adaptive preview and export EQ agree independent of Intensity");
    }
    const auto warm250 = vc::toneAmountBands(-1, 250);
    ok &= expect(vc::eqResponseDb(warm250, 250, 48000) > 1.95
                 && vc::eqResponseDb(warm250, 500, 48000) < .4,
                 "High voices gain body without a large second harmonic boost");
    double previousGain = 4;
    for (int step = -100; step <= 100; ++step) {
        double gain = vc::eqResponseDb(vc::toneAmountBands(step / 100., 250), 250, 48000);
        ok &= expect(gain < previousGain, "Fundamental gain changes monotonically");
        previousGain = gain;
    }

    // ---- F0-relative auto-EQ placement ----
    const auto lowHeavy = makeLowHeavySpectrum();
    const auto thin = makeRelativeSpectrum(3, 0, -11, -24);
    const auto full = makeRelativeSpectrum(13, 0, -11, -24);
    const auto empty = makeRelativeSpectrum(-40, 0, -11, -24);
    ok &= expect(correction(vc::computeAutoEqBands(thin, 0.6, 110), 110) == 3.0,
                 "Thin speech can receive a 3 dB fundamental boost");
    ok &= expect(vc::computeAutoEqBands(full, 0.6, 110).empty(),
                 "Natural bass and balanced highs require no correction");
    ok &= expect(correction(vc::computeAutoEqBands(empty, 0.6, 110), 110) == 0
                 && correction(vc::computeNoiseAwareAutoEqBands(thin, full, 0.6, 110), 110) == 0,
                 "Missing bass and strong dry bass both prevent automatic boosts");
    ok &= expect(vc::computeAutoEqBands(lowHeavy, 0, 110).empty(), "Zero strength disables auto-EQ");
    auto pauses = makeHarmonicTone(110.0);
    const auto residue = makeHarmonicTone(480.0, 0.00001);
    for (int i = 0; i < 3; ++i)
        pauses.channels[0].insert(pauses.channels[0].end(), residue.channels[0].begin(), residue.channels[0].end());
    auto pitch = vc::PitchDetector::detectFundamental(pauses);
    ok &= expect(pitch.valid && std::abs(pitch.f0Hz - 110) < 3,
                 "Very quiet periodic residue in pauses cannot set the speaker pitch");
    const auto fixedBands = vc::computeAutoEqBands(lowHeavy, 1.0, 0.0);
    ok &= expect(std::fabs(bandFreq(fixedBands, vc::EqBand::Type::LowShelf) - 200.0) < 1.0,
                 "f0=0 keeps the legacy 200 Hz low shelf");
    ok &= expect(std::fabs(bandFreq(fixedBands, vc::EqBand::Type::Peak) - 320.0) < 1.0,
                 "f0=0 keeps the legacy 320 Hz low-mid peak");

    const auto pitchedBands = vc::computeAutoEqBands(lowHeavy, 1.0, 220.0);
    ok &= expect(std::fabs(bandFreq(pitchedBands, vc::EqBand::Type::LowShelf) - 220.0) < 1.0,
                 "a 220 Hz fundamental places the low shelf at the fundamental");
    ok &= expect(std::fabs(bandFreq(pitchedBands, vc::EqBand::Type::Peak) - 550.0) < 1.0,
                 "a 220 Hz fundamental places the low-mid peak near the 2nd-3rd harmonic (~2.5x)");

    // ---- Background music ducking ----
    const double unityRms = 1.0 / std::sqrt(2.0); // RMS of a unit-amplitude sine

    // Silent voice key leaves the music essentially untouched.
    const double quietMusic = duckedToneRms(1000.0, 0.0, 0.0, 12.0);
    ok &= expect(quietMusic > unityRms * 0.9,
                 "a silent voice key leaves the backing music near unity");

    // A loud voice key ducks full-band music well below unity.
    const double duckedMusic = duckedToneRms(1000.0, 0.0, 0.5, 12.0);
    ok &= expect(duckedMusic < unityRms * 0.6,
                 "a loud voice key ducks full-band music");

    // Mid-only blend (100%) protects the low end while still ducking the mids.
    const double midOnlyLow = duckedToneRms(80.0, 1.0, 0.5, 12.0);
    const double midOnlyMid = duckedToneRms(1000.0, 1.0, 0.5, 12.0);
    ok &= expect(midOnlyLow > midOnlyMid + 0.1,
                 "mid-only ducking protects the low end more than the mid band");
    ok &= expect(midOnlyLow > unityRms * 0.75,
                 "mid-only ducking leaves a low-frequency bassline mostly intact");

    if (!ok)
        return 1;

    std::cout << "DSP behavior tests passed\n";
    return 0;
}
