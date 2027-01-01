#pragma once

#include <atomic>

// The loading thread publishes a single value in thousandths. Reading it
// never requires touching buffers that the worker may still be replacing.
struct LoadProgress {
    enum Milestone {
        decoding = 0, analysis = 100, restoring = 190, denoising = 200,
        equalizing = 750, calibrating = 850, secondPass = 925, ready = 1000
    };
    std::atomic<int> value { decoding };

    static const char* label(int n) {
        if (n >= ready) return "Ready";
        if (n >= calibrating) return "Calibrating loudness";
        if (n >= equalizing) return "Calculating automatic EQ";
        if (n >= denoising) return "Removing background noise";
        if (n >= restoring) return "Restoring saved analysis";
        if (n >= analysis) return "Analysing voice";
        return "Loading audio";
    }
};
