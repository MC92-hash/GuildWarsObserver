#include "pch.h"
#include "TeamColors.h"
#include "ReplayWindow.h"
#include "AssetBlacklist.h"
#include "MapAmbientProps.h"
#include "RunLog.h"
#include "MapLightModel.h"
#include "ui/DiscoveryTour.h"
#include <chrono>
#include "MatchRatings.h"
#include "MatchNotes.h"
#include "MatchBookmarks.h"
#include "AgentSnapshotParser.h"
#include "StoCParser.h"
#include "SkillDatabase.h"
#include "MaxHpSolver.h"
#include "HealthModel.h"
#include "EquipmentHealth.h"
#include "DXMathHelpers.h"
#include "FontConfig.h"
#include "GuiGlobalConstants.h"
#include "MapBrowser.h"
#include "TextureCache.h"
#include "CursorSystem.h"
#include "SpatialAudioEngine.h"
#include "SoundCache.h"
#include "SkillSoundTable.h"
#include "draw_sound_fx_panel.h"
#include "Parsers/BB9AnimationParser.h"
#include "Parsers/FileReferenceParser.h"
#include "ReplayWindow_Internal.h"
#include "PropGeneratedReflection.h"

#define NANOSVG_IMPLEMENTATION
#include "../ThirdParty/nanosvg/nanosvg.h"
#define NANOSVGRAST_IMPLEMENTATION
#include "../ThirdParty/nanosvg/nanosvgrast.h"
#include <d3dcompiler.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <algorithm>
#include <numeric>
#include <cmath>
#include <map>
#include <json.hpp>
#include "ReplaySync.h"
#include "LiveSource.h"
#pragma comment(lib, "d3dcompiler.lib")

using namespace DirectX;
using Microsoft::WRL::ComPtr;

static MapTransform LoadMapTransform(int mapId, bool* found = nullptr);

// ---------------------------------------------------------------------------
// Hotkey persistence (singleton, JSON)
// ---------------------------------------------------------------------------

static std::filesystem::path GetHotkeysFilePath()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    auto settingsDir = dir / "settings";
    if (!std::filesystem::exists(settingsDir))
        std::filesystem::create_directories(settingsDir);
    return settingsDir / "hotkeys.json";
}

ReplayHotkeys& ReplayHotkeys::Get()
{
    static ReplayHotkeys instance;
    static bool loaded = false;
    if (!loaded) { instance.Load(); loaded = true; }
    return instance;
}

UINT ReplayHotkeys::ImGuiKeyToVK(int imguiKey)
{
    if (imguiKey >= ImGuiKey_A && imguiKey <= ImGuiKey_Z)
        return 'A' + (imguiKey - ImGuiKey_A);
    if (imguiKey >= ImGuiKey_0 && imguiKey <= ImGuiKey_9)
        return '0' + (imguiKey - ImGuiKey_0);
    if (imguiKey >= ImGuiKey_Keypad0 && imguiKey <= ImGuiKey_Keypad9)
        return VK_NUMPAD0 + (imguiKey - ImGuiKey_Keypad0);
    if (imguiKey >= ImGuiKey_F1 && imguiKey <= ImGuiKey_F24)
        return VK_F1 + (imguiKey - ImGuiKey_F1);
    switch (imguiKey)
    {
    // The punctuation keys, by their virtual key (the inverse of imgui_impl_win32's map). The printed
    // character depends on the layout: on a Belgian or French AZERTY, VK_OEM_7 is the "²" key left of 1.
    case ImGuiKey_Apostrophe:   return VK_OEM_7;
    case ImGuiKey_Comma:        return VK_OEM_COMMA;
    case ImGuiKey_Minus:        return VK_OEM_MINUS;
    case ImGuiKey_Period:       return VK_OEM_PERIOD;
    case ImGuiKey_Slash:        return VK_OEM_2;
    case ImGuiKey_Semicolon:    return VK_OEM_1;
    case ImGuiKey_Equal:        return VK_OEM_PLUS;
    case ImGuiKey_LeftBracket:  return VK_OEM_4;
    case ImGuiKey_Backslash:    return VK_OEM_5;
    case ImGuiKey_RightBracket: return VK_OEM_6;
    case ImGuiKey_GraveAccent:  return VK_OEM_3;
    case ImGuiKey_CapsLock:     return VK_CAPITAL;
    case ImGuiKey_KeypadEnter:  return VK_RETURN;
    case ImGuiKey_Space:       return VK_SPACE;
    case ImGuiKey_LeftArrow:   return VK_LEFT;
    case ImGuiKey_RightArrow:  return VK_RIGHT;
    case ImGuiKey_UpArrow:     return VK_UP;
    case ImGuiKey_DownArrow:   return VK_DOWN;
    case ImGuiKey_Tab:         return VK_TAB;
    case ImGuiKey_Escape:      return VK_ESCAPE;
    case ImGuiKey_Enter:       return VK_RETURN;
    case ImGuiKey_Backspace:   return VK_BACK;
    case ImGuiKey_Delete:      return VK_DELETE;
    case ImGuiKey_Insert:      return VK_INSERT;
    case ImGuiKey_Home:        return VK_HOME;
    case ImGuiKey_End:         return VK_END;
    case ImGuiKey_PageUp:      return VK_PRIOR;
    case ImGuiKey_PageDown:    return VK_NEXT;
    case ImGuiKey_KeypadAdd:      return VK_ADD;
    case ImGuiKey_KeypadSubtract: return VK_SUBTRACT;
    case ImGuiKey_KeypadMultiply: return VK_MULTIPLY;
    case ImGuiKey_KeypadDivide:   return VK_DIVIDE;
    case ImGuiKey_KeypadDecimal:  return VK_DECIMAL;
    // Modifiers on their own (a Trials key may be Shift alone): GetAsyncKeyState reads either side.
    case ImGuiKey_LeftShift:   return VK_LSHIFT;
    case ImGuiKey_RightShift:  return VK_RSHIFT;
    case ImGuiKey_LeftCtrl:    return VK_LCONTROL;
    case ImGuiKey_RightCtrl:   return VK_RCONTROL;
    case ImGuiKey_LeftAlt:     return VK_LMENU;
    case ImGuiKey_RightAlt:    return VK_RMENU;
    case ImGuiKey_MouseRight:  return VK_RBUTTON;
    case ImGuiKey_MouseMiddle: return VK_MBUTTON;
    case ImGuiKey_MouseX1:     return VK_XBUTTON1;
    case ImGuiKey_MouseX2:     return VK_XBUTTON2;
    default:                   return 0;
    }
}

bool ReplayHotkeys::IsValidBindableKey(int k)
{
    // Keyboard keys, the left and right modifiers alone among them (ImGuiKey_LeftCtrl..RightSuper
    // sit in this range; the ImGuiMod_ flags and ReservedForMod keys do not)
    if (k >= ImGuiKey_NamedKey_BEGIN && k < ImGuiKey_MouseLeft)
        return true;
    // Mouse buttons (right, middle, X1, X2) — but not left-click or wheel
    if (k == ImGuiKey_MouseRight || k == ImGuiKey_MouseMiddle ||
        k == ImGuiKey_MouseX1    || k == ImGuiKey_MouseX2)
        return true;
    return false;
}

void ReplayHotkeys::Save() const
{
    auto path = GetHotkeysFilePath();
    // Every entry of the file this does not write (an older or newer version's, the old "trials" group the
    // Trials module moves to its own file) is kept as it is: read from the file as it is now, written after
    // the replay's own keys.
    std::string kept;
    {
        std::ifstream in(path);
        if (in.is_open())
        {
            try
            {
                static const char* const kOwn[] = {
                    "rewind5s", "forward5s", "playPause", "speedUp", "speedDown", "toggleRangeRings", "toggleSkillLasers",
                    "toggleDrawingBar", "toggleMoralePanel", "toggleEventTimeline", "toggleLordDamage", "toggleAutoCamera",
                    "toggleFogOfWar", "toggleTopView", "togglePianoRoll", "toggleHighlights", "nextHighlight", "prevHighlight",
                    "toggleHeatmap", "toggleMinimap", "addBookmark", "exitFollowMode", "camForward", "camBackward",
                    "camStrafeLeft", "camStrafeRight", "invertMouseX", "invertMouseY" };
                const nlohmann::ordered_json old = nlohmann::ordered_json::parse(in);
                if (old.is_object())
                    for (const auto& [key, value] : old.items())
                        if (std::none_of(std::begin(kOwn), std::end(kOwn), [&](const char* k) { return key == k; }))
                            kept += ",\n  " + nlohmann::json(key).dump() + ": " + value.dump();
            }
            catch (...) {}
        }
    }
    std::ofstream f(path);
    if (!f.is_open()) return;
    f << "{\n"
      << "  \"rewind5s\": "            << rewind5s            << ",\n"
      << "  \"forward5s\": "           << forward5s           << ",\n"
      << "  \"playPause\": "           << playPause           << ",\n"
      << "  \"speedUp\": "             << speedUp             << ",\n"
      << "  \"speedDown\": "           << speedDown           << ",\n"
      << "  \"toggleRangeRings\": "    << toggleRangeRings    << ",\n"
      << "  \"toggleSkillLasers\": "   << toggleSkillLasers   << ",\n"
      << "  \"toggleDrawingBar\": "    << toggleDrawingBar    << ",\n"
      << "  \"toggleMoralePanel\": "   << toggleMoralePanel   << ",\n"
      << "  \"toggleEventTimeline\": " << toggleEventTimeline << ",\n"
      << "  \"toggleLordDamage\": "    << toggleLordDamage    << ",\n"
      << "  \"toggleAutoCamera\": "    << toggleAutoCamera    << ",\n"
      << "  \"toggleFogOfWar\": "      << toggleFogOfWar      << ",\n"
      << "  \"toggleTopView\": "       << toggleTopView       << ",\n"
      << "  \"togglePianoRoll\": "     << togglePianoRoll     << ",\n"
      << "  \"toggleHighlights\": "    << toggleHighlights    << ",\n"
      << "  \"nextHighlight\": "       << nextHighlight       << ",\n"
      << "  \"prevHighlight\": "       << prevHighlight       << ",\n"
      << "  \"toggleHeatmap\": "       << toggleHeatmap       << ",\n"
      << "  \"toggleMinimap\": "       << toggleMinimap       << ",\n"
      << "  \"addBookmark\": "         << addBookmark         << ",\n"
      << "  \"exitFollowMode\": "      << exitFollowMode      << ",\n"
      << "  \"camForward\": "          << camForward          << ",\n"
      << "  \"camBackward\": "         << camBackward         << ",\n"
      << "  \"camStrafeLeft\": "       << camStrafeLeft       << ",\n"
      << "  \"camStrafeRight\": "      << camStrafeRight      << ",\n"
      << "  \"invertMouseX\": "        << (invertMouseX ? 1 : 0) << ",\n"
      << "  \"invertMouseY\": "        << (invertMouseY ? 1 : 0)
      << kept << "\n"
      << "}\n";
}

void ReplayHotkeys::Load()
{
    auto path = GetHotkeysFilePath();
    std::ifstream f(path);
    if (!f.is_open()) return;
    try {
        nlohmann::json j;
        f >> j;

        // Helper: only accept valid bindable keys (keyboard + mouse buttons, not wheel)
        auto readKey = [&](const char* name, int& field) {
            if (!j.contains(name)) return;
            int v = j[name].get<int>();
            if (IsValidBindableKey(v))
                field = v;
        };

        readKey("rewind5s",            rewind5s);
        readKey("forward5s",           forward5s);
        readKey("playPause",           playPause);
        readKey("speedUp",             speedUp);
        readKey("speedDown",           speedDown);
        readKey("toggleRangeRings",    toggleRangeRings);
        readKey("toggleSkillLasers",   toggleSkillLasers);
        readKey("toggleDrawingBar",    toggleDrawingBar);
        readKey("toggleMoralePanel",   toggleMoralePanel);
        readKey("toggleEventTimeline", toggleEventTimeline);
        readKey("toggleLordDamage",    toggleLordDamage);
        readKey("toggleAutoCamera",    toggleAutoCamera);
        readKey("toggleFogOfWar",      toggleFogOfWar);
        readKey("toggleTopView",       toggleTopView);
        readKey("togglePianoRoll",     togglePianoRoll);
        readKey("toggleHighlights",    toggleHighlights);
        readKey("nextHighlight",       nextHighlight);
        readKey("prevHighlight",       prevHighlight);
        readKey("toggleHeatmap",       toggleHeatmap);
        readKey("toggleMinimap",       toggleMinimap);
        readKey("addBookmark",         addBookmark);
        readKey("exitFollowMode",      exitFollowMode);
        readKey("camForward",          camForward);
        readKey("camBackward",         camBackward);
        readKey("camStrafeLeft",       camStrafeLeft);
        readKey("camStrafeRight",      camStrafeRight);
        if (j.contains("invertMouseX")) invertMouseX = j["invertMouseX"].get<int>() != 0;
        if (j.contains("invertMouseY")) invertMouseY = j["invertMouseY"].get<int>() != 0;
    } catch (...) {
        // File corrupted — reset everything to defaults
        *this = ReplayHotkeys{};
    }
}

// ---------------------------------------------------------------------------
// Panel layout registration — maps stable keys to m_show* pointers
// ---------------------------------------------------------------------------

void ReplayWindow::RegisterPanelLayout()
{
    if (m_panelLayoutRegistered) return;
    m_panelLayoutRegistered = true;

    // trackPosition=true for movable panels, false for fixed-position panels
    m_panelLayout.RegisterPanel("team1_party",     "Team 1 Party",         &m_showTeam1Party,       true,  true);
    m_panelLayout.RegisterPanel("team2_party",     "Team 2 Party",         &m_showTeam2Party,       true,  true);
    m_panelLayout.RegisterPanel("morale",          "Morale",               &m_showMoralePanel,      false, true);
    m_panelLayout.RegisterPanel("lord_damage",     "Lord damage",          &m_showLordDamagePanel,  false, true);
    m_panelLayout.RegisterPanel("event_timeline",  "Event Timeline",       &m_showEventTimeline,    false, false);
    m_panelLayout.RegisterPanel("range_rings",     "Range Rings",          &m_showRangeRings,       false, true);
    m_panelLayout.RegisterPanel("skill_lasers",    "Skill Lasers",         &m_showLaserPanel,       false, true);
    m_panelLayout.RegisterPanel("auto_camera",     "Auto Camera",          &m_showAutoCameraPanel,  false, true);
    m_panelLayout.RegisterPanel("combat_log",      "Combat Log",           &m_showCombatLog,        false, true);
    m_panelLayout.RegisterPanel("skill_analytics", "Breakdown",            &m_showSkillAnalytics,   false, true);
    m_panelLayout.RegisterPanel("stats_panel",     "Stats",                &m_showStatsPanel,       false, true);
    m_panelLayout.RegisterPanel("piano_roll",      "Piano Roll",           &m_showPianoRoll,        false, true);
    m_panelLayout.RegisterPanel("heatmap",         "Heatmap",              &m_heatmapSettings.show, false, true);
    m_panelLayout.RegisterPanel("agent_names",     "Agent Names",          &m_showNameFilterPanel,  false, true);
    m_panelLayout.RegisterPanel("split_camera",    "Split Camera",         &m_pipEnabled,           false, true);
    m_panelLayout.RegisterPanel("minimap",         "Minimap",              &m_minimapEnabled,       false, true);
    m_panelLayout.RegisterPanel("notepad",         "Match Notepad",        &m_showNotepad,          false, true);
    m_panelLayout.RegisterPanel("draw_toolbar",    "Drawing Toolbar",      &m_annotationMgr.toolbar_visible, false, true);
    m_panelLayout.RegisterPanel("bookmarks",       "Bookmarks",            &m_annotationMgr.bookmarks_visible, false, true);
    // trackPosition false: the HUD anchors itself to the viewport each frame, so there is no
    // position worth remembering — only whether it is shown.
    m_panelLayout.RegisterPanel("focus_hud",       "Focused Player HUD",   &m_showFocusHud,         true,  false);
}

uint64_t ReplayWindow::ComputePanelStateHash() const
{
    uint64_t h = 0;
    auto hashBool = [&](bool v) { h = h * 131 + (v ? 1u : 0u); };
    auto hashInt  = [&](int v)  { h = h * 131 + static_cast<uint64_t>(static_cast<uint32_t>(v)); };

    hashBool(m_alliesOpenTeam1);
    hashBool(m_alliesOpenTeam2);
    for (int i = 0; i < kRingTypeCount; i++) hashBool(m_ringType[i]);
    hashBool(m_ringShowBlue);
    hashBool(m_ringShowRed);
    for (int i = 0; i < kLaserProfCount; i++) hashBool(m_laserProf[i]);
    hashBool(m_laserShowBlue);
    hashBool(m_laserShowRed);
    hashBool(m_laserTeamColors);
    hashBool(m_clFilterDamage);
    hashBool(m_clFilterHeals);
    hashBool(m_clFilterSkills);
    hashBool(m_clFilterInterrupt);
    hashBool(m_clFilterDeaths);
    hashBool(m_clShowCancels);
    hashInt(m_clTeamFilter);
    hashBool(m_clFollowCamera);
    hashBool(m_clAutoScroll);
    hashBool(m_tlFilterDeath);
    hashBool(m_tlFilterFlag);
    hashBool(m_tlFilterMorale);
    hashBool(m_tlFilterLord);
    hashBool(m_tlFilterShrine);
    hashBool(m_tlFilterObelisk);
    hashInt(m_pianoRollZoomIdx);
    hashBool(m_pianoRollTeam1Open);
    hashBool(m_pianoRollTeam2Open);
    hashBool(m_pianoRollCardOpen);
    hashBool(m_pianoRollMonksOpen);
    hashInt(m_fogPerspective);
    hashBool(m_fogGhostMode);
    hashInt(m_fogLastActive);
    hashBool(m_showDamageMeter);
    hashBool(m_showHealMeter);
    hashBool(m_showPartyEnergy);
    hashBool(m_showPartyEffects);
    hashBool(m_showFocusCasts);
    return h;
}

// ---------------------------------------------------------------------------
// UI Layout persistence (JSON)
// ---------------------------------------------------------------------------

std::filesystem::path GetUILayoutFilePath()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    auto settingsDir = dir / "settings";
    if (!std::filesystem::exists(settingsDir))
        std::filesystem::create_directories(settingsDir);
    return settingsDir / "ui_layout.json";
}

void ReplayWindow::SaveUILayout()
{
    m_panelLayout.SyncVisibilityFromPointers();

    auto path = GetUILayoutFilePath();
    std::ofstream f(path);
    if (!f.is_open()) return;

    nlohmann::json j;
    j["useCustom"]    = m_uiLayout.useCustom;
    j["jumboX"]       = m_uiLayout.jumboX;
    j["jumboY"]       = m_uiLayout.jumboY;
    j["moBlueX"]      = m_uiLayout.moBlueX;
    j["moBlueY"]      = m_uiLayout.moBlueY;
    j["moRedX"]       = m_uiLayout.moRedX;
    j["moRedY"]       = m_uiLayout.moRedY;
    j["timerX"]       = m_uiLayout.timerX;
    j["timerY"]       = m_uiLayout.timerY;
    j["teamColorSwapped"] = true;
    j["teamColorRev"] = 2;
    j["lodEnabled"]   = m_uiLayout.lodEnabled;
    j["lodDotDist"]   = m_uiLayout.lodDotDist;
    j["lodPillarDist"] = m_uiLayout.lodPillarDist;

    nlohmann::json panels;
    m_panelLayout.SaveToJson(panels);
    j["panels"] = panels;

    // Per-panel filter/state persistence
    nlohmann::json ps;

    // Party window allies expanded state
    ps["alliesOpenTeam1"] = m_alliesOpenTeam1;
    ps["alliesOpenTeam2"] = m_alliesOpenTeam2;

    // Range Rings selections
    {
        nlohmann::json rt = nlohmann::json::array();
        for (int i = 0; i < kRingTypeCount; i++) rt.push_back(m_ringType[i]);
        ps["ringTypes"]    = rt;
    }
    ps["ringShowBlue"]     = m_ringShowBlue;
    ps["ringShowRed"]      = m_ringShowRed;

    // Skill Laser filters (per-agent toggles stay session-only, like the rings)
    {
        nlohmann::json lp = nlohmann::json::array();
        for (int i = 0; i < kLaserProfCount; i++) lp.push_back(m_laserProf[i]);
        ps["laserProfs"]   = lp;
    }
    ps["laserShowBlue"]    = m_laserShowBlue;
    ps["laserShowRed"]     = m_laserShowRed;
    ps["laserTeamColors"]  = m_laserTeamColors;

    // Combat Log filters
    ps["clFilterDamage"]    = m_clFilterDamage;
    ps["clFilterHeals"]     = m_clFilterHeals;
    ps["clFilterSkills"]    = m_clFilterSkills;
    ps["clFilterInterrupt"] = m_clFilterInterrupt;
    ps["clFilterDeaths"]    = m_clFilterDeaths;
    ps["clShowCancels"]     = m_clShowCancels;
    ps["clTeamFilter"]      = m_clTeamFilter;
    ps["clFollowCamera"]    = m_clFollowCamera;
    ps["clAutoScroll"]      = m_clAutoScroll;

    // Event Timeline filters
    ps["tlFilterDeath"]       = m_tlFilterDeath;
    ps["tlFilterFlag"]        = m_tlFilterFlag;
    ps["tlFilterMorale"]      = m_tlFilterMorale;
    ps["tlFilterLord"]        = m_tlFilterLord;
    ps["tlFilterShrine"]      = m_tlFilterShrine;
    ps["tlFilterObelisk"]     = m_tlFilterObelisk;

    // Piano Roll state
    ps["pianoRollZoomIdx"]    = m_pianoRollZoomIdx;
    ps["pianoRollTeam1Open"]  = m_pianoRollTeam1Open;
    ps["pianoRollTeam2Open"]  = m_pianoRollTeam2Open;
    ps["pianoRollCardOpen"]   = m_pianoRollCardOpen;
    ps["pianoRollMonksOpen"]  = m_pianoRollMonksOpen;

    // Fog of War state
    ps["fogPerspective"]      = m_fogPerspective;
    ps["fogGhostMode"]        = m_fogGhostMode;
    ps["fogLastActive"]       = m_fogLastActive;

    // Damage / Heal meter toggles
    ps["showDamageMeter"]     = m_showDamageMeter;
    ps["showHealMeter"]       = m_showHealMeter;
    ps["showPartyEnergy"]     = m_showPartyEnergy;
    ps["showPartyEffects"]    = m_showPartyEffects;
    ps["showFocusCasts"]      = m_showFocusCasts;

    // Split Camera state
    ps["pipFollowDist"]       = m_pipFollowDist;
    ps["pipFollowYaw"]        = m_pipFollowYaw;
    ps["pipFollowPitch"]      = m_pipFollowPitch;
    ps["pipManualAgent"]      = m_pipManualAgent;
    ps["pipHudOverhead"]      = m_pipHudOverhead;
    ps["pipHudEffects"]       = m_pipHudEffects;
    ps["pipHudEnergy"]        = m_pipHudEnergy;
    ps["pipHudSkills"]        = m_pipHudSkills;

    // Minimap state
    ps["minimapZoom"]         = m_minimapZoom;
    ps["minimapShowLabels"]   = m_minimapShowLabels;

    // Ribbon toolbar
    ps["ribbonPinned"]        = m_ribbonPinned;

    j["panelState"] = ps;

    f << j.dump(2) << "\n";

    m_panelLayout.ClearDirty();
}

void ReplayWindow::LoadUILayout()
{
    RegisterPanelLayout();

    auto path = GetUILayoutFilePath();
    std::ifstream f(path);
    if (!f.is_open()) return;
    try {
        nlohmann::json j;
        f >> j;
        if (j.contains("useCustom")) m_uiLayout.useCustom = j["useCustom"].get<bool>();
        if (j.contains("jumboX"))    m_uiLayout.jumboX   = j["jumboX"].get<float>();
        if (j.contains("jumboY"))    m_uiLayout.jumboY   = j["jumboY"].get<float>();
        if (j.contains("moBlueX"))   m_uiLayout.moBlueX  = j["moBlueX"].get<float>();
        if (j.contains("moBlueY"))   m_uiLayout.moBlueY  = j["moBlueY"].get<float>();
        if (j.contains("moRedX"))    m_uiLayout.moRedX   = j["moRedX"].get<float>();
        if (j.contains("moRedY"))    m_uiLayout.moRedY   = j["moRedY"].get<float>();
        if (j.contains("timerX"))    m_uiLayout.timerX   = j["timerX"].get<float>();
        if (j.contains("timerY"))    m_uiLayout.timerY   = j["timerY"].get<float>();

        if (!j.contains("teamColorSwapped"))
        {
            std::swap(m_uiLayout.moBlueX, m_uiLayout.moRedX);
            std::swap(m_uiLayout.moBlueY, m_uiLayout.moRedY);
        }
        if (j.contains("lodEnabled"))    m_uiLayout.lodEnabled    = j["lodEnabled"].get<bool>();
        if (j.contains("lodDotDist"))    m_uiLayout.lodDotDist    = j["lodDotDist"].get<float>();
        if (j.contains("lodPillarDist")) m_uiLayout.lodPillarDist = j["lodPillarDist"].get<float>();

        if (j.contains("panels"))
        {
            m_panelLayout.LoadFromJson(j["panels"]);
            m_panelLayout.SyncVisibilityToPointers();
        }

        if (j.contains("panelState"))
        {
            auto& ps = j["panelState"];
            auto bv = [&](const char* k, bool& dst)  { if (ps.contains(k)) dst = ps[k].get<bool>(); };
            auto iv = [&](const char* k, int& dst)   { if (ps.contains(k)) dst = ps[k].get<int>(); };
            auto fv = [&](const char* k, float& dst) { if (ps.contains(k)) dst = ps[k].get<float>(); };

            // Party window allies expanded state
            bv("alliesOpenTeam1", m_alliesOpenTeam1);
            bv("alliesOpenTeam2", m_alliesOpenTeam2);

            // Range Rings selections
            if (ps.contains("ringTypes") && ps["ringTypes"].is_array())
            {
                auto& rt = ps["ringTypes"];
                for (int i = 0; i < kRingTypeCount && i < (int)rt.size(); i++)
                    m_ringType[i] = rt[i].get<bool>();
            }
            bv("ringShowBlue", m_ringShowBlue);
            bv("ringShowRed",  m_ringShowRed);

            if (!j.contains("teamColorSwapped"))
            {
                std::swap(m_ringShowBlue, m_ringShowRed);
            }

            // Skill Laser filters (added after teamColorSwapped, so no swap)
            if (ps.contains("laserProfs") && ps["laserProfs"].is_array())
            {
                auto& lp = ps["laserProfs"];
                for (int i = 0; i < kLaserProfCount && i < (int)lp.size(); i++)
                    m_laserProf[i] = lp[i].get<bool>();
            }
            bv("laserShowBlue", m_laserShowBlue);
            bv("laserShowRed",  m_laserShowRed);
            bv("laserTeamColors", m_laserTeamColors);

            // Combat Log filters
            bv("clFilterDamage",    m_clFilterDamage);
            bv("clFilterHeals",     m_clFilterHeals);
            bv("clFilterSkills",    m_clFilterSkills);
            bv("clFilterInterrupt", m_clFilterInterrupt);
            bv("clFilterDeaths",    m_clFilterDeaths);
            bv("clShowCancels",     m_clShowCancels);
            iv("clTeamFilter",      m_clTeamFilter);
            bv("clFollowCamera",    m_clFollowCamera);
            bv("clAutoScroll",      m_clAutoScroll);

            // Event Timeline filters
            bv("tlFilterDeath",      m_tlFilterDeath);
            bv("tlFilterFlag",       m_tlFilterFlag);
            bv("tlFilterMorale",     m_tlFilterMorale);
            bv("tlFilterLord",       m_tlFilterLord);
            bv("tlFilterShrine",     m_tlFilterShrine);
            bv("tlFilterObelisk",    m_tlFilterObelisk);

            // Piano Roll state
            iv("pianoRollZoomIdx",   m_pianoRollZoomIdx);
            bv("pianoRollTeam1Open", m_pianoRollTeam1Open);
            bv("pianoRollTeam2Open", m_pianoRollTeam2Open);
            bv("pianoRollCardOpen",  m_pianoRollCardOpen);
            bv("pianoRollMonksOpen", m_pianoRollMonksOpen);

            // Fog of War state
            iv("fogPerspective",  m_fogPerspective);
            // Revision 2 fixed the team-id -> colour mapping (1=Blue, 2=Red).
            // The stored perspective is a raw team id, so flip a pre-rev-2 value.
            if (!j.contains("teamColorRev") && Team::IsSide(m_fogPerspective))
                m_fogPerspective = Team::Other(m_fogPerspective);
            bv("fogGhostMode",   m_fogGhostMode);
            iv("fogLastActive",  m_fogLastActive);

            // Damage / Heal meter toggles
            bv("showDamageMeter", m_showDamageMeter);
            bv("showHealMeter",   m_showHealMeter);
            bv("showPartyEnergy", m_showPartyEnergy);
            bv("showPartyEffects", m_showPartyEffects);
            bv("showFocusCasts",  m_showFocusCasts);
            bv("showAbsoluteHp",  m_showAbsoluteHp);

            // Split Camera state
            fv("pipFollowDist",  m_pipFollowDist);
            fv("pipFollowYaw",   m_pipFollowYaw);
            fv("pipFollowPitch", m_pipFollowPitch);
            iv("pipManualAgent", m_pipManualAgent);
            bv("pipHudOverhead", m_pipHudOverhead);
            bv("pipHudEffects",  m_pipHudEffects);
            bv("pipHudEnergy",   m_pipHudEnergy);
            bv("pipHudSkills",   m_pipHudSkills);

            // Minimap state
            fv("minimapZoom",        m_minimapZoom);
            bv("minimapShowLabels",  m_minimapShowLabels);

            // Ribbon toolbar
            bv("ribbonPinned",       m_ribbonPinned);
        }
    } catch (...) {}

    m_panelLayout.ClearDirty();
    m_lastPanelStateHash = ComputePanelStateHash();
}

// ---------------------------------------------------------------------------

bool ReplayWindow::s_classRegistered = false;

// ---------------------------------------------------------------------------
// Inline HLSL for the 2D loading overlay
// ---------------------------------------------------------------------------

static const char kOverlayHLSL[] = R"(
struct VS_IN  { float2 pos : POSITION; float4 col : COLOR; };
struct VS_OUT { float4 pos : SV_Position; float4 col : COLOR; };

VS_OUT VSMain(VS_IN i) {
    VS_OUT o;
    o.pos = float4(i.pos, 0.0, 1.0);
    o.col = i.col;
    return o;
}

float4 PSMain(VS_OUT i) : SV_Target { return i.col; }
)";

// ---------------------------------------------------------------------------
// Window class registration
// ---------------------------------------------------------------------------

bool ReplayWindow::RegisterWindowClass(HINSTANCE hInstance)
{
    if (s_classRegistered) return true;

    WNDCLASSEXW wcex = {};
    wcex.cbSize        = sizeof(WNDCLASSEXW);
    wcex.style         = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc   = ReplayWindow::WndProc;
    wcex.hInstance     = hInstance;
    wcex.hIcon         = LoadIconW(hInstance, L"IDI_ICON");
    wcex.hCursor       = nullptr;
    wcex.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    wcex.lpszClassName = kWindowClassName;
    wcex.hIconSm       = LoadIconW(hInstance, L"IDI_ICON");

    if (!RegisterClassExW(&wcex))
        return false;

    s_classRegistered = true;
    return true;
}

// ---------------------------------------------------------------------------
// Build the window title
// ---------------------------------------------------------------------------

static std::wstring BuildWindowTitle(const MatchMeta& match)
{
    // Parse authoritative guild tags from folder name
    std::string ft1, ft2;
    {
        auto vs = match.folder_name.find("]vs[");
        if (vs != std::string::npos) {
            auto open1 = match.folder_name.rfind('[', vs);
            auto close2 = match.folder_name.find(']', vs + 4);
            if (open1 != std::string::npos && close2 != std::string::npos) {
                ft1 = match.folder_name.substr(open1 + 1, vs - open1 - 1);
                ft2 = match.folder_name.substr(vs + 4, close2 - (vs + 4));
            }
        }
    }

    auto findGuildByTag = [&](const std::string& tag) -> const GuildMeta* {
        if (tag.empty()) return nullptr;
        for (const auto& [id, gm] : match.guilds)
            if (gm.tag == tag) return &gm;
        return nullptr;
    };

    auto getGuildLabel = [&](const std::string& partyId, const std::string& folderTag) -> std::pair<std::string, std::string>
    {
        auto* fg = findGuildByTag(folderTag);
        if (fg) return { fg->name, fg->tag };

        auto pit = match.parties.find(partyId);
        if (pit == match.parties.end()) return { "Unknown", "?" };

        std::map<int, int> guildCounts;
        for (const auto& p : pit->second.players)
            if (p.guild_id > 0) guildCounts[p.guild_id]++;

        int bestGuildId = 0, bestCount = 0;
        for (const auto& [gid, cnt] : guildCounts)
            if (cnt > bestCount) { bestGuildId = gid; bestCount = cnt; }

        if (bestGuildId == 0) return { "Unknown", "?" };

        auto git = match.guilds.find(std::to_string(bestGuildId));
        if (git != match.guilds.end())
            return { git->second.name, git->second.tag };

        return { "Guild #" + std::to_string(bestGuildId), "?" };
    };

    auto [name1, tag1] = getGuildLabel("1", ft1);
    auto [name2, tag2] = getGuildLabel("2", ft2);

    std::string title = std::format("Guild Wars Observer - {:04d}/{:02d}/{:02d} {} [{}] vs {} [{}]",
        match.year, match.month, match.day,
        name1, tag1, name2, tag2);

    // The names are UTF-8: widening byte by byte turned Korean/Japanese/Chinese guild names into
    // mojibake in the title bar.
    const int wlen = MultiByteToWideChar(CP_UTF8, 0, title.data(), (int)title.size(), nullptr, 0);
    std::wstring wtitle(wlen > 0 ? wlen : 0, L'\0');
    if (wlen > 0)
        MultiByteToWideChar(CP_UTF8, 0, title.data(), (int)title.size(), wtitle.data(), wlen);
    return wtitle;
}

// ---------------------------------------------------------------------------
// Factory
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Headless analysis
//
// Create() with the three graphical steps removed. Everything else it does is data: the skill
// view for the match date, the folder's guild tags, the map ids and the recording path. The
// analysis chain that follows reads and writes plain data from beginning to end -- verified by
// grepping the whole span from Tick() to AttributeModel::SolveAll for the renderer, the device
// and ImGui, which returns nothing.
// ---------------------------------------------------------------------------

ReplayWindow* ReplayWindow::CreateHeadless(const MatchMeta& match, DATManager* sharedDatManager,
                                           const std::unordered_map<int, std::vector<int>>& hashIndex)
{
    auto* rw = new ReplayWindow();
    rw->m_headless    = true;
    rw->m_matchMeta   = match;
    rw->m_skillView   = GetSkillDatabase().GetView(match.year, match.month, match.day);
    rw->m_datManager  = sharedDatManager;
    rw->m_hashIndex   = &hashIndex;

    // Same parse as Create: the solver never reads these, but agent classification labels
    // players by team and a missing tag would change the labels it caches.
    {
        const auto& fn = match.folder_name;
        auto vs = fn.find("]vs[");
        if (vs != std::string::npos) {
            auto open1 = fn.rfind('[', vs);
            auto close2 = fn.find(']', vs + 4);
            if (open1 != std::string::npos && close2 != std::string::npos) {
                rw->m_folderTag1 = fn.substr(open1 + 1, vs - open1 - 1);
                rw->m_folderTag2 = fn.substr(vs + 4, close2 - (vs + 4));
            }
        }
    }

    rw->m_replayCtx.mapId           = match.map_id;
    rw->m_replayCtx.datMapId        = GetDatMapId(match.map_id);
    rw->m_replayCtx.matchFolderPath = match.folder_path;

    // Alive without a window: Tick() checks only this, and the loading phase stays at Validate
    // forever because nothing headless advances it. That is the intent -- every block below the
    // analysis is gated on Ready.
    // The parsers are started here rather than left to StepValidate, for two reasons. Tick()
    // returns at the headless guard long before it reaches the loading-phase switch, so nothing
    // would ever call StepValidate; and StepValidate would refuse the match anyway -- it resolves
    // the map in the dat hash index first and errors out when it cannot, which is a question
    // about geometry that an attribute solve has no stake in.
    rw->m_replayCtx.agentParseProgress = std::make_shared<AgentParseProgress>();
    LaunchAgentSnapshotParsing(rw->m_replayCtx.matchFolderPath,
                               rw->m_replayCtx.agentParseProgress);
    rw->m_replayCtx.stocParseProgress = std::make_shared<StoCParseProgress>();
    LaunchStoCParsing(rw->m_replayCtx.matchFolderPath, rw->m_replayCtx.stocParseProgress);

    rw->m_alive = true;
    rw->m_loadingPhase = LoadingPhase::Validate;
    return rw;
}

void ReplayWindow::TickHeadless()
{
    Tick();

    // Progress is measured by how many analysis stages have completed, not by elapsed time: a
    // 30-minute recording legitimately spends a while in the parsers, and a timeout that could
    // not tell waiting from stuck would abandon exactly the longest matches.
    const int mark = (int)m_replayCtx.agentsLoaded + (int)m_replayCtx.stocLoaded
                   + (int)m_agentsClassified + (int)m_combatLogBuilt
                   + (int)m_maxHpBreakpointSolved + (int)m_armourSolved
                   + (int)m_attributesDeduced;
    if (mark != m_headlessProgressMark)
    {
        m_headlessProgressMark = mark;
        m_headlessLastProgress = (double)GetTickCount64() / 1000.0;
    }
}

bool ReplayWindow::AnalysisStalled() const
{
    if (m_attributesDeduced) return false;
    if (m_loadingPhase == LoadingPhase::Error) return true;

    // Both parsers finished and there is nobody to solve for. Nothing downstream is waiting on
    // time -- agent classification refuses an empty agent map outright -- so this can only ever
    // wait for something that will not arrive. Checked BEFORE the timeout, because otherwise a
    // folder with no agent data costs two minutes to reject instead of none, and a caller
    // probing a path that turns out to hold no recording is exactly the common case.
    if (m_replayCtx.agentsLoaded && m_replayCtx.stocLoaded && m_replayCtx.agents.empty())
        return true;

    if (m_headlessProgressMark < 0) return false;   // nothing has run yet
    // Two minutes with no stage completing. The parsers are asynchronous and a stage either
    // finishes or never will, so a stall here is terminal rather than slow.
    return ((double)GetTickCount64() / 1000.0 - m_headlessLastProgress) > 120.0;
}

bool ReplayWindow::ExportAttributes(const std::filesystem::path& outPath) const
{
    if (m_attrProfiles.empty()) return false;

    // The join the website is keyed on. It comes from infos.json rather than from the agent
    // records: `parties` is an object whose KEY is the party id, and an agent's own teamId is a
    // different field that happens to agree -- keying on the wrong one would publish an object
    // the match report cannot look anything up in.
    std::unordered_map<int, AttributeModel::RosterSlot> roster;
    for (const auto& [partyId, party] : m_matchMeta.parties)
        for (const PlayerMeta& pm : party.players)
            if (pm.id > 0 && pm.player_number > 0)
                roster[pm.id] = AttributeModel::RosterSlot{ partyId, pm.player_number };
    if (roster.empty()) return false;

    AttributeModel::Flux flux = AttributeModel::FluxFromName(m_matchMeta.flux);
    if (flux == AttributeModel::Flux::None && m_matchMeta.month > 0)
        flux = AttributeModel::FluxForMonth(m_matchMeta.month);

    return AttributeModel::WriteJson(outPath.string(), m_replayCtx.agents, m_attrProfiles,
                                     roster, flux);
}

ReplayWindow* ReplayWindow::Create(HINSTANCE hInstance, const MatchMeta& match,
                                    DATManager* sharedDatManager,
                                    const std::unordered_map<int, std::vector<int>>& hashIndex)
{
    auto* rw = new ReplayWindow();
    rw->m_matchMeta   = match;
    rw->m_skillView   = GetSkillDatabase().GetView(match.year, match.month, match.day);
    rw->m_datManager   = sharedDatManager;
    rw->m_hashIndex    = &hashIndex;

    // Parse authoritative guild tags from folder name early,
    // before the loading screen tries to resolve capes/headers.
    {
        const auto& fn = match.folder_name;
        auto vs = fn.find("]vs[");
        if (vs != std::string::npos) {
            auto open1 = fn.rfind('[', vs);
            auto close2 = fn.find(']', vs + 4);
            if (open1 != std::string::npos && close2 != std::string::npos) {
                rw->m_folderTag1 = fn.substr(open1 + 1, vs - open1 - 1);
                rw->m_folderTag2 = fn.substr(vs + 4, close2 - (vs + 4));
            }
        }
    }

    rw->m_replayCtx.mapId       = match.map_id;
    rw->m_replayCtx.datMapId    = GetDatMapId(match.map_id);
    rw->m_replayCtx.matchFolderPath = match.folder_path;

    if (!RegisterWindowClass(hInstance))
    {
        delete rw;
        return nullptr;
    }

    std::wstring title = BuildWindowTitle(match);
    if (!rw->InitWindow(hInstance, L"Loading... " + title))
    {
        delete rw;
        return nullptr;
    }

    if (!rw->InitGraphics())
    {
        DestroyWindow(rw->m_hwnd);
        delete rw;
        return nullptr;
    }

    if (!rw->InitLoadingOverlay())
    {
        DestroyWindow(rw->m_hwnd);
        delete rw;
        return nullptr;
    }

    rw->m_alive = true;
    rw->m_useAgentModels = GuiGlobalConstants::use_3d_agent_models;
    rw->m_loadingPhase = LoadingPhase::Validate;

    // Restore persisted bookmarks for this match
    {
        auto& saved = MatchBookmarks::Get().GetBookmarks(match.folder_name);
        rw->m_annotationMgr.bookmarks.reserve(saved.size());
        for (auto& e : saved)
        {
            AnnotationManager::Bookmark bk;
            bk.timestamp_ms = e.time_ms;
            bk.title        = e.title;
            rw->m_annotationMgr.bookmarks.push_back(std::move(bk));
        }
        if (!rw->m_annotationMgr.bookmarks.empty())
            rw->m_annotationMgr.bookmarks_visible = true;
    }

    // Persist bookmarks whenever they change
    std::string folderName = match.folder_name;
    rw->m_annotationMgr.onBookmarksChanged = [folderName, rw]()
    {
        std::vector<MatchBookmarks::Entry> entries;
        entries.reserve(rw->m_annotationMgr.bookmarks.size());
        for (auto& bk : rw->m_annotationMgr.bookmarks)
            entries.push_back({ bk.timestamp_ms, bk.title });
        MatchBookmarks::Get().SetBookmarks(folderName, entries);
    };

    if (!s_clipSelfTestPath.empty() || !s_tourShotDir.empty())
    {
        // Off every monitor, visible and unfocused: the clip self-test needs a real view (the
        // tour's pictures a larger one, the size of a common laptop screen).
        RECT r = {0, 0, s_tourShotDir.empty() ? 1280 : 1600, s_tourShotDir.empty() ? 720 : 900};
        AdjustWindowRect(&r, GetWindowLong(rw->m_hwnd, GWL_STYLE), FALSE);
        SetWindowPos(rw->m_hwnd, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
        ShowWindow(rw->m_hwnd, SW_SHOWNOACTIVATE);
    }
    else
        ShowWindow(rw->m_hwnd, s_openWithoutFocus ? SW_SHOWMINNOACTIVE : SW_SHOWMAXIMIZED);
    UpdateWindow(rw->m_hwnd);
    return rw;
}

// ---------------------------------------------------------------------------

ReplayWindow::~ReplayWindow()
{
    tour::WindowClosed(this);   // a tour step's panel or drawings are not undone into a dead window
    if (m_liveMode) LiveCursorLost(false);   // never leave the cursor hidden
    if (m_live) m_live->OnWindowClosed();
    ReleasePlayerVisuals();
    ReleaseAgentEffects();
    ReleaseFootprints();
    if (m_agentModelLoadThread.joinable())
        m_agentModelLoadThread.join();
    if (m_weaponModelLoadThread.joinable())
        m_weaponModelLoadThread.join();
    if (m_audioEngine) m_audioEngine->Shutdown();
    ShutdownImGui();
    if (m_hwnd)
        SetWindowLongPtr(m_hwnd, GWLP_USERDATA, 0);
}

// ---------------------------------------------------------------------------
// Window creation
// ---------------------------------------------------------------------------

bool ReplayWindow::InitWindow(HINSTANCE hInstance, const std::wstring& title)
{
    int w = 1280, h = 720;
    RECT rc = { 0, 0, w, h };
    AdjustWindowRect(&rc, WS_OVERLAPPEDWINDOW, FALSE);

    m_hwnd = CreateWindowExW(0, kWindowClassName, title.c_str(), WS_OVERLAPPEDWINDOW,
        CW_USEDEFAULT, CW_USEDEFAULT,
        rc.right - rc.left, rc.bottom - rc.top,
        nullptr, nullptr, hInstance, nullptr);

    if (!m_hwnd) return false;

    SetWindowLongPtr(m_hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // A comms recording dropped onto the replay (ReplayWindow_Comms.cpp).
    SetWindowLongPtr(m_hwnd, GWL_EXSTYLE, GetWindowLongPtr(m_hwnd, GWL_EXSTYLE) | WS_EX_ACCEPTFILES);
    return true;
}

// ---------------------------------------------------------------------------
// Graphics init
// ---------------------------------------------------------------------------

bool ReplayWindow::InitGraphics()
{
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int width  = rc.right  - rc.left;
    int height = rc.bottom - rc.top;
    if (width <= 0) width = 1280;
    if (height <= 0) height = 720;

    m_deviceResources = std::make_unique<DX::DeviceResources>(DXGI_FORMAT_R8G8B8A8_UNORM);
    m_deviceResources->SetVSyncEnabled(false);  // Don't block on vsync; MapBrowser provides the frame cadence
    m_deviceResources->SetWindow(m_hwnd, width, height);
    m_deviceResources->CreateDeviceResources();
    m_deviceResources->CreateWindowSizeDependentResources();

    m_inputManager = std::make_unique<InputManager>(m_hwnd);

    m_mapRenderer = std::make_unique<MapRenderer>(
        m_deviceResources->GetD3DDevice(),
        m_deviceResources->GetD3DDeviceContext(),
        m_inputManager.get());
    // The two performance settings read at load: the filtering the map's programs are built with,
    // and how many top levels every texture of this window drops.
    PixelShader::s_max_anisotropy = static_cast<UINT>(GuiGlobalConstants::texture_anisotropy);
    m_mapRenderer->Initialize(static_cast<float>(width), static_cast<float>(height),
        GuiGlobalConstants::ClampReplayCameraFovDegrees(GuiGlobalConstants::replay_camera_fov_degrees));
    PixelShader::s_max_anisotropy = 16;
    m_mapRenderer->GetTextureManager()->SetMipSkip(GuiGlobalConstants::texture_quality);
    RunLog::Line("replay: graphics quality %d - render scale %d%%, texture quality %d, anisotropy %d,"
                 " map shadows %d, frame limit %d",
                 GuiGlobalConstants::graphics_quality, GuiGlobalConstants::render_scale_percent,
                 GuiGlobalConstants::texture_quality, GuiGlobalConstants::texture_anisotropy,
                 GuiGlobalConstants::map_shadows ? 1 : 0, GuiGlobalConstants::frame_limit_fps);

    // WHICH DEVICE THIS WINDOW BUILT. Two of these lines with two different addresses, and only one
    // line elsewhere in the log saying a program or a resource was created, is a complete account
    // of how something built for one device came to be used with another - which is a class of
    // mistake the graphics API does not define the behaviour of and a display driver will not
    // report. The address is all that is needed: it identifies the device, and it is stable for as
    // long as the device lives.
    RunLog::Line("replay: this window's graphics device is 0x%p, its context 0x%p",
                 static_cast<const void*>(m_deviceResources->GetD3DDevice()),
                 static_cast<const void*>(m_deviceResources->GetD3DDeviceContext()));

    m_deviceResources->RegisterDeviceNotify(this);
    return true;
}

// ---------------------------------------------------------------------------
// Loading overlay GPU resources (simple 2D colored quad shader)
// ---------------------------------------------------------------------------

bool ReplayWindow::InitLoadingOverlay()
{
    auto* device = m_deviceResources->GetD3DDevice();
    UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#ifdef _DEBUG
    flags |= D3DCOMPILE_DEBUG;
#endif

    // Compile vertex shader
    ComPtr<ID3DBlob> vsBlob, errBlob;
    HRESULT hr = D3DCompile(kOverlayHLSL, sizeof(kOverlayHLSL), nullptr, nullptr, nullptr,
        "VSMain", "vs_5_0", flags, 0, vsBlob.GetAddressOf(), errBlob.GetAddressOf());
    if (FAILED(hr)) return false;

    hr = device->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr,
        m_overlayVS.GetAddressOf());
    if (FAILED(hr)) return false;

    // Input layout
    D3D11_INPUT_ELEMENT_DESC ilDesc[] = {
        { "POSITION", 0, DXGI_FORMAT_R32G32_FLOAT,       0,  0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
        { "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT,  0,  8, D3D11_INPUT_PER_VERTEX_DATA, 0 },
    };
    hr = device->CreateInputLayout(ilDesc, 2, vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(),
        m_overlayIL.GetAddressOf());
    if (FAILED(hr)) return false;

    // Compile pixel shader
    ComPtr<ID3DBlob> psBlob;
    hr = D3DCompile(kOverlayHLSL, sizeof(kOverlayHLSL), nullptr, nullptr, nullptr,
        "PSMain", "ps_5_0", flags, 0, psBlob.GetAddressOf(), errBlob.ReleaseAndGetAddressOf());
    if (FAILED(hr)) return false;

    hr = device->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr,
        m_overlayPS.GetAddressOf());
    if (FAILED(hr)) return false;

    // Dynamic vertex buffer (enough for bar background + bar fill = 12 vertices)
    D3D11_BUFFER_DESC vbDesc = {};
    vbDesc.ByteWidth = sizeof(OverlayVertex) * 12;
    vbDesc.Usage = D3D11_USAGE_DYNAMIC;
    vbDesc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
    vbDesc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
    hr = device->CreateBuffer(&vbDesc, nullptr, m_overlayVB.GetAddressOf());
    if (FAILED(hr)) return false;

    // Depth stencil state: no depth test
    D3D11_DEPTH_STENCIL_DESC dssDesc = {};
    dssDesc.DepthEnable = FALSE;
    dssDesc.StencilEnable = FALSE;
    hr = device->CreateDepthStencilState(&dssDesc, m_overlayDSS.GetAddressOf());
    if (FAILED(hr)) return false;

    // Rasterizer state: no culling
    D3D11_RASTERIZER_DESC rsDesc = {};
    rsDesc.FillMode = D3D11_FILL_SOLID;
    rsDesc.CullMode = D3D11_CULL_NONE;
    rsDesc.DepthClipEnable = TRUE;
    hr = device->CreateRasterizerState(&rsDesc, m_overlayRS.GetAddressOf());
    if (FAILED(hr)) return false;

    // Blend state: opaque
    D3D11_BLEND_DESC bsDesc = {};
    bsDesc.RenderTarget[0].BlendEnable = FALSE;
    bsDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device->CreateBlendState(&bsDesc, m_overlayBS.GetAddressOf());
    if (FAILED(hr)) return false;

    // Blend state: additive (ONE/ONE) for shrine beam glow
    D3D11_BLEND_DESC abDesc = {};
    abDesc.RenderTarget[0].BlendEnable = TRUE;
    abDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
    abDesc.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
    abDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
    abDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
    abDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
    abDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
    abDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    hr = device->CreateBlendState(&abDesc, m_additiveBS.GetAddressOf());
    if (FAILED(hr)) return false;

    return true;
}

// ---------------------------------------------------------------------------
// ImGui init / shutdown (private context for this window)
// ---------------------------------------------------------------------------

std::string GetReplayFontBasePath()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Fonts"))
            return (dir / "Textures" / "Fonts").string();
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    return "";
}

void ReplayWindow::InitImGui()
{
    if (m_imguiInitialized) return;

    ImGuiContext* prevCtx = ImGui::GetCurrentContext();

    m_imguiContext = ImGui::CreateContext();
    ImGui::SetCurrentContext(m_imguiContext);
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;
    io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 4.0f;
    style.FrameRounding = 2.0f;
    style.GrabRounding = 2.0f;

    // Load the same font as the main UI
    float fontSize = GuiGlobalConstants::saved_font_size;
    int fontIdx = GuiGlobalConstants::saved_font_index;
    if (fontIdx < 0 || fontIdx >= g_fontTableCount) fontIdx = 2;
    const FontEntry& fe = g_fontTable[fontIdx];
    bool fontLoaded = false;

    if (fe.fileName)
    {
        std::string fullPath;
        if (fe.isSystemFont)
            fullPath = std::string("C:\\Windows\\Fonts\\") + fe.fileName;
        else
        {
            std::string base = GetReplayFontBasePath();
            if (!base.empty()) fullPath = base + "\\" + fe.fileName;
        }
        if (!fullPath.empty() && std::filesystem::exists(fullPath))
        {
            io.Fonts->AddFontFromFileTTF(fullPath.c_str(), fontSize);
            fontLoaded = true;
        }
    }
    if (!fontLoaded)
        io.Fonts->AddFontDefault();

    // Merge symbol glyphs so arrows (U+2190-21FF) and misc symbols render
    {
        ImFontConfig mergeConfig;
        mergeConfig.MergeMode = true;
        mergeConfig.PixelSnapH = true;
        static const ImWchar symbolRanges[] = {
            0x2190, 0x21FF,   // Arrows (includes → U+2192)
            0x2500, 0x257F,   // Box Drawing
            0x25A0, 0x25FF,   // Geometric Shapes
            0x2600, 0x26FF,   // Miscellaneous Symbols (includes ⚔ U+2694)
            0, 0
        };
        const char* symbolFonts[] = {
            "C:\\Windows\\Fonts\\seguisym.ttf",
            "C:\\Windows\\Fonts\\segoeui.ttf",
            "C:\\Windows\\Fonts\\arial.ttf",
        };
        for (const char* path : symbolFonts)
        {
            if (std::filesystem::exists(path))
            {
                io.Fonts->AddFontFromFileTTF(path, fontSize, &mergeConfig, symbolRanges);
                break;
            }
        }

        // Extended Latin, Greek, Cyrillic, CJK - guild names and tags can be Korean, Japanese or
        // Chinese. Same ranges and fallbacks as the main window (MapBrowser.cpp MergeUnicodeFallback),
        // which is why the library showed them and the replay drew '?'.
        static const ImWchar cjkRanges[] = {
            0x0100, 0x024F,   // Latin Extended-A + B
            0x0250, 0x02AF,   // IPA Extensions
            0x1E00, 0x1EFF,   // Latin Extended Additional
            0x0370, 0x03FF,   // Greek and Coptic
            0x0400, 0x04FF,   // Cyrillic
            0x0500, 0x052F,   // Cyrillic Supplement
            0x3000, 0x30FF,   // CJK Symbols, Hiragana, Katakana
            0x3100, 0x312F,   // Bopomofo
            0x31F0, 0x31FF,   // Katakana Phonetic Extensions
            0xAC00, 0xD7A3,   // Hangul Syllables
            0x3131, 0x318E,   // Hangul Compatibility Jamo
            0x4E00, 0x9FFF,   // CJK Unified Ideographs
            0xFF00, 0xFFEF,   // Halfwidth and Fullwidth Forms
            0, 0
        };
        const char* cjkFallbacks[] = {
            "C:\\Windows\\Fonts\\malgun.ttf",
            "C:\\Windows\\Fonts\\meiryo.ttc",
            "C:\\Windows\\Fonts\\msgothic.ttc",
            "C:\\Windows\\Fonts\\YuGothR.ttc",
        };
        for (const char* path : cjkFallbacks)
        {
            if (std::filesystem::exists(path) &&
                io.Fonts->AddFontFromFileTTF(path, fontSize, &mergeConfig, cjkRanges))
                break;
        }
    }

    // Load Lato fonts for scene overlays (timer, jumbo, morale)
    {
        std::string base = GetReplayFontBasePath();
        if (!base.empty())
        {
            std::string latoRegPath = base + "\\Lato-Regular.ttf";
            std::string latoBoldPath = base + "\\Lato-Bold.ttf";
            if (std::filesystem::exists(latoRegPath))
                m_latoRegular = io.Fonts->AddFontFromFileTTF(latoRegPath.c_str(), 19.f);
            if (std::filesystem::exists(latoBoldPath))
            {
                m_latoBold    = io.Fonts->AddFontFromFileTTF(latoBoldPath.c_str(), 18.f);
                m_latoBoldBig = io.Fonts->AddFontFromFileTTF(latoBoldPath.c_str(), 40.f);
            }
            std::string frizPath = base + "\\friz-quadrata-std-medium-5870338ec7ef8.otf";
            if (std::filesystem::exists(frizPath))
                m_frizHud = io.Fonts->AddFontFromFileTTF(frizPath.c_str(), 32.f);
        }
    }
    // A live match's name tags (ReplayWindow_AgentOverlay.cpp): GW draws them in its own DAT font at a
    // fixed 12 / 14 px (font index 0); Tahoma with a 14 px em (ImGui sizes by ascent minus descent, 1.207 em)
    // matches its 10 px capitals and its widths. Unfiltered and pixel-snapped, like the game's.
    if (std::filesystem::exists("C:\\Windows\\Fonts\\tahoma.ttf"))
    {
        ImFontConfig labelConfig;
        labelConfig.OversampleH = 1;
        labelConfig.OversampleV = 1;
        labelConfig.PixelSnapH = true;
        m_liveLabelFont = io.Fonts->AddFontFromFileTTF("C:\\Windows\\Fonts\\tahoma.ttf", 17.f, &labelConfig);
    }

    io.Fonts->Build();

    ImGui_ImplWin32_Init(m_hwnd);
    ImGui_ImplDX11_Init(m_deviceResources->GetD3DDevice(),
                        m_deviceResources->GetD3DDeviceContext());

    m_imguiInitialized = true;
    LoadUILayout();
    LoadHeatmapSettings();

    ImGui::SetCurrentContext(prevCtx);
}

void ReplayWindow::ShutdownImGui()
{
    if (!m_imguiInitialized) return;

    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    bool needRestore = (prevCtx != m_imguiContext);

    ImGui::SetCurrentContext(m_imguiContext);

    SaveUILayout();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext(m_imguiContext);
    m_imguiContext = nullptr;
    m_imguiInitialized = false;

    if (needRestore)
        ImGui::SetCurrentContext(prevCtx);
    else
        ImGui::SetCurrentContext(nullptr);
}

// ---------------------------------------------------------------------------
// Loading phase: Validate
// ---------------------------------------------------------------------------

void ReplayWindow::StepValidate()
{
    if (!m_totalLoadTimerStarted) {
        m_totalLoadStartTime = LoadClock::now();
        m_totalLoadTimerStarted = true;
    }
    m_phaseStartTime = LoadClock::now();

    if (!m_datManager || !m_hashIndex)
    {
        m_errorMsg = "gw.dat is missing or unreadable.";
        m_loadingPhase = LoadingPhase::Error;
        return;
    }

    if (m_datManager->m_initialization_state < InitializationState::IndexReady)
    {
        m_errorMsg = "gw.dat is still loading. Please wait and try again.";
        m_loadingPhase = LoadingPhase::Error;
        return;
    }

    uint32_t datFileHash = m_replayCtx.datMapId;
    if (datFileHash == 0)
    {
        m_errorMsg = std::format("Unknown map_id {}. No dat mapping available.", m_replayCtx.mapId);
        m_loadingPhase = LoadingPhase::Error;
        return;
    }

    auto it = m_hashIndex->find(static_cast<int>(datFileHash));
    if (it == m_hashIndex->end() || it->second.empty())
    {
        m_errorMsg = std::format("Unable to load map for map_id {} (dat ID 0x{:X}).",
                                 m_replayCtx.mapId, datFileHash);
        m_loadingPhase = LoadingPhase::Error;
        return;
    }

    // Launch async agent snapshot parsing in parallel with map loading
    if (!m_replayCtx.agentParseProgress)
    {
        m_replayCtx.agentParseProgress = std::make_shared<AgentParseProgress>();
        LaunchAgentSnapshotParsing(m_replayCtx.matchFolderPath,
                                   m_replayCtx.agentParseProgress);
    }

    // Launch async StoC event parsing in parallel
    if (!m_replayCtx.stocParseProgress)
    {
        m_replayCtx.stocParseProgress = std::make_shared<StoCParseProgress>();
        LaunchStoCParsing(m_replayCtx.matchFolderPath, m_replayCtx.stocParseProgress);
    }

    m_loadTiming.validateSec = std::chrono::duration<double>(LoadClock::now() - m_phaseStartTime).count();
    OutputDebugStringA(std::format("[ReplayLoad] Validate: {:.3f}s\n", m_loadTiming.validateSec).c_str());

    m_loadingPhase = LoadingPhase::Init;
}

// ---------------------------------------------------------------------------
// Loading phase: Init (parse map, terrain, env, sky, water, fog)
// ---------------------------------------------------------------------------


// =================================================================================================
// THE MAP'S ENVIRONMENT AT A POINT
//
// A map does not have one environment. It has a list of fog settings, a list of lighting settings,
// a list of skies and so on, plus a DEFAULT saying which entry of each list applies where nothing
// else does, plus a table of REGIONS - circles - each naming its own entries and applying inside
// its own radius. Of the sixteen guild halls, six carry more than one fog or lighting entry; Isle
// of the Dead carries four fog and five lighting entries across eight regions.
//
// WHAT WAS WRONG. This code used to read those indices out of `env_sub_chunk8`, believing it a list
// of presets. It is not a list: it is the single default record, and reading its first uint16 as a
// count yields zero on every map tested - so the selection silently fell back to ENTRY 0 OF EVERY
// LIST, on every map. On Druid's Isle that is the difference between the warm brown haze
// (136, 87, 63) starting at 3200 units, which the replay drew, and the blue-grey (104, 119, 148)
// starting at 1000, which the map asks for and the game shows. The lighting entry was wrong by the
// same mechanism.
//
// WHAT THE CLIENT DOES, and this follows it:
//
//   * weight per region - 1 inside the inner radius, 0 outside the outer radius, and
//     `(rOut^2 - d^2) / (rOut^2 - rIn^2)` in between, on the SQUARED distance;
//   * FOG AND LIGHTING ARE BLENDED, not switched: every field is a weighted average over every
//     region that contributes, and where the weights do not reach 1 the default environment
//     supplies the remainder. Crossing a boundary is a crossfade, which is why this runs per frame
//     rather than once at load;
//   * the sky and sky-texture slots are winner-takes-all instead - the single highest-weight region
//     wins - which is why `EnvIndicesAt` is separate and is used only at load, where those slots
//     decide which textures to fetch.
//
// Regions are stored in the map's own coordinates: every region centre of all sixteen guild halls
// falls inside its map's bounds as stored, which it would not if an origin still had to be added,
// so they are used as they are.
//
// WHAT THIS DOES NOT DO. It does not move the light's DIRECTION - the client derives that from an
// angle this parser does not read, and `SetDirectionalLight` re-renders the shadow cache whenever
// the direction moves, which must not happen every frame. It does not touch the specular, and it
// does not apply the sky's own haze scale. See the map lighting model note under
// docs/appearance_data for what is proven, what is read and what is still unknown.
// =================================================================================================

// The weight one region has at a point, as the client computes it.
static float ReplayEnvRegionWeight(const EnvRegion& r, float x, float z)
{
    const float dx = x - static_cast<float>(r.x);
    const float dz = z - static_cast<float>(r.y);
    const float d2 = dx * dx + dz * dz;
    const float in2 = static_cast<float>(r.radius_inner) * static_cast<float>(r.radius_inner);
    const float out2 = static_cast<float>(r.radius_outer) * static_cast<float>(r.radius_outer);
    if (d2 > out2)
        return 0.0f;
    if (d2 <= in2 || out2 <= in2)
        return 1.0f;
    return (out2 - d2) / (out2 - in2);
}

// The map's sun elevation for the Natural light (private MapLightModel).
static float ReplayMapSunElevation(const FFNA_MapFile& map)
{
    return MapLightSunElevation(map.terrain_chunk.some_small_float,
                                map.environment_info_chunk.env_sun_angle_byte);
}

// ---- THE CLASSIC LIGHT, RECOVERED FROM THE LAST COMMIT ----------------------------------------
//
// This is `git show HEAD:SourceFiles/ReplayWindow.cpp`'s light block, arithmetic for arithmetic,
// and it is deliberately NOT a tidied version of it: the colour bytes are divided by 255*2 and
// the HSL LIGHTNESS of the result is then overwritten with `max(intensity/255 * 0.9, floor)`,
// floor 0.70 for the ambient and 0.50 for the sun. Both halves matter and neither is redundant -
// the /2 changes where the lightness sits and therefore what HSL calls the SATURATION, so the
// same hue comes back at a different vividness if the divisor is dropped.
//
// What it is: a visibility aid, written so that a dark map could still be browsed. It throws the
// map's authored LEVEL away and keeps its HUE. It is not the client's law - the client has no
// floors anywhere - and it is the picture the owner has approved, so Classic mode ships it.
//
// THE ONE DIFFERENCE from the commit is the INPUT, not the arithmetic: the commit fed it
// `env_sub_chunk3[0]` on every map, because the region table was never read, and this is fed the
// region-blended bytes resolved at the query point. On a one-region map that is the region's own
// entry; on Corrupted Isle the tower side gets its warm entry and the blue base its blue one,
// both floored to the same level as before.
static void ReplayClassicMapLight(const float amb_bytes[3], float amb_intensity_byte,
                                  const float sun_bytes[3], float sun_intensity_byte,
                                  XMFLOAT4* out_ambient, XMFLOAT4* out_diffuse)
{
    const float light_div = 2.0f;
    const float ambient_intensity = amb_intensity_byte / 255.0f;
    const float diffuse_intensity = sun_intensity_byte / 255.0f;

    XMFLOAT4 ambient(amb_bytes[0] / (255.0f * light_div), amb_bytes[1] / (255.0f * light_div),
                     amb_bytes[2] / (255.0f * light_div), 1.0f);
    XMFLOAT4 diffuse(sun_bytes[0] / (255.0f * light_div), sun_bytes[1] / (255.0f * light_div),
                     sun_bytes[2] / (255.0f * light_div), 1.0f);

    XMFLOAT3 ahls = RGBAtoHSL(ambient);
    XMFLOAT3 dhls = RGBAtoHSL(diffuse);
    ahls.z = std::max(ambient_intensity * 0.9f, 0.7f);
    dhls.z = std::max(diffuse_intensity * 0.9f, 0.5f);
    *out_ambient = HSLtoRGBA(ahls);
    *out_diffuse = HSLtoRGBA(dhls);
}

// Winner-takes-all: the indices of the highest-weight region at this point, or the map default
// where no region reaches. Used for the slots that decide which TEXTURES get loaded.
void ReplayWindow::EnvIndicesAt(float world_x, float world_z, uint16_t out_indices[8]) const
{
    const auto& env = m_mapFile.environment_info_chunk;
    for (int f = 0; f < 8; f++)
        out_indices[f] = env.env_default_valid ? env.env_default.indices[f] : 0u;

    float best = 0.0f;
    const EnvRegion* winner = nullptr;
    for (const EnvRegion& r : env.env_regions)
    {
        const float w = ReplayEnvRegionWeight(r, world_x, world_z);
        if (w > best)
        {
            best = w;
            winner = &r;
        }
    }
    if (winner)
        for (int f = 0; f < 8; f++)
            out_indices[f] = winner->indices[f];
}

// ---- THE GROUND LINE -------------------------------------------------------------------------
//
// `pixel = albedo x light`. The environment block below reports the light. This reports the albedo,
// and it reports it for the ONE tile the query point is standing on, because that is the tile every
// measurement in the note is taken from and the only one a screenshot can be checked against.
//
// It reproduces, on the CPU, exactly what Terrain::GenerateTerrainMesh writes into the vertices and
// what TerrainRevPixelShader::SampleAtlas then decodes out of them:
//
//   * the quad's four corner texture indices come straight from the terrain chunk;
//   * a uniform quad takes one layer, a mixed one takes the variant table's layers in sorted index
//     order, padded with the neutral slot;
//   * `atlas_idx = tex_idx + 1`, `slot = row * 8 + col`, `layerIndex = slot - 1`, so the ARRAY
//     SLICE a tile lands on is its own texture index - unless the upload list lost an entry, which
//     the load-time line above reports;
//   * the shader's progressive blend is `result = lerp(result, t, t.a)` over the three layers.
//
// The per-slice colour is the whole-texture mean rather than the exact texel, which is what a tile
// of ground averages to on screen and is the right thing to compare a screenshot patch against.
// The quadrant the tile picks is not reproduced: all four quadrants of a terrain texture are the
// same material, so the mean is the mean.
void ReplayWindow::LogTerrainAlbedoAt(float world_x, float world_z, const float ambient[3],
                                      const float sun[3],
                                      const DirectionalLight* natural_light) const
{
    if (!m_terrain || m_terrainSliceAlbedo.empty())
        return;
    const auto& tix = m_terrain->m_texture_index_grid;
    const auto& b = m_terrain->m_bounds;
    const int gx = static_cast<int>(m_terrain->m_grid_dim_x);
    const int gz = static_cast<int>(m_terrain->m_grid_dim_z);
    if (tix.empty() || b.map_max_x <= b.map_min_x || b.map_max_z <= b.map_min_z)
        return;

    int cx = static_cast<int>((world_x - b.map_min_x) / (b.map_max_x - b.map_min_x) * gx);
    int cz = static_cast<int>((world_z - b.map_min_z) / (b.map_max_z - b.map_min_z) * gz);
    cx = std::clamp(cx, 0, gx - 2);
    cz = std::clamp(cz, 0, gz - 2);
    if (cz + 1 >= static_cast<int>(tix.size()) || cx + 1 >= static_cast<int>(tix[cz].size()))
        return;

    const int t_bl = static_cast<int>(tix[cz][cx]);
    const int t_br = static_cast<int>(tix[cz][cx + 1]);
    const int t_tl = static_cast<int>(tix[cz + 1][cx]);
    const int t_tr = static_cast<int>(tix[cz + 1][cx + 1]);

    // Which slices the three layers land on, in the shader's own order.
    int layer_slice[3] = {-1, -1, -1};
    if (t_tl == t_tr && t_tl == t_bl && t_tl == t_br)
    {
        layer_slice[0] = t_tl;
    }
    else
    {
        // std::map iterates by key, which is the order Terrain.cpp builds its layers in.
        std::map<int, int> tex_to_corners;
        tex_to_corners[t_tl] |= 1;
        tex_to_corners[t_tr] |= 2;
        tex_to_corners[t_bl] |= 4;
        tex_to_corners[t_br] |= 8;
        int at = 0;
        for (const auto& [tex, mask] : tex_to_corners)
        {
            (void)mask;
            if (at < 3)
                layer_slice[at++] = tex;
        }
        // The 2-texture case adds ONE MORE variant of the second texture - but only when the
        // variant table has a secondary for that corner mask; the other masks take the neutral
        // slot instead. The masks that carry one, read off VARIANT_LOOKUP in Terrain.cpp:
        static const bool kHasSecondary[16] = {true,  false, false, false, false, false, true, true,
                                               false, true,  false, true,  false, true,  true, true};
        if (tex_to_corners.size() == 2 && at < 3)
        {
            const auto second = std::next(tex_to_corners.begin());
            if (kHasSecondary[second->second & 15])
                layer_slice[at++] = second->first;
        }
    }

    float albedo[3] = {0.0f, 0.0f, 0.0f};
    char layers[320];
    layers[0] = '\0';
    size_t written = 0;
    const auto append = [&](const char* fmt, auto... args) {
        if (written + 1 >= sizeof(layers))
            return;
        const int n = std::snprintf(layers + written, sizeof(layers) - written, fmt, args...);
        if (n > 0)
            written = std::min(written + static_cast<size_t>(n), sizeof(layers) - 1);
    };
    for (int l = 0; l < 3; l++)
    {
        const int s = layer_slice[l];
        if (s < 0)
            continue;
        if (s >= static_cast<int>(m_terrainSliceAlbedo.size()))
        {
            // The one failure the whole instrument exists to catch: a tile naming a slice the
            // array does not have, which is what a dropped or skipped texture looks like.
            append("%s[%d: slice %d IS PAST THE END OF THE ARRAY]", l ? " " : "", l, s);
            continue;
        }
        const TerrainSliceAlbedo& a = m_terrainSliceAlbedo[s];
        const float w = (l == 0) ? 1.0f : a.mean_alpha;
        for (int c = 0; c < 3; c++)
            albedo[c] += (a.mean_rgb[c] - albedo[c]) * w;
        append("%s[%d: slice %d file 0x%X rgb %.3f/%.3f/%.3f weight %.3f]", l ? " " : "", l, s,
               a.file_id, a.mean_rgb[0], a.mean_rgb[1], a.mean_rgb[2], w);
    }

    RunLog::Line("map:   ground tile (%d, %d) corner texture indices TL %d TR %d BL %d BR %d",
                 cx, cz, t_tl, t_tr, t_bl, t_br);
    RunLog::Line("map:     layers %s", layers);

    // The pixel those two produce, under the terrain's own law: one lerp between the ambient and
    // the ambient-plus-sun endpoint, at the quartic bake of this tile's own slope. No haze - the
    // height term is clear on any ground above the band, which is where every measurement is taken.
    const float nx = 0.0f, ny = 1.0f, nz = 0.0f;   // the basin floor is flat to within a degree
    const float inv_len = 1.0f / std::sqrt(1.0f + 0.98f * 0.98f);
    const float ndl = std::clamp(nx * (-1.0f * inv_len) + ny * (0.98f * inv_len) + nz * 0.0f,
                                 0.0f, 1.0f);
    const float om = 1.0f - ndl;
    const float bake = 1.0f - om * om * om * om;
    // WHICHEVER LAW IS IN FORCE, and it says which. In Classic mode the terrain program runs the
    // committed formula - `albedo * 1.4 * lightingColor` with `lightingColor = ambient + sun*N.L`
    // out of the vertex program - so the client's quartic bake plays no part and printing it would
    // describe a picture that is not on the screen. The view-dependent specular highlight
    // (specular * pow(N.H, 80), a light the map never sets) is left out of this line: it is zero
    // on flat ground away from the mirror angle and it has no per-tile meaning.
    //
    // THE GAIN IS IN BOTH BRANCHES, because it is now live in both modes, and in each it is
    // written where the shader writes it - on the light's inputs. In Classic the vertex program
    // scales the FLOORED ambient and sun before summing them, which is arithmetically the same as
    // the single `* gain` below; in Client (experimental) it is the two endpoints of the lerp,
    // each clamped per channel afterwards, so no log can be read against the old post-clamp form.
    // Classic's own law has no clamp of its own and never had one, and that is left alone here:
    // the value this line predicts is what the frame draws.
    const bool classic = GuiGlobalConstants::IsClassicMapLight();
    const float gain = GuiGlobalConstants::EffectiveMapLightGain();
    float px[3];
    if (natural_light)
    {
        // NATURAL: the map's own shade byte at this vertex, and the light the private law gives
        // there on open ground (no runtime shadow).
        const auto& sg = m_terrain->get_terrain_shadow_map_grid();
        const int sx = std::clamp(static_cast<int>((world_x - b.map_min_x) /
                                                   (b.map_max_x - b.map_min_x) * gx + 0.5f),
                                  0, gx);
        const int sz = std::clamp(static_cast<int>((world_z - b.map_min_z) /
                                                   (b.map_max_z - b.map_min_z) * gz + 0.5f),
                                  1, gz);
        const float shade = (sz < static_cast<int>(sg.size()) &&
                             sx < static_cast<int>(sg[sz].size()))
                                ? static_cast<float>(sg[sz][sx]) / 255.0f
                                : 1.0f;
        float light[3];
        MapLightNaturalGroundLight(*natural_light, shade, gain, light);
        for (int c = 0; c < 3; c++)
            px[c] = albedo[c] * light[c];
        RunLog::Line("map:     blended albedo (%.3f, %.3f, %.3f) red/blue %.2f; Natural light, shade "
                     "byte %.0f here, gain %.2fx -> light (%.3f, %.3f, %.3f), pixel (%.1f, %.1f, "
                     "%.1f) of 255 before the screen clamp",
                     albedo[0], albedo[1], albedo[2],
                     albedo[2] > 0.0f ? albedo[0] / albedo[2] : 0.0f, shade * 255.0f, gain,
                     light[0], light[1], light[2], px[0] * 255.0f, px[1] * 255.0f,
                     px[2] * 255.0f);
        return;
    }
    for (int c = 0; c < 3; c++)
    {
        if (classic)
        {
            px[c] = albedo[c] * 1.4f * (ambient[c] + sun[c] * ndl) * gain;
        }
        else
        {
            const float amb = std::min(1.0f, ambient[c] * gain);
            const float lit = std::min(1.0f, (ambient[c] + sun[c]) * gain);
            px[c] = albedo[c] * (amb + (lit - amb) * bake);
        }
    }
    if (classic)
        RunLog::Line("map:     blended albedo (%.3f, %.3f, %.3f) red/blue %.2f; flat-ground N.L "
                     "%.3f; Classic law `albedo * 1.4 * (ambient + sun * N.L) * gain` at %.2fx "
                     "-> pixel (%.1f, %.1f, %.1f) of 255 before the scene bloom",
                     albedo[0], albedo[1], albedo[2],
                     albedo[2] > 0.0f ? albedo[0] / albedo[2] : 0.0f, ndl, gain, px[0] * 255.0f,
                     px[1] * 255.0f, px[2] * 255.0f);
    else
        RunLog::Line("map:     blended albedo (%.3f, %.3f, %.3f) red/blue %.2f; flat-ground bake "
                     "%.3f; light gain %.2fx pre-clamp -> pixel (%.1f, %.1f, %.1f) of 255 before "
                     "the scene bloom",
                     albedo[0], albedo[1], albedo[2],
                     albedo[2] > 0.0f ? albedo[0] / albedo[2] : 0.0f, bake, gain, px[0] * 255.0f,
                     px[1] * 255.0f, px[2] * 255.0f);
}

// The water entry live at a point: winner-takes-all on slot 6, like the client's EnvUpdate
// (0x007178f1). Swaps the height, the parameters and the two textures only when the winner
// changes, so a still camera costs one lookup.
void ReplayWindow::ApplyMapWater(float world_x, float world_z)
{
    if (!m_mapRenderer || m_liveWaterEntry < 0)
        return;
    const auto& env = m_mapFile.environment_info_chunk;
    uint16_t idx[8];
    EnvIndicesAt(world_x, world_z, idx);
    const int entry = idx[6] < env.env_sub_chunk6.size() ? idx[6] : 0;
    if (entry == m_liveWaterEntry)
        return;
    m_liveWaterEntry = entry;

    const EnvSubChunk7* wind = nullptr;
    if (!env.env_sub_chunk7.empty())
        wind = &env.env_sub_chunk7[m_waterWindEntry < env.env_sub_chunk7.size() ? m_waterWindEntry : 0u];
    m_mapRenderer->UpdateWaterProperties(env.env_sub_chunk6[entry], wind);

    const int waterMeshId = m_mapRenderer->GetWaterMeshId();
    if (waterMeshId >= 0 && entry < (int)m_waterEntryTextures.size())
    {
        const auto& textures = m_waterEntryTextures[entry];
        auto obj = m_mapRenderer->GetMeshManager()->GetMeshPerObjectData(waterMeshId);
        if (obj.has_value())
        {
            PerObjectCB waterObj = obj.value();
            for (int i = 0; i < (int)textures.size(); i++)
                waterObj.texture_types[i / 4][i % 4] = textures[i] == nullptr ? 0xFF : 0;
            m_mapRenderer->GetMeshManager()->UpdateMeshPerObjectData(waterMeshId, waterObj);
        }
        m_mapRenderer->GetMeshManager()->SetTexturesForMesh(waterMeshId, textures, 0);
    }
    RunLog::Line("map: water entry %d live at (%.0f, %.0f) - surface height %.0f", entry, world_x,
                 world_z, env.env_sub_chunk6[entry].water_surface_base_height);
}

void ReplayWindow::ApplyMapEnvironment(float world_x, float world_z)
{
    if (!m_mapRenderer)
        return;
    ApplyMapWater(world_x, world_z);
    const auto& env = m_mapFile.environment_info_chunk;
    if (env.env_sub_chunk2.empty() && env.env_sub_chunk3.empty())
        return;

    float acc_w = 0.0f;
    float fog_r = 0.0f, fog_g = 0.0f, fog_b = 0.0f;
    float fog_d0 = 0.0f, fog_d1 = 0.0f, fog_z0 = 0.0f, fog_z1 = 0.0f;
    float amb_r = 0.0f, amb_g = 0.0f, amb_b = 0.0f, amb_i = 0.0f;
    float sun_r = 0.0f, sun_g = 0.0f, sun_b = 0.0f, sun_i = 0.0f;
    // Sub-list 1 carries the two post-process scalars. Slot 1 is one of the BLENDED slots in the
    // client's accumulator - only slots 0, 5 and 6 are winner-takes-all - so it is averaged over
    // the contributing regions exactly like the fog and the light.
    float sky_bloom_byte = 0.0f, sky_sat_byte = 0.0f;

    const auto accumulate = [&](uint16_t fog_index, uint16_t light_index, uint16_t sky_index,
                                float w) {
        if (sky_index < env.env_sub_chunk1.size())
        {
            const auto& s = env.env_sub_chunk1[sky_index];
            sky_bloom_byte += static_cast<float>(s.sky_brightness_maybe) * w;
            sky_sat_byte += static_cast<float>(s.sky_saturaion_maybe) * w;
        }
        else
        {
            // No record: neutral saturation, no glow, so an absent list cannot darken or grey the
            // frame.
            sky_sat_byte += 255.0f * w;
        }
        if (fog_index < env.env_sub_chunk2.size())
        {
            const auto& f = env.env_sub_chunk2[fog_index];
            fog_r += f.fog_red * w;
            fog_g += f.fog_green * w;
            fog_b += f.fog_blue * w;
            fog_d0 += static_cast<float>(f.fog_distance_start) * w;
            fog_d1 += static_cast<float>(f.fog_distance_end) * w;
            fog_z0 += static_cast<float>(f.fog_z_start_maybe) * w;
            fog_z1 += static_cast<float>(f.fog_z_end_maybe) * w;
        }
        if (light_index < env.env_sub_chunk3.size())
        {
            const auto& l = env.env_sub_chunk3[light_index];
            amb_r += l.ambient_red * w;
            amb_g += l.ambient_green * w;
            amb_b += l.ambient_blue * w;
            amb_i += l.ambient_intensity * w;
            sun_r += l.sun_red * w;
            sun_g += l.sun_green * w;
            sun_b += l.sun_blue * w;
            sun_i += l.sun_intensity * w;
        }
        acc_w += w;
    };

    int contributing = 0;
    for (const EnvRegion& r : env.env_regions)
    {
        const float w = ReplayEnvRegionWeight(r, world_x, world_z);
        if (w > 0.0f)
        {
            accumulate(r.indices[2], r.indices[3], r.indices[1], w);
            contributing++;
        }
    }
    if (acc_w < 1.0f)
    {
        const uint16_t dfog = env.env_default_valid ? env.env_default.indices[2] : 0u;
        const uint16_t dlight = env.env_default_valid ? env.env_default.indices[3] : 0u;
        const uint16_t dsky = env.env_default_valid ? env.env_default.indices[1] : 0u;
        accumulate(dfog, dlight, dsky, 1.0f - acc_w);
    }
    if (acc_w <= 0.0f)
        return;

    const float inv = 1.0f / acc_w;

    // ONCE PER MAP, all numbers. Which environment entry is live is now a decision rather than a
    // constant, and a map that looks wrong is either the wrong entry or the right entry rendered
    // wrongly - two different problems that look identical on screen. This says which.
    {
        // RE-EMITTED WHENEVER THE ANSWER CHANGES, not once per map. The whole point of the region
        // table is that the answer moves with the viewpoint, so a single line written at load time
        // reports the load-time query and says nothing at all about what the camera resolves to
        // while the replay runs - which is exactly the question. Rate limited to twice a second
        // and gated on the values actually moving, so a stationary camera writes one line.
        static const void* reported_for = nullptr;
        // AND THE MODE, because switching it moves no byte in the table. Without this the
        // block stays silent until the camera moves, and the next reader has a log whose mode
        // line describes the mode before the switch.
        static int reported_mode = -1;
        static float last[8] = {0};
        static std::chrono::steady_clock::time_point last_at{};
        const float now_vals[8] = {(amb_r * inv), (amb_g * inv), (amb_b * inv), (sun_i * inv),
                                   (fog_r * inv), (fog_g * inv), (fog_b * inv), (fog_d0 * inv)};
        bool moved = (reported_for != static_cast<const void*>(&env)) ||
                     (reported_mode != GuiGlobalConstants::map_light_mode);
        for (int i = 0; i < 8 && !moved; i++)
            moved = std::fabs(now_vals[i] - last[i]) > 0.5f;
        const auto now = std::chrono::steady_clock::now();
        if (moved && (reported_for != static_cast<const void*>(&env) ||
                      now - last_at > std::chrono::milliseconds(500)))
        {
            last_at = now;
            for (int i = 0; i < 8; i++)
                last[i] = now_vals[i];
            reported_for = static_cast<const void*>(&env);
            reported_mode = GuiGlobalConstants::map_light_mode;
            RunLog::Line("map: environment lists - %zu fog, %zu lighting, %zu sky; %zu region(s), "
                         "default entry fog %u lighting %u",
                         env.env_sub_chunk2.size(), env.env_sub_chunk3.size(),
                         env.env_sub_chunk1.size(), env.env_regions.size(),
                         env.env_default_valid ? env.env_default.indices[2] : 0u,
                         env.env_default_valid ? env.env_default.indices[3] : 0u);
            if (m_envFromCamera)
                // WHICH RULE GAVE THE QUERY POINT, named on the line. A point thousands of units
                // from the action and a point on the agent look identical as two numbers; the
                // round that cost the most was one where the line said "looking at" and the point
                // was neither where the camera was nor what it was framing.
                RunLog::Line("map:   camera eye (%.0f, %.0f, %.0f) looking at (%.0f, %.0f) from %s "
                             "- %d region(s) contribute, total weight %.3f",
                             m_envEye[0], m_envEye[1], m_envEye[2], world_x, world_z,
                             m_envQuerySource, contributing, acc_w > 1.0f ? 1.0f : acc_w);
            else
                RunLog::Line("map:   at (%.0f, %.0f) before the camera exists - %d region(s) "
                             "contribute, total weight %.3f",
                             world_x, world_z, contributing, acc_w > 1.0f ? 1.0f : acc_w);
            for (size_t r = 0; r < env.env_regions.size(); r++)
            {
                const EnvRegion& reg = env.env_regions[r];
                const float w = ReplayEnvRegionWeight(reg, world_x, world_z);
                const float dx = world_x - static_cast<float>(reg.x);
                const float dz = world_z - static_cast<float>(reg.y);
                RunLog::Line("map:     region %zu at (%d, %d) radii %u/%u - distance %.0f, "
                             "weight %.3f, fog %u lighting %u",
                             r, reg.x, reg.y, reg.radius_inner, reg.radius_outer,
                             std::sqrt(dx * dx + dz * dz), w, reg.indices[2], reg.indices[3]);
            }
            RunLog::Line("map:   blended haze rgb (%.3f,%.3f,%.3f) from %.0f to %.0f, height band "
                         "%.0f to %.0f",
                         (fog_r * inv) / 255.0f, (fog_g * inv) / 255.0f, (fog_b * inv) / 255.0f,
                         fog_d0 * inv, fog_d1 * inv, fog_z0 * inv, fog_z1 * inv);
            // WHERE THE GROUND SITS IN THAT BAND, because the band on its own says nothing. A
            // round was spent on the height term believing the ground under the Tower Flag Stand
            // was at y = 0 and therefore 91% hazed; it is at y = 779, above the top of the band,
            // and the term contributes nothing there. One number settles that, so it is logged.
            if (m_terrain)
            {
                const float ground = m_terrain->get_height_at(world_x, world_z);
                const float zs = fog_z0 * inv, ze = fog_z1 * inv;
                const float denom = zs - ze;
                const float fh = (denom > 0.0f) ? ((ground - ze) / denom) : 1.0f;
                RunLog::Line("map:     ground at the query point y %.0f -> height factor %.3f "
                             "(%.0f%% haze from the height term; 1.000 is clear)",
                             ground, fh, 100.0f * (1.0f - std::clamp(fh, 0.0f, 1.0f)));
            }
            const float lai = (amb_i * inv) / 255.0f;
            const float lsi = (sun_i * inv) / 255.0f;
            RunLog::Line("map:   prop 2x modulate %s - map parameters version %u, gate byte %u "
                         "(%s)",
                         m_mapFile.modulate_2x ? "ON" : "OFF", m_mapFile.map_params_version,
                         m_mapFile.modulate_2x_byte,
                         m_mapFile.modulate_2x_known ? "read from the map" : "record not found");
            RunLog::Line("map:   sun angle byte %u -> %.3f rad, cos %.3f (parsed and carried, "
                         "deliberately NOT applied to the terrain sun - see the shader note)",
                         env.env_sun_angle_byte,
                         env.env_sun_angle_byte * (6.28318530718f / 256.0f),
                         std::cos(env.env_sun_angle_byte * (6.28318530718f / 256.0f)));
            RunLog::Line("map:   scene bloom %s, amount %.3f (sub-list 1 byte %.0f); "
                         "saturation %.3f (byte %.0f, 1.000 is neutral)",
                         GuiGlobalConstants::map_bloom_enabled ? "on" : "off",
                         ((sky_bloom_byte * inv) / 256.0f) * 0.98f + 0.008f, sky_bloom_byte * inv,
                         std::clamp((sky_sat_byte * inv) / 255.0f, 0.0f, 1.0f),
                         sky_sat_byte * inv);
            // WHICH LIGHT LAW IS IN FORCE, named on its own line. The two modes differ by a
            // factor of ten on a dark hall, so a log that does not say which one drew the frame
            // cannot be read at all.
            // The Natural light for these lines, built here: the renderer's own is set further
            // down this function, so on a map's first call it would still be the previous one.
            DirectionalLight natural_light;
            if (GuiGlobalConstants::IsNaturalMapLight())
            {
                const float amb_bytes[3] = {amb_r * inv, amb_g * inv, amb_b * inv};
                const float sun_bytes[3] = {sun_r * inv, sun_g * inv, sun_b * inv};
                MapLightNaturalApply(amb_bytes, sun_bytes, ReplayMapSunElevation(m_mapFile),
                                     natural_light);
            }
            if (GuiGlobalConstants::IsNaturalMapLight())
            {
                const DirectionalLight& nl = natural_light;
                RunLog::Line("map:   light mode NATURAL - sun at %.2f deg (terrain float %.4f, angle "
                             "byte %u), light direction (%.3f, %.3f, %.3f), terrain sun factor "
                             "%.3f. Environment light gain %.2fx (Natural's own value, default "
                             "%.2fx)",
                             ReplayMapSunElevation(m_mapFile) * 57.2957795f,
                             m_mapFile.terrain_chunk.some_small_float,
                             m_mapFile.environment_info_chunk.env_sun_angle_byte, nl.direction.x,
                             nl.direction.y, nl.direction.z, nl.pad,
                             GuiGlobalConstants::EffectiveMapLightGain(),
                             GuiGlobalConstants::kDefaultMapLightGainNatural);
            }
            else if (GuiGlobalConstants::IsClassicMapLight())
                RunLog::Line("map:   light mode CLASSIC - the last commit's light and terrain law "
                             "(ambient lightness floored at 0.70, sun at 0.50; terrain pixel is "
                             "texture * 1.4 * lightingColor), fed the region-blended colours. "
                             "Environment light gain %.2fx IN FORCE (Classic's own value, default "
                             "%.2fx, scaled onto the floored ambient and sun; 1.00x is the "
                             "previous build's brightness). The Client mode's own %.2fx is kept "
                             "and untouched",
                             GuiGlobalConstants::EffectiveMapLightGain(),
                             GuiGlobalConstants::kDefaultMapLightGainClassic,
                             GuiGlobalConstants::map_light_gain_client);
            else
                RunLog::Line("map:   light mode CLIENT (EXPERIMENTAL) - the client's own light law "
                             "with no floors, terrain drawn as one lerp between two clamped "
                             "endpoints at a quartic bake. Environment light gain %.2fx IN FORCE "
                             "(Client's own value, default %.2fx, pre-clamp - scaled onto the "
                             "light's inputs, then clamped per channel) on the terrain and the "
                             "map's own models; 1.00x is the game's own level and characters are "
                             "never scaled. The Classic mode's own %.2fx is kept and untouched",
                             GuiGlobalConstants::EffectiveMapLightGain(),
                             GuiGlobalConstants::kDefaultMapLightGainClient,
                             GuiGlobalConstants::map_light_gain_classic);
            RunLog::Line("map:   blended light - ambient (%.3f,%.3f,%.3f) sun (%.3f,%.3f,%.3f)",
                         (amb_r * inv) / 255.0f * lai, (amb_g * inv) / 255.0f * lai,
                         (amb_b * inv) / 255.0f * lai, (sun_r * inv) / 255.0f * lsi,
                         (sun_g * inv) / 255.0f * lsi, (sun_b * inv) / 255.0f * lsi);
            // THE FLOORED PAIR CLASSIC ACTUALLY APPLIES. The line above is the map's own level -
            // what the client would light with - and in Classic mode that is NOT what is drawn:
            // the floors replace the level and keep the hue, so both have to be on the page or
            // the next reader compares a screenshot against a light that was never used.
            if (GuiGlobalConstants::IsClassicMapLight())
            {
                const float amb_bytes[3] = {amb_r * inv, amb_g * inv, amb_b * inv};
                const float sun_bytes[3] = {sun_r * inv, sun_g * inv, sun_b * inv};
                XMFLOAT4 cls_amb, cls_dif;
                ReplayClassicMapLight(amb_bytes, amb_i * inv, sun_bytes, sun_i * inv, &cls_amb,
                                      &cls_dif);
                RunLog::Line("map:   Classic light APPLIED - ambient (%.3f,%.3f,%.3f) lightness "
                             "%.3f (floor 0.70, intensity byte %.0f), diffuse (%.3f,%.3f,%.3f) "
                             "lightness %.3f (floor 0.50, intensity byte %.0f)",
                             cls_amb.x, cls_amb.y, cls_amb.z,
                             std::max(((amb_i * inv) / 255.0f) * 0.9f, 0.7f), amb_i * inv,
                             cls_dif.x, cls_dif.y, cls_dif.z,
                             std::max(((sun_i * inv) / 255.0f) * 0.9f, 0.5f), sun_i * inv);
            }
            // The other half of the product, beside the light rather than inferred from it. The
            // intensity divisor here is 256, matching the light actually handed to the renderer
            // below, not the 255 the two display lines above use.
            {
                const float ai_l = (amb_i * inv) / 256.0f;
                const float si_l = (sun_i * inv) / 256.0f;
                float amb3[3] = {(amb_r * inv) / 255.0f * ai_l,
                                 (amb_g * inv) / 255.0f * ai_l,
                                 (amb_b * inv) / 255.0f * ai_l};
                float sun3[3] = {(sun_r * inv) / 255.0f * si_l,
                                 (sun_g * inv) / 255.0f * si_l,
                                 (sun_b * inv) / 255.0f * si_l};
                // THE LIGHT THE GROUND LINE IS GIVEN IS THE LIGHT THAT IS DRAWN. Handing it the
                // client-law pair while Classic is in force was the whole class of error this
                // instrument exists to stop: a pixel prediction against a light the frame never
                // saw. Same values the renderer is handed a few lines below.
                if (GuiGlobalConstants::IsClassicMapLight())
                {
                    const float amb_bytes[3] = {amb_r * inv, amb_g * inv, amb_b * inv};
                    const float sun_bytes[3] = {sun_r * inv, sun_g * inv, sun_b * inv};
                    XMFLOAT4 cls_amb, cls_dif;
                    ReplayClassicMapLight(amb_bytes, amb_i * inv, sun_bytes, sun_i * inv,
                                          &cls_amb, &cls_dif);
                    amb3[0] = cls_amb.x; amb3[1] = cls_amb.y; amb3[2] = cls_amb.z;
                    sun3[0] = cls_dif.x; sun3[1] = cls_dif.y; sun3[2] = cls_dif.z;
                }
                LogTerrainAlbedoAt(world_x, world_z, amb3, sun3,
                                   GuiGlobalConstants::IsNaturalMapLight() ? &natural_light
                                                                           : nullptr);
            }
        }
    }

    // ---- the post-process, and the owner's gain ----------------------------------------------
    //
    // THE GAME'S BLOOM IS NOT OPTIONAL AND IT IS NOT SMALL. It runs on every frame of every guild
    // hall - no preference, no map flag, no graphics option removes it, only a device-capability
    // test - so an image drawn without it is a different image, not the same image minus a
    // flourish. Its amount is per map and blended across regions like everything else here:
    // environment sub-list 1 byte 0 over 256, then v * 0.98 + 0.008. Corrupted Isle resolves to
    // 0.395 and Druid's Isle to 0.513, which is exactly what the shipped map files give.
    //
    // The saturation stage of the same chain is byte 1 of the same record over 255. It reads 255 -
    // perfectly neutral - on thirteen of the sixteen halls; only Isle of Jade (142), Uncharted
    // Isle (172) and Isle of Wurms (155) ask for anything. The tint stage's byte is zero on all
    // sixteen, so tint is never active and is not implemented.
    {
        const float v = (sky_bloom_byte * inv) / 256.0f;
        m_mapBloomAmount = v * 0.98f + 0.008f;
        m_mapSceneSaturation = std::clamp((sky_sat_byte * inv) / 255.0f, 0.0f, 1.0f);
    }

    // The user's environment light gain for the map. It reaches the terrain and the world's own
    // models and nothing else: the renderer switches it on for the world pass and off again
    // immediately afterwards, so the composed characters keep the light their rules were measured
    // against. It scales the light's INPUTS and the light is then clamped per channel; 1.00x is
    // what the game does, and the default is calibrated against the reference capture at the flag
    // stand - see the shader note and GuiGlobalConstants.
    // EffectiveMapLightGain answers for the MODE: each mode has its own persisted value and the
    // other one is left parked, so a mode switch changes the light and never the setting. It is
    // live in Classic too, where it scales the floored ambient and sun the same single
    // multiplication scales everything else - 1.00x there is the previous build, byte for byte.
    m_mapRenderer->SetMapLightGain(GuiGlobalConstants::EffectiveMapLightGain());

    // ---- the light --------------------------------------------------------------------------
    //
    // `colour = bytes / 255 * intensity`, and nothing else - no curve, no floor, no lightness
    // rewrite. That is the client's own law, read out of its light setters. What it replaced was
    // `bytes / (255 * 2)` followed by a rewrite of the result's HSL LIGHTNESS to
    // `max(intensity / 255 * 0.9, floor)`, floor 0.70 for the ambient and 0.50 for the sun - a
    // visibility aid for browsing dark maps, which threw the level away and put the ambient at
    // 0.63 to 0.92 per channel where the map asks for far less. On Druid's Isle it meant an ambient
    // of (0.663, 0.663, 0.737) instead of (0.368, 0.479, 0.623): 1.2x to 1.8x too bright, and
    // near-neutral where the map is distinctly cool.
    //
    // The first of the record's two colour-plus-intensity pairs is the AMBIENT and the second is
    // the SUN; the client splits them across two differently named setters, so that is settled
    // rather than assumed.
    //
    // The intensity byte is treated as `byte / 255`. The client holds it as a normalised float and
    // its own built-in default environment uses 0.2 and 0.896094, which is the range a byte over
    // 255 produces; the conversion line itself was not found, so this one step is a reading rather
    // than a proof, and it is recorded as such in the note.
    if (!env.env_sub_chunk3.empty())
    {
        // The INTENSITY byte is divided by 256, not 255 - the environment importer hoists a
        // 1/256 reciprocal and multiplies both intensities by it. The COLOUR bytes are still
        // divided by 255, in the light setter itself. The map's byte-to-float law really is
        // mixed like that; it is 0.4% but it is the exact answer.
        const float ai = (amb_i * inv) / 256.0f;
        const float si = (sun_i * inv) / 256.0f;
        DirectionalLight dl = m_mapRenderer->GetDirectionalLight();
        // The fixed sun and its specular, put back every frame, because only the Natural mode
        // below moves them and a switch back to another mode must find them as they were.
        dl.direction = MapRenderer::kDefaultLightDirection;
        dl.specular = MapRenderer::kDefaultLightSpecular;
        const bool natural = GuiGlobalConstants::IsNaturalMapLight();
        if (natural)
        {
            // NATURAL: the private law (MapLightModel) fills the whole light, direction and the
            // terrain's sun factor in `pad` included.
            const float amb_bytes[3] = {amb_r * inv, amb_g * inv, amb_b * inv};
            const float sun_bytes[3] = {sun_r * inv, sun_g * inv, sun_b * inv};
            MapLightNaturalApply(amb_bytes, sun_bytes, ReplayMapSunElevation(m_mapFile), dl);
        }
        else if (GuiGlobalConstants::IsClassicMapLight())
        {
            // CLASSIC: the previous override, byte for byte, fed the region-blended colours
            // instead of entry 0. See ReplayClassicMapLight above for what it is and why the
            // arithmetic is reproduced rather than rewritten.
            const float amb_bytes[3] = {amb_r * inv, amb_g * inv, amb_b * inv};
            const float sun_bytes[3] = {sun_r * inv, sun_g * inv, sun_b * inv};
            ReplayClassicMapLight(amb_bytes, amb_i * inv, sun_bytes, sun_i * inv, &dl.ambient,
                                  &dl.diffuse);
        }
        else
        {
            dl.ambient = XMFLOAT4((amb_r * inv) / 255.0f * ai, (amb_g * inv) / 255.0f * ai,
                                  (amb_b * inv) / 255.0f * ai, 1.0f);
            dl.diffuse = XMFLOAT4((sun_r * inv) / 255.0f * si, (sun_g * inv) / 255.0f * si,
                                  (sun_b * inv) / 255.0f * si, 1.0f);
        }
        // The terrain needs cos(a) as a scalar of its own: its sun endpoint is
        // `min(1, ambient + sun * cos(a) * intensity)` with no N.L on it at all. The light's spare
        // float is otherwise unused by every shader, so it carries it rather than growing the
        // per-frame buffer and every copy of its layout.
        const float sun_angle =
            static_cast<float>(m_mapFile.environment_info_chunk.env_sun_angle_byte) *
            (6.28318530718f / 256.0f);
        if (!natural)
            dl.pad = std::cos(sun_angle);
        m_mapRenderer->SetDirectionalLight(dl);
        m_mapRenderer->SetNaturalMapLight(natural);
    }
    else
    {
        m_mapRenderer->SetNaturalMapLight(false);
    }

    // ---- the haze ---------------------------------------------------------------------------
    if (!env.env_sub_chunk2.empty())
    {
        const float start = fog_d0 * inv;
        const float end = fog_d1 * inv;

        // THE CLIENT'S OWN OFF-SWITCH, and it is an off-switch rather than a repair. The Dx9
        // handler behind GrDeviceSetHaze tests the blended distances before it builds anything:
        // `end == 0` or `start > end` and it clears the device's haze-enabled flag, after which
        // the shader generator picks the haze mode that emits `oFog = 1` - no distance term, no
        // height term, no haze at all. What this used to do instead was push the end out to
        // `start + 1`, which is the opposite answer: a one-unit ramp hazes everything past the
        // near plane to solid fog colour. Neither case occurs on the sixteen guild halls - every
        // fog entry of all sixteen has 0 < start < end - so this changes no picture today; it
        // replaces a guess with the client's rule.
        const bool haze_off = !(end > 0.0f) || start > end;
        m_mapRenderer->SetFogStart(haze_off ? 0.0f : start);
        m_mapRenderer->SetFogEnd(haze_off ? 1.0e9f : end);
        // A degenerate height band is how the height half is switched off (the shaders gate it on
        // a strictly positive `fog_z_start - fog_z_end`, which is the client's own test), so an
        // off haze is expressed as "distance term saturated clear, height term absent".
        m_mapRenderer->SetFogStartY(haze_off ? 0.0f : (fog_z0 * inv));
        m_mapRenderer->SetFogEndY(haze_off ? 0.0f : (fog_z1 * inv));
        m_mapRenderer->SetClearColor(XMFLOAT4((fog_r * inv) / 255.0f, (fog_g * inv) / 255.0f,
                                              (fog_b * inv) / 255.0f, 1.0f));
    }
}

// ---- TRIALS GROUND --------------------------------------------------------------------------
//
// The DEV Test Arena (0x2FED) ships a terrain chunk whose tiles carry no real ground: by design of
// the dat it reads as one flat colour. A live (Trials) window paints it instead with the ground of a
// real guild hall, so practice looks like a match:
//
//   * the hall's own terrain chunk is parsed; its ten most used materials are classified by mean
//     colour into grass (greenest), rock (darkest) and sand (lightest warm), and only those three
//     slices are uploaded;
//   * the arena's tile grid is repainted from its own shape: rock on slopes steeper than about 37
//     degrees, sand along the low shore, grass elsewhere with worn earth patches from a seeded value
//     noise. A per-tile jitter on every threshold breaks the stair steps, and Terrain.cpp blends
//     mixed corners as it does for any map;
//   * heightmap, shadows, props, collision and pathing are untouched - only the albedo changes.
//
// Slice i of the uploaded array is index i of the rewritten grid, so the ground line in the log
// keeps naming the right file.
static constexpr uint32_t kTrialsGroundHallDat = 0x1F1FC;   // Warrior's Isle

struct TrialsGround
{
    std::vector<DatTexture> textures;
    std::vector<uint32_t> fileIds;
    std::vector<uint32_t> hallIndices;   // which tile index of the hall each slice was
};

static float TrialsGroundNoise(int x, int z, int cell, uint32_t seed)
{
    auto hash = [seed](int ix, int iz) {
        uint32_t h = static_cast<uint32_t>(ix) * 0x8DA6B343u ^ static_cast<uint32_t>(iz) * 0xD8163841u ^ seed;
        h ^= h >> 13;
        h *= 0x5BD1E995u;
        h ^= h >> 15;
        return static_cast<float>(h & 0xFFFF) / 65535.0f;
    };
    const float fx = static_cast<float>(x) / cell;
    const float fz = static_cast<float>(z) / cell;
    const int x0 = static_cast<int>(std::floor(fx));
    const int z0 = static_cast<int>(std::floor(fz));
    float tx = fx - x0, tz = fz - z0;
    tx = tx * tx * (3.0f - 2.0f * tx);
    tz = tz * tz * (3.0f - 2.0f * tz);
    const float a = hash(x0, z0), b = hash(x0 + 1, z0), c = hash(x0, z0 + 1), d = hash(x0 + 1, z0 + 1);
    return (a + (b - a) * tx) * (1.0f - tz) + (c + (d - c) * tx) * tz;
}

static bool BuildTrialsGround(DATManager* dat, const std::unordered_map<int, std::vector<int>>& hashIndex,
                              uint32_t xDims, uint32_t zDims, const std::vector<float>& heightMap,
                              const MapBounds& bounds, std::vector<uint8_t>& tileIndices, TrialsGround& out)
{
    const auto hall = hashIndex.find(static_cast<int>(kTrialsGroundHallDat));
    if (hall == hashIndex.end() || hall->second.empty())
    {
        RunLog::Line("trials ground: hall 0x%X is not in the dat - the arena keeps its own ground",
                     kTrialsGroundHallDat);
        return false;
    }
    const FFNA_MapFile hallMap = dat->parse_ffna_map_file(hall->second.at(0));
    const auto& names = hallMap.terrain_texture_filenames.array;

    // The hall's materials, most used first. The ten most used are decoded and classified by their
    // mean colour, because the usage order says nothing about WHAT a material is (Warrior's Isle's
    // most used is its beach sand).
    std::map<uint32_t, size_t> counts;
    for (uint8_t t : hallMap.terrain_chunk.terrain_texture_indices_maybe)
        counts[t]++;
    std::vector<std::pair<size_t, uint32_t>> ranked;
    for (const auto& [idx, n] : counts)
        ranked.push_back({n, idx});
    std::sort(ranked.rbegin(), ranked.rend());

    struct Material
    {
        uint32_t hallIndex = 0;
        uint32_t fileId = 0;
        size_t tiles = 0;
        float r = 0, g = 0, b = 0;
        DatTexture tex;
        float Green() const { return g - 0.5f * (r + b); }
        float Light() const { return (r + g + b) / 3.0f; }
        float Warm() const { return r - b; }
    };
    std::vector<Material> mats;
    for (const auto& [n, idx] : ranked)
    {
        if (mats.size() == 10)
            break;
        if (idx >= names.size())
            continue;
        const auto fileId = decode_filename(names[idx].filename.id0, names[idx].filename.id1);
        const auto mit = hashIndex.find(fileId);
        if (mit == hashIndex.end() || mit->second.empty())
            continue;
        Material m;
        m.tex = dat->parse_ffna_texture_file(mit->second.at(0));
        if (m.tex.width <= 0 || m.tex.height <= 0)
            continue;
        // One texture array, one size: a material that differs from the first is skipped.
        if (!mats.empty() && (m.tex.width != mats[0].tex.width || m.tex.height != mats[0].tex.height))
            continue;
        double c0 = 0, c1 = 0, c2 = 0;
        for (const RGBA& px : m.tex.rgba_data)
        {
            c0 += px.c[0];
            c1 += px.c[1];
            c2 += px.c[2];
        }
        const double np = m.tex.rgba_data.empty() ? 1.0 : static_cast<double>(m.tex.rgba_data.size()) * 255.0;
        m.r = static_cast<float>(c2 / np);   // byte 2 is RED (B8G8R8A8)
        m.g = static_cast<float>(c1 / np);
        m.b = static_cast<float>(c0 / np);   // byte 0 is BLUE
        m.hallIndex = idx;
        m.fileId = static_cast<uint32_t>(fileId);
        m.tiles = n;
        mats.push_back(std::move(m));
    }
    if (mats.empty())
    {
        RunLog::Line("trials ground: no usable terrain texture in hall 0x%X - the arena keeps its own ground",
                     kTrialsGroundHallDat);
        return false;
    }

    // Grass = the greenest. Rock = the darkest of the rest. Sand = the lightest warm one left.
    enum Role { kGrass, kRock, kSand };
    int pick[3] = {-1, -1, -1};
    auto best = [&](auto score) {
        int at = -1;
        float top = -1e9f;
        for (int i = 0; i < static_cast<int>(mats.size()); i++)
        {
            if (i == pick[0] || i == pick[1] || i == pick[2])
                continue;
            const float s = score(mats[i]);
            if (s > top)
                top = s, at = i;
        }
        return at;
    };
    pick[kGrass] = best([](const Material& m) { return m.Green(); });
    pick[kRock] = best([](const Material& m) { return -m.Light() - 2.0f * std::max(0.0f, m.Green()); });
    pick[kSand] = best([](const Material& m) { return m.Light() + m.Warm(); });

    static const char* kRoleName[3] = {"grass", "rock", "sand"};
    uint8_t slice[3] = {0, 0, 0};
    for (int role = 0; role < 3; role++)
    {
        if (pick[role] < 0)
        {
            slice[role] = 0;   // fewer than three materials: fall back on the base
            continue;
        }
        Material& m = mats[pick[role]];
        slice[role] = static_cast<uint8_t>(out.textures.size());
        RunLog::Line("trials ground: slice %u = %s, hall index %u (file 0x%X, %dx%d), mean rgb (%.2f,%.2f,%.2f), "
                     "%zu of %zu hall tiles",
                     slice[role], kRoleName[role], m.hallIndex, m.fileId, m.tex.width, m.tex.height, m.r, m.g, m.b,
                     m.tiles, hallMap.terrain_chunk.terrain_texture_indices_maybe.size());
        out.textures.push_back(std::move(m.tex));
        out.fileIds.push_back(m.fileId);
        out.hallIndices.push_back(m.hallIndex);
    }

    // The arena's height, as a 2D grid, read in file order: the same 32x32 block walk Terrain.cpp
    // reads tiles in. The file stores the height negated.
    constexpr uint32_t kBlock = 32;
    std::vector<float> h(static_cast<size_t>(xDims) * zDims, 0.0f);
    std::vector<size_t> fileAt(static_cast<size_t>(xDims) * zDims, SIZE_MAX);
    {
        size_t count = 0;
        for (uint32_t j = 0; j < zDims / kBlock; j++)
            for (uint32_t i = 0; i < xDims / kBlock; i++)
                for (uint32_t k = j * kBlock; k < (j + 1) * kBlock; k++)
                    for (uint32_t l = i * kBlock; l < (i + 1) * kBlock; l++, count++)
                    {
                        if (count >= heightMap.size())
                            continue;
                        h[static_cast<size_t>(k) * xDims + l] = -heightMap[count];
                        fileAt[static_cast<size_t>(k) * xDims + l] = count;
                    }
    }
    float hMin = FLT_MAX, hMax = -FLT_MAX;
    for (float v : h)
        hMin = std::min(hMin, v), hMax = std::max(hMax, v);
    const float spanX = (bounds.map_max_x - bounds.map_min_x) / std::max(1u, xDims);
    const float spanZ = (bounds.map_max_z - bounds.map_min_z) / std::max(1u, zDims);
    // Sand where the ground runs into the water: the lowest part of the playable height range.
    const float sandLine = hMin + 0.10f * (hMax - hMin);

    const uint32_t seed = 0x7A15E11Eu;
    size_t used[3] = {0, 0, 0};
    std::fill(tileIndices.begin(), tileIndices.end(), slice[kGrass]);
    for (uint32_t z = 0; z < zDims; z++)
        for (uint32_t x = 0; x < xDims; x++)
        {
            const size_t at = static_cast<size_t>(z) * xDims + x;
            const size_t f = fileAt[at];
            if (f == SIZE_MAX || f >= tileIndices.size())
                continue;
            const uint32_t x0 = x ? x - 1 : x, x1 = x + 1 < xDims ? x + 1 : x;
            const uint32_t z0 = z ? z - 1 : z, z1 = z + 1 < zDims ? z + 1 : z;
            const float dx = (h[static_cast<size_t>(z) * xDims + x1] - h[static_cast<size_t>(z) * xDims + x0]) /
                             (spanX * std::max(1u, x1 - x0));
            const float dz = (h[static_cast<size_t>(z1) * xDims + x] - h[static_cast<size_t>(z0) * xDims + x]) /
                             (spanZ * std::max(1u, z1 - z0));
            const float slope = std::sqrt(dx * dx + dz * dz);   // rise over run

            const int ix = static_cast<int>(x), iz = static_cast<int>(z);
            // Per-tile jitter breaks the stair steps a threshold leaves on a tile grid.
            const float jitter = TrialsGroundNoise(ix, iz, 2, seed ^ 0x27D4EB2Fu) - 0.5f;
            const float wear = 0.65f * TrialsGroundNoise(ix, iz, 18, seed) +
                               0.35f * TrialsGroundNoise(ix, iz, 6, seed ^ 0x9E3779B9u);

            Role role = kGrass;
            if (slope > 0.75f + 0.35f * jitter)   // about 37 degrees, give or take
                role = kRock;
            else if (h[at] < sandLine + 0.04f * (hMax - hMin) * jitter)
                role = kSand;
            else if (wear + 0.12f * jitter > 0.70f)   // worn earth patches in the grass
                role = kSand;
            tileIndices[f] = slice[role];
            used[role]++;
        }
    RunLog::Line("trials ground: painted %zu grass, %zu rock (slope), %zu sand (shore + wear) tiles; "
                 "height %.0f to %.0f, shore line %.0f",
                 used[kGrass], used[kRock], used[kSand], hMin, hMax, sandLine);
    return true;
}

void ReplayWindow::StepLoadInit()
{
    m_phaseStartTime = LoadClock::now();

    uint32_t datFileHash = m_replayCtx.datMapId;
    auto it = m_hashIndex->find(static_cast<int>(datFileHash));
    int mftIndex = it->second.at(0);

    m_mapFile = m_datManager->parse_ffna_map_file(mftIndex);

    if (m_mapFile.terrain_chunk.terrain_heightmap.empty() ||
        m_mapFile.terrain_chunk.terrain_heightmap.size() !=
        m_mapFile.terrain_chunk.terrain_x_dims * m_mapFile.terrain_chunk.terrain_y_dims)
    {
        m_errorMsg = std::format("Unable to load map for map_id {} (dat ID 0x{:X}). Terrain data missing.",
                                 m_replayCtx.mapId, datFileHash);
        m_loadingPhase = LoadingPhase::Error;
        return;
    }

    auto* map_renderer = m_mapRenderer.get();
    map_renderer->GetTextureManager()->Clear();
    map_renderer->ClearSceneForModeSwitch();
    map_renderer->SetShouldRenderShadowsForModels(true);

    // --- Environment setup (lighting, sky, fog, water) ---
    const auto& envChunk = m_mapFile.environment_info_chunk;
    const EnvSubChunk8* env8 = envChunk.env_sub_chunk8.empty() ? nullptr : &envChunk.env_sub_chunk8[0];

    // Whether this map's props take the 2X modulate. Per map, read out of the map-parameters
    // record - see FFNA_MapFile::modulate_2x. Only the public model program reads it.
    map_renderer->SetPropModulate2x(m_mapFile.modulate_2x);

    uint16_t envIdx[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    {
        const auto& mb = m_mapFile.map_info_chunk.map_bounds;
        EnvIndicesAt((mb.map_min_x + mb.map_max_x) * 0.5f,
                     (mb.map_min_z + mb.map_max_z) * 0.5f, envIdx);
    }

    PerSkyCB sky_cb = map_renderer->GetPerSkyCB();

    // Brightness/saturation
    {
        float brightness = 1.0f, saturation = 1.0f, bias_add = 0.0f;
        if (!envChunk.env_sub_chunk1.empty()) {
            size_t idx = (envIdx[1] < envChunk.env_sub_chunk1.size()) ? envIdx[1] : 0u;
            const auto& sub1 = envChunk.env_sub_chunk1[idx];
            brightness = std::clamp(sub1.sky_brightness_maybe / 128.0f, 0.0f, 2.0f);
            saturation = std::clamp(sub1.sky_saturaion_maybe / 128.0f, 0.0f, 2.0f);
        }
        if (env8) {
            bias_add = (static_cast<int>(env8->sky_brightness_bias) - 128) / 128.0f;
            bias_add = std::clamp(bias_add * 0.15f, -0.25f, 0.25f);
        }
        sky_cb.color_params = XMFLOAT4(brightness, saturation, bias_add, 0.0f);
    }

    // WHICH ENTRY OF EACH ENVIRONMENT LIST IS LIVE. Not `env_sub_chunk8` - that is the map's single
    // default record, not a list, and reading it as one is why this always used entry 0 of
    // everything. The slots below drive which TEXTURES are fetched, so they are resolved once,
    // here, winner-takes-all at the middle of the map, which is what the client does for them.
    // The fog and the lighting are not resolved here at all: they are BLENDED per frame by
    // ApplyMapEnvironment, called at the end of this function and again every frame.

    // Sky texture settings
    uint16_t sky_bg_idx = 0xFFFF;
    uint16_t sky_clouds0_idx = 0xFFFF, sky_clouds1_idx = 0xFFFF;
    uint16_t sky_sun_idx = 0xFFFF;
    uint16_t water_color_idx = 0xFFFF, water_distort_idx = 0xFFFF;

    const uint16_t selSkyTexIdx   = envIdx[5];
    const uint16_t selWaterIdx    = envIdx[6];
    const uint16_t selWindIdx     = envIdx[7];

    if (!envChunk.env_sub_chunk5.empty()) {
        size_t si = (selSkyTexIdx < envChunk.env_sub_chunk5.size()) ? selSkyTexIdx : 0u;
        const auto& sub5 = envChunk.env_sub_chunk5[si];
        sky_bg_idx      = sub5.sky_background_texture_index;
        sky_clouds0_idx = sub5.sky_clouds_texture_index0;
        sky_clouds1_idx = sub5.sky_clouds_texture_index1;
        sky_sun_idx     = sub5.sky_sun_texture_index;

        const float uv_scale = std::max(1.0f, std::round(sub5.unknown0 / 32.0f));
        const float kDenom = 16777216.0f;
        const float scroll_u = static_cast<float>(sub5.unknown1) / kDenom;
        const float scroll_v = static_cast<float>(sub5.unknown2) / kDenom;
        const float sun_scale = sub5.unknown3 / 255.0f;
        const float sun_disk_radius = (0.01f + sun_scale * 0.05f) * 3.0f;
        sky_cb.cloud0_params = XMFLOAT4(uv_scale, scroll_u, scroll_v, 1.0f);
        sky_cb.cloud1_params = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        sky_cb.sun_params.x = sun_disk_radius;
    }
    else if (!envChunk.env_sub_chunk5_other.empty()) {
        size_t si = (selSkyTexIdx < envChunk.env_sub_chunk5_other.size()) ? selSkyTexIdx : 0u;
        const auto& sub5 = envChunk.env_sub_chunk5_other[si];
        sky_bg_idx      = sub5.sky_background_texture_index;
        sky_clouds0_idx = sub5.sky_clouds_texture_index0;
        sky_clouds1_idx = sub5.sky_clouds_texture_index1;
        sky_sun_idx     = sub5.sky_sun_texture_index;

        uint8_t scale_byte = 0; int16_t s0 = 0, s1 = 0; uint8_t sun_byte = 0;
        std::memcpy(&scale_byte, &sub5.unknown[0], 1);
        std::memcpy(&s0, &sub5.unknown[1], 2);
        std::memcpy(&s1, &sub5.unknown[3], 2);
        std::memcpy(&sun_byte, &sub5.unknown[5], 1);
        const float uv_scale = std::max(1.0f, std::round(scale_byte / 32.0f));
        const float kDenom = 16777216.0f;
        sky_cb.cloud0_params = XMFLOAT4(uv_scale, s0 / kDenom, s1 / kDenom, 1.0f);
        sky_cb.cloud1_params = XMFLOAT4(0.0f, 0.0f, 0.0f, 0.0f);
        sky_cb.sun_params.x  = (0.01f + sun_byte / 255.0f * 0.05f) * 3.0f;
    }
    map_renderer->SetPerSkyCB(sky_cb);

    // Water settings
    if (!envChunk.env_sub_chunk6.empty()) {
        size_t wi = (selWaterIdx < envChunk.env_sub_chunk6.size()) ? selWaterIdx : 0u;
        water_color_idx   = envChunk.env_sub_chunk6[wi].water_color_texture_index;
        water_distort_idx = envChunk.env_sub_chunk6[wi].water_distortion_texture_index;
    }

    // Helper to load a texture from the dat by env filename index
    const auto& envFilenames = m_mapFile.environment_info_filenames_chunk;
    auto loadEnvTexture = [&](uint16_t filenameIndex) -> ID3D11ShaderResourceView*
    {
        if (filenameIndex >= envFilenames.filenames.size()) return nullptr;
        const auto& fn = envFilenames.filenames[filenameIndex];
        auto decoded = decode_filename(fn.filename.id0, fn.filename.id1);
        auto mit = m_hashIndex->find(decoded);
        if (mit == m_hashIndex->end()) return nullptr;
        int ti = mit->second.at(0);
        m_datManager->EnsureTypeClassified(ti);
        auto type = m_datManager->get_MFT()[ti].type;
        int texId = -1;
        if (type == DDS) {
            auto ddsData = m_datManager->parse_dds_file(ti);
            DatTexture dt;
            auto hr = map_renderer->GetTextureManager()->CreateTextureFromDDSInMemory(
                ddsData.data(), ddsData.size(), &texId, &dt.width, &dt.height, dt.rgba_data, decoded);
            if (SUCCEEDED(hr) && texId >= 0)
                return map_renderer->GetTextureManager()->GetTexture(texId);
        }
        else {
            DatTexture dt = m_datManager->parse_ffna_texture_file(ti);
            if (dt.width > 0 && dt.height > 0) {
                auto hr = map_renderer->GetTextureManager()->CreateTextureFromRGBA(
                    dt.width, dt.height, dt.rgba_data.data(), &texId, decoded);
                if (SUCCEEDED(hr) && texId >= 0)
                    return map_renderer->GetTextureManager()->GetTexture(texId);
            }
        }
        return nullptr;
    };

    // --- Sky mesh ---
    std::vector<uint16_t> skyIndices{ sky_bg_idx, sky_clouds0_idx, sky_clouds1_idx, sky_sun_idx };
    std::vector<ID3D11ShaderResourceView*> skyTextures(skyIndices.size(), nullptr);
    for (size_t i = 0; i < skyIndices.size(); i++)
        skyTextures[i] = loadEnvTexture(skyIndices[i]);

    if (!skyTextures.empty()) {
        int skyMeshId = map_renderer->GetMeshManager()->AddGwSkyCylinder(67723.75f / 2.0f, 33941.0f);
        map_renderer->SetSkyMeshId(skyMeshId);
        map_renderer->GetMeshManager()->SetMeshShouldCull(skyMeshId, false);
        map_renderer->SetMeshShouldRender(skyMeshId, false);

        const auto& mapBounds = m_mapFile.map_info_chunk.map_bounds;
        float cx = (mapBounds.map_min_x + mapBounds.map_max_x) / 2.0f;
        float cz = (mapBounds.map_min_z + mapBounds.map_max_z) / 2.0f;

        XMFLOAT4X4 skyWorld;
        XMStoreFloat4x4(&skyWorld, XMMatrixTranslation(cx, map_renderer->GetSkyHeight(), cz));
        PerObjectCB skyObj;
        skyObj.world = skyWorld;
        for (int i = 0; i < (int)skyTextures.size(); i++) {
            skyObj.texture_indices[i / 4][i % 4] = 0;
            skyObj.texture_types[i / 4][i % 4] = skyTextures[i] == nullptr ? 0xFF : 0;
        }
        skyObj.num_uv_texture_pairs = (uint32_t)skyTextures.size();
        map_renderer->GetMeshManager()->UpdateMeshPerObjectData(skyMeshId, skyObj);
        map_renderer->GetMeshManager()->SetTexturesForMesh(skyMeshId, skyTextures, 3);
    }

    // --- Water mesh ---
    std::vector<uint16_t> waterTexIndices{ water_color_idx, water_distort_idx };
    std::vector<ID3D11ShaderResourceView*> waterTextures(waterTexIndices.size(), nullptr);
    for (size_t i = 0; i < waterTexIndices.size(); i++)
        waterTextures[i] = loadEnvTexture(waterTexIndices[i]);

    // Every water entry's textures, for ApplyMapWater's per-frame switch. Loaded once per file.
    m_liveWaterEntry = -1;
    m_waterEntryTextures.clear();
    {
        std::unordered_map<uint16_t, ID3D11ShaderResourceView*> loaded;
        loaded[water_color_idx] = waterTextures[0];
        loaded[water_distort_idx] = waterTextures[1];
        const auto texture = [&](uint16_t file_index) {
            auto it = loaded.find(file_index);
            if (it == loaded.end())
                it = loaded.emplace(file_index, loadEnvTexture(file_index)).first;
            return it->second;
        };
        for (const auto& w : envChunk.env_sub_chunk6)
            m_waterEntryTextures.push_back(
                {texture(w.water_color_texture_index), texture(w.water_distortion_texture_index)});
    }

    if (!waterTextures.empty()) {
        int waterMeshId = map_renderer->GetMeshManager()->AddGwSkyCircle(70000, PixelShaderType::Water);
        map_renderer->SetWaterMeshId(waterMeshId);
        map_renderer->GetMeshManager()->SetMeshShouldCull(waterMeshId, false);
        map_renderer->SetMeshShouldRender(waterMeshId, false);

        const auto& mapBounds = m_mapFile.map_info_chunk.map_bounds;
        float cx = (mapBounds.map_min_x + mapBounds.map_max_x) / 2.0f;
        float cz = (mapBounds.map_min_z + mapBounds.map_max_z) / 2.0f;

        XMFLOAT4X4 waterWorld;
        XMStoreFloat4x4(&waterWorld, XMMatrixTranslation(cx, 0, cz));
        PerObjectCB waterObj;
        waterObj.world = waterWorld;
        for (int i = 0; i < (int)waterTextures.size(); i++) {
            waterObj.texture_indices[i / 4][i % 4] = 0;
            waterObj.texture_types[i / 4][i % 4] = waterTextures[i] == nullptr ? 0xFF : 0;
        }
        waterObj.num_uv_texture_pairs = (uint32_t)waterTextures.size();
        map_renderer->GetMeshManager()->UpdateMeshPerObjectData(waterMeshId, waterObj);
        map_renderer->GetMeshManager()->SetTexturesForMesh(waterMeshId, waterTextures, 0);
        map_renderer->GetMeshManager()->SetTexturesForMesh(
            waterMeshId, { map_renderer->GetWaterFresnelLUTSRV() }, 3);
    }

    // --- Terrain textures ---
    auto& terrainTexNames = m_mapFile.terrain_texture_filenames.array;
    std::vector<DatTexture> terrainDatTextures;
    // The .dat id behind each SLICE, in upload order. The slice index is what the pixel shader's
    // `layerIndex` carries, so this is the only place the two can be tied together - and an entry
    // that is skipped or fails to decode shifts every slice after it, which is invisible from the
    // shader side. Kept so the ground line in the log can name the file it is drawing.
    std::vector<uint32_t> terrainSliceFileIds;
    // A copy, so a live window can repaint it without touching the parsed map.
    std::vector<uint8_t> terrainTileIndices = m_mapFile.terrain_chunk.terrain_texture_indices_maybe;
    bool trialsGround = false;
    if (m_liveMode)
    {
        TrialsGround tg;
        trialsGround = BuildTrialsGround(m_datManager, *m_hashIndex, m_mapFile.terrain_chunk.terrain_x_dims,
                                         m_mapFile.terrain_chunk.terrain_y_dims,
                                         m_mapFile.terrain_chunk.terrain_heightmap,
                                         m_mapFile.map_info_chunk.map_bounds, terrainTileIndices, tg);
        if (trialsGround)
        {
            terrainDatTextures = std::move(tg.textures);
            terrainSliceFileIds = std::move(tg.fileIds);
        }
    }
    for (size_t i = 0; !trialsGround && i < terrainTexNames.size(); i++)
    {
        auto decoded = decode_filename(terrainTexNames[i].filename.id0, terrainTexNames[i].filename.id1);
        if (decoded == 0x25e09 || decoded == 0x00028615 || decoded == 0x46db6)
            continue;

        auto mit = m_hashIndex->find(decoded);
        if (mit != m_hashIndex->end()) {
            DatTexture dt = m_datManager->parse_ffna_texture_file(mit->second.at(0));
            if (dt.width > 0 && dt.height > 0) {
                terrainDatTextures.push_back(dt);
                terrainSliceFileIds.push_back(static_cast<uint32_t>(decoded));
            }
        }
    }

    if (terrainDatTextures.empty())
    {
        m_errorMsg = std::format("Unable to load map for map_id {} (dat ID 0x{:X}). No terrain textures.",
                                 m_replayCtx.mapId, datFileHash);
        m_loadingPhase = LoadingPhase::Error;
        return;
    }

    std::vector<void*> rawPtrs;
    for (auto& dt : terrainDatTextures)
        rawPtrs.push_back(dt.rgba_data.data());

    const auto terrainTexId = map_renderer->GetTextureManager()->AddTextureArray(
        rawPtrs, terrainDatTextures[0].width, terrainDatTextures[0].height,
        DXGI_FORMAT_B8G8R8A8_UNORM, static_cast<int>(datFileHash), true);

    // THE ALBEDO, MEASURED AT THE SOURCE. Same bytes, same order, same moment as the upload above,
    // so nothing can drift between what the GPU samples and what the log reports. The array is
    // uploaded as B8G8R8A8, so byte 0 is BLUE and byte 2 is RED; they are swapped into R, G, B here
    // once, rather than at every read. See the note on TerrainSliceAlbedo in the header for why
    // this exists at all - the decoder's field names invite exactly the mistake it guards against.
    m_terrainSliceAlbedo.clear();
    m_terrainSliceAlbedo.reserve(terrainDatTextures.size());
    for (size_t s = 0; s < terrainDatTextures.size(); s++)
    {
        const DatTexture& dt = terrainDatTextures[s];
        double c0 = 0.0, c1 = 0.0, c2 = 0.0, ca = 0.0;
        for (const RGBA& px : dt.rgba_data)
        {
            c0 += px.c[0];
            c1 += px.c[1];
            c2 += px.c[2];
            ca += px.c[3];
        }
        const double n = dt.rgba_data.empty() ? 1.0 : static_cast<double>(dt.rgba_data.size());
        TerrainSliceAlbedo a;
        a.file_id = s < terrainSliceFileIds.size() ? terrainSliceFileIds[s] : 0u;
        a.width = dt.width;
        a.height = dt.height;
        a.mean_rgb[0] = static_cast<float>(c2 / n / 255.0);   // byte 2 is RED
        a.mean_rgb[1] = static_cast<float>(c1 / n / 255.0);
        a.mean_rgb[2] = static_cast<float>(c0 / n / 255.0);   // byte 0 is BLUE
        a.mean_alpha = static_cast<float>(ca / n / 255.0);
        m_terrainSliceAlbedo.push_back(a);
    }
    if (trialsGround)
        RunLog::Line("map: terrain texture array - Trials ground from hall 0x%X, %zu slices uploaded "
                     "(the arena's %zu names are not used)",
                     kTrialsGroundHallDat, m_terrainSliceAlbedo.size(), terrainTexNames.size());
    else
    RunLog::Line("map: terrain texture array - %zu names in the map, %zu slices uploaded%s",
                 terrainTexNames.size(), m_terrainSliceAlbedo.size(),
                 terrainTexNames.size() == m_terrainSliceAlbedo.size()
                     ? " (one to one, so slice index == the map's own index)"
                     : " - THE LISTS DIFFER, so every tile index past the first gap names the "
                       "wrong slice");

    // --- Terrain mesh ---
    auto terrain = std::make_unique<Terrain>(
        m_mapFile.terrain_chunk.terrain_x_dims,
        m_mapFile.terrain_chunk.terrain_y_dims,
        m_mapFile.terrain_chunk.terrain_heightmap,
        terrainTileIndices,
        m_mapFile.terrain_chunk.terrain_shadow_map,
        m_mapFile.map_info_chunk.map_bounds);
    map_renderer->SetTerrain(terrain.get(), terrainTexId);

    // Water properties
    if (!envChunk.env_sub_chunk6.empty()) {
        size_t wi = (selWaterIdx < envChunk.env_sub_chunk6.size()) ? selWaterIdx : 0u;
        const EnvSubChunk7* wind = nullptr;
        if (!envChunk.env_sub_chunk7.empty()) {
            size_t wii = (selWindIdx < envChunk.env_sub_chunk7.size()) ? selWindIdx : 0u;
            wind = &envChunk.env_sub_chunk7[wii];
        }
        map_renderer->UpdateWaterProperties(envChunk.env_sub_chunk6[wi], wind);
        m_liveWaterEntry = static_cast<int>(wi);
        m_waterWindEntry = selWindIdx;
    }

    // Cloud mesh
    if (!envFilenames.filenames.empty()) {
        auto* cloudTex = loadEnvTexture(0);
        if (cloudTex) {
            int cloudId = map_renderer->GetMeshManager()->AddGwSkyCircle(100000.0f);
            map_renderer->SetCloudsMeshId(cloudId);
            map_renderer->GetMeshManager()->SetMeshShouldCull(cloudId, true);
            map_renderer->SetMeshShouldRender(cloudId, false);

            float cx = (terrain->m_bounds.map_min_x + terrain->m_bounds.map_max_x) / 2.0f;
            float cz = (terrain->m_bounds.map_min_z + terrain->m_bounds.map_max_z) / 2.0f;

            XMFLOAT4X4 cWorld;
            XMStoreFloat4x4(&cWorld, XMMatrixTranslation(cx, terrain->m_bounds.map_max_y + 2400, cz));
            PerObjectCB cObj;
            cObj.world = cWorld;
            cObj.texture_indices[0][0] = 0;
            cObj.texture_types[0][0] = 0;
            cObj.num_uv_texture_pairs = 1;
            map_renderer->GetMeshManager()->UpdateMeshPerObjectData(cloudId, cObj);
            map_renderer->GetMeshManager()->SetTexturesForMesh(cloudId, { cloudTex }, 3);
        }
    }

    // The haze and the light, for the first frame. ApplyMapEnvironment does both together because
    // both are blended from the same regions; from here on it runs once per frame against the
    // camera, so crossing a region boundary crossfades rather than snaps.
    {
        const auto& mb = m_mapFile.map_info_chunk.map_bounds;
        ApplyMapEnvironment((mb.map_min_x + mb.map_max_x) * 0.5f,
                            (mb.map_min_z + mb.map_max_z) * 0.5f);
    }
    map_renderer->SetSkyHeight(0);

    m_terrain = std::move(terrain);
    BuildShoreWaves();

    // Prepare for prop loading phases
    m_totalPropFilenames = static_cast<int>(m_mapFile.prop_filenames_chunk.array.size()
        + m_mapFile.more_filnames_chunk.array.size());
    m_totalPropInstances = static_cast<int>(m_mapFile.props_info_chunk.prop_array.props_info.size());
    m_propModelLoadIndex = 0;
    m_propPlaceIndex = 0;
    m_weepingLeverCandidates.clear();
    m_weepingLeverResolved = false;
    m_weepingLeverHasDoor = false;
    m_weepingFadeProps.clear();
    ResetPropOcclusion();
    m_weepingLeverModelLoaded = false;
    m_frozenGateCandidates.clear();
    m_frozenGatesResolved = false;
    m_frozenGateIcons.clear();
    m_meditationGateIcons.clear();
    m_frozenLeverModelLoaded = false;
    m_frozenLeverCandidates.clear();
    m_druidBridgeCandidates.clear();
    m_druidBridgesResolved = false;
    m_druidBridgeIcons.clear();
    m_druidBridgeGadgets.clear();
    m_catapultProps.clear();
    m_catapultPropsResolved = false;
    m_mapPropEffects.clear();
    m_propModelFiles.clear();
    m_propModelFiles.reserve(m_totalPropFilenames);
    m_propModelFileHashes.clear();
    m_propModelFileHashes.reserve(m_totalPropFilenames);
    m_meshIdToPropIndex.clear();

    AssetBlacklist::Get().LoadForMap(m_replayCtx.mapId);

    m_loadTiming.initSec = std::chrono::duration<double>(LoadClock::now() - m_phaseStartTime).count();
    OutputDebugStringA(std::format("[ReplayLoad] Init: {:.3f}s\n", m_loadTiming.initSec).c_str());

    m_loadProgress = 0.05f;
    m_loadingPhase = LoadingPhase::PropModels;
    m_phaseStartTime = LoadClock::now();
}

// ---------------------------------------------------------------------------
// Loading phase: parse prop model files from DAT (batched)
// ---------------------------------------------------------------------------

void ReplayWindow::StepLoadPropModels()
{
    const auto& propFN = m_mapFile.prop_filenames_chunk.array;
    const auto& moreFN = m_mapFile.more_filnames_chunk.array;
    int total = m_totalPropFilenames;

    auto frameStart = LoadClock::now();
    int processed = 0;

    while (m_propModelLoadIndex < total)
    {
        int i = m_propModelLoadIndex;
        const auto& fn = (i < (int)propFN.size())
            ? propFN[i]
            : moreFN[i - (int)propFN.size()];

        auto decoded = decode_filename(fn.filename.id0, fn.filename.id1);
        auto mit = m_hashIndex->find(decoded);
        if (mit != m_hashIndex->end()) {
            m_datManager->EnsureTypeClassified(mit->second.at(0));
            auto type = m_datManager->get_MFT()[mit->second.at(0)].type;
            if (type == FFNA_Type2) {
                m_propModelFiles.emplace_back(m_datManager->parse_ffna_model_file(mit->second.at(0)));
                m_propModelFileHashes.push_back(static_cast<uint32_t>(decoded));
            }
        }

        m_propModelLoadIndex++;
        processed++;

        if (processed >= kPropModelBatchSize) {
            auto elapsed = std::chrono::duration<float, std::milli>(LoadClock::now() - frameStart).count();
            if (elapsed > kLoadFrameBudgetMs)
                break;
        }
    }

    if (total > 0)
        m_loadProgress = 0.05f + 0.25f * (static_cast<float>(m_propModelLoadIndex) / total);

    if (m_propModelLoadIndex >= total)
    {
        m_loadTiming.propModelSec += std::chrono::duration<double>(LoadClock::now() - m_phaseStartTime).count();
        OutputDebugStringA(std::format("[ReplayLoad] PropModels: {:.3f}s\n", m_loadTiming.propModelSec).c_str());

        m_loadProgress = 0.30f;
        m_loadingPhase = LoadingPhase::PlaceProps;
        m_phaseStartTime = LoadClock::now();
    }
}

// Takes submeshes back out of an animated prop and hands them to the static mesh
// renderer, leaving them visible in the map's own pose while the rest of the prop
// animates. Erases from the back so pending indices stay valid; staticMeshIds keeps
// its original indexing because that is what the mesh ids are addressed by.
static void KeepSubmeshesStatic(MapAnimatedProp& prop, MeshManager* meshManager,
                                std::vector<int> submeshes)
{
    if (!meshManager) return;

    std::vector<int>& ordered = submeshes;
    std::sort(ordered.begin(), ordered.end(), std::greater<int>());

    for (int idx : ordered)
    {
        if (idx < 0 || idx >= static_cast<int>(prop.meshes.size())) continue;
        prop.meshes.erase(prop.meshes.begin() + idx);
        if (idx < static_cast<int>(prop.perObjectCBs.size()))
            prop.perObjectCBs.erase(prop.perObjectCBs.begin() + idx);
        if (idx < static_cast<int>(prop.staticMeshIds.size()))
            meshManager->SetMeshShouldRender(prop.staticMeshIds[idx], true);
    }
}

// ---------------------------------------------------------------------------
// Loading phase: place prop instances (batched)
// ---------------------------------------------------------------------------

void ReplayWindow::StepPlaceProps()
{
    auto* map_renderer = m_mapRenderer.get();
    const auto& propsInfo = m_mapFile.props_info_chunk.prop_array.props_info;
    int total = m_totalPropInstances;

    auto frameStart = LoadClock::now();
    int processed = 0;

    while (m_propPlaceIndex < total)
    {
        int i = m_propPlaceIndex++;
        processed++;
        PropInfo prop_info = propsInfo[i];

        do {
            if (prop_info.filename_index >= m_propModelFiles.size()) break;
            auto* modelFilePtr = std::get_if<FFNA_ModelFile>(&m_propModelFiles[prop_info.filename_index]);
            if (!modelFilePtr || !modelFilePtr->parsed_correctly) break;

            const auto& geom = modelFilePtr->geometry_chunk;
            std::vector<Mesh> propMeshes;
            std::vector<PropGeneratedStages> propGeneratedStages; // per mesh - see PropGeneratedReflection.h
            for (size_t j = 0; j < geom.models.size(); j++)
            {
                AMAT_file amat;
                // The submodel's own material row, and the AMAT that row names, from the one call
                // that cannot let the two disagree. See FFNA_ModelFile::ModernMaterialForSubmodel.
                int matRow = FFNA_ModelFile::kModernMaterialRowOrdinal;
                int amatHash = 0;
                if (modelFilePtr->ModernMaterialForSubmodel((int)j, matRow, amatHash)) {
                    auto aIt = m_hashIndex->find(amatHash);
                    if (aIt != m_hashIndex->end())
                        amat = m_datManager->parse_amat_file(aIt->second.at(0));
                }
                Mesh mesh = modelFilePtr->GetMesh((int)j, amat, matRow);
                if (mesh.indices.size() % 3 == 0) {
                    propGeneratedStages.push_back(ApplyPropGeneratedReflectionStages(*modelFilePtr, (int)j, mesh));
                    propMeshes.push_back(mesh);
                }
            }
            if (propMeshes.empty()) break;

            // Load textures for this model
            std::vector<int> textureIds;
            if (modelFilePtr->textures_parsed_correctly) {
                for (size_t t = 0; t < modelFilePtr->texture_filenames_chunk.texture_filenames.size(); t++) {
                    auto tf = modelFilePtr->texture_filenames_chunk.texture_filenames[t];
                    auto decoded = decode_filename(tf.id0, tf.id1);
                    int texId = map_renderer->GetTextureManager()->GetTextureIdByHash(decoded);
                    if (texId >= 0) { textureIds.push_back(texId); continue; }
                    auto mit = m_hashIndex->find(decoded);
                    if (mit != m_hashIndex->end()) {
                        DatTexture dt = m_datManager->parse_ffna_texture_file(mit->second.at(0));
                        if (dt.width > 0 && dt.height > 0) {
                            map_renderer->GetTextureManager()->CreateTextureFromRGBA(
                                dt.width, dt.height, dt.rgba_data.data(), &texId, decoded);
                        }
                        textureIds.push_back(texId);
                    }
                }
            }

            // Remap per-mesh texture indices
            std::vector<std::vector<int>> perMeshTexIds(propMeshes.size());
            for (size_t k = 0; k < propMeshes.size(); k++) {
                std::vector<uint8_t> remappedIndices;
                for (size_t ti = 0; ti < propMeshes[k].tex_indices.size(); ti++) {
                    int idx = std::min((int)propMeshes[k].tex_indices[ti], (int)textureIds.size() - 1);
                    if (idx >= 0 && idx < (int)textureIds.size()) {
                        perMeshTexIds[k].push_back(textureIds[idx]);
                        remappedIndices.push_back((uint8_t)ti);
                    }
                }
                propMeshes[k].tex_indices = remappedIndices;
            }

            // Build per-object constant buffers with correct transform
            std::vector<PerObjectCB> perObjectCBs(propMeshes.size());
            for (size_t j = 0; j < propMeshes.size(); j++) {
                XMFLOAT3 translation(prop_info.x, prop_info.y, prop_info.z);
                XMFLOAT3 vec1{ prop_info.f4, -prop_info.f6, prop_info.f5 };
                XMFLOAT3 vec2{ prop_info.sin_angle, -prop_info.f9, prop_info.cos_angle };

                XMVECTOR v2 = XMLoadFloat3(&vec1);
                XMVECTOR v3 = XMLoadFloat3(&vec2);
                XMVECTOR v1 = XMVector3Cross(v3, v2);
                v1 = XMVector3Normalize(v1);
                v2 = XMVector3Normalize(v2);
                v3 = XMVector3Normalize(v3);

                auto rotation_matrix = XMMATRIX(
                    -XMVectorGetX(v1), -XMVectorGetY(v1),  XMVectorGetZ(v1), 0.0f,
                     XMVectorGetX(v2),  XMVectorGetY(v2),  XMVectorGetZ(v2), 0.0f,
                    -XMVectorGetX(v3), -XMVectorGetY(v3),  XMVectorGetZ(v3), 0.0f,
                    0.0f, 0.0f, 0.0f, 1.0f);

                float scale = prop_info.scaling_factor;
                XMMATRIX scaling_matrix = XMMatrixScaling(scale, scale, scale);
                XMMATRIX translation_matrix = XMMatrixTranslationFromVector(XMLoadFloat3(&translation));
                XMMATRIX transform = scaling_matrix * XMMatrixTranspose(rotation_matrix) * translation_matrix;
                XMStoreFloat4x4(&perObjectCBs[j].world, transform);

                auto& mesh = propMeshes[j];
                if (mesh.uv_coord_indices.size() == mesh.tex_indices.size() &&
                    mesh.uv_coord_indices.size() < MAX_NUM_TEX_INDICES &&
                    modelFilePtr->textures_parsed_correctly) {
                    perObjectCBs[j].num_uv_texture_pairs = (uint32_t)mesh.uv_coord_indices.size();
                    for (size_t k = 0; k < mesh.uv_coord_indices.size(); k++) {
                        perObjectCBs[j].uv_indices[k / 4][k % 4] = (uint32_t)mesh.uv_coord_indices[k];
                        perObjectCBs[j].texture_indices[k / 4][k % 4] = (uint32_t)mesh.tex_indices[k];
                        perObjectCBs[j].blend_flags[k / 4][k % 4] = (uint32_t)mesh.blend_flags[k];
                        perObjectCBs[j].texture_types[k / 4][k % 4] = (uint32_t)mesh.texture_types[k] |
                            (((propGeneratedStages[j].generated >> k) & 1u) ? kTextureTypeGeneratedReflection : 0u) |
                            (((propGeneratedStages[j].program_one >> k) & 1u) ? kTextureTypeProgramOneHighlight : 0u);
                    }
                }
            }

            auto pst = geom.unknown_tex_stuff1.empty() ? PixelShaderType::OldModel : PixelShaderType::NewModel;
            auto meshIds = map_renderer->AddProp(propMeshes, perObjectCBs, (uint32_t)i, pst);

            if (modelFilePtr->textures_parsed_correctly) {
                for (size_t l = 0; l < meshIds.size() && l < perMeshTexIds.size(); l++) {
                    map_renderer->GetMeshManager()->SetTexturesForMesh(
                        meshIds[l], map_renderer->GetTextureManager()->GetTextures(perMeshTexIds[l]), 3);
                }
            }

            if (prop_info.filename_index < m_propModelFileHashes.size())
            {
                uint32_t fileHash = m_propModelFileHashes[prop_info.filename_index];
                uint32_t segHash = 0;
                size_t   segFallback = SIZE_MAX;

                // A prop the effect player draws: the static meshes it takes stay hidden, the effect stands in their place.
                uint32_t effectSubmeshes = 0;
                if (!perObjectCBs.empty() && AgentEffectsTakesMapProp(fileHash, effectSubmeshes))
                {
                    for (size_t s = 0; s < meshIds.size() && s < 32; s++)
                        if ((effectSubmeshes >> s) & 1u)
                            map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[s], false);
                    m_mapPropEffects.push_back({fileHash, perObjectCBs[0].world});
                }

                // DIAGNOSTIC: dump every prop hash on Druid's Isle so we can locate the
                // vine-bridge model (it did not match 0x29FD in the static prop loop),
                // on Warrior's Isle for the catapults, and on Imperial Isle for the doors.
                if (m_replayCtx.datMapId == 0x1F27A || m_replayCtx.datMapId == 0x1F1FC ||
                    m_replayCtx.datMapId == 0x28736)
                {
                    std::ofstream dbg("door_debug.log", std::ios::app);
                    dbg << "[MapProp] prop " << i << " fileHash=0x" << std::hex << fileHash
                        << std::dec << " submeshes=" << propMeshes.size() << "\n";
                }

                if (m_replayCtx.datMapId == 0x334A2 && fileHash == 0x2E13A)
                {
                    segHash = 0x0000000;
                    segFallback = 1;
                }
                else if (m_replayCtx.datMapId == 0x26625 && fileHash == 0x285EA)
                {
                    segHash = 0x35E6AE29;
                    segFallback = 1;
                }
                else if (m_replayCtx.datMapId == 0x1F27A && fileHash == 0x1504E)
                {
                    // Druid's Isle: ambient prop with a single looping segment
                    // (hash 0x0). Loops for the whole replay; all bones animate.
                    segHash = 0x00000000;
                    segFallback = 0;
                }
                else if (m_replayCtx.datMapId == 0x28736 &&
                         (fileHash == 0x25A21 || fileHash == 0x25AA4 || fileHash == 0x25CB7 || fileHash == 0x28664))
                {
                    // Imperial Isle: the trees (0x25A21 / 0x25AA4 / 0x25CB7, a 10 s clip) and the
                    // planters (0x28664, 16.7 s) sway in the wind, looped for the whole replay.
                    segHash = 0x00000000;
                    segFallback = 0;
                }

                if (segFallback != SIZE_MAX)
                {
                    // Imperial Isle's trees and planters sway on the client's own rig: its bone
                    // hierarchy (the parser chains the trunk's root under a branch) and group 0 for
                    // the planters' bricks, which carry no group field (bone 6, the still one).
                    const bool imperialSway = m_replayCtx.datMapId == 0x28736 &&
                        (fileHash == 0x25A21 || fileHash == 0x25AA4 || fileHash == 0x25CB7 || fileHash == 0x28664);
                    std::vector<int32_t> parents;
                    const bool clientParents = imperialSway && AgentEffectsClientBoneParents(fileHash, parents);
                    SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                      propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, segHash, segFallback, 0, {}, 0, 0,
                                      clientParents ? &parents : nullptr, imperialSway);
                }
                else if (const MapAmbientProp* ambient = FindMapAmbientProp(fileHash))
                {
                    // Every hall's ambient loops (MapAmbientProps.h). The submeshes the effect player
                    // took above stay off the animated copy too.
                    const size_t before = m_mapRenderer->GetAnimatedProps().size();
                    std::vector<int32_t> parents;
                    const bool clientParents = AgentEffectsClientBoneParents(fileHash, parents);
                    SetupAnimatedProp(i, *modelFilePtr, fileHash, propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, 0, 0, 0, {}, ambient->startUnits, ambient->endUnits,
                                      clientParents ? &parents : nullptr);
                    auto& animProps = m_mapRenderer->GetAnimatedProps();
                    if (animProps.size() > before && effectSubmeshes != 0)
                    {
                        auto& last = animProps.back();
                        last.submeshVisibility.assign(propMeshes.size(), true);
                        for (size_t s = 0; s < propMeshes.size() && s < 32; s++)
                            if ((effectSubmeshes >> s) & 1u)
                                last.submeshVisibility[s] = false;
                    }
                }

                // Druid's Isle base gates (0x2CA7 south, 0x2CA1 north): vine walls that stand
                // closed and wither open on the recorded door event (door type 30).
                if (m_replayCtx.datMapId == 0x1F27A && (fileHash == 0x2CA7 || fileHash == 0x2CA1))
                    SetupDruidGate(i, *modelFilePtr, fileHash, propMeshes, perObjectCBs, meshIds,
                                   perMeshTexIds, pst);

                // Warrior's Isle base gates (0x1F1EE). Submeshes 3 and 4 are the
                // surrounding frame and stay put; the rest swings. They only ever
                // open, so the closed pose is frame 0 of the open segment and there
                // is no close segment to fall back to.
                if (m_replayCtx.datMapId == 0x1F1FC && fileHash == 0x1F1EE)
                {
                    size_t before = m_mapRenderer->GetAnimatedProps().size();

                    SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                      propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, 0x303419C9, 2);

                    auto& animProps = m_mapRenderer->GetAnimatedProps();
                    if (animProps.size() > before)
                    {
                        auto& last = animProps.back();
                        last.doorType          = 28;
                        last.closedAtOpenStart = true;
                        last.openSegmentIndex  = SIZE_MAX;

                        if (last.clip)
                        {
                            const auto& segs = last.clip->animationSegments;
                            for (size_t s = 0; s < segs.size(); s++)
                                if (segs[s].hash == 0x303419C9) last.openSegmentIndex = s;
                            if (last.openSegmentIndex == SIZE_MAX) last.openSegmentIndex = 2;
                        }
                        last.closeSegmentIndex = last.openSegmentIndex;

                        KeepSubmeshesStatic(last, m_mapRenderer->GetMeshManager(), { 3, 4 });

                        last.controller->SetSegment(last.openSegmentIndex);
                        last.controller->SetLooping(false);
                        last.controller->SetTime(
                            static_cast<float>(last.clip->animationSegments[last.openSegmentIndex].startTime));
                        last.controller->Pause();

                        m_doorAnimPropCount++;

                        std::ofstream dbg("door_debug.log", std::ios::app);
                        dbg << "[WarriorGate] prop " << i << " hash=0x" << std::hex << fileHash
                            << std::dec << " openSeg=" << last.openSegmentIndex
                            << " submeshes=" << propMeshes.size() << "\n";
                    }
                }

                // Warrior's Isle inner gates (0x12FF7). Same one-way open as the
                // base gates, but here only the first two submeshes are the moving
                // leaves; everything past them is surrounding frame.
                if (m_replayCtx.datMapId == 0x1F1FC && fileHash == 0x12FF7)
                {
                    size_t before = m_mapRenderer->GetAnimatedProps().size();

                    SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                      propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, 0x303419C9, 2);

                    auto& animProps = m_mapRenderer->GetAnimatedProps();
                    if (animProps.size() > before)
                    {
                        auto& last = animProps.back();
                        last.doorType          = 28;
                        last.closedAtOpenStart = true;
                        last.openSegmentIndex  = SIZE_MAX;

                        if (last.clip)
                        {
                            const auto& segs = last.clip->animationSegments;
                            for (size_t s = 0; s < segs.size(); s++)
                                if (segs[s].hash == 0x303419C9) last.openSegmentIndex = s;
                            if (last.openSegmentIndex == SIZE_MAX) last.openSegmentIndex = 2;
                        }
                        last.closeSegmentIndex = last.openSegmentIndex;

                        std::vector<int> frame;
                        for (int s = 2; s < static_cast<int>(last.meshes.size()); s++)
                            frame.push_back(s);
                        KeepSubmeshesStatic(last, m_mapRenderer->GetMeshManager(), frame);

                        last.controller->SetSegment(last.openSegmentIndex);
                        last.controller->SetLooping(false);
                        last.controller->SetTime(
                            static_cast<float>(last.clip->animationSegments[last.openSegmentIndex].startTime));
                        last.controller->Pause();

                        m_doorAnimPropCount++;

                        std::ofstream dbg("door_debug.log", std::ios::app);
                        dbg << "[WarriorGate] prop " << i << " hash=0x" << std::hex << fileHash
                            << std::dec << " openSeg=" << last.openSegmentIndex
                            << " submeshes=" << propMeshes.size() << "\n";
                    }
                }

                // Warrior's Isle catapults. Unlike a door there is no open/closed
                // pair to toggle: one clip carries all five poses and the machine's
                // object state picks between them, so the prop is registered here
                // and driven by UpdateCatapultAnimations.
                if (m_replayCtx.datMapId == 0x1F1FC && fileHash == 0x220F6)
                {
                    size_t before = m_mapRenderer->GetAnimatedProps().size();

                    SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                      propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, 0xCC893A74, 4);

                    // SetupAnimatedProp bails out when the clip can't be parsed, and
                    // back() would then be somebody else's prop.
                    auto& animProps = m_mapRenderer->GetAnimatedProps();
                    if (animProps.size() > before)
                    {
                        auto& last = animProps.back();
                        CatapultProp cp;
                        cp.animPropIndex = static_cast<int>(animProps.size()) - 1;

                        // Segment order in the shipped clip, used if a hash is missing.
                        cp.segRepaired  = 0;
                        cp.segFiring    = 1;
                        cp.segRepairing = 2;
                        cp.segLoading   = 3;
                        cp.segBroken    = 4;

                        if (last.clip)
                        {
                            const auto& segs = last.clip->animationSegments;
                            for (size_t s = 0; s < segs.size(); s++)
                            {
                                switch (segs[s].hash)
                                {
                                case 0xCC893A74: cp.segBroken    = s; break;
                                case 0x4AB1F342: cp.segLoading   = s; break;
                                case 0x3D1F8A72: cp.segRepairing = s; break;
                                case 0x30141DF7: cp.segFiring    = s; break;
                                case 0x00000000: cp.segRepaired  = s; break;
                                default: break;
                                }
                            }

                            std::ofstream dbg("door_debug.log", std::ios::app);
                            dbg << "[Catapult] prop " << i << " segs=" << segs.size();
                            for (size_t s = 0; s < segs.size(); s++)
                                dbg << " [" << s << "] 0x" << std::hex << segs[s].hash << std::dec
                                    << " " << segs[s].startTime << ".." << segs[s].endTime;
                            dbg << "\n";
                        }

                        if (!perObjectCBs.empty())
                        {
                            const auto& w = perObjectCBs[0].world;
                            cp.renderPos = XMFLOAT3(w._41, w._42, w._43);
                        }

                        last.controller->SetLooping(false);
                        last.controller->SetPlaybackSpeed(1.0f);
                        last.controller->Pause();

                        m_catapultProps.push_back(cp);
                    }
                }

                // Imperial Isle: hide submesh 0 for gate frame props (only show submesh 1)
                if (m_replayCtx.datMapId == 0x28736 && fileHash == 0x2D74A &&
                    meshIds.size() > 1)
                {
                    map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[0], false);
                }

                // Isle of Wurms: always hide submeshes 1, 2, 3 for asset 0x3C2B7
                if (m_replayCtx.datMapId == 0x3321C && fileHash == 0x3C2B7)
                {
                    for (size_t s = 1; s <= 3 && s < meshIds.size(); s++)
                        map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[s], false);
                }

                // Isle of the Weeping Stone: hide submesh 1 for asset 0x285A6
                if (m_replayCtx.datMapId == 0x2661F && fileHash == 0x285A6)
                {
                    if (meshIds.size() > 1)
                        map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[1], false);
                }

                // Corrupted Isle: hide specific submeshes on environment props
                if (m_replayCtx.datMapId == 0x3314E)
                {
                    if (fileHash == 0x3C22F && meshIds.size() > 1)
                        map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[1], false);
                    if (fileHash == 0x330D0 && meshIds.size() > 8)
                        map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[8], false);
                    if (fileHash == 0x32F27 && meshIds.size() > 7)
                        map_renderer->GetMeshManager()->SetMeshShouldRender(meshIds[7], false);
                }

                if (m_replayCtx.datMapId == 0x28784)
                {
                    uint8_t doorType = 0;
                    if (fileHash == 0x2873C || fileHash == 0x2873B || fileHash == 0x2646B)
                        doorType = 1;
                    else if (fileHash == 0x1F1EE)
                        doorType = 2;

                    if (doorType != 0)
                    {
                        SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                          propMeshes, perObjectCBs, meshIds,
                                          perMeshTexIds, pst, 0x303419C9, 2);

                        auto& animProps = m_mapRenderer->GetAnimatedProps();
                        if (!animProps.empty())
                        {
                            auto& last = animProps.back();
                            last.doorType = doorType;
                            last.openSegmentIndex  = SIZE_MAX;
                            last.closeSegmentIndex = SIZE_MAX;

                            if (last.clip)
                            {
                                const auto& segs = last.clip->animationSegments;
                                for (size_t s = 0; s < segs.size(); s++)
                                {
                                    if (segs[s].hash == 0x303419C9) last.openSegmentIndex  = s;
                                    if (segs[s].hash == 0x31D3EDC8) last.closeSegmentIndex = s;
                                }
                                if (last.openSegmentIndex == SIZE_MAX)  last.openSegmentIndex  = 2;
                                if (last.closeSegmentIndex == SIZE_MAX) last.closeSegmentIndex = 3;
                            }

                            last.controller->SetSegment(last.closeSegmentIndex);
                            last.controller->SetLooping(false);
                            last.controller->SetTime(
                                static_cast<float>(last.clip->animationSegments[last.closeSegmentIndex].endTime));
                            last.controller->Pause();

                            if (doorType == 2)
                            {
                                KeepSubmeshesStatic(last, m_mapRenderer->GetMeshManager(), { 3, 4 });
                                m_meditationGateIcons.push_back(XMFLOAT3(prop_info.x, prop_info.y, prop_info.z));
                            }

                            m_doorAnimPropCount++;
                            OutputDebugStringA(
                                std::format("[DoorAnim] Prop {} set up as door type {} (hash 0x{:X})\n",
                                            i, doorType, fileHash).c_str());
                        }
                    }
                }

                // Burning Isle doors (2 gates that open at the start of the match).
                // Both start closed and play their open animation (segment hash
                // 0x303419C9) exactly once, driven by the StoC door events. The
                // "closed" pose is frame 0 of that open segment (not a separate close
                // segment), so the gate holds still until the open event fires.
                if (m_replayCtx.datMapId == 0x1F24D && fileHash == 0x1F23F)
                {
                    // Door 0x1F23F: all submeshes animate together.
                    SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                      propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, 0x303419C9, 2);

                    auto& animProps = m_mapRenderer->GetAnimatedProps();
                    if (!animProps.empty())
                    {
                        auto& last = animProps.back();
                        last.doorType = 5;
                        last.closedAtOpenStart = true;
                        last.openSegmentIndex  = SIZE_MAX;

                        if (last.clip)
                        {
                            const auto& segs = last.clip->animationSegments;
                            for (size_t s = 0; s < segs.size(); s++)
                                if (segs[s].hash == 0x303419C9) last.openSegmentIndex = s;
                            if (last.openSegmentIndex == SIZE_MAX) last.openSegmentIndex = 2;
                        }
                        last.closeSegmentIndex = last.openSegmentIndex;

                        // Hold at frame 0 of the open segment (closed pose), paused.
                        last.controller->SetSegment(last.openSegmentIndex);
                        last.controller->SetLooping(false);
                        last.controller->SetTime(
                            static_cast<float>(last.clip->animationSegments[last.openSegmentIndex].startTime));
                        last.controller->Pause();

                        m_doorAnimPropCount++;
                        OutputDebugStringA(std::format(
                            "[DoorAnim] Burning Isle prop {} set up as door type 5 (hash 0x{:X})\n",
                            i, fileHash).c_str());
                    }
                }
                else if (m_replayCtx.datMapId == 0x1F24D && fileHash == 0x1F247)
                {
                    // Door 0x1F247: only submesh 3 (of 0..4) moves; the frame submeshes
                    // (0,1,2,4) stay locked to their bind pose. Build the animated prop
                    // inline so non-animated submeshes can be pinned to a static bone.
                    auto* device = m_deviceResources->GetD3DDevice();
                    auto mit = m_hashIndex->find(static_cast<int>(fileHash));
                    if (device && mit != m_hashIndex->end() && !mit->second.empty())
                    {
                        int mftIndex = mit->second.at(0);
                        uint8_t* animFileData = m_datManager->read_file(mftIndex);
                        if (animFileData)
                        {
                            size_t animFileSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                            auto clipOpt = GW::Parsers::ParseAnimationFromFile(animFileData, animFileSize);
                            delete[] animFileData;

                            if (clipOpt && clipOpt->IsValid())
                            {
                                auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                clip->BuildAnimationGroups();

                                const auto& segments = clip->animationSegments;
                                if (segments.size() >= 2)
                                {
                                    size_t openSeg = SIZE_MAX;
                                    for (size_t s = 0; s < segments.size(); s++)
                                        if (segments[s].hash == 0x303419C9) openSeg = s;
                                    if (openSeg == SIZE_MAX) openSeg = 2;

                                    auto controller = std::make_shared<GW::Animation::AnimationController>();
                                    controller->Initialize(clip);
                                    controller->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                    controller->SetSegment(openSeg);
                                    controller->SetLooping(false);
                                    controller->SetPlaybackSpeed(100000.0f);
                                    controller->SetTime(static_cast<float>(segments[openSeg].startTime));
                                    controller->Play();
                                    controller->Pause();

                                    const auto& geomModels = modelFilePtr->geometry_chunk.models;
                                    size_t boneCount = clip->boneTracks.size();

                                    constexpr size_t kAnimatedSubmesh = 3;

                                    std::vector<std::shared_ptr<AnimatedMeshInstance>> animatedMeshes;
                                    for (size_t j = 0; j < propMeshes.size(); j++)
                                    {
                                        const auto& mesh = propMeshes[j];
                                        AnimationPanelState::SubmeshBoneData boneData;
                                        std::vector<uint32_t> vertexBoneGroups;
                                        if (j < geomModels.size())
                                        {
                                            const auto& geomModel = geomModels[j];
                                            boneData = AnimationPanelState::ExtractBoneData(
                                                geomModel.extra_data, geomModel.u0, geomModel.u1);
                                            vertexBoneGroups.reserve(geomModel.vertices.size());
                                            for (const auto& mv : geomModel.vertices)
                                                vertexBoneGroups.push_back(mv.group);
                                        }

                                        auto skinnedVerts = AnimationPanelState::CreateSkinnedVertices(
                                            mesh, boneData, vertexBoneGroups, boneCount,
                                            clip->hierarchyMode, j);

                                        // Pin every submesh except #3 to a static (identity)
                                        // bone so only the moving gate leaf is animated.
                                        if (j != kAnimatedSubmesh)
                                            for (auto& sv : skinnedVerts)
                                                sv.SetSingleBone(static_cast<uint32_t>(boneCount));

                                        auto animMesh = std::make_shared<AnimatedMeshInstance>(
                                            device, skinnedVerts, mesh.indices, static_cast<int>(j));

                                        if (j < perMeshTexIds.size())
                                        {
                                            auto texSRVs = m_mapRenderer->GetTextureManager()->GetTextures(perMeshTexIds[j]);
                                            animMesh->SetTextures(texSRVs, 3);
                                        }

                                        animMesh->SetPerObjectData(perObjectCBs[j]);
                                        animatedMeshes.push_back(std::move(animMesh));
                                    }

                                    MapAnimatedProp prop;
                                    prop.controller        = controller;
                                    prop.clip              = clip;
                                    prop.meshes            = std::move(animatedMeshes);
                                    prop.perObjectCBs      = perObjectCBs;
                                    prop.staticMeshIds     = meshIds;
                                    prop.pixelShaderType   = pst;
                                    prop.doorType          = 6;
                                    prop.closedAtOpenStart = true;
                                    prop.openSegmentIndex  = openSeg;
                                    prop.closeSegmentIndex = openSeg;

                                    m_mapRenderer->AddAnimatedProp(std::move(prop));
                                    m_doorAnimPropCount++;
                                    OutputDebugStringA(std::format(
                                        "[DoorAnim] Burning Isle prop {} set up as door type 6 (hash 0x{:X}, only submesh 3 animates)\n",
                                        i, fileHash).c_str());
                                }
                            }
                        }
                    }
                }

                // Uncharted Isle double gates. Each is a two-leaf gate whose .dat
                // animation only opens one leaf correctly; SetupUnchartedMirrorDoor locks
                // the pillar (submesh 0) and mirrors the second leaf about the door's
                // symmetry plane so both open together (segment hash 0x303419C9).
                if (m_replayCtx.datMapId == 0x33056)
                {
                    if (fileHash == 0x3C163)
                        SetupUnchartedMirrorDoor(i, *modelFilePtr, fileHash, propMeshes,
                                                 perObjectCBs, meshIds, perMeshTexIds, pst, 7,
                                                 /*staticSubmesh*/ 0);
                    else if (fileHash == 0x32F3A)
                        SetupUnchartedMirrorDoor(i, *modelFilePtr, fileHash, propMeshes,
                                                 perObjectCBs, meshIds, perMeshTexIds, pst, 8,
                                                 /*staticSubmesh*/ 5);
                    else if (fileHash == 0x32F0C)
                        // Frame = submeshes 0,1 (static). Gate bars = submeshes 2,3:
                        // right half on bone 0 (slides +X), left half on bone 1 -> mirror bone 0.
                        SetupUnchartedSlideDoor(i, *modelFilePtr, fileHash, propMeshes,
                                                perObjectCBs, meshIds, perMeshTexIds, pst, 9,
                                                /*staticSubmeshes*/ { 0, 1 },
                                                /*mirror follower->driver*/ { { 1, 0 } });
                    else if (fileHash == 0x336BB)
                        // Frame = submeshes 0,1 (static). Gate bars = submeshes 2,3, a
                        // telescoping slide: right side on bones 0 (+X outer) and 1 (+X inner);
                        // left side on bones 2,3 (authored fixed/partial) -> mirror bone 2 off
                        // bone 0 and bone 3 off bone 1 so both panels slide apart symmetrically.
                        SetupUnchartedSlideDoor(i, *modelFilePtr, fileHash, propMeshes,
                                                perObjectCBs, meshIds, perMeshTexIds, pst, 10,
                                                /*staticSubmeshes*/ { 0, 1 },
                                                /*mirror follower->driver*/ { { 2, 0 }, { 3, 1 } });
                }

                // Nomad's Isle doors
                if (m_replayCtx.datMapId == 0x1F268)
                {
                    if (fileHash == 0x19750)
                        // Submesh 1 is the static frame; the rest of the gate animates.
                        SetupDoorPartialStatic(i, *modelFilePtr, fileHash, propMeshes,
                                               perObjectCBs, meshIds, perMeshTexIds, pst, 11,
                                               /*staticSubmeshes*/ { 1 },
                                               /*staticBones*/ {});
                    else if (fileHash == 0x197A9)
                        // The .dat only animates one leaf: bone 0 = right panel (swings
                        // correctly), bone 6 = left panel (barely moves), bone 2 = inert
                        // central pillar, bones 1,3,4,5 = frame bits that ride along wrongly.
                        // Pin the frame static, keep bone 0 swinging, and mirror it onto the
                        // dead left panel (bone 6). Submeshes 1, 2 and 4 must also stay fixed
                        // (they rotated otherwise), so pin them static regardless of bone.
                        SetupDoorHingeMirror(i, *modelFilePtr, fileHash, propMeshes,
                                             perObjectCBs, meshIds, perMeshTexIds, pst, 11,
                                             /*staticBones*/ { 1, 3, 4, 5 },
                                             /*driverBone*/ 0,
                                             /*mirrorBones*/ { 6 },
                                             /*staticSubmeshes*/ { 1, 2, 4 });
                    else if (fileHash == 0x22143)
                        // Ambient looping animation — plays immediately on map load.
                        SetupAnimatedProp(i, *modelFilePtr, fileHash, propMeshes,
                                          perObjectCBs, meshIds, perMeshTexIds, pst,
                                          0x303419C9, 1);
                }

                // Isle of Wurms doors (open once, all at the same frame)
                if (m_replayCtx.datMapId == 0x3321C)
                {
                    if (fileHash == 0x330F7)
                        // Lock the root and play 0x303419C9 once on open. Submesh 1 is the
                        // moving gate; submeshes 0, 2, 3 are the static frame/walls and must
                        // not move. Bone 4 (cyan) is the static frame. Inside the moving
                        // submesh 1, bone 0 (red) is the skeleton root — locking the root
                        // freezes it, so re-skin it onto sliding bone 1 (dark blue) so it
                        // slides in the same direction as the rest of the gate.
                        SetupDoorPartialStatic(i, *modelFilePtr, fileHash, propMeshes,
                                               perObjectCBs, meshIds, perMeshTexIds, pst, 13,
                                               /*staticSubmeshes*/ { 0, 2, 3 },
                                               /*staticBones*/ { 4 },
                                               /*lockRootPosition*/ true,
                                               /*boneRemap*/ { { 0, 1 } });
                    else if (fileHash == 0x331A4)
                        // Per GWMB: only submesh 3 (the sliding door leaf, on bone 0) should
                        // animate. Lock submeshes 0,1,2 (pillars + wall) and bone 1, so the
                        // remaining bone-0 slide only affects submesh 3.
                        SetupDoorPartialStatic(i, *modelFilePtr, fileHash, propMeshes,
                                               perObjectCBs, meshIds, perMeshTexIds, pst, 13,
                                               /*staticSubmeshes*/ { 0, 1, 2 },
                                               /*staticBones*/ { 1 },
                                               /*lockRootPosition*/ false);
                }

                // Isle of Jade doors (open once, all at the same frame)
                if (m_replayCtx.datMapId == 0x26625)
                {
                    if (fileHash == 0x285E7)
                    {
                        // Double hinge door. Measured from the model (bone parents, the
                        // centroid of each bone's vertices, bone pivots):
                        //   - left leaf = bone 0 (hinge x -278.6) and its children 2-25,
                        //     which swing correctly (88 deg) in the .dat;
                        //   - right leaf = bone 26 (its own hinge, x +339.4) and its parts
                        //     28-56, which the .dat parents to bone 0, so they swing around
                        //     the LEFT hinge;
                        //   - bones 1, 27, 57 are static roots (57 = submesh 2, the frame).
                        // Vertex groups here are ancestor chains such as {15 24} or {26 48};
                        // under the last-bone reading, left-leaf vertices land on 24/25, so
                        // the split is by leaf, not by a bone range. Mirror the whole right
                        // leaf from bone 0 across the plane halfway between the two hinges.
                        std::vector<uint32_t> rightLeafBones = { 26 };
                        for (uint32_t b = 28; b <= 56; b++)
                            rightLeafBones.push_back(b);
                        SetupDoorHingeMirror(i, *modelFilePtr, fileHash, propMeshes,
                                             perObjectCBs, meshIds, perMeshTexIds, pst, 14,
                                             /*staticBones*/ { 1, 2, 3, 27, 57 },
                                             /*driverBone*/ 0,
                                             /*mirrorBones*/ rightLeafBones,
                                             /*staticSubmeshes*/ { 2 },
                                             /*driverRemapBones*/ {},
                                             /*hiddenSubmeshes*/ {},
                                             /*unlockedBones*/ {},
                                             /*openSegHash*/ 0x303419C9,
                                             /*lockRoot*/ false,
                                             /*closeSegHash*/ 0,
                                             /*ctrlLockedBones*/ {},
                                             /*mirrorHingeBone*/ 26);
                    }
                    else if (fileHash == 0x265B5)
                    {
                        // Double hinge door. GWMB color-by-index (0=red, 1=blue, 2=green,
                        // 3=pink) maps to: bone 0 = left leaf (red, swings ~90° correctly),
                        // bone 1 = right leaf (blue, ~6deg + a bad translation in the .dat, so
                        // it never opens), bone 2 = left pillar (green), bone 3 = right pillar
                        // (pink). Bones 2 and 3 are the pillars and must stay static (bone 2
                        // wrongly rides the left-leaf swing in the .dat; bone 3 is already
                        // still). Geometry is mixed by bone across submeshes 0-3, so pin by
                        // bone, not by submesh. Drive the left leaf with bone 0 and mirror it
                        // onto bone 1 so both leaves pivot symmetrically and meet at the center.
                        SetupDoorHingeMirror(i, *modelFilePtr, fileHash, propMeshes,
                                             perObjectCBs, meshIds, perMeshTexIds, pst, 14,
                                             /*staticBones*/ { 2, 3 },
                                             /*driverBone*/ 0,
                                             /*mirrorBones*/ { 1 },
                                             /*staticSubmeshes*/ {});
                    }
                }

                // Isle of the Dead doors (open once, all at the same frame)
                if (m_replayCtx.datMapId == 0x1F29B)
                {
                    if (fileHash == 0x1F294 || fileHash == 0x1F291)
                    {
                        // Both doors share a 3-bone layout (confirmed via door_debug.log):
                        // submesh 0 holds the two door panels — bone 0 = right leaf (which
                        // is also the frame/root and carries the real ~80deg hinge swing),
                        // bone 1 = left leaf (child, only inherits bone 0's swing). Bone 2
                        // has no geometry. All remaining submeshes (1,2,3) are the static
                        // frame. Drive the right leaf with bone 0's swing and mirror it onto
                        // the left leaf (bone 1); pin the frame by submesh (mirroring by
                        // bone 0 would otherwise drag the whole frame along). Submesh 3 only
                        // exists on 0x1F291; listing it is harmless for 0x1F294.
                        SetupDoorHingeMirror(i, *modelFilePtr, fileHash, propMeshes,
                                             perObjectCBs, meshIds, perMeshTexIds, pst, 15,
                                             /*staticBones*/ {},
                                             /*driverBone*/ 0,
                                             /*mirrorBones*/ { 1 },
                                             /*staticSubmeshes*/ { 1, 2, 3 });
                    }
                    else if (fileHash == 0x1F281)
                    {
                        // --- Structural probe: dump bone layout + which bone swings so the
                        // hinge-mirror config can be confirmed from door_debug.log. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x1F281 (Isle of the Dead) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }

                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();   // copy: closed pose
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();   // copy: open pose
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }

                                        struct BoneAcc { int n = 0; double sx = 0, sy = 0, sz = 0;
                                            float miny = 1e9f, maxy = -1e9f, minz = 1e9f, maxz = -1e9f; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                            // Raw GWMB vertex-group histogram (the index the user
                                            // reads in GWMB 'color bone by index') + how each group
                                            // maps to our clip bone after skinning.
                                            std::map<uint32_t, BoneAcc> perGroup;
                                            std::map<uint32_t, uint32_t> groupToBone;
                                            for (size_t vi = 0; vi < sv.size() && vi < vbg.size(); vi++) {
                                                uint32_t g = vbg[vi];
                                                auto& a = perGroup[g];
                                                a.n++; a.sx += sv[vi].position.x; a.sy += sv[vi].position.y; a.sz += sv[vi].position.z;
                                                a.miny = std::min(a.miny, sv[vi].position.y);
                                                a.maxy = std::max(a.maxy, sv[vi].position.y);
                                                a.minz = std::min(a.minz, sv[vi].position.z);
                                                a.maxz = std::max(a.maxz, sv[vi].position.z);
                                                groupToBone[g] = sv[vi].boneIndices[0];
                                            }
                                            dbg << "    rawgroups:";
                                            for (auto& [g, a] : perGroup)
                                                dbg << " g" << g << "(n=" << a.n << "->bone" << groupToBone[g]
                                                    << ",cx=" << (a.sx / a.n) << ",cy=" << (a.sy / a.n)
                                                    << ",cz=" << (a.sz / a.n)
                                                    << ",y[" << a.miny << "," << a.maxy << "]"
                                                    << ",z[" << a.minz << "," << a.maxz << "])";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // Best-guess: same panel-in-submesh-0 family as 0x1F294 — drive the
                        // leaf that swings and mirror onto the other; frame (submeshes 1,2)
                        // static. Refine driverBone/mirrorBones from door_debug.log.
                        SetupDoorHingeMirror(i, *modelFilePtr, fileHash, propMeshes,
                                             perObjectCBs, meshIds, perMeshTexIds, pst, 15,
                                             /*staticBones*/ {},
                                             /*driverBone*/ 0,
                                             /*mirrorBones*/ { 1 },
                                             /*staticSubmeshes*/ { 1, 2 });
                    }
                    else if (fileHash == 0x1E820)
                    {
                        // --- Structural probe: dump bone layout + which bone swings so the
                        // hinge-mirror config can be confirmed from door_debug.log. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x1E820 (Isle of the Dead) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }

                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();   // copy: closed pose
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();   // copy: open pose
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }

                                        struct BoneAcc { int n = 0; double sx = 0, sy = 0, sz = 0;
                                            float miny = 1e9f, maxy = -1e9f, minz = 1e9f, maxz = -1e9f; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                            // Raw GWMB vertex-group histogram (the index the user
                                            // reads in GWMB 'color bone by index') + how each group
                                            // maps to our clip bone after skinning.
                                            std::map<uint32_t, BoneAcc> perGroup;
                                            std::map<uint32_t, uint32_t> groupToBone;
                                            for (size_t vi = 0; vi < sv.size() && vi < vbg.size(); vi++) {
                                                uint32_t g = vbg[vi];
                                                auto& a = perGroup[g];
                                                a.n++; a.sx += sv[vi].position.x; a.sy += sv[vi].position.y; a.sz += sv[vi].position.z;
                                                a.miny = std::min(a.miny, sv[vi].position.y);
                                                a.maxy = std::max(a.maxy, sv[vi].position.y);
                                                a.minz = std::min(a.minz, sv[vi].position.z);
                                                a.maxz = std::max(a.maxz, sv[vi].position.z);
                                                groupToBone[g] = sv[vi].boneIndices[0];
                                            }
                                            dbg << "    rawgroups:";
                                            for (auto& [g, a] : perGroup)
                                                dbg << " g" << g << "(n=" << a.n << "->bone" << groupToBone[g]
                                                    << ",cx=" << (a.sx / a.n) << ",cy=" << (a.sy / a.n)
                                                    << ",cz=" << (a.sz / a.n)
                                                    << ",y[" << a.miny << "," << a.maxy << "]"
                                                    << ",z[" << a.minz << "," << a.maxz << "])";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // Best-guess: same panel-in-submesh-0 family — drive the swinging
                        // leaf (bone 0) and mirror onto the other (bone 1); frame (submeshes
                        // 1,2,3) static. Refine from door_debug.log if the leaves are off.
                        SetupDoorHingeMirror(i, *modelFilePtr, fileHash, propMeshes,
                                             perObjectCBs, meshIds, perMeshTexIds, pst, 15,
                                             /*staticBones*/ {},
                                             /*driverBone*/ 0,
                                             /*mirrorBones*/ { 1 },
                                             /*staticSubmeshes*/ { 1, 2, 3 });
                    }
                    else if (fileHash == 0x1EAFB)
                    {
                        // The iron arched gates (3 instances, the Weeping Stone event-gate model):
                        // no door event drives them, so they open on the timeline like the Weeping
                        // Stone auto-open doors (type 29, see DoorStatesAt). Same rig as there:
                        // drive bone 0, mirror onto bone 1, bone 2 (arch) and the frame static.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 29,
                            /*staticBones*/ { 2 },
                            /*driverBone*/ 0,
                            /*mirrorBones*/ { 1 },
                            /*staticSubmeshes*/ { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {});
                    }
                }

                // Isle of Solitude doors (open once, all at the same frame)
                if (m_replayCtx.datMapId == 0x334A2)
                {
                    if (fileHash == 0x33CD5)
                    {
                        // --- Structural probe: both door leaves live in submesh 1 (per
                        // GWMB), driven by different bones. Dump the layout + which bone
                        // swings so the hinge-mirror config can be confirmed. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x33CD5 (Isle of Solitude) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }

                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();   // copy: closed pose
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();   // copy: open pose
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }

                                        struct BoneAcc { int n = 0; double sx = 0, sy = 0, sz = 0;
                                            float miny = 1e9f, maxy = -1e9f, minz = 1e9f, maxz = -1e9f; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                            // Raw GWMB vertex-group histogram (the index the user
                                            // reads in GWMB 'color bone by index') + how each group
                                            // maps to our clip bone after skinning.
                                            std::map<uint32_t, BoneAcc> perGroup;
                                            std::map<uint32_t, uint32_t> groupToBone;
                                            for (size_t vi = 0; vi < sv.size() && vi < vbg.size(); vi++) {
                                                uint32_t g = vbg[vi];
                                                auto& a = perGroup[g];
                                                a.n++; a.sx += sv[vi].position.x; a.sy += sv[vi].position.y; a.sz += sv[vi].position.z;
                                                a.miny = std::min(a.miny, sv[vi].position.y);
                                                a.maxy = std::max(a.maxy, sv[vi].position.y);
                                                a.minz = std::min(a.minz, sv[vi].position.z);
                                                a.maxz = std::max(a.maxz, sv[vi].position.z);
                                                groupToBone[g] = sv[vi].boneIndices[0];
                                            }
                                            dbg << "    rawgroups:";
                                            for (auto& [g, a] : perGroup)
                                                dbg << " g" << g << "(n=" << a.n << "->bone" << groupToBone[g]
                                                    << ",cx=" << (a.sx / a.n) << ",cy=" << (a.sy / a.n)
                                                    << ",cz=" << (a.sz / a.n)
                                                    << ",y[" << a.miny << "," << a.maxy << "]"
                                                    << ",z[" << a.minz << "," << a.maxz << "])";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // Inverted rig (confirmed via door_debug.log): the two door panels
                        // live in submesh 1 but are weighted to STATIC bones 0 (right,
                        // cx+118) and 1 (left, cx-98). Borrowing a swinging bone's absolute
                        // matrix flings them off their bind pose, so swing them procedurally:
                        // each panel rotates about its own outer vertical edge, mirrored
                        // between the leaves. Frame (submeshes 0 and 2) and the small center
                        // bar (bone 8) stay static.
                        // The leaves (submesh 1) sit at Z=-176 while the standing pillars
                        // (submesh 2) sit at Z~+24, so the doors float ~200u behind their
                        // pillars. Seat them onto the pillar plane with a forward-Z offset
                        // (X already meets at center). Offsets shift both the baked verts and
                        // the hinge pivot, so the swing stays correct at the new position.
                        SetupDoorProceduralDoubleHinge(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 16,
                            /*staticSubmeshes*/ { 0, 2 },
                            /*staticBones*/ { 8 },
                            /*leftBones*/ { 1 },
                            /*rightBones*/ { 0 },
                            /*openAngleDegrees*/ 90.f,
                            // +Z seats them on the pillar line; the X terms slide each leaf
                            // toward the door midpoint (~+10) so the inner edges meet when
                            // closed. The leaves are too short to reach center otherwise
                            // (left inner -23.5, right inner +43.9 => ~67u gap, ~33.7 each).
                            /*leftOffset*/  {  33.7f, 0.f, 200.f },
                            /*rightOffset*/ { -33.7f, 0.f, 200.f });
                    }
                    else if (fileHash == 0x3323B)
                    {
                        // --- Structural probe: dump bone binds, open-clip deltas, and the
                        // submesh->bone / rawgroup layout so the hinge-mirror driver/mirror
                        // bones can be confirmed (blue=submesh0, red=submesh1, pillar=
                        // submesh2, submeshes 3-7 hidden per GWMB). ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x3323B (Isle of Solitude) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sy = 0, sz = 0;
                                            float miny = 1e9f, maxy = -1e9f, minz = 1e9f, maxz = -1e9f; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // Confirmed via door_debug.log: the leaf that truly hinges in the raw
                        // open clip is the RED one (submesh 1, bone 0, rotProxy 2.91 ~ 90 deg).
                        // Bone 1 (blue leaf) is nearly pure translation (rotProxy 0.25), which
                        // is why driving from it "pushed the leaves forward" and crossed them.
                        // So drive from bone 0 (red) and mirror onto bone 1 (blue). Pillar
                        // (submesh 2) static; submeshes 3-7 hidden.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 16,
                            /*staticBones*/ {},
                            /*driverBone*/ 0,
                            /*mirrorBones*/ { 1 },
                            /*staticSubmeshes*/ { 2 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ { 3, 4, 5, 6, 7 });
                    }
                }

                // Isle of the Weeping Stone doors (open once, all at the same frame)
                if (m_replayCtx.datMapId == 0x2661F)
                {
                    if (fileHash == 0x2858E)
                    {
                        // --- Structural probe: both leaves live in submesh 0 (per GWMB),
                        // driven by different bones; bone 0 is locked. Dump binds, open-clip
                        // deltas and submesh->bone layout to confirm driver/mirror bones. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x2858E (Weeping Stone) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sz = 0; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // door_debug.log: 3 bones. Bone 0 (root) is the TRUE hinge
                        // (rotProxy 3.15 ~ 90 deg) and carries the LEFT leaf (submesh 0
                        // cx=-168) plus the entire frame (submeshes 1-5, all bone 0).
                        // Bone 1 (child of 0) is nearly pure translation (rotProxy 0.18)
                        // and carries the RIGHT leaf (submesh 0 cx=+180) - the "dead" leaf
                        // GWMB can't animate. So drive from bone 0 and mirror its swing onto
                        // the right leaf. Only submesh 0 animates; frame submeshes 1-5 are
                        // pinned static so the hinge on bone 0 doesn't drag the pillars.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 17,
                            /*staticBones*/ {},
                            /*driverBone*/ 0,
                            /*mirrorBones*/ { 1 },
                            /*staticSubmeshes*/ { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {});
                    }
                    else if (fileHash == 0x28578)
                    {
                        // --- Structural probe (same layout expected as 0x2858E): both leaves
                        // in submesh 0 driven by different bones; other submeshes are frame. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x28578 (Weeping Stone) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sz = 0; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // First guess: same rig as 0x2858E - bone 0 is the hinge (drives one
                        // leaf + frame), bone 1 the dead leaf. Drive from bone 0, mirror onto
                        // bone 1, pin every non-leaf submesh static. Refined from the log.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 17,
                            /*staticBones*/ {},
                            /*driverBone*/ 0,
                            /*mirrorBones*/ { 1 },
                            /*staticSubmeshes*/ { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {});
                    }
                    else if (fileHash == 0x1EAFB)
                    {
                        // Event-driven arched gate (StoC door ids 147/9305/30563/4417 ->
                        // door type 18). Submesh 0 holds both leaves (blue + red); submesh 1
                        // is the frame/pillar and must stay static. GWMB animates the blue
                        // panel; mirror the red one horizontally. --- Structural probe ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x1EAFB (Weeping Stone) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sz = 0; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // door_debug.log: 3 bones. Bone 0 (right pillar) is the hinge
                        // (rotProxy 2.80) carrying the RIGHT triangular leaf (submesh 0
                        // cx=+16.6). Bone 1 (left pillar) is dead (rotProxy ~0), carrying the
                        // LEFT leaf (cx=-16.6). Bone 2 (origin) rotates identically to bone 0
                        // but holds 10 CENTER/arch verts (cx~0) - NOT a leaf, so pin it static
                        // or it spins the arch top and breaks symmetry. Drive bone 0, mirror
                        // onto bone 1, keep bone 2 + frame (submesh 1) static.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 18,
                            /*staticBones*/ { 2 },
                            /*driverBone*/ 0,
                            /*mirrorBones*/ { 1 },
                            /*staticSubmeshes*/ { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {});

                        // All 0x1EAFB props start as the event-gate group (type 18). One of
                        // them (object 122, the lever door) toggles instead; since props have
                        // no object id, remember this instance's animated-prop index + world
                        // position so the lever door can be resolved as the one nearest the
                        // flag stand and promoted to the lever type (19) once the flag timeline
                        // is built. The just-added prop is the last animated prop.
                        {
                            auto& aps = m_mapRenderer->GetAnimatedProps();
                            if (!aps.empty())
                                m_weepingLeverCandidates.push_back({
                                    aps.size() - 1,
                                    XMFLOAT3(prop_info.x, prop_info.y, prop_info.z) });
                        }
                    }
                    else if (fileHash == 0x285BC)
                    {
                        // Portcullis-style gate. The .dat animation for this gate can't be
                        // reproduced cleanly (only bones 104-108 slide, and neither segment
                        // reads as a believable "open"), so instead of animating it we fake the
                        // opening by fading the whole asset out: fully opaque for the first 5 s,
                        // then fade 100% -> 30% over the next 3 s (see UpdateWeepingGateFade in
                        // Update). Leave it as a normal static prop and just record its index.
                        m_weepingFadeProps.push_back(static_cast<uint32_t>(i));
                    }
                }

                // Frozen Isle doors
                if (m_replayCtx.datMapId == 0x1F265)
                {
                    if (fileHash == 0x1F251)
                    {
                        // Two-leaf hinge door that opens once per match (door type 20). Each
                        // leaf is its own submesh: submesh 0 (blue) and submesh 1 (green). Per
                        // GWMB the raw open animation (0x303419C9) already swings BOTH leaves
                        // correctly on their own hinges (symmetric, meeting at the center when
                        // closed), so no mirroring is needed - just let submeshes 0/1 animate on
                        // their native bones and pin every other submesh (the frame) static.
                        // --- Structural probe to confirm bone/submesh layout. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x1F251 (Frozen Isle) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << ","
                                                    << dz << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData bd;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                bd = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], bd, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, int> perBone;
                                            for (auto& v : sv) perBone[v.boneIndices[0]]++;
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " bones:";
                                            for (auto& [b, n] : perBone) dbg << " " << b << "(n=" << n << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // No mirror: both leaf bones already swing correctly in the raw clip.
                        // driverBone is arbitrary here (with an empty mirror set, every non-static
                        // bone simply animates as authored). Pin submeshes 2+ (the frame/pillars).
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 20,
                            /*staticBones*/ {},
                            /*driverBone*/ 0,
                            /*mirrorBones*/ {},
                            /*staticSubmeshes*/ { 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12 });
                    }
                    else if (fileHash == 0x1F252)
                    {
                        // Second, more complex gate (also door type 20, opens with the same
                        // event). Per GWMB (matrix-stack skinning), the raw open animation
                        // (0x303419C9) reproduces perfectly by locking bones 0 and 14 to the
                        // bind pose and letting bones 1-13 animate as authored - no mirror.
                        // --- Structural probe to confirm bone/submesh layout. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x1F252 (Frozen Isle) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << ","
                                                    << dz << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData bd;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                bd = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], bd, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, int> perBone;
                                            for (auto& v : sv) perBone[v.boneIndices[0]]++;
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " bones:";
                                            for (auto& [b, n] : perBone) dbg << " " << b << "(n=" << n << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                // Lock bones 0 and 14 (frame/root), animate 1-13 as authored. No mirror.
                // driverBone is arbitrary with an empty mirror set; use an unlocked bone.
                // Bone 0 is the hierarchy root: re-pointing its verts to the static slot
                // isn't enough because its transform still propagates to the child bones
                // (1-13). lockRoot=true pins bone 0 at bind in the controller too, which is
                // what GWMB's "lock bone 0" does.
                SetupDoorHingeMirror(
                    i, *modelFilePtr, fileHash, propMeshes,
                    perObjectCBs, meshIds, perMeshTexIds, pst, 20,
                    /*staticBones*/ { 0, 14 },
                    /*driverBone*/ 1,
                    /*mirrorBones*/ {},
                    /*staticSubmeshes*/ {},
                    /*driverRemapBones*/ {},
                    /*hiddenSubmeshes*/ {},
                    /*unlockedBones*/ {},
                    /*openSegHash*/ 0x303419C9,
                    /*lockRoot*/ true);
                    }
                    else if (fileHash == 0x255BE)
                    {
                        // Lever gates 1 & 2 (share this model). Hinged double-door: per GWMB
                        // (matrix-stack skinning) bone 0 (parent -1) is locked, bones 1 & 2
                        // (parent 0) unlocked, and only submeshes 0/1/2 animate. That swings
                        // ONE leaf (blue) correctly; the other leaf (red) has no usable swing
                        // in the clip and must be mirrored horizontally from the blue one.
                        // These are TOGGLING doors driven by per-object-id events (open
                        // 0x303419C9, close 0x31D3EDC8). doorType 21 is a placeholder here;
                        // ResolveFrozenGates() reassigns each of the two props to 21 (red side,
                        // obj 61318) or 22 (blue side, obj 11692) by nearest guild lord.
                        // --- Structural probe to confirm bone/submesh layout. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX, closeSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++) {
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                            if (segs[s].hash == 0x31D3EDC8) closeSeg = s;
                                        }
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x255BE (Frozen Isle lever gate) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << " closeSeg=" << closeSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sz = 0; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // Hinge-mirror config from door_debug.log (bones=3):
                        //  - bone 0 (root, left hinge) carries a ~90 deg rotation, but as the
                        //    root it drags everything, so LOCK it in the controller only
                        //    (ctrlLockedBones={0}). With bone 0 frozen, bone 1's local track
                        //    (which cancels bone 0 while unlocked) makes the RIGHT leaf swing.
                        //  - driverBone = 1 -> blue (right) leaf swings on its hinge.
                        //  - the red (left) leaf verts are on bone 0 inside leaf submeshes
                        //    0/1/2, so mirror bone 0 (mirrorBones={0}); staticSubmeshes {3,4}
                        //    (center frame, also bone 0) take precedence and stay put.
                        //  - bone 2 is the center arch (no own motion) -> pin static.
                        // Open 0x303419C9 / close 0x31D3EDC8 so the gate toggles.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 21,
                            /*staticBones*/ { 2 },
                            /*driverBone*/ 1,
                            /*mirrorBones*/ { 0 },
                            /*staticSubmeshes*/ { 3, 4 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {},
                            /*unlockedBones*/ {},
                            /*openSegHash*/ 0x303419C9,
                            /*lockRoot*/ false,
                            /*closeSegHash*/ 0x31D3EDC8,
                            /*ctrlLockedBones*/ { 0 });

                        // Record this instance so ResolveFrozenGates() can assign its real
                        // door type (21 red side / 22 blue side) by nearest guild lord.
                        {
                            auto& aps = m_mapRenderer->GetAnimatedProps();
                            if (!aps.empty())
                                m_frozenGateCandidates.push_back({
                                    aps.size() - 1,
                                    XMFLOAT3(prop_info.x, prop_info.y, prop_info.z),
                                    fileHash });
                        }
                    }
                    else if (fileHash == 0x57B57)
                    {
                        // Lever gates 3 & 4 (objects 56526 / 12669). Same bone/submesh rig and
                        // animation as 0x255BE (doors 1 & 2), so use the identical hinge-mirror
                        // config: lock the root (bone 0) in the controller so bone 1 swings the
                        // blue leaf, mirror it onto the bone-0 red leaf, and pin the center
                        // frame (submeshes 3/4) and center arch (bone 2). These start CLOSED
                        // (doors 3 & 4), which is the default m_doorTypeOpen state. doorType 23
                        // is a placeholder; ResolveFrozenGates() reassigns each prop to 23 (red,
                        // obj 56526) or 24 (blue, obj 12669) by nearest guild lord.
                        // --- Structural probe to confirm the layout matches 0x255BE. ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX, closeSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++) {
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                            if (segs[s].hash == 0x31D3EDC8) closeSeg = s;
                                        }
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x57B57 (Frozen Isle lever gate) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << " closeSeg=" << closeSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sz = 0; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 23,
                            /*staticBones*/ { 2 },
                            /*driverBone*/ 1,
                            /*mirrorBones*/ { 0 },
                            /*staticSubmeshes*/ { 3, 4 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {},
                            /*unlockedBones*/ {},
                            /*openSegHash*/ 0x303419C9,
                            /*lockRoot*/ false,
                            /*closeSegHash*/ 0x31D3EDC8,
                            /*ctrlLockedBones*/ { 0 });

                        // Record this instance so ResolveFrozenGates() can assign its real
                        // door type (23 red side / 24 blue side) by nearest guild lord.
                        {
                            auto& aps = m_mapRenderer->GetAnimatedProps();
                            if (!aps.empty())
                                m_frozenGateCandidates.push_back({
                                    aps.size() - 1,
                                    XMFLOAT3(prop_info.x, prop_info.y, prop_info.z),
                                    fileHash });
                        }
                    }
                }

                // Corrupted Isle doors (all 4 open once, same time, type 25)
                if (m_replayCtx.datMapId == 0x3314E)
                {
                    if (fileHash == 0x330EA)
                    {
                        // Hinge-mirror double door (3 instances share this model).
                        // GWMB: bone 0 (root, parent -1) locked, bones 1 & 2 (parent 0) unlocked.
                        // Submeshes 0 & 1 are static frame; submeshes 2, 3, 4 are the animated
                        // panels (red = one leaf, blue = other, mirrored horizontally).
                        // --- Structural probe for door_debug.log ---
                        {
                            auto mitP = m_hashIndex->find(static_cast<int>(fileHash));
                            if (mitP != m_hashIndex->end() && !mitP->second.empty())
                            {
                                int mftIndex = mitP->second.at(0);
                                uint8_t* animData = m_datManager->read_file(mftIndex);
                                if (animData)
                                {
                                    size_t animSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                    auto clipOpt = GW::Parsers::ParseAnimationFromFile(animData, animSize);
                                    delete[] animData;
                                    if (clipOpt && clipOpt->IsValid())
                                    {
                                        auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                        clip->BuildAnimationGroups();
                                        const auto& segs = clip->animationSegments;
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segs.size(); s++)
                                            if (segs[s].hash == 0x303419C9) openSeg = s;
                                        if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                                        auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                                        ctrl->Initialize(clip);
                                        ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        ctrl->SetSegment(openSeg);
                                        ctrl->SetLooping(false);
                                        ctrl->SetPlaybackSpeed(100000.f);
                                        size_t boneCount = clip->boneTracks.size();
                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;

                                        std::ofstream dbg("door_debug.log", std::ios::app);
                                        dbg << "\n=== 0x330EA (Corrupted Isle door) prop " << i << " ===\n";
                                        dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                            << " openSeg=" << openSeg << "\n";
                                        dbg << " -- bone bind pos / parent --\n";
                                        for (size_t b = 0; b < boneCount; b++) {
                                            const auto& bp = clip->boneTracks[b].basePosition;
                                            int32_t par = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                            dbg << "  bone " << b << " pos=(" << bp.x << "," << bp.y << "," << bp.z
                                                << ") parent=" << par << "\n";
                                        }
                                        if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].startTime));
                                            auto mc = ctrl->GetBoneMatrices();
                                            ctrl->SetTime(static_cast<float>(segs[openSeg].endTime));
                                            auto mo = ctrl->GetBoneMatrices();
                                            dbg << " -- per-bone delta (open - closed) --\n";
                                            for (size_t b = 0; b < std::min(mc.size(), mo.size()); b++) {
                                                float dx = mo[b]._41 - mc[b]._41;
                                                float dy = mo[b]._42 - mc[b]._42;
                                                float dz = mo[b]._43 - mc[b]._43;
                                                float rot = std::fabs(mo[b]._11 - mc[b]._11)
                                                          + std::fabs(mo[b]._13 - mc[b]._13)
                                                          + std::fabs(mo[b]._31 - mc[b]._31);
                                                dbg << "  bone " << b << " dT=(" << dx << "," << dy << "," << dz
                                                    << ") rotProxy=" << rot << "\n";
                                            }
                                        }
                                        struct BoneAcc { int n = 0; double sx = 0, sz = 0; };
                                        for (size_t j = 0; j < propMeshes.size(); j++) {
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vbg;
                                            if (j < geomModels.size()) {
                                                const auto& gm = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                                vbg.reserve(gm.vertices.size());
                                                for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                            }
                                            auto sv = AnimationPanelState::CreateSkinnedVertices(
                                                propMeshes[j], boneData, vbg, boneCount, clip->hierarchyMode, j);
                                            std::map<uint32_t, BoneAcc> perBone;
                                            for (auto& v : sv) {
                                                auto& a = perBone[v.boneIndices[0]];
                                                a.n++; a.sx += v.position.x; a.sz += v.position.z;
                                            }
                                            dbg << "  submesh " << j << " verts=" << sv.size() << " :";
                                            for (auto& [b, a] : perBone)
                                                dbg << " bone" << b << "(n=" << a.n
                                                    << ",cx=" << (a.sx / a.n) << ",cz=" << (a.sz / a.n) << ")";
                                            dbg << "\n";
                                        }
                                    }
                                }
                            }
                        }

                        // Bone 0 (root) carries the ~90° swing but also drags everything.
                        // Lock it in the controller so bone 1's counter-track manifests as
                        // the real swing. Mirror bone-0 panel verts from bone 1. Pin bone 2
                        // (center arch) and keep submeshes 0 (center) and 1 (pillar) static.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 25,
                            /*staticBones*/ { 2 },
                            /*driverBone*/ 1,
                            /*mirrorBones*/ { 0 },
                            /*staticSubmeshes*/ { 1 },
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ {},
                            /*unlockedBones*/ {},
                            /*openSegHash*/ 0x303419C9,
                            /*lockRoot*/ false,
                            /*closeSegHash*/ 0,
                            /*ctrlLockedBones*/ { 0 },
                            /*mirrorHingeBone*/ -1,
                            // Submesh 0, the barbed wire across the top, swings with the right leaf
                            // (owner, against the reference viewer, 2026-12-01).
                            /*mirrorSubmeshes*/ { 0 });
                    }
                    else if (fileHash == 0x32F5C)
                    {
                        // 4th door (1 instance). Animation works as-is; hide submeshes
                        // 6, 12, and 17-24 by default.
                        SetupDoorHingeMirror(
                            i, *modelFilePtr, fileHash, propMeshes,
                            perObjectCBs, meshIds, perMeshTexIds, pst, 25,
                            /*staticBones*/ {},
                            /*driverBone*/ 0,
                            /*mirrorBones*/ {},
                            /*staticSubmeshes*/ {},
                            /*driverRemapBones*/ {},
                            /*hiddenSubmeshes*/ { 6, 12, 17, 18, 19, 20, 21, 22, 23, 24 },
                            /*unlockedBones*/ {},
                            /*openSegHash*/ 0x303419C9,
                            /*lockRoot*/ false,
                            /*closeSegHash*/ 0,
                            /*ctrlLockedBones*/ {},
                            /*mirrorHingeBone*/ -1,
                            /*mirrorSubmeshes*/ {},
                            // The barbed wire and the frame carry no per-vertex group: read as the
                            // client does (group 0), each wire half rides its leaf.
                            /*ungroupedAsGroupZero*/ true);
                    }
                }

                // Druid's Isle vine bridges (grow forward on vine-seed StoC event, type 26).
                // Geometry is 0x29FD (425 bones, no embedded animation); the animation lives
                // in a SEPARATE file 0x21297 (BB9, 425 bones, 4 seq) that GWMB finds by model-
                // hash match. Segment 0x303419C9 (~4.8s) is the "build" and 0x31D3EDC8 (~0.03s)
                // is the reset/closed pose. Load 0x21297, probe how it moves, then play it.
                if (m_replayCtx.datMapId == 0x1F27A && fileHash == 0x29FD)
                {
                    constexpr uint32_t kBridgeAnimHash = 0x21297;
                    {
                        std::ofstream dbg("door_debug.log", std::ios::app);
                        dbg << "\n=== 0x29FD probe prop " << i << " (anim 0x21297) ===\n";
                        std::shared_ptr<GW::Animation::AnimationClip> clip;
                        auto refIt = m_hashIndex->find(static_cast<int>(kBridgeAnimHash));
                        if (refIt != m_hashIndex->end() && !refIt->second.empty())
                        {
                            dbg << "  0x21297 has " << refIt->second.size() << " mft entries\n";
                            size_t bestBones = 0;
                            for (int refMft : refIt->second)
                            {
                                uint8_t* refData = m_datManager->read_file(refMft);
                                if (!refData) continue;
                                size_t refSize = m_datManager->get_MFT()[refMft].uncompressedSize;
                                auto co = GW::Parsers::ParseAnimationFromFile(refData, refSize);
                                delete[] refData;
                                bool ok = (co && co->IsValid());
                                bool hasOpen = false;
                                if (ok)
                                    for (auto& sg : co->animationSegments)
                                        if (sg.hash == 0x303419C9) hasOpen = true;
                                dbg << "   mft=" << refMft << " parsed=" << (co ? 1 : 0)
                                    << " valid=" << (ok ? 1 : 0)
                                    << " segs=" << (ok ? co->animationSegments.size() : 0)
                                    << " bones=" << (ok ? co->boneTracks.size() : 0)
                                    << " has0x303419C9=" << (hasOpen ? 1 : 0) << "\n";
                                if (ok && hasOpen && co->boneTracks.size() >= bestBones) {
                                    bestBones = co->boneTracks.size();
                                    clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*co));
                                    clip->BuildAnimationGroups();
                                }
                            }
                        }
                        else dbg << "  hashIndex miss for 0x21297\n";

                        if (clip)
                        {
                            const auto& segs = clip->animationSegments;
                            size_t openSeg = SIZE_MAX;
                            for (size_t s = 0; s < segs.size(); s++)
                                if (segs[s].hash == 0x303419C9) openSeg = s;
                            if (openSeg == SIZE_MAX && !segs.empty()) openSeg = segs.size() - 1;

                            auto ctrl = std::make_shared<GW::Animation::AnimationController>();
                            ctrl->Initialize(clip);
                            ctrl->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                            ctrl->SetSegment(openSeg);
                            ctrl->SetLooping(false);
                            ctrl->SetPlaybackSpeed(100000.f);
                            size_t boneCount = clip->boneTracks.size();
                            dbg << "boneCount=" << boneCount << " segs=" << segs.size()
                                << " openSeg=" << openSeg << " hierarchyMode=" << (int)clip->hierarchyMode << "\n";
                            for (size_t s = 0; s < segs.size(); s++)
                                dbg << "  seg " << s << " hash=0x" << std::hex << segs[s].hash << std::dec
                                    << " [" << segs[s].startTime << "," << segs[s].endTime << "]\n";
                            if (openSeg != SIZE_MAX && openSeg < segs.size()) {
                                double st = segs[openSeg].startTime, en = segs[openSeg].endTime;
                                const double fracs[] = { 0.0, 0.1, 0.25, 0.5, 0.75, 1.0 };
                                for (double f : fracs) {
                                    ctrl->SetTime(static_cast<float>(st + f * (en - st)));
                                    auto m = ctrl->GetBoneMatrices();
                                    float mnx=1e9f,mny=1e9f,mnz=1e9f,mxx=-1e9f,mxy=-1e9f,mxz=-1e9f;
                                    float mnScale=1e9f, mxScale=-1e9f;
                                    for (size_t b = 0; b < m.size(); b++) {
                                        mnx=std::min(mnx,m[b]._41); mxx=std::max(mxx,m[b]._41);
                                        mny=std::min(mny,m[b]._42); mxy=std::max(mxy,m[b]._42);
                                        mnz=std::min(mnz,m[b]._43); mxz=std::max(mxz,m[b]._43);
                                        float sc=std::sqrt(m[b]._11*m[b]._11+m[b]._12*m[b]._12+m[b]._13*m[b]._13);
                                        mnScale=std::min(mnScale,sc); mxScale=std::max(mxScale,sc);
                                    }
                                    dbg << "  t=" << f << " bboxX[" << mnx << "," << mxx << "] Y[" << mny << ","
                                        << mxy << "] Z[" << mnz << "," << mxz << "] scale[" << mnScale << ","
                                        << mxScale << "]\n";
                                }

                                // Vertex-level bbox: transform each mesh vertex by its bone's
                                // matrix (single-bone skinning, row-vector) at bind (identity)
                                // vs built (end) pose. This is what actually renders, so it
                                // tells us whether the VISIBLE bridge grows/spans, unlike the
                                // all-bones bbox above (which includes unused bones).
                                const auto& geomModels = modelFilePtr->geometry_chunk.models;
                                ctrl->SetTime(static_cast<float>(en));
                                auto endM = ctrl->GetBoneMatrices();
                                float bnX0=1e9f,bnX1=-1e9f,bnY0=1e9f,bnY1=-1e9f,bnZ0=1e9f,bnZ1=-1e9f; // bind
                                float edX0=1e9f,edX1=-1e9f,edY0=1e9f,edY1=-1e9f,edZ0=1e9f,edZ1=-1e9f; // end
                                for (size_t j = 0; j < propMeshes.size(); j++) {
                                    AnimationPanelState::SubmeshBoneData bd;
                                    std::vector<uint32_t> vbg;
                                    if (j < geomModels.size()) {
                                        const auto& gm = geomModels[j];
                                        bd = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                        vbg.reserve(gm.vertices.size());
                                        for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                    }
                                    auto sv = AnimationPanelState::CreateSkinnedVertices(
                                        propMeshes[j], bd, vbg, boneCount, clip->hierarchyMode, j);
                                    for (auto& v : sv) {
                                        bnX0=std::min(bnX0,v.position.x); bnX1=std::max(bnX1,v.position.x);
                                        bnY0=std::min(bnY0,v.position.y); bnY1=std::max(bnY1,v.position.y);
                                        bnZ0=std::min(bnZ0,v.position.z); bnZ1=std::max(bnZ1,v.position.z);
                                        uint32_t bi = v.boneIndices[0];
                                        if (bi < endM.size()) {
                                            XMVECTOR p = XMVectorSet(v.position.x, v.position.y, v.position.z, 1.f);
                                            XMFLOAT3 o; XMStoreFloat3(&o, XMVector3Transform(p, XMLoadFloat4x4(&endM[bi])));
                                            edX0=std::min(edX0,o.x); edX1=std::max(edX1,o.x);
                                            edY0=std::min(edY0,o.y); edY1=std::max(edY1,o.y);
                                            edZ0=std::min(edZ0,o.z); edZ1=std::max(edZ1,o.z);
                                        }
                                    }
                                }
                                dbg << "  VERT bind bboxX[" << bnX0 << "," << bnX1 << "] Y[" << bnY0 << ","
                                    << bnY1 << "] Z[" << bnZ0 << "," << bnZ1 << "]\n";
                                dbg << "  VERT end  bboxX[" << edX0 << "," << edX1 << "] Y[" << edY0 << ","
                                    << edY1 << "] Z[" << edZ0 << "," << edZ1 << "]\n";
                            }
                        }
                    }

                    // The map file places these bridge props at a retracted position that does
                    // NOT span the canyon gap. Nudge the animated bridge along its length axis
                    // (model +X points toward the near/anchor cliff) so the built span lines up
                    // with the two edges. Applied only to the animated copy's world matrix; the
                    // static mesh (already added + hidden) keeps its original transform. Tune
                    // kBridgeShiftModelX to slide the bridge along its length.
                    {
                        const float kBridgeShiftModelX = -2800.0f;
                        DirectX::XMMATRIX shift = DirectX::XMMatrixTranslation(kBridgeShiftModelX, 0.0f, 0.0f);
                        for (auto& cb : perObjectCBs)
                        {
                            DirectX::XMMATRIX w = DirectX::XMLoadFloat4x4(&cb.world);
                            DirectX::XMStoreFloat4x4(&cb.world, shift * w);
                        }
                    }

                    // The .dat animation does NOT deform this mesh (all motion is in unused
                    // particle bones), and the geometry is already a full-length static bridge.
                    // So we procedurally scale it along its length axis from a near-end anchor:
                    // collapsed at the anchor until the vine-seed event, then extending to full
                    // length over ~1.5s (doorType 26).
                    SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                      propMeshes, perObjectCBs, meshIds,
                                      perMeshTexIds, pst, 0x303419C9, 2, kBridgeAnimHash);

                    auto& animProps = m_mapRenderer->GetAnimatedProps();
                    if (!animProps.empty())
                    {
                        auto& last = animProps.back();
                        last.doorType = 26;
                        last.openSegmentIndex  = SIZE_MAX;
                        last.closeSegmentIndex = SIZE_MAX;

                        // Compute the mesh's model-space bounds AND per-bone average X position
                        // (for arch curve). Use the loaded clip's hierarchyMode/boneCount.
                        float mnx=1e9f,mny=1e9f,mnz=1e9f,mxx=-1e9f,mxy=-1e9f,mxz=-1e9f;
                        std::unordered_map<uint32_t, std::pair<double,int>> boneSumX;
                        std::unordered_map<uint32_t, double> boneSumY;
                        std::unordered_map<uint32_t, int> boneSubmesh;
                        // Submesh 0 of 0x29FD is a DETACHED vine pod/plant sitting past the
                        // cliff edge (measured X[4066,4693], bones 31 & 77 only), separated
                        // from the bridge proper (X[754,3775]) by a ~290 unit gap. It must be
                        // excluded from both the grow span and the arch, otherwise the bridge
                        // end gets normalised to t=0.23 and lifted ~245 units off the cliff.
                        constexpr size_t kPodSubmesh = 0;
                        float brMinX = 1e9f, brMaxX = -1e9f;
                        std::string submeshReport;
                        if (last.clip)
                        {
                            const auto& geomModels = modelFilePtr->geometry_chunk.models;
                            size_t bc = last.clip->boneTracks.size();
                            for (size_t j = 0; j < propMeshes.size(); j++) {
                                AnimationPanelState::SubmeshBoneData bd;
                                std::vector<uint32_t> vbg;
                                if (j < geomModels.size()) {
                                    const auto& gm = geomModels[j];
                                    bd = AnimationPanelState::ExtractBoneData(gm.extra_data, gm.u0, gm.u1);
                                    vbg.reserve(gm.vertices.size());
                                    for (const auto& mv : gm.vertices) vbg.push_back(mv.group);
                                }
                                auto sv = AnimationPanelState::CreateSkinnedVertices(
                                    propMeshes[j], bd, vbg, bc, last.clip->hierarchyMode, j);
                                float sx0=1e9f,sy0=1e9f,sz0=1e9f,sx1=-1e9f,sy1=-1e9f,sz1=-1e9f;
                                for (auto& v : sv) {
                                    mnx=std::min(mnx,v.position.x); mxx=std::max(mxx,v.position.x);
                                    mny=std::min(mny,v.position.y); mxy=std::max(mxy,v.position.y);
                                    mnz=std::min(mnz,v.position.z); mxz=std::max(mxz,v.position.z);
                                    sx0=std::min(sx0,v.position.x); sx1=std::max(sx1,v.position.x);
                                    sy0=std::min(sy0,v.position.y); sy1=std::max(sy1,v.position.y);
                                    sz0=std::min(sz0,v.position.z); sz1=std::max(sz1,v.position.z);
                                    uint32_t bi = v.boneIndices[0];
                                    boneSumX[bi].first += v.position.x;
                                    boneSumX[bi].second++;
                                    boneSumY[bi] += v.position.y;
                                    boneSubmesh[bi] = static_cast<int>(j);
                                }
                                if (j != kPodSubmesh && !sv.empty()) {
                                    brMinX = std::min(brMinX, sx0);
                                    brMaxX = std::max(brMaxX, sx1);
                                }
                                submeshReport += "  submesh " + std::to_string(j)
                                    + " verts=" + std::to_string(sv.size())
                                    + " X[" + std::to_string(sx0) + "," + std::to_string(sx1)
                                    + "] Y[" + std::to_string(sy0) + "," + std::to_string(sy1)
                                    + "] Z[" + std::to_string(sz0) + "," + std::to_string(sz1) + "]\n";
                            }
                        }

                        // The bridge always runs along model X for this asset; use the bridge
                        // span (pod excluded) so the anchor sits where the deck meets the cliff
                        // (~3775) rather than at the pod's outer tip (~4692).
                        if (brMaxX <= brMinX) { brMinX = mnx; brMaxX = mxx; }
                        last.growAxis = 0;
                        last.growAnchor = DirectX::XMFLOAT3(brMaxX, mny, mnz);
                        last.proceduralGrow = ((brMaxX - brMinX) > 1.0f);
                        last.growProgress   = 0.f;
                        last.growDuration   = 5.0f;

                        // Per-bone normalized position along the bridge: 0 at the anchored
                        // (cliff) end, 1 at the far end, so sin(pi*t) gives zero lift at BOTH
                        // ends and peaks mid-span. Bones left at -1 are excluded from the grow
                        // and held at bind pose (the detached pod, plus unused bones).
                        {
                            float span = brMaxX - brMinX;
                            size_t bc = last.clip ? last.clip->boneTracks.size() : 0;
                            last.growBoneNormPos.assign(bc, -1.0f);
                            if (span > 1.0f) {
                                for (auto& [bone, sumCount] : boneSumX) {
                                    if (bone >= bc || sumCount.second <= 0)
                                        continue;
                                    auto sit = boneSubmesh.find(bone);
                                    if (sit != boneSubmesh.end() &&
                                        static_cast<size_t>(sit->second) == kPodSubmesh)
                                        continue;   // pod stays static
                                    float avgX = static_cast<float>(sumCount.first / sumCount.second);
                                    last.growBoneNormPos[bone] =
                                        std::clamp((brMaxX - avgX) / span, 0.0f, 1.0f);
                                }
                            }
                            // Deck is naturally flat (measured Y only 698..744 across the span),
                            // so the arch is fully synthetic. ~6% of the 3021-unit span.
                            last.growArchHeight = 180.0f;
                            // The asset's natural span (3021 model units, ~2730 world) overshoots
                            // the canyon gap. Trim it toward the anchored cliff end; the anchored
                            // end (and therefore kBridgeShiftModelX above) is unaffected.
                            last.growLengthScale = 0.85f;
                        }

                        // Submesh 0 is the detached vine pod and submesh 3 the end platforms;
                        // neither is wanted on screen. Hidden purely for rendering: the grow
                        // span above is still measured from the full geometry so the visible
                        // vines keep the position/length already tuned.
                        last.submeshVisibility.assign(propMeshes.size(), true);
                        for (size_t hid : { size_t(0), size_t(3) })
                            if (hid < last.submeshVisibility.size())
                                last.submeshVisibility[hid] = false;

                        // Each bridge grows on its own vine-seed event, so record this
                        // instance and let ResolveDruidBridges() give it a per-instance door
                        // type once the guild lords (the red/blue reference) are loaded.
                        if (!perObjectCBs.empty())
                        {
                            const auto& w = perObjectCBs[0].world;
                            m_druidBridgeCandidates.push_back(
                                { animProps.size() - 1,
                                  DirectX::XMFLOAT3(w._41, w._42, w._43),
                                  fileHash });
                        }

                        m_doorAnimPropCount++;

                        // Log mesh bounds + prop world position so we can verify the bridge's
                        // orientation across the gap.
                        std::ofstream dbg("door_debug.log", std::ios::app);
                        size_t podBones = 0;
                        for (float t : last.growBoneNormPos)
                            if (t < 0.f) podBones++;
                        dbg << "[VineGrow] prop " << i
                            << " bboxX[" << mnx << "," << mxx << "] Y[" << mny << "," << mxy
                            << "] Z[" << mnz << "," << mxz << "]\n";
                        dbg << "  bridgeX[" << brMinX << "," << brMaxX << "] anchorX="
                            << last.growAnchor.x << " arch=" << last.growArchHeight
                            << " lenScale=" << last.growLengthScale
                            << " finalLen=" << (brMaxX - brMinX) * last.growLengthScale
                            << " staticBones=" << podBones << "/"
                            << last.growBoneNormPos.size() << "\n";
                        dbg << submeshReport;
                        if (!perObjectCBs.empty()) {
                            const auto& w = perObjectCBs[0].world;
                            dbg << "  worldRow3 pos=(" << w._41 << "," << w._42 << "," << w._43 << ")"
                                << " row0=(" << w._11 << "," << w._12 << "," << w._13 << ")"
                                << " row2=(" << w._31 << "," << w._32 << "," << w._33 << ")\n";
                        }
                    }
                }

                // Imperial Isle doors
                if (m_replayCtx.datMapId == 0x28736)
                {
                    bool isImperialDoor =
                        fileHash == 0x2865D || fileHash == 0x2865B || fileHash == 0x28699;

                    if (isImperialDoor && fileHash != 0x28699)
                    {
                        // 0x2865B's gate leaf spans submeshes 0-2, but only 0 and 1 are
                        // skinned to the bone that slides (output 5); submesh 2 is authored
                        // on the static root, so without this it stays put while the rest
                        // of the leaf lifts.
                        std::unordered_map<size_t, uint32_t> boneOverride;
                        if (fileHash == 0x2865B)
                            boneOverride[2] = 5;

                        SetupAnimatedProp(i, *modelFilePtr, fileHash,
                                          propMeshes, perObjectCBs, meshIds,
                                          perMeshTexIds, pst, 0x303419C9, 2,
                                          0, boneOverride);

                        auto& animProps = m_mapRenderer->GetAnimatedProps();
                        if (!animProps.empty())
                        {
                            auto& last = animProps.back();
                            last.doorType = (fileHash == 0x2865B) ? 4 : 3;
                            last.openSegmentIndex  = SIZE_MAX;
                            last.closeSegmentIndex = SIZE_MAX;

                            // Submeshes 3 and 4 are not wanted on screen.
                            if (fileHash == 0x2865B)
                            {
                                last.submeshVisibility.assign(propMeshes.size(), true);
                                for (size_t hid : { size_t(3), size_t(4) })
                                    if (hid < last.submeshVisibility.size())
                                        last.submeshVisibility[hid] = false;
                            }

                            if (last.clip)
                            {
                                const auto& segs = last.clip->animationSegments;
                                for (size_t s = 0; s < segs.size(); s++)
                                {
                                    if (segs[s].hash == 0x303419C9) last.openSegmentIndex = s;
                                }
                                if (last.openSegmentIndex == SIZE_MAX) last.openSegmentIndex = 2;
                            }

                            last.controller->SetSegment(last.openSegmentIndex);
                            last.controller->SetTime(
                                static_cast<float>(last.clip->animationSegments[last.openSegmentIndex].startTime));
                            last.controller->SetLooping(false);
                            last.controller->Pause();

                            m_doorAnimPropCount++;
                            {
                                std::ofstream dbg("door_debug.log", std::ios::app);
                                dbg << "[DoorAnim] Imperial prop " << i
                                    << " door type " << static_cast<int>(last.doorType)
                                    << " (hash 0x" << std::hex << fileHash << std::dec << ")\n";
                            }
                        }
                    }
                    else if (fileHash == 0x28699)
                    {
                        // Inline animated prop creation with bone-locking for submeshes 0-5
                        auto* device = m_deviceResources->GetD3DDevice();
                        auto mit = m_hashIndex->find(static_cast<int>(fileHash));
                        if (device && mit != m_hashIndex->end() && !mit->second.empty())
                        {
                            int mftIndex = mit->second.at(0);
                            uint8_t* animFileData = m_datManager->read_file(mftIndex);
                            if (animFileData)
                            {
                                size_t animFileSize = m_datManager->get_MFT()[mftIndex].uncompressedSize;
                                auto clipOpt = GW::Parsers::ParseAnimationFromFile(animFileData, animFileSize);
                                delete[] animFileData;

                                if (clipOpt && clipOpt->IsValid())
                                {
                                    auto clip = std::make_shared<GW::Animation::AnimationClip>(std::move(*clipOpt));
                                    clip->BuildAnimationGroups();

                                    const auto& segments = clip->animationSegments;
                                    if (segments.size() >= 2)
                                    {
                                        size_t openSeg = SIZE_MAX;
                                        for (size_t s = 0; s < segments.size(); s++)
                                        {
                                            if (segments[s].hash == 0x303419C9) openSeg = s;
                                        }
                                        if (openSeg == SIZE_MAX) openSeg = 2;

                                        auto controller = std::make_shared<GW::Animation::AnimationController>();
                                        controller->Initialize(clip);
                                        controller->SetPlaybackMode(GW::Animation::PlaybackMode::SegmentLoop);
                                        controller->SetSegment(openSeg);
                                        controller->SetLooping(false);
                                        controller->SetPlaybackSpeed(100000.0f);
                                        controller->SetTime(static_cast<float>(segments[openSeg].startTime));
                                        controller->Pause();

                                        const auto& geomModels = modelFilePtr->geometry_chunk.models;
                                        size_t boneCount = clip->boneTracks.size();

                                        // First pass: build skinned verts for all submeshes
                                        // and find the center X of panel vertices (submeshes 6-7)
                                        struct SubmeshSkinData {
                                            std::vector<SkinnedGWVertex> verts;
                                        };
                                        std::vector<SubmeshSkinData> allSkinData(propMeshes.size());

                                        float panelMinX =  FLT_MAX, panelMaxX = -FLT_MAX;
                                        float panelMinZ =  FLT_MAX, panelMaxZ = -FLT_MAX;

                                        for (size_t j = 0; j < propMeshes.size(); j++)
                                        {
                                            const auto& mesh = propMeshes[j];
                                            AnimationPanelState::SubmeshBoneData boneData;
                                            std::vector<uint32_t> vertexBoneGroups;
                                            if (j < geomModels.size())
                                            {
                                                const auto& geomModel = geomModels[j];
                                                boneData = AnimationPanelState::ExtractBoneData(
                                                    geomModel.extra_data, geomModel.u0, geomModel.u1);
                                                vertexBoneGroups.reserve(geomModel.vertices.size());
                                                for (const auto& mv : geomModel.vertices)
                                                    vertexBoneGroups.push_back(mv.group);
                                            }

                                            allSkinData[j].verts = AnimationPanelState::CreateSkinnedVertices(
                                                mesh, boneData, vertexBoneGroups, boneCount,
                                                clip->hierarchyMode, j);

                                            if (j >= 6)
                                            {
                                                for (const auto& sv : allSkinData[j].verts)
                                                {
                                                    panelMinX = std::min(panelMinX, sv.position.x);
                                                    panelMaxX = std::max(panelMaxX, sv.position.x);
                                                    panelMinZ = std::min(panelMinZ, sv.position.z);
                                                    panelMaxZ = std::max(panelMaxZ, sv.position.z);
                                                }
                                            }
                                        }

                                        float extentX = panelMaxX - panelMinX;
                                        float extentZ = panelMaxZ - panelMinZ;
                                        bool splitOnX = (extentX >= extentZ);
                                        float splitCenter = splitOnX
                                            ? (panelMinX + panelMaxX) * 0.5f
                                            : (panelMinZ + panelMaxZ) * 0.5f;

                                        // Debug log to file
                                        {
                                            std::ofstream dbg("door_debug.log", std::ios::app);
                                            dbg << "\n=== 0x28699 prop " << i << " ===\n";
                                            dbg << "boneCount=" << boneCount
                                                << "  outputBoneCount=" << clip->GetOutputBoneCount()
                                                << "  hierarchyMode=" << static_cast<int>(clip->hierarchyMode) << "\n";
                                            dbg << "panelX=[" << panelMinX << ", " << panelMaxX
                                                << "]  panelZ=[" << panelMinZ << ", " << panelMaxZ << "]\n";
                                            dbg << "splitAxis=" << (splitOnX ? "X" : "Z")
                                                << "  splitCenter=" << splitCenter << "\n";

                                            dbg << "  -- Bone bind positions (basePosition) --\n";
                                            for (size_t b = 0; b < boneCount; b++)
                                            {
                                                const auto& bp = clip->boneTracks[b].basePosition;
                                                int32_t parent = (b < clip->boneParents.size()) ? clip->boneParents[b] : -1;
                                                dbg << "  bone " << b << " : pos=("
                                                    << bp.x << ", " << bp.y << ", " << bp.z
                                                    << ") parent=" << parent << "\n";
                                            }

                                            dbg << "  -- Bone skinning matrices at segment start (closed) --\n";
                                            const auto& matrices = controller->GetBoneMatrices();
                                            for (size_t b = 0; b < std::min(matrices.size(), (size_t)10); b++)
                                            {
                                                const auto& m = matrices[b];
                                                dbg << "  bone " << b << " 4x4:\n";
                                                dbg << "    [" << m._11 << ", " << m._12 << ", " << m._13 << ", " << m._14 << "]\n";
                                                dbg << "    [" << m._21 << ", " << m._22 << ", " << m._23 << ", " << m._24 << "]\n";
                                                dbg << "    [" << m._31 << ", " << m._32 << ", " << m._33 << ", " << m._34 << "]\n";
                                                dbg << "    [" << m._41 << ", " << m._42 << ", " << m._43 << ", " << m._44 << "]\n";
                                            }

                                            // Also evaluate at segment end (open state)
                                            controller->SetTime(static_cast<float>(segments[openSeg].endTime));
                                            const auto& openMatrices = controller->GetBoneMatrices();
                                            dbg << "  -- Bone skinning matrices at segment end (open) --\n";
                                            for (size_t b = 0; b < std::min(openMatrices.size(), (size_t)10); b++)
                                            {
                                                const auto& m = openMatrices[b];
                                                dbg << "  bone " << b << " 4x4:\n";
                                                dbg << "    [" << m._11 << ", " << m._12 << ", " << m._13 << ", " << m._14 << "]\n";
                                                dbg << "    [" << m._21 << ", " << m._22 << ", " << m._23 << ", " << m._24 << "]\n";
                                                dbg << "    [" << m._31 << ", " << m._32 << ", " << m._33 << ", " << m._34 << "]\n";
                                                dbg << "    [" << m._41 << ", " << m._42 << ", " << m._43 << ", " << m._44 << "]\n";
                                            }
                                            // Reset back to start
                                            controller->SetTime(static_cast<float>(segments[openSeg].startTime));

                                            for (size_t j = 0; j < allSkinData.size(); j++)
                                            {
                                                std::set<uint32_t> uniqueBones;
                                                for (const auto& sv : allSkinData[j].verts)
                                                    uniqueBones.insert(sv.boneIndices[0]);
                                                std::string boneList;
                                                for (uint32_t b : uniqueBones)
                                                    boneList += std::to_string(b) + " ";
                                                dbg << "  submesh " << j << " : "
                                                    << allSkinData[j].verts.size() << " verts, bones: [" << boneList << "]\n";
                                            }
                                        }

                                        // Second pass: apply bone overrides and create meshes
                                        std::vector<std::shared_ptr<AnimatedMeshInstance>> animatedMeshes;
                                        int rightCount = 0, leftCount = 0;
                                        for (size_t j = 0; j < propMeshes.size(); j++)
                                        {
                                            auto& skinnedVerts = allSkinData[j].verts;
                                            std::vector<uint32_t> meshIndices = propMeshes[j].indices;

                                            if (j <= 5)
                                            {
                                                for (auto& sv : skinnedVerts)
                                                    sv.SetSingleBone(static_cast<uint32_t>(boneCount));
                                            }
                                            else
                                            {
                                                size_t numTris = meshIndices.size() / 3;

                                                std::vector<bool> triIsLeft(numTris);
                                                for (size_t t = 0; t < numTris; t++)
                                                {
                                                    uint32_t i0 = meshIndices[t*3], i1 = meshIndices[t*3+1], i2 = meshIndices[t*3+2];
                                                    float centroid = splitOnX
                                                        ? (skinnedVerts[i0].position.x + skinnedVerts[i1].position.x + skinnedVerts[i2].position.x) / 3.0f
                                                        : (skinnedVerts[i0].position.z + skinnedVerts[i1].position.z + skinnedVerts[i2].position.z) / 3.0f;
                                                    triIsLeft[t] = (centroid <= splitCenter);
                                                }

                                                enum VertSide : uint8_t { NONE=0, RIGHT_ONLY=1, LEFT_ONLY=2, SHARED=3 };
                                                std::vector<uint8_t> vertSide(skinnedVerts.size(), NONE);
                                                for (size_t t = 0; t < numTris; t++)
                                                {
                                                    uint8_t side = triIsLeft[t] ? LEFT_ONLY : RIGHT_ONLY;
                                                    vertSide[meshIndices[t*3]]   |= side;
                                                    vertSide[meshIndices[t*3+1]] |= side;
                                                    vertSide[meshIndices[t*3+2]] |= side;
                                                }

                                                std::unordered_map<uint32_t, uint32_t> leftCopyMap;
                                                size_t origSize = skinnedVerts.size();
                                                for (uint32_t v = 0; v < static_cast<uint32_t>(origSize); v++)
                                                {
                                                    if (vertSide[v] == SHARED)
                                                    {
                                                        uint32_t newIdx = static_cast<uint32_t>(skinnedVerts.size());
                                                        skinnedVerts.push_back(skinnedVerts[v]);
                                                        leftCopyMap[v] = newIdx;
                                                    }
                                                }

                                                for (size_t t = 0; t < numTris; t++)
                                                {
                                                    if (triIsLeft[t])
                                                    {
                                                        for (int k = 0; k < 3; k++)
                                                        {
                                                            auto it = leftCopyMap.find(meshIndices[t*3+k]);
                                                            if (it != leftCopyMap.end())
                                                                meshIndices[t*3+k] = it->second;
                                                        }
                                                    }
                                                }

                                                for (uint32_t v = 0; v < static_cast<uint32_t>(skinnedVerts.size()); v++)
                                                {
                                                    bool isLeft = false;
                                                    if (v < origSize)
                                                        isLeft = (vertSide[v] == LEFT_ONLY);
                                                    else
                                                        isLeft = true;

                                                    if (isLeft)
                                                    {
                                                        uint32_t origBone = skinnedVerts[v].boneIndices[0];
                                                        if (origBone == 0 || origBone == 7)
                                                            skinnedVerts[v].SetSingleBone(9);
                                                        else if (origBone == 8)
                                                            skinnedVerts[v].SetSingleBone(11);
                                                        else
                                                            skinnedVerts[v].SetSingleBone(9);
                                                        leftCount++;
                                                    }
                                                    else
                                                    {
                                                        uint32_t origBone = skinnedVerts[v].boneIndices[0];
                                                        if (origBone == 7)
                                                            skinnedVerts[v].SetSingleBone(0);
                                                        rightCount++;
                                                    }
                                                }
                                            }

                                            auto animMesh = std::make_shared<AnimatedMeshInstance>(
                                                device, skinnedVerts, meshIndices, static_cast<int>(j));

                                            if (j < perMeshTexIds.size())
                                            {
                                                auto texSRVs = m_mapRenderer->GetTextureManager()->GetTextures(perMeshTexIds[j]);
                                                animMesh->SetTextures(texSRVs, 3);
                                            }

                                            animMesh->SetPerObjectData(perObjectCBs[j]);
                                            animatedMeshes.push_back(std::move(animMesh));
                                        }

                                        {
                                            std::ofstream dbg("door_debug.log", std::ios::app);
                                            dbg << "  panel triangle-split: leftVerts=" << leftCount
                                                << " rightVerts=" << rightCount << "\n";
                                            for (size_t j = 6; j < allSkinData.size(); j++)
                                            {
                                                std::map<uint32_t, int> boneCounts;
                                                for (const auto& sv : allSkinData[j].verts)
                                                    boneCounts[sv.boneIndices[0]]++;
                                                std::string detail;
                                                for (const auto& [b, c] : boneCounts)
                                                    detail += "bone" + std::to_string(b) + "=" + std::to_string(c) + " ";
                                                dbg << "  submesh " << j << " verts=" << allSkinData[j].verts.size()
                                                    << " after remap: " << detail << "\n";
                                            }
                                        }

                                        MapAnimatedProp prop;
                                        prop.controller     = controller;
                                        prop.clip           = clip;
                                        prop.meshes         = std::move(animatedMeshes);
                                        prop.perObjectCBs   = perObjectCBs;
                                        prop.staticMeshIds  = meshIds;
                                        prop.pixelShaderType = pst;
                                        prop.doorType        = 4;
                                        prop.openSegmentIndex  = openSeg;
                                        prop.closeSegmentIndex = SIZE_MAX;
                                        prop.mirrorBonePairs = {{0, 9}, {8, 11}};
                                        prop.doubleSided = true;

                                        m_mapRenderer->AddAnimatedProp(std::move(prop));
                                        m_doorAnimPropCount++;
                                        {
                                            std::ofstream dbg("door_debug.log", std::ios::app);
                                            dbg << "[DoorAnim] Imperial prop " << i
                                                << " door 0x28699 type 4 (position-split panels, mirror bone 0->9)\n";
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            for (int mid : meshIds)
                m_meshIdToPropIndex[mid] = static_cast<uint32_t>(i);

            auto& bl = AssetBlacklist::Get();
            uint32_t propIdx = static_cast<uint32_t>(i);

            if (bl.IsHidden(propIdx))
            {
                for (int mid : meshIds)
                    map_renderer->GetMeshManager()->SetMeshShouldRender(mid, false);
            }

            if (bl.HasAlphaOverride(propIdx))
            {
                float alpha = bl.GetAlpha(propIdx);
                for (int mid : meshIds)
                {
                    auto data = map_renderer->GetMeshManager()->GetMeshPerObjectData(mid);
                    if (data.has_value()) {
                        auto updated = data.value();
                        updated.mesh_alpha = alpha;
                        map_renderer->GetMeshManager()->UpdateMeshPerObjectData(mid, updated);
                    }
                }
            }
        } while (false);

        if (processed >= kPropPlaceBatchSize) {
            auto elapsed = std::chrono::duration<float, std::milli>(LoadClock::now() - frameStart).count();
            if (elapsed > kLoadFrameBudgetMs)
                break;
        }
    }

    if (total > 0) {
        float propRange = m_useAgentModels ? 0.60f : 0.70f;
        m_loadProgress = 0.30f + propRange * (static_cast<float>(m_propPlaceIndex) / total);
    }

    if (m_propPlaceIndex >= total)
    {
        if (!m_loadTiming.placePropsLogged) {
            m_loadTiming.placePropSec = std::chrono::duration<double>(LoadClock::now() - m_phaseStartTime).count();
            OutputDebugStringA(std::format("[ReplayLoad] PlaceProps: {:.3f}s\n", m_loadTiming.placePropSec).c_str());

            if (m_replayCtx.datMapId == 0x28784 || m_replayCtx.datMapId == 0x28736)
            {
                const char* mapLabel = (m_replayCtx.datMapId == 0x28784)
                    ? "Isle of Meditation" : "Imperial Isle";
                OutputDebugStringA(std::format(
                    "[DoorAnim] {}: {} door animated props created\n",
                    mapLabel, m_doorAnimPropCount).c_str());

                std::unordered_map<uint32_t, int> hashCounts;
                for (size_t h = 0; h < m_propModelFileHashes.size(); h++)
                    hashCounts[m_propModelFileHashes[h]]++;
                for (const auto& [hash, count] : hashCounts)
                    OutputDebugStringA(std::format(
                        "[DoorAnim]   model hash 0x{:X} x{}\n", hash, count).c_str());
            }

            m_loadTiming.placePropsLogged = true;
        }

        // Fire-and-forget: start async agent model loading, but don't block.
        // The background thread will continue during FadingOut and Ready phases.
        if (m_useAgentModels && !m_agentModelsLoaded && !m_agentModelsLoading) {
            if (m_agentsClassified)
                LoadAgentModelsAsync();
        }

        m_replayCtx.mapLoaded = true;
        m_loadProgress = 1.0f;
        m_loadingPhase = LoadingPhase::FadingOut;

        if (m_totalLoadTimerStarted) {
            m_loadTiming.totalSec = std::chrono::duration<double>(LoadClock::now() - m_totalLoadStartTime).count();
            OutputDebugStringA(std::format(
                "[ReplayLoad] TOTAL: {:.3f}s  (validate={:.3f} init={:.3f} propModel={:.3f} "
                "placeProps={:.3f})\n",
                m_loadTiming.totalSec,
                m_loadTiming.validateSec, m_loadTiming.initSec,
                m_loadTiming.propModelSec, m_loadTiming.placePropSec).c_str());
        }

        SetWindowTextW(m_hwnd, m_liveMode ? L"Trials - DEV Test Arena (developer)" : BuildWindowTitle(m_matchMeta).c_str());
    }
}

// ---------------------------------------------------------------------------
// Tick / Update / Render
// ---------------------------------------------------------------------------

void ReplayWindow::Tick()
{
    if (!m_alive) return;

    // A live window has no files to parse: its source writes the match once the map is in.
    if (m_liveMode)
        LiveSeedIfReady();

    // Poll async agent snapshot parsing
    PollAgentParseCompletion(m_replayCtx);

    // Poll async StoC event parsing
    PollStoCParseCompletion(m_replayCtx);

    // Once both parsers are done, consolidate maxReplayTime from all sources
    if (m_replayCtx.agentsLoaded && m_replayCtx.stocLoaded && !m_replayTimeConsolidated)
    {
        m_replayTimeConsolidated = true;

        float maxT = m_replayCtx.maxReplayTime;

        // Official match end from infos.json
        if (m_matchMeta.match_end_time_ms > 0)
            maxT = std::max(maxT, m_matchMeta.match_end_time_ms / 1000.f);

        // Max StoC event timestamps
        auto& sd = m_replayCtx.stocData;
        if (!sd.combat.empty())
            maxT = std::max(maxT, sd.combat.back().time);
        if (!sd.skill.empty())
            maxT = std::max(maxT, sd.skill.back().time);
        if (!sd.attackSkill.empty())
            maxT = std::max(maxT, sd.attackSkill.back().time);
        if (!sd.lordDamage.empty())
            maxT = std::max(maxT, sd.lordDamage.back().time);
        if (!sd.jumbo.empty())
            maxT = std::max(maxT, sd.jumbo.back().time);

        m_replayCtx.maxReplayTime = maxT;

        // Compute display offset so displayed time matches match_duration
        // (match_duration excludes the ~60s GvG grace period)
        m_displayTimeOffset = 0.f;
        if (!m_matchMeta.match_duration.empty())
        {
            float displayDur = 0.f;
            int mm = 0, ss = 0;
            if (sscanf(m_matchMeta.match_duration.c_str(), "%d:%d", &mm, &ss) == 2)
                displayDur = static_cast<float>(mm * 60 + ss);
            if (displayDur > 0.f && maxT > displayDur)
                m_displayTimeOffset = maxT - displayDur;
        }
    }

    // Once both agents and StoC are loaded, split recycled agent IDs and classify
    if (m_replayCtx.agentsLoaded && m_replayCtx.stocLoaded
        && !m_agentsClassified && !m_replayCtx.agents.empty())
    {
        m_flagItems.Build(m_replayCtx.stocData.flagEvents.items, m_replayCtx.mapId);

        // Build set of flag agent IDs to skip during splitting (flags are handled
        // by FlagTimelineBuilder via StoC events, not by agent incarnation tracking).
        // Only agents that are a flag for their whole recorded life qualify: the
        // server hands the same agent id to a flag and then to a repair kit, and
        // leaving those joined hides the kit and drags the flag to the kit's spot.
        // It hands it to spirits and minions too, which carry no item id but a model
        // id: kept joined, they are classified as the flag and never drawn.
        std::unordered_set<int> flagAgentSkipIds;
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            if (ard.snapshots.empty()) continue;
            if (ard.snapshots.front().item_id == 0) continue;

            bool flagThroughout = true;
            for (auto& s : ard.snapshots)
            {
                if (s.item_id == 0)
                {
                    if (s.model_id == 0) continue;   // gap between incarnations
                    flagThroughout = false;          // a living agent took the id
                    break;
                }
                if (m_flagItems.IsFlagAt(s.item_id, s.time)) continue;
                flagThroughout = false;
                break;
            }
            if (flagThroughout) flagAgentSkipIds.insert(id);
        }
        SplitRecycledAgents(m_replayCtx.agents, m_replayCtx.stocData.lifecycle, &flagAgentSkipIds);

        // [GIFT] Parting Gift (December): find the Gifts of Battle now, while the lifecycle still names
        // each item's original agent, and register when each one existed, so that from here on no
        // classification takes a gift for the map's own bundle or for a team flag.
        m_giftTimelines.clear();
        if (MatchFlux() == AttributeModel::Flux::PartingGift)
        {
            FlagTimelineBuilder::GiftInput gi;
            gi.agents     = &m_replayCtx.agents;
            gi.lifecycle  = &m_replayCtx.stocData.lifecycle;
            gi.flagEvents = &m_replayCtx.stocData.flagEvents;
            gi.equipment  = &m_replayCtx.stocData.equipment;
            m_giftTimelines = FlagTimelineBuilder::BuildGifts(gi);
            m_flagItems.SetGifts(FlagTimelineBuilder::GiftWindows(m_giftTimelines));
            RunLog::Line("gifts: %zu Gift of Battle(s) in this Parting Gift match", m_giftTimelines.size());
        }

        // Build incarnation reverse map before classification so we can remap events
        m_incarnationMap.clear();
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            if (ard.originalAgentId >= 0)
                m_incarnationMap[ard.originalAgentId].push_back(id);
        }

        // Remap lifecycle events from original agent_ids to synthetic incarnations
        for (auto& ev : m_replayCtx.stocData.lifecycle)
        {
            int resolved = ResolveAgentAtTime(ev.agent_id, ev.time);
            if (resolved != ev.agent_id)
                ev.agent_id = resolved;
        }

        ClassifyAgents(m_replayCtx.agents, m_matchMeta, m_replayCtx.mapId, &m_flagItems);

        m_sortedAgentIds.reserve(m_replayCtx.agents.size());
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            m_sortedAgentIds.push_back(id);
            switch (ard.type) {
            case AgentType::Player:  m_playerIds.push_back(id);  break;
            case AgentType::NPC:     m_npcIds.push_back(id);     break;
            case AgentType::Gadget:            m_gadgetIds.push_back(id);  break;
            case AgentType::ObeliskFlagStand: m_gadgetIds.push_back(id);  break;
            case AgentType::Flag:              m_flagIds.push_back(id);    break;
            case AgentType::Spirit:            m_spiritIds.push_back(id);  break;
            case AgentType::Item:              m_itemIds.push_back(id);    break;
            default:                           m_unknownIds.push_back(id);  break;
            }
        }
        std::sort(m_sortedAgentIds.begin(), m_sortedAgentIds.end());
        std::sort(m_playerIds.begin(),  m_playerIds.end());
        std::sort(m_npcIds.begin(),     m_npcIds.end());
        std::sort(m_gadgetIds.begin(),  m_gadgetIds.end());
        std::sort(m_flagIds.begin(),    m_flagIds.end());
        std::sort(m_spiritIds.begin(),  m_spiritIds.end());
        std::sort(m_itemIds.begin(),    m_itemIds.end());
        std::sort(m_unknownIds.begin(), m_unknownIds.end());

        // Non-player agents (spirits, minions, pets, NPCs) are keyed by agent id in infos.json's
        // OTHER lists, and their level is what the summon-level ruler reads.
        for (auto& [partyId, party] : m_matchMeta.parties)
            for (auto& pm : party.others)
            {
                auto oit = m_replayCtx.agents.find(pm.id);
                if (oit != m_replayCtx.agents.end() && pm.level > 0)
                    oit->second.playerLevel = pm.level;
            }

        // Build modelId -> PlayerMeta* lookup for player metadata
        std::unordered_map<uint32_t, const PlayerMeta*> modelToPlayer;
        for (auto& [partyId, party] : m_matchMeta.parties)
            for (auto& p : party.players)
                modelToPlayer[static_cast<uint32_t>(p.model_id)] = &p;

        auto ProfShort = [](int id) -> const char* {
            switch (id) {
            case 1: return "W"; case 2: return "R"; case 3: return "Mo";
            case 4: return "N"; case 5: return "Me"; case 6: return "E";
            case 7: return "A"; case 8: return "Rt"; case 9: return "P";
            case 10: return "D"; default: return "?";
            }
        };

        for (int id : m_playerIds)
        {
            auto& ard = m_replayCtx.agents[id];
            auto it = modelToPlayer.find(ard.modelId);
            if (it != modelToPlayer.end())
            {
                const PlayerMeta* pm = it->second;
                ard.playerNumber  = pm->player_number;
                ard.primaryProf   = pm->primary;
                ard.secondaryProf = pm->secondary;
                ard.playerLevel   = pm->level;
                ard.isFemale      = (pm->gender == "Female");

                char buf[256];
                // A live match (Trials) knows a character with no secondary: "Mo20", not "Mo/?20".
                if (m_liveMode && pm->secondary <= 0)
                    snprintf(buf, sizeof(buf), "%s%d %s", ProfShort(pm->primary), pm->level, ard.playerName.c_str());
                else
                    snprintf(buf, sizeof(buf), "%s/%s%d %s",
                             ProfShort(pm->primary), ProfShort(pm->secondary),
                             pm->level, ard.playerName.c_str());
                ard.partyBarLabel = buf;
            }
            else
            {
                ard.partyBarLabel = ard.playerName;
            }

            if (ard.teamId == 1)
                m_team1PlayerIds.push_back(id);
            else if (ard.teamId == 2)
                m_team2PlayerIds.push_back(id);
        }

        auto sortByPlayerNum = [&](std::vector<int>& ids) {
            std::sort(ids.begin(), ids.end(), [&](int a, int b) {
                return m_replayCtx.agents[a].playerNumber
                     < m_replayCtx.agents[b].playerNumber;
            });
        };
        sortByPlayerNum(m_team1PlayerIds);
        sortByPlayerNum(m_team2PlayerIds);

        // Parse guild tags from folder name: "..._[tag1]vs[tag2]"
        {
            const auto& fn = m_matchMeta.folder_name;
            auto vs = fn.find("]vs[");
            if (vs != std::string::npos) {
                auto open1 = fn.rfind('[', vs);
                auto close2 = fn.find(']', vs + 4);
                if (open1 != std::string::npos && close2 != std::string::npos) {
                    m_folderTag1 = fn.substr(open1 + 1, vs - open1 - 1);
                    m_folderTag2 = fn.substr(vs + 4, close2 - (vs + 4));
                }
            }
        }

        // Find guild by tag (from folder name)
        auto FindGuildByTag = [&](const std::string& tag) -> const GuildMeta* {
            if (tag.empty()) return nullptr;
            for (const auto& [id, gm] : m_matchMeta.guilds)
                if (gm.tag == tag) return &gm;
            return nullptr;
        };

        // Build guild header strings
        // Prefer folder-name tags (authoritative from GW match list) over
        // the majority-of-players heuristic which fails when guests outnumber
        // the home guild's own members.
        auto BuildGuildHeader = [&](const std::string& partyId, const std::string& folderTag) -> std::string {
            // Try folder-name tag first
            auto* fg = FindGuildByTag(folderTag);
            if (fg) return fg->name + " [" + fg->tag + "]";

            // Fallback: majority heuristic
            auto pit = m_matchMeta.parties.find(partyId);
            if (pit == m_matchMeta.parties.end()) return "Unknown";
            std::map<int, int> guildCounts;
            for (auto& p : pit->second.players)
                if (p.guild_id > 0) guildCounts[p.guild_id]++;
            int bestGuildId = 0, bestCount = 0;
            for (auto& [gid, cnt] : guildCounts)
                if (cnt > bestCount) { bestGuildId = gid; bestCount = cnt; }
            if (bestGuildId == 0) return "Unknown";
            auto git = m_matchMeta.guilds.find(std::to_string(bestGuildId));
            if (git != m_matchMeta.guilds.end())
                return git->second.name + " [" + git->second.tag + "]";
            return "Unknown";
        };
        m_team1GuildHeader = BuildGuildHeader("1", m_folderTag1);
        m_team2GuildHeader = BuildGuildHeader("2", m_folderTag2);

        // Build NPC + Spirit team lists for Allies section
        // A pet belongs to the party the way the guild NPCs do, so it sits under them and
        // above the spirits, which come and go.
        auto NpcSortOrder = [](const AgentReplayData& a) -> int {
            const std::string& cat = a.categoryName;
            if (cat == "Guild Lord")    return 0;
            if (cat == "Bodyguard")     return 1;
            if (cat == "Knight")        return 2;
            if (cat == "Archer")        return 3;
            if (cat == "Footman")       return 4;
            if (IsPetModelId(a.modelId)) return 5;
            return 6; // Spirits, other NPCs
        };

        m_team1PartyIds = m_team1PlayerIds;
        m_team2PartyIds = m_team2PlayerIds;
        for (int id : m_npcIds)
        {
            auto& ard = m_replayCtx.agents[id];
            ard.partyBarLabel = ard.categoryName;
            const bool henchman = IsHenchmanAgent(ard);
            auto& list = ard.teamId == 1 ? (henchman ? m_team1PartyIds : m_team1NpcIds)
                                         : (henchman ? m_team2PartyIds : m_team2NpcIds);
            if (ard.teamId == 1 || ard.teamId == 2) list.push_back(id);
        }
        for (int id : m_spiritIds)
        {
            auto& ard = m_replayCtx.agents[id];
            ard.partyBarLabel = ard.categoryName;
            if (ard.teamId == 1)      m_team1NpcIds.push_back(id);
            else if (ard.teamId == 2) m_team2NpcIds.push_back(id);
        }

        auto sortNpcs = [&](std::vector<int>& ids) {
            std::sort(ids.begin(), ids.end(), [&](int a, int b) {
                auto& aa = m_replayCtx.agents[a];
                auto& bb = m_replayCtx.agents[b];
                int oa = NpcSortOrder(aa);
                int ob = NpcSortOrder(bb);
                if (oa != ob) return oa < ob;
                return aa.agent_id < bb.agent_id;
            });
        };
        sortNpcs(m_team1NpcIds);
        sortNpcs(m_team2NpcIds);

        // Isle of Wurms: South Health Shrine gadget + CAPTURED_SHRINE jumbo timeline
        m_wurmsSouthShrineAgentId = -1;
        m_wurmsShrineCaptureEvents.clear();
        m_wurmsShrineSamples.clear();
        if (IsIsleOfWurmsMap(m_replayCtx.mapId))
        {
            for (int gid : m_gadgetIds)
            {
                auto itg = m_replayCtx.agents.find(gid);
                if (itg == m_replayCtx.agents.end()) continue;
                const auto& gard = itg->second;
                if (gard.snapshots.empty()) continue;
                const uint32_t gd = gard.snapshots.front().gadget_id;
                if (gd == 5988u || gard.categoryName == "Southern Health Shrine")
                {
                    m_wurmsSouthShrineAgentId = gid;
                    break;
                }
            }
            if (m_replayCtx.stocLoaded)
            {
                for (auto& jev : m_replayCtx.stocData.jumbo)
                {
                    if (jev.message == "CAPTURED_SHRINE")
                    {
                        int tm = 0;
                        if (jev.party_value == 1635021873) tm = 1;
                        else if (jev.party_value == 1635021874) tm = 2;
                        if (tm != 0)
                            m_wurmsShrineCaptureEvents.push_back({ jev.time, tm });
                    }
                    else if (jev.message == "NEUTRALIZED_SHRINE")
                    {
                        m_wurmsShrineCaptureEvents.push_back({ jev.time, 0 });
                    }
                }
                std::sort(m_wurmsShrineCaptureEvents.begin(), m_wurmsShrineCaptureEvents.end(),
                          [](const std::pair<float, int>& a, const std::pair<float, int>& b) {
                              return a.first < b.first;
                          });
            }
            PrecomputeShrineTimeline();
        }

        // Pre-compute display labels and team lookup once, at classification time.
        for (auto& [agentId, ard] : m_replayCtx.agents)
        {
            ard.cachedLabel = GetAgentLabel(ard);
            // Frozen Isle: the "Gate lever" gadgets are gate locks; relabel for this map only.
            // (categoryName is left unchanged so gold-dot / special-gadget styling still applies.)
            if (m_replayCtx.datMapId == 0x1F265 && ard.cachedLabel == "Gate lever")
                ard.cachedLabel = "Gate Lock";
            // Warrior's Isle: these levers fire the catapults and open no gate.
            else if (m_replayCtx.mapId == kWarriorsIsleMapId && ard.cachedLabel == "Gate lever")
                ard.cachedLabel = "Lever";
            m_agentTeams[agentId] = ard.teamId;
        }

        m_agentsClassified = true;
        LoadAutoCamSettings();
    }

    // Once both agents and StoC data are loaded, distribute MOVE_TO_POINT
    // events from the global StoC list into per-agent moveEvents vectors.
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_moveEventsBuilt)
    {
        for (auto& ev : m_replayCtx.stocData.agentMovement)
        {
            int resolvedId = ResolveAgentAtTime(ev.agent_id, ev.time);
            auto it = m_replayCtx.agents.find(resolvedId);
            if (it != m_replayCtx.agents.end())
            {
                it->second.moveEvents.push_back(
                    MoveToPointEvent{ ev.time, ev.x, ev.y });
            }
        }
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            std::sort(ard.moveEvents.begin(), ard.moveEvents.end(),
                      [](const MoveToPointEvent& a, const MoveToPointEvent& b) {
                          return a.time < b.time;
                      });
        }
        m_moveEventsBuilt = true;
    }

    // Distribute model (appearance) changes into per-agent timelines, so the renderer can swap
    // a transformed player to their avatar model. The recorder emits a MODEL_INIT baseline per
    // player, so an agent with a timeline but no avatar in it is known to have stayed in their
    // own skin - which is not the same as a recording that never tracked models at all.
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_modelChangesBuilt)
    {
        for (auto& ev : m_replayCtx.stocData.modelEvents)
        {
            int resolvedId = ResolveAgentAtTime(ev.agent_id, ev.time);
            auto it = m_replayCtx.agents.find(resolvedId);
            if (it != m_replayCtx.agents.end())
                it->second.modelChanges.push_back(ev);
        }
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            auto& changes = ard.modelChanges;
            std::stable_sort(changes.begin(), changes.end(),
                             [](const ModelChangeEvent& a, const ModelChangeEvent& b) {
                                 return a.time < b.time;
                             });
            // A MODEL_INIT baseline repeats the model the previous line already reported
            // whenever an agent id is reused or a new instance loads. Collapsing the repeats
            // keeps the step lookup to the entries that actually change the model.
            changes.erase(std::unique(changes.begin(), changes.end(),
                                      [](const ModelChangeEvent& a, const ModelChangeEvent& b) {
                                          return a.modelId == b.modelId;
                                      }),
                          changes.end());
        }
        m_modelChangesBuilt = true;
    }

    // Build per-agent casting intervals from StoC skill/attack-skill events.
    // A SKILL_ACTIVATED opens an interval; SKILL_FINISHED / SKILL_STOPPED closes it.
    // INSTANT_SKILL_USED has no cast time so we skip it.
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_castIntervalsBuilt)
    {
        // A ranged attack skill (bow, spear, ranged) never gets ATTACK_SKILL_FINISHED: measured
        // over the archive (2026-10-06), 0 of ~5,700 uses, against 27,000 melee ones that do. Its
        // table activation is 0 (an attack takes its weapon's time), so it read as instant. It
        // fires when its projectile leaves: the first PROJECTILE from the shooter after the
        // activation, 18,441 of 18,727 uses in 93 recordings (the rest were stopped). That line
        // closes the use here. A recording without projectile lines closes it at the measured
        // median (bow 1.10 s, spear 0.28 s), never past the shooter's next attack skill.
        {
            auto& atk = m_replayCtx.stocData.attackSkill;
            const auto& proj = m_replayCtx.stocData.projectiles;
            std::unordered_map<int, std::vector<float>> shots;   // shooter -> launch times
            for (const auto& p : proj) shots[p.sourceId].push_back(p.time);
            for (auto& [id, v] : shots) std::sort(v.begin(), v.end());

            auto rangedType = [&](int skillId) -> int {
                const SkillInfo* si = m_skillView.IsLoaded() ? m_skillView.Get(skillId) : nullptr;
                return (si && (si->type == 2 || si->type == 12 || si->type == 31)) ? si->type : 0;
            };
            std::vector<AttackSkillEvent> releases;
            for (size_t i = 0; i < atk.size(); ++i)
            {
                const auto& a = atk[i];
                if (a.type != "ATTACK_SKILL_ACTIVATED" || a.skill_id <= 0) continue;
                const int type = rangedType(a.skill_id);
                if (!type) continue;
                // The window: up to the shooter's next attack-skill line (or 3 s at most).
                float limit = a.time + 3.f;
                bool closed = false;
                for (size_t j = i + 1; j < atk.size() && atk[j].time <= limit; ++j)
                {
                    if (atk[j].caster_id != a.caster_id) continue;
                    if (atk[j].type != "ATTACK_SKILL_ACTIVATED") closed = true;
                    limit = atk[j].time;
                    break;
                }
                if (closed) continue;
                float release = -1.f;
                if (!proj.empty())
                {
                    auto s = shots.find(a.caster_id);
                    if (s != shots.end())
                    {
                        auto it = std::upper_bound(s->second.begin(), s->second.end(), a.time);
                        if (it != s->second.end() && *it < limit) release = *it;
                    }
                }
                else
                    release = std::min(a.time + (type == 12 ? 0.28f : 1.10f), limit - 0.001f);
                if (release < 0.f) continue;
                AttackSkillEvent f;
                f.time      = release;
                f.type      = "ATTACK_SKILL_FINISHED";
                f.skill_id  = a.skill_id;
                f.caster_id = a.caster_id;
                f.target_id = a.target_id;
                f.raw_line  = proj.empty() ? "(release estimated)" : "(released: projectile)";
                releases.push_back(std::move(f));
            }
            if (!releases.empty())
            {
                atk.insert(atk.end(), std::make_move_iterator(releases.begin()),
                           std::make_move_iterator(releases.end()));
                std::stable_sort(atk.begin(), atk.end(),
                    [](const AttackSkillEvent& x, const AttackSkillEvent& y) { return x.time < y.time; });
            }
        }

        // Track open (unfinished) casts per caster_id
        std::unordered_map<int, CastInterval> openCasts;

        auto processStart = [&](int casterId, float time, int skillId) {
            openCasts[casterId] = CastInterval{ time, time, skillId };
        };
        auto processEnd = [&](int casterId, float time) {
            auto oc = openCasts.find(casterId);
            if (oc != openCasts.end()) {
                oc->second.end = time;
                int resolvedId = ResolveAgentAtTime(casterId, oc->second.start);
                auto it = m_replayCtx.agents.find(resolvedId);
                if (it != m_replayCtx.agents.end())
                    it->second.castHistory.push_back(oc->second);
                openCasts.erase(oc);
            }
        };

        for (auto& ev : m_replayCtx.stocData.skill)
        {
            if (ev.type == "SKILL_ACTIVATED")
                processStart(ev.caster_id, ev.time, ev.skill_id);
            else if (ev.type == "SKILL_FINISHED" || ev.type == "SKILL_STOPPED")
                processEnd(ev.caster_id, ev.time);
        }

        {
            const auto& skillDb = m_skillView;
            auto implicitClose = [&](int casterId) {
                auto oc = openCasts.find(casterId);
                if (oc == openCasts.end()) return;
                const SkillInfo* si = skillDb.Get(oc->second.skillId);
                float act = (si && si->activation > 0.01f) ? si->activation : 0.f;
                oc->second.end = oc->second.start + act;
                int resolvedId = ResolveAgentAtTime(casterId, oc->second.start);
                auto it = m_replayCtx.agents.find(resolvedId);
                if (it != m_replayCtx.agents.end())
                    it->second.castHistory.push_back(oc->second);
                openCasts.erase(oc);
            };

            for (auto& ev : m_replayCtx.stocData.attackSkill)
            {
                if (ev.type == "ATTACK_SKILL_ACTIVATED")
                {
                    implicitClose(ev.caster_id);
                    processStart(ev.caster_id, ev.time, ev.skill_id);
                }
                else if (ev.type == "ATTACK_SKILL_FINISHED" || ev.type == "ATTACK_SKILL_STOPPED")
                    processEnd(ev.caster_id, ev.time);
            }
            // Flush remaining orphans
            std::vector<int> orphanIds;
            for (auto& [id, ci] : openCasts) orphanIds.push_back(id);
            for (int id : orphanIds) implicitClose(id);
            openCasts.clear();
        }

        // Sort each agent's cast history by start time
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            std::sort(ard.castHistory.begin(), ard.castHistory.end(),
                      [](const CastInterval& a, const CastInterval& b) {
                          return a.start < b.start;
                      });
        }
        m_castIntervalsBuilt = true;
    }

    // Build per-agent skill use timeline for icon display + laser lines
    if (m_castIntervalsBuilt && !m_skillUseTimelineBuilt)
    {
        auto resolveTarget = [](int tid, int cid) { return (tid == 0) ? cid : tid; };

        // Track open casts to pair ACTIVATED→FINISHED with their target
        struct OpenCast { float start; int skillId; int targetId; };
        std::unordered_map<int, OpenCast> openCasts;

        // 1) Process StoC skill events (activated, instant, finished, stopped)
        for (auto& ev : m_replayCtx.stocData.skill)
        {
            if (ev.type == "SKILL_ACTIVATED" && ev.skill_id > 0)
            {
                int tid = resolveTarget(ev.target_id, ev.caster_id);
                openCasts[ev.caster_id] = { ev.time, ev.skill_id, tid };
            }
            else if (ev.type == "SKILL_FINISHED" || ev.type == "SKILL_STOPPED")
            {
                auto oc = openCasts.find(ev.caster_id);
                if (oc != openCasts.end())
                {
                    bool stopped = (ev.type == "SKILL_STOPPED");
                    auto it = m_replayCtx.agents.find(ev.caster_id);
                    if (it != m_replayCtx.agents.end())
                    {
                        it->second.skillUseHistory.push_back(
                            { oc->second.start, ev.time, 0.f, oc->second.skillId,
                              oc->second.targetId, false, stopped });
                        it->second.skillUseHistory.back().landingSeq =
                            static_cast<int>(&ev - m_replayCtx.stocData.skill.data());
                    }
                    openCasts.erase(oc);
                }
            }
            else if (ev.type == "INSTANT_SKILL_USED" && ev.skill_id > 0)
            {
                int tid = resolveTarget(ev.target_id, ev.caster_id);
                auto it = m_replayCtx.agents.find(ev.caster_id);
                if (it != m_replayCtx.agents.end())
                {
                    it->second.skillUseHistory.push_back(
                        { ev.time, ev.time, 0.f, ev.skill_id, tid, true, false });
                    it->second.skillUseHistory.back().landingSeq =
                        static_cast<int>(&ev - m_replayCtx.stocData.skill.data());
                }
            }
        }

        // 2) Process StoC attack skill events
        openCasts.clear();
        {
            const auto& skillDb = m_skillView;
            auto implicitCloseSkillUse = [&](int casterId) {
                auto oc = openCasts.find(casterId);
                if (oc == openCasts.end()) return;
                const SkillInfo* si = skillDb.Get(oc->second.skillId);
                float act = (si && si->activation > 0.01f) ? si->activation : 0.f;
                float endT = oc->second.start + act;
                bool isInstant = (act < 0.01f);
                auto it = m_replayCtx.agents.find(casterId);
                if (it != m_replayCtx.agents.end())
                    it->second.skillUseHistory.push_back(
                        { oc->second.start, endT, 0.f, oc->second.skillId,
                          oc->second.targetId, isInstant, false });
                openCasts.erase(oc);
            };

            for (auto& ev : m_replayCtx.stocData.attackSkill)
            {
                if (ev.type == "ATTACK_SKILL_ACTIVATED" && ev.skill_id > 0)
                {
                    implicitCloseSkillUse(ev.caster_id);
                    int tid = resolveTarget(ev.target_id, ev.caster_id);
                    openCasts[ev.caster_id] = { ev.time, ev.skill_id, tid };
                }
                else if (ev.type == "ATTACK_SKILL_FINISHED" || ev.type == "ATTACK_SKILL_STOPPED")
                {
                    bool stopped = (ev.type == "ATTACK_SKILL_STOPPED");
                    auto oc = openCasts.find(ev.caster_id);
                    if (oc != openCasts.end())
                    {
                        auto it = m_replayCtx.agents.find(ev.caster_id);
                        if (it != m_replayCtx.agents.end())
                            it->second.skillUseHistory.push_back(
                                { oc->second.start, ev.time, 0.f, oc->second.skillId,
                                  oc->second.targetId, false, stopped });
                        openCasts.erase(oc);
                    }
                }
            }
            // Flush remaining orphans using activation time from DB
            std::vector<int> orphanIds;
            for (auto& [id, oc] : openCasts) orphanIds.push_back(id);
            for (int id : orphanIds) implicitCloseSkillUse(id);
            openCasts.clear();
        }

        // 3) Sort each agent's timeline by startTime
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            // Stable: two uses in one millisecond keep the recording's order ("Make Your Time!"
            // recorded before "The Power Is Yours!" pays first).
            std::stable_sort(ard.skillUseHistory.begin(), ard.skillUseHistory.end(),
                      [](const SkillUseEvent& a, const SkillUseEvent& b) {
                          return a.startTime < b.startTime;
                      });
        }

        // 4) Compute fullCastDuration per skillId from successful (non-cancelled) casts
        std::unordered_map<int, float> skillFullDur;
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            for (auto& ev : ard.skillUseHistory)
            {
                if (ev.isInstant || ev.wasCancelled) continue;
                float d = ev.endTime - ev.startTime;
                if (d > 0.001f)
                {
                    auto it = skillFullDur.find(ev.skillId);
                    if (it == skillFullDur.end() || d > it->second)
                        skillFullDur[ev.skillId] = d;
                }
            }
        }
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            for (auto& ev : ard.skillUseHistory)
            {
                if (ev.isInstant) continue;
                auto it = skillFullDur.find(ev.skillId);
                if (it != skillFullDur.end())
                    ev.fullCastDuration = it->second;
                else
                    ev.fullCastDuration = ev.endTime - ev.startTime;
            }
        }

        // 5) Match INTERRUPTED combat events to cancelled SkillUseEvents
        for (const auto& ce : m_replayCtx.stocData.combat)
        {
            if (ce.type != "INTERRUPTED") continue;
            int victimId = ce.caster_id;
            int intSkillId = (int)ce.value;
            auto ait = m_replayCtx.agents.find(victimId);
            if (ait == m_replayCtx.agents.end()) continue;
            auto& hist = ait->second.skillUseHistory;
            // Binary search for the closest cancelled event before this interrupt time
            int lo2 = 0, hi2 = (int)hist.size() - 1, best2 = -1;
            while (lo2 <= hi2) {
                int mid2 = lo2 + (hi2 - lo2) / 2;
                if (hist[mid2].endTime <= ce.time + 0.5f) { best2 = mid2; lo2 = mid2 + 1; }
                else hi2 = mid2 - 1;
            }
            for (int i = best2; i >= 0; --i)
            {
                float dt = ce.time - hist[i].endTime;
                if (dt > 3.0f) break;
                if (dt < -0.5f) continue;
                if (!hist[i].wasCancelled || hist[i].wasInterrupted) continue;
                if (intSkillId > 0 && hist[i].skillId != intSkillId) continue;
                hist[i].wasInterrupted = true;
                break;
            }
        }

        // 5b) A knockdown interrupts the cast under way, and like an interrupt it costs the skill
        // its recharge -- but the server often sends no INTERRUPTED for it, only the STOPPED.
        // Measured over the archive (2026-10-06, 93 millisecond-stamped matches): of the casts
        // stopped by a knockdown with no INTERRUPTED, 399 of 427 stop on the very millisecond of
        // the KNOCKED_DOWN line, and none of those comes back within 2 s; casts the player let go
        // of even a few tenths before the knockdown come back at once. So only a stop at the
        // knockdown's own timestamp counts. Older recordings write the victim second (0;victim).
        for (const auto& ce : m_replayCtx.stocData.combat)
        {
            if (ce.type != "KNOCKED_DOWN") continue;
            const int victimId = ce.target_id > 0 ? ce.target_id : ce.caster_id;
            auto ait = m_replayCtx.agents.find(victimId);
            if (ait == m_replayCtx.agents.end()) continue;
            for (auto& h : ait->second.skillUseHistory)
            {
                if (!h.wasCancelled || h.wasInterrupted) continue;
                if (std::fabs(h.endTime - ce.time) > 0.015f) continue;
                h.wasInterrupted = true;
            }
        }

        // 6) Precompute recharge durations per cast event (fast recast detection)
        // NOTE: Fast recast detection may produce false positives if recharge-reduction
        // skills are active (e.g. Quickening Zephyr). In standard GvG this is rare.
        // Known limitation — no fix planned.
        {
            const auto& skillDb = m_skillView;
            for (auto& [id, ard] : m_replayCtx.agents)
            {
                // Group events by skill ID
                std::unordered_map<int, std::vector<int>> skillEventIndices;
                for (int i = 0; i < (int)ard.skillUseHistory.size(); i++)
                {
                    auto& ev = ard.skillUseHistory[i];
                    // An interrupted cast is recorded as stopped too, but unlike a cast the
                    // player let go of it still costs the skill its full recharge.
                    if (ev.wasCancelled && !ev.wasInterrupted) continue;
                    skillEventIndices[ev.skillId].push_back(i);
                }

                for (auto& [sid, indices] : skillEventIndices)
                {
                    const SkillInfo* si = skillDb.IsLoaded() ? skillDb.Get(sid) : nullptr;
                    float normalRecharge = si ? si->recharge : 0.f;

                    for (int j = 0; j < (int)indices.size(); j++)
                    {
                        auto& ev = ard.skillUseHistory[indices[j]];
                        float castEnd = ev.isInstant ? ev.startTime : ev.endTime;

                        if (j + 1 < (int)indices.size())
                        {
                            auto& nextEv = ard.skillUseHistory[indices[j + 1]];
                            float expectedNext = castEnd + normalRecharge;
                            if (nextEv.startTime < expectedNext - 0.5f && normalRecharge > 0.f)
                            {
                                ev.wasFastRecast = true;
                                ev.rechargeDuration = nextEv.startTime - castEnd;
                            }
                            else
                            {
                                ev.rechargeDuration = normalRecharge;
                            }
                        }
                        else
                        {
                            ev.rechargeDuration = normalRecharge;
                        }
                    }
                }
            }
        }

        // Sort each agent's skillUseHistory by startTime so binary searches
        // and cursor-based audio scanning work correctly.
        for (auto& [id, ard] : m_replayCtx.agents) {
            std::stable_sort(ard.skillUseHistory.begin(), ard.skillUseHistory.end(),
                [](const SkillUseEvent& a, const SkillUseEvent& b) {
                    return a.startTime < b.startTime;
                });
        }

        m_skillUseTimelineBuilt = true;
    }

    // Build knockdown intervals from snapshot is_knocked transitions
    if (m_agentsClassified && !m_knockdownIntervalsBuilt)
    {
        for (auto& [id, ard] : m_replayCtx.agents)
        {
            ard.knockdownIntervals.clear();
            bool wasKnocked = false;
            float kdStart = 0.f;
            for (auto& snap : ard.snapshots)
            {
                if (snap.is_knocked && !wasKnocked)
                    kdStart = snap.time;
                else if (!snap.is_knocked && wasKnocked)
                    ard.knockdownIntervals.push_back({ kdStart, snap.time });
                wasKnocked = snap.is_knocked;
            }
            if (wasKnocked && !ard.snapshots.empty())
                ard.knockdownIntervals.push_back({ kdStart, ard.snapshots.back().time });
        }
        m_knockdownIntervalsBuilt = true;
    }

    // Who held The Boss (Like a Boss flux) and when
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_bossTimelineBuilt)
    {
        BuildBossTimeline();
        m_bossTimelineBuilt = true;
    }

    // Solve per-player max_hp timelines from combat decimals before the combat
    // log is built, so absolute damage/heal values benefit from the result.
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_maxHpSolved)
    {
        SolveMaxHpTimelines(m_replayCtx.agents, m_replayCtx.stocData.combat);
        m_maxHpSolved = true;
    }

    // Build combat log from merged StoC streams
    if (m_skillUseTimelineBuilt && m_replayCtx.stocLoaded && !m_combatLogBuilt)
    {
        m_combatLog.clear();
        m_combatLogViewBuilt = false;

        // Recorded max_hp is the effective value the packet fractions are
        // taken against; the solved per-weapon-set value is the fallback for
        // legacy recordings. See ResolveMaxHp for the full rationale.
        auto findMaxHp = [&](int agentId, float t) -> uint32_t {
            auto it = m_replayCtx.agents.find(agentId);
            if (it == m_replayCtx.agents.end()) return 0;
            if (uint32_t m = it->second.maxHpAtTime(t)) return m;
            return it->second.solvedMaxHpAtTime(t);
        };

        // Pass 1: skill events -> primary rows
        {
            struct OpenCast { float start; int skillId; int targetId; };
            std::unordered_map<int, OpenCast> open;

            for (auto& ev : m_replayCtx.stocData.skill)
            {
                if (ev.type == "SKILL_ACTIVATED" && ev.skill_id > 0)
                {
                    open[ev.caster_id] = { ev.time, ev.skill_id, ev.target_id };
                }
                else if (ev.type == "SKILL_FINISHED" || ev.type == "SKILL_STOPPED")
                {
                    auto oc = open.find(ev.caster_id);
                    if (oc != open.end())
                    {
                        CombatLogRow r;
                        r.time = oc->second.start;
                        r.casterId = ev.caster_id;
                        r.targetId = oc->second.targetId;
                        r.skillId = oc->second.skillId;
                        r.cancelled = (ev.type == "SKILL_STOPPED");
                        r.category = CombatLogCategory::Skill;
                        m_combatLog.push_back(std::move(r));
                        open.erase(oc);
                    }
                }
                else if (ev.type == "INSTANT_SKILL_USED" && ev.skill_id > 0)
                {
                    CombatLogRow r;
                    r.time = ev.time;
                    r.casterId = ev.caster_id;
                    r.targetId = ev.target_id;
                    r.skillId = ev.skill_id;
                    r.category = CombatLogCategory::Skill;
                    m_combatLog.push_back(std::move(r));
                }
            }

            open.clear();
            for (auto& ev : m_replayCtx.stocData.attackSkill)
            {
                if (ev.type == "ATTACK_SKILL_ACTIVATED" && ev.skill_id > 0)
                {
                    // Close prior open cast for this caster (ranged attack skills
                    // often have no FINISHED event).
                    auto oc = open.find(ev.caster_id);
                    if (oc != open.end())
                    {
                        CombatLogRow r;
                        r.time = oc->second.start;
                        r.casterId = ev.caster_id;
                        r.targetId = oc->second.targetId;
                        r.skillId = oc->second.skillId;
                        r.category = CombatLogCategory::Skill;
                        m_combatLog.push_back(std::move(r));
                        open.erase(oc);
                    }
                    open[ev.caster_id] = { ev.time, ev.skill_id, ev.target_id };
                }
                else if (ev.type == "ATTACK_SKILL_FINISHED" || ev.type == "ATTACK_SKILL_STOPPED")
                {
                    auto oc = open.find(ev.caster_id);
                    if (oc != open.end())
                    {
                        CombatLogRow r;
                        r.time = oc->second.start;
                        r.casterId = ev.caster_id;
                        r.targetId = oc->second.targetId;
                        r.skillId = oc->second.skillId;
                        r.cancelled = (ev.type == "ATTACK_SKILL_STOPPED");
                        r.category = CombatLogCategory::Skill;
                        m_combatLog.push_back(std::move(r));
                        open.erase(oc);
                    }
                }
            }
            // Close remaining orphan attack skill casts
            for (auto& [casterId, oc] : open)
            {
                CombatLogRow r;
                r.time = oc.start;
                r.casterId = casterId;
                r.targetId = oc.targetId;
                r.skillId = oc.skillId;
                r.category = CombatLogCategory::Skill;
                m_combatLog.push_back(std::move(r));
            }
            open.clear();
        }

        // Sort skill rows from Pass 1 so backward search reliably finds
        // the most recent cast when merging damage events.
        std::sort(m_combatLog.begin(), m_combatLog.end(),
            [](const CombatLogRow& a, const CombatLogRow& b) { return a.time < b.time; });

        // Pass 2: combat events -> enrich skill rows or create standalone rows
        {
            std::vector<bool> matched(m_combatLog.size(), false);
            const int skillCount = (int)m_combatLog.size();

            for (auto& ce : m_replayCtx.stocData.combat)
            {
                const int combatIndex = (int)(&ce - m_replayCtx.stocData.combat.data());
                if (ce.IsDamageOrHeal())
                {
                    int bestIdx = -1;
                    float bestDt = 99.f;

                    for (int i = skillCount - 1; i >= 0; --i)
                    {
                        if (matched[i]) continue;
                        auto& r = m_combatLog[i];
                        if (r.category != CombatLogCategory::Skill) continue;
                        if (r.cancelled) continue;
                        if (r.casterId != ce.caster_id) continue;

                        bool targetMatch = (r.targetId == ce.target_id);
                        bool targetOpen  = (r.targetId <= 0 || r.targetId == r.casterId);
                        if (!targetMatch && !targetOpen) continue;

                        float dt = ce.time - r.time;
                        if (dt < -0.1f || dt > 1.5f) continue;

                        if (targetMatch && dt < bestDt) {
                            bestDt = dt;
                            bestIdx = i;
                        } else if (bestIdx < 0 && targetOpen && dt < bestDt) {
                            bestDt = dt;
                            bestIdx = i;
                        }
                    }

                    if (bestIdx >= 0)
                    {
                        auto& r = m_combatLog[bestIdx];
                        if (r.targetId <= 0 || r.targetId == r.casterId)
                            r.targetId = ce.target_id;
                        r.valuePct = ce.value;
                        r.combatIndex = combatIndex;
                        uint32_t mhp = CorrectMaxHpForPacket(
                            findMaxHp(ce.target_id, ce.time), ce.value);
                        // The corrected value makes this fraction land on a
                        // whole number, so round rather than truncate.
                        r.valueAbs = (mhp > 0)
                            ? (int)std::lround((double)ce.value * (double)mhp) : 0;
                        r.category = (ce.value < 0.f) ? CombatLogCategory::Damage
                                                      : CombatLogCategory::Heal;
                        r.damageType = ce.damage_type;
                        matched[bestIdx] = true;
                    }
                    else
                    {
                        CombatLogRow r;
                        r.time = ce.time;
                        r.casterId = ce.caster_id;
                        r.targetId = ce.target_id;
                        r.valuePct = ce.value;
                        r.combatIndex = combatIndex;
                        uint32_t mhp = CorrectMaxHpForPacket(
                            findMaxHp(ce.target_id, ce.time), ce.value);
                        // The corrected value makes this fraction land on a
                        // whole number, so round rather than truncate.
                        r.valueAbs = (mhp > 0)
                            ? (int)std::lround((double)ce.value * (double)mhp) : 0;
                        r.category = (ce.value < 0.f) ? CombatLogCategory::Damage
                                                      : CombatLogCategory::Heal;
                        r.damageType = ce.damage_type;
                        m_combatLog.push_back(std::move(r));
                    }
                }
                else if (ce.type == "INTERRUPTED")
                {
                    // ce.caster_id = the victim (whose cast was interrupted)
                    // ce.target_id = the interrupter
                    // ce.value     = skill ID of the interrupted spell
                    int interruptedSkillId = (int)ce.value;
                    bool merged = false;
                    bool passedNewerCast = false;
                    for (int i = skillCount - 1; i >= 0; --i)
                    {
                        auto& r = m_combatLog[i];
                        float dt = ce.time - r.time;
                        if (dt > 4.0f) break;  // too old, stop scanning

                        if (r.casterId != ce.caster_id) continue;
                        if (r.category != CombatLogCategory::Skill) continue;

                        // If we already passed a newer cast from this caster
                        // (cancelled or not), any older cancelled row is stale.
                        if (passedNewerCast) continue;

                        if (!r.cancelled || r.interrupted) {
                            passedNewerCast = true;
                            continue;
                        }

                        if (interruptedSkillId > 0 && r.skillId != interruptedSkillId) {
                            passedNewerCast = true;
                            continue;
                        }

                        if (dt < -0.2f || dt > 3.0f) continue;

                        r.interrupted = true;
                        r.interrupterId = ce.target_id;
                        merged = true;
                        break;
                    }
                    if (!merged)
                    {
                        CombatLogRow r;
                        r.time = ce.time;
                        r.casterId = ce.caster_id;
                        r.targetId = ce.target_id;
                        r.skillId = interruptedSkillId;
                        r.category = CombatLogCategory::Interrupt;
                        m_combatLog.push_back(std::move(r));
                    }
                }
                else if (ce.type == "KNOCKED_DOWN")
                {
                    CombatLogRow r;
                    r.time = ce.time;
                    r.casterId = ce.caster_id;
                    r.targetId = ce.target_id;
                    r.category = CombatLogCategory::KnockDown;
                    m_combatLog.push_back(std::move(r));
                }
                else
                {
                    CombatLogRow r;
                    r.time = ce.time;
                    r.casterId = ce.caster_id;
                    r.targetId = ce.target_id;
                    r.category = CombatLogCategory::Other;
                    r.eventType = ce.type;
                    m_combatLog.push_back(std::move(r));
                }
            }
        }

        // Pass 3: basic attacks
        for (auto& ev : m_replayCtx.stocData.basicAttack)
        {
            if (ev.type == "ATTACK_STARTED")
            {
                CombatLogRow r;
                r.time = ev.time;
                r.casterId = ev.caster_id;
                r.targetId = ev.target_id;
                r.category = CombatLogCategory::BasicAttack;
                m_combatLog.push_back(std::move(r));
            }
        }

        // Pass 4: death events from snapshot is_dead transitions
        for (auto& [agentId, ard] : m_replayCtx.agents)
        {
            if (ard.type != AgentType::Player) continue;
            for (size_t si = 1; si < ard.snapshots.size(); ++si)
            {
                if (ard.snapshots[si].is_dead && !ard.snapshots[si - 1].is_dead)
                {
                    CombatLogRow r;
                    r.time = ard.snapshots[si].time;
                    r.casterId = agentId;
                    r.category = CombatLogCategory::Death;
                    m_combatLog.push_back(std::move(r));
                }
            }
        }

        // Pass 5: jumbo messages (flag captures, morale boosts, etc.)
        for (auto& ev : m_replayCtx.stocData.jumbo)
        {
            CombatLogRow r;
            r.time = ev.time;
            int jTeam = (ev.party_value == 1635021873) ? 1
                      : (ev.party_value == 1635021874) ? 2 : 0;
            // NEUTRALIZED_SHRINE party_value identifies the team that lost
            // ownership, not the team that performed the neutralize — invert.
            if (ev.message == "NEUTRALIZED_SHRINE" && jTeam > 0)
                jTeam = Team::Other(jTeam);
            r.jumboTeam = jTeam;
            r.eventType = ev.message;
            r.category = CombatLogCategory::Jumbo;
            m_combatLog.push_back(std::move(r));
        }

        std::sort(m_combatLog.begin(), m_combatLog.end(),
            [](const CombatLogRow& a, const CombatLogRow& b) { return a.time < b.time; });
        m_combatLogBuilt = true;
    }

    // Refine the per-weapon-set max HP using the skill and Divine Favor
    // breakpoint tables, then restate the combat log's absolute values.
    //
    // This runs after the combat log because it needs skill attribution, but
    // it consumes only row.valuePct -- the raw packet fraction, which does not
    // depend on max HP -- so there is no circularity: the pass reads
    // fractions, produces max HP, and the absolute values are recomputed from
    // both afterwards.
    if (m_combatLogBuilt && !m_maxHpBreakpointSolved)
    {
        SolveMaxHpFromSkillBreakpoints(m_replayCtx.agents, m_combatLog,
                                       m_replayCtx.stocData.combat, m_skillView);

        for (CombatLogRow& row : m_combatLog)
        {
            if (row.category != CombatLogCategory::Damage &&
                row.category != CombatLogCategory::Heal)
                continue;
            auto it = m_replayCtx.agents.find(row.targetId);
            if (it == m_replayCtx.agents.end()) continue;
            uint32_t mhp = it->second.maxHpAtTime(row.time);
            if (mhp == 0) mhp = it->second.solvedMaxHpAtTime(row.time);
            mhp = CorrectMaxHpForPacket(mhp, row.valuePct);
            if (mhp > 0)
                row.valueAbs = (int)std::lround(std::fabs((double)row.valuePct) * mhp);
        }

        // Carry the corrected denominators across the gaps between packets, so
        // anything that needs max HP without one -- the party bar above all --
        // stops reading the near-static recorded field.
        BuildEffectiveMaxHpTimelines(m_replayCtx.agents, m_combatLog);

        m_meterAbsCacheBuilt = false; // meter cache was built from the old values
        m_maxHpBreakpointSolved = true;
    }

    // Then the combat log reads each packet against the maximum its overhead number does: the one
    // the damage attribution fixed for it (a spiked coral or Minion Apocalypse hit's own reading,
    // the packets beside it, a chant share), else PacketMaxHp wherever that makes the packet a
    // whole number of Health - so the two views show one number. The log's own lookup has no Deep
    // Wound correction and no guild NPC or henchman maximum; it disagreed with the floaters on
    // 136k of 1.18M packets over 159 recordings, 112k of them where the floater's was whole
    // (2026-10-16). After the restatement above, which would undo it.
    if (m_maxHpBreakpointSolved && !m_combatLogMaxHpFixed)
        if (const DamageAttribution::Table* da = DamageAttributionTable())
        {
            const auto& combat = m_replayCtx.stocData.combat;
            for (CombatLogRow& row : m_combatLog)
            {
                if (row.combatIndex < 0 || (size_t)row.combatIndex >= combat.size()) continue;
                const CombatEvent& ce = combat[(size_t)row.combatIndex];
                const double frac = std::fabs((double)ce.value);
                uint32_t mhp = (size_t)row.combatIndex < da->maxHpFix.size() ? da->maxHpFix[(size_t)row.combatIndex] : 0;
                if (mhp == 0)
                {
                    mhp = PacketMaxHp(ce.target_id, ce.time, ce.value);
                    const double h = frac * (double)mhp;
                    if (mhp == 0 || std::fabs(h - std::round(h)) > 0.0015) continue;
                }
                row.valueAbs = (int)std::lround(frac * (double)mhp);
            }
            m_meterAbsCacheBuilt = false;
            m_combatLogMaxHpFixed = true;
            WriteCombatLogValueDump();
        }

    // Solve each player's armour health once the equipment stream is in, so the forward model can
    // state a maximum at any instant instead of only where a packet happens to land. Morale has to
    // be folded first: it is a term of the same equation.
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_armourSolved)
    {
        // Folded again even if a panel already asked for it: morale reads the recorded maximum
        // health against the weapon-set health, which needs the equipment stream complete.
        BuildMoraleTimelines();
        m_healthInputs = BuildHealthModelInputs();
        m_skillHealthSpans = HealthModel::FindSkillHealthSpans(m_replayCtx.agents,
                                                               m_replayCtx.stocData, m_skillView);
        m_healthInputs.skillHealth = &m_skillHealthSpans;
        // The span's health is a rank the attribute solve has not reached yet; until it has, the
        // model answers Fallback inside a span and the recorded value stands.
        // It pays at its caster's rank: a Vital Weapon's span sits on its target.
        m_healthInputs.skillHealthBonus = [this](int agentId, const HealthModel::SkillHealthSpan& span) {
            const int casterId = span.caster != 0 ? span.caster : agentId;
            if (m_attrProfiles.find(casterId) == m_attrProfiles.end()) return -1;
            const EffectTimeline::Table* fx = EffectTimelineTable();
            return AttributeModel::SkillHealthBonus(m_attrProfiles, agentId, span, m_skillView,
                                                    fx && fx->WeaknessAt(casterId, span.start) == 1);
        };
        m_healthInputs.skillHealthEnd = [this](int agentId, const HealthModel::SkillHealthSpan& span) {
            const int casterId = span.caster != 0 ? span.caster : agentId;
            if (m_attrProfiles.find(casterId) == m_attrProfiles.end()) return -1.f;
            const EffectTimeline::Table* fx = EffectTimelineTable();
            return AttributeModel::SkillHealthEnd(m_attrProfiles, agentId, span, m_skillView,
                                                  fx && fx->WeaknessAt(casterId, span.start) == 1);
        };
        // The maxima the damage attribution confirmed (chant shares, flat hits) vote with the readings.
        if (const DamageAttribution::Table* da = DamageAttributionTable())
        {
            const auto& combat = m_replayCtx.stocData.combat;
            for (size_t i = 0; i < da->maxHpVote.size() && i < combat.size(); ++i)
                if (da->maxHpVote[i])
                    m_healthInputs.packetMaxHp.push_back({ combat[i].target_id, combat[i].time, da->maxHpVote[i] });
        }
        // All In: who carries the flux, before the armour solve that must leave its +100 out
        // (BuildHealthModelInputs reads the table). The armour then settles the players the bar and
        // the regeneration left open.
        BuildAllInStatus();
        m_healthInputs.fluxHealth = [this](int agentId) {
            return AllIn::Applies(&m_allIn, agentId) ? AllIn::kHealthBonus : 0;
        };
        m_healthInputsBuilt = true;
        HealthModel::SolveArmour(m_replayCtx.agents, m_healthInputs);
        AllIn::ApplyArmourEvidence(m_allIn, m_replayCtx.agents);
        m_armourSolved = true;
        WriteAllInDebugDump();
    }

    // Solve each player's attribute build. It runs last of the analysis passes because it reads
    // all of them: the combat log for the packet evidence, the breakpoint-refined max HP that
    // turns a packet fraction into a magnitude, and the solved armour that says which ranks a
    // player's runes could have reached.
    if (m_combatLogBuilt && m_maxHpBreakpointSolved && m_armourSolved && m_modelChangesBuilt &&
        !m_attributesDeduced)
    {
        EnergyModel::DropQuicksandSamples(m_replayCtx.stocData, m_replayCtx.agents, m_replayCtx.mapId);

        AttributeModel::Inputs attrInputs;
        attrInputs.skills    = &m_skillView;
        attrInputs.combatLog = &m_combatLog;
        attrInputs.stoc      = &m_replayCtx.stocData;
        attrInputs.resolveMaxHp = [this](int agentId, float t) -> std::pair<uint32_t, bool> {
            auto it = m_replayCtx.agents.find(agentId);
            if (it == m_replayCtx.agents.end()) return { 0, true };
            auto sample = ResolveMaxHp(it->second, t);
            return { sample.value, sample.estimated };
        };
        attrInputs.skillBar = [this](int agentId) { return SkillBarForAgent(agentId); };
        // A player's maximum energy at an instant, as the energy model counts it, before any
        // attribute is solved (EnergyModel::MaxEnergyAt).
        attrInputs.maxEnergy = [this](int agentId, float t, int& lo, int& hi, std::string* why) -> bool {
            auto it = m_replayCtx.agents.find(agentId);
            if (it == m_replayCtx.agents.end()) return false;
            EnergyModel::Inputs e;
            e.skills    = &m_skillView;
            e.stoc      = &m_replayCtx.stocData;
            e.equipment = &m_replayCtx.stocData.equipment;
            e.moralePercent = [this](const AgentReplayData& ard, float at) { return MoralePercentAtTime(ard, at); };
            return EnergyModel::MaxEnergyAt(it->second, e, t, lo, hi, why);
        };

        // The Flux: the recording names it when the recorder saw it; the month decides otherwise.
        attrInputs.flux = AttributeModel::FluxFromName(m_matchMeta.flux);
        if (attrInputs.flux == AttributeModel::Flux::None && m_matchMeta.month > 0)
            attrInputs.flux = AttributeModel::FluxForMonth(m_matchMeta.month);
        attrInputs.allIn      = m_allInBuilt ? &m_allIn : nullptr;
        attrInputs.matchYear  = m_matchMeta.year;
        attrInputs.matchMonth = m_matchMeta.month;
        attrInputs.matchDay   = m_matchMeta.day;
        attrInputs.mapId      = m_replayCtx.mapId;
        attrInputs.skillHealth = &m_skillHealthSpans;

        m_attrProfiles = AttributeModel::SolveAll(m_replayCtx.agents, attrInputs);
        // The energy fit (owner, 2026-11-20): an attribute only a regeneration skill uses (Lyssa's
        // Aura's Inspiration) is measured by the casts its energy has to pay for. Read on this first
        // solve, it goes back in as evidence and the players are solved again. The effect timeline
        // built for it is the pre-solve one, rebuilt once the attributes are in.
        {
            const auto fits = EnergyModel::FitRegenRanks(m_replayCtx.agents, MakeEnergyInputs());
            if (!fits.empty())
            {
                std::unordered_map<int, std::vector<AttributeModel::Evidence>> extra;
                for (const auto& [agentId, list] : fits)
                    for (const EnergyModel::RankFit& f : list)
                        extra[agentId].push_back(AttributeModel::EnergyFitEvidence(
                            f.attribute, f.atLeast, f.skillId,
                            "the energy his casts needed asks for at least +" + std::to_string(f.pips) +
                            " regeneration (contradictions by payout " + f.curve + ")"));
                attrInputs.extraEvidence = &extra;
                m_attrProfiles = AttributeModel::SolveAll(m_replayCtx.agents, attrInputs);
                attrInputs.extraEvidence = nullptr;
            }
        }
        // The attribute boosts again, for the rank a skill on the bar reads (SkillRankBandAt).
        m_attrBoosts = AttributeModel::BuildAttributeBoosts(m_replayCtx.agents, attrInputs);
        m_attributesDeduced = true;

        // An armour the attribute solve read back for a player the health model could not solve
        // (see PlayerBuild::armourFromSkillHealth) belongs to the agent from now on.
        for (const auto& [agentId, build] : m_attrProfiles)
        {
            if (!build.armourFromSkillHealth || !build.armourKnown) continue;
            auto it = m_replayCtx.agents.find(agentId);
            if (it == m_replayCtx.agents.end() || it->second.armourSolved) continue;
            it->second.solvedArmourHealth = build.armourHealth;
            it->second.armourSolved = true;
        }

        WriteAttributeDebugDump();
        // The effect dump (GWO_EFFECT_DEBUG) is written when the table is built, which a window
        // opened by the attribute batch never asks for: build it here, after the solve it reads.
        char effectFlag[16] = {};
        if (GetEnvironmentVariableA("GWO_EFFECT_DEBUG", effectFlag, (DWORD)sizeof(effectFlag)) != 0)
            (void)EffectTimelineTable();
        // Likewise the energy dump (GWO_ENERGY_DEBUG), written when the tracks are built.
        char energyFlag[16] = {};
        if (GetEnvironmentVariableA("GWO_ENERGY_DEBUG", energyFlag, (DWORD)sizeof(energyFlag)) != 0)
            (void)EnergyTrackFor(0);
        // And the adrenaline dump (GWO_ADRENALINE_DEBUG).
        char adrenalineFlag[16] = {};
        if (GetEnvironmentVariableA("GWO_ADRENALINE_DEBUG", adrenalineFlag, (DWORD)sizeof(adrenalineFlag)) != 0)
            (void)AdrenalineTrackFor(0);
        // And the key moments (GWO_HIGHLIGHTS_DEBUG).
        WriteHighlightsDebug();
        // And the damage dump (GWO_DAMAGE_DEBUG), written when the attribution table is built.
        char damageFlag[16] = {};
        if (GetEnvironmentVariableA("GWO_DAMAGE_DEBUG", damageFlag, (DWORD)sizeof(damageFlag)) != 0)
        {
            (void)DamageAttributionTable();
            BuildBattleLedger();      // writes its own dump beside it (gwo_ledger_<match>.txt)
        }
    }

    // Build flag timeline from StoC flag_events.txt (before BuildTimelineData
    // so flag return events can be included in the UI timeline)
    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_flagTimelineBuilt)
        BuildFlagTimeline();

    if (m_combatLogBuilt && !m_timeline.computed)
        BuildTimelineData();

    // Built again once the attributes are solved: its block and miss-hex windows come from the effect
    // timeline, whose durations then carry the casters' ranks.
    if (m_lordDamageBuilt && !m_lordDamageUsedAttributes && m_attributesDeduced)
        m_lordDamageBuilt = false;
    if (m_combatLogBuilt && !m_lordDamageBuilt)
        BuildLordDamageData();

    if (m_agentsClassified && m_replayCtx.stocLoaded && !m_bundleCarryBuilt)
        BuildBundleCarryTimeline();

    // Every analysis pass has now had its turn. A headless run wants nothing below this line:
    // map calibration, prop models, flag stands and the renderer itself all need a device, and
    // the export exists precisely so a machine with no display can produce the same numbers.
    if (m_headless) return;

    // Auto-load saved calibration transform for this map, or fall back to
    // WebGL-derived defaults if no saved data exists.
    if (!m_calibrationLoaded && m_replayCtx.mapLoaded)
    {
        bool found = false;
        MapTransform saved = LoadMapTransform(m_replayCtx.mapId, &found);
        m_replayCtx.mapTransform = found ? saved : GetDefaultMapTransform();
        m_calibrationLoaded = true;
    }

    // Set up obelisk flag stand 3D model once timeline + calibration are ready
    if (m_flagTimelineBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_obeliskModelLoaded)
        SetupObeliskFlagStand();

    // Set up tower flag stand 3D model once timeline + calibration are ready
    if (m_flagTimelineBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_towerModelLoaded)
        SetupTowerFlagStand();

    // Isle of the Weeping Stone: resolve which 0x1EAFB door is the lever door (object 122).
    // All 0x1EAFB props were set up as the event gate group (type 18); the physical instance
    // closest to the flag stand is the lever door, which toggles open/close (0x303419C9 open,
    // 0x31D3EDC8 close). Do this once the flag stand position is known.
    if (m_replayCtx.datMapId == 0x2661F && !m_weepingLeverResolved &&
        m_flagTimelineBuilt && m_flagTimeline.valid && m_calibrationLoaded &&
        m_flagTimeline.stand.standAgentId >= 0 && !m_weepingLeverCandidates.empty())
    {
        XMFLOAT3 standW = ApplyMapTransformToPos(
            m_flagTimeline.stand.standX, m_flagTimeline.stand.standY,
            m_flagTimeline.stand.standZ, m_replayCtx.mapTransform);

        size_t bestIdx = m_weepingLeverCandidates[0].first;
        XMFLOAT3 bestPos = m_weepingLeverCandidates[0].second;
        float  bestDist = FLT_MAX;
        for (const auto& [apIdx, p] : m_weepingLeverCandidates)
        {
            float dx = p.x - standW.x, dy = p.y - standW.y, dz = p.z - standW.z;
            float d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < bestDist) { bestDist = d2; bestIdx = apIdx; bestPos = p; }
        }

        auto& aps = m_mapRenderer->GetAnimatedProps();
        if (bestIdx < aps.size())
        {
            auto& ap = aps[bestIdx];
            ap.doorType = 19;               // lever door: driven by object 122 events
            ap.closedAtOpenStart = false;   // play the real close clip, not a snap-to-closed
            if (ap.clip)
            {
                const auto& segs = ap.clip->animationSegments;
                for (size_t s = 0; s < segs.size(); s++)
                {
                    if (segs[s].hash == 0x303419C9) ap.openSegmentIndex = s;
                    if (segs[s].hash == 0x31D3EDC8) ap.closeSegmentIndex = s;
                }
            }
            m_weepingLeverWorldPos = bestPos;   // for the minimap state icon
            m_weepingLeverHasDoor  = true;
            OutputDebugStringA(std::format(
                "[DoorAnim] Weeping Stone lever door resolved: animProp {} (dist {:.0f})\n",
                bestIdx, std::sqrt(bestDist)).c_str());
        }
        m_weepingLeverResolved = true;
    }

    // Set up gate lock animated levers (Isle of Meditation)
    if (m_flagTimelineBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_gateLockModelsLoaded)
        SetupGateLockProps();

    if (m_flagTimelineBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_imperialGateLockLoaded)
        SetupImperialGateLockProps();

    // Set up the animated gate lever (Isle of the Weeping Stone)
    if (m_flagTimelineBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_weepingLeverModelLoaded)
        SetupWeepingLeverProp();

    // Set up the animated gate lock levers (Frozen Isle)
    if (m_flagTimelineBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_frozenLeverModelLoaded)
        SetupFrozenGateLockProps();

    // Assign the Frozen Isle lever gates their per-object-id door types by nearest guild lord
    if (m_loadingPhase == LoadingPhase::Ready && !m_frozenGatesResolved)
        ResolveFrozenGates();

    // Same for the two Druid's Isle vine bridges, so each grows on its own seed event
    if (m_loadingPhase == LoadingPhase::Ready && !m_druidBridgesResolved)
        ResolveDruidBridges();

    // Set up the catapult lever models (Warrior's Isle). Waits on the bundle carry
    // build, which is what says where the repaired catapults are.
    if (m_bundleCarryBuilt && m_calibrationLoaded &&
        m_loadingPhase == LoadingPhase::Ready && !m_catapultLeverModelLoaded)
        SetupCatapultLeverProps();

    if (m_loadingPhase == LoadingPhase::Ready && !m_catapultPropsResolved)
        ResolveCatapultProps();

    m_timer.Tick([this]()
    {
        if (m_loadingPhase == LoadingPhase::Ready)
            Update(m_timer.GetElapsedSeconds() * 1000.0);
    });

    // Playback engine: advance timeline when playing. A live window's clock is its source's
    // (LiveUpdate, inside Update above).
    if (m_replayCtx.isPlaying && m_loadingPhase == LoadingPhase::Ready && !m_liveMode)
    {
        float dt = static_cast<float>(m_timer.GetElapsedSeconds());
        float maxT = std::max(1.f, m_replayCtx.maxReplayTime);
        // Highlights drives the speed (and may jump-cut) while it is on; otherwise the plain speed.
        m_debugTimeline += dt * HighlightsPlaybackSpeed(dt);

        if (m_debugTimeline >= maxT)
        {
            if (m_replayCtx.loopPlayback) {
                m_debugTimeline = 0.f;
            } else {
                m_debugTimeline = maxT;
                m_replayCtx.isPlaying = false;
            }
        }
    }

    // The Library's Stats tab follows this replay and may ask it to jump (ReplaySync.h). Times
    // cross on the displayed clock.
    if (m_loadingPhase == LoadingPhase::Ready && !m_liveMode)
    {
        float seekT = 0.f;
        if (ReplaySync::TakeSeek(m_matchMeta.folder_name, seekT))
            m_debugTimeline = std::clamp(seekT + m_displayTimeOffset, 0.f, std::max(1.f, m_replayCtx.maxReplayTime));
        ApplyLinkView();   // a share link's time, pause and camera (ReplayWindow_ShareLink.cpp)
        UpdateSpoilers();  // spoiler-free: the furthest moment watched, the reveal (ReplayWindow_Spoilers.cpp)
        ReplaySync::Publish(m_matchMeta.folder_name, m_debugTimeline - m_displayTimeOffset, m_replayCtx.isPlaying);
    }

    // The clip export's exact frame time, or the clip preview's loop.
    if (m_loadingPhase == LoadingPhase::Ready && !m_liveMode)
    {
        ProcessClipSelfTest();
        UpdateClipPlayback();
    }

    switch (m_loadingPhase)
    {
    case LoadingPhase::Validate:
        StepValidate();
        RenderLoadingScreen();
        break;

    case LoadingPhase::Init:
        StepLoadInit();
        RenderLoadingScreen();
        break;

    case LoadingPhase::PropModels:
        StepLoadPropModels();
        RenderLoadingScreen();
        break;

    case LoadingPhase::PlaceProps:
        StepPlaceProps();
        RenderLoadingScreen();
        break;

    case LoadingPhase::FadingOut:
        ProgressiveAgentModelPump();
        ProgressiveWeaponModelPump();
        RenderLoadingScreen();
        break;

    case LoadingPhase::Ready:
        ProgressiveAgentModelPump();
        ProgressiveWeaponModelPump();
        // Minimised, nobody can see the frame (and OBS cannot capture it): keep the replay's
        // clock and sound running, draw nothing.
        if (!IsIconic(m_hwnd) || IsClipRendering())
            Render();
        break;

    case LoadingPhase::Error:
        SetWindowTextA(m_hwnd, ("Replay - ERROR: " + m_errorMsg).c_str());
        RenderLoadingScreen();
        break;
    }
}

// The match index lists the skills a player used, which for a GvG player is their bar. Agent ids
// are the index's own ids, so no model lookup is needed here.
std::vector<int> ReplayWindow::SkillBarForAgent(int agentId) const
{
    for (const auto& [partyId, party] : m_matchMeta.parties)
    {
        for (const auto& pm : party.players)
            if (pm.id == agentId) return pm.used_skills;
        for (const auto& pm : party.others)
            if (pm.id == agentId && !pm.used_skills.empty()) return pm.used_skills;
    }
    // A henchman the recorder never saw a bar for still has the one it always carries.
    if (auto it = m_replayCtx.agents.find(agentId); it != m_replayCtx.agents.end() && IsHenchmanAgent(it->second))
        if (const HenchmanInfo* h = LookupHenchman(it->second.modelId))
            return std::vector<int>(std::begin(h->skills), std::end(h->skills));
    return {};
}

// The All In table, the same way the attribute solve writes its own: %TEMP%\gwo_allin_<match>.txt
// whenever GWO_ALLIN_DEBUG is set. Written in any month (the table is empty outside November).
void ReplayWindow::WriteAllInDebugDump() const
{
    char flag[16] = {};
    if (GetEnvironmentVariableA("GWO_ALLIN_DEBUG", flag, (DWORD)sizeof(flag)) == 0) return;
    char tempDir[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tempDir) == 0) return;
    std::string folder = m_replayCtx.matchFolderPath.filename().string();
    if (folder.empty()) folder = "replay";
    for (char& c : folder)
        if (!std::isalnum((unsigned char)c) && c != '-' && c != '_' && c != '.') c = '_';
    AllIn::WriteDump(m_allIn, m_replayCtx.agents, std::string(tempDir) + "gwo_allin_" + folder + ".txt");
}

void ReplayWindow::WriteAttributeDebugDump() const
{
    char flag[16] = {};
    if (GetEnvironmentVariableA("GWO_ATTR_DEBUG", flag, (DWORD)sizeof(flag)) == 0) return;

    char tempDir[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tempDir) == 0) return;

    std::string folder = m_replayCtx.matchFolderPath.filename().string();
    if (folder.empty()) folder = "replay";
    for (char& c : folder)
        if (!std::isalnum((unsigned char)c) && c != '-' && c != '_' && c != '.') c = '_';

    const std::string path = std::string(tempDir) + "gwo_attributes_" + folder + ".txt";
    AttributeModel::Flux flux = AttributeModel::FluxFromName(m_matchMeta.flux);
    if (flux == AttributeModel::Flux::None && m_matchMeta.month > 0)
        flux = AttributeModel::FluxForMonth(m_matchMeta.month);
    AttributeModel::WriteDebugDump(path, m_replayCtx.agents, m_attrProfiles, m_skillView, flux);
    WriteSkillRankDebug(std::string(tempDir) + "gwo_tooltip_ranks_" + folder + ".txt");
    WriteInterruptDebug(std::string(tempDir) + "gwo_interrupts_" + folder + ".txt");
    WriteCooldownDebug(std::string(tempDir) + "gwo_cooldowns_" + folder + ".txt");
}

void ReplayWindow::Update(double elapsedMs)
{
    float dt = static_cast<float>(elapsedMs / 1000.0);
    if (m_inputManager)
        m_inputManager->SetSuppressKeyPolling(m_imguiWantTextInput || m_clSkillSearchFocused
                                              || m_playerMenuBlocksHotkeys || IsClipRendering());
    RemoveCameraShake();   // before any camera places itself (normally already off after Render)

    // Skill Icons / Skill Lasers keep the user's choice between sessions: taken from the settings on the
    // first frame, saved whenever the user flips one (toolbar, laser panel, hotkey) - never while Top View
    // has turned both off for itself (it puts them back as it ends).
    if (!m_skillTogglesLoaded)
    {
        m_skillTogglesLoaded = true;
        m_showSkillIcons  = GuiGlobalConstants::replay_show_skill_icons;
        m_showSkillLasers = GuiGlobalConstants::replay_show_skill_lasers;
    }
    else if (!m_topViewActive && (m_showSkillIcons != GuiGlobalConstants::replay_show_skill_icons ||
                                  m_showSkillLasers != GuiGlobalConstants::replay_show_skill_lasers))
    {
        GuiGlobalConstants::replay_show_skill_icons  = m_showSkillIcons;
        GuiGlobalConstants::replay_show_skill_lasers = m_showSkillLasers;
        GuiGlobalConstants::SaveSettings();
    }
    UpdateTopViewTransition(dt);
    if (!m_topViewActive)
        UpdateHighlights(dt);
    if (!m_topViewActive)
        UpdateAutoCamera(dt);
    // A live match: the player's input, the source's step (the clock) and the chase camera.
    if (m_liveMode)
        LiveUpdate(dt);
    if (!m_topViewActive && !m_topViewTransitioning)
        UpdateFollowCamera(dt);
    // The follow orbit never goes underground (UpdateFollowCamera lifts it); the free camera goes
    // wherever the user flies it - through hills and mountains, which get out of its way instead
    // (the terrain is culled from below, and UpdatePropOcclusion thins the props it is inside).
    m_mapRenderer->m_cameraGroundClearance =
        (m_cameraMode == CameraMode::FollowAgent) ? kFollowGroundClearance : -1.f;
    m_mapRenderer->m_replayPlaybackSpeed = m_replayCtx.playbackSpeed;
    m_mapRenderer->m_replayTimelineSeconds = std::max(0.0, static_cast<double>(m_debugTimeline));
    // The map's fog and light are a blend of the environment regions the viewpoint is inside, so
    // they move with the camera. Cheap: a handful of squared distances over at most eight circles,
    // then four scalar setters. Before Update(dt), which is what uploads the per-frame buffer.
    //
    // THE QUERY POINT IS WHERE THE CAMERA IS LOOKING, NOT WHERE THE CAMERA IS, and that is a
    // deliberate departure from the client. The client weighs the regions against its own camera
    // position - but the client's camera is always a short way behind the player, so its eye and
    // the player's feet are within a thousand units of each other and the distinction never
    // matters. A replay camera is not: the overview sits thousands of units up and back, often
    // entirely OUTSIDE every region circle on the map, and using the eye then resolves to "no
    // region contributes" and falls back to the map default no matter where the action is. On
    // Corrupted Isle that is the difference between the warm lighting entry the flag stand is
    // authored with and the cold blue default.
    //
    // WHEN THE CAMERA HAS A SUBJECT, ASK THE SUBJECT AND DO NOT CAST A RAY AT ALL. The follow
    // camera is an orbit: UpdateFollowCamera puts the eye at `centre + spherical(distance, yaw,
    // pitch)` and points it exactly back at `centre`, and that centre IS the agent being watched.
    // It needs no geometry and it cannot be wrong. Every automatic camera decision goes through
    // follow mode, so this is the path nearly every frame of a replay takes.
    //
    // ONLY WHEN THERE IS NO SUBJECT - the free camera, the top view - does the ground under the
    // middle of the screen have to be found, and then it is found by MARCHING THE RAY FROM THE
    // CAMERA OUTWARDS AND STOPPING AT THE FIRST GROUND IT MEETS.
    //
    // What that replaces was a two-step guess: intersect a horizontal plane at the terrain's MID
    // height, sample the terrain there, then re-shoot once to that height. Both steps are wrong
    // together. The mid height is `(map_min_y + map_max_y) / 2`, which is dominated by the map's
    // tallest scenery, not by its floor - on Corrupted Isle the range is -505..3164 so the mid
    // plane sits at 1329, ABOVE every piece of playable ground (§9.1 measured the play area at
    // 253..1304). The first step therefore lands short, on a plane nothing stands on; the second
    // step then re-shoots to a much lower height and, having only one iteration, overshoots by the
    // same ratio - typically three to five times too far. The owner's 23:48 log caught it exactly:
    //
    //     camera eye (514, 1638, -2330) looking at (-4137, -3234) - 0 region(s) contribute
    //     region 0 at (4329, -4302) radii 2435/5620 - distance 8533, weight 0.000
    //
    // The EYE in that frame is 4295 units from that region's centre, inside its outer radius, and
    // would have weighed 0.512. The ray point is 8533 out and weighs nothing, so the map fell back
    // to its cold default entry - which is why the ground came out dark and near-neutral instead
    // of warm. The heuristic was not merely imprecise there, it was worse than the camera position
    // it had replaced.
    //
    // Measured over 95,550 synthetic frames - every eighth terrain cell of the play area, times
    // the follow camera's own five distances, five pitches and eight yaws, with the camera placed
    // by the same arithmetic UpdateFollowCamera uses - against the subject's own position:
    //
    //     rule                    mean err   median   p90    >1000u   wrong lighting entry
    //     two-step guess (old)         645      376   1470    20.0%     2.6%
    //     march to first ground        275        0    979     9.8%     0.5%
    //     the orbit centre               0        0      0     0.0%     0.0%   (exact)
    //
    // The march's residual is all at shallow tilt - 633 mean at 11 degrees against 28 at 63 - and
    // it is not an error in the rule: at a shallow tilt the ground under the screen centre really
    // is far away, and a ridge between the camera and the subject really is what the camera sees.
    // Stopping at the FIRST crossing is the point; the old rule could sail over a near hill and
    // land in a valley kilometres beyond it.
    {
        const auto* camera = m_mapRenderer->GetCamera();
        const XMFLOAT3 eye = camera->GetPosition3f();
        const XMFLOAT3 look = camera->GetLook3f();
        m_envEye[0] = eye.x;
        m_envEye[1] = eye.y;
        m_envEye[2] = eye.z;
        m_envFromCamera = true;

        float qx = eye.x;
        float qz = eye.z;
        m_envQuerySource = "eye";

        // The same condition UpdateFollowCamera itself runs under, so the centre is never a frame
        // stale: during a top-view transition that function is skipped while the mode can already
        // read as FollowAgent (ExitTopView restores the mode before the camera finishes moving),
        // and the centre left over from before the top view could be anywhere on the map.
        if (m_followCenterValid && m_cameraMode == CameraMode::FollowAgent && !m_topViewActive &&
            !m_topViewTransitioning)
        {
            qx = m_followCenter.x;
            qz = m_followCenter.z;
            m_envQuerySource = "the followed agent";
        }
        else if (m_terrain && look.y < -0.02f)
        {
            const auto& b = m_terrain->m_bounds;
            // Step by one terrain cell: the heightfield carries no detail finer than that, so a
            // smaller step buys nothing and a larger one can step over a ridge.
            const float step = std::max(1.0f, (b.map_max_x - b.map_min_x) /
                                                  std::max(1u, m_terrain->m_grid_dim_x));
            const float span_x = b.map_max_x - b.map_min_x;
            const float span_z = b.map_max_z - b.map_min_z;
            const float max_t = 1.5f * std::sqrt(span_x * span_x + span_z * span_z);
            float prev_t = 0.0f;
            bool hit = false;
            if (eye.y > m_terrain->get_height_at(eye.x, eye.z))
            {
                for (float t = step; t <= max_t; t += step)
                {
                    const float x = eye.x + look.x * t;
                    const float z = eye.z + look.z * t;
                    const float y = eye.y + look.y * t;
                    if (y <= m_terrain->get_height_at(x, z))
                    {
                        // Bisect the one cell the crossing is inside, so the answer is a point
                        // rather than a step.
                        float lo = prev_t, hi = t;
                        for (int i = 0; i < 20; i++)
                        {
                            const float mid = 0.5f * (lo + hi);
                            const float mx = eye.x + look.x * mid;
                            const float mz = eye.z + look.z * mid;
                            const float my = eye.y + look.y * mid;
                            if (my > m_terrain->get_height_at(mx, mz))
                                lo = mid;
                            else
                                hi = mid;
                        }
                        const float ft = 0.5f * (lo + hi);
                        qx = std::clamp(eye.x + look.x * ft, b.map_min_x, b.map_max_x);
                        qz = std::clamp(eye.z + look.z * ft, b.map_min_z, b.map_max_z);
                        m_envQuerySource = "the ground under the view";
                        hit = true;
                        break;
                    }
                    prev_t = t;
                }
            }
            // Never met the ground: the camera is pointed off the map, or it is underground. The
            // eye is then the client's own rule and the only defensible answer.
            if (!hit)
                m_envQuerySource = "eye (the view meets no ground)";
        }
        ApplyMapEnvironment(qx, qz);
        // Camera shake, weighed at the same point; taken off again at the end of Render.
        ApplyCameraShake(qx, qz);
    }
    m_mapRenderer->Update(dt);

    // After every camera of the frame has moved (the keyboard moves it inside Update above).
    UpdatePropOcclusion(dt);

    UpdateDoorAnimations();

    // Isle of the Weeping Stone portcullis gate (0x285BC): fake the opening by fading the
    // asset out. Fully opaque for the first 5 s, then fade 100% -> 30% over the next 3 s,
    // then hold at 30%. Timeline is 0-based seconds and only advances while playing.
    if (m_replayCtx.datMapId == 0x2661F && !m_weepingFadeProps.empty())
    {
        float t = m_debugTimeline;
        float a = (t <= 5.f) ? 1.f
                : (t >= 8.f) ? 0.3f
                : 1.f - 0.7f * (t - 5.f) / 3.f;
        for (uint32_t pi : m_weepingFadeProps)
            SetPropAlpha(static_cast<int>(pi), a);
    }

    UpdateObeliskFlagStand();
    UpdateTowerFlagStand();
    UpdateCatapultLeverProps();
    UpdateCatapultAnimations();

    if (m_pipEnabled)
        UpdatePiPTarget();

    UpdateAudioPlayback(m_debugTimeline, dt);
    UpdateComms();   // the comms recording beside the match (ReplayWindow_Comms.cpp)
}

void ReplayWindow::Render()
{
    ++m_frameCount;
    ApplyGraphicsSettings();
    // From here to ResolveSceneScale() the scene draws at the render scale (Scene*()).
    BeginSceneScale();
    RenderTerrainShadows();

    if (m_pipEnabled && m_pipResourcesReady && m_pipTargetAgent >= 0)
        RenderPiP();
    // Highlights' second moment, for the right half of a split screen.
    RenderHighlightsSecondView();

    // A moment after Ready: the lever gates, Meditation gates and vine bridges the picture
    // records are resolved in the first frames after loading.
    // The Weeping Stone lever door waits for the flag stand; give it up to ~10 s more.
    if (!m_mapImageCaptureTried && m_loadingPhase == LoadingPhase::Ready && m_calibrationLoaded
        && ++m_mapImageReadyFrames > 90
        && (m_replayCtx.datMapId != 0x2661F || m_weepingLeverResolved || m_mapImageReadyFrames > 600))
        CaptureTopDownMapImage();
    // A live match on a map without compass art: the compass ground from the map itself, once.
    if (m_liveMode) BakeLiveCompassGroundFromMap();

    // The minimap redraws the whole map from above; at the reduced rate it keeps its last picture
    // between redraws (about 10 a second at 60 FPS). A live match shows the compass instead.
    if (m_minimapEnabled && m_minimapResourcesReady && !m_liveMode &&
        (!GuiGlobalConstants::minimap_reduced_rate || m_frameCount % 6 == 0))
        RenderMinimap();

    Clear();

    // Update actor poses/transforms before either scene or shadow rendering.
    DrawAgentModels();

    auto* pickingRTV = m_assetSelectionEnabled
        ? m_deviceResources->GetPickingRenderTargetView() : nullptr;

    // The water waits for the characters (RenderWater below), so what stands in it shows through.
    m_mapRenderer->SetWaterDrawnByHost(true);
    // The see-through props wait too (RenderGhostMeshes below), for everything behind them.
    m_mapRenderer->GetMeshManager()->SetSkipGhostMeshes(true);
    m_mapRenderer->Render(SceneRTV(), pickingRTV, SceneDSV());
    m_mapRenderer->GetMeshManager()->SetSkipGhostMeshes(false);
    m_mapRenderer->SetWaterDrawnByHost(false);

    // Picking readback: only perform the expensive GPU->CPU copy on click
    if (m_assetSelectionEnabled && (GetAsyncKeyState(VK_LBUTTON) & 0x8000))
    {
        auto* ctx = m_deviceResources->GetD3DDeviceContext();
        if (m_deviceResources->GetMsaaLevelIndex() > 0) {
            ctx->ResolveSubresource(
                m_deviceResources->GetPickingNonMsaaTexture(), 0,
                m_deviceResources->GetPickingRenderTarget(), 0,
                m_deviceResources->GetBackBufferFormat());
            ctx->CopyResource(
                m_deviceResources->GetPickingStagingTexture(),
                m_deviceResources->GetPickingNonMsaaTexture());
        } else {
            ctx->CopyResource(
                m_deviceResources->GetPickingStagingTexture(),
                m_deviceResources->GetPickingRenderTarget());
        }

        POINT cursor;
        GetCursorPos(&cursor);
        ScreenToClient(m_hwnd, &cursor);
        m_hoveredPropMeshId = m_mapRenderer->GetObjectId(
            m_deviceResources->GetPickingStagingTexture(), cursor.x, cursor.y);
    }

    DrawFootprints();
    DrawLiveSelectionRing();   // a live match only: GW's ring under the target, before the characters
    DrawAgentShadows();
    DrawHeatmapOverlay();

    DrawFogOfWar();
    DrawCatapultDangerZones();

    DrawSkinnedAgentModels();
    // ...and, immediately after it, the recorded players who have a character of
    // their own. Two passes rather than one because a composed character needs its
    // own sub-pass order and its own program; the pass above skips exactly these.
    DrawPlayerVisuals();
    DrawWeaponModels();
    DrawGroundItemModels(/*secondaryView=*/false);   // [FLAG-2] the carryables lying in the world, as their own models
    if (m_liveMode) DrawLiveHeldWeapons();   // a live match: the player's hands come from the source
    // THE WATER, over the characters and their weapons as the client draws it: its alpha lets a
    // submerged body show through, tinted, under the reflection. Before it, the water's depth
    // cut every player off at the surface. The particles come after it, since they write no
    // depth and the water would otherwise be blended over the ones above the surface.
    m_mapRenderer->RenderWater(SceneRTV(), SceneDSV());
    // ...and the particles their headpieces carry, after the character so the head is already in
    // the depth buffer to hide the ones behind it.
    if (Camera* camera = m_mapRenderer->GetCamera())
    {
        DrawHeadpieceParticles(camera->GetView());
        DrawAgentEffects(camera->GetView());
        DrawProjectiles(camera->GetView());
    }

    // The animated props' additive glow (the teleporter rings): after the characters, so a
    // player inside a ring is lit by its near wall rather than drawn over it.
    m_mapRenderer->RenderAnimatedPropGlow(SceneRTV(), SceneDSV());

    // The props between the camera and the fight, over everything the frame has drawn so far.
    m_mapRenderer->RenderGhostMeshes(SceneRTV(), SceneDSV());


    DrawAgentCylinders();

    // The scene is finished: stretch it over the back buffer when it was drawn smaller.
    ResolveSceneScale();

    // THE GAME'S OWN POST-PROCESS, and it goes here on purpose: after the world and after the
    // characters, because the game applies it to the finished frame, and before the interface,
    // because the interface is drawn by us and was never in it.
    DrawSceneBloom();
    // Highlights greys out what is not in the moment: the finished picture, before the interface.
    DrawHighlightsFilter();

    // The character panels' portraits, into targets of their own, after the world and before the
    // interface that shows them.
    RenderCharacterPortraits();

    DrawImGuiOverlay();

    m_deviceResources->Present();
    RemoveCameraShake();
}

// ---------------------------------------------------------------------------
// Map name helpers
// ---------------------------------------------------------------------------


// ---------------------------------------------------------------------------
// ImGui overlay: menu bar + debug windows
// ---------------------------------------------------------------------------

void ReplayWindow::DrawImGuiOverlay()
{
    if (!m_imguiInitialized)
        InitImGui();

    ImGuiContext* prevCtx = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(m_imguiContext);

    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();

    // While a clip renders, the interface runs on the export's clock and sees no mouse, so no
    // pulse runs at the wrong speed and no hover or tooltip lands in a frame of the GIF.
    if (IsClipRendering())
    {
        ImGuiIO& clipIo = ImGui::GetIO();
        clipIo.DeltaTime = 1.f / static_cast<float>(m_clip.fps);
        clipIo.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }

    ApplyHighlightsMouseBlock();   // the clean screen's hidden panels take no mouse
    if (m_liveMode)
        LiveFeedScriptedMouse();   // the Trials self-test's clicks, into this window's ImGui only
    ImGui::NewFrame();

    // Top menu bar
    if (ImGui::BeginMainMenuBar())
    {
        if (ImGui::BeginMenu("File"))
        {
            if (ImGui::BeginMenu("Preferences"))
            {
                if (ImGui::MenuItem("Shortcuts"))
                    m_showShortcutPreferences = true;
                if (ImGui::MenuItem("Interface"))
                    m_showInterfacePrefs = true;
                if (ImGui::MenuItem("Graphics"))
                    m_showGraphicsPrefs = true;
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Rate Match"))
            {
                int cur = MatchRatings::Get().GetRating(m_matchMeta.folder_name);
                for (int i = 1; i <= 5; i++)
                {
                    char label[16];
                    snprintf(label, sizeof(label), "%d Star%s", i, i > 1 ? "s" : "");
                    if (ImGui::MenuItem(label, nullptr, cur == i))
                        MatchRatings::Get().SetRating(m_matchMeta.folder_name, (cur == i) ? 0 : i);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Clear Rating", nullptr, false, cur > 0))
                    MatchRatings::Get().SetRating(m_matchMeta.folder_name, 0);
                ImGui::EndMenu();
            }
            DrawShareLinkMenuItems();
            ImGui::Separator();
            if (ImGui::MenuItem("Take the replay tour", nullptr, false,
                                !m_liveMode && m_loadingPhase == LoadingPhase::Ready))
                tour::Start(tour::Tour::Replay, this);
            if (ImGui::MenuItem("Close Replay"))
            {
                PostMessage(m_hwnd, WM_CLOSE, 0, 0);
            }
            ImGui::EndMenu();
        }

        // Developer-only, and runtime-gated like the browser's own Debug menu,
        // so GWO_DEV reaches it in the exact binary that ships. A public build
        // shows only File; the ribbon toolbar is the way to everything else.
        if (GuiGlobalConstants::IsDeveloperMode() && ImGui::BeginMenu("Debug"))
        {
            ImGui::MenuItem("Agent Data", nullptr, &m_showAgentDataWindow);
            ImGui::MenuItem("Map Calibration", nullptr, &m_showMapCalibrationWindow);
            ImGui::MenuItem("Interpolation", nullptr, &m_showInterpolationWindow);
            ImGui::MenuItem("StoC Events", nullptr, &m_showStoCWindow);
            ImGui::MenuItem("Auto Camera Debug", nullptr, &m_autoCamShowDebug);
            ImGui::Separator();
            ImGui::MenuItem("Flag Timeline", nullptr, &m_showFlagDebugWindow);
            ImGui::MenuItem("Assets", nullptr, &m_showAssetInspector);
            ImGui::MenuItem("Agent 3D Models", nullptr, &m_showAgentModelWindow);
#if GWO_DEVELOPER
            // Compiled out of a public build, so GWO_DEV cannot bring these back.
            ImGui::MenuItem("Weapon Sockets", nullptr, &m_showWeaponSocketWindow);
            ImGui::MenuItem("Health Model",   nullptr, &m_showHealthModelWindow);
#endif
            ImGui::EndMenu();
        }

        if (m_replayCtx.agentParseProgress && !m_replayCtx.agentsLoaded)
        {
            int done = m_replayCtx.agentParseProgress->files_done.load();
            int total = m_replayCtx.agentParseProgress->files_total.load();
            auto label = std::format("  Parsing agents... {}/{}", done, total);
            ImGui::TextDisabled("%s", label.c_str());
        }
        if (m_replayCtx.stocParseProgress && !m_replayCtx.stocLoaded)
        {
            int done = m_replayCtx.stocParseProgress->files_done.load();
            int total = m_replayCtx.stocParseProgress->files_total.load();
            auto label = std::format("  Parsing StoC... {}/{}", done, total);
            ImGui::TextDisabled("%s", label.c_str());
        }

        ImGui::EndMainMenuBar();
    }

    // A live match has no recording to scrub: no ribbon, transport or event timeline.
    if (!m_liveMode)
    {
        DrawRibbonToolbar();
        DrawTimelineController();
    }
    DrawAgentModelLoadingBanner();
    if (!m_liveMode)
        DrawEventTimeline();

    if (m_showAgentDataWindow)
        DrawAgentDataWindow();

    if (m_showMapCalibrationWindow)
        DrawMapCalibrationWindow();

    if (m_showInterpolationWindow)
        DrawInterpolationWindow();

    if (m_showStoCWindow)
        DrawStoCWindow();

    if (m_showFlagDebugWindow)
        DrawFlagDebugWindow();

    if (m_showAssetInspector)
        DrawAssetInspectorWindow();

#if GWO_DEVELOPER
    if (m_showWeaponSocketWindow)
        DrawWeaponSocketWindow();
    DrawHealthModelWindow();
#endif

    if (m_showAgentModelWindow)
    {
        ImGui::SetNextWindowSize(ImVec2(300, 160), ImGuiCond_FirstUseEver);
        if (ImGui::Begin("Agent 3D Models", &m_showAgentModelWindow))
        {
            bool prevToggle = m_useAgentModels;
            ImGui::Checkbox("Enable 3D Agent Models", &m_useAgentModels);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Replace NPC/spirit cylinders with actual GW models");
            if (m_useAgentModels != prevToggle)
                GuiGlobalConstants::use_3d_agent_models = m_useAgentModels;

            if (m_useAgentModels && !m_agentModelsLoaded)
                LoadAgentModels();

            if (m_useAgentModels && !prevToggle && m_agentModelsLoaded)
            {
                // Turning on: meshes will be shown by DrawAgentModels()
            }
            if (!m_useAgentModels && prevToggle && m_agentModelsLoaded)
            {
                // Turning off: hide all agent model meshes
                auto* meshMgr = m_mapRenderer->GetMeshManager();
                for (auto& [slotKey, meshIds] : m_agentMeshIds)
                    for (int mid : meshIds)
                        meshMgr->SetMeshShouldRender(mid, false);
            }

            ImGui::SliderFloat("Model Scale", &m_agentModelScale, 0.1f, 5.0f, "%.2f");
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Scale factor for agent 3D models");
            ImGui::Checkbox("Smooth animation blending", &m_gwAnimationBlending);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Blend between animations as Guild Wars does: 0.2 s crossfades, smoothed loops and hit flinches.\nOff: every change cuts straight to the new pose.");

            ImGui::Checkbox("Character shadows (preview)", &m_showAgentShadows);
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Animated silhouette masks with circular fallback. Bridge receivers are not available yet.");
            ImGui::Checkbox("Terrain and prop shadows (preview)", &m_showTerrainShadows);
            if (m_showAgentShadows) {
                ImGui::SliderFloat("Shadow strength", &m_shadowStrength, 0.f, 1.f, "%.2f");
                ImGui::Checkbox("Animated silhouettes", &m_showSilhouetteShadows);
                ImGui::Checkbox("Original shadow distance limit", &m_originalShadowDistanceLimit);
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("Fade out at 1,500 units from the camera. Leave off for wide Observer camera views.");
                ImGui::TextDisabled("Shadow candidates: %zu | Drawn: %u | Elevated: %u",
                    m_shadowCasters.size(), m_agentShadows.DrawnCount(), m_agentShadows.ReceiverSkipCount());
                ImGui::TextDisabled("Silhouette masks: %u / 32", m_silhouetteShadowCount);
                const auto& shadowError = m_shadowLoadError.empty() ? m_agentShadows.Error() : m_shadowLoadError;
                if (!shadowError.empty()) ImGui::TextWrapped("%s", shadowError.c_str());
            }

            ImGui::Separator();
            if (m_agentModelsLoaded) {
                ImGui::Text("Loaded: %d unique models, %d model slots",
                    (int)m_agentModelTemplates.size(), (int)m_agentMeshIds.size());

                if (ImGui::TreeNode("Agent Model Diagnostics"))
                {
                    if (ImGui::BeginTable("AgentModelDiag", 7,
                        ImGuiTableFlags_RowBg | ImGuiTableFlags_Borders | ImGuiTableFlags_ScrollY,
                        ImVec2(0, 300)))
                    {
                        ImGui::TableSetupColumn("ID",      ImGuiTableColumnFlags_WidthFixed, 35);
                        ImGui::TableSetupColumn("Type",    ImGuiTableColumnFlags_WidthFixed, 55);
                        ImGui::TableSetupColumn("Mdl",     ImGuiTableColumnFlags_WidthFixed, 35);
                        ImGui::TableSetupColumn("Tm",      ImGuiTableColumnFlags_WidthFixed, 25);
                        ImGui::TableSetupColumn("Hash",    ImGuiTableColumnFlags_WidthFixed, 65);
                        ImGui::TableSetupColumn("Mesh#",   ImGuiTableColumnFlags_WidthFixed, 40);
                        ImGui::TableSetupColumn("Render Status", ImGuiTableColumnFlags_WidthStretch);
                        ImGui::TableHeadersRow();

                        for (auto& [agentId, ard] : m_replayCtx.agents)
                        {
                            if (ard.type != AgentType::Player && ard.type != AgentType::NPC
                                && ard.type != AgentType::Spirit && ard.type != AgentType::Unknown)
                                continue;
                            // Report the slot on screen, not the base skin: a player in an
                            // avatar form is drawn from a different model, hash and mesh set.
                            uint32_t worn = ard.modelIdAtTime(m_debugTimeline);
                            if (LookupAvatarFileHash(worn) == 0) worn = 0;
                            const int slotKey = worn ? AvatarSlotKey(agentId, worn) : agentId;

                            ImGui::TableNextRow();
                            ImGui::TableSetColumnIndex(0); ImGui::Text("%d", agentId);
                            ImGui::TableSetColumnIndex(1); ImGui::Text("%s", AgentTypeName(ard.type));
                            ImGui::TableSetColumnIndex(2);
                            if (worn)
                                ImGui::Text("%u (%s)", ard.modelId, AvatarFormName(worn));
                            else
                                ImGui::Text("%u", ard.modelId);
                            ImGui::TableSetColumnIndex(3); ImGui::Text("%u", ard.teamId);

                            auto cacheIt = m_agentFileHashCache.find(slotKey);
                            ImGui::TableSetColumnIndex(4);
                            if (cacheIt != m_agentFileHashCache.end())
                                ImGui::Text("0x%X", cacheIt->second);
                            else
                                ImGui::TextDisabled("none");
                            auto meshIt = m_agentMeshIds.find(slotKey);
                            ImGui::TableSetColumnIndex(5);
                            if (meshIt != m_agentMeshIds.end())
                                ImGui::Text("%d", (int)meshIt->second.size());
                            else
                                ImGui::TextDisabled("-");
                            ImGui::TableSetColumnIndex(6);
                            auto statusIt = m_agentModelRenderStatus.find(slotKey);
                            if (statusIt != m_agentModelRenderStatus.end())
                                ImGui::TextWrapped("%s", statusIt->second.c_str());
                            else
                                ImGui::TextDisabled("n/a");
                        }
                        ImGui::EndTable();
                    }

                    if (ImGui::TreeNode("Model 174 agents (all types)"))
                    {
                        for (auto& [agentId, ard] : m_replayCtx.agents)
                        {
                            if (ard.modelId != 174) continue;
                            ImGui::Text("Agent %d: type=%s team=%u amt=0x%X",
                                        agentId, AgentTypeName(ard.type), ard.teamId, ard.agentModelType);
                        }
                        ImGui::TreePop();
                    }

                    ImGui::TreePop();
                }
            } else if (m_useAgentModels) {
                ImGui::TextDisabled("Loading models...");
            } else {
                ImGui::TextDisabled("Enable to load models from DAT");
            }
        }
        ImGui::End();
    }

    if (m_showShortcutPreferences)
    {
        ImGui::OpenPopup("Shortcut Preferences");
        m_showShortcutPreferences = false;
    }
    DrawShortcutPreferences();

    DrawInterfacePreferences();
    DrawGraphicsPreferences();

    DrawPartyWindows();
    DrawPlayerContextMenu();
    DrawCombatLog();
    DrawBattleLedgerPanel();
    DrawStatsPanel();
    DrawPlayerInfoPanel();
    DrawPianoRollPanel();
    DrawHighlightsPanel();
    DrawNotepad();
    DrawNameFilterPanel();
    DrawPiPPanel();
    DrawMinimapPanel();

    {
        auto lutGetter = [this](HeatmapPalette p) -> ID3D11ShaderResourceView* {
            return m_heatmapRenderer.GetLutSRV(p);
        };

        // Heatmap floating panel
        if (m_heatmapSettings.show)
        {
            std::vector<AgentMenuEntry> hmAgents;
            if (m_agentsClassified)
            {
                auto* dev = m_deviceResources->GetD3DDevice();
                for (int id : m_playerIds)
                {
                    auto it = m_replayCtx.agents.find(id);
                    if (it == m_replayCtx.agents.end()) continue;
                    const auto& ard = it->second;
                    std::string label = ard.playerName.empty()
                        ? ard.categoryName : ard.playerName;
                    ImTextureID icon = (ard.primaryProf > 0)
                        ? LoadProfIcon(dev, ard.primaryProf) : nullptr;
                    hmAgents.push_back({ id, label, ard.teamId, icon });
                }
            }
            size_t prevLayerCount = m_heatmapSettings.layers.size();
            m_panelLayout.ApplyPosition("heatmap");
            bool hmChanged = DrawHeatmapPanel(m_heatmapSettings, hmAgents, lutGetter);
            m_panelLayout.TrackWindowByName("heatmap", "Heatmap");
            if (hmChanged)
            {
                size_t newCount = m_heatmapSettings.layers.size();
                if (newCount != prevLayerCount)
                {
                    m_heatmapAccumulator.EnsureLayerCount(newCount);
                    if (m_heatmapInitialized)
                        m_heatmapRenderer.EnsureLayerTextures(
                            m_deviceResources->GetD3DDevice(), newCount);
                }
                m_heatmapAccumulator.MarkAllLayersDirty();
                ResolveHeatmapLayers();
                SaveHeatmapSettings();
            }
        }

        DrawHeatmapLegend(m_heatmapSettings, lutGetter);
    }

    {
        Camera* cam = m_mapRenderer->GetCamera();
        XMMATRIX annVP = cam->GetView() * cam->GetProj();
        auto annViewport = m_deviceResources->GetScreenViewport();
        m_annotationMgr.Update(m_terrain.get(), annVP,
                               annViewport.Width, annViewport.Height,
                               cam->GetPosition3f(), m_debugTimeline);
    }
    m_annotationMgr.SetIconDevice(m_deviceResources->GetD3DDevice());
    m_annotationMgr.RenderToolbar(&m_panelLayout);
    m_annotationMgr.RenderDrawModeIndicator();
    DrawSoundFxPanel(m_audioEngine.get(), m_showSoundFxPanel);
    SaveSoundSettingsIfChanged();

    // Everything below paints into the background draw list, so the panels
    // stay readable on top of it.  Call order is the stacking order there:
    // ground decals first, then the agents, then what floats above them.
    DrawRangeRings();
    DrawSpiritRanges();
    DrawWurmsShrineCaptureRadius();
    DrawAgentOverlay();
    // Over the main view's labels: Highlights' right half, when two moments play at once, and the
    // moment cards.
    DrawHighlightsSplit();
    DrawHighlightsCard();
    DrawFlags();
    DrawBundleItems();
    DrawSkillLasers();
    UpdateIncomingEffects();
    RenderIncomingEffects();
    RenderEnergyPopsOverPlayers();
    UpdateSpeechBubbles();
    RenderSpeechBubbles();
    {
        Camera* cam = m_mapRenderer->GetCamera();
        XMMATRIX annVP = cam->GetView() * cam->GetProj();
        auto annViewport = m_deviceResources->GetScreenViewport();
        m_annotationMgr.RenderDrawings(annVP, annViewport.Width,
                                       annViewport.Height, m_debugTimeline);
    }
    DrawFollowedAgentHUD();
    DrawFocusedPlayerHud();
    DrawRangeRingToolbar();
    DrawSkillLaserPanel();
    DrawFogOfWarToolbar();
    DrawMoralePanel();
    DrawCharacterPanels();
    DrawLordDamagePanel();
    DrawAutoCameraPanel();
    DrawAutoCameraDebugPanel();

    if (!m_liveMode)   // a live match has no countdown or match clock
        DrawMatchTimer();
    DrawFlagEventMessages();
    DrawJumboMessages();
    DrawMoraleBoostTimers();

    // Asset selection consumes the left-click before it becomes a pan
    if (m_leftClickPending && m_assetSelectionEnabled && !ImGui::GetIO().WantCaptureMouse)
    {
        m_leftClickPending = false;
        auto it = m_meshIdToPropIndex.find(m_hoveredPropMeshId);
        int newProp = (it != m_meshIdToPropIndex.end())
            ? static_cast<int>(it->second) : -1;
        SetPickedProp(newProp);
    }

    // Commit deferred left-click to pan if no agent was clicked
    if (m_leftClickPending && !m_annotationMgr.IsDrawModeActive())
    {
        m_leftClickPending = false;
        m_leftMouseDown = true;
        ClosePlayerInfoPanel();
        // Pin the cursor to the click point for the whole pan, as the right
        // drag does. Moving it back on each WM_INPUT alone let it drift, so on
        // release it could reappear where the drag ended.
        SetCursorPos(m_mouseDragOrigin.x, m_mouseDragOrigin.y);
        RECT clip = { m_mouseDragOrigin.x, m_mouseDragOrigin.y,
                      m_mouseDragOrigin.x + 1, m_mouseDragOrigin.y + 1 };
        ClipCursor(&clip);
        ShowCursor(FALSE);
        if (!m_rightMouseDown)
            SetCapture(m_hwnd);
    }

    // Keyboard shortcuts — uses GetAsyncKeyState directly so hotkeys work even
    // without Win32 keyboard focus.  Only active when our process is in the
    // foreground and no text input is active.
    {
        DWORD fgPid = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &fgPid);
        bool processActive = (fgPid == GetCurrentProcessId());
        // A live window in front has the keyboard for the Trials module's keys alone: no replay
        // shortcut acts then, in this window or another (the self-test's seam says what is in front).
        if (g_keyboardSeam.active)
            processActive = g_keyboardSeam.front == KeyboardSeam::Front::Recorded;
        else if (LiveWindowInFront())
            processActive = false;

        // Alt+X and the clip's Escape come first: an Escape that closed the clip editor or
        // cancelled its export must not also drop follow mode.
        UpdateClipHotkeys(processActive && !m_liveMode);

        // A live window's keys are the Trials module's (the source reads them); none of these fire.
        if (processActive && !m_liveMode && !ImGui::GetIO().WantTextInput && !m_clSkillSearchFocused && !IsClipRendering() && !m_clip.dialogOpen)
        {
            const auto& hk = ReplayHotkeys::Get();

            // While a drawing tool is armed it claims a couple of letter keys.
            // Everything else stays live, so the replay can still be scrubbed
            // and paused mid-annotation. HotkeyPressed() must be called either
            // way — it is what advances the rising-edge state.
            // The player context menu owns the keyboard while open (arrows, Enter/Space, Escape);
            // HotkeyPressed() still runs so a key held through the menu does not fire afterwards.
            const bool menuOwnsKeys = m_playerMenuBlocksHotkeys;
            // The shortcuts are single keys: none fires with Ctrl held, so Ctrl+F (the search
            // bar) does not also toggle Fog of War.
            const bool ctrlHeld = ImGui::GetIO().KeyCtrl;
            auto HotkeyFired = [&](int key) {
                bool fired = HotkeyPressed(key);
                return fired && !m_annotationMgr.ClaimsKey(key) && !menuOwnsKeys && !ctrlHeld;
            };

            // Escape doubles as "disarm the drawing tool"; if it was used for
            // that this frame it must not also drop follow mode.
            // Highlights' clean screen takes Escape first: it brings the interface back.
            if (HotkeyFired(hk.exitFollowMode) && !LeaveHighlightsCleanScreen()
                && m_cameraMode == CameraMode::FollowAgent
                && !m_annotationMgr.EscapeConsumedThisFrame() && !m_clip.escConsumed)
                ExitFollowMode();

            float maxT = std::max(1.f, m_replayCtx.maxReplayTime);

            // Configurable 5s hotkeys (skip if bound to arrow keys — arrows are handled below)
            bool rew5isArrow = (hk.rewind5s  == ImGuiKey_LeftArrow  || hk.rewind5s  == ImGuiKey_RightArrow);
            bool fwd5isArrow = (hk.forward5s == ImGuiKey_LeftArrow  || hk.forward5s == ImGuiKey_RightArrow);
            if (!rew5isArrow && HotkeyFired(hk.rewind5s))
                m_debugTimeline = std::max(0.f, m_debugTimeline - 5.f);
            if (!fwd5isArrow && HotkeyFired(hk.forward5s))
                m_debugTimeline = std::min(maxT, m_debugTimeline + 5.f);

            // Arrow keys: tap = ±1s, hold = continuous ±1s at repeat rate
            // (the comms Sync editor, hovered or focused, takes Left/Right to nudge its clip)
            const bool commsOwnsArrows = CommsEditorOwnsKeys();
            if (!menuOwnsKeys && !commsOwnsArrows && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, true))
                m_debugTimeline = std::max(0.f, m_debugTimeline - 1.f);
            if (!menuOwnsKeys && !commsOwnsArrows && ImGui::IsKeyPressed(ImGuiKey_RightArrow, true))
                m_debugTimeline = std::min(maxT, m_debugTimeline + 1.f);

            // Up/Down arrows: tap = ±30s, hold = continuous ±30s at repeat rate
            if (!menuOwnsKeys && ImGui::IsKeyPressed(ImGuiKey_UpArrow, true))
                m_debugTimeline = std::min(maxT, m_debugTimeline + 30.f);
            if (!menuOwnsKeys && ImGui::IsKeyPressed(ImGuiKey_DownArrow, true))
                m_debugTimeline = std::max(0.f, m_debugTimeline - 30.f);

            if (HotkeyFired(hk.playPause))
                m_replayCtx.isPlaying = !m_replayCtx.isPlaying;

            // Step through the same speeds as the speed menu on the play bar.
            int speedStep = (HotkeyFired(hk.speedUp) ? 1 : 0) - (HotkeyFired(hk.speedDown) ? 1 : 0);
            if (speedStep != 0)
            {
                m_replayCtx.speedIndex    = std::clamp(m_replayCtx.speedIndex + speedStep, 0, kReplaySpeedCount - 1);
                m_replayCtx.playbackSpeed = kReplaySpeeds[m_replayCtx.speedIndex];
            }

            if (HotkeyFired(hk.toggleRangeRings))
            {
                m_showRangeRings = !m_showRangeRings;
                if (!m_showRangeRings)
                {
                    m_ringAgentFilter = -1;
                    m_ringHiddenAgents.clear();
                }
            }

            if (HotkeyFired(hk.toggleSkillLasers))
                m_showLaserPanel = !m_showLaserPanel;

            // Opening arms a tool and closing disarms it; AnnotationManager
            // handles both off the visibility change.
            if (HotkeyFired(hk.toggleDrawingBar))
                m_annotationMgr.toolbar_visible = !m_annotationMgr.toolbar_visible;

            if (HotkeyFired(hk.toggleMoralePanel))
                m_showMoralePanel = !m_showMoralePanel;

            if (HotkeyFired(hk.toggleEventTimeline))
                m_showEventTimeline = !m_showEventTimeline;

            if (HotkeyFired(hk.toggleLordDamage))
                m_showLordDamagePanel = !m_showLordDamagePanel;

            if (HotkeyFired(hk.toggleAutoCamera))
            {
                m_autoCameraEnabled = !m_autoCameraEnabled;
                if (m_autoCameraEnabled)
                    m_autoCamState = AutoCameraState{};
                else
                    ExitFollowMode();
            }

            if (HotkeyFired(hk.toggleFogOfWar) && !m_topViewActive)
            {
                if (m_fogPerspective > 0) {
                    m_fogLastActive = m_fogPerspective;
                    m_fogPerspective = 0;
                    m_fogPlayerAgent = -1;
                } else {
                    m_fogPerspective = m_fogLastActive;
                }
            }

            if (HotkeyFired(hk.toggleTopView))
            {
                if (m_topViewActive)
                    ExitTopView();
                else
                    EnterTopView();
            }

            if (HotkeyFired(hk.togglePianoRoll))
                m_showPianoRoll = !m_showPianoRoll;

            if (HotkeyFired(hk.toggleHighlights))
                ToggleHighlights();
            if (HotkeyFired(hk.nextHighlight))
                HighlightsStep(1);
            if (HotkeyFired(hk.prevHighlight))
                HighlightsStep(-1);

            if (HotkeyFired(hk.toggleHeatmap))
            {
                m_heatmapSettings.show = !m_heatmapSettings.show;
                SaveHeatmapSettings();
            }

            if (HotkeyFired(hk.toggleMinimap))
                m_minimapEnabled = !m_minimapEnabled;

            if (HotkeyFired(hk.addBookmark))
                m_annotationMgr.BeginAddBookmark();
        }
    }

    // Sync panel visibility and auto-save layout if anything changed
    m_panelLayout.SyncVisibilityFromPointers();
    uint64_t stateHash = ComputePanelStateHash();
    bool stateChanged = (stateHash != m_lastPanelStateHash);
    if (stateChanged)
        m_lastPanelStateHash = stateHash;
    if (m_panelLayout.IsDirty() || stateChanged)
        SaveUILayout();

    // Determine cursor mode, then apply drag overrides before committing.
    UpdateCursorMode();
    // The clip box's resize arrows, asked for while it was drawn last frame. Set here, at the
    // frame's one cursor decision, so the cursor is not switched twice a frame (it flickered).
    if (m_clip.cursorWanted >= 0)
        g_CurrentCursor = static_cast<CursorMode>(m_clip.cursorWanted);
    if (m_annotationMgr.toolbar_visible)
    {
        // Annotation cursor set — only while the drawing toolbar is open, so
        // normal replay use keeps the standard cursors. Panels and widgets
        // still get the standard set even here.
        if (m_annotationMgr.IsDrawingStroke())
            g_CurrentCursor = CursorMode::DrawActive;
        else if (m_rightMouseDown)
            g_CurrentCursor = CursorMode::CameraLook;
        else if (m_leftMouseDown)
            g_CurrentCursor = CursorMode::Hidden;
        else if (!ImGui::GetIO().WantCaptureMouse)
        {
            // Over the 3D view. This wins over whatever UpdateCursorMode()
            // picked: ImGui reports a hover cursor for the scene too, and
            // the tool state is what should decide here.
            //
            // Only the eraser gets its own cursors; the shape tools and the
            // cursor tool all share the plain pointer.
            if (m_annotationMgr.active_tool == AnnotationManager::ERASER)
                g_CurrentCursor = m_annotationMgr.IsEraserOverTarget()
                                ? CursorMode::EraseTarget
                                : CursorMode::EraseIdle;
            else
                g_CurrentCursor = CursorMode::DrawPointer;
        }
    }
    else if (m_leftMouseDown)
        g_CurrentCursor = CursorMode::Hidden;
    else if (m_rightMouseDown)
        g_CurrentCursor = CursorMode::Precision;

    // Minimap draws its own software cursor: hide the OS cursor while over it.
    if (m_minimapCursorActive)
        g_CurrentCursor = CursorMode::Hidden;

    // Still building the map: the hourglass outranks everything above, since
    // none of those interactions are available yet.
    if (m_loadingPhase != LoadingPhase::Ready && m_loadingPhase != LoadingPhase::Error)
        g_CurrentCursor = CursorMode::Wait;

    ApplyCursor();

    // Cache for next Update() — suppresses WASD camera polling while a text widget is active
    m_imguiWantTextInput = ImGui::GetIO().WantTextInput;

    // Draw post-loading match info overlay (synced to replay timeline)
    if (m_liveMode)
        m_matchOverlayActive = false;
    if (m_matchOverlayActive)
    {
        constexpr float kOverlayVisibleSec = 2.0f;
        constexpr float kOverlayFadeSec    = 2.0f;
        constexpr float kOverlayTotalSec   = kOverlayVisibleSec + kOverlayFadeSec;
        float overlayElapsed = m_debugTimeline - m_matchOverlayStartTime;
        if (overlayElapsed < 0.f)
            overlayElapsed = 0.f;
        if (overlayElapsed < kOverlayTotalSec)
        {
            float fadeT = (overlayElapsed <= kOverlayVisibleSec)
                ? 1.f
                : 1.f - std::clamp((overlayElapsed - kOverlayVisibleSec) / kOverlayFadeSec, 0.f, 1.f);
            ImDrawList* fgDl = ImGui::GetBackgroundDrawList();
            ImVec2 disp = ImGui::GetIO().DisplaySize;
            DrawMatchInfoOverlay(fgDl, disp, fadeT);
        }
    }

    if (m_liveMode)
        DrawLiveHud();

    // Last, so the clip's box sits over every panel and its tag over the whole interface.
    DrawClipEditor();

    // The discovery tour over all of it (ui/DiscoveryTour.h); never in a live (Trials) window.
    {
        ProcessTourShot();
        RegisterTourActions();
        tour::Host host;
        host.tour = tour::Tour::Replay;
        host.window = this;
        host.onScreen = !m_liveMode && m_loadingPhase == LoadingPhase::Ready && !m_clipSelfTestShotPending;
        host.searchOpen = m_searchOpen;
        host.spoilersHidden = SpoilersHidden();
        host.keyName = &TourKeyName;
        host.titleFont = m_latoBold;
        tour::Frame(host);
    }

    ImGui::Render();
    // Highlights' clean screen leaves only what floats over the world and the moment cards.
    FilterHighlightsDrawData(ImGui::GetDrawData());
    RenderImGuiWithClipCapture(ImGui::GetDrawData());
    if (m_liveMode)
        LiveAfterRender();

    ImGui::SetCurrentContext(prevCtx);
}

// ---------------------------------------------------------------------------
// Map calibration transform: save / load
// ---------------------------------------------------------------------------

static constexpr const char* kCalibrationFile = "map_transforms.txt";

void SaveMapTransform(int mapId, const MapTransform& t)
{
    std::map<int, MapTransform> all;
    {
        std::ifstream in(kCalibrationFile);
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty() || line[0] == '#') continue;
            int id;
            float ox, oy, oz, sx, sy, sz, rot;
            int fx, fy, fz, syz, sxz, sxy;
            if (sscanf_s(line.c_str(), "%d %f %f %f %f %f %f %f %d %d %d %d %d %d",
                         &id, &ox, &oy, &oz, &sx, &sy, &sz, &rot,
                         &fx, &fy, &fz, &syz, &sxz, &sxy) == 14)
            {
                all[id] = { ox, oy, oz, sx, sy, sz, rot,
                            fx != 0, fy != 0, fz != 0,
                            syz != 0, sxz != 0, sxy != 0 };
            }
        }
    }
    all[mapId] = t;
    {
        std::ofstream out(kCalibrationFile);
        out << "# map_id offX offY offZ scaleX scaleY scaleZ rotation flipX flipY flipZ swapYZ swapXZ swapXY\n";
        for (auto& [id, mt] : all)
        {
            char buf[512];
            snprintf(buf, sizeof(buf),
                     "%d %.4f %.4f %.4f %.6f %.6f %.6f %.4f %d %d %d %d %d %d\n",
                     id, mt.offsetX, mt.offsetY, mt.offsetZ,
                     mt.scaleX, mt.scaleY, mt.scaleZ, mt.rotationDegrees,
                     mt.flipX ? 1 : 0, mt.flipY ? 1 : 0, mt.flipZ ? 1 : 0,
                     mt.swapYZ ? 1 : 0, mt.swapXZ ? 1 : 0, mt.swapXY ? 1 : 0);
            out << buf;
        }
    }
}

static MapTransform LoadMapTransform(int mapId, bool* found)
{
    if (found) *found = false;
    std::ifstream in(kCalibrationFile);
    if (!in.is_open()) return {};
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        int id;
        float ox, oy, oz, sx, sy, sz, rot;
        int fx, fy, fz, syz, sxz, sxy;
        if (sscanf_s(line.c_str(), "%d %f %f %f %f %f %f %f %d %d %d %d %d %d",
                     &id, &ox, &oy, &oz, &sx, &sy, &sz, &rot,
                     &fx, &fy, &fz, &syz, &sxz, &sxy) == 14)
        {
            if (id == mapId) {
                if (found) *found = true;
                return { ox, oy, oz, sx, sy, sz, rot,
                         fx != 0, fy != 0, fz != 0,
                         syz != 0, sxz != 0, sxy != 0 };
            }
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// Agent Overlay: full calibration transform pipeline + rendering
// ---------------------------------------------------------------------------

ImU32 GetAgentTeamColor(uint8_t teamId)
{
    switch (teamId) {
    case Team::Red:  return IM_COL32(0xFF, 0x4A, 0x4A, 0xFF);
    case Team::Blue: return IM_COL32(0x2A, 0x8C, 0xFF, 0xFF);
    default:         return IM_COL32(0xAA, 0xAA, 0xAA, 0xFF);
    }
}

// Binary search: find index of last snapshot with time <= t
int FindSnapshotIndex(const std::vector<AgentSnapshot>& snaps, float t)
{
    int lo = 0, hi = static_cast<int>(snaps.size()) - 1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if (snaps[mid].time <= t) lo = mid; else hi = mid - 1;
    }
    return lo;
}

// Snap to the nearest snapshot <= t (no blending). Used for flags and
// when interpolation is disabled.
void SnapAgentPosition(const AgentReplayData& ard, float t,
                              float& outX, float& outY, float& outZ)
{
    const auto& snaps = ard.snapshots;
    if (snaps.empty()) { outX = outY = outZ = 0.f; return; }
    if (t <= snaps.front().time) {
        outX = snaps.front().x; outY = snaps.front().y; outZ = snaps.front().z; return;
    }
    if (t >= snaps.back().time) {
        outX = snaps.back().x; outY = snaps.back().y; outZ = snaps.back().z; return;
    }
    int idx = FindSnapshotIndex(snaps, t);
    outX = snaps[idx].x; outY = snaps[idx].y; outZ = snaps[idx].z;
}

// Stationary threshold: if both bracketing snapshots are within this distance
// per axis (game units), skip interpolation to avoid micro-jitter from data noise.
// Matches the RAW_COORDINATE_EPSILON from the working website implementation.
static constexpr float kStationaryEpsilon = 1.0f;

// Original linear interpolation (legacy behavior).
static void LinearInterpolatePosition(const AgentReplayData& ard, float t,
                                      float& outX, float& outY, float& outZ)
{
    const auto& snaps = ard.snapshots;
    if (snaps.empty()) { outX = outY = outZ = 0.f; return; }
    if (t <= snaps.front().time) {
        outX = snaps.front().x; outY = snaps.front().y; outZ = snaps.front().z; return;
    }
    if (t >= snaps.back().time) {
        outX = snaps.back().x; outY = snaps.back().y; outZ = snaps.back().z; return;
    }
    int lo = FindSnapshotIndex(snaps, t);
    auto& s0 = snaps[lo];
    if (lo + 1 < static_cast<int>(snaps.size())) {
        auto& s1 = snaps[lo + 1];

        if (fabsf(s1.x - s0.x) <= kStationaryEpsilon &&
            fabsf(s1.y - s0.y) <= kStationaryEpsilon &&
            fabsf(s1.z - s0.z) <= kStationaryEpsilon) {
            outX = s0.x; outY = s0.y; outZ = s0.z;
            return;
        }

        float dt = s1.time - s0.time;
        float a = (dt > 0.001f) ? (t - s0.time) / dt : 0.f;
        outX = s0.x + (s1.x - s0.x) * a;
        outY = s0.y + (s1.y - s0.y) * a;
        outZ = s0.z + (s1.z - s0.z) * a;
    } else {
        outX = s0.x; outY = s0.y; outZ = s0.z;
    }
}

// Find the last MOVE_TO_POINT event at or before time t (binary search).
// Returns -1 if none exists.
int FindMoveEventIndex(const std::vector<MoveToPointEvent>& moves, float t)
{
    if (moves.empty()) return -1;
    int lo = 0, hi = static_cast<int>(moves.size()) - 1, result = -1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (moves[mid].time <= t) { result = mid; lo = mid + 1; }
        else { hi = mid - 1; }
    }
    return result;
}

// Improved interpolation: MOVE_TO_POINT aware.
//   - For small gaps (<= gapThreshold): pure linear lerp
//   - For large gaps: use MOVE_TO_POINT target as movement direction anchor
//     blended with linear interpolation via velocityInfluence slider.
//   - If no MOVE_TO_POINT exists for the interval, pure linear interpolation.
static void ImprovedInterpolatePosition(const AgentReplayData& ard, float t,
                                        const InterpolationSettings& s,
                                        float& outX, float& outY, float& outZ)
{
    const auto& snaps = ard.snapshots;
    if (snaps.empty()) { outX = outY = outZ = 0.f; return; }
    if (t <= snaps.front().time) {
        outX = snaps.front().x; outY = snaps.front().y; outZ = snaps.front().z; return;
    }
    if (t >= snaps.back().time) {
        outX = snaps.back().x; outY = snaps.back().y; outZ = snaps.back().z; return;
    }

    int lo = FindSnapshotIndex(snaps, t);
    auto& prev = snaps[lo];

    if (lo + 1 >= static_cast<int>(snaps.size())) {
        outX = prev.x; outY = prev.y; outZ = prev.z;
        return;
    }
    auto& next = snaps[lo + 1];

    if (fabsf(next.x - prev.x) <= kStationaryEpsilon &&
        fabsf(next.y - prev.y) <= kStationaryEpsilon &&
        fabsf(next.z - prev.z) <= kStationaryEpsilon) {
        outX = prev.x; outY = prev.y; outZ = prev.z;
        return;
    }

    float gap = next.time - prev.time;
    float alpha = (gap > 0.001f) ? (t - prev.time) / gap : 0.f;

    // Base linear interpolation
    float lx = prev.x + (next.x - prev.x) * alpha;
    float ly = prev.y + (next.y - prev.y) * alpha;
    float lz = prev.z + (next.z - prev.z) * alpha;

    // MOVE_TO_POINT directional prediction for large gaps
    if (gap > s.gapThreshold && s.velocityInfluence > 0.f)
    {
        int moveIdx = FindMoveEventIndex(ard.moveEvents, t);
        if (moveIdx >= 0)
        {
            auto& move = ard.moveEvents[moveIdx];

            // Direction from previous snapshot position toward the MOVE_TO_POINT target
            float dx = move.targetX - prev.x;
            float dy = move.targetY - prev.y;
            float dist = sqrtf(dx * dx + dy * dy);

            if (dist > 1.f)
            {
                // Estimate speed from the distance between the two bracketing snapshots
                float speed = sqrtf((next.x - prev.x) * (next.x - prev.x) +
                                    (next.y - prev.y) * (next.y - prev.y)) / gap;

                float dirX = dx / dist;
                float dirY = dy / dist;
                float dt = t - prev.time;

                float px = prev.x + dirX * speed * dt;
                float py = prev.y + dirY * speed * dt;
                float pz = prev.z;

                float beta = (gap - s.gapThreshold) / 1.0f;
                if (beta > 1.f) beta = 1.f;
                beta *= s.velocityInfluence;

                outX = lx + (px - lx) * beta;
                outY = ly + (py - ly) * beta;
                outZ = lz + (pz - lz) * beta;
                return;
            }
        }
        // No applicable MOVE_TO_POINT — fall through to pure linear
    }

    outX = lx;
    outY = ly;
    outZ = lz;
}

// Internal dispatch: run the active interpolation mode (or snap when disabled).
static void DispatchInterpolation(const AgentReplayData& ard, float t,
                                  const InterpolationSettings& is,
                                  float& outX, float& outY, float& outZ)
{
    if (!is.enabled) {
        SnapAgentPosition(ard, t, outX, outY, outZ);
        return;
    }
    if (is.mode == InterpolationMode::OriginalLinear)
        LinearInterpolatePosition(ard, t, outX, outY, outZ);
    else
        ImprovedInterpolatePosition(ard, t, is, outX, outY, outZ);
}

// Unified entry point: routes through flag snap / disabled snap /
// original linear / improved, based on agent type and settings.
//
// Casting freeze is intentionally NOT applied here.  The snapshot data
// already reflects the game's movement freeze during casts — consecutive
// snapshots during a cast have nearly identical positions, so the
// stationary-detection epsilon in the lerp functions keeps the agent
// still without introducing a position discontinuity at cast boundaries.
//
// Death freeze interpolates to the moment the agent died instead of
// snapping to a raw snapshot, avoiding a teleport at the alive→dead edge.
void InterpolateAgentPosition(const AgentReplayData& ard, float t,
                                     const InterpolationSettings& is,
                                     float& outX, float& outY, float& outZ)
{
    // Flags and Spirits never interpolate — snap to nearest recorded position
    if (ard.type == AgentType::Flag || ard.type == AgentType::Spirit) {
        SnapAgentPosition(ard, t, outX, outY, outZ);
        return;
    }

    // Death freeze: interpolate to the moment of death so there is no
    // position jump at the alive→dead boundary.
    if (ard.isDeadAtTime(t)) {
        float deathT = ard.deathTransitionTime(t);
        DispatchInterpolation(ard, deathT, is, outX, outY, outZ);
        return;
    }

    DispatchInterpolation(ard, t, is, outX, outY, outZ);
}

std::string GetAgentLabel(const AgentReplayData& ard)
{
    if (!ard.cachedLabel.empty())
        return ard.cachedLabel;
    switch (ard.type) {
    case AgentType::Player:
        if (!ard.guildTag.empty())
            return ard.playerName + " [" + ard.guildTag + "]";
        return ard.playerName;
    case AgentType::NPC:               return ard.categoryName;
    case AgentType::Gadget:            return ard.categoryName;
    case AgentType::ObeliskFlagStand:  return ard.categoryName;
    case AgentType::Flag:              return "Flag";
    case AgentType::Spirit:            return ard.categoryName;
    case AgentType::Item:              return ard.categoryName;
    default:                           return std::format("Agent {}", ard.agent_id);
    }
}

XMFLOAT3 ApplyMapTransformToPos(float snapX, float snapY, float snapZ,
                                        const MapTransform& t)
{
    // 0. Base axis remap: GWCA (x,y,z_height) → GWMB (x, z_height, y)
    float px = snapX;
    float py = snapZ;
    float pz = snapY;

    // 1. Axis swaps
    if (t.swapYZ) { float tmp = py; py = pz; pz = tmp; }
    if (t.swapXZ) { float tmp = px; px = pz; pz = tmp; }
    if (t.swapXY) { float tmp = px; px = py; py = tmp; }

    // 2. Axis flips
    if (t.flipX) px = -px;
    if (t.flipY) py = -py;
    if (t.flipZ) pz = -pz;

    // 3. Rotation around Y axis
    if (t.rotationDegrees != 0.f) {
        float rad = t.rotationDegrees * (XM_PI / 180.f);
        float c = cosf(rad), s = sinf(rad);
        float rx = px * c - pz * s;
        float rz = px * s + pz * c;
        px = rx;
        pz = rz;
    }

    // 4. Offset
    px += t.offsetX;
    py += t.offsetY;
    pz += t.offsetZ;

    // 5. Scale
    px *= t.scaleX;
    py *= t.scaleY;
    pz *= t.scaleZ;

    return { px, py, pz };
}

bool ProjectToScreen(XMMATRIX viewProj, float vpW, float vpH,
                             const XMFLOAT3& worldPos, float& scrX, float& scrY)
{
    XMVECTOR clip = XMVector4Transform(
        XMVectorSet(worldPos.x, worldPos.y, worldPos.z, 1.f), viewProj);
    float w = XMVectorGetW(clip);
    if (w <= 0.001f) return false;
    float ndcX = XMVectorGetX(clip) / w;
    float ndcY = XMVectorGetY(clip) / w;
    scrX = (ndcX + 1.f) * 0.5f * vpW;
    scrY = (1.f - ndcY) * 0.5f * vpH;
    return (scrX > -200.f && scrX < vpW + 200.f &&
            scrY > -200.f && scrY < vpH + 200.f);
}


// ---------------------------------------------------------------------------
// Cylinder agent marker — 3D renderer
// ---------------------------------------------------------------------------


// ---------------------------------------------------------------------------
// Main thread: create GPU resources in batches (called per frame)
// Uses the EXACT same texture creation → remap → AddProp flow as the
// working synchronous LoadAgentModels to avoid the color regression.
// ---------------------------------------------------------------------------


// Forward declarations for icon loaders (defined later)

// Gradient helpers (used by cast bar rendering + texture building)
float LerpGradChannel(float a, float b, float t) { return a + (b - a) * t; }
void SampleGradient(const GradStop* stops, int n, float t,
                            float& outR, float& outG, float& outB)
{
    const GradStop* a = &stops[0];
    const GradStop* b = &stops[n - 1];
    for (int i = 0; i < n - 1; ++i)
    {
        if (t >= stops[i].pos && t <= stops[i + 1].pos)
        { a = &stops[i]; b = &stops[i + 1]; break; }
    }
    float lt = (b->pos - a->pos > 0.0001f) ? (t - a->pos) / (b->pos - a->pos) : 0.f;
    outR = LerpGradChannel(a->r, b->r, lt);
    outG = LerpGradChannel(a->g, b->g, lt);
    outB = LerpGradChannel(a->b, b->b, lt);
}

// ---------------------------------------------------------------------------
// Flag Debug Window — shows reconstructed FlagTimeline
// ---------------------------------------------------------------------------

const char* FlagLocationName(FlagLocation loc)
{
    switch (loc) {
    case FlagLocation::Base:    return "Base";
    case FlagLocation::Carried: return "Carried";
    case FlagLocation::Ground:  return "Ground";
    case FlagLocation::Stand:   return "Stand";
    }
    return "?";
}

const char* FlagEventTypeName(FlagTimelineEventType t)
{
    switch (t) {
    case FlagTimelineEventType::Spawn:       return "Spawn";
    case FlagTimelineEventType::Pickup:      return "Pickup";
    case FlagTimelineEventType::Drop:        return "Drop";
    case FlagTimelineEventType::Stick:       return "Stick";
    case FlagTimelineEventType::Return:      return "Return";
    case FlagTimelineEventType::GroundSpawn: return "GroundSpawn";
    }
    return "?";
}

const char* StandOwnerName(StandOwner o)
{
    switch (o) {
    case StandOwner::Neutral: return "Neutral";
    case StandOwner::Red:    return "Red";
    case StandOwner::Blue:     return "Blue";
    }
    return "?";
}

// ---------------------------------------------------------------------------
// ResolveAgentAtTime — find the correct incarnation entry for a given agent_id
// and timestamp, accounting for agent ID recycling.
// ---------------------------------------------------------------------------

int ReplayWindow::ResolveAgentAtTime(int agentId, float time) const
{
    constexpr float kTol = 0.5f;

    auto it = m_replayCtx.agents.find(agentId);
    if (it != m_replayCtx.agents.end())
    {
        const auto& ard = it->second;
        if (ard.lifecycleStart >= 0)
        {
            float t0 = ard.lifecycleStart - kTol;
            float t1 = (ard.lifecycleEnd >= 0) ? ard.lifecycleEnd + kTol : FLT_MAX;
            if (time >= t0 && time <= t1)
                return agentId;
        }
        else if (!ard.snapshots.empty())
        {
            float t0 = ard.snapshots.front().time - kTol;
            float t1 = ard.snapshots.back().time + kTol;
            if (time >= t0 && time <= t1)
                return agentId;
        }
    }

    auto incIt = m_incarnationMap.find(agentId);
    if (incIt != m_incarnationMap.end())
    {
        for (int sid : incIt->second)
        {
            auto sit = m_replayCtx.agents.find(sid);
            if (sit == m_replayCtx.agents.end()) continue;
            const auto& sard = sit->second;
            if (sard.lifecycleStart >= 0)
            {
                float t0 = sard.lifecycleStart - kTol;
                float t1 = (sard.lifecycleEnd >= 0) ? sard.lifecycleEnd + kTol : FLT_MAX;
                if (time >= t0 && time <= t1)
                    return sid;
            }
            else if (!sard.snapshots.empty())
            {
                float t0 = sard.snapshots.front().time - kTol;
                float t1 = sard.snapshots.back().time + kTol;
                if (time >= t0 && time <= t1)
                    return sid;
            }
        }
    }

    return agentId;
}

// ---------------------------------------------------------------------------
// Range Ring Rendering
// ---------------------------------------------------------------------------


// ---------------------------------------------------------------------------
// Scene overlays: Match Timer, Jumbo Messages, Morale Boost Timers
// ---------------------------------------------------------------------------

static float sVw(float pct) { return ImGui::GetMainViewport()->Size.x * pct; }
static float sVh(float pct) { return ImGui::GetMainViewport()->Size.y * pct; }

void FormatMMSS(char* buf, size_t bufSz, float seconds)
{
    int s = std::max(0, static_cast<int>(seconds));
    int m = s / 60;
    int ss = s % 60;
    snprintf(buf, bufSz, "%02d:%02d", m, ss);
}

static int JumboPartyToTeam(int partyValue)
{
    if (partyValue == 1635021873) return 1;
    if (partyValue == 1635021874) return 2;
    return 0;
}

const char* JumboMessageDisplayText(const std::string& msgType, int team)
{
    const char* side = Team::IsRed(team) ? "Red" : "Blue";
    static char buf[128];
    if      (msgType == "BASE_UNDER_ATTACK")       snprintf(buf, sizeof(buf), "%s Base Under Attack",       side);
    else if (msgType == "GUILD_LORD_UNDER_ATTACK")  snprintf(buf, sizeof(buf), "%s Guild Lord Under Attack",  side);
    else if (msgType == "CAPTURED_SHRINE")          snprintf(buf, sizeof(buf), "%s Captured Shrine",          side);
    else if (msgType == "NEUTRALIZED_SHRINE")       snprintf(buf, sizeof(buf), "%s neutralized Health Shrine", side);
    else if (msgType == "CAPTURED_TOWER")           snprintf(buf, sizeof(buf), "%s Captured Tower",           side);
    else if (msgType == "PARTY_DEFEATED")           snprintf(buf, sizeof(buf), "%s Party Defeated",           side);
    else if (msgType == "MORALE_BOOST")             snprintf(buf, sizeof(buf), "%s Morale Boost",             side);
    else if (msgType == "VICTORY")                  snprintf(buf, sizeof(buf), "%s Victory!",                 side);
    else if (msgType == "FLAWLESS_VICTORY")         snprintf(buf, sizeof(buf), "%s Flawless Victory!",        side);
    else                                            snprintf(buf, sizeof(buf), "%s %s",                       side, msgType.c_str());
    return buf;
}

// Helper: handle drag mode for an overlay element.
// Returns true if currently being dragged; updates the fraction-based position.
bool ReplayWindow::HandleOverlayDrag(int elementIdx, float* fracX, float* fracY,
                                      ImVec2 boxTL, ImVec2 boxBR)
{
    if (m_draggingUIElement != elementIdx) return false;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    dl->AddRect(ImVec2(boxTL.x - 2, boxTL.y - 2), ImVec2(boxBR.x + 2, boxBR.y + 2),
                IM_COL32(0xF5, 0xE4, 0x5A, 180), 4.f, 0, 2.f);
    dl->AddRectFilled(boxTL, boxBR, IM_COL32(0xF5, 0xE4, 0x5A, 30), 4.f);

    const ImGuiViewport* vp = ImGui::GetMainViewport();

    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left))
    {
        ImVec2 delta = ImGui::GetIO().MouseDelta;
        *fracX += delta.x / vp->Size.x;
        *fracY += delta.y / vp->Size.y;
        *fracX = std::clamp(*fracX, 0.f, 1.f);
        *fracY = std::clamp(*fracY, 0.f, 1.f);
    }

    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left))
    {
        m_draggingUIElement = -1;
        SaveUILayout();
    }
    return true;
}

// ---------------------------------------------------------------------------
// Timeline profession icon loader (Textures/professions/{id}.png — same as website)
// ---------------------------------------------------------------------------
ImTextureID LoadProfIconTimeline(ID3D11Device* device, int profId)
{
    if (profId < 1 || profId > 10) return nullptr;

    static ID3D11Device* s_dev = nullptr;
    static std::unordered_map<int, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_dev) { s_cache.clear(); s_dev = device; }

    auto it = s_cache.find(profId);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    static std::filesystem::path basePath;
    if (basePath.empty())
    {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        auto dir = std::filesystem::path(exePath).parent_path();
        for (int i = 0; i < 5; i++)
        {
            if (std::filesystem::exists(dir / "Textures" / "professions"))
            {
                basePath = dir / "Textures" / "professions";
                break;
            }
            if (!dir.has_parent_path() || dir == dir.parent_path()) break;
            dir = dir.parent_path();
        }
        if (basePath.empty())
            basePath = std::filesystem::path(exePath).parent_path() / "Textures" / "professions";
    }

    char fn[16]; snprintf(fn, sizeof(fn), "%d.png", profId);
    auto fullPath = basePath / fn;
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, &tex);
    if (FAILED(hr)) return nullptr;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) return nullptr;

    s_cache[profId] = srv;
    return (ImTextureID)srv.Get();
}

// ---------------------------------------------------------------------------
// NPC icon loader (Textures/NPC subfolder)
// ---------------------------------------------------------------------------
std::filesystem::path GetNPCIconBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "NPC"))
        {
            cached = dir / "Textures" / "NPC";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "NPC";
    return cached;
}

ImTextureID LoadNPCIcon(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetNPCIconBasePath() / std::filesystem::path(filename);
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, &tex);
    if (FAILED(hr)) return nullptr;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

// DDS variant for Textures/NPC (compressed game textures like GW.EXE_*.dds).
ImTextureID LoadNPCIconDDS(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetNPCIconBasePath() / std::filesystem::path(filename);
    if (!std::filesystem::exists(fullPath)) { s_cache[filename] = nullptr; return nullptr; }

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromDDSFile(fullPath.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) { s_cache[filename] = nullptr; return nullptr; }

    DirectX::ScratchImage decompressed;
    if (DirectX::IsCompressed(meta.format))
    {
        hr = DirectX::Decompress(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, decompressed);
        if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }
        image = std::move(decompressed);
    }

    DirectX::ScratchImage converted;
    if (image.GetMetadata().format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, &tex);
    if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}


ImTextureID LoadSkillIconFile(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetSkillIconsBasePath() / std::filesystem::path(filename);
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, &tex);
    if (FAILED(hr)) return nullptr;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

void ReplayWindow::DrawMatchTimer()
{
    ImFont* font = m_latoRegular ? m_latoRegular : ImGui::GetFont();
    float fontSize = font->FontSize;

    float curTime = m_debugTimeline;
    float matchTime = curTime - m_matchStartOffset;

    bool isCountdown = matchTime < 0.f;
    float absTime = fabsf(matchTime);
    FormatMMSS(m_timerBuf, sizeof(m_timerBuf), absTime);

    const char* label = isCountdown ? "Time to start:" : "Time Elapsed:";

    float labelFs = fontSize;
    float timeFs  = fontSize;

    ImVec2 labelSize = font->CalcTextSizeA(labelFs, FLT_MAX, 0.f, label);
    ImVec2 timeSize  = font->CalcTextSizeA(timeFs, FLT_MAX, 0.f, m_timerBuf);
    float boxW = std::max(labelSize.x, timeSize.x);
    float lineH = labelFs + 2.f;
    float boxH = lineH * 2.f;

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    float posX = m_uiLayout.useCustom ? m_uiLayout.timerX : 0.50f;
    float posY = m_uiLayout.useCustom ? m_uiLayout.timerY : 0.12f;
    float cx   = vp->Pos.x + vp->Size.x * posX;
    float topY = vp->Pos.y + vp->Size.y * posY;

    float padX, padY;
    if (isCountdown) { padX = 12.f; padY = 10.f; }
    else             { padX = 8.f;  padY = 4.f; }

    ImVec2 boxTL(cx - boxW * 0.5f - padX, topY);
    ImVec2 boxBR(cx + boxW * 0.5f + padX, topY + boxH + padY * 2.f);

    ImDrawList* dl = ImGui::GetBackgroundDrawList();

    if (isCountdown)
    {
        dl->AddRectFilled(boxTL, boxBR, IM_COL32(0, 0, 0, 204), 8.f);
        dl->AddRect(boxTL, boxBR, IM_COL32(0xB7, 0xB8, 0xB3, 0xFF), 8.f, 0, 1.f);
    }

    ImU32 goldCol = IM_COL32(0xF5, 0xE4, 0xB4, 0xFF);
    ImU32 shA     = IM_COL32(0, 0, 0, 204);
    ImU32 shB     = IM_COL32(0, 0, 0, 230);

    auto drawShadowedText = [&](ImFont* f, float fs, ImVec2 pos, ImU32 col, const char* txt)
    {
        dl->AddText(f, fs, ImVec2(pos.x, pos.y + 1), shA, txt);
        dl->AddText(f, fs, ImVec2(pos.x, pos.y + 1), shB, txt);
        dl->AddText(f, fs, pos, col, txt);
    };

    float labelX = cx - labelSize.x * 0.5f;
    float labelY = boxTL.y + padY;
    drawShadowedText(font, labelFs, ImVec2(labelX, labelY), goldCol, label);

    float timeX = cx - timeSize.x * 0.5f;
    float timeY = labelY + lineH;
    drawShadowedText(font, timeFs, ImVec2(timeX, timeY), goldCol, m_timerBuf);

    HandleOverlayDrag(3, &m_uiLayout.timerX, &m_uiLayout.timerY, boxTL, boxBR);
}

void ReplayWindow::DrawJumboMessages()
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    float posX = m_uiLayout.useCustom ? m_uiLayout.jumboX : 0.50f;
    float posY = m_uiLayout.useCustom ? m_uiLayout.jumboY : 0.30f;

    // Show drag preview even without an active jumbo message
    if (m_draggingUIElement == 0)
    {
        ImFont* font = m_latoBoldBig ? m_latoBoldBig : ImGui::GetFont();
        float fontSize = font->FontSize;
        const char* preview = "Red Captured Tower";
        ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, preview);

        float cx = vp->Pos.x + vp->Size.x * posX;
        float ty = vp->Pos.y + vp->Size.y * posY;
        float tx = cx - textSize.x * 0.5f;

        ImDrawList* dl = ImGui::GetBackgroundDrawList();
        dl->AddText(font, fontSize, ImVec2(tx, ty + 1), IM_COL32(0, 0, 0, 150), preview);
        dl->AddText(font, fontSize, ImVec2(tx, ty), IM_COL32(0xFF, 0x99, 0x9A, 180), preview);

        ImVec2 boxTL(tx - 4, ty - 4);
        ImVec2 boxBR(tx + textSize.x + 4, ty + textSize.y + 4);
        HandleOverlayDrag(0, &m_uiLayout.jumboX, &m_uiLayout.jumboY, boxTL, boxBR);
        return;
    }

    if (!m_replayCtx.stocLoaded) return;

    const auto& jumbos = m_replayCtx.stocData.jumbo;
    if (jumbos.empty()) return;

    float curTime = m_debugTimeline;

    const JumboMessageEvent* best = nullptr;
    float bestAge = 999.f;
    for (auto& ev : jumbos)
    {
        float age = curTime - ev.time;
        if (age < 0.f || age > 6.f) continue;
        if (!best || ev.time > best->time)
        {
            best = &ev;
            bestAge = age;
        }
    }

    if (!best) return;

    float alpha = 1.f;
    if (bestAge > 5.f)
        alpha = std::clamp(6.f - bestAge, 0.f, 1.f);
    if (alpha <= 0.f) return;

    int team = JumboPartyToTeam(best->party_value);
    const bool isNeutralizedShrine = (best->message == "NEUTRALIZED_SHRINE");
    // NEUTRALIZED_SHRINE party_value identifies the losing team — invert for display
    if (isNeutralizedShrine && team > 0)
        team = Team::Other(team);
    const char* text = JumboMessageDisplayText(best->message, team);

    int a = static_cast<int>(alpha * 255);
    ImU32 teamCol;
    if (isNeutralizedShrine)    teamCol = IM_COL32(0xBB, 0xBB, 0xBB, a);
    else if (Team::IsRed(team))  teamCol = IM_COL32(0xFF, 0x99, 0x9A, a);
    else if (Team::IsBlue(team)) teamCol = IM_COL32(0x99, 0xCB, 0xFD, a);
    else                        teamCol = IM_COL32(0xFF, 0xFF, 0xFF, a);

    ImFont* font = m_latoBoldBig ? m_latoBoldBig : ImGui::GetFont();
    float fontSize = font->FontSize;
    ImVec2 textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0.f, text);

    float cx = vp->Pos.x + vp->Size.x * posX;
    float topY = vp->Pos.y + vp->Size.y * posY;

    float tx = cx - textSize.x * 0.5f;
    float ty = topY;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImU32 shadow = IM_COL32(0, 0, 0, static_cast<int>(alpha * 230));
    dl->AddText(font, fontSize, ImVec2(tx, ty + 1), shadow, text);
    dl->AddText(font, fontSize, ImVec2(tx, ty), teamCol, text);
}

// ---------------------------------------------------------------------------
// Timeline Controller — fixed bottom playback bar
// Styled to match the GW Observer design system:
//   bg1 #111213  bg2 #161718  bg3 #1c1d1e  bg4 #212324
//   line #252627  line2 #2e2f30  line3 #3a3b3c
//   t1 #e2e3e4  t2 #909294  t3 #55575a  t4 #363739
//   acc #4d8ef0
// ---------------------------------------------------------------------------

std::string GetSvgIconBasePath()
{
    static std::string cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "timebar_UI"))
        {
            cached = (dir / "Textures" / "timebar_UI").string();
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path().string();
    return cached;
}

// Rasterize an SVG to a white-on-transparent RGBA texture for use on a dark bar.
// Cached after first load.
static std::unordered_map<std::string, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> s_svgIconCache;
static ID3D11Device* s_svgIconCacheDevice = nullptr;

ImTextureID LoadSvgIcon(ID3D11Device* device, const char* filename, int rasterSize)
{
    // Invalidate cache when the device changes (new replay window)
    if (device != s_svgIconCacheDevice)
    {
        s_svgIconCache.clear();
        s_svgIconCacheDevice = device;
    }

    auto it = s_svgIconCache.find(filename);
    if (it != s_svgIconCache.end())
        return (ImTextureID)it->second.Get();

    if (!device) return nullptr;

    std::string fullPath = GetSvgIconBasePath() + "\\" + filename;
    if (!std::filesystem::exists(fullPath)) return nullptr;

    NSVGimage* svg = nsvgParseFromFile(fullPath.c_str(), "px", 96.0f);
    if (!svg) return nullptr;

    NSVGrasterizer* rast = nsvgCreateRasterizer();
    if (!rast) { nsvgDelete(svg); return nullptr; }

    float scale = (float)rasterSize / std::max(svg->width, svg->height);
    int w = rasterSize;
    int h = rasterSize;

    std::vector<uint8_t> rgba(w * h * 4, 0);
    nsvgRasterize(rast, svg, 0, 0, scale, rgba.data(), w, h, w * 4);
    nsvgDeleteRasterizer(rast);
    nsvgDelete(svg);

    // Recolor: any visible pixel → white, preserving its alpha.
    // The original SVG fill is dark (#1C274C), but we want white icons on dark bg.
    for (int i = 0; i < w * h; i++)
    {
        uint8_t a = rgba[i * 4 + 3];
        if (a > 0)
        {
            rgba[i * 4 + 0] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
        }
    }

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width     = w;
    texDesc.Height    = h;
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format    = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage     = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem     = rgba.data();
    initData.SysMemPitch = w * 4;

    Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
    HRESULT hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ID3D11ShaderResourceView* srv = nullptr;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, &srv);
    if (FAILED(hr)) return nullptr;

    s_svgIconCache[filename].Attach(srv);
    return (ImTextureID)srv;
}

void FormatTime(float seconds, char* buf, size_t bufSize)
{
    int totalSec = static_cast<int>(seconds);
    bool neg = totalSec < 0;
    if (neg) totalSec = -totalSec;
    int m = totalSec / 60;
    int s = totalSec % 60;
    if (neg)
        snprintf(buf, bufSize, "-%02d:%02d", m, s);
    else
        snprintf(buf, bufSize, "%02d:%02d", m, s);
}

// ---------------------------------------------------------------------------
// Debug window: Agent Data Viewer
// ---------------------------------------------------------------------------

const char* GetWeaponTypeName(uint16_t wt)
{
    switch (wt) {
    case 1:  return "Bow";
    case 2:  return "Axe";
    case 3:  return "Hammer";
    case 4:  return "Daggers";
    case 5:  return "Scythe";
    case 6:  return "Spear";
    case 7:  return "Sword";
    case 8:  return "Staff";
    case 10: return "Wand";
    default: return "Unknown";
    }
}

const char* GetTeamName(uint8_t tid)
{
    return Team::Name(tid);
}

const char* GetDaggerStatusName(uint8_t ds)
{
    switch (ds) {
    case 0: return "None";
    case 1: return "Lead";
    case 2: return "Offhand";
    case 3: return "Dual";
    default: return "?";
    }
}

const AgentSnapshot* FindSnapshotAtTime(const AgentReplayData& ard, float t)
{
    if (ard.snapshots.empty()) return nullptr;
    // Binary search for the last snapshot with time <= t
    int lo = 0, hi = static_cast<int>(ard.snapshots.size()) - 1;
    if (t < ard.snapshots[0].time) return &ard.snapshots[0];
    if (t >= ard.snapshots.back().time) return &ard.snapshots.back();
    while (lo < hi)
    {
        int mid = lo + (hi - lo + 1) / 2;
        if (ard.snapshots[mid].time <= t)
            lo = mid;
        else
            hi = mid - 1;
    }
    return &ard.snapshots[lo];
}

// ---------------------------------------------------------------------------
// Party Windows (Phase 5+6) — dockable health bar panels
// ---------------------------------------------------------------------------



void DrawGradientRect(ImDrawList* dl, ImVec2 tl, ImVec2 br, const Gradient5& g)
{
    float h = br.y - tl.y;
    float segH = h * 0.25f;
    for (int i = 0; i < 4; ++i)
    {
        float y0 = tl.y + segH * i;
        float y1 = (i == 3) ? br.y : (y0 + segH);
        dl->AddRectFilledMultiColor(
            ImVec2(tl.x, y0), ImVec2(br.x, y1),
            g.c[i], g.c[i], g.c[i + 1], g.c[i + 1]);
    }
}

std::filesystem::path GetGameUIBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Game_UI"))
        {
            cached = dir / "Textures" / "Game_UI";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "Game_UI";
    return cached;
}

std::filesystem::path GetWeaponsBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Weapons"))
        {
            cached = dir / "Textures" / "Weapons";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "Weapons";
    return cached;
}

ImTextureID LoadWeaponTexture(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetWeaponsBasePath() / filename;
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

// Load a minimap cursor / zoom-button texture from Textures/Game_UI/Cursor/.
ImTextureID LoadGameUICursorTexture(ID3D11Device* device, const char* filename)
{
    return LoadGameUITexture(device, (std::string("Cursor\\") + filename).c_str());
}

// Load a texture from Textures/Game_UI/<relative>.
// Caches results (including misses) since this is called every frame.
ImTextureID LoadGameUITexture(ID3D11Device* device, const char* relative)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    const char* filename = relative;
    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetGameUIBasePath() / relative;
    if (!std::filesystem::exists(fullPath)) { s_cache[filename] = nullptr; return nullptr; }

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) { s_cache[filename] = nullptr; return nullptr; }

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, srv.GetAddressOf());
    if (FAILED(hr)) { s_cache[filename] = nullptr; return nullptr; }

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

// Resolve weapon textures using (weapon_type, weapon_item_type) lookup table.
// weapon_type: broad category (0=flag/bundle, 1=bow, 2=axe, ... 8-14=caster)
// weapon_item_type values:
//   12  = wand/focus pair (main + offhand focus)
//   24  = melee or wand + shield
//   46  = two-handed weapon, staff, or single weapon
//         (bow, hammer, daggers, scythe, staff, flag)
//   Any other value: treat as 46 (single/two-handed), log warning if unexpected
// teamId: 1=blue, 2=red (for flag textures)

const char* GetShieldTexture(int primaryProf)
{
    if (primaryProf == 1)  return "GW.EXE_0x448AF925.png"; // Warrior
    if (primaryProf == 10) return "GW.EXE_0x46522695.png"; // Paragon
    return "GW.EXE_0x44FABD1B.png";                        // Default
}

const char* GetSpearTexture(int primaryProf)
{
    if (primaryProf == 1) return "GW.EXE_0x326CECAC.png"; // Warrior
    return "GW.EXE_0x9F1FFD71.png";                       // Default
}

WeaponTextureResult ResolveWeaponTextures(uint16_t weapType, uint8_t weapItemType,
                                                  int primaryProf, int teamId,
                                                  BundleType bundleType)
{
    WeaponTextureResult r;
    r.bundleType = bundleType;

    // (weapon_type, weapon_item_type) lookup
    switch (weapType)
    {
    case 0: // Flag / bundle
        if (weapItemType == 46) {
            if (bundleType == BundleType::RepairKit) {
                r.isNPCIcon = true;
                r.mainTex = "RepairKit.png";
            } else if (bundleType == BundleType::VineSeed) {
                r.isNPCIcon = true;
                r.mainTex = "Vine Seed.png";
            } else {
                r.isFlag = true;
                r.mainTex = Team::IsBlue(teamId) ? "Blue_flag_waving.svg.png" : "Red_flag_waving.svg.png";
            }
        }
        break;

    case 1: // Bow (1, 46)
        if (weapItemType == 46) r.mainTex = "GW.EXE_0xA1EB9A01.png";
        break;

    case 2: // Axe
        r.mainTex = "GW.EXE_0x1B498CF9.png";
        if (weapItemType == 24) { r.offTex = GetShieldTexture(primaryProf); r.isShield = true; }
        else if (weapItemType == 12) { r.offTex = "GW.EXE_0x07B80EA9.png"; }
        break;

    case 3: // Hammer (3, 46)
        if (weapItemType == 46) r.mainTex = "GW.EXE_0x4AA72219.png";
        break;

    case 4: // Daggers (4, 46)
        if (weapItemType == 46) r.mainTex = "GW.EXE_0x45D46F95.png";
        break;

    case 5: // Scythe (5, 46)
        if (weapItemType == 46) r.mainTex = "GW.EXE_0x4D455BF0.png";
        break;

    case 6: // Spear
        r.mainTex = GetSpearTexture(primaryProf);
        if (weapItemType == 24) { r.offTex = GetShieldTexture(primaryProf); r.isShield = true; }
        else if (weapItemType == 12) { r.offTex = "GW.EXE_0x07B80EA9.png"; }
        break;

    case 7: // Sword
        r.mainTex = "GW.EXE_0x5356CC35.png";
        if (weapItemType == 24) { r.offTex = GetShieldTexture(primaryProf); r.isShield = true; }
        else if (weapItemType == 12) { r.offTex = "GW.EXE_0x07B80EA9.png"; }
        break;

    case 8: case 9: case 10: case 11: case 12: case 13: case 14: // Caster weapons
        if (weapItemType == 46) {
            r.mainTex = "GW.EXE_0x0C5FF809.png"; // Staff (generic)
        } else if (weapItemType == 24) {
            r.mainTex = "GW.EXE_0x99766683.png"; // Wand (generic)
            r.offTex  = GetShieldTexture(primaryProf);
            r.isShield = true;
        } else if (weapItemType == 12) {
            r.mainTex = "GW.EXE_0x99766683.png"; // Wand (generic)
            r.offTex  = "GW.EXE_0x07B80EA9.png"; // Focus (generic)
        }
        break;
    }

    if (!r.mainTex && !r.isFlag && !r.isNPCIcon)
    {
        char buf[128];
        snprintf(buf, sizeof(buf), "Unknown weapon combo: type=[%u] item_type=[%u]", weapType, weapItemType);
        OutputDebugStringA(buf);
        OutputDebugStringA("\n");
    }

    return r;
}

std::filesystem::path GetEffectsBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "effects"))
        {
            cached = dir / "Textures" / "effects";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "effects";
    return cached;
}

// ---------------------------------------------------------------------------
// Skill icon index & loader (Textures/Skill_Icons/[ID] - Name.jpg)
// ---------------------------------------------------------------------------

std::filesystem::path GetSkillIconsBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Skill_Icons"))
        {
            cached = dir / "Textures" / "Skill_Icons";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "Skill_Icons";
    return cached;
}

ImTextureID LoadSkillIcon(ReplayWindow* rw, ID3D11Device* device,
                                 int skillId,
                                 std::unordered_map<int, std::string>& index,
                                 std::unordered_map<int, ComPtr<ID3D11ShaderResourceView>>& cache)
{
    if (rw && rw->IsUnresolvedHistoricalSkill(skillId)) return nullptr;
    auto cit = cache.find(skillId);
    if (cit != cache.end()) return (ImTextureID)cit->second.Get();

    auto iit = index.find(skillId);
    if (iit == index.end()) return nullptr;

    std::wstring wpath(iit->second.begin(), iit->second.end());
    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(wpath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImages(), DXGI_FORMAT_R8G8B8A8_UNORM,
                              DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::Image* src = (converted.GetImageCount() > 0) ? converted.GetImages() : image.GetImages();

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)src->width;
    td.Height = (UINT)src->height;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = src->pixels;
    sd.SysMemPitch = (UINT)src->rowPitch;

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&td, &sd, &tex);
    if (FAILED(hr)) return nullptr;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) return nullptr;

    cache[skillId] = srv;
    return (ImTextureID)srv.Get();
}

// ---------------------------------------------------------------------------
// Profession icon paths & loaders
// ---------------------------------------------------------------------------

std::filesystem::path GetProfIconsBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Professions_Icons"))
        {
            cached = dir / "Textures" / "Professions_Icons";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "Professions_Icons";
    return cached;
}

std::filesystem::path GetProfStylizedBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "professions" / "Profession stylized"))
        {
            cached = dir / "Textures" / "professions" / "Profession stylized";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "professions" / "Profession stylized";
    return cached;
}

const char* ProfIconFileName(int profId)
{
    switch (profId) {
    case 1:  return "[1] - Warrior.png";
    case 2:  return "[2] - Ranger.png";
    case 3:  return "[3] - Monk.png";
    case 4:  return "[4] - Necromancer.png";
    case 5:  return "[5] - Mesmer.png";
    case 6:  return "[6] - Elementalist.png";
    case 7:  return "[7] - Assassin.png";
    case 8:  return "[8] - Ritualist.png";
    case 9:  return "[9] - Paragon.png";
    case 10: return "[10] - Dervish.png";
    default: return nullptr;
    }
}

ImTextureID LoadProfIconGeneric(ID3D11Device* device,
                                       const std::filesystem::path& basePath,
                                       const std::string& key)
{
    static ID3D11Device* s_dev = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_dev) { s_cache.clear(); s_dev = device; }

    auto it = s_cache.find(key);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = basePath / std::filesystem::path(key);
    if (!std::filesystem::exists(fullPath)) { s_cache[key] = nullptr; return nullptr; }

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) { s_cache[key] = nullptr; return nullptr; }

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) { s_cache[key] = nullptr; return nullptr; }

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) { s_cache[key] = nullptr; return nullptr; }
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) { s_cache[key] = nullptr; return nullptr; }

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, srv.GetAddressOf());
    if (FAILED(hr)) { s_cache[key] = nullptr; return nullptr; }

    s_cache[key] = srv;
    return (ImTextureID)srv.Get();
}

ImTextureID LoadProfIcon(ID3D11Device* device, int profId)
{
    const char* fn = ProfIconFileName(profId);
    if (!fn) return nullptr;
    return LoadProfIconGeneric(device, GetProfIconsBasePath(), fn);
}

ImTextureID LoadProfStylized(ID3D11Device* device, int profId,
                                     int teamId,
                                     AgentIconState state)
{
    if (profId < 1 || profId > 10) return nullptr;

    const char* teamStr = Team::IsBlue(teamId) ? "blue" : "red";
    const char* suffix  = "";
    if (state == AgentIconState::Dead)      suffix = "_dead";
    else if (state == AgentIconState::Knockdown) suffix = "_KD";

    char fn[48];
    snprintf(fn, sizeof(fn), "%d%s%s.png", profId, teamStr, suffix);

    auto basePath = GetProfStylizedBasePath();
    ImTextureID tex = LoadProfIconGeneric(device, basePath, fn);

    // Fallback: if dead/KD icon missing, try alive
    if (!tex && state != AgentIconState::Alive)
    {
        snprintf(fn, sizeof(fn), "%d%s.png", profId, teamStr);
        tex = LoadProfIconGeneric(device, basePath, fn);
    }

    // Fallback: if team-specific icon missing, try plain number
    if (!tex)
    {
        snprintf(fn, sizeof(fn), "%d.png", profId);
        tex = LoadProfIconGeneric(device, basePath, fn);
    }

    return tex;
}

ImTextureID LoadProfIconCL(ID3D11Device* device, int profId)
{
    if (profId < 1 || profId > 10) return nullptr;

    static ID3D11Device* s_dev = nullptr;
    static std::unordered_map<int, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_dev) { s_cache.clear(); s_dev = device; }

    auto it = s_cache.find(profId);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    static std::filesystem::path basePath;
    if (basePath.empty())
    {
        wchar_t exeBuf[MAX_PATH];
        GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
        auto dir = std::filesystem::path(exeBuf).parent_path();
        for (int i = 0; i < 5; i++)
        {
            if (std::filesystem::exists(dir / "Textures" / "professions"))
            { basePath = dir / "Textures" / "professions"; break; }
            if (!dir.has_parent_path() || dir == dir.parent_path()) break;
            dir = dir.parent_path();
        }
        if (basePath.empty())
            basePath = std::filesystem::path(exeBuf).parent_path() / "Textures" / "professions";
    }

    char fn[16];
    snprintf(fn, sizeof(fn), "%d.png", profId);
    auto fullPath = basePath / fn;
    if (!std::filesystem::exists(fullPath)) { s_cache[profId] = nullptr; return nullptr; }

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) { s_cache[profId] = nullptr; return nullptr; }

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) { s_cache[profId] = nullptr; return nullptr; }

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) { s_cache[profId] = nullptr; return nullptr; }
    }
    const auto* img = (converted.GetImageCount() > 0 ? converted : image).GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC td = {};
    td.Width = (UINT)img->width; td.Height = (UINT)img->height;
    td.MipLevels = 1; td.ArraySize = 1;
    td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA sd = {};
    sd.pSysMem = img->pixels; sd.SysMemPitch = (UINT)img->rowPitch;

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&td, &sd, &tex);
    if (FAILED(hr)) { s_cache[profId] = nullptr; return nullptr; }

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), nullptr, &srv);
    if (FAILED(hr)) { s_cache[profId] = nullptr; return nullptr; }

    s_cache[profId] = srv;
    return (ImTextureID)srv.Get();
}

ImTextureID LoadPartyIcon(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetGameUIBasePath() / std::filesystem::path(filename);
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, srv.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

ImTextureID LoadEffectIcon(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetEffectsBasePath() / std::filesystem::path(filename);
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, srv.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

ImTextureID LoadSkillDescIcon(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetGameUIBasePath() / "Skill Description" / filename;
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, srv.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

std::filesystem::path GetOthersUIBasePath()
{
    static std::filesystem::path cached;
    if (!cached.empty()) return cached;
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Others_UI"))
        {
            cached = dir / "Textures" / "Others_UI";
            return cached;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    cached = std::filesystem::path(exePath).parent_path() / "Textures" / "Others_UI";
    return cached;
}

ImTextureID LoadFlagIcon(ID3D11Device* device, const char* filename)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static std::unordered_map<std::string, ComPtr<ID3D11ShaderResourceView>> s_cache;
    if (device != s_cachedDevice) { s_cache.clear(); s_cachedDevice = device; }

    auto it = s_cache.find(filename);
    if (it != s_cache.end()) return (ImTextureID)it->second.Get();

    auto fullPath = GetOthersUIBasePath() / std::filesystem::path(filename);
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromWICFile(fullPath.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage converted;
    if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    ComPtr<ID3D11ShaderResourceView> srv;
    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, srv.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    s_cache[filename] = srv;
    return (ImTextureID)srv.Get();
}

ImTextureID LoadSpeechBubbleTexture(ID3D11Device* device)
{
    static ID3D11Device* s_cachedDevice = nullptr;
    static ComPtr<ID3D11ShaderResourceView> s_srv;
    if (device != s_cachedDevice) { s_srv.Reset(); s_cachedDevice = device; }
    if (s_srv.Get()) return (ImTextureID)s_srv.Get();

    auto fullPath = GetOthersUIBasePath() / L"Speech_bubble_0x21997386.dds";
    if (!std::filesystem::exists(fullPath)) return nullptr;

    DirectX::ScratchImage image;
    HRESULT hr = DirectX::LoadFromDDSFile(fullPath.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image);
    if (FAILED(hr)) return nullptr;

    const auto& meta = image.GetMetadata();
    if (meta.width == 0 || meta.height == 0) return nullptr;

    DirectX::ScratchImage decompressed;
    if (DirectX::IsCompressed(meta.format))
    {
        hr = DirectX::Decompress(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, decompressed);
        if (FAILED(hr)) return nullptr;
        image = std::move(decompressed);
    }

    DirectX::ScratchImage converted;
    if (image.GetMetadata().format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;
    }
    const DirectX::ScratchImage& src = converted.GetImageCount() > 0 ? converted : image;
    const auto* img = src.GetImage(0, 0, 0);

    D3D11_TEXTURE2D_DESC texDesc = {};
    texDesc.Width = static_cast<UINT>(img->width);
    texDesc.Height = static_cast<UINT>(img->height);
    texDesc.MipLevels = 1;
    texDesc.ArraySize = 1;
    texDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    texDesc.SampleDesc.Count = 1;
    texDesc.Usage = D3D11_USAGE_DEFAULT;
    texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA initData = {};
    initData.pSysMem = img->pixels;
    initData.SysMemPitch = static_cast<UINT>(img->rowPitch);

    ComPtr<ID3D11Texture2D> tex;
    hr = device->CreateTexture2D(&texDesc, &initData, tex.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
    srvDesc.Format = texDesc.Format;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;

    hr = device->CreateShaderResourceView(tex.Get(), &srvDesc, s_srv.GetAddressOf());
    if (FAILED(hr)) return nullptr;

    return (ImTextureID)s_srv.Get();
}

std::string StripPvpSuffix(const std::string& name)
{
    constexpr const char* kSuffix = " (PvP)";
    constexpr size_t kSuffixLen = 6;
    if (name.size() >= kSuffixLen &&
        name.compare(name.size() - kSuffixLen, kSuffixLen, kSuffix) == 0)
        return name.substr(0, name.size() - kSuffixLen);
    return name;
}

PartyIcons LoadAllPartyIcons(ID3D11Device* dev)
{
    PartyIcons icons;
    icons.weaponSpell = LoadEffectIcon(dev, "WeaponSpell.png");
    icons.enchanted   = LoadPartyIcon(dev, "Enchanted.png");
    icons.condition   = LoadPartyIcon(dev, "Condition.png");
    icons.hexed       = LoadPartyIcon(dev, "Hexed.png");
    return icons;
}

void DrawGameNineSlice(ImDrawList* dl, ImTextureID tex, ImVec2 r0, ImVec2 r1,
                       float artW, float artH, ImU32 col)
{
    if (!tex || r1.x <= r0.x || r1.y <= r0.y) return;
    const float mx = std::min(artW / 3.f, (r1.x - r0.x) * 0.5f);
    const float my = std::min(artH / 3.f, (r1.y - r0.y) * 0.5f);
    const float xs[4] = { r0.x, r0.x + mx, r1.x - mx, r1.x };
    const float ys[4] = { r0.y, r0.y + my, r1.y - my, r1.y };
    const float us[4] = { 0.5f / artW, 1.f / 3.f, 2.f / 3.f, 1.f - 0.5f / artW };
    const float vs[4] = { 0.5f / artH, 1.f / 3.f, 2.f / 3.f, 1.f - 0.5f / artH };
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 3; i++)
            if (xs[i + 1] > xs[i] && ys[j + 1] > ys[j])
                dl->AddImage(tex, ImVec2(xs[i], ys[j]), ImVec2(xs[i + 1], ys[j + 1]),
                             ImVec2(us[i], vs[j]), ImVec2(us[i + 1], vs[j + 1]), col);
}

void DrawGameStatBarFill(ImDrawList* dl, ImTextureID tex, ImVec2 c0, ImVec2 c1, float frac, ImU32 col)
{
    if (!tex || c1.x <= c0.x || c1.y <= c0.y) return;
    // P = roundf(x0 + (W + 1) * value / range): at 1.0 the white edge falls just past x1.
    const float P = std::round(c0.x + (c1.x - c0.x + 1.f) * std::clamp(frac, 0.f, 1.f));
    const float texL = P - 6.f, texR = P + 12.f;   // 16 texels over 18 px
    dl->PushClipRect(c0, c1, true);
    if (texL > c0.x)
        dl->AddImage(tex, c0, ImVec2(texL, c1.y), ImVec2(0.5f / 16.f, 0.f), ImVec2(0.5f / 16.f, 1.f), col);
    dl->AddImage(tex, ImVec2(texL, c0.y), ImVec2(texR, c1.y), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), col);
    if (texR < c1.x)
        dl->AddImage(tex, ImVec2(texR, c0.y), c1, ImVec2(15.5f / 16.f, 0.f), ImVec2(15.5f / 16.f, 1.f), col);
    dl->PopClipRect();
}

// A party row as the game draws it (GmAgentStatus 0x519920 / UiCtlProgress stat skins, decoded
// 2026-10-05): the game's own 16x16 fills; poison > bleeding > degen hex, otherwise the TEAM fill
// (the game's 205435 baked through its team colour shifts - in the game a team-coloured bar ignores
// conditions, the replay keeps them); a fill change cross-fades over 0.2 s; deep wound scales the
// value by 0.8 under a grey cap (the game's regen chevrons are left out by choice); a dark
// frame round the row, olive on hover, yellow on the followed agent (the game's target), gold both.
void DrawPartyHealthBar(
    ImDrawList* dl, ImVec2 barTL, float barW, float barH,
    const AgentSnapshot* snap, uint8_t teamId, bool isDead,
    const char* name, const PartyIcons& icons,
    int followedAgentId, int agentId, bool fogHidden,
    ImTextureID flagTex, uint32_t absMaxHp, bool hpEstimated,
    ID3D11Device* dev, float now, bool gameStyle)
{
    ImVec2 barBR(barTL.x + barW, barTL.y + barH);
    const bool isHovered  = ImGui::IsMouseHoveringRect(barTL, barBR);
    const bool isFollowed = (followedAgentId == agentId);

    // Client rect: 2 px inside the frame on every side.
    ImVec2 innerTL(barTL.x + 2, barTL.y + 2);
    ImVec2 innerBR(barBR.x - 2, barBR.y - 2);
    float innerW = innerBR.x - innerTL.x;
    float innerH = innerBR.y - innerTL.y;

    auto tex = [&](const char* file) -> ImTextureID {
        return dev ? LoadGameUITexture(dev, (std::string("Progressbar\\") + file).c_str()) : nullptr;
    };
    auto drawFrames = [&]() {
        DrawGameNineSlice(dl, tex("ui_progress_frame.png"), barTL, barBR, 16.f, 16.f);
        const char* hl = isFollowed && isHovered ? "ui_progress_frame_hover_target.png"
                       : isFollowed              ? "ui_progress_frame_target.png"
                       : isHovered               ? "ui_progress_frame_hover.png" : nullptr;
        if (hl) DrawGameNineSlice(dl, tex(hl), barTL, barBR, 16.f, 16.f);
    };

    if (!snap) { drawFrames(); return; }

    if (fogHidden)
    {
        dl->AddRectFilled(innerTL, innerBR, IM_COL32(0x18, 0x18, 0x1C, 0xFF));
        const char* fogText = "???";
        ImVec2 ts = ImGui::CalcTextSize(fogText);
        ImVec2 tp(innerTL.x + (innerW - ts.x) * 0.5f, innerTL.y + (innerH - ts.y) * 0.5f);
        dl->AddText(ImVec2(tp.x + 1, tp.y + 1), IM_COL32(0, 0, 0, 0xCC), fogText);
        dl->AddText(tp, IM_COL32(0x80, 0x80, 0x80, 0xFF), fogText);
        drawFrames();
        return;
    }

    // Red team: the game's own red health fill (205431); other teams: their baked team fill.
    char teamFill[40];
    if (Team::IsRed(teamId))
        snprintf(teamFill, sizeof(teamFill), "ui_progress_health.png");
    else
        snprintf(teamFill, sizeof(teamFill), "ui_progress_health_team%d.png",
                 (teamId >= 1 && teamId <= 6) ? teamId : 7);
    // A live match draws the game's own party window: a dead ally's row is the red health fill, empty
    // (screenshots 2026-11-13), whatever the team.
    const char* fill = (gameStyle && isDead) ? "ui_progress_health.png" : teamFill;
    if (!isDead)
    {
        if (snap->has_poison)          fill = "ui_progress_health_poisoned.png";
        else if (snap->has_bleeding)   fill = "ui_progress_health_bleeding.png";
        else if (snap->has_degen_hex)  fill = "ui_progress_health_hexed.png";
    }

    // 0.2 s cross-fade from the previous fill (smoothstep), tracked per agent on the timeline.
    struct FillState { std::string fill, prev; float changed = -1.f; };
    static std::unordered_map<int, FillState> s_fills;
    FillState& fs = s_fills[agentId];
    if (fs.fill != fill)
    {
        fs.prev = fs.fill;
        fs.fill = fill;
        fs.changed = now;
    }
    float prevAlpha = 0.f;
    if (!fs.prev.empty() && now >= fs.changed && now - fs.changed < 0.2f)
    {
        const float x = (now - fs.changed) / 0.2f;
        prevAlpha = 1.f - x * x * (3.f - 2.f * x);
    }

    const bool hasDeepWound = snap->has_deep_wound && !isDead;
    const float hp = isDead ? 0.f : std::clamp(snap->health_pct, 0.f, 1.f);
    const float frac = hasDeepWound ? hp * 0.8f : hp;
    DrawGameStatBarFill(dl, tex(fill), innerTL, innerBR, frac);
    if (prevAlpha > 0.f && !hasDeepWound)
        DrawGameStatBarFill(dl, tex(fs.prev.c_str()), innerTL, innerBR, frac,
                            IM_COL32(255, 255, 255, (int)(prevAlpha * 255.f)));
    if (hasDeepWound)
        DrawGameStatBarFill(dl, tex("ui_health_deep_wound.png"), innerTL, innerBR, 0.8f);

    drawFrames();

    // Player name (text with shadow) + eye icon when followed
    if (name && name[0])
    {
        float textOffsetX = 4.f;
        ImVec2 textPos(innerTL.x + textOffsetX, innerTL.y + (innerH - ImGui::GetFontSize()) * 0.5f);
        ImU32 textCol = isDead ? IM_COL32(0xA0, 0xA0, 0xA0, 0xFF) : IM_COL32(0xFF, 0xFF, 0xFF, 0xFF);
        if (isFollowed && !(gameStyle && isDead))   // the game keeps a selected dead ally's name grey
            textCol = IM_COL32(0xFF, 0xEB, 0x46, 0xFF);
        dl->AddText(ImVec2(textPos.x + 1, textPos.y + 1), IM_COL32(0, 0, 0, 0xCC), name);
        dl->AddText(textPos, textCol, name);

        // The replay marks the followed agent; a live match (the game) has no such marker.
        if (isFollowed && !gameStyle)
        {
            ImVec2 nameSize = ImGui::CalcTextSize(name);
            float eyeCx = textPos.x + nameSize.x + 10.f;
            float eyeCy = textPos.y + ImGui::GetFontSize() * 0.5f;
            float sz = 5.f;
            ImU32 eyeCol = IM_COL32(0xCB, 0xAA, 0x09, 0xFF);
            // Diamond / crosshair-style focus icon
            ImVec2 top(eyeCx, eyeCy - sz);
            ImVec2 right(eyeCx + sz, eyeCy);
            ImVec2 bottom(eyeCx, eyeCy + sz);
            ImVec2 left(eyeCx - sz, eyeCy);
            dl->AddQuadFilled(top, right, bottom, left, IM_COL32(0xCB, 0xAA, 0x09, 0x60));
            dl->AddQuad(top, right, bottom, left, eyeCol, 1.5f);
            dl->AddCircleFilled(ImVec2(eyeCx, eyeCy), 1.5f, eyeCol, 8);
        }
    }

    // Status icons (right-aligned, hidden when dead)
    // Order right-to-left: WeaponSpell, Enchanted, Condition, Hexed
    if (!isDead)
    {
        const float iconSz = std::min(innerH - 2.f, 18.f);
        float iconX = innerBR.x - 2.f;
        float iconY = innerTL.y + (innerH - iconSz) * 0.5f;

        if (snap->has_weapon_spell && icons.weaponSpell)
        {
            iconX -= iconSz;
            dl->AddImage(icons.weaponSpell, ImVec2(iconX, iconY), ImVec2(iconX + iconSz, iconY + iconSz));
            iconX -= 1.f;
        }

        if (snap->has_enchantment && icons.enchanted)
        {
            iconX -= iconSz;
            dl->AddImage(icons.enchanted, ImVec2(iconX, iconY), ImVec2(iconX + iconSz, iconY + iconSz));
            iconX -= 1.f;
        }

        if ((snap->has_condition || snap->has_deep_wound || snap->has_bleeding || snap->has_poison) && icons.condition)
        {
            iconX -= iconSz;
            dl->AddImage(icons.condition, ImVec2(iconX, iconY), ImVec2(iconX + iconSz, iconY + iconSz));
            iconX -= 1.f;
        }

        if (snap->has_hex && icons.hexed)
        {
            iconX -= iconSz;
            dl->AddImage(icons.hexed, ImVec2(iconX, iconY), ImVec2(iconX + iconSz, iconY + iconSz));
            iconX -= 1.f;
        }

        if (flagTex)
        {
            iconX -= iconSz;
            dl->AddImage(flagTex, ImVec2(iconX, iconY), ImVec2(iconX + iconSz, iconY + iconSz));
        }
    }

    // Absolute HP display (right-aligned, avoiding icon region). A dead player reads 0/N, N being
    // the maximum he will stand up with: the morale fold takes the death penalty at the death.
    if (absMaxHp > 0)
    {
        const float iconSz = std::min(innerH - 2.f, 18.f);
        uint32_t displayHp = AgentReplayData::DisplayHp(*snap, absMaxHp);
        char hpStr[32];
        if (hpEstimated)
            snprintf(hpStr, sizeof(hpStr), "~%u/%u", displayHp, absMaxHp);
        else
            snprintf(hpStr, sizeof(hpStr), "%u/%u", displayHp, absMaxHp);

        ImVec2 hpSize = ImGui::CalcTextSize(hpStr);
        float hpTextX = std::min(innerBR.x - iconSz * 6.f - 4.f, innerBR.x - hpSize.x - 4.f);
        float hpTextY = innerTL.y + (innerH - ImGui::GetFontSize()) * 0.5f;

        ImU32 hpTextCol = isDead ? IM_COL32(0xA0, 0xA0, 0xA0, 0xFF) : IM_COL32(0xFF, 0xFF, 0xFF, 0xFF);
        ImU32 hpShadowCol = IM_COL32(0, 0, 0, 0xCC);
        dl->AddText(ImVec2(hpTextX + 1, hpTextY + 1), hpShadowCol, hpStr);
        dl->AddText(ImVec2(hpTextX, hpTextY), hpTextCol, hpStr);
    }
}

// ---------------------------------------------------------------------------
// Meter bar (damage / heal) drawn beside health bars
// ---------------------------------------------------------------------------

void DrawMeterBar(
    ImDrawList* dl, ImVec2 healthTL, float healthW, float slotY, float barH,
    int value, int maxValue, int totalValue,
    bool leftSide, float maxBarW,
    ImU32 barColor)
{
    if (value <= 0 || maxValue <= 0) return;

    float frac = (float)value / (float)maxValue;
    float barW = frac * maxBarW;
    if (barW < 2.f) barW = 2.f;

    ImVec2 tl, br;
    if (leftSide)
    {
        tl = ImVec2(healthTL.x + healthW + 2.f, slotY);
        br = ImVec2(tl.x + barW, slotY + barH);
    }
    else
    {
        br = ImVec2(healthTL.x - 2.f, slotY + barH);
        tl = ImVec2(br.x - barW, slotY);
    }

    dl->AddRectFilled(tl, br, barColor, 2.f);
    dl->AddRect(tl, br, (barColor & 0x00FFFFFF) | 0x90000000, 2.f, 0, 1.f);

    int pct = (totalValue > 0) ? (int)((float)value / (float)totalValue * 100.f + 0.5f) : 0;
    char label[48];
    if (leftSide)
        snprintf(label, sizeof(label), "%d (%d%%)", value, pct);
    else
        snprintf(label, sizeof(label), "(%d%%) %d", pct, value);

    float fontScale = 0.88f;
    float origScale = ImGui::GetFont()->Scale;
    ImGui::GetFont()->Scale *= fontScale;
    ImGui::PushFont(ImGui::GetFont());

    ImVec2 ts = ImGui::CalcTextSize(label);
    float textY = slotY + (barH - ts.y) * 0.5f;
    float textX;
    if (leftSide)
        textX = tl.x + 3.f;
    else
        textX = br.x - ts.x - 3.f;

    constexpr ImU32 kTextCol   = IM_COL32(0xE0, 0xE0, 0xE0, 0xFF);
    constexpr ImU32 kShadowCol = IM_COL32(0, 0, 0, 0xCC);
    dl->AddText(ImVec2(textX + 1, textY + 1), kShadowCol, label);
    dl->AddText(ImVec2(textX, textY), kTextCol, label);

    ImGui::GetFont()->Scale = origScale;
    ImGui::PopFont();
}

void DrawMeterSumText(
    ImDrawList* dl,
    float anchorX, float anchorY, float rowH,
    int dmgSum, int healSum,
    bool showDmg, bool showHeal, bool leftSide)
{
    if (!showDmg && !showHeal) return;

    float fontScale = 0.80f;
    float origScale = ImGui::GetFont()->Scale;
    ImGui::GetFont()->Scale *= fontScale;
    ImGui::PushFont(ImGui::GetFont());

    char label[96];
    if (showDmg && showHeal)
        snprintf(label, sizeof(label), "Dmg: %d | Heal: %d", dmgSum, healSum);
    else if (showDmg)
        snprintf(label, sizeof(label), "Dmg: %d", dmgSum);
    else
        snprintf(label, sizeof(label), "Heal: %d", healSum);

    ImVec2 ts = ImGui::CalcTextSize(label);
    float textY = anchorY + (rowH - ts.y) * 0.5f;
    float textX;
    if (leftSide)
        textX = anchorX + 4.f;
    else
        textX = anchorX - ts.x - 4.f;

    constexpr float kPadX = 5.f, kPadY = 2.f;
    ImVec2 bgTL(textX - kPadX, textY - kPadY);
    ImVec2 bgBR(textX + ts.x + kPadX, textY + ts.y + kPadY);
    dl->AddRectFilled(bgTL, bgBR, IM_COL32(0x10, 0x10, 0x14, 0xD0), 4.f);
    dl->AddRect(bgTL, bgBR, IM_COL32(0x50, 0x4A, 0x38, 0xA0), 4.f, 0, 1.f);

    constexpr ImU32 kSumTextCol = IM_COL32(0xD8, 0xCE, 0xA6, 0xFF);
    dl->AddText(ImVec2(textX + 1, textY + 1), IM_COL32(0, 0, 0, 0xCC), label);
    dl->AddText(ImVec2(textX, textY), kSumTextCol, label);

    ImGui::GetFont()->Scale = origScale;
    ImGui::PopFont();
}

// ---------------------------------------------------------------------------
// Debug window: StoC Events Viewer
// ---------------------------------------------------------------------------

ImU32 StoCCategoryColor(StoCCategory cat)
{
    switch (cat) {
    case StoCCategory::AgentMovement: return IM_COL32(160, 160, 160, 255);
    case StoCCategory::Skill:         return IM_COL32(80,  140, 255, 255);
    case StoCCategory::AttackSkill:   return IM_COL32(255, 165, 60,  255);
    case StoCCategory::BasicAttack:   return IM_COL32(240, 220, 60,  255);
    case StoCCategory::Combat:        return IM_COL32(255, 70,  70,  255);
    case StoCCategory::Jumbo:         return IM_COL32(180, 100, 255, 255);
    case StoCCategory::Unknown:       return IM_COL32(220, 220, 220, 255);
    case StoCCategory::Lifecycle:     return IM_COL32(100, 220, 160, 255);
    case StoCCategory::MapObject:     return IM_COL32(220, 180, 100, 255);
    case StoCCategory::DoorEvent:     return IM_COL32(180, 130, 220, 255);
    case StoCCategory::FlagEvent:     return IM_COL32(60,  200, 60,  255);
    default:                          return IM_COL32(255, 255, 255, 255);
    }
}

int StoCCategoryCount(const StoCData& d, StoCCategory cat)
{
    switch (cat) {
    case StoCCategory::AgentMovement: return static_cast<int>(d.agentMovement.size());
    case StoCCategory::Skill:         return static_cast<int>(d.skill.size());
    case StoCCategory::AttackSkill:   return static_cast<int>(d.attackSkill.size());
    case StoCCategory::BasicAttack:   return static_cast<int>(d.basicAttack.size());
    case StoCCategory::Combat:        return static_cast<int>(d.combat.size());
    case StoCCategory::Jumbo:         return static_cast<int>(d.jumbo.size());
    case StoCCategory::Unknown:       return static_cast<int>(d.unknown.size());
    case StoCCategory::Lifecycle:     return static_cast<int>(d.lifecycle.size());
    case StoCCategory::MapObject:     return static_cast<int>(d.mapObject.size());
    case StoCCategory::DoorEvent:     return static_cast<int>(d.doorEvents.size());
    case StoCCategory::FlagEvent:     return d.flagEvents.totalCount();
    default: return 0;
    }
}

std::string GetAgentDisplayName(const ReplayContext& ctx, int agentId)
{
    if (agentId <= 0)
        return std::format("Agent {} (Missing)", agentId);

    auto it = ctx.agents.find(agentId);
    if (it == ctx.agents.end())
        return std::format("Agent {} (Missing)", agentId);

    auto& ard = it->second;
    switch (ard.type) {
    case AgentType::Player: return std::format("{} (Player)", ard.playerName);
    case AgentType::NPC:    return std::format("{} (NPC)", ard.categoryName);
    case AgentType::Gadget: return std::format("{} (Gadget)", ard.categoryName);
    default:                return std::format("Agent {} (Unknown)", agentId);
    }
}

std::string ReplayWindow::GetSkillDisplayName(int skillId) const
{
    if (m_skillView.IsUnresolvedHistoricalId(skillId))
        return std::format("Unknown historical skill (ID {})", skillId);
    if (const auto* si = m_skillView.Get(skillId); skillId > 0 && si && !si->name.empty())
        return si->name;
    return ::GetSkillDisplayName(skillId);
}

std::string GetSkillDisplayName(int skillId)
{
    if (skillId <= 0)
        return "None";

    auto& db = GetSkillDatabase();
    if (db.IsLoaded())
    {
        const SkillInfo* si = db.Get(skillId);
        if (si && !si->name.empty())
            return si->name;
    }

    // NPC / Guild Lord skills missing from the skill database
    static const std::unordered_map<int, const char*> s_overrides = {
        {3205, "Entourage"},
        {1304, "Spiked Coral"},   // Isle of Jade hazard
        {kGiftOfBattleSkillId, "Gift of Battle"},   // Parting Gift flux bundle
    };
    auto ov = s_overrides.find(skillId);
    if (ov != s_overrides.end()) return ov->second;

    return std::format("Skill {}", skillId);
}

int ResolveTarget(int targetId, int casterId)
{
    return (targetId == 0) ? casterId : targetId;
}

const char* JumboPartyLabel(int partyValue)
{
    if (partyValue == 1635021873) return "Party 1";
    if (partyValue == 1635021874) return "Party 2";
    return "Unknown";
}

// ---------------------------------------------------------------------------

void ReplayWindow::Clear()
{
    auto* context = m_deviceResources->GetD3DDeviceContext();
    auto* rtv     = SceneRTV();
    auto* dsv     = SceneDSV();

    const auto& clearColor = m_mapRenderer->GetClearColor();
    float color[4] = { clearColor.x, clearColor.y, clearColor.z, clearColor.w };
    context->ClearRenderTargetView(rtv, color);
    context->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f, 0);

    auto vp = SceneViewport();
    context->RSSetViewports(1, &vp);
}

// ---------------------------------------------------------------------------
// IDeviceNotify
// ---------------------------------------------------------------------------

// LOSING THE DEVICE MEANS EVERY GPU OBJECT THIS WINDOW BUILT BELONGS TO A DEVICE THAT IS GONE.
//
// NOT CALLED SINCE 2026-12-09: DeviceResources::HandleDeviceLost no longer rebuilds or notifies, and
// the program restarts after a loss (MapBrowser::StopAfterDeviceLoss). What follows describes the
// in-place recovery this would be part of, and stays as the list of what that recovery needs.
//
// DeviceResources::HandleDeviceLost() does not repair the old device: it releases it and creates a
// NEW one, with a new immediate context. Everything this window built - vertex, index and constant
// buffers, textures, views - was created by the old device and stays bound to it.
//
// The dangerous half of that is not the resources that simply stop working. It is the ONE PLACE
// that reaches for the context freshly each frame: the agent draw passes call
// m_deviceResources->GetD3DDeviceContext(), which after the loss is the NEW context, and hand it
// resources made by the OLD device. A per-agent bone palette is uploaded that way every frame for
// every animated agent, so it is the first such call a running replay makes. A driver handed a
// resource that is not its device's is outside anything the API defines, and what it does with it
// is its own business - including faulting inside the upload.
//
// So the per-agent animated state goes, and with it the render-status map, which is the gate the
// skinned, composed and weapon passes all read before they draw anything. The agents stop being
// drawn; the replay keeps running. That is a visible loss, and it is the point: the alternative is
// a call no rule of the API covers.
//
// WHAT THIS DOES NOT DO, and should be read as owed rather than done: it does not rebuild anything.
// MapRenderer, MeshManager and TextureManager each captured the device and context as plain
// pointers at construction, so the scene they hold still addresses the old device and quietly stops
// updating. Rebuilding a window's whole scene after a device loss is a larger piece of work than
// this, and the loader threads would have to be joinable-safe before a reload could be re-triggered
// (m_agentModelLoadThread is never joined after its first run, so starting a second load would
// assign to a joinable std::thread). The run log now names a device loss in every configuration,
// which is what makes the next occurrence attributable instead of invisible.
void ReplayWindow::OnDeviceLost()
{
    m_agentShadows = ProjectedAgentShadows{};
    m_shadowInitAttempted = false;
    m_shadowLoadError.clear();
    m_shadowCasters.clear();
    ReleaseFootprints();

    const size_t dropped = m_agentAnimStates.size();
    m_agentAnimStates.clear();
    m_agentModelRenderStatus.clear();

    // The composed characters are held here as well; the per-agent state above was holding their
    // submeshes. Nothing is released against the renderer on purpose - the device that owns those
    // objects is gone, and dropping the last reference to each of them is the whole of what is
    // still meaningful.
    m_playerVisuals.reset();
    m_playerVisualsPhase = static_cast<int>(PlayerVisualsPhase::Done);
    m_playerVisualsNote = "the graphics device was lost: stand-in models";

    // The character pass's own pixel programs were created by the device that has just been
    // replaced. They are dropped here rather than left to the identity check in
    // EnsurePlayerVisualShaders, because that check compares ADDRESSES: a replacement device
    // allocated at the address the old one occupied would look like the same device and the pass
    // would bind a dead program. Clearing the remembered address is what makes that impossible.
    m_playerVisualShaderOld.Reset();
    m_playerVisualShaderNew.Reset();
    m_playerVisualShaderDevice = nullptr;

    // The bloom pass is the one thing here that CAN simply be rebuilt: it owns three small programs
    // and three textures, it depends on nothing that was loaded, and it re-creates itself on the
    // first frame after this. So it is dropped and re-armed rather than disabled.
    ReleaseBloomResources();
    ReleaseSceneScaleResources();
    ReleaseCharacterPortraits();

    RunLog::Line("device: the replay window dropped %zu animated agent(s) and its composed"
                 " characters - they were built by the device that was just replaced",
                 dropped);
}
void ReplayWindow::OnDeviceRestored() {}

// ---------------------------------------------------------------------------
// Window sizing
// ---------------------------------------------------------------------------

void ReplayWindow::OnWindowSizeChanged(int width, int height)
{
    if (width <= 0 || height <= 0) return;
    if (!m_deviceResources) return;

    if (m_deviceResources->WindowSizeChanged(width, height))
    {
        if (m_mapRenderer)
            m_mapRenderer->OnViewPortChanged(static_cast<float>(width), static_cast<float>(height));
    }
}

std::filesystem::path FindTexturesDDSDir()
{
    wchar_t exeBuf[MAX_PATH];
    GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    auto dir = std::filesystem::path(exeBuf).parent_path();
    for (; ; dir = dir.parent_path())
    {
        auto candidate = dir / L"Textures" / L"DDS";
        if (std::filesystem::is_directory(candidate))
            return candidate;
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
    }
    return {};
}

void ReplayWindow::OnDestroy()
{
    SaveAutoCamSettings();
    m_alive = false;
}

// ---------------------------------------------------------------------------
// Phase 2+ stub
// ---------------------------------------------------------------------------

void ReplayWindow::LoadReplayData(const std::filesystem::path& matchFolderPath)
{
    m_replayCtx.matchFolderPath = matchFolderPath;
}

// ---------------------------------------------------------------------------
// Win32 message handler
// ---------------------------------------------------------------------------

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

LRESULT CALLBACK ReplayWindow::WndProc(HWND hWnd, UINT message, WPARAM wParam, LPARAM lParam)
{
    auto* rw = reinterpret_cast<ReplayWindow*>(GetWindowLongPtr(hWnd, GWLP_USERDATA));

    // Forward to ImGui if initialized (save/restore main app context).
    // Split capture checks: keyboard only blocks when a text input widget is
    // active (WantTextInput), so WASD camera movement works even when an ImGui
    // window (e.g. Agent Offset) has focus. Mouse is blocked only when the
    // cursor is over an ImGui window (WantCaptureMouse).
    bool imguiCaptureMouse = false;
    bool imguiCaptureKeys  = false;
    if (rw && rw->m_imguiInitialized)
    {
        ImGuiContext* prevCtx = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(rw->m_imguiContext);

        if (ImGui_ImplWin32_WndProcHandler(hWnd, message, wParam, lParam))
        {
            ImGui::SetCurrentContext(prevCtx);
            return true;
        }

        imguiCaptureMouse = ImGui::GetIO().WantCaptureMouse;
        imguiCaptureKeys  = ImGui::GetIO().WantTextInput || rw->m_clSkillSearchFocused
                          || rw->m_annotationMgr.IsBookmarkPopupActive();
        ImGui::SetCurrentContext(prevCtx);
    }

    bool isReady = rw && rw->m_loadingPhase == LoadingPhase::Ready;
    // A clip being rendered keeps the camera exactly where the user framed it.
    bool clipRendering = rw && rw->IsClipRendering();
    bool keyAllowed   = isReady && !imguiCaptureKeys && !clipRendering;
    bool mouseAllowed = isReady && !imguiCaptureMouse && !clipRendering;

    switch (message)
    {
    case WM_KEYDOWN:
        if (keyAllowed && !rw->m_playerMenuBlocksHotkeys && rw->m_inputManager)
            rw->m_inputManager->OnKeyDown(wParam, hWnd);
        break;

    case WM_KEYUP:
        if (keyAllowed && rw->m_inputManager)
            rw->m_inputManager->OnKeyUp(wParam, hWnd);
        break;

    case WM_INPUT:
        if (mouseAllowed && !rw->m_pipHovered && rw->m_mapRenderer)
        {
            bool dragging = rw->m_rightMouseDown || rw->m_leftMouseDown;
            if (dragging)
            {
                UINT dwSize = sizeof(RAWINPUT);
                BYTE lpb[sizeof(RAWINPUT)];
                GetRawInputData((HRAWINPUT)lParam, RID_INPUT, lpb, &dwSize, sizeof(RAWINPUTHEADER));
                auto* raw = reinterpret_cast<RAWINPUT*>(lpb);
                if (raw->header.dwType == RIM_TYPEMOUSE)
                {
                    float dx = static_cast<float>(raw->data.mouse.lLastX);
                    float dy = static_cast<float>(raw->data.mouse.lLastY);
                    Camera* cam = rw->m_mapRenderer->GetCamera();
                    const float panMul = GuiGlobalConstants::ClampReplayCameraSensitivityMultiplier(
                        GuiGlobalConstants::replay_camera_pan_speed_multiplier);
                    const float rotMul = GuiGlobalConstants::ClampReplayCameraSensitivityMultiplier(
                        GuiGlobalConstants::replay_camera_rotation_speed_multiplier);

                    if (rw->m_leftMouseDown)
                    {
                        XMFLOAT3 right = cam->GetRight3f();
                        XMFLOAT3 up    = cam->GetUp3f();
                        XMFLOAT3 pos   = cam->GetPosition3f();
                        float s = rw->m_panSpeed * panMul;
                        pos.x += (-dx * right.x + dy * up.x) * s;
                        pos.y += (-dx * right.y + dy * up.y) * s;
                        pos.z += (-dx * right.z + dy * up.z) * s;
                        cam->SetPosition(pos.x, pos.y, pos.z);
                    }

                    // Live mode: GW's own mouse look (ReplayWindow_Live.cpp LiveMouseLook).
                    if (rw->m_rightMouseDown && !rw->m_topViewActive && rw->m_liveMode &&
                        rw->m_cameraMode == CameraMode::FollowAgent)
                        rw->LiveMouseLook(dx, dy);
                    else if (rw->m_rightMouseDown && !rw->m_topViewActive)
                    {
                        const auto& hk = ReplayHotkeys::Get();
                        float radX = DirectX::XMConvertToRadians(0.25f * dx * rotMul) * (hk.invertMouseX ? -1.f : 1.f);
                        float radY = DirectX::XMConvertToRadians(0.25f * dy * rotMul) * (hk.invertMouseY ? -1.f : 1.f);

                        if (rw->m_cameraMode == CameraMode::FollowAgent)
                        {
                            rw->m_followYaw   += radX;
                            rw->m_followPitch  = std::clamp(rw->m_followPitch + radY,
                                                            rw->kFollowMinPitch, rw->kFollowMaxPitch);
                        }
                        else
                        {
                            cam->OnMouseMove(radX, radY);
                        }
                    }
                }
                if (rw->m_leftMouseDown)
                    SetCursorPos(rw->m_mouseDragOrigin.x, rw->m_mouseDragOrigin.y);
            }
        }
        break;

    case WM_LBUTTONDOWN:
        // Live mode: the left button for "both buttons walk forward" (ReplayWindow_Live.cpp).
        if (mouseAllowed && rw && rw->m_liveMode)
            rw->m_liveLeftDown = true;
        if (mouseAllowed && rw && rw->m_cameraMode != CameraMode::FollowAgent
            && !rw->m_annotationMgr.IsDrawModeActive())
        {
            rw->m_leftClickPending = true;
            GetCursorPos(&rw->m_mouseDragOrigin);
        }
        break;

    case WM_LBUTTONUP:
        if (rw)
        {
            rw->m_liveLeftDown = false;
            if (rw->m_leftClickPending)
                rw->m_leftClickPending = false;

            if (rw->m_leftMouseDown)
            {
                rw->m_leftMouseDown = false;
                if (!rw->m_rightMouseDown)
                {
                    ClipCursor(nullptr);
                    SetCursorPos(rw->m_mouseDragOrigin.x, rw->m_mouseDragOrigin.y);
                    ShowCursor(TRUE);
                    ReleaseCapture();
                }
                else
                {
                    // Right drag continues: keep the cursor clipped.
                    ShowCursor(TRUE);
                }
            }
        }
        break;

    case WM_RBUTTONDOWN:
        if (mouseAllowed && !rw->m_pipHovered && rw)
        {
            rw->m_rightMouseDown = true;
            if (!rw->m_leftMouseDown)
            {
                GetCursorPos(&rw->m_mouseDragOrigin);
                RECT clip = { rw->m_mouseDragOrigin.x, rw->m_mouseDragOrigin.y,
                              rw->m_mouseDragOrigin.x + 1, rw->m_mouseDragOrigin.y + 1 };
                ClipCursor(&clip);
                SetCapture(hWnd);
            }
            // Live mode: no cursor during the mouse look (ReplayWindow_Live.cpp LiveRightButton).
            if (rw->m_liveMode && !rw->m_leftMouseDown)
                rw->LiveRightButton(true, false);
        }
        break;

    case WM_RBUTTONUP:
        if (rw && rw->m_rightMouseDown)
        {
            rw->m_rightMouseDown = false;
            if (!rw->m_leftMouseDown)
            {
                ClipCursor(nullptr);
                ReleaseCapture();
                // Live mode: the cursor back where the press was, shown again.
                if (rw->m_liveMode)
                    rw->LiveRightButton(false, false);
            }
        }
        break;

    case WM_MBUTTONDOWN:
        if (mouseAllowed && rw->m_inputManager)
            rw->m_inputManager->OnMouseDown(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), wParam, hWnd, message);
        break;

    case WM_MBUTTONUP:
        if (mouseAllowed && rw->m_inputManager)
            rw->m_inputManager->OnMouseUp(GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam), wParam, hWnd, message);
        break;

    case WM_MOUSEWHEEL:
        if (mouseAllowed && rw->m_mapRenderer)
        {
            float delta = static_cast<float>(GET_WHEEL_DELTA_WPARAM(wParam)) / WHEEL_DELTA;
            const float zoomMul = GuiGlobalConstants::ClampReplayCameraSensitivityMultiplier(
                GuiGlobalConstants::replay_camera_zoom_speed_multiplier);

            if (rw->m_topViewActive)
            {
                Camera* cam = rw->m_mapRenderer->GetCamera();
                XMFLOAT3 pos = cam->GetPosition3f();
                float zoomFactor = (delta > 0)
                    ? (1.f + (0.90f - 1.f) * zoomMul)
                    : (1.f + (1.12f - 1.f) * zoomMul);
                pos.y = std::max(200.f, pos.y * zoomFactor);
                cam->SetPosition(pos.x, pos.y, pos.z);
            }
            else if (rw->m_cameraMode == CameraMode::FollowAgent && rw->m_liveMode)
            {
                // GW's wheel (GmCam 0x4F6470): 93.75 units a notch on the target and the current
                // distance alike, no easing, at most 900 (ReplayWindow_Live.cpp).
                const float d = std::clamp(rw->m_followDistTarget - delta * rw->kLiveZoomPerNotch * zoomMul,
                                           rw->kFollowMinDist, rw->kLiveZoomMax);
                rw->m_followDistTarget = rw->m_followDist = d;
            }
            else if (rw->m_cameraMode == CameraMode::FollowAgent)
            {
                float factor = (delta > 0)
                    ? (1.f + (0.85f - 1.f) * zoomMul)
                    : (1.f + (1.18f - 1.f) * zoomMul);
                rw->m_followDistTarget = std::clamp(
                    rw->m_followDistTarget * factor,
                    rw->kFollowMinDist, rw->kFollowMaxDist);
            }
            else
            {
                Camera* cam = rw->m_mapRenderer->GetCamera();
                XMFLOAT3 look = cam->GetLook3f();
                XMFLOAT3 pos  = cam->GetPosition3f();
                float z = delta * rw->m_zoomSpeed * zoomMul;
                pos.x += look.x * z;
                pos.y += look.y * z;
                pos.z += look.z * z;
                cam->SetPosition(pos.x, pos.y, pos.z);
            }
        }
        break;

    case WM_SETCURSOR:
        g_CursorInClientArea = (LOWORD(lParam) == HTCLIENT);
        if (g_CursorInClientArea && g_Cursors.loaded)
        {
            // Checked here rather than relying on g_CurrentCursor: that global
            // is shared with the browser window, whose render loop runs after
            // ours each frame and would overwrite whatever we set.
            if (g_AppBusy || (rw && rw->IsLoading()))
            {
                if (HCURSOR w = g_Cursors.Get(CursorMode::Wait))
                { ::SetCursor(w); return TRUE; }
            }
            if (rw && rw->m_leftMouseDown)
                return TRUE;  // cursor hidden during left-drag pan
            if (rw && rw->m_rightMouseDown)
            {
                ::SetCursor(g_Cursors.Get(CursorMode::Precision));
                return TRUE;
            }
            if (g_DraggingWindow)
            {
                ::SetCursor(g_Cursors.Get(CursorMode::Move));
                return TRUE;
            }
            HCURSOR cur = g_Cursors.Get(g_CurrentCursor);
            if (cur) { ::SetCursor(cur); return TRUE; }
        }
        break;

    case WM_MOUSELEAVE:
        if (rw && rw->m_inputManager)
            rw->m_inputManager->OnMouseLeave(hWnd);
        break;

    case WM_MENUCHAR:
        // Alt+X (the clip editor) and other Alt chords: no menu owns them, so no error beep.
        return MAKELRESULT(0, MNC_CLOSE);

    case WM_ACTIVATE:
        if (rw && rw->m_inputManager)
        {
            if (LOWORD(wParam) != WA_INACTIVE)
            {
                rw->m_inputManager->ReRegisterRawInput();
                OutputDebugStringA("ReplayWindow: Activated (input re-attached)\n");
            }
            else
            {
                // Live mode: a right drag cut off here gives the cursor back (ReplayWindow_Live.cpp).
                if (rw->m_liveMode)
                    rw->LiveCursorLost(false);
                // Never leave the cursor pinned by a drag once we lose focus.
                if (rw->m_leftMouseDown || rw->m_rightMouseDown)
                    ClipCursor(nullptr);
                rw->m_inputManager->OnFocusLost();
                OutputDebugStringA("ReplayWindow: Deactivated (input detached)\n");
            }
        }
        break;

    case WM_SIZE:
        if (rw && wParam != SIZE_MINIMIZED)
            rw->OnWindowSizeChanged(LOWORD(lParam), HIWORD(lParam));
        break;

    // Live mode: a right drag that ends without its button-up (the capture taken, the focus or the
    // application gone) gives the cursor back, shown, at the press point (ReplayWindow_Live.cpp).
    case WM_CAPTURECHANGED:
        // Our own SetCapture (the right-button press itself) also arrives here, naming this window:
        // only another window taking the mouse ends the drag.
        if (rw && rw->m_liveMode && reinterpret_cast<HWND>(lParam) != hWnd)
            rw->LiveCursorLost(false);
        break;
    case WM_KILLFOCUS:
        if (rw && rw->m_liveMode)
            rw->LiveCursorLost(false);
        break;
    case WM_ACTIVATEAPP:
        if (rw && rw->m_liveMode && !wParam)
            rw->LiveCursorLost(false);
        break;

    case WM_DESTROY:
        if (rw && rw->m_liveMode)
            rw->LiveCursorLost(false);
        if (rw) rw->OnDestroy();
        break;

    case WM_DROPFILES:
        if (rw) { rw->OnCommsDrop(reinterpret_cast<void*>(wParam)); return 0; }
        break;

    case WM_GETMINMAXINFO:
        if (lParam)
        {
            auto* info = reinterpret_cast<MINMAXINFO*>(lParam);
            info->ptMinTrackSize.x = 320;
            info->ptMinTrackSize.y = 200;
        }
        break;

    }

    return DefWindowProc(hWnd, message, wParam, lParam);
}


// ---------------------------------------------------------------------------
// Piano Roll Panel
// ---------------------------------------------------------------------------

ImU32 PianoRollSkillColor(int skillType, bool bright)
{
    if (skillType >= 2 && skillType <= 12) return bright ? IM_COL32(0xFF,0xB8,0x20,0xFF) : IM_COL32(0x4A,0x3A,0x00,0xFF);
    if (skillType == 31)                   return bright ? IM_COL32(0xFF,0xB8,0x20,0xFF) : IM_COL32(0x4A,0x3A,0x00,0xFF);
    if (skillType == 24)                   return bright ? IM_COL32(0x90,0x40,0xC0,0xFF) : IM_COL32(0x50,0x1A,0x70,0xFF);
    if (skillType == 23 || skillType == 33 || skillType == 34 || skillType == 15)
                                           return bright ? IM_COL32(0x20,0xC0,0xA0,0xFF) : IM_COL32(0x0A,0x3A,0x3A,0xFF);
    if (skillType == 27 || skillType == 26 || skillType == 28)
                                           return bright ? IM_COL32(0x20,0xC0,0xA0,0xFF) : IM_COL32(0x0A,0x3A,0x3A,0xFF);
    if (skillType == 13 || skillType == 18 || skillType == 19 || skillType == 20 || skillType == 32)
                                           return bright ? IM_COL32(0x40,0xC0,0x60,0xFF) : IM_COL32(0x1A,0x5A,0x2A,0xFF);
    if (skillType == 14 || skillType == 16 || skillType == 17 || skillType == 21 ||
        skillType == 25 || skillType == 29 || skillType == 30)
                                           return bright ? IM_COL32(0x60,0x60,0x60,0xFF) : IM_COL32(0x2A,0x2A,0x2A,0xFF);
    if (skillType == 22)                   return bright ? IM_COL32(0x40,0xC0,0x60,0xFF) : IM_COL32(0x1A,0x5A,0x2A,0xFF);
    return bright ? IM_COL32(0x60,0x60,0x60,0xFF) : IM_COL32(0x2A,0x2A,0x2A,0xFF);
}

const char* WeaponTypeName(uint8_t t)
{
    switch (t) {
    case 1:  return "Axe";
    case 2:  return "Sword";
    case 3:  return "Hammer";
    case 4:  return "Bow";
    case 5:  return "Daggers";
    case 6:  return "Scythe";
    case 7:  return "Spear";
    case 8:  return "Staff";
    case 9:  return "Wand";
    case 10: return "Focus";
    case 11: return "Shield";
    default: return "?";
    }
}

// ---------------------------------------------------------------------------
// Heatmap settings persistence
// ---------------------------------------------------------------------------

std::filesystem::path GetHeatmapSettingsPath()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    auto settingsDir = dir / "settings";
    if (!std::filesystem::exists(settingsDir))
        std::filesystem::create_directories(settingsDir);
    return settingsDir / "heatmap_settings.json";
}
