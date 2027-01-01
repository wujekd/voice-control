#include "DenoiseStreamer.h"
#include <cmath>

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    vc::AudioBuffer input;
    input.channels.resize(2, std::vector<float>(48037));
    for (auto& channel : input.channels)
        for (size_t i = 0; i < channel.size(); ++i)
            channel[i] = 0.1f * std::sin(0.06f * static_cast<float>(i));
    vc::DenoiseStreamer worker;
    worker.start(input, argv[1]);
    double lastProgress = 0.0;
    bool monotonic = true;
    worker.waitUntilComplete([&](double value) {
        monotonic = monotonic && value >= lastProgress && value <= 1.0;
        lastProgress = value;
    });
    if (!monotonic || lastProgress != 1.0) return 1;
    const auto& result = worker.denoised();
    if (!worker.modelReady() || !worker.isComplete() || result.numChannels() != 2
        || result.numFrames() != input.numFrames()) return 1;
    for (const auto& channel : result.channels) {
        double power = 0;
        for (float sample : channel) power += sample * sample;
        if (!std::isfinite(power) || power == 0) return 1;
    }
    return 0;
}
