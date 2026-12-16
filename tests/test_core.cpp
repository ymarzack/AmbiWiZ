#include "app/Config.h"
#include "color/ColorAnalyzer.h"
#include "wiz/WizClient.h"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

#define CHECK(cond)                                                                         \
    do {                                                                                    \
        if (!(cond)) {                                                                      \
            std::cerr << "Test failed at " << __FILE__ << ":" << __LINE__                   \
                      << " -> " << #cond << "\n";                                           \
            std::exit(1);                                                                   \
        }                                                                                   \
    } while (false)

using namespace ambiwiz;

namespace {

std::vector<uint8_t> makeSolidBgra(int w, int h, uint8_t r, uint8_t g, uint8_t b) {
    std::vector<uint8_t> buf(static_cast<size_t>(w * h * 4));
    for (int i = 0; i < w * h; ++i) {
        buf[i * 4 + 0] = b;
        buf[i * 4 + 1] = g;
        buf[i * 4 + 2] = r;
        buf[i * 4 + 3] = 255;
    }
    return buf;
}

void testColorAnalyzerSolidColors() {
    AnalyzeParams params;
    params.mode = ColorMode::DominantVibrant;
    params.saturationBoost = 1.25f;
    params.minDimming = 10;
    params.maxDimming = 100;

    // Solid Red
    auto redBuf = makeSolidBgra(64, 36, 255, 0, 0);
    auto red = ColorAnalyzer::analyzeBgra(redBuf.data(), 64, 36, 64 * 4, params);
    CHECK(!red.isBlack);
    CHECK(red.r == 255 && red.g == 0 && red.b == 0);
    CHECK(red.dimming == 100);

    // Solid Green
    auto greenBuf = makeSolidBgra(64, 36, 0, 255, 0);
    auto green = ColorAnalyzer::analyzeBgra(greenBuf.data(), 64, 36, 64 * 4, params);
    CHECK(!green.isBlack);
    CHECK(green.r == 0 && green.g == 255 && green.b == 0);
    CHECK(green.dimming == 100);

    // Solid Blue
    auto blueBuf = makeSolidBgra(64, 36, 0, 0, 255);
    auto blue = ColorAnalyzer::analyzeBgra(blueBuf.data(), 64, 36, 64 * 4, params);
    CHECK(!blue.isBlack);
    CHECK(blue.r == 0 && blue.g == 0 && blue.b == 255);
    CHECK(blue.dimming == 100);
}

void testColorAnalyzerLetterboxAndDominantHue() {
    // 60% pure black bars (top/bottom), 40% vivid blue center with small gray text patch.
    const int w = 64, h = 36;
    std::vector<uint8_t> buf(static_cast<size_t>(w * h * 4), 0);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            int idx = (y * w + x) * 4;
            if (y >= 11 && y < 25) {
                // Vivid blue
                buf[idx + 0] = 240;
                buf[idx + 1] = 40;
                buf[idx + 2] = 10;
                buf[idx + 3] = 255;
            } else {
                buf[idx + 3] = 255;
            }
        }
    }

    AnalyzeParams params;
    params.mode = ColorMode::DominantVibrant;
    params.saturationBoost = 1.25f;
    params.minDimming = 10;
    params.maxDimming = 100;

    auto res = ColorAnalyzer::analyzeBgra(buf.data(), w, h, w * 4, params);
    CHECK(!res.isBlack);
    CHECK(res.b == 255);
    CHECK(res.r < 30);
    CHECK(res.dimming >= 40);
}

void testColorAnalyzerAchromaticAndBlack() {
    AnalyzeParams params;
    params.mode = ColorMode::DominantVibrant;
    params.saturationBoost = 1.25f;
    params.minDimming = 10;
    params.maxDimming = 100;

    // Pure white scene -> neutral white (all channels near 255)
    auto whiteBuf = makeSolidBgra(64, 36, 255, 255, 255);
    auto white = ColorAnalyzer::analyzeBgra(whiteBuf.data(), 64, 36, 64 * 4, params);
    CHECK(!white.isBlack);
    CHECK(white.r >= 245 && white.g >= 245 && white.b >= 245);
    CHECK(white.dimming == 100);

    // All black scene -> isBlack true, dimming == minDimming
    auto blackBuf = makeSolidBgra(64, 36, 0, 0, 0);
    auto black = ColorAnalyzer::analyzeBgra(blackBuf.data(), 64, 36, 64 * 4, params);
    CHECK(black.isBlack);
    CHECK(black.dimming == 10);
}

void testColorSmootherAndDeadband() {
    ColorSmoother smoother;
    RgbDim target1{255, 0, 0, 80, false};

    RgbDim out1 = smoother.update(target1, 0.65f, 1.0f / 12.0f);
    CHECK(out1.r == 255 && out1.dimming == 80);
    CHECK(smoother.shouldSend(out1, 3));
    smoother.markSent(out1);

    // Identical frame suppressed by deadband
    CHECK(!smoother.shouldSend(out1, 3));

    // Tiny delta < 3 suppressed
    RgbDim tiny{254, 1, 0, 79, false};
    CHECK(!smoother.shouldSend(tiny, 3));

    // Convergence toward blue
    RgbDim target2{0, 0, 255, 40, false};
    RgbDim cur{};
    for (int i = 0; i < 30; ++i) {
        cur = smoother.update(target2, 0.65f, 1.0f / 12.0f);
    }
    CHECK(cur.r < 10 && cur.b > 245);
    CHECK(cur.dimming <= 42);
    CHECK(smoother.shouldSend(cur, 3));
}

void testWizProtocolFormattingAndParsing() {
    // Formatting
    CHECK(WizClient::formatSetPilotRgb(255, 128, 10, 75) ==
           R"({"method":"setPilot","params":{"state":true,"r":255,"g":128,"b":10,"dimming":75}})");
    // Clamping dimming below 10
    CHECK(WizClient::formatSetPilotRgb(10, 20, 30, 0) ==
           R"({"method":"setPilot","params":{"state":true,"r":10,"g":20,"b":30,"dimming":10}})");
    CHECK(WizClient::formatSetPilotTemp(3000, 10) ==
           R"({"method":"setPilot","params":{"state":true,"temp":3000,"dimming":10}})");

    CHECK(WizClient::formatSetState(true) == R"({"method":"setState","params":{"state":true}})");
    CHECK(WizClient::formatSetState(false) == R"({"method":"setState","params":{"state":false}})");
    CHECK(WizClient::formatRegistration("192.168.1.22") ==
          R"({"method":"registration","params":{"phoneMac":"aaaaaaaaaaaa","register":false,"phoneIp":"192.168.1.22","id":"1"}})");

    // Parsing getSystemConfig (including real fw 1.39.0 payload)
    const std::string sysJson =
        R"({"method":"getSystemConfig","env":"pro","result":{"mac":"08569b3e2970","homeId":22544395,"roomId":38497950,"rgn":"eu","moduleName":"BEK01_SHRGB_01","fwVersion":"1.39.0","groupId":0,"ping":0,"accUdpPropRate":100}})";
    WizDevice dev;
    CHECK(WizClient::parseSystemConfig(sysJson, "192.168.1.51", dev));
    CHECK(dev.ip == "192.168.1.51");
    CHECK(dev.mac == "08569b3e2970");
    CHECK(dev.moduleName == "BEK01_SHRGB_01");
    CHECK(dev.fwVersion == "1.39.0");
    CHECK(dev.online);

    // Parsing registration reply (mac only, no moduleName)
    const std::string regJson =
        R"({"method":"registration","env":"pro","result":{"mac":"A8BB50891FBE","success":true}})";
    WizDevice regDev;
    CHECK(WizClient::parseSystemConfig(regJson, "192.168.1.45", regDev));
    CHECK(regDev.mac == "a8bb50891fbe");
    CHECK(regDev.moduleName.empty());

    // Parsing getPilot (temp + dimming)
    const std::string pilotJson =
        R"({"method":"getPilot","env":"pro","result":{"mac":"a8bb50891fbe","state":true,"sceneId":0,"temp":3200,"dimming":60}})";
    WizPilotState st;
    CHECK(WizClient::parseGetPilot(pilotJson, st));
    CHECK(st.valid && st.state);
    CHECK(st.temp == 3200 && st.dimming == 60);

    std::string restoreTemp = WizClient::formatRestorePilot(st);
    CHECK(restoreTemp.find(R"("temp":3200)") != std::string::npos);
    CHECK(restoreTemp.find(R"("dimming":60)") != std::string::npos);

    WizPilotState offState;
    offState.valid = true;
    offState.state = false;
    CHECK(WizClient::formatRestorePilot(offState) == R"({"method":"setPilot","params":{"state":false}})");
}

void testConfigRoundTrip() {
    auto tempPath = std::filesystem::temp_directory_path() / "ambiwiz_test_cfg" / "config.ini";
    std::error_code ec;
    std::filesystem::remove_all(tempPath.parent_path(), ec);

    AppConfig in;
    in.bulbMac = "a8bb50891fbe";
    in.bulbIp = "192.168.1.77";
    in.bulbModule = "ESP01_SHRGB_03";
    in.frequencyHz = 15;
    in.smoothing = 0.72f;
    in.saturationBoost = 1.40f;
    in.minDimming = 15;
    in.maxDimming = 90;
    in.midBrightness = 1.45f;
    in.monitorIndex = 1;
    in.monitorId = R"(\\?\DISPLAY#SAM71A4#5&1234abcd&0&UID4353#{e6f07b5f-ee97-4a90-b076-33f57bf4eaa7})";
    in.monitorName = R"(\\.\DISPLAY2)";
    in.colorMode = ColorMode::GlobalAverage;
    in.restoreOnStop = false;
    in.turnOffOnBlack = true;
    in.minimizeToTray = false;
    in.gainR = 0.98f;
    in.gainG = 0.92f;
    in.gainB = 0.78f;
    in.useWhiteLedOnNeutral = false;
    in.whiteTempK = 3800;

    CHECK(saveConfig(tempPath, in));
    AppConfig out = loadConfig(tempPath);

    CHECK(out.bulbMac == in.bulbMac);
    CHECK(out.bulbIp == in.bulbIp);
    CHECK(out.bulbModule == in.bulbModule);
    CHECK(out.frequencyHz == 15);
    CHECK(std::fabs(out.smoothing - 0.72f) < 0.01f);
    CHECK(std::fabs(out.saturationBoost - 1.40f) < 0.01f);
    CHECK(out.minDimming == 15);
    CHECK(out.maxDimming == 90);
    CHECK(std::fabs(out.midBrightness - 1.45f) < 0.01f);
    CHECK(out.monitorIndex == 1);
    CHECK(out.monitorId == in.monitorId);
    CHECK(out.monitorName == in.monitorName);
    CHECK(out.colorMode == ColorMode::GlobalAverage);
    CHECK(out.restoreOnStop == false);
    CHECK(out.turnOffOnBlack == true);
    CHECK(out.minimizeToTray == false);
    CHECK(std::fabs(out.gainR - 0.98f) < 0.01f);
    CHECK(std::fabs(out.gainG - 0.92f) < 0.01f);
    CHECK(std::fabs(out.gainB - 0.78f) < 0.01f);
    CHECK(out.useWhiteLedOnNeutral == false);
    CHECK(out.whiteTempK == 3800);

    std::filesystem::remove_all(tempPath.parent_path(), ec);
}

void testWhiteDesktopWithSmallRedPatch() {
    const int w = 64, h = 36;
    const int total = w * h;
    std::vector<uint8_t> buf(static_cast<size_t>(total * 4));
    for (int i = 0; i < total; ++i) {
        if (i < (total * 75) / 100) {
            // Bright white Task Manager window
            buf[i * 4 + 0] = 245;
            buf[i * 4 + 1] = 245;
            buf[i * 4 + 2] = 245;
        } else if (i < (total * 90) / 100) {
            // Dark chrome/titlebar
            buf[i * 4 + 0] = 15;
            buf[i * 4 + 1] = 15;
            buf[i * 4 + 2] = 15;
        } else {
            // 10% vivid red thumbnail
            buf[i * 4 + 0] = 15;
            buf[i * 4 + 1] = 20;
            buf[i * 4 + 2] = 230;
        }
        buf[i * 4 + 3] = 255;
    }

    AnalyzeParams params;
    params.mode = ColorMode::DominantVibrant;
    params.saturationBoost = 1.50f;
    params.minDimming = 10;
    params.maxDimming = 100;

    auto res = ColorAnalyzer::analyzeBgra(buf.data(), w, h, w * 4, params);
    CHECK(!res.isBlack);
    CHECK(res.isNeutral);
    CHECK(res.r >= 240 && res.g >= 200 && res.b >= 200);
    CHECK(res.dimming >= 80);

    // Check RGB calibration gains on white scene
    auto whiteBuf = makeSolidBgra(64, 36, 255, 255, 255);
    params.gainR = 1.00f;
    params.gainG = 0.85f;
    params.gainB = 0.55f;
    auto calWhite = ColorAnalyzer::analyzeBgra(whiteBuf.data(), 64, 36, 64 * 4, params);
    CHECK(calWhite.isNeutral);
    CHECK(calWhite.r == 255);
    CHECK(calWhite.g >= 212 && calWhite.g <= 222);
    CHECK(calWhite.b >= 135 && calWhite.b <= 145);
}

void testForestGreenWithBlueSky() {
    const int w = 64, h = 36;
    const int total = w * h;
    std::vector<uint8_t> buf(static_cast<size_t>(total * 4));
    for (int i = 0; i < total; ++i) {
        if (i < (total * 75) / 100) {
            // Natural forest foliage green
            buf[i * 4 + 0] = 50;
            buf[i * 4 + 1] = 130;
            buf[i * 4 + 2] = 60;
        } else if (i < (total * 90) / 100) {
            // Bright blue sky patch
            buf[i * 4 + 0] = 250;
            buf[i * 4 + 1] = 150;
            buf[i * 4 + 2] = 90;
        } else {
            // Dark tree trunks
            buf[i * 4 + 0] = 15;
            buf[i * 4 + 1] = 15;
            buf[i * 4 + 2] = 15;
        }
        buf[i * 4 + 3] = 255;
    }

    AnalyzeParams params;
    params.mode = ColorMode::DominantVibrant;
    params.saturationBoost = 1.25f;
    params.minDimming = 10;
    params.maxDimming = 100;

    auto res = ColorAnalyzer::analyzeBgra(buf.data(), w, h, w * 4, params);
    CHECK(!res.isBlack);
    CHECK(!res.isNeutral);
    CHECK(res.g == 255);
    CHECK(res.r < 60 && res.b < 50);
}

void testMidBrightnessCurve() {
    AnalyzeParams params;
    params.mode = ColorMode::DominantVibrant;
    params.minDimming = 10;
    params.maxDimming = 100;

    auto midGray = makeSolidBgra(64, 36, 64, 64, 64); // avgV ~ 0.251
    params.midBrightness = 0.50f;
    auto lowMid = ColorAnalyzer::analyzeBgra(midGray.data(), 64, 36, 64 * 4, params);

    params.midBrightness = 1.00f;
    auto defMid = ColorAnalyzer::analyzeBgra(midGray.data(), 64, 36, 64 * 4, params);

    params.midBrightness = 2.00f;
    auto highMid = ColorAnalyzer::analyzeBgra(midGray.data(), 64, 36, 64 * 4, params);

    CHECK(lowMid.dimming > 10 && lowMid.dimming < defMid.dimming);
    CHECK(defMid.dimming < highMid.dimming && highMid.dimming < 100);

    // Endpoints stay pinned at minDimming and maxDimming regardless of midBrightness.
    auto whiteBuf = makeSolidBgra(64, 36, 255, 255, 255);
    auto blackBuf = makeSolidBgra(64, 36, 0, 0, 0);
    for (float m : {0.25f, 1.00f, 2.50f}) {
        params.midBrightness = m;
        CHECK(ColorAnalyzer::analyzeBgra(whiteBuf.data(), 64, 36, 64 * 4, params).dimming == 100);
        CHECK(ColorAnalyzer::analyzeBgra(blackBuf.data(), 64, 36, 64 * 4, params).dimming == 10);
    }
}

} // namespace

int main() {
    testColorAnalyzerSolidColors();
    testColorAnalyzerLetterboxAndDominantHue();
    testColorAnalyzerAchromaticAndBlack();
    testColorSmootherAndDeadband();
    testWizProtocolFormattingAndParsing();
    testConfigRoundTrip();
    testWhiteDesktopWithSmallRedPatch();
    testForestGreenWithBlueSky();
    testMidBrightnessCurve();

    std::cout << "All AmbiWiZ core tests passed.\n";
    return 0;
}
