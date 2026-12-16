#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iphlpapi.h>

#include "wiz/WizClient.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_set>

namespace ambiwiz {

namespace {

constexpr const char* kGetSystemConfigPayload = R"({"method":"getSystemConfig","params":{}})";
constexpr const char* kGetPilotPayload = R"({"method":"getPilot","params":{}})";

SOCKET toSocket(uintptr_t s) {
    return static_cast<SOCKET>(s);
}

uintptr_t fromSocket(SOCKET s) {
    return static_cast<uintptr_t>(s);
}

std::string toLowerAscii(std::string s) {
    for (char& ch : s) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return s;
}

std::optional<std::string> extractJsonString(const std::string& json, const std::string& key) {
    const std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    while (pos != std::string::npos) {
        size_t colon = json.find(':', pos + pattern.size());
        if (colon == std::string::npos) {
            return std::nullopt;
        }
        size_t i = colon + 1;
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) {
            ++i;
        }
        if (i < json.size() && json[i] == '"') {
            ++i;
            std::string value;
            while (i < json.size()) {
                if (json[i] == '\\' && i + 1 < json.size()) {
                    value.push_back(json[i + 1]);
                    i += 2;
                    continue;
                }
                if (json[i] == '"') {
                    return value;
                }
                value.push_back(json[i]);
                ++i;
            }
            return std::nullopt;
        }
        pos = json.find(pattern, pos + pattern.size());
    }
    return std::nullopt;
}

std::optional<int> extractJsonInt(const std::string& json, const std::string& key) {
    const std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    while (pos != std::string::npos) {
        size_t colon = json.find(':', pos + pattern.size());
        if (colon == std::string::npos) {
            return std::nullopt;
        }
        size_t i = colon + 1;
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) {
            ++i;
        }
        if (i < json.size() && (json[i] == '-' || std::isdigit(static_cast<unsigned char>(json[i])))) {
            char* endPtr = nullptr;
            long val = std::strtol(json.c_str() + i, &endPtr, 10);
            if (endPtr != json.c_str() + i) {
                return static_cast<int>(val);
            }
        }
        pos = json.find(pattern, pos + pattern.size());
    }
    return std::nullopt;
}

std::optional<bool> extractJsonBool(const std::string& json, const std::string& key) {
    const std::string pattern = "\"" + key + "\"";
    size_t pos = json.find(pattern);
    while (pos != std::string::npos) {
        size_t colon = json.find(':', pos + pattern.size());
        if (colon == std::string::npos) {
            return std::nullopt;
        }
        size_t i = colon + 1;
        while (i < json.size() && std::isspace(static_cast<unsigned char>(json[i]))) {
            ++i;
        }
        if (json.compare(i, 4, "true") == 0) {
            return true;
        }
        if (json.compare(i, 5, "false") == 0) {
            return false;
        }
        pos = json.find(pattern, pos + pattern.size());
    }
    return std::nullopt;
}

struct ActiveSubnet {
    uint32_t ipHost = 0;
    uint32_t bcastHost = 0;
    uint8_t prefixLen = 24;
    std::string ipStr;
};

/// Enumerates active non-loopback, non-APIPA IPv4 subnets on the host.
std::vector<ActiveSubnet> collectActiveIpv4Subnets() {
    std::vector<ActiveSubnet> subnets;
    std::unordered_set<uint32_t> seenIps;

    ULONG bufLen = 16384;
    std::vector<uint8_t> buffer(bufLen);
    ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG ret = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                     reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()),
                                     &bufLen);
    if (ret == ERROR_BUFFER_OVERFLOW) {
        buffer.resize(bufLen);
        ret = GetAdaptersAddresses(AF_INET, flags, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data()),
                                   &bufLen);
    }

    if (ret == NO_ERROR) {
        auto* adapter = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buffer.data());
        for (; adapter != nullptr; adapter = adapter->Next) {
            if (adapter->OperStatus != IfOperStatusUp) {
                continue;
            }
            if (adapter->IfType == IF_TYPE_SOFTWARE_LOOPBACK) {
                continue;
            }
            for (auto* ua = adapter->FirstUnicastAddress; ua != nullptr; ua = ua->Next) {
                if (!ua->Address.lpSockaddr || ua->Address.lpSockaddr->sa_family != AF_INET) {
                    continue;
                }
                auto* sin = reinterpret_cast<sockaddr_in*>(ua->Address.lpSockaddr);
                uint32_t ipHost = ntohl(sin->sin_addr.s_addr);
                // Skip loopback (127.0.0.0/8) and APIPA link-local (169.254.0.0/16).
                if ((ipHost & 0xFF000000u) == 0x7F000000u ||
                    (ipHost & 0xFFFF0000u) == 0xA9FE0000u) {
                    continue;
                }
                if (!seenIps.insert(ipHost).second) {
                    continue;
                }

                uint8_t prefixLen = ua->OnLinkPrefixLength;
                if (prefixLen > 32) {
                    prefixLen = 24;
                }
                uint32_t maskHost = (prefixLen == 0) ? 0u : (~0u << (32 - prefixLen));
                uint32_t bcastHost = ipHost | (~maskHost);

                char ipBuf[INET_ADDRSTRLEN] = {};
                inet_ntop(AF_INET, &sin->sin_addr, ipBuf, sizeof(ipBuf));

                ActiveSubnet sub;
                sub.ipHost = ipHost;
                sub.bcastHost = bcastHost;
                sub.prefixLen = prefixLen;
                sub.ipStr = ipBuf;
                subnets.push_back(std::move(sub));
            }
        }
    }

    return subnets;
}

} // namespace

WinsockGuard::WinsockGuard() {
    WSADATA wsaData{};
    if (WSAStartup(MAKEWORD(2, 2), &wsaData) == 0) {
        initialized_ = true;
    }
}

WinsockGuard::~WinsockGuard() {
    if (initialized_) {
        WSACleanup();
        initialized_ = false;
    }
}

WizClient::WizClient() : sendSock_(fromSocket(INVALID_SOCKET)) {}

WizClient::~WizClient() {
    closeSendSocket();
}

bool WizClient::ensureSendSocket() {
    if (toSocket(sendSock_) != INVALID_SOCKET) {
        return true;
    }
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        return false;
    }
    sendSock_ = fromSocket(s);
    return true;
}

void WizClient::closeSendSocket() {
    SOCKET s = toSocket(sendSock_);
    if (s != INVALID_SOCKET) {
        closesocket(s);
        sendSock_ = fromSocket(INVALID_SOCKET);
    }
}

bool WizClient::sendUdpPayload(const std::string& ip, const std::string& payload) {
    if (ip.empty() || !ensureSendSocket()) {
        return false;
    }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(kDefaultPort);
    if (inet_pton(AF_INET, ip.c_str(), &dest.sin_addr) != 1) {
        return false;
    }

    int sent = sendto(toSocket(sendSock_),
                      payload.data(),
                      static_cast<int>(payload.size()),
                      0,
                      reinterpret_cast<const sockaddr*>(&dest),
                      sizeof(dest));
    return sent == static_cast<int>(payload.size());
}

std::optional<std::string> WizClient::sendAndReceiveSingle(const std::string& ip,
                                                           const std::string& payload,
                                                           int timeoutMs) {
    if (ip.empty()) {
        return std::nullopt;
    }

    sockaddr_in dest{};
    dest.sin_family = AF_INET;
    dest.sin_port = htons(kDefaultPort);
    if (inet_pton(AF_INET, ip.c_str(), &dest.sin_addr) != 1) {
        return std::nullopt;
    }

    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        return std::nullopt;
    }

    int sent = sendto(s,
                      payload.data(),
                      static_cast<int>(payload.size()),
                      0,
                      reinterpret_cast<const sockaddr*>(&dest),
                      sizeof(dest));
    if (sent != static_cast<int>(payload.size())) {
        closesocket(s);
        return std::nullopt;
    }

    fd_set readSet{};
    FD_ZERO(&readSet);
    FD_SET(s, &readSet);

    timeval tv{};
    tv.tv_sec = timeoutMs / 1000;
    tv.tv_usec = (timeoutMs % 1000) * 1000;

    std::optional<std::string> result;
    if (select(0, &readSet, nullptr, nullptr, &tv) > 0 && FD_ISSET(s, &readSet)) {
        char buf[2048];
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int recvLen = recvfrom(s, buf, sizeof(buf) - 1, 0,
                               reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (recvLen > 0) {
            buf[recvLen] = '\0';
            result = std::string(buf, static_cast<size_t>(recvLen));
        }
    }

    closesocket(s);
    return result;
}

std::vector<WizDevice> WizClient::discover(int timeoutMs) {
    std::vector<WizDevice> devices;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) {
        return devices;
    }

    BOOL bcast = TRUE;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&bcast), sizeof(bcast));

    sockaddr_in bindAddr{};
    bindAddr.sin_family = AF_INET;
    bindAddr.sin_addr.s_addr = INADDR_ANY;
    bindAddr.sin_port = 0;
    if (bind(s, reinterpret_cast<const sockaddr*>(&bindAddr), sizeof(bindAddr)) == SOCKET_ERROR) {
        closesocket(s);
        return devices;
    }

    const auto subnets = collectActiveIpv4Subnets();
    const std::string cfgPayload = kGetSystemConfigPayload;

    auto sendToNetAddr = [&](uint32_t netAddr, const std::string& payload) {
        sockaddr_in dest{};
        dest.sin_family = AF_INET;
        dest.sin_port = htons(kDefaultPort);
        dest.sin_addr.s_addr = netAddr;
        sendto(s, payload.data(), static_cast<int>(payload.size()), 0,
               reinterpret_cast<const sockaddr*>(&dest), sizeof(dest));
    };

    auto sendBroadcastBurst = [&]() {
        std::unordered_set<uint32_t> sentBcast;
        for (const auto& sub : subnets) {
            uint32_t bcastNet = htonl(sub.bcastHost);
            if (sentBcast.insert(bcastNet).second) {
                const std::string regPayload = formatRegistration(sub.ipStr);
                sendToNetAddr(bcastNet, regPayload);
                sendToNetAddr(bcastNet, cfgPayload);
            }
        }
        if (sentBcast.insert(INADDR_BROADCAST).second) {
            const std::string regFallback = formatRegistration(
                subnets.empty() ? "255.255.255.255" : subnets.front().ipStr);
            sendToNetAddr(INADDR_BROADCAST, regFallback);
            sendToNetAddr(INADDR_BROADCAST, cfgPayload);
        }
    };

    std::unordered_set<std::string> seenMacs;
    auto collectReplies = [&](int waitMs) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(waitMs);
        while (true) {
            auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                break;
            }
            auto remainingMs = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();

            fd_set readSet{};
            FD_ZERO(&readSet);
            FD_SET(s, &readSet);

            timeval tv{};
            tv.tv_sec = static_cast<long>(remainingMs / 1000);
            tv.tv_usec = static_cast<long>((remainingMs % 1000) * 1000);

            int sel = select(0, &readSet, nullptr, nullptr, &tv);
            if (sel <= 0 || !FD_ISSET(s, &readSet)) {
                break;
            }

            char buf[2048];
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int recvLen = recvfrom(s, buf, sizeof(buf) - 1, 0,
                                   reinterpret_cast<sockaddr*>(&from), &fromLen);
            if (recvLen <= 0) {
                continue;
            }
            buf[recvLen] = '\0';

            char ipStr[INET_ADDRSTRLEN] = {};
            if (!inet_ntop(AF_INET, &from.sin_addr, ipStr, sizeof(ipStr))) {
                continue;
            }

            WizDevice dev;
            if (parseSystemConfig(std::string(buf, static_cast<size_t>(recvLen)), ipStr, dev)) {
                std::string key = dev.mac.empty() ? dev.ip : toLowerAscii(dev.mac);
                if (seenMacs.insert(key).second) {
                    devices.push_back(std::move(dev));
                }
            }
        }
    };

    // Phase 1: Broadcast (registration + getSystemConfig) in two bursts to wake Wi-Fi power-save.
    const int phase1Total = std::clamp(timeoutMs, 400, 900);
    sendBroadcastBurst();
    collectReplies(std::min(250, phase1Total));
    if (devices.empty() && phase1Total > 250) {
        sendBroadcastBurst();
        collectReplies(phase1Total - 250);
    }

    // Phase 2: Automatic /24 unicast sweep fallback (bypasses router broadcast isolation
    // and Windows Public-network broadcast reply filtering).
    if (devices.empty()) {
        std::unordered_set<uint32_t> sweptPrefixes;
        for (const auto& sub : subnets) {
            uint32_t net24 = sub.ipHost & 0xFFFFFF00u;
            if (!sweptPrefixes.insert(net24).second) {
                continue;
            }
            for (uint32_t host = 1; host <= 254; ++host) {
                uint32_t targetHost = net24 | host;
                if (targetHost == sub.ipHost) {
                    continue;
                }
                sendToNetAddr(htonl(targetHost), cfgPayload);
            }
        }
        collectReplies(700);
    }

    closesocket(s);

    // Enrich devices that only returned a registration reply with full moduleName/fwVersion.
    for (auto& dev : devices) {
        if (dev.moduleName.empty()) {
            if (auto full = ping(dev.ip, 250)) {
                dev.moduleName = full->moduleName;
                dev.fwVersion = full->fwVersion;
            }
            if (dev.moduleName.empty()) {
                dev.moduleName = "WiZ Light";
            }
        }
    }

    return devices;
}

std::optional<WizDevice> WizClient::ping(const std::string& ip, int timeoutMs) {
    auto resp = sendAndReceiveSingle(ip, kGetSystemConfigPayload, timeoutMs);
    if (!resp) {
        return std::nullopt;
    }
    WizDevice dev;
    if (!parseSystemConfig(*resp, ip, dev)) {
        return std::nullopt;
    }
    return dev;
}

std::optional<WizDevice> WizClient::resolveSavedDevice(const std::string& savedMac,
                                                         const std::string& lastIp) {
    const std::string targetMac = toLowerAscii(savedMac);
    if (!lastIp.empty()) {
        if (auto dev = ping(lastIp, 250)) {
            if (targetMac.empty() || toLowerAscii(dev->mac) == targetMac) {
                return dev;
            }
        }
    }

    if (targetMac.empty()) {
        return std::nullopt;
    }

    const auto discovered = discover(1200);
    for (const auto& dev : discovered) {
        if (toLowerAscii(dev.mac) == targetMac) {
            return dev;
        }
    }
    return std::nullopt;
}

std::optional<WizPilotState> WizClient::getPilot(const std::string& ip, int timeoutMs) {
    auto resp = sendAndReceiveSingle(ip, kGetPilotPayload, timeoutMs);
    if (!resp) {
        return std::nullopt;
    }
    WizPilotState state;
    if (!parseGetPilot(*resp, state)) {
        return std::nullopt;
    }
    return state;
}

bool WizClient::setPilotRgb(const std::string& ip, uint8_t r, uint8_t g, uint8_t b, uint8_t dimming) {
    return sendUdpPayload(ip, formatSetPilotRgb(r, g, b, dimming));
}

bool WizClient::setPilotTemp(const std::string& ip, int tempKelvin, uint8_t dimming) {
    return sendUdpPayload(ip, formatSetPilotTemp(tempKelvin, dimming));
}

bool WizClient::setState(const std::string& ip, bool on) {
    return sendUdpPayload(ip, formatSetState(on));
}

bool WizClient::restorePilot(const std::string& ip, const WizPilotState& state) {
    if (!state.valid) {
        return false;
    }
    return sendUdpPayload(ip, formatRestorePilot(state));
}

std::string WizClient::formatSetPilotRgb(uint8_t r, uint8_t g, uint8_t b, uint8_t dimming) {
    int dim = std::clamp(static_cast<int>(dimming), 10, 100);
    char buf[160];
    int len = std::snprintf(
        buf, sizeof(buf),
        R"({"method":"setPilot","params":{"state":true,"r":%u,"g":%u,"b":%u,"dimming":%d}})",
        static_cast<unsigned>(r),
        static_cast<unsigned>(g),
        static_cast<unsigned>(b),
        dim);
    return std::string(buf, static_cast<size_t>(std::max(0, len)));
}

std::string WizClient::formatSetPilotTemp(int tempKelvin, uint8_t dimming) {
    int temp = std::clamp(tempKelvin, 2200, 6500);
    int dim = std::clamp(static_cast<int>(dimming), 10, 100);
    char buf[160];
    int len = std::snprintf(
        buf, sizeof(buf),
        R"({"method":"setPilot","params":{"state":true,"temp":%d,"dimming":%d}})",
        temp, dim);
    return std::string(buf, static_cast<size_t>(std::max(0, len)));
}

std::string WizClient::formatSetState(bool on) {
    return on ? R"({"method":"setState","params":{"state":true}})"
              : R"({"method":"setState","params":{"state":false}})";
}

std::string WizClient::formatRegistration(const std::string& phoneIp) {
    char buf[192];
    int len = std::snprintf(
        buf, sizeof(buf),
        R"({"method":"registration","params":{"phoneMac":"aaaaaaaaaaaa","register":false,"phoneIp":"%s","id":"1"}})",
        phoneIp.c_str());
    return std::string(buf, static_cast<size_t>(std::max(0, len)));
}

std::string WizClient::formatRestorePilot(const WizPilotState& s) {
    if (!s.state) {
        return R"({"method":"setPilot","params":{"state":false}})";
    }

    int dim = (s.dimming >= 10 && s.dimming <= 100) ? s.dimming : 100;
    char buf[224];

    if (s.sceneId > 0) {
        int len = std::snprintf(
            buf, sizeof(buf),
            R"({"method":"setPilot","params":{"state":true,"sceneId":%d,"dimming":%d}})",
            s.sceneId, dim);
        return std::string(buf, static_cast<size_t>(std::max(0, len)));
    }

    if (s.r >= 0 && s.g >= 0 && s.b >= 0) {
        int len = std::snprintf(
            buf, sizeof(buf),
            R"({"method":"setPilot","params":{"state":true,"r":%d,"g":%d,"b":%d,"dimming":%d}})",
            std::clamp(s.r, 0, 255),
            std::clamp(s.g, 0, 255),
            std::clamp(s.b, 0, 255),
            dim);
        return std::string(buf, static_cast<size_t>(std::max(0, len)));
    }

    if (s.temp > 0) {
        int len = std::snprintf(
            buf, sizeof(buf),
            R"({"method":"setPilot","params":{"state":true,"temp":%d,"dimming":%d}})",
            s.temp, dim);
        return std::string(buf, static_cast<size_t>(std::max(0, len)));
    }

    int len = std::snprintf(
        buf, sizeof(buf),
        R"({"method":"setPilot","params":{"state":true,"dimming":%d}})",
        dim);
    return std::string(buf, static_cast<size_t>(std::max(0, len)));
}

bool WizClient::parseSystemConfig(const std::string& json, const std::string& ip, WizDevice& out) {
    auto mac = extractJsonString(json, "mac");
    if (!mac || mac->empty()) {
        return false;
    }
    out.ip = ip;
    out.mac = toLowerAscii(*mac);
    out.moduleName = extractJsonString(json, "moduleName").value_or("");
    out.fwVersion = extractJsonString(json, "fwVersion").value_or("");
    out.online = true;
    return true;
}

bool WizClient::parseGetPilot(const std::string& json, WizPilotState& out) {
    auto state = extractJsonBool(json, "state");
    if (!state) {
        return false;
    }
    out = WizPilotState{};
    out.valid = true;
    out.state = *state;
    out.r = extractJsonInt(json, "r").value_or(-1);
    out.g = extractJsonInt(json, "g").value_or(-1);
    out.b = extractJsonInt(json, "b").value_or(-1);
    out.dimming = extractJsonInt(json, "dimming").value_or(-1);
    out.temp = extractJsonInt(json, "temp").value_or(-1);
    out.sceneId = extractJsonInt(json, "sceneId").value_or(-1);
    return true;
}

} // namespace ambiwiz
