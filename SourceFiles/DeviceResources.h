//
// DeviceResources.h - A wrapper for the Direct3D 11 device and swapchain
//

#pragma once

namespace DX
{
    // True once ANY graphics device of this process has been lost (HandleDeviceLost). A lost device
    // is not recovered in place: the renderers keep raw pointers to the device that is gone, so
    // MapBrowser stops drawing and restarts the program instead (MapBrowser::StopAfterDeviceLoss).
    bool AnyDeviceLost() noexcept;

    // Marks a loss that no Present noticed: a call failed with a device-removed code first.
    void NoteDeviceLost() noexcept;

    // True for the results a call returns once its device is gone.
    bool IsDeviceLossResult(HRESULT hr) noexcept;

    // Provides an interface for an application that owns DeviceResources to be notified of the device being lost or created.
    interface IDeviceNotify
    {
        virtual void OnDeviceLost() = 0;
        virtual void OnDeviceRestored() = 0;

    protected:
        ~IDeviceNotify() = default;
    };

    // Controls all the DirectX device resources.
    class DeviceResources
    {
    public:
        static constexpr unsigned int c_FlipPresent  = 0x1;
        static constexpr unsigned int c_AllowTearing = 0x2;
        static constexpr unsigned int c_EnableHDR    = 0x4;

        DeviceResources(DXGI_FORMAT backBufferFormat = DXGI_FORMAT_B8G8R8A8_UNORM,
                        DXGI_FORMAT depthBufferFormat = DXGI_FORMAT_D32_FLOAT,
                        UINT backBufferCount = 2,
                        D3D_FEATURE_LEVEL minFeatureLevel = D3D_FEATURE_LEVEL_10_0,
                        unsigned int flags = c_FlipPresent) noexcept;
        ~DeviceResources() = default;

        DeviceResources(DeviceResources&&) = default;
        DeviceResources& operator= (DeviceResources&&) = default;

        DeviceResources(DeviceResources const&) = delete;
        DeviceResources& operator= (DeviceResources const&) = delete;

        void CreateDeviceResources();
        void UpdateOffscreenResources(int width, int height, float aspecRatio, bool disableMsaa = false);
        void CreateWindowSizeDependentResources();
        void SetWindow(HWND window, int width, int height) noexcept;
        bool WindowSizeChanged(int width, int height);
        void HandleDeviceLost();
        void RegisterDeviceNotify(IDeviceNotify* deviceNotify) noexcept { m_deviceNotify = deviceNotify; }
        void Present();
        void SetVSyncEnabled(bool enabled) noexcept { m_vsyncEnabled = enabled; }
        void UpdateColorSpace();

        // Device Accessors.
        RECT GetOutputSize() const noexcept { return m_outputSize; }

        // Direct3D Accessors.
        auto                    GetD3DDevice() const noexcept           { return m_d3dDevice.Get(); }
        auto                    GetD3DDeviceContext() const noexcept    { return m_d3dContext.Get(); }
        auto                    GetSwapChain() const noexcept           { return m_swapChain.Get(); }
        auto                    GetDXGIFactory() const noexcept         { return m_dxgiFactory.Get(); }
        HWND                    GetWindow() const noexcept              { return m_window; }
        D3D_FEATURE_LEVEL       GetDeviceFeatureLevel() const noexcept  { return m_d3dFeatureLevel; }
        ID3D11Texture2D*        GetRenderTarget() const noexcept        { return m_renderTarget.Get(); }
        ID3D11Texture2D*        GetPickingRenderTarget() const noexcept        { return m_pickingRenderTarget.Get(); }
        ID3D11Texture2D*        GetPickingStagingTexture() const noexcept { return m_pickingStagingTexture.Get(); }
        ID3D11Texture2D*        GetPickingNonMsaaTexture() const noexcept { return m_pickingNonMsaaTexture.Get(); }
        ID3D11Texture2D*        GetOffscreenRenderTarget() const noexcept { return m_offscreenRenderTarget.Get(); }
        ID3D11Texture2D*        GetOffscreenNonMsaaRenderTarget() const noexcept { return m_offscreenNonMsaaTexture.Get(); }
        ID3D11Texture2D*        GetDepthStencil() const noexcept { return m_depthStencil.Get(); }
        ID3D11Texture2D*        GetOffscreenDepthStencil() const noexcept { return m_offscreenDepthStencil.Get(); }
        ID3D11RenderTargetView*	GetRenderTargetView() const noexcept    { return m_d3dRenderTargetView.Get(); }
        ID3D11RenderTargetView* GetPickingRenderTargetView() const noexcept { return m_d3dPickingRenderTargetView.Get(); }
        ID3D11RenderTargetView* GetOffscreenRenderTargetView() const noexcept { return m_d3dOffscreenRenderTargetView.Get(); }
        ID3D11DepthStencilView* GetDepthStencilView() const noexcept { return m_d3dDepthStencilView.Get(); }
        ID3D11DepthStencilView* GetOffscreenDepthStencilView() const noexcept { return m_d3dOffscreenDepthStencilView.Get(); }
        DXGI_FORMAT             GetBackBufferFormat() const noexcept    { return m_backBufferFormat; }
        DXGI_FORMAT             GetDepthBufferFormat() const noexcept   { return m_depthBufferFormat; }
        D3D11_VIEWPORT          GetScreenViewport() const noexcept      { return m_screenViewport; }
        D3D11_VIEWPORT          GetOffscreenViewport() const noexcept { return m_offscreenViewport; }
        UINT                    GetBackBufferCount() const noexcept     { return m_backBufferCount; }
        DXGI_COLOR_SPACE_TYPE   GetColorSpace() const noexcept          { return m_colorSpace; }
        unsigned int            GetDeviceOptions() const noexcept       { return m_options; }

        // Performance events
        void PIXBeginEvent(_In_z_ const wchar_t* name)
        {
            m_d3dAnnotation->BeginEvent(name);
        }

        void PIXEndEvent()
        {
            m_d3dAnnotation->EndEvent();
        }

        void PIXSetMarker(_In_z_ const wchar_t* name)
        {
            m_d3dAnnotation->SetMarker(name);
        }

        std::vector<std::pair<int, int>> GetMsaaLevels() {
            return m_mssa_levels;
        }

        int GetMsaaLevelIndex() {
            return m_current_mssa_level_index;
        }

        void SetMsaaLevel(int mssa_level_index) {
            if (mssa_level_index < m_mssa_levels.size()) {
                m_swapChain.Reset();
                m_current_mssa_level_index = mssa_level_index;
            }

            CreateWindowSizeDependentResources();
        }

        // Shadow map functions
        void CreateShadowResources(UINT shadowMapWidth, UINT shadowMapHeight);
        auto GetShadowMapDSV() const noexcept { return m_shadowMapDSV.Get(); }
        auto GetShadowMapSRV() const noexcept { return m_shadowMapSRV.Get(); }
        const D3D11_VIEWPORT& GetShadowViewport() const noexcept { return m_shadowViewport; }

        // Reflection functions
        void CreateReflectionResources(UINT width, UINT height);
        ID3D11ShaderResourceView* GetReflectionSRV() const noexcept { return m_reflectionSRV.Get(); }
        ID3D11RenderTargetView* GetReflectionRTV() const noexcept { return m_reflectionRTV.Get(); }
        ID3D11DepthStencilView* GetReflectionDSV() const noexcept { return m_reflectionDepthStencilView.Get(); }
        const D3D11_VIEWPORT& GetReflectionViewport() const noexcept { return m_reflectionViewport; }

        // The adapter the current device was created on, as its driver names it ("" before the first device).
        const std::string&      GetAdapterName() const noexcept         { return m_adapterName; }

        // What the whole process uses of that graphics chip's memory - its own (local) and the
        // system memory it borrows (shared) - and the budget Windows gives the process there.
        bool QueryVideoMemory(UINT64& localUsage, UINT64& localBudget, UINT64& sharedUsage) const noexcept;

        // GWO_D3D_DEBUG=1: the device is created with Direct3D's debug layer, and what it reports -
        // invalid calls, objects of another device, two threads in one context - goes into the run
        // log, at every Present and at a loss. Off by default: the layer costs speed.
        void LogDebugLayerMessages();

    private:
        void CreateFactory();
        void GetHardwareAdapter(IDXGIAdapter1** ppAdapter);

        // The graphics chip of the device this object created, as its driver names it.
        std::string                                         m_adapterName;

        // The debug layer's message queue (GWO_D3D_DEBUG), and how often each message id was seen.
        Microsoft::WRL::ComPtr<ID3D11InfoQueue>             m_infoQueue;
        std::vector<std::pair<int, int>>                    m_debugMessageCounts;

        // Direct3D objects.
        Microsoft::WRL::ComPtr<IDXGIFactory2>               m_dxgiFactory;
        Microsoft::WRL::ComPtr<ID3D11Device1>               m_d3dDevice;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext1>        m_d3dContext;
        Microsoft::WRL::ComPtr<IDXGISwapChain1>             m_swapChain;
        Microsoft::WRL::ComPtr<ID3DUserDefinedAnnotation>   m_d3dAnnotation;

        std::vector<std::pair<int, int>> m_mssa_levels; // pair(sampleCount, maxQualityLevel)
        int m_current_mssa_level_index = 0;

        // Direct3D rendering objects. Required for 3D.
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_renderTarget;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_depthStencil;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>  m_d3dRenderTargetView;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>  m_d3dDepthStencilView;
        D3D11_VIEWPORT                                  m_screenViewport;

        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_pickingRenderTarget;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_pickingStagingTexture;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_pickingNonMsaaTexture;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>  m_d3dPickingRenderTargetView;

        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_offscreenRenderTarget;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_offscreenStagingTexture;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_offscreenNonMsaaTexture;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>         m_offscreenDepthStencil;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>  m_d3dOffscreenRenderTargetView;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>  m_d3dOffscreenDepthStencilView;
        D3D11_VIEWPORT                                  m_offscreenViewport;

        // Shadow mapping resources
        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_shadowMap;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_shadowMapDSV;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_shadowMapSRV;
        D3D11_VIEWPORT m_shadowViewport;
        UINT m_shadowWidth = 0;
        UINT m_shadowHeight = 0;

        // Reflection rendering resources
        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_reflectionRenderTarget;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> m_reflectionDepthStencil;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_reflectionRTV;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_reflectionSRV;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>  m_reflectionDepthStencilView;
        D3D11_VIEWPORT m_reflectionViewport;
        UINT m_reflectionWidth = 0;
        UINT m_reflectionHeight = 0;

        // Direct3D properties.
        DXGI_FORMAT                                     m_backBufferFormat;
        DXGI_FORMAT                                     m_depthBufferFormat;
        UINT                                            m_backBufferCount;
        D3D_FEATURE_LEVEL                               m_d3dMinFeatureLevel;

        // Cached device properties.
        HWND                                            m_window;
        D3D_FEATURE_LEVEL                               m_d3dFeatureLevel;
        RECT                                            m_outputSize;

        // HDR Support
        DXGI_COLOR_SPACE_TYPE                           m_colorSpace;

        // DeviceResources options (see flags above)
        unsigned int                                    m_options;
        bool                                            m_vsyncEnabled = true;

        // The IDeviceNotify can be held directly as it owns the DeviceResources.
        IDeviceNotify*                                  m_deviceNotify;
    };
}
