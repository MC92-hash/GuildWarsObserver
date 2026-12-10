#pragma once

#include "build_config.h"   // GWO_DEVELOPER — gates the weapon diagnostics panel
#include "DeviceResources.h"
#include "StepTimer.h"
#include "InputManager.h"
#include "MapRenderer.h"
#include "DATManager.h"
#include "Terrain.h"
#include "ReplayMapData.h"
#include "ReplayLibrary.h"
#include "SeasonalEvents.h"
#include "GuildCapeCache.h"
#include "FFNA_MapFile.h"
#include "FFNA_ModelFile.h"
#include "AMAT_file.h"
#include "TextureCache.h"
#include "HeatmapData.h"
#include "CatapultLeverState.h"
#include "HeatmapRenderer.h"
#include "ProjectedAgentShadows.h"
#include "HeatmapMenu.h"
#include "AnnotationManager.h"
#include "FlagTimelineBuilder.h"
#include "Animation/AnimationController.h"
#include "Animation/AnimationClip.h"
#include "Animation/Skeleton.h"
#include "Animation/WeaponSocket.h"
#include "AnimatedMeshInstance.h"
#include "animation_state.h"
#include "Cache/AnimationDiscoveryCache.h"
#include "Cache/AnimationClipCache.h"
#include "ReplayPanelLayout.h"
#include "MatchLink.h"
#include <chrono>
#include <functional>
#include "BitmapFont.h"
#include "BattleLedger.h"
#include "AttributeDeducer.h"
#include "SkillCooldowns.h"
#include "HealthModel.h"
#include "EnergyModel.h"
#include "AdrenalineModel.h"
#include "FluxAllIn.h"
#include "DamageAttribution.h"
#include "EffectTimeline.h"
#include "LordAggressiveness.h"

namespace MatchStats { struct Inputs; }
#include "EchoSlots.h"
#include "ThieverySlots.h"
#include "OverheadFloaters.h"
#include "ScreenShake.h"
#include "CatapultDangerZone.h"
#include "SkillDatabase.h"
#include <string>
#include <map>
#include <memory>
#include <utility>
#include <variant>
#include <unordered_set>
#include <chrono>

class SpatialAudioEngine;
class SkillSoundTable;

// A recorded player's own character, built once at match load from the appearance snapshot the
// recorder wrote. Opaque here on purpose: this window holds one, asks it four questions and never
// looks inside. Everything it is lives in the module the project links against.
namespace PlayerVisuals { class Set; class ReplayWeapons; }
// The effects the game plays on an agent: opaque here for the same reason.
namespace AgentEffects { class Player; }
// The projectiles in flight: opaque here too.
namespace ReplayProjectiles { class State; }
// The prints characters leave on the ground: opaque too (private).
namespace Footprints { struct State; }
// The match's sounds - the recording's own and the scheduled ones: opaque too (private).
namespace ReplaySounds { class State; }
// A team's voice recording played beside the replay (ReplayWindow_Comms.cpp): opaque too.
namespace Comms { struct GameModel; struct LaneState; }
// GW's compass ground, baked once per map (ReplayWindow_Compass.h).
struct CompassGround;
// A match written while it is watched (LiveSource.h, ReplayWindow_Live.cpp).
class ILiveSource;
struct LiveAppended;
struct LiveSelectionRing;
// Opaque declaration: gives a complete type for storage without dragging xaudio2.h in here.
// The enumerators themselves are only named in the .cpp files that include SpatialAudioEngine.h.
enum class SoundLogCategory : uint8_t;

#include "ReplayHotkeys.h"
#include "ClipExport.h"

// ---------------------------------------------------------------------------
// Agent model slots
//
// An agent shows one model at a time, but a Dervish who uses an avatar form swaps model
// mid-match and back again. Both models are built up front and live in the mesh manager
// together; every per-agent model map (mesh ids, file hash, animation state, render status)
// is keyed by a slot rather than by the agent id, and each frame exactly one of an agent's
// slots is drawn. The base skin keeps the agent id as its key, so agents that never
// transform - which is all of them in most matches - are laid out exactly as before.
//
// Agent ids are the recording's own, below kSyntheticIdBase (1'000'000) for real agents and
// just above it for split incarnations; the bases here leave that whole range alone.
// ---------------------------------------------------------------------------

inline constexpr int kAvatarSlotBase = 100'000'000;
inline constexpr int kAvatarSlotSpan =  10'000'000;

inline int AvatarSlotKey(int agentId, uint32_t avatarModelId)
{
    return kAvatarSlotBase + static_cast<int>(avatarModelId) * kAvatarSlotSpan + agentId;
}

inline bool IsAvatarSlot(int slotKey) { return slotKey >= kAvatarSlotBase; }

// The agent a slot belongs to. Identity for a base slot.
inline int SlotOwnerAgentId(int slotKey)
{
    return IsAvatarSlot(slotKey) ? (slotKey - kAvatarSlotBase) % kAvatarSlotSpan : slotKey;
}

// The avatar model id a slot renders, 0 for a base slot.
inline uint32_t SlotAvatarModelId(int slotKey)
{
    return IsAvatarSlot(slotKey)
        ? static_cast<uint32_t>((slotKey - kAvatarSlotBase) / kAvatarSlotSpan)
        : 0u;
}

class ReplayWindow final : public DX::IDeviceNotify
{
public:
    static bool RegisterWindowClass(HINSTANCE hInstance);
    static ReplayWindow* Create(HINSTANCE hInstance, const MatchMeta& match, DATManager* sharedDatManager,
                                const std::unordered_map<int, std::vector<int>>& hashIndex);

    // The same object with no window, no device and no map: everything the analysis passes need
    // and nothing they do not.
    //
    // This exists because the whole analysis chain -- agent and StoC parsing, the combat log, the
    // max-HP breakpoint solve, the morale timelines, HealthModel::SolveArmour and finally
    // AttributeModel::SolveAll -- reads and writes plain data and never touches the renderer.
    // Only its HOUSING was graphical. `Create` is this plus InitWindow/InitGraphics/
    // InitLoadingOverlay, and those three are exactly what a batch export must not do.
    //
    // Drive it with TickHeadless() until AnalysisComplete(), then ExportAttributes().
    static ReplayWindow* CreateHeadless(const MatchMeta& match, DATManager* sharedDatManager,
                                        const std::unordered_map<int, std::vector<int>>& hashIndex);

    // A LIVE window (ReplayWindow_Live.cpp): no recording, the map `mapId`, and a source that writes
    // the match into the window's context while it plays (LiveSource.h). The scrub and playback
    // interface is hidden; the clock is the source's. `offscreen` = the self-test placement.
    static ReplayWindow* CreateLive(HINSTANCE hInstance, std::shared_ptr<ILiveSource> source, int mapId,
                                    DATManager* sharedDatManager,
                                    const std::unordered_map<int, std::vector<int>>& hashIndex,
                                    bool offscreen);
    bool IsLive() const { return m_liveMode; }

    // One analysis step. Same passes Tick() runs, stopping before anything that wants a device.
    void TickHeadless();

    // Every pass the attribute solve depends on has run.
    bool AnalysisComplete() const { return m_attributesDeduced; }

    // The parsers failed or the recording carries nothing to solve, so TickHeadless will never
    // reach AnalysisComplete and the caller should stop rather than spin.
    bool AnalysisStalled() const;

    // Write the solved builds as JSON, keyed by (party_id, player_number) from `infos.json`.
    // False when nothing was solved or the file could not be written.
    bool ExportAttributes(const std::filesystem::path& outPath) const;

    // Write the sealed Iris pack (the in-game HUD's data for this match, ReplayWindow_IrisPack.cpp).
    // False when the analysis left nothing to export or the file could not be written.
    bool ExportIrisPack(const std::filesystem::path& outPath) const;

    // The event timeline has been built (deaths, flag captures, morale boosts, victory...).
    // ... and the passes the match analysis also reads (flags, seeds, kits, catapults).
    bool TimelineBuilt() const { return m_timeline.computed && m_flagTimelineBuilt && m_bundleCarryBuilt; }

    // Write the match events the Library's analysis tabs read (match_analysis.json), with times
    // on the displayed match clock. False when the file could not be written.
    bool ExportMatchAnalysis(const std::filesystem::path& outPath) const;
    // The Library Stats tab's extra columns: the replay's models for MatchStats::Build
    // (ReplayWindow_MatchStats.cpp). MatchStats.h stays out of this header on purpose.
    void FillMatchStatsInputs(MatchStats::Inputs& in) const;
    // The Combat Log panel's entries as text (--export-combat-log), for checking them on the archive.
    bool CombatLogBuilt() const { return m_combatLogBuilt; }
    bool ExportCombatLogView(const std::filesystem::path& outPath);
    // The adrenaline model's per-player report (--export-adrenaline), for the audit of the archive.
    bool ExportAdrenaline(const std::filesystem::path& outPath);
    // The reconstructed flag, bundle and carry timelines as plain text, for diffing two builds
    // against the same recordings (--export-flag-timeline).
    bool FlagTimelinesBuilt() const { return m_flagTimelineBuilt && m_bundleCarryBuilt; }
    bool ExportFlagTimeline(const std::filesystem::path& outPath) const;
    // The pack's version-2 fields (deaths with killers, NPC deaths, skill bars and recharges, weapon sets,
    // damage/healing over time, bundles), appended to the open JSON object.
    void WriteIrisPackV2(std::ostringstream& js, const std::vector<int>& playerIds) const;

    ~ReplayWindow();

    ReplayWindow(const ReplayWindow&) = delete;
    ReplayWindow& operator=(const ReplayWindow&) = delete;

    void Tick();
    bool IsAlive() const { return m_alive; }
    // A clip export rendering its frames: the app's frame limit lets it run at full speed.
    bool IsExportingClip() const { return IsClipRendering(); }
    HWND GetHWND() const { return m_hwnd; }
    // MatchMeta::folder_name of the match it plays (share links find the open replay by it).
    const std::string& MatchFolder() const { return m_matchMeta.folder_name; }

    // Still building the map: the window is not interactive yet.
    bool IsLoading() const
    {
        return m_loadingPhase != LoadingPhase::Ready
            && m_loadingPhase != LoadingPhase::Error;
    }

    // DEV TOOL (GWO_ATTR_BATCH, see MapBrowser::ProcessAttrBatch): the batch closes a window
    // once its attribute solve has run, or once loading has failed.
    bool AttributesDeduced() const { return m_attributesDeduced; }
    bool LoadFailed() const { return m_loadingPhase == LoadingPhase::Error; }

    // DEV TOOL: set by the attribute batch so its windows open minimised without taking focus.
    static inline bool s_openWithoutFocus = false;
    // DEV TOOL (GWO_MAP_PICTURES): write map pictures here, the folder that ships them,
    // even when the map already has one.
    static inline std::filesystem::path s_mapPictureOutDir;

    // DEV TOOL (GWO_CLIP_SELFTEST, with GWO_ATTR_BATCH): each window the batch opens renders one
    // GIF clip through the real export path, without a dialog, and the batch waits for it. The
    // window opens off-screen at 1280x720 instead of minimised, so it has a view to capture.
    static inline std::wstring s_clipSelfTestPath;
    static inline float s_clipSelfTestAt = -1.f;   // clip start in replay seconds; < 0 = 40 % in
    bool ClipSelfTestDone() const { return s_clipSelfTestPath.empty() || m_clipSelfTestStage >= 4; }
    // GWO_SOUND_SELFTEST set: true once the match's sound schedule is built and counted (private).
    bool SoundSelfTestDone() const;
    // DEV TOOL (GWO_COMMS_SELFTEST, ReplayWindow_Comms.cpp): true once the comms self-test of this
    // window has reported (or when it is not running).
    bool CommsSelfTestDone() const;
    // DEV TOOL (GWO_TOUR_SHOT=<folder>, ReplayWindow_Tour.cpp): each window pictures the replay
    // tour's card and every step there, then reports done.
    static inline std::filesystem::path s_tourShotDir;
    bool TourShotDone() const { return s_tourShotDir.empty() || m_tourShotStage >= 99; }
    // DEV TOOL (GWO_CHARACTER_SHOT=<folder>[|<match seconds>[|<party slot>]], ReplayWindow_CharacterPanel.cpp):
    // each window pictures a character panel, then reports done.
    static inline std::filesystem::path s_characterShotDir;
    static inline float s_characterShotAt = 200.f;
    static inline int s_characterShotSlot = 1;
    bool CharacterShotDone() const { return s_characterShotDir.empty() || m_characterShotStage >= 99; }

    // IDeviceNotify
    void OnDeviceLost() override;
    void OnDeviceRestored() override;

    // Into the run log when a graphics device is lost: the match, the moment, playing or paused,
    // and every character panel portrait with its player and how long it has been open
    // (ReplayWindow_CharacterPortrait.cpp).
    void LogStateAtDeviceLoss() const;
    size_t OpenCharacterPortraits() const { return m_characterPortraits.size(); }

    void OnWindowSizeChanged(int width, int height);
    void OnDestroy();

    // Phase 2+ entry point
    void LoadReplayData(const std::filesystem::path& matchFolderPath);

    void ApplyReplayCameraFovFromSettings();

    bool IsUnresolvedHistoricalSkill(int skillId) const {
        return m_skillView.IsUnresolvedHistoricalId(skillId);
    }
    std::string GetSkillDisplayName(int skillId) const;

private:
    ReplayWindow() = default;

    bool InitWindow(HINSTANCE hInstance, const std::wstring& title);
    bool InitGraphics();
    bool InitLoadingOverlay();
    void InitImGui();
    void ShutdownImGui();

    // Phased map loading (one phase per Tick to keep window responsive)
    enum class LoadingPhase { Validate, Init, PropModels, PlaceProps, FadingOut, Ready, Error };

    void StepValidate();
    void StepLoadInit();
    void StepLoadPropModels();
    void StepPlaceProps();
    void ProgressiveAgentModelPump();

    void Update(double elapsedMs);
    void Render();
    void RenderLoadingScreen();
    void Clear();
    void DrawImGuiOverlay();
    void DrawAgentDataWindow();
    void DrawStoCWindow();
    void DrawAgentOverlay();
    // Whether an agent is on stage at t - the rules every view applies (fog and flags aside).
    bool AgentOnStageAt(int agentId, const AgentReplayData& ard, float t) const;
    void DrawAgentCylinders();
    void InitCylinderRenderer();
    void LoadAgentModels();
    void DrawAgentModels();
    void DrawAgentShadows();
    void RenderTerrainShadows();
    bool m_showTerrainShadows = true;
    bool m_showSilhouetteShadows = true;
    unsigned m_silhouetteShadowCount = 0;
    ProjectedAgentShadows m_agentShadows;
    std::vector<ProjectedAgentShadows::Caster> m_shadowCasters;
    bool m_showAgentShadows = true;
    bool m_originalShadowDistanceLimit = false;
    bool m_shadowInitAttempted = false;
    float m_shadowStrength = 0.45f; // Preview: original environment-color mapping remains unresolved.
    std::string m_shadowLoadError;
    void DrawMapCalibrationWindow();
    void DrawInterpolationWindow();
    void DrawTimelineController();

    // ---- Clip export: a looping GIF of a part of the screen over a time range (ReplayWindow_Clip.cpp)
    ClipExportState m_clip;
    int m_clipSelfTestStage = 0;
    double m_clipSelfTestReadyAt = 0.0;
    bool m_clipSelfTestShotPending = false;
    int m_tourShotStage = 0;            // GWO_TOUR_SHOT (ReplayWindow_Tour.cpp)
    double m_tourShotAt = 0.0;
    bool m_tourShotPending = false;
    std::filesystem::path m_tourShotPath;
    void ProcessTourShot();
    void SaveTourShot();
    int m_characterShotStage = 0;       // GWO_CHARACTER_SHOT (ReplayWindow_CharacterPanel.cpp)
    int m_characterShotUid = -1;
    double m_characterShotAt = 0.0;
    bool m_characterShotPending = false;
    std::filesystem::path m_characterShotPath;
    void ProcessCharacterShot();
    void SaveCharacterShot();
    // The replay tour's steps that put something on screen (ReplayWindow_Tour.cpp): done as the step
    // opens, undone as it closes, so the window is left as the viewer had it.
    void RegisterTourActions();
    bool TourAction(const char* action, bool start);
    static const char* TourKeyName(const char* id);
    struct TourSwitch { bool* flag = nullptr; bool was = false; };
    TourSwitch m_tourSwitches[2];       // a panel a step switched on; the party window under its meter
    int m_tourCharacterUid = 0;         // the character panel the step points at (0: none)
    bool m_tourCharacterOpened = false; // ...opened by the step, so closed with it
    bool m_tourDrawBarWas = false;
    void ProcessClipSelfTest();
    void SaveClipSelfTestShot();
    bool IsClipEditorOpen() const { return m_clip.phase != ClipExportState::Phase::Closed; }
    bool IsClipRendering() const { return m_clip.phase == ClipExportState::Phase::Rendering; }
    void ToggleClipEditor();
    void OpenClipEditor();
    void CloseClipEditor();
    void UpdateClipHotkeys(bool processActive);
    void UpdateClipPlayback();
    void DrawClipEditor();
    void DrawClipTimelineRange(float trackX, float trackW, float trackY, float trackH, float maxT);
    void DrawClipMiniTimeline();
    void RenderImGuiWithClipCapture(ImDrawData* drawData);
    void LoadClipSettings();
    void SaveClipSettings() const;
    bool ClipAgentScreenPos(int agentId, ImVec2& out) const;
    void UpdateClipFollow(float dt);
    void ClipBoxRect(ImVec2& mn, ImVec2& mx) const;
    void ClipOutputSize(int& boxW, int& boxH, int& outW, int& outH) const;
    double EstimateClipBytes(int fps, int scalePct, float seconds) const;
    float  ClipSpeed() const;   // match seconds per GIF second: the replay's speed, fixed while rendering
    std::pair<std::string, std::string> ClipGuildNameAndTag(int side) const;
    void DrawClipMatchTag(ImDrawList* dl, ImVec2 mn, ImVec2 mx) const;
    std::string ClipSuggestedFileName() const;
    void DrawClipBoxFrame(ImVec2 mn, ImVec2 mx);
    void DrawClipPanel();
    void DrawClipProgress();
    void DrawClipToast();
    void BeginClipSaveDialog();
    void PollClipSaveDialog();
    void StartClipExport(const std::wstring& path);
    void RestoreAfterClipRender();
    void AbortClipRender();
    void CaptureClipFrame();
    void FinishClipRender();
    void PollClipEncoder();

    void DrawShortcutPreferences();
    void DrawPartyWindows();
    void DrawMatchTimer();
    void DrawJumboMessages();
    void DrawMoraleBoostTimers();
    void DrawAssetInspectorWindow();

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);

    HWND m_hwnd = nullptr;
    bool m_alive = false;
    // No window, no device, no map. Set only by CreateHeadless; Tick() returns as soon as the
    // analysis passes are done rather than falling through to anything that draws.
    bool m_headless = false;
    // Wall-clock of the last time an analysis flag flipped, so a headless run can tell "still
    // parsing a big recording" from "stuck, and will be stuck forever".
    double m_headlessLastProgress = 0.0;
    int    m_headlessProgressMark = -1;

    // Edge detection for GetAsyncKeyState-based hotkey polling.
    // Indexed by ImGuiKey value; true = key was down last frame.
    bool m_prevKeyDown[ImGuiKey_NamedKey_COUNT] = {};
    bool HotkeyPressed(int imguiKey);  // returns true on rising edge

    std::unique_ptr<DX::DeviceResources> m_deviceResources;
    std::unique_ptr<InputManager> m_inputManager;
    std::unique_ptr<MapRenderer> m_mapRenderer;
    DX::StepTimer m_timer;

    DATManager* m_datManager = nullptr;
    const std::unordered_map<int, std::vector<int>>* m_hashIndex = nullptr;

    ReplayContext m_replayCtx;
    MatchMeta m_matchMeta;
    // GvG NPCs wear their Halloween disguises in matches played during the event.
    bool IsHalloweenMatch() const { return IsHalloweenDate(m_matchMeta.month, m_matchMeta.day); }
    SkillDatabaseView m_skillView;
    std::unique_ptr<Terrain> m_terrain;

    std::string m_errorMsg;

    // --- Loading state machine ---
    LoadingPhase m_loadingPhase = LoadingPhase::Validate;
    float m_loadProgress = 0.0f;

    // Intermediate state for phased loading (persists across Ticks)
    FFNA_MapFile m_mapFile;
    using ModelVariant = std::variant<FFNA_ModelFile>;
    std::vector<ModelVariant> m_propModelFiles;
    std::vector<uint32_t> m_propModelFileHashes;
    int m_propModelLoadIndex = 0;
    int m_propPlaceIndex = 0;
    int m_totalPropFilenames = 0;
    int m_totalPropInstances = 0;

    static constexpr int kPropModelBatchSize = 15;
    static constexpr int kPropPlaceBatchSize = 10;

    // Time-budgeted loading: process items until this per-frame budget is exceeded.
    // Replaces fixed batch caps for prop and agent GPU creation phases.
    static constexpr float kLoadFrameBudgetMs = 30.0f;

    // Per-phase timing instrumentation (measured durations in seconds)
    using LoadClock = std::chrono::steady_clock;
    LoadClock::time_point m_phaseStartTime;
    LoadClock::time_point m_totalLoadStartTime;
    bool m_totalLoadTimerStarted = false;
    struct LoadPhaseTiming {
        double validateSec  = 0.0;
        double initSec      = 0.0;
        double propModelSec = 0.0;
        double placePropSec = 0.0;
        double agentIOSec   = 0.0;
        double agentGPUSec  = 0.0;
        double totalSec     = 0.0;
        bool   placePropsLogged = false;
    };
    LoadPhaseTiming m_loadTiming;

    void SetupAnimatedProp(int propIndex, const FFNA_ModelFile& modelFile,
                           uint32_t modelFileHash,
                           const std::vector<Mesh>& meshes,
                           const std::vector<PerObjectCB>& perObjectCBs,
                           const std::vector<int>& meshIds,
                           const std::vector<std::vector<int>>& perMeshTexIds,
                           PixelShaderType pst,
                           uint32_t segmentHash,
                           size_t segmentFallbackIndex,
                           uint32_t animFileHash = 0,
                           const std::unordered_map<size_t, uint32_t>& submeshBoneOverride = {},
                           uint32_t loopStartUnits = 0, uint32_t loopEndUnits = 0,
                           const std::vector<int32_t>* boneParents = nullptr,
                           // A vertex without a group field reads as group 0, as in the client
                           // (see SetupDoorHingeMirror).
                           bool ungroupedAsGroupZero = false,
                           // The largest skeleton the clip parser accepts (ParseFA1). 256 unless a
                           // prop opts in (SetupDruidGate).
                           uint32_t maxClipBones = 256);

    // Druid's Isle base gates (0x2CA7 / 0x2CA1): stand closed, wither open on the recorded
    // door event (door type 30, posed by UpdateDoorAnimations). ReplayWindow_Props.cpp.
    void SetupDruidGate(int propIndex, const FFNA_ModelFile& modelFile, uint32_t modelFileHash,
                        const std::vector<Mesh>& meshes,
                        const std::vector<PerObjectCB>& perObjectCBs,
                        const std::vector<int>& meshIds,
                        const std::vector<std::vector<int>>& perMeshTexIds,
                        PixelShaderType pst);
    // Druid's Isle vine bridges (0x29FD): a bud until the bridge's own recorded vine-seed event,
    // then the model's grow (door types 26 / 27, posed by UpdateDoorAnimations). gamePos is the
    // prop's map position, for ResolveDruidBridges. ReplayWindow_Props.cpp.
    void SetupDruidBridge(int propIndex, const FFNA_ModelFile& modelFile, uint32_t modelFileHash,
                          const std::vector<Mesh>& meshes,
                          const std::vector<PerObjectCB>& perObjectCBs,
                          const std::vector<int>& meshIds,
                          const std::vector<std::vector<int>>& perMeshTexIds,
                          PixelShaderType pst, const DirectX::XMFLOAT3& gamePos);

    // Uncharted Isle double-gate setup. Locks the pillar/frame submesh (staticSubmesh)
    // static, animates the open segment (hash 0x303419C9), and drives the second leaf
    // from a mirrored copy of bone 0 so both leaves open symmetrically and meet at the
    // center. The static submesh index differs per model (0x3C163 -> 0, 0x32F3A -> 5).
    void SetupUnchartedMirrorDoor(int propIndex, const FFNA_ModelFile& modelFile,
                                  uint32_t modelFileHash,
                                  const std::vector<Mesh>& meshes,
                                  const std::vector<PerObjectCB>& perObjectCBs,
                                  const std::vector<int>& meshIds,
                                  const std::vector<std::vector<int>>& perMeshTexIds,
                                  PixelShaderType pst,
                                  uint8_t doorType,
                                  size_t staticSubmesh);

    // Uncharted Isle horizontal double-slide gates (0x32F0C, 0x336BB). The .dat only
    // slides the driver panel; the opposite panel's bones are authored fixed/partial.
    // Each (follower, driver) pair drives the follower bone's vertices from a mirrored
    // copy of the driver bone, so the two panels slide apart symmetrically. staticSubmeshes
    // are pinned to the bind pose (frame/pillars). A reflected pure translation preserves
    // winding, so no double-sided rendering is needed. Open segment hash 0x303419C9.
    void SetupUnchartedSlideDoor(int propIndex, const FFNA_ModelFile& modelFile,
                                 uint32_t modelFileHash,
                                 const std::vector<Mesh>& meshes,
                                 const std::vector<PerObjectCB>& perObjectCBs,
                                 const std::vector<int>& meshIds,
                                 const std::vector<std::vector<int>>& perMeshTexIds,
                                 PixelShaderType pst,
                                 uint8_t doorType,
                                 const std::vector<size_t>& staticSubmeshes,
                                 const std::vector<std::pair<uint32_t, uint32_t>>& mirrorFollowerToDriver);

    // Generic door where only part of the mesh animates: a vertex is pinned to the bind
    // pose if it belongs to a static submesh OR is skinned to a static bone; everything
    // else plays the open segment (hash 0x303419C9) normally. Used by Nomad's Isle doors.
    void SetupDoorPartialStatic(int propIndex, const FFNA_ModelFile& modelFile,
                                uint32_t modelFileHash,
                                const std::vector<Mesh>& meshes,
                                const std::vector<PerObjectCB>& perObjectCBs,
                                const std::vector<int>& meshIds,
                                const std::vector<std::vector<int>>& perMeshTexIds,
                                PixelShaderType pst,
                                uint8_t doorType,
                                const std::vector<size_t>& staticSubmeshes,
                                const std::vector<uint32_t>& staticBones,
                                bool lockRootPosition = false,
                                const std::vector<std::pair<uint32_t, uint32_t>>& boneRemap = {});

    // Hinged double-door where the .dat only swings one leaf. staticBones are pinned to
    // the bind pose (pillars/frame); mirrorBones' vertices are driven by a mirrored copy
    // of driverBone (reflected across the door's symmetry plane) so the second leaf swings
    // open symmetrically. The mirror plane is the midpoint of the two leaves' X-centroids,
    // and winding is reversed by the reflection (double-sided). Open segment hash 0x303419C9.
    //
    // driverRemapBones: bones whose vertices are re-skinned ONTO the driver bone so they
    // swing with it. Needed when the visible leaf geometry is rigged to a static bone but a
    // *different* bone carries the correct hinge swing (e.g. Isle of Solitude 0x33CD5, where
    // the panels sit on static bones 0/1 while bone 3 holds the swing). The driver-side
    // centroid used for the mirror plane is then taken from these remapped verts.
    void SetupDoorHingeMirror(int propIndex, const FFNA_ModelFile& modelFile,
                              uint32_t modelFileHash,
                              const std::vector<Mesh>& meshes,
                              const std::vector<PerObjectCB>& perObjectCBs,
                              const std::vector<int>& meshIds,
                              const std::vector<std::vector<int>>& perMeshTexIds,
                              PixelShaderType pst,
                              uint8_t doorType,
                              const std::vector<uint32_t>& staticBones,
                              uint32_t driverBone,
                              const std::vector<uint32_t>& mirrorBones,
                              const std::vector<size_t>& staticSubmeshes = {},
                              const std::vector<uint32_t>& driverRemapBones = {},
                              const std::vector<size_t>& hiddenSubmeshes = {},
                              const std::vector<uint32_t>& unlockedBones = {},
                              uint32_t openSegHash = 0x303419C9,
                              bool lockRoot = false,
                              uint32_t closeSegHash = 0,
                              const std::vector<uint32_t>& ctrlLockedBones = {},
                              int mirrorHingeBone = -1,
                              const std::vector<size_t>& mirrorSubmeshes = {},
                              // A vertex without a group field reads as group 0, as in the client.
                              // Off by default: every other door was tuned with those on bone 0.
                              bool ungroupedAsGroupZero = false);

    // Procedural double-hinge door for a broken rig: the two visible panels are rigged
    // to static bones (the .dat never swings them), so instead of borrowing another
    // bone's matrix we synthesize a pure hinge rotation about each panel's own vertical
    // edge, driven by the door's open progress and mirrored between the leaves. leftBones
    // / rightBones select which bones' vertices belong to each leaf; everything in
    // staticSubmeshes or staticBones is pinned. Open segment hash 0x303419C9.
    void SetupDoorProceduralDoubleHinge(int propIndex, const FFNA_ModelFile& modelFile,
                                        uint32_t modelFileHash,
                                        const std::vector<Mesh>& meshes,
                                        const std::vector<PerObjectCB>& perObjectCBs,
                                        const std::vector<int>& meshIds,
                                        const std::vector<std::vector<int>>& perMeshTexIds,
                                        PixelShaderType pst,
                                        uint8_t doorType,
                                        const std::vector<size_t>& staticSubmeshes,
                                        const std::vector<uint32_t>& staticBones,
                                        const std::vector<uint32_t>& leftBones,
                                        const std::vector<uint32_t>& rightBones,
                                        float openAngleDegrees,
                                        DirectX::XMFLOAT3 leftOffset = { 0.f, 0.f, 0.f },
                                        DirectX::XMFLOAT3 rightOffset = { 0.f, 0.f, 0.f });

    void UpdateDoorAnimations();

    // --- ImGui state ---
    bool m_imguiInitialized = false;
    ImGuiContext* m_imguiContext = nullptr;
    bool m_showAgentDataWindow = false;
    int  m_selectedAgentId = -1;
    float m_debugTimeline = 0.f;
    float m_scrubRightClickTime = 0.f;

    // --- Share links (ReplayWindow_ShareLink.cpp) ---
    // A view from a share link (ReplaySync::TakeView): applied once loaded; the follow camera
    // retries for a while when its agent has no position yet.
    MatchLink m_linkView;
    bool   m_linkViewPending = false;
    double m_linkViewSince = 0.0;       // ReplaySync::Now() when taken
    int    m_linkViewLogFrames = -1;    // frames left before the applied view is logged
    void   ApplyLinkView();
    MatchLink CurrentShareLink(float timelineT) const;
    void   CopyShareLink(float timelineT, bool fromStart = false);
    bool   m_shareMenuForced = false;   // DEV TOOL: the comms self-test holds the Share menu open for its picture
    // DEV TOOL: the play bar's buttons this frame (id, x0 y0 x1 y1), for the self-test to hover them.
    std::vector<std::pair<std::string, ImVec4>> m_playBarHot;
    void   DrawShareLinkMenuItems();

    // --- Spoiler-free mode (ReplayWindow_Spoilers.cpp, SpoilerFree.h) ---
    // While the match's result is hidden, every time axis runs to a fixed length (so the scrub bar
    // never shows the real one) and nothing is drawn past the furthest moment watched. Reaching the
    // Victory, or the end of the recording, reveals the match.
    float  m_spoilerSeenT = 0.f;               // the furthest moment reached, on the m_debugTimeline clock
    bool   m_spoilerWasHidden = false;         // last tick's answer: hidden from now restarts the horizon
    bool   SpoilersHidden() const;
    float  SpoilerAxisEnd(float maxT) const;   // maxT, or the fixed length while hidden
    float  SpoilerHorizon() const;             // FLT_MAX, or m_spoilerSeenT while hidden
    void   UpdateSpoilers();                   // every tick once loaded
    void   SpoilerToast(const char* text);     // the play bar's toast (the share link's)
    bool m_showParsedView = true;
    float m_agentListWidth = 220.f;
    std::vector<int> m_sortedAgentIds;
    std::vector<int> m_playerIds;
    std::vector<int> m_npcIds;
    std::vector<int> m_gadgetIds;
    std::vector<int> m_flagIds;
    std::vector<int> m_spiritIds;
    std::vector<int> m_itemIds;
    std::vector<int> m_unknownIds;
    bool m_agentsClassified    = false;
    bool m_replayTimeConsolidated = false;
    float m_displayTimeOffset  = 0.f;
    bool m_moveEventsBuilt     = false;
    bool m_modelChangesBuilt   = false;
    bool m_castIntervalsBuilt  = false;
    bool m_skillUseTimelineBuilt = false;
    bool m_knockdownIntervalsBuilt = false;
    bool m_maxHpSolved             = false;
    bool m_maxHpBreakpointSolved   = false;
    bool m_combatLogMaxHpFixed     = false;   // the attribution's per-packet maxima applied to the log
    bool m_armourSolved            = false;

    // Inputs the forward max-HP model needs from this window: the equipment stream, plus the
    // morale and shrine timelines, which live here rather than in the agent data. Built once and
    // cached, because ResolveMaxHp runs per agent per frame.
    HealthModel::Inputs BuildHealthModelInputs() const;
    HealthModel::Inputs m_healthInputs;
    bool m_healthInputsBuilt = false;

    // The spans a "+X maximum Health" skill with no duration held a player's pool up (private
    // HealthModel), found once with the armour solve. The armour solve writes its readings into
    // them and the attribute solve reads them back.
    HealthModel::SkillHealthSpans m_skillHealthSpans;

    // Each player's energy, calculated forward from the match start (EnergyModel, private). Built
    // lazily on first use and rebuilt once the attribute solve lands, the way the skill disables
    // are, because Expertise, Energy Storage and the skill ranks all feed it.
    EnergyModel::Inputs MakeEnergyInputs() const;   // what BuildEnergyTracks hands the model
    void BuildEnergyTracks() const;
    const EnergyModel::Track* EnergyTrackFor(int agentId) const;
    mutable std::unordered_map<int, EnergyModel::Track> m_energyTracks;
    mutable bool m_energyBuilt = false;
    mutable bool m_energyUsedAttributes = false;

    // Each player's adrenaline per skill slot, calculated forward from the match start
    // (AdrenalineModel, private). Built lazily like the energy tracks and rebuilt once the
    // attribute solve lands (rank-scaled skill gains read it).
    void BuildAdrenalineTracks() const;
    const AdrenalineModel::Track* AdrenalineTrackFor(int agentId) const;
    mutable std::unordered_map<int, AdrenalineModel::Track> m_adrenalineTracks;
    mutable bool m_adrenalineBuilt = false;
    mutable bool m_adrenalineUsedAttributes = false;
    // The client's flame effect over a charging slot (multiply blend), and the tooltip line.
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_adrenalineMultiplyBlend;
    ID3D11BlendState* AdrenalineMultiplyBlend();
    void DrawAdrenalineOverlay(ImDrawList* dl, int agentId, int skillId, ImVec2 tl, ImVec2 br, bool inUse);
    void DrawAdrenalineTooltipLine(int agentId, int skillId);

    // Which skill each damage and heal packet came from (DamageAttribution, private): one table
    // over the whole match, built once the skill-use timeline exists. The pops over the followed
    // player and over the PiP target both read it, so a hit shows the same icon in either.
    void BuildDamageAttribution() const;
    void AttributeGiftOfBattleHeals(const DamageAttribution::Inputs& in) const;   // [GIFT] the drop's flat heal
    const DamageAttribution::Table* DamageAttributionTable() const;
    void WriteCombatLogValueDump() const;   // GWO_DAMAGE_DEBUG: the combat log's damage and heal values
    mutable DamageAttribution::Table m_damageAttribution;
    mutable bool m_damageAttributionBuilt = false;
    mutable bool m_damageAttributionUsedAttributes = false;   // built with the solved ranks (rules read them)

    // The skill effects on each player and when each ends (EffectTimeline, private), from the
    // recording's visual effects, the casts, the combat packets and the attack-speed snapshots.
    // Rebuilt once when the attribute ranks arrive, like the energy tracks.
    void BuildEffectTimeline() const;
    void AddGiftOfBattleEffects(const EffectTimeline::Inputs& in) const;   // [GIFT] holders' effect, drop burning
    const EffectTimeline::Table* EffectTimelineTable() const;
    mutable EffectTimeline::Table m_effectTimeline;
    mutable bool m_effectTimelineBuilt = false;
    mutable bool m_effectTimelineUsedAttributes = false;
    mutable bool m_effectTimelineUsedFlags = false;   // built with the urn holds (item spell ends)

    // One floating number per damage or heal packet, as the client shows them: Mind Burn's second
    // packet, a weapon hit's vampiric part or an attack skill's armour-ignoring bonus is a number of
    // its own, never added to the hit beside it.
    struct DamagePop
    {
        float time      = 0.f;
        int   casterId  = 0;
        int   skillId   = 0;       // the icon, 0 for none
        bool  weaponHit = false;   // shown with the attack icon
        bool  heal      = false;
        float value     = 0.f;     // fraction of maximum health, negative for damage
        uint32_t maxHpFix = 0;     // the maximum the attribution read the packet against, 0 none
    };
    // The agent's pops in time order, built on first use per agent.
    const std::vector<DamagePop>& DamagePopsOn(int agentId) const;
    static std::string DamagePopLabel(const DamagePop& pop, uint32_t maxHp);
    // The maximum Health the followed player's numbers are read against (before the per-packet
    // correction), shared with the attribution so it sees the numbers the floaters show.
    uint32_t FloaterMaxHp(int agentId, float t) const;
    // The maximum one packet on `agentId` reads against: FloaterMaxHp, corrected for this packet
    // (MaxHpSolver CorrectMaxHpForWoundedPacket, with the effect timeline's Deep Wound).
    uint32_t PacketMaxHp(int agentId, float t, float fraction) const;
    // The pop's number over `agentId`, its victim: against FloaterMaxHp, or the attribution's fix.
    std::string FloaterPopLabel(int agentId, const DamagePop& pop) const;
    mutable std::unordered_map<int, std::vector<DamagePop>> m_damagePops;

    // Morale as a step function per player, folded once over the match. Both the health model and
    // the morale panel read it, so the rules exist in exactly one place; the panel used to carry
    // its own copy and the two disagreed about which deaths count.
    //
    // Mutable because the panel can draw before the load path reaches the fold, and asking a
    // const accessor to build its own cache is cheaper than ordering the two.
    // Character panels: one player's equipment laid out like the in-game inventory. Several can
    // be open at once because the question is nearly always comparative, so this is a list of
    // independent instances rather than a single visibility flag. `uid` keeps each window's ImGui
    // identity stable while its title follows whichever player it is pointed at.
    struct CharacterPanelInstance
    {
        int  uid     = 0;
        int  agentId = -1;
        bool open    = true;
        // [2026-09-30] What the last "To Wardrobe" said, and when, shown for a few seconds.
        std::string exportMessage;
        bool   exportOk = false;
        double exportAt = -100.0;
        // The weapon combinations table: the whole match or up to the playhead, and its order.
        bool weaponsWholeMatch = true;
        bool weaponsByDamage   = false;
    };
    std::vector<CharacterPanelInstance> m_characterPanels;
    int  m_nextCharacterPanelUid = 1;
    void OpenCharacterPanel(int agentId = -1);
    void DrawCharacterPanels();

    // The character itself, standing between the weapon sets and the armour: its own render
    // target, its own idle pose. The panel asks for it while it lays itself out and Render() draws
    // it before the interface, so what a panel shows is at most one frame old. See
    // ReplayWindow_CharacterPortrait.cpp.
    struct CharacterPortrait
    {
        int agentId = -1;
        int width = 0, height = 0;          // texels; the panel's rectangle times the supersample
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          color;
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   rtv;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
        Microsoft::WRL::ComPtr<ID3D11Texture2D>          depth;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   dsv;

        // The pose is the portrait's own: the replay's controller is doing whatever the player
        // was doing at this point of the match, and the panel wants him standing still.
        std::unique_ptr<GW::Animation::AnimationController> controller;
        uint32_t controllerModelHash = 0;   // the rig the controller was set up for
        uint32_t controllerHeldTypes = 0;   // the item types (main << 16 | off) its stance is for
        std::chrono::steady_clock::time_point lastTick{};
        std::chrono::steady_clock::time_point openedAt{};    // a panel first asked for it
        std::chrono::steady_clock::time_point agentSince{};  // it started showing this player
        int resizes = 0;                                     // its target rebuilt for a new size

        // His first weapon set, held when the recording has nothing in his hands at this moment.
        uint16_t fallbackMainId = 0, fallbackOffId = 0;

        float yaw = 0.f;                    // the user's drag, radians about the vertical
        bool  requested = false;            // a panel drew it this frame
        bool  rendered  = false;            // the texture holds a character
    };
    std::unordered_map<int, CharacterPortrait> m_characterPortraits;   // panel uid ->
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_portraitBlend;          // coverage into alpha
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_portraitCompositeBlend; // premultiplied, for ImGui
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_portraitGlowBlend;      // adds light, not coverage
    ImTextureID RequestCharacterPortrait(int panelUid, int agentId, int width, int height,
                                         uint16_t fallbackMainId, uint16_t fallbackOffId);
    void DrawCharacterPortraitImage(ImDrawList* dl, ImTextureID tex, ImVec2 tl, ImVec2 br);
    static void SetPortraitCompositeBlend(const ImDrawList*, const ImDrawCmd* cmd);
    void RenderCharacterPortraits();
    void ReleaseCharacterPortraits();

    mutable std::unordered_map<int, std::vector<std::pair<float, int>>> m_moraleTimeline;
    mutable std::unordered_map<int, std::vector<float>> m_moraleDeaths; // by agent, signet backfires removed
    mutable std::unordered_map<int, std::vector<float>> m_moraleBoosts; // by team id
    mutable std::vector<std::pair<float, int>> m_moraleTeamSum[2];     // players' summed morale, [0] = team 1
    mutable bool m_moraleTimelineBuilt = false;

    // Skill cooldowns and disables (ReplayWindow_SkillCooldowns.cpp): one model behind every skill bar.
    mutable std::unordered_map<int, std::vector<SkillDisable>>  m_skillDisables;   // by the agent disabled
    mutable std::unordered_map<int, std::vector<RechargeReset>> m_rechargeResets;  // by the agent recharged
    mutable std::unordered_map<int, EchoSlots::Agent>          m_echoSlots;       // Echo / Arcane Echo copies, by player
    mutable ThieverySlots::Table                               m_thievery;        // Arcane Thievery / Larceny / Simple Thievery steals
    mutable bool m_skillDisablesBuilt = false;
    mutable bool m_skillDisablesUsedAttributes = false;  // rebuilt once the attribute ranks are solved
    void  BuildSkillDisables() const;
    int   AttributeRankFor(int agentId, int attribute) const;
    float SkillSecondsAtRank(int skillId, int userAgentId, int rangeIndex, float fixed, float usedAt) const;
    // The ranks a skill read for its user at `usedAt` (Weakness and attribute boosts applied):
    // `best` is the one shown (SkillSecondsAtRank), [lo, hi] what the solve allows - the budget's
    // bounds, or 0..16, where it observed nothing.
    struct RankBand { int lo = 0, hi = 16, best = 12; bool solved = false; };
    RankBand SkillRankBandAt(int skillId, int userAgentId, float usedAt) const;
    // The index-th "A...B second" range of the skill read at the band's two ends.
    bool  SkillSecondsBand(int skillId, int userAgentId, int rangeIndex, float usedAt, float& lo, float& hi) const;
    std::shared_ptr<const AttributeModel::AttributeBoosts> m_attrBoosts;   // built with the solve
    const AttributeModel::AttributeRange* SkillRankAt(int skillId, int userAgentId, float usedAt,
                                                      int* attribute = nullptr) const;
    void  WriteSkillRankDebug(const std::string& path) const;   // GWO_ATTR_DEBUG
    void  WriteInterruptDebug(const std::string& path) const;   // GWO_ATTR_DEBUG
    void  WriteCooldownDebug(const std::string& path) const;    // GWO_ATTR_DEBUG
    std::vector<SkillCooldownState> ComputeSkillCooldowns(const AgentReplayData& ard,
                                                          const std::vector<int>& skillIds, float t) const;
    void BuildMoraleTimelines() const;
    int  MoralePercentAtTime(const AgentReplayData& ard, float t) const;

    // --- Combat Log ---
    bool m_showCombatLog     = false;
    bool m_combatLogBuilt    = false;
    std::vector<CombatLogRow> m_combatLog;   // raw rows: the attribute solver, max HP, Iris and Skill Analytics read them

    // What the panel shows: one entry per thing that happened, built from the cast history (the
    // cast bars' own outcome), the damage attribution (each number's skill) and the interrupt
    // causes (who interrupted). m_combatLog is left as it is for its other readers.
    enum class CombatLogKind : uint8_t { Cast, Damage, Heal, Interrupt, Cancel, Death, Jumbo };
    struct CombatLogHit
    {
        int   targetId = 0;
        int   amount   = 0;      // Health, 0 when the victim's maximum is unknown
        float pct      = 0.f;    // fraction of maximum Health, always positive
        int   bonus    = 0;      // of `amount`, the Divine Favor bonus heal
    };
    struct CombatLogEntry
    {
        float time      = 0.f;   // when it happened (a cast: when it completed)
        float start     = 0.f;   // where a click seeks to (a cast: its start)
        CombatLogKind kind = CombatLogKind::Cast;
        int   sourceId  = 0;     // caster / attacker / interrupter (0 unknown) / the agent who died
        int   targetId  = 0;     // 0 or the source himself for an untargeted use; Interrupt: the victim
        int   skillId   = 0;     // Interrupt: the interrupter's skill
        bool  fromCast  = false; // Damage / Heal carried by a cast of `skillId`
        bool  weaponHit = false;
        std::vector<CombatLogHit> hits;
        int   cutSkillId = 0;    // Interrupt: the cast cut short, 0 for an attack or unknown action
        bool  knockdown  = false;// Interrupt: a knockdown stopped it
        int   repeat     = 1;    // Cancel: the same skill cancelled N times in a row
        bool  feint      = false;// Cancel: an enemy interrupt was on its way (a fake cast)
        int   threatId   = 0, threatSkillId = 0;
        int   jumboTeam  = 0;
        std::string jumbo;
    };
    std::vector<CombatLogEntry> m_combatLogView;
    bool m_combatLogViewBuilt = false;
    bool m_combatLogViewUsedAttributes = false;
    std::unordered_set<int> m_clExpanded;    // group entries opened to their targets
    void BuildCombatLogView();

    bool m_clFilterDamage     = true;
    bool m_clFilterHeals      = true;
    bool m_clFilterSkills     = true;
    bool m_clFilterInterrupt  = true;
    bool m_clFilterDeaths     = true;    // deaths and objectives
    bool m_clShowCancels      = false;   // the Cancels pill: every cancel (fake casts also show under Interrupts)
    int  m_clTeamFilter       = 0;       // 0 both, 1 blue, 2 red
    bool m_clFollowCamera     = false;   // only entries involving the followed player
    int  m_clFilterPlayerId   = -1;
    bool m_clAutoScroll       = true;
    int  m_clSelectedRowIdx   = -1;
    bool m_clScrollToSelected = false;

    // --- Attribute Model ---
    bool m_attributesDeduced = false;
    std::unordered_map<int, AttributeModel::PlayerBuild> m_attrProfiles;

    // The eight skills the match index lists for a player, which the evidence providers need to
    // ask "which skill on this bar could have paid this out?".
    std::vector<int> SkillBarForAgent(int agentId) const;

    // Writes the whole solve to %TEMP% when GWO_ATTR_DEBUG is set. There is no UI for the
    // evidence yet, and a model nobody can inspect is a model nobody can correct.
    void WriteAttributeDebugDump() const;

    // Skill name filter (multi-select with autocomplete)
    char m_clSkillSearchBuf[128] = {};
    bool m_clSkillSearchFocused  = false;
    std::vector<int> m_clFilterSkillIds;
    std::unordered_set<int> m_clFilterSkillSet;

    void DrawCombatLog();

    // Skill icon index: skill_id → full file path (populated once from Textures/Skill_Icons)
    std::unordered_map<int, std::string> m_skillIconIndex;
    bool m_skillIconIndexBuilt = false;
    void EnsureSkillIconIndex();
    std::unordered_map<int, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> m_skillIconCache;

    // --- Flag Timeline (from FlagTimelineBuilder) ---
    // Which item ids are flags at which point in the match. Built before agents
    // are split, since the split depends on telling flags from map bundles.
    FlagItemRegistry m_flagItems;
    // [GIFT] Parting Gift (December): the Gifts of Battle, built right after the agents are split, so
    // their windows are in m_flagItems before anything classifies an item. Empty in other months.
    std::vector<BundleTimeline> m_giftTimelines;
    FlagTimeline m_flagTimeline;
    bool m_flagTimelineBuilt = false;
    StandOwner m_obeliskLastOwner = StandOwner::Neutral;
    bool m_obeliskOwnerInitialized = false;
    StandOwner m_towerLastOwner = StandOwner::Neutral;
    bool m_towerOwnerInitialized = false;

    void BuildFlagTimeline();
    void DrawFlags();
    // The followed agent's green ground ring at pos (the overlay's agents and DrawFlags' lying items).
    void DrawFollowRing(ImDrawList* dl, DirectX::XMMATRIX viewProj, float vpW, float vpH, const DirectX::XMFLOAT3& pos);

    // [FLAG-2] A CARRYABLE LYING IN THE WORLD - a team's flag at its base or where a carrier dropped it, a vine
    // seed or a repair kit at its spawn or dropped - as one span of the flag timeline. Close up it is drawn as its
    // own model, still, standing on the item view's ground pose, with the client's ground-item sparkle on it
    // (StepAgentEffects, file 23098 - Gw.exe item view 0x7FE130); past the agents' LOD distance it is the icon
    // again, without the sparkle. Clicking it follows it, as a click on a gadget does.
    struct GroundItemSpan
    {
        int      owner = 0;                  // 0/1 the m_flagTimeline.teams flag, 2 + i m_flagTimeline.bundles[i],
                                             // kGiftGroundOwnerBase + slot a Gift of Battle
        int      gift = -1;                  // [GIFT] the m_flagTimeline.gifts index, -1 for a flag or bundle
        uint32_t modelFileId = 0;            // the item's model
        float    start = 0.f, end = 0.f;     // timeline seconds, [start, end)
        float    x = 0.f, y = 0.f, z = 0.f;  // recorded game position
        uint16_t colourWord = 0;             // a flag's old packed colour word (0 for a bundle)
        int      worldAgentId = -1;          // the lying item's agent, when the timeline knows it
    };
    // Two flags, room for the map's bundles, then [GIFT] slots for the Gifts of Battle lying at once
    // (a slot holds one lying gift at a time; the end of a match can drop one per corpse together).
    static constexpr int kGiftGroundOwnerBase = 2 + 8;
    static constexpr int kGiftGroundSlots     = 16;
    static constexpr int kGroundItemOwners    = kGiftGroundOwnerBase + kGiftGroundSlots;
    std::vector<GroundItemSpan> m_groundItemSpans;
    void BuildGroundItemSpans();
    void AddGiftGroundSpans();
    // The span of `owner`'s item lying in the world at `t`, or null when it is carried, spent or on a stand.
    const GroundItemSpan* GroundItemSpanAt(int owner, float t) const;
    // Fog of war on a lying item, as DrawFlags rules it: false when it is hidden outright, else its alpha.
    bool GroundItemVisible(const GroundItemSpan& span, float& alpha) const;
    // Where the lying item stands in render space: the model, its sparkle and the click share it.
    DirectX::XMFLOAT3 GroundItemRenderPos(const GroundItemSpan& span) const;
    // Within the distance the agents keep their 3D models at (m_uiLayout.lodDotDist) of the current camera.
    bool GroundItemClose(const DirectX::XMFLOAT3& at) const;
    // The item view's ground pose of a model (segment 0x303E5306 of its own clip), read once per model.
    const DirectX::XMFLOAT4X4& GroundItemPose(uint32_t modelFileId);
    std::unordered_map<uint32_t, DirectX::XMFLOAT4X4> m_groundItemPoses;
    // The agent a click on the lying item follows.
    int GroundItemAgent(const GroundItemSpan& span, float t) const;
    bool GroundItemAgentLying(int agent, float t) const;   // agent is a flag, seed or kit lying at t
    // Which owners' lying items the main view drew as a model this frame; DrawFlags keeps the icon otherwise.
    bool m_groundItemModelDrawn[kGroundItemOwners] = {};
    bool m_groundItemModelDrawnPip[kGroundItemOwners] = {};   // ...and the split view, for its own overlay
    void DrawGroundItemModels(bool secondaryView);   // the bundles here; the flags by the private module below
    void DrawGroundFlagModels(bool secondaryView);   // private module: the flags, composed for their dye

    // --- Flag event messages (displayed below timer) ---
    struct FlagEventMessage {
        float time = 0.f;
        std::string playerName;
        int playerTeam = 0;    // 0=blue, 1=red
        int flagTeam   = 0;    // 0=blue, 1=red
        FlagTimelineEventType eventType = FlagTimelineEventType::Spawn;
        int standAgentId = -1; // which stand for Stick events (-1 = tower, else obelisk)
        // Repair kits and vine seeds belong to no team, so the flag fields above
        // say nothing about them and the wording comes from this instead.
        BundleType bundleType = BundleType::Unknown;
    };
    std::vector<FlagEventMessage> m_flagMessages;
    void BuildFlagMessages();
    void DrawFlagEventMessages();

    // --- Flag debug panel ---
    bool m_showFlagDebugWindow = false;
    void DrawFlagDebugWindow();

    // --- Asset Inspector / Blacklist ---
    bool m_showAssetInspector = false;
    bool m_assetSelectionEnabled = false;
    int  m_pickedPropIndex = -1;
    int  m_hoveredPropMeshId = -1;
    std::unordered_map<int, uint32_t> m_meshIdToPropIndex;
    void SetPickedProp(int newPropIndex);
    void SetPropHighlight(int propIndex, uint32_t state);
    void SetPropAlpha(int propIndex, float alpha);

    // --- Bundle carry tracking (repair kits, vine seeds) ---
    struct LeverCapEvent {
        float time = 0.f;
        uint32_t objectId = 0;
        float x = 0, y = 0, z = 0;
        int teamIdx = -1;
    };
    struct VineBridgeEvent {
        float time = 0.f;
        uint32_t objectId = 0;
        float x = 0, y = 0, z = 0;
        int teamIdx = -1;
    };

    std::unordered_map<int, std::vector<BundleCarryInterval>> m_bundleCarry;
    std::unordered_map<int, float> m_itemRemoveTime;
    std::vector<LeverCapEvent>     m_leverCaps;
    std::vector<VineBridgeEvent>   m_vineBridgeEvents;
    bool m_bundleCarryBuilt = false;

    // --- Catapult lever state tracking (Warrior's Isle) ---
    static constexpr int kWarriorsIsleMapId = 171;
    std::unordered_map<uint32_t, CatapultLeverState> m_catapultStates;

    // Each repaired catapult, tied to the lever gadget standing at it. The map
    // object events only carry an object id, so the gadget is matched by
    // proximity to the player who applied the repair kit.
    struct CatapultLever {
        uint32_t objectId     = 0;
        int      agentId      = -1;
        float    x = 0, y = 0, z = 0;
        float    repairedTime = -1.f;
        std::vector<int> meshIds;   // 3D lever model, hidden until repaired
        bool     visible      = false;
    };
    std::vector<CatapultLever> m_catapultLevers;
    bool m_catapultLeversResolved = false;
    bool m_catapultLeverModelLoaded = false;
    void ResolveCatapultLevers();
    void SetupCatapultLeverProps();
    void UpdateCatapultLeverProps();

    // Camera shake (the game shakes its camera when a siege catapult lands). The model and the
    // offsets are private (ReplayWindow_ScreenShake.cpp); the frame applies this frame's offset
    // after the cameras are placed and takes it off again after the render, so nothing accumulates.
    ScreenShake::Shaker m_screenShake;
    bool  m_screenShakeBuilt   = false;
    bool  m_screenShakeApplied = false;
    float m_screenShakeOffset[3] = { 0.f, 0.f, 0.f };
    void ApplyCameraShake(float listenerX, float listenerZ);
    void RemoveCameraShake();

    // The ground marker where a catapult shot is about to land (private, ReplayWindow_CatapultDangerZone.cpp).
    CatapultDangerZone::Renderer m_catapultDangerZone;
    bool m_catapultDangerZoneBuilt = false;
    void DrawCatapultDangerZones();
    // The catapult's hits on an agent, as damage pops with the monster-skill icon: no DAMAGE packet
    // carries them, so they are read from the health snapshots (private, CatapultDangerZone.h).
    void AppendCatapultHits(int agentId, std::vector<DamagePop>& pops) const;

    // The catapults themselves (model 0x220F6). One clip holds every pose the
    // machine can be in, from wrecked through to mid-shot, so the prop is parked
    // on whichever segment its object's state calls for and scrubbed by hand
    // instead of being played. Which prop belongs to which object id is only
    // known once the levers resolve, so that link is made later by proximity.
    struct CatapultProp {
        int      animPropIndex = -1;
        DirectX::XMFLOAT3 renderPos{ 0.f, 0.f, 0.f };
        uint32_t objectId      = 0;
        float    repairedTime  = FLT_MAX;
        size_t   segBroken     = SIZE_MAX;
        size_t   segRepairing  = SIZE_MAX;
        size_t   segRepaired   = SIZE_MAX;
        size_t   segLoading    = SIZE_MAX;
        size_t   segFiring     = SIZE_MAX;
    };
    std::vector<CatapultProp> m_catapultProps;
    bool m_catapultPropsResolved = false;
    void ResolveCatapultProps();
    void UpdateCatapultAnimations();

    // --- Door animation state tracking (per door type, not per object) ---
    static constexpr int kDoorTypeCount = 32;
    // Which door types are open at replay time t (the rule UpdateDoorAnimations animates by,
    // also read by the match analysis export).
    void DoorStatesAt(float t, bool* open) const;
    int   m_mapImageReadyFrames = 0;   // frames rendered since Ready, for CaptureTopDownMapImage
    bool  m_doorTypeOpen[kDoorTypeCount] = {};    // index 1 = IoM doors, index 2 = IoM gate locks, index 3 = Imperial Isle event doors, index 4 = Imperial Isle auto-open doors, index 5/6 = Burning Isle doors (0x1F23F / 0x1F247), index 7 = Uncharted Isle door 0x3C163, index 8 = Uncharted Isle door 0x32F3A, index 9 = Uncharted Isle slide gate 0x32F0C, index 10 = Uncharted Isle slide gate 0x336BB, index 11 = Nomad's Isle doors (0x19750/0x197A9), index 12 = Nomad's Isle looping doors (0x22143), index 13 = Isle of Wurms doors (0x330F7/0x331A4), index 14 = Isle of Jade doors (0x285E7/0x265B5), index 15 = Isle of the Dead doors (0x1F294/0x1F291/0x1F281/0x1E820), index 16 = Isle of Solitude doors (0x33CD5/0x3323B), index 17 = Isle of the Weeping Stone auto-open doors (0x2858E/0x28578), index 18 = Isle of the Weeping Stone event gates (0x1EAFB, ids 147/9305/30563/4417), index 19 = Isle of the Weeping Stone lever door (0x1EAFB nearest the flag stand, object 122), index 20 = Frozen Isle doors (0x1F251/0x1F252), index 21 = Frozen Isle lever gate door 1 (0x255BE, obj 61318, red side), index 22 = Frozen Isle lever gate door 2 (0x255BE, obj 11692, blue side), index 23 = Frozen Isle lever gate door 3 (0x57B57, obj 56526, red side), index 24 = Frozen Isle lever gate door 4 (0x57B57, obj 12669, blue side), index 25 = Corrupted Isle doors (0x330EA/0x32F5C), index 26 = Druid's Isle vine bridge nearest the red lord (obj 39278), index 27 = Druid's Isle vine bridge nearest the blue lord (obj 51238), index 28 = Warrior's Isle base gates (objs 11692/12669/56526/61318, all four open together one minute in), index 29 = Isle of the Dead iron arched gates (0x1EAFB, open on the timeline at 5 s)
    float m_doorLastScanTime = -1.f;
    int   m_doorAnimPropCount = 0;

    // Isle of the Weeping Stone lever door: 0x1EAFB is shared by the event gates and the
    // lever door (object 122). Props carry no game object id, so we record every 0x1EAFB
    // animated-prop (index into MapRenderer animated props + world position) at load and,
    // once the flag timeline is known, promote the one closest to the flag stand to the
    // lever door type (open on 0x303419C9, close on 0x31D3EDC8).
    std::vector<std::pair<size_t, DirectX::XMFLOAT3>> m_weepingLeverCandidates;
    bool  m_weepingLeverResolved = false;
    bool  m_weepingLeverHasDoor  = false;               // a lever door was resolved
    DirectX::XMFLOAT3 m_weepingLeverWorldPos{ 0.f, 0.f, 0.f }; // its world position (prop space)

    // Isle of the Weeping Stone portcullis gate (0x285BC): not animated - faded out to
    // fake the opening. Holds the prop indices whose alpha is driven by the timeline.
    std::vector<uint32_t> m_weepingFadeProps;

    // --- See-through props in the way (ReplayWindow_PropOcclusion.cpp) ---
    // Every static map prop the client lets fade, with its world bounds and, per mesh, the inverse
    // world matrix and local box the segment tests run in. Built once the props are placed;
    // `opacity` and `hold` are the client's two per-prop values (Props::UpdateOpacity) and
    // `applied` the opacity its meshes carry now.
    struct OcclusionMesh
    {
        int meshId = -1;
        DirectX::XMFLOAT4X4 invWorld{};
        DirectX::XMFLOAT3 boxMin{}, boxMax{};
    };
    struct OcclusionProp
    {
        uint32_t propIndex = 0;
        std::vector<OcclusionMesh> meshes;
        DirectX::XMFLOAT3 center{};
        float radius = 0.f;
        float opacity = 1.f;
        float hold = 1.5f;
        float applied = 1.f;
        bool clientFades = false;   // the client's own eligibility (model flag 0x40 clear, top > 36)
    };
    std::vector<OcclusionProp> m_occlusionProps;
    size_t m_occlusionPropsBuiltFrom = 0;   // GetPropsMeshIds().size() the list was built from
    void ResetPropOcclusion();
    void UpdatePropOcclusion(float dt);
    bool SegmentHitsOcclusionProp(const OcclusionProp& prop, const DirectX::XMFLOAT3& from, const DirectX::XMFLOAT3& to) const;
    int  CountBlockedSightLines(const DirectX::XMFLOAT3& eye, const std::vector<DirectX::XMFLOAT3>& points) const;

    // Frozen Isle lever gates (0x255BE = doors 1/2, 0x57B57 = doors 3/4). Each model has
    // two instances that toggle independently from different levers, so each needs its own
    // door type. Props carry no game object id, so we record every instance (animated-prop
    // index + world pos + model hash) at load and, once guild-lord positions are known,
    // assign the one nearest the blue lord to the blue-side object id's door type and the
    // one nearest the red lord to the red-side type (see door_events analysis).
    struct FrozenGateCandidate {
        size_t            animPropIndex;
        DirectX::XMFLOAT3 worldPos;
        uint32_t          modelHash;
    };
    std::vector<FrozenGateCandidate> m_frozenGateCandidates;
    bool m_frozenGatesResolved = false;
    // Resolved (doorType, world pos) per lever gate, for the minimap open/closed state icons.
    std::vector<std::pair<int, DirectX::XMFLOAT3>> m_frozenGateIcons;
    // Isle of Meditation: world position of each gate-lock gate (door type 2, the three gates by
    // the miasma), for the minimap open/closed state icons.
    std::vector<DirectX::XMFLOAT3> m_meditationGateIcons;

    // --- Obelisk Flag Stand 3D model (Isle of Meditation) ---
    int  m_obeliskAnimPropIndex = -1;
    bool m_obeliskModelLoaded   = false;
    std::vector<int> m_obeliskStaticMeshIds;
    int  m_obeliskBannerMeshId  = -1;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_obeliskRedFlagSRV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_obeliskBlueFlagSRV;
    void SetupObeliskFlagStand();
    void UpdateObeliskFlagStand();

    // --- Tower Flag Stand 3D model (all maps) ---
    int  m_towerAnimPropIndex = -1;
    bool m_towerModelLoaded   = false;
    std::vector<int> m_towerStaticMeshIds;
    int  m_towerBannerMeshId  = -1;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_towerRedFlagSRV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_towerBlueFlagSRV;
    void SetupTowerFlagStand();
    void UpdateTowerFlagStand();

    // --- Gate Lock animated models (Isle of Meditation) ---
    bool m_gateLockModelsLoaded = false;
    void SetupGateLockProps();

    // --- Gate Lock animated models (Imperial Isle) ---
    bool m_imperialGateLockLoaded = false;
    void SetupImperialGateLockProps();

    // --- Gate lever animated model (Isle of the Weeping Stone) ---
    bool m_weepingLeverModelLoaded = false;
    void SetupWeepingLeverProp();

    // --- Frozen Isle gate lock animated levers (model 0x1E0E1) ---
    // Two lever props are placed at the "Gate lever" gadgets. Each is resolved to a gate
    // door type (21 red side / 22 blue side) by nearest guild lord in ResolveFrozenGates,
    // so the lever plays its open (0x35E6AE29) / close (0x36F05E31) segment in sync with
    // the gate it controls (only submesh 0 animates; bone 1 locked).
    bool m_frozenLeverModelLoaded = false;
    void SetupFrozenGateLockProps();
    // The waves that roll up the shores (the map file's shore chunk), built as GWMB builds them and
    // drawn by MapRenderer with the water. Needs m_terrain (the strips face the lower side).
    void BuildShoreWaves();
    std::vector<FrozenGateCandidate> m_frozenLeverCandidates;

    // --- Frozen Isle lever gates: assign each shared-model prop its door type by nearest
    // guild lord (runs once, after guild-lord snapshots are available). ---
    void ResolveFrozenGates();

    // --- Druid's Isle vine bridges (model 0x29FD, two instances). Each grows on its own
    // vine-seed door event, so each needs its own door type. Props carry no game object id,
    // so we record both instances at load and, once guild-lord positions are known, assign
    // the one nearest the red lord to object 51238's type (27) and the other to 39278's (26).
    // The map file's own object id -> prop table agrees: 39278 = prop 35, 51238 = prop 47. ---
    std::vector<FrozenGateCandidate> m_druidBridgeCandidates;
    bool m_druidBridgesResolved = false;
    void ResolveDruidBridges();
    // Resolved (doorType, game-space pos) per vine bridge, for the minimap
    // grown/not-grown icons. The position is the bridge's gadget rather than the
    // prop, so it is in agent space and needs the map transform when drawn.
    std::vector<std::pair<int, DirectX::XMFLOAT3>> m_druidBridgeIcons;
    // The gadget agents those icons replace, so their dots can be suppressed.
    std::unordered_set<int> m_druidBridgeGadgets;

    void BuildBundleCarryTimeline();
    BundleType GetPlayerBundleType(int agentId, float time) const;
    void DrawBundleItems();
    // Icon for whatever bundle a player is holding, for the single carry slot on
    // the party bars and the focused-player HUD.
    ImTextureID CarriedBundleIcon(ID3D11Device* device, int agentId) const;
    // [GIFT] The Gift of Battle's inventory icon, from Gw.dat.
    ImTextureID GiftOfBattleIcon(ID3D11Device* device) const;
    ImTextureID WeaponSetBundleIcon(ID3D11Device* device, BundleType type, int teamId) const;

    // --- Agent incarnation routing (for recycled agent IDs) ---
    // Maps originalAgentId -> list of synthetic incarnation IDs
    std::unordered_map<int, std::vector<int>> m_incarnationMap;
    // Given an original agent_id and a timestamp, find the incarnation entry
    // whose snapshot range covers that time. Returns agentId if no split exists.
    int ResolveAgentAtTime(int agentId, float time) const;

    // --- Scene overlays (timer, jumbo, morale) ---
    float m_matchStartOffset = 60.f;
    char  m_timerBuf[32] = {};
    char  m_moraleBuf[2][32] = {};
    ImFont* m_latoRegular = nullptr;
    ImFont* m_latoBold    = nullptr;
    ImFont* m_latoBoldBig = nullptr;
    ImFont* m_frizHud     = nullptr;   // Friz Quadrata, the game's UI face, for text on HUD icons

    // UI layout (positions stored as viewport fractions 0..1)
    struct UILayoutConfig
    {
        float jumboX = 0.50f,  jumboY = 0.30f;
        float moBlueX = 0.35f, moBlueY = 0.22f;
        float moRedX  = 0.65f, moRedY  = 0.22f;
        float timerX  = 0.50f, timerY  = 0.12f;
        bool  useCustom = false;

        bool  lodEnabled  = false;
        float lodDotDist  = 6000.f;
        float lodPillarDist = 1800.f;
    };
    UILayoutConfig m_uiLayout;
    bool m_showInterfacePrefs = false;
    int  m_draggingUIElement  = -1;   // -1=none, 0=jumbo, 1=moRed, 2=moBlue, 3=timer

    ReplayPanelLayout m_panelLayout;
    bool m_panelLayoutRegistered = false;
    void RegisterPanelLayout();
    uint64_t m_lastPanelStateHash = 0;
    uint64_t ComputePanelStateHash() const;

    void DrawInterfacePreferences();
    bool m_showGraphicsPrefs = false;
    void DrawGraphicsPreferences();
    void SaveUILayout();
    void LoadUILayout();
    bool HandleOverlayDrag(int elementIdx, float* fracX, float* fracY,
                           ImVec2 boxTL, ImVec2 boxBR);

    // --- Playback bar (always visible, bottom-anchored) ---

    // --- Party windows (Phase 5+6) ---
    bool m_showTeam1Party = true;
    bool m_showTeam2Party = true;
    bool m_partyWindowsPositioned = false;
    bool m_alliesOpenTeam1 = false;
    bool m_alliesOpenTeam2 = false;
    std::vector<int> m_team1PlayerIds;
    std::vector<int> m_team2PlayerIds;
    std::vector<int> m_team1NpcIds;
    std::vector<int> m_team2NpcIds;
    // The party window's main rows: the players, then the henchmen filling the party's empty
    // slots. Everything else that walks "the players" keeps m_team*PlayerIds.
    std::vector<int> m_team1PartyIds;
    std::vector<int> m_team2PartyIds;
    std::string m_team1GuildHeader;
    std::string m_team2GuildHeader;
    std::string m_folderTag1;
    std::string m_folderTag2;

    // --- Damage / Heal meter (party window bars) ---
    bool m_showDamageMeter = false;
    bool m_showHealMeter   = false;
    bool m_showPartyEnergy = true;    // calculated energy strips under the players' health bars
    bool m_showPartyEffects = false;  // morale + effects beside each player row, as in Iris
    bool m_showAbsoluteHp  = true;

    struct MeterEntry { int value = 0; };
    std::unordered_map<int, MeterEntry> m_meterDmg;
    std::unordered_map<int, MeterEntry> m_meterHeal;
    int   m_meterMaxDmg    = 0;
    int   m_meterMaxHeal   = 0;
    int   m_meterTotalDmg  = 0;
    int   m_meterTotalHeal = 0;
    int   m_meterTotalDmgTeam1  = 0;
    int   m_meterTotalDmgTeam2  = 0;
    int   m_meterTotalHealTeam1 = 0;
    int   m_meterTotalHealTeam2 = 0;
    float m_meterLastTime  = -1.f;
    int   m_meterLastIdx   = 0;

    struct MeterAbsEntry { float time = 0.f; int casterId = 0; int absValue = 0; bool isDamage = false; };
    std::vector<MeterAbsEntry> m_meterAbsCache;
    bool m_meterAbsCacheBuilt = false;

    void AccumulateMeterData();
    void BuildMeterAbsCache();

    // --- Agent overlay & calibration (Phase 2) ---
    bool m_showAgentOverlay = true;
    bool m_showSkillIcons   = true;
    bool m_showSkillLasers  = true;
    bool m_skillTogglesLoaded = false;   // the two above taken from the saved settings once
    bool m_show3DLabels     = true;
    bool m_showNameFilterPanel = false;
    std::unordered_set<int> m_hiddenNameAgents;   // agent IDs whose names are hidden

    // --- Skill laser filters (panel toggled from the ribbon / hotkey) ---
    // Professions are indexed by their in-game id (1..10); slot 0 covers agents
    // with no known profession, so NPC casters stay filterable too.
    static constexpr int kLaserProfCount = 11;
    bool m_showLaserPanel  = false;
    bool m_laserShowRed    = true;
    bool m_laserShowBlue   = true;
    bool m_laserTeamColors = false;  // colour by caster team instead of ally/enemy target
    bool m_laserProf[kLaserProfCount] = { true, true, true, true, true, true,
                                          true, true, true, true, true };
    std::unordered_set<int> m_laserHiddenAgents;  // casters whose lasers are hidden

    // True when this caster passes the team / profession / per-agent filters.
    bool LaserCasterVisible(int agentId, const AgentReplayData& ard) const;

    void DrawSkillLasers();
    void DrawSkillLaserPanel();
    void DrawNameFilterPanel();

    ImTextureID m_deathIconTex = nullptr;
    bool m_deathIconLoaded = false;

public:
    // --- Fog of War ---
    int   m_fogPerspective  = 0;     // 0=Off, 1=Blue, 2=Red
    bool  m_fogGhostMode    = false;
    int   m_fogLastActive   = 1;
    int   m_fogPlayerAgent  = -1;    // -1=team mode, else single-player agent id
    bool  m_fogInitialized  = false;

    struct FogCBData {
        DirectX::XMFLOAT4X4 invViewProj;
        DirectX::XMFLOAT4   playerPos[8];
        float compassRadius;
        float fogOpacity;
        float edgeSoftness;
        float refHeight;
        float viewportW;
        float viewportH;
        int   playerCount;
        float pad;
    };

    Microsoft::WRL::ComPtr<ID3D11VertexShader>      m_fogVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>       m_fogPS;
    Microsoft::WRL::ComPtr<ID3D11Buffer>            m_fogCB;
    Microsoft::WRL::ComPtr<ID3D11BlendState>        m_fogBS;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_fogDSS;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>   m_fogRS;

    // --- Scene bloom (the game's own post-process; see ReplayWindow_Bloom.cpp) ---
    struct BloomCBData {
        float srcTexelX, srcTexelY;
        float blurStepX, blurStepY;
        float tapW0, tapW1, tapW2, tapW3;
        float amount;
        float saturation;
        float bloomPad0, bloomPad1;
    };

    bool m_bloomShadersTried = false;
    int  m_bloomWidth    = 0;
    int  m_bloomHeight   = 0;
    int  m_bloomQuarterW = 0;
    int  m_bloomQuarterH = 0;
    // Resolved from the map's own environment record, blended across regions exactly like the fog.
    float m_mapBloomAmount     = 0.0f;
    float m_mapSceneSaturation = 1.0f;

    Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_bloomVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_bloomBrightPS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_bloomBlurPS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_bloomCompositePS;
    Microsoft::WRL::ComPtr<ID3D11Buffer>             m_bloomCB;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_bloomSampler;
    Microsoft::WRL::ComPtr<ID3D11BlendState>         m_bloomBS;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_bloomDSS;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>    m_bloomRS;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_bloomSceneTex;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_bloomSceneSRV;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_bloomTex[2];
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   m_bloomRTV[2];
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_bloomSRV[2];

    void InitBloomShaders();
    bool EnsureBloomTargets(int width, int height);
    void DrawSceneBloom();
    void ReleaseBloomResources();

    // ---- RENDER SCALE (ReplayWindow_RenderScale.cpp) ------------------------------------------
    // Below 100 % the 3D scene draws into a smaller target of its own, stretched over the back
    // buffer before the interface, which keeps full resolution. Every scene pass takes its target
    // and viewport from Scene*(); at 100 % those are the back buffer's own.
    bool m_sceneScaleActive = false;
    int  m_sceneScaleW = 0;
    int  m_sceneScaleH = 0;
    D3D11_VIEWPORT m_sceneScaleViewport = {};
    bool m_sceneScaleShadersTried = false;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_sceneScaleTex;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   m_sceneScaleRTV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_sceneScaleSRV;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_sceneScaleDepth;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   m_sceneScaleDSV;
    Microsoft::WRL::ComPtr<ID3D11VertexShader>       m_sceneScaleVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>        m_sceneScalePS;
    Microsoft::WRL::ComPtr<ID3D11SamplerState>       m_sceneScaleSampler;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState>    m_sceneScaleRS;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState>  m_sceneScaleDSS;
    Microsoft::WRL::ComPtr<ID3D11BlendState>         m_sceneScaleBS;

    void BeginSceneScale();
    void ResolveSceneScale();
    void ReleaseSceneScaleResources();
    ID3D11RenderTargetView* SceneRTV() const;
    ID3D11DepthStencilView* SceneDSV() const;
    D3D11_VIEWPORT SceneViewport() const;

    // The performance settings that act on this window's renderer every frame (map detail, map
    // shadows, character shadows).
    void ApplyGraphicsSettings();
    int  m_appliedMapShadows = -1;
    int  m_appliedSilhouetteShadows = -1;

    void InitFogRenderer();
    void DrawFogOfWar();
    void DrawFogOfWarToolbar();
    bool IsAgentInFog(int agentId) const;
    bool IsPositionInFog(float x, float y) const;

    // --- Morale Panel ---
    bool m_showMoralePanel = false;
    bool m_moraleDetailsExpanded = false;
    void DrawMoralePanel();
    int  ComputeAgentMorale(const AgentReplayData& ard, float curTime, int* outDeathCount = nullptr, int* outBoostCount = nullptr) const;

    // --- Max HP Resolver ---
    struct MaxHpSample { uint32_t value = 0; bool estimated = true; };
    MaxHpSample ResolveMaxHp(const AgentReplayData& ard, float t) const;

    // --- Lord Damage Panel ---
    struct LordAttackerRow {
        int   agentId     = 0;
        int   professionId = 0;
        std::string name;
        int   totalDmg    = 0;
        float pct         = 0.f;
        uint8_t teamId    = 0;
    };
    struct LordHitEvent {
        float time     = 0.f;
        int   casterId = 0;
        int   rawDmg   = 0;
    };
    struct LordDamageData {
        int      lordAgentId = -1;
        float    lowPointHp  = 1.f;
        int      totalDmgAbs = 0;
        int      phaseCount  = 0;
        uint32_t lordMaxHp   = 0;
        std::vector<LordAttackerRow> attackers;
        std::vector<bool> damageBuckets;
        std::vector<LordHitEvent> hits;
    };
    LordDamageData m_lordDmg[2];
    // The 28:00 tiebreak score, every point with its cause and who caused it (private formula).
    LordAggressiveness::Result m_lordAggr;
    bool m_showLordDamagePanel = false;
    bool m_lordDamageBuilt = false;
    bool m_lordDamageUsedAttributes = false;   // built after the attribute solve: block and miss-hex durations final
    void BuildLordDamageData();
    void BuildLordAggressiveness();
    // Morale boosts team 1 or 2 has earned by time t (jumbo MORALE_BOOST messages).
    int TeamMoraleBoostsAt(int team, float t) const;
    void DrawLordDamagePanel();

    // --- Event Timeline ---
    enum class TimelineEventType { Death, Resurrection, FlagCapture, FlagReturn, MoraleBoost, LordAttacked, Victory, ShrineCaptured, ShrineNeutralized, ObeliskCapture, Catapult };
    struct TimelineEvent {
        float time = 0.f;
        TimelineEventType type = TimelineEventType::Death;
        int agentId = 0;
        int teamId = 0;
        int professionId = 0;
        std::string label;
        // Which of the catapult's states this marker reports, for Catapult events.
        CatapultState catapultState = CatapultState::Unknown;
    };
    struct TimelineData {
        std::vector<float> redHealth;
        std::vector<float> blueHealth;
        std::vector<TimelineEvent> events;
        bool computed = false;
    };
    TimelineData m_timeline;
    bool m_showEventTimeline = false;
    bool m_tlFilterDeath = true;
    bool m_tlFilterRes = true;
    bool m_tlFilterFlag = true;
    bool m_tlFilterMorale = true;
    bool m_tlFilterLord = true;
    bool m_tlFilterVictory = true;
    bool m_tlFilterShrine = true;
    bool m_tlFilterObelisk = true;
    bool m_tlFilterCatapult = true;
    void BuildTimelineData();
    void DrawEventTimeline();

    // --- Range Rings ---
    struct RingDef {
        const char* name;
        float radius;
        ImU32 color;
        float thickness;
        bool solid;
        float dashOn, dashOff;
        float fillAlpha;
    };
    static constexpr int kRingTypeCount = 8;
    bool m_showRangeRings = false;
    bool m_ringType[kRingTypeCount] = { false, false, false, false, false, true, false, false };
    bool m_ringShowBlue    = true;
    bool m_ringShowRed     = true;
    int  m_ringAgentFilter = -1;
    int  m_ringHoveredType = -1;
    bool m_ringSoloActive  = false;
    bool m_ringSoloPrev[kRingTypeCount] = {};
    std::unordered_set<int> m_ringHiddenAgents;

    // --- Isle of Wurms: South Health Shrine capture overlay ---
    enum class ShrineState : uint8_t {
        Neutral,
        OwnedByBlue,
        OwnedByRed,
        CapturingBlue,
        CapturingRed,
        DecappingBlue,
        DecappingRed,
        Contested
    };
    struct ShrineSample {
        ShrineState state       = ShrineState::Neutral;
        uint8_t ownerTeam       = 0; // 0=neutral, 1=blue, 2=red
        uint8_t progressTeam    = 0; // team whose color to render in the fill
        int     bluePips        = 0;
        int     redPips         = 0;
        int     effectivePips   = 0;
        float   progress        = 0.f; // 0..1, normalized to jumbo endpoints
    };
    int m_wurmsSouthShrineAgentId = -1;
    std::vector<std::pair<float, int>> m_wurmsShrineCaptureEvents; // sorted by time: team 1|2 for capture, 0 for neutralize
    std::vector<ShrineSample> m_wurmsShrineSamples;                // pre-computed timeline (sampled at m_wurmsShrineSampleDt)
    static constexpr float m_wurmsShrineSampleDt = 0.1f;
    ShrineSample m_wurmsShrineCurrentSample;
    void PrecomputeShrineTimeline();
    void DrawRangeRings();
    void DrawSpiritRanges();
    void DrawWurmsShrineCaptureRadius();
    void DrawShrineBeam(uint8_t ownerTeam, float sx, float sy, float sz);
    void DrawRangeRingToolbar();

private:
    // The game's cast bar in [barMin, barMax] (the fill area; the border is drawn round it).
    void DrawGameCastBar(ImDrawList* dl, ImVec2 barMin, ImVec2 barMax,
                         const AgentReplayData::SkillVisual& sv);
    bool m_showMapCalibrationWindow = false;
    bool m_showInterpolationWindow = false;
    bool m_showRawPositions = false;
    bool m_showMapOriginAxes = false;
    bool m_calibrationLoaded = false;

    bool m_showShortcutPreferences = false;

    // --- Follow-agent camera (Phase 4) ---
    enum class CameraMode { Free, FollowAgent };
    CameraMode m_cameraMode = CameraMode::Free;
    int        m_followedAgentId = -1;
    int        m_hoveredAgentId  = -1;
    ComPtr<ID3D11ShaderResourceView> m_overheadHealthAtlas;
    bool m_overheadHealthAtlasAttempted = false;
    ComPtr<ID3D11ShaderResourceView> m_focusHealthMarkers[2];
    bool m_focusHealthMarkersAttempted = false;

    float      m_followDist      = 0.f;
    float      m_followDistTarget = 0.f;
    float      m_followYaw       = 0.f;
    float      m_followPitch     = 0.f;
    static constexpr float kFollowLerpSpeed   = 6.0f;
    static constexpr float kFollowMinDist     = 50.f;
    static constexpr float kFollowMaxDist     = 10000.f;
    // Below the subject: Gw.exe clamps its own camera's pitch to +-0.3 pi (+-54 degrees, GmCam
    // 4F57E0). The upper limit stays steeper than the client's for an overview from above.
    static constexpr float kFollowMinPitch    = -0.942478f;  // -54 degrees, the client's limit
    // The follow orbit's least height over the terrain: Gw.exe pushes its camera out of the
    // terrain with a radius of 50 (GmCam 4F7AB0). The free camera has no floor.
    static constexpr float kFollowGroundClearance = 50.f;
    static constexpr float kFollowMaxPitch    =  1.40f;  // ~+80 degrees

    // Smooth transition when switching between followed agents:
    // interpolates the orbit center from old agent to new agent while
    // keeping orbit distance/angles fixed (no disorienting camera roll).
    bool                   m_followTransActive       = false;
    float                  m_followTransElapsed      = 0.f;
    static constexpr float kFollowTransDuration      = 1.5f;
    int                    m_followTransFromAgentId   = -1;

    void UpdateFollowCamera(float dt);
    void EnterFollowMode(int agentId);
    void ExitFollowMode();

    // --- Mouse drag & scroll zoom state ---
    bool  m_rightMouseDown = false;
    bool  m_leftMouseDown  = false;
    bool  m_leftClickPending = false;
    POINT m_mouseDragOrigin{};
    float m_panSpeed = 2.0f;
    float m_zoomSpeed = 200.0f;

    // --- StoC debug window ---
    bool m_showStoCWindow = false;
    StoCCategory m_selectedStoCCategory = StoCCategory::AgentMovement;
    int  m_selectedStoCEventIdx = -1;
    float m_stocListWidth = 180.f;
    bool m_stocShowRaw = false;

    // --- LOD levels for agent rendering ---
    enum class AgentLOD { Dot, Pillar, Cylinder };

    // --- Cylinder/Pillar agent renderer (3D) ---
    struct CylVertex { float x, y, z; float nx, ny, nz; float height01; };

    struct CylPerFrame { DirectX::XMFLOAT4X4 viewProj; DirectX::XMFLOAT4 camPos; };
    struct CylPerInst  { DirectX::XMFLOAT4X4 world; DirectX::XMFLOAT4 teamColor; };

    Microsoft::WRL::ComPtr<ID3D11VertexShader>   m_cylVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader>    m_cylPS;
    Microsoft::WRL::ComPtr<ID3D11InputLayout>    m_cylIL;
    Microsoft::WRL::ComPtr<ID3D11Buffer>         m_cylVB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>         m_cylIB;
    Microsoft::WRL::ComPtr<ID3D11Buffer>         m_cylCBFrame;
    Microsoft::WRL::ComPtr<ID3D11Buffer>         m_cylCBInst;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_cylRS;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_cylDSS;
    Microsoft::WRL::ComPtr<ID3D11BlendState>     m_cylBS;
    UINT m_cylIndexCount = 0;
    bool m_cylInitialized = false;

    // Pillar geometry (thin cylinder for medium LOD)
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_pillarVB;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_pillarIB;
    UINT m_pillarIndexCount = 0;

    // --- 3D Agent model rendering (replaces cylinders when enabled) ---
    bool m_showAgentModelWindow = false;
    bool m_useAgentModels = false;
    bool m_agentModelsLoaded = false;
    float m_agentModelScale = 1.0f;
    // Blend between animations as Gw.exe does (0.2 s crossfades, smoothed loop seams, hit
    // flinches) instead of cutting straight to the new pose.
    bool m_gwAnimationBlending = true;

    // Async loading infrastructure
    std::thread m_agentModelLoadThread;
    std::atomic<bool> m_agentModelsLoading{false};
    std::atomic<bool> m_bgLoadDone{false};
    std::atomic<int> m_bgLoadProgress{0};
    int m_bgLoadTotal = 0;
    int m_agentModelCreateIndex = 0;
    std::vector<uint32_t> m_agentModelCreateOrder;

    enum class AgentLoadSubPhase : int {
        Idle = 0, ParsingModel, LoadingTextures, DiscoveringAnimations,
        ScanningReferences, ScanningMFT, BuildingAnimData
    };
    std::atomic<int> m_bgLoadSubPhase{0};

    void LoadAgentModelsAsync();
    void LoadAgentModelsIO();
    void StepCreateAgentModelResources();
    void DrawAgentModelLoadingBanner();
    float m_agentLoadBannerFade = 0.f;

    GW::Cache::AnimationDiscoveryCache m_animDiscoveryCache;
    GW::Cache::AnimationClipCache m_clipCache;

    struct SegmentRef {
        int clipIndex = 0;
        int segmentIndex = 0;
    };

    struct AnimClipEntry {
        std::shared_ptr<GW::Animation::AnimationClip> clip;
        std::shared_ptr<GW::Animation::Skeleton> skeleton;
        uint32_t sourceFileHash = 0;
    };

    struct ParsedTextureEntry {
        int decodedHash = 0;
        DatTexture datTex;
        bool hasDatTex = false;
    };

    struct AgentModelInstance {
        std::vector<int> meshIds;
        std::vector<PerObjectCB> templateCBs;
        float nativeHeight = 0.f;
        float nativeShadowRadius = 0.f;
        float nativeMinY = 0.f;
        DirectX::XMFLOAT3 nativeCenter = { 0.f, 0.f, 0.f };

        // Data preserved from IO phase for D3D resource creation
        std::vector<Mesh> originalMeshes;
        std::vector<ParsedTextureEntry> parsedTextures_;
        PixelShaderType pixelShaderType = PixelShaderType::OldModel;
        bool texturesOk = false;

        // Animation data (shared across all agents using this model type)
        uint32_t modelHash0 = 0;
        uint32_t modelHash1 = 0;
        std::vector<AnimClipEntry> allClips;
        // Resolution order over allClips: the chosen bank first, then the rest in discovery order.
        std::vector<int> clipOrder;
        // Set for a pinned player bank: external segments are never played in place.
        bool localSegmentsOnly = false;
        // Pinned bank only: the playable ref of each bank segment index (= the recorded
        // animation_id), externals redirected; {-1,-1} where nothing plays.
        std::vector<SegmentRef> bankSegmentRefs;
        // Index in allClips of the bank bankSegmentRefs was built from (-1 = none). The chosen
        // clip itself, unless that clip is only an idle file of the bank (AnimationIdBankFileId).
        int bankClipIndex = -1;
        std::shared_ptr<GW::Animation::AnimationClip> clip;
        std::shared_ptr<GW::Animation::Skeleton> skeleton;
        std::vector<AnimationPanelState::SubmeshBoneData> submeshBoneData;
        std::vector<std::vector<uint32_t>> perVertexBoneGroups;
        std::unordered_map<uint32_t, SegmentRef> animCodeToSegment;
        bool hasAnimation = false;

        // Where a weapon would attach on this rig. Resolved once from allClips[0] and cached in
        // animation_cache.ini; unresolved on non-humanoid rigs.
        GW::Animation::WeaponSocket weaponSocket;

        // Where a HEADPIECE hangs on this rig - a crest or an Elementalist eye is linked to the
        // head rather than skinned with the body. Resolved once, on the first frame a character
        // wearing one is drawn, out of the rig's own animation file: 0 = not looked for yet,
        // 1 = found, 2 = this rig has none and the piece keeps the bind position.
        int headLinkState = 0;
        int headLinkBone = -1;
        DirectX::XMFLOAT3 headLinkOffsetGw{0.f, 0.f, 0.f};
        DirectX::XMFLOAT3 headLinkBindDx{0.f, 0.f, 0.f};

        // ...and where each of the four weapon link slots hangs, the same way and out of the same
        // files: 0 = not looked for yet, 1 = read, 2 = this rig carried no table.
        int weaponLinkState = 0;
        int weaponLinkBone[4] = {-1, -1, -1, -1};
        DirectX::XMFLOAT3 weaponLinkOffsetGw[4]{};
        DirectX::XMFLOAT3 weaponLinkBindDx[4]{};
    };

    // file hash -> parsed model template (shared geometry, one AddProp per unique model)
    std::unordered_map<uint32_t, AgentModelInstance> m_agentModelTemplates;

    // model slot -> mesh IDs (each slot gets its own AddProp so transforms are independent)
    std::unordered_map<int, std::vector<int>> m_agentMeshIds;

    // model slot -> file hash (cached so we don't re-lookup every frame)
    std::unordered_map<int, uint32_t> m_agentFileHashCache;

    // Per-frame diagnostic: why each model slot was shown/hidden. Also the gate the skinned
    // and weapon passes read, so a slot that must not draw has to be written here every frame.
    std::unordered_map<int, std::string> m_agentModelRenderStatus;

    // --- Per-agent animation state ---
    struct AgentAnimState {
        std::unique_ptr<GW::Animation::AnimationController> controller;
        std::vector<std::shared_ptr<AnimatedMeshInstance>> animMeshes;
        std::vector<PerObjectCB> perMeshCBs;
        std::vector<std::vector<int>> perMeshTextureIds;
        PixelShaderType pixelShaderType = PixelShaderType::OldModel;
        uint32_t lastAnimCode = UINT32_MAX;
        int currentClipIndex = 0;
        bool hasSkinning = false;
        bool lastLookupFailed = false;
        bool wasDead = false;
        bool wasCasting = false;
        bool wasKnockedDown = false;
        bool postKdGetUp = false;
        float effectiveSpeedMult = 1.0f;

        // Movement animation state
        float prevPosX = 0.f, prevPosY = 0.f;
        float prevTime = -1.f;
        float smoothVelocity = 0.f;
        int   currentMovementDirIndex = -1;
        int   currentMovementTableIdx = -1;
        bool  isPlayingMovementAnim = false;
        bool  isPlayingIdleAnim = false;
        // Whether the recording carries the agent's own velocity (move_x/move_y), the vector the
        // client picks walk/run/strafe from: -1 not looked at yet, 0 no, 1 yes.
        int   hasMoveVector = -1;

        // Snapshot index DrawAgentModels resolved for this agent this frame. DrawWeaponModels
        // runs straight after it and reuses the result rather than repeating the binary search.
        int   lastSnapIdx = -1;
    };
    std::unordered_map<int, AgentAnimState> m_agentAnimStates;
    void DrawSkinnedAgentModels();

    // --- Recorded player appearance -------------------------------------------------------
    //
    // When the recording carries an appearance snapshot, a player is drawn as the character they
    // actually played instead of the stand-in model picked for their profession and sex. It is
    // built ONCE, during the load, because nothing it depends on can change during a match; the
    // agent's own AgentAnimState above then holds it, so the animation driver, the weapon pass and
    // the visibility gate all work on it unchanged.
    //
    // Every method below is defined in the module, not in this repository. A player whose record
    // is incomplete, and a match with no snapshot at all, keeps its stand-in - so this is additive
    // in the strict sense: with no snapshot present, not one of these does anything.
    enum class PlayerVisualsPhase : int
    {
        Idle = 0,
        Reading,    // the worker thread is turning the snapshot into character descriptions
        Composing,  // one character per frame, under the load frame budget
        Done
    };

    std::shared_ptr<PlayerVisuals::Set> m_playerVisuals;
    // A recorded player's held weapons, composed per set. Defined in the private module.
    std::shared_ptr<PlayerVisuals::ReplayWeapons> m_playerVisualWeapons;
    int m_playerVisualsPhase = 0;
    std::string m_playerVisualsNote;   // what the load ended up doing, for the debug window
    std::thread m_playerVisualsThread;
    std::atomic<bool> m_playerVisualsCpuDone{false};
    std::atomic<bool> m_playerVisualsCpuOk{false};

    // THE DRAW PASS'S OWN PIXEL PROGRAMS, COMPILED BY THIS WINDOW'S DEVICE AND USED BY NO OTHER.
    //
    // Every replay window builds its OWN ID3D11Device (see InitGraphics), and opening a second
    // match appends a second window rather than replacing the first. A program is not a value: it
    // is an object owned by the device that created it, and binding one into a different device's
    // context is undefined - the API does not say what happens and a display driver does not report
    // it, so the visible result can be a fault inside the driver in an unrelated call one frame
    // later. These therefore live on the window, next to the device that made them, instead of once
    // per process.
    //
    // m_playerVisualShaderDevice is both the "already attempted" flag and the identity check: the
    // pass compiles when it does not match the device it is about to draw with, which also covers a
    // device that was lost and replaced under this same window. OnDeviceLost clears all three as
    // well, so neither mechanism depends on the other.
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_playerVisualShaderOld;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_playerVisualShaderNew;
    ID3D11Device* m_playerVisualShaderDevice = nullptr;

    void StepPlayerVisuals();      // one call per frame from ProgressiveAgentModelPump
    // Compiles the pair above against `device` if they were not already compiled against exactly
    // that device. Called by the draw pass; cheap after the first frame.
    void EnsurePlayerVisualShaders(ID3D11Device* device);
    // After DrawSkinnedAgentModels, before the weapons. `secondaryView` is true when the frame
    // is being drawn into the split camera's own target rather than the main one - it only
    // changes what the run log says, never what is drawn.
    // The map's environment - which fog and which lighting entry is live at a point, and the
    // blend between them. Defined in ReplayWindow.cpp; see the note there.
    void ApplyMapEnvironment(float world_x, float world_z);
    // The camera eye the query point was derived from, for the log only.
    float m_envEye[3] = {0.0f, 0.0f, 0.0f};
    bool m_envFromCamera = false;
    // Which of the three rules produced the query point this frame, for the log only.
    const char* m_envQuerySource = "eye";
    // THE ORBIT CENTRE OF THE FOLLOW CAMERA - the agent the frame is about. Written by
    // UpdateFollowCamera every frame it runs, cleared by ExitFollowMode. The environment blend
    // uses it directly rather than reconstructing it from a ray, which is exact where the ray is
    // a guess. Only meaningful while m_cameraMode == CameraMode::FollowAgent.
    DirectX::XMFLOAT3 m_followCenter{0.0f, 0.0f, 0.0f};
    bool m_followCenterValid = false;
    void EnvIndicesAt(float world_x, float world_z, uint16_t out_indices[8]) const;
    // THE LIVE WATER ENTRY. Slot 6 is winner-takes-all in the client and is re-resolved every
    // frame at the same query point as the fog and the light, so a map with several water
    // entries changes its water height as the view moves (Isle of the Dead: 0, 650 and 991).
    // Resolving it once at the map centre floods every low area with the edge water.
    // Textures are loaded for every entry at map load, indexed by entry.
    void ApplyMapWater(float world_x, float world_z);
    int m_liveWaterEntry = -1;
    uint16_t m_waterWindEntry = 0;
    std::vector<std::vector<ID3D11ShaderResourceView*>> m_waterEntryTextures;

    // ---- WHAT COLOUR THE GROUND IS, MEASURED RATHER THAN ARGUED ------------------------------
    //
    // The environment lines above say which light the terrain is getting. They say nothing about
    // the other half of `pixel = albedo x light`, and a whole round was spent backing the albedo
    // out of a screenshot by division - which only works if the light used in the division is the
    // light the frame was actually drawn with, and it was not. So the albedo is recorded directly,
    // at the source, from the same bytes that are uploaded into the terrain texture array.
    //
    // One entry per ARRAY SLICE, in upload order, so the slice index in the log is the same number
    // the pixel shader's `layerIndex` carries. `mean_rgb` is in the order the GPU reads the buffer:
    // it is uploaded as DXGI_FORMAT_B8G8R8A8_UNORM, so byte 0 is BLUE and byte 2 is RED, and this
    // stores them already swapped into R, G, B. (The decoder's own `RGBA` union names byte 0 `.r`,
    // which is a misnomer: the DXT1 colour word's low five bits are the blue field. Reading that
    // name as red is what made the map's warm rust ground look blue-grey in an earlier survey.)
    struct TerrainSliceAlbedo
    {
        uint32_t file_id = 0;      // the .dat id the slice was decoded from
        int width = 0, height = 0;
        float mean_rgb[3] = {0.0f, 0.0f, 0.0f};
        float mean_alpha = 0.0f;   // the layer weight the shader's progressive blend uses
    };
    std::vector<TerrainSliceAlbedo> m_terrainSliceAlbedo;
    // Writes the ground line for the tile under (world_x, world_z): the tile's four corner
    // texture indices, the slices the three layers resolve to, their weights, the blended albedo
    // and the pixel that albedo and `light` produce. Called from ApplyMapEnvironment, under the
    // same rate limit as the rest of the environment block.
    // `natural_light`: the Natural mode's light, given only in that mode.
    void LogTerrainAlbedoAt(float world_x, float world_z, const float ambient[3],
                            const float sun[3],
                            const DirectionalLight* natural_light = nullptr) const;

    // `onlyAgentId` >= 0 draws that one character and nothing else, skipping the replay's
    // visibility gate, with `worldOverride` (untransposed, like AgentAnimState::perMeshCBs) in
    // place of the world matrix DrawAgentModels wrote - the character panel's portrait.
    // `linkedWorldOverride` places a linked headpiece while `worldOverride` places the body: the
    // two are different frames and the portrait has to hand in both.
    void DrawPlayerVisuals(bool secondaryView = false, int onlyAgentId = -1,
                           const DirectX::XMFLOAT4X4* worldOverride = nullptr,
                           const DirectX::XMFLOAT4X4* linkedWorldOverride = nullptr);

    // A linked headpiece: which submeshes are one, where this rig's head link sits, and the world
    // matrix such a submesh is drawn with. All three are defined in the private module.
    const std::vector<uint8_t>* PlayerVisualsLinkedSubmeshes(int agentId) const;
    bool PlayerVisualsNeedsAttach(int agentId) const;
    static bool ResolveHeadActionPoint(const uint8_t* data, size_t size, uint32_t hash0,
                                       uint32_t hash1, size_t poseBoneCount, int& boneOut,
                                       DirectX::XMFLOAT3& offsetGwOut,
                                       DirectX::XMFLOAT3& bindDxOut, std::string& whyOut);
    // Writes the world matrix of every submesh of a linked headpiece, and keeps the attachment
    // for its particles. False when this rig never gave up its head link, and then the piece is
    // collapsed rather than drawn in the wrong place.
    bool PlayerVisualsHeadAttach(int agentId, int bone, const DirectX::XMFLOAT3& offsetGw,
                                 const DirectX::XMFLOAT3& bindDx,
                                 const std::vector<DirectX::XMFLOAT4X4>& boneMatrices,
                                 const DirectX::XMFLOAT4X4& characterWorld,
                                 DirectX::XMFLOAT4X4& out) const;
    bool PlaceLinkedHeadpiece(int agentId, int bone, const DirectX::XMFLOAT3& offsetGw,
                              const DirectX::XMFLOAT3& bindDx,
                              const std::vector<DirectX::XMFLOAT4X4>& boneMatrices,
                              const DirectX::XMFLOAT4X4& characterWorld,
                              std::vector<PerObjectCB>& cbs);
    void EnsureHeadLink(AgentModelInstance& tmpl);

    // A recorded player's held weapons, drawn from compositions of their own rather than the
    // stand-in weapon models: the sets are composed after the characters, a few per frame
    // (StepPlayerVisualWeaponSets), stepped once per frame (StepPlayerVisualWeapons) and drawn by
    // DrawComposedHeldWeapons - which returns false whenever the stand-in path should draw the hands
    // instead (a carried item, a set not composed yet, a player with no record). All defined in the
    // private module. `rigSlotKey` is the model slot whose rig `pose` belongs to - an avatar form's
    // own slot while one is worn - so the link slots are read off the skeleton actually posed.
    void StepPlayerVisualWeaponSets();
    void StepPlayerVisualWeapons(float dt, bool reseed);
    bool DrawComposedHeldWeapons(int agentId, int rigSlotKey, const Equipment::ItemDef* mainItem,
                                 const Equipment::ItemDef* offItem,
                                 const GW::Animation::AnimationController& pose,
                                 const PerObjectCB& agentCB, bool portrait);
    void EnsureWeaponLinks(AgentModelInstance& tmpl);
    void DrawLiveHeldWeapons();   // [Trials] a live window: the player's set in hand, from the source (private)

    // The particles an Elementalist headpiece carries: one step per frame for every character, and
    // one draw per view. Defined in the private module; with no such piece in the match not one of
    // them does anything.
    void PlayerVisualsSetAttach(int agentId, const DirectX::XMFLOAT4X4& attach, bool valid);
    // The soft bodies of every composed character - ribbons, bands, simulated hair - one frame.
    // `reseed` puts them back on the skinned pose instead of integrating, which is what a paused
    // or freshly scrubbed timeline needs. Defined in the private module.
    void StepPlayerVisualSoftBodies(float dt, bool reseed);
    // The character panel draws the same vertices from a different pose: these two re-seat the
    // soft bodies on the panel's idle and then give the world view its own back.
    void PortraitPoseSoftBodies(int agentId,
                                const std::vector<DirectX::XMFLOAT4X4>& portraitBones);
    void PortraitRestoreSoftBodies(int agentId);
    float m_lastSoftBodyTimeline = 0.f;

    void ClearHeadpieceAttachments();
    void StepHeadpieceParticles(float dt);
    void DrawHeadpieceParticles(const DirectX::XMMATRIX& view, int onlyAgentId = -1,
                                const DirectX::XMFLOAT4X4* attachOverride = nullptr);
    void ReleasePlayerVisuals();   // match teardown

    // [2026-09-30] The character panel's "To Wardrobe": this player's look as the recording has it -
    // face, hair, colours, height, armour and dyes - saved in the Wardrobe under `playerName` (a
    // character of that name gets it as a new look). `message` says what happened, for the panel.
    bool ExportLookToWardrobe(int agentId, const std::string& playerName, std::string& message);

    // Effects the game plays on an agent, such as a flux's: a model that follows the agent, with
    // its own clip and particles. The transform pass says where each agent stands this frame, one
    // step per frame brings them to the timeline, one draw per view. Defined in the private
    // module; with nothing to play not one of them does anything.
    void ClearAgentEffectAttachments();
    void AgentEffectsPlace(int agentId, const AgentModelInstance& tmpl,
                           const std::vector<DirectX::XMFLOAT4X4>& boneMatrices,
                           const DirectX::XMFLOAT4X4& characterWorld,
                           const DirectX::XMFLOAT3& position, float heading);
    void StepAgentEffects(float dt);
    void StepEffectsWithoutModels();
    void DrawAgentEffects(const DirectX::XMMATRIX& view);
    void ReleaseAgentEffects();   // match teardown
    std::shared_ptr<AgentEffects::Player> m_agentEffects;
    // Map props the effect player draws in place of the static prop path (a model whose look is
    // its clip, colour ramps and particles). Prop placement asks, hides the static meshes the
    // effect player draws (bit s of `effectSubmeshes` = submesh s; the rest stay on the static
    // path) and hands over the prop's world matrix. Defined in the private module.
    bool AgentEffectsTakesMapProp(uint32_t fileHash, uint32_t& effectSubmeshes) const;
    // The model's bone hierarchy as the client builds it (a model whose FA1 the clip parser reads
    // otherwise: Burning Isle's cable cars, whose cable hung off the moving cabin). False when unknown.
    bool AgentEffectsClientBoneParents(uint32_t fileHash, std::vector<int32_t>& parents) const;
    struct MapPropEffect {
        uint32_t file = 0;
        DirectX::XMFLOAT4X4 world{};
    };
    std::vector<MapPropEffect> m_mapPropEffects;

    // The prints characters leave on sand, snow and soft ground (the graphics detail "Footprints",
    // which only the High preset sets). The transform pass hands over each animated character's
    // pose; the prints are drawn once per view, before the shadows. Defined in the private module.
    // `facing` is the agent's heading on the ground (x, z), `gwX/gwY` its position in game units.
    void FootprintsObserve(int agentId, const AgentModelInstance& tmpl,
                           const GW::Animation::AnimationController& pose,
                           const DirectX::XMFLOAT4X4& characterWorld, const DirectX::XMFLOAT3& position,
                           const DirectX::XMFLOAT2& facing, float gwX, float gwY, float standInHeight,
                           bool composed, bool female);
    void DrawFootprints();
    void ReleaseFootprints();     // match teardown
    std::shared_ptr<Footprints::State> m_footprints;


    // ---- Live mode (ReplayWindow_Live.cpp): a match a source writes while it is watched ----
    std::shared_ptr<ILiveSource> m_live;
    bool m_liveMode = false;
    bool m_liveSeeded = false;
    bool m_liveModelsReported = false;
    bool m_liveCameraPlaced = false;
    // GW's chase camera (GmCam.cpp, ReplayWindow_Live.cpp LiveUpdate): the yaw it approaches, the
    // approach's rate (1/s) and the seconds since the last mouse look; the left button for "both buttons".
    float m_liveYawTarget = 0.f;
    float m_livePitchTarget = 0.f;
    float m_liveCameraRate = 6.f;
    float m_liveSinceLook = 1000.f;
    bool m_liveLeftDown = false;
    void LiveMouseLook(float dx, float dy);  // a right drag's movement in mouse counts (live mode)
    // The right button for mouse look (live mode): down hides the cursor (it is already held in place),
    // up puts it back where the press was. Scripted (the self-test): only says what it would do.
    void LiveRightButton(bool down, bool scripted);
    // The drag ended without a button-up (capture or focus lost, the window going): the cursor shown,
    // unclipped and put back at the press point, once.
    void LiveCursorLost(bool scripted);
    bool m_liveCursorHidden = false;
    bool m_liveScriptCursorHidden = false;   // the test seam's own state, and its ShowCursor-like count
    int m_liveScriptCursorCount = 0;
    bool m_liveLookSpeedReported = false;
    static constexpr float kLiveZoomPerNotch = 93.75f;   // GW's wheel: units a notch (GmCam 0x94D388), no easing
    static constexpr float kLiveZoomMax = 900.f;         // GW's farthest (0x94D3FC)
    int  m_liveClickedAgent = -1;           // a click this frame (character or party row)
    int  m_liveTargetId = -1;               // the player's target, copied from the source each frame
    double m_liveLastFrameQpc = 0.0;        // seconds, for the frame-time readout
    std::vector<float> m_liveFrameMs;       // the last frames' durations (ring)
    size_t m_liveFrameNext = 0;
    void LiveSeedIfReady();                 // Tick: once the map is loaded
    void LiveUpdate(float dt);              // Update: input, the source's step, the chase camera
    void LiveInvalidate(const LiveAppended& appended);
    void LiveClickAgent(int agentId);       // a left click on a character or a party row
    void DrawLiveHud();                     // the FPS readout and the source's own HUD
    void LiveAfterRender();                 // the source's capture request
    void LiveReportModels();                // once: which models were built, the mannequin's clips
    // Each animation code/id pair a live agent plays, once: is the code the segment of the agent's
    // own bank at that id, and does it resolve to a segment with keys (the self-test's bank check).
    void LiveCheckAnimCode(int agentId, const AgentModelInstance& tmpl, uint32_t code, uint32_t id, bool resolved,
                           const SegmentRef& ref);
    std::unordered_set<uint64_t> m_liveAnimChecked;
    // The private schedules built once from the whole recording, rebuilt after an append
    // (Character/ReplayWindow_AgentEffects.cpp, Character/ReplayWindow_Sounds.cpp).
    void LiveRebuildEffectSchedules();
    void LiveRebuildSoundPlan();
    // The player's controls in a live match (ReplayWindow_Live.cpp): click to move, the skill bar's
    // clicks and drags, the skills window, and the self-test's scripted mouse. Recordings never
    // reach any of it.
    bool LivePlayerBar(int agentId, int (&bar)[8]) const;   // the source's bar when agentId is its player
    void LiveSkillSlotInput(int slot, int skill, ImVec2 tl, ImVec2 br);   // inside the focus HUD's bar window
    void LiveGroundInput();                 // DrawLiveHud: a click on the ground, and the held button
    bool LivePickGround(float mouseX, float mouseY, float& gameX, float& gameY) const;
    void DrawLiveSkillsWindow();
    void LiveTakeScriptedUi();              // LiveUpdate: the source's next scripted click or drag
    void LiveFeedScriptedMouse();           // before NewFrame: its next step, into this window's ImGui
    int  m_liveClickedSlot = -1;            // a click on the player's skill bar this frame
    // The live window has the keyboard (it is the foreground window, or the self-test's seam says so).
    bool LiveHasKeyboard() const;
    // A live window is the foreground window: no replay shortcut acts in any window (ReplayWindow.cpp).
    static bool LiveWindowInFront();
    bool m_liveReportWindow = false;        // the self-test: report the replay toggles next frame
    bool m_liveGroundClicked = false, m_liveGroundHeld = false, m_liveHeldValid = false;
    float m_liveGroundX = 0.f, m_liveGroundY = 0.f, m_liveHeldX = 0.f, m_liveHeldY = 0.f;
    bool m_liveSetBar = false;              // the skills window asks for a new bar
    int  m_liveNewBar[8] = {};
    bool m_liveSkillsOpen = false;
    char m_liveSkillSearch[64] = {};
    ImVec4 m_liveSlotRects[8] = {};                    // the bar's slots, last frame (x0, y0, x1, y1)
    std::unordered_map<int, ImVec4> m_liveListRects;   // the skills window's rows by skill, last frame
    int  m_liveDragFromSlot = -1;           // a bar slot dragged this frame
    bool m_liveSlotDragged = false;         // the press on a slot became a drag (no use on release)
    // ref: 0 a point (x, y), 1 a row of the skills window (id = skill), 2 a bar slot (id = slot);
    // lerp: the share of the way from the previous position; button: -1 none, 0 up, 1 down.
    // key: an ImGuiKey fed to this window's ImGui (0 none), keyDown 1 down / 0 up.
    struct LiveMouseStep { int ref = 0; int id = 0; float x = 0.f, y = 0.f; float lerp = 1.f; int button = -1; int key = 0; int keyDown = -1; };
    std::vector<LiveMouseStep> m_liveMouseSteps;
    size_t m_liveMouseNext = 0;
    float m_liveMouseX = 0.f, m_liveMouseY = 0.f;
    std::string m_liveScriptNote;           // reported once its steps are played
    // Live overheads (ReplayWindow_AgentOverlay.cpp): the target triangle atlas, and a report of
    // what the next frame draws (the self-test asks for it).
    ComPtr<ID3D11ShaderResourceView> m_liveTargetMarkerAtlas;
    bool m_liveOverheadAtlasAttempted = false;
    bool m_liveReportOverheads = false;
    // The click-to-move marker (Gw.exe AvSelect.cpp s_targetCursor): the game's own model 9097 with
    // its own clip, played once at the clicked point by the effect player (private,
    // Character/ReplayWindow_AgentEffects.cpp). The next click replaces it.
    void LiveSpawnGroundMarker(float gameX, float gameY);
    std::string LiveGroundMarkerState() const;   // the self-test's line: model, age, the three pivots
    void LiveDumpMarkerTexture();                 // the self-test: the marker's texture 31186 as decoded, every mip
    void LiveReportGroundMarker();                // while one plays and the source asked: its state
    int m_liveMarkerCount = 0;
    float m_liveMarkerX = 0.f, m_liveMarkerY = 0.f;
    bool m_liveMarkerReport = false;
    // The top bar is the target's in a live match (GW's target frame), with its cast bar under it;
    // the player's own cast bar stands over the skill bar (ReplayWindow_Live.cpp).
    void DrawLiveTargetFrame();
    void DrawLivePlayerCastBar(int agentId, float centreX, float bottomY);
    void DrawLiveCastRow(ImDrawList* dl, const AgentReplayData& ard, ImVec2 topLeft, float width, const char* who);
    bool m_liveReportHud = false;                 // the source asked: report what the next frame draws
    std::string m_liveHudReport;
    // The sounds: the plan's state (private, Character/ReplayWindow_Sounds.cpp), and each cue it
    // sends to the engine as a report line while the source collects them.
    std::string LiveSoundState() const;
    void LiveReportAudio();                       // LiveUpdate: once, then on a change
    std::string m_liveAudioFlags;
    // The energy bars in a live match: the source's own energy, one sample a tick, read by the same
    // Track the replay's calculated energy fills (EnergyTrackFor hands these out in live mode).
    const EnergyModel::Track* LiveEnergyTrackFor(int agentId) const;
    mutable std::unordered_map<int, EnergyModel::Track> m_liveEnergyTracks;
    // What the focus HUD's energy bar drew last for the player: the display time, the value, the fill.
    double m_liveBarTime = -1.0;
    float m_liveBarEnergy = 0.f, m_liveBarFill = 0.f;
    // The skill queue: the player's queued slot (-1 none) and its press time, the sparkle's phase.
    int LiveQueuedSlot();
    float m_liveQueuedSince = 0.f;
    // GW's compass, top right in a live match (ReplayWindow_Live.cpp): the shared compass
    // (DrawCompass, ReplayWindow_Compass.cpp) round the player, with the live colours, the target's
    // outline and the self-test's report.
    void DrawLiveCompass();
    bool m_liveReportCompass = false;   // the source asked: report what the next frame's compass draws
    // GW's selection ring under the target (AvSelect art 1: texture 9089 twice, breathing), a terrain
    // decal drawn before the characters.
    std::shared_ptr<LiveSelectionRing> m_liveSelectionRing;
    std::string m_liveRingReport;       // what the last frame's selection ring drew (the compass report adds it)
    void DrawLiveSelectionRing();
    // Gw.exe AvChar 0x7F3F00 in an explorable instance: the colour of an agent's name, compass marker
    // and selection ring (green 0xFF00FF00, foes red 0xFFFF0000, the dead grey 0xFFA0A0A0).
    ImU32 LiveGwAgentColour(const AgentReplayData& ard, bool dead) const;
    // A map with no compass art of its own (no image, no world-map rectangle, e.g. the DEV Test Arena):
    // its compass ground is the map itself, seen from above as the window renders it, resampled to the
    // compass's 96 units a texel. Called from Render once the map has been ready for a moment.
    void BakeLiveCompassGroundFromMap();
    // The selection ring's half size: the agent's bounding cylinder from its model file (Gw.exe AvAgent
    // 0x7EADB0 -> 0x775CB0, FA1 slot 1, default 36), cached per agent.
    float LiveSelectionRingRadius(const AgentReplayData& ard);
    std::unordered_map<int, float> m_liveRingRadius;
    // GW's name tags in a live match (AtName frame, GW's font index 0 at 12 / 14 px): a stand-in for
    // the DAT font (Tahoma, its em 14 px), and what the last frame drew (the compass report adds it).
    ImFont* m_liveLabelFont = nullptr;
    std::string m_liveLabelReport;

    // Projectiles in flight, one per PROJECTILE line of the recording. Defined in the private
    // module, which runs them alongside the agent effects above; the frame calls only the draw,
    // once per view, after DrawAgentEffects.
    void ProjectilesPlace(int agentId, const AgentModelInstance& tmpl,
                          const std::vector<DirectX::XMFLOAT4X4>& boneMatrices,
                          const DirectX::XMFLOAT4X4& characterWorld,
                          const DirectX::XMFLOAT3& position, float heading);
    void StepProjectiles();
    void DrawProjectiles(const DirectX::XMMATRIX& view);
    void ReleaseProjectiles();   // match teardown
    std::shared_ptr<ReplayProjectiles::State> m_projectiles;

    // WHICH ANIMATION FILE A STAND-IN SHOULD PLAY, and not simply the first one that carries its
    // skeleton. Professions SHARE skeletons - male Monk and Mesmer are one rig, male Paragon and
    // Ritualist another, four female professions a fourth - but they do not share animations, and
    // the recorded animation code is resolved against whichever file this picks. Taking the first
    // match therefore gives one profession another's motions, which is what a male Mesmer moving
    // like a male Monk was.
    //
    // 0 means "no better answer than the search's", never "play nothing": a model with no entry
    // keeps the first match exactly as before, so this is additive. Called from the model load
    // worker, so it must stay a pure table lookup with no state.
    static uint32_t PreferredAnimationFileId(int profession, int sex, uint32_t hash0, uint32_t hash1);
    // The bank the recorded animation_id indexes. The file above for most characters; a character
    // whose preferred file is an idle clip of its bank gets the bank here. 0 = no better answer.
    static uint32_t AnimationIdBankFileId(int profession, int sex, uint32_t hash0, uint32_t hash1);

    // Whether this submesh of a composed character is a SURFACE. A submesh that composites by
    // adding light is a two-sided card with no back: it cannot occlude and it cannot cast, so the
    // silhouette shadow capture leaves it out. The answer comes from the same per-submesh
    // constant buffer the draw pass routes on, so the two cannot disagree. For any agent that is
    // not a composed character the buffer carries none of this and the answer is always true.
    static bool PlayerVisualSubmeshIsSurface(const PerObjectCB& cb);

    // Whether this agent has one. The stand-in skinned pass skips exactly these.
    bool HasPlayerVisual(int agentId) const;

    // The uniform scale this character is drawn at, and the offset that puts its lowest point at
    // the origin so the scale is about its feet. False when the agent has no character, and the
    // caller then keeps the model scale it already computed.
    bool PlayerVisualsPlacement(int agentId, float& scaleOut,
                                DirectX::XMFLOAT3& centreOut) const;

    // Its height and its radius in world units, after that scale - the two numbers the overlays,
    // the nameplates and the shadows anchor on. `hostScale` is this window's own multiplier.
    bool PlayerVisualsTopY(int agentId, float hostScale, float& topOut) const;
    bool PlayerVisualsRadius(int agentId, float hostScale, float& radiusOut) const;

    // The idle a character holding these items (GWCA item types, 0 = empty hand) stands in, out
    // of the rig's pinned bank. False when there is none; the caller keeps its own idle.
    bool StanceIdleRef(const AgentModelInstance& tmpl, uint32_t rightItemType,
                       uint32_t leftItemType, SegmentRef& out) const;

    // Top of the model an agent is wearing at `time`, for overlays that anchor above the head.
    float AgentModelTopY(int agentId, const AgentReplayData& ard, float groundY, float time) const;

    // --- Weapon models ---
    // Design notes: gwobserver-private/docs/WeaponModelRendering.md

    // The equipped item in one hand at one instant. Resolved from the agent snapshot, which
    // carries the item ids directly and joins against the recorded equipment stream with full
    // coverage; the EQUIP_SET/EQUIP_CLEAR walk is only a fallback for agents that have none.
    struct EquippedWeapon {
        const Equipment::ItemDef* item = nullptr;
        uint32_t modelFileId = 0;
        uint32_t itemType    = 0;
        bool     fromEventStream = false;  // true => came from EQUIP_SET, not the snapshot

        bool Valid() const { return item != nullptr && modelFileId != 0; }
    };

    EquippedWeapon ResolveEquippedWeapon(const AgentReplayData& ard, int snapIdx, uint8_t slot) const;

    // Equipment::Data::FindAtTime scans the whole event list, which is fine for a tooltip but
    // not for every agent and slot every frame. This indexes the same events by (agent, slot)
    // so the per-frame path is a binary search. Built lazily on first use.
    using EquipSlotKey = uint64_t;  // agentId << 8 | slot
    mutable std::unordered_map<EquipSlotKey, std::vector<std::pair<float, int>>> m_equipSlotTimeline;
    mutable bool m_equipSlotTimelineBuilt = false;
    void BuildEquipSlotTimeline() const;

    // One GPU resource set per distinct model_file_id, drawn once per (agent, slot) with its own
    // PerObjectCB. Weapons attach rigidly, so they need no bone palette and must not be
    // duplicated per agent the way character models are.
    struct WeaponModelTemplate {
        // Produced on the IO thread.
        std::vector<Mesh> meshes;
        std::vector<ParsedTextureEntry> parsedTextures_;
        PixelShaderType pixelShaderType = PixelShaderType::OldModel;
        bool texturesOk = false;

        // Produced on the main thread from the above, which is then released.
        std::vector<std::shared_ptr<MeshInstance>> gpuMeshes;
        std::vector<PerObjectCB> templateCBs;
        bool gpuReady = false;
    };

    std::unordered_map<uint32_t, WeaponModelTemplate> m_weaponModelTemplates;
    std::vector<uint32_t>  m_weaponModelOrder;
    int                    m_weaponModelCreateIndex = 0;
    std::thread            m_weaponModelLoadThread;
    std::atomic<bool>      m_weaponBgLoadDone{ false };
    bool                   m_weaponModelsLoading = false;
    bool                   m_weaponModelsLoaded  = false;

    // Every model_file_id the match ever puts in a hand. Main thread only — it reads the
    // equipment stream and the agent snapshots.
    void CollectHandHeldModelFileIds(std::vector<uint32_t>& out) const;

    void LoadWeaponModelsAsync();
    void LoadWeaponModelsIO();
    void StepCreateWeaponModelResources();
    void ProgressiveWeaponModelPump();
    void DrawWeaponModels();
    void DrawHeldWeapons(int agentId, const AgentReplayData& ard, int snapIdx,
                         const GW::Animation::WeaponSocket& socket,
                         const GW::Animation::AnimationController& pose,
                         const PerObjectCB& agentCB, bool& shadersBound, int& boundPixelShader,
                         const Equipment::ItemDef* fallbackMain = nullptr,
                         const Equipment::ItemDef* fallbackOff = nullptr,
                         bool portrait = false, int rigSlotKey = -1);   // -1: the agent's own slot

    bool m_showWeaponModels = true;

    // How one class of weapon attaches. Keyed by item_type, because which hand a weapon uses is
    // a property of the weapon and not of the slot it occupies: a bow is a slot-0 main-hand
    // weapon that an archer holds in the *off* hand and draws with the other.
    //
    // Rotation and scale came out identity for a sword in Phase 1 — GW authors weapon models
    // with their local origin at the grip and their axes aligned to the hand bone's frame — so
    // the correction is normally just a translation seating the hilt in the fist. They are kept
    // per type because long two-handed weapons are not guaranteed to share that.
    struct WeaponGrip {
        bool              forceOffHand = false;
        // Dual-wielded: one item record, one skin, but a blade in each hand. The off-hand slot
        // stays empty for these, so the main-hand model is drawn a second time on the other bone.
        bool              mirrorToOffHand = false;
        DirectX::XMFLOAT3 offset   { -1.f, -3.f, 0.f };
        DirectX::XMFLOAT3 rotation { 0.f, 0.f, 0.f };   // degrees, pitch/yaw/roll
        float             scale = 1.f;
    };

    WeaponGrip m_weaponGripDefault;
    std::unordered_map<uint32_t, WeaponGrip> m_weaponGrips;   // item_type -> grip
#if GWO_DEVELOPER
    uint32_t   m_weaponGripEditType = 27;                     // type shown in the editor
#endif

    void SeedWeaponGrips();
    const WeaponGrip& GripFor(uint32_t itemType) const;

    // The urn this agent is holding at the given moment, or nullptr. Ashes replace
    // whatever the agent was carrying, so this is asked before the equipment slots.
    const struct AshesSkill* AshesHeldAt(int agentId, float time) const;

    // Which bind-pose side holds the main-hand weapon. The two hand bones are mirror images, so
    // this cannot be derived from the rig. Settled visually in Phase 1: +x is the weapon hand,
    // confirmed by the shield landing in the off hand.
    bool m_weaponHandIsPositiveX = true;

#if GWO_DEVELOPER
    // Developer-only diagnostics. Compiled out entirely of public builds — the panel exists to
    // calibrate attachment against the render, which is not something a released build needs.
    bool m_showWeaponSocketWindow = false;
    void DrawWeaponSocketWindow();

    // Term-by-term view of how each player's maximum health is arrived at, so a disagreement with
    // reality can be traced to the term that caused it rather than guessed at.
    bool m_showHealthModelWindow = false;
    void DrawHealthModelWindow();

    struct WeaponPreloadStats {
        int  distinctModels = 0;
        int  resolvedModels = 0;
        int  parsedOk       = 0;
        double parseSeconds = 0.0;
        bool ran = false;
    };
    WeaponPreloadStats m_weaponPreloadStats;

    // Main thread only. This model loader runs on m_agentModelLoadThread, which is started as
    // soon as agents are classified — before StoC parsing has necessarily published
    // m_replayCtx.stocData. Reading the equipment stream from that thread races the move-assign
    // in PollStoCParseCompletion, so the measurement is taken on demand instead.
    void ProbeWeaponModels();
#endif

    // --- Loading overlay GPU resources ---
    struct OverlayVertex { float x, y, r, g, b, a; };

    Microsoft::WRL::ComPtr<ID3D11VertexShader> m_overlayVS;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_overlayPS;
    Microsoft::WRL::ComPtr<ID3D11InputLayout> m_overlayIL;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_overlayVB;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_overlayDSS;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_overlayRS;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_overlayBS;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_additiveBS;

    // --- Match loading screen ---
    using LsClock = std::chrono::steady_clock;
    TextureCache m_lsTexCache;
    std::string  m_lsBgPath;
    LsClock::time_point m_lsStartTime;
    bool  m_lsStartTimeSet = false;
    bool  m_lsHitReady     = false;
    LsClock::time_point m_lsReadyTime;

    // Guild cape display on loading screen
    GuildCapeCache m_capeCache;
    bool  m_capeCacheInitialized = false;
    ImTextureID m_capeTexTeam1 = nullptr;
    ImTextureID m_capeTexTeam2 = nullptr;
    bool  m_capeTexturesResolved = false;
    void  InitCapeCache();
    void  ResolveCapeTextures();
    void  DrawMatchInfoOverlay(ImDrawList* dl, ImVec2 display, float alpha);

    // Post-loading overlay fade (guild cards persist into replay, synced to replay time)
    float m_matchOverlayStartTime = 0.f;
    bool  m_matchOverlayActive = false;

    std::string GetMatchLoadingBgPath() const;
    static const char* GetMapScreenshotFile(int mapId);
    static const char* GetMapNameForLoading(int mapId);

    // --- Auto Camera system ---
    struct AutoCameraConfig {
        float lookaheadSec    = 3.f;
        float hpThreshold     = 0.70f;
        float minDwellTime    = 5.f;
        bool  focusDeath      = true;
        bool  focusLowHp      = true;
        bool  focusLord       = true;
        bool  focusFlag       = true;
        bool  focusRez        = true;
        bool  focusIsolated   = true;
        bool  focusFlagCarry  = true;
    };

    struct AutoCameraState {
        int         currentTarget   = -1;
        int         currentPriority = 0;
        float       dwellTimer      = 0.f;
        float       switchCooldown  = 0.f;
        std::string currentReason;
        bool        lerpActive      = false;
        float       lerpElapsed     = 0.f;
        float       lerpDuration    = 0.5f;
        DirectX::XMFLOAT3 lerpFrom{};
    };

    struct AutoCamDebugEntry {
        int         agentId = 0;
        std::string name;
        float       hpPct       = 0.f;
        float       dmgRate     = 0.f;
        float       projectedHp = 0.f;
        int         score       = 0;
        std::string reason;
        bool        disqualified = false;
        std::string disqualReason;
    };
    std::vector<AutoCamDebugEntry> m_autoCamDebug;
    bool m_autoCamShowDebug = false;

    bool            m_autoCameraEnabled = false;
    bool            m_showAutoCameraPanel = false;
    AutoCameraConfig m_autoCamCfg;
    AutoCameraState  m_autoCamState;

    void UpdateAutoCamera(float dt);
    void DrawAutoCameraPanel();
    void DrawAutoCameraDebugPanel();
    void LoadAutoCamSettings();
    void SaveAutoCamSettings();
    float EstimateProjectedHp(const AgentReplayData& ard, float time, float lookahead) const;
    float EstimateProjectedHpEx(const AgentReplayData& ard, float time, float lookahead, float* outDmgRate) const;
    bool  WillAgentDie(const AgentReplayData& ard, float time, float lookahead) const;
    bool  IsAgentTakingDamage(int agentId, float time, float window = 1.5f) const;
    bool  IsAgentIsolated(const AgentReplayData& ard, float time, float radius = 2500.f) const;
    bool  IsAgentCastingRez(const AgentReplayData& ard, float time) const;

    // --- Top View mode ---
    bool  m_topViewActive         = false;
    bool  m_topViewTransitioning  = false;
    float m_topViewTransTimer     = 0.f;
    float m_topViewTransDuration  = 1.0f;

    // Saved state before entering top view
    DirectX::XMFLOAT3 m_tvSavedPos{};
    float              m_tvSavedYaw   = 0.f;
    float              m_tvSavedPitch = 0.f;
    CameraMode         m_tvSavedCamMode = CameraMode::Free;
    int                m_tvSavedFollowId = -1;
    float              m_tvSavedFollowDist = 0.f;
    float              m_tvSavedFollowYaw  = 0.f;
    float              m_tvSavedFollowPitch = 0.f;
    bool               m_tvSavedAutoCam    = false;
    int                m_tvSavedFogPerspective = 0;
    bool               m_tvSavedSkillIcons = true;
    bool               m_tvSavedSkillLasers = true;
    bool               m_tvSavedLodEnabled = false;
    bool               m_tvSavedShow3DLabels = true;
    bool               m_tvSavedNamePanel    = false;

    // Transition interpolation endpoints
    DirectX::XMFLOAT3 m_tvTransFrom{};
    float              m_tvTransFromYaw   = 0.f;
    float              m_tvTransFromPitch = 0.f;
    DirectX::XMFLOAT3 m_tvTransTo{};
    float              m_tvTransToYaw     = 0.f;
    float              m_tvTransToPitch   = 0.f;

    void EnterTopView();
    void ExitTopView();
    void UpdateTopViewTransition(float dt);
    DirectX::XMFLOAT3 ComputeTopViewPosition() const;

    // --- Piano Roll Panel ---
    bool  m_showPianoRoll       = false;
    int   m_pianoRollZoomIdx    = 2;   // index into zoom table: 0=±5s,1=±10s,2=±15s,3=±30s,4=±60s
    int   m_pianoRollHoverRow   = -1;  // agent id of hovered row (-1 = none)
    bool  m_pianoRollTeam1Open  = true;
    bool  m_pianoRollTeam2Open  = true;
    bool  m_pianoRollCardOpen   = true;  // the spike card on the right (hidden behind a bar when false)
    bool  m_pianoRollMonksOpen  = true;  // the Monk cards at the bottom
    float m_pianoRollZoomToast  = -10.f; // timestamp when zoom toast was triggered
    std::vector<int> m_pianoRollPinned;  // players picked on the roll (ctrl+click adds): their casts are linked
    int   m_pianoRollPinDir     = 0;     // what the picked players show: 0 both ways, 1 their casts out, 2 the casts on them
    bool  m_pianoRollPinFromSpike = false; // the pick came from a spike (bar, arrows): it follows the card
    bool  m_pianoRollHideRest   = false; // the casts outside the pick hidden instead of faded
    bool  m_pianoRollFollowSpikes = true; // the card (and a pick made from it) moves to the spike at the playhead
    bool  m_pianoRollLanes      = true;  // the thin "incoming" lane under each player row
    int   m_pianoRollSpikeSel   = -1;    // spike picked with the card's arrows or the spike bar
    int   m_pianoRollMonkSel    = -1;    // Monk card picked: the spike bar marks the spikes they answered

    // One cast for the shared hover table: the event and who cast it.
    struct CastRef { const SkillUseEvent* ev; int casterId; };

    // Spikes: 3+ enemy damage skills hitting one player within 1.5 s (owner's definition), with the
    // allied prots and heals cast on that player around it. Built once per match.
    struct SpikeInfo
    {
        int   target   = -1;
        float cue      = 0.f;   // first enemy cast START - the moment a Monk can read it
        float firstHit = 0.f;
        float lastHit  = 0.f;
        std::vector<CastRef> hits;      // the enemy damage skills, in hit order
        std::vector<CastRef> answers;   // allied prots / heals on the target, in start order
        float lowHp = -1.f;             // lowest health fraction from the first cast to 1 s after the last hit
    };
    std::vector<SpikeInfo> m_spikes;
    bool m_spikesBuilt = false;
    void BuildSpikes();
    bool IsSpikeDamageSkill(int skillId) const;
    bool IsSpikeAnswerSkill(int skillId) const;
    int  PianoRollCardSpike(float now) const;
    void DrawPianoRollSpikeBar(float winStart, float winEnd, int cardSpike);
    void DrawPianoRollSpikeCard(int cardSpike);
    void DrawPianoRollMonkCards();
    // What one prot did while it was up on the player: the enemy hits it was there for, and the
    // Health its own heal packets gave back (Spirit Bond, Reversal of Fortune, Life Sheath, Shielding
    // Hands' end). isProt is false for a cast that put no effect on the player (a plain heal).
    struct ProtUse { bool isProt = false; int hits = 0; int healedBack = 0; float start = 0.f, end = 0.f;
                     // What it spared the player (ProtEfficiency, private): the kind of prot and its figures.
                     int kind = 0; int reversed = 0, offset = 0, prevented = 0, endHeal = 0, healBoost = 0, capped = 0;
                     bool estimate = false; };
    ProtUse PianoRollProtUse(const CastRef& answer, int target) const;

    void DrawPianoRollPanel();

    // --- Highlights: play only the key moments of the match (ReplayWindow_Highlights.cpp) ---
    // The state lives in the .cpp; the follow camera reads m_followCenterBias, the playback engine
    // HighlightsPlaybackSpeed, the agent draws HighlightsHidesAgent.
    struct HighlightsState;
    struct HighlightsStateDeleter { void operator()(HighlightsState* p) const; };
    std::unique_ptr<HighlightsState, HighlightsStateDeleter> m_hl;
    DirectX::XMFLOAT3 m_followCenterBias{0.f, 0.f, 0.f};   // added to the follow orbit's centre
    HighlightsState& HL();
    bool  HighlightsActive() const;
    float HighlightsMomentSpeed() const;
    void  LoadHighlightsSettings();
    void  SaveHighlightsSettings() const;
    void  BuildHighlights();
    void  RefreshHighlightsSelection();
    void  ToggleHighlights();
    void  HighlightsStep(int dir);
    void  JumpToHighlight(int index);
    float HighlightsPlaybackSpeed(float dt);
    void  UpdateHighlights(float dt);
    bool  HighlightsHidesAgent(int agentId) const;
    void  DrawHighlightsFilter();
    void  BuildHighlightsMask(std::vector<DirectX::XMFLOAT4>& out) const;
    // The play bar's Highlights toggle (Loop's style): its width, then the button at (x, y).
    float HighlightsButtonWidth() const;
    void  DrawHighlightsButton(float x, float y, float h);
    void  DrawHighlightsTimelineMarkers(float trackX, float trackW, float trackY, float trackH, float maxT);
    std::string HighlightsSpeedLabel() const;
    void  DrawHighlightsCard();
    void  DrawHighlightsPanel();
    void  ConfigureClipForHighlight(int index);
    void  OpenHighlightClip(int index);
    bool  HighlightsBatchRunning() const;
    void  StartHighlightsBatch();
    void  UpdateHighlightsBatch();
    void  WriteHighlightsDebug();   // GWO_HIGHLIGHTS_DEBUG: %TEMP%\gwo_highlights_<match>.txt
    struct HighlightShot;
    bool  FrameHighlight(int index, float t, float refYaw, float aspect, HighlightShot& out) const;
    void  UpdateHighlightsSecond(float dt, const DirectX::XMFLOAT3& mainTarget, float fullAspect);
    void  RenderHighlightsSecondView();
    void  DrawHighlightsSplit();
    void  ProbeHighlightAngle(int slot, const HighlightShot& shot, float dt);
    bool  HighlightPlaying(int i, float t) const;
    bool  HighlightOver(int i, float t) const;
    bool  HighlightsRelated(int a, int b) const;
    int   HighlightsOverheadMode() const;
    bool  HighlightsHidesInterface() const;
    bool  LeaveHighlightsCleanScreen();
    void  ApplyHighlightsMouseBlock();
    void  FilterHighlightsDrawData(ImDrawData* dd);

    // Cached from ImGui overlay for use in Update() (suppresses camera keys)
    bool m_imguiWantTextInput = false;

    // --- Match Notepad ---
    bool m_showNotepad = false;
    std::string m_notepadBuffer;
    std::string m_notepadMatchId;

    void DrawNotepad();

    // --- Ribbon toolbar (collapsible strip docked to the top edge) ---
    bool  m_ribbonPinned    = false;            // persisted in ui_layout.json
    float m_ribbonReveal    = 0.f;              // 0 = collapsed, 1 = expanded
    float m_ribbonIdleTimer = 1e9f;             // starts collapsed until revealed
    bool  m_ribbonMoreOpen  = false;            // overflow popup holds it open

    // Bottom edge of the strip in screen space, republished every frame by
    // DrawRibbonToolbar() (equal to the work-area top when the ribbon is
    // closed). Top-anchored HUD elements read this so they can sit under the
    // strip and follow its collapse animation instead of being overlapped.
    float m_ribbonBottomY   = 0.f;
    // Top edge of the event timeline strip, republished every frame (viewport bottom when the
    // strip is down). Screen-anchored HUDs read it to stay clear of it, the way the followed
    // agent's health bar rides m_ribbonBottomY at the top of the screen.
    // FLT_MAX until the first publish, so a reader that runs before it sees "no obstruction"
    // rather than an obstruction pinned to the top of the screen.
    float m_eventTimelineTopY = FLT_MAX;

    // Extra drop, in pixels, applied to the followed agent's HUD so it clears the
    // drawing strip when that has been parked over it. Tweened rather than snapped,
    // so the bar slides the way it already does under the ribbon's collapse
    // animation. m_followedHudLastFrame lets the first frame of a newly shown HUD
    // start settled instead of sliding into place.
    float m_followedHudDropY     = 0.f;
    int   m_followedHudLastFrame = -1;

    void DrawRibbonToolbar();

    // --- Search bar (ReplayWindow_Search.cpp) ---
    // A field in the ribbon (Ctrl+F) that finds a panel or toggle by name or keyword and opens
    // it. The ribbon republishes its buttons every frame as entries, with their screen rects,
    // so a pick can ring the button it came from: the search also teaches where things live.
    struct SearchEntry
    {
        std::string           name;
        const char*           where    = "";      // "Combat & stats", "Play bar"...
        const char*           desc     = nullptr; // the ribbon tooltip; its first line is shown
        char                  kind     = 'P';     // 'P' panel, 'T' toggle, 'A' action
        std::function<bool()> get;                // on / open; empty for actions
        std::function<void()> run;                // flips, opens, or acts; empty = only shows where
        int                   shortcut = 0;       // ImGuiKey, 0 when unbound
        bool                  hasRect  = false;   // a ribbon button: ringed after a pick
        ImVec2                rectMin{}, rectMax{};
    };
    std::vector<SearchEntry> m_searchEntries;     // rebuilt every frame by the ribbon
    char  m_searchBuf[96]       = {};
    bool  m_searchOpen          = false;          // the result list is showing
    bool  m_searchWantFocus     = false;          // Ctrl+F: focus the field once it is drawn
    double m_searchOpenTime     = 0.0;            // a short grace before an unfocused list closes
    int   m_searchSel           = 0;
    std::string m_searchFlashName;                // the entry just picked: ringed in the ribbon
    double m_searchFlashUntil   = 0.0;
    std::string m_searchToast;                    // "Opened X - in the ribbon: Y"
    std::vector<std::string> m_searchRecent;      // names, most recent first
    void AddSearchExtras(std::vector<SearchEntry>& out);
    void DrawReplaySearch(float x0, float x1, float rowY, float rowH, float alpha, bool interact);
    bool SearchKeepsRibbonOpen() const;

    // --- Minimap ---
    bool  m_minimapEnabled       = false;
    float m_minimapZoom          = 1.0f;     // 1.0 = full map, >1 = zoomed in
    float m_minimapPanX          = 0.f;      // world-unit pan offset
    float m_minimapPanZ          = 0.f;
    bool  m_minimapShowLabels    = true;
    bool  m_minimapShowProfession = false;
    bool  m_minimapCursorActive  = false;   // true while a software cursor is drawn over the minimap

    // Resurrection Shrine -> team (1=blue, 2=red) attribution, computed once at
    // map load by nearest guild lord. Shrines are static so this never changes.
    std::unordered_map<int, int> m_resShrineTeam;
    bool  m_resShrineTeamComputed = false;
    int   m_minimapWidth         = 400;
    int   m_minimapHeight        = 400;
    DirectX::XMFLOAT4X4 m_minimapViewProj{};

    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_minimapTexture;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   m_minimapRTV;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_minimapDepthTexture;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   m_minimapDSV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_minimapSRV;
    bool m_minimapResourcesReady = false;

    void InitMinimapResources();
    void RenderMinimap();
    void DrawMinimapPanel();

    // --- GW's compass (ReplayWindow_Compass.cpp) ---
    // The game's three-layer model (frame 143016, cardinal ring 143015, glass 143017) over the map's
    // compass ground, and the agents' markers (50465, outline 50466). The replay draws it round the
    // followed player (DrawReplayCompass, beside the minimap, not instead of it); a live window draws
    // it round its own player.
    struct CompassAgentPos { float x = 0.f, y = 0.f; bool dead = false; };   // recorded (x, y)
    struct CompassMarkStyle
    {
        ImU32 colour = 0;
        bool  foe = false;          // the foe passes (dead foes, living foes)
        bool  spiritKind = false;   // the triangle pass: spirits, minions, NPCs
    };
    struct CompassView
    {
        ImDrawList* dl = nullptr;
        ImVec2 topLeft{};
        float side = 0.f;                     // the model's side on the screen, in pixels
        int   centreId = -1;
        float centreX = 0.f, centreY = 0.f;   // the centre agent's recorded (x, y)
        float cameraYaw = 0.f;                // the follow camera's yaw: up the compass is its forward
        int   targetId = -1;                  // outlined; -1 none
        // An agent's place and state at the frame's time; false leaves it off the compass.
        std::function<bool(int id, const AgentReplayData& ard, CompassAgentPos& at)> place;
        std::function<CompassMarkStyle(const AgentReplayData& ard, bool dead)> style;
        std::string* report = nullptr;        // when set: what was drawn is appended, one entry per marker
    };
    void DrawCompass(const CompassView& v);
    // Bakes the map's compass ground once (its own image, else its part of the continent's world map,
    // else the tiled 9153). Returns true on the call that tried; `baked` receives the image when made.
    // `keepBase`: keep it for a later rebake from the map's render (a map with no compass art).
    bool EnsureCompassGround(const char* who, bool keepBase, std::vector<uint32_t>* baked);
    void DrawReplayCompass();
    std::shared_ptr<CompassGround> m_compassGround;
    bool m_showCompass       = true;    // persisted as the panel "compass" (visibility and place)
    bool m_replayCompassOff  = false;   // a window that draws its own compass (live mode) sets it
    // Saves the whole map from above once per map, for the Library's Map tab.
    void CaptureTopDownMapImage();
    bool m_mapImageCaptureTried = false;
public:
    bool MapImageCaptureTried() const { return m_mapImageCaptureTried; }
private:

    // --- Picture-in-Picture (Split Camera) ---
    bool  m_pipEnabled       = false;
    int   m_pipTargetAgent   = -1;
    int   m_pipPrevTarget    = -1;
    int   m_pipManualAgent   = -1;   // -1 = auto-detect, >=0 = pinned to specific agent
    float m_pipDwellTimer    = 0.f;
    float m_pipFollowDist    = 350.f;
    float m_pipFollowYaw     = 0.f;
    float m_pipFollowPitch   = 0.6f;
    bool  m_pipHovered       = false;
    int   m_pipWidth         = 480;
    int   m_pipHeight        = 270;

    DirectX::XMFLOAT4X4 m_pipViewProj{};              // cached for overlay projection
    DirectX::XMFLOAT3   m_pipCamPos{};

    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_pipTexture;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView>   m_pipRTV;
    Microsoft::WRL::ComPtr<ID3D11Texture2D>          m_pipDepthTexture;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView>   m_pipDSV;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_pipSRV;
    bool m_pipResourcesReady = false;

    uint64_t m_frameCount = 0;
    uint64_t m_lastAnimUpdateFrame = 0;

    void InitPiPResources();
    void RenderPiP();
    void RenderSecondaryView(const DirectX::XMFLOAT3& camPos, float yaw, float pitch, float fovRad, int width, int height,
                             ID3D11RenderTargetView* rtv, ID3D11DepthStencilView* dsv, DirectX::XMFLOAT4X4* outViewProj);
    void UpdatePiPTarget();
    void DrawPiPPanel();
    // The watched player's HUD along the bottom of the split camera's image: name, effects,
    // energy, health and skill bar, with the main HUD's own renderers at a smaller scale.
    void DrawPiPHud(ImDrawList* dl, ImVec2 imgPos, float imgW, float imgH);
    bool m_pipHudOverhead = true;   // damage / heal / energy numbers over the watched player
    bool m_pipHudEffects  = true;
    bool m_pipHudEnergy   = true;
    bool m_pipHudSkills   = true;

    // --- Player Info Panel ---
    bool m_showPlayerInfoPanel = false;
    int  m_playerInfoAgentId   = -1;

    struct WeaponSetEntry {
        uint16_t mainId   = 0;   // weapon_item_id   (identity key part 1)
        uint16_t offId    = 0;   // offhand_item_id   (identity key part 2)
        uint16_t weapCat  = 0;   // weapon_type       (for icon resolution)
        uint8_t  mainType = 0;   // weapon_item_type  (for icon resolution)
        uint8_t  offType  = 0;   // offhand_item_type (informational)
        float    firstSeen = 0.f; // timestamp of first appearance
        int        disambig   = 0;   // >0 if multiple sets share same icon appearance (subscript number)
        BundleType bundleType = BundleType::Unknown;
    };
    struct PlayerWeaponSets {
        int agentId = -1;
        std::vector<WeaponSetEntry> sets;
        bool built = false;
    };
    PlayerWeaponSets m_pipWeaponSets;
    // The focused-player HUD follows the camera while the panel follows whatever was clicked,
    // so the two need separate caches or they rebuild each other's sets every frame.
    PlayerWeaponSets m_hudWeaponSets;

    // The character panel's weapon combinations (ReplayWindow_CharacterPanel.cpp): BuildWeaponSets'
    // list for one player, with how long each set was in his hands and the damage he took meanwhile.
    // Built once per player; a time is answered by binary search, never by a rescan.
    struct WeaponSetTimeline {
        int    agentId = -1;
        size_t snapshotCount = 0, ledgerLines = 0, bundleCarriers = 0;   // what it was built from
        int    ledgerState = -1;
        PlayerWeaponSets sets;
        // [0] unknown equipment, [k + 1] sets.sets[k]: the stretches counted for it (time order) with
        // the time before each, and the damage taken with it in hand (time order) with running sums.
        struct Bucket {
            std::vector<float> t0, t1, timeBefore;
            std::vector<float> hitT;
            std::vector<long long> damageThrough;
        };
        std::vector<Bucket> buckets;
        std::vector<std::pair<float, int>> held;   // (time, bucket) at every change of hands
        int   BucketAt(float t) const;
        float TimeUpTo(int bucket, float t) const;
        long long DamageUpTo(int bucket, float t) const;
    };
    std::unordered_map<int, WeaponSetTimeline> m_weaponSetTimelines;
    const WeaponSetTimeline& WeaponSetTimelineFor(int agentId);

    struct PipSkillStat {
        int   skillId     = 0;
        int   totalCasts  = 0;
        float castPct     = 0.f;
        struct TargetBreakdown {
            int         targetId = 0;
            std::string name;
            uint8_t     teamId   = 0;
            int         count    = 0;
            float       pct      = 0.f;
        };
        std::vector<TargetBreakdown> targets;
    };

    void OpenPlayerInfoPanel(int agentId);
    void ClosePlayerInfoPanel();
    void DrawPlayerInfoPanel();
    void BuildWeaponSets(int agentId, PlayerWeaponSets& out) const;
    // Item tooltip for one set — shared with the focused-player HUD so both read identically.
    void DrawWeaponSetTooltip(const WeaponSetEntry& ws);
    std::vector<PipSkillStat> BuildSkillStats(int agentId, float currentTime) const;

    // --- Party-row player context menu (ReplayWindow_PlayerContextMenu.cpp) ---
    // Right-click, the row's "..." button or Shift+F10 / Menu on a focused row. The overrides it
    // writes are per player and explicit; a ReplayWindow is one match, so they never reach another
    // replay even when it reuses the agent ids.
    std::unordered_map<int, std::array<bool, kRingTypeCount>> m_ringOverrides; // drawn instead of the toolbar's types (all false = hidden), whatever the toolbar's master/team/hidden state
    std::unordered_set<int> m_laserForcedAgents;   // casters shown whatever the toolbar's master/team/profession filters
    bool  m_laserSoloActive         = false;       // "Show only": only m_laserSoloAgents cast lasers; the toolbar selection
    std::unordered_set<int> m_laserSoloAgents;     // underneath is left untouched, so "Restore" is just switching this off
    int   m_playerMenuAgentId       = -1;          // the target captured when the menu opened
    int   m_playerMenuRequestAgent  = -1;          // open the menu for this agent this frame
    bool  m_playerMenuRequestByKey  = false;
    bool  m_playerMenuOpenedByKey   = false;
    bool  m_playerMenuWasOpen       = false;
    bool  m_playerMenuActionTookFocus = false;     // an action brought a panel forward: focus stays there
    bool  m_playerMenuBlocksHotkeys = false;       // open this frame or last: the replay hotkeys stand down
    int   m_playerMenuReturnFocusAgent = -1;       // party row to give keyboard focus back to
    bool  m_playerMenuReturnFocusNav   = false;    // ...with the nav highlight (the menu was keyboard-driven)
    std::string m_pendingWindowFocus;              // bring this panel forward (retried a few frames: it may not exist yet)
    int   m_pendingWindowFocusTries = 0;
    ImVec2 m_playerMenuAnchor       = ImVec2(0, 0); // where a keyboard-opened menu appears (under the row)
    int   m_pianoRollHighlightAgent = -1;          // highlights cleared when their panel closes
    int   m_moraleHighlightAgent    = -1;
    int   m_lordDmgHighlightAgent   = -1;
    void  RequestPlayerContextMenu(int agentId, bool byKeyboard);
    void  DrawPlayerContextMenu();
    void  EffectiveRingTypes(int agentId, const AgentReplayData& ard, bool out[kRingTypeCount]) const;
    void  SetPlayerLasersShown(int agentId, bool show);
    bool  PlayerHeatmapLayerShown(int agentId) const;
    void  ShowPlayerHeatmapLayer(int agentId);
    void  OpenPlayerCombatLog(int agentId, bool damage);
    void  OpenPlayerSkillAnalytics(int agentId);

    // --- Focused-player HUD (ReplayWindow_FocusedPlayerHud.cpp) ---
    // Screen-space overlay shown only while the camera follows a player, alongside
    // DrawFollowedAgentHUD's health/cast bars. Weapon sets are the first element.
    bool m_showFocusHud = true;
    void DrawFocusedPlayerHud();
    void DrawFocusHudWeaponSets(int agentId);
    void DrawFocusHudSkillBar(int agentId);
    // Right of the skill bar: the casts aimed at the followed player (top row, piles stacking
    // upwards) and their own casts (bottom row) on one short timeline around the playhead,
    // future included.
    bool  m_showFocusCasts = true;
    float m_focusHudRightLimitX = 0.f;   // left edge of the weapon sets this frame (the strip stops there)
    void DrawFocusHudCastStrip(int agentId, ImVec2 tl, float width, float height, float slot);
    void DrawCastTableTooltip(std::vector<CastRef> rows, const char* headline = nullptr);
    // The eight slots alone (icons, frames, recharge, markers, in-use sparkle), top-left at rowTL.
    void DrawFocusHudSkillSlots(ImDrawList* dl, int agentId, ImVec2 rowTL, float slot, float scale, bool hoverable);
    // `rowTopLeft` is the bottom row's; full rows wrap upwards. Returns the rows used.
    int  DrawFocusHudEffectBar(int agentId, ImVec2 rowTopLeft, float side, float rowWidth);
    int  m_focusHudEffectRows = 1;   // last frame's effect rows: the skill bar window's height
    float DrawFocusHudFixedEffects(int agentId, ImVec2 rowTopLeft, float side);   // returns the width used
    // The tooltips of an effect icon and of the morale icon, shared by the HUD and the party strip.
    void DrawEffectIconTooltip(const EffectTimeline::Effect& e, int agentId, bool removed);
    void DrawMoraleTooltip(int morale, int deaths, int boosts);
    // Morale + effects beside a party window row, as Iris draws them beside GW's party window: the
    // icons start at anchorX and run away from the window (leftwards when toLeft), centred on the
    // row; clipY0..clipY1 is the window's visible band. Icon size and the widest strip below.
    static float PartyEffectIconSize(float rowH) { return std::round(std::clamp(rowH * 0.95f, 12.f, 26.f)); }
    static constexpr int kPartyEffectsMax = 8;   // "+N" past this many effects
    static float PartyEffectStripWidest(float rowH) { return (kPartyEffectsMax + 3) * (PartyEffectIconSize(rowH) + 1.f) + 6.f; }
    void DrawPartyEffectStrip(int agentId, float anchorX, bool toLeft, float rowY, float rowH, float clipY0, float clipY1);
    // `usedAt`: the instant whose rank the green numbers read (a signet can scale on another
    // attribute for a while); negative = the replay's current time.
    void DrawGameSkillTooltip(int skillId, int agentId, const SkillCooldownState* cd, float usedAt = -1.f,
                              bool rankNote = false);
    void DrawFocusHudHealthBar(const AgentReplayData& ard, ImVec2 b0, ImVec2 b1, float scale);
    void DrawFocusHudEnergyBar(const AgentReplayData& ard, ImVec2 b0, ImVec2 b1, float scale);
    // Energy tooltips (ReplayWindow_Energy.cpp): the bar's, the confidence lamp's, and the
    // "why" list both use.
    void DrawEnergyBarTooltip(const AgentReplayData& ard, const EnergyModel::Track& track, float lift, bool reasons);
    void DrawEnergyConfidenceTooltip(const EnergyModel::Track& track);
    void DrawEnergyDoubts(const EnergyModel::Track& track, float t);
    // The energy strip under a party row's health bar. Players only.
    void DrawPartyEnergyBar(ImDrawList* dl, const AgentReplayData& ard, ImVec2 b0, ImVec2 b1) const;
    // The followed player's bar in display order: the recorded bar, then any skill seen used
    // that it lacks, sorted the way the player info panel sorts them.
    std::vector<int> SkillBarDisplayOrder(int agentId) const;

    // --- Skill Analytics Panel ---
    struct SkillAnalyticsStat {
        int   skillId      = 0;
        int   totalCasts   = 0;
        int   cancelled    = 0;
        int   interrupted  = 0;
        int   totalDamage  = 0;
        int   totalHealing = 0;
        struct TargetBreakdown {
            int         targetId    = 0;
            std::string name;
            uint8_t     teamId      = 0;
            int         primaryProf = 0;
            int         castCount   = 0;
            float       castPct     = 0.f;
            int         damage      = 0;
            int         healing     = 0;
        };
        std::vector<TargetBreakdown> targets;
    };

    struct PlayerAnalytics {
        int         agentId       = 0;
        std::string playerName;
        uint8_t     teamId        = 0;
        int         primaryProf   = 0;
        int         secondaryProf = 0;
        int         playerNumber  = 0;
        int         totalDamage   = 0;
        int         totalHealing  = 0;
        std::vector<SkillAnalyticsStat> skills;
    };

    bool  m_showSkillAnalytics      = false;
    // The Stats panel: the Library's Stats table over the replay (ReplayWindow_BattleLedger.cpp).
    bool  m_showStatsPanel          = false;
    int   m_statsPanelScope         = 1;   // 0 full match, 1 up to now, 2 last 30 s
    int   m_statsFileState          = 0;   // 0 not read, 1 reading next frame, 2 ready, 3 unavailable
    std::shared_ptr<struct StatsTableFile> m_statsFile;
    bool  m_analyticsShowTeam[2]    = { true, true };
    bool  m_analyticsProfFilter[10] = { true, true, true, true, true, true, true, true, true, true };
    float m_analyticsCacheTime      = -1.f;
    std::vector<PlayerAnalytics> m_analyticsCache;
    std::unordered_set<uint64_t> m_analyticsExpandedSkills;
    std::unordered_set<int> m_analyticsOpenPlayers;

    std::vector<PlayerAnalytics> BuildAllPlayerAnalytics(float currentTime) const;
    void DrawSkillAnalyticsPanel();
    void DrawSkillAnalyticsPlayerPopups();

public:
    // --- Damage & Healing panel (the Battle Ledger, ReplayWindow_BattleLedger.cpp) ---
    // One line per damage / heal / prevention packet, with the number its floater showed and the
    // skill the damage attribution named, and one per interrupt attempt. Built once per match.
    // The types and the view are shared with the Library's Stats tab (BattleLedger.h).
    using LedgerKind      = BattleLedger::Kind;
    using LedgerLine      = BattleLedger::Line;
    using LedgerInterrupt = BattleLedger::Interrupt;
    static constexpr int kLedgerRowMinions      = BattleLedger::kRowMinions;
    static constexpr int kLedgerRowPets         = BattleLedger::kRowPets;
    static constexpr int kLedgerRowDegenUnknown = BattleLedger::kRowDegenUnknown;
    static constexpr int kLedgerRowCatapult = BattleLedger::kRowCatapult;
    static constexpr int kLedgerRowCoral    = BattleLedger::kRowCoral;
    static constexpr int kLedgerRowAcid     = BattleLedger::kRowAcid;
    static constexpr int kLedgerRowFlux     = BattleLedger::kRowFlux;
    static constexpr int kLedgerRowMiasma   = BattleLedger::kRowMiasma;
    static constexpr int kLedgerRowWater    = BattleLedger::kRowWater;
    static constexpr bool IsLedgerMapRow(int key) { return BattleLedger::IsMapRow(key); }
    static constexpr int LedgerDegenRow(int condition, int cause) { return BattleLedger::DegenRow(condition, cause); }
    static constexpr bool IsLedgerDegenRow(int key) { return BattleLedger::IsDegenRow(key); }
    static constexpr int LedgerDegenCondition(int key) { return BattleLedger::DegenCondition(key); }
    static constexpr int LedgerDegenCause(int key) { return BattleLedger::DegenCause(key); }
private:
    void BuildBattleLedger() const;
    void DrawBattleLedgerPanel();
    void DrawStatsPanel();
    mutable std::vector<LedgerLine> m_ledger;
    mutable std::vector<LedgerInterrupt> m_ledgerInts;
    mutable bool m_ledgerBuilt = false;
    mutable bool m_ledgerUsedAttributes = false;
    // The view's copy: the lines, who is who, the players' skill uses (FillLedgerData).
    mutable BattleLedger::Data m_ledgerData;
    void FillLedgerData() const;

    // --- Incoming effect display ---
    enum class IncomingEffectType { Damage, Heal, Interrupt, Condition, Hex, BasicAttack, Energy };
    struct IncomingEffect {
        int             skillId     = 0;
        std::string     label;
        IncomingEffectType type     = IncomingEffectType::Damage;
        float           spawnTime   = 0.f;
        // Laid out by the client's floater rules (OverheadFloaters) when it spawns: its sideways
        // offset and box in floater units, the base scale it spawned with, and which spline it rides.
        float           xOffset     = 0.f;
        float           boxWidth    = 0.f;
        float           baseScale   = 1.f;
        OverheadFloaters::Motion motion = OverheadFloaters::Motion::Loss;
        bool            dealt       = false;   // damage the followed player dealt: the yellow digits
    };
    static constexpr float kEffectLifetime  = OverheadFloaters::kLifetime;
    std::vector<IncomingEffect> m_incomingEffects;
    float m_lastEffectScanTime = -1.f;
    int   m_focusedAgentId     = -1;
    bool  m_floaterToggle      = false;   // the client's left/right switch, flips on every spawn

    // The numbers over everyone but the followed player, per agent. Each keeps the place and size it
    // spawned with, as the followed player's do.
    struct AgentFloaters {
        std::vector<IncomingEffect> live;
        bool toggle = false;
    };
    std::map<int, AgentFloaters> m_floatersOverPlayers;
    float m_floatersOverPlayersScanTime = -1.f;
    int   m_floatersOverPlayersFollowed = -1;

    // The client's layout of new floaters among the live ones on the same agent: `batch` is placed
    // in time order and appended to `live`.
    void  PlaceFloaters(std::vector<IncomingEffect>& live, std::vector<IncomingEffect>& batch,
                        bool& toggle, float baseScale) const;
    float FloaterBaseScale(int agentId, float time) const;
    static constexpr float kFloaterTextSize = 16.f;   // our own text floaters, in floater units
    static constexpr float kFloaterDigitScale = 0.8f; // the owner's choice: digits a little under the client's size
    static bool  FloaterUsesDigits(const IncomingEffect& e);
    static bool  FloaterHasIcon(const IncomingEffect& e);
    static float FloaterBoxWidth(const IncomingEffect& e);
    static OverheadFloaters::Motion FloaterMotion(const IncomingEffect& e);
    // One floater at its age, `anchor` the agent's point on screen, `view` the pixel factor of the
    // view it is drawn in (1 in the main view).
    void  DrawFloater(ImDrawList* dl, const IncomingEffect& e, float now, float anchorX, float anchorY,
                      float view);

    // Bitmap font textures for GW-style floating numbers
    BitmapFont m_damageBitmapFont;
    BitmapFont m_healBitmapFont;
    BitmapFont m_energyBitmapFont;   // the client's purple digits (texture 265569), energy gains
    BitmapFont m_dealtBitmapFont;    // the client's yellow digits (texture 265568), damage the followed player deals
    void EnsureBitmapFontsLoaded();

    void UpdateIncomingEffects();
    // What lands on agentId in (from, to]: the overhead numbers and icons, for the main view's
    // followed player and the split camera's alike.
    void ScanIncomingEffects(int agentId, float from, float to, std::vector<IncomingEffect>& batch);
    // The energy model's gains and drains over every OTHER player on screen (the followed one has
    // them among its incoming effects): a "Fear Me!" shows its "-4" over each foe it reached.
    void RenderEnergyPopsOverPlayers();
    void UpdateFloatersOverPlayers();
    void RenderIncomingEffects();
    // A second view (the Split Camera, Highlights' right half): what floats over its picture, and
    // the numbers over the one agent it watches, in a list of its own.
    void DrawSecondaryViewOverlay(ImDrawList* dl, const DirectX::XMFLOAT4X4& viewProj, ImVec2 imgPos, float imgW, float imgH,
                                  int floaterAgent, const std::vector<IncomingEffect>* floaters);
    void UpdateSecondaryFloaters(int agent, std::vector<IncomingEffect>& effects, int& trackedAgent, float& lastScan, bool& toggle);
    void DrawFollowedAgentHUD();
    int  GetFocusedAgentId() const;

    // PiP-specific incoming effects (simplified scan of raw combat events)
    std::vector<IncomingEffect> m_pipIncomingEffects;
    float m_pipLastEffectScanTime = -1.f;
    int   m_pipEffectAgentId      = -1;
    bool  m_pipFloaterToggle      = false;
    void  UpdatePiPIncomingEffects();

    // --- Shout speech bubbles ---
    struct SpeechBubble {
        int   agentId   = -1;
        int   skillId   = 0;
        std::string text;
        float spawnTime = 0.f;
    };
    static constexpr float kSpeechBubbleLifetime = 1.5f;
    std::unordered_map<int, SpeechBubble> m_speechBubbles;   // keyed by agentId (replaces on new shout)
    std::unordered_map<int, size_t> m_shoutScanCursor;       // per-agent cursor into skillUseHistory
    float m_lastShoutScanTime = -1.f;
    void  UpdateSpeechBubbles();
    void  RenderSpeechBubbles();

    // --- The Boss (Like a Boss flux, every September) ---
    // Observers never receive the effect itself. They do receive the server making each new holder
    // shout "I am the boss!" at the killing blow, and a holder keeps it until they die. The game
    // has granted it with no kill (a prot saving the victim) and to a second player while the
    // first still held it, so several tenures can be open at once.
    struct BossClaim {
        float time    = 0.f;
        int   agentId = -1;
    };
    struct BossTenure {
        int   agentId = -1;
        float start   = 0.f;
        float end     = FLT_MAX;
    };
    // The game's sound on the new holder: 195328 is an FFNA type-8 reference file pointing at the
    // MP3 156282, which is what actually plays. The recorder logs both, 6 ms apart.
    static constexpr uint32_t kBossSoundRefId  = 195328;
    static constexpr uint32_t kBossSoundFileId = 156282;
    static constexpr float    kBossSoundDelay  = 1.0f;    // after the shout: median of 79 captures
    std::vector<BossClaim>  m_bossClaims;      // time-ordered "I am the boss!" shouts
    std::vector<BossTenure> m_bossTenures;
    bool   m_bossTimelineBuilt   = false;
    size_t m_bossClaimScanCursor = 0;          // speech-bubble scan position in m_bossClaims
    void   BuildBossTimeline();
    const BossTenure* FindBossTenure(int agentId, float t) const;

    // All In (November flux): who carries it, from the bar, the quiet regeneration and the armour
    // (private FluxAllIn.h). Built once before the armour solve; empty in any other month.
    AllIn::Table m_allIn;
    bool m_allInBuilt = false;
    AttributeModel::Flux MatchFlux() const;
    void BuildAllInStatus();
    // The status to show for this agent, or null when the match is not All In or he is not a player.
    const AllIn::Status* AllInStatusFor(int agentId) const;
    void DrawAllInTooltipLines(const AllIn::Status& s) const;
    void WriteAllInDebugDump() const;

    // --- Spatial Audio ---
    // The recording's own sounds (StoC/sound_events.txt: what the recording client played, mostly
    // sound PROGRAMS) and the sounds scheduled for what it did not hear (skill casts from
    // settings/skill_sounds.json, effect files' own sounds, bow shots) are played by the private
    // sound schedule, StepReplaySounds (Character/ReplayWindow_Sounds.cpp). This file keeps the
    // listener, pause and seek, and the Boss / world sounds timeline below.
    std::unique_ptr<SpatialAudioEngine> m_audioEngine;
    std::unique_ptr<SkillSoundTable>    m_skillSoundTable;
    bool m_audioInitialized = false;
    // Sound is on unless muted. This is purely the mute state now - it used to double as the
    // Sound FX panel's visibility, which meant you could not look at the mixer without the audio
    // following it. Muting lives on the play bar's speaker; the panel has its own flag below.
    bool m_audioEnabled     = true;
    bool m_showSoundFxPanel = false;   // ribbon "Sound FX" button / File menu entry
    // Keeps the play bar's volume slider up while it is being dragged, even once the pointer has
    // left the hover zone.
    bool m_volumeBarActive  = false;
    float m_audioLastTime = -1.f;
    bool m_audioWasPlaying = true;     // last-seen m_replayCtx.isPlaying, to detect pause/resume

    // One scheduled skill-cast sound: a single layer of a single cast, already resolved to an
    // absolute replay time and to the agent whose position it is emitted from.
    struct ScheduledSkillSound {
        float    time    = 0.f;   // absolute replay time (cast start + the cue's own offset)
        uint32_t fileId  = 0;
        int      agentId = 0;     // caster or target, whichever this cue is emitted from
        int      casterId = 0;    // kept so "is this the followed agent's sound?" can be asked at
        int      targetId = 0;    // playback time - the followed agent changes while playing
        SoundLogCategory category{};   // which per-category budget/volume it plays under
        float    gain    = 1.0f;       // ducking for stacked simultaneous layers of one cast
        float    pitch   = 1.0f;       // playback rate (1 = as recorded)
        bool     atPoint = false;      // emitted from `point` (render space), not from an agent
        DirectX::XMFLOAT3 point{};
    };

    // Sounds of the world rather than of a cast - the map's machines, the server's point effects -
    // appended to the timeline below while it is built (private schedule).
    void AppendWorldSounds();

    // The Boss's sound and the world's (catapult) sounds for the whole match, sorted by time, so
    // playback is a single-cursor walk (and a seek is one binary search). Built lazily once
    // skillUseHistory, the Boss claims and the map's machines exist; the private schedule waits
    // for it (its recorded copies of these sounds are dropped).
    bool m_audioSkillTimelineBuilt = false;
    std::vector<ScheduledSkillSound> m_audioSkillTimeline;
    size_t m_audioSkillCursor = 0;

    // The private schedule: called once a frame with the previous and current replay time; on a
    // seek (or the first frame) it only moves its cursors, as the timeline above does.
    void StepReplaySounds(float prevTime, float currentTime, bool seeked);
    std::shared_ptr<ReplaySounds::State> m_replaySounds;

    // --- Comms audio (ReplayWindow_Comms.cpp) ---
    // A voice recording dropped onto the replay: decoded and synced in the background, played at
    // match time + offset, drawn as a lane under the play bar, remembered per match on this PC.
    std::shared_ptr<Comms::LaneState> m_comms;
    void OnCommsDrop(void* hdrop);
    void CommsAttachFile(const std::wstring& path, bool restored, double offset);
    void UpdateComms();
    void StartCommsSync();
    void BuildCommsGameModel(Comms::GameModel& out) const;
    void DrawCommsLane(float laneX, float laneW, float trackX, float trackW, float laneY, float laneH, float maxT);
    // The Sync editor (a two-track timeline over the play bar) and taking the recording off.
    void DrawCommsEditor(float maxT);
    void ForgetComms(const char* why);
    // The Sync editor is hovered or focused: the arrow keys nudge its clip, not the replay.
    bool CommsEditorOwnsKeys() const;
    // A voice comms file is attached (loading, ready, or remembered but missing): the play bar's
    // speaker then opens the mixer (DrawVolumeMixer, inside the play bar's window).
    bool CommsAttached() const;
    void DrawVolumeMixer(const char* popupId, float anchorX, float anchorY);
    void SaveCommsEntry();
    void ProcessCommsSelfTest();
    void SaveCommsShot();
    bool CommsShotPending() const;
    bool CommsLaneVisible() const;
    // The play bar's height: taller while the comms lane shows. Panels that sit on the bar use it.
    float PlayBarHeight() const;

    void InitAudioEngine();
    void UpdateAudioPlayback(float currentTime, float dt);
    void SaveSoundSettingsIfChanged();
    void BuildSkillSoundTimeline();

    // --- Heatmap system ---
    HeatmapSettings       m_heatmapSettings;
    HeatmapAccumulator    m_heatmapAccumulator;
    HeatmapRenderer       m_heatmapRenderer;
    bool                  m_heatmapInitialized = false;
    std::unordered_map<int, uint8_t> m_agentTeams;
    bool                  m_heatmapMeshBuilt   = false;
    bool                  m_heatmapPopulated   = false;

    void InitHeatmapRenderer();
    void PopulateHeatmapFromSnapshots();
    void UpdateHeatmapSamples();
    void DrawHeatmapOverlay();
    void SaveHeatmapSettings();
    void LoadHeatmapSettings();
    void ResolveHeatmapLayers();

    // --- Annotation / Drawing tools ---
    AnnotationManager m_annotationMgr;

    static bool s_classRegistered;
    static constexpr wchar_t kWindowClassName[] = L"GWObsReplayWindowClass";
};
