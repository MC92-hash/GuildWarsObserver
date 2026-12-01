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
#include "DirectXTex/DirectXTex.h"
#include "CursorSystem.h"
#include "SpatialAudioEngine.h"
#include "SoundCache.h"
#include "Parsers/BB9AnimationParser.h"
#include "Parsers/FileReferenceParser.h"
#include "ReplayWindow_Internal.h"
#include "LiveSource.h"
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


namespace
{
static constexpr float stops[] = {0.f, 0.12f, 0.28f, 0.50f, 1.f};
static constexpr ImU32 red[] = {
    IM_COL32(151, 33, 131, 255), IM_COL32(216, 114, 118, 255),
    IM_COL32(193, 83, 90, 255), IM_COL32(167, 16, 20, 255),
    IM_COL32(176, 0, 0, 255)
};
static constexpr ImU32 blue[] = {
    IM_COL32(73, 74, 196, 255), IM_COL32(143, 146, 253, 255),
    IM_COL32(37, 42, 180, 255), IM_COL32(7, 10, 171, 255),
    IM_COL32(0, 0, 176, 255)
};

// The marker atlas has its gold frame in the left 32x32 tile and its
// triangular fill mask in the right tile. Replace only that mask with the
// same exact team gradient as the health bar, preserving the frame and alpha.
void LoadFocusHealthMarkers(ID3D11Device* device,
                           ComPtr<ID3D11ShaderResourceView> (&textures)[2])
{
    const auto dir = FindTexturesDDSDir();
    if (dir.empty()) return;
    DirectX::ScratchImage source, rgba;
    if (FAILED(DirectX::LoadFromDDSFile((dir / L"texture_104587.dds").c_str(),
        DirectX::DDS_FLAGS_NONE, nullptr, source))) return;
    const auto& meta = source.GetMetadata();
    if (meta.width != 64 || meta.height != 32) return;
    const DirectX::Image* src = source.GetImage(0, 0, 0);
    if (DirectX::IsCompressed(meta.format))
    {
        if (FAILED(DirectX::Decompress(*src, DXGI_FORMAT_R8G8B8A8_UNORM, rgba))) return;
        src = rgba.GetImage(0, 0, 0);
    }
    else if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
    {
        if (FAILED(DirectX::Convert(*src, DXGI_FORMAT_R8G8B8A8_UNORM,
            DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, rgba))) return;
        src = rgba.GetImage(0, 0, 0);
    }
    for (int team = 0; team < 2; ++team)
    {
        DirectX::ScratchImage marker;
        if (FAILED(marker.Initialize2D(DXGI_FORMAT_R8G8B8A8_UNORM, 32, 32, 1, 1))) continue;
        const auto* dst = marker.GetImage(0, 0, 0);
        // textures[] is indexed by team id - 1, so slot 0 is team 1 = Blue.
        const ImU32* colors = Team::IndexIsRed(team) ? red : blue;
        for (int y = 0; y < 32; ++y)
        {
            const float t = std::clamp((y - 10.f) / 17.f, 0.f, 1.f);
            int segment = 0;
            while (segment < 3 && t > stops[segment + 1]) ++segment;
            const float blend = (t - stops[segment]) / (stops[segment + 1] - stops[segment]);
            const ImVec4 a = ImGui::ColorConvertU32ToFloat4(colors[segment]);
            const ImVec4 b = ImGui::ColorConvertU32ToFloat4(colors[segment + 1]);
            const ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(
                a.x + (b.x - a.x) * blend, a.y + (b.y - a.y) * blend,
                a.z + (b.z - a.z) * blend, 1.f));
            for (int x = 0; x < 32; ++x)
            {
                const auto* frame = src->pixels + y * src->rowPitch + x * 4;
                const unsigned mask = frame[32 * 4 + 3];
                auto* pixel = dst->pixels + y * dst->rowPitch + x * 4;
                if (mask)
                {
                    pixel[0] = (color >> IM_COL32_R_SHIFT) & 255;
                    pixel[1] = (color >> IM_COL32_G_SHIFT) & 255;
                    pixel[2] = (color >> IM_COL32_B_SHIFT) & 255;
                    pixel[3] = static_cast<uint8_t>(std::min(255u, mask * 255u / 240u));
                }
                else std::copy_n(frame, 4, pixel);
            }
        }
        DirectX::CreateShaderResourceView(device, marker.GetImages(), marker.GetImageCount(),
            marker.GetMetadata(), textures[team].ReleaseAndGetAddressOf());
    }
}

// texture_95099: two 256x32 frames, then a neutral health-fill strip.
// Sample only the frame perimeter: its shaded centre would otherwise make
// missing health opaque. The fill uses exact RGB gradient stops rather than
// tinting the atlas's grey strip, which would alter the requested colors.
void DrawOverheadHealthBar(ImDrawList* dl, ImTextureID atlas, ImVec2 topLeft,
                           float width, float health, bool highlighted, int team)
{
    const float scale = width / 256.f;
    const float heightScale = scale * (2.f / 3.f);
    const float row = highlighted ? 32.f : 0.f;
    auto part = [&](float x0, float y0, float x1, float y1,
                    float u0, float v0, float u1, float v1, ImU32 color)
    {
        dl->AddImage(atlas,
            ImVec2(topLeft.x + x0 * scale, topLeft.y + y0 * heightScale),
            ImVec2(topLeft.x + x1 * scale, topLeft.y + y1 * heightScale),
            ImVec2(u0 / 256.f, v0 / 128.f),
            ImVec2(u1 / 256.f, v1 / 128.f), color);
    };
    if (health > 0.f)
    {
        const float end = 7.f + 242.f * health;
        const ImU32* colors = Team::IsRed(team) ? red : blue;
        for (int i = 0; i < 4; ++i)
        {
            dl->AddRectFilledMultiColor(
                ImVec2(topLeft.x + 7.f * scale,
                       topLeft.y + (7.f + 18.f * stops[i]) * heightScale),
                ImVec2(topLeft.x + end * scale,
                       topLeft.y + (7.f + 18.f * stops[i + 1]) * heightScale),
                colors[i], colors[i], colors[i + 1], colors[i + 1]);
        }
    }
    constexpr ImU32 white = IM_COL32_WHITE;
    part(0, 0, 256, 7, 0, row, 256, row + 7, white);
    part(0, 25, 256, 32, 0, row + 25, 256, row + 32, white);
    part(0, 7, 7, 25, 0, row + 7, 7, row + 25, white);
    part(249, 7, 256, 25, 249, row + 7, 256, row + 25, white);
}

// A live match (Trials): the bar as Gw.exe draws it (AvChar.cpp, 0x7F4570 / 0x7F08B5): the atlas's
// grey fill strip (rows 71-89) and frame, both multiplied by one tint from 0x7F3F00 - green
// 0xFF00FF00 for allies, red 0xFFFF0000 for foes. No gradient of its own: the strip carries it.
void DrawLiveOverheadBar(ImDrawList* dl, ImTextureID atlas, ImVec2 topLeft, float width, float health,
                         bool highlighted, ImU32 tint)
{
    const float scale = width / 256.f;
    const float heightScale = scale * (2.f / 3.f);
    const float row = highlighted ? 32.f : 0.f;
    auto part = [&](float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, ImU32 color)
    {
        dl->AddImage(atlas, ImVec2(topLeft.x + x0 * scale, topLeft.y + y0 * heightScale),
            ImVec2(topLeft.x + x1 * scale, topLeft.y + y1 * heightScale),
            ImVec2(u0 / 256.f, v0 / 128.f), ImVec2(u1 / 256.f, v1 / 128.f), color);
    };
    if (health > 0.f)
    {
        const float end = 7.f + 242.f * health;
        part(7.f, 7.f, end, 25.f, 7.f, 71.f, end, 89.f, tint);
    }
    constexpr ImU32 white = IM_COL32_WHITE;
    part(0, 0, 256, 7, 0, row, 256, row + 7, white);
    part(0, 25, 256, 32, 0, row + 25, 256, row + 32, white);
    part(0, 7, 7, 25, 0, row + 7, 7, row + 25, white);
    part(249, 7, 256, 25, 249, row + 7, 256, row + 25, white);
}
}

namespace
{
// Gw.exe 0x7F3F00: an enemy's overhead tint, everyone else's.
constexpr ImU32 kLiveAllyTint = IM_COL32(0, 255, 0, 255);
constexpr ImU32 kLiveFoeTint = IM_COL32(255, 0, 0, 255);
}

// Whether an agent is on stage at time t: the rules every view applies before drawing anything of
// it (name, dot, icons) - the main view and the split camera alike. Fog of war and flags are the
// caller's: fog can ghost rather than hide, and flags are drawn from the flag timeline.
bool ReplayWindow::AgentOnStageAt(int agentId, const AgentReplayData& ard, float t) const
{
    if (ard.snapshots.empty()) return false;

    // Empty agents (no model, no gadget) and the bodyguard model 166.
    const auto& fs = ard.snapshots.front();
    if (fs.model_id == 0 && fs.gadget_id == 0) return false;
    if (fs.model_id == 166) return false;

    // Spirits exist within their snapshot range, alive, and not overwritten by a newer spirit of
    // the same kind (overlapHidden, set each frame by DrawAgentOverlay).
    if (ard.type == AgentType::Spirit)
    {
        if (t < fs.time || t > ard.snapshots.back().time) return false;
        if (ard.overlapHidden) return false;
        if (ard.isDeadAtTime(t) || !ard.isAliveAtTime(t)) return false;
    }

    // Items: the lifecycle AGENT_REMOVE time is the precise cutoff.
    if (ard.type == AgentType::Item)
    {
        if (t < fs.time) return false;
        auto rmIt = m_itemRemoveTime.find(agentId);
        const float removeT = rmIt != m_itemRemoveTime.end() ? rmIt->second
                            : m_replayCtx.stocLoaded         ? FLT_MAX
                                                             : ard.snapshots.back().time;
        if (t > removeT) return false;
    }

    // Summoned minions (e.g. Bone Horror): only while the agent exists and is alive (the same rule
    // as its 3D model).
    if (ard.type == AgentType::NPC && IsNpcHiddenWhenDead(ard.modelId) && !ard.isMinionVisibleAtTime(t))
        return false;

    return true;
}

// The followed agent's neon-green dashed ring + glow on the ground at pos (counter-clockwise spin).
void ReplayWindow::DrawFollowRing(ImDrawList* dl, XMMATRIX viewProj, float vpW, float vpH, const XMFLOAT3& pos)
{
    constexpr int   NUM_DASHES = 16;
    constexpr float DASH_FRAC  = 0.70f;   // 70% visible, 30% gap
    constexpr float CYL_R      = 30.f;
    constexpr float RING_R     = CYL_R + 4.f;
    constexpr float PI2        = 6.2831853f;
    constexpr int   PTS_PER_DASH = 8;      // smooth arc per dash

    float baseY = pos.y + 0.05f;
    float spinOffset = -fmodf((float)ImGui::GetTime() / 15.f, 1.f) * PI2;
    float pulse = 0.5f + 0.5f * sinf((float)ImGui::GetTime() * 2.5f);
    float pulseR = RING_R + pulse * 3.f;
    ImU8  pulseA = (ImU8)(200 + (int)(55.f * pulse));

    auto projectRingPt = [&](float angle, float r, float& ox, float& oy) -> bool {
        XMFLOAT3 wp = { pos.x + r * cosf(angle), baseY, pos.z + r * sinf(angle) };
        return ProjectToScreen(viewProj, vpW, vpH, wp, ox, oy);
    };

    // Glow layers (pulsating)
    for (int g = 1; g <= 3; ++g)
    {
        float gr = pulseR + g * 3.f;
        ImU32 gc = IM_COL32(0, 255, 120, (ImU8)((int)(80 * (0.5f + 0.5f * pulse)) / g));
        float prevX = 0.f, prevY = 0.f;
        bool first = true;
        for (int i = 0; i <= 64; ++i)
        {
            float a = (float(i) / 64) * PI2;
            float rx, ry;
            if (!projectRingPt(a, gr, rx, ry)) { first = true; continue; }
            if (!first)
                dl->AddLine(ImVec2(prevX, prevY), ImVec2(rx, ry), gc, 2.f);
            prevX = rx; prevY = ry;
            first = false;
        }
    }

    // Dashed ring with counter-clockwise rotation (pulsating)
    ImU32 pulseRingCol = IM_COL32(0, 255, 120, pulseA);
    float dashArc = (PI2 / NUM_DASHES) * DASH_FRAC;
    float segStep = PI2 / NUM_DASHES;
    for (int d = 0; d < NUM_DASHES; ++d)
    {
        float dashStart = spinOffset + d * segStep;
        float prevX = 0.f, prevY = 0.f;
        bool first = true;
        for (int p = 0; p <= PTS_PER_DASH; ++p)
        {
            float a = dashStart + (float(p) / PTS_PER_DASH) * dashArc;
            float rx, ry;
            if (!projectRingPt(a, pulseR, rx, ry)) { first = true; continue; }
            if (!first)
                dl->AddLine(ImVec2(prevX, prevY), ImVec2(rx, ry), pulseRingCol, 2.5f);
            prevX = rx; prevY = ry;
            first = false;
        }
        }
}

void ReplayWindow::DrawAgentOverlay()
{
    if (!m_showAgentOverlay) return;
    if (!m_agentsClassified || m_replayCtx.agents.empty()) return;

    Camera* cam = m_mapRenderer->GetCamera();
    XMMATRIX viewProj = cam->GetView() * cam->GetProj();
    auto vp = m_deviceResources->GetScreenViewport();
    float vpW = vp.Width, vpH = vp.Height;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    ImFont* font = ImGui::GetFont();
    const float dotRadius = 6.f;
    const float labelOffY = 8.f;
    const MapTransform& t = m_replayCtx.mapTransform;

    const bool canClickAgents = !ImGui::GetIO().WantCaptureMouse
                                && !m_rightMouseDown
                                && !m_annotationMgr.IsDrawModeActive();
    const ImVec2 mousePos = ImGui::GetIO().MousePos;
    const float clickRadius = 14.f;
    m_hoveredAgentId = -1;
    if (m_liveMode) m_liveLabelReport.clear();

    struct TopViewTooltipCandidate { float rectMinX, rectMinY, rectMaxX, rectMaxY; std::string name; float dist; };
    std::vector<TopViewTooltipCandidate> topViewTooltipCandidates;

    struct HealthBarCandidate {
        int agentId, team;
        float x, y, width, health, depth;
    };
    std::vector<HealthBarCandidate> healthBars;
    XMFLOAT4X4 projection;
    XMStoreFloat4x4(&projection, cam->GetProj());

    // Map boundary clamping: use terrain bounds if available.
    // Bounds are in GWMB mesh coordinates (post-transform), so we clamp after
    // applying the map transform.
    Terrain* terrain = m_mapRenderer->GetTerrain();
    bool hasBounds = (terrain != nullptr);
    float bMinX = 0, bMaxX = 0, bMinZ = 0, bMaxZ = 0;
    if (hasBounds) {
        bMinX = terrain->m_bounds.map_min_x;
        bMaxX = terrain->m_bounds.map_max_x;
        bMinZ = terrain->m_bounds.map_min_z;
        bMaxZ = terrain->m_bounds.map_max_z;
    }

    // Optional: draw origin axes
    if (m_showMapOriginAxes)
    {
        const float axisLen = 2000.f;
        struct { XMFLOAT3 end; ImU32 col; } axes[] = {
            { { axisLen, 0, 0 }, IM_COL32(255, 60, 60, 200) },
            { { 0, axisLen, 0 }, IM_COL32(60, 255, 60, 200) },
            { { 0, 0, axisLen }, IM_COL32(60, 100, 255, 200) },
        };
        float ox, oy;
        if (ProjectToScreen(viewProj, vpW, vpH, { 0, 0, 0 }, ox, oy))
        {
            for (auto& a : axes) {
                float ax, ay;
                if (ProjectToScreen(viewProj, vpW, vpH, a.end, ax, ay))
                    dl->AddLine(ImVec2(ox, oy), ImVec2(ax, ay), a.col, 2.f);
            }
        }
    }

    const InterpolationSettings& is = m_replayCtx.interpSettings;

    // --- Spirit overlap pass: determine which spirits are hidden ---
    // Group spirits by (team, model_id). Within each group, only the newest
    // spirit is unconditionally visible; older ones are hidden if they are
    // within 2.7 × the spirit's danger-zone radius of the newest.
    {
        struct SpiritEntry { int agentId; float spawnTime; float px, py; };
        // Key: (teamId << 32) | modelId
        std::unordered_map<uint64_t, std::vector<SpiritEntry>> groups;

        for (int id : m_spiritIds)
        {
            auto& ard = m_replayCtx.agents[id];
            ard.overlapHidden     = false;
            ard.overlapIsNewest   = false;
            ard.overlapDistNewest = 0.f;
            ard.overlapThreshold  = 0.f;

            if (ard.snapshots.empty()) continue;
            if (m_debugTimeline < ard.snapshots.front().time ||
                m_debugTimeline > ard.snapshots.back().time)
                continue;

            float sx, sy, sz;
            SnapAgentPosition(ard, m_debugTimeline, sx, sy, sz);

            uint64_t key = (static_cast<uint64_t>(ard.teamId) << 32) | ard.modelId;
            groups[key].push_back({ id, ard.snapshots.front().time, sx, sy });
        }

        for (auto& [key, entries] : groups)
        {
            if (entries.size() <= 1) {
                if (!entries.empty()) {
                    auto& a = m_replayCtx.agents[entries[0].agentId];
                    a.overlapIsNewest  = true;
                    a.overlapThreshold = GetSpiritOverwriteDist(a.modelId);
                }
                continue;
            }

            // Sort newest first (highest spawnTime)
            std::sort(entries.begin(), entries.end(),
                      [](const SpiritEntry& a, const SpiritEntry& b) {
                          return a.spawnTime > b.spawnTime;
                      });

            auto& newest = entries[0];
            auto& newestArd = m_replayCtx.agents[newest.agentId];
            float threshold = GetSpiritOverwriteDist(newestArd.modelId);

            newestArd.overlapIsNewest  = true;
            newestArd.overlapThreshold = threshold;

            for (size_t i = 1; i < entries.size(); ++i)
            {
                auto& e = entries[i];
                auto& a = m_replayCtx.agents[e.agentId];
                float dx = e.px - newest.px;
                float dy = e.py - newest.py;
                float dist = sqrtf(dx * dx + dy * dy);

                a.overlapThreshold  = threshold;
                a.overlapDistNewest = dist;
                a.overlapHidden     = (dist < threshold);
            }
        }
    }

    for (auto& [agentId, ard] : m_replayCtx.agents)
    {
        if (ard.snapshots.empty()) continue;

        if (ard.type == AgentType::Flag) continue;

        // Who is on stage at all: one rule for every view (AgentOnStageAt).
        if (!AgentOnStageAt(agentId, ard, m_debugTimeline)) continue;

        if (m_fogPerspective > 0 && ard.teamId != m_fogPerspective && IsAgentInFog(agentId))
        {
            if (!m_fogGhostMode) continue;
        }
        if (HighlightsHidesAgent(agentId)) continue;

        float sx, sy, sz;
        InterpolateAgentPosition(ard, m_debugTimeline, is, sx, sy, sz);

        // Optional: show raw axis-remapped position (no transform) — from calibration panel
        if (m_showRawPositions) {
            XMFLOAT3 rawPos = { sx, sz, sy };
            float rsx, rsy;
            if (ProjectToScreen(viewProj, vpW, vpH, rawPos, rsx, rsy))
                dl->AddCircle(ImVec2(rsx, rsy), 3.f, IM_COL32(255, 255, 0, 120), 0, 1.f);
        }

        // Optional: show raw snapshot position as grey dot (from interp panel)
        float rawScrX = 0.f, rawScrY = 0.f;
        bool rawOnScreen = false;
        if (is.showRawSnapshots && ard.type != AgentType::Flag && ard.type != AgentType::Spirit)
        {
            float rx, ry, rz;
            SnapAgentPosition(ard, m_debugTimeline, rx, ry, rz);
            XMFLOAT3 rawPos = ApplyMapTransformToPos(rx, ry, rz, t);
            rawOnScreen = ProjectToScreen(viewProj, vpW, vpH, rawPos, rawScrX, rawScrY);
            if (rawOnScreen)
                dl->AddCircleFilled(ImVec2(rawScrX, rawScrY), 3.f, IM_COL32(160, 160, 160, 180));
        }

        // Optional: draw MOVE_TO_POINT anchors (yellow diamond + line from snap)
        if (is.showMoveAnchors && !ard.moveEvents.empty() &&
            ard.type != AgentType::Flag && ard.type != AgentType::Spirit)
        {
            int moveIdx = FindMoveEventIndex(ard.moveEvents, m_debugTimeline);
            if (moveIdx >= 0) {
                auto& move = ard.moveEvents[moveIdx];
                XMFLOAT3 mpos = ApplyMapTransformToPos(move.targetX, move.targetY, 0.f, t);
                float msx, msy;
                if (ProjectToScreen(viewProj, vpW, vpH, mpos, msx, msy)) {
                    dl->AddCircleFilled(ImVec2(msx, msy), 4.f, IM_COL32(255, 255, 0, 200));
                    float snapScrX, snapScrY;
                    float rx, ry, rz;
                    SnapAgentPosition(ard, m_debugTimeline, rx, ry, rz);
                    XMFLOAT3 spos = ApplyMapTransformToPos(rx, ry, rz, t);
                    if (ProjectToScreen(viewProj, vpW, vpH, spos, snapScrX, snapScrY))
                        dl->AddLine(ImVec2(snapScrX, snapScrY), ImVec2(msx, msy),
                                    IM_COL32(255, 255, 0, 100), 1.f);
                }
            }
        }

        XMFLOAT3 pos = ApplyMapTransformToPos(sx, sy, sz, t);

        // Clamp to map boundaries to prevent out-of-bounds drift
        if (hasBounds) {
            if (pos.x < bMinX) pos.x = bMinX;
            if (pos.x > bMaxX) pos.x = bMaxX;
            if (pos.z < bMinZ) pos.z = bMinZ;
            if (pos.z > bMaxZ) pos.z = bMaxZ;
        }

        float scrX, scrY;
        if (!ProjectToScreen(viewProj, vpW, vpH, pos, scrX, scrY)) continue;

        // Debug line between raw snapshot and interpolated position
        if (is.showInterpolatedLine && rawOnScreen &&
            ard.type != AgentType::Flag && ard.type != AgentType::Spirit)
            dl->AddLine(ImVec2(rawScrX, rawScrY), ImVec2(scrX, scrY),
                        IM_COL32(255, 255, 255, 80), 1.f);

        bool casting = ard.isCastingAtTime(m_debugTimeline);
        bool dead    = ard.isDeadAtTime(m_debugTimeline);

        // Collect now, draw after picking so only the final hovered player
        // receives the highlight, including on the first frame of a hover.
        const bool livePlayer = m_liveMode && m_live && agentId == m_live->PlayerAgentId();
        // A live match draws the bar over the arena's henchman foes too (NPCs on a team).
        if ((ard.type == AgentType::Player || (m_liveMode && ard.type == AgentType::NPC)) && (ard.teamId == 1 || ard.teamId == 2)
            && m_debugTimeline >= ard.snapshots.front().time && !livePlayer)
        {
            const float hp = dead ? 0.f : ard.healthPctAtTime(m_debugTimeline);
            float modelTop = AgentModelTopY(agentId, ard, pos.y, m_debugTimeline);
            if (modelTop <= pos.y) modelTop = pos.y + 120.f;
            XMFLOAT3 anchor{pos.x, modelTop, pos.z};
            float hx, hy;
            const XMVECTOR clip = XMVector4Transform(
                XMVectorSet(anchor.x, anchor.y, anchor.z, 1.f), viewProj);
            const float clipW = XMVectorGetW(clip);
            if (std::isfinite(hp) && clipW > 0.f
                && ProjectToScreen(viewProj, vpW, vpH, anchor, hx, hy))
            {
                // Project a fixed world-space width. Perspective distance,
                // camera FOV and viewport size all affect its on-screen size.
                const float width = std::clamp(75.f * vpW * projection._11 / (2.f * clipW),
                                               14.f, 135.f * std::max(1.f, vpH / 1080.f));
                const float iconSpace = ard.currentLOD != 0 && ard.primaryProf >= 1
                    ? std::clamp(vpH * 0.020f, 12.f, 20.f) + 4.f : 0.f;
                const float depth = XMVectorGetZ(XMVector3TransformCoord(
                    XMLoadFloat3(&anchor), cam->GetView()));
                healthBars.push_back({agentId, ard.teamId, hx - width * 0.5f,
                    hy - iconSpace - 2.f - width / 12.f, width, std::clamp(hp, 0.f, 1.f), depth});
            }
        }

        // Determine if this agent has a 3D representation or needs a 2D dot
        bool is3DAgent = (ard.type == AgentType::Player || ard.type == AgentType::NPC);
        bool showDot = !is3DAgent;

        // Agents with 3D models don't need dots
        if (m_useAgentModels && m_agentMeshIds.count(agentId))
            showDot = false;

        // For players/NPCs, check LOD: if Dot mode, use stylized profession icon for players
        if (is3DAgent && ard.currentLOD == 0)
            showDot = true;

        // For players with 3D representation (not dot LOD), draw profession icon just above model head
        if (ard.type == AgentType::Player && !showDot && ard.primaryProf >= 1)
        {
            float modelTopY = AgentModelTopY(agentId, ard, pos.y, m_debugTimeline);
            if (modelTopY <= pos.y)
                modelTopY = pos.y + 120.f;

            XMFLOAT3 topPos = { pos.x, modelTopY, pos.z };
            float topScrX, topScrY;
            if (ProjectToScreen(viewProj, vpW, vpH, topPos, topScrX, topScrY))
            {
                ID3D11Device* dev = m_deviceResources->GetD3DDevice();
                ImTextureID profTex = LoadProfIcon(dev, ard.primaryProf);
                if (profTex)
                {
                    float iconSz = std::clamp(vpH * 0.020f, 12.f, 20.f);
                    constexpr float kScreenPad = 4.f;
                    float iconBottom = topScrY - kScreenPad;
                    ImVec2 iconTL(topScrX - iconSz * 0.5f, iconBottom - iconSz);
                    ImVec2 iconBR(topScrX + iconSz * 0.5f, iconBottom);
                    dl->AddImage(profTex, iconTL, iconBR);
                }
            }
        }

        // Floating skill icon + cast bar above agent (players/NPCs, alive only)
        if (m_showSkillIcons && HighlightsOverheadMode() < 2 && !dead && (ard.type == AgentType::Player || ard.type == AgentType::NPC))
        {
            auto sv = ard.skillVisualAtTime(m_debugTimeline);
            if (sv.skillId > 0 && sv.alpha > 0.f)
            {
                EnsureSkillIconIndex();
                ID3D11Device* dev = m_deviceResources->GetD3DDevice();
                ImTextureID skillTex = LoadSkillIcon(this, dev, sv.skillId,
                                                     m_skillIconIndex, m_skillIconCache);
                constexpr float SKILL_SIDE_OFFSET = 55.f;
                constexpr float SKILL_UP_OFFSET   = 40.f;
                XMFLOAT3 skillPos = { pos.x + SKILL_SIDE_OFFSET, pos.y + SKILL_UP_OFFSET, pos.z };
                float skX, skY;
                if (ProjectToScreen(viewProj, vpW, vpH, skillPos, skX, skY))
                {
                    float dpiScale = std::max(1.f, vpH / 1080.f);
                    ImU8 alpha = (ImU8)(sv.alpha * 255.f);
                    float iconSz = std::clamp(vpH * 0.028f, 20.f, 32.f);

                    // Skill icon
                    if (skillTex)
                    {
                        ImVec2 iconTL(skX - iconSz * 0.5f, skY - iconSz * 0.5f);
                        ImVec2 iconBR(skX + iconSz * 0.5f, skY + iconSz * 0.5f);
                        dl->AddImage(skillTex, iconTL, iconBR,
                                     ImVec2(0, 0), ImVec2(1, 1),
                                     IM_COL32(255, 255, 255, alpha));
                    }

                    // Cast bar: the game's own (see DrawGameCastBar)
                    if (sv.skin != AgentReplayData::CastBarSkin::None)
                    {
                        float barW = iconSz * 1.6f;
                        float barH = 6.f  * dpiScale;
                        float gap  = 2.f  * dpiScale;
                        ImVec2 barMin(skX - barW * 0.5f, skY + iconSz * 0.5f + gap);
                        ImVec2 barMax(barMin.x + barW, barMin.y + barH);
                        DrawGameCastBar(dl, barMin, barMax, sv);
                    }
                }
            }
        }


        bool usedProfIcon = false;
        if (showDot)
        {
            if (ard.type == AgentType::Player && ard.primaryProf >= 1)
            {
                ID3D11Device* dev = m_deviceResources->GetD3DDevice();
                AgentIconState iconState = AgentIconState::Alive;
                if (dead)
                    iconState = AgentIconState::Dead;
                else if (ard.knockdownTiltAtTime(m_debugTimeline) > 0.f)
                    iconState = AgentIconState::Knockdown;

                ImTextureID stylTex = LoadProfStylized(dev, ard.primaryProf,
                                                       ard.teamId, iconState);
                if (stylTex)
                {
                    float iconSz = std::clamp(vpH * 0.020f, 12.f, 22.f);
                    ImVec2 iconTL(scrX - iconSz * 0.5f, scrY - iconSz * 0.5f);
                    ImVec2 iconBR(scrX + iconSz * 0.5f, scrY + iconSz * 0.5f);
                    dl->AddImage(stylTex, iconTL, iconBR);
                    usedProfIcon = true;
                }
            }
            if (!usedProfIcon)
            {
                bool isSpecialGadget = (ard.categoryName == "Repair Kit" ||
                                        ard.categoryName == "Tower Flag Stand" ||
                                        ard.categoryName == "Obelisk Flag Stand" ||
                                        ard.categoryName == "Resurrection Shrine" ||
                                        ard.categoryName == "Dwarven Resurrection Shrine" ||
                                        ard.categoryName == "Southern Health Shrine" ||
                                        ard.categoryName == "Gate lever");
                ImU32 dotColor;
                if (isSpecialGadget)
                    dotColor = IM_COL32(220, 200, 120, 255);
                else if (ard.type == AgentType::Spirit)
                    dotColor = IsNatureRitual(ard.modelId)
                        ? IM_COL32(0x80, 0xFF, 0x80, 0xFF)
                        : GetAgentTeamColor(ard.teamId);
                else if (ard.type == AgentType::Item)
                    dotColor = IM_COL32(0xFF, 0xA5, 0x00, 0xFF);
                else
                    dotColor = GetAgentTeamColor(ard.teamId);
                dl->AddCircleFilled(ImVec2(scrX, scrY), dotRadius, dotColor);
                dl->AddCircle(ImVec2(scrX, scrY), dotRadius, IM_COL32(0, 0, 0, 180), 0, 1.5f);
            }
        }

        // Dead freeze indicator: black X over the dot (dot-mode agents only, skip if prof icon used)
        if (showDot && !usedProfIcon && is.showDeadFreeze && dead &&
            ard.type != AgentType::Flag && ard.type != AgentType::Spirit)
        {
            float r = dotRadius + 2.f;
            dl->AddLine(ImVec2(scrX - r, scrY - r), ImVec2(scrX + r, scrY + r),
                        IM_COL32(0, 0, 0, 240), 2.f);
            dl->AddLine(ImVec2(scrX + r, scrY - r), ImVec2(scrX - r, scrY + r),
                        IM_COL32(0, 0, 0, 240), 2.f);
        }

        // Casting freeze indicator: purple ring (dot-mode agents only)
        if (showDot && is.showCastingFreeze && casting && !dead &&
            ard.type != AgentType::Flag && ard.type != AgentType::Spirit)
        {
            dl->AddCircle(ImVec2(scrX, scrY), dotRadius + 3.f,
                          IM_COL32(180, 60, 255, 220), 0, 2.f);
        }

        // Neon-green dashed ring + glow at cylinder base for followed agent (counter-clockwise spin)
        // (Not in a live match: there GW's own selection ring is drawn under the target, DrawLiveSelectionRing.)
        // A lying flag, seed or kit gets its ring from DrawFlags, at the item's own spot.
        if (m_cameraMode == CameraMode::FollowAgent && agentId == m_followedAgentId && !m_liveMode &&
            !GroundItemAgentLying(agentId, m_debugTimeline))
            DrawFollowRing(dl, viewProj, vpW, vpH, pos);

        // Hover detection + click-to-follow
        if (canClickAgents)
        {
            bool hit = false;

            if (livePlayer)
            {
                // A live match: the player's own body lets the click through to the ground (the click
                // walks there, as in the game). Only the name under the model picks it, and only while
                // the player is already the target and names are drawn.
                if (m_show3DLabels && !m_hiddenNameAgents.count(agentId) && m_liveTargetId == agentId)
                {
                    const std::string label = GetAgentLabel(ard);
                    ImFont* pf = m_liveLabelFont ? m_liveLabelFont : font;   // the live name tag's font
                    const ImVec2 ts = pf->CalcTextSizeA(pf->FontSize, FLT_MAX, 0.f, label.c_str());
                    const float lx = scrX - ts.x * 0.5f, ly = scrY + dotRadius + labelOffY;
                    hit = mousePos.x >= lx - 2.f && mousePos.x <= lx + ts.x + 2.f && mousePos.y >= ly - 2.f &&
                          mousePos.y <= ly + ts.y + 2.f;
                }
            }
            else if (!showDot && is3DAgent)
            {
                constexpr float HOVER_H = 120.f;
                XMFLOAT3 topPos = { pos.x, pos.y + HOVER_H, pos.z };
                float topScrX, topScrY;
                if (ProjectToScreen(viewProj, vpW, vpH, topPos, topScrX, topScrY))
                {
                    float minY = std::min(topScrY, scrY);
                    float maxY = std::max(topScrY, scrY);
                    float height = maxY - minY;
                    float halfW = std::max(height * 0.35f, clickRadius);
                    hit = (mousePos.x >= scrX - halfW && mousePos.x <= scrX + halfW &&
                           mousePos.y >= minY - 4.f   && mousePos.y <= maxY + 4.f);
                }
            }
            else
            {
                float dx = mousePos.x - scrX;
                float dy = mousePos.y - scrY;
                hit = (dx * dx + dy * dy <= clickRadius * clickRadius);
            }

            if (hit)
            {
                m_hoveredAgentId = agentId;

                if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && m_liveMode)
                {
                    // A live match: the click is the player's target, the camera stays on them.
                    LiveClickAgent(agentId);
                }
                else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
                {
                    // Follows only, like a party-row click: player info opens from the context menu.
                    EnterFollowMode(agentId);
                    if (m_showRangeRings)
                        m_ringAgentFilter = (m_ringAgentFilter == agentId) ? -1 : agentId;
                    if (m_fogPerspective > 0)
                        m_fogPlayerAgent = (m_fogPlayerAgent == agentId) ? -1 : agentId;
                }
            }
        }

        if (m_show3DLabels && !m_hiddenNameAgents.count(agentId) && m_liveMode && m_liveLabelFont)
        {
            // GW's name tag (Gw.exe AtName frame 0x8A3A40, posted by AvAgent 0x7EA7E0 through AvChar 0x7F4470):
            // the text in the 0x7F3F00 colour at full alpha, a 1 px black shadow down-right, a square plate of
            // black at 0x40 (0x80 under the mouse, frame flag 2; 0x89EFF0) round the text, and the whole tag's
            // opacity from the camera's distance (0x8A45E0: 1 inside 1000 units, 0.55 from 3000, linear in the
            // squared distance). Measured on the owner's 8.png / 10.png: plate 2 px left and right of the ink,
            // 3 px above the capitals and below the baseline; shadow alpha about 0.7.
            const std::string label = GetAgentLabel(ard);
            ImFont* lf = m_liveLabelFont;
            const ImVec2 ts = lf->CalcTextSizeA(lf->FontSize, FLT_MAX, 0.f, label.c_str());
            // The plate's top edge sits on the agent's ground point and the text hangs below it (measured on
            // gw681.jpg 2026-11-13: selection ring centre y 891, plate 887-902), not under the dot like the replay.
            const float lx = std::floor(scrX - ts.x * 0.5f), ly = std::floor(scrY + 13.f - std::floor(lf->Ascent + 0.5f));
            const XMFLOAT3 eye = cam->GetPosition3f();
            const float ex = pos.x - eye.x, ey = pos.y - eye.y, ez = pos.z - eye.z;
            const float d2 = ex * ex + ey * ey + ez * ez;
            const float far01 = std::clamp((d2 - 1.0e6f) / 8.0e6f, 0.f, 1.f);
            const float fade = 0.55f + 0.45f * (1.f - far01);
            const bool hovered = agentId == m_hoveredAgentId;
            const int plateA = static_cast<int>((hovered ? 128.f : 64.f) * fade + 0.5f);
            const float ascent = std::floor(lf->Ascent + 0.5f);
            const ImVec2 p0(lx - 2.f, ly + ascent - 13.f), p1(lx + ts.x + 2.f, ly + ascent + 3.f);
            dl->AddRectFilled(p0, p1, IM_COL32(0, 0, 0, plateA));
            // PvP names are team-coloured in the game (checked in game 2026-11-13): the replay's red / blue,
            // a dead player or NPC dimmed to 60%, anyone without a team white. The compass and the ring keep
            // GW's allegiance colours (LiveGwAgentColour).
            ImU32 gw = Team::IsRed(ard.teamId)  ? IM_COL32(0xFF, 0x99, 0x9A, 0xFF)
                     : Team::IsBlue(ard.teamId) ? IM_COL32(0x99, 0xCB, 0xFD, 0xFF)
                                                : IM_COL32(0xFF, 0xFF, 0xFF, 0xFF);
            if (dead && (ard.type == AgentType::NPC || ard.type == AgentType::Player))
                gw = IM_COL32(((gw >> IM_COL32_R_SHIFT) & 0xFF) * 3 / 5, ((gw >> IM_COL32_G_SHIFT) & 0xFF) * 3 / 5,
                              ((gw >> IM_COL32_B_SHIFT) & 0xFF) * 3 / 5, 0xFF);
            const ImU32 textCol = (gw & ~IM_COL32_A_MASK) | (static_cast<ImU32>(255.f * fade + 0.5f) << IM_COL32_A_SHIFT);
            dl->AddText(lf, lf->FontSize, ImVec2(lx + 1.f, ly + 1.f), IM_COL32(0, 0, 0, static_cast<int>(180.f * fade + 0.5f)), label.c_str());
            dl->AddText(lf, lf->FontSize, ImVec2(lx, ly), textCol, label.c_str());
            m_liveLabelReport += std::format(" {}=({:.0f},{:.0f},{:.0f},{:.0f}) text {:06X} a {:.2f} plate {:02X} d {:.0f};", agentId, p0.x,
                                             p0.y, p1.x, p1.y,
                                             ((gw & 0xFF) << 16) | (gw & 0xFF00) | ((gw >> 16) & 0xFF), fade, plateA, std::sqrt(d2));
        }
        else if (m_show3DLabels && !m_hiddenNameAgents.count(agentId))
        {
            std::string label = GetAgentLabel(ard);
            ImVec2 textSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.f, label.c_str());
            float lx = scrX - textSize.x * 0.5f;
            float ly = scrY + dotRadius + labelOffY;

            bool isSpecialLabel = (ard.categoryName == "Repair Kit" ||
                                   ard.categoryName == "Tower Flag Stand" ||
                                   ard.categoryName == "Obelisk Flag Stand" ||
                                   ard.categoryName == "Resurrection Shrine" ||
                                   ard.categoryName == "Dwarven Resurrection Shrine" ||
                                   ard.categoryName == "Southern Health Shrine" ||
                                   ard.categoryName == "Gate lever");
            float pad = 2.f;
            if (isSpecialLabel)
            {
                dl->AddRectFilled(ImVec2(lx - pad, ly - pad),
                                  ImVec2(lx + textSize.x + pad, ly + textSize.y + pad),
                                  IM_COL32(0, 0, 0, 13), 3.f);
                dl->AddText(ImVec2(lx, ly), IM_COL32(245, 228, 180, 255), label.c_str());
            }
            else
            {
                dl->AddRectFilled(ImVec2(lx - pad, ly - pad),
                                  ImVec2(lx + textSize.x + pad, ly + textSize.y + pad),
                                  IM_COL32(0, 0, 0, 25), 3.f);
                // A dead player or NPC keeps its team hue and dims to 60% of the living
                // colour.
                const bool deadLabel = dead && (ard.type == AgentType::NPC ||
                                                ard.type == AgentType::Player);

                ImU32 labelCol;
                if (m_liveMode)                    labelCol = LiveGwAgentColour(ard, dead);   // GW's name colour
                else if (Team::IsRed(ard.teamId))  labelCol = IM_COL32(0xFF, 0x99, 0x9A, 0xE6);
                else if (Team::IsBlue(ard.teamId)) labelCol = IM_COL32(0x99, 0xCB, 0xFD, 0xE6);
                else                               labelCol = IM_COL32(255, 255, 255, 230);
                if (deadLabel && !m_liveMode)
                {
                    const ImU32 r = (labelCol >> IM_COL32_R_SHIFT) & 0xFF;
                    const ImU32 g = (labelCol >> IM_COL32_G_SHIFT) & 0xFF;
                    const ImU32 b = (labelCol >> IM_COL32_B_SHIFT) & 0xFF;
                    const ImU32 a = (labelCol >> IM_COL32_A_SHIFT) & 0xFF;
                    labelCol = IM_COL32(r * 3 / 5, g * 3 / 5, b * 3 / 5, a);
                }
                dl->AddText(ImVec2(lx + 1.f, ly + 1.f), IM_COL32(0, 0, 0, 200), label.c_str());
                dl->AddText(ImVec2(lx, ly), labelCol, label.c_str());

                if (agentId == m_hoveredAgentId)
                {
                    float ulY = ly + textSize.y - 2.f;
                    dl->AddLine(ImVec2(lx, ulY), ImVec2(lx + textSize.x, ulY), labelCol, 1.f);
                }
            }
        }

        // Top View: collect tooltip hit candidates (skip when names already visible)
        if (m_topViewActive && !m_show3DLabels)
        {
            const float pad = 4.f;
            float hitSz = showDot ? std::clamp(vpH * 0.020f, 12.f, 22.f) : 24.f;
            float rMinX = scrX - hitSz * 0.5f - pad;
            float rMinY = scrY - hitSz * 0.5f - pad;
            float rMaxX = scrX + hitSz * 0.5f + pad;
            float rMaxY = scrY + hitSz * 0.5f + pad;
            XMFLOAT3 camP = cam->GetPosition3f();
            float dx = pos.x - camP.x, dy = pos.y - camP.y, dz = pos.z - camP.z;
            float dist = sqrtf(dx * dx + dy * dy + dz * dz);
            topViewTooltipCandidates.push_back({ rMinX, rMinY, rMaxX, rMaxY, GetAgentLabel(ard), dist });
        }
    }

    // Draw far players first so a nearer bar wins where they overlap.
    const int focusedAgent = GetFocusedAgentId();
    std::sort(healthBars.begin(), healthBars.end(), [](const auto& a, const auto& b) {
        return a.depth > b.depth;
    });
    const int liveSide = m_liveMode && m_live ? [&] {
        const auto it = m_replayCtx.agents.find(m_live->PlayerAgentId());
        return it != m_replayCtx.agents.end() ? static_cast<int>(it->second.teamId) : 1;
    }() : 0;
    std::string liveOverheads;
    for (const auto& bar : healthBars)
    {
        const int markedAgent = m_liveMode ? m_liveTargetId : focusedAgent;
        const bool highlighted = bar.agentId == m_hoveredAgentId || bar.agentId == markedAgent;
        if (!highlighted && bar.health >= 0.90f) continue;
        if (!m_overheadHealthAtlasAttempted)
        {
            m_overheadHealthAtlasAttempted = true;
            const auto textureDir = FindTexturesDDSDir();
            DirectX::ScratchImage atlas;
            if (!textureDir.empty() && SUCCEEDED(DirectX::LoadFromDDSFile(
                (textureDir / L"texture_95099.dds").c_str(), DirectX::DDS_FLAGS_NONE, nullptr, atlas)))
            {
                DirectX::CreateShaderResourceView(m_deviceResources->GetD3DDevice(),
                    atlas.GetImages(), atlas.GetImageCount(), atlas.GetMetadata(),
                    m_overheadHealthAtlas.ReleaseAndGetAddressOf());
            }
        }
        if (m_overheadHealthAtlas)
        {
            // Keep the bottom edge anchored when an injured player's smaller
            // bar expands on hover or camera focus.
            const float width = bar.width * (highlighted ? 1.f : 0.70f);
            const ImVec2 topLeft(bar.x + (bar.width - width) * 0.5f,
                bar.y + (bar.width - width) / 12.f);
            if (m_liveMode)
            {
                const ImU32 tint = bar.team == liveSide ? kLiveAllyTint : kLiveFoeTint;
                DrawLiveOverheadBar(dl, (ImTextureID)m_overheadHealthAtlas.Get(), topLeft, width, bar.health, highlighted, tint);
                if (!m_liveOverheadAtlasAttempted)
                {
                    m_liveOverheadAtlasAttempted = true;
                    const auto dir = FindTexturesDDSDir();
                    DirectX::ScratchImage tri;
                    if (!dir.empty() && SUCCEEDED(DirectX::LoadFromDDSFile((dir / L"texture_104587.dds").c_str(),
                        DirectX::DDS_FLAGS_NONE, nullptr, tri)))
                        DirectX::CreateShaderResourceView(m_deviceResources->GetD3DDevice(), tri.GetImages(),
                            tri.GetImageCount(), tri.GetMetadata(), m_liveTargetMarkerAtlas.ReleaseAndGetAddressOf());
                }
                const bool marked = bar.agentId == markedAgent;
                liveOverheads += std::format("{}{}:{}{}", liveOverheads.empty() ? "" : " ", bar.agentId,
                    tint == kLiveAllyTint ? "green" : "red", marked ? "+marker" : "");
                if (marked && m_liveTargetMarkerAtlas)
                {
                    // The target triangle (texture 104587: the gold frame left, the fill mask right),
                    // its fill in the bar's tint, bobbing as the replay's does.
                    const float markerWidth = width * 0.22f;
                    const float markerHeight = markerWidth * (21.f / 32.f);
                    const float centre = topLeft.x + width * 0.5f;
                    const float phase = static_cast<float>(ImGui::GetTime()) * (2.f * DirectX::XM_PI / 1.35f);
                    const float motion = 0.5f - 0.5f * cosf(phase);
                    const float bottom = topLeft.y - std::max(2.f, width * 0.025f) - motion * std::clamp(width * 0.045f, 2.f, 6.f);
                    const ImVec2 m0(centre - markerWidth * 0.5f, bottom - markerHeight), m1(centre + markerWidth * 0.5f, bottom);
                    const ImTextureID tex = (ImTextureID)m_liveTargetMarkerAtlas.Get();
                    dl->AddImage(tex, m0, m1, ImVec2(0.f, 10.f / 32.f), ImVec2(0.5f, 31.f / 32.f));
                    dl->AddImage(tex, m0, m1, ImVec2(0.5f, 10.f / 32.f), ImVec2(1.f, 31.f / 32.f), tint);
                }
                continue;
            }
            DrawOverheadHealthBar(dl, (ImTextureID)m_overheadHealthAtlas.Get(),
                topLeft, width, bar.health, highlighted, bar.team);
            if (bar.agentId == focusedAgent)
            {
                if (!m_focusHealthMarkersAttempted)
                {
                    m_focusHealthMarkersAttempted = true;
                    LoadFocusHealthMarkers(m_deviceResources->GetD3DDevice(), m_focusHealthMarkers);
                }
                if (const auto marker = m_focusHealthMarkers[bar.team - 1].Get())
                {
                    const float markerWidth = width * 0.22f;
                    const float markerHeight = markerWidth * (21.f / 32.f);
                    const float centre = topLeft.x + width * 0.5f;
                    constexpr float kMarkerPeriod = 1.35f;
                    const float phase = static_cast<float>(ImGui::GetTime())
                        * (2.f * DirectX::XM_PI / kMarkerPeriod);
                    const float motion = 0.5f - 0.5f * cosf(phase);
                    const float baseGap = std::max(2.f, width * 0.025f);
                    const float travel = std::clamp(width * 0.045f, 2.f, 6.f);
                    const float bottom = topLeft.y - baseGap - motion * travel;
                    dl->AddImage((ImTextureID)marker,
                        ImVec2(centre - markerWidth * 0.5f, bottom - markerHeight),
                        ImVec2(centre + markerWidth * 0.5f, bottom),
                        ImVec2(0.f, 10.f / 32.f), ImVec2(1.f, 31.f / 32.f));
                }
            }
        }
    }

    if (m_liveMode && m_live && m_liveReportOverheads)
    {
        m_liveReportOverheads = false;
        m_live->Report(std::format("overheads: player {} target {}: {}", m_live->PlayerAgentId(), m_liveTargetId,
                                   liveOverheads.empty() ? std::string("none") : liveOverheads));
    }

    // Top View: draw agent name tooltip on hover (skip when names already visible)
    if (m_topViewActive && !m_show3DLabels && !topViewTooltipCandidates.empty())
    {
        const float mx = mousePos.x, my = mousePos.y;
        int bestIdx = -1;
        float bestDist = FLT_MAX;
        for (size_t i = 0; i < topViewTooltipCandidates.size(); ++i)
        {
            const auto& c = topViewTooltipCandidates[i];
            if (mx >= c.rectMinX && mx <= c.rectMaxX && my >= c.rectMinY && my <= c.rectMaxY
                && c.dist < bestDist)
            {
                bestDist = c.dist;
                bestIdx = (int)i;
            }
        }
        if (bestIdx >= 0)
        {
            const auto& c = topViewTooltipCandidates[bestIdx];
            float iconCx = (c.rectMinX + c.rectMaxX) * 0.5f;
            float iconCy = (c.rectMinY + c.rectMaxY) * 0.5f;
            const float hitPad = 4.f;
            float iconTop = c.rectMinY + hitPad;
            float iconBottom = c.rectMaxY - hitPad;

            ImDrawList* fg = ImGui::GetForegroundDrawList();
            const char* text = c.name.c_str();
            ImVec2 textSize = font->CalcTextSizeA(11.f, FLT_MAX, 0.f, text);
            const float tPadH = 4.f, tPadV = 3.f;
            float tw = textSize.x + tPadH * 2.f;
            float th = textSize.y + tPadV * 2.f;
            const float gap = 8.f;

            float tx = iconCx - tw * 0.5f;
            float ty;
            if (iconTop - gap - th >= 0.f)
                ty = iconTop - gap - th;
            else
                ty = iconBottom + gap;
            if (tx + tw > vpW) tx = vpW - tw;
            if (tx < 0.f) tx = 0.f;
            if (ty + th > vpH) ty = vpH - th;
            if (ty < 0.f) ty = 0.f;

            ImVec2 tMin(tx, ty);
            ImVec2 tMax(tx + tw, ty + th);
            fg->AddRectFilled(tMin, tMax, IM_COL32(14, 20, 26, (int)(0.88f * 255)));
            fg->AddRect(tMin, tMax, IM_COL32(255, 255, 255, (int)(0.12f * 255)), 4.f);
            fg->AddText(font, 11.f, ImVec2(tx + tPadH, ty + tPadV), IM_COL32(0xf0, 0xf0, 0xf0, 255), text);
        }
    }
}


// ---------------------------------------------------------------------------
// Skill Lasers: animated dashed line from caster → target
// ---------------------------------------------------------------------------

void ReplayWindow::DrawSkillLasers()
{
    // The party menu can show one player's lasers while the overlay is off for everyone else;
    // top view turns the overlay off on purpose, so nothing is forced on there.
    const bool anyForced = !m_laserForcedAgents.empty() || m_laserSoloActive;
    if (!m_showSkillLasers && (!anyForced || m_topViewActive)) return;
    if (!m_skillUseTimelineBuilt) return;
    if (!m_agentsClassified || m_replayCtx.agents.empty()) return;

    Camera* cam = m_mapRenderer->GetCamera();
    XMMATRIX viewProj = cam->GetView() * cam->GetProj();
    auto vp = m_deviceResources->GetScreenViewport();
    float vpW = vp.Width, vpH = vp.Height;
    const auto& t = m_replayCtx.mapTransform;

    const InterpolationSettings& is = m_replayCtx.interpSettings;

    ImDrawList* dl = ImGui::GetBackgroundDrawList();
    float dpi = std::max(1.f, vpH / 1080.f);
    float curTime = (float)ImGui::GetTime();

    for (auto& [agentId, ard] : m_replayCtx.agents)
    {
        if (ard.type != AgentType::Player && ard.type != AgentType::NPC) continue;
        if (ard.isDeadAtTime(m_debugTimeline)) continue;
        if (!LaserCasterVisible(agentId, ard)) continue;

        auto laser = ard.skillLaserAtTime(m_debugTimeline);
        if (laser.targetId <= 0 || laser.alpha <= 0.f) continue;

        auto tit = m_replayCtx.agents.find(laser.targetId);
        if (tit == m_replayCtx.agents.end()) continue;
        auto& targ = tit->second;

        // Caster position
        float cx, cy, cz;
        InterpolateAgentPosition(ard, m_debugTimeline, is, cx, cy, cz);
        XMFLOAT3 casterWorld = ApplyMapTransformToPos(cx, cy, cz, t);
        casterWorld.y += 60.f;

        float cScrX, cScrY;
        if (!ProjectToScreen(viewProj, vpW, vpH, casterWorld, cScrX, cScrY)) continue;

        // Target position
        float txp, typ, tzp;
        InterpolateAgentPosition(targ, m_debugTimeline, is, txp, typ, tzp);
        XMFLOAT3 targetWorld = ApplyMapTransformToPos(txp, typ, tzp, t);
        targetWorld.y += 60.f;

        float tScrX, tScrY;
        if (!ProjectToScreen(viewProj, vpW, vpH, targetWorld, tScrX, tScrY)) continue;

        // LOD check: skip if caster is far and in dot LOD
        if (m_uiLayout.lodEnabled && ard.currentLOD == 0)
        {
            XMFLOAT3 camPos;
            XMStoreFloat3(&camPos, cam->GetPosition());
            float dx = casterWorld.x - camPos.x;
            float dy = casterWorld.y - camPos.y;
            float dz2 = casterWorld.z - camPos.z;
            float dist = sqrtf(dx * dx + dy * dy + dz2 * dz2);
            if (dist > m_uiLayout.lodDotDist * 1.5f) continue;
        }

        // Colour by the caster's team, or by ally (green) / enemy (red) target
        int lR, lG, lB;
        if (m_laserTeamColors)
        {
            const ImU32 tc = GetAgentTeamColor(ard.teamId);
            lR = (tc >> IM_COL32_R_SHIFT) & 0xFF;
            lG = (tc >> IM_COL32_G_SHIFT) & 0xFF;
            lB = (tc >> IM_COL32_B_SHIFT) & 0xFF;
        }
        else if (ard.teamId != targ.teamId)
        {
            lR = 255; lG = 60; lB = 60;
        }
        else
        {
            lR = 60; lG = 255; lB = 120;
        }
        const ImU32 laserCol = IM_COL32(lR, lG, lB, (ImU8)(255 * laser.alpha));

        ImVec2 A(cScrX, cScrY), B(tScrX, tScrY);
        float lineLen = sqrtf((B.x - A.x) * (B.x - A.x) + (B.y - A.y) * (B.y - A.y));
        if (lineLen < 2.f) continue;

        ImVec2 dir((B.x - A.x) / lineLen, (B.y - A.y) / lineLen);

        // Glow layers (continuous line behind dashes)
        for (int g = 1; g <= 3; ++g)
        {
            float thick = (1.0f + g * 0.8f) * dpi;
            ImU32 gc = IM_COL32(lR, lG, lB, (ImU8)(std::max(0.f, 30.f / g * laser.alpha)));
            dl->AddLine(A, B, gc, thick);
        }

        // Flowing dashes (caster → target direction)
        float dashLen = 14.f * dpi;
        float gapLen  = 8.f * dpi;
        float period  = dashLen + gapLen;
        float anim    = fmodf(curTime * 0.8f, 1.f);
        float offset  = anim * period;

        for (float d = offset - period; d < lineLen; d += period)
        {
            float s0 = std::clamp(d, 0.f, lineLen);
            float s1 = std::clamp(d + dashLen, 0.f, lineLen);
            if (s1 - s0 < 1.f) continue;
            ImVec2 p0(A.x + dir.x * s0, A.y + dir.y * s0);
            ImVec2 p1(A.x + dir.x * s1, A.y + dir.y * s1);
            dl->AddLine(p0, p1, laserCol, 1.2f * dpi);
        }

        // Arrowhead at target
        float arrowSz = 10.f * dpi;
        ImVec2 perp(-dir.y, dir.x);
        ImVec2 tip = B;
        ImVec2 left(B.x - dir.x * arrowSz + perp.x * arrowSz * 0.6f,
                     B.y - dir.y * arrowSz + perp.y * arrowSz * 0.6f);
        ImVec2 right(B.x - dir.x * arrowSz - perp.x * arrowSz * 0.6f,
                      B.y - dir.y * arrowSz - perp.y * arrowSz * 0.6f);
        dl->AddTriangleFilled(tip, left, right, laserCol);

        // Breathing target highlight ring at cylinder base (3D projected)
        constexpr float CYL_R       = 30.f;
        constexpr float RING_R      = CYL_R + 5.f;
        constexpr int   RING_SEGS   = 48;
        constexpr float DASH_RATIO  = 0.35f;
        constexpr float PI2         = 6.2831853f;

        float pulse = 0.5f + 0.5f * sinf(curTime * 4.f);
        ImU32 ringCol = IM_COL32(
            (int)(lR * (0.7f + 0.3f * pulse)),
            (int)(lG * (0.7f + 0.3f * pulse)),
            (int)(lB * (0.7f + 0.3f * pulse)),
            (ImU8)(220 * laser.alpha));

        // Base of the cylinder (targetWorld.y was offset +60, remove it and add small lift)
        float baseY = targetWorld.y - 60.f + 0.05f;

        for (int i = 0; i < RING_SEGS; ++i)
        {
            float a0 = (float(i) / RING_SEGS) * PI2;
            float a1 = (float(i + 1) / RING_SEGS) * PI2;
            float mid = (a0 + a1) * 0.5f;
            float sa = a0 + (mid - a0) * (1.f - DASH_RATIO);
            float ea = mid + (a1 - mid) * DASH_RATIO;

            XMFLOAT3 wp0 = { targetWorld.x + RING_R * cosf(sa), baseY, targetWorld.z + RING_R * sinf(sa) };
            XMFLOAT3 wp1 = { targetWorld.x + RING_R * cosf(ea), baseY, targetWorld.z + RING_R * sinf(ea) };
            float sx0, sy0, sx1, sy1;
            if (ProjectToScreen(viewProj, vpW, vpH, wp0, sx0, sy0) &&
                ProjectToScreen(viewProj, vpW, vpH, wp1, sx1, sy1))
            {
                dl->AddLine(ImVec2(sx0, sy0), ImVec2(sx1, sy1), ringCol, 1.5f * dpi);
            }
        }
    }
}


// ---------------------------------------------------------------------------
// Skill Laser filter panel — team / profession / per-caster toggles.
// Styling mirrors DrawRangeRingToolbar() so the two overlays feel like a pair.
// ---------------------------------------------------------------------------

namespace
{
    const char* LaserProfName(int id)
    {
        switch (id)
        {
        case 1:  return "Warrior";
        case 2:  return "Ranger";
        case 3:  return "Monk";
        case 4:  return "Necromancer";
        case 5:  return "Mesmer";
        case 6:  return "Elementalist";
        case 7:  return "Assassin";
        case 8:  return "Ritualist";
        case 9:  return "Paragon";
        case 10: return "Dervish";
        default: return "No Profession";
        }
    }

    // Short form keeps the pill grid narrow enough for two rows of five.
    const char* LaserProfAbbrev(int id)
    {
        switch (id)
        {
        case 1:  return "W";
        case 2:  return "R";
        case 3:  return "Mo";
        case 4:  return "N";
        case 5:  return "Me";
        case 6:  return "E";
        case 7:  return "A";
        case 8:  return "Rt";
        case 9:  return "P";
        case 10: return "D";
        default: return "--";
        }
    }
}

bool ReplayWindow::LaserCasterVisible(int agentId, const AgentReplayData& ard) const
{
    // Party-menu overrides first: "Show only" hides every other caster, a forced caster
    // ignores the toolbar's master, team and profession filters.
    if (m_laserSoloActive) return m_laserSoloAgents.count(agentId) > 0;
    if (m_laserForcedAgents.count(agentId)) return true;
    if (!m_showSkillLasers) return false;

    if (m_laserHiddenAgents.count(agentId)) return false;

    if (Team::IsRed(ard.teamId)  && !m_laserShowRed)  return false;
    if (Team::IsBlue(ard.teamId) && !m_laserShowBlue) return false;

    int prof = (ard.primaryProf > 0 && ard.primaryProf < kLaserProfCount)
                 ? ard.primaryProf : 0;
    return m_laserProf[prof];
}

void ReplayWindow::DrawSkillLaserPanel()
{
    if (!m_showLaserPanel) return;

    ImGui::PushStyleColor(ImGuiCol_WindowBg,       ImVec4(0.055f, 0.063f, 0.078f, 0.94f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg,        ImVec4(0.07f, 0.08f, 0.10f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive,  ImVec4(0.10f, 0.09f, 0.06f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_Border,         ImVec4(0.16f, 0.12f, 0.06f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_Separator,      ImVec4(0.40f, 0.33f, 0.15f, 0.40f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);

    auto* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowSizeConstraints(ImVec2(300.f, 0.f), ImVec2(vp->Size.x, vp->Size.y));
    ImGui::SetNextWindowSize(ImVec2(0, 0), ImGuiCond_Always);
    m_panelLayout.ApplyPosition("skill_lasers");
    if (ImGui::Begin("Skill Lasers", &m_showLaserPanel,
        ImGuiWindowFlags_AlwaysAutoResize))
    {
        m_panelLayout.TrackWindow("skill_lasers");
        ImVec2 pos = ImGui::GetWindowPos();
        ImVec2 sz  = ImGui::GetWindowSize();
        float cx = std::clamp(pos.x, vp->Pos.x, vp->Pos.x + vp->Size.x - sz.x);
        float cy = std::clamp(pos.y, vp->Pos.y, vp->Pos.y + vp->Size.y - sz.y);
        if (cx != pos.x || cy != pos.y)
            ImGui::SetWindowPos(ImVec2(cx, cy));

        auto LaserPill = [](const char* label, bool active) -> bool {
            ImVec4 bg, tx, hov, bdr;
            if (active) {
                bg  = ImVec4(0.18f, 0.14f, 0.05f, 1.f);
                tx  = ImVec4(1.f, 0.91f, 0.69f, 1.f);
                hov = ImVec4(0.23f, 0.19f, 0.08f, 1.f);
                bdr = ImVec4(1.f, 0.84f, 0.39f, 0.85f);
            } else {
                bg  = ImVec4(1.f, 1.f, 1.f, 0.05f);
                tx  = ImVec4(0.60f, 0.64f, 0.69f, 1.f);
                hov = ImVec4(1.f, 1.f, 1.f, 0.12f);
                bdr = ImVec4(1.f, 1.f, 1.f, 0.08f);
            }
            ImGui::PushStyleColor(ImGuiCol_Button, bg);
            ImGui::PushStyleColor(ImGuiCol_Text, tx);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                ImVec4(bg.x * 0.85f, bg.y * 0.85f, bg.z * 0.85f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Border, bdr);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 3));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
            bool clicked = ImGui::Button(label);
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(5);
            return clicked;
        };

        auto TeamPill = [](const char* label, bool active, int team) -> bool {
            ImVec4 bg, tx, hov, bdr;
            if (active) {
                if (Team::IsRed(team)) {
                    bg  = ImVec4(0.25f, 0.06f, 0.06f, 1.f);
                    tx  = ImVec4(1.f, 0.42f, 0.42f, 1.f);
                    hov = ImVec4(0.30f, 0.10f, 0.10f, 1.f);
                    bdr = ImVec4(1.f, 0.42f, 0.42f, 0.85f);
                } else {
                    bg  = ImVec4(0.05f, 0.12f, 0.25f, 1.f);
                    tx  = ImVec4(0.29f, 0.78f, 1.f, 1.f);
                    hov = ImVec4(0.08f, 0.16f, 0.30f, 1.f);
                    bdr = ImVec4(0.29f, 0.78f, 1.f, 0.85f);
                }
            } else {
                bg  = ImVec4(1.f, 1.f, 1.f, 0.05f);
                tx  = ImVec4(0.60f, 0.64f, 0.69f, 1.f);
                hov = ImVec4(1.f, 1.f, 1.f, 0.12f);
                bdr = ImVec4(1.f, 1.f, 1.f, 0.08f);
            }
            ImGui::PushStyleColor(ImGuiCol_Button, bg);
            ImGui::PushStyleColor(ImGuiCol_Text, tx);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                ImVec4(bg.x * 0.85f, bg.y * 0.85f, bg.z * 0.85f, 1.f));
            ImGui::PushStyleColor(ImGuiCol_Border, bdr);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(6, 3));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
            bool clicked = ImGui::Button(label);
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(5);
            return clicked;
        };

        // Master switch for the overlay itself; the filters below stay editable
        // while it is off so a setup can be prepared before switching on.
        ImGui::Checkbox("Show Skill Lasers", &m_showSkillLasers);

        // Player overrides set from the party windows' context menu. They win over everything
        // below, so say so where the filters are edited.
        if (m_laserSoloActive)
        {
            std::string who;
            for (int id : m_laserSoloAgents)
            {
                auto sit = m_replayCtx.agents.find(id);
                if (sit == m_replayCtx.agents.end()) continue;
                who += std::string(who.empty() ? "" : ", ") +
                       (sit->second.playerName.empty() ? sit->second.categoryName : sit->second.playerName);
            }
            ImGui::TextColored(ImVec4(1.f, 0.84f, 0.39f, 1.f), "Showing only: %s",
                               who.empty() ? "nobody" : who.c_str());
            ImGui::SameLine();
            if (ImGui::SmallButton("Restore##LaserSolo"))
            {
                m_laserSoloActive = false;
                m_laserSoloAgents.clear();
            }
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Back to the selection below (set from the party menu's \"Show only\")");
        }
        if (!m_laserForcedAgents.empty())
        {
            ImGui::TextDisabled("%d player(s) forced on from the party menu", (int)m_laserForcedAgents.size());
            ImGui::SameLine();
            if (ImGui::SmallButton("Clear##LaserForced"))
                m_laserForcedAgents.clear();
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("Those players follow the filters below again");
        }

        ImGui::Separator();

        // --- Professions ---
        ImGui::TextDisabled("Professions");
        if (LaserPill("None##LaserProf", false))
            for (int i = 0; i < kLaserProfCount; ++i) m_laserProf[i] = false;
        ImGui::SameLine();
        if (LaserPill("All##LaserProf", false))
            for (int i = 0; i < kLaserProfCount; ++i) m_laserProf[i] = true;

        ID3D11Device* dev = m_deviceResources->GetD3DDevice();
        const float iconSz = 16.f;

        // Profession toggle drawn as the game's own profession icon. Active
        // keeps the gold frame used by the pills; inactive dims the art so the
        // row still reads as a set of toggles. Falls back to the abbreviation
        // pill when the icon texture is unavailable.
        const float profBtnSz = ImGui::GetTextLineHeight() + 4.f;
        auto ProfIconToggle = [&](int p) -> bool
        {
            const bool  active  = m_laserProf[p];
            ImTextureID profTex = (p > 0) ? LoadProfIcon(dev, p) : nullptr;
            if (!profTex)
                return LaserPill(LaserProfAbbrev(p), active);

            ImVec4 bg  = active ? ImVec4(0.18f, 0.14f, 0.05f, 1.f)
                                : ImVec4(1.f, 1.f, 1.f, 0.05f);
            ImVec4 bdr = active ? ImVec4(1.f, 0.84f, 0.39f, 0.85f)
                                : ImVec4(1.f, 1.f, 1.f, 0.08f);
            ImVec4 tint = active ? ImVec4(1.f, 1.f, 1.f, 1.f)
                                 : ImVec4(1.f, 1.f, 1.f, 0.32f);

            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1.f, 1.f, 1.f, 0.12f));
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1.f, 1.f, 1.f, 0.18f));
            ImGui::PushStyleColor(ImGuiCol_Border, bdr);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3, 3));
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
            bool clicked = ImGui::ImageButton("##prof", profTex,
                                              ImVec2(profBtnSz, profBtnSz),
                                              ImVec2(0, 0), ImVec2(1, 1), bg, tint);
            ImGui::PopStyleVar(3);
            ImGui::PopStyleColor(4);
            return clicked;
        };

        // Ids 1..10 in two rows of five, then the catch-all slot 0.
        for (int p = 1; p < kLaserProfCount; ++p)
        {
            if (p != 1 && p != 6) ImGui::SameLine(0.f, 3.f);

            ImGui::PushID(1000 + p);
            if (ProfIconToggle(p))
                m_laserProf[p] = !m_laserProf[p];
            if (ImGui::IsItemHovered())
                ImGui::SetTooltip("%s", LaserProfName(p));
            ImGui::PopID();
        }

        ImGui::PushID(1000);
        if (LaserPill("Other", m_laserProf[0]))
            m_laserProf[0] = !m_laserProf[0];
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Casters with no known profession (NPCs, henchmen)");
        ImGui::PopID();

        ImGui::Separator();

        // --- Teams ---
        ImGui::TextDisabled("Teams");
        if (TeamPill("Red##Laser", m_laserShowRed, Team::Red))
            m_laserShowRed = !m_laserShowRed;
        ImGui::SameLine();
        if (TeamPill("Blue##Laser", m_laserShowBlue, Team::Blue))
            m_laserShowBlue = !m_laserShowBlue;

        ImGui::TextDisabled("Colours");
        if (LaserPill("Ally / Enemy##LaserCol", !m_laserTeamColors))
            m_laserTeamColors = false;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Green = skill on an ally, red = skill on an enemy");
        ImGui::SameLine();
        if (LaserPill("Team##LaserCol", m_laserTeamColors))
            m_laserTeamColors = true;
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("Each laser takes its caster's team colour (red / blue)");

        ImGui::Separator();

        // --- Individual casters ---
        if (ImGui::SmallButton("Show All##Lasers"))
            m_laserHiddenAgents.clear();
        ImGui::SameLine();
        if (ImGui::SmallButton("Hide All##Lasers"))
        {
            for (int id : m_playerIds)
                m_laserHiddenAgents.insert(id);
            m_laserForcedAgents.clear();
        }

        auto DrawTeamLasers = [&](const char* header, const std::vector<int>& ids,
                                  bool teamEnabled)
        {
            if (!teamEnabled) ImGui::BeginDisabled();
            if (ImGui::TreeNodeEx(header, ImGuiTreeNodeFlags_DefaultOpen))
            {
                for (int id : ids)
                {
                    auto it = m_replayCtx.agents.find(id);
                    if (it == m_replayCtx.agents.end()) continue;
                    const auto& ard = it->second;

                    const bool forced = m_laserForcedAgents.count(id) > 0;
                    bool visible = forced || !m_laserHiddenAgents.count(id);

                    ImTextureID profTex = (ard.primaryProf > 0)
                        ? LoadProfIcon(dev, ard.primaryProf) : nullptr;
                    if (profTex)
                    {
                        ImGui::Image(profTex, ImVec2(iconSz, iconSz));
                        ImGui::SameLine(0, 4);
                    }

                    if (ImGui::Checkbox(("##laser_" + std::to_string(id)).c_str(), &visible))
                    {
                        m_laserForcedAgents.erase(id);
                        if (visible)
                            m_laserHiddenAgents.erase(id);
                        else
                            m_laserHiddenAgents.insert(id);
                    }
                    if (forced && ImGui::IsItemHovered())
                        ImGui::SetTooltip("Forced on from the party menu: shown whatever the filters above say");
                    ImGui::SameLine(0, 4);

                    // Greyed out when the profession filter already hides this
                    // caster, so the checkbox state is not misread as "showing".
                    int prof = (ard.primaryProf > 0 && ard.primaryProf < kLaserProfCount)
                                 ? ard.primaryProf : 0;
                    std::string label = ard.playerName.empty()
                        ? ard.categoryName : ard.playerName;
                    if (!m_laserProf[prof])
                        ImGui::TextDisabled("%s", label.c_str());
                    else
                        ImGui::TextUnformatted(label.c_str());
                }
                ImGui::TreePop();
            }
            if (!teamEnabled) ImGui::EndDisabled();
        };

        // Side by side: two eight-player rosters stacked would make the panel
        // taller than most screens.
        if (ImGui::BeginTable("##LaserTeams", 2,
                              ImGuiTableFlags_SizingFixedFit |
                              ImGuiTableFlags_BordersInnerV |
                              ImGuiTableFlags_NoSavedSettings))
        {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            DrawTeamLasers("Blue Team", m_team1PlayerIds, m_laserShowBlue);
            ImGui::TableSetColumnIndex(1);
            DrawTeamLasers("Red Team",  m_team2PlayerIds, m_laserShowRed);
            ImGui::EndTable();
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
}


// The game's cast bar (Gw.exe UiCtlProgress, fill mesh 0x8871f0, paint 0x8898a0):
// - the 256x16 fill texture SLIDES, it is never stretched: square texels, its bright tip
//   (texels 180..186) sits at P = x0 + (W - tip) * progress, and the texels after the tip (opaque
//   black) are the empty part. Column 0 pads the left, column 255 the right.
// - the previous fill is drawn on top while it fades (0.3 s colour cross-fade);
// - the interrupt glow (205423): a 32x32 nine-slice round (x0-3, y0-3, x1+4, y1+2). The game
//   also draws its border art (205424) and a yellow "skill fired" glow (205425) on that rect;
//   the replay leaves both out by choice.
void ReplayWindow::DrawGameCastBar(ImDrawList* dl, ImVec2 barMin, ImVec2 barMax,
                                   const AgentReplayData::SkillVisual& sv)
{
    using Skin = AgentReplayData::CastBarSkin;
    const float w = barMax.x - barMin.x;
    const float h = barMax.y - barMin.y;
    if (w <= 0.f || h <= 0.f || sv.alpha <= 0.f) return;

    ID3D11Device* dev = m_deviceResources->GetD3DDevice();
    auto fillTex = [&](Skin skin) -> ImTextureID {
        switch (skin) {
        case Skin::Casting:     return LoadGameUITexture(dev, "Castbar\\ui_castbar.png");
        case Skin::Executed:    return LoadGameUITexture(dev, "Castbar\\ui_castbar_yellow.png");
        case Skin::Interrupted: return LoadGameUITexture(dev, "Castbar\\ui_castbar_purple.png");
        case Skin::Cancelled:   return LoadGameUITexture(dev, "Castbar\\ui_castbar_red.png");
        default:                return nullptr;
        }
    };
    auto alphaCol = [](float a) { return IM_COL32(255, 255, 255, (int)(std::clamp(a, 0.f, 1.f) * 255.f)); };

    const float s    = h / 16.f;   // texel -> pixel
    const float tipX = std::floor(barMin.x + (w - 6.f * s) * std::clamp(sv.progress, 0.f, 1.f));
    const float texL = tipX - 180.f * s;
    const float texR = texL + 256.f * s;
    auto drawFill = [&](ImTextureID tex, float a) {
        if (!tex || a <= 0.f) return;
        const ImU32 col = alphaCol(a);
        dl->PushClipRect(barMin, barMax, true);
        if (texL > barMin.x)
            dl->AddImage(tex, barMin, ImVec2(texL, barMax.y),
                         ImVec2(0.5f / 256.f, 0.f), ImVec2(0.5f / 256.f, 1.f), col);
        dl->AddImage(tex, ImVec2(texL, barMin.y), ImVec2(texR, barMax.y),
                     ImVec2(0.f, 0.f), ImVec2(1.f, 1.f), col);
        if (texR < barMax.x)
            dl->AddImage(tex, ImVec2(texR, barMin.y), barMax,
                         ImVec2(255.5f / 256.f, 0.f), ImVec2(255.5f / 256.f, 1.f), col);
        dl->PopClipRect();
    };
    drawFill(fillTex(sv.skin), sv.alpha);
    drawFill(fillTex(sv.prevSkin), sv.alpha * sv.prevSkinAlpha);

    const ImVec2 r0(barMin.x - 3.f * s, barMin.y - 3.f * s);
    const ImVec2 r1(barMax.x + 4.f * s, barMax.y + 2.f * s);
    auto nineSlice = [&](ImTextureID tex, float a) {
        if (!tex || a <= 0.f) return;
        const float c = std::min({ 16.f * s, (r1.x - r0.x) * 0.5f, (r1.y - r0.y) * 0.5f });
        const float xs[4] = { r0.x, r0.x + c, r1.x - c, r1.x };
        const float ys[4] = { r0.y, r0.y + c, r1.y - c, r1.y };
        const float uv[4] = { 0.f, 0.5f, 0.5f, 1.f };
        const ImU32 col = alphaCol(a);
        for (int j = 0; j < 3; j++)
            for (int i = 0; i < 3; i++)
                if (xs[i + 1] > xs[i] && ys[j + 1] > ys[j])
                    dl->AddImage(tex, ImVec2(xs[i], ys[j]), ImVec2(xs[i + 1], ys[j + 1]),
                                 ImVec2(uv[i], uv[j]), ImVec2(uv[i + 1], uv[j + 1]), col);
    };
    if (sv.flashPurple)
        nineSlice(LoadGameUITexture(dev, "Castbar\\ui_castbar_flash_purple.png"), sv.alpha * sv.flash);
}


void ReplayWindow::EnsureSkillIconIndex()
{
    if (m_skillIconIndexBuilt) return;
    m_skillIconIndexBuilt = true;

    // Primary folder: Textures/Skill_Icons/ with "[ID] - Name.jpg" naming
    auto folder = GetSkillIconsBasePath();
    if (std::filesystem::exists(folder))
    {
        for (const auto& entry : std::filesystem::directory_iterator(folder))
        {
            if (!entry.is_regular_file()) continue;
            const std::string name = entry.path().filename().string();
            if (name.size() < 4 || name[0] != '[') continue;
            size_t closeBracket = name.find(']', 1);
            if (closeBracket == std::string::npos) continue;
            int skillId = 0;
            try { skillId = std::stoi(name.substr(1, closeBracket - 1)); }
            catch (...) { continue; }
            m_skillIconIndex[skillId] = entry.path().string();
        }
    }

    // Fallback folder: Textures/skills/ with "{id}.jpg" naming
    wchar_t exeBuf[MAX_PATH];
    GetModuleFileNameW(nullptr, exeBuf, MAX_PATH);
    auto exeDir = std::filesystem::path(exeBuf).parent_path();
    for (auto dir = exeDir; ; dir = dir.parent_path())
    {
        auto alt = dir / "Textures" / "skills";
        if (std::filesystem::exists(alt))
        {
            for (const auto& entry : std::filesystem::directory_iterator(alt))
            {
                if (!entry.is_regular_file()) continue;
                auto stem = entry.path().stem().string();
                int skillId = 0;
                try { skillId = std::stoi(stem); }
                catch (...) { continue; }
                if (m_skillIconIndex.find(skillId) == m_skillIconIndex.end())
                    m_skillIconIndex[skillId] = entry.path().string();
            }
            break;
        }
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
    }

    // The two map hazards are no player skill; their pictures sit beside the NPC icons.
    const auto npcFolder = folder.parent_path() / "NPC";
    const std::pair<int, const char*> hazards[] = {
        { DamageAttribution::kSpikedCoral, "Spiked_Coral.jpg" },
        { DamageAttribution::kAcidTrap,    "Acid_Trap.jpg" },
    };
    for (const auto& [skillId, file] : hazards)
        if (m_skillIconIndex.find(skillId) == m_skillIconIndex.end() && std::filesystem::exists(npcFolder / file))
            m_skillIconIndex[skillId] = (npcFolder / file).string();
    // Minion Apocalypse's hits show the PvP flux icon the focus HUD's flux slot draws.
    if (m_skillIconIndex.find(DamageAttribution::kMinionApocalypse) == m_skillIconIndex.end() &&
        std::filesystem::exists(folder / "PvP_Flair.png"))
        m_skillIconIndex[DamageAttribution::kMinionApocalypse] = (folder / "PvP_Flair.png").string();
    // [GIFT] So do the Gift of Battle's effect and its heals: the skill ships no icon of its own.
    if (m_skillIconIndex.find(kGiftOfBattleSkillId) == m_skillIconIndex.end() &&
        std::filesystem::exists(folder / "PvP_Flair.png"))
        m_skillIconIndex[kGiftOfBattleSkillId] = (folder / "PvP_Flair.png").string();
}


// ---------------------------------------------------------------------------
// Name Filter — per-agent name visibility toggles
// ---------------------------------------------------------------------------

void ReplayWindow::DrawNameFilterPanel()
{
    if (!m_showNameFilterPanel || !m_agentsClassified) return;

    ImGuiIO& io = ImGui::GetIO();
    float vpW = io.DisplaySize.x;
    float vpH = io.DisplaySize.y;

    ImGui::SetNextWindowSizeConstraints(ImVec2(220.f, 140.f), ImVec2(vpW, vpH));
    if (m_panelLayout.HasSavedSize("agent_names"))
        m_panelLayout.ApplySize("agent_names");
    else
        ImGui::SetNextWindowSize(ImVec2(260.f, 380.f), ImGuiCond_FirstUseEver);
    m_panelLayout.ApplyPosition("agent_names");

    ImGui::PushStyleColor(ImGuiCol_WindowBg,             ImVec4(0.055f, 0.063f, 0.078f, 0.94f));
    ImGui::PushStyleColor(ImGuiCol_TitleBg,              ImVec4(0.07f, 0.08f, 0.10f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive,        ImVec4(0.10f, 0.09f, 0.06f, 1.f));
    ImGui::PushStyleColor(ImGuiCol_Border,               ImVec4(0.16f, 0.12f, 0.06f, 0.85f));
    ImGui::PushStyleColor(ImGuiCol_CheckMark,            ImVec4(0.90f, 0.76f, 0.30f, 1.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,    6.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,  1.f);

    if (!ImGui::Begin("Agent Names", &m_showNameFilterPanel))
    {
        m_panelLayout.TrackWindow("agent_names");
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(5);
        return;
    }

    m_panelLayout.TrackWindow("agent_names");

    {
        ImVec2 pos = ImGui::GetWindowPos();
        ImVec2 sz  = ImGui::GetWindowSize();
        float cx = std::clamp(pos.x, 0.f, std::max(0.f, vpW - sz.x));
        float cy = std::clamp(pos.y, 0.f, std::max(0.f, vpH - sz.y));
        if (cx != pos.x || cy != pos.y)
            ImGui::SetWindowPos(ImVec2(cx, cy));
    }

    // Master toggle
    ImGui::Checkbox("Show Names", &m_show3DLabels);
    ImGui::Separator();

    // Per-player filter (only meaningful when names are on)
    bool dimmed = !m_show3DLabels;
    if (dimmed)
        ImGui::BeginDisabled();

    // Show All / Hide All
    if (ImGui::SmallButton("Show All"))
        m_hiddenNameAgents.clear();
    ImGui::SameLine();
    if (ImGui::SmallButton("Hide All"))
    {
        for (int id : m_playerIds)
            m_hiddenNameAgents.insert(id);
    }

    ID3D11Device* dev = m_deviceResources->GetD3DDevice();
    const float iconSz = 16.f;

    auto DrawTeam = [&](const char* header, const std::vector<int>& ids)
    {
        if (ImGui::TreeNodeEx(header, ImGuiTreeNodeFlags_DefaultOpen))
        {
            for (int id : ids)
            {
                auto it = m_replayCtx.agents.find(id);
                if (it == m_replayCtx.agents.end()) continue;
                const auto& ard = it->second;

                bool visible = !m_hiddenNameAgents.count(id);

                ImTextureID profTex = (ard.primaryProf > 0)
                    ? LoadProfIcon(dev, ard.primaryProf) : nullptr;
                if (profTex)
                {
                    ImGui::Image(profTex, ImVec2(iconSz, iconSz));
                    ImGui::SameLine(0, 4);
                }

                if (ImGui::Checkbox(("##name_" + std::to_string(id)).c_str(), &visible))
                {
                    if (visible)
                        m_hiddenNameAgents.erase(id);
                    else
                        m_hiddenNameAgents.insert(id);
                }
                ImGui::SameLine(0, 4);
                std::string label = ard.playerName.empty()
                    ? ard.categoryName : ard.playerName;
                ImGui::TextUnformatted(label.c_str());
            }
            ImGui::TreePop();
        }
    };

    DrawTeam("Team 1", m_team1PlayerIds);
    DrawTeam("Team 2", m_team2PlayerIds);

    if (dimmed)
        ImGui::EndDisabled();

    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(5);
}
