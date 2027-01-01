#include "Eq.h"
#include "PitchDetector.h"

#include <algorithm>
#include <cmath>

namespace vc {

namespace {

struct BalanceBands {
    double lowRel = 0.0;
    double mudRel = 0.0;
    double warmthRel = 0.0;
    double clarityRel = 0.0;
    double midRel = 0.0;
    double trebleRel = 0.0;
    double presRel = 0.0;
    double airRel = 0.0;
};

// Where the low/low-mid bands are measured and placed. Derived from the voice
// fundamental when known; falls back to the legacy fixed layout otherwise.
struct BalanceLayout {
    double lowLo, lowHi;       // low-energy (fundamental) measurement window
    double mudLo, mudHi;       // low-mid (2nd-3rd harmonic) measurement window
    double anchorLo, anchorHi; // speech-core reference window
    double lowShelfFreq;       // low shelf placement
    double mudPeakFreq;        // low-mid peak placement
};

BalanceLayout layoutFor(double f0) {
    if (f0 <= 0.0)
        return { 60.0, 200.0, 200.0, 450.0, 300.0, 3000.0, 200.0, 320.0 };

    const double low = std::clamp(f0, 80.0, 300.0);
    return {
        0.6 * low, 1.4 * low,                 // fundamental region
        1.8 * low, 3.5 * low,                 // 2nd-3rd harmonic region
        std::max(300.0, 1.5 * low), 3500.0,   // keep the anchor above the fundamental
        low,                                  // low shelf at the fundamental
        std::clamp(2.5 * low, 250.0, 900.0),  // low-mid peak near the harmonics
    };
}

BalanceBands measureBalanceBands(const SpectrumResult& spectrum, const BalanceLayout& layout) {
    const double anchor = spectrum.bandDb(layout.anchorLo, layout.anchorHi);
    return {
        spectrum.bandDb(layout.lowLo, layout.lowHi)   - anchor,
        spectrum.bandDb(layout.mudLo, layout.mudHi)   - anchor,
        spectrum.bandDb(160.0, 315.0)                 - anchor,
        spectrum.bandDb(2500.0, 5000.0)               - anchor,
        spectrum.bandDb(1250.0, 2500.0)              - anchor,
        spectrum.bandDb(5000.0, 10000.0)             - anchor,
        spectrum.bandDb(3000.0, 6000.0)               - anchor,
        spectrum.bandDb(8000.0, 14000.0)              - anchor,
    };
}

} // namespace

double tonePitchHz(const PitchResult& pitch) {
    // A few periodic frames in noise, or two widely separated speakers,
    // should not move the shelf for the entire recording.
    if (!pitch.valid || pitch.voicedFrames < 16 || !(pitch.confidence >= 0.20)
        || !(pitch.f0Hz >= 70 && pitch.f0Hz <= 500)
        || !(pitch.lowerQuartileHz > 0 && pitch.lowerQuartileHz <= pitch.f0Hz
             && pitch.upperQuartileHz >= pitch.f0Hz
             && pitch.upperQuartileHz <= 1.6 * pitch.lowerQuartileHz))
        return 0.0;
    return pitch.f0Hz;
}

std::vector<EqBand> tonePresetBands(Tone tone, double pitchHz) {
    switch (tone) {
        case Tone::Warm:
            return toneAmountBands(-1.0, pitchHz);
        case Tone::Crisp:
            return toneAmountBands(1.0, pitchHz);
        case Tone::Natural:
        default:
            return {};
    }
}

std::vector<EqBand> toneAmountBands(double amount, double pitchHz) {
    amount = std::clamp(amount, -1.0, 1.0);
    if (std::fabs(amount) < 0.001)
        return {};

    // Keep the original bass response for low voices. At 1.2 F0 the
    // Warm shelf delivers about +2 dB at F0 and only +0.35 dB at 2 F0.
    const double floorHz = amount < 0.0 ? 180.0 : 220.0;
    const double shelfHz = std::isfinite(pitchHz)
        ? std::clamp(1.2 * pitchHz, floorHz, 360.0) : floorHz;
    if (amount < 0.0) {
        const double s = -amount;
        return {
            { EqBand::Type::LowShelf,  shelfHz,  3.0 * s,  0.7071 }, // body
            { EqBand::Type::HighShelf, 7000.0, -2.0 * s, 0.7071 }, // soften
        };
    }

    return {
        { EqBand::Type::LowShelf,  shelfHz,  -1.5 * amount, 0.7071 }, // trim mud
        { EqBand::Type::HighShelf, 6000.0,  4.0 * amount, 0.7071 }, // air
    };
}

// Average power per bin is naturally higher in the narrow fundamental
// region than across the entire speech core. Allow a wide neutral range.
static void addCorrections(std::vector<EqBand>& bands, const BalanceLayout& layout,
                           const BalanceBands& voice, const BalanceBands& dry,
                           double strength, bool pitched, double boostScale) {
    auto add = [&](EqBand::Type type, double hz, double db, double q) {
        if (std::abs(db) >= 0.1) bands.push_back({type, hz, db, q});
    };
    const double body = std::max(voice.lowRel, dry.lowRel);
    if (voice.lowRel > 15.0) {
        add(EqBand::Type::LowShelf, layout.lowShelfFreq,
            -std::min(5.0, strength * (voice.lowRel - 15.0)), 0.7071);
    } else if (pitched && body < 10.0 && std::min(voice.lowRel, dry.lowRel) > -10.0) {
        // As the fundamental enters the low mids, avoid boosting the same
        // region we may need to attenuate for clarity.
        const double separation = std::clamp((250.0 - layout.lowShelfFreq) / 90.0, 0.0, 1.0);
        add(EqBand::Type::Peak, layout.lowShelfFreq,
            boostScale * separation * std::min(3.0, 1.8 * strength * (10.0 - body)), 1.15);
    }

    // Treat weak articulation separately from missing high frequencies.
    // Require agreement across the dry and denoised profiles in both windows.
    const double clarity = std::max(voice.clarityRel, dry.clarityRel);
    const double presence = std::max(voice.presRel, dry.presRel);
    const double confidence = std::clamp(1.0 - std::abs(voice.clarityRel - dry.clarityRel) / 6.0, 0.0, 1.0);
    const double deficit = std::min(-11.0 - clarity, -12.0 - presence);
    const double lift = boostScale * std::min(3.0, strength * 1.8 * std::max(0.0, deficit)) * confidence
                      * std::clamp((std::min(voice.clarityRel, dry.clarityRel) + 22.0) / 3.0, 0.0, 1.0);

    // Low-mid resonances and excessive warmth overlap. Choose one correction
    // so the two detectors cannot stack cuts on a single vocal harmonic.
    const double excess = std::min(voice.mudRel - 7.0, voice.mudRel - voice.midRel - 14.5);
    const double resonance = std::clamp(1.6 * strength * excess, 0.0, 5.0);
    const double warmth = std::min(voice.warmthRel, dry.warmthRel);
    const double masking = std::clamp((warmth - 7.0) * 0.75, 0.0, 2.4) * lift / 3.0;
    if (masking > resonance)
        add(EqBand::Type::Peak, 310, -masking, 0.8);
    else
        add(EqBand::Type::Peak, layout.mudPeakFreq, -resonance, 0.85);

    if (voice.presRel > -7.0)
        add(EqBand::Type::Peak, 4000, -std::min(4.0, (voice.presRel + 7.0) * strength), 0.9);
    else
        add(EqBand::Type::Peak, 2800, lift, 0.95);

    // High shelves only tame excess. A natural top-octave rolloff does
    // not justify a shelf boost, especially over hiss or codec artifacts.
    const double brightness = std::min(voice.trebleRel + 18.0, voice.trebleRel - voice.midRel + 11.0);
    if (voice.airRel > -12.0)
        add(EqBand::Type::HighShelf, 8000, -std::min(4.0, (voice.airRel + 12.0) * strength), 0.7071);
    else if (brightness > 0.0)
        add(EqBand::Type::HighShelf, 5500, -std::min(4.0, brightness * strength), 0.7071);
}

std::vector<EqBand> computeAutoEqBands(const SpectrumResult& spectrum, double strength, double f0) {
    return computeNoiseAwareAutoEqBands(spectrum, spectrum, strength, f0);
}

std::vector<EqBand> computeNoiseAwareAutoEqBands(const SpectrumResult& voiceSpectrum,
                                                 const SpectrumResult& drySpectrum,
                                                 double strength, double f0) {
    const auto& voice = voiceSpectrum.valid ? voiceSpectrum : drySpectrum;
    if (!voice.valid) return {};
    const auto layout = layoutFor(f0);
    if (voice.bandDb(layout.anchorLo, layout.anchorHi) <= -110.0) return {};
    const auto profile = measureBalanceBands(voice, layout);
    const auto dry = drySpectrum.valid ? measureBalanceBands(drySpectrum, layout) : profile;
    std::vector<EqBand> bands;
    strength = std::clamp(strength, 0.0, 1.0);
    // Frequent peaks near a common ceiling suggest prior mastering.
    // Back off enhancement only. Corrective cuts remain available.
    const auto& original = drySpectrum.valid ? drySpectrum : voice;
    const double boostScale = std::clamp((0.04 - original.nearPeakFraction) / 0.03, 0.0, 1.0);
    addCorrections(bands, layout, profile, dry, strength, f0 > 0.0, boostScale);
    return bands;
}

void configureBiquad(Biquad& bq, const EqBand& band, double sampleRate) {
    switch (band.type) {
        case EqBand::Type::LowShelf:
            bq.setLowShelf(sampleRate, band.freq, band.gainDb, band.q);
            break;
        case EqBand::Type::HighShelf:
            bq.setHighShelf(sampleRate, band.freq, band.gainDb, band.q);
            break;
        case EqBand::Type::Peak:
        default:
            bq.setPeaking(sampleRate, band.freq, band.gainDb, band.q);
            break;
    }
}

double eqResponseDb(const std::vector<EqBand>& bands, double freqHz, double sampleRate) {
    double total = 0.0;
    Biquad bq;
    for (const auto& band : bands) {
        configureBiquad(bq, band, sampleRate);
        total += bq.magnitudeDb(freqHz, sampleRate);
    }
    return total;
}

} // namespace vc
