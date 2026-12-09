//
// DeviceResources.cpp - A wrapper for the Direct3D 11 device and swapchain
//                       (requires DirectX 11.1 Runtime)
//

#include "pch.h"
#include "DeviceResources.h"
#include "RunLog.h"

using namespace DirectX;
using namespace DX;

using Microsoft::WRL::ComPtr;

#ifdef __clang__
#pragma clang diagnostic ignored "-Wcovered-switch-default"
#pragma clang diagnostic ignored "-Wswitch-enum"
#endif

#pragma warning(disable : 4061)

#include <atomic>

namespace
{
// Set by the first loss in any window; never cleared (the program restarts).
std::atomic<bool> g_anyDeviceLost{false};

std::string AdapterNameUtf8(const DXGI_ADAPTER_DESC1& desc)
{
    char name[256] = {};
    WideCharToMultiByte(CP_UTF8, 0, desc.Description, -1, name, static_cast<int>(sizeof(name)), nullptr,
                        nullptr);
    return name;
}
} // namespace

bool DX::AnyDeviceLost() noexcept
{
    return g_anyDeviceLost.load(std::memory_order_relaxed);
}

void DX::NoteDeviceLost() noexcept
{
    g_anyDeviceLost.store(true, std::memory_order_relaxed);
}

bool DX::IsDeviceLossResult(HRESULT hr) noexcept
{
    return hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET ||
           hr == DXGI_ERROR_DEVICE_HUNG || hr == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

namespace
{
// GWO_D3D_DEBUG=1 asks a release build for the debug layer too (DeviceResources::LogDebugLayerMessages).
[[maybe_unused]] bool DebugLayerRequested() noexcept
{
    static const bool requested = GetEnvironmentVariableA("GWO_D3D_DEBUG", nullptr, 0) > 0;
    return requested;
}

// Check for SDK Layer support.
inline bool SdkLayersAvailable() noexcept
{
    HRESULT hr = D3D11CreateDevice(nullptr,
                                   D3D_DRIVER_TYPE_NULL, // There is no need to create a real hardware device.
                                   nullptr,
                                   D3D11_CREATE_DEVICE_DEBUG, // Check for the SDK layers.
                                   nullptr, // Any feature level will do.
                                   0, D3D11_SDK_VERSION,
                                   nullptr, // No need to keep the D3D device reference.
                                   nullptr, // No need to know the feature level.
                                   nullptr // No need to keep the D3D device context reference.
    );

    return SUCCEEDED(hr);
}

inline DXGI_FORMAT NoSRGB(DXGI_FORMAT fmt) noexcept
{
    switch (fmt)
    {
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_UNORM_SRGB:
        return DXGI_FORMAT_B8G8R8X8_UNORM;
    default:
        return fmt;
    }
}

inline long ComputeIntersectionArea(long ax1, long ay1, long ax2, long ay2, long bx1, long by1, long bx2,
                                    long by2) noexcept
{
    return std::max(0l, std::min(ax2, bx2) - std::max(ax1, bx1)) *
      std::max(0l, std::min(ay2, by2) - std::max(ay1, by1));
}
}

// Constructor for DeviceResources.
DeviceResources::DeviceResources(DXGI_FORMAT backBufferFormat, DXGI_FORMAT depthBufferFormat,
                                 UINT backBufferCount, D3D_FEATURE_LEVEL minFeatureLevel,
                                 unsigned int flags) noexcept
    : m_screenViewport{}
    , m_backBufferFormat(backBufferFormat)
    , m_depthBufferFormat(depthBufferFormat)
    , m_backBufferCount(backBufferCount)
    , m_d3dMinFeatureLevel(minFeatureLevel)
    , m_window(nullptr)
    , m_d3dFeatureLevel(D3D_FEATURE_LEVEL_9_1)
    , m_outputSize{0, 0, 1, 1}
    , m_colorSpace(DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709)
    , m_options(flags | c_FlipPresent)
    , m_deviceNotify(nullptr)
{
}

// Configures the Direct3D device, and stores handles to it and the device context.
void DeviceResources::CreateDeviceResources()
{
    UINT creationFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;

#if defined(_DEBUG)
    if (SdkLayersAvailable())
    {
        // If the project is in a debug build, enable debugging via SDK Layers with this flag.
        creationFlags |= D3D11_CREATE_DEVICE_DEBUG;
    }
    else
    {
        OutputDebugStringA("WARNING: Direct3D Debug Device is not available\n");
    }
#else
    if (DebugLayerRequested())
    {
        if (SdkLayersAvailable())
            creationFlags |= D3D11_CREATE_DEVICE_DEBUG;
        else
            RunLog::Line("device: GWO_D3D_DEBUG is set, but Direct3D's debug layer is not installed (the"
                         " Windows optional feature 'Graphics Tools')");
    }
#endif

    CreateFactory();

    // Determines whether tearing support is available for fullscreen borderless windows.
    if (m_options & c_AllowTearing)
    {
        BOOL allowTearing = FALSE;

        ComPtr<IDXGIFactory5> factory5;
        HRESULT hr = m_dxgiFactory.As(&factory5);
        if (SUCCEEDED(hr))
        {
            hr = factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing,
                                               sizeof(allowTearing));
        }

        if (FAILED(hr) || ! allowTearing)
        {
            m_options &= ~c_AllowTearing;
#ifdef _DEBUG
            OutputDebugStringA("WARNING: Variable refresh rate displays not supported");
#endif
        }
    }

    // Disable HDR if we are on an OS that can't support FLIP swap effects
    if (m_options & c_EnableHDR)
    {
        ComPtr<IDXGIFactory5> factory5;
        if (FAILED(m_dxgiFactory.As(&factory5)))
        {
            m_options &= ~c_EnableHDR;
#ifdef _DEBUG
            OutputDebugStringA("WARNING: HDR swap chains not supported");
#endif
        }
    }

    // Disable FLIP if not on a supporting OS
    if (m_options & c_FlipPresent)
    {
        ComPtr<IDXGIFactory4> factory4;
        if (FAILED(m_dxgiFactory.As(&factory4)))
        {
            m_options &= ~c_FlipPresent;
#ifdef _DEBUG
            OutputDebugStringA("INFO: Flip swap effects not supported");
#endif
        }
    }

    // Determine DirectX hardware feature levels this app will support.
    static const D3D_FEATURE_LEVEL s_featureLevels[] = {
      D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0,
      D3D_FEATURE_LEVEL_9_3,  D3D_FEATURE_LEVEL_9_2,  D3D_FEATURE_LEVEL_9_1,
    };

    UINT featLevelCount = 0;
    for (; featLevelCount < static_cast<UINT>(std::size(s_featureLevels)); ++featLevelCount)
    {
        if (s_featureLevels[featLevelCount] < m_d3dMinFeatureLevel)
            break;
    }

    if (! featLevelCount)
    {
        throw std::out_of_range("minFeatureLevel too high");
    }

    ComPtr<IDXGIAdapter1> adapter;
    GetHardwareAdapter(adapter.GetAddressOf());

    // Create the Direct3D 11 API device object and a corresponding context.
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;

    HRESULT hr = E_FAIL;
    if (adapter)
    {
        hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, creationFlags,
                               s_featureLevels, featLevelCount, D3D11_SDK_VERSION,
                               device.GetAddressOf(), // Returns the Direct3D device created.
                               &m_d3dFeatureLevel, // Returns feature level of device created.
                               context.GetAddressOf() // Returns the device immediate context.
        );

        // WHICH GRAPHICS CHIP, in every configuration. A PC with two of them (a laptop, or a
        // desktop whose processor has graphics of its own) can run a window on either, and a
        // driver fault is only readable once the log says which driver it was.
        DXGI_ADAPTER_DESC1 desc{};
        if (SUCCEEDED(hr) && SUCCEEDED(adapter->GetDesc1(&desc)))
        {
            m_adapterName = AdapterNameUtf8(desc);
            RunLog::Line("device: device 0x%p created on '%s' (vendor 0x%04X, device 0x%04X, %llu MB of"
                         " its own memory, adapter id %08X:%08X), feature level %u_%u",
                         static_cast<void*>(device.Get()), m_adapterName.c_str(), desc.VendorId,
                         desc.DeviceId,
                         static_cast<unsigned long long>(desc.DedicatedVideoMemory / (1024 * 1024)),
                         static_cast<unsigned>(desc.AdapterLuid.HighPart), desc.AdapterLuid.LowPart,
                         (static_cast<unsigned>(m_d3dFeatureLevel) >> 12) & 0xFu,
                         (static_cast<unsigned>(m_d3dFeatureLevel) >> 8) & 0xFu);
        }
    }
#if defined(NDEBUG)
    else
    {
        throw std::runtime_error("No Direct3D hardware device found");
    }
#else
    if (FAILED(hr))
    {
        // If the initialization fails, fall back to the WARP device.
        // For more information on WARP, see:
        // http://go.microsoft.com/fwlink/?LinkId=286690
        hr = D3D11CreateDevice(nullptr,
                               D3D_DRIVER_TYPE_WARP, // Create a WARP device instead of a hardware device.
                               nullptr, creationFlags, s_featureLevels, featLevelCount, D3D11_SDK_VERSION,
                               device.GetAddressOf(), &m_d3dFeatureLevel, context.GetAddressOf());

        if (SUCCEEDED(hr))
        {
            OutputDebugStringA("Direct3D Adapter - WARP\n");
        }
    }
#endif

    ThrowIfFailed(hr);

#ifndef NDEBUG
    ComPtr<ID3D11Debug> d3dDebug;
    if (SUCCEEDED(device.As(&d3dDebug)))
    {
        ComPtr<ID3D11InfoQueue> d3dInfoQueue;
        if (SUCCEEDED(d3dDebug.As(&d3dInfoQueue)))
        {
#ifdef _DEBUG
            d3dInfoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_CORRUPTION, true);
            d3dInfoQueue->SetBreakOnSeverity(D3D11_MESSAGE_SEVERITY_ERROR, true);
#endif
            D3D11_MESSAGE_ID hide[] = {
              D3D11_MESSAGE_ID_SETPRIVATEDATA_CHANGINGPARAMS,
            };
            D3D11_INFO_QUEUE_FILTER filter = {};
            filter.DenyList.NumIDs = static_cast<UINT>(std::size(hide));
            filter.DenyList.pIDList = hide;
            d3dInfoQueue->AddStorageFilterEntries(&filter);
        }
    }
#endif

    if (creationFlags & D3D11_CREATE_DEVICE_DEBUG)
    {
        ComPtr<ID3D11InfoQueue> queue;
        if (SUCCEEDED(device.As(&queue)))
        {
            // Warnings, errors and corruption only: the information messages are every object's
            // creation and release.
            D3D11_MESSAGE_SEVERITY quiet[] = {D3D11_MESSAGE_SEVERITY_INFO, D3D11_MESSAGE_SEVERITY_MESSAGE};
            D3D11_INFO_QUEUE_FILTER filter = {};
            filter.DenyList.NumSeverities = static_cast<UINT>(std::size(quiet));
            filter.DenyList.pSeverityList = quiet;
            queue->PushStorageFilter(&filter);
            m_infoQueue = queue;
            m_debugMessageCounts.clear();
            RunLog::Line("device: Direct3D's debug layer is ON for device 0x%p - its warnings and errors"
                         " follow as 'd3d debug:' lines", static_cast<void*>(device.Get()));
        }
    }

    ThrowIfFailed(device.As(&m_d3dDevice));
    ThrowIfFailed(context.As(&m_d3dContext));
    ThrowIfFailed(context.As(&m_d3dAnnotation));

    const DXGI_FORMAT backBufferFormat = (m_options & (c_FlipPresent | c_AllowTearing | c_EnableHDR))
        ? NoSRGB(m_backBufferFormat)
        : m_backBufferFormat;

    UINT sampleCounts[] = { 1, 2, 4, 8, 16 };
    for (UINT count : sampleCounts) {
        UINT qualityLevels = 0;
        m_d3dDevice->CheckMultisampleQualityLevels(backBufferFormat,
            count,
            &qualityLevels);

        if (qualityLevels > 0) {
            m_mssa_levels.push_back({count, qualityLevels - 1});
        }
    }
}

void DeviceResources::UpdateOffscreenResources(int width, int height, float aspecRatio, bool disableMsaa) {
    m_d3dOffscreenRenderTargetView.Reset();
    m_d3dOffscreenDepthStencilView.Reset();
    m_offscreenDepthStencil.Reset();
    m_d3dContext->Flush();

    const DXGI_FORMAT backBufferFormat = (m_options & (c_FlipPresent | c_AllowTearing | c_EnableHDR))
        ? NoSRGB(m_backBufferFormat)
        : m_backBufferFormat;

    UINT msaaLevel = 1;
    UINT msaaQuality = 0;

    // Only use MSAA if not disabled (for high-quality static exports, MSAA is not needed)
    if (!disableMsaa) {
        std::vector<UINT> sampleCounts = { 2, 1 };
        // Find the best supported MSAA level
        for (auto& count : sampleCounts) {
            UINT qualityLevels;
            m_d3dDevice->CheckMultisampleQualityLevels(backBufferFormat, count, &qualityLevels);
            if (qualityLevels > 0) {
                msaaLevel = count;
                msaaQuality = qualityLevels - 1;
                break;
            }
        }
    }

    // Determine max texture dimension based on MSAA
    const int maxTextureDimension = (msaaLevel > 1) ? 8192 : D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION;

    // Clamp dimensions to max supported, maintaining aspect ratio
    if (width > maxTextureDimension || height > maxTextureDimension) {
        if (aspecRatio > 1.0f) {
            width = std::min(width, maxTextureDimension);
            height = static_cast<int>(width / aspecRatio);
        }
        else {
            height = std::min(height, maxTextureDimension);
            width = static_cast<int>(height * aspecRatio);
        }
    }

    width = std::min(width, maxTextureDimension);
    height = std::min(height, maxTextureDimension);


    // --- Rest of the code remains unchanged ---
    // Create the offscreen render target texture
    CD3D11_TEXTURE2D_DESC offscreenTextureDesc(
        backBufferFormat,
        width,
        height,
        1,
        1,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE,
        D3D11_USAGE_DEFAULT,
        0,
        msaaLevel,
        msaaQuality,
        0
    );
    ThrowIfFailed(m_d3dDevice->CreateTexture2D(&offscreenTextureDesc, nullptr, &m_offscreenRenderTarget));

    CD3D11_TEXTURE2D_DESC nonMsaaDesc(
        backBufferFormat,
        width,
        height,
        1,
        1,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE
    );

    ThrowIfFailed(m_d3dDevice->CreateTexture2D(&nonMsaaDesc, nullptr, &m_offscreenNonMsaaTexture));

    // Create a render target view for the offscreen render target
    CD3D11_RENDER_TARGET_VIEW_DESC offscreenRTVDesc(D3D11_RTV_DIMENSION_TEXTURE2DMS, backBufferFormat);
    ThrowIfFailed(m_d3dDevice->CreateRenderTargetView(m_offscreenRenderTarget.Get(), &offscreenRTVDesc, &m_d3dOffscreenRenderTargetView));

    CD3D11_TEXTURE2D_DESC depthStencilDesc(
        m_depthBufferFormat,
        width,
        height,
        1,
        1,
        D3D11_BIND_DEPTH_STENCIL,
        D3D11_USAGE_DEFAULT,
        0,
        msaaLevel,
        msaaQuality,
        0
    );

    ThrowIfFailed(m_d3dDevice->CreateTexture2D(&depthStencilDesc, nullptr, &m_offscreenDepthStencil));

    // Create the depth stencil view
    CD3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc(D3D11_DSV_DIMENSION_TEXTURE2DMS);
    ThrowIfFailed(m_d3dDevice->CreateDepthStencilView(m_offscreenDepthStencil.Get(), &dsvDesc, &m_d3dOffscreenDepthStencilView));

    m_offscreenViewport = { 0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height), 0.f, 1.f };
}


// These resources need to be recreated every time the window size is changed.
void DeviceResources::CreateWindowSizeDependentResources()
{
    if (! m_window)
    {
        throw std::logic_error("Call SetWindow with a valid Win32 window handle");
    }

    // Clear the previous window size specific context.
    m_d3dContext->OMSetRenderTargets(0, nullptr, nullptr);
    m_d3dRenderTargetView.Reset();
    m_d3dPickingRenderTargetView.Reset();
    m_d3dDepthStencilView.Reset();
    m_renderTarget.Reset();
    m_pickingRenderTarget.Reset();
    m_pickingStagingTexture.Reset();
    m_depthStencil.Reset();
    m_d3dContext->Flush();

    // Determine the render target size in pixels.
    const UINT backBufferWidth =
      std::max<UINT>(static_cast<UINT>(m_outputSize.right - m_outputSize.left), 1u);
    const UINT backBufferHeight =
      std::max<UINT>(static_cast<UINT>(m_outputSize.bottom - m_outputSize.top), 1u);
    const DXGI_FORMAT backBufferFormat = (m_options & (c_FlipPresent | c_AllowTearing | c_EnableHDR))
      ? NoSRGB(m_backBufferFormat)
      : m_backBufferFormat;

    const auto& msaaSettings = m_mssa_levels[m_current_mssa_level_index];
    UINT msaaSampleCount = msaaSettings.first;
    UINT msaaQualityLevel = msaaSettings.second;

    if (m_swapChain)
    {
        // If the swap chain already exists, resize it.
        HRESULT hr =
          m_swapChain->ResizeBuffers(m_backBufferCount, backBufferWidth, backBufferHeight, backBufferFormat,
                                     (m_options & c_AllowTearing) ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u);

        if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
        {
#ifdef _DEBUG
            char buff[64] = {};
            sprintf_s(buff, "Device Lost on ResizeBuffers: Reason code 0x%08X\n",
                      static_cast<unsigned int>(
                        (hr == DXGI_ERROR_DEVICE_REMOVED) ? m_d3dDevice->GetDeviceRemovedReason() : hr));
            OutputDebugStringA(buff);
#endif
            // IN EVERY CONFIGURATION, NOT JUST UNDER A DEBUGGER. Losing the device replaces it, and
            // every buffer, texture and view the application built against the old one is a
            // reference to something that no longer belongs to the live device. That is one of the
            // very few states in which an ordinary, correct-looking call can fault inside the
            // display driver, so a log that does not mention it cannot explain such a fault.
            RunLog::Line("device: *** LOST while resizing the buffers *** result 0x%08X, reason"
                         " 0x%08X - the program will restart",
                         static_cast<unsigned>(hr),
                         static_cast<unsigned>((hr == DXGI_ERROR_DEVICE_REMOVED)
                                                   ? m_d3dDevice->GetDeviceRemovedReason()
                                                   : hr));
            HandleDeviceLost();

            // The buffers stay as they were: the program stops drawing and restarts.
            return;
        }
        else
        {
            ThrowIfFailed(hr);
        }
    }
    else
    {
        DXGI_SWAP_CHAIN_DESC1 swapChainDesc = {};
        swapChainDesc.Width = backBufferWidth;
        swapChainDesc.Height = backBufferHeight;
        swapChainDesc.Format = backBufferFormat;
        swapChainDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        swapChainDesc.BufferCount = m_backBufferCount;
        swapChainDesc.SampleDesc.Count = msaaSampleCount;
        swapChainDesc.SampleDesc.Quality = msaaQualityLevel;
        swapChainDesc.Scaling = DXGI_SCALING_STRETCH;
        swapChainDesc.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;
        swapChainDesc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        swapChainDesc.Flags = (m_options & c_AllowTearing) ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u;

        DXGI_SWAP_CHAIN_FULLSCREEN_DESC fsSwapChainDesc = {};
        fsSwapChainDesc.Windowed = TRUE;

        // Create a SwapChain from a Win32 window.
        ThrowIfFailed(m_dxgiFactory->CreateSwapChainForHwnd(m_d3dDevice.Get(), m_window, &swapChainDesc,
                                                            &fsSwapChainDesc, nullptr,
                                                            m_swapChain.ReleaseAndGetAddressOf()));

        // This class does not support exclusive full-screen mode and prevents DXGI from responding to the ALT+ENTER shortcut
        ThrowIfFailed(m_dxgiFactory->MakeWindowAssociation(m_window, DXGI_MWA_NO_ALT_ENTER));
    }

    // Handle color space settings for HDR
    UpdateColorSpace();

    // Create a render target view of the swap chain back buffer.
    ThrowIfFailed(m_swapChain->GetBuffer(0, IID_PPV_ARGS(m_renderTarget.ReleaseAndGetAddressOf())));

    CD3D11_RENDER_TARGET_VIEW_DESC renderTargetViewDesc(
        msaaSampleCount > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D,m_backBufferFormat);
    ThrowIfFailed(m_d3dDevice->CreateRenderTargetView(m_renderTarget.Get(), &renderTargetViewDesc,
        m_d3dRenderTargetView.ReleaseAndGetAddressOf()));


    CD3D11_TEXTURE2D_DESC pickingTextureDesc(
        DXGI_FORMAT_R8G8B8A8_UNORM, backBufferWidth, backBufferHeight,
        1, 1,
        D3D11_BIND_RENDER_TARGET,
        D3D11_USAGE_DEFAULT, 0,
        msaaSampleCount,
        msaaQualityLevel);

    ThrowIfFailed(
        m_d3dDevice->CreateTexture2D(&pickingTextureDesc, nullptr, m_pickingRenderTarget.ReleaseAndGetAddressOf()));

    CD3D11_RENDER_TARGET_VIEW_DESC pickingTargetViewDesc(
        msaaSampleCount > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D,
        DXGI_FORMAT_R8G8B8A8_UNORM);

    ThrowIfFailed(m_d3dDevice->CreateRenderTargetView(m_pickingRenderTarget.Get(), &pickingTargetViewDesc,
        m_d3dPickingRenderTargetView.ReleaseAndGetAddressOf()));

    // Staging texture to copy data from pickingRenderTarget to the staging texture on the GPU.
    // Then I can access the data on the CPU through the staging texture. I must do this because the CPU cannot access a render targets data.
    CD3D11_TEXTURE2D_DESC stagingTextureDesc(
    DXGI_FORMAT_R8G8B8A8_UNORM, backBufferWidth, backBufferHeight, 1, 1, 0,
    D3D11_USAGE_STAGING, D3D11_CPU_ACCESS_READ);

	  // Use Microsoft::WRL::ComPtr or your own ComPtr implementation
	ThrowIfFailed(m_d3dDevice->CreateTexture2D(&stagingTextureDesc, nullptr, &m_pickingStagingTexture));

    // When using multisampling (MSAA > 1x) we need to resolve the multisampled texture before we can copy it to the staging texture
    // So we create this texture for that purpose.
    CD3D11_TEXTURE2D_DESC resolvedTextureDesc(
        DXGI_FORMAT_R8G8B8A8_UNORM,
        backBufferWidth,
        backBufferHeight,
        1, 1,
        D3D11_BIND_RENDER_TARGET,
        D3D11_USAGE_DEFAULT,
        0,
        1, // No multisampling
        0  // Default quality level
    );

    ThrowIfFailed(
        m_d3dDevice->CreateTexture2D(&resolvedTextureDesc, nullptr, &m_pickingNonMsaaTexture));

    if (m_depthBufferFormat != DXGI_FORMAT_UNKNOWN)
    {
        CD3D11_TEXTURE2D_DESC depthStencilDesc(
            m_depthBufferFormat, backBufferWidth, backBufferHeight,
            1, // This depth stencil view has only one texture.
            1, // Use a single mipmap level.
            D3D11_BIND_DEPTH_STENCIL,
            D3D11_USAGE_DEFAULT, 0,
            msaaSampleCount,
            msaaQualityLevel);

        ThrowIfFailed(
            m_d3dDevice->CreateTexture2D(&depthStencilDesc, nullptr, m_depthStencil.ReleaseAndGetAddressOf()));

        // Update depthStencilViewDesc for MSAA
        CD3D11_DEPTH_STENCIL_VIEW_DESC depthStencilViewDesc(
            msaaSampleCount > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D);
        ThrowIfFailed(m_d3dDevice->CreateDepthStencilView(m_depthStencil.Get(), &depthStencilViewDesc,
            m_d3dDepthStencilView.ReleaseAndGetAddressOf()));
    }

    // Set the 3D rendering viewport to target the entire window.
    m_screenViewport = {0.0f, 0.0f, static_cast<float>(backBufferWidth), static_cast<float>(backBufferHeight),
                        0.f,  1.f};
}

// This method is called when the Win32 window is created (or re-created).
void DeviceResources::SetWindow(HWND window, int width, int height) noexcept
{
    m_window = window;

    m_outputSize.left = m_outputSize.top = 0;
    m_outputSize.right = width;
    m_outputSize.bottom = height;
}

// This method is called when the Win32 window changes size
bool DeviceResources::WindowSizeChanged(int width, int height)
{
    RECT newRc;
    newRc.left = newRc.top = 0;
    newRc.right = width;
    newRc.bottom = height;
    if (m_outputSize.right == width && m_outputSize.bottom == height)
    {
        // Handle color space settings for HDR
        UpdateColorSpace();

        return false;
    }

    m_outputSize = newRc;
    CreateWindowSizeDependentResources();
    return true;
}

// A LOST DEVICE IS NOT REBUILT. Every loss ends the run (MapBrowser::StopAfterDeviceLoss restarts
// the program), so a rebuild here only added one more way to fail before that: on 2026-12-09 a
// user's rebuild ran while the driver was still resetting, Windows listed no graphics chip, and
// "No Direct3D hardware device found" escaped Present as a crash. The old objects are left as they
// are - calls on a removed device fail without faulting, and releasing them is itself where a
// driver faulted (2026-12-06 dump) - and wWinMain ends the process without its teardown.
void DeviceResources::HandleDeviceLost()
{
    g_anyDeviceLost.store(true, std::memory_order_relaxed);

    // Where the program was when the loss was NOTICED. The GPU runs behind the CPU, so the work
    // that hung was handed over earlier - usually within the last frame or two - but this is still
    // the frame it belonged to, and the log lines just above say what that frame first drew.
    LogDebugLayerMessages();

    const std::string crumb = RunLog::Read();
    RunLog::Line("device: the lost device 0x%p was on '%s'; the last step the program reported was %s",
                 static_cast<void*>(m_d3dDevice.Get()), m_adapterName.c_str(),
                 crumb.empty() ? "none yet" : crumb.c_str());

    RunLog::Line("device: not rebuilding - the program stops drawing and ends after the loss");
}

void DeviceResources::LogDebugLayerMessages()
{
    if (!m_infoQueue)
        return;

    const UINT64 dropped = m_infoQueue->GetNumMessagesDiscardedByMessageCountLimit();
    const UINT64 stored = m_infoQueue->GetNumStoredMessages();
    std::vector<char> buffer;
    for (UINT64 i = 0; i < stored; ++i)
    {
        SIZE_T length = 0;
        if (FAILED(m_infoQueue->GetMessage(i, nullptr, &length)) || length == 0)
            continue;
        buffer.resize(length);
        auto* message = reinterpret_cast<D3D11_MESSAGE*>(buffer.data());
        if (FAILED(m_infoQueue->GetMessage(i, message, &length)))
            continue;

        const int id = static_cast<int>(message->ID);
        auto it = std::find_if(m_debugMessageCounts.begin(), m_debugMessageCounts.end(),
                               [id](const auto& e) { return e.first == id; });
        if (it == m_debugMessageCounts.end())
            it = m_debugMessageCounts.insert(m_debugMessageCounts.end(), {id, 0});
        const int seen = ++it->second;

        // The same complaint every frame would bury everything else: five of each, then a note.
        // Corruption is always written - it is what precedes a removed device.
        const bool corruption = message->Severity == D3D11_MESSAGE_SEVERITY_CORRUPTION;
        const char* severity = corruption ? "CORRUPTION"
                               : message->Severity == D3D11_MESSAGE_SEVERITY_ERROR ? "ERROR"
                                                                                    : "warning";
        if (seen <= 5 || corruption)
            RunLog::Line("d3d debug: %s, message %d (seen %d time(s)), device 0x%p: %s", severity, id, seen,
                         static_cast<void*>(m_d3dDevice.Get()),
                         message->pDescription != nullptr ? message->pDescription : "");
        else if (seen == 6)
            RunLog::Line("d3d debug: message %d keeps coming - not written again", id);
    }
    m_infoQueue->ClearStoredMessages();
    if (dropped > 0)
        RunLog::Line("d3d debug: %llu message(s) were dropped because the queue was full",
                     static_cast<unsigned long long>(dropped));
}

bool DeviceResources::QueryVideoMemory(UINT64& localUsage, UINT64& localBudget,
                                       UINT64& sharedUsage) const noexcept
{
    if (!m_d3dDevice)
        return false;
    ComPtr<IDXGIDevice> dxgiDevice;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIAdapter3> adapter3;
    if (FAILED(m_d3dDevice.As(&dxgiDevice)) || FAILED(dxgiDevice->GetAdapter(adapter.GetAddressOf())) ||
        FAILED(adapter.As(&adapter3)))
        return false;
    DXGI_QUERY_VIDEO_MEMORY_INFO local{}, shared{};
    if (FAILED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &local)) ||
        FAILED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &shared)))
        return false;
    localUsage = local.CurrentUsage;
    localBudget = local.Budget;
    sharedUsage = shared.CurrentUsage;
    return true;
}

// Present the contents of the swap chain to the screen.
void DeviceResources::Present()
{
    LogDebugLayerMessages();

    HRESULT hr = E_FAIL;
    if (m_options & c_AllowTearing)
    {
        // Recommended to always use tearing if supported when using a sync interval of 0.
        hr = m_swapChain->Present(0, DXGI_PRESENT_ALLOW_TEARING);
    }
    else
    {
        // VSync: sync interval 1 blocks until next VSync; 0 presents immediately.
        hr = m_swapChain->Present(m_vsyncEnabled ? 1 : 0, 0);
    }

    // Discard the contents of the render target.
    // This is a valid operation only when the existing contents will be entirely
    // overwritten. If dirty or scroll rects are used, this call should be removed.
    m_d3dContext->DiscardView(m_d3dRenderTargetView.Get());
    m_d3dContext->DiscardView(m_d3dPickingRenderTargetView.Get());

    if (m_d3dDepthStencilView)
    {
        // Discard the contents of the depth stencil.
        m_d3dContext->DiscardView(m_d3dDepthStencilView.Get());
    }

    // If the device was removed either by a disconnection or a driver upgrade, we
    // must recreate all device resources.
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
    {
#ifdef _DEBUG
        char buff[64] = {};
        sprintf_s(buff, "Device Lost on Present: Reason code 0x%08X\n",
                  static_cast<unsigned int>(
                    (hr == DXGI_ERROR_DEVICE_REMOVED) ? m_d3dDevice->GetDeviceRemovedReason() : hr));
        OutputDebugStringA(buff);
#endif
        RunLog::Line("device: *** LOST while presenting *** result 0x%08X, reason 0x%08X - the"
                     " program will restart",
                     static_cast<unsigned>(hr),
                     static_cast<unsigned>((hr == DXGI_ERROR_DEVICE_REMOVED)
                                               ? m_d3dDevice->GetDeviceRemovedReason()
                                               : hr));
        HandleDeviceLost();
    }
    else
    {
        ThrowIfFailed(hr);

        if (! m_dxgiFactory->IsCurrent())
        {
            UpdateColorSpace();
        }
    }
}

void DX::DeviceResources::CreateReflectionResources(UINT width, UINT height)
{
    // Skip recreation if dimensions haven't changed and resources exist
    if (width == m_reflectionWidth && height == m_reflectionHeight && m_reflectionRTV)
        return;

    // Reset existing resources
    m_reflectionRTV.Reset();
    m_reflectionSRV.Reset();
    m_reflectionRenderTarget.Reset();
    m_reflectionDepthStencil.Reset();
    m_reflectionDepthStencilView.Reset();
    m_d3dContext->Flush();

    m_reflectionWidth = width;
    m_reflectionHeight = height;

    // Setup the texture description for the reflection render target
    D3D11_TEXTURE2D_DESC reflectionDesc = {};
    reflectionDesc.Width = width;
    reflectionDesc.Height = height;
    reflectionDesc.MipLevels = 1;
    reflectionDesc.ArraySize = 1;
    reflectionDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM; // Or any format suitable for your reflection texture
    reflectionDesc.SampleDesc.Count = 1; // Adjust if using MSAA
    reflectionDesc.SampleDesc.Quality = 0;
    reflectionDesc.Usage = D3D11_USAGE_DEFAULT;
    reflectionDesc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    reflectionDesc.CPUAccessFlags = 0;
    reflectionDesc.MiscFlags = 0;

    // Create the reflection render target texture
    DX::ThrowIfFailed(
        m_d3dDevice->CreateTexture2D(&reflectionDesc, nullptr, m_reflectionRenderTarget.GetAddressOf())
    );

    // Create the render target view for the reflection texture
    DX::ThrowIfFailed(
        m_d3dDevice->CreateRenderTargetView(m_reflectionRenderTarget.Get(), nullptr, m_reflectionRTV.GetAddressOf())
    );

    // Create the shader resource view for the reflection texture
    DX::ThrowIfFailed(
        m_d3dDevice->CreateShaderResourceView(m_reflectionRenderTarget.Get(), nullptr, m_reflectionSRV.GetAddressOf())
    );

    // Setup the depth stencil texture description
    D3D11_TEXTURE2D_DESC depthStencilDesc = {};
    depthStencilDesc.Width = width;
    depthStencilDesc.Height = height;
    depthStencilDesc.MipLevels = 1;
    depthStencilDesc.ArraySize = 1;
    depthStencilDesc.Format = DXGI_FORMAT_D24_UNORM_S8_UINT; // Common depth stencil format
    depthStencilDesc.SampleDesc.Count = 1; // Ensure this matches your render target's sample count
    depthStencilDesc.SampleDesc.Quality = 0;
    depthStencilDesc.Usage = D3D11_USAGE_DEFAULT;
    depthStencilDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL;
    depthStencilDesc.CPUAccessFlags = 0;
    depthStencilDesc.MiscFlags = 0;

    // Create the depth stencil texture
    DX::ThrowIfFailed(
        m_d3dDevice->CreateTexture2D(&depthStencilDesc, nullptr, m_reflectionDepthStencil.GetAddressOf())
    );

    // Create the depth stencil view
    DX::ThrowIfFailed(
        m_d3dDevice->CreateDepthStencilView(m_reflectionDepthStencil.Get(), nullptr, m_reflectionDepthStencilView.GetAddressOf())
    );

    // Setup the viewport for rendering reflection
    m_reflectionViewport.Width = static_cast<float>(width);
    m_reflectionViewport.Height = static_cast<float>(height);
    m_reflectionViewport.MinDepth = 0.0f;
    m_reflectionViewport.MaxDepth = 1.0f;
    m_reflectionViewport.TopLeftX = 0;
    m_reflectionViewport.TopLeftY = 0;
}


void DeviceResources::CreateShadowResources(UINT shadowMapWidth, UINT shadowMapHeight)
{
    // Skip recreation if dimensions haven't changed and resources exist
    if (shadowMapWidth == m_shadowWidth && shadowMapHeight == m_shadowHeight && m_shadowMap)
        return;

    m_shadowMap.Reset();
    m_shadowMapSRV.Reset();
    m_shadowMapDSV.Reset();
    m_d3dContext->Flush();

    m_shadowWidth = shadowMapWidth;
    m_shadowHeight = shadowMapHeight;

    // Shadow map texture description
    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = shadowMapWidth;
    texDesc.Height = shadowMapHeight;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R32_TYPELESS; // Format that supports depth stencil
    texDesc.SampleDesc.Count = 1;
    texDesc.SampleDesc.Quality = 0;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
    texDesc.CPUAccessFlags = 0;
    texDesc.MiscFlags = 0;

    // Create the texture for the shadow map
    ThrowIfFailed(m_d3dDevice->CreateTexture2D(&texDesc, nullptr, m_shadowMap.GetAddressOf()));

    // Create the depth stencil view for the shadow map
    D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc = {};
    dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
    dsvDesc.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
    dsvDesc.Texture2D.MipSlice = 0;
    ThrowIfFailed(m_d3dDevice->CreateDepthStencilView(m_shadowMap.Get(), &dsvDesc, m_shadowMapDSV.GetAddressOf()));

    // Create the shader resource view for the shadow map
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MostDetailedMip = 0;
    srvDesc.Texture2D.MipLevels = 1;
    ThrowIfFailed(m_d3dDevice->CreateShaderResourceView(m_shadowMap.Get(), &srvDesc, m_shadowMapSRV.GetAddressOf()));

    // Setup the viewport for rendering the shadow map
    m_shadowViewport.Width = static_cast<float>(shadowMapWidth);
    m_shadowViewport.Height = static_cast<float>(shadowMapHeight);
    m_shadowViewport.MinDepth = 0.0f;
    m_shadowViewport.MaxDepth = 1.0f;
    m_shadowViewport.TopLeftX = 0.0f;
    m_shadowViewport.TopLeftY = 0.0f;
}

void DeviceResources::CreateFactory()
{
#if defined(_DEBUG) && (_WIN32_WINNT >= 0x0603 /*_WIN32_WINNT_WINBLUE*/)
    bool debugDXGI = false;
    {
        ComPtr<IDXGIInfoQueue> dxgiInfoQueue;
        if (SUCCEEDED(DXGIGetDebugInterface1(0, IID_PPV_ARGS(dxgiInfoQueue.GetAddressOf()))))
        {
            debugDXGI = true;

            ThrowIfFailed(CreateDXGIFactory2(DXGI_CREATE_FACTORY_DEBUG,
                                             IID_PPV_ARGS(m_dxgiFactory.ReleaseAndGetAddressOf())));

            dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_ERROR, true);
            dxgiInfoQueue->SetBreakOnSeverity(DXGI_DEBUG_ALL, DXGI_INFO_QUEUE_MESSAGE_SEVERITY_CORRUPTION,
                                              true);

            DXGI_INFO_QUEUE_MESSAGE_ID hide[] = {
              80 /* IDXGISwapChain::GetContainingOutput: The swapchain's adapter does not control the output on which the swapchain's window resides. */
              ,
            };
            DXGI_INFO_QUEUE_FILTER filter = {};
            filter.DenyList.NumIDs = static_cast<UINT>(std::size(hide));
            filter.DenyList.pIDList = hide;
            dxgiInfoQueue->AddStorageFilterEntries(DXGI_DEBUG_DXGI, &filter);
        }
    }

    if (! debugDXGI)
#endif

        ThrowIfFailed(CreateDXGIFactory1(IID_PPV_ARGS(m_dxgiFactory.ReleaseAndGetAddressOf())));
}

// This method acquires the first available hardware adapter.
// If no such adapter can be found, *ppAdapter will be set to nullptr.
void DeviceResources::GetHardwareAdapter(IDXGIAdapter1** ppAdapter)
{
    *ppAdapter = nullptr;

    ComPtr<IDXGIAdapter1> adapter;

    ComPtr<IDXGIFactory6> factory6;
    HRESULT hr = m_dxgiFactory.As(&factory6);
    if (SUCCEEDED(hr))
    {
        for (UINT adapterIndex = 0; SUCCEEDED(
               factory6->EnumAdapterByGpuPreference(adapterIndex, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
                                                    IID_PPV_ARGS(adapter.ReleaseAndGetAddressOf())));
             adapterIndex++)
        {
            DXGI_ADAPTER_DESC1 desc;
            ThrowIfFailed(adapter->GetDesc1(&desc));

            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            {
                // Don't select the Basic Render Driver adapter.
                continue;
            }

#ifdef _DEBUG
            wchar_t buff[256] = {};
            swprintf_s(buff, L"Direct3D Adapter (%u): VID:%04X, PID:%04X - %ls\n", adapterIndex,
                       desc.VendorId, desc.DeviceId, desc.Description);
            OutputDebugStringW(buff);
#endif

            break;
        }
    }

    if (! adapter)
    {
        for (UINT adapterIndex = 0;
             SUCCEEDED(m_dxgiFactory->EnumAdapters1(adapterIndex, adapter.ReleaseAndGetAddressOf()));
             adapterIndex++)
        {
            DXGI_ADAPTER_DESC1 desc;
            ThrowIfFailed(adapter->GetDesc1(&desc));

            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
            {
                // Don't select the Basic Render Driver adapter.
                continue;
            }

#ifdef _DEBUG
            wchar_t buff[256] = {};
            swprintf_s(buff, L"Direct3D Adapter (%u): VID:%04X, PID:%04X - %ls\n", adapterIndex,
                       desc.VendorId, desc.DeviceId, desc.Description);
            OutputDebugStringW(buff);
#endif

            break;
        }
    }

    *ppAdapter = adapter.Detach();
}

// Sets the color space for the swap chain in order to handle HDR output.
void DeviceResources::UpdateColorSpace()
{
    if (! m_dxgiFactory)
        return;

    if (! m_dxgiFactory->IsCurrent())
    {
        // Output information is cached on the DXGI Factory. If it is stale we need to create a new factory.
        CreateFactory();
    }

    DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;

    bool isDisplayHDR10 = false;

    if (m_swapChain)
    {
        // To detect HDR support, we will need to check the color space in the primary
        // DXGI output associated with the app at this point in time
        // (using window/display intersection).

        // Get the retangle bounds of the app window.
        RECT windowBounds;
        if (! GetWindowRect(m_window, &windowBounds))
            throw std::system_error(std::error_code(static_cast<int>(GetLastError()), std::system_category()),
                                    "GetWindowRect");

        const long ax1 = windowBounds.left;
        const long ay1 = windowBounds.top;
        const long ax2 = windowBounds.right;
        const long ay2 = windowBounds.bottom;

        ComPtr<IDXGIOutput> bestOutput;
        long bestIntersectArea = -1;

        ComPtr<IDXGIAdapter> adapter;
        for (UINT adapterIndex = 0;
             SUCCEEDED(m_dxgiFactory->EnumAdapters(adapterIndex, adapter.ReleaseAndGetAddressOf()));
             ++adapterIndex)
        {
            ComPtr<IDXGIOutput> output;
            for (UINT outputIndex = 0;
                 SUCCEEDED(adapter->EnumOutputs(outputIndex, output.ReleaseAndGetAddressOf())); ++outputIndex)
            {
                // Get the rectangle bounds of current output.
                DXGI_OUTPUT_DESC desc;
                ThrowIfFailed(output->GetDesc(&desc));
                const auto& r = desc.DesktopCoordinates;

                // Compute the intersection
                const long intersectArea =
                  ComputeIntersectionArea(ax1, ay1, ax2, ay2, r.left, r.top, r.right, r.bottom);
                if (intersectArea > bestIntersectArea)
                {
                    bestOutput.Swap(output);
                    bestIntersectArea = intersectArea;
                }
            }
        }

        if (bestOutput)
        {
            ComPtr<IDXGIOutput6> output6;
            if (SUCCEEDED(bestOutput.As(&output6)))
            {
                DXGI_OUTPUT_DESC1 desc;
                ThrowIfFailed(output6->GetDesc1(&desc));

                if (desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020)
                {
                    // Display output is HDR10.
                    isDisplayHDR10 = true;
                }
            }
        }
    }

    if ((m_options & c_EnableHDR) && isDisplayHDR10)
    {
        switch (m_backBufferFormat)
        {
        case DXGI_FORMAT_R10G10B10A2_UNORM:
            // The application creates the HDR10 signal.
            colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            break;

        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            // The system creates the HDR10 signal; application uses linear values.
            colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
            break;

        default:
            break;
        }
    }

    m_colorSpace = colorSpace;

    ComPtr<IDXGISwapChain3> swapChain3;
    if (m_swapChain && SUCCEEDED(m_swapChain.As(&swapChain3)))
    {
        UINT colorSpaceSupport = 0;
        if (SUCCEEDED(swapChain3->CheckColorSpaceSupport(colorSpace, &colorSpaceSupport)) &&
            (colorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT))
        {
            ThrowIfFailed(swapChain3->SetColorSpace1(colorSpace));
        }
    }
}
