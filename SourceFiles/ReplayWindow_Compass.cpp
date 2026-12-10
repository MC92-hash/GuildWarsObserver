#include "pch.h"
#include "ReplayWindow.h"
#include "ReplayWindow_Internal.h"
#include "ReplayWindow_Compass.h"
#include "DATManager.h"
#include "RunLog.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <format>
#include <iterator>

// -------------------------------------------------------------------------------------------------
// GW'S COMPASS. Read statically from Gw.exe (2026-11-04 client, Ui\Game\Compass\*.cpp, 0x8BA3F0..0x8C4900):
//   model     CompassModel (0x8C0820) builds one material of three DAT textures: 143016 (the fixed frame:
//             pewter bezel, the notch at the top, the pale disc in the middle), 143015 (the ring with N, E, S
//             and W) and 143017 (the glass: mid grey, a modulating shade). All three are 256 x 256 uncompressed
//             DDS (A4R4G4B4, A4R4G4B4, A8R8G8B8 for 143017 as an ATEX). The ring turns, the frame does not.
//   scale     CompassCanvas maps a world offset with (d * 0.40625) / 4500 (doubles 0xBA3948 and 0xBA3958;
//             their quotient 11076.92 at 0xBA3960 is the inverse): 4500 units reach 0.40625 of the model's
//             side, 104 of its 256 texels, which is the bezel's inner edge. The pale disc in 143016 is
//             about 22.5 texels across the radius, ~970 units: the aggro (earshot) circle is part of the art.
//   ground    CompassMap (0x8C0BB0..0x8C1A30) streams a 128 x 128 DXT1 texture round the player at 96 world
//             units a texel (0x94CD28), local texel (x - minX, maxY - y) / 96 from the map's bounds (0x7087F0,
//             the map file's own). Its source, in this order (0x8C13E0): the map's own image (area record
//             +0x68, a DAT file, repeated across the map: texel modulo its size); else the map's rectangle on
//             its continent's world map (area +0x48..+0x54, continent +0x04; tiles of 512 x 512 from the
//             world's file list, 0x5A75D0); outside the map, a missing tile or neither, the tiled 64 x 64
//             texture 9153 (0x8C0D90, "dirt"). The tables are CompassMapData.h. The area record always
//             exists: 0x5A6770 indexes a static table of 0x382 records and asserts on a larger id, so "no
//             record" never reaches the compass; a record without an image and with an empty rectangle
//             (x0 == x1, 0x8C16E5; the rectangle is +0x48..+0x54, or +0x58..+0x64 when the context flag
//             0x84C260 is set) is filled with 9153 (0x8C184D -> 0x8C0D90), as is an image that fails to load
//             (0x8C14D6). The DEV Test Arena (map 2: continent 3, both rectangles 0, image 0) is such a map:
//             the game shows 9153 there. It cannot be entered in the game, so the live window shows the map
//             itself instead: its top-down render (BakeLiveCompassGroundFromMap), at the same 96 units a
//             texel, 9153 outside the map. Maps with compass art keep the game's method; a replay keeps the
//             game's 9153 on a map without it.
//   markers   CompassTarget.cpp: one quad per agent from the atlas 50465 (cells of 16 x 15.5 texels: dot
//             left, triangle right, 0x8C35A0), centred on the agent and reaching s = side x 6 / 256 EACH WAY
//             (0x8C35D9: the quad is pos - s .. pos + s, so 12 / 256 of the side across). The colour is AvChar
//             0x7F3F00 (0x7DD6E0), halved for the dimmed kinds. Seven passes, later on top (0x8C4530 with the
//             agent masks of AvChar 0x7FA8F0): dead foes (dimmed dot), dead players, dead allies (dimmed dot),
//             living spirits / minions / NPCs (triangle), living foes, living players not allied, living allies
//             (dot); nothing beyond 4500 units (0x8C3936: 0.40625 squared). The player is a dot at the centre
//             like any ally (the turned arrow 158487 / 23867 at 0x8C3E80 is only for the observer preference
//             0x5C). The target gets the outline 50466 of its own shape, 3 s across (side x 18 / 256,
//             0x8C37BC), tinted 0xFFFFFF00 (0x8C3291).
//   colour    AvChar 0x7F3F00 in an explorable instance (0x108B094 != 0). Branch 0x7F3FB8: on a map whose area
//             record has the team-colour flag (+0x10 & 0x40000, the static table 0x96CF48; every GvG map, the
//             list kTeamColourMaps below), an agent with team 1..7 takes its team's colour from the table at
//             0xBF77CC (ARGB): 1 0xFF0000FF (blue), 2 0xFFFF0000 (red), 3 0xFFFFFF00, 4 0xFF00FFFF,
//             5 0xFFFF00FF, 6 0xFF00FF00, 7 0xFF606060; dead, each channel becomes (c * 192) >> 8 (75 %), and
//             the compass's dimmed passes halve it again. Team 0, or a map without the flag: dead 0xFFA0A0A0,
//             allegiance 3 (foe) 0xFFFF0000, allegiance 6 (NPC / minipet) 0xFFA0FF00, everyone else 0xFF00FF00.
//   rotation  the preference LockCompassRotation (off by default: the compass turns with the camera).
//   clicks    a click on the compass is a ping / flag order in the game; not done here.
// ASSUMED: the glass drawn as a black / white overlay of its modulation; the ground's filtering (bilinear).
// In the replay: the compass of the followed player (allegiance = the same team as that player or not),
// at the camera's yaw; spirits and minions only while the replay shows them, a dead NPC while its
// recording lasts.
// -------------------------------------------------------------------------------------------------

namespace
{
// The maps with the team-colour flag 0x40000 (area record +0x10, the static table 0x96CF48), ascending.
constexpr uint16_t kTeamColourMaps[] = {
    1, 2, 65, 74, 75, 76, 78, 79, 80, 83, 84, 85, 86, 126, 127, 149, 150, 167, 168, 170, 171, 172, 173, 174, 175,
    180, 181, 182, 183, 184, 185, 188, 189, 208, 221, 223, 228, 229, 231, 243, 253, 281, 282, 293, 294, 295, 296,
    299, 300, 308, 309, 310, 311, 312, 314, 318, 319, 320, 321, 322, 328, 329, 330, 331, 332, 333, 334, 335, 336,
    337, 338, 339, 340, 341, 342, 343, 352, 353, 354, 355, 356, 357, 358, 365, 366, 368, 467, 497, 504, 533, 534,
    535, 536, 541, 542, 547, 549, 550, 551, 552, 593, 594, 595, 596, 597, 598, 599, 600, 709, 712, 713, 714, 721,
    722, 723, 724, 725, 784, 785, 786, 787, 796, 823, 824, 825, 826, 827, 828, 829, 830, 831, 832, 833, 834, 835,
    836, 855,
};

bool IsTeamColourMap(int mapId)
{
    return mapId > 0 && std::binary_search(std::begin(kTeamColourMaps), std::end(kTeamColourMaps), static_cast<uint16_t>(mapId));
}

// 0xBF77CC: the team colours of teams 1..7, ARGB.
constexpr uint32_t kTeamColoursArgb[8] = {0, 0xFF0000FFu, 0xFFFF0000u, 0xFFFFFF00u, 0xFF00FFFFu, 0xFFFF00FFu, 0xFF00FF00u, 0xFF606060u};

ImU32 ArgbToImCol(uint32_t argb)
{
    return IM_COL32((argb >> 16) & 0xFF, (argb >> 8) & 0xFF, argb & 0xFF, (argb >> 24) & 0xFF);
}
} // namespace

bool CompassDatImage(DATManager* dat, const std::unordered_map<int, std::vector<int>>* index, uint32_t fileId, DatTexture& out)
{
    if (!dat || !index || !fileId) return false;
    const auto it = index->find(static_cast<int>(fileId));
    if (it == index->end()) return false;
    for (const int mft : it->second)
    {
        const auto bytes = dat->read_file_cached(static_cast<uint32_t>(mft));
        if (!bytes || bytes->size() < 16) continue;
        std::vector<uint8_t> copy(*bytes);   // the decoder writes to what it is given; the bytes are the cache's
        DatTexture t = ProcessImageFile(copy.data(), static_cast<int>(copy.size()));
        if (t.width > 0 && t.height > 0 && t.rgba_data.size() >= size_t(t.width) * size_t(t.height))
        {
            out = std::move(t);
            return true;
        }
    }
    return false;
}

const CompassMapData::Map* CompassMapRecord(int mapId)
{
    for (const auto& m : CompassMapData::kMaps)
        if (m.mapId == mapId) return &m;
    return nullptr;
}

bool BakeCompassGround(DATManager* dat, const std::unordered_map<int, std::vector<int>>* index, int mapId, float minX, float minY,
                       float maxX, float maxY, std::vector<uint32_t>& bgra, int& w, int& h, int& pad, std::string& source)
{
    DatTexture dirt;
    if (!CompassDatImage(dat, index, 9153, dirt)) return false;
    const int mapW = static_cast<int>(std::ceil((maxX - minX) / 96.f));
    const int mapH = static_cast<int>(std::ceil((maxY - minY) / 96.f));
    if (mapW <= 0 || mapH <= 0 || mapW > 4096 || mapH > 4096) return false;
    pad = 50;
    w = mapW + 2 * pad;
    h = mapH + 2 * pad;
    bgra.assign(size_t(w) * size_t(h), 0);

    const CompassMapData::Map* rec = CompassMapRecord(mapId);
    DatTexture own;
    const bool hasOwn = rec && rec->image && CompassDatImage(dat, index, rec->image, own);
    const bool hasRect = !hasOwn && rec && rec->x1 > rec->x0 && rec->y1 > rec->y0;
    const CompassMapData::World* world = nullptr;
    if (hasRect)
        for (const auto& wd : CompassMapData::kWorlds)
            if (wd.id == rec->continent) world = &wd;
    std::unordered_map<uint32_t, DatTexture> tiles;
    int tilesUsed = 0, tilesMissing = 0;
    auto tileTexel = [&](int wx, int wy, uint32_t& px) {
        if (!world || wx < 0 || wy < 0) return false;
        const int cx = wx >> 9, cy = wy >> 9;
        if (cx >= world->chunksX || cy >= world->chunksY) return false;
        const uint32_t id = CompassMapData::kTiles[world->first + cy * world->chunksX + cx];
        if (!id) return false;
        auto it = tiles.find(id);
        if (it == tiles.end())
        {
            DatTexture t;
            if (CompassDatImage(dat, index, id, t) && t.width == 512 && t.height == 512) ++tilesUsed;
            else { t = DatTexture{}; ++tilesMissing; }
            it = tiles.emplace(id, std::move(t)).first;
        }
        if (it->second.width != 512) return false;
        std::memcpy(&px, &it->second.rgba_data[size_t(wy & 511) * 512 + size_t(wx & 511)], 4);
        return true;
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            const int tx = x - pad, ty = y - pad;
            uint32_t px = 0;
            bool done = false;
            if (tx >= 0 && ty >= 0 && tx < mapW && ty < mapH)
            {
                if (hasOwn)
                {
                    std::memcpy(&px, &own.rgba_data[size_t(ty % own.height) * size_t(own.width) + size_t(tx % own.width)], 4);
                    done = true;
                }
                else if (hasRect)
                    done = tileTexel(rec->x0 + tx, rec->y0 + ty, px);
            }
            if (!done)
                std::memcpy(&px, &dirt.rgba_data[size_t(((ty % dirt.height) + dirt.height) % dirt.height) * size_t(dirt.width) +
                                                 size_t(((tx % dirt.width) + dirt.width) % dirt.width)], 4);
            bgra[size_t(y) * size_t(w) + size_t(x)] = px | 0xFF000000u;   // DXT1: opaque
        }
    if (hasOwn)
        source = std::format("own image {} ({}x{}, repeated), 9153 outside", rec->image, own.width, own.height);
    else if (hasRect)
        source = std::format("world map {} rect ({}, {})-({}, {}), {} tile(s) read, {} missing, 9153 outside", rec->continent, rec->x0,
                             rec->y0, rec->x1, rec->y1, tilesUsed, tilesMissing);
    else
        source = "9153 tiled (the map has no compass image and no world-map rectangle)";
    return true;
}

bool ReplayWindow::EnsureCompassGround(const char* who, bool keepBase, std::vector<uint32_t>* baked)
{
    if (!m_compassGround) m_compassGround = std::make_shared<CompassGround>();
    CompassGround& ground = *m_compassGround;
    if (ground.tried || !m_deviceResources || !m_mapRenderer || !m_mapRenderer->GetTerrain()) return false;
    ground.tried = true;
    const auto& b = m_mapRenderer->GetTerrain()->m_bounds;
    std::vector<uint32_t> bgra;
    if (BakeCompassGround(m_datManager, m_hashIndex, m_replayCtx.mapId, b.map_min_x, b.map_min_z, b.map_max_x, b.map_max_z, bgra,
                          ground.w, ground.h, ground.pad, ground.source))
    {
        ground.minX = b.map_min_x;
        ground.maxY = b.map_max_z;
        // No compass art (the table leaves such maps out): the caller may rebake it from the map's render.
        ground.fromMap = keepBase && CompassMapRecord(m_replayCtx.mapId) == nullptr;
        if (ground.fromMap) ground.base = bgra;
        D3D11_TEXTURE2D_DESC td{};
        td.Width = static_cast<UINT>(ground.w);
        td.Height = static_cast<UINT>(ground.h);
        td.MipLevels = td.ArraySize = td.SampleDesc.Count = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA init{bgra.data(), static_cast<UINT>(ground.w) * 4, 0};
        ID3D11Device* dev = m_deviceResources->GetD3DDevice();
        ComPtr<ID3D11Texture2D> tex;
        if (FAILED(dev->CreateTexture2D(&td, &init, &tex)) || FAILED(dev->CreateShaderResourceView(tex.Get(), nullptr, &ground.srv)))
            ground.srv.Reset();
        if (baked) *baked = std::move(bgra);
    }
    RunLog::Line("%s: compass ground for map %d: %s%s", who, m_replayCtx.mapId, ground.source.c_str(), ground.srv ? "" : " (NOT made)");
    return true;
}

void ReplayWindow::DrawCompass(const CompassView& v)
{
    if (!m_deviceResources || !v.dl || !v.place || !v.style) return;
    ID3D11Device* dev = m_deviceResources->GetD3DDevice();
    ImTextureID texFrame = LoadGameUITexture(dev, "Compass\\ui_compass_frame.png");
    ImTextureID texRing = LoadGameUITexture(dev, "Compass\\ui_compass_ring.png");
    ImTextureID texGlass = LoadGameUITexture(dev, "Compass\\ui_compass_glass.png");
    ImTextureID texMarks = LoadGameUITexture(dev, "Compass\\ui_compass_markers.png");
    ImTextureID texOutline = LoadGameUITexture(dev, "Compass\\ui_compass_outlines.png");

    const float S = v.side;
    const ImVec2 tl = v.topLeft;
    const ImVec2 c(tl.x + S * 0.5f, tl.y + S * 0.5f);
    const float inner = S * 0.40625f;                 // 4500 units
    const float pxPerUnit = inner / 4500.f;
    ImDrawList* dl = v.dl;

    // The camera's forward as a facing (the chase camera's rule), and the screen axes: a world offset
    // goes up the screen along the forward, right along (sin f, -cos f) (the core's left is (-sin, cos)).
    const float f = std::atan2(-std::cos(v.cameraYaw), -std::sin(v.cameraYaw));
    const float cf = std::cos(f), sf = std::sin(f);
    auto toScreen = [&](float dx, float dy) {
        const float along = dx * cf + dy * sf;
        const float right = dx * sf - dy * cf;
        return ImVec2(c.x + right * pxPerUnit, c.y - along * pxPerUnit);
    };
    // A square image turned by `a` (radians, clockwise on the screen) about `at`.
    auto turned = [&](ImTextureID tex, ImVec2 at, float half, float a, ImVec2 uv0, ImVec2 uv1, ImU32 col) {
        const float ca = std::cos(a), sa = std::sin(a);
        auto pt = [&](float x, float y) { return ImVec2(at.x + x * ca - y * sa, at.y + x * sa + y * ca); };
        dl->AddImageQuad(tex, pt(-half, -half), pt(half, -half), pt(half, half), pt(-half, half), uv0, ImVec2(uv1.x, uv0.y), uv1,
                         ImVec2(uv0.x, uv1.y), col);
    };

    // The ground under everything, clipped to the disc: a fan whose rim samples the baked image at the
    // world point under it (the inverse of toScreen), so it turns and scales with the markers.
    const CompassGround* ground = m_compassGround.get();
    if (ground && ground->srv)
    {
        constexpr int kRim = 96;
        const float texelX = (v.centreX - ground->minX) / 96.f + ground->pad, texelY = (ground->maxY - v.centreY) / 96.f + ground->pad;
        auto uvAt = [&](float rx, float ry) {   // a screen offset from the centre, in pixels
            const float right = rx / pxPerUnit, along = -ry / pxPerUnit;
            const float dx = along * cf + right * sf, dy = along * sf - right * cf;
            return ImVec2((texelX + dx / 96.f) / ground->w, (texelY - dy / 96.f) / ground->h);
        };
        dl->PushTextureID(reinterpret_cast<ImTextureID>(ground->srv.Get()));
        dl->PrimReserve(kRim * 3, kRim + 1);
        const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
        dl->PrimWriteVtx(c, uvAt(0.f, 0.f), IM_COL32_WHITE);
        for (int i = 0; i < kRim; ++i)
        {
            const float a = 6.2831853f * i / kRim;
            const float rx = std::sin(a) * inner, ry = -std::cos(a) * inner;
            dl->PrimWriteVtx(ImVec2(c.x + rx, c.y + ry), uvAt(rx, ry), IM_COL32_WHITE);
        }
        for (int i = 0; i < kRim; ++i)
        {
            dl->PrimWriteIdx(base);
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + i));
            dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + 1 + (i + 1) % kRim));
        }
        dl->PopTextureID();
    }
    else
        dl->AddCircleFilled(c, inner, IM_COL32(0, 0, 0, 140), 64);
    if (texGlass) dl->AddImage(texGlass, tl, ImVec2(tl.x + S, tl.y + S));
    // The ring: its N toward the world's +y. Up the texture is (0, -1) on the screen; +y lands at
    // (-cos f, -sin f), so the ring turns by atan2(-cos f, sin f).
    const float ringAngle = std::atan2(-cf, sf);
    // The frame first: the ring's letter tabs lie over the bezel (drawn under it they are hidden).
    if (texFrame) dl->AddImage(texFrame, tl, ImVec2(tl.x + S, tl.y + S));
    if (texRing) turned(texRing, c, S * 0.5f, ringAngle, ImVec2(0, 0), ImVec2(1, 1), IM_COL32_WHITE);

    const float s = S * 6.f / 256.f;     // the marker's half size (0x8C35D9)
    if (v.report)
        *v.report += std::format("compass time {:.4f} player world ({:.2f}, {:.2f}) side {:.0f} at ({:.0f}, {:.0f}) centre ({:.0f}, {:.0f}) inner {:.2f} px = 4500 units, camera yaw {:.4f} "
                                 "facing {:.4f}, ring {:.2f} deg, textures {}{}{}{}{}; ground {} ({}x{} texels, {}); marker {:.2f} px across, target outline {:.2f} px; ",
                                 m_debugTimeline, v.centreX, v.centreY, S, tl.x, tl.y, c.x, c.y, inner, v.cameraYaw, f, ringAngle * 57.29578f,
                                 texFrame ? "F" : "-", texRing ? "R" : "-", texGlass ? "G" : "-", texMarks ? "M" : "-", texOutline ? "O" : "-",
                                 ground && ground->srv ? "drawn" : "MISSING", ground ? ground->w : 0, ground ? ground->h : 0,
                                 ground ? ground->source : std::string(), 2.f * s, 3.f * s);

    // The seven passes of 0x8C4530, later on top: 0 dead foes, 1 dead players (none apart), 2 dead allies,
    // 3 living spirits (triangles), 4 living foes, 5 living non-allied players (none apart), 6 living allies.
    struct Mark { int id; ImVec2 p; ImU32 col; bool triangle; int pass; bool target; CompassAgentPos at; };
    std::vector<Mark> marks;
    for (const auto& [id, ard] : m_replayCtx.agents)
    {
        if (ard.snapshots.empty()) continue;
        if (ard.type != AgentType::Player && ard.type != AgentType::NPC && ard.type != AgentType::Spirit) continue;
        CompassAgentPos at;
        if (!v.place(id, ard, at)) continue;
        const float dx = at.x - v.centreX, dy = at.y - v.centreY;
        if (dx * dx + dy * dy > 4500.f * 4500.f) continue;
        const CompassMarkStyle st = v.style(ard, at.dead);
        ImU32 col = st.colour;
        int pass = 6;
        if (at.dead) pass = st.foe ? 0 : 2;
        else if (st.spiritKind) pass = 3;
        else if (st.foe) pass = 4;
        if (pass == 0 || pass == 2)   // the dimmed kinds: each channel halved (0x8C35FD)
            col = IM_COL32(((col >> IM_COL32_R_SHIFT) & 0xFF) >> 1, ((col >> IM_COL32_G_SHIFT) & 0xFF) >> 1,
                           ((col >> IM_COL32_B_SHIFT) & 0xFF) >> 1, 0xFF);
        marks.push_back({id, toScreen(dx, dy), col, pass == 3, pass, id == v.targetId, at});
    }
    std::stable_sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return a.pass < b.pass; });
    constexpr float kCellV = 0.484375f;   // 15.5 / 32 (0x9529D4)
    for (const Mark& m : marks)
    {
        const float u0 = m.triangle ? 0.5f : 0.f;
        if (texMarks)
            dl->AddImage(texMarks, ImVec2(m.p.x - s, m.p.y - s), ImVec2(m.p.x + s, m.p.y + s), ImVec2(u0, 0.f), ImVec2(u0 + 0.5f, kCellV), m.col);
        else
            dl->AddCircleFilled(m.p, s * 0.55f, m.col);
    }
    // The target's outline, its own shape, over everything (the separate model 0x84 of CompassTarget).
    for (const Mark& m : marks)
        if (m.target && texOutline)
        {
            const float o = 1.5f * s;
            const float u0 = m.triangle ? 0.5f : 0.f;
            dl->AddImage(texOutline, ImVec2(m.p.x - o, m.p.y - o), ImVec2(m.p.x + o, m.p.y + o), ImVec2(u0, 0.f), ImVec2(u0 + 0.5f, 0.5f),
                         IM_COL32(0xFF, 0xFF, 0x00, 0xFF));
        }
    if (v.report)
        for (const Mark& m : marks)
        {
            const float dx = m.at.x - v.centreX, dy = m.at.y - v.centreY;
            const float ang = std::atan2(m.p.x - c.x, -(m.p.y - c.y)) * 57.29578f;
            const bool foe = m.pass == 0 || m.pass == 4;
            *v.report += std::format("agent {} {}{}{}{} world ({:.2f}, {:.2f}) {:.1f} units -> ({:.2f}, {:.2f}) r {:.2f} px angle {:.3f} deg colour {:08X} "
                                     "pass {} {};",
                                     m.id, m.id == v.centreId ? "player " : "", foe ? "foe" : "ally", m.at.dead ? " dead" : "",
                                     m.target ? " target" : "", m.at.x, m.at.y, std::hypot(dx, dy), m.p.x, m.p.y, std::hypot(m.p.x - c.x, m.p.y - c.y),
                                     ang, ((m.col & 0xFF) << 16) | (m.col & 0xFF00) | ((m.col >> 16) & 0xFF) | 0xFF000000u, m.pass,
                                     m.triangle ? "triangle" : "dot");
        }
}

// The replay's compass: GW's compass round the followed player, at the follow camera's yaw, in a
// borderless window of its own that can be dragged anywhere (its place is kept as the panel "compass").
void ReplayWindow::DrawReplayCompass()
{
    if (!m_showCompass || m_replayCompassOff || !m_deviceResources || m_topViewActive) return;
    if (m_cameraMode != CameraMode::FollowAgent || m_followedAgentId < 0) return;
    const auto cit = m_replayCtx.agents.find(m_followedAgentId);
    if (cit == m_replayCtx.agents.end() || cit->second.type != AgentType::Player || cit->second.snapshots.empty()) return;
    const AgentReplayData& centre = cit->second;
    const float t = m_debugTimeline;
    const InterpolationSettings& is = m_replayCtx.interpSettings;

    // Every agent where the 3D view and the minimap draw it: interpolated, a corpse where it fell.
    float cx = 0.f, cy = 0.f, cz = 0.f;
    InterpolateAgentPosition(centre, t, is, cx, cy, cz);
    EnsureCompassGround("replay", false, nullptr);

    // The model's side on the screen: 256 at 1080 lines (the live window's rule), first placed top right
    // under the ribbon (its expanded height, so it does not cover the compass when it opens).
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const float S = std::round(std::clamp(vp->Size.y * 256.f / 1080.f, 200.f, 340.f));
    constexpr float kRibbonExpandedH = 52.f;
    if (m_panelLayout.HasSavedPosition("compass"))
        m_panelLayout.ApplyPosition("compass");
    else
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - S - 8.f, vp->WorkPos.y + kRibbonExpandedH + 8.f), ImGuiCond_Once);
    ImGui::SetNextWindowSize(ImVec2(S, S), ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize, ImVec2(1.f, 1.f));
    constexpr ImGuiWindowFlags kFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoScrollbar |
                                        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBackground |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (ImGui::Begin("##replay_compass", nullptr, kFlags))
    {
        // Kept on the screen, as the minimap is.
        const ImVec2 disp = ImGui::GetIO().DisplaySize;
        const ImVec2 pos = ImGui::GetWindowPos();
        const float clampX = std::clamp(pos.x, 0.f, std::max(0.f, disp.x - S));
        const float clampY = std::clamp(pos.y, 0.f, std::max(0.f, disp.y - S));
        if (clampX != pos.x || clampY != pos.y) ImGui::SetWindowPos(ImVec2(clampX, clampY));
        m_panelLayout.TrackWindow("compass");

        const int centreTeam = static_cast<int>(centre.teamId);
        const bool teamColours = IsTeamColourMap(m_replayCtx.mapId);
        CompassView v;
        v.dl = ImGui::GetWindowDrawList();
        v.topLeft = ImGui::GetWindowPos();
        v.side = S;
        v.centreId = m_followedAgentId;
        v.centreX = cx;
        v.centreY = cy;
        v.cameraYaw = m_followYaw;
        v.place = [&](int id, const AgentReplayData& ard, CompassAgentPos& at) {
            if (t < ard.snapshots.front().time) return false;   // not in the match yet
            const bool dead = ard.isDeadAtTime(t);
            if (ard.type == AgentType::Spirit)
            {
                // Only the active ones, as the minimap and the party windows show them.
                if (ard.overlapHidden || t > ard.snapshots.back().time || dead) return false;
                const AgentSnapshot* sn = FindSnapshotAtTime(ard, t);
                if (!sn || !sn->is_alive) return false;
            }
            else if (ard.type == AgentType::NPC && IsNpcHiddenWhenDead(ard.modelId))
            {
                if (!ard.isMinionVisibleAtTime(t)) return false;   // a minion: only while it exists
            }
            else if (ard.type == AgentType::NPC && dead && t > ard.snapshots.back().time)
                return false;   // a corpse the recording no longer holds
            if (id == m_followedAgentId)
            {
                at.x = cx;
                at.y = cy;
            }
            else
            {
                float z = 0.f;
                InterpolateAgentPosition(ard, t, is, at.x, at.y, z);
            }
            at.dead = dead;
            return true;
        };
        v.style = [&](const AgentReplayData& ard, bool dead) {
            CompassMarkStyle st;
            const int team = static_cast<int>(ard.teamId);
            st.foe = team != 0 && team != centreTeam;
            st.spiritKind = ard.type == AgentType::Spirit ||
                            (ard.type == AgentType::NPC && (team == 0 || IsNpcHiddenWhenDead(ard.modelId)));
            if (teamColours && team >= 1 && team <= 7)
            {
                uint32_t argb = kTeamColoursArgb[team];
                if (dead)
                    argb = (argb & 0xFF000000u) | (((((argb >> 16) & 0xFF) * 192) >> 8) << 16) |
                           (((((argb >> 8) & 0xFF) * 192) >> 8) << 8) | (((argb & 0xFF) * 192) >> 8);
                st.colour = ArgbToImCol(argb);
            }
            else if (dead)
                st.colour = IM_COL32(0xA0, 0xA0, 0xA0, 0xFF);
            else if (team == 0 && ard.type == AgentType::NPC)
                st.colour = IM_COL32(0xA0, 0xFF, 0x00, 0xFF);
            else if (st.foe)
                st.colour = IM_COL32(0xFF, 0x00, 0x00, 0xFF);
            else
                st.colour = IM_COL32(0x00, 0xFF, 0x00, 0xFF);
            return st;
        };
        DrawCompass(v);

        // Right click: hide it (the ribbon's Compass button brings it back).
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.f, 8.f));
        if (ImGui::BeginPopupContextWindow("##replay_compass_menu"))
        {
            if (ImGui::MenuItem("Hide compass")) m_showCompass = false;
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
}
