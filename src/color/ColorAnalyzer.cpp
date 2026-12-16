#include "color/ColorAnalyzer.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>

namespace ambiwiz {

namespace {

constexpr int kHueBins = 36; // 10 degrees per bin

struct Hsv {
    float h; // [0, 360)
    float s; // [0, 1]
    float v; // [0, 1]
};

Hsv rgbToHsv(float r, float g, float b) {
    float maxC = std::max({r, g, b});
    float minC = std::min({r, g, b});
    float delta = maxC - minC;

    float h = 0.0f;
    if (delta > 1e-5f) {
        if (maxC == r) {
            h = 60.0f * std::fmod(((g - b) / delta), 6.0f);
        } else if (maxC == g) {
            h = 60.0f * (((b - r) / delta) + 2.0f);
        } else {
            h = 60.0f * (((r - g) / delta) + 4.0f);
        }
        if (h < 0.0f) {
            h += 360.0f;
        }
    }

    float s = (maxC > 1e-5f) ? (delta / maxC) : 0.0f;
    return {h, s, maxC};
}

void hsvToRgb(float h, float s, float v, float& r, float& g, float& b) {
    if (s <= 1e-5f) {
        r = g = b = v;
        return;
    }

    float hh = std::fmod(h, 360.0f);
    if (hh < 0.0f) {
        hh += 360.0f;
    }
    hh /= 60.0f;
    int i = static_cast<int>(std::floor(hh)) % 6;
    float f = hh - std::floor(hh);
    float p = v * (1.0f - s);
    float q = v * (1.0f - s * f);
    float t = v * (1.0f - s * (1.0f - f));

    switch (i) {
        case 0: r = v; g = t; b = p; break;
        case 1: r = q; g = v; b = p; break;
        case 2: r = p; g = v; b = t; break;
        case 3: r = p; g = q; b = v; break;
        case 4: r = t; g = p; b = v; break;
        default: r = v; g = p; b = q; break;
    }
}

uint8_t mapDimming(float avgV, uint8_t minDim, uint8_t maxDim, float midBrightness) {
    uint8_t lo = std::clamp<uint8_t>(minDim, 10, 100);
    uint8_t hi = std::clamp<uint8_t>(maxDim, lo, 100);
    float mid = std::clamp(midBrightness, 0.25f, 2.50f);
    float exponent = 0.7f / mid;
    float curved = std::pow(std::clamp(avgV, 0.0f, 1.0f), exponent);
    float dim = static_cast<float>(lo) + curved * static_cast<float>(hi - lo);
    return static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(dim)),
                                           static_cast<int>(lo),
                                           static_cast<int>(hi)));
}

void finalizeColor(float r,
                   float g,
                   float b,
                   float avgV,
                   const AnalyzeParams& params,
                   RgbDim& out) {
    Hsv hsv = rgbToHsv(std::clamp(r, 0.0f, 1.0f),
                       std::clamp(g, 0.0f, 1.0f),
                       std::clamp(b, 0.0f, 1.0f));

    const bool neutralScene = (hsv.s < 0.14f);

    // Smoothly ramp saturation boost & LED gamma by chromaticity so near-white/neutral scenes
    // stay clean white even at high user saturationBoost settings.
    float satBoost = std::clamp(params.saturationBoost, 0.0f, 2.0f);
    float chromaRamp = std::clamp((hsv.s - 0.12f) / 0.25f, 0.0f, 1.0f);
    float effectiveBoost = 1.0f + (satBoost - 1.0f) * chromaRamp;
    hsv.s = std::clamp(hsv.s * effectiveBoost, 0.0f, 1.0f);

    float nr = 1.0f, ng = 1.0f, nb = 1.0f;
    hsvToRgb(hsv.h, hsv.s, 1.0f, nr, ng, nb);

    // Normalize max channel to 1.0 and apply LED gamma correction for linear-PWM WiZ bulbs.
    float maxChan = std::max({nr, ng, nb});
    if (maxChan > 1e-5f) {
        nr /= maxChan;
        ng /= maxChan;
        nb /= maxChan;
    } else {
        nr = ng = nb = 1.0f;
    }

    float gamma = 1.0f + 1.0f * chromaRamp;
    nr = std::pow(std::clamp(nr, 0.0f, 1.0f), gamma) * std::clamp(params.gainR, 0.00f, 1.00f);
    ng = std::pow(std::clamp(ng, 0.0f, 1.0f), gamma) * std::clamp(params.gainG, 0.00f, 1.00f);
    nb = std::pow(std::clamp(nb, 0.0f, 1.0f), gamma) * std::clamp(params.gainB, 0.00f, 1.00f);

    // Re-normalize max channel to 1.0 so the preview matches WiZ internal RGB normalization.
    float maxCal = std::max({nr, ng, nb});
    if (maxCal > 1e-5f) {
        nr /= maxCal;
        ng /= maxCal;
        nb /= maxCal;
    }

    out.r = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(nr * 255.0f)), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(ng * 255.0f)), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(nb * 255.0f)), 0, 255));
    out.dimming = mapDimming(avgV, params.minDimming, params.maxDimming, params.midBrightness);
    out.isBlack = false;
    out.isNeutral = neutralScene;
}

} // namespace

RgbDim ColorAnalyzer::analyzeBgra(const uint8_t* bgra,
                                  int width,
                                  int height,
                                  int strideBytes,
                                  const AnalyzeParams& params) {
    RgbDim result;
    uint8_t loDim = std::clamp<uint8_t>(params.minDimming, 10, 100);
    result.dimming = loDim;

    if (!bgra || width <= 0 || height <= 0 || strideBytes < width * 4) {
        result.isBlack = true;
        return result;
    }

    double sumAllV = 0.0;
    const int totalPixels = width * height;

    double nonBlackCount = 0.0;
    double avgNonBlackR = 0.0;
    double avgNonBlackG = 0.0;
    double avgNonBlackB = 0.0;

    struct BinAccum {
        double weight = 0.0;
        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
    };
    std::array<BinAccum, kHueBins> bins{};
    double chromaticPixelCount = 0.0;

    for (int y = 0; y < height; ++y) {
        const uint8_t* row = bgra + y * strideBytes;
        for (int x = 0; x < width; ++x) {
            const float b = static_cast<float>(row[x * 4 + 0]) / 255.0f;
            const float g = static_cast<float>(row[x * 4 + 1]) / 255.0f;
            const float r = static_cast<float>(row[x * 4 + 2]) / 255.0f;

            const Hsv hsv = rgbToHsv(r, g, b);
            sumAllV += hsv.v;

            // Ignore near-black pixels (e.g. letterbox bars) when estimating color.
            if (hsv.v < 0.08f) {
                continue;
            }

            nonBlackCount += 1.0;
            avgNonBlackR += r;
            avgNonBlackG += g;
            avgNonBlackB += b;

            if (params.mode == ColorMode::DominantVibrant && hsv.s > 0.14f) {
                // Balanced weighting (S * sqrt(V)) prevents small neon/sky patches from overriding
                // large natural areas like green foliage.
                const double w = static_cast<double>(hsv.s) * std::sqrt(static_cast<double>(hsv.v));
                int bin = static_cast<int>(hsv.h / (360.0f / kHueBins)) % kHueBins;
                if (bin < 0) {
                    bin += kHueBins;
                }
                bins[bin].weight += w;
                bins[bin].r += r * w;
                bins[bin].g += g * w;
                bins[bin].b += b * w;
                chromaticPixelCount += 1.0;
            }
        }
    }

    const float avgV = static_cast<float>(sumAllV / static_cast<double>(totalPixels));
    if (avgV < 0.03f || nonBlackCount < 1.0) {
        result.r = 0;
        result.g = 0;
        result.b = 0;
        result.dimming = loDim;
        result.isBlack = true;
        return result;
    }

    const float baseR = static_cast<float>(avgNonBlackR / nonBlackCount);
    const float baseG = static_cast<float>(avgNonBlackG / nonBlackCount);
    const float baseB = static_cast<float>(avgNonBlackB / nonBlackCount);

    if (params.mode == ColorMode::GlobalAverage) {
        finalizeColor(baseR, baseG, baseB, avgV, params, result);
        return result;
    }

    // DominantVibrant: find peak hue sector including immediate neighbors (+-1 bin) for stability.
    int bestBin = 0;
    double bestNeighborhoodWeight = -1.0;
    for (int i = 0; i < kHueBins; ++i) {
        int prev = (i + kHueBins - 1) % kHueBins;
        int next = (i + 1) % kHueBins;
        double nw = bins[i].weight + 0.5 * (bins[prev].weight + bins[next].weight);
        if (nw > bestNeighborhoodWeight) {
            bestNeighborhoodWeight = nw;
            bestBin = i;
        }
    }

    const double chromaticAreaRatio = chromaticPixelCount / nonBlackCount;
    const float t = std::clamp(static_cast<float>((chromaticAreaRatio - 0.15) / 0.40), 0.0f, 1.0f);
    const float chromaBlend = t * t * (3.0f - 2.0f * t);

    if (bestNeighborhoodWeight <= 1e-6 || chromaBlend <= 1e-4f) {
        // Scene is mostly white/gray/achromatic: keep neutral tone.
        finalizeColor(baseR, baseG, baseB, avgV, params, result);
        return result;
    }

    int prev = (bestBin + kHueBins - 1) % kHueBins;
    int next = (bestBin + 1) % kHueBins;
    double wSum = bins[bestBin].weight + 0.5 * (bins[prev].weight + bins[next].weight);
    double rSum = bins[bestBin].r + 0.5 * (bins[prev].r + bins[next].r);
    double gSum = bins[bestBin].g + 0.5 * (bins[prev].g + bins[next].g);
    double bSum = bins[bestBin].b + 0.5 * (bins[prev].b + bins[next].b);

    float domR = static_cast<float>(rSum / wSum);
    float domG = static_cast<float>(gSum / wSum);
    float domB = static_cast<float>(bSum / wSum);

    // Blend global neutral average and dominant hue by actual colored screen area.
    float finalR = baseR * (1.0f - chromaBlend) + domR * chromaBlend;
    float finalG = baseG * (1.0f - chromaBlend) + domG * chromaBlend;
    float finalB = baseB * (1.0f - chromaBlend) + domB * chromaBlend;

    finalizeColor(finalR, finalG, finalB, avgV, params, result);
    return result;
}

void ColorSmoother::reset() {
    hasValue_ = false;
    hasSent_ = false;
}

RgbDim ColorSmoother::update(const RgbDim& target, float smoothing, float dtSec) {
    const float clampedSmooth = std::clamp(smoothing, 0.0f, 0.95f);
    const float clampedDt = std::clamp(dtSec, 0.001f, 1.0f);

    if (!hasValue_) {
        r_ = static_cast<float>(target.r);
        g_ = static_cast<float>(target.g);
        b_ = static_cast<float>(target.b);
        dimming_ = static_cast<float>(target.dimming);
        isBlack_ = target.isBlack;
        isNeutral_ = target.isNeutral;
        hasValue_ = true;
    } else {
        // Frame-rate-independent EMA factor referenced at 12 Hz.
        float alpha = (clampedSmooth <= 1e-4f)
                          ? 1.0f
                          : (1.0f - std::pow(clampedSmooth, clampedDt * 12.0f));
        alpha = std::clamp(alpha, 0.02f, 1.0f);

        r_ += (static_cast<float>(target.r) - r_) * alpha;
        g_ += (static_cast<float>(target.g) - g_) * alpha;
        b_ += (static_cast<float>(target.b) - b_) * alpha;
        dimming_ += (static_cast<float>(target.dimming) - dimming_) * alpha;
        isBlack_ = target.isBlack;
        isNeutral_ = target.isNeutral;
    }

    RgbDim out;
    out.r = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(r_)), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(g_)), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(b_)), 0, 255));
    out.dimming = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(dimming_)), 10, 100));
    out.isBlack = isBlack_;
    out.isNeutral = isNeutral_;
    return out;
}

bool ColorSmoother::shouldSend(const RgbDim& candidate, int threshold) const {
    if (!hasSent_) {
        return true;
    }
    if (candidate.isBlack != lastSent_.isBlack || candidate.isNeutral != lastSent_.isNeutral) {
        return true;
    }
    int dr = std::abs(static_cast<int>(candidate.r) - static_cast<int>(lastSent_.r));
    int dg = std::abs(static_cast<int>(candidate.g) - static_cast<int>(lastSent_.g));
    int db = std::abs(static_cast<int>(candidate.b) - static_cast<int>(lastSent_.b));
    int dd = std::abs(static_cast<int>(candidate.dimming) - static_cast<int>(lastSent_.dimming));
    return std::max({dr, dg, db, dd}) >= threshold;
}

void ColorSmoother::markSent(const RgbDim& sent) {
    lastSent_ = sent;
    hasSent_ = true;
}

} // namespace ambiwiz
