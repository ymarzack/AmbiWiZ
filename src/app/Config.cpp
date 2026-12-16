#include "app/Config.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <sstream>

namespace ambiwiz {

namespace {

std::string trim(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
        --end;
    }
    return s.substr(start, end - start);
}

bool parseBool(const std::string& v, bool fallback) {
    if (v == "1" || v == "true" || v == "TRUE" || v == "yes") {
        return true;
    }
    if (v == "0" || v == "false" || v == "FALSE" || v == "no") {
        return false;
    }
    return fallback;
}

int parseInt(const std::string& v, int fallback) {
    if (v.empty()) {
        return fallback;
    }
    char* endPtr = nullptr;
    long parsed = std::strtol(v.c_str(), &endPtr, 10);
    if (endPtr == v.c_str() || *endPtr != '\0') {
        return fallback;
    }
    return static_cast<int>(parsed);
}

float parseFloat(const std::string& v, float fallback) {
    if (v.empty()) {
        return fallback;
    }
    char* endPtr = nullptr;
    float parsed = std::strtof(v.c_str(), &endPtr);
    if (endPtr == v.c_str() || *endPtr != '\0') {
        return fallback;
    }
    return parsed;
}

} // namespace

std::filesystem::path defaultConfigPath() {
    const char* appData = std::getenv("APPDATA");
    if (appData && *appData != '\0') {
        return std::filesystem::path(appData) / "AmbiWiZ" / "config.ini";
    }
    return std::filesystem::path("config.ini");
}

void clampConfig(AppConfig& cfg) {
    cfg.frequencyHz = std::clamp(cfg.frequencyHz, 1, 20);
    cfg.smoothing = std::clamp(cfg.smoothing, 0.0f, 0.95f);
    cfg.saturationBoost = std::clamp(cfg.saturationBoost, 0.0f, 2.0f);
    cfg.minDimming = static_cast<uint8_t>(std::clamp(static_cast<int>(cfg.minDimming), 10, 100));
    cfg.maxDimming = static_cast<uint8_t>(std::clamp(static_cast<int>(cfg.maxDimming), 10, 100));
    if (cfg.minDimming > cfg.maxDimming) {
        cfg.maxDimming = cfg.minDimming;
    }
    cfg.midBrightness = std::clamp(cfg.midBrightness, 0.25f, 2.50f);
    cfg.monitorIndex = std::max(0, cfg.monitorIndex);
    if (cfg.colorMode != ColorMode::DominantVibrant && cfg.colorMode != ColorMode::GlobalAverage) {
        cfg.colorMode = ColorMode::DominantVibrant;
    }
    cfg.gainR = std::clamp(cfg.gainR, 0.00f, 1.00f);
    cfg.gainG = std::clamp(cfg.gainG, 0.00f, 1.00f);
    cfg.gainB = std::clamp(cfg.gainB, 0.00f, 1.00f);
    cfg.whiteTempK = std::clamp(cfg.whiteTempK, 2700, 6500);
}

AppConfig loadConfig(const std::filesystem::path& path) {
    AppConfig cfg;
    std::ifstream in(path);
    if (!in.is_open()) {
        return cfg;
    }

    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[') {
            continue;
        }
        size_t eq = line.find('=');
        if (eq == std::string::npos) {
            continue;
        }
        std::string key = trim(line.substr(0, eq));
        std::string val = trim(line.substr(eq + 1));

        if (key == "bulbMac") {
            cfg.bulbMac = val;
        } else if (key == "bulbIp") {
            cfg.bulbIp = val;
        } else if (key == "bulbModule") {
            cfg.bulbModule = val;
        } else if (key == "frequencyHz") {
            cfg.frequencyHz = parseInt(val, cfg.frequencyHz);
        } else if (key == "smoothing") {
            cfg.smoothing = parseFloat(val, cfg.smoothing);
        } else if (key == "saturationBoost") {
            cfg.saturationBoost = parseFloat(val, cfg.saturationBoost);
        } else if (key == "minDimming") {
            cfg.minDimming = static_cast<uint8_t>(std::clamp(parseInt(val, cfg.minDimming), 10, 100));
        } else if (key == "maxDimming") {
            cfg.maxDimming = static_cast<uint8_t>(std::clamp(parseInt(val, cfg.maxDimming), 10, 100));
        } else if (key == "midBrightness") {
            cfg.midBrightness = parseFloat(val, cfg.midBrightness);
        } else if (key == "monitorIndex") {
            cfg.monitorIndex = parseInt(val, cfg.monitorIndex);
        } else if (key == "monitorId") {
            cfg.monitorId = val;
        } else if (key == "monitorName") {
            cfg.monitorName = val;
        } else if (key == "colorMode") {
            int m = parseInt(val, static_cast<int>(cfg.colorMode));
            cfg.colorMode = (m == 1) ? ColorMode::GlobalAverage : ColorMode::DominantVibrant;
        } else if (key == "restoreOnStop") {
            cfg.restoreOnStop = parseBool(val, cfg.restoreOnStop);
        } else if (key == "turnOffOnBlack") {
            cfg.turnOffOnBlack = parseBool(val, cfg.turnOffOnBlack);
        } else if (key == "minimizeToTray") {
            cfg.minimizeToTray = parseBool(val, cfg.minimizeToTray);
        } else if (key == "gainR") {
            cfg.gainR = parseFloat(val, cfg.gainR);
        } else if (key == "gainG") {
            cfg.gainG = parseFloat(val, cfg.gainG);
        } else if (key == "gainB") {
            cfg.gainB = parseFloat(val, cfg.gainB);
        } else if (key == "useWhiteLedOnNeutral") {
            cfg.useWhiteLedOnNeutral = parseBool(val, cfg.useWhiteLedOnNeutral);
        } else if (key == "whiteTempK") {
            cfg.whiteTempK = parseInt(val, cfg.whiteTempK);
        }
    }

    clampConfig(cfg);
    return cfg;
}

bool saveConfig(const std::filesystem::path& path, const AppConfig& inputCfg) {
    AppConfig cfg = inputCfg;
    clampConfig(cfg);

    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    std::ofstream out(path, std::ios::trunc);
    if (!out.is_open()) {
        return false;
    }

    out << "[AmbiWiZ]\n";
    out << "bulbMac=" << cfg.bulbMac << "\n";
    out << "bulbIp=" << cfg.bulbIp << "\n";
    out << "bulbModule=" << cfg.bulbModule << "\n";
    out << "frequencyHz=" << cfg.frequencyHz << "\n";
    out << std::fixed << std::setprecision(2);
    out << "smoothing=" << cfg.smoothing << "\n";
    out << "saturationBoost=" << cfg.saturationBoost << "\n";
    out << "minDimming=" << static_cast<int>(cfg.minDimming) << "\n";
    out << "maxDimming=" << static_cast<int>(cfg.maxDimming) << "\n";
    out << "midBrightness=" << cfg.midBrightness << "\n";
    out << "monitorIndex=" << cfg.monitorIndex << "\n";
    out << "monitorId=" << cfg.monitorId << "\n";
    out << "monitorName=" << cfg.monitorName << "\n";
    out << "colorMode=" << static_cast<int>(cfg.colorMode) << "\n";
    out << "restoreOnStop=" << (cfg.restoreOnStop ? 1 : 0) << "\n";
    out << "turnOffOnBlack=" << (cfg.turnOffOnBlack ? 1 : 0) << "\n";
    out << "minimizeToTray=" << (cfg.minimizeToTray ? 1 : 0) << "\n";
    out << "gainR=" << cfg.gainR << "\n";
    out << "gainG=" << cfg.gainG << "\n";
    out << "gainB=" << cfg.gainB << "\n";
    out << "useWhiteLedOnNeutral=" << (cfg.useWhiteLedOnNeutral ? 1 : 0) << "\n";
    out << "whiteTempK=" << cfg.whiteTempK << "\n";
    return out.good();
}

} // namespace ambiwiz
