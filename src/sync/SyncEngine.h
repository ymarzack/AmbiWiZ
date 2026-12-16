#pragma once

#include "app/Config.h"
#include "color/ColorAnalyzer.h"
#include "wiz/WizDevice.h"

#include <atomic>
#include <mutex>
#include <string>
#include <thread>

namespace ambiwiz {

struct SyncStats {
    bool running = false;
    RgbDim currentColor{};
    int packetsPerSec = 0;
    std::string backendName = "-";
    std::string statusMessage;
};

/// Runs the real-time capture -> color analysis -> smoothing -> WiZ UDP loop on a worker thread.
class SyncEngine {
public:
    SyncEngine() = default;
    ~SyncEngine();

    SyncEngine(const SyncEngine&) = delete;
    SyncEngine& operator=(const SyncEngine&) = delete;

    bool start(const AppConfig& config);
    void stop();

    void updateConfig(const AppConfig& config);

    bool isRunning() const { return running_.load(); }
    SyncStats getStats() const;

private:
    void workerLoop();

    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::thread worker_;

    mutable std::mutex configMutex_;
    AppConfig config_{};
    bool monitorDirty_ = false;
    bool configDirty_ = false;

    mutable std::mutex statsMutex_;
    SyncStats stats_{};

    WizPilotState savedPilot_{};
};

} // namespace ambiwiz
