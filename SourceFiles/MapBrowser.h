//
// MapBrowser.h
//

#pragma once

#include "DeviceResources.h"
#include "StepTimer.h"
#include "InputManager.h"
#include "Camera.h"
#include "DATManager.h"
#include "MapRenderer.h"
#include "ModelViewer/ModelViewer.h"
#include "AgentOverlay.h"
#include "MatchReplay.h"
#include "ReplayLibrary.h"
#include "ReplayWindow.h"
#include "FolderWatcher.h"
#include "Net/HttpClient.h"
#include "Net/MatchIndex.h"
#include "Net/CloudReplayProvider.h"
#include "Net/SyncEngine.h"
#include "Net/UpdateChecker.h"
#include <draw_extract_panel.h>

using namespace std::chrono;

// A basic MapBrowser implementation that creates a D3D11 device and
// provides a MapBrowser loop.
class MapBrowser final : public DX::IDeviceNotify
{
public:
    MapBrowser(InputManager* input_manager) noexcept(false);
    ~MapBrowser();

    MapBrowser(MapBrowser&&) = default;
    MapBrowser& operator=(MapBrowser&&) = default;

    MapBrowser(MapBrowser const&) = delete;
    MapBrowser& operator=(MapBrowser const&) = delete;

    // Initialization and management
    void Initialize(HWND window, int width, int height);

    // Basic MapBrowser loop
    void Tick();

    // After a graphics device was lost anywhere in the process: tell the user once, close the
    // Library window (which saves the settings and quits the loop) and draw nothing more. True
    // when the frame must stop here. wWinMain then restarts the program (g_restartAfterDeviceLoss).
    // Also called by wWinMain when an error escapes a frame after a loss.
    bool StopAfterDeviceLoss();

    // Applies persisted replay camera FOV to every open ReplayWindow (Settings / Preferences).
    static void NotifyReplayWindowsReplayCameraFovChanged();

    // IDeviceNotify
    void OnDeviceLost() override;
    void OnDeviceRestored() override;


    // Messages
    void OnActivated();
    void OnDeactivated();
    void OnSuspending();
    void OnResuming();
    void OnWindowMoved();
    void OnDisplayChange();
    void OnWindowSizeChanged(int width, int height);

    // Properties
    void GetDefaultSize(int& width, int& height) const noexcept;

private:
    int m_cachedPickingObjectId = -1;

    void Update(duration<double, std::milli> elapsed);
    void Render();

    void RenderWaterReflection();

    void RenderShadows();

    void Clear();
    void ClearOffscreen();
    void ClearShadow();
    void ClearReflection();

    void ShowErrorMessage();

    void CreateDeviceDependentResources();
    void CreateWindowSizeDependentResources();

    void DrawStopExtractionButton();
    void ProcessTextureExtraction(int index, const std::wstring& save_directory);

    // Texture Error Logging Helpers
    void OpenTextureErrorLog(const std::wstring& save_directory);
    void CloseTextureErrorLog();
    void WriteToTextureErrorLog(int mft_index, int file_hash, const std::wstring& error_message);


    // Device resources.
    std::unique_ptr<DX::DeviceResources> m_deviceResources;

    // Rendering loop timer.
    DX::StepTimer m_timer;

    int m_FPS_target = 60;
    std::chrono::time_point<std::chrono::high_resolution_clock> last_frame_time;

    // Used for resizing the offscreen buffer when extracting arbitrary sized render of map to png or dds (Extract Panel GUI)
    ExtractPanelInfo m_extract_panel_info;

    // Input manager
    InputManager* m_input_manager;

    std::map<int, std::unique_ptr<DATManager>> m_dat_managers;
    int m_dat_manager_to_show_in_dat_browser;

    std::set<uint32_t> m_mft_indices_to_extract;
    std::unordered_map<int, std::vector<int>> m_hash_index;
    bool m_hash_index_initialized = false;

    //Texture extraction state
    std::set<int> m_mft_indices_to_extract_textures;
    int m_total_textures_to_extract = 0;
    std::wofstream m_texture_error_log_file; // Log file stream
    bool m_is_texture_error_log_open; // Flag for log file state


    std::vector<std::vector<std::string>> m_csv_data;

    std::unique_ptr<MapRenderer> m_map_renderer;
    std::unique_ptr<AgentOverlay> m_agent_overlay;
    MatchReplay m_match_replay;
    ReplayLibrary m_replay_library;
    FolderWatcher m_folderWatcher;

    // Cloud storage system
    HttpClient m_httpClient;
    std::shared_ptr<MatchIndex> m_matchIndex;
    std::unique_ptr<CloudReplayProvider> m_cloudProvider;
    std::unique_ptr<SyncEngine> m_syncEngine;
    std::string m_cloudBucket;
    // A background library rescan was asked for by the sync (logged + filters refreshed on landing).
    bool m_syncRescanPending = false;

    // Update checker
    UpdateChecker m_updateChecker;

    // Set at startup when the previous run's update failed to install. Shown
    // once, then cleared.
    std::string m_pendingInstallError;

    std::string m_error_msg = "";
    bool m_show_error_msg = false;

    // Cloud match download-on-play state
    enum class PlayDownloadState { Idle, Downloading, Complete, Error };
    struct PlayDownloadCtx
    {
        std::atomic<PlayDownloadState> state{PlayDownloadState::Idle};
        std::atomic<uint64_t> bytesReceived{0};
        std::atomic<uint64_t> bytesTotal{0};
        std::thread thread;
        CloudReplayProvider::DownloadResult result;
        MatchMeta originalMatch;
        std::string errorMsg;
        bool openReplay = true;   // false: download only, for the Library's analysis tabs
    };
    PlayDownloadCtx m_playDl;
    void ProcessCloudDownloadResult();

    std::vector<std::unique_ptr<ReplayWindow>> m_replay_windows;
    void ProcessPendingReplayRequest();

    // Share links (UrlProtocol.h, SHARE_LINKS_PLAN.md section 4): the link waits in its slot
    // until gw.dat and the match index allow, then goes down the replay path above.
    void ProcessPendingLink();
    void FailPendingLink(const char* logReason, const char* toast);
    std::string m_linkAwaitingFolder;          // handed to the replay path, its window not up yet
    std::string m_linkAwaitingTitle;
    int         m_linkAwaitingMapId = 0;
    std::chrono::steady_clock::time_point m_linkAwaitingSince{};
    std::chrono::steady_clock::time_point m_linkWaitSince{};
    bool        m_linkWaiting = false;          // a link sits in the slot, waiting for gw.dat/index
    bool        m_linkReplaySeen = false;       // link-only start: its replay window has existed

    // DEV TOOL - attribute-solver batch. GWO_ATTR_BATCH names a text file of match folders;
    // each is opened in turn, closed once its attribute solve has run, then the app exits.
    struct AttrBatch
    {
        bool active = false;
        std::vector<std::string> folders;
        size_t next = 0;
        ReplayWindow* current = nullptr;
        std::chrono::steady_clock::time_point openedAt;
        bool mapPictures = false;   // GWO_MAP_PICTURES: done once the map picture is saved
    };
    AttrBatch m_attrBatch;
    void StartAttrBatchFromEnv();
    void LibraryShotSelfTest();   // DEV TOOL: GWO_LIBRARY_SHOT (MapBrowser.cpp)
    void ProcessAttrBatch();
    void TickReplayWindows();

    bool m_deviceLossHandled = false;

    // Every 10 s, the process's use of the graphics chip's memory into the run log: a line when it
    // moved by 32 MB or a minute has passed, and one more at a device loss.
    void LogVideoMemory(bool atLoss);
    std::chrono::steady_clock::time_point m_vramNextSample{};
    std::chrono::steady_clock::time_point m_vramLastLine{};
    UINT64 m_vramLastLogged = 0;
    UINT64 m_vramPeak = 0;

    static MapBrowser* s_activeInstance;
};

// Set by MapBrowser::StopAfterDeviceLoss when wWinMain should start a fresh copy of the program
// once the loop has ended.
inline bool g_restartAfterDeviceLoss = false;