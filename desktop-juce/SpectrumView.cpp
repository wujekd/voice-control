#include "SpectrumView.h"

#include "Biquad.h"

#include <algorithm>
#include <cmath>

double SpectrumView::eqResponseAt(float freq) const {
    double db = vc::eqResponseDb(bands_, freq, sampleRate_);
    if (highpassHz_ > 0.0) {
        vc::Biquad hp;
        hp.setHighpass(sampleRate_, highpassHz_);
        db += hp.magnitudeDb(freq, sampleRate_);
    }
    return db;
}

juce::Path SpectrumView::eqCurvePath(float w, juce::Rectangle<float> plot,
                                     float midY) const {
    juce::Path eq;
    bool inPath = false;
    float prevPx = 0.0f, prevY = 0.0f;
    bool hadPrev = false;
    const auto yVisible = [&](float y) {
        return y >= plot.getY() && y <= plot.getBottom();
    };
    const auto clipToBoundary = [&](float x0, float y0, float x1, float y1) {
        const float yBound = (y0 > plot.getBottom() || y1 > plot.getBottom())
                                 ? plot.getBottom()
                                 : plot.getY();
        const float t = (yBound - y0) / (y1 - y0);
        return juce::Point<float>(x0 + t * (x1 - x0), yBound);
    };
    for (int px = 0; px <= (int) w; px += 2) {
        const float f = xToFreq((float) px, w);
        const float db = static_cast<float>(eqResponseAt(f));
        const float x = (float) px;
        const float y = midY - (db / kEqRangeDb) * (plot.getHeight() * 0.5f);
        const bool visible = yVisible(y);

        if (visible) {
            if (!inPath) {
                if (hadPrev && !yVisible(prevY))
                    eq.startNewSubPath(clipToBoundary(prevPx, prevY, x, y));
                else
                    eq.startNewSubPath(x, y);
                inPath = true;
            } else {
                eq.lineTo(x, y);
            }
        } else if (inPath && hadPrev && yVisible(prevY)) {
            const auto p = clipToBoundary(prevPx, prevY, x, y);
            eq.lineTo(p.x, p.y);
            inPath = false;
        }

        prevPx = x;
        prevY = y;
        hadPrev = true;
    }
    return eq;
}

void SpectrumView::paint(juce::Graphics& g) {
    auto bounds = getLocalBounds().toFloat();
    const float w = bounds.getWidth();
    const auto plot = bounds;

    g.setColour(juce::Colour(0xff14161b));
    g.fillRoundedRectangle(bounds, 6.0f);

    // A band measurement is not a continuous EQ response. Colour the
    // measured intervals without changing the user’s EQ curve.
    const float processed = 1.0f - bypassMix_;
    if (showLive_ && processed > 0) {
        auto highlight = [&](float lo, float hi, vc::BandChange band, juce::Colour colour) {
            if (!band.valid || band.db <= 0.0f) return;
            const float amount = processed * juce::jlimit(0.0f, 1.0f, band.db / 18.0f);
            const float x = freqToX(lo, w);
            const float width = freqToX(hi, w) - x;
            g.setColour(colour.withAlpha(0.24f * amount));
            g.fillRect(x, plot.getY(), width, plot.getHeight());
            g.setColour(colour.withAlpha(amount));
            g.fillRect(x, plot.getY(), width, 2.0f);
        };
        highlight(2500, 6000, sibilance_.lower, juce::Colour(0xffe0c050));
        highlight(6000, 10000, sibilance_.upper, juce::Colour(0xffff9966));
    }

    // Frequency grid (no bottom label band — plot uses the full height).
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f }) {
        const float x = freqToX(f, w);
        g.setColour(juce::Colours::white.withAlpha(0.06f));
        g.drawVerticalLine(static_cast<int>(x), plot.getY(), plot.getBottom());
    }

    // Sparse frequency labels drawn *inside* the plot so the panel keeps its
    // height. Only the decade marks (100 Hz, 1 k, 10 k) are labelled.
    g.setColour(juce::Colours::white.withAlpha(0.28f));
    g.setFont(juce::Font(juce::FontOptions(10.0f)));
    for (auto [f, label] : { std::pair{ 100.0f, "100" },
                             std::pair{ 1000.0f, "1k" },
                             std::pair{ 10000.0f, "10k" } }) {
        const float x = freqToX(f, w);
        g.drawText(label, juce::Rectangle<float>(x + 3.0f, plot.getBottom() - 14.0f, 32.0f, 12.0f),
                   juce::Justification::bottomLeft);
    }

    // Spectrum fill: live output while playing, otherwise the static input average.
    const bool live = showLive_ && liveSpectrum_.valid;
    const vc::SpectrumResult& spec = live ? liveSpectrum_ : spectrum_;
    // Playback FFT already follows the audible A/B signal. Only the paused
    // display needs to morph between the two whole-file spectra.
    const auto spectrumAt = [&](float hz) {
        if (live || !original_.valid || bypassMix_ <= 0.0f) return spec.dbAt(hz);
        return processed * spec.dbAt(hz) + bypassMix_ * original_.dbAt(hz);
    };
    const auto trace = juce::Colour(0xff4fb6a0).interpolatedWith(juce::Colour(0xffa4acb8), bypassMix_);
    if (spec.valid) {
        float maxDb = -120.0f;
        for (int px = 0; px <= (int) w; px += 2)
            maxDb = juce::jmax(maxDb, spectrumAt(xToFreq((float) px, w)));
        const float top = maxDb + 10.0f, bot = maxDb - 70.0f;
        auto mapDb = [&](float db) { return juce::jmap(db, bot, top, plot.getBottom(), plot.getY()); };

        juce::Path path;
        path.startNewSubPath(0.0f, plot.getBottom());
        for (int px = 0; px <= (int) w; px += 2) {
            const float f = xToFreq((float) px, w);
            path.lineTo((float) px, juce::jlimit(plot.getY(), plot.getBottom(), mapDb(spectrumAt(f))));
        }
        path.lineTo(w, plot.getBottom());
        path.closeSubPath();
        g.setColour(live ? trace.withAlpha(0.22f)
                         : juce::Colours::white.withAlpha(0.10f));
        g.fillPath(path);

        // The input anchors the scale. Dynamics move only the output trace.
        if (!live) {
            juce::Path after;
            bool started = false;
            for (int px = 0; px <= (int) w; px += 2) {
                const float f = xToFreq((float) px, w);
                const float dynamics = intensityDelta_.valid ? intensityDelta_.dbAt(f) : 0.0f;
                const float db = spectrumAt(f) + processed * (static_cast<float>(eqResponseAt(f)) + dynamics);
                const float y = juce::jlimit(plot.getY(), plot.getBottom(), mapDb(db));
                if (!started) { after.startNewSubPath((float) px, y); started = true; }
                else after.lineTo((float) px, y);
            }
            g.setColour(trace.withAlpha(0.85f));
            g.strokePath(after, juce::PathStrokeType(1.0f));
        }
    }

    // EQ curve on a fixed dB scale (0 dB at vertical centre).
    const float midY = plot.getCentreY();
    g.setColour(juce::Colours::white.withAlpha(0.12f * processed));
    g.drawHorizontalLine(static_cast<int>(midY), 0.0f, w);

    // Only the analysed corrections, manual EQ and tone shape this curve.
    if (processed > 0) {
        g.setColour(juce::Colour(0xff2dd4bf).withAlpha(processed));
        g.strokePath(eqCurvePath(w, plot, midY), juce::PathStrokeType(2.0f));
    }

    const auto time = juce::String::formatted("%02d:%02d", elapsedSeconds_ / 60, elapsedSeconds_ % 60);
    const auto clock = juce::Rectangle<int>(6, 5, 54 + 9 * (time.length() - 5), 20);
    g.setColour(juce::Colour(0xe510151a));
    g.fillRoundedRectangle(clock.toFloat(), 4.0f);
    g.setColour(juce::Colour(0xffd2fbf6));
    g.setFont(juce::Font(juce::FontOptions(juce::Font::getDefaultMonospacedFontName(), 14.0f, juce::Font::bold)));
    g.drawText(time, clock, juce::Justification::centred);

    g.setColour(juce::Colours::white.withAlpha(0.4f));
    g.setFont(juce::Font(juce::FontOptions(10.0f)));
    g.drawText(bypassMix_ >= 0.5f ? juce::String("Original") : "EQ curve  (+/-" + juce::String((int) kEqRangeDb) + " dB)",
               getLocalBounds().reduced(4), juce::Justification::topRight);

}
