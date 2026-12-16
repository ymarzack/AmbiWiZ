#pragma once

#include <string>

namespace ambiwiz {

/// Represents a discovered or configured WiZ smart bulb on the local network.
struct WizDevice {
    std::string ip;
    std::string mac;
    std::string moduleName;
    std::string fwVersion;
    bool online = false;
};

/// Captures the pilot state of a WiZ bulb for saving and restoring.
struct WizPilotState {
    bool valid = false;
    bool state = false;
    int r = -1;
    int g = -1;
    int b = -1;
    int dimming = -1;
    int temp = -1;
    int sceneId = -1;
};

} // namespace ambiwiz
