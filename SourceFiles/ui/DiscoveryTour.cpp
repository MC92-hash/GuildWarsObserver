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

// The look, the state and the steps of the discovery tour (DiscoveryTour.h).

namespace tour
{
namespace
{
// ─── The steps ───────────────────────────────────────────────────────────────
//
// Draft wording: the owner rewrites it. An anchor list is one or more anchor names joined by '|'
// (the cut-out covers them all); none is a card in the middle of the screen. A Peek step has no
// dim at all: the screen its action opened is the thing to look at, the card sits at the bottom.
// An action is the host's (SetActions): done as the step opens, undone as it closes.

enum class Kind { Read, PressPlay, PressSearch, Peek };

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

const Step kReplaySteps[] = {
    { "replay.bar.##PlayPause|replay.bar.##Speed", "Play",
      "Play and pause here. The speed goes from 0.25x to 8x.", nullptr, Kind::PressPlay },
    { "replay.bar.##Scrub", "Jump around",
      "Drag to move in time. Right-click to add a bookmark or copy a link to that moment.", nullptr, Kind::Read },
    { "replay.ribbon.group.Overlays", "What's on screen",
      "Turn names, skill icons, range rings and fog of war on and off.", nullptr, Kind::Read },
    { "replay.ribbon.Skill Lasers", "Who's casting at whom",
      "Lasers draw a line from each caster to their target, so you can see a spike come together.",
      nullptr, Kind::Read },
    { "replay.ribbon.Lord damage", "Lord damage",
      "Who hit the Guild Lord, with which skills. It counts at the 28:00 tiebreak. "
      "The Combat Log, Stats and Breakdown sit next to it.",
      "Who hit the Guild Lord, with which skills. It shows once you reveal the result. "
      "The Combat Log, Stats and Breakdown sit next to it.", Kind::Read },
    { "replay.ribbon.search", "Can't find a button?",
      "The search finds every panel and option.", nullptr, Kind::PressSearch },
    { "replay.ribbon.group.Camera", "Camera",
      "Let the auto camera follow the action, or right-click any player and choose Follow player.",
      nullptr, Kind::Read },
    { "replay.bar.##Highlights", "Short on time?",
      "Highlights plays only the key moments.",
      "Highlights plays only the key moments. It unlocks once you reveal the result.", Kind::Read },
    { "replay.bar.##Share|replay.bar.##ShareMore", "Share a moment",
      "Copy a link to this exact moment and camera, or make a GIF clip.", nullptr, Kind::Read },
    { "replay.ribbon.Settings", "Make it yours",
      "Graphics, interface and keyboard shortcuts live here.", nullptr, Kind::Read },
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
      "One minute to see the controls.", "replay.bar.##PlayPause" },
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

struct Run
{
    bool active = false;
    Tour tour = Tour::Library;
    const void* window = nullptr;   // wanted host window (null = any)
    ImGuiContext* ctx = nullptr;    // bound context (null = not yet)
    int step = 0;
    int dir = 1;
    bool entered = false;           // the step's first frame has been seen
    bool playingAtStart = false;
    bool searchAtStart = false;
    float missing = 0.0f;           // seconds the step's anchor has been absent
    bool rectValid = false;
    ImVec2 ra, rb;                  // the cut-out as drawn (glides to the step's)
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

void UndoAction()
{
    if (!s_actionOn) return;
    const char* a = s_actionOn;
    s_actionOn = nullptr;
    if (ActionFn fn = s_actions[static_cast<int>(s_actionTour)]) fn(a, false);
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

// The union of a step's anchors on this frame; false if none is there. The windows that hold them
// come to the front: a panel lying over the play bar must not fill the cut-out.
bool StepRect(const CtxAnchors& c, const char* anchors, ImVec2& a, ImVec2& b)
{
    bool any = false;
    const char* p = anchors;
    while (p && *p)
    {
        const char* bar = std::strchr(p, '|');
        const std::string name = bar ? std::string(p, bar) : std::string(p);
        auto it = c.frame.find(name);
        if (it != c.frame.end())
        {
            if (it->second.root) ImGui::BringWindowToDisplayFront(it->second.root);
            if (!any) { a = it->second.a; b = it->second.b; any = true; }
            else
            {
                a = ImVec2(std::min(a.x, it->second.a.x), std::min(a.y, it->second.a.y));
                b = ImVec2(std::max(b.x, it->second.b.x), std::max(b.y, it->second.b.y));
            }
        }
        p = bar ? bar + 1 : nullptr;
    }
    return any;
}

ImU32 Accent(float alpha = 1.0f)
{
    ImVec4 c = ui::kColorAccent;
    c.w *= alpha;
    return ImGui::ColorConvertFloat4ToU32(c);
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
        s_run.playingAtStart = host.isPlaying;
        s_run.searchAtStart = host.searchOpen;
        if (st.action)
        {
            ActionFn fn = s_actions[static_cast<int>(s_run.tour)];
            if (!fn || !fn(st.action, true))
            {
                RunLog::Line("tour: step %d (%s) refused, passed over", s_run.step + 1, st.action);
                const int next = s_run.step + s_run.dir;
                GoTo(next < 0 ? 0 : next);
                return;
            }
            s_actionOn = st.action;
            s_actionTour = s_run.tour;
        }
    }

    // Where the step points. A widget that is not on screen for half a second (a collapsed
    // panel, an empty list) is passed over in the direction of travel.
    ImVec2 ta, tb;
    const bool centred = st.anchors == nullptr;
    const bool peek = st.kind == Kind::Peek;
    if (!centred)
    {
        if (!StepRect(c, st.anchors, ta, tb))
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
        ta = ImVec2(std::max(v0.x + 2.0f, ta.x - pad), std::max(v0.y + 2.0f, ta.y - pad));
        tb = ImVec2(std::min(v1.x - 2.0f, tb.x + pad), std::min(v1.y - 2.0f, tb.y + pad));
    }

    if (st.kind == Kind::PressPlay && host.isPlaying != s_run.playingAtStart) { GoTo(s_run.step + 1); return; }
    if (st.kind == Kind::PressSearch && host.searchOpen && !s_run.searchAtStart) { GoTo(s_run.step + 1); return; }

    // The cut-out glides from the last step's place to this one's.
    if (!centred)
    {
        if (!s_run.rectValid || s_test) { s_run.ra = ta; s_run.rb = tb; s_run.rectValid = true; }
        else
        {
            const float k = std::min(1.0f, dt * 14.0f);
            s_run.ra = ImVec2(s_run.ra.x + (ta.x - s_run.ra.x) * k, s_run.ra.y + (ta.y - s_run.ra.y) * k);
            s_run.rb = ImVec2(s_run.rb.x + (tb.x - s_run.rb.x) * k, s_run.rb.y + (tb.y - s_run.rb.y) * k);
        }
    }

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

    // The dim, with the hole.
    const ImU32 dim = IM_COL32(0, 0, 0, 150);
    if (peek)
    {
        // No dim: the page the step opened is the picture.
    }
    else if (centred)
        dl->AddRectFilled(v0, v1, dim);
    else
    {
        const ImVec2 a = s_run.ra, b = s_run.rb;
        dl->AddRectFilled(v0, ImVec2(v1.x, a.y), dim);
        dl->AddRectFilled(ImVec2(v0.x, b.y), v1, dim);
        dl->AddRectFilled(ImVec2(v0.x, a.y), ImVec2(a.x, b.y), dim);
        dl->AddRectFilled(ImVec2(b.x, a.y), ImVec2(v1.x, b.y), dim);

        // The patch notes' highlight: a soft glow, the outline, the step's number.
        const float r = 6.0f * s;
        for (int i = 3; i >= 1; i--)
            dl->AddRect(ImVec2(a.x - i * 2.0f * s, a.y - i * 2.0f * s), ImVec2(b.x + i * 2.0f * s, b.y + i * 2.0f * s),
                        Accent(0.10f * (4 - i)), r + i * 2.0f * s, 0, 2.0f * s);
        dl->AddRect(a, b, Accent(), r, 0, 2.0f * s);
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
    const char* body = (host.spoilersHidden && st.bodySpoilers) ? st.bodySpoilers : st.body;
    std::string hint;
    if (st.kind == Kind::PressPlay)   hint = std::string("Try it: press ") + (host.playKey ? host.playKey : "Space");
    if (st.kind == Kind::PressSearch) hint = "Try it: press Ctrl+F";

    const float padX = 18.0f * s, padY = 16.0f * s, gap = 8.0f * s;
    const float cardW = std::min(380.0f * s, vp->Size.x - 24.0f * s);
    const float innerW = cardW - padX * 2.0f;
    const bool last = s_run.step == d.count - 1;
    const char* nextLabel = last ? "Done" : "Next";
    const float titleH = titleFont->FontSize;
    const float bodyH = ImGui::CalcTextSize(body, nullptr, false, innerW).y;
    const float hintH = hint.empty() ? 0.0f : ImGui::GetTextLineHeight() + 8.0f * s;
    const float buttonH = ImGui::GetFontSize() + 10.0f * s;
    const float cardH = padY + titleH + 8.0f * s + bodyH + hintH + 16.0f * s + buttonH + padY;

    // Below the cut-out if it fits, else above, else beside it, kept on the screen.
    ImVec2 ca;
    const float m = 14.0f * s;
    if (peek)
        ca = ImVec2(v0.x + (vp->Size.x - cardW) * 0.5f, v1.y - cardH - 28.0f * s);
    else if (centred)
        ca = ImVec2(v0.x + (vp->Size.x - cardW) * 0.5f, v0.y + (vp->Size.y - cardH) * 0.45f);
    else
    {
        const ImVec2 a = s_run.ra, b = s_run.rb;
        const float cx = (a.x + b.x) * 0.5f - cardW * 0.5f;
        if (b.y + m + cardH <= v1.y - 8.0f)       ca = ImVec2(cx, b.y + m);
        else if (a.y - m - cardH >= v0.y + 8.0f)  ca = ImVec2(cx, a.y - m - cardH);
        else if (b.x + m + cardW <= v1.x - 8.0f)  ca = ImVec2(b.x + m, (a.y + b.y) * 0.5f - cardH * 0.5f);
        else                                      ca = ImVec2(a.x - m - cardW, (a.y + b.y) * 0.5f - cardH * 0.5f);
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
    dl->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(ca.x + padX, y),
                ImGui::ColorConvertFloat4ToU32(ui::kColorTextDim), body, nullptr, innerW);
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

    // Esc leaves; Enter and the arrows walk (not while someone types in a field).
    const ImGuiIO& io = ImGui::GetIO();
    if (!io.WantTextInput)
    {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) skip = true;
        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false)) next = true;
        if (ImGui::IsKeyPressed(ImGuiKey_RightArrow, false) && st.kind != Kind::PressPlay) next = true;
        if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow, false) && s_run.step > 0) back = true;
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
    s_run.rectValid = false;
}

void TestStop()
{
    UndoAction();
    s_run = Run{};
    s_testCard[0] = s_testCard[1] = false;
}

int StepCount(Tour t) { return Def(t).count; }
} // namespace tour
