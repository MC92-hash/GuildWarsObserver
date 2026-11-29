// =================================================================================================
// THE MAP PAGE  [2026-11-29]
//
// The match's Map page of the new Library, in the Statistics page's design (V48, draw_library_stats.inl):
// the same glass panel over the hall's scene, the same heading (back to the library, the hall, both
// guilds, the facts, Replay match, Builds / Statistics / Map with Map lit), then
//   the body      Blue's roster | the map from above | Red's roster. A roster row under the mouse
//                 rings its player on the map, a marker under the mouse lights its row;
//   the transport play, steps and the clock; Trails / Names, the speed, the counted time, the players;
//   the timeline  the match's health, deaths and captures: drag a range, click to move the playhead.
// No toolbar above the map: the map is as tall as the page allows.
// The map itself is the legacy Map tab's canvas (DrawMapCanvas in draw_replay_browser.cpp: the replay
// minimap's markers), and the interval, the playhead, the speed and the toggles are the state the
// Stats tab and the legacy page share, so a range picked on the Statistics page plays here.
//
// Included by draw_library_stats.inl inside namespace libpage: its colours (v48), heading, switches
// and helpers are used directly. Lengths are CSS pixels through Px; type through T.
// =================================================================================================

static int s_mapHoverFromMap = -1;   // the player under the mouse on the map, last frame (lights a row)

// A box of independent toggles (Trails | Names): the Segmented look, each side lit when on.
static void ToggleGroup(ImDrawList* dl, const char* id, ImVec2 p, const char* const labels[], bool* const values[],
                        const char* const tips[], int n, const Type& t, float padX, float padY, float* widthOut)
{
    const float inner = Px(3);
    float w = 2.0f + inner * (n + 1);
    for (int k = 0; k < n; ++k) w += padX * 2.0f + TextW(t, labels[k]);
    const float h = padY * 2.0f + t.size;
    const ImVec2 box1(p.x + w, p.y + 2.0f + inner * 2.0f + h);
    dl->AddRectFilled(p, box1, v48::ToggleBg, Px(6));
    Outline(dl, p, box1, v48::ToggleLine, Px(6));
    float x = p.x + 1.0f + inner;
    for (int k = 0; k < n; ++k)
    {
        const float bw = padX * 2.0f + TextW(t, labels[k]);
        const ImVec2 q(x, p.y + 1.0f + inner);
        ImGui::SetCursorScreenPos(q);
        ImGui::PushID(id);
        ImGui::PushID(k);
        const bool clicked = ImGui::InvisibleButton("##tog", ImVec2(bw, h));
        const bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        ImGui::PopID();
        bool& on = *values[k];
        if (clicked) on = !on;
        if (hov)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetTooltip("%s: %s", tips[k], on ? "on" : "off");
        }
        if (on) dl->AddRectFilled(q, ImVec2(q.x + bw, q.y + h), v48::ToggleOnBg, Px(5));
        else if (hov) dl->AddRectFilled(q, ImVec2(q.x + bw, q.y + h), v48::HoverBg, Px(5));
        // A small lamp before the label: lit gold when on.
        const float lamp = Px(5);
        const ImVec2 lc(q.x + padX - Px(3), q.y + h * 0.5f);
        dl->AddCircleFilled(lc, lamp * 0.5f, on ? v48::Gold : WithAlpha(v48::ToggleText, 0.45f));
        Text(dl, t, ImVec2(q.x + padX + Px(6), R(q.y + (h - t.size) * 0.5f)), on ? v48::ToggleOnText : hov ? v48::Text : v48::ToggleText, labels[k]);
        x += bw + inner;
    }
    if (widthOut) *widthOut = w;
}

// A row of exclusive choices (the speeds): the Segmented look with n sides. Returns the side clicked.
static int SegmentedN(ImDrawList* dl, const char* id, ImVec2 p, const char* const labels[], int n, int on, const Type& t,
                      float padX, float padY, float* widthOut)
{
    const float inner = Px(3);
    float w = 2.0f + inner * (n + 1);
    for (int k = 0; k < n; ++k) w += padX * 2.0f + TextW(t, labels[k]);
    const float h = padY * 2.0f + t.size;
    const ImVec2 box1(p.x + w, p.y + 2.0f + inner * 2.0f + h);
    dl->AddRectFilled(p, box1, v48::ToggleBg, Px(6));
    Outline(dl, p, box1, v48::ToggleLine, Px(6));
    int clicked = -1;
    float x = p.x + 1.0f + inner;
    for (int k = 0; k < n; ++k)
    {
        const float bw = padX * 2.0f + TextW(t, labels[k]);
        const ImVec2 q(x, p.y + 1.0f + inner);
        ImGui::SetCursorScreenPos(q);
        ImGui::PushID(id);
        ImGui::PushID(k);
        if (ImGui::InvisibleButton("##seg", ImVec2(bw, h))) clicked = k;
        const bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        ImGui::PopID();
        if (hov && k != on) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (k == on) dl->AddRectFilled(q, ImVec2(q.x + bw, q.y + h), v48::ToggleOnBg, Px(5));
        else if (hov) dl->AddRectFilled(q, ImVec2(q.x + bw, q.y + h), v48::HoverBg, Px(5));
        Text(dl, t, ImVec2(q.x + padX, R(q.y + (h - t.size) * 0.5f)), k == on ? v48::ToggleOnText : hov ? v48::Text : v48::ToggleText, labels[k]);
        x += bw + inner;
    }
    if (widthOut) *widthOut = w;
    return clicked;
}

// ─── The counted time and the players, at the transport's right ──────────────────────────────

// Right-aligned on xr: the counted time (a link back to the full match when only a part plays), a
// rule, the players. Returns the width; draws only when `draw`.
static float MapScopeInfo(ImDrawList* dl, int players, bool full, const std::string& scope, float xr, float midY, bool draw)
{
    const Type ts = T(11);
    char who[32];
    snprintf(who, sizeof who, "%d players", players);
    const float whoW = TextW(ts, who), scopeW = TextW(ts, scope.c_str());
    const float w = scopeW + Px(24) + 1.0f + whoW;
    if (!draw) return w;
    float x = xr - whoW;
    Text(dl, ts, ImVec2(R(x), R(midY - LineH(11) * 0.5f)), v48::Scope, who);
    x -= Px(12);
    dl->AddRectFilled(ImVec2(R(x), R(midY - Px(6))), ImVec2(R(x) + 1.0f, R(midY + Px(6))), v48::Rule);
    x -= Px(12) + scopeW;
    const ImVec2 p(R(x), R(midY - LineH(11) * 0.5f - Px(5)));
    ImGui::SetCursorScreenPos(p);
    const bool clicked = ImGui::InvisibleButton("##mp_scope", ImVec2(std::max(1.0f, scopeW), LineH(11) + Px(10)));
    const bool hov = ImGui::IsItemHovered();
    Text(dl, ts, ImVec2(p.x, R(midY - LineH(11) * 0.5f)), hov && !full ? v48::ScopeHover : v48::Scope, scope.c_str());
    if (hov)
    {
        if (!full) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::SetTooltip("%s", full ? "The map plays the whole match. Drag on the timeline to play a part of it."
                                     : "The part of the match the map plays (shared with Statistics).\nClick: back to the full match.");
    }
    if (clicked && !full)
    {
        s_state.scope = Scope_Full;
        s_state.detailIntervalFrom = 0.0f;
        s_state.detailIntervalTo = 1.0f;
    }
    return w;
}

// ─── A roster beside the map ─────────────────────────────────────────────────────────────────

struct MapRosterRow
{
    const PlayerMeta* meta = nullptr;
    std::string name;
    int agent = -1;
    bool dead = false;
};

// A team's players by player number, each with its agent and whether it is dead at the playhead.
static std::vector<MapRosterRow> MapRoster(const MatchMeta& m, const char* partyId, float t)
{
    std::vector<MapRosterRow> rows;
    auto pit = m.parties.find(partyId);
    if (pit == m.parties.end()) return rows;
    std::vector<const PlayerMeta*> sorted;
    for (const auto& p : pit->second.players) sorted.push_back(&p);
    std::sort(sorted.begin(), sorted.end(), [](const PlayerMeta* a, const PlayerMeta* b) { return a->player_number < b->player_number; });
    const int idx = (int)std::floor(t) + s_analysis.gateSeconds;
    for (const PlayerMeta* p : sorted)
    {
        MapRosterRow r;
        r.meta = p;
        r.name = p->encoded_name.empty() ? std::string("(unnamed)") : SanitizePlayerName(p->encoded_name);
        // The track keeps the recorded (encoded) name; the roster shows it sanitised.
        for (const auto& ap : s_analysis.players)
            if (SanitizePlayerName(ap.name) == r.name)
            {
                r.agent = ap.agent;
                if (idx >= 0 && (size_t)idx * 4 + 3 < ap.pos.size()) r.dead = ap.pos[(size_t)idx * 4 + 3] == 1;
                break;
            }
        rows.push_back(std::move(r));
    }
    return rows;
}

static float MapRosterNameW(const MatchMeta& m)
{
    const Type tn = T(13);
    float w = Px(90);
    for (const auto& [id, party] : m.parties)
        for (const auto& p : party.players)
            w = std::max(w, TextW(tn, (p.encoded_name.empty() ? std::string("(unnamed)") : SanitizePlayerName(p.encoded_name)).c_str()));
    return std::min(w, Px(190));
}

constexpr float kMapRowCss = 36.0f, kMapCellCss = 22.0f;
static float MapRosterHeadH() { return LineH(16) + Px(4) + LineH(11) + Px(12); }
static float MapBarW() { return Px(kMapCellCss) * 8.0f + Px(2) * 7.0f; }

// One team: its guild and how many are alive at the playhead, then a row per player - profession,
// name, the bar when `bars`. Returns the agent of the row under the mouse (-1).
static int DrawMapRoster(ImDrawList* dl, const MatchMeta& m, const char* partyId, float x, float w, float y, float t,
                         float nameW, bool bars, int lit)
{
    const bool red = std::string(partyId) == "2";
    const auto rows = MapRoster(m, partyId, t);

    // The heading: the cup for the winner, the guild in its side's colour, the tag smaller.
    {
        std::string ft1, ft2;
        ParseFolderTags(m.folder_name, ft1, ft2);
        const GuildLabel g = GetPartyGuild(m, partyId, red ? ft2 : ft1);
        const ImU32 c = red ? v48::RedTitle : v48::BlueTitle;
        const Type tn = T(16), tt = T(13);
        float tx = x;
        if (ShownWinner(m) == (red ? 2 : 1))
            if (ImTextureID cup = GetCupIcon())
            {
                const float ch = LineH(16), cw = ch * (64.0f / 109.0f);
                dl->AddImage(cup, ImVec2(tx, R(y)), ImVec2(tx + cw, R(y) + ch));
                tx += cw + Px(8);
            }
        const std::string name = g.name.empty() ? g.display : g.name;
        dl->PushClipRect(ImVec2(x, y - Px(2)), ImVec2(x + w, y + LineH(16) + Px(2)), true);
        Text(dl, tn, ImVec2(tx, R(y)), c, name.c_str());
        if (!g.tag.empty())
        {
            const float nx = tx + TextW(tn, name.c_str());
            Text(dl, tt, ImVec2(nx, R(y + Ascent(16) - Ascent(13))), c, (" [" + g.tag + "]").c_str());
        }
        dl->PopClipRect();
        int alive = 0, known = 0;
        for (const auto& r : rows)
            if (r.agent >= 0) { ++known; if (!r.dead) ++alive; }
        char sub[64];
        snprintf(sub, sizeof sub, "%d of %d alive at %s", alive, known, ClockText(std::floor(t)).c_str());
        Text(dl, T(11), ImVec2(x, R(y + LineH(16) + Px(4))), v48::Sub, sub);
    }
    y += MapRosterHeadH();
    HRule(dl, x, x + w, y, v48::RankRule);
    y += 1.0f;

    int hovered = -1;
    const float rowH = Px(kMapRowCss), icon = Px(18);
    const Type tn = T(13);
    for (const auto& r : rows)
    {
        const ImVec2 a(x, R(y)), b(x + w, R(y) + rowH);
        const bool hov = ImGui::IsMouseHoveringRect(a, b) && ImGui::IsWindowHovered();
        const bool on = r.agent >= 0 && r.agent == lit;
        if (on)
        {
            dl->AddRectFilledMultiColor(a, b, v48::SelA, v48::SelB, v48::SelB, v48::SelA);
            dl->AddRectFilled(a, ImVec2(a.x + Px(2), b.y), v48::TableSelLine);
        }
        else if (hov) dl->AddRectFilled(a, b, v48::HoverBg);
        if (hov) hovered = r.agent;

        const float midY = a.y + rowH * 0.5f;
        const float ix = a.x + Px(8);
        if (ImTextureID prof = GetProfessionIcon(r.meta->primary))
            dl->AddImage(prof, ImVec2(ix, R(midY - icon * 0.5f)), ImVec2(ix + icon, R(midY - icon * 0.5f) + icon), ImVec2(0, 0), ImVec2(1, 1),
                         r.dead ? IM_COL32(255, 255, 255, 90) : IM_COL32_WHITE);
        const float nx = ix + icon + Px(10);
        const float nameMax = bars ? nameW : w - (nx - a.x) - Px(8);
        TextFit(dl, tn, ImVec2(nx, R(midY - LineH(13) * 0.5f)), nameMax, r.dead ? v48::NoValue : v48::Name, r.name.c_str());
        if (ImGui::IsMouseHoveringRect(ImVec2(ix, a.y), ImVec2(nx + nameMax, b.y)) && ImGui::IsWindowHovered())
            ImGui::SetTooltip("%s / %s%s", GetProfessionName(r.meta->primary), GetProfessionName(r.meta->secondary),
                              r.dead ? "\nDead at this moment" : "");
        if (bars)
        {
            const ImVec2 bp(nx + nameW + Px(14), R(midY - Px(kMapCellCss) * 0.5f));
            DrawInspectorBar(dl, m, r.meta, bp, kMapCellCss);
            if (r.dead) dl->AddRectFilled(bp, ImVec2(bp.x + MapBarW(), bp.y + Px(kMapCellCss)), Hex(0x141412, 0x99));
        }
        HRule(dl, a.x, b.x, b.y - 1.0f, v48::RowRule);
        y += rowH;
    }
    return hovered;
}

// ─── The transport: play, steps, the clock, the speed ───────────────────────────────────────

static float MapTransportH() { return Px(40); }

// Play, the steps and the clock at the left; Trails / Names, the speed, and the counted time with the
// players (when they fit) at the right.
static void DrawMapTransport(ImDrawList* dl, float x0, float x1, float y, float fromT, float toT, float duration,
                             int players, bool full, const std::string& scope)
{
    float& t = s_state.detailPlayhead;
    bool& playing = s_state.detailPlaying;
    const float h = MapTransportH(), midY = y + h * 0.5f;
    float x = x0;

    // Play / pause: the page's gold, a square as tall as the row.
    {
        bool hov = false;
        const ImVec2 p(x, R(y));
        if (BoxButton(dl, "##mp_play", p, ImVec2(h, h), v48::ChipOnBg, v48::ChipOnLine, Px(6), &hov))
        {
            if (!playing && t >= toT - 0.01f) t = fromT;
            playing = !playing;
        }
        if (hov)
        {
            dl->AddRectFilled(p, ImVec2(p.x + h, p.y + h), v48::HoverBg, Px(6));
            ImGui::SetTooltip("%s", playing ? "Pause" : "Play");
        }
        const ImVec2 c(p.x + h * 0.5f, midY);
        const ImU32 col = hov ? v48::ClearHover : v48::AddText;
        if (playing)
        {
            const float bh = Px(12), bw = Px(3.5f);
            dl->AddRectFilled(ImVec2(R(c.x - bw - Px(2)), R(c.y - bh * 0.5f)), ImVec2(R(c.x - Px(2)), R(c.y + bh * 0.5f)), col);
            dl->AddRectFilled(ImVec2(R(c.x + Px(2)), R(c.y - bh * 0.5f)), ImVec2(R(c.x + bw + Px(2)), R(c.y + bh * 0.5f)), col);
        }
        else DrawPlay(dl, ImVec2(c.x + Px(1), c.y), Px(13), col);
        x += h + Px(10);
    }

    // The steps: back, then forward.
    const Type ts = T(12);
    struct Step { const char* label; float s; };
    static const Step kSteps[] = { { "-30s", -30.f }, { "-5s", -5.f }, { "-1s", -1.f }, { "+1s", 1.f }, { "+5s", 5.f }, { "+30s", 30.f } };
    const float sh = Px(32);
    for (int k = 0; k < 6; ++k)
    {
        if (k == 3) x += Px(6);
        const Step& st = kSteps[k];
        const float w = Px(13) * 2.0f + TextW(ts, st.label);
        const ImVec2 p(R(x), R(midY - sh * 0.5f));
        bool hov = false;
        ImGui::PushID(k);
        if (BoxButton(dl, "##mp_step", p, ImVec2(w, sh), v48::ChipBg, v48::ChipLine, Px(5), &hov))
            t = std::clamp(t + st.s, fromT, toT);
        ImGui::PopID();
        if (hov)
        {
            dl->AddRectFilled(p, ImVec2(p.x + w, p.y + sh), v48::HoverBg, Px(5));
            ImGui::SetTooltip(st.s < 0 ? "Back %d s" : "Forward %d s", (int)std::fabs(st.s));
        }
        Text(dl, ts, ImVec2(p.x + Px(13), R(midY - LineH(12) * 0.5f)), hov ? v48::ClearHover : v48::ChipText, st.label);
        x = p.x + w + Px(4);
    }
    x += Px(20);

    // The clock: where the playhead is, out of the match's length.
    {
        const std::string now = ClockText(std::floor(t));
        const std::string total = " / " + ClockText(duration);
        const Type tc = T(20), tt = T(12);
        const float ty = R(midY - LineH(20) * 0.5f);
        Text(dl, tc, ImVec2(x, ty), v48::Score, now.c_str());
        const float nx = x + TextW(tc, now.c_str());
        Text(dl, tt, ImVec2(nx, R(ty + Ascent(20) - Ascent(12))), v48::Muted, total.c_str());
        x = nx + TextW(tt, total.c_str());
    }
    const float leftEnd = x + Px(24);

    // At the right, right to left: the counted time and the players (left out when the row is
    // short), the speed, Trails / Names.
    const Type tl = T(12);
    const float padX = Px(10), padY = Px(5);
    const float bh = 2.0f + Px(3) * 2.0f + padY * 2.0f + tl.size;
    static const char* const kSpeeds[5] = { "1\xC3\x97", "2\xC3\x97", "4\xC3\x97", "8\xC3\x97", "16\xC3\x97" };
    float speedW = 2.0f + Px(3) * 6.0f;
    for (const char* l : kSpeeds) speedW += padX * 2.0f + TextW(tl, l);
    static const char* const kShow[2] = { "Trails", "Names" };
    static const char* const kTips[2] = { "Where each player went since the start of the counted time", "Every player's name under the marker" };
    const float togPadX = Px(14) + Px(6);
    float togW = 2.0f + Px(3) * 3.0f;
    for (const char* l : kShow) togW += togPadX * 2.0f + TextW(tl, l);
    const float speedLabelW = TextW(T(11), "Speed") + Px(12);
    const float infoW = MapScopeInfo(dl, players, full, scope, x1, midY, false);
    const float controlsW = togW + Px(24) + speedLabelW + speedW;
    const bool withInfo = leftEnd + controlsW + Px(28) + infoW <= x1;
    float xr = x1;
    if (withInfo)
    {
        MapScopeInfo(dl, players, full, scope, xr, midY, true);
        xr -= infoW + Px(28);
    }
    {
        int on = 0;
        for (int k = 0; k < 5; ++k)
            if ((int)s_state.detailPlaySpeed == kMapPlaySpeeds[k]) on = k;
        const ImVec2 p(R(xr - speedW), R(midY - bh * 0.5f));
        const int k = SegmentedN(dl, "##mp_speed", p, kSpeeds, 5, on, tl, padX, padY, nullptr);
        if (k >= 0) s_state.detailPlaySpeed = (float)kMapPlaySpeeds[k];
        if (ImGui::IsMouseHoveringRect(p, ImVec2(p.x + speedW, p.y + bh))) ImGui::SetTooltip("Playback speed");
        Text(dl, T(11), ImVec2(R(p.x - speedLabelW), R(midY - LineH(11) * 0.5f)), v48::Scope, "Speed");
        xr = p.x - speedLabelW - Px(24);
    }
    {
        bool* const values[2] = { &s_state.detailShowTrails, &s_state.detailShowNames };
        ToggleGroup(dl, "##mp_show", ImVec2(R(xr - togW), R(midY - bh * 0.5f)), kShow, values, kTips, 2, tl, togPadX, padY, nullptr);
    }
}

// ─── The page ────────────────────────────────────────────────────────────────────────────────

static void DrawMapPage(const MatchMeta& m, ImVec2 wp, ImVec2 ws)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 pageA = wp, pageB(wp.x + ws.x, wp.y + ws.y);
    UpdateBackdrop(m.map_id);
    DrawBackdrop(dl, pageA, pageB);
    const ImVec2 a(R(wp.x + Px(22)), R(wp.y + Px(14))), b(R(pageB.x - Px(22)), R(pageB.y - Px(14)));
    DrawPanel(dl, pageA, pageB, a, b, ImDrawFlags_RoundCornersAll, true);

    const float x0 = R(a.x + Px(22)), x1 = R(b.x - Px(22));
    float y = DrawMatchHeading(dl, m, x0, x1, R(a.y + Px(18)), DetailTab_Map);
    y += Px(5);
    const float bottom = b.y - Px(16);

    // Spoiler-free: the map plays to the match's last second, so it stays covered.
    if (ResultHidden(m))
    {
        ImGui::SetCursorScreenPos(ImVec2(x0, y));
        ImGui::BeginChild("##mp_hidden", ImVec2(x1 - x0, bottom - y), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
        DrawResultHiddenCover(m);
        ImGui::EndChild();
        return;
    }

    UpdateMatchAnalysis(m);
    using State = MatchAnalysisJob::State;
    const MatchAnalysisJob& job = s_analysis;
    const bool ready = job.state == State::Ready && job.folderName == m.folder_name;
    if (!ready)
    {
        const char* msg = job.state == State::Downloading ? "Downloading the match..."
                        : job.state == State::Failed      ? "The match could not be read"
                                                          : "Reading the match...";
        DrawStatsCentered(dl, x0, x1, y + (bottom - y) * 0.35f, msg, job.state == State::Failed ? job.error.c_str() : nullptr);
        return;
    }
    if (job.players.empty())
    {
        DrawStatsCentered(dl, x0, x1, y + (bottom - y) * 0.35f, "No positions in this match file", "Its recording carries no player movement.");
        return;
    }

    // The interval on the match clock, as the Statistics page and the timeline read it.
    const int pre = job.gateSeconds;
    const int seconds = (int)(job.players.front().pos.size() / 4) - 1;
    const int parsed = ParseDurationSeconds(m.match_duration);
    const int duration = std::max(1, parsed > 0 ? parsed : seconds - pre);
    const int span = duration + pre;
    ApplyScope(m, span, pre);
    s_sp.lastSpan = span;
    s_sp.lastPre = pre;
    const float fromT = s_state.detailIntervalFrom * span - pre;
    const float toT = s_state.detailIntervalTo * span - pre;
    const bool full = s_state.detailIntervalFrom <= 0.0f && s_state.detailIntervalTo >= 1.0f;
    std::string scope = full ? "Full match \xC2\xB7 " + ClockText((float)duration)
                             : ClockText(std::floor(fromT)) + " - " + ClockText(std::ceil(toT));
    if (s_state.scope == Scope_Live && !full) scope = "Replay \xC2\xB7 " + scope;
    TickMapPlayback(fromT, toT);
    const float t = s_state.detailPlayhead;

    int players = 0;
    for (const auto& [id, party] : m.parties) players += (int)party.players.size();

    // From the bottom up: the timeline, the transport over it, the body above.
    const float timelineH = std::clamp((bottom - y) * 0.18f, Px(110), Px(140));
    const float tlY = bottom - timelineH;
    const float trY = tlY - Px(12) - MapTransportH();
    HRule(dl, x0, x1, trY - Px(14), v48::Rule);
    const float bodyTop = y + Px(18), bodyBottom = trY - Px(28);
    const float bodyH = std::max(Px(120), bodyBottom - bodyTop);

    // The body: the rosters at the sides when there is room - with the bars, then names only - and
    // the map between them, as large as its own shape allows.
    EnsureTextureBasePath();
    const MapPicture& pic = GetMapPicture(job.mapId >= 0 ? job.mapId : m.map_id);
    const float aspect = pic.loaded ? pic.aspect : 1.0f;
    const float W = x1 - x0, gap = Px(28);
    const float nameW = MapRosterNameW(m);
    const float rowFixed = Px(8) + Px(18) + Px(10);
    const float colBars = rowFixed + nameW + Px(14) + MapBarW() + Px(8);
    const float colNames = rowFixed + nameW + Px(16);
    const float mapWant = std::min(bodyH * aspect, Px(460));
    int mode = 0;   // 2 bars, 1 names, 0 no rosters
    float colW = 0.0f;
    if (W - 2.0f * (colBars + gap) >= mapWant) { mode = 2; colW = colBars; }
    else if (W - 2.0f * (colNames + gap) >= mapWant) { mode = 1; colW = colNames; }
    const float mapMaxW = mode ? W - 2.0f * (colW + gap) : W;
    float drawH = bodyH, drawW = drawH * aspect;
    if (drawW > mapMaxW) { drawW = mapMaxW; drawH = drawW / aspect; }
    const ImVec2 o(R(x0 + (W - drawW) * 0.5f), R(bodyTop));

    int lit = -1;   // the row under the mouse: its player ringed on the map
    if (mode)
    {
        const int hb = DrawMapRoster(dl, m, "1", x0, colW, bodyTop, t, nameW, mode == 2, s_mapHoverFromMap);
        const int hr = DrawMapRoster(dl, m, "2", x1 - colW, colW, bodyTop, t, nameW, mode == 2, s_mapHoverFromMap);
        lit = hb >= 0 ? hb : hr;
    }

    // The zoom chip's hit box goes in first, so the map under it does not take its click.
    const bool zoomed = s_state.detailMapZoom > 1.001f;
    char zoomLabel[32];
    snprintf(zoomLabel, sizeof zoomLabel, "%.1f\xC3\x97  \xC2\xB7  Fit", s_state.detailMapZoom);
    const Type tz = T(11);
    const float zw = Px(10) * 2.0f + TextW(tz, zoomLabel), zh = Px(26);
    const ImVec2 zp(R(o.x + drawW - zw - Px(10)), R(o.y + drawH - zh - Px(10)));
    bool zoomHov = false, zoomClick = false;
    if (zoomed)
    {
        ImGui::SetCursorScreenPos(zp);
        zoomClick = ImGui::InvisibleButton("##mp_fit", ImVec2(zw, zh));
        zoomHov = ImGui::IsItemHovered();
    }

    // The map, on a dark ground with the panels' faint outline.
    dl->AddRectFilled(ImVec2(o.x - 1.0f, o.y - 1.0f), ImVec2(o.x + drawW + 1.0f, o.y + drawH + 1.0f), Hex(0x0c0c0b, 0xb0), Px(6));
    ImGui::SetCursorScreenPos(ImVec2(x0, bodyBottom));
    s_mapHoverFromMap = DrawMapCanvas(pic, o, ImVec2(drawW, drawH), t, fromT, lit, Px(6));
    Outline(dl, ImVec2(o.x - 1.0f, o.y - 1.0f), ImVec2(o.x + drawW + 1.0f, o.y + drawH + 1.0f), v48::InspLine, Px(6));

    // Under the mouse, how to move the map: a caption on a dark strip along its top.
    if (ImGui::IsMouseHoveringRect(o, ImVec2(o.x + drawW, o.y + drawH)) && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
    {
        const char* hint = "Wheel to zoom \xC2\xB7 drag to pan \xC2\xB7 double-click to fit";
        const Type th = T(11);
        const float hw = TextW(th, hint) + Px(20), hh = Px(24);
        const ImVec2 hp(R(o.x + (drawW - hw) * 0.5f), R(o.y + Px(10)));
        dl->AddRectFilled(hp, ImVec2(hp.x + hw, hp.y + hh), v48::Sticky, Px(5));
        Outline(dl, hp, ImVec2(hp.x + hw, hp.y + hh), v48::ChipLine, Px(5));
        Text(dl, th, ImVec2(hp.x + Px(10), R(hp.y + (hh - LineH(11)) * 0.5f)), v48::Hint, hint);
    }

    if (zoomed)
    {
        dl->AddRectFilled(zp, ImVec2(zp.x + zw, zp.y + zh), zoomHov ? Hex(0x34332d, 0xf0) : v48::Sticky, Px(5));
        Outline(dl, zp, ImVec2(zp.x + zw, zp.y + zh), zoomHov ? v48::ChipOnLine : v48::ChipLine, Px(5));
        Text(dl, tz, ImVec2(zp.x + Px(10), R(zp.y + (zh - LineH(11)) * 0.5f)), zoomHov ? v48::ClearHover : v48::ChipText, zoomLabel);
        if (zoomHov)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            ImGui::SetTooltip("Show the whole map");
        }
        if (zoomClick) { s_state.detailMapZoom = 1.0f; s_state.detailMapCenterU = 0.5f; s_state.detailMapCenterV = 0.5f; }
    }

    DrawMapTransport(dl, x0, x1, trY, fromT, toT, (float)duration, players, full, scope);

    // The match's timeline: drag a range, click to move the playhead, click a death for a moment.
    ImGui::SetCursorScreenPos(ImVec2(x0, tlY));
    ImGui::PushID("##mp_timeline");
    ImGui::BeginChild("##mp_timeline_c", ImVec2(x1 - x0, timelineH), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
    DrawDetailTimeline(m, timelineH);
    ImGui::EndChild();
    ImGui::PopID();
}
