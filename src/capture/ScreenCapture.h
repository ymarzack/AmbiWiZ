#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

namespace ambiwiz {

struct MonitorInfo {
    int index = 0;
    std::wstring deviceName;
    std::wstring deviceId;
    std::wstring label;
    int width = 0;
    int height = 0;
    bool primary = false;
    RECT rect{};
};

enum class CaptureStatus {
    Ok,
    Unchanged,
    Error
};

/// Enumerates active Windows display monitors (primary first or system order with clean labels).
std::vector<MonitorInfo> enumerateMonitors();

/// Resolves the best matching monitor index by persistent deviceId, display name, or fallback index.
int resolveMonitorIndex(const std::vector<MonitorInfo>& monitors,
                        int fallbackIndex,
                        const std::string& monitorIdUtf8,
                        const std::string& monitorNameUtf8);

/// High-speed screen capturer outputting a 64x36 BGRA frame via DXGI Desktop Duplication (or GDI fallback).
class ScreenCapture {
public:
    static constexpr int kSampleWidth = 64;
    static constexpr int kSampleHeight = 36;
    static constexpr int kSampleStride = kSampleWidth * 4;

    ScreenCapture();
    ~ScreenCapture();

    ScreenCapture(const ScreenCapture&) = delete;
    ScreenCapture& operator=(const ScreenCapture&) = delete;

    bool initialize(int monitorIndex,
                    const std::string& monitorId = {},
                    const std::string& monitorName = {});
    void shutdown();

    CaptureStatus captureFrame(int timeoutMs = 16);

    const uint8_t* data() const { return buffer_.data(); }
    int width() const { return kSampleWidth; }
    int height() const { return kSampleHeight; }
    int strideBytes() const { return kSampleStride; }
    const char* backendName() const { return useDxgi_ ? "DXGI" : "GDI"; }

private:
    struct DxgiImpl;

    bool initDxgi(const MonitorInfo& mon);
    void shutdownDxgi();
    CaptureStatus captureDxgi(int timeoutMs);

    bool initGdi(const MonitorInfo& mon);
    void shutdownGdi();
    CaptureStatus captureGdi();

    MonitorInfo monitor_{};
    bool initialized_ = false;
    bool useDxgi_ = false;
    std::vector<uint8_t> buffer_;

    DxgiImpl* dxgi_ = nullptr;

    // GDI fallback state
    HDC screenDc_ = nullptr;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    uint8_t* dibBits_ = nullptr;
};

} // namespace ambiwiz
