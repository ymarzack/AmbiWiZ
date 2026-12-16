#pragma once

#include "app/Config.h"

#include <cstdint>

namespace ambiwiz {

/// Output color + WiZ dimming level produced by the analyzer or smoother.
struct RgbDim {
    uint8_t r = 0;
    uint8_t g = 0;
    uint8_t b = 0;
    uint8_t dimming = 10;
    bool isBlack = false;
    bool isNeutral = false;
};

struct AnalyzeParams {
    ColorMode mode = ColorMode::DominantVibrant;
    float saturationBoost = 1.25f;
    uint8_t minDimming = 10;
    uint8_t maxDimming = 100;
    float midBrightness = 1.00f;
    float gainR = 1.0f;
    float gainG = 1.0f;
    float gainB = 1.0f;
};

/// Analyzes a downsampled BGRA 32-bit frame and produces a normalized RGB + dimming target.
class ColorAnalyzer {
public:
    static RgbDim analyzeBgra(const uint8_t* bgra,
                              int width,
                              int height,
                              int strideBytes,
                              const AnalyzeParams& params);
};

/// Frame-rate-independent exponential moving average smoother with change deadband.
class ColorSmoother {
public:
    void reset();

    /// Advances the smoothed state toward `target` using `smoothing` (0..0.95) and `dtSec`.
    RgbDim update(const RgbDim& target, float smoothing, float dtSec);

    /// Returns true if `candidate` differs enough from the last sent color to warrant a UDP packet.
    bool shouldSend(const RgbDim& candidate, int threshold = 3) const;

    /// Records `sent` as the most recently transmitted state.
    void markSent(const RgbDim& sent);

private:
    bool hasValue_ = false;
    float r_ = 0.0f;
    float g_ = 0.0f;
    float b_ = 0.0f;
    float dimming_ = 10.0f;
    bool isBlack_ = false;
    bool isNeutral_ = false;

    bool hasSent_ = false;
    RgbDim lastSent_{};
};

} // namespace ambiwiz
