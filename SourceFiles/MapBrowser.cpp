// MapBrowser.cpp

#include "pch.h"
#include "MapBrowser.h"
#include "draw_dat_browser.h"
#include "GuiGlobalConstants.h"
#include "Net/S3Auth.h"
#include "draw_gui_for_open_dat_file.h"
#include "draw_dat_load_progress_bar.h"
#include "draw_picking_info.h"
#include "draw_ui.h"
#include "draw_sync_status.h"
#include "draw_update_panel.h"
#include "draw_first_launch.h"
#include "SetupConfig.h"
#include "draw_timeline.h"
#include "animation_state.h"
#include "ModelViewer/ModelViewer.h"
#include "TextureCache.h"
#include "FontConfig.h"
#include "SkillDatabase.h"
#include "draw_replay_browser.h"
#include "CursorSystem.h"
#include "RunLog.h"
#include "WardrobeApp.h"
#include "Meta/MetaModule.h"
#include "Trials/TrialsModule.h"
#include "LiveSource.h"
#include "UrlProtocol.h"
#include "MatchLink.h"
#include "ReplaySync.h"
#include "MatchRatings.h"
#include "MatchNotes.h"
#include "SpoilerFree.h"
#include "ui/DiscoveryTour.h"
#include "LibraryFonts.h"

extern void ExitMapBrowser() noexcept;
extern std::string g_commsBadgeHoverTest;   // draw_replay_browser.cpp
extern ImVec2 g_commsBadgeHoverPos;
extern bool g_ratingSortTest;
extern bool g_myMatchesTest;
extern std::string g_libraryPageTestSelect;   // draw_library_page.inl
extern std::string g_libraryPageTestMenu;
void LibraryPageTestFilters(bool on);
bool LibraryStatsTest(const std::string& cmd);   // draw_library_page.inl

// ---------------------------------------------------------------------------
// DEV TOOL: GWO_LIBRARY_SHOT=<folder for the pictures>|<match folder>. The Library window, off
// every monitor and never activated: library.png (sorted on Rating), library_tooltip.png (ImGui's
// pointer, not the real cursor, on that match's voice comms badge), library_mine.png (My matches
// > With voice comms ticked), then it closes.
// ---------------------------------------------------------------------------
void MapBrowser::LibraryShotSelfTest()
{
    static bool init = false, on = false;
    static std::filesystem::path dir;
    static std::string folder;
    static double t0 = 0.0;
    static int stage = 0;
    const double now = GetTickCount64() / 1000.0;
    if (!init)
    {
        init = true;
        char buf[2048] = {};
        if (GetEnvironmentVariableA("GWO_LIBRARY_SHOT", buf, sizeof(buf)) == 0) return;
        std::string v = buf;
        const size_t bar = v.find('|');
        dir = std::filesystem::path(v.substr(0, bar));
        if (bar != std::string::npos) folder = v.substr(bar + 1);
        on = true;
        t0 = now;
        // Two matches rated 4, the one with comms and one without, to show the stars aligned and
        // the comms one first among equals (the test script restores ratings.json afterwards).
        char rate[512] = {};
        if (GetEnvironmentVariableA("GWO_LIBRARY_SHOT_RATE", rate, sizeof(rate)) > 0 && rate[0])
        {
            MatchRatings::Get().SetRating(folder, 4);
            MatchRatings::Get().SetRating(rate, 4);
            MatchNotes::Get().SetNote(folder, "Self-test note");   // the notes column and filter (notes.json restored too)
        }
        if (HWND h = m_deviceResources->GetWindow())
        {
            RECT r = {0, 0, 2400, 1000};
            AdjustWindowRect(&r, GetWindowLong(h, GWL_STYLE), FALSE);
            SetWindowPos(h, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
            ShowWindow(h, SW_SHOWNOACTIVATE);
        }
        RunLog::Line("library-shot: pictures to '%s', badge of '%s'", dir.string().c_str(), folder.c_str());
    }
    if (!on) return;
    auto shot = [&](const char* name) {
        DirectX::ScratchImage img;
        if (SUCCEEDED(DirectX::CaptureTexture(m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext(),
                                              m_deviceResources->GetRenderTarget(), img)))
            DirectX::SaveToWICFile(*img.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE,
                                   DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), (dir / name).c_str());
        RunLog::Line("library-shot: picture '%s'", (dir / name).string().c_str());
    };
    const double t = now - t0;

    // GWO_LIBRARY_SHOT_PAGE=1 [2026-11-22]: the Library page instead, with the given match selected,
    // at GWO_LIBRARY_SHOT_SIZE (default 1800x1080, the mockup's): page.png, page_filters.png (a few
    // filters on, the Skills menu open), page_menu_map.png (the Map menu), page_spoilers.png
    // (Spoiler-free on; the test script restores settings/spoilers.json and gui_settings.ini).
    // GWO_LIBRARY_SHOT_STATS=1 [2026-11-26]: the match's Statistics page (V48) instead, with the given
    // match, at GWO_LIBRARY_SHOT_SIZE (default 1920x1400, the mockup's reference): Explore on the
    // mockup's five indicators, the picker, the Table, other indicators, a range with the timeline,
    // Clear all and Undo, a narrow window. Each step waits for the page's analysis. The test script
    // restores stats_selection.txt and stats_favourites.txt afterwards.
    static const bool statsShots = GetEnvironmentVariableA("GWO_LIBRARY_SHOT_STATS", nullptr, 0) > 0;
    if (statsShots)
    {
        struct Step { const char* cmds; const char* picture; };
        static const Step kSteps[] = {
            { "select:base:dealt,base:ints,base:healed,base:prevented,kd_blocked|active:base:ints|agent:Komugi And Meruem", "stats_explore.png" },
            { "picker:Defense", "stats_picker.png" },
            { "picker:-|table:1", "stats_table.png" },
            { "table:0|active:base:dealt", "stats_dealt.png" },
            { "active:base:healed", "stats_healed.png" },
            { "active:kd_blocked|agent:", "stats_kd_blocked.png" },
            { "active:base:prevented|agent:", "stats_prevented.png" },
            { "active:base:ints|agent:Komugi And Meruem|range:240,360|timeline:1", "stats_range.png" },
            { "timeline:0|full|perminute:1|table:1", "stats_table_perminute.png" },
            { "perminute:0|table:0|clear", "stats_cleared.png" },
            { "table:1", "stats_cleared_table.png" },
            { "table:0|undo", "stats_undo.png" },
            { "picker:-|search:energy|picker:Defense", "stats_search.png" },
            { "search:|picker:-|select:base:dealt,base:ints,base:healed,base:prevented,kd_blocked,base:taken,base:deaths,int_accuracy,int_reaction,en_denied,cond_inflicted_total,heal_effective,act_lord_damage|active:int_reaction", "stats_many.png" },
            { "table:1", "stats_many_table.png" },
        };
        // GWO_LIBRARY_SHOT_STATS_STEPS="cmds=picture.png;cmds=picture.png" replaces the steps above
        // (cmds as LibraryStatsTest takes them, joined by '|'), then the run closes.
        static std::vector<std::pair<std::string, std::string>> steps = [] {
            std::vector<std::pair<std::string, std::string>> v;
            char custom[4096] = {};
            if (GetEnvironmentVariableA("GWO_LIBRARY_SHOT_STATS_STEPS", custom, sizeof(custom)) > 0)
            {
                const std::string s = custom;
                for (size_t i = 0; i < s.size();)
                {
                    size_t j = s.find(';', i);
                    if (j == std::string::npos) j = s.size();
                    const std::string item = s.substr(i, j - i);
                    const size_t eq = item.rfind('=');
                    if (eq != std::string::npos) v.push_back({ item.substr(0, eq), item.substr(eq + 1) });
                    i = j + 1;
                }
            }
            if (v.empty())
                for (const Step& st : kSteps) v.push_back({ st.cmds, st.picture });
            return v;
        }();
        static const bool customSteps = GetEnvironmentVariableA("GWO_LIBRARY_SHOT_STATS_STEPS", nullptr, 0) > 0;
        static int step = -1;
        static double stepAt = 0.0;
        if (stage == 0 && t > 8.0)
        {
            int w = 1920, hgt = 1400;
            char sz[64] = {};
            if (GetEnvironmentVariableA("GWO_LIBRARY_SHOT_SIZE", sz, sizeof(sz)) > 0) sscanf_s(sz, "%dx%d", &w, &hgt);
            if (HWND h = m_deviceResources->GetWindow())
            {
                RECT r = {0, 0, w, hgt};
                AdjustWindowRect(&r, GetWindowLong(h, GWL_STYLE), FALSE);
                SetWindowPos(h, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
            }
            GuiGlobalConstants::replay_library_legacy = 0;
            SpoilerFree::Get().SetEnabled(false);
            g_libraryPageTestSelect = folder;
            stage = 1;
        }
        else if (stage == 1 && t > 11.0)
        {
            LibraryStatsTest("open");
            stage = 2;
            stepAt = now;
        }
        else if (stage == 2 && LibraryStatsTest("ready") && now - stepAt > 1.0)
        {
            // One step a second and a half: its commands, then its picture two frames' worth later.
            if (step >= 0 && now - stepAt > 1.5)
            {
                shot(steps[step].second.c_str());
                step++;
                stepAt = now;
                if (step >= (int)steps.size()) { stage = customSteps ? 6 : 3; return; }
                std::string cmds = steps[step].first;
                for (size_t i = 0; i <= cmds.size();)
                {
                    size_t j = cmds.find('|', i);
                    if (j == std::string::npos) j = cmds.size();
                    if (j > i) LibraryStatsTest(cmds.substr(i, j - i));
                    i = j + 1;
                }
            }
            else if (step < 0)
            {
                step = 0;
                stepAt = now;
                std::string cmds = steps[0].first;
                for (size_t i = 0; i <= cmds.size();)
                {
                    size_t j = cmds.find('|', i);
                    if (j == std::string::npos) j = cmds.size();
                    if (j > i) LibraryStatsTest(cmds.substr(i, j - i));
                    i = j + 1;
                }
            }
        }
        else if (stage == 2 && t > 240.0)
        {
            RunLog::Line("library-shot: the Statistics page's analysis never became ready");
            stage = 3;
        }
        else if (stage == 3)
        {
            // Narrow: the page stacked.
            if (HWND h = m_deviceResources->GetWindow())
            {
                RECT r = {0, 0, 1280, 900};
                AdjustWindowRect(&r, GetWindowLong(h, GWL_STYLE), FALSE);
                SetWindowPos(h, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
            }
            LibraryStatsTest("select:base:dealt,base:ints,base:healed,base:prevented,kd_blocked");
            LibraryStatsTest("active:base:ints");
            LibraryStatsTest("table:0");
            stepAt = now;
            stage = 4;
        }
        else if (stage == 4 && now - stepAt > 2.5) { shot("stats_narrow.png"); SpoilerFree::Get().SetEnabled(true); stage = 5; stepAt = now; }
        else if (stage == 5 && now - stepAt > 1.5) { shot("stats_spoilers.png"); stage = 6; stepAt = now; }
        else if (stage == 6 && now - stepAt > 0.5)
        {
            stage = 7;
            if (HWND h = m_deviceResources->GetWindow()) PostMessage(h, WM_CLOSE, 0, 0);
        }
        return;
    }

    // GWO_LIBRARY_SHOT_TOUR=1 [2026-11-29]: the discovery tour on the Library page (ui/DiscoveryTour.h),
    // with the given match selected, at GWO_LIBRARY_SHOT_SIZE (default 1600x900): tour_library_card.png
    // (the invitation), then tour_library_01.png .. one per step. Test mode: config.ini is never written.
    static const bool tourShots = GetEnvironmentVariableA("GWO_LIBRARY_SHOT_TOUR", nullptr, 0) > 0;
    if (tourShots)
    {
        static double next = 0.0;
        static int k = 0;
        static bool spoilersWere = false;
        static int legacyWas = 0;
        if (stage == 0 && t > 8.0)
        {
            int w = 1600, hgt = 900;
            char sz[64] = {};
            if (GetEnvironmentVariableA("GWO_LIBRARY_SHOT_SIZE", sz, sizeof(sz)) > 0)
                sscanf_s(sz, "%dx%d", &w, &hgt);
            if (HWND h = m_deviceResources->GetWindow())
            {
                RECT r = {0, 0, w, hgt};
                AdjustWindowRect(&r, GetWindowLong(h, GWL_STYLE), FALSE);
                SetWindowPos(h, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
            }
            legacyWas = GuiGlobalConstants::replay_library_legacy;
            spoilersWere = SpoilerFree::Get().Enabled();
            GuiGlobalConstants::replay_library_legacy = 0;
            SpoilerFree::Get().SetEnabled(false);
            g_libraryPageTestSelect = folder;
            tour::TestSetMode(true);
            stage = 1;
            next = t + 4.0;
        }
        else if (stage == 1 && t > next)
        {
            tour::TestShowCard(tour::Tour::Library);
            stage = 2;
            next = t + 1.0;
        }
        else if (stage == 2 && t > next)
        {
            shot("tour_library_card.png");
            stage = 3;
            next = t + 0.3;
        }
        else if (stage == 3 && t > next)
        {
            const int step = k / 2;
            if (step >= tour::StepCount(tour::Tour::Library))
            {
                tour::TestStop();
                SpoilerFree::Get().SetEnabled(spoilersWere);
                GuiGlobalConstants::replay_library_legacy = legacyWas;
                stage = 4;
                if (HWND h = m_deviceResources->GetWindow()) PostMessage(h, WM_CLOSE, 0, 0);
                return;
            }
            if (k % 2 == 0)
            {
                tour::TestGoTo(tour::Tour::Library, step);
                next = t + 3.0;   // long enough for an animated step (the Stats demo changes every 2.5 s)
            }
            else
            {
                char name[64];
                snprintf(name, sizeof(name), "tour_library_%02d.png", step + 1);
                shot(name);
                next = t + 0.3;
            }
            k++;
        }
        return;
    }

    static const bool page = GetEnvironmentVariableA("GWO_LIBRARY_SHOT_PAGE", nullptr, 0) > 0;
    if (page)
    {
        static bool spoilersWere = false;
        // The two menus pictured (GWO_LIBRARY_SHOT_MENU1 / 2, "menu" or "menu:typed text"), else Skills and Map.
        auto shotMenu = [](const char* var, const char* fallback) {
            char v[128] = {};
            return std::string(GetEnvironmentVariableA(var, v, sizeof(v)) > 0 ? v : fallback);
        };
        auto size = [&] {
            int w = 1800, hgt = 1080;
            char sz[64] = {};
            if (GetEnvironmentVariableA("GWO_LIBRARY_SHOT_SIZE", sz, sizeof(sz)) > 0)
                sscanf_s(sz, "%dx%d", &w, &hgt);
            if (HWND h = m_deviceResources->GetWindow())
            {
                RECT r = {0, 0, w, hgt};
                AdjustWindowRect(&r, GetWindowLong(h, GWL_STYLE), FALSE);
                SetWindowPos(h, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
            }
        };
        if (stage == 0 && t > 8.0)
        {
            size();
            GuiGlobalConstants::replay_library_legacy = 0;
            spoilersWere = SpoilerFree::Get().Enabled();   // results shown until the spoilers picture
            SpoilerFree::Get().SetEnabled(false);
            g_libraryPageTestSelect = folder;
            stage = 1;
        }
        else if (stage == 1 && t > 12.0)
        {
            shot("page.png");
            LibraryPageTestFilters(true);
            g_libraryPageTestMenu = shotMenu("GWO_LIBRARY_SHOT_MENU1", "skills");
            stage = 2;
        }
        else if (stage == 2 && t > 14.5) { shot("page_filters.png"); g_libraryPageTestMenu = shotMenu("GWO_LIBRARY_SHOT_MENU2", "map"); stage = 3; }
        else if (stage == 3 && t > 17.0)
        {
            shot("page_menu_map.png");
            g_libraryPageTestMenu = "-";
            LibraryPageTestFilters(false);
            SpoilerFree::Get().SetEnabled(true);
            stage = 4;
        }
        else if (stage == 4 && t > 19.0) { shot("page_spoilers.png"); SpoilerFree::Get().SetEnabled(spoilersWere); stage = 5; }
        else if (stage == 5 && t > 19.5)
        {
            stage = 6;
            if (HWND h = m_deviceResources->GetWindow()) PostMessage(h, WM_CLOSE, 0, 0);
        }
        return;
    }
    // The list sorted on Rating (as one click on its header), the badge's tooltip, then the
    // Filters panel with "My matches" > "With voice comms" ticked.
    if (stage == 0 && t > 9.0)
    {
        g_ratingSortTest = true;
        stage = 1;
        // Again: the size given while the window opens does not hold.
        if (HWND h = m_deviceResources->GetWindow())
        {
            RECT r = {0, 0, 2400, 1000};
            AdjustWindowRect(&r, GetWindowLong(h, GWL_STYLE), FALSE);
            SetWindowPos(h, HWND_BOTTOM, 20000, 20000, r.right - r.left, r.bottom - r.top, SWP_NOACTIVATE);
        }
    }
    else if (stage == 1 && t > 12.0) { shot("library.png"); g_commsBadgeHoverTest = "##header"; stage = 2; }   // the NOTES header's tooltip
    else if (stage == 2 && t > 16.0) { shot("library_tooltip.png"); g_commsBadgeHoverTest.clear(); g_myMatchesTest = true; stage = 3; }
    else if (stage == 3 && t > 19.0) { shot("library_mine.png"); stage = 4; }
    else if (stage == 4 && t > 19.5)
    {
        stage = 5;
        if (HWND h = m_deviceResources->GetWindow()) PostMessage(h, WM_CLOSE, 0, 0);
    }
}

static std::string GetFontBasePath()
{
    wchar_t exePath[MAX_PATH];
    GetModuleFileNameW(nullptr, exePath, MAX_PATH);
    auto dir = std::filesystem::path(exePath).parent_path();
    for (int i = 0; i < 5; i++)
    {
        if (std::filesystem::exists(dir / "Textures" / "Fonts"))
            return (dir / "Textures" / "Fonts").string();
        if (!dir.has_parent_path() || dir == dir.parent_path()) break;
        dir = dir.parent_path();
    }
    return "";
}

static void MergeUnicodeFallback(ImFontAtlas* atlas, float fontSize)
{
    ImFontConfig mergeConfig;
    mergeConfig.MergeMode = true;
    mergeConfig.PixelSnapH = true;

    // Symbols & geometric shapes (▶, ■, ●, arrows, etc.)
    static const ImWchar symbolRanges[] = {
        0x2190, 0x21FF,   // Arrows
        0x2200, 0x22FF,   // Mathematical Operators
        0x2300, 0x23FF,   // Miscellaneous Technical
        0x2500, 0x257F,   // Box Drawing
        0x2580, 0x259F,   // Block Elements
        0x25A0, 0x25FF,   // Geometric Shapes (includes ▶ U+25B6)
        0x2600, 0x26FF,   // Miscellaneous Symbols
        0x2700, 0x27BF,   // Dingbats
        0, 0
    };

    const char* symbolFonts[] = {
        "C:\\Windows\\Fonts\\seguisym.ttf",  // Segoe UI Symbol
        "C:\\Windows\\Fonts\\segoeui.ttf",   // Segoe UI
        "C:\\Windows\\Fonts\\arial.ttf",     // Arial (basic symbols)
    };

    // Only merge if there's already a font loaded in the atlas
    if (atlas->Fonts.Size == 0)
        return;

    for (const char* path : symbolFonts)
    {
        if (std::filesystem::exists(path))
        {
            auto* f = atlas->AddFontFromFileTTF(path, fontSize, &mergeConfig, symbolRanges);
            if (!f) continue;  // font load failed, try next
            break;
        }
    }

    // Extended Latin, Greek, Cyrillic, CJK
    static const ImWchar cjkRanges[] = {
        0x0100, 0x024F,   // Latin Extended-A + B
        0x0250, 0x02AF,   // IPA Extensions
        0x1E00, 0x1EFF,   // Latin Extended Additional
        0x0370, 0x03FF,   // Greek and Coptic
        0x0400, 0x04FF,   // Cyrillic
        0x0500, 0x052F,   // Cyrillic Supplement
        0x3000, 0x30FF,   // CJK Symbols, Hiragana, Katakana
        0x3100, 0x312F,   // Bopomofo
        0x31F0, 0x31FF,   // Katakana Phonetic Extensions
        0xAC00, 0xD7A3,   // Hangul Syllables
        0x3131, 0x318E,   // Hangul Compatibility Jamo
        0x4E00, 0x9FFF,   // CJK Unified Ideographs
        0xFF00, 0xFFEF,   // Halfwidth and Fullwidth Forms
        0, 0
    };

    const char* cjkFallbacks[] = {
        "C:\\Windows\\Fonts\\malgun.ttf",
        "C:\\Windows\\Fonts\\meiryo.ttc",
        "C:\\Windows\\Fonts\\msgothic.ttc",
        "C:\\Windows\\Fonts\\YuGothR.ttc",
    };

    for (const char* path : cjkFallbacks)
    {
        if (std::filesystem::exists(path))
        {
            auto* f = atlas->AddFontFromFileTTF(path, fontSize, &mergeConfig, cjkRanges);
            if (!f) continue;  // font load failed, try next
            return;
        }
    }
}

static void LoadSelectedFont(float fontSize)
{
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->Clear();
    LibraryFonts::SetFaces(std::string(), std::string());   // set again below when the font has files
    GuiGlobalConstants::display_font_count = 0;   // the rungs point into the atlas just cleared

    int idx = GuiGlobalConstants::saved_font_index;
    if (idx < 0 || idx >= g_fontTableCount)
        idx = 0;

    const FontEntry& entry = g_fontTable[idx];
    bool loaded = false;

    if (entry.fileName != nullptr)
    {
        std::string fullPath;
        if (entry.isSystemFont)
            fullPath = std::string("C:\\Windows\\Fonts\\") + entry.fileName;
        else
        {
            std::string base = GetFontBasePath();
            if (!base.empty())
                fullPath = base + "\\" + entry.fileName;
        }

        if (!fullPath.empty() && std::filesystem::exists(fullPath))
        {
            auto* font = io.Fonts->AddFontFromFileTTF(fullPath.c_str(), fontSize);
            if (font)
                loaded = true;
        }
    }

    if (!loaded)
        io.Fonts->AddFontDefault();

    MergeUnicodeFallback(io.Fonts, fontSize);

    // Load bold variant for UI elements that need it
    GuiGlobalConstants::boldFont = nullptr;
    if (entry.boldFileName != nullptr)
    {
        std::string boldPath;
        if (entry.isSystemFont)
            boldPath = std::string("C:\\Windows\\Fonts\\") + entry.boldFileName;
        else
        {
            std::string base = GetFontBasePath();
            if (!base.empty())
                boldPath = base + "\\" + entry.boldFileName;
        }

        if (!boldPath.empty() && std::filesystem::exists(boldPath))
        {
            GuiGlobalConstants::boldFont = io.Fonts->AddFontFromFileTTF(boldPath.c_str(), fontSize);
            MergeUnicodeFallback(io.Fonts, fontSize);
        }
    }

    // Load Roboto Mono for tabular/monospace elements (card gallery comp counts, stats, etc.)
    GuiGlobalConstants::monoFont = nullptr;
    GuiGlobalConstants::monoBoldFont = nullptr;
    {
        std::string base = GetFontBasePath();
        if (!base.empty())
        {
            std::string monoPath = base + "\\RobotoMono-Regular.ttf";
            std::string monoBoldPath = base + "\\RobotoMono-Bold.ttf";
            if (std::filesystem::exists(monoPath))
            {
                GuiGlobalConstants::monoFont = io.Fonts->AddFontFromFileTTF(monoPath.c_str(), fontSize);
                MergeUnicodeFallback(io.Fonts, fontSize);
            }
            if (std::filesystem::exists(monoBoldPath))
            {
                GuiGlobalConstants::monoBoldFont = io.Fonts->AddFontFromFileTTF(monoBoldPath.c_str(), fontSize);
                MergeUnicodeFallback(io.Fonts, fontSize);
            }
        }
    }

    // THE DISPLAY LADDER (GuiGlobalConstants.h, DisplayFontRung). Added AFTER every interface font,
    // so the default font - the first one in the atlas - is exactly what it was, and nothing that
    // does not ask for a display size changes. The display faces are at fixed pixel sizes,
    // independent of the interface font size: a reader multiplies its own size by that setting and
    // ui::DisplayFont picks the nearest baked rung. The interface font's own rungs follow. The glyph set is small on purpose - Basic Latin, Latin-1 and the handful
    // of punctuation marks display copy uses - so eighteen sizes cost a fraction of what one
    // interface font with its fallbacks does. Large sizes skip horizontal oversampling, which buys
    // nothing at that size and doubles the glyph area.
    GuiGlobalConstants::display_font_count = 0;
    {
        const std::string base = GetFontBasePath();
        static const ImWchar kDisplayRanges[] = {
            0x0020, 0x00FF,   // Basic Latin, Latin-1 (the middle dot is U+00B7)
            0x2013, 0x2014,   // en and em dash
            0x2018, 0x2019,   // single curly quotes
            0x201C, 0x201D,   // double curly quotes
            0x2022, 0x2022,   // bullet
            0x2026, 0x2026,   // ellipsis
            0,
        };
        struct Rung { const char* file; float px; int family; };
        static const Rung kRungs[] = {
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 14.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 16.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 18.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 20.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 22.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 25.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 28.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 32.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 38.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 46.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 56.0f, kDisplaySerif },
            { "friz-quadrata-std-medium-5870338ec7ef8.otf", 68.0f, kDisplaySerif },
            { "friz-quadrata-std-bold-587034a220f9f.otf",   20.0f, kDisplaySerifBold },
            { "friz-quadrata-std-bold-587034a220f9f.otf",   26.0f, kDisplaySerifBold },
            { "friz-quadrata-std-bold-587034a220f9f.otf",   34.0f, kDisplaySerifBold },
            { "Fontin-SmallCaps.otf",                        13.0f, kDisplaySmallCaps },
            { "Fontin-SmallCaps.otf",                        16.0f, kDisplaySmallCaps },
            { "Fontin-SmallCaps.otf",                        20.0f, kDisplaySmallCaps },
        };
        for (const Rung& rung : kRungs)
        {
            if (base.empty() || GuiGlobalConstants::display_font_count >= GuiGlobalConstants::kMaxDisplayFonts)
                break;
            const std::string path = base + "\\" + rung.file;
            if (!std::filesystem::exists(path))
                continue;
            ImFontConfig config;
            config.OversampleH = rung.px >= 24.0f ? 1 : 2;
            config.OversampleV = 1;
            ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), rung.px, &config, kDisplayRanges);
            if (font == nullptr)
                continue;
            DisplayFontRung& slot = GuiGlobalConstants::display_fonts[GuiGlobalConstants::display_font_count++];
            slot.font = font;
            slot.px = rung.px;
            slot.family = rung.family;
        }

        // THE INTERFACE FONT'S LADDER (kDisplayUi, kDisplayUiBold): the font chosen in Settings and
        // its bold, at the Settings size times kUiFontRatios, rounded to whole pixels (a size two
        // ratios round to is baked once), plus the regular face's heading rungs. Baked with the
        // default ImFontConfig - the one the interface font itself was baked with above - so the
        // rung at the Settings size draws the same glyphs at the same advances as the interface
        // font: the same text, pixel for pixel. Only the glyph set differs (the display ranges,
        // which add the dashes, quotes and ellipsis the interface font's default ranges leave out).
        // The built-in font has no file to bake from; there the ladder is empty and readers fall
        // back to the interface font itself (ui::DisplayFont).
        auto font_path = [&](const char* file) -> std::string
        {
            if (file == nullptr)
                return std::string();
            const std::string path = entry.isSystemFont ? std::string("C:\\Windows\\Fonts\\") + file
                                                         : (base.empty() ? std::string() : base + "\\" + file);
            return (!path.empty() && std::filesystem::exists(path)) ? path : std::string();
        };
        const std::string ui_regular = font_path(entry.fileName);
        const std::string ui_bold = font_path(entry.boldFileName);
        auto bake_ui = [&](const std::string& path, float ratio, int family)
        {
            if (path.empty() || GuiGlobalConstants::display_font_count >= GuiGlobalConstants::kMaxDisplayFonts)
                return;
            const float px = std::round(fontSize * ratio);
            if (px < 6.0f)
                return;
            for (int i = 0; i < GuiGlobalConstants::display_font_count; i++)
                if (GuiGlobalConstants::display_fonts[i].family == family && GuiGlobalConstants::display_fonts[i].px == px)
                    return;
            ImFontConfig config;   // the interface font's own settings
            ImFont* font = io.Fonts->AddFontFromFileTTF(path.c_str(), px, &config, kDisplayRanges);
            if (font == nullptr)
                return;
            DisplayFontRung& slot = GuiGlobalConstants::display_fonts[GuiGlobalConstants::display_font_count++];
            slot.font = font;
            slot.px = px;
            slot.family = family;
        };
        for (const float ratio : kUiFontRatios)
            bake_ui(ui_regular, ratio, kDisplayUi);
        for (const float ratio : kUiHeadingRatios)
            bake_ui(ui_regular, ratio, kDisplayUi);
        for (const float ratio : kUiFontRatios)
            bake_ui(ui_bold, ratio, kDisplayUiBold);

        // THE LIBRARY PAGE'S TYPE [2026-11-22]: the same faces, baked by the page itself into an atlas
        // of its own at the scale it draws at (LibraryFonts.h), on the frame it needs them.
        LibraryFonts::SetFaces(ui_regular, ui_bold.empty() ? ui_regular : ui_bold);
    }

    io.Fonts->Build();
    RunLog::Line("fonts: atlas %d x %d, %d display sizes", io.Fonts->TexWidth, io.Fonts->TexHeight,
                 GuiGlobalConstants::display_font_count);
}

using namespace DirectX;
using Microsoft::WRL::ComPtr;
using std::chrono::duration;
using std::chrono::high_resolution_clock;
using std::chrono::milliseconds;

extern std::unordered_map<uint32_t, uint32_t> object_id_to_prop_index;
extern std::unordered_map<uint32_t, uint32_t> object_id_to_submodel_index;
extern int selected_map_file_index;

MapBrowser* MapBrowser::s_activeInstance = nullptr;

MapBrowser::MapBrowser(InputManager* input_manager) noexcept(false)
    : m_input_manager(input_manager),
    m_dat_manager_to_show_in_dat_browser(0),
    m_total_textures_to_extract(0),
    m_hash_index_initialized(false),
    m_FPS_target(60),
    m_show_error_msg(false),
    m_is_texture_error_log_open(false)
{
    m_deviceResources = std::make_unique<DX::DeviceResources>(DXGI_FORMAT_R8G8B8A8_UNORM);
    m_dat_managers.emplace(0, std::make_unique<DATManager>()); // Dat manager to store first dat file (more can be loaded later in comparison panel)
    m_deviceResources->RegisterDeviceNotify(this);
    last_frame_time = high_resolution_clock::now();
    s_activeInstance = this;
}

MapBrowser::~MapBrowser()
{
    // The Wardrobe closes first, while the renderer, the device and the interface it draws with
    // still exist: what it keeps lives past this object, and must not reach back into it.
    shutdown_wardrobe_app(m_map_renderer.get());
    shutdown_meta_module();
    shutdown_trials_module();

    if (s_activeInstance == this)
        s_activeInstance = nullptr;
    // Cancel and join any in-flight cloud download thread
    if (m_playDl.state.load() == PlayDownloadState::Downloading && m_cloudProvider)
        m_cloudProvider->CancelDownload();
    if (m_playDl.thread.joinable())
        m_playDl.thread.join();

    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();

    GetTextureCache().Shutdown();
    GuiGlobalConstants::SaveSettings();
    CloseTextureErrorLog();
}


// Initialize the Direct3D resources required to run.
void MapBrowser::Initialize(HWND window, int width, int height)
{
    // First line of the run log, which is what makes every later timestamp mean "milliseconds
    // since the application started initialising".
    RunLog::Line("Initialize: begin");

    m_deviceResources->SetWindow(window, width, height);
    m_deviceResources->CreateDeviceResources();
    CreateDeviceDependentResources();
    m_deviceResources->CreateWindowSizeDependentResources();
    CreateWindowSizeDependentResources();

    // --- Setup ImGui + TextureCache early so we can show the loading screen ---
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

    g_Cursors.Load();

    // Everything below runs synchronously before the first real frame, so the
    // hourglass has to be raised here and held for the rest of Initialize().
    ScopedWaitCursor busyInit;

    static std::string iniFilePath;
    if (iniFilePath.empty()) {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(NULL, exePath, MAX_PATH);
        std::filesystem::path exeDir = std::filesystem::path(exePath).parent_path();
        iniFilePath = (exeDir / "imgui_layout.ini").string();
    }
    io.IniFilename = iniFilePath.c_str();
    // DEV TOOL: a test run (a quiet test instance, a self-test, a picture hook) resizes and moves
    // the Library for its pictures: it neither reads nor writes the owner's imgui_layout.ini.
    if (UrlProtocol::QuietTestInstance() || GetEnvironmentVariableA("GWO_INSTANCE_TAG", nullptr, 0) > 0 ||
        GetEnvironmentVariableA("GWO_LIBRARY_SHOT", nullptr, 0) > 0 ||
        GetEnvironmentVariableA("GWO_COMMS_SELFTEST", nullptr, 0) > 0)
        io.IniFilename = nullptr;

    ImGui::StyleColorsDark();
    ImGuiStyle& style = ImGui::GetStyle();
    style.WindowRounding = 5.0f;
    style.ChildRounding = 5.0f;
    style.FrameRounding = 5.0f;
    style.GrabRounding = 5.0f;
    ImGui::PushStyleColor(ImGuiCol_TitleBg, style.Colors[ImGuiCol_WindowBg]);
    ImGui::PushStyleColor(ImGuiCol_TitleBgActive, style.Colors[ImGuiCol_WindowBg]);

    ImGui_ImplWin32_Init(window);
    ImGui_ImplDX11_Init(m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext());

    GetTextureCache().Init(m_deviceResources->GetD3DDevice());
    LibraryFonts::SetDevice(m_deviceResources->GetD3DDevice());

    RunLog::Line("Initialize: device, ImGui and texture cache ready");

    SetupConfig::Load();
    GuiGlobalConstants::LoadSettings();

    RunLog::Line("settings: storage mode '%s', match folder '%s'",
                 GuiGlobalConstants::storage_mode.c_str(),
                 SetupConfig::match_data_folder.c_str());

    if (!SetupConfig::dat_file_path.empty())
        GuiGlobalConstants::saved_gw_dat_path = SetupConfig::dat_file_path;
    if (!SetupConfig::match_data_folder.empty())
        GuiGlobalConstants::saved_match_data_folder_path = SetupConfig::match_data_folder;

    // Present a dark frame immediately so the user doesn't see a white window
    // while the heavier initialization work below runs.
    // We intentionally avoid ImGui here to keep ImGui state pristine for the
    // real render loop.
    {
        auto* ctx = m_deviceResources->GetD3DDeviceContext();
        auto* rtv = m_deviceResources->GetRenderTargetView();
        float dark[4] = { 0.078f, 0.094f, 0.118f, 1.f };
        ctx->ClearRenderTargetView(rtv, dark);
        m_deviceResources->Present();
    }

    // --- Now do the heavier initialization (user already sees loading screen) ---

    m_map_renderer = std::make_unique<MapRenderer>(m_deviceResources->GetD3DDevice(),
        m_deviceResources->GetD3DDeviceContext(), m_input_manager);
    m_map_renderer->Initialize(static_cast<float>(width), static_cast<float>(height));

    m_agent_overlay = std::make_unique<AgentOverlay>(
        m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext());
    m_agent_overlay->Initialize();

    {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        auto replayPath = std::filesystem::path(exePath).parent_path() / "replay.json";
        if (std::filesystem::exists(replayPath))
            m_match_replay.LoadFromFile(replayPath);
    }

    LoadSelectedFont(GuiGlobalConstants::saved_font_size);

    // Load skill database (walk up from exe to find Data folder)
    {
        wchar_t exePath[MAX_PATH];
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        auto dir = std::filesystem::path(exePath).parent_path();
        for (int i = 0; i < 5; i++)
        {
            if (std::filesystem::exists(dir / "Data" / "skilldata.json"))
            {
                GetSkillDatabase().Load((dir / "Data").string());
                GetSkillDatabase().LoadPatches((dir / "Data").string());
                break;
            }
            if (!dir.has_parent_path() || dir == dir.parent_path()) break;
            dir = dir.parent_path();
        }
    }

    // Auto-load gw.dat from saved config if path is valid.
    // Skip during first-launch wizard -- the wizard will set the path when complete.
    if (!SetupConfig::IsFirstLaunch() &&
        !GuiGlobalConstants::saved_gw_dat_path.empty() && !gw_dat_path_set)
    {
        std::filesystem::path datPath(GuiGlobalConstants::saved_gw_dat_path);
        if (std::filesystem::exists(datPath))
        {
            gw_dat_path = std::wstring(GuiGlobalConstants::saved_gw_dat_path.begin(),
                                       GuiGlobalConstants::saved_gw_dat_path.end());
            gw_dat_path_set = true;
        }
    }

    // Auto-load match data folder from saved config
    if (GuiGlobalConstants::storage_mode == "full_cache" ||
        GuiGlobalConstants::storage_mode == "online_only")
    {
        // Cloud storage mode
        auto mode = (GuiGlobalConstants::storage_mode == "full_cache")
            ? CloudReplayProvider::Mode::FullCache
            : CloudReplayProvider::Mode::OnlineOnly;

        std::string cacheDir = GuiGlobalConstants::GetMatchCacheDir();
        std::string bucket = GuiGlobalConstants::r2_bucket;

        // Determine the S3 host: use R2 endpoint if read keys are configured,
        // otherwise fall back to the public custom domain.
        std::wstring s3Host;
        HttpClient::SigningFn signingFn;
        if (!GuiGlobalConstants::r2_read_access_key.empty() &&
            !GuiGlobalConstants::r2_endpoint.empty())
        {
            // Authenticated mode: connect to R2 S3 API endpoint
            std::string endpoint = GuiGlobalConstants::r2_endpoint;
            // Strip "https://" prefix to get bare host
            if (endpoint.starts_with("https://"))
                endpoint = endpoint.substr(8);
            else if (endpoint.starts_with("http://"))
                endpoint = endpoint.substr(7);
            s3Host = std::wstring(endpoint.begin(), endpoint.end());

            // Build shared credentials + signing function
            auto creds = std::make_shared<S3Auth::Credentials>();
            creds->accessKey = GuiGlobalConstants::r2_read_access_key;
            creds->secretKey = GuiGlobalConstants::r2_read_secret_key;
            creds->region = "auto";
            creds->service = "s3";

            signingFn = [creds](const std::wstring& method,
                                const std::wstring& host,
                                const std::wstring& path) -> std::wstring
            {
                return S3Auth::SignHeaders(method, host, path, *creds);
            };
        }
        else
        {
            // Unauthenticated fallback: public custom domain, no bucket prefix
            s3Host = std::wstring(GuiGlobalConstants::cloud_storage_host.begin(),
                                  GuiGlobalConstants::cloud_storage_host.end());
            bucket.clear();
        }

        m_httpClient.SetBaseUrl(s3Host, true);
        if (signingFn)
            m_httpClient.SetSigningFunction(signingFn);

        m_matchIndex = std::make_shared<MatchIndex>();
        m_cloudProvider = std::make_unique<CloudReplayProvider>();
        m_cloudProvider->Configure(mode, cacheDir, s3Host, true);
        m_cloudBucket = bucket;
        m_cloudProvider->SetBucket(bucket);
        if (signingFn)
            m_cloudProvider->SetSigningFunction(signingFn);
        m_cloudProvider->SetIndex(m_matchIndex);

        // Set the cloud provider on the replay library
        // (we keep a raw pointer since ReplayLibrary takes ownership via unique_ptr)
        auto providerForLibrary = std::make_unique<CloudReplayProvider>();
        providerForLibrary->Configure(mode, cacheDir, s3Host, true);
        providerForLibrary->SetBucket(bucket);
        if (signingFn)
            providerForLibrary->SetSigningFunction(signingFn);
        providerForLibrary->SetIndex(m_matchIndex);
        m_replay_library.SetProvider(std::move(providerForLibrary));
        m_replay_library.SetMatchDataFolder(cacheDir);

        // Evict expired cached matches (Cloud Only: 30-day retention)
        m_cloudProvider->EvictExpired();

        // Scan what is ALREADY in the cache, before the network is asked anything.
        //
        // Without this the library stayed unloaded until the background sync flipped its
        // has-new-data flag, and draw_replay_browser draws NOTHING while the library is unloaded -
        // so a launch showed the bare clear colour with only the menu bar and the sync toast on
        // it, for as long as the index fetch took, and for ever whenever the fetch failed with no
        // cached index to fall back on. The cached matches are on local disk and need no network
        // at all, so they go up immediately; the sync's own RescanDiff then adds the remote
        // entries when it arrives (MapBrowser::Tick).
        const auto scanStart = high_resolution_clock::now();
        m_replay_library.ScanFolder();
        RunLog::Line("library: scanned the cache directory in %.0f ms, %d match(es) -> %s",
                     duration<double, std::milli>(high_resolution_clock::now() - scanStart).count(),
                     m_replay_library.GetMatchCount(),
                     m_replay_library.IsLoaded() ? "loaded" : "NOT LOADED");
        RunLog::Line("library: cache directory '%s'", cacheDir.c_str());

        // Start background sync
        m_syncEngine = std::make_unique<SyncEngine>();
        m_syncEngine->Start(*m_cloudProvider, m_matchIndex, m_httpClient, bucket);
        RunLog::Line("library: background match-index sync started");
    }
    else if (!GuiGlobalConstants::saved_match_data_folder_path.empty())
    {
        // Local storage mode (unchanged)
        std::filesystem::path matchFolder(GuiGlobalConstants::saved_match_data_folder_path);
        if (std::filesystem::exists(matchFolder) && std::filesystem::is_directory(matchFolder))
        {
            m_replay_library.SetMatchDataFolder(GuiGlobalConstants::saved_match_data_folder_path);
            const auto scanStart = high_resolution_clock::now();
            m_replay_library.ScanFolder();
            RunLog::Line("library: scanned '%s' in %.0f ms, %d match(es) -> %s",
                         GuiGlobalConstants::saved_match_data_folder_path.c_str(),
                         duration<double, std::milli>(high_resolution_clock::now() - scanStart)
                             .count(),
                         m_replay_library.GetMatchCount(),
                         m_replay_library.IsLoaded() ? "loaded" : "NOT LOADED");
            m_folderWatcher.Start(GuiGlobalConstants::saved_match_data_folder_path, []{});
        }
        else
        {
            RunLog::Line("library: NOT SCANNED - '%s' is not an existing directory",
                         GuiGlobalConstants::saved_match_data_folder_path.c_str());
        }
    }
    else
    {
        RunLog::Line("library: NOT SCANNED - no match folder is configured");
    }

    // If the previous run's updater batch failed to extract, it left a log
    // behind. Surface it before checking again, otherwise the same update is
    // offered, appears to install, and silently does nothing -- forever.
    m_pendingInstallError = UpdateChecker::ConsumeInstallError();

    // Start background update check
    m_updateChecker.Check(GWO_VERSION);

    StartAttrBatchFromEnv();

    // Share links: only a match in the cloud index can be opened by somebody else. Read only
    // while the sync is not writing the index (it writes it in FetchingIndex alone).
    UrlProtocol::SetPublishedLookup([this](const std::string& folder) -> bool
    {
        if (!m_matchIndex || !m_syncEngine ||
            m_syncEngine->GetState() == SyncEngine::State::FetchingIndex)
            return false;
        // The ribbon and the Library ask every frame: remember the last answer per index size.
        static std::string s_folder;
        static int s_count = -1;
        static bool s_answer = false;
        const int count = m_matchIndex->GetEntryCount();
        if (folder != s_folder || count != s_count)
        {
            s_folder = folder;
            s_count = count;
            s_answer = m_matchIndex->FindEntry(folder) != nullptr;
        }
        return s_answer;
    });

    RunLog::Line("Initialize: done");
}

#pragma region Frame Update
// Executes the basic render loop.
void MapBrowser::Tick()
{
    // A lost graphics device stops everything: not one more draw with objects of a dead device.
    if (StopAfterDeviceLoss())
        return;

    LogVideoMemory(false);

    // Check if extraction is in progress; if so, don't skip frames
    bool is_extracting = !m_mft_indices_to_extract.empty() || !m_mft_indices_to_extract_textures.empty();

    // Creating the replay window below blocks, so hold the hourglass across it
    // rather than only re-evaluating once the window exists.
    if (g_pendingReplay.requested)
        g_AppBusy = true;

    // Always tick replay windows regardless of main window focus
    ProcessPendingLink();   // a share link waiting to open (before the request it may make)
    ProcessPendingReplayRequest();
    ProcessCloudDownloadResult();
    ProcessAttrBatch();

    // THE LIVE WINDOW (Trials, LiveSource.h): at most one. Closed on request, opened on request when
    // none is open; ticked with the others below.
    {
        ReplayWindow* live = nullptr;
        for (const auto& rw : m_replay_windows)
            if (rw && rw->IsAlive() && rw->IsLive()) live = rw.get();
        if (g_pendingLiveReplay.closeRequested)
        {
            g_pendingLiveReplay.closeRequested = false;
            if (live) DestroyWindow(live->GetHWND());
            live = nullptr;
        }
        // Waits for gw.dat: the request stays until the hash index is built.
        if (g_pendingLiveReplay.openRequested && !live && m_dat_managers[0] && !m_hash_index.empty() &&
            m_dat_managers[0]->m_initialization_state >= InitializationState::IndexReady)
        {
            g_pendingLiveReplay.openRequested = false;
            std::shared_ptr<ILiveSource> source = std::move(g_pendingLiveReplay.source);
            if (source)
            {
                HINSTANCE hInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtr(m_deviceResources->GetWindow(), GWLP_HINSTANCE));
                ReplayWindow* rw = ReplayWindow::CreateLive(hInst, source, g_pendingLiveReplay.mapId,
                    m_dat_managers[0].get(), m_hash_index, g_pendingLiveReplay.offscreen);
                if (rw)
                {
                    m_replay_windows.emplace_back(rw);
                    live = rw;
                }
            }
        }
        else if (g_pendingLiveReplay.openRequested && live)
            g_pendingLiveReplay.openRequested = false;   // one live window: the open one stays
        g_liveReplayOpen = live != nullptr;
    }
    TickReplayWindows();
    // A replay window is where a loss is usually noticed (it presents most of the frames).
    if (StopAfterDeviceLoss())
        return;

    // Busy latch for the hourglass. Set here rather than during render so it
    // still holds when this window's frame is skipped (a focused replay window
    // makes Tick() return before Render()).
    {
        // A hidden Library (link-only start) never draws its loading screen: not busy for that.
        bool busy = (!g_loadingScreenDone && !UrlProtocol::LibraryHidden()) || g_pendingReplay.requested ||
                    (GuiGlobalConstants::app_screen == AppScreen::Wardrobe && wardrobe_app_busy());
        if (!busy)
        {
            for (const auto& rw : m_replay_windows)
                if (rw && rw->IsAlive() && rw->IsLoading()) { busy = true; break; }
        }
        g_AppBusy = busy;

        // A clip export renders its frames on a fixed clock; the frame limit would only slow it.
        bool clipRendering = false;
        for (const auto& rw : m_replay_windows)
            if (rw && rw->IsAlive() && rw->IsExportingClip()) { clipRendering = true; break; }
        GuiGlobalConstants::frame_limit_bypass = clipRendering;
    }

    // Check if cloud sync has new data. The rescan parses every match folder - 300 ms for 250
    // matches on a fast PC, seconds on a slow disk - and full_cache sync reports new data after
    // EVERY downloaded match, so done here it froze replay playback for the whole sync. It runs
    // on a worker instead and only the merge happens on this thread, when it lands. Acknowledged
    // BEFORE asking, so data the sync reports meanwhile raises the flag again and queues a rerun.
    if (m_syncEngine && m_syncEngine->HasNewData())
    {
        m_syncEngine->AcknowledgeNewData();
        m_replay_library.RequestRescanAsync();
        m_syncRescanPending = true;
    }
    {
        int added = 0;
        if (m_replay_library.PollRescanAsync(added) && m_syncRescanPending)
        {
            // Kept while a queued rerun is still to land - it carries the later request.
            m_syncRescanPending = m_replay_library.IsRescanAsyncBusy();
            RunLog::Line("library: the sync reported new data; rescan added %d, total %d match(es)",
                         added, m_replay_library.GetMatchCount());
            if (added > 0)
            {
                g_invalidateFilters = true;
                g_refreshHint = true;
            }
        }
    }

    // Handle manual refresh request from replay browser
    if (g_refreshMatchIndex && m_syncEngine && m_cloudProvider && m_matchIndex)
    {
        g_refreshMatchIndex = false;
        auto syncState = m_syncEngine->GetState();
        if (syncState != SyncEngine::State::FetchingIndex &&
            syncState != SyncEngine::State::Downloading)
        {
            m_syncEngine->Start(*m_cloudProvider, m_matchIndex, m_httpClient, m_cloudBucket);
        }
    }

    // Handle manual "Check for Updates" request
    if (g_checkForUpdatesRequested)
    {
        g_checkForUpdatesRequested = false;
        m_updateChecker.Check(GWO_VERSION, "MC92-hash/GuildWarsObserver", true);
    }

    // Handle debug simulate update state
    if (g_debugSimulateUpdateState != UpdateChecker::State::Idle)
    {
        m_updateChecker.DebugSimulate(g_debugSimulateUpdateState);
        g_debugSimulateUpdateState = UpdateChecker::State::Idle;
    }

    // Handle debug full update test
    if (g_debugFullUpdateTest)
    {
        g_debugFullUpdateTest = false;
        m_updateChecker.DebugFullTest();
    }

    // DEV TOOL (attribute batch): the user may be playing in another window, so this one is
    // rarely in front. Update() is what opens gw.dat and builds the hash index the batch's
    // replay windows need, so keep it running without drawing.
    // The same while a link-only start keeps the Library hidden: it still opens gw.dat for the
    // shared replay, and never draws.
    if ((m_attrBatch.active || UrlProtocol::LibraryHidden()) && !is_extracting &&
        (IsIconic(m_deviceResources->GetWindow()) ||
         GetForegroundWindow() != m_deviceResources->GetWindow()))
    {
        auto bgNow = high_resolution_clock::now();
        duration<double, std::milli> bgElapsed = bgNow - last_frame_time;
        last_frame_time = bgNow;
        Update(bgElapsed);
        return;
    }

    // DEV TOOL (GWO_META_SELFTEST): it draws in a hidden window, so never takes the foreground.
    const bool meta_selftest = GuiGlobalConstants::IsDeveloperMode() &&
                               (meta_module_selftest_requested() || trials_module_selftest_requested());
#if GWO_DEVELOPER
    // DEV TOOL (GWO_TRIALS_SELFTEST): once the arena window is open the hidden main window draws
    // nothing, as it does when a replay window is in front, so the frame times measured are the
    // arena's own. The script still runs.
    if (trials_module_selftest_requested() && g_liveReplayOpen)
    {
        trials_module_selftest_frame();
        last_frame_time = high_resolution_clock::now();
        return;
    }
#endif

    // DEV TOOL (GWO_LIBRARY_SHOT): the pictures' window is never in front (it must not take the
    // foreground from whoever uses the PC), so it draws regardless.
    static const bool libraryShot = GetEnvironmentVariableA("GWO_LIBRARY_SHOT", nullptr, 0) > 0;
    if (!is_extracting && !meta_selftest && !libraryShot) {
        if (IsIconic(m_deviceResources->GetWindow())) {
            return;
        }
        HWND foreground = GetForegroundWindow();
        if (foreground != m_deviceResources->GetWindow()) {
            // Check if a replay window has focus
            bool replayHasFocus = false;
            for (auto& rw : m_replay_windows)
                if (rw && rw->IsAlive() && foreground == rw->GetHWND())
                    replayHasFocus = true;
            if (!replayHasFocus)
                return;
            // Replay window is focused - skip MapBrowser's own heavy rendering
            // (shadow, reflection, full scene) to give all frame budget to replays
            last_frame_time = high_resolution_clock::now();
            return;
        }
    }


    // Calculate elapsed time since last frame
    auto now = high_resolution_clock::now();
    duration<double, std::milli> elapsed = now - last_frame_time;
    last_frame_time = now;

    m_timer.Tick([&]() {
        Update(elapsed);
        Render();
        });
}

// Updates the world.
void MapBrowser::Update(duration<double, std::milli> elapsed)
{
    if (gw_dat_path_set && m_dat_managers[0]->m_initialization_state == InitializationState::NotStarted)
    {
        // Init() reads the .dat index synchronously, so the whole load happens
        // inside this call and no frame is drawn until it returns. The cursor
        // has to be set here rather than from the render loop.
        ScopedWaitCursor busy;
        RunLog::Line("dat: reading the index (this blocks the frame loop)");
        const auto datStart = high_resolution_clock::now();
        bool succeeded = m_dat_managers[0]->Init(gw_dat_path);
        RunLog::Line("dat: index read %s in %.0f ms, %d file(s)",
                     succeeded ? "ok" : "FAILED",
                     duration<double, std::milli>(high_resolution_clock::now() - datStart).count(),
                     succeeded ? m_dat_managers[0]->get_num_files() : 0);
        if (!succeeded)
        {
            gw_dat_path_set = false;
            gw_dat_path = L"";
        }
    }

    // Build hash index as soon as MFT metadata is loaded (don't wait for full background scan)
    if (m_dat_managers.count(m_dat_manager_to_show_in_dat_browser) > 0 &&
        m_dat_managers[m_dat_manager_to_show_in_dat_browser]->m_initialization_state >= InitializationState::IndexReady &&
        !m_hash_index_initialized)
    {
        const auto& mft = m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_MFT();
        m_hash_index.clear(); // Clear previous index if switching DAT
        for (int i = 0; i < mft.size(); i++) {
            // Only add entries with non-zero hash, as hash 0 can have duplicates
            if (mft[i].Hash != 0) {
                m_hash_index[mft[i].Hash].push_back(i);
            }
        }
        m_hash_index_initialized = true;
    }


    // Update model viewer if active
    float deltaSeconds = static_cast<float>(elapsed.count() / 1000.0);
    if (g_modelViewerState.isActive)
    {
        // Update orbital camera viewport/aspect ratio
        auto* orbitalCam = g_modelViewerState.camera.get();
        if (orbitalCam)
        {
            RECT outputSize = m_deviceResources->GetOutputSize();
            float width = static_cast<float>(outputSize.right - outputSize.left);
            float height = static_cast<float>(outputSize.bottom - outputSize.top);
            if (width > 0 && height > 0)
            {
                orbitalCam->OnViewportChanged(width, height);
            }
        }

        UpdateModelViewer(deltaSeconds);

        // Set camera override from orbital camera
        if (orbitalCam)
        {
            m_map_renderer->SetCameraOverride(
                orbitalCam->GetView(),
                orbitalCam->GetProj(),
                orbitalCam->GetPosition());
        }
    }
    else if (!m_map_renderer->IsCameraOverrideHeld())
    {
        // Clear camera override when not in model viewer mode - unless a host holds it (the
        // Wardrobe's scene sets it every frame and its world must be drawn through it).
        m_map_renderer->ClearCameraOverride();
    }

    // Update animation controller if playing
    if (g_animationState.controller && g_animationState.hasAnimation)
    {
        g_animationState.controller->Update(deltaSeconds);

        // Update sound manager with animation timing
        UpdateAnimationSounds();

        // Create animated meshes if we have animation and model but no skinned meshes yet
        if (!g_animationState.hasSkinnedMeshes && !g_animationState.originalMeshes.empty())
        {
            g_animationState.CreateAnimatedMeshes(m_deviceResources->GetD3DDevice());
        }

        // Update bone matrices in animated meshes
        if (g_animationState.hasSkinnedMeshes)
        {
            g_animationState.UpdateAnimatedMeshBones(m_deviceResources->GetD3DDeviceContext());
        }
    }

    m_map_renderer->Update(elapsed.count() / 1000.0);

    if (m_match_replay.IsLoaded())
    {
        float dt = static_cast<float>(elapsed.count() / 1000.0);
        m_match_replay.Update(dt);

        const auto& replayAgents = m_match_replay.GetCurrentAgents();
        if (!replayAgents.empty() && m_agent_overlay)
        {
            std::vector<AgentMarker> markers;
            markers.reserve(replayAgents.size());
            for (const auto& ra : replayAgents)
            {
                AgentMarker m;
                m.id = ra.id;
                m.position = { ra.x, ra.y, ra.z };
                m.color = ra.color;
                markers.push_back(m);
            }
            m_agent_overlay->SetMarkers(std::move(markers));
        }
    }

    if (m_agent_overlay)
        m_agent_overlay->Update();

}
#pragma endregion

#pragma region Frame Render
// Draws the scene.
void MapBrowser::Render()
{
    // Don't try to render anything before the first Update.
    if (m_timer.GetFrameCount() == 0)
    {
        return;
    }

    // Render shadows if needed
    RenderShadows();

    // Render reflections if needed
    RenderWaterReflection();

    // Clear the back buffer and depth stencil
    Clear();

    // Handle visualization options before rendering
    RasterizerStateType savedRasterizerState = m_map_renderer->GetCurrentRasterizerState();
    bool animationActive = g_animationState.hasAnimation && g_animationState.controller;
    bool hasLoadedModel = !g_animationState.meshIds.empty();
    std::vector<int> boneLineIds;  // Track bone lines for cleanup after render

    // Handle visualization options for any loaded model (not just animated ones)
    const auto& vis = g_animationState.visualization;

    if (hasLoadedModel)
    {
        // Apply submesh visibility and mesh alpha
        // When skinned meshes are active, hide regular meshes (we render skinned meshes separately)
        // But if disableSkinning is true, show the regular mesh (bind pose) instead
        bool hideForSkinning = g_animationState.hasSkinnedMeshes && animationActive && !vis.disableSkinning;
        for (size_t i = 0; i < g_animationState.meshIds.size(); i++)
        {
            int meshId = g_animationState.meshIds[i];
            bool visible = !hideForSkinning && vis.showMesh && vis.IsSubmeshVisible(i);
            m_map_renderer->SetMeshShouldRender(meshId, visible);

            // Update mesh alpha on regular meshes
            if (visible && i < g_animationState.perMeshPerObjectCB.size())
            {
                PerObjectCB data = g_animationState.perMeshPerObjectCB[i];
                data.mesh_alpha = vis.meshAlpha;
                m_map_renderer->GetMeshManager()->UpdateMeshPerObjectData(meshId, data);
            }
        }

        // Set wireframe mode if requested (will be passed through to MeshManager::Render)
        m_map_renderer->SetWireframeMode(vis.wireframeMode);
    }

    if (animationActive)
    {
        // Upload bone matrices if we have them
        const auto& boneMatrices = g_animationState.controller->GetBoneMatrices();
        if (!boneMatrices.empty())
        {
            m_map_renderer->UpdateBoneMatrices(boneMatrices.data(), boneMatrices.size());
        }

        // Add bone visualization (spheres and lines) BEFORE rendering so they get drawn
        if (vis.showBones)
        {
            const auto& bonePositions = g_animationState.controller->GetBoneWorldPositions();
            const auto& boneParents = g_animationState.controller->GetBoneParents();

            if (!bonePositions.empty() && !boneParents.empty())
            {
                // Transform bone positions by the mesh's world matrix so they match the scaled/transformed model
                std::vector<DirectX::XMFLOAT3> transformedBonePositions;
                transformedBonePositions.reserve(bonePositions.size());

                // Get the world matrix from the first mesh (all submeshes share the same transform)
                DirectX::XMMATRIX worldMatrix = DirectX::XMMatrixIdentity();
                if (!g_animationState.perMeshPerObjectCB.empty())
                {
                    worldMatrix = DirectX::XMLoadFloat4x4(&g_animationState.perMeshPerObjectCB[0].world);
                }

                // Apply -90 degree Y rotation to align animation skeleton with mesh
                // Both use (x, -z, y) transform but need this rotation for proper alignment
                DirectX::XMMATRIX yRotation = DirectX::XMMatrixRotationY(-DirectX::XM_PIDIV2);
                DirectX::XMMATRIX combinedMatrix = yRotation * worldMatrix;

                for (const auto& pos : bonePositions)
                {
                    DirectX::XMVECTOR bonePos = DirectX::XMVectorSet(pos.x, pos.y, pos.z, 1.0f);
                    DirectX::XMVECTOR transformedPos = DirectX::XMVector3Transform(bonePos, combinedMatrix);
                    DirectX::XMFLOAT3 result;
                    DirectX::XMStoreFloat3(&result, transformedPos);
                    transformedBonePositions.push_back(result);
                }

                boneLineIds = m_map_renderer->AddBoneVisualization(
                    transformedBonePositions,
                    boneParents,
                    vis.boneColor,
                    vis.jointColor,
                    vis.jointRadius);  // Use joint radius for spheres
            }
        }
    }

    // Render the main scene
    m_deviceResources->PIXBeginEvent(L"Render Scene");
    m_map_renderer->Render(m_deviceResources->GetRenderTargetView(), m_deviceResources->GetPickingRenderTargetView(), m_deviceResources->GetDepthStencilView());
    m_deviceResources->PIXEndEvent();

    // Render skinned meshes with animation (after regular scene)
    // Skip skinned rendering if disableSkinning is true (show bind pose instead)
    if (animationActive && g_animationState.hasSkinnedMeshes && !vis.disableSkinning)
    {
        m_deviceResources->PIXBeginEvent(L"Render Skinned Meshes");

        auto* context = m_deviceResources->GetD3DDeviceContext();
        auto* meshManager = m_map_renderer->GetMeshManager();
        auto* textureManager = m_map_renderer->GetTextureManager();

        // Set wireframe mode for skinned meshes
        if (vis.wireframeMode)
        {
            m_map_renderer->SwitchRasterizerState(RasterizerStateType::Wireframe_NoCull);
        }
        else
        {
            m_map_renderer->SwitchRasterizerState(RasterizerStateType::Solid_NoCull);
        }

        // Bind skinned vertex shader (sets input layout and VS)
        m_map_renderer->BindSkinnedVertexShader();

        // Bind model pixel shader and samplers
        m_map_renderer->BindModelPixelShader(false);  // Use OldModel shader

        // Set primitive topology
        context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);

        // Render each animated mesh with proper per-object data and textures
        for (size_t i = 0; i < g_animationState.animatedMeshes.size(); i++)
        {
            // Check submesh visibility
            if (!vis.showMesh || !vis.IsSubmeshVisible(i))
                continue;

            auto& animMesh = g_animationState.animatedMeshes[i];
            if (!animMesh)
                continue;

            // Set per-object constant buffer data if available
            if (i < g_animationState.perMeshPerObjectCB.size())
            {
                PerObjectCB transposedData = g_animationState.perMeshPerObjectCB[i];
                // Apply mesh alpha from visualization options
                transposedData.mesh_alpha = vis.meshAlpha;
                // Set highlight_state for "color by bone index" mode
                // 3 = remapped skeleton bone, 4 = raw FA0 palette index
                if (vis.colorByBoneIndex)
                {
                    transposedData.highlight_state = vis.showRawBoneIndex ? 4 : 3;
                }
                // Apply -90 degree Y rotation to align skinned mesh with bone visualization
                // This matches the rotation applied to bone positions in the visualization code above
                DirectX::XMMATRIX yRotation = DirectX::XMMatrixRotationY(-DirectX::XM_PIDIV2);
                DirectX::XMMATRIX worldMatrix = DirectX::XMLoadFloat4x4(&transposedData.world);
                worldMatrix = yRotation * worldMatrix;
                // Transpose world matrix for shader
                worldMatrix = DirectX::XMMatrixTranspose(worldMatrix);
                DirectX::XMStoreFloat4x4(&transposedData.world, worldMatrix);

                meshManager->SetPerObjectCB(transposedData);
            }

            // Set textures on the animated mesh instance (slot 3 is the standard model texture slot)
            if (i < g_animationState.perMeshTextureIds.size())
            {
                const auto& texIds = g_animationState.perMeshTextureIds[i];
                if (!texIds.empty())
                {
                    auto textures = textureManager->GetTextures(texIds);
                    if (!textures.empty())
                    {
                        animMesh->SetTextures(textures, 3);
                    }
                }
            }

            // Draw the animated mesh (binds vertex buffer, index buffer, bone matrices, and textures)
            animMesh->Draw(context, m_map_renderer->GetLODQuality());
        }

        // Restore regular vertex shader
        m_map_renderer->BindRegularVertexShader();

        m_deviceResources->PIXEndEvent();
    }

    // Cleanup after rendering
    // Reset wireframe mode to default (solid) after rendering
    if (hasLoadedModel)
    {
        m_map_renderer->SetWireframeMode(false);
        m_map_renderer->SwitchRasterizerState(savedRasterizerState);
    }

    // Remove temporary bone visualization lines (only for animated models)
    if (animationActive && !boneLineIds.empty())
    {
        m_map_renderer->RemoveBoneVisualization(boneLineIds);
    }

    // --- Render Agent Overlay ---
    if (m_agent_overlay && m_agent_overlay->IsEnabled())
    {
        m_deviceResources->PIXBeginEvent(L"Agent Overlay");
        auto* camera = m_map_renderer->GetCamera();
        m_agent_overlay->Render(
            camera->GetView(), camera->GetProj(),
            m_map_renderer->GetVertexShader(),
            m_map_renderer->GetDefaultPixelShader(),
            m_map_renderer->GetInputLayout());
        m_deviceResources->PIXEndEvent();
    }


    // --- Process Picking ---
    // Only perform expensive GPU->CPU readback on click
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
        // Resolve multisampled picking texture if necessary
        if (m_deviceResources->GetMsaaLevelIndex() > 0) {
            m_deviceResources->GetD3DDeviceContext()->ResolveSubresource(
                m_deviceResources->GetPickingNonMsaaTexture(),
                0,
                m_deviceResources->GetPickingRenderTarget(),
                0,
                m_deviceResources->GetBackBufferFormat());

            // Copy picking texture to staging texture for CPU access
            m_deviceResources->GetD3DDeviceContext()->CopyResource(
                m_deviceResources->GetPickingStagingTexture(),
                m_deviceResources->GetPickingNonMsaaTexture());
        }
        else {
            m_deviceResources->GetD3DDeviceContext()->CopyResource(
                m_deviceResources->GetPickingStagingTexture(),
                m_deviceResources->GetPickingRenderTarget());
        }

        m_cachedPickingObjectId = m_map_renderer->GetObjectId(
            m_deviceResources->GetPickingStagingTexture(),
            m_input_manager->GetClientCoords(m_deviceResources->GetWindow()).x,
            m_input_manager->GetClientCoords(m_deviceResources->GetWindow()).y);
    }

    auto mouse_client_coords = m_input_manager->GetClientCoords(m_deviceResources->GetWindow());
    int hovered_object_id = m_cachedPickingObjectId;

    // Get prop_index id
    int prop_index = -1;
    int submodel_index = -1;
    if (const auto it = object_id_to_prop_index.find(hovered_object_id); it != object_id_to_prop_index.end())
    {
        prop_index = it->second;
    }

    if (const auto it = object_id_to_submodel_index.find(hovered_object_id); it != object_id_to_submodel_index.end())
    {
        submodel_index = it->second;
    }

    PickingInfo picking_info;
    picking_info.client_x = mouse_client_coords.x;
    picking_info.client_y = mouse_client_coords.y;
    picking_info.object_id = hovered_object_id;
    picking_info.prop_index = prop_index;
    picking_info.prop_submodel_index = submodel_index;
    picking_info.camera_pos = m_map_renderer->GetCamera()->GetPosition3f();


    // --- Hot-reload font if changed via Preferences ---
    if (GuiGlobalConstants::font_needs_rebuild)
    {
        GuiGlobalConstants::font_needs_rebuild = false;
        LoadSelectedFont(GuiGlobalConstants::saved_font_size);
        ImGui_ImplDX11_InvalidateDeviceObjects();
    }

    // --- Start ImGui Frame ---
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    // DEV TOOL (GWO_LIBRARY_SHOT): ImGui's pointer on the comms badge, after the backend so it wins.
    if (!g_commsBadgeHoverTest.empty() && g_commsBadgeHoverPos.x > -1e8f)
        ImGui::GetIO().AddMousePosEvent(g_commsBadgeHoverPos.x, g_commsBadgeHoverPos.y);
    if (GuiGlobalConstants::IsDeveloperMode())
        meta_module_selftest_input();   // after the backend, so its mouse wins over the real one
    ImGui::NewFrame();

    bool msaa_changed = false;
    int msaa_level_index = m_deviceResources->GetMsaaLevelIndex();
    const auto& msaa_levels = m_deviceResources->GetMsaaLevels();

    // Draw the main UI
    if (m_show_error_msg) {
        ShowErrorMessage();
    }
    else {
        draw_ui(m_dat_managers, m_dat_manager_to_show_in_dat_browser, m_map_renderer.get(), picking_info, m_csv_data, m_FPS_target, m_timer, m_extract_panel_info,
            msaa_changed, msaa_level_index, msaa_levels, m_hash_index, m_replay_library, m_folderWatcher, m_syncEngine.get(), &m_updateChecker,
            m_deviceResources->GetWindow());

        // Cloud sync status overlay
        draw_sync_status(m_syncEngine.get());

        // Cloud download-for-play progress overlay
        {
            auto dlState = m_playDl.state.load();
            if (dlState == PlayDownloadState::Downloading || dlState == PlayDownloadState::Error)
                draw_play_download_progress(
                    m_playDl.bytesReceived.load(), m_playDl.bytesTotal.load(),
                    dlState == PlayDownloadState::Error, m_playDl.errorMsg);
        }

        // Update overlay. User-initiated checks always show it. Automatic checks
        // are normally handled by the sticky loading screen card, but that card is
        // gone once loading finishes: a slow GitHub reply would otherwise arrive
        // after the screen had passed and the update would never be mentioned that
        // session. Show the overlay for those too, once the loading screen is done.
        if (m_updateChecker.IsUserInitiated() || (g_loadingScreenDone && m_updateChecker.HasUpdate()))
            draw_update_notification(&m_updateChecker, m_deviceResources->GetWindow(), !g_loadingScreenDone);

        // A previous update tried to install and failed. Say so plainly, once.
        if (!m_pendingInstallError.empty() && g_loadingScreenDone)
        {
            ImGui::OpenPopup("Update did not install");
            if (ImGui::BeginPopupModal("Update did not install", nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize))
            {
                ImGui::TextWrapped(
                    "The last update was downloaded but could not be unpacked, so this is "
                    "still the previous version.");
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.7f, 1.f), "%s",
                                   m_pendingInstallError.c_str());
                ImGui::Spacing();
                ImGui::TextWrapped(
                    "The downloaded archive was kept next to the executable. You can unzip "
                    "it over this folder by hand, or download the latest version from "
                    "gwobserver.com.");
                ImGui::Spacing();
                if (ImGui::Button("OK"))
                {
                    m_pendingInstallError.clear();
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
        }

        // --- Draw extraction progress UI *inside* the ImGui frame ---
        // Check if either extraction queue is active
        bool is_map_extracting = !m_mft_indices_to_extract.empty();
        bool is_texture_extracting = !m_mft_indices_to_extract_textures.empty();
        if (is_map_extracting || is_texture_extracting) {
            int total_items = is_map_extracting ?
                m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_num_files_for_type(FFNA_Type3) :
                m_total_textures_to_extract;
            int remaining_items = is_map_extracting ?
                static_cast<int>(m_mft_indices_to_extract.size()) : // Cast size_t to int
                static_cast<int>(m_mft_indices_to_extract_textures.size()); // Cast size_t to int

            // Only draw if there are items to process
            if (total_items > 0) {
                draw_dat_load_progress_bar(total_items - remaining_items, total_items);
                DrawStopExtractionButton(); // Draw the stop button as well
            }
        }
        // --- End extraction progress UI ---

        static bool show_demo_window = false;
        if (show_demo_window)
            ImGui::ShowDemoWindow(&show_demo_window);
    }

    // --- Draw Replay Timeline Bar ---
    draw_timeline_bar(m_match_replay);

    // --- Render ImGui ---
    m_deviceResources->PIXBeginEvent(L"Render ImGui");
    UrlProtocol::DrawLibraryToast();   // share-link messages
    UpdateCursorMode();
    // A replay was just asked for in the UI pass above. Raise the latch now so
    // the hourglass appears on this frame rather than after the next tick has
    // created the window.
    if (g_pendingReplay.requested)
        g_AppBusy = true;
    // The same for the Wardrobe, opened or still getting ready in the UI pass above.
    if (GuiGlobalConstants::app_screen == AppScreen::Wardrobe && wardrobe_app_busy())
        g_AppBusy = true;
    ApplyCursor();   // honours g_AppBusy
    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    m_deviceResources->PIXEndEvent();

    LibraryShotSelfTest();   // DEV TOOL (GWO_LIBRARY_SHOT), before Present: a real frame to take

    // --- Present Frame ---
    m_deviceResources->Present();

    // --- Post-Present Logic (Safe to do non-UI work here) ---
    if (msaa_changed) {
        m_deviceResources->SetMsaaLevel(msaa_level_index);
    }

    // Trigger map extraction if requested
    if (m_extract_panel_info.pixels_per_tile_changed) {
        m_extract_panel_info.pixels_per_tile_changed = false;
        m_mft_indices_to_extract.clear();
        m_mft_indices_to_extract_textures.clear();
        CloseTextureErrorLog();

        // Check if the current DAT manager is initialized
        if (m_dat_managers.count(m_dat_manager_to_show_in_dat_browser) > 0 &&
            m_dat_managers[m_dat_manager_to_show_in_dat_browser]->m_initialization_state == InitializationState::Completed) {

            const auto& mft = m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_MFT();

            switch (m_extract_panel_info.map_render_extract_map_type) {
            case ExtractPanel::AllMapsTopDownOrthographic:
                for (int i = 0; i < mft.size(); i++) {
                    if (mft[i].type == FFNA_Type3) {
                        m_mft_indices_to_extract.emplace(i);
                    }
                }
                break;
            case ExtractPanel::CurrentMapTopDownOrthographic:
            case ExtractPanel::CurrentMapNoViewChange:
                if (selected_map_file_index >= 0) {
                    m_mft_indices_to_extract.emplace(selected_map_file_index);
                }
                else {
                    m_error_msg = "No map selected. Make sure to select a map before extracting or select extract all maps.";
                    m_show_error_msg = true;
                }
                break;
            default:
                break;
            }
        }
        else {
            m_error_msg = "Current DAT file is not fully loaded yet. Please wait.";
            m_show_error_msg = true;
        }
    }


    // Trigger texture extraction if requested
    if (m_extract_panel_info.extract_all_textures_requested) {
        m_extract_panel_info.extract_all_textures_requested = false;
        m_mft_indices_to_extract_textures.clear();
        m_mft_indices_to_extract.clear();
        CloseTextureErrorLog();
        OpenTextureErrorLog(m_extract_panel_info.save_directory);
        m_total_textures_to_extract = 0;

        // Check if the current DAT manager is initialized
        if (m_dat_managers.count(m_dat_manager_to_show_in_dat_browser) > 0 &&
            m_dat_managers[m_dat_manager_to_show_in_dat_browser]->m_initialization_state == InitializationState::Completed) {

            const auto& mft = m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_MFT();
            for (int i = 0; i < mft.size(); ++i) {
                if (is_type_texture(static_cast<FileType>(mft[i].type))) {
                    m_mft_indices_to_extract_textures.insert(i);
                }
            }
            m_total_textures_to_extract = static_cast<int>(m_mft_indices_to_extract_textures.size());

            if (m_total_textures_to_extract == 0) {
                m_error_msg = "No texture files found in the DAT to extract.";
                m_show_error_msg = true;
                CloseTextureErrorLog();
            }
        }
        else {
            m_error_msg = "Current DAT file is not fully loaded yet. Please wait.";
            m_show_error_msg = true;
            CloseTextureErrorLog();
        }
    }


    // Process one map extraction per frame if requested
    if (!m_mft_indices_to_extract.empty()) {
        const auto index = *m_mft_indices_to_extract.begin();
        m_mft_indices_to_extract.erase(m_mft_indices_to_extract.begin()); // Use begin() iterator

        bool should_save = true;

        if ((m_extract_panel_info.map_render_extract_map_type == ExtractPanel::AllMapsTopDownOrthographic ||
            m_extract_panel_info.map_render_extract_map_type == ExtractPanel::CurrentMapTopDownOrthographic))
        {
            // Ensure the DAT manager exists and is initialized
            if (m_dat_managers.count(m_dat_manager_to_show_in_dat_browser) > 0 &&
                m_dat_managers[m_dat_manager_to_show_in_dat_browser]->m_initialization_state == InitializationState::Completed)
            {
                if ((m_extract_panel_info.map_render_extract_map_type == ExtractPanel::CurrentMapTopDownOrthographic ||
                    parse_file(m_dat_managers[m_dat_manager_to_show_in_dat_browser].get(), index, m_map_renderer.get(), m_hash_index)) && m_map_renderer->GetTerrain())
                {
                    const auto dim_x = m_map_renderer->GetTerrain()->m_grid_dim_x;
                    const auto dim_z = m_map_renderer->GetTerrain()->m_grid_dim_z;

                    const float map_width = (dim_x - 1) * 96;
                    const float map_height = (dim_z - 1) * 96;

                    const auto terrain_bounds = m_map_renderer->GetTerrain()->m_bounds;

                    const float cam_pos_x = terrain_bounds.map_min_x + map_width / 2;
                    const float cam_pos_z = terrain_bounds.map_min_z + map_height / 2;

                    m_map_renderer->SetFrustumAsOrthographic(map_width - 48, map_height - 48, 100, 100000);
                    m_map_renderer->GetCamera()->SetOrientation(-90.0f * XM_PI / 180, 0 * XM_PI / 180);
                    m_map_renderer->GetCamera()->SetPosition(cam_pos_x, 80000, cam_pos_z - 48);

                    m_map_renderer->Update(0); // Update camera
                }
                else {
                    should_save = false;
                }
            }
            else {
                should_save = false; // Don't save if DAT manager isn't ready
            }
        }


        if (m_map_renderer->GetTerrain() == nullptr) {
            should_save = false;
            if (m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_MFT()[index].uncompressedSize > 0) {
                m_error_msg = std::format("Terrain data not found for MFT index {}.", index);
                m_show_error_msg = true;
            }
        }

        if (should_save) {
            // We might disable sky rendering for top down orthographic extraction.
            // Save the current state here so we can restore it after.
            bool should_render_sky = m_map_renderer->GetShouldRenderSky();
            bool should_render_fog = m_map_renderer->GetShouldRenderFog();
            bool should_render_shadows = m_map_renderer->GetShouldRenderShadows();
            bool should_render_model_shadows = m_map_renderer->GetShouldRenderShadowsForModels();

            auto dim_x = m_map_renderer->GetTerrain()->m_grid_dim_x;
            auto dim_z = m_map_renderer->GetTerrain()->m_grid_dim_z;

            switch (m_extract_panel_info.map_render_extract_map_type) {
            case ExtractPanel::AllMapsTopDownOrthographic:
            case ExtractPanel::CurrentMapTopDownOrthographic:
            {
                int res_x = dim_x * m_extract_panel_info.pixels_per_tile_x;
                int res_y = dim_z * m_extract_panel_info.pixels_per_tile_y;
                float aspectRatio = static_cast<float>(res_x) / static_cast<float>(res_y);
                // Disable MSAA for exports to allow higher resolution (up to 16384x16384 instead of 8192x8192)
                m_deviceResources->UpdateOffscreenResources(res_x, res_y, aspectRatio, true);
                m_map_renderer->SetShouldRenderSky(false);
                m_map_renderer->SetShouldRenderFog(false);
                m_map_renderer->SetShouldRenderShadows(false);
                m_map_renderer->SetShouldRenderShadowsForModels(false);
            }
            break;
            case ExtractPanel::CurrentMapNoViewChange:
            {
                int res_x = dim_x * m_extract_panel_info.pixels_per_tile_x;
                float cameraAspectRatio = m_map_renderer->GetCamera()->GetAspectRatio();
                int res_y = static_cast<int>(res_x / cameraAspectRatio);
                // Disable MSAA for exports to allow higher resolution
                m_deviceResources->UpdateOffscreenResources(res_x, res_y, cameraAspectRatio, true);
                break;
            }
            default:
                break;
            }

            RenderShadows();
            RenderWaterReflection();

            ClearOffscreen();

            m_map_renderer->Render(m_deviceResources->GetOffscreenRenderTargetView(), nullptr, m_deviceResources->GetOffscreenDepthStencilView());

            m_map_renderer->SetShouldRenderSky(should_render_sky);
            m_map_renderer->SetShouldRenderFog(should_render_fog);
            m_map_renderer->SetShouldRenderShadows(should_render_shadows);
            m_map_renderer->SetShouldRenderShadowsForModels(should_render_model_shadows);

            m_deviceResources->GetD3DDeviceContext()->Flush();

            ID3D11ShaderResourceView* shaderResourceView = nullptr;
            ID3D11Texture2D* texture = m_deviceResources->GetOffscreenRenderTarget();

            ComPtr<ID3D11Texture2D> resolvedTextureCom;
            ID3D11Texture2D* textureToSave = nullptr;

            // UpdateOffscreenResources always creates MSAA textures when hardware supports it,
            // regardless of the user's MSAA setting. So we must always resolve to non-MSAA.
            D3D11_TEXTURE2D_DESC offscreenDesc;
            texture->GetDesc(&offscreenDesc);
            if (offscreenDesc.SampleDesc.Count > 1) {
                resolvedTextureCom = m_deviceResources->GetOffscreenNonMsaaRenderTarget();
                m_deviceResources->GetD3DDeviceContext()->ResolveSubresource(
                    resolvedTextureCom.Get(), 0, texture, 0, m_deviceResources->GetBackBufferFormat());
                textureToSave = resolvedTextureCom.Get();
            }
            else {
                textureToSave = texture;
                textureToSave->AddRef();
            }


            if (m_extract_panel_info.map_render_extract_file_type == ExtractPanel::PNG) {
                D3D11_TEXTURE2D_DESC textureDesc;
                textureToSave->GetDesc(&textureDesc);

                D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
                ZeroMemory(&srvDesc, sizeof(srvDesc));
                srvDesc.Format = textureDesc.Format;
                srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                srvDesc.Texture2D.MostDetailedMip = 0;
                srvDesc.Texture2D.MipLevels = 1;

                // Create the shader resource view.
                HRESULT hr = m_deviceResources->GetD3DDevice()->CreateShaderResourceView(
                    textureToSave, &srvDesc, &shaderResourceView);
                if (SUCCEEDED(hr))
                {
                    const auto file_id = m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_MFT()[index].Hash;
                    auto filename = std::format(L"{}\\map_texture_0x{:X}.png", m_extract_panel_info.save_directory, file_id);
                    std::wstring wsFilename = filename;
                    SaveTextureToPng(shaderResourceView, wsFilename, m_map_renderer->GetTextureManager());

                    shaderResourceView->Release();
                }
                else {
                    // Handle error (unable to save to png)
                    m_error_msg = std::format("Failed to create SRV for map extraction (PNG). HRESULT: 0x{:X}", hr);
                    m_show_error_msg = true;
                    m_mft_indices_to_extract.clear();
                }
            }
            else { // DDS
                DirectX::ScratchImage capturedImage;
                HRESULT hrCapture = DirectX::CaptureTexture(m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext(), textureToSave, capturedImage);

                if (SUCCEEDED(hrCapture)) {
                    DirectX::ScratchImage mipmappedImage;
                    HRESULT hrMip = DirectX::GenerateMipMaps(*capturedImage.GetImage(0, 0, 0), DirectX::TEX_FILTER_DEFAULT, 0, mipmappedImage);
                    if (SUCCEEDED(hrMip)) {
                        DirectX::ScratchImage compressedImage;
                        HRESULT hrCompress = DirectX::Compress(mipmappedImage.GetImages(), mipmappedImage.GetImageCount(), mipmappedImage.GetMetadata(), DXGI_FORMAT_BC3_UNORM, DirectX::TEX_COMPRESS_DEFAULT, 0.5f, compressedImage);
                        if (SUCCEEDED(hrCompress)) {
                            const auto file_id = m_dat_managers[m_dat_manager_to_show_in_dat_browser]->get_MFT()[index].Hash;
                            auto filename = std::format(L"{}\\map_texture_0x{:X}.dds", m_extract_panel_info.save_directory, file_id);

                            HRESULT hrSave = DirectX::SaveToDDSFile(compressedImage.GetImages(), compressedImage.GetImageCount(), compressedImage.GetMetadata(), DirectX::DDS_FLAGS_NONE, filename.c_str());
                            if (FAILED(hrSave)) {
                                m_mft_indices_to_extract.clear();
                                m_error_msg = std::format("SaveToDDSFile failed. HRESULT: 0x{:X}. Try lowering the resolution (i.e. use less pixels per tile).", hrSave);
                                m_show_error_msg = true;
                            }
                        }
                        else {
                            m_mft_indices_to_extract.clear();
                            m_error_msg = std::format("Compress failed. HRESULT: 0x{:X}. Try lowering the resolution (i.e. use less pixels per tile).", hrCompress);
                            m_show_error_msg = true;
                        }
                    }
                    else {
                        m_mft_indices_to_extract.clear();
                        m_error_msg = std::format("GenerateMipMaps failed. HRESULT: 0x{:X}. Try lowering the resolution (i.e. use less pixels per tile).", hrMip);
                        m_show_error_msg = true;
                    }
                }
                else {
                    m_mft_indices_to_extract.clear();
                    m_error_msg = std::format("CaptureTexture failed. HRESULT: 0x{:X}. Not enough VRAM, try lowering the resolution (i.e. use less pixels per tile).", hrCapture);
                    m_show_error_msg = true;
                }
            }

            // Release texture if we added a ref (non-MSAA case)
            if (textureToSave && offscreenDesc.SampleDesc.Count == 1) {
                textureToSave->Release();
            }
        }
    }
    // Process one texture extraction per frame if requested
    if (!m_mft_indices_to_extract_textures.empty()) {
        int index_to_process = *m_mft_indices_to_extract_textures.begin();
        ProcessTextureExtraction(index_to_process, m_extract_panel_info.save_directory);
        m_mft_indices_to_extract_textures.erase(index_to_process);


        if (m_mft_indices_to_extract_textures.empty()) {
            OutputDebugStringA("Texture extraction complete.\n");
            CloseTextureErrorLog();
        }
    }
}

void MapBrowser::RenderWaterReflection()
{
    if (m_map_renderer->GetTerrain() && m_map_renderer->GetWaterMeshId() >= 0 && m_map_renderer->GetShouldRenderWaterReflectionEffective()) {
        const auto camera_type = m_map_renderer->GetCamera()->GetCameraType();
        const auto camera_pos = m_map_renderer->GetCamera()->GetPosition3f();
        const auto camera_pitch = m_map_renderer->GetCamera()->GetPitch();
        const auto camera_yaw = m_map_renderer->GetCamera()->GetYaw();
        const auto camera_fovY = m_map_renderer->GetCamera()->GetFovY();
        const auto camera_frustrum_width = m_map_renderer->GetCamera()->GetViewWidth();
        const auto camera_frustrum_height = m_map_renderer->GetCamera()->GetViewHeight();
        const auto camera_aspect_ration = m_map_renderer->GetCamera()->GetAspectRatio();
        const auto camera_near = m_map_renderer->GetCamera()->GetNearZ();
        const auto camera_far = m_map_renderer->GetCamera()->GetFarZ();
        const auto camera_uses_reverse_z = m_map_renderer->GetCamera()->UsesReverseZ();

        float water_level = m_map_renderer->GetWaterLevel();
        const auto cam_look = NormalizeXMFLOAT3(m_map_renderer->GetCamera()->GetLook3f());

        const XMVECTOR reflection_dir{ cam_look.x, -cam_look.y, cam_look.z };

        // Place the camera under the water surface by relecting the camera y position around the xz plane.
        m_map_renderer->GetCamera()->SetPosition(
            camera_pos.x,
            2 * water_level - camera_pos.y,
            camera_pos.z);
        m_map_renderer->GetCamera()->LookAt(reflection_dir, { 0,-1,0 });
        m_map_renderer->GetCamera()->Update(0);

#ifdef _DEBUG
        constexpr float reflection_width = 819;
        constexpr float reflection_height = 819;
#else
        constexpr float reflection_width = 1638;
        constexpr float reflection_height = 1638;
#endif

        // Update Camera Constant Buffer with light view projection matrix
        const auto view = m_map_renderer->GetCamera()->GetView();
        const auto proj = m_map_renderer->GetCamera()->GetProj();
        auto curr_per_camera_cb = m_map_renderer->GetPerCameraCB();
        XMStoreFloat4x4(&curr_per_camera_cb.reflection_view, XMMatrixTranspose(view));
        XMStoreFloat4x4(&curr_per_camera_cb.reflection_proj, XMMatrixTranspose(proj));
        curr_per_camera_cb.reflection_texel_size_x = 1.0f / reflection_width;
        curr_per_camera_cb.reflection_texel_size_y = 1.0f / reflection_height;
        m_map_renderer->SetPerCameraCB(curr_per_camera_cb);

        m_map_renderer->Update(0); // Update camera CB

        m_deviceResources->CreateReflectionResources(static_cast<UINT>(reflection_width), static_cast<UINT>(reflection_height)); // Cast to UINT
        ClearReflection();
        m_map_renderer->RenderForReflection(m_deviceResources->GetReflectionRTV(), m_deviceResources->GetReflectionDSV());

        auto reflectionSRV = m_deviceResources->GetReflectionSRV();

        int water_mesh_id = m_map_renderer->GetWaterMeshId();
        auto water_mesh_instance = m_map_renderer->GetMeshManager()->GetMesh(water_mesh_id);

        water_mesh_instance->SetTextures({ reflectionSRV }, 2);

        // Restore settings
        if (camera_type == CameraType::Perspective)
        {
            m_map_renderer->GetCamera()->SetPosition(camera_pos.x, camera_pos.y, camera_pos.z);
            m_map_renderer->GetCamera()->SetFrustumAsPerspective(
              camera_fovY, camera_aspect_ration, camera_near, camera_far, camera_uses_reverse_z);
            m_map_renderer->GetCamera()->SetOrientation(camera_pitch, camera_yaw);

        }
        else
        {
            m_map_renderer->GetCamera()->SetPosition(camera_pos.x, camera_pos.y, camera_pos.z);
            m_map_renderer->GetCamera()->SetFrustumAsOrthographic(
              camera_frustrum_width, camera_frustrum_height, camera_near, camera_far,
              camera_uses_reverse_z);
            m_map_renderer->GetCamera()->SetOrientation(camera_pitch, camera_yaw);
        }

        m_map_renderer->Update(0); // Update camera CB
    }
}

void MapBrowser::RenderShadows()
{
    if (m_map_renderer->GetTerrain() && m_map_renderer->GetShouldRerenderShadows()) {
        m_map_renderer->SetShouldRerenderShadows(false);

        bool should_render_sky = m_map_renderer->GetShouldRenderSky();
        m_map_renderer->SetShouldRenderSky(false);
        const auto camera_type = m_map_renderer->GetCamera()->GetCameraType();
        const auto camera_pos = m_map_renderer->GetCamera()->GetPosition3f();
        const auto camera_pitch = m_map_renderer->GetCamera()->GetPitch();
        const auto camera_yaw = m_map_renderer->GetCamera()->GetYaw();
        const auto camera_fovY = m_map_renderer->GetCamera()->GetFovY();
        const auto camera_frustrum_width = m_map_renderer->GetCamera()->GetViewWidth();
        const auto camera_frustrum_height = m_map_renderer->GetCamera()->GetViewHeight();
        const auto camera_aspect_ration = m_map_renderer->GetCamera()->GetAspectRatio();
        const auto camera_near = m_map_renderer->GetCamera()->GetNearZ();
        const auto camera_far = m_map_renderer->GetCamera()->GetFarZ();
        const auto camera_uses_reverse_z = m_map_renderer->GetCamera()->UsesReverseZ();

        XMFLOAT3 corners[8] = {
            { m_map_renderer->GetTerrain()->m_bounds.map_min_x, m_map_renderer->GetTerrain()->m_bounds.map_min_y, m_map_renderer->GetTerrain()->m_bounds.map_min_z }, // Min corner
            { m_map_renderer->GetTerrain()->m_bounds.map_max_x, m_map_renderer->GetTerrain()->m_bounds.map_min_y, m_map_renderer->GetTerrain()->m_bounds.map_min_z }, // Min y, max x, min z
            { m_map_renderer->GetTerrain()->m_bounds.map_min_x, m_map_renderer->GetTerrain()->m_bounds.map_max_y, m_map_renderer->GetTerrain()->m_bounds.map_min_z }, // Max y, min x, min z
            { m_map_renderer->GetTerrain()->m_bounds.map_max_x, m_map_renderer->GetTerrain()->m_bounds.map_max_y, m_map_renderer->GetTerrain()->m_bounds.map_min_z }, // Max y, max x, min z
            { m_map_renderer->GetTerrain()->m_bounds.map_min_x, m_map_renderer->GetTerrain()->m_bounds.map_min_y, m_map_renderer->GetTerrain()->m_bounds.map_max_z }, // Min y, min x, max z
            { m_map_renderer->GetTerrain()->m_bounds.map_max_x, m_map_renderer->GetTerrain()->m_bounds.map_min_y, m_map_renderer->GetTerrain()->m_bounds.map_max_z }, // Min y, max x, max z
            { m_map_renderer->GetTerrain()->m_bounds.map_min_x, m_map_renderer->GetTerrain()->m_bounds.map_max_y, m_map_renderer->GetTerrain()->m_bounds.map_max_z }, // Max y, min x, max z
            { m_map_renderer->GetTerrain()->m_bounds.map_max_x, m_map_renderer->GetTerrain()->m_bounds.map_max_y, m_map_renderer->GetTerrain()->m_bounds.map_max_z }  // Max corner
        };


        // each of these are between -1 and 1 is the vector the light is moving
        const float cam_pos_x = -m_map_renderer->GetDirectionalLight().direction.x;
        const float cam_pos_y = -m_map_renderer->GetDirectionalLight().direction.y;
        const float cam_pos_z = -m_map_renderer->GetDirectionalLight().direction.z;
        constexpr float pos_scale = 50000;

        m_map_renderer->GetCamera()->SetPosition(cam_pos_x * pos_scale, cam_pos_y * pos_scale, cam_pos_z * pos_scale);
        m_map_renderer->GetCamera()->LookAt(m_map_renderer->GetCamera()->GetPosition(), { 0,0,0 }, { 0,1,0 });
        m_map_renderer->GetCamera()->Update(0);
        auto view = m_map_renderer->GetCamera()->GetView();

        // Use view matrix to compute new bounding box.
        XMFLOAT3 transformedCorners[8];
        for (int i = 0; i < 8; ++i) {
            XMVECTOR corner = XMLoadFloat3(&corners[i]);
            corner = XMVector3TransformCoord(corner, view);
            XMStoreFloat3(&transformedCorners[i], corner);
        }

        float minX = FLT_MAX, maxX = -FLT_MAX, minY = FLT_MAX, maxY = -FLT_MAX, minZ = FLT_MAX, maxZ = -FLT_MAX;

        for (auto& corner : transformedCorners) {
            minX = std::min(minX, corner.x);
            maxX = std::max(maxX, corner.x);
            minY = std::min(minY, corner.y);
            maxY = std::max(maxY, corner.y);
            minZ = std::min(minZ, corner.z);
            maxZ = std::max(maxZ, corner.z);
        }

        float frustum_width = maxX - minX;
        float frustum_height = maxY - minY;
        float frustum_near = minZ;
        float frustum_far = maxZ;


        m_map_renderer->SetFrustumAsOrthographic(
          frustum_width, frustum_height, frustum_near, frustum_far, true);
        m_map_renderer->GetCamera()->Update(0);

#ifdef _DEBUG
        constexpr float shadowmap_width = 16384 / 2;
        constexpr float shadowmap_height = 16384 / 2;
#else
        constexpr float shadowmap_width = 8192;
        constexpr float shadowmap_height = 8192;
#endif

        // Update Camera Constant Buffer with light view projection matrix
        view = m_map_renderer->GetCamera()->GetView();
        const auto proj = m_map_renderer->GetCamera()->GetProj();
        auto curr_per_camera_cb = m_map_renderer->GetPerCameraCB();
        XMStoreFloat4x4(&curr_per_camera_cb.directional_light_view, XMMatrixTranspose(view));
        XMStoreFloat4x4(&curr_per_camera_cb.directional_light_proj, XMMatrixTranspose(proj));
        curr_per_camera_cb.shadowmap_texel_size_x = 1.0f / shadowmap_width;
        curr_per_camera_cb.shadowmap_texel_size_y = 1.0f / shadowmap_height;
        m_map_renderer->SetPerCameraCB(curr_per_camera_cb);

        m_map_renderer->Update(0); // Update camera CB

        m_deviceResources->CreateShadowResources(static_cast<UINT>(shadowmap_width), static_cast<UINT>(shadowmap_height));
        ClearShadow();
        m_map_renderer->RenderForShadowMap(m_deviceResources->GetShadowMapDSV());

        auto shadowMapSRV = m_deviceResources->GetShadowMapSRV();

        int terrain_mesh_id = m_map_renderer->GetTerrainMeshId();
        auto terrain_mesh_instance = m_map_renderer->GetMeshManager()->GetMesh(terrain_mesh_id);
        terrain_mesh_instance->SetTextures({ shadowMapSRV }, 3);

        const auto& props_mesh_ids = m_map_renderer->GetPropsMeshIds();
        for (const auto& prop_mesh_ids : props_mesh_ids) {
            for (const auto prop_mesh_id : prop_mesh_ids.second) {
                auto prop_mesh_instance = m_map_renderer->GetMeshManager()->GetMesh(prop_mesh_id);
                prop_mesh_instance->SetTextures({ shadowMapSRV }, 0);
            }
        }

        //const auto& shore_mesh_ids = m_map_renderer->GetShoreMeshIds();
        //for (const auto shore_mesh_id : shore_mesh_ids) {
        //    auto shore_mesh_instance = m_map_renderer->GetMeshManager()->GetMesh(shore_mesh_id);
        //    shore_mesh_instance->SetTextures({ shadowMapSRV }, 0);
        //}

        // Restore settings
        if (camera_type == CameraType::Perspective)
        {
            m_map_renderer->GetCamera()->SetPosition(camera_pos.x, camera_pos.y, camera_pos.z);
            m_map_renderer->GetCamera()->SetFrustumAsPerspective(
              camera_fovY, camera_aspect_ration, camera_near, camera_far, camera_uses_reverse_z);
            m_map_renderer->GetCamera()->SetOrientation(camera_pitch, camera_yaw);

        }
        else
        {
            m_map_renderer->GetCamera()->SetPosition(camera_pos.x, camera_pos.y, camera_pos.z);
            m_map_renderer->GetCamera()->SetFrustumAsOrthographic(
              camera_frustrum_width, camera_frustrum_height, camera_near, camera_far,
              camera_uses_reverse_z);
            m_map_renderer->GetCamera()->SetOrientation(camera_pitch, camera_yaw);
        }

        m_map_renderer->Update(0); // Update camera CB

        m_map_renderer->SetShouldRenderSky(should_render_sky);
    }
}

// Helper method to clear the back buffers.
void MapBrowser::Clear()
{
    m_deviceResources->PIXBeginEvent(L"Clear");

    // Clear the views.
    auto context = m_deviceResources->GetD3DDeviceContext();
    auto renderTarget = m_deviceResources->GetRenderTargetView();
    auto pickingRenderTarget = m_deviceResources->GetPickingRenderTargetView();
    auto depthStencil = m_deviceResources->GetDepthStencilView();

    // Use model viewer background color if active, otherwise use map renderer's clear color
    DirectX::XMFLOAT4 clear_color;
    if (g_modelViewerState.isActive)
    {
        clear_color = g_modelViewerState.options.backgroundColor;
    }
    else
    {
        clear_color = m_map_renderer->GetClearColor();
    }
    context->ClearRenderTargetView(renderTarget, (float*)(&clear_color));
    // Clear picking target with a color that represents "no object" (e.g., black or white with alpha 1)
    float pickingClearColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f }; // Or {1,1,1,1}
    context->ClearRenderTargetView(pickingRenderTarget, pickingClearColor);
    context->ClearDepthStencilView(depthStencil, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f, 0);

    ID3D11RenderTargetView* multipleRenderTargets[] = { renderTarget, pickingRenderTarget };
    context->OMSetRenderTargets(2, multipleRenderTargets, depthStencil);

    // Set the viewport.
    auto const viewport = m_deviceResources->GetScreenViewport();
    context->RSSetViewports(1, &viewport);

    m_deviceResources->PIXEndEvent();
}
#pragma endregion

void MapBrowser::ClearOffscreen() {
    m_deviceResources->PIXBeginEvent(L"ClearOffscreen");
    auto context = m_deviceResources->GetD3DDeviceContext();
    auto renderTarget = m_deviceResources->GetOffscreenRenderTargetView();
    auto depthStencil = m_deviceResources->GetOffscreenDepthStencilView();

    const auto& clear_color = m_map_renderer->GetClearColor();
    context->ClearRenderTargetView(renderTarget, (float*)(&clear_color));
    context->ClearDepthStencilView(depthStencil, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f, 0);

    context->OMSetRenderTargets(1, &renderTarget, depthStencil);

    auto const viewport = m_deviceResources->GetOffscreenViewport();
    context->RSSetViewports(1, &viewport);
    m_deviceResources->PIXEndEvent();
}

void MapBrowser::ClearShadow()
{
    m_deviceResources->PIXBeginEvent(L"ClearShadow");
    auto context = m_deviceResources->GetD3DDeviceContext();
    auto depthStencil = m_deviceResources->GetShadowMapDSV();

    context->OMSetRenderTargets(0, nullptr, depthStencil);
    context->ClearDepthStencilView(depthStencil, D3D11_CLEAR_DEPTH, 0.0f, 0);



    auto const viewport = m_deviceResources->GetShadowViewport();
    context->RSSetViewports(1, &viewport);
    m_deviceResources->PIXEndEvent();
}

void MapBrowser::ClearReflection()
{
    m_deviceResources->PIXBeginEvent(L"ClearReflection");

    // Clear the views.
    auto context = m_deviceResources->GetD3DDeviceContext();
    auto renderTarget = m_deviceResources->GetReflectionRTV();
    auto depthStencil = m_deviceResources->GetReflectionDSV();

    const auto& clear_color = m_map_renderer->GetClearColor();
    context->ClearRenderTargetView(renderTarget, (float*)(&clear_color));
    context->ClearDepthStencilView(depthStencil, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 0.0f, 0);

    context->OMSetRenderTargets(1, &renderTarget, depthStencil);

    // Set the viewport.
    auto const viewport = m_deviceResources->GetReflectionViewport();
    context->RSSetViewports(1, &viewport);

    m_deviceResources->PIXEndEvent();
}

void MapBrowser::ShowErrorMessage() {
    if (m_show_error_msg) {
        // Set the window to be centered
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f,
            ImGui::GetIO().DisplaySize.y * 0.5f),
            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));

        // Set the window to have a red border
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.0f, 0.0f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f); // Set border size


        // Create a window that is not resizable, not movable and with a title bar
        ImGui::Begin("Error", &m_show_error_msg, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);

        // Display the error message with TextWrapped
        ImGui::TextWrapped("%s", m_error_msg.c_str());

        // Close button
        if (ImGui::Button("Close")) {
            m_show_error_msg = false;
            m_error_msg = ""; // Clear error message after closing
        }

        // End the window
        ImGui::End();

        // Pop the style color and style var for the border
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
}

#pragma region Message Handlers
// Message handlers
void MapBrowser::OnActivated()
{
    // TODO: MapBrowser is becoming active window.
}

void MapBrowser::OnDeactivated()
{
    // TODO: MapBrowser is becoming background window.
}

void MapBrowser::OnSuspending()
{
    // TODO: MapBrowser is being power-suspended (or minimized).
}

void MapBrowser::OnResuming()
{
    m_timer.ResetElapsedTime();

    // TODO: MapBrowser is being power-resumed (or returning from minimize).
}

void MapBrowser::OnWindowMoved()
{
    auto const r = m_deviceResources->GetOutputSize();
    m_deviceResources->WindowSizeChanged(r.right, r.bottom);
}

void MapBrowser::OnDisplayChange() { m_deviceResources->UpdateColorSpace(); }

void MapBrowser::OnWindowSizeChanged(int width, int height)
{
    if (!m_deviceResources->WindowSizeChanged(width, height))
        return;

    CreateWindowSizeDependentResources();

    m_map_renderer->OnViewPortChanged(static_cast<float>(width), static_cast<float>(height));
}

// Properties
void MapBrowser::GetDefaultSize(int& width, int& height) const noexcept
{
    width = 1600;
    height = 900;
}
#pragma endregion

#pragma region Direct3D Resources
// These are the resources that depend on the device.
void MapBrowser::CreateDeviceDependentResources()
{
    auto device = m_deviceResources->GetD3DDevice();
}

// Allocate all memory resources that change on a window SizeChanged event.
void MapBrowser::CreateWindowSizeDependentResources()
{
    // TODO: Initialize windows-size dependent objects here.
}

void MapBrowser::OnDeviceLost()
{
    // TODO: Add Direct3D resource cleanup here.
}

void MapBrowser::OnDeviceRestored()
{
    CreateDeviceDependentResources();

    CreateWindowSizeDependentResources();
}

void MapBrowser::DrawStopExtractionButton() {
    bool is_extracting = !m_mft_indices_to_extract.empty() || !m_mft_indices_to_extract_textures.empty();
    if (is_extracting) {
        // Set the window to be centered on the screen
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetIO().DisplaySize.x * 0.5f,
            ImGui::GetIO().DisplaySize.y * 0.5f),
            ImGuiCond_Always, ImVec2(0.5f, 0.5f));

        // Push style color for the window border to be red
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(1.0f, 0.0f, 0.0f, 1.0f));

        // Set the border size to make the red frame visible
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 2.0f);

        // Begin a new window for the button
        ImGui::Begin("Stop Extraction", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_AlwaysAutoResize);

        // Determine button label based on which extraction is running
        const char* buttonLabel = "Stop Extraction"; // Generic default
        if (!m_mft_indices_to_extract_textures.empty()) {
            buttonLabel = "Stop Texture Extraction";
        }
        else if (!m_mft_indices_to_extract.empty()) {
            buttonLabel = "Stop Map Extraction";
        }

        // Render the button and handle its press
        if (ImGui::Button(buttonLabel)) {
            m_mft_indices_to_extract.clear(); // Clear map extraction queue
            m_mft_indices_to_extract_textures.clear(); // Clear texture extraction queue
            m_total_textures_to_extract = 0; // Reset texture count
            CloseTextureErrorLog(); // Close log file if stopped manually
        }

        // End the window
        ImGui::End();

        // Pop the style color and style var to revert back to the default style
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
}


void MapBrowser::ProcessTextureExtraction(int index, const std::wstring& save_directory)
{
    DATManager* dat_manager = m_dat_managers[m_dat_manager_to_show_in_dat_browser].get();
    const auto& mft = dat_manager->get_MFT();
    if (index < 0 || index >= mft.size()) {
        std::wstring error_str = std::format(L"Invalid MFT index {} provided for texture extraction.", index);
        OutputDebugStringW(error_str.c_str());
        WriteToTextureErrorLog(index, -1, error_str);
        return; // Continue to next item without stopping the whole process
    }

    const auto& entry = mft[index];
    unsigned char* raw_data = nullptr;
    ComPtr<ID3D11Texture2D> localTexture;
    ComPtr<ID3D11ShaderResourceView> localSrv;
    int texWidth = 0, texHeight = 0;
    std::vector<RGBA> rgba_data; // Needed for DDS parsing result
    DirectX::ScratchImage ddsImage; // To hold data from DDS

    try {
        // Always read raw file data for extraction
        raw_data = dat_manager->read_file(index);
        if (!raw_data) {
            throw std::runtime_error(std::format("Failed to read file data for index {}.", index));
        }

        DXGI_FORMAT format = DXGI_FORMAT_UNKNOWN;
        const void* pixelDataPtr = nullptr;
        UINT bytesPerPixel = 0;
        ComPtr<ID3D11Device> device = m_deviceResources->GetD3DDevice();

        if (entry.type == DDS) {
            DirectX::TexMetadata metadata;
            HRESULT hr = DirectX::LoadFromDDSMemory(raw_data, entry.uncompressedSize, DirectX::DDS_FLAGS_NONE, &metadata, ddsImage);
            if (FAILED(hr)) {
                throw std::runtime_error(std::format("LoadFromDDSMemory failed for index {}. HRESULT: 0x{:X}", index, hr));
            }

            DXGI_FORMAT targetFormat = DXGI_FORMAT_B8G8R8A8_UNORM;
            if (metadata.format != targetFormat)
            {
                DirectX::ScratchImage convertedImage;
                hr = DirectX::Convert(*ddsImage.GetImage(0, 0, 0), targetFormat, DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, convertedImage);
                if (FAILED(hr)) {
                    throw std::runtime_error(std::format("DDS Convert failed for index {}. HRESULT: 0x{:X}", index, hr));
                }
                // ddsImage is already a ScratchImage, no need to Release, just move assign
                ddsImage = std::move(convertedImage); // Replace original with converted
                metadata = ddsImage.GetMetadata(); // Get updated metadata
            }

            format = metadata.format;
            texWidth = static_cast<int>(metadata.width);
            texHeight = static_cast<int>(metadata.height);
            pixelDataPtr = ddsImage.GetPixels();
            bytesPerPixel = BytesPerPixel(format);

        }
        else if (is_type_texture(static_cast<FileType>(entry.type))) {
            DatTexture dat_texture = dat_manager->parse_ffna_texture_file(index);
            if (dat_texture.width > 0 && dat_texture.height > 0) {
                texWidth = dat_texture.width;
                texHeight = dat_texture.height;
                format = DXGI_FORMAT_B8G8R8A8_UNORM;
                rgba_data = std::move(dat_texture.rgba_data);
                pixelDataPtr = rgba_data.data();
                bytesPerPixel = sizeof(RGBA);
            }
            else {
                throw std::runtime_error(std::format("ProcessImageFile failed or returned invalid dimensions for index {}.", index));
            }
        }
        else {
            throw std::runtime_error(std::format("Attempting to extract non-texture file at index {} as texture.", index));
        }

        if (!pixelDataPtr || texWidth <= 0 || texHeight <= 0 || bytesPerPixel == 0) {
            throw std::runtime_error(std::format("Invalid texture data derived for index {}.", index));
        }


        // Create temporary D3D11Texture2D
        D3D11_TEXTURE2D_DESC texDesc = {};
        texDesc.Width = texWidth;
        texDesc.Height = texHeight;
        texDesc.MipLevels = 1; // Create only one mip level for saving
        texDesc.ArraySize = 1;
        texDesc.Format = format; // Use the determined format
        texDesc.SampleDesc.Count = 1;
        texDesc.Usage = D3D11_USAGE_DEFAULT;
        texDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        texDesc.CPUAccessFlags = 0;
        texDesc.MiscFlags = 0;

        D3D11_SUBRESOURCE_DATA initData = {};
        initData.pSysMem = pixelDataPtr;
        initData.SysMemPitch = texWidth * bytesPerPixel;
        initData.SysMemSlicePitch = initData.SysMemPitch * texHeight;

        HRESULT hr = device->CreateTexture2D(&texDesc, &initData, localTexture.GetAddressOf());
        if (FAILED(hr)) throw std::runtime_error(std::format("CreateTexture2D failed for index {}. HRESULT: 0x{:X}", index, hr));

        // Create temporary ID3D11ShaderResourceView
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = texDesc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        srvDesc.Texture2D.MostDetailedMip = 0;

        hr = device->CreateShaderResourceView(localTexture.Get(), &srvDesc, localSrv.GetAddressOf());
        if (FAILED(hr)) throw std::runtime_error(std::format("CreateShaderResourceView failed for index {}. HRESULT: 0x{:X}", index, hr));

        // --- Create Subfolder ---
        FileType fileTypeEnum = static_cast<FileType>(entry.type);
        std::wstring typeSubfolderName = typeToWString(fileTypeEnum);
        if (typeSubfolderName == L" ") {
            typeSubfolderName = L"UnknownType";
        }
        std::filesystem::path subFolderPath = std::filesystem::path(save_directory) / typeSubfolderName;

        // Create directory if it doesn't exist
        std::error_code ec;
        if (!std::filesystem::exists(subFolderPath)) {
            if (!std::filesystem::create_directories(subFolderPath, ec)) {
                // Handle error - couldn't create directory
                throw std::runtime_error(std::format("Failed to create directory: {}. Error code: {}", subFolderPath.string(), ec.value()));
            }
        }
        // --- End Create Subfolder ---


        // Construct filename and save
        std::wstring filename = std::format(L"texture_0x{:X}.png", entry.Hash);
        std::filesystem::path fullPath = subFolderPath / filename;

        std::wstring fullPathStr = fullPath.wstring();
        if (!m_map_renderer || !m_map_renderer->GetTextureManager()) {
            throw std::runtime_error("TextureManager is not available for saving.");
        }
        if (!SaveTextureToPng(localSrv.Get(), fullPathStr, m_map_renderer->GetTextureManager())) {
            throw std::runtime_error(std::format("Failed to save texture to PNG for index {}.", index));
        }

        // Cleanup raw data if allocated
        if (raw_data) {
            delete[] raw_data;
            raw_data = nullptr;
        }
        // ComPtrs handle D3D resource release automatically
    }
    catch (const std::exception& e) {
        // Log the error instead of showing a popup and stopping
        std::string error_what = e.what();
        std::wstring error_msg_w(error_what.begin(), error_what.end());
        std::wstring log_entry = std::format(L"MFT Index: {}, File Hash: 0x{:X}, Error: {}", index, entry.Hash, error_msg_w);
        OutputDebugStringW(log_entry.c_str());
        OutputDebugStringA("\n"); // For VS Output Window clarity
        WriteToTextureErrorLog(index, entry.Hash, error_msg_w);
        if (raw_data) { delete[] raw_data; } // Ensure cleanup even on exception
    }
    catch (...) {
        // Log the unknown error
        std::wstring log_entry = std::format(L"MFT Index: {}, File Hash: 0x{:X}, Error: Unknown error.", index, entry.Hash);
        OutputDebugStringW(log_entry.c_str());
        OutputDebugStringA("\n"); // For VS Output Window clarity
        WriteToTextureErrorLog(index, entry.Hash, L"Unknown error.");
        if (raw_data) { delete[] raw_data; } // Ensure cleanup even on exception
    }
}


void MapBrowser::OpenTextureErrorLog(const std::wstring& save_directory) {
    if (m_is_texture_error_log_open) {
        m_texture_error_log_file.close();
    }
    std::filesystem::path logPath = std::filesystem::path(save_directory) / L"texture_extraction_errors.log";
    m_texture_error_log_file.open(logPath, std::ios::out | std::ios::trunc); // Open in truncate mode
    if (m_texture_error_log_file.is_open()) {
        m_is_texture_error_log_open = true;
        m_texture_error_log_file << L"Texture Extraction Errors Log\n";
        m_texture_error_log_file << L"-----------------------------\n";
        m_texture_error_log_file.flush();
    }
    else {
        OutputDebugStringA("Failed to open texture error log file.\n");
    }
}

void MapBrowser::CloseTextureErrorLog() {
    if (m_is_texture_error_log_open) {
        m_texture_error_log_file.close();
        m_is_texture_error_log_open = false;
    }
}

void MapBrowser::WriteToTextureErrorLog(int mft_index, int file_hash, const std::wstring& error_message) {
    if (m_is_texture_error_log_open && m_texture_error_log_file.is_open()) {
        m_texture_error_log_file << L"MFT Index: " << mft_index;
        if (file_hash >= 0) {
            m_texture_error_log_file << L", File Hash: 0x" << std::hex << file_hash << std::dec;
        }
        m_texture_error_log_file << L", Error: " << error_message << L"\n";
        m_texture_error_log_file.flush(); // Ensure it's written immediately
    }
}


#pragma endregion

// ---------------------------------------------------------------------------
// Replay Window Management
// ---------------------------------------------------------------------------

void MapBrowser::ProcessPendingReplayRequest()
{
    if (!g_pendingReplay.requested) return;
    g_pendingReplay.requested = false;
    // Reset at once: the replay buttons set only `requested` and `match`.
    const bool openReplay = g_pendingReplay.openReplay;
    g_pendingReplay.openReplay = true;

    // Don't start if a download is already in progress
    if (m_playDl.state.load() == PlayDownloadState::Downloading)
        return;

    // A download-only request needs no gw.dat: nothing is rendered.
    if (!openReplay && !g_pendingReplay.match.is_cloud_only)
        return;

    // Require DAT MFT metadata to be loaded (don't need full background scan)
    if (openReplay && (m_dat_managers.count(0) == 0 ||
        m_dat_managers[0]->m_initialization_state < InitializationState::IndexReady))
    {
        MessageBoxA(m_deviceResources->GetWindow(),
            "gw.dat is not loaded yet. Please open gw.dat first.",
            "Replay Error", MB_OK | MB_ICONWARNING);
        return;
    }

    if (openReplay && !m_hash_index_initialized)
    {
        MessageBoxA(m_deviceResources->GetWindow(),
            "gw.dat is still indexing. Please wait a moment and try again.",
            "Replay Error", MB_OK | MB_ICONWARNING);
        return;
    }

    auto& match = g_pendingReplay.match;

    // If cloud-only, start an async download
    if (match.is_cloud_only && m_cloudProvider && m_matchIndex)
    {
        const RemoteMatchEntry* entry = m_matchIndex->FindEntry(match.folder_name);
        if (!entry)
        {
            MessageBoxA(m_deviceResources->GetWindow(),
                "Could not find this match in the cloud index.",
                "Download Error", MB_OK | MB_ICONWARNING);
            return;
        }

        // Clean up any previous download thread
        if (m_playDl.thread.joinable())
            m_playDl.thread.join();

        m_playDl.originalMatch = match;
        m_playDl.openReplay = openReplay;
        m_playDl.bytesReceived.store(0);
        m_playDl.bytesTotal.store(entry->size_bytes);
        m_playDl.errorMsg.clear();
        m_playDl.state.store(PlayDownloadState::Downloading);
        g_cloudDownloadInProgress = true;
        g_cloudDownloadFolder = match.folder_name;
        g_cloudDownloadReceived.store(0);
        g_cloudDownloadTotal.store(entry->size_bytes);

        // Capture entry by value for the background thread
        RemoteMatchEntry entryCopy = *entry;
        m_playDl.thread = std::thread([this, entryCopy]() {
            auto progressFn = [this](uint64_t received, uint64_t total) {
                m_playDl.bytesReceived.store(received);
                g_cloudDownloadReceived.store(received);
                if (total > 0)
                {
                    m_playDl.bytesTotal.store(total);
                    g_cloudDownloadTotal.store(total);
                }
            };
            m_playDl.result = m_cloudProvider->EnsureMatchAvailable(entryCopy, progressFn);
            if (m_playDl.result.success)
                m_playDl.state.store(PlayDownloadState::Complete);
            else
            {
                m_playDl.errorMsg = m_playDl.result.error;
                m_playDl.state.store(PlayDownloadState::Error);
            }
        });
        return; // Don't create ReplayWindow yet — ProcessCloudDownloadResult will do it
    }

    // Local match: open directly
    // Update retention timestamp for cached matches in cloud mode
    if (m_cloudProvider)
        CloudReplayProvider::WriteLastPlayed(std::filesystem::path(match.folder_path));

    HINSTANCE hInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtr(m_deviceResources->GetWindow(), GWLP_HINSTANCE));
    ReplayWindow* rw = ReplayWindow::Create(
        hInst, match, m_dat_managers[0].get(), m_hash_index);

    if (rw)
        m_replay_windows.emplace_back(rw);

    // HOW MANY REPLAY WINDOWS ARE OPEN AT ONCE IS A FACT WORTH HAVING IN THE LOG.
    //
    // Nothing here closes the previous one: this is a vector and opening a second match appends to
    // it. Each window builds its own graphics device, so with two open there are two devices in the
    // process, and any state the application keeps once per PROCESS rather than once per window -
    // a compiled program, a cached identifier, a pipeline state a function-local static remembers -
    // is then shared between two devices that must not share anything. A log that says how many
    // windows are open is what makes that explanation available after the fact instead of guessed.
    RunLog::Line("replay: a window opened - %zu replay window(s) now open, each with its own"
                 " graphics device",
                 m_replay_windows.size());
}

void MapBrowser::ProcessCloudDownloadResult()
{
    auto state = m_playDl.state.load();
    if (state != PlayDownloadState::Complete && state != PlayDownloadState::Error)
        return;

    if (m_playDl.thread.joinable())
        m_playDl.thread.join();

    g_cloudDownloadInProgress = false;

    if (state == PlayDownloadState::Error)
    {
        m_playDl.state.store(PlayDownloadState::Idle);
        // A shared match: the download's overlay is in the Library, which may be hidden.
        if (!m_linkAwaitingFolder.empty() && m_playDl.originalMatch.folder_name == m_linkAwaitingFolder)
        {
            RunLog::Line("link: the download of '%s' failed - %s", m_linkAwaitingFolder.c_str(),
                         m_playDl.errorMsg.c_str());
            FailPendingLink("the download failed", "Could not download the shared match");
        }
        // Error toast will show via the overlay; no blocking messagebox
        return;
    }

    // Download succeeded — rescan library to get full metadata from infos.json
    m_replay_library.RescanDiff();

    MatchMeta match = m_playDl.originalMatch;

    // Find the freshly scanned match with full metadata
    bool found = false;
    for (const auto& scanned : m_replay_library.GetMatches())
    {
        if (scanned.folder_name == match.folder_name)
        {
            match = scanned;
            found = true;
            break;
        }
    }

    if (!found)
    {
        // Fallback: parse infos.json directly
        auto infosPath = m_playDl.result.localPath / "infos.json";
        MatchMeta directMeta;
        if (LocalReplayProvider::ParseInfosJson(infosPath, directMeta))
        {
            directMeta.folder_name = m_playDl.originalMatch.folder_name;
            directMeta.folder_path = m_playDl.result.localPath.string();
            match = directMeta;
        }
        else
        {
            match.folder_path = m_playDl.result.localPath.string();
            match.is_cloud_only = false;
        }
    }

    m_playDl.state.store(PlayDownloadState::Idle);

    // Ensure retention timestamp is written
    CloudReplayProvider::WriteLastPlayed(m_playDl.result.localPath);

    // Downloaded for the Library's analysis tabs: the rescan above made it local, which is all
    // they need.
    if (!m_playDl.openReplay)
        return;

    // Create the replay window with full metadata
    HINSTANCE hInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtr(m_deviceResources->GetWindow(), GWLP_HINSTANCE));
    ReplayWindow* rw = ReplayWindow::Create(
        hInst, match, m_dat_managers[0].get(), m_hash_index);

    if (rw)
        m_replay_windows.emplace_back(rw);

    // See the note at the other site that opens one of these.
    RunLog::Line("replay: a window opened - %zu replay window(s) now open, each with its own"
                 " graphics device",
                 m_replay_windows.size());
}

// ---------------------------------------------------------------------------
// DEV TOOL - attribute-solver batch.
//
// GWO_ATTR_BATCH=<file> lists match folders, one per line. Each is opened (minimised, without
// focus), left to load until its attribute solve has run - which writes the GWO_ATTR_DEBUG dump -
// then closed; after the last one the app exits. No input is ever sent. Not a user feature.
// ---------------------------------------------------------------------------

void MapBrowser::StartAttrBatchFromEnv()
{
    char listPath[MAX_PATH] = {};
    // GWO_COMMS_SELFTEST=<match folder>[;<match folder>...] with no batch list: those folders are
    // the batch (ReplayWindow_Comms.cpp runs the comms self-test in each).
    char commsTest[4096] = {};
    if (GetEnvironmentVariableA("GWO_ATTR_BATCH", listPath, (DWORD)sizeof(listPath)) == 0 &&
        GetEnvironmentVariableA("GWO_COMMS_SELFTEST", commsTest, (DWORD)sizeof(commsTest)) > 0)
    {
        const std::string spec = commsTest;
        for (size_t a = 0; a <= spec.size();)
        {
            size_t e = spec.find(';', a);
            if (e == std::string::npos) e = spec.size();
            const std::string item = spec.substr(a, e - a);
            if (!item.empty() && item != "1") m_attrBatch.folders.push_back(item);
            a = e + 1;
        }
        m_attrBatch.active = !m_attrBatch.folders.empty();
        ReplayWindow::s_openWithoutFocus = m_attrBatch.active;
        RunLog::Line("comms-selftest: %zu match folder(s) from GWO_COMMS_SELFTEST", m_attrBatch.folders.size());
        return;
    }
    if (listPath[0] == 0)
        return;

    std::ifstream in(listPath);
    std::string line;
    while (std::getline(in, line))
    {
        while (!line.empty() && (line.back() == '' || line.back() == ' ' || line.back() == '	'))
            line.pop_back();
        if (!line.empty())
            m_attrBatch.folders.push_back(line);
    }
    m_attrBatch.active = !m_attrBatch.folders.empty();
    ReplayWindow::s_openWithoutFocus = m_attrBatch.active;

    // GWO_MAP_PICTURES=<folder>: each window saves its map's top-down picture there (the repo's
    // Textures/Map_Pictures, shipped with the app) and closes as soon as it has.
    char picDir[MAX_PATH] = {};
    if (m_attrBatch.active &&
        GetEnvironmentVariableA("GWO_MAP_PICTURES", picDir, (DWORD)sizeof(picDir)) > 0)
    {
        m_attrBatch.mapPictures = true;
        ReplayWindow::s_mapPictureOutDir = std::filesystem::path(picDir);
        RunLog::Line("map-pictures: each match saves its map picture to '%s'", picDir);
    }

    // GWO_CLIP_SELFTEST=<file.gif>[|<start seconds>]: each window also renders one GIF clip.
    char clipTest[MAX_PATH * 2] = {};
    if (m_attrBatch.active &&
        GetEnvironmentVariableA("GWO_CLIP_SELFTEST", clipTest, (DWORD)sizeof(clipTest)) > 0)
    {
        std::string spec = clipTest;
        const size_t bar = spec.find('|');
        if (bar != std::string::npos)
        {
            ReplayWindow::s_clipSelfTestAt = std::strtof(spec.c_str() + bar + 1, nullptr);
            spec.resize(bar);
        }
        ReplayWindow::s_clipSelfTestPath = std::filesystem::path(spec).wstring();
        RunLog::Line("clip-selftest: each match renders a clip to '%s'", spec.c_str());
    }

    // GWO_TOUR_SHOT=<folder>: each window also pictures the replay tour (ReplayWindow_Tour.cpp).
    char tourShot[MAX_PATH] = {};
    if (m_attrBatch.active && GetEnvironmentVariableA("GWO_TOUR_SHOT", tourShot, (DWORD)sizeof(tourShot)) > 0)
    {
        ReplayWindow::s_tourShotDir = std::filesystem::path(tourShot);
        RunLog::Line("tour-shot: each match pictures the replay tour in '%s'", tourShot);
    }

    // GWO_CHARACTER_SHOT=<folder>[|<match seconds>[|<party slot>]]: each window also pictures a character
    // panel (ReplayWindow_CharacterPanel.cpp).
    char characterShot[MAX_PATH] = {};
    if (m_attrBatch.active &&
        GetEnvironmentVariableA("GWO_CHARACTER_SHOT", characterShot, (DWORD)sizeof(characterShot)) > 0)
    {
        std::string spec = characterShot;
        const size_t bar = spec.find('|');
        if (bar != std::string::npos)
        {
            ReplayWindow::s_characterShotAt = std::strtof(spec.c_str() + bar + 1, nullptr);
            if (const size_t bar2 = spec.find('|', bar + 1); bar2 != std::string::npos)
                ReplayWindow::s_characterShotSlot = std::atoi(spec.c_str() + bar2 + 1);
            spec.resize(bar);
        }
        ReplayWindow::s_characterShotDir = std::filesystem::path(spec);
        RunLog::Line("character-shot: each match pictures a character panel in '%s'", spec.c_str());
    }
    RunLog::Line("attr-batch: %zu match folder(s) listed in '%s'", m_attrBatch.folders.size(), listPath);
}

void MapBrowser::ProcessAttrBatch()
{
    if (!m_attrBatch.active) return;

    // Same preconditions as opening a replay by hand.
    if (m_dat_managers.count(0) == 0 ||
        m_dat_managers[0]->m_initialization_state < InitializationState::IndexReady ||
        !m_hash_index_initialized)
        return;

    if (m_attrBatch.current)
    {
        ReplayWindow* rw = m_attrBatch.current;
        bool alive = false;
        for (auto& w : m_replay_windows)
            if (w.get() == rw && w->IsAlive()) alive = true;

        if (alive)
        {
            const auto secs = std::chrono::duration<double>(
                std::chrono::steady_clock::now() - m_attrBatch.openedAt).count();
            const bool done = m_attrBatch.mapPictures
                ? rw->MapImageCaptureTried()
                : rw->AttributesDeduced() && rw->ClipSelfTestDone() && rw->SoundSelfTestDone() &&
                  rw->CommsSelfTestDone() && rw->TourShotDone() && rw->CharacterShotDone();
            if (!done && !rw->LoadFailed() && secs < 600.0)
                return;
            RunLog::Line("attr-batch: closing '%s' - %s after %.0f s",
                         m_attrBatch.folders[m_attrBatch.next - 1].c_str(),
                         done ? "attributes solved" : (rw->LoadFailed() ? "LOAD FAILED" : "TIMED OUT"),
                         secs);
            DestroyWindow(rw->GetHWND());   // WM_DESTROY -> not alive -> TickReplayWindows frees it
            return;
        }
        m_attrBatch.current = nullptr;
    }

    if (m_attrBatch.next >= m_attrBatch.folders.size())
    {
        RunLog::Line("attr-batch: all %zu match(es) done, exiting", m_attrBatch.folders.size());
        m_attrBatch.active = false;
        PostQuitMessage(0);
        return;
    }

    const std::string folder = m_attrBatch.folders[m_attrBatch.next++];
    const std::filesystem::path folderPath(folder);
    const std::string folderName = folderPath.filename().string();

    // Prefer the library's scanned entry (full metadata), as the browser does.
    MatchMeta match;
    bool found = false;
    for (const auto& scanned : m_replay_library.GetMatches())
        if (scanned.folder_name == folderName) { match = scanned; found = true; break; }
    if (!found)
    {
        if (!LocalReplayProvider::ParseInfosJson(folderPath / "infos.json", match))
        {
            RunLog::Line("attr-batch: SKIPPED '%s' - no readable infos.json", folder.c_str());
            return;
        }
        match.folder_name = folderName;
        match.folder_path = folder;
        match.is_cloud_only = false;
    }

    RunLog::Line("attr-batch: opening %zu/%zu '%s'", m_attrBatch.next, m_attrBatch.folders.size(),
                 folder.c_str());
    HINSTANCE hInst = reinterpret_cast<HINSTANCE>(GetWindowLongPtr(m_deviceResources->GetWindow(), GWLP_HINSTANCE));
    ReplayWindow* rw = ReplayWindow::Create(hInst, match, m_dat_managers[0].get(), m_hash_index);
    if (!rw)
    {
        RunLog::Line("attr-batch: FAILED to create a window for '%s'", folder.c_str());
        return;
    }
    m_replay_windows.emplace_back(rw);
    m_attrBatch.current = rw;
    m_attrBatch.openedAt = std::chrono::steady_clock::now();
}

void MapBrowser::TickReplayWindows()
{
    for (auto it = m_replay_windows.begin(); it != m_replay_windows.end(); )
    {
        auto& rw = *it;
        if (rw && rw->IsAlive())
        {
            rw->Tick();
            ++it;
        }
        else
        {
            it = m_replay_windows.erase(it);
        }
    }

}

// A LOST DEVICE ENDS THE RUN. Windows resets a graphics driver that stops responding, and every
// device on that chip is lost with it - the Library's as well as every replay's. The old in-place
// rebuild made a new device, but the map renderers, the mesh and texture managers and the interface
// kept raw pointers to objects of the old one, so the next frames handed dead objects to a live
// driver: one more freeze every few seconds, then a fault inside the driver (2026-12-08, the
// character panel); and a rebuild started while the driver was still resetting found no graphics
// chip at all (2026-12-09). DeviceResources no longer rebuilds: starting again is what makes one
// driver reset cost one restart instead of a crash.
bool MapBrowser::StopAfterDeviceLoss()
{
    if (!DX::AnyDeviceLost())
        return false;
    if (m_deviceLossHandled)
        return true;
    m_deviceLossHandled = true;

    // What was going on, before anything else happens: the memory, and what each replay showed.
    LogVideoMemory(true);
    for (const auto& rw : m_replay_windows)
        if (rw)
            rw->LogStateAtDeviceLoss();

    // A batch or hidden test run has nobody to tell and nothing to come back to: it just ends.
    const bool restart = !m_attrBatch.active && !UrlProtocol::QuietTestInstance();
    RunLog::Line("device: a graphics device was lost - drawing stops and the program %s",
                 restart ? "restarts (the replay that was open is not reopened)"
                         : "exits (batch or test instance)");

    if (restart)
    {
        MessageBoxW(nullptr,
                    L"Windows had to reset the graphics driver (the graphics card stopped responding), "
                    L"so GW Observer lost its graphics device.\n\n"
                    L"To avoid a crash, GW Observer will now restart. The match that was open will "
                    L"need to be opened again.\n\n"
                    L"If this keeps happening, please send the developers the file "
                    L"PlayerVisuals.prev.log from %AppData%\\GWObserver.",
                    L"GW Observer - graphics driver reset",
                    MB_OK | MB_ICONWARNING | MB_TOPMOST | MB_SETFOREGROUND);
    }
    g_restartAfterDeviceLoss = restart;

    // The Library window's WM_DESTROY saves the settings and posts the quit; the replay windows
    // are not destroyed - wWinMain ends the process without its usual teardown, because releasing
    // objects of a lost device is itself one of the places a driver faults.
    if (HWND main = m_deviceResources ? m_deviceResources->GetWindow() : nullptr; main && IsWindow(main))
        DestroyWindow(main);
    else
        PostQuitMessage(0);
    return true;
}

// A LEAK SHOWS AS A CLIMB. A device lost minutes after the character panel was opened, on a paused
// replay, is what a slow build-up of the chip's memory would look like - or not; this says which.
// Windows' budget is the process's share of the chip's own memory: past it, the driver starts
// moving things out, and far past it, allocations fail.
void MapBrowser::LogVideoMemory(bool atLoss)
{
    const auto now = std::chrono::steady_clock::now();
    if (!atLoss && now < m_vramNextSample)
        return;
    m_vramNextSample = now + std::chrono::seconds(10);

    UINT64 local = 0, budget = 0, shared = 0;
    if (!m_deviceResources || !m_deviceResources->QueryVideoMemory(local, budget, shared))
    {
        if (atLoss)
            RunLog::Line("gpu memory: could not be read at the loss");
        return;
    }
    m_vramPeak = std::max(m_vramPeak, local);

    const UINT64 moved = local > m_vramLastLogged ? local - m_vramLastLogged : m_vramLastLogged - local;
    if (!atLoss && moved < (32ull << 20) && now - m_vramLastLine < std::chrono::seconds(60))
        return;

    size_t windows = 0, portraits = 0;
    for (const auto& rw : m_replay_windows)
        if (rw)
        {
            ++windows;
            portraits += rw->OpenCharacterPortraits();
        }
    const long long delta = static_cast<long long>(local >> 20) - static_cast<long long>(m_vramLastLogged >> 20);
    RunLog::Line("gpu memory: %llu MB of the chip's own memory in use (%+lld MB since the last line, peak"
                 " %llu MB, budget %llu MB), %llu MB of shared memory; %zu replay window(s), %zu character"
                 " portrait(s)%s",
                 static_cast<unsigned long long>(local >> 20), m_vramLastLogged ? delta : 0LL,
                 static_cast<unsigned long long>(m_vramPeak >> 20),
                 static_cast<unsigned long long>(budget >> 20),
                 static_cast<unsigned long long>(shared >> 20), windows, portraits,
                 atLoss ? " - at the device loss" : "");
    m_vramLastLogged = local;
    m_vramLastLine = now;
}

void MapBrowser::NotifyReplayWindowsReplayCameraFovChanged()
{
    if (!s_activeInstance)
        return;
    for (auto& rw : s_activeInstance->m_replay_windows)
    {
        if (rw)
            rw->ApplyReplayCameraFovFromSettings();
    }
}

// ---------------------------------------------------------------------------
// Share links (SHARE_LINKS_PLAN.md section 4). The link stays in its slot until it can act: gw.dat
// indexed, the match index fetched, no other download running. Waits silently (a toast, or the
// splash of a link-only start) - never the MessageBoxes of ProcessPendingReplayRequest, which a
// link arriving on a cold start would hit.
// ---------------------------------------------------------------------------

void MapBrowser::FailPendingLink(const char* logReason, const char* toast)
{
    RunLog::Line("link: FAILED - %s", logReason);
    UrlProtocol::ClearPendingLink();
    m_linkAwaitingFolder.clear();
    m_linkWaiting = false;
    UrlProtocol::HideSplash();
    if (UrlProtocol::LibraryHidden())
        UrlProtocol::ShowLibrary("the link failed");
    else if (HWND main = m_deviceResources->GetWindow(); main && !UrlProtocol::QuietTestInstance())
    {
        if (IsIconic(main)) ShowWindow(main, SW_RESTORE);
        SetForegroundWindow(main);
    }
    UrlProtocol::Toast(toast, true, 8.0);
}

void MapBrowser::ProcessPendingLink()
{
    using clock = std::chrono::steady_clock;
    const auto now = clock::now();

    // A quiet test instance (GWO_INSTANCE_TAG) never takes the foreground from whoever uses the PC.
    auto bringUp = [](HWND h)
    {
        if (!UrlProtocol::QuietTestInstance()) SetForegroundWindow(h);
    };
    auto openReplay = [&](const std::string* folder) -> ReplayWindow*
    {
        for (auto& rw : m_replay_windows)
            if (rw && rw->IsAlive() && !rw->IsLive() && (!folder || rw->MatchFolder() == *folder))
                return rw.get();
        return nullptr;
    };

    // A link-only start shows the Library where only the Library can help.
    if (UrlProtocol::LibraryHidden())
    {
        if (SetupConfig::IsFirstLaunch())
            UrlProtocol::ShowLibrary("first launch - the setup wizard is in the Library");
        else if (!gw_dat_path_set)
        {
            UrlProtocol::ShowLibrary("gw.dat is not set or failed to load");
            UrlProtocol::Toast("Set the path to gw.dat - the shared match opens once it has loaded", true, 10.0);
        }
    }

    // 1. A link handed to the replay path: its window, or the download before it.
    if (!m_linkAwaitingFolder.empty())
    {
        if (ReplayWindow* rw = openReplay(&m_linkAwaitingFolder))
        {
            RunLog::Line("link: opened - the replay window of '%s' is up", m_linkAwaitingFolder.c_str());
            m_linkAwaitingFolder.clear();
            UrlProtocol::HideSplash();
            if (UrlProtocol::LibraryHidden())
                m_linkReplaySeen = true;
            bringUp(rw->GetHWND());
        }
        else if (m_playDl.state.load() == PlayDownloadState::Downloading)
        {
            if (UrlProtocol::LibraryHidden())
            {
                const uint64_t total = m_playDl.bytesTotal.load();
                const float f = total > 0 ? static_cast<float>(m_playDl.bytesReceived.load()) / total : -1.f;
                UrlProtocol::ShowSplash(m_linkAwaitingTitle, "Downloading the match...", f, m_linkAwaitingMapId);
            }
            m_linkAwaitingSince = now;
        }
        else if (!g_pendingReplay.requested && now - m_linkAwaitingSince > std::chrono::seconds(20))
            FailPendingLink("its replay window never opened", "The shared match could not be opened");
        else if (UrlProtocol::LibraryHidden())
            UrlProtocol::ShowSplash(m_linkAwaitingTitle, "Opening the replay...", -1.f, m_linkAwaitingMapId);
        return;
    }

    const MatchLink* link = UrlProtocol::PeekPendingLink();

    // 2. A link-only start: the shared replay WAS the app, so closing it closes the app.
    if (UrlProtocol::LibraryHidden() && m_linkReplaySeen && !link && !openReplay(nullptr) && !g_liveReplayOpen)
    {
        RunLog::Line("link: the shared replay was closed and the Library was never shown - exiting");
        m_linkReplaySeen = false;
        GuiGlobalConstants::SaveSettings();
        PostQuitMessage(0);
        return;
    }

    if (!link)
    {
        m_linkWaiting = false;
        return;
    }

    const std::string title = MatchLinks::DescribeFolder(link->folder) + " at " + MatchLinks::FormatClock(link->t);
    if (UrlProtocol::LibraryHidden())
        UrlProtocol::SetSplashLink(*link);
    if (!m_linkWaiting)
    {
        m_linkWaiting = true;
        m_linkWaitSince = now;
        RunLog::Line("link: waiting to open '%s'%s", link->folder.c_str(),
                     UrlProtocol::LibraryHidden() ? " (link-only start, the Library stays hidden)" : "");
    }
    auto waiting = [&](const char* status)
    {
        if (UrlProtocol::LibraryHidden())
            UrlProtocol::ShowSplash(title, status, -1.f, 0);
        else
            UrlProtocol::Toast("Opening shared match...", false, 0.5);
    };

    // gw.dat (the Library is showing when it has no path; the link waits for one).
    if (!gw_dat_path_set) return;
    if (m_dat_managers.count(0) == 0 || !m_dat_managers[0] ||
        m_dat_managers[0]->m_initialization_state < InitializationState::IndexReady || !m_hash_index_initialized)
    {
        waiting("Loading gw.dat...");
        return;
    }

    // The match index: a fresh one may know a match published minutes ago.
    const bool indexBusy = m_syncEngine && m_syncEngine->GetState() == SyncEngine::State::FetchingIndex;
    if (indexBusy && now - m_linkWaitSince < std::chrono::seconds(45))
    {
        waiting("Fetching the match list...");
        return;
    }

    // The replay path downloads one match at a time.
    if (m_playDl.state.load() == PlayDownloadState::Downloading || g_pendingReplay.requested)
    {
        waiting("Waiting for another download...");
        return;
    }

    // The library first (local, or cached from the cloud), then the cloud index.
    MatchMeta match;
    bool found = false;
    for (const auto& m : m_replay_library.GetMatches())
        if (m.folder_name == link->folder) { match = m; found = true; break; }
    if (!found && m_matchIndex && !indexBusy && m_cloudProvider)
    {
        if (const RemoteMatchEntry* e = m_matchIndex->FindEntry(link->folder))
        {
            // Enough for the download path, whose rescan replaces it with the full metadata.
            match = MatchMeta{};
            match.folder_name = e->folder;
            match.folder_path = (std::filesystem::path(GuiGlobalConstants::GetMatchCacheDir()) / e->folder).string();
            match.map_id = e->map_id;
            match.year = e->year;
            match.month = e->month;
            match.day = e->day;
            match.is_cloud_only = true;
            found = true;
        }
    }
    if (!found)
    {
        FailPendingLink("the match is neither in the library nor in the cloud index",
                        "This match isn't available yet");
        return;
    }

    // One replay window (owner's rule): the same match takes the view, another match asks first.
    if (ReplayWindow* cur = openReplay(nullptr))
    {
        if (cur->MatchFolder() == link->folder)
        {
            ReplaySync::RequestView(link->folder, *link);
            RunLog::Line("link: opened - the replay of '%s' is already open, the view is handed to it",
                         link->folder.c_str());
            UrlProtocol::ClearPendingLink();
            m_linkWaiting = false;
            UrlProtocol::HideSplash();
            if (IsIconic(cur->GetHWND()) && !UrlProtocol::QuietTestInstance()) ShowWindow(cur->GetHWND(), SW_RESTORE);
            bringUp(cur->GetHWND());
            return;
        }
        bringUp(cur->GetHWND());
        const int answer = UrlProtocol::QuietTestInstance()
            ? IDYES
            : MessageBoxW(cur->GetHWND(), L"Close the current replay and open the shared match?", L"GW Observer",
                          MB_YESNO | MB_ICONQUESTION);
        if (answer != IDYES)
        {
            RunLog::Line("link: dropped - the current replay was kept");
            UrlProtocol::ClearPendingLink();
            m_linkWaiting = false;
            return;
        }
        RunLog::Line("link: closing the current replay for the shared match");
        DestroyWindow(cur->GetHWND());   // gone by the next tick; the link waits in its slot
        return;
    }

    // Down the ordinary replay path: the cloud download with its progress, then the window. The
    // replay takes the view once it is loaded (ReplaySync::TakeView).
    ReplaySync::RequestView(link->folder, *link);
    g_pendingReplay.requested = true;
    g_pendingReplay.match = match;
    g_pendingReplay.openReplay = true;
    m_linkAwaitingFolder = link->folder;
    m_linkAwaitingTitle = title;
    m_linkAwaitingMapId = match.map_id;
    m_linkAwaitingSince = now;
    RunLog::Line("link: opening '%s' - %s", link->folder.c_str(),
                 match.is_cloud_only ? "from the cloud (downloaded unless cached)" : "local copy");
    UrlProtocol::ClearPendingLink();
    m_linkWaiting = false;
    if (UrlProtocol::LibraryHidden())
        UrlProtocol::ShowSplash(title, match.is_cloud_only ? "Downloading the match..." : "Opening the replay...",
                                -1.f, match.map_id);
}
