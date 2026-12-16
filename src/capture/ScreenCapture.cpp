#include "capture/ScreenCapture.h"

#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi1_2.h>

#include <algorithm>
#include <cstring>
#include <cwchar>

namespace ambiwiz {

namespace {

template <typename T>
class ComPtr {
public:
    ComPtr() = default;
    ~ComPtr() { reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    void reset(T* p = nullptr) {
        if (ptr_) {
            ptr_->Release();
        }
        ptr_ = p;
    }

    T* get() const { return ptr_; }
    T* operator->() const { return ptr_; }
    T** put() {
        reset();
        return &ptr_;
    }
    void** putVoid() {
        reset();
        return reinterpret_cast<void**>(&ptr_);
    }
    explicit operator bool() const { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

std::wstring utf8ToWideLocal(const std::string& s) {
    if (s.empty()) {
        return {};
    }
    int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::wstring queryMonitorDeviceId(const wchar_t* deviceName) {
    if (!deviceName || *deviceName == L'\0') {
        return {};
    }
    DISPLAY_DEVICEW dd{};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(deviceName, 0, &dd, EDD_GET_DEVICE_INTERFACE_NAME) && dd.DeviceID[0] != L'\0') {
        return dd.DeviceID;
    }
    dd = {};
    dd.cb = sizeof(dd);
    if (EnumDisplayDevicesW(deviceName, 0, &dd, 0) && dd.DeviceID[0] != L'\0') {
        return dd.DeviceID;
    }
    return deviceName;
}

BOOL CALLBACK monitorEnumProc(HMONITOR hMon, HDC, LPRECT, LPARAM lParam) {
    auto* list = reinterpret_cast<std::vector<MonitorInfo>*>(lParam);

    MONITORINFOEXW mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        return TRUE;
    }

    MonitorInfo info;
    info.index = static_cast<int>(list->size());
    info.deviceName = mi.szDevice;
    info.deviceId = queryMonitorDeviceId(mi.szDevice);
    info.rect = mi.rcMonitor;
    info.width = mi.rcMonitor.right - mi.rcMonitor.left;
    info.height = mi.rcMonitor.bottom - mi.rcMonitor.top;
    info.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;

    wchar_t labelBuf[128];
    std::swprintf(labelBuf, sizeof(labelBuf) / sizeof(wchar_t),
                  L"\u00c9cran %d (%dx%d)%s",
                  info.index + 1,
                  info.width,
                  info.height,
                  info.primary ? L" [Principal]" : L"");
    info.label = labelBuf;
    list->push_back(std::move(info));
    return TRUE;
}

constexpr const char* kDownscaleHlsl = R"(
Texture2D srcTex : register(t0);
SamplerState samp : register(s0);

struct VSOut {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};

VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.uv = uv;
    o.pos = float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, 0.0, 1.0);
    return o;
}

float4 PSMain(VSOut i) : SV_Target {
    return srcTex.Sample(samp, i.uv);
}
)";

} // namespace

std::vector<MonitorInfo> enumerateMonitors() {
    std::vector<MonitorInfo> monitors;
    EnumDisplayMonitors(nullptr, nullptr, monitorEnumProc, reinterpret_cast<LPARAM>(&monitors));
    return monitors;
}

int resolveMonitorIndex(const std::vector<MonitorInfo>& monitors,
                        int fallbackIndex,
                        const std::string& monitorIdUtf8,
                        const std::string& monitorNameUtf8) {
    if (monitors.empty()) {
        return 0;
    }

    const std::wstring targetId = utf8ToWideLocal(monitorIdUtf8);
    if (!targetId.empty()) {
        for (size_t i = 0; i < monitors.size(); ++i) {
            if (monitors[i].deviceId == targetId) {
                return static_cast<int>(i);
            }
        }
    }

    const std::wstring targetName = utf8ToWideLocal(monitorNameUtf8);
    if (!targetName.empty()) {
        for (size_t i = 0; i < monitors.size(); ++i) {
            if (monitors[i].deviceName == targetName) {
                return static_cast<int>(i);
            }
        }
    }

    return std::clamp(fallbackIndex, 0, static_cast<int>(monitors.size()) - 1);
}

struct ScreenCapture::DxgiImpl {
    HMODULE compilerDll = nullptr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<IDXGIOutputDuplication> duplication;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Texture2D> downscaleTex;
    ComPtr<ID3D11RenderTargetView> downscaleRtv;
    ComPtr<ID3D11Texture2D> stagingTex[2];
    int writeIdx = 0;
    bool hasPendingFrame = false;
    UINT desktopWidth = 0;
    UINT desktopHeight = 0;
};

ScreenCapture::ScreenCapture()
    : buffer_(static_cast<size_t>(kSampleWidth * kSampleHeight * 4), 0) {}

ScreenCapture::~ScreenCapture() {
    shutdown();
}

bool ScreenCapture::initialize(int monitorIndex,
                                const std::string& monitorId,
                                const std::string& monitorName) {
    shutdown();

    auto monitors = enumerateMonitors();
    if (monitors.empty()) {
        return false;
    }
    int idx = resolveMonitorIndex(monitors, monitorIndex, monitorId, monitorName);
    monitor_ = monitors[idx];

    if (initDxgi(monitor_)) {
        useDxgi_ = true;
        initialized_ = true;
        return true;
    }

    if (initGdi(monitor_)) {
        useDxgi_ = false;
        initialized_ = true;
        return true;
    }

    return false;
}

void ScreenCapture::shutdown() {
    shutdownDxgi();
    shutdownGdi();
    initialized_ = false;
    useDxgi_ = false;
}

bool ScreenCapture::initDxgi(const MonitorInfo& mon) {
    auto* impl = new DxgiImpl();

    const D3D_FEATURE_LEVEL levels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        0,
        levels,
        static_cast<UINT>(sizeof(levels) / sizeof(levels[0])),
        D3D11_SDK_VERSION,
        impl->device.put(),
        &obtained,
        impl->context.put());
    if (FAILED(hr)) {
        delete impl;
        return false;
    }

    ComPtr<IDXGIDevice> dxgiDevice;
    hr = impl->device->QueryInterface(__uuidof(IDXGIDevice), dxgiDevice.putVoid());
    if (FAILED(hr)) {
        delete impl;
        return false;
    }

    ComPtr<IDXGIAdapter> adapter;
    hr = dxgiDevice->GetParent(__uuidof(IDXGIAdapter), adapter.putVoid());
    if (FAILED(hr)) {
        delete impl;
        return false;
    }

    ComPtr<IDXGIFactory1> factory;
    hr = adapter->GetParent(__uuidof(IDXGIFactory1), factory.putVoid());
    if (FAILED(hr)) {
        delete impl;
        return false;
    }

    ComPtr<IDXGIOutput> matchedOutput;
    ComPtr<IDXGIAdapter1> enumAdapter;
    for (UINT a = 0; factory->EnumAdapters1(a, enumAdapter.put()) != DXGI_ERROR_NOT_FOUND; ++a) {
        ComPtr<IDXGIOutput> output;
        for (UINT o = 0; enumAdapter->EnumOutputs(o, output.put()) != DXGI_ERROR_NOT_FOUND; ++o) {
            DXGI_OUTPUT_DESC desc{};
            if (SUCCEEDED(output->GetDesc(&desc))) {
                if (mon.deviceName == desc.DeviceName) {
                    matchedOutput = std::move(output);
                    // Recreate device on the owning adapter if different from default adapter.
                    if (a != 0) {
                        impl->device.reset();
                        impl->context.reset();
                        hr = D3D11CreateDevice(
                            enumAdapter.get(),
                            D3D_DRIVER_TYPE_UNKNOWN,
                            nullptr,
                            0,
                            levels,
                            static_cast<UINT>(sizeof(levels) / sizeof(levels[0])),
                            D3D11_SDK_VERSION,
                            impl->device.put(),
                            &obtained,
                            impl->context.put());
                        if (FAILED(hr)) {
                            delete impl;
                            return false;
                        }
                    }
                    break;
                }
            }
        }
        if (matchedOutput) {
            break;
        }
    }

    if (!matchedOutput) {
        // Fallback to output index on primary adapter.
        if (FAILED(adapter->EnumOutputs(static_cast<UINT>(mon.index), matchedOutput.put()))) {
            delete impl;
            return false;
        }
    }

    ComPtr<IDXGIOutput1> output1;
    hr = matchedOutput->QueryInterface(__uuidof(IDXGIOutput1), output1.putVoid());
    if (FAILED(hr)) {
        delete impl;
        return false;
    }

    hr = output1->DuplicateOutput(impl->device.get(), impl->duplication.put());
    if (FAILED(hr)) {
        delete impl;
        return false;
    }

    DXGI_OUTDUPL_DESC duplDesc{};
    impl->duplication->GetDesc(&duplDesc);
    impl->desktopWidth = duplDesc.ModeDesc.Width;
    impl->desktopHeight = duplDesc.ModeDesc.Height;

    if (impl->desktopWidth == 0 || impl->desktopHeight == 0) {
        delete impl;
        return false;
    }

    // Dynamically load d3dcompiler_47.dll to compile the tiny GPU downscale shader.
    impl->compilerDll = LoadLibraryW(L"d3dcompiler_47.dll");
    if (!impl->compilerDll) {
        delete impl;
        return false;
    }

    pD3DCompile compileFn = nullptr;
    FARPROC rawCompile = GetProcAddress(impl->compilerDll, "D3DCompile");
    if (!rawCompile) {
        FreeLibrary(impl->compilerDll);
        delete impl;
        return false;
    }
    std::memcpy(&compileFn, &rawCompile, sizeof(compileFn));

    ComPtr<ID3DBlob> vsBlob;
    ComPtr<ID3DBlob> psBlob;
    const size_t hlslLen = std::strlen(kDownscaleHlsl);
    if (FAILED(compileFn(kDownscaleHlsl, hlslLen, nullptr, nullptr, nullptr,
                         "VSMain", "vs_4_0", 0, 0, vsBlob.put(), nullptr)) ||
        FAILED(compileFn(kDownscaleHlsl, hlslLen, nullptr, nullptr, nullptr,
                         "PSMain", "ps_4_0", 0, 0, psBlob.put(), nullptr))) {
        FreeLibrary(impl->compilerDll);
        delete impl;
        return false;
    }

    if (FAILED(impl->device->CreateVertexShader(
            vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, impl->vs.put())) ||
        FAILED(impl->device->CreatePixelShader(
            psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, impl->ps.put()))) {
        FreeLibrary(impl->compilerDll);
        delete impl;
        return false;
    }

    D3D11_SAMPLER_DESC sampDesc{};
    sampDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    sampDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    sampDesc.MaxLOD = D3D11_FLOAT32_MAX;
    if (FAILED(impl->device->CreateSamplerState(&sampDesc, impl->sampler.put()))) {
        FreeLibrary(impl->compilerDll);
        delete impl;
        return false;
    }

    D3D11_TEXTURE2D_DESC rtDesc{};
    rtDesc.Width = kSampleWidth;
    rtDesc.Height = kSampleHeight;
    rtDesc.MipLevels = 1;
    rtDesc.ArraySize = 1;
    rtDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    rtDesc.SampleDesc.Count = 1;
    rtDesc.Usage = D3D11_USAGE_DEFAULT;
    rtDesc.BindFlags = D3D11_BIND_RENDER_TARGET;
    if (FAILED(impl->device->CreateTexture2D(&rtDesc, nullptr, impl->downscaleTex.put())) ||
        FAILED(impl->device->CreateRenderTargetView(impl->downscaleTex.get(), nullptr, impl->downscaleRtv.put()))) {
        FreeLibrary(impl->compilerDll);
        delete impl;
        return false;
    }

    D3D11_TEXTURE2D_DESC stagingDesc{};
    stagingDesc.Width = kSampleWidth;
    stagingDesc.Height = kSampleHeight;
    stagingDesc.MipLevels = 1;
    stagingDesc.ArraySize = 1;
    stagingDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    stagingDesc.SampleDesc.Count = 1;
    stagingDesc.Usage = D3D11_USAGE_STAGING;
    stagingDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;

    for (int i = 0; i < 2; ++i) {
        if (FAILED(impl->device->CreateTexture2D(&stagingDesc, nullptr, impl->stagingTex[i].put()))) {
            FreeLibrary(impl->compilerDll);
            delete impl;
            return false;
        }
    }

    // Bind constant pipeline state once (64x36 target).
    impl->context->IASetInputLayout(nullptr);
    impl->context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    impl->context->VSSetShader(impl->vs.get(), nullptr, 0);
    impl->context->PSSetShader(impl->ps.get(), nullptr, 0);
    ID3D11SamplerState* samplers[] = {impl->sampler.get()};
    impl->context->PSSetSamplers(0, 1, samplers);
    ID3D11RenderTargetView* rtvs[] = {impl->downscaleRtv.get()};
    impl->context->OMSetRenderTargets(1, rtvs, nullptr);

    D3D11_VIEWPORT vp{};
    vp.Width = static_cast<float>(kSampleWidth);
    vp.Height = static_cast<float>(kSampleHeight);
    vp.MaxDepth = 1.0f;
    impl->context->RSSetViewports(1, &vp);

    dxgi_ = impl;
    return true;
}

void ScreenCapture::shutdownDxgi() {
    if (dxgi_) {
        HMODULE dll = dxgi_->compilerDll;
        delete dxgi_;
        dxgi_ = nullptr;
        if (dll) {
            FreeLibrary(dll);
        }
    }
}

CaptureStatus ScreenCapture::captureDxgi(int timeoutMs) {
    if (!dxgi_ || !dxgi_->duplication) {
        return CaptureStatus::Error;
    }

    auto readStagingBuffer = [&](int idx) -> bool {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(dxgi_->context->Map(dxgi_->stagingTex[idx].get(), 0, D3D11_MAP_READ, 0, &mapped))) {
            return false;
        }
        const uint8_t* srcBase = static_cast<const uint8_t*>(mapped.pData);
        for (int y = 0; y < kSampleHeight; ++y) {
            std::memcpy(buffer_.data() + y * kSampleStride,
                        srcBase + y * mapped.RowPitch,
                        kSampleStride);
        }
        dxgi_->context->Unmap(dxgi_->stagingTex[idx].get(), 0);
        return true;
    };

    DXGI_OUTDUPL_FRAME_INFO frameInfo{};
    ComPtr<IDXGIResource> desktopRes;
    HRESULT hr = dxgi_->duplication->AcquireNextFrame(
        static_cast<UINT>(std::max(0, timeoutMs)),
        &frameInfo,
        desktopRes.put());

    if (hr == DXGI_ERROR_WAIT_TIMEOUT) {
        if (dxgi_->hasPendingFrame) {
            int readIdx = 1 - dxgi_->writeIdx;
            dxgi_->hasPendingFrame = false;
            return readStagingBuffer(readIdx) ? CaptureStatus::Ok : CaptureStatus::Error;
        }
        return CaptureStatus::Unchanged;
    }
    if (hr == DXGI_ERROR_ACCESS_LOST || hr == DXGI_ERROR_INVALID_CALL) {
        shutdownDxgi();
        if (initDxgi(monitor_)) {
            return CaptureStatus::Unchanged;
        }
        return CaptureStatus::Error;
    }
    if (FAILED(hr)) {
        return CaptureStatus::Error;
    }

    // Skip GPU copy when only the mouse cursor moved without any desktop image update.
    if (frameInfo.LastPresentTime.QuadPart == 0) {
        dxgi_->duplication->ReleaseFrame();
        if (dxgi_->hasPendingFrame) {
            int readIdx = 1 - dxgi_->writeIdx;
            dxgi_->hasPendingFrame = false;
            return readStagingBuffer(readIdx) ? CaptureStatus::Ok : CaptureStatus::Error;
        }
        return CaptureStatus::Unchanged;
    }

    bool queued = false;
    ComPtr<ID3D11Texture2D> desktopTex;
    if (SUCCEEDED(desktopRes->QueryInterface(__uuidof(ID3D11Texture2D), desktopTex.putVoid()))) {
        ComPtr<ID3D11ShaderResourceView> srv;
        if (SUCCEEDED(dxgi_->device->CreateShaderResourceView(desktopTex.get(), nullptr, srv.put()))) {
            ID3D11ShaderResourceView* srvs[] = {srv.get()};
            dxgi_->context->PSSetShaderResources(0, 1, srvs);
            dxgi_->context->Draw(3, 0);
            ID3D11ShaderResourceView* nullSrv[] = {nullptr};
            dxgi_->context->PSSetShaderResources(0, 1, nullSrv);

            dxgi_->context->CopyResource(dxgi_->stagingTex[dxgi_->writeIdx].get(),
                                         dxgi_->downscaleTex.get());
            queued = true;
        }
    }

    dxgi_->duplication->ReleaseFrame();
    if (!queued) {
        return CaptureStatus::Error;
    }

    const int finishedIdx = 1 - dxgi_->writeIdx;
    const bool hadPending = dxgi_->hasPendingFrame;
    dxgi_->writeIdx = finishedIdx;
    dxgi_->hasPendingFrame = true;

    if (hadPending) {
        return readStagingBuffer(finishedIdx) ? CaptureStatus::Ok : CaptureStatus::Error;
    }
    return CaptureStatus::Unchanged;
}

bool ScreenCapture::initGdi(const MonitorInfo& mon) {
    screenDc_ = GetDC(nullptr);
    if (!screenDc_) {
        return false;
    }
    memDc_ = CreateCompatibleDC(screenDc_);
    if (!memDc_) {
        shutdownGdi();
        return false;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = kSampleWidth;
    bmi.bmiHeader.biHeight = -kSampleHeight; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    dib_ = CreateDIBSection(memDc_, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib_ || !bits) {
        shutdownGdi();
        return false;
    }
    dibBits_ = static_cast<uint8_t*>(bits);
    oldBmp_ = SelectObject(memDc_, dib_);
    SetStretchBltMode(memDc_, COLORONCOLOR);
    monitor_ = mon;
    return true;
}

void ScreenCapture::shutdownGdi() {
    if (memDc_ && oldBmp_) {
        SelectObject(memDc_, oldBmp_);
        oldBmp_ = nullptr;
    }
    if (dib_) {
        DeleteObject(dib_);
        dib_ = nullptr;
        dibBits_ = nullptr;
    }
    if (memDc_) {
        DeleteDC(memDc_);
        memDc_ = nullptr;
    }
    if (screenDc_) {
        ReleaseDC(nullptr, screenDc_);
        screenDc_ = nullptr;
    }
}

CaptureStatus ScreenCapture::captureGdi() {
    if (!screenDc_ || !memDc_ || !dibBits_) {
        return CaptureStatus::Error;
    }

    if (!StretchBlt(memDc_,
                    0, 0, kSampleWidth, kSampleHeight,
                    screenDc_,
                    monitor_.rect.left, monitor_.rect.top,
                    monitor_.width, monitor_.height,
                    SRCCOPY)) {
        return CaptureStatus::Error;
    }

    std::memcpy(buffer_.data(), dibBits_, buffer_.size());
    return CaptureStatus::Ok;
}

CaptureStatus ScreenCapture::captureFrame(int timeoutMs) {
    if (!initialized_) {
        return CaptureStatus::Error;
    }

    if (useDxgi_) {
        CaptureStatus s = captureDxgi(timeoutMs);
        if (s == CaptureStatus::Error) {
            // Fall back to GDI transparently if DXGI fails mid-session.
            shutdownDxgi();
            if (initGdi(monitor_)) {
                useDxgi_ = false;
                return captureGdi();
            }
        }
        return s;
    }

    return captureGdi();
}

} // namespace ambiwiz
