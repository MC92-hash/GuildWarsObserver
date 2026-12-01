#include "pch.h"
#include "DiscoveryTour.h"

#include "ui_kit.h"
#include "../SetupConfig.h"
#include "../RunLog.h"
#include "imgui_internal.h"

#include <algorithm>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

// The look, the state and the steps of the discovery tour (DiscoveryTour.h).

namespace tour
{
namespace
{
// ─── The steps ───────────────────────────────────────────────────────────────
//
// Draft wording: the owner rewrites it.
//
// ANCHORS. Names joined by '|' make one cut-out that covers them all; '+' starts another one (a
// button and the panel it opened). A cut-out written "~name" is kept clear, neither dimmed nor
// under the card, but not outlined (the party window beside the meter a step shows). No anchor is
// a card in the middle of the screen. The card sits by the last cut-out, the number on the first.
//
// A Peek step has no dim at all: what its action put on screen is the thing to look at. Its
// cut-outs are still outlined; with none, the card sits at the bottom.
//
// BODY. A line holding a tab is a row: its text, then key caps ('|' between two keys; none, no
// cap). A line starting with "+ " or "- " hangs from its sign. {name} is the host's key for that
// shortcut (Host::keyName). An action is the host's (SetActions): done as the step opens, undone as
// it closes.

enum class Kind { Read, PressSearch, Peek };

struct Step
{
    const char* anchors;
    const char* title;
    const char* body;
    const char* bodySpoilers;   // instead of body while the result is hidden (null = the same)
    Kind kind;
    const char* action = nullptr;   // the host does it for the step (SetActions); refused = passed over
};

const Step kLibrarySteps[] = {
    { "app.tabs", "Four tools",
      "Library holds your matches. Scout shows what other guilds run. Meta shows how skills are "
      "used across every match. Wardrobe lets you create a character and put armor and weapons on it.",
      nullptr, Kind::Read },
    { "library.update", "Get your matches",
      "New matches arrive here. Press it to fetch the latest list.", nullptr, Kind::Read },
    { "library.search", "Find anything",
      "Type a player, a guild name or tag, or a word from your notes, then pick a suggestion or press "
      "Enter. Each pick becomes a tag in the box: add several to narrow the list, click one to remove it. "
      "Paste a match link here to open that match.", nullptr, Kind::Read },
    { "library.filters", "Apply filters",
      "Sort your match library by team, map, type of match (AT, mAT, scrims...), skills used, "
      "flux and date (one day or a range).", nullptr, Kind::Read },
    { "library.row", "A match",
      "Click a match to see its details on the right. Double-click it to open the replay.",
      nullptr, Kind::Read },
    { "library.replay", "Replay match",
      "Opens the match in the 3D replay.", nullptr, Kind::Read },
    { "library.lord", "Lord damage",
      "Each guild's damage on the enemy Guild Lord. View breakdown opens every hit, skill by skill.",
      "Each guild's damage on the enemy Guild Lord. It stays hidden while spoiler-free is on.", Kind::Read },
    { "library.tabs", "Builds, stats and map",
      "Three views of the selected match. Here is each one.", nullptr, Kind::Read },
    { nullptr, "Stats",
      "The match statistics, player by player. Pick the indicators you want: here damage, "
      "interrupts and healing, one after the other.", nullptr, Kind::Peek, "details.stats" },
    { nullptr, "Map",
      "A 2D view of the match, with the match timeline, for a more strategic analysis.",
      nullptr, Kind::Peek, "details.map" },
    { "library.tabs", "Builds",
      "Back to the builds: both teams, player by player.", nullptr, Kind::Read },
    { "library.player", "Filter by a player",
      "Click a player's name to add them to your search filters.",
      nullptr, Kind::Read },
    { "library.player|library.card", "Their build",
      "Hover a player to see their skills and attributes. Click the profession icon to keep the card open.",
      nullptr, Kind::Read, "player.card" },
    { "library.copy", "Copy a build",
      "Copies this player's build template, skills and attributes, ready to paste in Guild Wars.",
      nullptr, Kind::Read },
    { "settings.files", "Your files",
      "Your Guild Wars DAT file and the folder your matches are saved in. Change them here any time: "
      "File > Settings.", nullptr, Kind::Read, "settings.files" },
    { "library.spoiler", "No spoilers",
      "Hides the winner, the match duration, the lord damage and the match stats until you have watched.",
      nullptr, Kind::Read },
    { nullptr, "That's it",
      "Open a match to get the replay tour.\nHelp > Take the tour again brings this back.", nullptr, Kind::Read },
};

// The play bar first, then the ribbon from left to right (owner, 2026-12-01). Piano Roll comes after
// the camera although its button sits before it, and the search closes the ribbon part.
const Step kReplaySteps[] = {
    { "replay.bar.##Stars|replay.bar.##Speed", "The replay bar",
      "Play or pause\t{playPause}\n"
      "1 s back or forward, hold the key to keep going\tLeft|Right\n"
      "5 s back or forward\t{rewind5s}|{forward5s}\n"
      "30 s back or forward\tDown|Up\n"
      "Playback speed, from 0.25x to 8x\t{speedDown}|{speedUp}\n"
      "Stop: back to the start\t\n"
      "Mute, and the game volume\t\n"
      "Stars: rate the match\t", nullptr, Kind::Read },
    { "replay.bar.##Scrub", "Match timeline",
      "Click or drag anywhere on the timeline to jump to that moment. A tick marks every minute, "
      "and your bookmarks show on it.",
      "Click or drag anywhere on the timeline to jump to that moment. While the result is hidden it "
      "always runs to 30:00, so its length gives nothing away.", Kind::Read },
    { "replay.bar.##Highlights", "Short on time?",
      "Highlights plays only the key moments.\n"
      "Highlights on or off\t{toggleHighlights}\n"
      "Previous or next moment\t{prevHighlight}|{nextHighlight}",
      "Highlights plays only the key moments. It unlocks once you reveal the result.", Kind::Read },
    { "replay.bar.##Share|replay.bar.##ShareMore", "Share a moment",
      "Copy a link to this exact moment and camera, or make a GIF clip from the arrow.\n"
      "Make a GIF clip\tAlt+X", nullptr, Kind::Read },
    { "replay.ribbon.group.Overlays", "What's on screen",
      "Switch between 3D characters and team cylinders, and turn name plates, skill icons, skill "
      "targets (lasers / beams), the range indicator and fog of war on and off. Skill targets draw a "
      "beam from each caster to the target of their skill, so you can see a spike come together.\n"
      "Skill target filters\t{toggleSkillLasers}\n"
      "Range indicator\t{toggleRangeRings}\n"
      "Fog of war\t{toggleFogOfWar}", nullptr, Kind::Read },
    { "replay.ribbon.Morale+replay.panel.morale", "Morale",
      "Each team's average morale through the match, from +10% down to the -60% floor: click the "
      "chart to jump to that moment. Unfold the table under it for every player's morale, deaths and boosts.\n"
      "- a death costs 15%\n"
      "+ a morale boost gives 10%\n"
      "+ each enemy killed gives 2% back to the living players under 0%\n"
      "Morale panel\t{toggleMoralePanel}", nullptr, Kind::Read, "open.morale" },
    { "replay.ribbon.Lord damage+replay.panel.lord_damage", "Lord damage",
      "If neither Guild Lord dies, the guild with the higher score at 28:00 wins. Each guild's score so far:\n"
      "+ its damage on the enemy Guild Lord, only 20% of it within 10.5 s of his Entourage\n"
      "+ 30 for each attack on him that misses under Blind or a miss hex\n"
      "- 50 for each enchantment or weapon spell cast on its own lord, 300 while that lord's Entourage is up\n"
      "Blocks and life steal count for nothing. Hover any value in the panel for its details.\n"
      "Lord damage panel\t{toggleLordDamage}", nullptr, Kind::Read, "open.lord" },
    { "replay.ribbon.group.Camera", "Camera",
      "Let the auto camera follow the action, or right-click any player and choose Follow player. "
      "Top View looks straight down on the map, like a tactical board. Split Camera adds a second, "
      "smaller view, so you can watch two places at once.\n"
      "Auto camera on or off\t{toggleAutoCamera}\n"
      "Top view\t{toggleTopView}\n"
      "Minimap\t{toggleMinimap}", nullptr, Kind::Read },
    { "replay.ribbon.Piano Roll+replay.panel.piano_roll", "Piano Roll",
      "Every player's skills on one shared timeline, like a piano roll: compare cast timing, overlaps "
      "and cooldowns. Spikes, 3 or more enemy damage skills on one player within 1.5 s, are boxed, "
      "and their cards show how fast the Monks answered.\n"
      "Piano Roll\t{togglePianoRoll}", nullptr, Kind::Read, "open.piano" },
    { "~replay.panel.team1_party+replay.team1_party.effects", "Party window: effects and morale",
      "Each party window has four buttons. The first shows every player's enchantments, hexes and "
      "conditions, and their morale, beside their row.", nullptr, Kind::Peek, "party.effects" },
    { "~replay.panel.team1_party+replay.team1_party.damage", "Party window: damage",
      "The damage each player has dealt so far, as a bar beside their row, with the team's total above.",
      nullptr, Kind::Peek, "party.damage" },
    { "~replay.panel.team1_party+replay.team1_party.heal", "Party window: healing",
      "The healing each player has done so far, with the team's total above.",
      nullptr, Kind::Peek, "party.heal" },
    { "~replay.panel.team1_party+replay.team1_party.energy", "Party window: energy",
      "Each player's energy, in a thin bar under their health.", nullptr, Kind::Peek, "party.energy" },
    { "replay.ribbon.Event Timeline+replay.panel.event_timeline", "Event Timeline",
      "The match's big moments on one strip: deaths, flag stand and shrine captures, catapults, broken "
      "gates and doors. Click one to jump to it. The two lines are each team's health pool over time.\n"
      "Event Timeline\t{toggleEventTimeline}", nullptr, Kind::Read, "open.timeline" },
    { "replay.ribbon.Character Panel+replay.panel.character", "Character panel",
      "One player's weapons and armour, laid out like the in-game inventory: every skin and dye, and "
      "the runes and insignias their health points to. Pick the player in the list on the left; press "
      "the button again for a second panel, to compare two players.", nullptr, Kind::Read, "open.character" },
    { "replay.panel.draw_toolbar", "Draw on the map",
      "Arrows, circles and freehand lines on the ground, to mark up a rotation or a play while you "
      "review or cast: here are three. The eraser takes one off; Cursor or Esc goes back to moving "
      "the camera.\n"
      "Drawing toolbar\t{toggleDrawingBar}", nullptr, Kind::Peek, "draw.example" },
    { "replay.ribbon.group.Settings", "Options",
      "The Sound FX mixer, then graphics, interface preferences and the keyboard shortcuts: every key "
      "in this tour can be changed there.", nullptr, Kind::Read },
    { "replay.ribbon.search", "Can't find a button?",
      "The search finds every panel and option.", nullptr, Kind::PressSearch },
    { nullptr, "Enjoy the match",
      "File > Take the replay tour brings this back.", nullptr, Kind::Read },
};

struct TourDef
{
    const Step* steps;
    int count;
    const char* cardTitle;
    const char* cardBody;
    const char* firstAnchor;   // the card waits for it: the tour's screen is really there
};

const TourDef kTours[2] = {
    { kLibrarySteps, IM_ARRAYSIZE(kLibrarySteps), "New here? Take a quick tour",
      "One minute to see where everything is.", "library.search" },
    { kReplaySteps, IM_ARRAYSIZE(kReplaySteps), "First replay? A quick tour",
      "A few minutes to see the controls and the panels.", "replay.bar.##PlayPause" },
};

const TourDef& Def(Tour t) { return kTours[static_cast<int>(t)]; }

// ─── Saved state (config.ini) ────────────────────────────────────────────────
//
// "" (absent: never offered), "later:N" (N times Later), "done" (finished or skipped),
// "declined" (No thanks). Three Laters count as No thanks.

constexpr int kMaxLater = 3;

std::string& Saved(Tour t) { return t == Tour::Library ? SetupConfig::tour_library : SetupConfig::tour_replay; }

bool s_test = false;

bool Pending(Tour t)
{
    const std::string& v = Saved(t);
    return v.empty() || v.rfind("later:", 0) == 0;
}

void Store(Tour t, const std::string& v)
{
    if (s_test) return;
    Saved(t) = v;
    SetupConfig::Save();
    RunLog::Line("tour: %s tour -> %s", t == Tour::Library ? "library" : "replay", v.c_str());
}

void StoreLater(Tour t)
{
    const std::string& v = Saved(t);
    const int n = v.rfind("later:", 0) == 0 ? std::atoi(v.c_str() + 6) + 1 : 1;
    Store(t, n >= kMaxLater ? "declined" : "later:" + std::to_string(n));
}

// ─── Anchors, one set per ImGui context (each replay window has its own) ─────

struct Rect { ImVec2 a, b; ImGuiWindow* root = nullptr; };

struct CtxAnchors
{
    std::unordered_map<std::string, Rect> building, frame;
    double lastFrame = 0.0;
};

std::unordered_map<ImGuiContext*, CtxAnchors> s_ctx;

double Now() { return GetTickCount64() / 1000.0; }

// ─── What runs ───────────────────────────────────────────────────────────────

// One cut-out: outlined, or only kept clear ("~name").
struct Hole
{
    ImVec2 a, b;
    bool outlined = true;
};
constexpr int kMaxHoles = 4;

struct Run
{
    bool active = false;
    Tour tour = Tour::Library;
    const void* window = nullptr;   // wanted host window (null = any)
    ImGuiContext* ctx = nullptr;    // bound context (null = not yet)
    int step = 0;
    int dir = 1;
    bool entered = false;           // the step's first frame has been seen
    bool searchAtStart = false;
    float missing = 0.0f;           // seconds the step's anchors have been absent
    int holeCount = 0;              // the cut-outs as drawn (they glide to the step's); 0 = none yet
    Hole holes[kMaxHoles];
};

struct Card
{
    ImGuiContext* ctx = nullptr;    // the window it was first offered in
    float seen = 0.0f;              // seconds the tour's screen has been there
};

Run s_run;
Card s_card[2];
ActionFn s_actions[2] = {};
const char* s_actionOn = nullptr;   // the step action in force (undone when the step closes)
Tour s_actionTour = Tour::Library;
const void* s_actionWindow = nullptr;

void UndoAction()
{
    if (!s_actionOn) return;
    const char* a = s_actionOn;
    s_actionOn = nullptr;
    if (ActionFn fn = s_actions[static_cast<int>(s_actionTour)]) fn(a, false, s_actionWindow);
}
bool s_answered[2] = {};            // answered this session ("Later" waits for the next launch)
bool s_testCard[2] = {};

void StartRun(Tour t, const void* window)
{
    UndoAction();
    s_run = Run{};
    s_run.active = true;
    s_run.tour = t;
    s_run.window = window;
    s_card[static_cast<int>(t)] = Card{};
}

void Finish(bool skipped)
{
    RunLog::Line("tour: %s tour %s at step %d", s_run.tour == Tour::Library ? "library" : "replay",
                 skipped ? "skipped" : "finished", s_run.step + 1);
    UndoAction();
    Store(s_run.tour, "done");
    s_run = Run{};
}

void GoTo(int step)
{
    UndoAction();
    const int count = Def(s_run.tour).count;
    if (step < 0) step = 0;
    if (step >= count) { Finish(false); return; }
    s_run.dir = step >= s_run.step ? 1 : -1;
    s_run.step = step;
    s_run.entered = false;
    s_run.missing = 0.0f;
}

// A step's cut-outs on this frame ('+' between them, '|' joining names into one, '~' for one kept
// clear but not outlined); returns how many are there. The windows that hold them come to the
// front, the first cut-out's last: a panel lying over the play bar must not fill the cut-out, and
// a panel the step opened must not cover the ribbon button that opens it.
int StepHoles(const CtxAnchors& c, const char* anchors, Hole* out)
{
    int n = 0;
    ImGuiWindow* roots[16];
    int rootCount = 0;
    const char* p = anchors;
    while (p && *p)
    {
        const char* plus = std::strchr(p, '+');
        const char* end = plus ? plus : p + std::strlen(p);
        Hole h;
        if (*p == '~') { h.outlined = false; ++p; }
        bool any = false;
        while (p < end)
        {
            const char* bar = std::find(p, end, '|');
            auto it = c.frame.find(std::string(p, bar));
            if (it != c.frame.end())
            {
                if (it->second.root && rootCount < IM_ARRAYSIZE(roots)) roots[rootCount++] = it->second.root;
                if (!any) { h.a = it->second.a; h.b = it->second.b; any = true; }
                else
                {
                    h.a = ImVec2(std::min(h.a.x, it->second.a.x), std::min(h.a.y, it->second.a.y));
                    h.b = ImVec2(std::max(h.b.x, it->second.b.x), std::max(h.b.y, it->second.b.y));
                }
            }
            p = bar < end ? bar + 1 : end;
        }
        if (any && n < kMaxHoles) out[n++] = h;
        p = plus ? plus + 1 : nullptr;
    }
    for (int i = rootCount - 1; i >= 0; i--)
        ImGui::BringWindowToDisplayFront(roots[i]);
    return n;
}

bool Overlap(const ImVec2& a0, const ImVec2& b0, const ImVec2& a1, const ImVec2& b1)
{
    return a0.x < b1.x && b0.x > a1.x && a0.y < b1.y && b0.y > a1.y;
}

// The dim over the screen less the cut-outs: the screen cut on every cut-out's edges, each cell
// filled unless a cut-out holds it.
void DrawDim(ImDrawList* dl, const ImVec2& v0, const ImVec2& v1, const Hole* holes, int n, ImU32 col)
{
    float xs[2 + 2 * kMaxHoles], ys[2 + 2 * kMaxHoles];
    int nx = 0, ny = 0;
    xs[nx++] = v0.x; xs[nx++] = v1.x;
    ys[ny++] = v0.y; ys[ny++] = v1.y;
    for (int i = 0; i < n; i++)
    {
        xs[nx++] = std::clamp(holes[i].a.x, v0.x, v1.x); xs[nx++] = std::clamp(holes[i].b.x, v0.x, v1.x);
        ys[ny++] = std::clamp(holes[i].a.y, v0.y, v1.y); ys[ny++] = std::clamp(holes[i].b.y, v0.y, v1.y);
    }
    std::sort(xs, xs + nx);
    std::sort(ys, ys + ny);
    for (int i = 0; i + 1 < nx; i++)
        for (int j = 0; j + 1 < ny; j++)
        {
            if (xs[i + 1] <= xs[i] || ys[j + 1] <= ys[j]) continue;
            const ImVec2 m((xs[i] + xs[i + 1]) * 0.5f, (ys[j] + ys[j + 1]) * 0.5f);
            bool cut = false;
            for (int k = 0; k < n && !cut; k++)
                cut = m.x > holes[k].a.x && m.x < holes[k].b.x && m.y > holes[k].a.y && m.y < holes[k].b.y;
            if (!cut) dl->AddRectFilled(ImVec2(xs[i], ys[j]), ImVec2(xs[i + 1], ys[j + 1]), col);
        }
}

ImU32 Accent(float alpha = 1.0f)
{
    ImVec4 c = ui::kColorAccent;
    c.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
}

// ─── The card's text ─────────────────────────────────────────────────────────

// {name} replaced by the host's key for it.
std::string ExpandKeys(const char* text, const Host& host)
{
    std::string out;
    for (const char* p = text; *p; ++p)
    {
        const char* close = *p == '{' ? std::strchr(p, '}') : nullptr;
        if (!close) { out += *p; continue; }
        if (host.keyName)
            if (const char* k = host.keyName(std::string(p + 1, close).c_str())) out += k;
        p = close;
    }
    return out;
}

struct TextLine
{
    enum class Kind { Para, Bullet, Row } kind = Kind::Para;
    std::string text;               // a bullet's without its sign
    char sign = 0;
    std::vector<std::string> keys;  // a row's caps
    float keysW = 0.0f;
    float h = 0.0f, gap = 0.0f;     // its height, then the space under it
};

// Word wrap at spaces only: ImGui's own also breaks after a '.', and split "10.5 s" in two.
std::string WrapAtSpaces(const std::string& text, float width)
{
    std::string out, line;
    for (size_t i = 0; i <= text.size();)
    {
        const size_t sp = text.find(' ', i);
        const std::string word = text.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
        const std::string trial = line.empty() ? word : line + ' ' + word;
        if (!line.empty() && ImGui::CalcTextSize(trial.c_str()).x > width)
        {
            out += line;
            out += '\n';
            line = word;
        }
        else
            line = trial;
        if (sp == std::string::npos) break;
        i = sp + 1;
    }
    return out + line;
}

float CapWidth(const std::string& k, float s) { return ImGui::CalcTextSize(k.c_str()).x + 12.0f * s; }
float CapGap(float s) { return 4.0f * s; }
float BulletIndent(float s) { return 14.0f * s; }

std::vector<TextLine> LayOutText(const std::string& body, float innerW, float s, float& height)
{
    std::vector<TextLine> lines;
    const float lineH = ImGui::GetTextLineHeight();
    const float capH = lineH + 4.0f * s;
    size_t from = 0;
    while (from <= body.size())
    {
        const size_t nl = body.find('\n', from);
        const std::string line = body.substr(from, nl == std::string::npos ? std::string::npos : nl - from);
        from = nl == std::string::npos ? body.size() + 1 : nl + 1;

        TextLine L;
        if (const size_t tab = line.find('\t'); tab != std::string::npos)
        {
            L.kind = TextLine::Kind::Row;
            L.text = line.substr(0, tab);
            size_t k = tab + 1;
            while (k <= line.size())
            {
                const size_t bar = line.find('|', k);
                std::string key = line.substr(k, bar == std::string::npos ? std::string::npos : bar - k);
                if (!key.empty())
                {
                    L.keysW += (L.keys.empty() ? 0.0f : CapGap(s)) + CapWidth(key, s);
                    L.keys.push_back(std::move(key));
                }
                k = bar == std::string::npos ? line.size() + 1 : bar + 1;
            }
            L.text = WrapAtSpaces(L.text, innerW - L.keysW - (L.keys.empty() ? 0.0f : 10.0f * s));
            L.h = std::max(ImGui::CalcTextSize(L.text.c_str()).y + 2.0f * s, L.keys.empty() ? 0.0f : capH);
            L.gap = 4.0f * s;
        }
        else if (line.size() >= 2 && (line[0] == '+' || line[0] == '-') && line[1] == ' ')
        {
            L.kind = TextLine::Kind::Bullet;
            L.sign = line[0];
            L.text = WrapAtSpaces(line.substr(2), innerW - BulletIndent(s));
            L.h = ImGui::CalcTextSize(L.text.c_str()).y;
            L.gap = 3.0f * s;
        }
        else
        {
            L.text = WrapAtSpaces(line, innerW);
            L.h = line.empty() ? lineH * 0.5f : ImGui::CalcTextSize(L.text.c_str()).y;
            L.gap = 7.0f * s;
        }
        lines.push_back(std::move(L));
    }
    height = 0.0f;
    for (size_t i = 0; i < lines.size(); i++)
        height += lines[i].h + (i + 1 < lines.size() ? lines[i].gap : 0.0f);
    return lines;
}

void DrawText(ImDrawList* dl, const std::vector<TextLine>& lines, ImVec2 p, float innerW, float s)
{
    ImFont* font = ImGui::GetFont();
    const float fs = ImGui::GetFontSize();
    const float lineH = ImGui::GetTextLineHeight();
    const float capH = lineH + 4.0f * s;
    const ImU32 dim = ImGui::ColorConvertFloat4ToU32(ui::kColorTextDim);
    const ImU32 text = ImGui::ColorConvertFloat4ToU32(ui::kColorText);
    for (const TextLine& L : lines)
    {
        switch (L.kind)
        {
        case TextLine::Kind::Para:
            dl->AddText(font, fs, p, dim, L.text.c_str());
            break;
        case TextLine::Kind::Bullet:
        {
            const char sign[2] = { L.sign, 0 };
            dl->AddText(font, fs, p, Accent(1.0f), sign);
            dl->AddText(font, fs, ImVec2(p.x + BulletIndent(s), p.y), dim, L.text.c_str());
            break;
        }
        case TextLine::Kind::Row:
        {
            dl->AddText(font, fs, ImVec2(p.x, p.y + 2.0f * s), dim, L.text.c_str());
            float x = p.x + innerW - L.keysW;
            for (const std::string& k : L.keys)
            {
                const float w = CapWidth(k, s);
                const ImVec2 a(x, p.y), b(x + w, p.y + capH);
                dl->AddRectFilled(a, b, IM_COL32(255, 255, 255, 14), 4.0f * s);
                dl->AddRect(a, b, Accent(0.45f), 4.0f * s);
                const ImVec2 ts = ImGui::CalcTextSize(k.c_str());
                dl->AddText(font, fs, ImVec2(std::floor(a.x + (w - ts.x) * 0.5f), p.y + 2.0f * s), text, k.c_str());
                x += w + CapGap(s);
            }
            break;
        }
        }
        p.y += L.h + L.gap;
    }
}

float Scale() { return std::max(1.0f, ImGui::GetFontSize() / 15.0f); }

// The window that holds the dim, the cut-out and the card: the whole screen, in front of every
// other window, so nothing under it takes the pointer.
bool BeginLayer(const char* id)
{
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::Begin(id, nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoScrollWithMouse);
    ImGui::PopStyleVar(2);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    return open;
}

// A button of the card: primary (filled accent) or quiet (outlined).
bool CardButton(const char* label, bool primary, float s)
{
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(12.0f * s, 5.0f * s));
    const bool clicked = primary ? ui::PrimaryButton(label) : ui::SecondaryButton(label);
    ImGui::PopStyleVar();
    return clicked;
}

float CardButtonWidth(const char* label, float s)
{
    return ImGui::CalcTextSize(label).x + 24.0f * s + 2.0f;
}

void DrawTitle(ImDrawList* dl, ImFont* font, const ImVec2& p, ImU32 col, const char* text)
{
    // Drawn at the font's own size: a face scaled to another size blurs.
    dl->AddText(font, font->FontSize, p, col, text);
}

// ─── The invitation card ─────────────────────────────────────────────────────

void DrawInvitation(const Host& host)
{
    const TourDef& d = Def(host.tour);
    const float s = Scale();
    ImFont* titleFont = host.titleFont ? host.titleFont : ImGui::GetFont();
    const ImGuiViewport* vp = ImGui::GetMainViewport();

    const float padX = 22.0f * s, padY = 18.0f * s, gap = 8.0f * s;
    const char* b1 = "Show me";
    const char* b2 = "Later";
    const char* b3 = "No thanks";
    const float buttonsW = CardButtonWidth(b1, s) + CardButtonWidth(b2, s) + CardButtonWidth(b3, s) + gap * 2.0f;
    const float textW = std::max(titleFont->CalcTextSizeA(titleFont->FontSize, FLT_MAX, 0.0f, d.cardTitle).x,
                                 ImGui::CalcTextSize(d.cardBody).x);
    const float w = std::max(buttonsW, textW) + padX * 2.0f;
    const float titleH = titleFont->FontSize;
    const float bodyH = ImGui::GetTextLineHeight();
    const float buttonH = ImGui::GetFontSize() + 10.0f * s;
    const float h = padY + titleH + 6.0f * s + bodyH + 16.0f * s + buttonH + padY;

    const ImVec2 a(std::floor(vp->Pos.x + (vp->Size.x - w) * 0.5f), std::floor(vp->Pos.y + vp->Size.y * 0.42f - h * 0.5f));
    const ImVec2 b(a.x + w, a.y + h);

    ImGui::SetNextWindowPos(a);
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0, 0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    const bool open = ImGui::Begin("##tour_invitation", nullptr,
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoFocusOnAppearing);
    ImGui::PopStyleVar(2);
    ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
    if (open)
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float r = 8.0f * s;
        // A soft shadow, the panel, the accent edge and a bar along the top.
        for (int i = 3; i >= 1; i--)
            dl->AddRectFilled(ImVec2(a.x - i * 3.0f * s, a.y - i * 2.0f * s + 4.0f * s),
                              ImVec2(b.x + i * 3.0f * s, b.y + i * 3.0f * s + 4.0f * s), IM_COL32(0, 0, 0, 34), r + i * 3.0f * s);
        dl->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32(ImVec4(ui::kColorPanel.x, ui::kColorPanel.y, ui::kColorPanel.z, 1.0f)), r);
        dl->AddRect(a, b, Accent(0.55f), r, 0, 1.0f);
        dl->AddRectFilled(a, ImVec2(b.x, a.y + 3.0f * s), Accent(), r, ImDrawFlags_RoundCornersTop);

        float y = a.y + padY;
        DrawTitle(dl, titleFont, ImVec2(a.x + padX, y), ImGui::ColorConvertFloat4ToU32(ui::kColorText), d.cardTitle);
        y += titleH + 6.0f * s;
        dl->AddText(ImVec2(a.x + padX, y), ImGui::ColorConvertFloat4ToU32(ui::kColorTextDim), d.cardBody);
        y += bodyH + 16.0f * s;

        const int t = static_cast<int>(host.tour);
        ImGui::SetCursorScreenPos(ImVec2(a.x + padX, y));
        if (CardButton(b1, true, s))
        {
            s_testCard[t] = false;
            StartRun(host.tour, host.window);
            RunLog::Line("tour: %s tour started from the card", host.tour == Tour::Library ? "library" : "replay");
        }
        ImGui::SameLine(0.0f, gap);
        if (CardButton(b2, false, s))
        {
            s_testCard[t] = false;
            s_answered[t] = true;
            StoreLater(host.tour);
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Ask again next time");
        ImGui::SameLine(0.0f, gap);
        if (CardButton(b3, false, s))
        {
            s_testCard[t] = false;
            s_answered[t] = true;
            Store(host.tour, "declined");
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Help > Take the tour again, whenever you like");
    }
    ImGui::End();
}

// ─── The tour ────────────────────────────────────────────────────────────────

void DrawRun(const Host& host, const CtxAnchors& c)
{
    const TourDef& d = Def(s_run.tour);
    const Step& st = d.steps[s_run.step];
    const float dt = ImGui::GetIO().DeltaTime;
    const float s = Scale();
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    const ImVec2 v0 = vp->Pos, v1(vp->Pos.x + vp->Size.x, vp->Pos.y + vp->Size.y);

    // The step's first frame: its action (a page opened, a card pinned: refused = passed over), and
    // what the "try it" steps compare against.
    if (!s_run.entered)
    {
        s_run.entered = true;
        s_run.searchAtStart = host.searchOpen;
        if (st.action)
        {
            ActionFn fn = s_actions[static_cast<int>(s_run.tour)];
            if (!fn || !fn(st.action, true, s_run.window))
            {
                RunLog::Line("tour: step %d (%s) refused, passed over", s_run.step + 1, st.action);
                const int next = s_run.step + s_run.dir;
                GoTo(next < 0 ? 0 : next);
                return;
            }
            s_actionOn = st.action;
            s_actionTour = s_run.tour;
            s_actionWindow = s_run.window;
        }
    }

    // Where the step points. A step none of whose widgets is on screen for half a second (a
    // collapsed panel, an empty list) is passed over in the direction of travel. A panel the step
    // opened draws from the next frame: until it does, the cut-outs that are there are shown.
    Hole target[kMaxHoles];
    int targetCount = 0;
    const bool centred = st.anchors == nullptr;
    const bool peek = st.kind == Kind::Peek;
    if (!centred)
    {
        targetCount = StepHoles(c, st.anchors, target);
        if (targetCount == 0)
        {
            s_run.missing += dt;
            if (s_run.missing > 0.5f)
            {
                RunLog::Line("tour: step %d (%s) not on screen, passed over", s_run.step + 1, st.anchors);
                const int next = s_run.step + s_run.dir;
                if (next < 0) GoTo(0); else GoTo(next);
            }
            return;
        }
        s_run.missing = 0.0f;
        const float pad = 6.0f * s;
        for (int i = 0; i < targetCount; i++)
        {
            target[i].a = ImVec2(std::max(v0.x + 2.0f, target[i].a.x - pad), std::max(v0.y + 2.0f, target[i].a.y - pad));
            target[i].b = ImVec2(std::min(v1.x - 2.0f, target[i].b.x + pad), std::min(v1.y - 2.0f, target[i].b.y + pad));
        }
    }

    if (st.kind == Kind::PressSearch && host.searchOpen && !s_run.searchAtStart) { GoTo(s_run.step + 1); return; }

    // The cut-outs glide from the last step's places to this one's (one for one; a step with
    // another count of them starts where it is).
    if (!centred)
    {
        if (s_run.holeCount != targetCount || s_test)
        {
            s_run.holeCount = targetCount;
            std::copy(target, target + targetCount, s_run.holes);
        }
        else
        {
            const float k = std::min(1.0f, dt * 14.0f);
            for (int i = 0; i < targetCount; i++)
            {
                Hole& h = s_run.holes[i];
                h.a = ImVec2(h.a.x + (target[i].a.x - h.a.x) * k, h.a.y + (target[i].a.y - h.a.y) * k);
                h.b = ImVec2(h.b.x + (target[i].b.x - h.b.x) * k, h.b.y + (target[i].b.y - h.b.y) * k);
                h.outlined = target[i].outlined;
            }
        }
    }
    const Hole* holes = s_run.holes;
    const int holeCount = centred ? 0 : s_run.holeCount;

    if (!BeginLayer("##discovery_tour"))
    {
        ImGui::End();
        return;
    }
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Everything under the layer is out of reach while the tour runs; the card's buttons, drawn
    // after it, still take the pointer.
    ImGui::SetCursorScreenPos(v0);
    ImGui::SetNextItemAllowOverlap();
    ImGui::InvisibleButton("##tour_block", vp->Size);

    // The dim, with the cut-outs (none on a Peek step: what it opened is the picture).
    const ImU32 dim = IM_COL32(0, 0, 0, 150);
    if (!peek)
        DrawDim(dl, v0, v1, holes, holeCount, dim);

    // The patch notes' highlight round each outlined cut-out: a soft glow, the outline; the step's
    // number on the first.
    bool numbered = false;
    for (int h = 0; h < holeCount; h++)
    {
        if (!holes[h].outlined) continue;
        const ImVec2 a = holes[h].a, b = holes[h].b;
        const float r = 6.0f * s;
        for (int i = 3; i >= 1; i--)
            dl->AddRect(ImVec2(a.x - i * 2.0f * s, a.y - i * 2.0f * s), ImVec2(b.x + i * 2.0f * s, b.y + i * 2.0f * s),
                        Accent(0.10f * (4 - i)), r + i * 2.0f * s, 0, 2.0f * s);
        dl->AddRect(a, b, Accent(), r, 0, 2.0f * s);
        if (numbered) continue;
        numbered = true;
        const float br = 11.0f * s;
        const ImVec2 bc(std::max(v0.x + br + 2.0f, a.x), std::max(v0.y + br + 2.0f, a.y));
        dl->AddCircleFilled(bc, br + 1.5f * s, IM_COL32(20, 18, 14, 255), 24);
        dl->AddCircleFilled(bc, br, Accent(), 24);
        char num[8];
        snprintf(num, sizeof(num), "%d", s_run.step + 1);
        const ImVec2 ns = ImGui::CalcTextSize(num);
        dl->AddText(ImVec2(bc.x - ns.x * 0.5f, bc.y - ns.y * 0.5f), IM_COL32(24, 20, 12, 255), num);
    }

    // The card.
    ImFont* titleFont = host.titleFont ? host.titleFont : ImGui::GetFont();
    const std::string body = ExpandKeys((host.spoilersHidden && st.bodySpoilers) ? st.bodySpoilers : st.body, host);
    std::string hint;
    if (st.kind == Kind::PressSearch) hint = "Try it: press Ctrl+F";

    const float padX = 18.0f * s, padY = 16.0f * s, gap = 8.0f * s;
    const float cardW = std::min(400.0f * s, vp->Size.x - 24.0f * s);
    const float innerW = cardW - padX * 2.0f;
    const bool last = s_run.step == d.count - 1;
    const char* nextLabel = last ? "Done" : "Next";
    const float titleH = titleFont->FontSize;
    float bodyH = 0.0f;
    const std::vector<TextLine> lines = LayOutText(body, innerW, s, bodyH);
    const float hintH = hint.empty() ? 0.0f : ImGui::GetTextLineHeight() + 8.0f * s;
    const float buttonH = ImGui::GetFontSize() + 10.0f * s;
    const float cardH = padY + titleH + 8.0f * s + bodyH + hintH + 16.0f * s + buttonH + padY;

    // By the last cut-out (the panel a button opened), else by the first: below it if it fits,
    // else above, else beside it, on the screen and clear of every cut-out; failing that, the
    // first place on the screen.
    ImVec2 ca;
    const float m = 14.0f * s;
    if (holeCount == 0)
    {
        if (peek) ca = ImVec2(v0.x + (vp->Size.x - cardW) * 0.5f, v1.y - cardH - 28.0f * s);
        else      ca = ImVec2(v0.x + (vp->Size.x - cardW) * 0.5f, v0.y + (vp->Size.y - cardH) * 0.45f);
    }
    else
    {
        auto onScreen = [&](const ImVec2& p) {
            return p.x >= v0.x + 8.0f && p.y >= v0.y + 8.0f && p.x + cardW <= v1.x - 8.0f && p.y + cardH <= v1.y - 8.0f;
        };
        auto clear = [&](const ImVec2& p) {
            for (int h = 0; h < holeCount; h++)
                if (Overlap(p, ImVec2(p.x + cardW, p.y + cardH), holes[h].a, holes[h].b)) return false;
            return true;
        };
        auto clampX = [&](float x) { return std::clamp(x, v0.x + 8.0f, std::max(v0.x + 8.0f, v1.x - 8.0f - cardW)); };
        auto clampY = [&](float y) { return std::clamp(y, v0.y + 8.0f, std::max(v0.y + 8.0f, v1.y - 8.0f - cardH)); };
        bool found = false, anyOnScreen = false;
        ImVec2 firstOnScreen;
        const int order[2] = { holeCount - 1, 0 };
        for (int o = 0; o < (holeCount > 1 ? 2 : 1) && !found; o++)
        {
            const ImVec2 a = holes[order[o]].a, b = holes[order[o]].b;
            const float cx = clampX((a.x + b.x) * 0.5f - cardW * 0.5f);
            const float cy = clampY((a.y + b.y) * 0.5f - cardH * 0.5f);
            const ImVec2 cand[4] = { { cx, b.y + m }, { cx, a.y - m - cardH }, { b.x + m, cy }, { a.x - m - cardW, cy } };
            for (const ImVec2& p : cand)
            {
                if (!onScreen(p)) continue;
                if (!anyOnScreen) { anyOnScreen = true; firstOnScreen = p; }
                if (clear(p)) { ca = p; found = true; break; }
            }
        }
        if (!found)
        {
            const ImVec2 a = holes[holeCount - 1].a, b = holes[holeCount - 1].b;
            ca = anyOnScreen ? firstOnScreen : ImVec2((a.x + b.x) * 0.5f - cardW * 0.5f, b.y + m);
        }
    }
    ca.x = std::floor(std::clamp(ca.x, v0.x + 8.0f, std::max(v0.x + 8.0f, v1.x - 8.0f - cardW)));
    ca.y = std::floor(std::clamp(ca.y, v0.y + 8.0f, std::max(v0.y + 8.0f, v1.y - 8.0f - cardH)));
    const ImVec2 cb(ca.x + cardW, ca.y + cardH);

    const float r = 8.0f * s;
    dl->AddRectFilled(ImVec2(ca.x - 2.0f * s, ca.y + 2.0f * s), ImVec2(cb.x + 2.0f * s, cb.y + 6.0f * s), IM_COL32(0, 0, 0, 90), r);
    dl->AddRectFilled(ca, cb, ImGui::ColorConvertFloat4ToU32(ImVec4(ui::kColorPanel.x, ui::kColorPanel.y, ui::kColorPanel.z, 1.0f)), r);
    dl->AddRect(ca, cb, Accent(0.55f), r, 0, 1.0f);

    float y = ca.y + padY;
    DrawTitle(dl, titleFont, ImVec2(ca.x + padX, y), ImGui::ColorConvertFloat4ToU32(ui::kColorText), st.title);
    char count[16];
    snprintf(count, sizeof(count), "%d / %d", s_run.step + 1, d.count);
    const float countW = ImGui::CalcTextSize(count).x;
    dl->AddText(ImVec2(cb.x - padX - countW, y + (titleH - ImGui::GetTextLineHeight()) * 0.5f), Accent(), count);
    y += titleH + 8.0f * s;
    DrawText(dl, lines, ImVec2(ca.x + padX, y), innerW, s);
    y += bodyH;
    if (!hint.empty())
    {
        y += 8.0f * s;
        dl->AddText(ImVec2(ca.x + padX, y), Accent(), hint.c_str());
        y += ImGui::GetTextLineHeight();
    }
    y += 16.0f * s;

    // Skip tour at the left; Back and Next at the right.
    bool skip = false, back = false, next = false;
    ImGui::SetCursorScreenPos(ImVec2(ca.x + padX - 4.0f * s, y + 5.0f * s));
    if (!last)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, ui::kColorTextDim);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(1, 1, 1, 0.06f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(1, 1, 1, 0.10f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f * s, 0.0f));
        skip = ImGui::Button("Skip tour");
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(4);
    }
    float bx = cb.x - padX - CardButtonWidth(nextLabel, s);
    if (s_run.step > 0 && !last)
    {
        bx -= CardButtonWidth("Back", s) + gap;
        ImGui::SetCursorScreenPos(ImVec2(bx, y));
        back = CardButton("Back", false, s);
        ImGui::SameLine(0.0f, gap);
    }
    else
        ImGui::SetCursorScreenPos(ImVec2(bx, y));
    next = CardButton(nextLabel, true, s);

    // Esc leaves; Enter walks, and the arrows in the Library (not while someone types in a field).
    // In a replay the arrows move the clock, and the first step invites trying them.
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput)
    {
        const bool arrows = s_run.tour == Tour::Library;
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) skip = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) next = true;
        if (arrows && ImGui::IsKeyPressed(ImGuiKey_RightArrow, false)) next = true;
        if (arrows && ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) && s_run.step > 0) back = true;
    }
    ImGui::End();

    if (skip)      Finish(true);
    else if (next) GoTo(s_run.step + 1);
    else if (back) GoTo(s_run.step - 1);
}
} // namespace

// ─── Public ──────────────────────────────────────────────────────────────────

bool Wanted()
{
    return s_run.active || s_test || Pending(Tour::Library) || Pending(Tour::Replay);
}

void AnchorRect(const char* id, const ImVec2& min, const ImVec2& max)
{
    if (!Wanted()) return;
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (!ctx) return;
    ImGuiWindow* w = ImGui::GetCurrentWindowRead();
    s_ctx[ctx].building[id] = Rect{ min, max, w ? w->RootWindow : nullptr };
}

void AnchorLastItem(const char* id)
{
    if (!Wanted()) return;
    AnchorRect(id, ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
}

void Frame(const Host& host)
{
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if (!ctx) return;
    const double now = Now();
    CtxAnchors& c = s_ctx[ctx];
    c.frame.swap(c.building);
    c.building.clear();
    c.lastFrame = now;

    // Windows that have closed: forget their anchors, release what was bound to them.
    for (auto it = s_ctx.begin(); it != s_ctx.end();)
    {
        if (it->first != ctx && now - it->second.lastFrame > 2.0)
        {
            if (s_run.ctx == it->first) { UndoAction(); s_run = Run{}; }   // closed mid-tour: offered again later
            for (Card& card : s_card)
                if (card.ctx == it->first) card = Card{};
            it = s_ctx.erase(it);
        }
        else
            ++it;
    }

    const int t = static_cast<int>(host.tour);

    if (s_run.active)
    {
        if (s_run.tour != host.tour) return;
        if (!s_run.ctx)
        {
            if (!host.onScreen || (s_run.window && s_run.window != host.window)) return;
            s_run.ctx = ctx;
            s_run.window = host.window;
        }
        if (s_run.ctx == ctx && host.onScreen)
            DrawRun(host, c);
        return;
    }

    // The card: once a session, in one window, after the tour's screen has been up for a second.
    if (!(s_testCard[t] || (Pending(host.tour) && !s_answered[t])) || !host.onScreen) return;
    if (c.frame.find(Def(host.tour).firstAnchor) == c.frame.end()) return;
    Card& card = s_card[t];
    if (!card.ctx) card.ctx = ctx;
    if (card.ctx != ctx) return;
    card.seen += ImGui::GetIO().DeltaTime;
    if (card.seen < 1.0f && !s_testCard[t]) return;
    DrawInvitation(host);
}

bool RunningHere(Tour t, const void* window)
{
    return s_run.active && s_run.tour == t && s_run.ctx == ImGui::GetCurrentContext() &&
           (!window || s_run.window == window);
}

void Start(Tour t, const void* window)
{
    StartRun(t, window);
    RunLog::Line("tour: %s tour started from the menu", t == Tour::Library ? "library" : "replay");
}

void SetActions(Tour t, ActionFn fn) { s_actions[static_cast<int>(t)] = fn; }

void WindowClosed(const void* window)
{
    if (!window) return;
    if (s_actionOn && s_actionWindow == window) s_actionOn = nullptr;   // nothing left to undo it into
    if (s_run.active && s_run.window == window)
    {
        RunLog::Line("tour: its window closed at step %d", s_run.step + 1);
        s_run = Run{};   // offered again later, as for any window closed mid-tour
    }
}

void TestSetMode(bool on) { s_test = on; }

void TestShowCard(Tour t)
{
    s_run = Run{};
    s_testCard[static_cast<int>(t)] = true;
}

void TestGoTo(Tour t, int step)
{
    s_testCard[static_cast<int>(t)] = false;
    if (!s_run.active || s_run.tour != t) StartRun(t, nullptr);
    UndoAction();
    s_run.step = std::clamp(step, 0, Def(t).count - 1);
    s_run.entered = false;
    s_run.missing = 0.0f;
    s_run.holeCount = 0;
}

void TestStop()
{
    UndoAction();
    s_run = Run{};
    s_testCard[0] = s_testCard[1] = false;
}

int StepCount(Tour t) { return Def(t).count; }
} // namespace tour
