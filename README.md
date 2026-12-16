# AmbiWiZ

**AmbiWiZ** turns a **WiZ** smart bulb into dynamic ambient lighting synchronized in real time with your Windows PC screen (*Ambilight*-style immersion for gaming, movies, and desktop use).

---

## Why Use AmbiWiZ?

- **Instant immersion without expensive hardware**: enjoy responsive backlighting behind your monitor using a standard WiZ bulb—no HDMI capture box or dedicated LED strip required.
- **100% local & cloud-free**: communicates directly with your bulb over your local network (WiZ UDP protocol) with no account, no intermediary server, and no cloud latency.
- **Zero dependencies**: a single standalone, statically linked Win32 executable (no Python, Node.js, .NET, or external runtime to install).
- **Tuned for single-bulb accuracy**:
  - **Dominant Vibrant** (ignores dark movie letterbox bars and highlights the dominant color) and **Global Average** extraction modes.
  - Automatic switching to **dedicated white LEDs** on bright/desktop scenes (adjustable color temperature) plus customizable RGB white-balance gains.
  - **Automatic restoration** of the bulb's previous state when stopped, configurable black-screen handling, and discreet minimization to the Windows System Tray.
- **Plug & Play**: automatic local network discovery (broadcast + unicast fallback), MAC address persistence (resilient to DHCP IP changes), and multi-monitor support.

---

## Performance & Memory Footprint

AmbiWiZ is built in **native C++20** and engineered to run silently in the background during games (including QHD/4K) with virtually zero overhead:

- **Tiny memory footprint**: **~12 MB RAM** at runtime.
- **GPU-accelerated screen capture**: uses **DXGI Desktop Duplication** with a minimal HLSL shader that downscales the frame directly on the GPU to `64×36`—transferring only **9 KB** to system RAM per capture, with asynchronous double-buffering and cursor-only frame filtering. *(Automatically falls back to GDI if DXGI is unavailable.)*
- **Controlled network traffic**: adjustable update rate from **1 to 20 Hz** (`12 Hz` default) and built-in deadband (**0 packets/s** sent when the screen image is static).

---

## Setup & Requirements

### Hardware & Network Requirements
1. A PC running **Windows 10 or Windows 11**.
2. A **WiZ** smart bulb already paired and connected to your **local network**.
3. Your PC and the bulb must be on the **same local network** (the PC can be connected via Ethernet or Wi-Fi).
4. Local **UDP traffic on port `38899`** allowed *(if your router or Windows Firewall blocks broadcast packets, AmbiWiZ automatically falls back to a unicast subnet scan, or lets you enter the bulb's local IP manually)*.

### Quick Start
1. Download the latest release from the [GitHub Releases](https://github.com/ymarzack/AmbiWiZ/releases) page:
   - **Installer (`AmbiWiZ-Setup-*.exe`)** *(recommended)*: installs AmbiWiZ with a Start Menu shortcut, optional Desktop shortcut, optional Windows startup launch, and a clean uninstaller.
   - **Portable (`AmbiWiZ.exe`)**: standalone executable with no installation required.
2. Launch **AmbiWiZ**: the app automatically scans your local network to detect your WiZ bulb.
3. Select the monitor to capture and click **Démarrer** (*Start*).

*(Settings are automatically saved to `%APPDATA%\AmbiWiZ\config.ini`.)*

> **Note on Windows SmartScreen:** Release binaries are built automatically from this repository via GitHub Actions, but are not currently Authenticode-signed with a paid certificate. If Windows Defender SmartScreen displays *"Windows protected your PC"*, click **More info** → **Run anyway**. You can also verify file integrity against `SHA256SUMS.txt` attached to each release (`Get-FileHash <file> -Algorithm SHA256` in PowerShell).

---

## Current Limitations

- **Single bulb only (for now)**: syncing multiple bulbs simultaneously or splitting the screen into separate lighting zones is not yet supported.
- **PC only (Windows)**: no support for TVs (Android TV, webOS, Tizen, etc.) or consoles/set-top boxes unless displayed on your Windows PC.
- **WiZ ecosystem only**: works exclusively with bulbs supporting the local WiZ UDP protocol.

---

## Building from Source

**Prerequisites:** CMake ≥ 3.20, Ninja, C++20 compiler (MinGW-w64 UCRT or MSVC) with the Windows SDK / DirectX 11.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

- Built executable: `build\AmbiWiZ.exe`
- Unit tests: `build\ambiwiz_tests.exe`

To also package the Windows installer locally (requires [Inno Setup 6](https://jrsoftware.org/isinfo.php)):

```powershell
iscc installer\AmbiWiZ.iss
```

- Generated installer: `dist\AmbiWiZ-Setup-1.0.0.exe`

For technical details on architecture and color algorithms, see [SPECIFICATIONS.md](SPECIFICATIONS.md) *(in French)*.
