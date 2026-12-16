#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace ambiwiz {

enum class ColorMode {
    DominantVibrant = 0,
    GlobalAverage = 1
};

/// Persistent user preferences and remembered WiZ bulb identity.
struct AppConfig {
    std::string bulbMac;
    std::string bulbIp;
    std::string bulbModule;

    int frequencyHz = 12;          // 1..20 Hz
    float smoothing = 0.65f;       // 0.00..0.95
    float saturationBoost = 1.25f; // 0.00..2.00
    uint8_t minDimming = 10;       // 10..100
    uint8_t maxDimming = 100;      // 10..100
    float midBrightness = 1.00f;   // 0.25..2.50 (midtone luminance curve factor)
    int monitorIndex = 0;          // 0-based monitor index (fallback)
    std::string monitorId;         // Persistent monitor device interface ID
    std::string monitorName;       // Display device name (e.g. \\.\DISPLAY1)
    ColorMode colorMode = ColorMode::DominantVibrant;

    bool restoreOnStop = true;
    bool turnOffOnBlack = false;
    bool minimizeToTray = true;

    // Bulb calibration (white balance gains & dedicated white LEDs on neutral screens)
    float gainR = 1.0f;               // 0.00..1.00
    float gainG = 1.0f;               // 0.00..1.00
    float gainB = 1.0f;               // 0.00..1.00
    bool useWhiteLedOnNeutral = true;
    int whiteTempK = 4200;            // 2700..6500
};

/// Returns %APPDATA%\AmbiWiZ\config.ini (fallback to ./config.ini if APPDATA unavailable).
std::filesystem::path defaultConfigPath();

/// Loads config from INI file, returning defaults for any missing/invalid keys.
AppConfig loadConfig(const std::filesystem::path& path);

/// Saves config to INI file, creating parent directories if needed.
bool saveConfig(const std::filesystem::path& path, const AppConfig& cfg);

/// Clamps all numeric fields of AppConfig into valid operational bounds.
void clampConfig(AppConfig& cfg);

} // namespace ambiwiz
