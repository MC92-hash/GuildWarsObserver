#include "pch.h"
#include "TeamColors.h"
#include "ReplayWindow.h"
#include "AssetBlacklist.h"
#include "MatchRatings.h"
#include "MatchNotes.h"
#include "MatchBookmarks.h"
#include "AgentSnapshotParser.h"
#include "StoCParser.h"
#include "SkillDatabase.h"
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
// DrawLordDamagePanel — guild lord damage stats floating panel
// ---------------------------------------------------------------------------
void ReplayWindow::DrawLordDamagePanel()
{
    if (!m_showLordDamagePanel) m_lordDmgHighlightAgent = -1;
    if (!m_showLordDamagePanel || !m_lordDamageBuilt) return;

    ID3D11Device* dev = m_deviceResources->GetD3DDevice();
    ImFont* font = ImGui::GetFont();
    float maxT = std::max(1.f, m_replayCtx.maxReplayTime);

    if (std::isnan(m_debugTimeline) || std::isinf(m_debugTimeline))
        m_debugTimeline = 0.f;
    float curTime = std::clamp(m_debugTimeline, 0.f, maxT);

    // Party-style gradient definitions (matching DrawPartyHealthBar)
    struct LordGrad5 { ImU32 c[5]; };
    static constexpr LordGrad5 gAliveBlue = {{ IM_COL32(0x4A,0x6B,0xA3,0xFF), IM_COL32(0x3D,0x5F,0x98,0xFF), IM_COL32(0x30,0x5A,0x90,0xFF), IM_COL32(0x29,0x4E,0x7A,0xFF), IM_COL32(0x22,0x42,0x65,0xFF) }};
    static constexpr LordGrad5 gDeadBlue  = {{ IM_COL32(0x3A,0x4A,0x66,0xFF), IM_COL32(0x33,0x42,0x59,0xFF), IM_COL32(0x2C,0x3A,0x4D,0xFF), IM_COL32(0x25,0x32,0x40,0xFF), IM_COL32(0x1E,0x29,0x33,0xFF) }};
    static constexpr LordGrad5 gAliveRed  = {{ IM_COL32(0xCE,0x0C,0x0C,0xFF), IM_COL32(0xD6,0x34,0x34,0xFF), IM_COL32(0xD9,0x43,0x43,0xFF), IM_COL32(0xB2,0x00,0x00,0xFF), IM_COL32(0x7E,0x00,0x00,0xFF) }};
    static constexpr LordGrad5 gDeadRed   = {{ IM_COL32(0x47,0x1C,0x17,0xFF), IM_COL32(0x53,0x24,0x1B,0xFF), IM_COL32(0x52,0x24,0x1C,0xFF), IM_COL32(0x3C,0x19,0x14,0xFF), IM_COL32(0x2F,0x13,0x0F,0xFF) }};
    static constexpr LordGrad5 gDegenHex  = {{ IM_COL32(0xC9,0x47,0x9E,0xFF), IM_COL32(0xCE,0x5A,0xA8,0xFF), IM_COL32(0xD3,0x6C,0xB1,0xFF), IM_COL32(0xB5,0x33,0x8A,0xFF), IM_COL32(0x86,0x26,0x66,0xFF) }};
    static constexpr LordGrad5 gPoison    = {{ IM_COL32(0x7F,0x7F,0x3F,0xFF), IM_COL32(0x8B,0x8B,0x50,0xFF), IM_COL32(0x94,0x94,0x5F,0xFF), IM_COL32(0x66,0x66,0x2B,0xFF), IM_COL32(0x4E,0x4E,0x1D,0xFF) }};
    static constexpr LordGrad5 gBleeding  = {{ IM_COL32(0xDF,0x71,0x70,0xFF), IM_COL32(0xE1,0x7B,0x7B,0xFF), IM_COL32(0xE2,0x7E,0x7E,0xFF), IM_COL32(0xBC,0x59,0x59,0xFF), IM_COL32(0xA9,0x4F,0x50,0xFF) }};
    static constexpr LordGrad5 gDeepWound = {{ IM_COL32(0x92,0x92,0x92,0xFF), IM_COL32(0x9F,0x9F,0x9F,0xFF), IM_COL32(0xAB,0xAB,0xAB,0xFF), IM_COL32(0x84,0x84,0x84,0xFF), IM_COL32(0x73,0x73,0x73,0xFF) }};

    auto DrawLordGradRect = [](ImDrawList* dl, ImVec2 tl, ImVec2 br, const LordGrad5& g) {
        float w = br.x - tl.x;
        float h = br.y - tl.y;
        if (w < 1.f || h < 1.f) return;
        float bandH = h / 5.f;
        for (int i = 0; i < 5; ++i) {
            float y0 = tl.y + i * bandH;
            float y1 = (i == 4) ? br.y : y0 + bandH;
            ImU32 cTop = g.c[i];
            ImU32 cBot = (i < 4) ? g.c[i + 1] : g.c[i];
            dl->AddRectFilledMultiColor(ImVec2(tl.x, y0), ImVec2(br.x, y1), cTop, cTop, cBot, cBot);
        }
    };

    // Load status icons every frame through the cached loaders
    // (the loaders themselves cache by device+filename, so this is cheap)
    // Do NOT store raw pointers in statics — they can dangle if the
    // internal cache is invalidated on device change.
    ImTextureID sIconWeaponSpell = LoadEffectIcon(dev, "WeaponSpell.png");
    ImTextureID sIconEnchanted   = LoadPartyIcon(dev, "Enchanted.png");
    ImTextureID sIconCondition   = LoadPartyIcon(dev, "Condition.png");
    ImTextureID sIconHexed       = LoadPartyIcon(dev, "Hexed.png");

    ImGui::PushStyleColor(ImGuiCol_WindowBg,      ImVec4(0.055f, 0.063f, 0.078f, 0.94f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg,       ImVec4(0.07f, 0.08f, 0.10f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, ImVec4(0.10f, 0.09f, 0.06f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_Border,        ImVec4(0.16f, 0.12f, 0.06f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Separator,     ImVec4(0.40f, 0.33f, 0.15f, 0.40f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10, 8));

    ImGui::SetNextWindowSizeConstraints(ImVec2(600, 100), ImVec2(900, FLT_MAX));
    m_panelLayout.ApplyPosition("lord_damage");

    if (!ImGui::Begin("Lord damage##lord_dmg", &m_showLordDamagePanel,
            ImGuiWindowFlags_AlwaysAutoResize))
    {
        m_panelLayout.TrackWindow("lord_damage");
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(5);
        return;
    }

    m_panelLayout.TrackWindow("lord_damage");

    // Viewport clamping
    {
        ImVec2 vpSz = ImGui::GetMainViewport()->Size;
        ImVec2 wPos = ImGui::GetWindowPos();
        ImVec2 wSz  = ImGui::GetWindowSize();
        wPos.x = std::clamp(wPos.x, 0.f, std::max(0.f, vpSz.x - wSz.x));
        wPos.y = std::clamp(wPos.y, 0.f, std::max(0.f, vpSz.y - wSz.y));
        ImGui::SetWindowPos(wPos);
    }

    const ImU32 cLabel   = IM_COL32(0x70, 0x7d, 0x88, 255);
    const ImU32 cWhite   = IM_COL32(0xe2, 0xe3, 0xe4, 255);
    const ImU32 cGreen   = IM_COL32(80, 200, 80, 255);
    const ImU32 cAmber   = IM_COL32(220, 180, 40, 255);
    const ImU32 cDanger  = IM_COL32(220, 60, 50, 255);

    auto hpColor = [&](float pct) -> ImU32 {
        if (pct > 0.6f) return cGreen;
        if (pct > 0.3f) return cAmber;
        return cDanger;
    };

    auto formatDmg = [](int v) -> std::string {
        if (v < 1000) return std::to_string(v);
        std::string s = std::to_string(v);
        int insertPos = (int)s.length() - 3;
        while (insertPos > 0) { s.insert(insertPos, ","); insertPos -= 3; }
        return s;
    };

    float colW = std::max(50.f, (ImGui::GetContentRegionAvail().x - 10.f) * 0.5f);

    // A guild's tag ("HC"): the last [..] of its header, else the recording's folder tag, else its colour.
    auto guildTag = [&](int team) -> std::string {
        const std::string& header = team == 2 ? m_team2GuildHeader : m_team1GuildHeader;
        const size_t open = header.rfind('['), close = header.rfind(']');
        if (open != std::string::npos && close != std::string::npos && close > open + 1)
            return header.substr(open + 1, close - open - 1);
        const std::string& folder = team == 2 ? m_folderTag2 : m_folderTag1;
        if (!folder.empty()) return folder;
        return Team::IndexIsRed(team - 1) ? "Red" : "Blue";
    };

    // ---- PART 1: Lord header (icon, name, HP bar, stats) per column ----
    auto DrawLordHeader = [&](int idx, float startX) {
        auto& ld = m_lordDmg[idx];
        bool isRed = Team::IndexIsRed(idx);
        const char* teamLabel = isRed ? "Red" : "Blue";
        const char* iconFile = isRed ? "redguildlord.png" : "blueguildlord.png";
        const std::string& guildHeader = isRed ? m_team2GuildHeader : m_team1GuildHeader;

        ImGui::SetCursorPosX(startX);
        float cursorY = ImGui::GetCursorPosY();

        ImTextureID lordTex = LoadFlagIcon(dev, iconFile);
        if (lordTex)
        {
            ImVec2 p = ImGui::GetCursorScreenPos();
            ImGui::GetWindowDrawList()->AddImage(lordTex,
                ImVec2(p.x, p.y), ImVec2(p.x + 32, p.y + 32));
        }

        const ImU32 cGuildHeader = IM_COL32(245, 227, 181, 255);
        float textX = startX + 36.f;
        ImGui::SetCursorPos(ImVec2(textX, cursorY + 1.f));
        ImGui::GetWindowDrawList()->AddText(font, font->FontSize,
            ImGui::GetCursorScreenPos(), cGuildHeader,
            guildHeader.empty() ? teamLabel : guildHeader.c_str());
        ImGui::SetCursorPos(ImVec2(textX, cursorY + 17.f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1, 1, 1, 1));
        ImGui::TextUnformatted(std::format("{} Guild Lord", teamLabel).c_str());
        // His team's morale boosts raise his maximum (about +1% each, up to ten).
        const int lordBoosts = std::min(10, TeamMoraleBoostsAt(idx + 1, curTime));
        if (lordBoosts > 0)
        {
            ImGui::SameLine(0.f, 8.f);
            ImGui::BeginGroup();
            if (ImTextureID moraleTex = LoadGameUITexture(dev, "Effectbar\\ui_effect_morale_boost.png"))
            {
                ImGui::Image(moraleTex, ImVec2(font->FontSize, font->FontSize));
                ImGui::SameLine(0.f, 3.f);
            }
            ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(cGreen), "+%d%%", lordBoosts);
            ImGui::EndGroup();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Morale boost: his team has earned %d boost%s.\nMaximum Health %d instead of 1680.",
                                  lordBoosts, lordBoosts == 1 ? "" : "s",
                                  LordAggressiveness::kLordHealthByBoosts[lordBoosts]);
        }
        ImGui::PopStyleColor();

        ImGui::SetCursorPosX(startX);
        ImGui::SetCursorPosY(cursorY + 36.f);

        if (ld.lordAgentId < 0)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.33f, 0.34f, 0.35f, 1.f));
            ImGui::TextUnformatted("No lord found");
            ImGui::PopStyleColor();
            return;
        }

        const AgentSnapshot* snap = nullptr;
        float hpPct = 1.f;
        bool isDead = false;
        uint8_t teamId = isRed ? Team::Red : Team::Blue;
        auto lordIt = m_replayCtx.agents.find(ld.lordAgentId);
        if (lordIt != m_replayCtx.agents.end())
        {
            snap = FindSnapshotAtTime(lordIt->second, curTime);
            if (snap) { hpPct = std::clamp(snap->health_pct, 0.f, 1.f); isDead = snap->is_dead; }
        }

        // Party-window-style HP bar
        {
            constexpr float barH = 20.f;
            float barW = std::max(4.f, colW);
            ImVec2 barTL = ImGui::GetCursorScreenPos();
            ImVec2 barBR(barTL.x + barW, barTL.y + barH);
            ImDrawList* dl = ImGui::GetWindowDrawList();

            dl->AddRect(barTL, barBR, IM_COL32(0x4E, 0x4D, 0x48, 0xFF), 0.f, 0, 1.0f);
            ImVec2 innerTL(barTL.x + 1, barTL.y + 1);
            ImVec2 innerBR(barBR.x - 1, barBR.y - 1);
            float innerW = innerBR.x - innerTL.x;
            float innerH = innerBR.y - innerTL.y;

            const LordGrad5* fillGrad = nullptr;
            if (isDead)
                fillGrad = Team::IsRed(teamId) ? &gDeadRed : &gDeadBlue;
            else if (snap && snap->has_degen_hex)
                fillGrad = &gDegenHex;
            else if (snap && snap->has_poison)
                fillGrad = &gPoison;
            else if (snap && snap->has_bleeding)
                fillGrad = &gBleeding;
            else
                fillGrad = Team::IsRed(teamId) ? &gAliveRed : &gAliveBlue;

            if (isDead)
            {
                DrawLordGradRect(dl, innerTL, innerBR, *fillGrad);
            }
            else
            {
                const LordGrad5* deadGrad = Team::IsRed(teamId) ? &gDeadRed : &gDeadBlue;
                DrawLordGradRect(dl, innerTL, innerBR, *deadGrad);
                bool hasDeepWound = snap && snap->has_deep_wound && !isDead;
                float fillPct = hasDeepWound ? std::min(hpPct, 0.80f) : hpPct;
                if (fillPct > 0.f)
                    DrawLordGradRect(dl, innerTL, ImVec2(innerTL.x + innerW * fillPct, innerBR.y), *fillGrad);
                if (hasDeepWound)
                    DrawLordGradRect(dl, ImVec2(innerTL.x + innerW * 0.80f, innerTL.y), innerBR, gDeepWound);
            }

            // Current / maximum, the maximum moved by his team's morale boosts and Deep Wound.
            int lordMax = LordAggressiveness::kLordHealthByBoosts[std::min(10, TeamMoraleBoostsAt(idx + 1, curTime))];
            if (snap && snap->has_deep_wound) lordMax = (int)AgentReplayData::ApplyDeepWound((uint32_t)lordMax);
            char hpText[48];
            const int lordHp = snap ? (int)AgentReplayData::DisplayHp(*snap, (uint32_t)lordMax) : lordMax;
            snprintf(hpText, sizeof(hpText), "%s / %s", formatDmg(lordHp).c_str(), formatDmg(lordMax).c_str());
            ImVec2 hpSz = ImGui::CalcTextSize(hpText);
            ImVec2 hpPos(innerTL.x + 4.f, innerTL.y + (innerH - hpSz.y) * 0.5f);
            dl->AddText(ImVec2(hpPos.x + 1, hpPos.y + 1), IM_COL32(0, 0, 0, 0xCC), hpText);
            dl->AddText(hpPos, isDead ? IM_COL32(0x80, 0x80, 0x80, 0xFF) : cWhite, hpText);

            if (snap && !isDead)
            {
                const float icoSz = std::min(innerH - 2.f, 16.f);
                float iconX = innerBR.x - 2.f;
                float iconY = innerTL.y + (innerH - icoSz) * 0.5f;
                if (snap->has_weapon_spell && sIconWeaponSpell)
                    { iconX -= icoSz; dl->AddImage(sIconWeaponSpell, ImVec2(iconX, iconY), ImVec2(iconX + icoSz, iconY + icoSz)); iconX -= 1.f; }
                if (snap->has_enchantment && sIconEnchanted)
                    { iconX -= icoSz; dl->AddImage(sIconEnchanted, ImVec2(iconX, iconY), ImVec2(iconX + icoSz, iconY + icoSz)); iconX -= 1.f; }
                if ((snap->has_condition || snap->has_deep_wound || snap->has_bleeding || snap->has_poison) && sIconCondition)
                    { iconX -= icoSz; dl->AddImage(sIconCondition, ImVec2(iconX, iconY), ImVec2(iconX + icoSz, iconY + icoSz)); iconX -= 1.f; }
                if (snap->has_hex && sIconHexed)
                    { iconX -= icoSz; dl->AddImage(sIconHexed, ImVec2(iconX, iconY), ImVec2(iconX + icoSz, iconY + icoSz)); }
            }
            ImGui::Dummy(ImVec2(barW, barH));
        }
        ImGui::SetCursorPosX(startX);

        // Compute live stats up to current timestamp
        // Damage taken = the score's damage cells (full and under Entourage) in Health, rounded once,
        // so it reads the same as the score table's numbers.
        int liveTotalDmg = 0;
        float liveLowHp = 1.f;
        if (m_lordAggr.valid)
        {
            const auto taken = LordAggressiveness::Sum(m_lordAggr, 2 - idx, curTime);
            liveTotalDmg = (int)std::lround(taken.by[(size_t)LordAggressiveness::Cause::Damage].health +
                                            taken.by[(size_t)LordAggressiveness::Cause::EntourageDamage].health);
        }
        else
            for (const auto& h : ld.hits)
            {
                if (h.time > curTime) break;
                liveTotalDmg += h.rawDmg;
            }
        if (lordIt != m_replayCtx.agents.end())
        {
            for (const auto& s : lordIt->second.snapshots)
            {
                if (s.time > curTime) break;
                if (s.health_pct < liveLowHp && s.health_pct >= 0.f)
                    liveLowHp = s.health_pct;
            }
        }

        if (liveTotalDmg > 0)
        {
            // One line: the damage he has taken (party window's icon) and his lowest health so far.
            ImDrawList* hdl = ImGui::GetWindowDrawList();
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float isz = font->FontSize;
            float x = p.x;
            if (ImTextureID taken = LoadFlagIcon(dev, "damagereceived.png"))
            {
                hdl->AddImage(taken, ImVec2(x, p.y), ImVec2(x + isz, p.y + isz));
                x += isz + 4.f;
            }
            const std::string takenText = formatDmg(liveTotalDmg);
            hdl->AddText(font, font->FontSize, ImVec2(x, p.y), cWhite, takenText.c_str());
            x += font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, takenText.c_str()).x + 14.f;
            hdl->AddText(font, font->FontSize, ImVec2(x, p.y), hpColor(liveLowHp),
                         std::format("low {:.0f}%", liveLowHp * 100.f).c_str());
            ImGui::Dummy(ImVec2(colW, font->FontSize + 1.f));
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Damage this lord has taken so far (life steal not counted), and the lowest his health went.");
        }
        else
        {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.33f, 0.34f, 0.35f, 1.f));
            ImGui::TextUnformatted("Never attacked");
            ImGui::PopStyleColor();
        }
    };

    // ---- PART 2: Attacker breakdown per column ----
    auto DrawLordAttackers = [&](int idx, float startX) {
        auto& ld = m_lordDmg[idx];
        if (ld.lordAgentId < 0) return;

        int liveTotalDmg = 0;
        std::unordered_map<int, int> liveAttackerDmg;
        for (const auto& h : ld.hits)
        {
            if (h.time > curTime) break;
            liveTotalDmg += h.rawDmg;
            liveAttackerDmg[h.casterId] += h.rawDmg;
        }
        if (liveTotalDmg <= 0) return;

        ImGui::SetCursorPosX(startX);
        {
            float fs10 = 10.f;
            // Whose lord this column is about: the attackers are the other guild.
            std::string head = "DAMAGE ON " + guildTag(idx + 1) + "âS LORD";
            std::transform(head.begin(), head.end(), head.begin(), [](unsigned char ch) { return ch < 0x80 ? (char)std::toupper(ch) : (char)ch; });
            ImGui::GetWindowDrawList()->AddText(font, fs10,
                ImGui::GetCursorScreenPos(), cLabel, head.c_str());
            ImGui::Dummy(ImVec2(colW, fs10 + 3.f));
        }

        std::vector<LordAttackerRow> liveRows;
        liveRows.reserve(liveAttackerDmg.size());
        for (auto& [aid, dmg] : liveAttackerDmg)
        {
            LordAttackerRow row;
            row.agentId = aid;
            row.totalDmg = dmg;
            row.pct = (liveTotalDmg > 0) ? (float)dmg / (float)liveTotalDmg : 0.f;
            auto ait = m_replayCtx.agents.find(aid);
            if (ait != m_replayCtx.agents.end())
            {
                row.name = ait->second.partyBarLabel.empty()
                    ? ait->second.playerName : ait->second.partyBarLabel;
                row.professionId = ait->second.primaryProf;
                row.teamId = ait->second.teamId;
            }
            liveRows.push_back(std::move(row));
        }
        std::sort(liveRows.begin(), liveRows.end(),
            [](const LordAttackerRow& a, const LordAttackerRow& b) { return a.totalDmg > b.totalDmg; });
        if (liveRows.size() > 8) liveRows.resize(8);

        const float atkFontSz = font->FontSize;
        const float rowH = std::max(20.f, atkFontSz + 6.f);
        const float iconSz = 16.f;

        for (const auto& atk : liveRows)
        {
            ImGui::SetCursorPosX(startX);
            ImVec2 rowP = ImGui::GetCursorScreenPos();
            ImDrawList* dl = ImGui::GetWindowDrawList();

            // The player picked from a party row's context menu (Lord damage...).
            if (atk.agentId == m_lordDmgHighlightAgent)
            {
                dl->AddRectFilled(ImVec2(rowP.x - 2.f, rowP.y), ImVec2(rowP.x + colW, rowP.y + rowH),
                                  IM_COL32(0xFF, 0xD7, 0x64, 0x1C), 3.f);
                dl->AddRect(ImVec2(rowP.x - 2.f, rowP.y), ImVec2(rowP.x + colW, rowP.y + rowH),
                            IM_COL32(0xFF, 0xD7, 0x64, 0xB0), 3.f);
            }

            float iconY = rowP.y + (rowH - iconSz) * 0.5f;
            ImTextureID profTex = LoadProfIcon(dev, atk.professionId);
            if (profTex)
                dl->AddImage(profTex, ImVec2(rowP.x, iconY), ImVec2(rowP.x + iconSz, iconY + iconSz));

            float textY = rowP.y + (rowH - atkFontSz) * 0.5f;
            float nameW = std::max(40.f, colW * 0.45f);
            float nameX = rowP.x + iconSz + 4.f;
            dl->PushClipRect(ImVec2(nameX, rowP.y),
                ImVec2(nameX + nameW, rowP.y + rowH), true);
            dl->AddText(font, atkFontSz, ImVec2(nameX, textY),
                cWhite, atk.name.c_str());
            dl->PopClipRect();

            char pctBuf[16];
            snprintf(pctBuf, sizeof(pctBuf), "%d%%", (int)(atk.pct * 100.f));
            ImVec2 pctSz = font->CalcTextSizeA(atkFontSz, FLT_MAX, 0.f, pctBuf);
            float pctX = nameX + nameW + 4 + 30 - pctSz.x;
            dl->AddText(font, atkFontSz, ImVec2(pctX, textY), cWhite, pctBuf);

            float barX = nameX + nameW + 4 + 32;
            float barW = std::max(0.f, colW - (iconSz + 4 + nameW + 4 + 32));
            ImU32 barBg = IM_COL32(255, 255, 255, 15);
            ImU32 barFg = Team::IsRed(atk.teamId)
                ? IM_COL32(208, 72, 72, 178)
                : IM_COL32(74, 144, 216, 178);
            dl->AddRectFilled(ImVec2(barX, rowP.y + 3),
                ImVec2(barX + barW, rowP.y + rowH - 3), barBg, 2.f);
            dl->AddRectFilled(ImVec2(barX, rowP.y + 3),
                ImVec2(barX + barW * atk.pct, rowP.y + rowH - 3), barFg, 2.f);

            std::string absLabel = formatDmg(atk.totalDmg);
            ImVec2 absSz = font->CalcTextSizeA(atkFontSz, FLT_MAX, 0.f, absLabel.c_str());
            const float barPad = 4.f;
            float absTextY = rowP.y + (rowH - absSz.y) * 0.5f;
            float absTextX;
            if (barW >= absSz.x + barPad * 2.f)
                absTextX = barX + barW - barPad - absSz.x;
            else
                absTextX = barX + barW + barPad;
            dl->AddText(font, atkFontSz, ImVec2(absTextX + 1.f, absTextY + 1.f),
                IM_COL32(0, 0, 0, 0xCC), absLabel.c_str());
            dl->AddText(font, atkFontSz, ImVec2(absTextX, absTextY), cWhite, absLabel.c_str());

            ImGui::Dummy(ImVec2(colW, rowH));
        }

        // A highlighted attacker the top-8 list cut off still gets his line.
        if (m_lordDmgHighlightAgent >= 0)
        {
            const bool listed = std::any_of(liveRows.begin(), liveRows.end(),
                [&](const LordAttackerRow& r) { return r.agentId == m_lordDmgHighlightAgent; });
            auto hit = liveAttackerDmg.find(m_lordDmgHighlightAgent);
            if (!listed && hit != liveAttackerDmg.end())
            {
                ImGui::SetCursorPosX(startX);
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.f, 0.84f, 0.39f, 1.f));
                ImGui::Text("Highlighted player: %s (%d%%, outside the top 8)",
                            formatDmg(hit->second).c_str(), (int)(100.f * hit->second / liveTotalDmg));
                ImGui::PopStyleColor();
            }
        }
    };

    // ---- PART 3: the lord damage score (the 28:00 decision), one row per guild ----
    // The same rules, icons and order as the Library's (DrawLordRulesTooltip): damage on the enemy lord,
    // x0.2 under his Entourage, misses under Blind or a miss hex, then the casts on the guild's OWN lord,
    // the total, and life steal after it, greyed (never counted). Blocks count nothing and have no cell.
    auto agentName = [&](int agentId) -> std::string {
        auto it = m_replayCtx.agents.find(agentId);
        if (it == m_replayCtx.agents.end()) return agentId ? std::format("#{}", agentId) : "unknown";
        const auto& a = it->second;
        if (!a.partyBarLabel.empty()) return a.partyBarLabel;
        if (!a.playerName.empty()) return a.playerName;
        return a.categoryName.empty() ? std::format("#{}", agentId) : a.categoryName;
    };
    auto skillName = [&](int skillId) -> std::string {
        const SkillInfo* si = skillId ? m_skillView.Get(skillId) : nullptr;
        return si ? si->name : std::string();
    };
    // The skill icon list is filled on first use by whichever panel needs it; this one may be first.
    EnsureSkillIconIndex();
    auto skillIcon = [&](int skillId) -> ImTextureID {
        return skillId ? LoadSkillIcon(this, dev, skillId, m_skillIconIndex, m_skillIconCache) : ImTextureID{};
    };
    auto profIconOf = [&](int agentId) -> ImTextureID {
        auto it = m_replayCtx.agents.find(agentId);
        return it != m_replayCtx.agents.end() ? LoadProfIcon(dev, it->second.primaryProf) : ImTextureID{};
    };
    auto tipIcon = [&](ImTextureID tex, float sz) {
        if (tex) ImGui::Image(tex, ImVec2(sz, sz));
        else ImGui::Dummy(ImVec2(sz, sz));
        ImGui::SameLine(0.f, 5.f);
    };
    // Whole points with a thousands separator and, when asked, a sign: +4,312 / -150 / 0.
    auto fmtPoints = [](float v, bool sign) -> std::string {
        const long n = std::lround(v);
        std::string digits = std::to_string(std::labs(n));
        for (int i = (int)digits.size() - 3; i > 0; i -= 3) digits.insert((size_t)i, ",");
        if (n < 0) return "-" + digits;
        return (sign && n > 0 ? "+" : "") + digits;
    };
    const ImVec4 kGain(0.40f, 0.78f, 0.40f, 1.f), kCost(0.89f, 0.46f, 0.42f, 1.f);
    const ImVec4 kDim(0.54f, 0.57f, 0.61f, 1.f), kGold(0.88f, 0.71f, 0.39f, 1.f);

    // The events of one cause for one team so far, grouped by (actor, source, skill), largest first.
    struct AggrGroup { int actor; int source; int skill; bool estimated; int count; float health; float points; };
    auto groupsOf = [&](int team, LordAggressiveness::Cause cause) {
        std::vector<AggrGroup> out;
        for (const auto& ev : m_lordAggr.events)
        {
            if (ev.time > curTime) break;
            if (ev.team != team || ev.cause != cause) continue;
            auto g = std::find_if(out.begin(), out.end(), [&](const AggrGroup& x) {
                return x.actor == ev.actor && x.source == ev.source && x.skill == ev.sourceSkill; });
            if (g == out.end())
            {
                out.push_back({ ev.actor, ev.source, ev.sourceSkill, ev.estimated, 0, 0.f, 0.f });
                g = std::prev(out.end());
            }
            ++g->count; g->health += ev.health; g->points += ev.points;
        }
        std::sort(out.begin(), out.end(), [](const AggrGroup& a, const AggrGroup& b) {
            return std::fabs(a.points) + a.health > std::fabs(b.points) + b.health; });
        return out;
    };

    using LordAggressiveness::Cause;
    // One column per cause, in the Library's order; life steal comes after the total.
    struct ScoreCol { Cause cause; ImTextureID icon; const char* head; const char* title; const char* rule; bool counted; };
    const ScoreCol scoreCols[] = {
        { Cause::Damage, LoadFlagIcon(dev, "damagedone.png"), "Damage", "Damage on the enemy lord",
          "+1 per point of damage: normal, critical and armour-ignoring hits. Damage his Amulet of Protection heals back still counts.", true },
        { Cause::EntourageDamage, LoadGameUITexture(dev, "..\\Skill_Icons\\Monster_skill.jpg"), "x0.2", "Damage under Entourage",
          "Damage that lands within 10.5 seconds of the enemy lord's Entourage counts 20%. He can only cast it while his pit NPCs outnumber the attackers in the pit.", true },
        { Cause::BlindMiss, skillIcon(479), "Misses", "Misses under Blind or a miss hex",
          m_lordAggr.blindKnown
            ? "+30 for each attack on the enemy lord that missed while the attacker was Blinded or hexed with "
              "Blurred Vision, Price of Failure, Reckless Haste or Spirit of Failure."
            : "+30 for each attack on the enemy lord that missed while the attacker was Blinded or hexed with "
              "Blurred Vision, Price of Failure, Reckless Haste or Spirit of Failure. "
              "This recording was made before blind was logged (Oct 8, 2026), so its blind misses can't be told apart.", true },
        { Cause::Enchantment, sIconEnchanted, "Ench.", "Enchantments on own lord",
          "-50 for each enchantment this guild's players cast on their own lord, every cast and every refresh, -300 if it lands "
          "within 10.5 seconds of the lord's Entourage. Removing it gives nothing back.", true },
        { Cause::WeaponSpell, sIconWeaponSpell, "W. spell", "Weapon spells on own lord",
          "-50 for each weapon spell this guild's players cast on their own lord, -300 if it lands within 10.5 seconds of the lord's Entourage.", true },
        { Cause::LifeSteal, skillIcon(657), "", "Life steal",
          "Health stolen from the enemy lord is not counted.", false },
    };

    // A cause's details for one guild: the rule, the totals so far, who did it.
    auto causeTooltip = [&](const ScoreCol& c, int team, const LordAggressiveness::Line& line) {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.f);
        tipIcon(c.icon, 20.f);
        ImGui::TextColored(kGold, "%s - %s", c.title, guildTag(team).c_str());
        ImGui::TextColored(kDim, "%s", c.rule);
        ImGui::Spacing();
        switch (c.cause)
        {
        case Cause::Damage:
            ImGui::Text("%s HP in %d hits: %s points.", fmtPoints(line.health, false).c_str(), line.count, fmtPoints(line.points, true).c_str());
            break;
        case Cause::EntourageDamage:
            ImGui::Text("%s HP in %d hits under Entourage: %s points.", fmtPoints(line.health, false).c_str(), line.count, fmtPoints(line.points, true).c_str());
            break;
        case Cause::LifeSteal:
            ImGui::Text("%s HP stolen in %d hits: not counted.", fmtPoints(line.health, false).c_str(), line.count);
            break;
        case Cause::BlindMiss:
            ImGui::Text("%d attacks: %s points.", line.count, fmtPoints(line.points, true).c_str());
            break;
        default:
        {
            ImGui::Text("%d casts: %s points.", line.count, fmtPoints(line.points, true).c_str());
            int underEnt = 0;
            for (const auto& ev : m_lordAggr.events)
            {
                if (ev.time > curTime) break;
                if (ev.team == team && ev.cause == c.cause && ev.underEntourage) ++underEnt;
            }
            if (underEnt > 0)
                ImGui::TextColored(kCost, "%d of them while the lord's Entourage was up: -300 each.", underEnt);
        }
            break;
        }
        const auto groups = groupsOf(team, c.cause);
        if (!groups.empty())
        {
            ImGui::Separator();
            const size_t shown = std::min<size_t>(groups.size(), 8);
            for (size_t k = 0; k < shown; ++k)
            {
                const AggrGroup& g = groups[k];
                switch (c.cause)
                {
                case Cause::Enchantment:
                case Cause::WeaponSpell:
                    tipIcon(skillIcon(g.skill), 16.f);
                    ImGui::Text("%s x%d", skillName(g.skill).c_str(), g.count);
                    ImGui::SameLine(0.f, 6.f);
                    tipIcon(profIconOf(g.actor), 16.f);
                    ImGui::Text("%s", agentName(g.actor).c_str());
                    ImGui::SameLine(0.f, 8.f);
                    ImGui::TextColored(kCost, "%s", fmtPoints(g.points, true).c_str());
                    break;
                case Cause::BlindMiss:
                    tipIcon(profIconOf(g.actor), 16.f);
                    ImGui::Text("%s x%d, through", agentName(g.actor).c_str(), g.count);
                    ImGui::SameLine(0.f, 6.f);
                    tipIcon(skillIcon(g.skill), 16.f);
                    ImGui::Text("%s", g.source ? agentName(g.source).c_str() : "unknown");
                    ImGui::SameLine(0.f, 8.f);
                    ImGui::TextColored(kGain, "%s", fmtPoints(g.points, true).c_str());
                    break;
                default:
                    tipIcon(profIconOf(g.actor), 16.f);
                    ImGui::Text("%s", agentName(g.actor).c_str());
                    ImGui::SameLine(0.f, 8.f);
                    ImGui::TextColored(c.counted ? kGain : kDim, "%s HP", fmtPoints(g.health, false).c_str());
                    break;
                }
            }
            if (groups.size() > shown)
                ImGui::TextColored(kDim, "and %d more", (int)(groups.size() - shown));
        }
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    };

    auto DrawScoreTable = [&](float width) {
        if (!m_lordAggr.valid) return;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const LordAggressiveness::Totals tot[3] = { {}, LordAggressiveness::Sum(m_lordAggr, 1, curTime),
                                                    LordAggressiveness::Sum(m_lordAggr, 2, curTime) };

        // Columns: guild | five causes | total | life steal.
        const float guildW = 118.f, totalW = 74.f, stealW = 58.f;
        const float causeW = std::max(48.f, (width - guildW - totalW - stealW) / 5.f);
        auto colX = [&](int i) -> float {   // i: 0 guild, 1..5 causes, 6 total, 7 steal
            if (i == 0) return 0.f;
            if (i <= 5) return guildW + causeW * (i - 1);
            if (i == 6) return guildW + causeW * 5.f;
            return guildW + causeW * 5.f + totalW;
        };
        const float x0 = ImGui::GetCursorPosX();
        const float headSz = std::max(10.f, font->FontSize - 3.f);
        const float ico = 14.f;

        auto rulesTooltip = [&]() {
            ImGui::BeginTooltip();
            ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.f);
            ImGui::TextColored(kGold, "Lord damage");
            ImGui::TextColored(kDim, "If neither Guild Lord dies, the guild with the higher score at 28:00 wins. "
                                     "Score = damage on the enemy lord (20%% of it within 10.5 s of his Entourage) + 30 per attack that "
                                     "missed under Blind or a miss hex - 50 per enchantment or weapon spell on your own lord (-300 within "
                                     "10.5 s of its Entourage). Blocked attacks and life steal count nothing.");
            ImGui::PopTextWrapPos();
            ImGui::EndTooltip();
        };

        // Header: "SCORE", then each column's icon and short name.
        {
            const float y = ImGui::GetCursorPosY();
            const float rowH = ico + 2.f;
            ImGui::SetCursorPos(ImVec2(x0, y));
            const ImVec2 base = ImGui::GetCursorScreenPos();
            dl->AddText(font, headSz, ImVec2(base.x, base.y + (rowH - headSz) * 0.5f), cLabel, "SCORE");
            ImGui::SetCursorPos(ImVec2(x0, y));
            ImGui::InvisibleButton("##score_head", ImVec2(guildW - 4.f, rowH));
            if (ImGui::IsItemHovered()) rulesTooltip();
            for (int i = 0; i < 6; ++i)
            {
                const ScoreCol& c = scoreCols[i];
                const int ci = i < 5 ? i + 1 : 7;
                const float w = ci == 7 ? stealW : causeW;
                const ImVec2 p(base.x + colX(ci), base.y);
                float tx = p.x;
                if (ci == 7)   // right aligned, dimmed: not counted
                {
                    if (c.icon) dl->AddImage(c.icon, ImVec2(p.x + w - ico, p.y), ImVec2(p.x + w, p.y + ico),
                                             ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 130));
                }
                else
                {
                    if (c.icon) { dl->AddImage(c.icon, p, ImVec2(p.x + ico, p.y + ico)); tx += ico + 3.f; }
                    dl->AddText(font, headSz, ImVec2(tx, p.y + (rowH - headSz) * 0.5f), cLabel, c.head);
                }
                ImGui::SetCursorPos(ImVec2(x0 + colX(ci), y));
                ImGui::PushID(i);
                ImGui::InvisibleButton("##col_head", ImVec2(w - 4.f, rowH));
                ImGui::PopID();
                if (ImGui::IsItemHovered())
                {
                    ImGui::BeginTooltip();
                    ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26.f);
                    tipIcon(c.icon, 20.f);
                    ImGui::TextColored(kGold, "%s", c.title);
                    ImGui::TextColored(kDim, "%s", c.rule);
                    ImGui::PopTextWrapPos();
                    ImGui::EndTooltip();
                }
            }
            {
                const char* totalHead = "Total";
                const float tw = font->CalcTextSizeA(headSz, FLT_MAX, 0.f, totalHead).x;
                dl->AddText(font, headSz, ImVec2(base.x + colX(7) - 4.f - tw, base.y + (rowH - headSz) * 0.5f), cLabel, totalHead);
            }
            ImGui::SetCursorPos(ImVec2(x0, y + rowH + 2.f));
        }

        // One row per guild: Blue (team 1) first, as the Library lists them.
        const float rowH = std::max(24.f, font->FontSize * 1.3f + 6.f);
        for (int team = 1; team <= 2; ++team)
        {
            const bool isRed = Team::IndexIsRed(team - 1);
            const ImU32 teamCol = isRed ? IM_COL32(228, 106, 106, 255) : IM_COL32(106, 168, 232, 255);
            const auto& t = tot[team];
            const float y = ImGui::GetCursorPosY();
            ImGui::SetCursorPos(ImVec2(x0, y));
            const ImVec2 base = ImGui::GetCursorScreenPos();
            dl->AddLine(ImVec2(base.x, base.y), ImVec2(base.x + width, base.y), IM_COL32(255, 255, 255, 18));
            const float midY = base.y + rowH * 0.5f;

            // Guild: its flag and tag in its colour; the full name on hover.
            {
                float gx = base.x;
                if (ImTextureID flag = LoadFlagIcon(dev, isRed ? "Red_flag_waving.svg.png" : "Blue_flag_waving.svg.png"))
                {
                    dl->AddImage(flag, ImVec2(gx, midY - 9.f), ImVec2(gx + 18.f, midY + 9.f));
                    gx += 23.f;
                }
                const std::string tag = "[" + guildTag(team) + "]";
                dl->PushClipRect(ImVec2(gx, base.y), ImVec2(base.x + guildW - 4.f, base.y + rowH), true);
                dl->AddText(font, font->FontSize, ImVec2(gx, midY - font->FontSize * 0.5f), teamCol, tag.c_str());
                dl->PopClipRect();
                ImGui::SetCursorPos(ImVec2(x0, y));
                ImGui::PushID(team * 100);
                ImGui::InvisibleButton("##guild", ImVec2(guildW - 4.f, rowH));
                ImGui::PopID();
                if (ImGui::IsItemHovered())
                {
                    const std::string& header = isRed ? m_team2GuildHeader : m_team1GuildHeader;
                    ImGui::SetTooltip("%s\nDamage on the enemy lord, casts on their own lord.",
                                      header.empty() ? (isRed ? "Red" : "Blue") : header.c_str());
                }
            }

            // The causes, then life steal: each value with its details on hover.
            for (int i = 0; i < 6; ++i)
            {
                const ScoreCol& c = scoreCols[i];
                const int ci = i < 5 ? i + 1 : 7;
                const float w = ci == 7 ? stealW : causeW;
                const auto& line = t.by[(size_t)c.cause];
                const bool unknown = c.cause == Cause::BlindMiss && !m_lordAggr.blindKnown;
                const std::string val = unknown ? "?" : c.counted ? fmtPoints(line.points, true) : fmtPoints(line.health, false);
                const bool zero = unknown || std::lround(c.counted ? line.points : line.health) == 0;
                const ImVec4 col = !c.counted || zero ? kDim : line.points < 0.f ? kCost : kGain;
                const float vw = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, val.c_str()).x;
                const float vx = ci == 7 ? base.x + colX(ci) + w - vw : base.x + colX(ci);
                dl->AddText(font, font->FontSize, ImVec2(vx, midY - font->FontSize * 0.5f), ImGui::ColorConvertFloat4ToU32(col), val.c_str());
                ImGui::SetCursorPos(ImVec2(x0 + colX(ci), y));
                ImGui::PushID(team * 100 + i + 1);
                ImGui::InvisibleButton("##cell", ImVec2(w - 4.f, rowH));
                ImGui::PopID();
                if (ImGui::IsItemHovered()) causeTooltip(c, team, line);
            }

            // The total, larger, in the guild's colour.
            {
                const std::string score = fmtPoints(t.score, false);
                const float big = font->FontSize * 1.3f;
                const float sw = font->CalcTextSizeA(big, FLT_MAX, 0.f, score.c_str()).x;
                dl->AddText(font, big, ImVec2(base.x + colX(7) - 4.f - sw, midY - big * 0.5f), teamCol, score.c_str());
                ImGui::SetCursorPos(ImVec2(x0 + colX(6), y));
                ImGui::PushID(team * 100 + 50);
                ImGui::InvisibleButton("##total", ImVec2(totalW - 4.f, rowH));
                ImGui::PopID();
                if (ImGui::IsItemHovered()) rulesTooltip();
            }
            ImGui::SetCursorPos(ImVec2(x0, y + rowH));
        }

        // Who leads, and by how much.
        {
            const float lead = tot[1].score - tot[2].score;
            const ImVec2 p = ImGui::GetCursorScreenPos();
            const float lh = font->FontSize;
            if (std::fabs(lead) >= 0.5f)
            {
                const int leader = lead > 0.f ? 1 : 2;
                const ImU32 col = ImGui::ColorConvertFloat4ToU32(kGain);
                const float s = 4.5f, cy = p.y + lh * 0.5f;
                dl->AddTriangleFilled(ImVec2(p.x, cy + s * 0.6f), ImVec2(p.x + s * 2.f, cy + s * 0.6f), ImVec2(p.x + s, cy - s * 0.8f), col);
                const std::string text = std::format("{} leads by {}", guildTag(leader), fmtPoints(std::fabs(lead), false));
                dl->AddText(font, font->FontSize, ImVec2(p.x + s * 2.f + 5.f, p.y), col, text.c_str());
            }
            else
                dl->AddText(font, font->FontSize, p, ImGui::ColorConvertFloat4ToU32(kDim), "Level");
            ImGui::Dummy(ImVec2(width, lh + 2.f));
        }
    };

    // ===== LAYOUT =====

    // Row 1: Lord headers (two columns)
    float col0X = ImGui::GetCursorPosX();
    float col1X = col0X + colW + 10.f;
    float savedY = ImGui::GetCursorPosY();

    DrawLordHeader(0, col0X);
    float afterHdr0Y = ImGui::GetCursorPosY();

    ImGui::SetCursorPosY(savedY);
    DrawLordHeader(1, col1X);
    float afterHdr1Y = ImGui::GetCursorPosY();

    ImGui::SetCursorPosY(std::max(afterHdr0Y, afterHdr1Y) + 2.f);
    ImGui::Separator();

    // Row 2: Timeline strip (full width, stable position)
    {
        float stripH = 14.f;   // two bands of 7 px: red lord on top, blue below
        float stripW = std::max(1.f, ImGui::GetContentRegionAvail().x);
        ImVec2 stripP = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // Spoiler-free: the strip runs to the play bar's fixed length, and the 5-second buckets
        // stop at the furthest moment watched.
        const float axisT = std::max(1.f, SpoilerAxisEnd(maxT));
        const float horizon = SpoilerHorizon();
        const bool  fixedAxis = axisT != maxT;

        ImGui::InvisibleButton("##LordTimeline", ImVec2(stripW, stripH));
        if (ImGui::IsItemActive() && stripW > 1.f)
        {
            float mx = ImGui::GetIO().MousePos.x - stripP.x;
            float ratio = std::clamp(mx / stripW, 0.f, 1.f);
            m_debugTimeline = std::min(ratio * axisT, maxT);
        }

        int nBuckets = (int)std::max(m_lordDmg[0].damageBuckets.size(),
                                      m_lordDmg[1].damageBuckets.size());
        if (nBuckets < 1) nBuckets = 1;
        float bw = fixedAxis ? stripW * 5.f / axisT : stripW / (float)nBuckets;
        auto shown = [&](int b) { return b * 5.f <= horizon; };

        for (int b = 0; b < (int)m_lordDmg[1].damageBuckets.size() && shown(b); ++b)
        {
            ImVec2 bMin(stripP.x + b * bw, stripP.y);
            ImVec2 bMax(stripP.x + (b + 1) * bw, stripP.y + stripH * 0.5f);
            ImU32 col = m_lordDmg[1].damageBuckets[b]
                ? IM_COL32(208, 72, 72, 204)
                : IM_COL32(255, 255, 255, 10);
            dl->AddRectFilled(bMin, bMax, col);
        }

        for (int b = 0; b < (int)m_lordDmg[0].damageBuckets.size() && shown(b); ++b)
        {
            ImVec2 bMin(stripP.x + b * bw, stripP.y + stripH * 0.5f);
            ImVec2 bMax(stripP.x + (b + 1) * bw, stripP.y + stripH);
            ImU32 col = m_lordDmg[0].damageBuckets[b]
                ? IM_COL32(74, 144, 216, 204)
                : IM_COL32(255, 255, 255, 10);
            dl->AddRectFilled(bMin, bMax, col);
        }

        dl->AddLine(ImVec2(stripP.x, stripP.y + stripH * 0.5f),
                    ImVec2(stripP.x + stripW, stripP.y + stripH * 0.5f),
                    IM_COL32(255, 255, 255, 25));

        float phX = stripP.x + (m_debugTimeline / axisT) * stripW;
        dl->AddLine(ImVec2(phX, stripP.y), ImVec2(phX, stripP.y + stripH),
            IM_COL32(200, 168, 75, 220), 1.5f);
    }

    ImGui::Separator();

    // Row 3: the lord damage score, one row per guild
    DrawScoreTable(colW * 2.f + 10.f);
    ImGui::Separator();

    // Row 4: Attacker lists (two columns, grows with content)
    float atkSavedY = ImGui::GetCursorPosY();

    DrawLordAttackers(0, col0X);
    float afterAtk0Y = ImGui::GetCursorPosY();

    ImGui::SetCursorPosY(atkSavedY);
    DrawLordAttackers(1, col1X);
    float afterAtk1Y = ImGui::GetCursorPosY();

    ImGui::SetCursorPosY(std::max(afterAtk0Y, afterAtk1Y));

    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(5);
}


// ---------------------------------------------------------------------------
// BuildTimelineData — precompute health curves + collect events
// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
// BuildLordDamageData — one-time aggregation of guild lord combat stats
// ---------------------------------------------------------------------------
void ReplayWindow::BuildLordDamageData()
{
    if (m_lordDamageBuilt) return;
    m_lordDamageBuilt = true;

    m_lordDmg[0] = {};
    m_lordDmg[1] = {};

    // Find guild lord agent IDs
    for (int nid : m_npcIds)
    {
        auto it = m_replayCtx.agents.find(nid);
        if (it == m_replayCtx.agents.end()) continue;
        if (it->second.categoryName != "Guild Lord") continue;
        int idx = (it->second.teamId == 2) ? 1 : 0;
        m_lordDmg[idx].lordAgentId = nid;
    }

    BuildLordAggressiveness();

    float maxT = m_replayCtx.maxReplayTime;
    int bucketCount = std::max(1, (int)std::ceil(maxT / 5.f));

    for (int li = 0; li < 2; ++li)
    {
        auto& ld = m_lordDmg[li];
        if (ld.lordAgentId < 0) continue;

        ld.damageBuckets.resize(bucketCount, false);

        auto lordIt = m_replayCtx.agents.find(ld.lordAgentId);
        if (lordIt == m_replayCtx.agents.end()) continue;
        const auto& lordArd = lordIt->second;

        // Resolve base max HP for HP-bar rendering. The Lord's maximum is a stated constant, so
        // it is preferred over a recorded reading: max_hp only arrives while the recorder's
        // camera is on the agent, and a camera that never looks at the Lord left this at 0.
        uint32_t baseMaxHp = LookupGuildNpcMaxHealth(lordArd.modelId);
        if (baseMaxHp == 0)
            for (const auto& s : lordArd.snapshots)
                if (s.max_hp > 0) { baseMaxHp = s.max_hp; break; }
        if (baseMaxHp == 0)
            for (auto rit = lordArd.snapshots.rbegin(); rit != lordArd.snapshots.rend(); ++rit)
                if (rit->max_hp > 0) { baseMaxHp = rit->max_hp; break; }
        ld.lordMaxHp = baseMaxHp;

        // Low point from snapshots
        for (const auto& s : lordArd.snapshots)
            if (s.health_pct < ld.lowPointHp && s.health_pct >= 0.f)
                ld.lowPointHp = s.health_pct;

        // Hits from the tiebreak events: each one in Health at the lord's maximum when it landed
        // (morale boosts and Deep Wound move it), life steal left out as the tiebreak leaves it out.
        // The recorder's own lord_events assumed 1680 throughout.
        std::unordered_map<int, int> attackerDmg;
        std::vector<float> hitTimes;
        const int lordTeam = lordArd.teamId == 2 ? 2 : 1;

        for (const auto& ev : m_lordAggr.events)
        {
            using LordAggressiveness::Cause;
            if (ev.team != 3 - lordTeam) continue;
            if (ev.cause != Cause::Damage && ev.cause != Cause::EntourageDamage) continue;
            const int rawDmg = (int)std::lround(ev.health);
            if (rawDmg <= 0) continue;
            ld.totalDmgAbs += rawDmg;
            attackerDmg[ev.actor] += rawDmg;
            hitTimes.push_back(ev.time);
            ld.hits.push_back({ ev.time, ev.actor, rawDmg });

            int bucket = std::clamp((int)(ev.time / 5.f), 0, bucketCount - 1);
            ld.damageBuckets[bucket] = true;
        }

        // Phases: 10+ second gap = new phase
        if (!hitTimes.empty())
        {
            std::sort(hitTimes.begin(), hitTimes.end());
            ld.phaseCount = 1;
            for (size_t i = 1; i < hitTimes.size(); ++i)
                if (hitTimes[i] - hitTimes[i - 1] >= 10.f)
                    ld.phaseCount++;
        }

        // Build attacker rows
        for (auto& [aid, dmg] : attackerDmg)
        {
            LordAttackerRow row;
            row.agentId = aid;
            row.totalDmg = dmg;
            row.pct = (ld.totalDmgAbs > 0) ? (float)dmg / (float)ld.totalDmgAbs : 0.f;
            auto ait = m_replayCtx.agents.find(aid);
            if (ait != m_replayCtx.agents.end())
            {
                row.name = ait->second.partyBarLabel.empty()
                    ? ait->second.playerName : ait->second.partyBarLabel;
                row.professionId = ait->second.primaryProf;
                row.teamId = ait->second.teamId;
            }
            ld.attackers.push_back(std::move(row));
        }
        std::sort(ld.attackers.begin(), ld.attackers.end(),
            [](const LordAttackerRow& a, const LordAttackerRow& b) { return a.totalDmg > b.totalDmg; });
        if (ld.attackers.size() > 8)
            ld.attackers.resize(8);
    }

    // Lord damage panel is toggled via menu, not auto-shown
}

// ---------------------------------------------------------------------------
// BuildLordAggressiveness — the recording's records handed to the private tiebreak formula
// ---------------------------------------------------------------------------
void ReplayWindow::BuildLordAggressiveness()
{
    using namespace LordAggressiveness;
    const StoCData& stoc = m_replayCtx.stocData;
    const auto& agents = m_replayCtx.agents;

    Inputs in;
    for (const auto& ld : m_lordDmg)
    {
        auto it = agents.find(ld.lordAgentId);
        if (ld.lordAgentId >= 0 && it != agents.end())
            in.lord[it->second.teamId == 2 ? 2 : 1] = ld.lordAgentId;
    }
    in.teamOf = [&agents](int a) {
        auto it = agents.find(a);
        return it != agents.end() ? (int)it->second.teamId : 0;
    };
    in.isPlayer = [&agents](int a) {
        auto it = agents.find(a);
        return it != agents.end() && it->second.type == AgentType::Player;
    };
    in.skillType = [this](int skillId) {
        const SkillInfo* si = m_skillView.Get(skillId);
        return si ? si->type : 0;
    };
    in.distance = [&agents](int a, int b, float t) {
        auto ia = agents.find(a), ib = agents.find(b);
        if (ia == agents.end() || ib == agents.end()) return -1.f;
        const AgentSnapshot* sa = FindSnapshotAtTime(ia->second, t);
        const AgentSnapshot* sb = FindSnapshotAtTime(ib->second, t);
        if (!sa || !sb) return -1.f;
        return std::hypot(sa->x - sb->x, sa->y - sb->y);
    };

    in.packets.reserve(stoc.combat.size());
    for (const CombatEvent& ce : stoc.combat)
        if (ce.IsDamageOrHeal())
            in.packets.push_back({ ce.time, ce.type == "HEAL", ce.caster_id, ce.target_id, ce.value, ce.damage_type });
    for (const BasicAttackEvent& b : stoc.basicAttack)
    {
        if (b.type == "ATTACK_STARTED") in.swings.push_back({ b.time, b.caster_id, b.target_id, false, false });
        else if (b.type == "ATTACK_STOPPED") in.swings.push_back({ b.time, b.caster_id, b.target_id, true, false });
        else if (b.type == "ATTACK_FINISHED") in.swings.push_back({ b.time, b.caster_id, b.target_id, false, true });
    }
    for (const SkillActivationEvent& s : stoc.skill)
    {
        if (s.type == "SKILL_ACTIVATED") in.casts.push_back({ s.time, s.skill_id, s.caster_id, s.target_id, false });
        else if (s.type == "INSTANT_SKILL_USED") in.casts.push_back({ s.time, s.skill_id, s.caster_id, s.target_id, true });
    }
    // Jumbo party values: the first party of the instance is team 1, the second team 2.
    for (const JumboMessageEvent& j : stoc.jumbo)
    {
        if (j.message != "MORALE_BOOST") continue;
        if (j.party_value == 1635021873) in.moraleBoosts[1].push_back(j.time);
        else if (j.party_value == 1635021874) in.moraleBoosts[2].push_back(j.time);
    }
    for (int team = 1; team <= 2; ++team)
    {
        auto it = agents.find(in.lord[team]);
        if (it == agents.end()) continue;
        for (const AgentSnapshot& s : it->second.snapshots)
            in.lordDeepWound[team].push_back({ s.time, s.has_deep_wound });
    }
    // Older recordings have no visual effect log; without it a blind miss can't be told from a block.
    in.visualsRecorded = !stoc.visualEffects.empty();
    for (const VisualEffectEvent& v : stoc.visualEffects)
    {
        using K = VisualEffectEvent::Kind;
        if (v.kind == K::Add) in.visuals.push_back({ v.time, Visual::Kind::Add, v.agentId, v.value, v.otherId });
        else if (v.kind == K::Remove) in.visuals.push_back({ v.time, Visual::Kind::Remove, v.agentId, v.value, v.otherId });
        else if (v.kind == K::OnTarget) in.visuals.push_back({ v.time, Visual::Kind::OnTarget, v.agentId, v.value, v.otherId });
    }

    // Blocks and miss hexes from the effect timeline: its durations carry the caster's solved rank, an
    // Enchanting mod, strips and refreshes (a Protection 15 Shield of Deflection from a +20% staff: 12 s).
    // Built again once the attributes are solved (Update), as the timeline itself is.
    m_lordDamageUsedAttributes = m_attributesDeduced;
    if (const EffectTimeline::Table* fx = EffectTimelineTable())
    {
        in.blockAt = [fx, &in](int lord, float t, int& source, int& skill) {
            // On the lord: Guardian, Shield of Deflection, Weapon of Warding, Pensive Guardian, Ward Against Melee.
            static constexpr int kOnLord[] = { 258, 259, 793, 2893, 1683, 176 };
            for (const EffectTimeline::Effect* e : fx->ActiveAt(lord, t))
                if (std::find(std::begin(kOnLord), std::end(kOnLord), e->skillId) != std::end(kOnLord))
                {
                    source = e->caster;
                    skill = e->skillId;
                    return true;
                }
            // Protector's Defense: the stance of an ally standing beside him.
            constexpr float kBeside = 200.f;
            const int team = in.teamOf(lord);
            for (const auto& [agent, list] : fx->byAgent)
            {
                if (agent == lord || in.teamOf(agent) != team) continue;
                for (const EffectTimeline::Effect& e : list)
                {
                    if (e.start > t) break;
                    if ((e.skillId != 810 && e.skillId != 3457) || e.end < t) continue;
                    const float d = in.distance(agent, lord, t);
                    if (d >= 0.f && d <= kBeside)
                    {
                        source = agent;
                        skill = e.skillId;
                        return true;
                    }
                }
            }
            return false;
        };
        in.missHexAt = [fx](int attacker, float t, int& source, int& skill) {
            // Spirit of Failure, Price of Failure, Blurred Vision, Reckless Haste.
            static constexpr int kMissHexes[] = { 48, 103, 235, 834 };
            for (const EffectTimeline::Effect* e : fx->ActiveAt(attacker, t))
                if (std::find(std::begin(kMissHexes), std::end(kMissHexes), e->skillId) != std::end(kMissHexes))
                {
                    source = e->caster;
                    skill = e->skillId;
                    return true;
                }
            return false;
        };
    }

    m_lordAggr = Build(in);
}

// ---------------------------------------------------------------------------
// TeamMoraleBoostsAt — morale boosts a team has earned by time t
// ---------------------------------------------------------------------------
// The jumbo MORALE_BOOST banners name the party: the instance's first party is team 1, the second
// team 2. A Guild Lord's maximum Health steps up with each (LordAggressiveness::kLordHealthByBoosts).
int ReplayWindow::TeamMoraleBoostsAt(int team, float t) const
{
    const int party = team == 1 ? 1635021873 : team == 2 ? 1635021874 : 0;
    if (!party) return 0;
    int n = 0;
    for (const JumboMessageEvent& j : m_replayCtx.stocData.jumbo)
        if (j.time <= t && j.party_value == party && j.message == "MORALE_BOOST")
            ++n;
    return n;
}
