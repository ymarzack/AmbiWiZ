#include "sync/SyncEngine.h"

#include "capture/ScreenCapture.h"
#include "wiz/WizClient.h"

#include <algorithm>
#include <chrono>

namespace ambiwiz {

SyncEngine::~SyncEngine() {
    stop();
}

bool SyncEngine::start(const AppConfig& config) {
    if (running_.load()) {
        return true;
    }
    if (config.bulbIp.empty()) {
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(configMutex_);
        config_ = config;
        clampConfig(config_);
        monitorDirty_ = false;
    }
    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_ = SyncStats{};
        stats_.running = true;
        stats_.statusMessage = "Initialisation...";
    }

    savedPilot_ = WizPilotState{};
    stopRequested_.store(false);
    running_.store(true);

    worker_ = std::thread(&SyncEngine::workerLoop, this);
    return true;
}

void SyncEngine::stop() {
    if (!running_.load() && !worker_.joinable()) {
        return;
    }

    stopRequested_.store(true);
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false);

    AppConfig cfgSnapshot;
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        cfgSnapshot = config_;
    }

    if (cfgSnapshot.restoreOnStop && savedPilot_.valid && !cfgSnapshot.bulbIp.empty()) {
        WizClient client;
        client.restorePilot(cfgSnapshot.bulbIp, savedPilot_);
    }

    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.running = false;
        stats_.packetsPerSec = 0;
        stats_.statusMessage = "Arr\u00eat\u00e9";
    }
}

void SyncEngine::updateConfig(const AppConfig& config) {
    std::lock_guard<std::mutex> lock(configMutex_);
    if (config.monitorIndex != config_.monitorIndex ||
        config.monitorId != config_.monitorId ||
        config.monitorName != config_.monitorName) {
        monitorDirty_ = true;
    }
    config_ = config;
    clampConfig(config_);
    configDirty_ = true;
}

SyncStats SyncEngine::getStats() const {
    std::lock_guard<std::mutex> lock(statsMutex_);
    return stats_;
}

void SyncEngine::workerLoop() {
    WizClient wiz;
    ScreenCapture capture;
    ColorSmoother smoother;

    AppConfig initialCfg;
    {
        std::lock_guard<std::mutex> lock(configMutex_);
        initialCfg = config_;
    }

    if (initialCfg.restoreOnStop) {
        if (auto pilot = wiz.getPilot(initialCfg.bulbIp, 350)) {
            savedPilot_ = *pilot;
        }
    }

    if (!capture.initialize(initialCfg.monitorIndex, initialCfg.monitorId, initialCfg.monitorName)) {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.running = false;
        stats_.statusMessage = "Erreur capture \u00e9cran";
        running_.store(false);
        return;
    }

    {
        std::lock_guard<std::mutex> lock(statsMutex_);
        stats_.backendName = capture.backendName();
        stats_.statusMessage = "Synchronisation active";
    }

    RgbDim lastTarget{};
    lastTarget.dimming = initialCfg.minDimming;
    bool hasTarget = false;
    bool hasCapturedFrame = false;
    bool bulbCurrentlyOff = false;
    bool bulbInBlackStandby = false;
    uint8_t lastStandbyDimming = 0;
    bool bulbInWhiteMode = false;
    int lastWhiteTempK = 0;
    uint8_t lastWhiteDimming = 0;

    auto lastTick = std::chrono::steady_clock::now();
    auto ppsWindowStart = lastTick;
    int ppsCounter = 0;
    int displayedPps = 0;

    while (!stopRequested_.load()) {
        AppConfig cfg;
        bool needReinitMonitor = false;
        bool needReanalyze = false;
        {
            std::lock_guard<std::mutex> lock(configMutex_);
            cfg = config_;
            needReinitMonitor = monitorDirty_;
            monitorDirty_ = false;
            needReanalyze = configDirty_;
            configDirty_ = false;
        }

        if (needReinitMonitor) {
            capture.initialize(cfg.monitorIndex, cfg.monitorId, cfg.monitorName);
            smoother.reset();
            hasTarget = false;
            hasCapturedFrame = false;
            std::lock_guard<std::mutex> lock(statsMutex_);
            stats_.backendName = capture.backendName();
        }

        const auto tickStart = std::chrono::steady_clock::now();
        const float dtSec = std::chrono::duration<float>(tickStart - lastTick).count();
        lastTick = tickStart;

        const int periodMs = std::max(50, 1000 / std::clamp(cfg.frequencyHz, 1, 20));
        const int acquireTimeoutMs = std::clamp(periodMs / 3, 4, 16);

        CaptureStatus capStatus = capture.captureFrame(acquireTimeoutMs);
        if (capStatus == CaptureStatus::Ok) {
            hasCapturedFrame = true;
        }
        if (capStatus == CaptureStatus::Ok || (needReanalyze && hasCapturedFrame)) {
            AnalyzeParams params;
            params.mode = cfg.colorMode;
            params.saturationBoost = cfg.saturationBoost;
            params.minDimming = cfg.minDimming;
            params.maxDimming = cfg.maxDimming;
            params.midBrightness = cfg.midBrightness;
            params.gainR = cfg.gainR;
            params.gainG = cfg.gainG;
            params.gainB = cfg.gainB;

            lastTarget = ColorAnalyzer::analyzeBgra(
                capture.data(), capture.width(), capture.height(), capture.strideBytes(), params);
            hasTarget = true;
        }

        if (hasTarget) {
            RgbDim smoothed = smoother.update(lastTarget, cfg.smoothing, dtSec > 0.0f ? dtSec : (periodMs / 1000.0f));

            if (smoothed.isBlack) {
                if (cfg.turnOffOnBlack) {
                    if (!bulbCurrentlyOff) {
                        if (wiz.setState(cfg.bulbIp, false)) {
                            bulbCurrentlyOff = true;
                            bulbInBlackStandby = false;
                            bulbInWhiteMode = false;
                            smoother.markSent(smoothed);
                            ++ppsCounter;
                        }
                    }
                } else {
                    // Use WiZ's dedicated white channel (3000K) at minDimming to avoid low-RGB purple cast.
                    if (!bulbInBlackStandby || bulbCurrentlyOff || bulbInWhiteMode || lastStandbyDimming != cfg.minDimming) {
                        if (wiz.setPilotTemp(cfg.bulbIp, 3000, cfg.minDimming)) {
                            bulbInBlackStandby = true;
                            bulbCurrentlyOff = false;
                            bulbInWhiteMode = false;
                            lastStandbyDimming = cfg.minDimming;
                            smoother.markSent(smoothed);
                            ++ppsCounter;
                        }
                    }
                }
            } else if (cfg.useWhiteLedOnNeutral && smoothed.isNeutral) {
                if (!bulbInWhiteMode || bulbCurrentlyOff || bulbInBlackStandby ||
                    lastWhiteTempK != cfg.whiteTempK ||
                    std::abs(static_cast<int>(smoothed.dimming) - static_cast<int>(lastWhiteDimming)) >= 3) {
                    if (wiz.setPilotTemp(cfg.bulbIp, cfg.whiteTempK, smoothed.dimming)) {
                        bulbInWhiteMode = true;
                        bulbCurrentlyOff = false;
                        bulbInBlackStandby = false;
                        lastWhiteTempK = cfg.whiteTempK;
                        lastWhiteDimming = smoothed.dimming;
                        smoother.markSent(smoothed);
                        ++ppsCounter;
                    }
                }
            } else {
                if (bulbCurrentlyOff || bulbInBlackStandby || bulbInWhiteMode || smoother.shouldSend(smoothed, 3)) {
                    if (wiz.setPilotRgb(cfg.bulbIp, smoothed.r, smoothed.g, smoothed.b, smoothed.dimming)) {
                        bulbCurrentlyOff = false;
                        bulbInBlackStandby = false;
                        bulbInWhiteMode = false;
                        smoother.markSent(smoothed);
                        ++ppsCounter;
                    }
                }
            }

            if (tickStart - ppsWindowStart >= std::chrono::seconds(1)) {
                displayedPps = ppsCounter;
                ppsCounter = 0;
                ppsWindowStart = tickStart;
            }

            {
                std::lock_guard<std::mutex> lock(statsMutex_);
                stats_.currentColor = smoothed;
                stats_.packetsPerSec = displayedPps;
                stats_.backendName = capture.backendName();
                if (smoothed.isBlack) {
                    stats_.statusMessage = cfg.turnOffOnBlack
                                               ? "\u00c9cran noir (ampoule \u00e9teinte)"
                                               : "\u00c9cran noir (veille blanc 3000K)";
                } else if (cfg.useWhiteLedOnNeutral && smoothed.isNeutral) {
                    stats_.statusMessage = "\u00c9cran clair (LEDs blanches)";
                } else {
                    stats_.statusMessage = "Synchronisation active";
                }
            }
        }

        const auto elapsed = std::chrono::steady_clock::now() - tickStart;
        const auto sleepDur = std::chrono::milliseconds(periodMs) - elapsed;
        if (sleepDur > std::chrono::milliseconds(1)) {
            std::this_thread::sleep_for(sleepDur);
        }
    }
}

} // namespace ambiwiz
