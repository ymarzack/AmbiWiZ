# AmbiWiZ — Goals and Specifications

## 1. Project Goals

**AmbiWiZ** is a native **C++20** Windows application designed to synchronize the color and brightness of a **WiZ** smart bulb (over local Wi-Fi) in real time with the content displayed on your screen (video games, movies, browsing, desktop).

### Core Requirements
- **Maximum performance and low footprint**: standalone Win32 executable (statically linked with no external runtime dependencies), near-zero CPU/GPU overhead so it can run in the background during games (including QHD/4K), and low memory usage (~12 MB RAM).
- **100% local and cloud-free**: direct communication over the local network via the WiZ UDP protocol (port `38899`), with no intermediary server or cloud account required at runtime.
- **Persistence and autonomy**: automatic discovery of the bulb on the local network, persistent memory by MAC address, and automatic reconnection at startup even if the router reassigns a new IP address via DHCP.
- **Visual output tailored to a single bulb**: dedicated algorithm designed to extract a coherent, smooth ambient color faithful to the physical characteristics of WiZ LEDs.

---

## 2. Functional Specifications

### 2.1 Bulb Discovery, Connection, and Persistence
- **Robust network discovery** (`WizClient::discover`):
  - Enumerates active IPv4 subnets (ignoring loopback and APIPA `169.254.0.0/16` interfaces).
  - **Phase 1 (Broadcast)**: sends two combined `registration` (`register: false`) + `getSystemConfig` bursts to each subnet broadcast address and `255.255.255.255` on UDP port `38899`.
  - **Phase 2 (Unicast `/24` fallback)**: if broadcast receives no reply (Windows Firewall set to *Public* profile, Wi-Fi/powerline client isolation, or router filtering broadcast traffic), automatically scans `.1` through `.254` on the subnet via unicast.
- **Manual IP entry**: allows pinging (`ping`) and saving a local IP address directly.
- **Startup reconnection** (`WizClient::resolveSavedDevice`): quick ping (`250 ms`) to the last known IP; if unreachable or if the IP changed, rescans the network and locates the bulb using its **remembered MAC address**.

### 2.2 High-Performance Screen Capture
- **Multi-monitor support**: enumerates all connected monitors with their resolution and identifies the primary display (`[Primary]`). Persists the monitor hardware ID (`monitorId` / `monitorName` + `monitorIndex` fallback) across sessions and handles `WM_DISPLAYCHANGE` to remain resilient to Windows display reordering. Monitors can be switched live without stopping synchronization.
- **Primary backend — DXGI Desktop Duplication** (`IDXGIOutputDuplication`):
  - Skips frames where only the mouse cursor moved (`LastPresentTime == 0`).
  - Downscales the frame directly on the GPU into a `64×36` BGRA texture using a minimal HLSL shader (compiled once via `d3dcompiler_47.dll`), transferring only **9 KB** per capture to system RAM.
  - Uses **asynchronous double-buffering** (2 ping-pong staging textures) to avoid stalling the GPU pipeline.
  - Transparently reinitializes on resolution changes or lost access (`DXGI_ERROR_ACCESS_LOST`).
- **Fallback backend — GDI (`StretchBlt`)**: automatically falls back to GDI if DXGI is unavailable (e.g., Remote Desktop sessions).

### 2.3 Color Extraction and Smoothing Algorithms
- **`Dominant Vibrant` mode (default)**:
  - Ignores near-black pixels (`V < 0.08`, e.g., movie letterbox bars) when estimating hue.
  - Builds a **36-sector HSV hue histogram (10° each)** weighted by $S \times \sqrt{V}$, selecting the peak together with its immediate neighbors (±1 sector) for added stability.
  - Computes the ratio of genuinely colored area: on mostly white/gray scenes (desktop/office apps), preserves a clean neutral white output; on colorful scenes, smoothly transitions toward the dominant hue.
  - Applies **LED gamma correction** (up to `2.0` depending on chromaticity) to compensate for the linear response of WiZ LEDs and avoid washed-out/pastel colors.
- **`Global Average` mode**: weighted average of non-black pixels for a softer, more neutral look.
- **Normalization and brightness (`dimming`)**: normalizes RGB channels and maps average screen luminance (`avgV ^ (0.7 / midBrightness)`) between `minDimming` (`10%` WiZ hardware minimum) and `maxDimming` (`100%`), allowing midtone tuning (`25% – 250%`) without altering min/max bounds.
- **Temporal smoothing (`ColorSmoother`)**:
  - Frame-rate-independent Exponential Moving Average (EMA) (`smoothing` from `0%` to `95%`).
  - *Deadband* (`threshold = 3`): sends zero UDP packets when color and brightness remain stable (`0 pkt/s` at idle).

### 2.4 Update Rate and Special State Handling
- **Send frequency**: adjustable from **1 to 20 Hz** (`12 Hz` default, ~83 ms interval) to stay safely within WiZ Wi-Fi microcontroller limits without saturating the network or bulb.
- **Black screen** (`avgV < 0.03`):
  - *Option unchecked (default)*: switches the bulb to its dedicated white channel (`temp: 3000 K`) at `minDimming` to avoid purple/color tinting from RGB LEDs at very low brightness.
  - *Option checked ("Turn off on black screen")*: turns the bulb off (`setState: false`) and automatically turns it back on as soon as the screen brightens.
- **Restore on stop**: captures the bulb's initial state (`getPilot`) when sync starts and restores it when stopped or closed (if enabled).

### 2.5 Color Calibration
- **Dedicated white LEDs on bright screens** (enabled by default): on neutral/white scenes, drives native white LEDs (`setPilot` with `temp` adjustable from **2700 K to 6500 K**, default `4200 K`) instead of RGB mixing.
- **RGB white balance (`0% – 100%`)**: 3 sliders (`Red Gain`, `Green Gain`, `Blue Gain`) with built-in presets:
  - *Standard* (`100 / 100 / 100`)
  - *Philips WiZ — Neutral White* (`100 / 85 / 55`)
  - *Warm / Cinema* (`100 / 70 / 30`)
  - *Custom*

### 2.6 User Interface and System Tray
- Compact native Win32 UI (`Segoe UI`, *Per-Monitor v2* DPI awareness) featuring:
  - Bulb selection/scanning and connection status.
  - Display selector, *Start / Stop* button, real-time preview swatch (color, `RGB` / `White LEDs`, brightness %, `DXGI`/`GDI` backend, `pkt/s`).
  - Live settings applied immediately even on a static screen image.
- **System Tray**: discreet minimization with a context menu (*Start/Stop sync*, *Show AmbiWiZ*, *Exit*).
- **Single instance**: named mutex `Local\AmbiWiZ_SingleInstance` bringing the existing window to the foreground if launched twice.

---

## 3. Technical Architecture

```text
AmbiWiZ/
├── CMakeLists.txt               # C++20 configuration, Win32 target + static core + tests
├── installer/
│   └── AmbiWiZ.iss              # Inno Setup 6 Windows installer script
├── resources/
│   ├── app.manifest             # Common Controls v6 + PerMonitorV2 DPI awareness
│   └── app.rc                   # Win32 resources
├── src/
│   ├── main.cpp                 # WinMain entry point, single-instance mutex, Winsock2
│   ├── app/
│   │   ├── Config.h / .cpp      # INI load/save (%APPDATA%\AmbiWiZ\config.ini)
│   ├── wiz/
│   │   ├── WizDevice.h          # WizDevice and WizPilotState structs
│   │   └── WizClient.h / .cpp   # UDP port 38899 client (discovery, ping, control)
│   ├── capture/
│   │   └── ScreenCapture.h / .cpp # DXGI capture (64x36 shader + double-buffering) & GDI fallback
│   ├── color/
│   │   └── ColorAnalyzer.h / .cpp # DominantVibrant/GlobalAverage extraction + ColorSmoother
│   ├── sync/
│   │   └── SyncEngine.h / .cpp  # Real-time capture -> analyze -> smooth -> UDP thread
│   └── ui/
│       ├── MainWindow.h / .cpp  # Main Win32 window, real-time preview, controls
│       └── TrayIcon.h / .cpp    # System tray icon and context menu
└── tests/
    └── test_core.cpp            # Unit tests (color analysis, smoothing, WiZ protocol, config)
```

---

## 4. Local WiZ Protocol Used (UDP `38899`)

| Operation | JSON Method | Details |
| :--- | :--- | :--- |
| Discovery (wake) | `registration` | `{"method":"registration","params":{"phoneMac":"aaaaaaaaaaaa","register":false,"phoneIp":"<IP>","id":"1"}}` |
| Hardware info / Ping | `getSystemConfig` | Returns `mac`, `moduleName`, `fwVersion` |
| Read initial state | `getPilot` | Returns `state`, `r`, `g`, `b`, `dimming`, `temp`, `sceneId` |
| RGB color | `setPilot` | `{"method":"setPilot","params":{"state":true,"r":R,"g":G,"b":B,"dimming":D}}` (`D` in `10..100`) |
| Dedicated white LEDs | `setPilot` | `{"method":"setPilot","params":{"state":true,"temp":T,"dimming":D}}` (`T` in `2200..6500`) |
| Power On / Off | `setState` | `{"method":"setState","params":{"state":true/false}}` |

---

## 5. Persistence (`%APPDATA%\AmbiWiZ\config.ini`)

| Key | Default | Range / Values |
| :--- | :--- | :--- |
| `bulbMac`, `bulbIp`, `bulbModule` | empty | Remembered bulb identity |
| `frequencyHz` | `12` | `1 .. 20` |
| `smoothing` | `0.65` | `0.00 .. 0.95` |
| `saturationBoost` | `1.25` | `0.00 .. 2.00` |
| `minDimming` | `10` | `10 .. 100` |
| `maxDimming` | `100` | `10 .. 100` |
| `midBrightness` | `1.00` | `0.25 .. 2.50` |
| `monitorIndex` | `0` | `>= 0` (fallback) |
| `monitorId`, `monitorName` | empty | Remembered Windows hardware monitor ID and display name |
| `colorMode` | `0` | `0` (`DominantVibrant`), `1` (`GlobalAverage`) |
| `restoreOnStop` | `1` | `0` / `1` |
| `turnOffOnBlack` | `0` | `0` / `1` |
| `minimizeToTray` | `1` | `0` / `1` |
| `gainR`, `gainG`, `gainB` | `1.00` | `0.00 .. 1.00` |
| `useWhiteLedOnNeutral` | `1` | `0` / `1` |
| `whiteTempK` | `4200` | `2700 .. 6500` |

---

## 6. Building and Verification

Prerequisites: CMake ≥ 3.20, Ninja, C++20 compiler (MinGW-w64 UCRT or MSVC) with Windows SDK / DirectX 11.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Generated executable: `build\AmbiWiZ.exe`
- Test suite: `build\ambiwiz_tests.exe` (`core_tests`)
