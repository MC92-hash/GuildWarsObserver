#include "pch.h"
#include "ReplayWindow.h"
#include "ReplayWindow_Internal.h"
#include "ReplayHotkeys.h"
#include "ui/DiscoveryTour.h"
#include <imgui_internal.h>
#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

// ---------------------------------------------------------------------------
// Search bar - a field in the ribbon (Ctrl+F) that finds a panel or toggle by
// its name or a plain keyword and opens it. The entries are the ribbon's own
// buttons, republished every frame with their screen rects, plus a few controls
// that live elsewhere (play bar, party windows). After a pick the button the
// entry came from is ringed for a moment, so the search also shows where it lives.
// Keyword list: docs/REPLAY_SEARCH_KEYWORDS.md.
// ---------------------------------------------------------------------------

namespace
{
    struct KeywordRow
    {
        const char* name;
        char        kind;       // 'P' panel, 'T' toggle, 'A' action
        const char* keywords;   // comma separated; the name always comes first
    };

    // Ribbon button names exactly as the ribbon spells them, then the extras.
    constexpr KeywordRow kKeywords[] = {
        // Overlays
        { "Agent Models",          'T', "agent models, 3d models, characters, cylinder" },
        { "Skill Icons",           'T', "skill icons, skills, icons" },
        { "Skill Lasers",          'P', "skill lasers, lasers, lines, targets, beams" },
        { "Range Rings",           'T', "range rings, range, rings, circles, touch, adjacent, nearby, in area, earshot, cast range, passive, compass" },
        { "Fog of War",            'T', "fog of war, fog, vision" },
        { "Agent Names",           'P', "agent names, names, labels" },
        // Combat & stats
        { "Morale",                'P', "morale, death penalty, dp" },
        { "Lord damage",           'P', "lord damage, aggressiveness, lord, 28 min, tiebreak" },
        { "Combat Log",            'P', "combat log, log, events" },
        { "Stats",                 'P', "stats, statistics, kills" },
        { "Breakdown",             'P', "breakdown, damage, healing" },
        { "Heatmap",               'T', "heatmap, positions" },
        { "Piano Roll",            'P', "piano roll, casts, skill timeline" },
        // Camera
        { "Auto Camera",           'P', "auto camera, camera, auto" },
        { "Top View",              'T', "top view, top down, overhead" },
        { "Split Camera",          'T', "split camera, split, second camera, camera" },
        { "Minimap",               'T', "minimap, map" },
        // Panels
        { "Team 1 Party",          'T', "team 1 party, party window, party, team, health" },
        { "Team 2 Party",          'T', "team 2 party, party window, party, team, health" },
        { "Event Timeline",        'P', "event timeline, timeline, events" },
        { "Weapon Sets",           'T', "weapon sets, weapons" },
        { "Cast Strip",            'T', "cast strip, casts" },
        { "Character Panel",       'A', "character panel, equipment, armour, runes, attributes" },
        // Tools
        { "Drawing Toolbar",       'T', "drawing toolbar, draw, board" },
        { "Add Bookmark",          'A', "add bookmark, bookmark, save moments" },
        { "Bookmarks",             'P', "bookmarks, bookmark" },
        { "Notepad",               'P', "notepad, notes" },
        // Settings
        { "Sound FX",              'P', "sound fx, sound, volume" },
        { "Interface Preferences", 'P', "interface preferences, interface, settings, mouse" },
        { "Graphics Preferences",  'P', "graphics preferences, graphics, settings, shadows" },
        { "Shortcuts",             'P', "shortcuts, hotkeys, keys" },
        // Play bar, comms bar, party window header
        { "Highlights",            'P', "highlights, key moments" },
        { "Share link",            'A', "share link, share, link" },
        { "GIF clip",              'A', "gif clip, gif, clip" },
        { "Voice comms",           'A', "voice comms, comms, voice, audio" },
        { "Damage Meter",          'T', "damage meter, damage" },
        { "Heal Meter",            'T', "heal meter, healing" },
        { "Energy",                'T', "energy" },
        { "Effects and Morale",    'T', "effects and morale, effects, morale" },
    };

    const KeywordRow* FindKeywords(const std::string& name)
    {
        for (const auto& r : kKeywords)
            if (name == r.name) return &r;
        return nullptr;
    }

    // Lower case, letters and digits only, single spaces: "28:00" and "28 min" both read "28 ...".
    std::string Norm(std::string_view s)
    {
        std::string out;
        out.reserve(s.size());
        bool space = false;
        for (char ch : s)
        {
            const unsigned char c = static_cast<unsigned char>(ch);
            if (std::isalnum(c))
            {
                if (space && !out.empty()) out.push_back(' ');
                space = false;
                out.push_back(static_cast<char>(std::tolower(c)));
            }
            else
            {
                space = true;
            }
        }
        return out;
    }

    std::string Compact(const std::string& s)
    {
        std::string out;
        for (char c : s) if (c != ' ') out.push_back(c);
        return out;
    }

    int Levenshtein(const std::string& a, const std::string& b)
    {
        std::vector<int> prev(b.size() + 1), cur(b.size() + 1);
        for (size_t j = 0; j <= b.size(); j++) prev[j] = static_cast<int>(j);
        for (size_t i = 1; i <= a.size(); i++)
        {
            cur[0] = static_cast<int>(i);
            for (size_t j = 1; j <= b.size(); j++)
                cur[j] = std::min({ prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1) });
            std::swap(prev, cur);
        }
        return prev[b.size()];
    }

    std::vector<std::string> SplitKeywords(const char* list)
    {
        std::vector<std::string> out;
        if (!list) return out;
        std::string_view s(list);
        size_t i = 0;
        while (i <= s.size())
        {
            const size_t comma = s.find(',', i);
            const std::string_view part = s.substr(i, comma == std::string_view::npos ? std::string_view::npos : comma - i);
            std::string n = Norm(part);
            if (!n.empty()) out.push_back(std::move(n));
            if (comma == std::string_view::npos) break;
            i = comma + 1;
        }
        return out;
    }

    // Higher is better, 0 = no match. *matched gets the keyword that won (empty for the name).
    int Score(const std::string& name, const std::vector<std::string>& keywords,
              const std::string& q, std::string* matched)
    {
        matched->clear();
        const std::string n = Norm(name);
        if (n == q) return 120;
        if (n.rfind(q, 0) == 0) return 100;
        if (n.find(" " + q) != std::string::npos) return 90;   // a later word starts with it
        if (n.find(q) != std::string::npos) return 85;

        const std::string qc = Compact(q);
        int best = 0;
        for (const auto& k : keywords)
        {
            if (k == n) continue;
            const std::string kc = Compact(k);
            int s = 0;
            if (k == q || kc == qc)                          s = 75;
            else if (k.rfind(q, 0) == 0)                     s = 65;
            else if (k.find(q) != std::string::npos)         s = 50;
            else if (q.size() >= 4)
            {
                const int d = Levenshtein(qc, kc);
                if (d <= std::max(1, static_cast<int>(q.size()) / 5)) s = 40 - d * 5;
            }
            if (s > best) { best = s; *matched = k; }
        }
        if (best == 0 && q.size() >= 4)
        {
            size_t i = 0;
            while (i < n.size())
            {
                size_t sp = n.find(' ', i);
                if (sp == std::string::npos) sp = n.size();
                if (Levenshtein(q, n.substr(i, sp - i)) <= 2) return 35;
                i = sp + 1;
            }
        }
        return best;
    }

    // The ribbon tooltip's first line, up to the first full stop.
    std::string FirstLine(const char* desc)
    {
        if (!desc) return {};
        std::string s(desc);
        size_t cut = s.find('\n');
        const size_t dot = s.find(". ");
        if (dot != std::string::npos && dot < cut) cut = dot;
        if (cut != std::string::npos) s.resize(cut);
        if (s.size() > 90) { s.resize(87); s += "..."; }
        return s;
    }

    const char* KindLabel(char k) { return k == 'T' ? "Toggle" : (k == 'A' ? "Action" : "Panel"); }

    ImU32 KindColour(char k)
    {
        if (k == 'T') return IM_COL32(116, 209, 182, 255);
        if (k == 'A') return IM_COL32(226, 184,  96, 255);
        return IM_COL32(143, 182, 240, 255);
    }

    constexpr ImU32 kGold     = IM_COL32(226, 178, 54, 255);
    constexpr ImU32 kTextHi   = IM_COL32(240, 238, 233, 255);
    constexpr ImU32 kTextMid  = IM_COL32(167, 171, 179, 255);
    constexpr ImU32 kPanelBg  = IM_COL32( 22,  24,  29, 248);
    constexpr ImU32 kPanelEdge= IM_COL32( 70,  73,  80, 255);
    constexpr double kFlashSec = 3.0;
}

void ReplayWindow::AddSearchExtras(std::vector<SearchEntry>& out)
{
    const auto& hk = ReplayHotkeys::Get();
    auto add = [&](const char* name, const char* where, std::function<bool()> get,
                   std::function<void()> run, const char* desc, int shortcut = 0)
    {
        SearchEntry e;
        e.name = name;
        e.where = where;
        e.get = std::move(get);
        e.run = std::move(run);
        e.desc = desc;
        e.shortcut = shortcut;
        out.push_back(std::move(e));
    };

    add("Highlights", "Play bar", [this] { return HighlightsActive(); }, [this] { ToggleHighlights(); },
        "Play the key moments of the match.", hk.toggleHighlights);
    add("Share link", "Play bar", nullptr, [this] { CopyShareLink(m_debugTimeline); },
        "Copy a link to this match at this moment.");
    add("GIF clip", "Play bar", nullptr, [this] { OpenClipEditor(); },
        "Make a GIF clip of this moment.");
    add("Voice comms", "Comms bar, bottom of the window", nullptr, nullptr,
        "Drop a voice file on the comms bar: it lines up with the match.");
    add("Damage Meter", "Party window header", [this] { return m_showDamageMeter; },
        [this] { m_showDamageMeter = !m_showDamageMeter; }, "Damage bars in the party windows.");
    add("Heal Meter", "Party window header", [this] { return m_showHealMeter; },
        [this] { m_showHealMeter = !m_showHealMeter; }, "Healing bars in the party windows.");
    add("Energy", "Party window header", [this] { return m_showPartyEnergy; },
        [this] { m_showPartyEnergy = !m_showPartyEnergy; }, "Energy under each player's health bar.");
    add("Effects and Morale", "Party window header", [this] { return m_showPartyEffects; },
        [this] { m_showPartyEffects = !m_showPartyEffects; }, "Effects and morale beside each player.");
}

bool ReplayWindow::SearchKeepsRibbonOpen() const
{
    return m_searchOpen || m_searchWantFocus || ImGui::GetTime() < m_searchFlashUntil;
}

void ReplayWindow::DrawReplaySearch(float x0, float x1, float rowY, float rowH, float alpha, bool interact)
{
    const double now = ImGui::GetTime();
    const float  room = x1 - x0;
    if (room < 180.f) return;
    const float fieldW = std::min(360.f, room);
    const float iconW  = 20.f;
    const float fieldH = ImGui::GetFrameHeight();
    const float fy     = rowY + (rowH - fieldH) * 0.5f;
    tour::AnchorRect("replay.ribbon.search", ImVec2(x0, fy), ImVec2(x0 + fieldW, fy + fieldH));

    // --- The entries, with their keywords ---------------------------------
    struct Row { int entry; int score; std::string matched; };
    std::vector<std::vector<std::string>> keywords(m_searchEntries.size());
    for (size_t i = 0; i < m_searchEntries.size(); i++)
    {
        SearchEntry& e = m_searchEntries[i];
        if (const KeywordRow* k = FindKeywords(e.name))
        {
            e.kind = k->kind;
            keywords[i] = SplitKeywords(k->keywords);
        }
    }

    auto pick = [&](int idx)
    {
        SearchEntry& e = m_searchEntries[idx];
        const bool wasOn = e.get && e.get();
        if (e.run && !(e.kind == 'P' && wasOn))   // a panel already open stays open
            e.run();
        const bool on = e.get && e.get();

        std::string what;
        if (!e.run)                  what = e.name;
        else if (e.kind == 'T')      what = std::format("{} turned {}", e.name, on ? "on" : "off");
        else if (e.kind == 'P')      what = wasOn ? std::format("{} is already open", e.name)
                                                  : std::format("Opened {}", e.name);
        else                         what = e.name;
        m_searchToast = what + "|" + (e.hasRect ? std::string("Next time, find it in the ribbon: ") + e.where
                                                : std::string("It lives here: ") + e.where);
        m_searchFlashName  = e.name;
        m_searchFlashUntil = now + kFlashSec;

        m_searchRecent.erase(std::remove(m_searchRecent.begin(), m_searchRecent.end(), e.name), m_searchRecent.end());
        m_searchRecent.insert(m_searchRecent.begin(), e.name);
        if (m_searchRecent.size() > 4) m_searchRecent.resize(4);

        m_searchBuf[0] = 0;
        m_searchOpen   = false;
        m_searchSel    = 0;
    };

    // --- The field ---------------------------------------------------------
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 iconC(x0 + iconW * 0.5f, fy + fieldH * 0.5f);
    const ImU32  iconCol = IM_COL32(167, 171, 179, static_cast<int>(255 * alpha));
    dl->AddCircle(ImVec2(iconC.x - 1.5f, iconC.y - 1.5f), 5.f, iconCol, 16, 1.6f);
    dl->AddLine(ImVec2(iconC.x + 2.f, iconC.y + 2.f), ImVec2(iconC.x + 6.f, iconC.y + 6.f), iconCol, 1.8f);

    bool enter = false, active = false, deactivatedByEsc = false;
    ImVec2 fieldMin, fieldMax;
    {
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_FrameBg,        ImVec4(0.08f, 0.09f, 0.10f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0.11f, 0.12f, 0.14f, 0.95f));
        ImGui::PushStyleColor(ImGuiCol_FrameBgActive,  ImVec4(0.08f, 0.09f, 0.10f, 1.00f));
        ImGui::PushStyleColor(ImGuiCol_Border, m_searchOpen ? ImVec4(0.89f, 0.70f, 0.21f, 0.85f)
                                                            : ImVec4(0.30f, 0.32f, 0.36f, 1.00f));
        ImGui::SetCursorScreenPos(ImVec2(x0 + iconW, fy));
        ImGui::SetNextItemWidth(fieldW - iconW);
        if (m_searchWantFocus && interact)
        {
            ImGui::SetKeyboardFocusHere();
            m_searchWantFocus = false;
        }
        if (!interact) ImGui::BeginDisabled();
        enter = ImGui::InputTextWithHint("##replay_search", "Search panels and options  (Ctrl+F)",
                                         m_searchBuf, sizeof(m_searchBuf),
                                         ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (!interact) ImGui::EndDisabled();
        active = ImGui::IsItemActive();
        if (ImGui::IsItemActivated() || ImGui::IsItemEdited())
        {
            if (!m_searchOpen) m_searchOpenTime = now;
            m_searchOpen = true;
            if (ImGui::IsItemEdited()) m_searchSel = 0;
        }
        deactivatedByEsc = ImGui::IsItemDeactivated() && ImGui::IsKeyPressed(ImGuiKey_Escape, false);
        fieldMin = ImGui::GetItemRectMin();
        fieldMax = ImGui::GetItemRectMax();
        ImGui::PopStyleColor(4);
        ImGui::PopStyleVar(3);
    }

    if (deactivatedByEsc)
    {
        m_searchOpen = false;
        m_searchBuf[0] = 0;
        // The Escape that closed the field must not also leave follow mode next frame: the
        // hotkeys were gated off while the field had the keyboard, so their edge state is stale.
        HotkeyPressed(ReplayHotkeys::Get().exitFollowMode);
    }

    // --- Results -----------------------------------------------------------
    const std::string q = Norm(m_searchBuf);
    std::vector<Row> rows;
    if (!q.empty())
    {
        for (size_t i = 0; i < m_searchEntries.size(); i++)
        {
            Row r{ static_cast<int>(i), 0, {} };
            r.score = Score(m_searchEntries[i].name, keywords[i], q, &r.matched);
            if (r.score > 0) rows.push_back(std::move(r));
        }
        std::stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) { return a.score > b.score; });
        if (rows.size() > 8) rows.resize(8);
    }
    else
    {
        static const char* kDefaults[] = { "Lord damage", "Range Rings", "Breakdown" };
        std::vector<std::string> names = m_searchRecent;
        if (names.empty()) names.assign(std::begin(kDefaults), std::end(kDefaults));
        for (const auto& n : names)
            for (size_t i = 0; i < m_searchEntries.size(); i++)
                if (m_searchEntries[i].name == n) { rows.push_back({ static_cast<int>(i), 1, {} }); break; }
    }
    if (!rows.empty())
        m_searchSel = std::clamp(m_searchSel, 0, static_cast<int>(rows.size()) - 1);

    if (active && !rows.empty())
    {
        if (ImGui::IsKeyPressed(ImGuiKey_DownArrow)) m_searchSel = (m_searchSel + 1) % static_cast<int>(rows.size());
        if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))   m_searchSel = (m_searchSel + static_cast<int>(rows.size()) - 1) % static_cast<int>(rows.size());
    }
    if (enter && !rows.empty())
    {
        pick(rows[m_searchSel].entry);
        rows.clear();
    }

    // The press that clicks a row takes the keyboard from the field at once, but ImGui only
    // focuses the list at the end of the frame: the pointer over the list keeps it open.
    bool listFocused = false, listHovered = false;
    int  clickedEntry = -1;
    if (m_searchOpen && interact)
    {
        const float listW = std::max(fieldW, 460.f);
        ImGui::SetNextWindowPos(ImVec2(x0, fieldMax.y + 4.f));
        ImGui::SetNextWindowSizeConstraints(ImVec2(listW, 0.f), ImVec2(listW, FLT_MAX));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(6.f, 6.f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 5.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.f);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::ColorConvertU32ToFloat4(kPanelBg));
        ImGui::PushStyleColor(ImGuiCol_Border,   ImGui::ColorConvertU32ToFloat4(kPanelEdge));
        constexpr ImGuiWindowFlags kListFlags =
            ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
            ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
            ImGuiWindowFlags_NoNav | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar;
        if (ImGui::Begin("##replay_search_results", nullptr, kListFlags))
        {
            ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
            listFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
            listHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_RootAndChildWindows |
                                                 ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
            ImDrawList* ldl = ImGui::GetWindowDrawList();
            ImFont* font = ImGui::GetFont();
            const float fs = ImGui::GetFontSize();
            const float smallFs = fs * 0.86f;

            auto header = [&](const char* text)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kTextMid));
                ImGui::SetWindowFontScale(0.82f);
                ImGui::TextUnformatted(text);
                ImGui::SetWindowFontScale(1.f);
                ImGui::PopStyleColor();
            };

            if (q.empty())
                header(m_searchRecent.empty() ? "TRY" : "RECENTLY USED");
            else if (rows.empty())
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kTextMid));
                ImGui::Text("No match for \"%s\". Try a word like damage, range, camera.", m_searchBuf);
                ImGui::PopStyleColor();
            }
            else
                header("BEST MATCHES");

            const float lineH = fs * 2.5f;
            for (int ri = 0; ri < static_cast<int>(rows.size()); ri++)
            {
                const SearchEntry& e = m_searchEntries[rows[ri].entry];
                ImGui::PushID(ri);
                const ImVec2 p = ImGui::GetCursorScreenPos();
                ImGui::Selectable("##row", ri == m_searchSel, 0, ImVec2(listW - 12.f, lineH));
                // Picked on the press: the list never has to survive until the release.
                const bool clicked = ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) &&
                                     ImGui::IsMouseClicked(ImGuiMouseButton_Left);
                if (ImGui::IsItemHovered() && (ImGui::GetIO().MouseDelta.x != 0.f || ImGui::GetIO().MouseDelta.y != 0.f))
                    m_searchSel = ri;

                // Kind tag
                const char* kind = KindLabel(e.kind);
                const float tagW = fs * 3.9f;
                const ImVec2 tagMin(p.x + 6.f, p.y + lineH * 0.5f - smallFs * 0.75f);
                const ImVec2 tagMax(tagMin.x + tagW, tagMin.y + smallFs * 1.5f);
                ldl->AddRect(tagMin, tagMax, KindColour(e.kind), 3.f, 0, 1.f);
                const ImVec2 ks = font->CalcTextSizeA(smallFs, FLT_MAX, 0.f, kind);
                ldl->AddText(font, smallFs, ImVec2((tagMin.x + tagMax.x - ks.x) * 0.5f, (tagMin.y + tagMax.y - ks.y) * 0.5f),
                             KindColour(e.kind), kind);

                // Name, matched keyword, then where it lives
                const float tx = tagMax.x + 10.f;
                ImFont* bold = m_latoBold ? m_latoBold : font;
                ldl->AddText(bold, fs, ImVec2(tx, p.y + lineH * 0.5f - fs * 1.02f), kTextHi, e.name.c_str());
                if (!rows[ri].matched.empty())
                {
                    const float nw = bold->CalcTextSizeA(fs, FLT_MAX, 0.f, e.name.c_str()).x;
                    const std::string m = "matches \"" + rows[ri].matched + "\"";
                    ldl->AddText(font, smallFs, ImVec2(tx + nw + 8.f, p.y + lineH * 0.5f - fs * 0.9f), kGold, m.c_str());
                }
                std::string sub = e.where;
                const std::string first = FirstLine(e.desc);
                if (!first.empty()) sub += "  -  " + first;

                // Right side: state of a toggle, shortcut
                float rx = p.x + listW - 18.f;
                if (e.shortcut > 0)
                {
                    const char* key = ImGui::GetKeyName(static_cast<ImGuiKey>(e.shortcut));
                    const ImVec2 kz = font->CalcTextSizeA(smallFs, FLT_MAX, 0.f, key);
                    const ImVec2 kMin(rx - kz.x - 10.f, p.y + lineH * 0.5f - smallFs * 0.75f);
                    ldl->AddRect(kMin, ImVec2(rx, kMin.y + smallFs * 1.5f), IM_COL32(74, 77, 85, 255), 3.f);
                    ldl->AddText(font, smallFs, ImVec2(kMin.x + 5.f, kMin.y + smallFs * 0.25f), kTextMid, key);
                    rx = kMin.x - 8.f;
                }
                if (e.get && e.kind != 'A')
                {
                    const bool on = e.get();
                    const char* st = e.kind == 'P' ? (on ? "Open" : "") : (on ? "On" : "Off");
                    if (st[0])
                    {
                        const ImVec2 sz = font->CalcTextSizeA(smallFs, FLT_MAX, 0.f, st);
                        const ImVec2 sMin(rx - sz.x - 14.f, p.y + lineH * 0.5f - smallFs * 0.72f);
                        const ImVec2 sMax(rx, sMin.y + smallFs * 1.44f);
                        ldl->AddRectFilled(sMin, sMax, on ? IM_COL32(116, 209, 182, 255) : IM_COL32(44, 46, 52, 255), 8.f);
                        ldl->AddText(font, smallFs, ImVec2(sMin.x + 7.f, sMin.y + smallFs * 0.22f),
                                     on ? IM_COL32(18, 19, 22, 255) : kTextMid, st);
                        rx = sMin.x - 8.f;
                    }
                }
                ldl->PushClipRect(ImVec2(tx, p.y), ImVec2(rx, p.y + lineH), true);
                ldl->AddText(font, smallFs, ImVec2(tx, p.y + lineH * 0.5f + fs * 0.08f), kTextMid, sub.c_str());
                ldl->PopClipRect();

                if (clicked) clickedEntry = rows[ri].entry;
                ImGui::PopID();
            }

            ImGui::Spacing();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(kTextMid));
            ImGui::SetWindowFontScale(0.82f);
            ImGui::TextUnformatted("Up / Down  move      Enter  open      Esc  close");
            ImGui::SetWindowFontScale(1.f);
            ImGui::PopStyleColor();
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);
    }

    if (clickedEntry >= 0)
        pick(clickedEntry);

    // Clicked elsewhere: the list closes (a short grace covers the frame Ctrl+F focuses the field).
    if (m_searchOpen && !active && !listFocused && !listHovered && !m_searchWantFocus && now - m_searchOpenTime > 0.25)
        m_searchOpen = false;

    // --- After a pick: ring the button it came from, and say where it lives -
    if (now < m_searchFlashUntil && !m_searchFlashName.empty())
    {
        const float t = static_cast<float>((m_searchFlashUntil - now) / kFlashSec);
        const float a = std::clamp(t * 3.f, 0.f, 1.f);   // fades over the last third
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        ImVec2 anchor(x0, fieldMax.y + 6.f);
        for (const auto& e : m_searchEntries)
        {
            if (e.name != m_searchFlashName || !e.hasRect) continue;
            const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(now) * 7.f);
            fg->AddRect(ImVec2(e.rectMin.x - 3.f, e.rectMin.y - 3.f), ImVec2(e.rectMax.x + 3.f, e.rectMax.y + 3.f),
                        IM_COL32(240, 194, 94, static_cast<int>(90 * a * pulse)), 7.f, 0, 6.f);
            fg->AddRect(ImVec2(e.rectMin.x - 2.f, e.rectMin.y - 2.f), ImVec2(e.rectMax.x + 2.f, e.rectMax.y + 2.f),
                        IM_COL32(240, 194, 94, static_cast<int>(255 * a)), 6.f, 0, 2.f);
            anchor = ImVec2(e.rectMin.x, e.rectMax.y + 24.f);   // under the group caption
            break;
        }
        const size_t bar = m_searchToast.find('|');
        const std::string line1 = m_searchToast.substr(0, bar);
        const std::string line2 = bar == std::string::npos ? std::string() : m_searchToast.substr(bar + 1);
        ImFont* font = ImGui::GetFont();
        ImFont* bold = m_latoBold ? m_latoBold : font;
        const float fs = ImGui::GetFontSize();
        const ImVec2 s1 = bold->CalcTextSizeA(fs, FLT_MAX, 0.f, line1.c_str());
        const ImVec2 s2 = font->CalcTextSizeA(fs * 0.9f, FLT_MAX, 0.f, line2.c_str());
        const float bw = std::max(s1.x, s2.x) + 24.f;
        const float bh = s1.y + s2.y + 18.f;
        const float vw = ImGui::GetMainViewport()->Size.x;
        anchor.x = std::clamp(anchor.x - 10.f, 6.f, vw - bw - 6.f);
        const ImVec2 bMin(anchor.x, anchor.y), bMax(anchor.x + bw, anchor.y + bh);
        fg->AddRectFilled(bMin, bMax, IM_COL32(22, 24, 29, static_cast<int>(245 * a)), 5.f);
        fg->AddRect(bMin, bMax, IM_COL32(240, 194, 94, static_cast<int>(255 * a)), 5.f, 0, 1.f);
        fg->AddText(bold, fs, ImVec2(bMin.x + 12.f, bMin.y + 8.f), IM_COL32(240, 238, 233, static_cast<int>(255 * a)), line1.c_str());
        fg->AddText(font, fs * 0.9f, ImVec2(bMin.x + 12.f, bMin.y + 10.f + s1.y),
                    IM_COL32(201, 198, 191, static_cast<int>(255 * a)), line2.c_str());
    }
}
