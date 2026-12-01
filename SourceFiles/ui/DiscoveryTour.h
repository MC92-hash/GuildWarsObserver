#pragma once

// =================================================================================================
// THE DISCOVERY TOUR [2026-11-29]
//
// A short guided tour for people new to the app: the rest of the window dims, a bright cut-out
// sits over the REAL button, and a small card says what it does. It has the look of the patch
// notes' highlights (outlined box, number badge), in the theme's own accent.
//
// Two tours, each offered once with a "Want a quick tour?" card (Show me / Later / No thanks):
//   - the Library tour, on the new Library page once it has matches;
//   - the Replay tour, the first time a replay window is ready.
// Their state lives in config.ini (SetupConfig::tour_library / tour_replay), apart from
// first_launch_complete, so users who already had the app get the card once too.
//
// HOW A BUTTON TAKES PART. Where it is drawn, the screen names it:
//     tour::AnchorLastItem("library.update");            // after an ImGui item
//     tour::AnchorRect("app.tabs", min, max);            // or any rectangle
// Every replay panel that keeps its place (ReplayPanelLayout::TrackWindow) is named
// "replay.panel.<its layout key>" without a line of its own.
// It costs nothing once both tours are settled. Each host calls tour::Frame() last in its frame,
// before ImGui::Render(); the tour draws there, over everything, in that window's own context.
//
// The plan, the step lists and the owner's decisions: gwobserver-private docs/DISCOVERY_TOUR_PLAN.md.
// =================================================================================================

#include "imgui.h"

namespace tour
{
enum class Tour : int { Library = 0, Replay = 1 };

// Where a widget is on this frame, in screen coordinates.
void AnchorRect(const char* id, const ImVec2& min, const ImVec2& max);
void AnchorLastItem(const char* id);

// Is anyone listening? (A host may skip building an anchor's name when it is not.)
bool Wanted();

struct Host
{
    Tour tour = Tour::Library;
    const void* window = nullptr;   // the replay window; null for the Library
    bool onScreen = true;           // the tour's screen is the one showing (the Library page, a ready replay)
    bool searchOpen = false;        // replay: the ribbon's search is open (the "press Ctrl+F" step)
    bool spoilersHidden = false;    // replay: the result is hidden for this match
    // A shortcut as bound, for the steps that name one as {playPause}: "Space", "" when unbound. The
    // text stays valid until the next call.
    const char* (*keyName)(const char* id) = nullptr;
    ImFont* titleFont = nullptr;    // a bold face from THIS context's atlas; null = the current font
};

// Last in the host's frame: draws the invitation card or the running tour.
void Frame(const Host& host);

// The tour is running in this window (the replay ribbon stays open meanwhile).
bool RunningHere(Tour t, const void* window);

// A step can ask its host to do something for it ("details.stats": open the Stats page) and undo it
// when the step closes (start = false). Answering false to a start passes the step over (the page
// is locked, say). `window` is the host the tour runs in (Host::window). The host registers its
// handler once.
using ActionFn = bool (*)(const char* action, bool start, const void* window);
void SetActions(Tour t, ActionFn fn);

// A host window is being destroyed: what the tour holds on it is dropped, never undone into it.
void WindowClosed(const void* window);

// Help > Take the tour again: starts now, no card; binds to the first host of that tour that is
// on screen (or to `window`, when given).
void Start(Tour t, const void* window = nullptr);

// ─── DEV TOOL (GWO_LIBRARY_SHOT_TOUR, GWO_TOUR_SHOT) ─────────────────────────
// Test mode: nothing is saved, the card shows at once, the cut-out does not glide.
void TestSetMode(bool on);
void TestShowCard(Tour t);
void TestGoTo(Tour t, int step);   // run the tour at that step (0-based)
void TestStop();
int  StepCount(Tour t);
} // namespace tour
