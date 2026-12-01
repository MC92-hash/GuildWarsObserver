#include "pch.h"
#include "ReplayWindow.h"
#include "ReplayHotkeys.h"
#include "RunLog.h"
#include "ui/DiscoveryTour.h"

#include <cstring>
#include <string>

// ---------------------------------------------------------------------------
// DEV TOOL: GWO_TOUR_SHOT=<folder> with GWO_ATTR_BATCH=<list of match folders>. Each replay window
// opens off every monitor at 1600x900, waits for the match's intro to pass, then pictures the
// replay tour: tour_replay_card.png (the invitation), then tour_replay_01.png .. one per step.
// Test mode: config.ini is never written, so the owner's own tour state is untouched.
// ---------------------------------------------------------------------------

void ReplayWindow::ProcessTourShot()
{
    if (s_tourShotDir.empty() || m_tourShotStage >= 99 || m_liveMode) return;
    if (m_loadingPhase != LoadingPhase::Ready) return;

    const double now = ImGui::GetTime();
    const int steps = tour::StepCount(tour::Tour::Replay);
    auto shoot = [&](const std::string& name) {
        m_tourShotPath = s_tourShotDir / name;
        m_tourShotPending = true;
    };

    // Stage 0: ready. 1: the card. 2 + 2i: go to step i; 3 + 2i: its picture.
    if (m_tourShotStage == 0)
    {
        tour::TestSetMode(true);
        m_tourShotAt = now + 9.0;   // the match plays: its intro card is gone by then
        m_tourShotStage = 1;
        return;
    }
    if (now < m_tourShotAt) return;

    if (m_tourShotStage == 1)
    {
        tour::TestShowCard(tour::Tour::Replay);
        m_tourShotAt = now + 1.0;
        m_tourShotStage = 2;
        return;
    }
    if (m_tourShotStage == 2)
    {
        shoot("tour_replay_card.png");
        m_tourShotStage = 3;
        m_tourShotAt = now + 0.3;
        return;
    }
    const int k = m_tourShotStage - 3;   // 0, 1 = step 0; 2, 3 = step 1; ...
    const int step = k / 2;
    if (step < steps)
    {
        if (k % 2 == 0)
        {
            tour::TestGoTo(tour::Tour::Replay, step);
            m_tourShotAt = now + 1.2;   // a panel the step opened sizes itself, the drawings draw in
        }
        else
        {
            char name[64];
            snprintf(name, sizeof(name), "tour_replay_%02d.png", step + 1);
            shoot(name);
            m_tourShotAt = now + 0.3;
        }
        m_tourShotStage++;
        return;
    }
    tour::TestStop();
    tour::TestSetMode(false);
    m_tourShotStage = 99;
    RunLog::Line("tour-shot: %d step(s) pictured for '%s'", steps, m_matchMeta.folder_name.c_str());
}

void ReplayWindow::SaveTourShot()
{
    m_tourShotPending = false;
    DirectX::ScratchImage img;
    if (FAILED(DirectX::CaptureTexture(m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext(),
                                       m_deviceResources->GetRenderTarget(), img)))
        return;
    DirectX::SaveToWICFile(*img.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE,
                           DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), m_tourShotPath.c_str());
    RunLog::Line("tour-shot: picture '%s'", m_tourShotPath.string().c_str());
}

// ---------------------------------------------------------------------------
// The replay tour's steps that put something on screen (ui/DiscoveryTour.cpp, kReplaySteps): a panel
// opened beside its ribbon button, a party window meter switched on, the drawing toolbar with an
// example. Each is undone as its step closes, so the window is left as the viewer had it.
// ---------------------------------------------------------------------------

void ReplayWindow::RegisterTourActions()
{
    // Once for every window: the tour hands back the window its step runs in.
    static const bool s_registered = (tour::SetActions(tour::Tour::Replay,
        [](const char* action, bool start, const void* window) {
            return window && const_cast<ReplayWindow*>(static_cast<const ReplayWindow*>(window))->TourAction(action, start);
        }), true);
    (void)s_registered;
}

bool ReplayWindow::TourAction(const char* action, bool start)
{
    const std::string a = action;
    if (!start)
    {
        for (TourSwitch& sw : m_tourSwitches)
            if (sw.flag) { *sw.flag = sw.was; sw = {}; }
        if (m_tourCharacterOpened)
            std::erase_if(m_characterPanels, [this](const CharacterPanelInstance& p) { return p.uid == m_tourCharacterUid; });
        m_tourCharacterUid = 0;
        m_tourCharacterOpened = false;
        if (a == "draw.example")
        {
            m_annotationMgr.ShowExample(false);
            m_annotationMgr.toolbar_visible = m_tourDrawBarWas;
        }
        return true;
    }

    // Switched on for the step; what was there before comes back as it closes.
    auto switchOn = [this](int slot, bool& flag) {
        m_tourSwitches[slot] = { &flag, flag };
        flag = true;
    };
    if (a == "open.morale")   { switchOn(0, m_showMoralePanel);     return true; }
    if (a == "open.lord")     { switchOn(0, m_showLordDamagePanel); return true; }
    if (a == "open.piano")    { switchOn(0, m_showPianoRoll);       return true; }
    if (a == "open.timeline") { switchOn(0, m_showEventTimeline);   return true; }
    if (a == "open.character")
    {
        // A panel already open is the one to show; else one opens for the step.
        for (const CharacterPanelInstance& p : m_characterPanels)
            if (p.open) { m_tourCharacterUid = p.uid; return true; }
        OpenCharacterPanel();
        m_tourCharacterUid = m_characterPanels.back().uid;
        m_tourCharacterOpened = true;
        return true;
    }
    if (a.rfind("party.", 0) == 0)
    {
        bool* meter = a == "party.effects" ? &m_showPartyEffects
                    : a == "party.damage"  ? &m_showDamageMeter
                    : a == "party.heal"    ? &m_showHealMeter
                    : a == "party.energy"  ? &m_showPartyEnergy : nullptr;
        if (!meter) return false;
        switchOn(0, m_showTeam1Party);
        switchOn(1, *meter);
        return true;
    }
    if (a == "draw.example")
    {
        m_tourDrawBarWas = m_annotationMgr.toolbar_visible;
        m_annotationMgr.toolbar_visible = true;
        m_annotationMgr.ShowExample(true);
        return true;
    }
    return false;
}

// A shortcut as bound, for the tour's {name}s: "" when unbound. The 5 s keys say nothing while they
// sit on the arrows, which step 1 s there (ReplayWindow::Render's shortcuts).
const char* ReplayWindow::TourKeyName(const char* id)
{
    using K = int ReplayHotkeys::*;
    static const std::pair<const char*, K> kKeys[] = {
        { "playPause", &ReplayHotkeys::playPause },             { "rewind5s", &ReplayHotkeys::rewind5s },
        { "forward5s", &ReplayHotkeys::forward5s },             { "speedUp", &ReplayHotkeys::speedUp },
        { "speedDown", &ReplayHotkeys::speedDown },             { "toggleRangeRings", &ReplayHotkeys::toggleRangeRings },
        { "toggleSkillLasers", &ReplayHotkeys::toggleSkillLasers }, { "toggleDrawingBar", &ReplayHotkeys::toggleDrawingBar },
        { "toggleMoralePanel", &ReplayHotkeys::toggleMoralePanel }, { "toggleEventTimeline", &ReplayHotkeys::toggleEventTimeline },
        { "toggleLordDamage", &ReplayHotkeys::toggleLordDamage },   { "toggleAutoCamera", &ReplayHotkeys::toggleAutoCamera },
        { "toggleFogOfWar", &ReplayHotkeys::toggleFogOfWar },       { "toggleTopView", &ReplayHotkeys::toggleTopView },
        { "togglePianoRoll", &ReplayHotkeys::togglePianoRoll },     { "toggleHighlights", &ReplayHotkeys::toggleHighlights },
        { "nextHighlight", &ReplayHotkeys::nextHighlight },         { "prevHighlight", &ReplayHotkeys::prevHighlight },
        { "toggleMinimap", &ReplayHotkeys::toggleMinimap },
    };
    const ReplayHotkeys& hk = ReplayHotkeys::Get();
    int key = 0;
    for (const auto& [name, member] : kKeys)
        if (std::strcmp(name, id) == 0) { key = hk.*member; break; }
    if (key <= 0) return "";
    const bool fiveSeconds = std::strcmp(id, "rewind5s") == 0 || std::strcmp(id, "forward5s") == 0;
    if (fiveSeconds && (key == ImGuiKey_LeftArrow || key == ImGuiKey_RightArrow)) return "";

    // ImGui's names, shortened for a key cap: "LeftArrow" -> "Left", "KeypadAdd" -> "Num +".
    static std::string s_name;
    s_name = ImGui::GetKeyName(static_cast<ImGuiKey>(key));
    static const std::pair<const char*, const char*> kShort[] = {
        { "KeypadAdd", "Num +" }, { "KeypadSubtract", "Num -" }, { "KeypadMultiply", "Num *" },
        { "KeypadDivide", "Num /" }, { "KeypadDecimal", "Num ." }, { "KeypadEnter", "Num Enter" },
        { "PageUp", "Page Up" }, { "PageDown", "Page Down" },
    };
    for (const auto& [from, to] : kShort)
        if (s_name == from) { s_name = to; return s_name.c_str(); }
    if (s_name.size() > 5 && s_name.ends_with("Arrow")) s_name.resize(s_name.size() - 5);
    else if (s_name.size() == 7 && s_name.starts_with("Keypad")) s_name = std::string("Num ") + s_name.back();
    return s_name.c_str();
}
