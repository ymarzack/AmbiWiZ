#pragma once

#include "wiz/WizDevice.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace ambiwiz {

/// RAII guard for Winsock initialization on Windows.
class WinsockGuard {
public:
    WinsockGuard();
    ~WinsockGuard();

    WinsockGuard(const WinsockGuard&) = delete;
    WinsockGuard& operator=(const WinsockGuard&) = delete;

    bool initialized() const { return initialized_; }

private:
    bool initialized_ = false;
};

/// Local LAN UDP client for WiZ smart bulbs (port 38899).
class WizClient {
public:
    static constexpr uint16_t kDefaultPort = 38899;

    WizClient();
    ~WizClient();

    WizClient(const WizClient&) = delete;
    WizClient& operator=(const WizClient&) = delete;

    /// Discovers WiZ bulbs across all active IPv4 subnet broadcasts and 255.255.255.255.
    std::vector<WizDevice> discover(int timeoutMs = 1200);

    /// Pings a specific bulb IP via getSystemConfig.
    std::optional<WizDevice> ping(const std::string& ip, int timeoutMs = 300);

    /// Fast-path ping on lastIp, falling back to subnet discovery matched by savedMac.
    std::optional<WizDevice> resolveSavedDevice(const std::string& savedMac,
                                                const std::string& lastIp);

    /// Queries the current pilot state of a bulb.
    std::optional<WizPilotState> getPilot(const std::string& ip, int timeoutMs = 400);

    /// Sends an RGB + dimming setPilot command using a persistent UDP socket.
    bool setPilotRgb(const std::string& ip, uint8_t r, uint8_t g, uint8_t b, uint8_t dimming);

    /// Sends a white color temperature (Kelvin) + dimming setPilot command.
    bool setPilotTemp(const std::string& ip, int tempKelvin, uint8_t dimming);

    /// Sends a setState power toggle command.
    bool setState(const std::string& ip, bool on);

    /// Restores a previously captured WizPilotState.
    bool restorePilot(const std::string& ip, const WizPilotState& state);

    // Pure formatting and parsing helpers (unit-tested).
    static std::string formatSetPilotRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t dimming);
    static std::string formatSetPilotTemp(int tempKelvin, uint8_t dimming);
    static std::string formatSetState(bool on);
    static std::string formatRegistration(const std::string& phoneIp);
    static std::string formatRestorePilot(const WizPilotState& state);
    static bool parseSystemConfig(const std::string& json, const std::string& ip, WizDevice& out);
    static bool parseGetPilot(const std::string& json, WizPilotState& out);

private:
    bool ensureSendSocket();
    void closeSendSocket();
    bool sendUdpPayload(const std::string& ip, const std::string& payload);
    std::optional<std::string> sendAndReceiveSingle(const std::string& ip,
                                                    const std::string& payload,
                                                    int timeoutMs);

    uintptr_t sendSock_;
};

} // namespace ambiwiz
