#include "pch.h"
#include "ReplayWindow.h"
#include "AssetBlacklist.h"
#include "MatchRatings.h"
#include "MatchNotes.h"
#include "MatchBookmarks.h"
#include "AgentSnapshotParser.h"
#include "StoCParser.h"
#include "SkillDatabase.h"
#include "MaxHpSolver.h"
#include "DXMathHelpers.h"
#include "FontConfig.h"
#include "GuiGlobalConstants.h"
#include "MapBrowser.h"
#include "TextureCache.h"
#include "CursorSystem.h"
#include "SpatialAudioEngine.h"
#include "SoundCache.h"
#include "Parsers/BB9AnimationParser.h"
#include "Parsers/FileReferenceParser.h"
#include "ReplayWindow_Internal.h"
#include "../ThirdParty/nanosvg/nanosvg.h"
#include "../ThirdParty/nanosvg/nanosvgrast.h"
#include <d3dcompiler.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <algorithm>
#include <numeric>
#include <json.hpp>
#pragma comment(lib, "d3dcompiler.lib")

// ---------------------------------------------------------------------------
// Extracted from ReplayWindow.cpp (partial-class split). These remain
// ReplayWindow:: member functions; only their definitions live here.
// ---------------------------------------------------------------------------


// ---------------------------------------------------------------------------
// Damage / Heal meter data accumulation
// ---------------------------------------------------------------------------

void ReplayWindow::BuildMeterAbsCache()
{
    // The meters add up the same ledger as the Damage & Healing window: each packet at the number
    // its floater shows, degeneration credited to its caster, minions to their master, no-caster
    // party heals to the skill's caster; map effects, own Health costs, resurrection and victory
    // heals are not anyone's. The ledger is rebuilt once the attributes are solved; so is this.
    if (!m_agentsClassified || !m_maxHpSolved) return;
    const bool ledgerStale = !m_ledgerBuilt || (!m_ledgerUsedAttributes && m_attributesDeduced);
    if (m_meterAbsCacheBuilt && !ledgerStale) return;
    if (ledgerStale) BuildBattleLedger();

    m_meterAbsCache.clear();
    m_meterAbsCache.reserve(m_ledger.size());
    for (const LedgerLine& ln : m_ledger)
    {
        if (ln.src <= 0 || ln.amount <= 0 || IsLedgerMapRow(ln.rowKey)) continue;
        const bool dmg  = ln.kind == LedgerKind::Damage;
        const bool heal = ln.kind == LedgerKind::Heal || ln.kind == LedgerKind::DivineFavor;
        if (!dmg && !heal) continue;
        m_meterAbsCache.push_back({ ln.t, ln.src, ln.amount, dmg });
    }
    m_meterAbsCacheBuilt = true;
    m_meterLastTime = -1.f;   // accumulate again from the start with the new lines
}

ReplayWindow::MaxHpSample ReplayWindow::ResolveMaxHp(const AgentReplayData& ard, float t) const
{
    const AgentSnapshot* snap = FindSnapshotAtTime(ard, t);
    const bool deepWounded = snap && snap->has_deep_wound;

    // A live match: the source writes every agent's maximum with each snapshot, exact (no model of
    // a recording's gaps; the arena's henchman foes would read the 480 fallback otherwise).
    if (m_liveMode && snap && snap->max_hp > 0)
        return { snap->max_hp, false };

    // (0) Forward model: base + armour + weapon set + shrine, then morale, then Deep Wound.
    //
    // Preferred over everything below because it is the only source that follows a weapon swap the
    // instant it happens. The recorded max_hp does not: the server pushes it rarely, and in one
    // measured match a player's value was pushed exactly once and then held for five minutes while
    // he swapped sets dozens of times. The packet-corrected timeline does not either -- it settles
    // on whichever value explains the most packets, which is a player's most common set rather
    // than his current one. That is why a player known to have 570 with his shield out was being
    // shown 540.
    //
    // Deep Wound is already applied inside the model, so it is not reapplied here.
    //
    // The gate asks the model rather than testing ard.armourSolved, because an armour solve is
    // only one of the ways it can produce an answer. A pet wears no armour and a guild hall NPC
    // has a stated maximum, so both are complete without a solve and neither would ever pass an
    // armourSolved test -- which is why, before this, a pet's health fell through to the 480
    // fallback and a Guild Lord was shown 480 instead of 1680. At() already returns Fallback
    // whenever it genuinely cannot run, so the inner check is the whole test.
    if (m_healthInputsBuilt)
    {
        const HealthModel::Breakdown b = HealthModel::At(ard, t, m_healthInputs);
        if (b.source != HealthModel::Source::Fallback && b.total > 0)
            return { b.total, false };
    }

    // (1) Camera-observed max_hp. A number the server actually sent, which is worth more than any
    // reconstruction of it -- even though it may be stale for the current weapon set, since the
    // server pushes it rarely.
    if (m_matchMeta.recording_version >= 2)
    {
        uint32_t maxHp = ard.maxHpAtTime(t);
        if (maxHp > 0)
        {
            // Unlike the timeline this value may ALREADY carry the reduction,
            // in the small share of cases where the observer captured the
            // refreshed field. Only reduce when it still reads as it did
            // before the episode began, so the 20% is never applied twice.
            if (deepWounded)
            {
                uint32_t before = ard.maxHpBeforeDeepWound(t);
                if (before == 0 || maxHp == before)
                    maxHp = AgentReplayData::ApplyDeepWound(maxHp);
            }
            return { maxHp, false };
        }
    }

    // Everything below is inferred from packet decimals rather than measured, and is reported as
    // estimated so the party bar prefixes it with a tilde. These are last-resort methods: they
    // search for whichever number makes the most damage fractions land on whole health, with no
    // notion of what a maximum can be made of. One player with no camera reading at all was shown
    // 697 that way -- a value that explains none of his packets and that no combination of runes,
    // weapon mods and morale can produce.

    // (2) Effective timeline reconstructed from corrected packet denominators. Entries exclude
    // Deep Wound by construction, so the reduction is applied here.
    if (uint32_t eff = ard.effectiveMaxHpAtTime(t))
        return { deepWounded ? AgentReplayData::ApplyDeepWound(eff) : eff, true };

    // (3) Solved per weapon set from combat decimals and skill breakpoints.
    if (uint32_t solved = ard.solvedMaxHpAtTime(t))
        return { deepWounded ? AgentReplayData::ApplyDeepWound(solved) : solved, true };

    // (4) Last of all: base health is 100 at level 1 and rises 20 per level, so 20*level + 80 --
    // the documented 480 at level 20, not 500.
    uint32_t estimated = (ard.playerLevel > 0) ? (20 * ard.playerLevel + 80) : 480;
    if (m_allInBuilt && AllIn::Applies(&m_allIn, ard.agent_id)) estimated += AllIn::kHealthBonus;
    if (deepWounded) estimated = AgentReplayData::ApplyDeepWound(estimated);
    return { estimated, true };
}

void ReplayWindow::AccumulateMeterData()
{
    if (!m_replayCtx.stocLoaded || !m_replayCtx.agentsLoaded) return;

    BuildMeterAbsCache();

    float curTime = m_debugTimeline;

    if (curTime < m_meterLastTime || m_meterLastTime < 0.f)
    {
        m_meterDmg.clear();
        m_meterHeal.clear();
        m_meterTotalDmg = 0;
        m_meterTotalHeal = 0;
        m_meterTotalDmgTeam1 = 0;
        m_meterTotalDmgTeam2 = 0;
        m_meterTotalHealTeam1 = 0;
        m_meterTotalHealTeam2 = 0;
        m_meterMaxDmg = 0;
        m_meterMaxHeal = 0;
        m_meterLastIdx = 0;
    }

    int n = (int)m_meterAbsCache.size();
    for (int i = m_meterLastIdx; i < n; ++i)
    {
        auto& e = m_meterAbsCache[i];
        if (e.time > curTime) break;

        uint8_t casterTeam = 0;
        auto ait = m_replayCtx.agents.find(e.casterId);
        if (ait != m_replayCtx.agents.end())
            casterTeam = ait->second.teamId;

        if (e.isDamage)
        {
            m_meterDmg[e.casterId].value += e.absValue;
            m_meterTotalDmg += e.absValue;
            if (casterTeam == 1)       m_meterTotalDmgTeam1 += e.absValue;
            else if (casterTeam == 2)  m_meterTotalDmgTeam2 += e.absValue;
            else { m_meterTotalDmgTeam1 += e.absValue; m_meterTotalDmgTeam2 += e.absValue; }
            if (m_meterDmg[e.casterId].value > m_meterMaxDmg)
                m_meterMaxDmg = m_meterDmg[e.casterId].value;
        }
        else
        {
            m_meterHeal[e.casterId].value += e.absValue;
            m_meterTotalHeal += e.absValue;
            if (casterTeam == 1)       m_meterTotalHealTeam1 += e.absValue;
            else if (casterTeam == 2)  m_meterTotalHealTeam2 += e.absValue;
            else { m_meterTotalHealTeam1 += e.absValue; m_meterTotalHealTeam2 += e.absValue; }
            if (m_meterHeal[e.casterId].value > m_meterMaxHeal)
                m_meterMaxHeal = m_meterHeal[e.casterId].value;
        }
        m_meterLastIdx = i + 1;
    }

    m_meterLastTime = curTime;
}


// ---------------------------------------------------------------------------

void ReplayWindow::DrawPartyWindows()
{
    if (!m_replayCtx.agentsLoaded || !m_agentsClassified) return;

    if (m_showDamageMeter || m_showHealMeter)
        AccumulateMeterData();

    ID3D11Device* dev = m_deviceResources->GetD3DDevice();
    PartyIcons icons = LoadAllPartyIcons(dev);

    const ImGuiViewport* vp = ImGui::GetMainViewport();
    float vpW = vp->Size.x;
    float vpH = vp->Size.y;

    constexpr float kBarHeight    = 23.f;
    constexpr float kNpcBarHeight = 17.f;
    constexpr float kBarSpacing   = 4.f;
    // The calculated energy strip under each player's health bar (the row with the name), and the
    // gap above it.
    constexpr float kEnergyH      = 7.f;
    constexpr float kEnergyGap    = 2.f;   // room for the strip's 1 px outline
    constexpr float kDeathGraceSec = 5.f;
    float padY = ImGui::GetStyle().WindowPadding.y;
    float titleBarH = ImGui::GetFrameHeight();
    float treeNodeH = ImGui::GetFrameHeight() + kBarSpacing;
    float curTime = m_debugTimeline;

    auto IsSpiritHidden = [&](const AgentReplayData& ard) -> bool {
        if (ard.type != AgentType::Spirit) return false;
        if (ard.overlapHidden) return true;
        if (ard.snapshots.empty()) return true;

        // Spirit outside its snapshot time range is gone
        if (curTime < ard.snapshots.front().time ||
            curTime > ard.snapshots.back().time)
            return true;

        const AgentSnapshot* snap = FindSnapshotAtTime(ard, curTime);
        if (!snap) return true;

        // Primary check: is_alive == false means the spirit no longer exists
        if (!snap->is_alive)
        {
            float goneStart = ard.notAliveTransitionTime(curTime);
            if (curTime - goneStart > kDeathGraceSec)
                return true;
        }

        // Secondary check: is_dead flag (covers explicit kills)
        if (snap->is_dead)
        {
            float deathStart = ard.deathTransitionTime(curTime);
            if (curTime - deathStart > kDeathGraceSec)
                return true;
        }

        return false;
    };

    // Summoned minions (e.g. Bone Horror): the ally entry only appears while
    // the agent exists and is alive (same rule as its 3D model / minimap dot).
    auto IsMinionHidden = [&](const AgentReplayData& ard) -> bool {
        if (ard.type != AgentType::NPC) return false;
        if (!IsNpcHiddenWhenDead(ard.modelId)) return false;
        return !ard.isMinionVisibleAtTime(curTime);
    };

    bool bothMeters = m_showDamageMeter && m_showHealMeter;

    // Where a panel's morale + effects strip starts and which way it runs (DrawPartyEffectStrip).
    struct EffectStrip { float anchorX; bool toLeft; float clipY0, clipY1; };
    constexpr ImU32 kDmgBarCol  = IM_COL32(0xD0, 0x8C, 0x20, 0x80);
    constexpr ImU32 kHealBarCol = IM_COL32(0x40, 0xA8, 0x40, 0x80);

    auto DrawBars = [&](ImDrawList* dl, float availW,
                        const std::vector<int>& ids, float barH,
                        bool filterSpirits, bool leftSide, float maxBarW,
                        int teamTotalDmg, int teamTotalHeal, bool withEnergy = false,
                        const EffectStrip* strip = nullptr)
    {
        int n = static_cast<int>(ids.size());
        for (int i = 0; i < n; ++i)
        {
            int agentId = ids[i];
            auto it = m_replayCtx.agents.find(agentId);
            if (it == m_replayCtx.agents.end()) continue;

            const AgentReplayData& ard = it->second;
            if (filterSpirits && IsSpiritHidden(ard))
                continue;
            if (IsMinionHidden(ard))
                continue;

            const AgentSnapshot* snap = FindSnapshotAtTime(ard, m_debugTimeline);
            bool isDead = snap ? snap->is_dead : false;

            ImVec2 cursor = ImGui::GetCursorScreenPos();
            withEnergy = withEnergy && m_showPartyEnergy;
            const float energyRowH = withEnergy ? kEnergyH + kEnergyGap : 0.f;

            // Left-click follows; right-click, the "..." button or Shift+F10 / Menu on the focused
            // row opens the player's context menu (ReplayWindow_PlayerContextMenu.cpp). Neither
            // opens player info or touches the ring and fog filters: the menu does that on request.
            const bool isPlayerRow = (ard.type == AgentType::Player);
            const bool drawMode = m_annotationMgr.IsDrawModeActive();
            char btnId[32];
            snprintf(btnId, sizeof(btnId), "##PB%d", agentId);
            if (isPlayerRow) ImGui::SetNextItemAllowOverlap();
            const bool rowPressed = ImGui::InvisibleButton(btnId, ImVec2(availW, barH + energyRowH));
            const bool rowHovered = ImGui::IsItemHovered();
            const bool rowFocused = ImGui::IsItemFocused();
            const ImGuiID rowId   = ImGui::GetItemID();
            const ImVec2 afterRow = ImGui::GetCursorScreenPos();
            // Enter/Space on the focused row follows too (a mouse press is already handled above).
            const bool navActivated = rowPressed && !ImGui::IsMouseReleased(ImGuiMouseButton_Left);
            if ((ImGui::IsItemClicked(ImGuiMouseButton_Left) || navActivated) && !drawMode)
            {
                // A live match: a row is a target, as in the game; the camera stays on the player.
                if (m_liveMode) LiveClickAgent(agentId);
                else EnterFollowMode(agentId);
            }
            if (isPlayerRow && !drawMode)
            {
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
                    RequestPlayerContextMenu(agentId, false);
                else if (rowFocused && (ImGui::IsKeyPressed(ImGuiKey_Menu, false) ||
                         (ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_F10, false))))
                    RequestPlayerContextMenu(agentId, true);
            }
            if (m_playerMenuReturnFocusAgent == agentId)
            {
                ImGui::SetFocusID(rowId, ImGui::GetCurrentWindow());
                ImGui::FocusWindow(ImGui::GetCurrentWindow());
                if (m_playerMenuReturnFocusNav)
                {
                    GImGui->NavDisableHighlight  = false;
                    GImGui->NavDisableMouseHover = true;
                }
                m_playerMenuReturnFocusAgent = -1;
            }

            bool isFogHidden = (m_fogPerspective > 0 && ard.teamId != m_fogPerspective && IsAgentInFog(agentId));

            ImTextureID carriedFlagTex =
                CarriedBundleIcon(m_deviceResources->GetD3DDevice(), agentId);

            uint32_t absMaxHp = 0;
            bool hpEstimated = false;
            if (m_showAbsoluteHp)
            {
                auto sample = ResolveMaxHp(ard, m_debugTimeline);
                absMaxHp = sample.value;
                hpEstimated = sample.estimated;
            }

            // A summon's level is the one number on this row that says something about the
            // player who made it: "Create a level 1...16 spirit" is a breakpoint table, so a
            // level 13 Rejuvenation spirit is Restoration Magic 12 read straight off the ally
            // list. The recording gives it (infos.json), and only for the first agent of a
            // recycled id - so it is 0 for a spirit whose slot had been used before, and a row
            // with nothing to say says nothing.
            const char* barLabel = ard.partyBarLabel.c_str();
            char levelledLabel[160];
            if (ard.playerLevel > 0 &&
                (ard.type == AgentType::Spirit || IsMinionModelId(ard.modelId)))
            {
                snprintf(levelledLabel, sizeof(levelledLabel), "Lvl %d %s",
                         ard.playerLevel, ard.partyBarLabel.c_str());
                barLabel = levelledLabel;
            }

            DrawPartyHealthBar(dl, cursor, availW, barH,
                               snap, ard.teamId, isDead,
                               barLabel, icons,
                               m_liveMode ? m_liveTargetId : m_followedAgentId, agentId, isFogHidden,
                               carriedFlagTex, absMaxHp, hpEstimated,
                               dev, m_debugTimeline, m_liveMode);

            // A live match's self-test asked what this frame draws: the row's indicators and fill.
            if (m_liveMode && m_liveReportHud && snap)
            {
                std::string marks;
                if (!isDead)
                {
                    if (snap->has_weapon_spell) marks += " weapon-spell";
                    if (snap->has_enchantment) marks += " enchanted";
                    if (snap->has_condition || snap->has_deep_wound || snap->has_bleeding || snap->has_poison) marks += " condition";
                    if (snap->has_hex) marks += " hexed";
                    if (snap->has_deep_wound) marks += " deep-wound";
                }
                const char* fill = isDead ? "dead" : snap->has_poison ? "poisoned" : snap->has_bleeding ? "bleeding"
                                 : snap->has_degen_hex ? "hexed" : "team";
                m_liveHudReport += std::format("party row {} fill {} icons [{} ]; ", agentId, fill, marks);
            }

            if (withEnergy)
            {
                const float ey = cursor.y + barH + kEnergyGap;
                DrawPartyEnergyBar(dl, ard, ImVec2(cursor.x, ey), ImVec2(cursor.x + availW, ey + kEnergyH));
            }

            if (strip)
                DrawPartyEffectStrip(agentId, strip->anchorX, strip->toLeft, cursor.y, barH, strip->clipY0, strip->clipY1);

            // The "..." menu button over the bar's right end. Always submitted, so Tab reaches it;
            // painted only while the row, the button or the menu for this player has attention.
            // A live match has no player menu, so no button either.
            if (isPlayerRow && !m_liveMode)
            {
                constexpr float kDotsW = 18.f;
                const ImVec2 b0(cursor.x + availW - kDotsW - 2.f, cursor.y + 2.f);
                const ImVec2 b1(b0.x + kDotsW, cursor.y + barH - 2.f);
                ImGui::SetCursorScreenPos(b0);
                char dotsId[32];
                snprintf(dotsId, sizeof(dotsId), "##PBmenu%d", agentId);
                const bool dotsPressed = ImGui::InvisibleButton(dotsId, ImVec2(b1.x - b0.x, b1.y - b0.y));
                const bool dotsHovered = ImGui::IsItemHovered();
                const bool dotsFocused = ImGui::IsItemFocused();
                if (dotsPressed && !drawMode)
                    RequestPlayerContextMenu(agentId, !ImGui::IsMouseReleased(ImGuiMouseButton_Left));
                else if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && !drawMode)
                    RequestPlayerContextMenu(agentId, false);
                else if (dotsFocused && !drawMode && (ImGui::IsKeyPressed(ImGuiKey_Menu, false) ||
                         (ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_F10, false))))
                    RequestPlayerContextMenu(agentId, true);
                if (dotsHovered)
                {
                    g_CurrentCursor = CursorMode::Clickable;
                    ImGui::SetTooltip("Player actions (right-click the row, or Shift+F10)");
                }
                const bool menuForThis = m_playerMenuWasOpen && m_playerMenuAgentId == agentId;
                if (rowHovered || rowFocused || dotsHovered || dotsFocused || menuForThis)
                {
                    ImDrawList* odl = ImGui::GetWindowDrawList();
                    odl->AddRectFilled(b0, b1, dotsHovered || menuForThis ? IM_COL32(0, 0, 0, 0xD0)
                                                                          : IM_COL32(0, 0, 0, 0x90), 3.f);
                    if (dotsHovered || dotsFocused || menuForThis)
                        odl->AddRect(b0, b1, IM_COL32(0xCB, 0xAA, 0x09, 0xFF), 3.f);
                    const float cy = (b0.y + b1.y) * 0.5f, cx = (b0.x + b1.x) * 0.5f;
                    for (int d = -1; d <= 1; ++d)
                        odl->AddCircleFilled(ImVec2(cx + d * 4.5f, cy), 1.6f, IM_COL32(0xF0, 0xE6, 0xC8, 0xFF));
                }
                ImGui::SetCursorScreenPos(afterRow);
            }

            if (m_showDamageMeter || m_showHealMeter)
            {
                ImDrawList* fgDl = ImGui::GetForegroundDrawList();
                float meterH = bothMeters ? barH * 0.5f : barH * 0.75f;

                float singleOffset = bothMeters ? 0.f : (barH - meterH) * 0.5f;

                if (m_showDamageMeter)
                {
                    auto dit = m_meterDmg.find(agentId);
                    int dmgVal = (dit != m_meterDmg.end()) ? dit->second.value : 0;
                    float slotY = cursor.y + singleOffset;
                    DrawMeterBar(fgDl, cursor, availW, slotY, meterH,
                                 dmgVal, m_meterMaxDmg, teamTotalDmg,
                                 leftSide, maxBarW, kDmgBarCol);
                }

                if (m_showHealMeter)
                {
                    auto hit = m_meterHeal.find(agentId);
                    int healVal = (hit != m_meterHeal.end()) ? hit->second.value : 0;
                    float slotY = bothMeters ? cursor.y + barH * 0.5f
                                             : cursor.y + singleOffset;
                    DrawMeterBar(fgDl, cursor, availW, slotY, meterH,
                                 healVal, m_meterMaxHeal, teamTotalHeal,
                                 leftSide, maxBarW, kHealBarCol);
                }
            }
        }
    };

    auto CountVisibleNpcs = [&](const std::vector<int>& npcIds) -> int {
        int count = 0;
        for (int id : npcIds)
        {
            auto it = m_replayCtx.agents.find(id);
            if (it == m_replayCtx.agents.end()) continue;
            const AgentReplayData& ard = it->second;
            if (IsSpiritHidden(ard)) continue;
            if (IsMinionHidden(ard)) continue;
            ++count;
        }
        return count;
    };

    bool& s_alliesOpenTeam1 = m_alliesOpenTeam1;
    bool& s_alliesOpenTeam2 = m_alliesOpenTeam2;

    auto DrawTeamPanel = [&](const char* title, bool* show,
                             const std::vector<int>& playerIds,
                             const std::vector<int>& npcIds,
                             ImVec4 bgCol, bool leftSide,
                             bool* prevAlliesOpen,
                             const char* layoutKey,
                             int teamTotalDmg, int teamTotalHeal)
    {
        if (!*show || playerIds.empty()) return;

        int nPlayers = static_cast<int>(playerIds.size());
        bool hasNpcs = !npcIds.empty();
        float panelW = std::clamp(vpW * 0.18f, 220.f, 350.f);

        // The game's dialog frame (UiCtlDlgProc 0x87d340, decoded 2026-10-05). The ImGui window IS
        // the game's art rect: a 32 px title strip (134731) on top, the 128x128 frame (158484)
        // below, the client area 17 px in from the sides, 42 from the top, 21 from the bottom.
        constexpr float kFrameSide = 17.f, kFrameTop = 42.f, kFrameBottom = 21.f;
        uint8_t panelTeam = 0;
        if (auto pit = m_replayCtx.agents.find(playerIds.front()); pit != m_replayCtx.agents.end())
            panelTeam = pit->second.teamId;

        const float energyRowsH = m_showPartyEnergy ? nPlayers * (kEnergyH + kEnergyGap) : 0.f;
        float playersH = nPlayers * kBarHeight + energyRowsH + (nPlayers - 1) * kBarSpacing;
        float alliesHeaderH = hasNpcs ? treeNodeH + kBarSpacing : 0.f;

        // The Guild Lord and Bodyguards stay on show under the Allies header; only the
        // rest (knights, archers, footmen, pets, spirits, minions) fold away.
        std::vector<int> pinnedNpcIds, foldNpcIds;
        for (int id : npcIds)
        {
            auto it = m_replayCtx.agents.find(id);
            const bool pinned = it != m_replayCtx.agents.end() &&
                (it->second.categoryName == "Guild Lord" || it->second.categoryName == "Bodyguard");
            (pinned ? pinnedNpcIds : foldNpcIds).push_back(id);
        }
        const int nPinned = CountVisibleNpcs(pinnedNpcIds);
        const float pinnedH = nPinned * (kNpcBarHeight + kBarSpacing);
        float collapsedH = kFrameTop + kFrameBottom + playersH + alliesHeaderH + pinnedH + 4.f;

        if (!m_partyWindowsPositioned)
        {
            if (m_panelLayout.HasSavedPosition(layoutKey))
            {
                m_panelLayout.ApplyPosition(layoutKey);
                if (m_panelLayout.HasSavedSize(layoutKey))
                    m_panelLayout.ApplySize(layoutKey);
                else
                    ImGui::SetNextWindowSize(ImVec2(panelW, collapsedH));
            }
            else
            {
                float midY = vp->Pos.y + vpH * 0.5f;
                float marginX = vpW * 0.02f;
                ImVec2 pos;
                if (leftSide)
                    pos = ImVec2(vp->Pos.x + marginX, midY - collapsedH * 0.5f);
                else
                    pos = ImVec2(vp->Pos.x + vpW - panelW - marginX, midY - collapsedH * 0.5f);
                ImGui::SetNextWindowPos(pos);
                ImGui::SetNextWindowSize(ImVec2(panelW, collapsedH));
            }
        }

        (void)bgCol;
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.f, 0.f, 0.f, 0.f));
        ImGui::PushStyleColor(ImGuiCol_TitleBg,       ImVec4(0.06f, 0.06f, 0.08f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_TitleBgActive,  ImVec4(0.08f, 0.08f, 0.10f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.96f, 0.89f, 0.71f, 1.0f));

        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, kBarSpacing));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(kFrameSide, kFrameBottom));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);

        if (ImGui::Begin(title, show, ImGuiWindowFlags_NoTitleBar))
        {
            ImGui::PopStyleColor();

            m_panelLayout.TrackWindow(layoutKey);

            // --- The game's frame, under everything the window draws next ---
            {
                const ImVec2 A0 = ImGui::GetWindowPos();
                const ImVec2 A1(A0.x + ImGui::GetWindowSize().x, A0.y + ImGui::GetWindowSize().y);
                ImDrawList* fdl = ImGui::GetWindowDrawList();
                fdl->PushClipRect(A0, A1, false);

                // Team body colour (PtFrameSetColor 0x565980), alpha 0xBE, under the frame art.
                static const ImU32 kBody[8] = {
                    0, IM_COL32(0, 0, 255, 0xBE), IM_COL32(255, 0, 0, 0xBE), IM_COL32(255, 255, 0, 0xBE),
                    IM_COL32(0, 255, 255, 0xBE), IM_COL32(255, 0, 255, 0xBE), IM_COL32(0, 255, 0, 0xBE),
                    IM_COL32(0x60, 0x60, 0x60, 0xBE) };
                const ImU32 body = kBody[(panelTeam >= 1 && panelTeam <= 6) ? panelTeam : 7];
                fdl->AddRectFilled(ImVec2(A0.x + 10.f, A0.y + 32.f), ImVec2(A1.x - 10.f, A1.y - 14.f), body);

                DrawGameNineSlice(fdl, LoadGameUITexture(dev, "Window\\ui_window_frame_team.png"),
                                  ImVec2(A0.x, A0.y + 32.f), A1, 128.f, 128.f);
                DrawGameNineSlice(fdl, LoadGameUITexture(dev, "Window\\ui_window_titlebar.png"),
                                  A0, ImVec2(A1.x, A0.y + 32.f), 128.f, 32.f);

                // Title text: light grey, x 16 in from the window, in the 20 px band under the horns.
                std::string titleText(title);
                if (size_t cut = titleText.find("##"); cut != std::string::npos) titleText.resize(cut);
                const float bandY = A0.y + 12.f;
                fdl->PushClipRect(ImVec2(A0.x + 19.f, bandY), ImVec2(A1.x - 49.f, bandY + 20.f), true);
                fdl->AddText(ImVec2(A0.x + 19.f, bandY + (20.f - ImGui::GetFontSize()) * 0.5f),
                             IM_COL32(0xDC, 0xDC, 0xDC, 0xFF), titleText.c_str());
                fdl->PopClipRect();

                // Close button: the game's 16x16 X (cell 0 normal, 1 hover, 2 pressed).
                const ImVec2 x0(A1.x - 3.f - 24.f, bandY + 2.f), x1(x0.x + 16.f, x0.y + 16.f);
                ImGuiIO& io = ImGui::GetIO();
                ImGuiContext* ctx = ImGui::GetCurrentContext();
                const bool winHovered = ctx && ctx->HoveredWindow == ImGui::GetCurrentWindow();
                const bool xHover = winHovered && io.MousePos.x >= x0.x && io.MousePos.x < x1.x &&
                                    io.MousePos.y >= x0.y && io.MousePos.y < x1.y;
                const int cell = xHover ? (io.MouseDown[0] ? 2 : 1) : 0;
                if (ImTextureID btn = LoadGameUITexture(dev, "Window\\ui_window_buttons.png"))
                    fdl->AddImage(btn, x0, x1, ImVec2(cell * 16.f / 128.f, 0.f), ImVec2((cell + 1) * 16.f / 128.f, 1.f));
                if (xHover)
                {
                    g_CurrentCursor = CursorMode::Clickable;
                    if (ctx->MovingWindow == ImGui::GetCurrentWindow())
                        ctx->MovingWindow = nullptr;
                    if (io.MouseReleased[0])
                        *show = false;
                }
                fdl->PopClipRect();
            }
            ImGui::SetCursorPosY(kFrameTop);

            // Clamp window within viewport
            ImVec2 wPos = ImGui::GetWindowPos();
            ImVec2 wSize = ImGui::GetWindowSize();
            bool clamped = false;
            if (wPos.x < vp->Pos.x) { wPos.x = vp->Pos.x; clamped = true; }
            if (wPos.y < vp->Pos.y) { wPos.y = vp->Pos.y; clamped = true; }
            if (wPos.x + wSize.x > vp->Pos.x + vpW) { wPos.x = vp->Pos.x + vpW - wSize.x; clamped = true; }
            if (wPos.y + wSize.y > vp->Pos.y + vpH) { wPos.y = vp->Pos.y + vpH - wSize.y; clamped = true; }
            if (clamped) ImGui::SetWindowPos(wPos);

            // Toggling the energy strips grows or shrinks the panel by exactly their height.
            static std::unordered_map<std::string, bool> s_energyShown;
            if (auto [it, fresh] = s_energyShown.try_emplace(layoutKey, m_showPartyEnergy);
                !fresh && it->second != m_showPartyEnergy)
            {
                it->second = m_showPartyEnergy;
                const float rows = nPlayers * (kEnergyH + kEnergyGap);
                wSize.y = std::max(collapsedH, wSize.y + (m_showPartyEnergy ? rows : -rows));
                ImGui::SetWindowSize(wSize);
            }

            // A size saved before the rows grew (the energy strip) would cut the last player off.
            if (wSize.y < collapsedH)
            {
                wSize.y = collapsedH;
                ImGui::SetWindowSize(wSize);
            }

            float availW = ImGui::GetContentRegionAvail().x;
            ImDrawList* dl = ImGui::GetWindowDrawList();

            // --- Sword / Heart toggle icons in title bar ---
            {
                ImTextureID swordTex = LoadFlagIcon(dev, "damagedone.png");
                ImTextureID heartTex = LoadFlagIcon(dev, "healingreceived.png");
                // In the game's title band (y 12..32), left of its close button (x W-27).
                const float iconSz = 16.f;
                const float iconPad = 3.f;
                float iconY = wPos.y + 12.f + 2.f;

                float closeBtnW = 27.f;
                float energyX = wPos.x + wSize.x - closeBtnW - iconPad - iconSz;
                float heartX = energyX - iconPad - iconSz;
                float swordX = heartX - iconPad - iconSz;
                float effectsX = swordX - iconPad - iconSz;

                dl->PushClipRect(wPos, ImVec2(wPos.x + wSize.x, wPos.y + wSize.y), false);

                ImGuiIO& io = ImGui::GetIO();
                ImGuiContext* ctx = ImGui::GetCurrentContext();
                bool windowHovered = (ctx && ctx->HoveredWindow == ImGui::GetCurrentWindow());

                // `paint(tl, br, tint)` draws the icon multiplied by `tint`. The discovery tour knows
                // each button as "replay.<panel key>.<tourName>".
                auto DrawToggle = [&](auto&& paint, float ix, bool& toggleRef, const char* tooltip,
                                      const char* tourName)
                {
                    ImVec2 tl(ix, iconY);
                    ImVec2 br(ix + iconSz, iconY + iconSz);
                    if (tour::Wanted())
                        tour::AnchorRect((std::string("replay.") + layoutKey + "." + tourName).c_str(), tl, br);

                    bool hovered = windowHovered
                        && io.MousePos.x >= tl.x && io.MousePos.x < br.x
                        && io.MousePos.y >= tl.y && io.MousePos.y < br.y;

                    if (toggleRef)
                    {
                        paint(tl, br, IM_COL32(0xFF, 0xD7, 0x00, 0xFF));
                        float uy = br.y + 1.f;
                        dl->AddLine(ImVec2(tl.x, uy), ImVec2(br.x, uy),
                                    IM_COL32(0xCB, 0xAA, 0x09, 0xFF), 2.f);
                    }
                    else
                    {
                        paint(tl, br, IM_COL32_WHITE);
                    }

                    if (hovered)
                    {
                        float expand = iconSz * 0.10f;
                        ImVec2 htl(tl.x - expand, tl.y - expand);
                        ImVec2 hbr(br.x + expand, br.y + expand);
                        paint(htl, hbr, IM_COL32(0xFF, 0xE0, 0x80, 0xB0));

                        g_CurrentCursor = CursorMode::Clickable;
                        ImGui::SetTooltip("%s", tooltip);

                        if (io.MouseClicked[0])
                        {
                            toggleRef = !toggleRef;
                            if (ctx->MovingWindow == ImGui::GetCurrentWindow())
                                ctx->MovingWindow = nullptr;
                        }
                    }
                };
                auto DrawToggleIcon = [&](ImTextureID tex, float ix, bool& toggleRef, const char* tooltip,
                                          const char* tourName)
                {
                    if (!tex) return;
                    DrawToggle([&](ImVec2 a, ImVec2 b, ImU32 tint) {
                        dl->AddImage(tex, a, b, ImVec2(0, 0), ImVec2(1, 1), tint);
                    }, ix, toggleRef, tooltip, tourName);
                };
                // The effects toggle: gold sparkles, a big four-point star and two small ones, each
                // star two thin diamonds crossed.
                auto PaintSparkles = [&](ImVec2 a, ImVec2 b, ImU32 tint) {
                    auto mul = [&](int r, int g, int bl) {
                        return IM_COL32(r * ((tint >> IM_COL32_R_SHIFT) & 0xFF) / 255,
                                        g * ((tint >> IM_COL32_G_SHIFT) & 0xFF) / 255,
                                        bl * ((tint >> IM_COL32_B_SHIFT) & 0xFF) / 255,
                                        (tint >> IM_COL32_A_SHIFT) & 0xFF);
                    };
                    const float sz = b.x - a.x;
                    auto star = [&](float fx, float fy, float fr, ImU32 col) {
                        const ImVec2 c(a.x + fx * sz, a.y + fy * sz);
                        const float r = fr * sz, w = r * 0.25f;
                        const ImVec2 v[4] = { {c.x, c.y - r}, {c.x + w, c.y}, {c.x, c.y + r}, {c.x - w, c.y} };
                        const ImVec2 h[4] = { {c.x - r, c.y}, {c.x, c.y - w}, {c.x + r, c.y}, {c.x, c.y + w} };
                        dl->AddConvexPolyFilled(v, 4, col);
                        dl->AddConvexPolyFilled(h, 4, col);
                    };
                    star(0.40f, 0.55f, 0.42f, mul(0xFF, 0xCD, 0x3C));
                    star(0.80f, 0.22f, 0.20f, mul(0xFF, 0xEB, 0x96));
                    star(0.80f, 0.82f, 0.13f, mul(0xFF, 0xEB, 0x96));
                };

                DrawToggleIcon(swordTex, swordX, m_showDamageMeter, "Toggle Damage Meter", "damage");
                DrawToggleIcon(heartTex, heartX, m_showHealMeter, "Toggle Heal Meter", "heal");
                DrawToggleIcon(LoadSkillDescIcon(dev, "energy.png"), energyX,
                               m_showPartyEnergy, "Toggle Energy Bars", "energy");
                DrawToggle(PaintSparkles, effectsX, m_showPartyEffects, "Toggle Effects and Morale", "effects");

                dl->PopClipRect();
            }

            float maxBarW = std::clamp(vpW * 0.10f, 60.f, 200.f);
            // The meters grow outward from the panel on its own side; where that would leave the
            // screen (the panel dragged to an edge), they go on the panel's other side, as in Iris.
            bool meterRight = leftSide;
            {
                const float need = maxBarW + 8.f;
                if (meterRight && wPos.x + wSize.x + need > vp->Pos.x + vpW) meterRight = false;
                else if (!meterRight && wPos.x - need < vp->Pos.x) meterRight = true;
            }
            // Morale + effects beside the player rows, as Iris draws them: right of the panel, or left
            // when the widest strip would leave the screen, one side per panel with hysteresis; past
            // the meters when they grow on the same side.
            EffectStrip strip{};
            if (m_showPartyEffects)
            {
                static std::unordered_map<std::string, bool> s_effectsOnLeft;
                const bool meters = m_showDamageMeter || m_showHealMeter;
                const float barL = ImGui::GetCursorScreenPos().x, barR = barL + availW;
                const float rightX = std::max(wPos.x + wSize.x, meters && meterRight ? barR + 2.f + maxBarW : 0.f) + 4.f;
                const float leftX  = std::min(wPos.x, meters && !meterRight ? barL - 2.f - maxBarW : wPos.x) - 4.f;
                const float widest = PartyEffectStripWidest(kBarHeight);
                const float screenR = vp->Pos.x + vpW;
                bool& onLeft = s_effectsOnLeft[layoutKey];
                if (!onLeft && rightX + widest > screenR) onLeft = true;
                else if (onLeft && rightX + widest + 24.f <= screenR) onLeft = false;
                strip = { onLeft ? leftX : rightX, onLeft, dl->GetClipRectMin().y, dl->GetClipRectMax().y };
            }
            DrawBars(dl, availW, playerIds, kBarHeight, false, meterRight, maxBarW,
                     teamTotalDmg, teamTotalHeal, true, m_showPartyEffects ? &strip : nullptr);

            if (m_showDamageMeter || m_showHealMeter)
            {
                int pDmg = 0, pHeal = 0;
                for (int id : playerIds)
                {
                    auto d = m_meterDmg.find(id);
                    if (d != m_meterDmg.end()) pDmg += d->second.value;
                    auto h = m_meterHeal.find(id);
                    if (h != m_meterHeal.end()) pHeal += h->second.value;
                }
                ImDrawList* fgDl = ImGui::GetForegroundDrawList();
                float sumAnchorX = meterRight ? (wPos.x + wSize.x) : wPos.x;
                DrawMeterSumText(fgDl, sumAnchorX, wPos.y + 12.f, 20.f,
                                 pDmg, pHeal,
                                 m_showDamageMeter, m_showHealMeter, meterRight);
            }

            // Allies collapsible section
            if (hasNpcs)
            {
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0, 2));
                ImGui::Spacing();
                ImGui::PopStyleVar();

                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.75f, 0.72f, 0.60f, 1.0f));
                ImGui::SetNextItemOpen(*prevAlliesOpen, ImGuiCond_Once);
                ImVec2 alliesHeaderPos = ImGui::GetCursorScreenPos();
                bool alliesOpen = ImGui::TreeNodeEx("Allies",
                    ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_NoAutoOpenOnLog);
                ImGui::PopStyleColor();

                if (m_showDamageMeter || m_showHealMeter)
                {
                    int aDmg = 0, aHeal = 0;
                    for (int id : npcIds)
                    {
                        auto it2 = m_replayCtx.agents.find(id);
                        if (it2 == m_replayCtx.agents.end()) continue;
                        if (IsSpiritHidden(it2->second)) continue;
                        auto d = m_meterDmg.find(id);
                        if (d != m_meterDmg.end()) aDmg += d->second.value;
                        auto h = m_meterHeal.find(id);
                        if (h != m_meterHeal.end()) aHeal += h->second.value;
                    }
                    float allyAnchorX = meterRight ? (wPos.x + wSize.x) : wPos.x;
                    DrawMeterSumText(ImGui::GetForegroundDrawList(),
                                     allyAnchorX, alliesHeaderPos.y, ImGui::GetFrameHeight(),
                                     aDmg, aHeal,
                                     m_showDamageMeter, m_showHealMeter, meterRight);
                }

                // Auto-resize on open/close transition
                if (alliesOpen != *prevAlliesOpen)
                {
                    *prevAlliesOpen = alliesOpen;
                    if (alliesOpen)
                    {
                        int visNpcs = CountVisibleNpcs(foldNpcIds);
                        float npcsH = visNpcs * kNpcBarHeight + std::max(0, visNpcs - 1) * kBarSpacing;
                        float expandedH = collapsedH + npcsH + kBarSpacing;
                        ImGui::SetWindowSize(ImVec2(wSize.x, expandedH));
                    }
                    else
                    {
                        ImGui::SetWindowSize(ImVec2(wSize.x, collapsedH));
                    }
                }

                if (!pinnedNpcIds.empty())
                    DrawBars(dl, availW, pinnedNpcIds, kNpcBarHeight, true, meterRight, maxBarW,
                             teamTotalDmg, teamTotalHeal);
                if (alliesOpen && !foldNpcIds.empty())
                {
                    DrawBars(dl, availW, foldNpcIds, kNpcBarHeight, true, meterRight, maxBarW,
                             teamTotalDmg, teamTotalHeal);
                }
            }
        }
        else
        {
            ImGui::PopStyleColor();
            m_panelLayout.TrackWindow(layoutKey);
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(3);
    };

    DrawTeamPanel(m_team1GuildHeader.c_str(), &m_showTeam1Party, m_team1PartyIds,
                  m_team1NpcIds,
                  ImVec4(44.f/255.f, 8.f/255.f, 5.f/255.f, 0.10f), true,
                  &s_alliesOpenTeam1, "team1_party",
                  m_meterTotalDmgTeam1, m_meterTotalHealTeam1);

    DrawTeamPanel(m_team2GuildHeader.c_str(), &m_showTeam2Party, m_team2PartyIds,
                  m_team2NpcIds,
                  ImVec4(11.f/255.f, 8.f/255.f, 38.f/255.f, 0.10f), false,
                  &s_alliesOpenTeam2, "team2_party",
                  m_meterTotalDmgTeam2, m_meterTotalHealTeam2);

    if (!m_partyWindowsPositioned)
        m_partyWindowsPositioned = true;
}
