#include "FileDropComponent.h"
#include "LoadProgress.h"

#include <cmath>

namespace {
const juce::StringArray kMediaExtensions {
    // video
    "mp4", "mov", "m4v", "mkv", "avi", "webm",
    // audio
    "wav", "mp3", "m4a", "aac", "flac", "aiff", "aif", "ogg", "opus"
};
const juce::String kDefaultStatus { "Add voice audio or video\nDrag here, or click to browse" };
}

FileDropComponent::FileDropComponent()
    : status_(kDefaultStatus) {}

bool FileDropComponent::looksLikeVideo(const juce::String& path) {
    return kMediaExtensions.contains(juce::File(path).getFileExtension()
                                         .removeCharacters(".").toLowerCase());
}

void FileDropComponent::setStatus(const juce::String& text) {
    status_ = text;
    repaint();
}

void FileDropComponent::setBusy(bool busy) {
    if (busy_ == busy)
        return;

    busy_ = busy;
    loadValue_ = 0;
    startedMs_ = juce::Time::getMillisecondCounterHiRes();
    finishMs_ = 0.0;
    repaint();
}

void FileDropComponent::setLoadProgress(int value) {
    const double now = juce::Time::getMillisecondCounterHiRes();
    if (value > loadValue_) {
        loadValue_ = value;
        if (value > LoadProgress::denoising && value < LoadProgress::ready
            && now - startedMs_ >= 750.0) {
            // Smooth the predicted finish time, then count down between updates.
            const double estimate = startedMs_ + (now - startedMs_) * static_cast<double>(LoadProgress::ready) / value;
            finishMs_ = finishMs_ == 0.0 ? estimate : 0.85 * finishMs_ + 0.15 * estimate;
        }
    }
    repaint();
}

void FileDropComponent::deliver(const juce::File& f) {
    if (!busy_ && f.existsAsFile() && onFile)
        onFile(f);
}

void FileDropComponent::paint(juce::Graphics& g) {
    auto r = getLocalBounds().toFloat();
    if (busy_) {
        const auto green = juce::Colour(0xff2dd4bf);
        g.setColour(juce::Colour(0xff151b20));
        g.fillRoundedRectangle(r, 6.0f);
        auto panel = getLocalBounds().withSizeKeepingCentre(juce::jmin(430, getWidth() - 36), 66);
        auto header = panel.removeFromTop(22);
        g.setFont(juce::Font(juce::FontOptions(15.0f).withStyle("Bold")));
        g.setColour(green);
        g.drawText(juce::String(loadValue_ / 10) + "%", header.removeFromRight(55),
                   juce::Justification::centredRight);
        g.setColour(juce::Colours::white.withAlpha(0.94f));
        g.drawText(LoadProgress::label(loadValue_), header, juce::Justification::centredLeft);
        panel.removeFromTop(7);
        auto track = panel.removeFromTop(7).toFloat();
        g.setColour(juce::Colour(0xff344148));
        g.fillRoundedRectangle(track, 3.5f);
        g.setColour(green);
        const double now = juce::Time::getMillisecondCounterHiRes();
        if (loadValue_ == 0) {
            // The decoder cannot report a fraction until the PCM file exists.
            const float phase = static_cast<float>(0.5 - 0.5 * std::cos((now - startedMs_) * 0.004));
            g.fillRoundedRectangle(track.withWidth(45.0f).translated(phase * (track.getWidth() - 45.0f), 0), 3.5f);
        } else {
            g.fillRoundedRectangle(track.withWidth(track.getWidth() * static_cast<float>(loadValue_) / static_cast<float>(LoadProgress::ready)), 3.5f);
        }

        juce::String detail;
        if (loadValue_ == LoadProgress::ready)
            detail.clear();
        else if (finishMs_ > now) {
            const int seconds = static_cast<int>(std::ceil((finishMs_ - now) / 1000.0));
            detail = juce::String::formatted("About %02d:%02d remaining", seconds / 60, seconds % 60);
        } else if (loadValue_ >= LoadProgress::calibrating)
            detail = "Finishing up";
        else if (loadValue_ != LoadProgress::restoring)
            detail = "Estimating time remaining…";
        panel.removeFromTop(5);
        g.setFont(juce::Font(juce::FontOptions(13.0f)));
        g.setColour(juce::Colour(0xffb1c0c6));
        g.drawText(detail, panel, juce::Justification::centred);
        return;
    }

    const bool showText = status_.isNotEmpty() && status_ != kDefaultStatus;

    auto icon = r.withSizeKeepingCentre(30.0f, 30.0f);
    if (showText)
        icon.setY(r.getCentreY() - 24.0f);

    const float cx = icon.getCentreX();
    const float cy = icon.getCentreY();

    g.setColour(highlight_ ? juce::Colours::aqua : juce::Colour(0xff1f7d72));
    g.fillEllipse(icon);
    g.setColour(juce::Colours::white);
    g.drawLine(cx - 7.0f, cy, cx + 7.0f, cy, 2.0f);
    g.drawLine(cx, cy - 7.0f, cx, cy + 7.0f, 2.0f);

    if (showText) {
        g.setColour(juce::Colours::white.withAlpha(0.85f));
        g.setFont(juce::Font(juce::FontOptions(13.0f)));
        auto textArea = getLocalBounds().reduced(12);
        textArea.removeFromTop(static_cast<int>(icon.getBottom()) + 10);
        g.drawFittedText(status_, textArea, juce::Justification::centred, 1);
    }
}

void FileDropComponent::mouseUp(const juce::MouseEvent&) {
    if (busy_) return;
    chooser_ = std::make_unique<juce::FileChooser>(
        "Choose a video or audio file", juce::File(),
        "*.mp4;*.mov;*.m4v;*.mkv;*.avi;*.webm;*.wav;*.mp3;*.m4a;*.aac;*.flac;*.aiff;*.aif;*.ogg;*.opus");
    chooser_->launchAsync(juce::FileBrowserComponent::openMode
                              | juce::FileBrowserComponent::canSelectFiles,
                          [this](const juce::FileChooser& fc) { deliver(fc.getResult()); });
}

bool FileDropComponent::isInterestedInFileDrag(const juce::StringArray& files) {
    if (busy_) return false;
    for (const auto& f : files)
        if (looksLikeVideo(f)) return true;
    return false;
}

void FileDropComponent::fileDragEnter(const juce::StringArray&, int, int) {
    highlight_ = true;
    repaint();
}

void FileDropComponent::fileDragExit(const juce::StringArray&) {
    highlight_ = false;
    repaint();
}

void FileDropComponent::filesDropped(const juce::StringArray& files, int, int) {
    highlight_ = false;
    repaint();
    for (const auto& f : files) {
        if (looksLikeVideo(f)) {
            deliver(juce::File(f));
            return;
        }
    }
}
