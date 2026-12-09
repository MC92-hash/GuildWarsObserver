#include "pch.h"
#include "ReplayWindow.h"
#include "EquipmentData.h"
#include "EquipmentIcons.h"
#include "ArmourNames.h"
#include "HealthModel.h"
#include "AttributeModel.h"
#include "SkillDatabase.h"
#include "TextureCache.h"
#include "ReplayWindow_Internal.h"
#include "CursorSystem.h"
#include "RunLog.h"

// The Character panel: one player's equipment laid out the way the in-game inventory lays it out.
//
// Several can be open at once, because the question this answers is almost always comparative --
// why is that Warrior 60 health tankier than mine, what shield is he holding, has he given up 75
// health to a superior rune. So each panel is an independent instance with its own player, and the
// toolbar button opens another one rather than toggling a single window.
//
// What the recording actually carries, and what it does not, matters here more than anywhere else
// in the app:
//
//   * weapons and offhands arrive complete -- name, skin, dyes and every mod word
//   * armour pieces arrive as a skin and a dye, and nothing else: no name, and an EMPTY mod list
//
// That second point is not a gap in our parsing. The server never sends another player's runes and
// insignias, so the panel cannot show them as fact. What it shows instead is every rune and
// insignia combination that reaches the armour health we measured, which is the honest answer and
// the one HealthModel::ArmourCandidates exists to give.
//
// The attribute block under the sheet is the other side of that same coin. A rank above 12 can only
// have come from a rune, so the ranks say which runes must be on the armour, while the health says
// what the armour paid for them - and the two are worth reading together, in one panel, because
// either one alone leaves the reader guessing.

// Lays out a sentence made of differently coloured spans, wrapping it by hand. ImGui wraps
// per item, so drawing each green number as an item of its own would restart the wrap
// wherever that item began - the same thing that turned the evidence conclusions into a
// two-character column against the right margin.
ImVec2 DrawSkillTextRuns(ImDrawList* dl, ImVec2 pos, float wrapW, const std::vector<SkillTextRun>& runs)
{
    const float lineH = ImGui::GetTextLineHeight();
    const float spaceW = ImGui::CalcTextSize(" ").x;
    float x = pos.x, y = pos.y, widest = 0.f;

    for (const SkillTextRun& run : runs)
    {
        size_t i = 0;
        while (i < run.text.size())
        {
            if (run.text[i] == '\n') { x = pos.x; y += lineH; ++i; continue; }
            if (run.text[i] == ' ')  { if (x > pos.x) x += spaceW; ++i; continue; }

            size_t j = run.text.find_first_of(" \n", i);
            if (j == std::string::npos) j = run.text.size();
            const std::string word = run.text.substr(i, j - i);
            const float w = ImGui::CalcTextSize(word.c_str()).x;
            if (x > pos.x && x + w > pos.x + wrapW) { x = pos.x; y += lineH; }
            dl->AddText(ImVec2(x, y), run.colour, word.c_str());
            x += w;
            widest = std::max(widest, x - pos.x);
            i = j;
        }
    }
    return ImVec2(widest, y + lineH - pos.y);
}

// The description, with every attribute range answered at the rank this player was read at.
std::vector<SkillTextRun> BuildSkillTextRuns(const SkillInfo& si,
                                   const AttributeModel::AttributeRange* rank,
                                   ImU32 plain, ImU32 answered)
{
    // The client's own markup means nothing outside the game's renderer.
    std::string text = si.description.empty() ? si.concise : si.description;
    for (size_t pos; (pos = text.find('<')) != std::string::npos; )
    {
        const size_t end = text.find('>', pos);
        if (end == std::string::npos) break;
        text.erase(pos, end - pos + 1);
    }

    std::vector<SkillTextRun> runs;
    if (!rank) { runs.push_back({ text, plain }); return runs; }

    size_t at = 0;
    while (at < text.size())
    {
        const size_t dots = text.find("...", at);
        if (dots == std::string::npos) break;

        // Back over the first number and forward over the second.
        size_t a = dots;
        while (a > 0 && std::isdigit((unsigned char)text[a - 1])) --a;
        size_t b = dots + 3;
        while (b < text.size() && std::isdigit((unsigned char)text[b])) ++b;
        if (a == dots || b == dots + 3) { at = dots + 3; continue; }

        const float v0  = (float)std::atoi(text.substr(a, dots - a).c_str());
        const float v15 = (float)std::atoi(text.substr(dots + 3, b - dots - 3).c_str());
        const int lo = AttributeModel::Breakpoint(v0, v15, std::clamp(rank->lo, 0, 16));
        const int hi = AttributeModel::Breakpoint(v0, v15, std::clamp(rank->hi, 0, 16));

        runs.push_back({ text.substr(at, a - at), plain });
        runs.push_back({ lo == hi ? std::to_string(lo)
                                  : std::format("{}-{}", std::min(lo, hi), std::max(lo, hi)),
                         answered });
        at = b;
    }
    runs.push_back({ text.substr(at), plain });
    return runs;
}

namespace
{
    // Equipment slot numbers as they appear in the recording's EQUIP_SET events. Confirmed by
    // grouping every event against its item type: slot 0 only ever holds weapons, slot 1 only
    // shields and foci, and slots 2..6 hold exactly one armour piece each per player.
    constexpr uint8_t kSlotMainHand = 0;
    constexpr uint8_t kSlotOffHand  = 1;
    constexpr uint8_t kSlotChest    = 2;
    constexpr uint8_t kSlotLegs     = 3;
    constexpr uint8_t kSlotHead     = 4;
    constexpr uint8_t kSlotFeet     = 5;
    constexpr uint8_t kSlotHands    = 6;

    // The gold the rest of the UI uses for section headings.
    constexpr ImU32 kHeadingGold = IM_COL32(225, 190, 80, 255);

    // Guild Wars dye identifiers, as they arrive in ItemDef::dyes. Ids run 2..13 with 0 meaning
    // undyed; the sampled matches use every one of them except Gray. Swatches are eyeballed from
    // the client's dye bottles and exist to make the tooltip readable at a glance, not to
    // reproduce the shader.
    struct Dye { const char* name; ImU32 swatch; };

    // Dye bottles are 52x64, same portrait shape as the rune scrolls.
    constexpr float kDyeIconH = 30.f;
    constexpr float kDyeIconW = kDyeIconH * 52.f / 64.f;

    const Dye* DyeInfo(uint8_t id)
    {
        static const Dye kDyes[] = {
            { "Blue",   IM_COL32(0x3A, 0x66, 0xC8, 0xFF) },
            { "Green",  IM_COL32(0x3E, 0x8E, 0x4A, 0xFF) },
            { "Purple", IM_COL32(0x7B, 0x4B, 0xA8, 0xFF) },
            { "Red",    IM_COL32(0xB8, 0x33, 0x33, 0xFF) },
            { "Yellow", IM_COL32(0xD8, 0xC0, 0x3A, 0xFF) },
            { "Brown",  IM_COL32(0x6B, 0x4A, 0x2E, 0xFF) },
            { "Orange", IM_COL32(0xD2, 0x76, 0x22, 0xFF) },
            { "Silver", IM_COL32(0xC0, 0xC6, 0xCC, 0xFF) },
            { "Black",  IM_COL32(0x2A, 0x2A, 0x2E, 0xFF) },
            { "Gray",   IM_COL32(0x80, 0x86, 0x8C, 0xFF) },
            { "White",  IM_COL32(0xEE, 0xF0, 0xF2, 0xFF) },
            { "Pink",   IM_COL32(0xD8, 0x74, 0xA8, 0xFF) },
        };
        if (id < 2 || id > 13) return nullptr;
        return &kDyes[id - 2];
    }

    // Art for this panel lives under Textures\Character pannel. FindTexturesDDSDir() is no use
    // here: it resolves Textures\DDS, which holds the ATEX conversions and nothing else.
    // Everything the panel draws lives under one Textures folder, found once by walking up from
    // the exe: the bag sheet and rune scrolls under "Character pannel", the skill art under
    // "skills", the energy and recharge glyphs under "Game_UI\Skill Description".
    std::filesystem::path TexturesDir()
    {
        static std::filesystem::path base;
        static bool searched = false;
        if (!searched)
        {
            searched = true;
            wchar_t exePath[MAX_PATH];
            if (GetModuleFileNameW(nullptr, exePath, MAX_PATH))
            {
                auto dir = std::filesystem::path(exePath).parent_path();
                for (int i = 0; i < 6; ++i)
                {
                    if (std::filesystem::is_directory(dir / "Textures")) { base = dir / "Textures"; break; }
                    if (!dir.has_parent_path() || dir == dir.parent_path()) break;
                    dir = dir.parent_path();
                }
            }
        }
        return base;
    }

    std::filesystem::path ArtDir()
    {
        const auto root = TexturesDir();
        return root.empty() ? root : root / "Character pannel";
    }

    // Loads this panel's art against the DEVICE THAT WILL DRAW IT.
    //
    // The shared TextureCache cannot be used here. It is initialised once with the MapBrowser's
    // device, while a ReplayWindow renders on its own -- so its textures load perfectly and then
    // draw as nothing, because a shader resource view belongs to the device that made it. That is
    // why the backdrop never appeared and the rune scrolls came out as noise, and it is why
    // LoadProfIconGeneric, whose icons do work in this very panel, takes a device and drops its
    // cache whenever that device changes. This does the same.
    ImTextureID ArtFromPath(ID3D11Device* device, const std::filesystem::path& path)
    {
        static ID3D11Device* cachedDevice = nullptr;
        static std::unordered_map<std::string, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> cache;
        if (!device) return nullptr;
        if (device != cachedDevice) { cache.clear(); cachedDevice = device; }

        const std::string key = path.string();
        auto it = cache.find(key);
        if (it != cache.end()) return (ImTextureID)it->second.Get();

        auto& slot = cache[key];   // remembers failures too, so a missing file is not retried
        std::error_code ec;
        if (path.empty() || !std::filesystem::exists(path, ec)) return nullptr;

        DirectX::ScratchImage image;
        const bool isDds = path.extension() == ".dds" || path.extension() == ".DDS";
        HRESULT hr = isDds
            ? DirectX::LoadFromDDSFile(path.c_str(), DirectX::DDS_FLAGS_NONE, nullptr, image)
            : DirectX::LoadFromWICFile(path.c_str(), DirectX::WIC_FLAGS_NONE, nullptr, image);
        if (FAILED(hr)) return nullptr;

        const auto& meta = image.GetMetadata();
        if (!meta.width || !meta.height) return nullptr;

        // Block-compressed sources have to be decompressed; Convert refuses them outright.
        DirectX::ScratchImage converted;
        if (DirectX::IsCompressed(meta.format))
            hr = DirectX::Decompress(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM, converted);
        else if (meta.format != DXGI_FORMAT_R8G8B8A8_UNORM)
            hr = DirectX::Convert(*image.GetImage(0, 0, 0), DXGI_FORMAT_R8G8B8A8_UNORM,
                                  DirectX::TEX_FILTER_DEFAULT, DirectX::TEX_THRESHOLD_DEFAULT, converted);
        if (FAILED(hr)) return nullptr;

        const DirectX::ScratchImage& src = converted.GetImageCount() ? converted : image;
        const auto* img = src.GetImage(0, 0, 0);

        D3D11_TEXTURE2D_DESC desc = {};
        desc.Width = (UINT)img->width;
        desc.Height = (UINT)img->height;
        desc.MipLevels = 1;
        desc.ArraySize = 1;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA init = {};
        init.pSysMem = img->pixels;
        init.SysMemPitch = (UINT)img->rowPitch;

        Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
        if (FAILED(device->CreateTexture2D(&desc, &init, tex.GetAddressOf()))) return nullptr;

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc = {};
        srvDesc.Format = desc.Format;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        if (FAILED(device->CreateShaderResourceView(tex.Get(), &srvDesc, slot.GetAddressOf())))
            return nullptr;

        return (ImTextureID)slot.Get();
    }

    // Every rune scroll in Textures\Character pannel is 51x62 and the Survivor insignia is
    // 64x64. Drawing either into a square squashed the scrolls into unreadable smudges, so
    // keep the two shapes apart rather than querying the texture at draw time.
    constexpr float kRuneIconH = 34.f;
    ImVec2 RuneIconSize(bool square)
    {
        return square ? ImVec2(kRuneIconH, kRuneIconH)
                      : ImVec2(kRuneIconH * 51.f / 62.f, kRuneIconH);
    }

    ImTextureID Art(ID3D11Device* device, const std::string& file)
    {
        const auto dir = ArtDir();
        return dir.empty() ? nullptr : ArtFromPath(device, dir / file);
    }

    struct SlotSpec { uint8_t slot; const char* label; };

    // Rune art, keyed the way the files are named: Rune_<who>_<tier>.png.
    //
    // Two families. The common runes -- Vigor and Vitae among them -- go on any profession's armour
    // and share one icon, "All". Attribute runes are tied to the wearer's PRIMARY profession, since
    // that is where the attributes live, so those take his own art. Which profession's rune it must
    // be is the only thing about it we can state as fact; the rest is inferred from health.
    ImTextureID RuneIcon(ID3D11Device* d, const char* who, const char* tier)
    {
        return Art(d, std::format("Rune_{}_{}.png", who, tier));
    }

    // Skill art, from Textures\skills\<id>.jpg. It goes through the panel's own loader for the
    // same reason the rune scrolls do: the shared TextureCache belongs to the MapBrowser's
    // device, and a view made there draws as nothing here.
    //
    // A PvP split has no file of its own because it wears the icon of the skill it was split
    // from, and only the PvE row carries the link. The way back is read from the database's
    // undated rows: a balance patch can merge a split back (the August 2026 update did so for
    // Dash, Shield Guardian and others), so a later match's dated view no longer links the two
    // halves while its recording still names the PvP id.
    ImTextureID SkillIcon(ID3D11Device* device, int skillId)
    {
        if (skillId <= 0) return nullptr;

        const auto root = TexturesDir();
        if (root.empty()) return nullptr;
        const auto folder = root / "skills";

        const int candidates[2] = { skillId, GetSkillDatabase().ResolveBaseSkillId(skillId) };
        for (int k = 0; k < 2; ++k)
        {
            if (k == 1 && candidates[1] == candidates[0]) break;
            if (ImTextureID tex = ArtFromPath(device,
                    folder / (std::to_string(candidates[k]) + ".jpg")))
                return tex;
        }
        return nullptr;
    }

    // The "(?)" that hangs off a heading, drawn as an ImGui item over the heading the draw list
    // already put down so that it can be hovered.
    ImVec4 RarityVec(Equipment::Rarity r);   // defined with the rune list, below

    // A tooltip's opening word. The bold face the browser uses has no atlas on this panel's
    // device and comes out as empty boxes, so the heading is the ordinary font in the panel's
    // gold instead.
    void TipHeading(const char* label)
    {
        ImGui::TextColored(ImVec4(0.88f, 0.75f, 0.31f, 1.f), "%s", label);
        ImGui::SameLine(0.f, 5.f);
    }

    void HelpMarker(ImVec2 headingPos, const char* heading, void (*body)())
    {
        ImGui::SetCursorScreenPos(ImVec2(headingPos.x + ImGui::CalcTextSize(heading).x + 6.f,
                                         headingPos.y));
        ImGui::TextDisabled("(?)");
        if (!ImGui::IsItemHovered()) return;

        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(470.f);
        body();
        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    void TipWeaponSets()
    {
        TipHeading("Weapon sets:");
        ImGui::TextUnformatted("Recorded directly from the game data: weapon skins, upgrades, "
                               "and which set was active.");
    }

    void TipArmour()
    {
        TipHeading("Armour:");
        ImGui::TextUnformatted("Armour pieces and dye colors as sent by the game. Runes are "
                               "shown in their own section since they aren't part of the armour "
                               "packet and are deducted by our tool.");
    }

    void TipRunes()
    {
        const ImVec4 minor = RarityVec(Equipment::Rarity::Blue);
        const ImVec4 major = RarityVec(Equipment::Rarity::Purple);
        const ImVec4 head  = ImVec4(0.69f, 0.58f, 0.29f, 1.f);   // the headgear's own gold

        TipHeading("Runes:");
        ImGui::TextUnformatted("The game doesn't send rune data, so we infer it from what's "
                               "visible in the recording.");
        ImGui::TextUnformatted("You'll see the likely rune setup based on the agent's health "
                               "(recorded value) and attributes (calculated).");
        ImGui::TextUnformatted("Some builds can look identical, so in rare cases the displayed "
                               "setup may be one of several possibilities.");
        ImGui::Spacing();
        ImGui::TextUnformatted("Example: a Monk showing Protection 14 and Divine Favor 14 could "
                               "be using either:");

        ImGui::Bullet();
        ImGui::TextUnformatted("Protection Prayers: 12");
        ImGui::SameLine(0.f, 0.f);
        ImGui::TextColored(major, "+2");
        ImGui::SameLine(0.f, 4.f);
        ImGui::TextUnformatted("or 12");
        ImGui::SameLine(0.f, 0.f);
        ImGui::TextColored(minor, "+1");
        ImGui::SameLine(0.f, 0.f);
        ImGui::TextColored(head, "+1");

        ImGui::Bullet();
        ImGui::TextUnformatted("Divine Favor: 12");
        ImGui::SameLine(0.f, 0.f);
        ImGui::TextColored(minor, "+1");
        ImGui::SameLine(0.f, 0.f);
        ImGui::TextColored(head, "+1");
        ImGui::SameLine(0.f, 4.f);
        ImGui::TextUnformatted("or 12");
        ImGui::SameLine(0.f, 0.f);
        ImGui::TextColored(major, "+2");

        ImGui::TextUnformatted("Both look the same in-game.");
    }

    void TipAttributes()
    {
        TipHeading("Attributes:");
        ImGui::TextUnformatted("The game doesn't send attribute values so we cannot record them. "
                               "These values are our best estimate of the player's attribute "
                               "ranks.");
        ImGui::Spacing();
        ImGui::TextUnformatted("We look at how each skill behaved in the recording - how much it "
                               "healed, how much damage it dealt, how long it lasted, how much "
                               "energy it returned - and from that we infer the most likely "
                               "attribute level.");
        ImGui::Spacing();
        ImGui::TextUnformatted("Every character has a fixed pool of attribute points. That budget "
                               "limits how high the unseen attributes can be, so when a skill "
                               "suggests \"this should be at least N\", we show it as <= N if the "
                               "remaining budget can't support anything higher.");
        ImGui::Spacing();
        ImGui::TextUnformatted("If different skills point to slightly different values, we show a "
                               "range instead of pretending it's exact.");
        ImGui::TextUnformatted("Missing data is shown as missing, never guessed.");
    }

    ImTextureID SurvivorIcon(ID3D11Device* d)  { return Art(d, "Survivor_Insignia.png"); }
    ImTextureID StonefistIcon(ID3D11Device* d) { return Art(d, "Stonefist_Insignia.png"); }

    const char* ProfessionName(int prof)
    {
        switch (prof)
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
        default: return "";
        }
    }

    const char* ProfessionArtName(int primaryProf)
    {
        switch (primaryProf)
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
        default: return nullptr;
        }
    }

    // One rune or insignia in a build: the art, what it is called, what it is worth, and the rarity
    // its name is written in -- superior gold, major purple, minor blue, as an item tooltip would.
    struct BuildEntry
    {
        ImTextureID icon = nullptr;
        std::string name;
        int health = 0;
        Equipment::Rarity rarity = Equipment::Rarity::Blue;
        bool square = false;   // the insignia art is square; the rune scrolls are not

        // What an attribute rune is FOR. A minor rune costs no health at all, so "+0 health" was
        // the whole of what the panel had to say about one - true, and useless. The rank it buys
        // is the reason it is on the armour.
        std::string gain;
    };

    ImVec4 RarityVec(Equipment::Rarity r)
    {
        const Equipment::Rgb c = Equipment::RarityColor(r);
        return ImVec4(c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f);
    }

    std::vector<BuildEntry> BuildEntries(ID3D11Device* dev, const HealthModel::ArmourBuild& b,
                                         int primaryProf)
    {
        const char* prof = ProfessionArtName(primaryProf);
        std::vector<BuildEntry> out;

        if (b.vigor)
        {
            const char* tier = b.vigor == 50 ? "Sup" : b.vigor == 41 ? "Major" : "Minor";
            const char* word = b.vigor == 50 ? "Superior" : b.vigor == 41 ? "Major" : "Minor";
            const auto rarity = b.vigor == 50 ? Equipment::Rarity::Gold
                              : b.vigor == 41 ? Equipment::Rarity::Purple
                                              : Equipment::Rarity::Blue;
            out.push_back({ RuneIcon(dev, "All", tier),
                            std::format("{} Rune of Vigor", word), b.vigor, rarity });
        }
        if (b.vitae)
        {
            // Vitae has no tiers; the common art stands in for all of them.
            out.push_back({ RuneIcon(dev, "All", "Minor"),
                            b.vitae == 1 ? std::string("Rune of Vitae")
                                         : std::format("{} Runes of Vitae", b.vitae),
                            b.vitae * 10, Equipment::Rarity::Blue });
        }
        // Runes the attribute solve could put a name to. The art was always per profession and
        // tier and still is; what the ranks add is which attribute the rune sits on -- and, for a
        // minor rune, that it is there at all, since it costs no health for the armour to reveal.
        int namedSuperiors = 0, namedMajors = 0;
        for (const auto& [attr, tier] : b.namedRunes)
        {
            const char* art  = tier >= 3 ? "Sup"      : tier == 2 ? "Major" : "Minor";
            const char* word = tier >= 3 ? "Superior" : tier == 2 ? "Major" : "Minor";
            const auto rarity = tier >= 3 ? Equipment::Rarity::Gold
                              : tier == 2 ? Equipment::Rarity::Purple
                                          : Equipment::Rarity::Blue;
            if (tier >= 3)      ++namedSuperiors;
            else if (tier == 2) ++namedMajors;

            out.push_back({ prof ? RuneIcon(dev, prof, art) : nullptr,
                            std::format("{} Rune of {}", word,
                                        SkillDatabase::GetAttributeName(attr)),
                            tier >= 3 ? -75 : tier == 2 ? -35 : 0, rarity, false,
                            std::format("+{} {}", tier,
                                        SkillDatabase::GetAttributeName(attr)) });
        }

        // Whatever the ranks could not account for stays anonymous: health alone cannot say which
        // attribute a rune belongs to.
        const int restSuperiors = std::max(0, b.superiorRunes - namedSuperiors);
        const int restMajors    = std::max(0, b.majorRunes - namedMajors);
        if (restSuperiors)
            out.push_back({ prof ? RuneIcon(dev, prof, "Sup") : nullptr,
                            restSuperiors == 1 ? std::string("A superior rune")
                                               : std::format("{} superior runes", restSuperiors),
                            -75 * restSuperiors, Equipment::Rarity::Gold });
        if (restMajors)
            out.push_back({ prof ? RuneIcon(dev, prof, "Major") : nullptr,
                            restMajors == 1 ? std::string("A major rune")
                                            : std::format("{} major runes", restMajors),
                            -35 * restMajors, Equipment::Rarity::Purple });
        if (b.survivor)
            out.push_back({ SurvivorIcon(dev), "Survivor insignias", b.survivor,
                            Equipment::Rarity::Blue, true });

        return out;
    }

    // Item tooltip. A weapon arrives with a name and every mod word, so it gets the full
    // rarity-coloured tooltip an item deserves. Armour arrives as a skin and a dye and nothing
    // else, so it gets the set name from the model id and says what it is honestly.
    void DrawItemTooltip(ID3D11Device* dev, const Equipment::ItemDef& item,
                         const char* slotLabel, ImVec4 muted, float backfilledFrom = -1.f)
    {
        const auto toVec = [](Equipment::Rgb c) {
            return ImVec4(c.r / 255.f, c.g / 255.f, c.b / 255.f, 1.f);
        };

        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(520.f);

        if (!item.name.empty())
        {
            const auto tip = Equipment::BuildTooltip(item);
            for (const auto& line : tip.lines)
            {
                using Kind = Equipment::TooltipLine::Kind;
                switch (line.kind)
                {
                case Kind::Name:
                    ImGui::TextColored(toVec(Equipment::RarityColor(tip.rarity)), "%s", line.text.c_str());
                    break;
                case Kind::Stat:
                    ImGui::TextColored(toVec(Equipment::kStatColor), "%s", line.text.c_str());
                    if (!line.condition.empty()) { ImGui::SameLine(0.f, 6.f); ImGui::TextColored(muted, "%s", line.condition.c_str()); }
                    break;
                case Kind::Mod:
                    ImGui::TextColored(toVec(Equipment::ModTextColor(tip.rarity)), "%s", line.text.c_str());
                    if (!line.condition.empty()) { ImGui::SameLine(0.f, 6.f); ImGui::TextColored(muted, "%s", line.condition.c_str()); }
                    break;
                default:
                    if (!line.text.empty()) ImGui::TextColored(muted, "%s", line.text.c_str());
                    break;
                }
            }
        }
        else if (const ArmourNames::Piece* piece = ArmourNames::Find(item.modelFileId))
        {
            ImGui::TextUnformatted(piece->name);
            ImGui::TextColored(muted, "%s  -  %s", slotLabel, piece->campaign);
        }
        else
        {
            ImGui::TextUnformatted(slotLabel);
            ImGui::TextColored(muted, "Unknown skin %u", item.modelFileId);
        }

        // Dyes last, as the bottles themselves. An item can carry up to four, applied in order,
        // so they read left to right the way the game lists them.
        bool anyDye = false;
        for (const uint8_t id : item.dyes)
        {
            const Dye* dye = DyeInfo(id);
            if (!dye) continue;
            if (!anyDye) { ImGui::Separator(); anyDye = true; }
            else           ImGui::SameLine(0.f, 4.f);

            if (ImTextureID tex = Art(dev, std::format("{}_Dye.png", dye->name)))
                ImGui::Image(tex, ImVec2(kDyeIconW, kDyeIconH));
            else
                ImGui::ColorButton("##dye", ImColor(dye->swatch),
                                   ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoPicker,
                                   ImVec2(kDyeIconW, kDyeIconH));
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", dye->name);
        }
        // WHERE THIS ANSWER CAME FROM, when it is not from this moment. The slot had not been
        // reported yet at the point the timeline is sitting on, so what is drawn is the first state
        // the match ever showed. Armour never changes, so for the five armour slots this is simply
        // the right answer and the line is a courtesy; for a slot first reported minutes in it is a
        // genuine assumption, and then the line is the whole point.
        if (backfilledFrom >= 0.f)
        {
            ImGui::Separator();
            const int whole = (int)backfilledFrom;
            ImGui::TextColored(muted, "As first reported at %d:%02d", whole / 60, whole % 60);
        }

        if (!anyDye)
        {
            ImGui::Separator();
            ImGui::TextColored(muted, "Undyed");
        }

        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    // The attribute block, under the sheet.
    //
    // What the solver can state, in the words it can state it in: an exact rank where the packets
    // pinned one, a range where they only narrowed it, and a ceiling where nothing was observed at
    // all and the 200-point rule is the whole answer. Never a bare number that hides which of the
    // three it is.

    // The colour says how much the number is worth: full white for a rank the evidence pinned, a
    // shade down for a range, muted for a bound the budget alone imposed.
    constexpr ImU32 kAttrExact  = IM_COL32(232, 236, 242, 255);
    constexpr ImU32 kAttrRanged = IM_COL32(196, 202, 210, 255);
    constexpr ImU32 kAttrMarker = IM_COL32(176, 148, 74, 255);   // dim gold, for the rune markers
    constexpr float kAttrHeadGap = 10.f;   // between the last bag row and the heading

    // Every bar is drawn against the same ceiling, or two players' columns cannot be compared.
    // Sixteen, not twelve: attribute points stop at twelve and runes carry the rest, and a bar
    // that ended at twelve would show a runed attribute as full whatever the rune was.
    constexpr int kBarCeiling = 16;

    // The attribute a character's FIRST profession grants him, which is also the one the game's own
    // attribute window puts at the top of his list.
    int PrimaryAttributeOf(int primaryProf)
    {
        switch (primaryProf)
        {
        case 1:  return 17;  // Warrior       Strength
        case 2:  return 23;  // Ranger        Expertise
        case 3:  return 16;  // Monk          Divine Favor
        case 4:  return 6;   // Necromancer   Soul Reaping
        case 5:  return 0;   // Mesmer        Fast Casting
        case 6:  return 12;  // Elementalist  Energy Storage
        case 7:  return 35;  // Assassin      Critical Strikes
        case 8:  return 36;  // Ritualist     Spawning Power
        case 9:  return 40;  // Paragon       Leadership
        case 10: return 44;  // Dervish       Mysticism
        default: return -1;
        }
    }

    // How a rank was reached, written the way the game writes it: the points, then what the
    // armour added. "12+1+1" is twelve points, a minor rune and the headgear - which is a rank 14
    // and reads as one, where "14 +min +head" made the reader do the arithmetic backwards. The
    // rune's own number carries the colour of its rarity, blue, purple or gold.
    struct RankMarks
    {
        std::string base;          // the rank the attribute points bought
        std::string rune;          // "+1" / "+2" / "+3", in the rune's colour
        std::string head;          // "+1" for the headgear
        ImU32       runeColour = 0;
    };

    RankMarks RuneMarks(const AttributeModel::PlayerBuild& build, int attrId,
                        const AttributeModel::AttributeRange& range)
    {
        RankMarks m;
        int base = range.best;

        auto tier = build.runeTier.find(attrId);
        if (tier != build.runeTier.end() && tier->second > 0)
        {
            base -= tier->second;
            m.rune = std::format("+{}", tier->second);
            const Equipment::Rgb c = Equipment::RarityColor(
                tier->second >= 3 ? Equipment::Rarity::Gold
                                  : tier->second == 2 ? Equipment::Rarity::Purple
                                                      : Equipment::Rarity::Blue);
            m.runeColour = IM_COL32(c.r, c.g, c.b, 255);
        }
        if (build.headgearAttribute == attrId) { base -= 1; m.head = "+1"; }

        // The points paid for what the armour did not, so the base carries the whole width of the
        // range: "12-14+1+1" is a rank the evidence pinned to 14-16, of which two came from the
        // armour. A bound the points alone imposed never has a rune to split off.
        const int lo = range.lo - (range.best - base);
        const int hi = range.hi - (range.best - base);
        if (!m.rune.empty() || !m.head.empty())
        {
            if (range.budgetOnly || lo < 0)
            {
                m.rune.clear();
                m.head.clear();
            }
            else
            {
                m.base = (lo == hi) ? std::to_string(lo) : std::format("{}-{}", lo, hi);
            }
        }
        return m;
    }

    // The quantity a reading turned on, in the green the panel uses for a measured number.
    const ImVec4 kReadingGreen = ImVec4(136 / 255.f, 255 / 255.f, 136 / 255.f, 1.f);

    // Which of a skill's scales the reading came off, so the table under it is the right table.
    bool ScaleForGenre(const SkillInfo& si, AttributeModel::Genre genre, float& v0, float& v15)
    {
        using G = AttributeModel::Genre;
        auto firstOfKind = [&](SkillScaleKind kind) {
            for (const SkillScale& sc : si.scales)
                if (sc.kind == kind && sc.v15 != sc.v0) { v0 = sc.v0; v15 = sc.v15; return true; }
            return false;
        };

        switch (genre)
        {
        case G::CombatDamage: case G::CombatHeal: case G::CombatLifeSteal:
            if (si.deductionUsable && si.dedV15 != si.dedV0)
            { v0 = si.dedV0; v15 = si.dedV15; return true; }
            return false;
        case G::EnergyGain: case G::EnergyLoss: case G::ChantRefund:
            if (si.energyUsable && si.enV15 != si.enV0)
            { v0 = si.enV0; v15 = si.enV15; return true; }
            return false;
        case G::SummonLevel:
            return firstOfKind(SkillScaleKind::Level);
        case G::AvatarForm: case G::ConditionDuration: case G::MovementWindow:
        case G::AttackSpeedWindow: case G::SnareWindow: case G::BlockWindow:
        case G::StanceWindow:
        case G::WeaponSpellEpisode: case G::HexEpisode: case G::EnchantmentEpisode:
        case G::EnchantmentUptime:
            return firstOfKind(SkillScaleKind::Duration);
        default:
            return false;
        }
    }

    // What the numbers in a skill's progression are, so the table can name its own second row.
    const char* QuantityName(AttributeModel::Genre genre)
    {
        using G = AttributeModel::Genre;
        switch (genre)
        {
        case G::CombatDamage:                        return "Damage";
        case G::CombatHeal:                          return "Healing";
        case G::CombatLifeSteal:                     return "Health stolen";
        case G::EnergyGain: case G::ChantRefund:     return "Energy gained";
        case G::EnergyLoss:                          return "Energy lost";
        case G::SummonLevel:                         return "Level";
        default:                                     return "Duration";
        }
    }

    // What a primary attribute does on its own, at each rank, as the wiki publishes it. Ten
    // attributes have an effect of their own; every other attribute does nothing but scale the
    // skills that name it, and so has no table of its own to show.
    const char* PrimaryEffectName(int attrId)
    {
        switch (attrId)
        {
        case 0:  return "Casting speed";        // Fast Casting
        case 6:  return "Energy per death";     // Soul Reaping
        case 12: return "Max Energy";           // Energy Storage
        case 16: return "Healing";              // Divine Favor
        case 17: return "Armour penetration";   // Strength
        case 23: return "Energy cost";          // Expertise
        case 35: return "Critical chance";      // Critical Strikes
        case 36: return "Health and duration";  // Spawning Power
        case 40: return "Energy per ally";      // Leadership
        case 44: return "Energy cost";          // Mysticism
        default: return nullptr;
        }
    }

    std::string PrimaryEffectAt(int attrId, int rank)
    {
        switch (attrId)
        {
        // Casting time is halved at 15, which is the same as saying the speed doubles.
        case 0:  return std::format("{}%", (int)std::lround(100.0 * std::pow(2.0, rank / 15.0)));
        case 6:  return std::to_string(rank);
        case 12: return std::format("+{}", rank * 3);
        case 16: return std::to_string((int)std::lround(3.2 * rank));
        case 17: return std::format("{}%", rank);
        case 23: return std::format("{}%", 100 - 4 * rank);
        case 35: return std::format("{}%", rank);
        case 36: return std::format("+{}%", rank * 4);
        case 40: return std::to_string(rank / 2);
        case 44: return std::format("{}%", 100 - 4 * rank);
        default: return std::string();
        }
    }

    // A progression table, drawn the way the wiki draws one: the ranks along the top, what they
    // buy underneath, and the ranks in question picked out. A reader can then see the arithmetic
    // instead of being asked to trust it.
    template <typename ValueFn>
    void DrawRankTable(const char* tableId, const char* rowLabel, const char* quantityLabel,
                       ValueFn valueAt, uint32_t marked, const ImVec4& muted)
    {
        int lo = 17, hi = -1;
        for (int r = 0; r <= 16; ++r)
            if (marked & (1u << r)) { lo = std::min(lo, r); hi = std::max(hi, r); }
        if (hi < lo) return;

        // A window around the reading, wide enough to show it is not alone on the table.
        lo = std::max(0, lo - 2);
        hi = std::min(16, hi + 2);
        if (hi - lo > 8) hi = lo + 8;

        // Every column is sized for the widest thing that goes in it, and said so up front. Left
        // to work it out, the table is squeezed by the tooltip around it and the last value ends
        // up half-drawn.
        const float pad = ImGui::GetStyle().CellPadding.x * 2.f + 4.f;
        const float labelW = std::max(ImGui::CalcTextSize(rowLabel).x,
                                      ImGui::CalcTextSize(quantityLabel).x) + pad;

        std::vector<std::string> values;
        values.reserve((size_t)(hi - lo + 1));
        float cellW = 0.f;
        for (int r = lo; r <= hi; ++r)
        {
            values.push_back(valueAt(r));
            cellW = std::max(cellW,
                             std::max(ImGui::CalcTextSize(std::to_string(r).c_str()).x,
                                      ImGui::CalcTextSize(values.back().c_str()).x));
        }
        cellW += pad;

        const ImU32 hit = ImGui::GetColorU32(ImVec4(0.20f, 0.42f, 0.24f, 0.55f));

        if (!ImGui::BeginTable(tableId, hi - lo + 2,
                               ImGuiTableFlags_Borders | ImGuiTableFlags_SizingFixedFit |
                               ImGuiTableFlags_NoHostExtendX))
            return;

        ImGui::TableSetupColumn("##label", ImGuiTableColumnFlags_WidthFixed, labelW);
        for (int r = lo; r <= hi; ++r)
            ImGui::TableSetupColumn("##r", ImGuiTableColumnFlags_WidthFixed, cellW);

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextColored(muted, "%s", rowLabel);
        for (int r = lo; r <= hi; ++r)
        {
            ImGui::TableNextColumn();
            const bool on = (marked & (1u << r)) != 0;
            if (on) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, hit);
            ImGui::TextColored(on ? kReadingGreen : muted, "%d", r);
        }

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::TextColored(muted, "%s", quantityLabel);
        for (int r = lo; r <= hi; ++r)
        {
            ImGui::TableNextColumn();
            const bool on = (marked & (1u << r)) != 0;
            if (on) ImGui::TableSetBgColor(ImGuiTableBgTarget_CellBg, hit);
            ImGui::TextColored(on ? kReadingGreen : muted, "%s", values[(size_t)(r - lo)].c_str());
        }

        ImGui::EndTable();
    }

    void DrawProgression(const SkillInfo& si, const AttributeModel::Evidence& ev,
                         float v0, float v15, const ImVec4& muted)
    {
        DrawRankTable("prog", SkillDatabase::GetAttributeName(si.attribute),
                      QuantityName(ev.genre),
                      [&](int r) { return std::to_string(AttributeModel::Breakpoint(v0, v15, r)); },
                      ev.ranks, muted);
    }

    // One reading: the skill's own icon, the sentence with the measured number picked out, and
    // the skill's progression underneath with the rank it points at lit up.
    void DrawEvidenceLine(ID3D11Device* dev, const AttributeModel::Evidence& ev,
                          const SkillDatabaseView& skills, const ImVec4& muted)
    {
        const SkillInfo* si = ev.skillId > 0 ? skills.Get(ev.skillId) : nullptr;

        const float iconH = ImGui::GetTextLineHeight() * 1.35f;
        if (ImTextureID icon = SkillIcon(dev, ev.skillId))
            ImGui::Image(icon, ImVec2(iconH, iconH));
        else
            ImGui::Dummy(ImVec2(iconH, iconH));
        if (si && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", si->name.c_str());
        ImGui::SameLine(0.f, 6.f);

        ImGui::BeginGroup();

        // Split at the arrow, so the observation reads apart from the conclusion drawn from it.
        const std::string line = AttributeModel::Describe(ev, skills);
        const size_t arrow = line.find(" -> ");
        std::string body = (arrow == std::string::npos) ? line : line.substr(0, arrow);
        const std::string tail = (arrow == std::string::npos) ? std::string()
                                                              : line.substr(arrow + 4);

        // The icon already says which skill it was, so the name is dropped from the sentence.
        if (si && body.rfind(si->name, 0) == 0)
        {
            body.erase(0, si->name.size());
            if (!body.empty() && body.front() == ' ') body.erase(0, 1);
            if (!body.empty()) body[0] = (char)std::toupper((unsigned char)body[0]);
        }

        // Green marks the number that was MEASURED, which is not always the first one in the
        // sentence: "block healed 4 allies for 25" measures the 25, and pointing at the 4 says
        // the reading came from counting allies. The measurement is on the evidence itself, so
        // the sentence is searched for the number that matches it rather than read left to right.
        size_t numStart = std::string::npos, numEnd = std::string::npos;
        {
            double closest = 0.51;   // half a unit: near enough to be the same number, printed
            for (size_t i = 0; i < body.size(); )
            {
                if (!std::isdigit((unsigned char)body[i])) { ++i; continue; }
                size_t j = i;
                while (j < body.size() &&
                       (std::isdigit((unsigned char)body[j]) || body[j] == '.'))
                    ++j;

                // "(x4)" is how many times the reading was taken, never the reading.
                const bool isCount = (i >= 2 && body[i - 1] == 'x' && body[i - 2] == '(');
                if (!isCount)
                {
                    const double gap = std::fabs(std::atof(body.substr(i, j - i).c_str()) -
                                                 (double)ev.value);
                    if (gap < closest) { closest = gap; numStart = i; numEnd = j; }
                }
                i = j;
            }

            // Nothing in the sentence is the measurement - a rule that states no number, or one
            // that rounded it away. Fall back to the first number, which is what it used to be.
            if (numStart == std::string::npos)
            {
                numStart = body.find_first_of("0123456789");
                numEnd = numStart;
                while (numEnd != std::string::npos && numEnd < body.size() &&
                       (std::isdigit((unsigned char)body[numEnd]) || body[numEnd] == '.'))
                    ++numEnd;
            }
        }

        if (numStart != std::string::npos)
        {
            ImGui::TextUnformatted(body.substr(0, numStart).c_str());
            ImGui::SameLine(0.f, 0.f);
            ImGui::TextColored(kReadingGreen, "%s",
                               body.substr(numStart, numEnd - numStart).c_str());
            ImGui::SameLine(0.f, 0.f);
            ImGui::TextUnformatted(body.substr(numEnd).c_str());
        }
        else
        {
            ImGui::TextUnformatted(body.c_str());
        }

        // The conclusion goes on a line of its own. Hung off the end of the sentence it starts
        // wherever the sentence happened to finish, and ImGui restarts every wrapped line at that
        // same x - which is how "at least Fire Magic 15-16" comes out as a six-line column two
        // characters wide against the right margin.
        if (!tail.empty())
            ImGui::TextColored(ImVec4(0.88f, 0.75f, 0.31f, 1.f), "-> %s", tail.c_str());

        float v0 = 0.f, v15 = 0.f;
        if (si && ScaleForGenre(*si, ev.genre, v0, v15))
        {
            ImGui::PopTextWrapPos();          // a table must not wrap mid-cell
            DrawProgression(*si, ev, v0, v15, muted);
            ImGui::PushTextWrapPos(470.f);
        }

        ImGui::EndGroup();
    }

    void DrawAttributeTooltip(ID3D11Device* dev, int attrId,
                              const AttributeModel::AttributeRange& range,
                              const SkillDatabaseView& skills, const ImVec4& muted)
    {
        ImGui::BeginTooltip();
        ImGui::PushTextWrapPos(470.f);

        ImGui::TextColored(ImVec4(0.88f, 0.75f, 0.31f, 1.f), "%s %s",
                           AttributeModel::FormatRange(range).c_str(),
                           SkillDatabase::GetAttributeName(attrId));

        if (range.budgetOnly || range.why.empty())
            ImGui::TextColored(muted, "Never seen in use. This is only what the 200 attribute "
                                      "points leave over once the others are paid for.");

        // What the attribute itself is worth, before any skill names it. Only the ten primaries
        // have such a thing, and for their owners it is the first question - a Monk's Divine
        // Favor is read as health on every spell he casts, not as a number.
        if (const char* effect = PrimaryEffectName(attrId))
        {
            uint32_t settled = 0;
            for (int r = std::max(0, range.lo); r <= std::min(16, range.hi); ++r)
                settled |= (1u << r);
            if (settled)
            {
                ImGui::Spacing();
                ImGui::PopTextWrapPos();          // a table must not wrap mid-cell
                DrawRankTable("primary", SkillDatabase::GetAttributeName(attrId), effect,
                              [&](int r) { return PrimaryEffectAt(attrId, r); }, settled, muted);
                ImGui::PushTextWrapPos(470.f);
            }
        }

        // Strongest reading first, so the one that settled the answer is not read last.
        //
        // Three tiers: a reading that agrees with the answer, then one taken under a condition
        // that excludes it from scoring, then one that contradicts it outright. Within a tier the
        // order is decisiveness - the model's own weight over how many ranks the reading still
        // leaves open - so an exact packet leads a floor that only says "15 or 16".
        const auto spreadOf = [](uint32_t ranks) {
            int n = 0;
            for (; ranks; ranks &= ranks - 1) ++n;
            return n > 0 ? n : 1;
        };
        const auto tierOf = [&](const AttributeModel::Evidence& ev) {
            if (ev.suspicious) return 1;
            return (ev.ranks & (1u << range.best)) ? 0 : 2;
        };

        std::vector<const AttributeModel::Evidence*> order;
        order.reserve(range.why.size());
        for (const AttributeModel::Evidence& ev : range.why) order.push_back(&ev);
        std::stable_sort(order.begin(), order.end(),
            [&](const AttributeModel::Evidence* a, const AttributeModel::Evidence* b) {
                const int ta = tierOf(*a), tb = tierOf(*b);
                if (ta != tb) return ta < tb;
                const float da = a->weight / (float)spreadOf(a->ranks);
                const float db = b->weight / (float)spreadOf(b->ranks);
                if (da != db) return da > db;
                return a->count > b->count;
            });

        for (const AttributeModel::Evidence* ev : order)
        {
            ImGui::Spacing();
            DrawEvidenceLine(dev, *ev, skills, muted);
        }

        ImGui::PopTextWrapPos();
        ImGui::EndTooltip();
    }

    // Primary profession first with its own attribute at the top, then the secondary, each group
    // strongest rank first - the order a player reads his own template window in.
    std::vector<int> AttributeOrder(const AttributeModel::PlayerBuild& build, int primaryProf)
    {
        const int primaryAttr = PrimaryAttributeOf(primaryProf);

        std::vector<int> ids;
        ids.reserve(build.attributes.size());
        for (const auto& [attrId, range] : build.attributes) ids.push_back(attrId);

        std::sort(ids.begin(), ids.end(), [&](int a, int b) {
            const auto key = [&](int attr) {
                const int group = SkillDatabase::GetProfessionForAttribute(attr) == primaryProf ? 0 : 1;
                const int first = (attr == primaryAttr) ? 0 : 1;
                return std::tuple{ group, first, -build.attributes.at(attr).best, attr };
            };
            return key(a) < key(b);
        });
        return ids;
    }

    // Draws the block and returns the y it finished at, so the panel can size its window to what
    // was drawn rather than to what it hoped would be.
    float DrawAttributeBlock(ID3D11Device* dev, ImDrawList* dl, ImVec2 topLeft, float width,
                             const AttributeModel::PlayerBuild* build, int primaryProf,
                             const SkillDatabaseView& skills, const ImVec4& muted, float maxBarW = 150.f)
    {
        const ImU32 mutedU32 = ImGui::GetColorU32(muted);
        const float lineH = ImGui::GetTextLineHeight() + 3.f;

        // The game puts the rank first, in a frame of its own, with the attribute beside it, and
        // the panel now reads the same way round: one column of numbers down the left, one column
        // of names beside it, and what the armour added spelled out between them with air around
        // it. The frame is sized for the widest thing that can go in it ("12-14"), so the names
        // line up whatever each rank costs in width.
        const float boxW    = ImGui::CalcTextSize("00-00").x + 12.f;
        const float markGap = 6.f;
        const float splitW  = ImGui::CalcTextSize("00-00+0+0").x;
        const float nameX   = topLeft.x + boxW + markGap + splitW + 12.f;
        const ImU32 frameU32 = IM_COL32(120, 128, 140, 190);

        // The rank a rune helped reach is not the rank his points bought, and the panel says so
        // in the colour of the total as well as in the sum beside it.
        const ImU32 kRunedTotal = IM_COL32(68, 170, 238, 255);

        float y = topLeft.y;
        dl->AddText(ImVec2(topLeft.x, y), kHeadingGold, "Attributes");
        HelpMarker(ImVec2(topLeft.x, y), "Attributes", TipAttributes);
        y += ImGui::GetTextLineHeightWithSpacing();

        if (!build || build->attributes.empty())
        {
            dl->AddText(ImVec2(topLeft.x, y), mutedU32, "Attributes: nothing observed yet.");
            return y + lineH;
        }

        for (int attrId : AttributeOrder(*build, primaryProf))
        {
            const AttributeModel::AttributeRange& range = build->attributes.at(attrId);
            const char* name = SkillDatabase::GetAttributeName(attrId);
            if (!name || !name[0]) name = "Unknown";

            const RankMarks marks = RuneMarks(*build, attrId, range);
            const std::string total = AttributeModel::FormatRange(range);
            const ImU32 colour = range.budgetOnly ? mutedU32
                               : (range.lo == range.hi) ? kAttrExact : kAttrRanged;

            // The box holds what he plays at; the sum beside it says where it came from - the
            // points he bought, then the rune in its own rarity's colour, then the headgear.
            const float totalW = ImGui::CalcTextSize(total.c_str()).x;
            const ImU32 totalColour = marks.rune.empty() ? colour : kRunedTotal;

            dl->AddRect(ImVec2(topLeft.x, y - 1.f),
                        ImVec2(topLeft.x + boxW, y + lineH - 2.f), frameU32, 2.f);
            dl->AddText(ImVec2(topLeft.x + (boxW - totalW) * 0.5f, y), totalColour, total.c_str());

            // Nothing to spell out when the points bought the whole rank: "12  12" reads as a
            // mistake, where "14  12+1+1" reads as an answer.
            if (!marks.base.empty())
            {
                float x = topLeft.x + boxW + markGap;
                dl->AddText(ImVec2(x, y), colour, marks.base.c_str());
                x += ImGui::CalcTextSize(marks.base.c_str()).x;
                if (!marks.rune.empty())
                {
                    dl->AddText(ImVec2(x, y), marks.runeColour, marks.rune.c_str());
                    x += ImGui::CalcTextSize(marks.rune.c_str()).x;
                }
                if (!marks.head.empty())
                    dl->AddText(ImVec2(x, y), kAttrMarker, marks.head.c_str());
            }

            dl->AddText(ImVec2(nameX, y), colour, name);

            // A bar the width of the rank, so a column of them reads at a glance. A range is
            // drawn twice - solid up to the lowest rank it can be, ghosted out to the highest -
            // so the eye takes in the floor and the room left above it at once. An attribute
            // never seen in use has no floor at all and is all ghost, which is the honest
            // picture of it.
            const float barW   = std::min(std::min(150.f, maxBarW), width * 0.36f);
            const float barX   = topLeft.x + width - barW;
            const float barTop = y + 2.f;
            const float barBot = y + lineH - 5.f;
            dl->AddRectFilled(ImVec2(barX, barTop), ImVec2(barX + barW, barBot),
                              IM_COL32(255, 255, 255, 16), 2.f);

            const float solidW = barW * std::clamp(range.lo / (float)kBarCeiling, 0.f, 1.f);
            const float ghostW = barW * std::clamp(range.hi / (float)kBarCeiling, 0.f, 1.f);
            if (ghostW > solidW)
                dl->AddRectFilled(ImVec2(barX + solidW, barTop), ImVec2(barX + ghostW, barBot),
                                  IM_COL32(126, 200, 130, 55), 2.f);
            if (solidW > 0.f)
                dl->AddRectFilled(ImVec2(barX, barTop), ImVec2(barX + solidW, barBot),
                                  IM_COL32(126, 200, 130, 190), 2.f);

            // Where attribute points stop paying: anything past twelve came out of a rune.
            const float runeTick = barX + barW * 12.f / (float)kBarCeiling;
            dl->AddLine(ImVec2(runeTick, barTop), ImVec2(runeTick, barBot),
                        IM_COL32(255, 255, 255, 45));

            // Hover for the observations behind the number, the same way the item cells do it: an
            // invisible button over what the draw list already put on screen.
            ImGui::PushID(attrId);
            ImGui::SetCursorScreenPos(ImVec2(topLeft.x, y - 1.f));
            ImGui::InvisibleButton("##attr", ImVec2(width, lineH));
            if (ImGui::IsItemHovered()) DrawAttributeTooltip(dev, attrId, range, skills, muted);
            ImGui::PopID();

            y += lineH;
        }

        // What is LEFT of the 200, which is the half of it worth reading and the half the game's
        // own attribute window shows in its title. A build with points to spare is not a fact
        // about the character - every GvG player spends all of them - it is a statement that one
        // of the ranks above is read too low, and the number says how much room there is for it
        // to be wrong. Nothing to spare, nothing to say.
        const int unusedLo = 200 - build->pointsSpentHi;
        const int unusedHi = 200 - build->pointsSpentLo;
        const std::string points =
            (unusedHi <= 0)      ? std::string("all 200 attribute points spent")
          : (unusedLo == unusedHi) ? std::format("{} unused attribute points", unusedLo)
                                   : std::format("{}-{} unused attribute points", unusedLo,
                                                 unusedHi);
        dl->AddText(ImVec2(topLeft.x, y + 2.f), mutedU32, points.c_str());
        y += lineH + 2.f;

        // Contradictions are output, not noise: they say the observations and the rules disagree,
        // and which of the two a reader should distrust.
        for (const std::string& line : build->contradictions)
        {
            ImGui::SetCursorScreenPos(ImVec2(topLeft.x, y));
            ImGui::PushTextWrapPos(topLeft.x + width - ImGui::GetWindowPos().x);
            ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "%s", line.c_str());
            ImGui::PopTextWrapPos();
            y += ImGui::GetItemRectSize().y + 2.f;
        }

        return y;
    }
}

// The panel's look is the Library's (draw_library_page.inl, col::v41): its palette, copied here by
// value. Nothing of the Library itself is called - its fonts, textures and helpers live on the
// Library's own ImGui context and D3D device, and drawn from a replay window they come out as empty
// boxes or worse (character-panel GPU hang, 2026-12). Everything below draws with this window's
// fonts and textures made on this window's device.
namespace
{
    namespace look
    {
        constexpr ImU32 Hex(unsigned rgb, unsigned a = 255)
        {
            return ((ImU32)a << IM_COL32_A_SHIFT) | ((ImU32)((rgb >> 16) & 0xFF) << IM_COL32_R_SHIFT) |
                   ((ImU32)((rgb >> 8) & 0xFF) << IM_COL32_G_SHIFT) | ((ImU32)(rgb & 0xFF) << IM_COL32_B_SHIFT);
        }

        constexpr ImU32 WindowBg   = IM_COL32(14, 16, 20, 240);
        constexpr ImU32 HeaderBg   = IM_COL32(18, 20, 26, 255);
        constexpr ImU32 PanelLine  = Hex(0xffffff, 28);
        constexpr ImU32 RowRule    = Hex(0xffffff, 14);
        constexpr ImU32 RowHover   = Hex(0x333129, 0x88);
        constexpr ImU32 SelA       = Hex(0x49402c, 0xe8);
        constexpr ImU32 SelB       = Hex(0x363125, 0xdb);
        constexpr ImU32 SelAccent  = Hex(0xc5aa70);
        constexpr ImU32 Title      = Hex(0xe8e1d1);
        constexpr ImU32 Meta       = Hex(0xafa38d);
        constexpr ImU32 Labels     = Hex(0xa49b89);
        constexpr ImU32 Player     = Hex(0xc6beae);
        constexpr ImU32 PlayerOn   = Hex(0xfff3da);
        constexpr ImU32 Slot       = Hex(0x968b76);
        constexpr ImU32 BlueStripe = Hex(0x79b4e6);
        constexpr ImU32 BlueName   = Hex(0xc3e1fa);
        constexpr ImU32 BlueWash   = Hex(0x669bd5, 0x15);
        constexpr ImU32 RedStripe  = Hex(0xde8178);
        constexpr ImU32 RedName    = Hex(0xf3c4bd);
        constexpr ImU32 RedWash    = Hex(0xd36e66, 0x15);
        constexpr ImU32 RosterTag  = Hex(0xbfb5a5);
        constexpr ImU32 CellBg     = Hex(0x15140f, 0xe0);
        constexpr ImU32 CellLine   = Hex(0x6f6553, 0xc8);
        constexpr ImU32 CellHover  = Hex(0xd5bc80, 0xe0);
        constexpr ImU32 BoxBg      = Hex(0xffffff, 0x0b);
        constexpr ImU32 Track      = Hex(0xffffff, 0x12);
        constexpr ImU32 Fill       = Hex(0xcdbb8e);
        constexpr ImU32 FillActive = Hex(0xe2cf9f);
        constexpr ImU32 BtnOn      = Hex(0x5a4b2f);
        constexpr ImU32 BtnOnLine  = Hex(0xc5aa70, 0xa0);
        constexpr ImU32 BtnOnText  = Hex(0xf2e8d0);
        constexpr ImU32 BtnOff     = Hex(0xffffff, 0x06);
        constexpr ImU32 BtnOffLine = Hex(0xffffff, 0x1e);
        constexpr ImU32 BtnOffText = Hex(0xbfb8a9);
    }

    // The Lato faces carry Latin-1 and no more, so a name with anything past it (a Korean guild
    // name, say) is drawn in the interface font, which has the CJK ranges merged in. A UTF-8 lead
    // byte of 0xC4 or above is a code point past U+00FF.
    bool Latin1Only(const std::string& s)
    {
        for (const unsigned char c : s)
            if (c >= 0xC4) return false;
        return true;
    }

    // The text, cut back a whole character at a time with "..." until it fits.
    // The recording names a player "Shac Oo (1)": his place in his own party, which the list
    // shows as the party number in a column of its own. Guild Wars names hold letters and spaces
    // only, so a trailing " (digits)" is always that suffix and never part of the name.
    std::string NameWithoutSlot(const std::string& name)
    {
        if (name.size() < 4 || name.back() != ')') return name;
        size_t i = name.size() - 1;
        while (i > 0 && name[i - 1] >= '0' && name[i - 1] <= '9') --i;
        if (i == name.size() - 1 || i < 3 || name[i - 1] != '(' || name[i - 2] != ' ') return name;
        return name.substr(0, i - 2);
    }

    std::string Ellipsize(ImFont* font, float size, const std::string& s, float maxW)
    {
        if (maxW <= 0.f) return std::string();
        if (font->CalcTextSizeA(size, FLT_MAX, 0.f, s.c_str()).x <= maxW) return s;
        std::string out = s;
        while (!out.empty())
        {
            while (!out.empty())
            {
                const unsigned char c = (unsigned char)out.back();
                out.pop_back();
                if ((c & 0xC0) != 0x80) break;   // the lead byte: one whole character is gone
            }
            const std::string cut = out + "...";
            if (font->CalcTextSizeA(size, FLT_MAX, 0.f, cut.c_str()).x <= maxW) return cut;
        }
        return std::string();
    }

    // "1:24" for a duration, "03:20" for a point on the match clock.
    std::string ShortClock(float seconds)
    {
        const int s = std::max(0, (int)std::floor(seconds));
        return std::format("{}:{:02}", s / 60, s % 60);
    }
    std::string MatchClock(float seconds)
    {
        const int s = std::max(0, (int)std::floor(seconds));
        return std::format("{:02}:{:02}", s / 60, s % 60);
    }

    std::string GroupThousands(long long v)
    {
        std::string digits = std::to_string(v < 0 ? -v : v);
        for (int i = (int)digits.size() - 3; i > 0; i -= 3) digits.insert((size_t)i, ",");
        return v < 0 ? "-" + digits : digits;
    }

    std::string Percent(double share)
    {
        if (share <= 0.0) return "0%";
        if (share < 0.005) return "<1%";
        return std::format("{}%", (int)std::lround(share * 100.0));
    }

    // ── Weapon set names ──────────────────────────────────────────────────────────────────────
    //
    // Read off the item records (ItemDef::itemType, the equipment stream's own type numbers), with
    // the snapshot's weapon category as the fallback for an item whose record never arrived.

    const char* ItemTypeWord(uint32_t type)
    {
        switch (type)
        {
        case 2:  return "Axe";
        case 5:  return "Bow";
        case 12: return "Focus";
        case 15: return "Hammer";
        case 22: return "Wand";
        case 24: return "Shield";
        case 26: return "Staff";
        case 27: return "Sword";
        case 32: return "Daggers";
        case 35: return "Scythe";
        case 36: return "Spear";
        default: return nullptr;
        }
    }

    // The snapshot's weapon_type. 8..14 are the caster weapons; 46 in the item-type field is what a
    // two-handed one (a staff) carries in place of an offhand, which is how BuildWeaponSets tells the
    // staff sets from the wand ones too.
    const char* WeaponCategoryWord(uint16_t category, uint8_t mainType)
    {
        switch (category)
        {
        case 1: return "Bow";
        case 2: return "Axe";
        case 3: return "Hammer";
        case 4: return "Daggers";
        case 5: return "Scythe";
        case 6: return "Spear";
        case 7: return "Sword";
        default: break;
        }
        if (category >= 8 && category <= 14) return mainType == 46 ? "Staff" : "Wand";
        return "Weapon";
    }

    // The attribute an item asks for, from its requirement word.
    int ItemAttribute(const Equipment::ItemDef* item)
    {
        if (!item) return -1;
        int fallback = -1;
        for (const Equipment::Mod& m : item->mods)
        {
            if (m.id == Equipment::ModId::Requirement) return m.arg1;
            if (m.id == Equipment::ModId::Condition_requires_attribute && fallback < 0) fallback = m.arg1;
        }
        return fallback;
    }

    // "Restoration Magic" -> "Restoration", "Healing Prayers" -> "Healing": what a caster calls the
    // weapon ("a Restoration staff").
    std::string ShortAttributeName(int attr)
    {
        const char* name = attr >= 0 ? Equipment::AttributeName((uint32_t)attr) : nullptr;
        if (!name) return std::string();
        std::string s = name;
        for (const std::string tail : { " Magic", " Prayers" })
            if (s.size() > tail.size() && s.ends_with(tail)) { s.resize(s.size() - tail.size()); break; }
        return s;
    }

    std::string BowWord(const Equipment::ItemDef* item)
    {
        if (item)
            for (const char* kind : { "Longbow", "Flatbow", "Hornbow", "Recurve Bow", "Shortbow" })
                if (item->name.find(kind) != std::string::npos) return kind;
        return "Bow";
    }

    std::string WeaponSetName(BundleType bundle, uint16_t category, uint8_t mainType, bool hasOffhand,
                              const Equipment::ItemDef* main, const Equipment::ItemDef* off)
    {
        if (const char* b = BundleTypeName(bundle)) return b;

        std::string mainWord;
        const char* type = main ? ItemTypeWord(main->itemType) : nullptr;
        if (type && main->itemType == 5)
            mainWord = BowWord(main);
        else if (type && (main->itemType == 26 || (main->itemType == 22 && !hasOffhand)))
        {
            const std::string attr = ShortAttributeName(ItemAttribute(main));
            mainWord = attr.empty() ? std::string(type) : attr + " " + type;
        }
        else
            mainWord = type ? type : WeaponCategoryWord(category, mainType);

        if (!hasOffhand) return mainWord;
        const char* offWord = off ? ItemTypeWord(off->itemType) : nullptr;
        return mainWord + " + " + (offWord ? offWord : "Offhand");
    }

    // A recording's silence on a living player is a stretch with nothing new to say, not a gap: the
    // recorder writes a line when something changes and ten a second while he moves. Measured over
    // the recordings of 2026-12-08/09 (players, after the match start, alive): 99.8% of the time
    // falls in intervals under 5 s, 0.02% in intervals of 10 s or more. Anything longer than this is
    // not counted for any set. A dead player is not counted at all: his snapshots stop for half a
    // minute at a time, and nothing is "in his hands" while he lies there.
    constexpr float kHeldGapCap = 10.f;
}

void ReplayWindow::OpenCharacterPanel(int agentId)
{
    // Default to whoever the camera is on, which is nearly always the player being asked about.
    if (agentId < 0) agentId = m_followedAgentId;
    if (agentId < 0 && !m_team1PlayerIds.empty()) agentId = m_team1PlayerIds.front();

    m_characterPanels.push_back({ m_nextCharacterPanelUid++, agentId, true });
}

// ── Weapon combinations: how long each set was in his hands ───────────────────────────────────

int ReplayWindow::WeaponSetTimeline::BucketAt(float t) const
{
    auto it = std::upper_bound(held.begin(), held.end(), t,
                               [](float x, const std::pair<float, int>& h) { return x < h.first; });
    return it == held.begin() ? -1 : std::prev(it)->second;
}

float ReplayWindow::WeaponSetTimeline::TimeUpTo(int bucket, float t) const
{
    if (bucket < 0 || bucket >= (int)buckets.size()) return 0.f;
    const Bucket& b = buckets[(size_t)bucket];
    const size_t n = (size_t)(std::upper_bound(b.t0.begin(), b.t0.end(), t) - b.t0.begin());
    if (n == 0) return 0.f;
    return b.timeBefore[n - 1] + std::max(0.f, std::min(t, b.t1[n - 1]) - b.t0[n - 1]);
}

long long ReplayWindow::WeaponSetTimeline::DamageUpTo(int bucket, float t) const
{
    if (bucket < 0 || bucket >= (int)buckets.size()) return 0;
    const Bucket& b = buckets[(size_t)bucket];
    const size_t n = (size_t)(std::upper_bound(b.hitT.begin(), b.hitT.end(), t) - b.hitT.begin());
    return n ? b.damageThrough[n - 1] : 0;
}

// BuildWeaponSets' list, untouched and in its order, with every snapshot put in the hands of one of
// its sets - keyed the way BuildWeaponSets keys them: main + offhand + bundle kind, every flag one
// set and every gift one set - or of "unknown equipment" (empty hands, or a pair the list leaves
// out because it was held for less than three snapshots).
//
// Damage taken is the Battle Ledger's: its Damage lines on this player, which are what the
// Statistics page's "Damage taken" column sums (his own sacrifices are apart there, and here too).
// Each hit goes to the set he held at that moment.
const ReplayWindow::WeaponSetTimeline& ReplayWindow::WeaponSetTimelineFor(int agentId)
{
    if (m_agentsClassified && (!m_ledgerBuilt || (!m_ledgerUsedAttributes && m_attributesDeduced)))
        BuildBattleLedger();

    auto ait = m_replayCtx.agents.find(agentId);
    const AgentReplayData* ard = ait != m_replayCtx.agents.end() ? &ait->second : nullptr;
    const size_t snapCount = ard ? ard->snapshots.size() : 0;
    const int ledgerState = (m_ledgerBuilt ? 1 : 0) | (m_ledgerUsedAttributes ? 2 : 0);

    WeaponSetTimeline& wt = m_weaponSetTimelines[agentId];
    if (wt.agentId == agentId && wt.snapshotCount == snapCount && wt.ledgerState == ledgerState &&
        wt.ledgerLines == m_ledger.size() && wt.bundleCarriers == m_bundleCarry.size())
        return wt;

    wt = WeaponSetTimeline();
    wt.agentId = agentId;
    wt.snapshotCount = snapCount;
    wt.ledgerState = ledgerState;
    wt.ledgerLines = m_ledger.size();
    wt.bundleCarriers = m_bundleCarry.size();
    BuildWeaponSets(agentId, wt.sets);
    wt.buckets.resize(wt.sets.sets.size() + 1);
    if (!ard) return wt;

    // The same reading of a bundle as BuildWeaponSets': the carry timeline first, then the item
    // record's model file.
    const Equipment::Data& equipment = m_replayCtx.stocData.equipment;
    auto bundleFromItem = [&](uint16_t itemId, float time) -> BundleType {
        const Equipment::ItemDef* item = equipment.loaded ? equipment.FindByAgentItemId(itemId, time) : nullptr;
        if (!item) return BundleType::Unknown;
        switch (item->modelFileId)
        {
        case 94192:                    return BundleType::Flag;
        case 31976:                    return BundleType::RepairKit;
        case kGiftOfBattleModelFileId: return BundleType::GiftOfBattle;
        default:                       return BundleType::Unknown;
        }
    };

    const auto& sets = wt.sets.sets;
    const auto& snaps = ard->snapshots;
    std::vector<int> bucketOf(snaps.size(), 0);
    for (size_t i = 0; i < snaps.size(); ++i)
    {
        const AgentSnapshot& s = snaps[i];
        int bucket = 0;
        if (s.weapon_item_id != 0 || s.offhand_item_id != 0)
        {
            BundleType bt = BundleType::Unknown;
            if (s.weapon_type == 0 && s.weapon_item_type == 46)
            {
                bt = GetPlayerBundleType(agentId, s.time);
                if (bt == BundleType::Unknown) bt = bundleFromItem(s.weapon_item_id, s.time);
            }
            const bool anyOfKind = bt == BundleType::Flag || bt == BundleType::GiftOfBattle;
            for (size_t k = 0; k < sets.size(); ++k)
            {
                const WeaponSetEntry& e = sets[k];
                const bool same = anyOfKind ? e.bundleType == bt
                                            : e.mainId == s.weapon_item_id && e.offId == s.offhand_item_id &&
                                                  e.bundleType == bt;
                if (same) { bucket = (int)k + 1; break; }
            }
        }
        bucketOf[i] = bucket;
        if (wt.held.empty() || wt.held.back().second != bucket) wt.held.emplace_back(s.time, bucket);
    }

    // Time: from the match start (the clock the timeline shows), alive, each interval capped.
    const float start = m_displayTimeOffset;
    const float end = m_replayCtx.maxReplayTime;
    for (size_t i = 0; i < snaps.size(); ++i)
    {
        const AgentSnapshot& s = snaps[i];
        if (s.is_dead) continue;
        const float next = i + 1 < snaps.size() ? snaps[i + 1].time : std::max(end, s.time);
        const float a = std::max(s.time, start);
        const float b = std::min(next, s.time + kHeldGapCap);
        if (b <= a) continue;
        WeaponSetTimeline::Bucket& bk = wt.buckets[(size_t)bucketOf[i]];
        if (!bk.t1.empty() && bk.t1.back() == a) bk.t1.back() = b;   // the same run goes on
        else { bk.t0.push_back(a); bk.t1.push_back(b); }
    }
    for (WeaponSetTimeline::Bucket& bk : wt.buckets)
    {
        bk.timeBefore.resize(bk.t0.size());
        float sum = 0.f;
        for (size_t i = 0; i < bk.t0.size(); ++i) { bk.timeBefore[i] = sum; sum += bk.t1[i] - bk.t0[i]; }
    }

    // Damage: the ledger is in time order, so each bucket's hits are too.
    for (const LedgerLine& ln : m_ledger)
    {
        if (ln.kind != BattleLedger::Kind::Damage || ln.dst != agentId || ln.t < start) continue;
        const int bucket = std::max(0, wt.BucketAt(ln.t));
        WeaponSetTimeline::Bucket& bk = wt.buckets[(size_t)bucket];
        bk.hitT.push_back(ln.t);
        bk.damageThrough.push_back((bk.damageThrough.empty() ? 0 : bk.damageThrough.back()) + ln.amount);
    }
    return wt;
}

void ReplayWindow::DrawCharacterPanels()
{
    if (m_characterPanels.empty()) return;

    const float t = m_debugTimeline;
    const Equipment::Data& equipment = m_replayCtx.stocData.equipment;
    ID3D11Device* dev = m_deviceResources ? m_deviceResources->GetD3DDevice() : nullptr;

    const ImVec4 muted(0.48f, 0.50f, 0.53f, 1.f);

    // The teams' capes, made on this window's device. The loading screen resolves them; a panel can
    // get here first (a share link that opens straight onto a player).
    if (dev && !m_capeCacheInitialized) InitCapeCache();
    if (!m_capeTexturesResolved) ResolveCapeTextures();

    // This window's fonts: the interface font (the face the Library uses too, at this window's
    // size) for the text, Lato for the headings. Each drawn at its own size.
    ImFont* bodyFont = ImGui::GetFont();
    const float bodySize = ImGui::GetFontSize();
    ImFont* boldFont = m_latoBold ? m_latoBold : bodyFont;
    // The player's name: the bold face at its own size, the one step up the panel allows itself.
    ImFont* bigFont  = boldFont;
    const float bigSize = boldFont->FontSize;

    static const SlotSpec kArmourSlots[] = {
        { kSlotHead,  "Head"  },
        { kSlotChest, "Chest" },
        { kSlotHands, "Hands" },
        { kSlotLegs,  "Legs"  },
        { kSlotFeet,  "Feet"  },
    };

    // A single item cell: the slot's square, the item's icon, its tooltip on hover.
    auto drawCell = [&](ImDrawList* dl, ImVec2 tl, float size, const Equipment::ItemDef* item,
                        const char* emptyLabel, const char* slotLabel,
                        float backfilledFrom = -1.f, ImTextureID iconOverride = nullptr) {
        const ImVec2 br(tl.x + size, tl.y + size);
        dl->AddRectFilled(tl, br, look::CellBg, 3.f);

        if (iconOverride)
        {
            dl->AddImage(iconOverride, ImVec2(tl.x + 2.f, tl.y + 2.f), ImVec2(br.x - 2.f, br.y - 2.f));
        }
        else if (item)
        {
            if (ImTextureID skin = EquipmentIcons::Get(m_datManager, dev, item->iconFileId))
                dl->AddImage(skin, ImVec2(tl.x + 2.f, tl.y + 2.f), ImVec2(br.x - 2.f, br.y - 2.f));
        }
        dl->AddRect(tl, br, look::CellLine, 3.f);

        ImGui::SetCursorScreenPos(tl);
        ImGui::InvisibleButton(slotLabel, ImVec2(size, size));
        if (ImGui::IsItemHovered())
        {
            dl->AddRect(tl, br, look::CellHover, 3.f, 0, 1.6f);
            if (item) DrawItemTooltip(dev, *item, slotLabel, muted, backfilledFrom);
            else      ImGui::SetTooltip("%s\n%s", slotLabel, emptyLabel);
        }
    };

    // Text in a font at that font's own size, or the interface font where Lato has no glyphs.
    auto pickFont = [&](ImFont* wanted, const std::string& text) -> ImFont* {
        return Latin1Only(text) ? wanted : bodyFont;
    };
    auto sizeOf = [&](ImFont* f) { return f == bodyFont ? bodySize : (f == bigFont ? bigSize : f->FontSize); };

    // The teams as the Library's Builds tab heads them: guild name and tag from the match's own
    // header ("Name [TAG]", the guild the folder name points at), else the folder's tag.
    struct TeamHead { std::string name, tag; ImTextureID cape = nullptr; };
    auto teamHead = [&](bool red) {
        const std::string& header = red ? m_team2GuildHeader : m_team1GuildHeader;
        const std::string& folder = red ? m_folderTag2 : m_folderTag1;
        TeamHead h;
        h.cape = red ? m_capeTexTeam2 : m_capeTexTeam1;
        const size_t open = header.rfind(" ["), close = header.rfind(']');
        if (!header.empty() && header != "Unknown" && open != std::string::npos && close != std::string::npos &&
            close > open + 2)
        {
            h.name = header.substr(0, open);
            h.tag = header.substr(open + 2, close - open - 2);
        }
        else if (!header.empty() && header != "Unknown")
            h.name = header;
        else
            h.name = !folder.empty() ? folder : (red ? "Red" : "Blue");
        return h;
    };
    const TeamHead heads[2] = { teamHead(false), teamHead(true) };

    // The player list's width, measured against the names actually in the match.
    constexpr float kRosterRowH = 24.f;
    float colPlayers = 210.f;
    for (const auto* ids : { &m_team1PlayerIds, &m_team2PlayerIds })
        for (int id : *ids)
        {
            auto ait = m_replayCtx.agents.find(id);
            if (ait == m_replayCtx.agents.end() || ait->second.type != AgentType::Player) continue;
            colPlayers = std::max(colPlayers, 24.f + 34.f + ImGui::CalcTextSize(NameWithoutSlot(ait->second.playerName).c_str()).x + 40.f);
        }
    colPlayers = std::min(colPlayers, 300.f);

    for (size_t p = 0; p < m_characterPanels.size(); ++p)
    {
        CharacterPanelInstance& panel = m_characterPanels[p];
        if (!panel.open) continue;

        auto it = m_replayCtx.agents.find(panel.agentId);
        const AgentReplayData* ard = (it != m_replayCtx.agents.end()) ? &it->second : nullptr;

        const std::string name = ard ? (ard->cachedLabel.empty() ? ard->playerName : ard->cachedLabel)
                                     : std::string("(no player)");
        // The title bar is the panel's own strip now, but the id stays: saved layouts and the tour
        // know the window by it.
        const std::string title = std::format("Character - {}###char_panel_{}", name, panel.uid);

        ImGui::PushStyleColor(ImGuiCol_WindowBg,             ImGui::ColorConvertU32ToFloat4(look::WindowBg));
        ImGui::PushStyleColor(ImGuiCol_Border,               ImVec4(1.f, 1.f, 1.f, 0.11f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg,              ImVec4(0.f, 0.f, 0.f, 0.f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg,              ImVec4(0.04f, 0.05f, 0.06f, 0.80f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarBg,          ImVec4(1.f, 1.f, 1.f, 0.03f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrab,        ImVec4(0.77f, 0.67f, 0.44f, 0.45f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabHovered, ImVec4(0.84f, 0.74f, 0.50f, 0.70f));
        ImGui::PushStyleColor(ImGuiCol_ScrollbarGrabActive,  ImVec4(0.90f, 0.80f, 0.55f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_Header,               ImVec4(0.f, 0.f, 0.f, 0.f));
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered,        ImVec4(1.f, 1.f, 1.f, 0.05f));
        ImGui::PushStyleColor(ImGuiCol_HeaderActive,         ImVec4(1.f, 1.f, 1.f, 0.08f));
        constexpr int kColours = 11;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,    6.f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,  1.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarRounding, 4.f);
        ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize,     10.f);
        constexpr int kVars = 4;

        const ImVec2 display = ImGui::GetIO().DisplaySize;
        ImGui::SetNextWindowSizeConstraints(ImVec2(640.f, 480.f), ImVec2(FLT_MAX, FLT_MAX));
        ImGui::SetNextWindowSize(ImVec2(std::min(1060.f, std::max(760.f, display.x - 40.f)),
                                        std::min(760.f, std::max(480.f, display.y - 60.f))),
                                 ImGuiCond_FirstUseEver);
        // No padding on the window itself: its strip and its two columns lay themselves out. Popped
        // straight after Begin, so tooltips and the prompt keep the ordinary padding.
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.f, 0.f));
        const bool shown = ImGui::Begin(title.c_str(), &panel.open,
                                        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                            ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        ImGui::PopStyleVar();
        // The discovery tour's character step points at this one (ReplayWindow_Tour.cpp).
        if (m_tourCharacterUid != 0 && panel.uid == m_tourCharacterUid)
            tour::AnchorRect("replay.panel.character", ImGui::GetWindowPos(),
                             ImVec2(ImGui::GetWindowPos().x + ImGui::GetWindowSize().x,
                                    ImGui::GetWindowPos().y + ImGui::GetWindowSize().y));
        if (!shown)
        {
            ImGui::End();
            ImGui::PopStyleVar(kVars);
            ImGui::PopStyleColor(kColours);
            continue;
        }

        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 winSz = ImGui::GetWindowSize();
        ImDrawList* wdl = ImGui::GetWindowDrawList();

        // ── The strip: "Character" and the close button. Dragging it moves the window. ──────────
        constexpr float kStripH = 32.f;
        {
            wdl->AddRectFilled(wp, ImVec2(wp.x + winSz.x, wp.y + kStripH), look::HeaderBg, 6.f,
                               ImDrawFlags_RoundCornersTop);
            wdl->AddLine(ImVec2(wp.x, wp.y + kStripH - 0.5f), ImVec2(wp.x + winSz.x, wp.y + kStripH - 0.5f),
                         look::PanelLine);
            wdl->AddText(ImVec2(wp.x + 14.f, std::round(wp.y + (kStripH - bodySize) * 0.5f)), look::Title,
                         "Character panel");

            const float s = 22.f;
            const ImVec2 c0(wp.x + winSz.x - s - 9.f, wp.y + (kStripH - s) * 0.5f);
            ImGui::SetCursorScreenPos(c0);
            if (ImGui::InvisibleButton("##close", ImVec2(s, s))) panel.open = false;
            const bool hov = ImGui::IsItemHovered();
            if (hov) wdl->AddRectFilled(c0, ImVec2(c0.x + s, c0.y + s), look::Hex(0xffffff, 0x14), 4.f);
            const ImVec2 cc(c0.x + s * 0.5f, c0.y + s * 0.5f);
            const ImU32 xc = hov ? look::Title : look::Meta;
            wdl->AddLine(ImVec2(cc.x - 6.f, cc.y - 6.f), ImVec2(cc.x + 6.f, cc.y + 6.f), xc, 1.6f);
            wdl->AddLine(ImVec2(cc.x - 6.f, cc.y + 6.f), ImVec2(cc.x + 6.f, cc.y - 6.f), xc, 1.6f);
            if (hov) ImGui::SetTooltip("Close");
        }
        const float bodyTop = wp.y + kStripH;
        const float bodyH = std::max(10.f, winSz.y - kStripH);

        // ── The player list down the left, always visible ────────────────────────────────────────
        //
        // A collapsing header hid the one control the panel has behind a click, and a dropdown hid
        // fifteen of the sixteen choices; comparing two players means switching often enough that
        // neither is worth the width it saves. Each team is headed the way the Library's Builds tab
        // heads it: the guild's cape, a stripe and the name in its side's colour, its tag.
        ImGui::SetCursorScreenPos(ImVec2(wp.x, bodyTop));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.f, 14.f));
        ImGui::BeginChild("##players", ImVec2(colPlayers, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_NoScrollbar);
        ImGui::PopStyleVar();
        {
            ImDrawList* rdl = ImGui::GetWindowDrawList();
            const float x = ImGui::GetCursorScreenPos().x;
            const float w = ImGui::GetContentRegionAvail().x;

            auto teamList = [&](const std::vector<int>& ids, bool red) {
                const TeamHead& head = heads[red ? 1 : 0];
                const ImU32 stripe  = red ? look::RedStripe : look::BlueStripe;
                const ImU32 nameCol = red ? look::RedName : look::BlueName;
                const ImU32 wash    = red ? look::RedWash : look::BlueWash;

                const float hh = 32.f;
                const ImVec2 h0(x, ImGui::GetCursorScreenPos().y);
                const ImVec2 h1(x + w, h0.y + hh);
                rdl->AddRectFilledMultiColor(h0, ImVec2(x + w * 0.9f, h1.y), wash, wash & ~IM_COL32_A_MASK,
                                             wash & ~IM_COL32_A_MASK, wash);
                if (head.cape)
                {
                    // 96 x 192 art, contained in a 22 px column.
                    const float ch = hh, cw = ch * 0.5f;
                    const float cx = h0.x + (22.f - cw) * 0.5f;
                    rdl->AddImage(head.cape, ImVec2(cx, h0.y), ImVec2(cx + cw, h0.y + ch));
                }
                rdl->AddRectFilled(ImVec2(x + 27.f, h0.y + 7.f), ImVec2(x + 30.f, h1.y - 7.f), stripe, 2.f);

                ImFont* nf = pickFont(bodyFont, head.name);
                const float ns = sizeOf(nf);
                const float nx = x + 37.f;
                const float tagW = head.tag.empty() ? 0.f
                                                    : ImGui::CalcTextSize(("[" + head.tag + "]").c_str()).x + 6.f;
                const std::string nm = Ellipsize(nf, ns, head.name, std::max(20.f, w - 44.f - tagW));
                const float nameY = std::round(h0.y + (hh - ns) * 0.5f);
                rdl->AddText(nf, ns, ImVec2(nx, nameY), nameCol, nm.c_str());
                if (!head.tag.empty())
                {
                    const float nw = nf->CalcTextSizeA(ns, FLT_MAX, 0.f, nm.c_str()).x;
                    const std::string tg = "[" + head.tag + "]";
                    rdl->AddText(ImVec2(nx + nw + 6.f, std::round(h0.y + (hh - bodySize) * 0.5f) + 1.f),
                                 look::RosterTag, tg.c_str());
                }
                ImGui::Dummy(ImVec2(w, hh));
                if (ImGui::IsItemHovered())
                    ImGui::SetTooltip("%s team: %s%s", red ? "Red" : "Blue", head.name.c_str(),
                                      head.tag.empty() ? "" : (" [" + head.tag + "]").c_str());
                ImGui::Dummy(ImVec2(w, 6.f));

                for (int id : ids)
                {
                    auto ait = m_replayCtx.agents.find(id);
                    if (ait == m_replayCtx.agents.end()) continue;
                    const AgentReplayData& a = ait->second;
                    if (a.type != AgentType::Player) continue;

                    ImGui::PushID(id);
                    const bool active = (id == panel.agentId);

                    // The row is the control: the whole strip is clickable. The selection is a
                    // filled row with an accent down its left edge, so no marker ever shunts the
                    // names sideways.
                    const ImVec2 rowPos = ImGui::GetCursorScreenPos();
                    if (ImGui::InvisibleButton("##row", ImVec2(w, kRosterRowH)))
                        panel.agentId = id;
                    const bool hovered = ImGui::IsItemHovered();
                    const ImVec2 rowEnd(rowPos.x + w, rowPos.y + kRosterRowH);
                    if (active)
                    {
                        rdl->AddRectFilledMultiColor(rowPos, rowEnd, look::SelA, look::SelB, look::SelB, look::SelA);
                        rdl->AddRectFilled(ImVec2(rowPos.x, rowPos.y), ImVec2(rowPos.x + 3.f, rowEnd.y),
                                           look::SelAccent);
                    }
                    else if (hovered)
                        rdl->AddRectFilled(rowPos, rowEnd, look::RowHover, 3.f);

                    float tx = rowPos.x + 12.f;
                    if (dev && a.primaryProf >= 1)
                        if (ImTextureID prof = LoadProfIcon(dev, a.primaryProf))
                            rdl->AddImage(prof, ImVec2(tx, rowPos.y + (kRosterRowH - 16.f) * 0.5f),
                                          ImVec2(tx + 16.f, rowPos.y + (kRosterRowH + 16.f) * 0.5f));
                    tx += 26.f;

                    const float textY = std::round(rowPos.y + (kRosterRowH - bodySize) * 0.5f);
                    const std::string slot = a.playerNumber > 0 ? std::to_string(a.playerNumber) : std::string();
                    const float slotW = slot.empty() ? 0.f : ImGui::CalcTextSize(slot.c_str()).x;
                    const std::string shownName = Ellipsize(bodyFont, bodySize, NameWithoutSlot(a.playerName), rowEnd.x - 14.f - slotW - tx);
                    rdl->AddText(ImVec2(tx, textY), active ? look::PlayerOn : look::Player, shownName.c_str());
                    // The party slot, right-aligned in a column of its own: it is how callers name a
                    // player, and pinned to the right it never moves the name about.
                    if (!slot.empty())
                        rdl->AddText(ImVec2(rowEnd.x - 10.f - slotW, textY), active ? look::SelAccent : look::Slot,
                                     slot.c_str());
                    ImGui::PopID();
                }
            };

            teamList(m_team1PlayerIds, false);
            ImGui::Dummy(ImVec2(w, 8.f));
            {
                const float ry = ImGui::GetCursorScreenPos().y;
                rdl->AddLine(ImVec2(x, ry), ImVec2(x + w, ry), look::RowRule);
            }
            ImGui::Dummy(ImVec2(w, 8.f));
            teamList(m_team2PlayerIds, true);
        }
        ImGui::EndChild();

        // The rule between who is being looked at and what is being looked at.
        wdl->AddLine(ImVec2(wp.x + colPlayers, bodyTop), ImVec2(wp.x + colPlayers, wp.y + winSz.y), look::PanelLine);

        // ── The sheet ────────────────────────────────────────────────────────────────────────────
        //
        // Laid out at a width of its own at least, and scrolled sideways below it, rather than
        // squeezing three columns until the attribute bars run over the runes.
        constexpr float kSheetMinW = 680.f;
        ImGui::SetCursorScreenPos(ImVec2(wp.x + colPlayers + 1.f, bodyTop));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.f, 14.f));
        ImGui::BeginChild("##sheet", ImVec2(winSz.x - colPlayers - 1.f, bodyH), ImGuiChildFlags_AlwaysUseWindowPadding,
                          ImGuiWindowFlags_HorizontalScrollbar);
        ImGui::PopStyleVar();

        if (!ard)
        {
            ImGui::TextColored(muted, "Pick a player.");
            ImGui::EndChild();
            ImGui::End();
            ImGui::PopStyleVar(kVars);
            ImGui::PopStyleColor(kColours);
            continue;
        }

        // The attribute solve for this player, or nothing when he was never solved. Read once: the
        // runes column names its runes from it, and the sheet prints its ranks.
        const AttributeModel::PlayerBuild* build = nullptr;
        if (auto bit = m_attrProfiles.find(ard->agent_id); bit != m_attrProfiles.end())
            build = &bit->second;

        // His weapon sets, with the time each was in his hands. The panel keeps its own copy of
        // BuildWeaponSets' list rather than the focused-player HUD's, so a panel on one player and
        // the HUD on another stop rebuilding each other's sets every frame.
        const WeaponSetTimeline& wtl = WeaponSetTimelineFor(ard->agent_id);
        const auto& sets = wtl.sets.sets;

        // His entry in the match metadata: the skills it saw him use, and his guild.
        const PlayerMeta* meta = nullptr;
        for (const auto& [pid, party] : m_matchMeta.parties)
        {
            for (const auto& pm : party.players)
                if (pm.id == ard->agent_id) { meta = &pm; break; }
            if (!meta)
                for (const auto& pm : party.others)
                    if (pm.id == ard->agent_id) { meta = &pm; break; }
            if (meta) break;
        }

        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            const float lineH = ImGui::GetTextLineHeight();
            const ImVec4 titleV4 = ImGui::ColorConvertU32ToFloat4(look::Title);
            const ImVec4 metaV4  = ImGui::ColorConvertU32ToFloat4(look::Meta);
            const ImVec2 o = ImGui::GetCursorScreenPos();
            const float W = std::max(kSheetMinW, ImGui::GetContentRegionAvail().x);
            const float right = o.x + W;

            // The three columns of the middle band. Worked out before the header: the runes column
            // starts at the top of the sheet, beside the name and the skills, so the header and the
            // skill row end where it begins.
            constexpr float kPortraitW = 170.f;
            constexpr float kPortraitH = 276.f;
            constexpr float kColGap = 26.f;
            const float col2X = o.x + kPortraitW + kColGap;
            const float bandAvail = W - kPortraitW - kColGap * 2.f;
            // The attribute block puts its names at a fixed offset and its bars against the right
            // edge. With room, the column is widened until this player's longest attribute name
            // clears a full bar (the measurements are DrawAttributeBlock's own). In a narrow window
            // the column gives width back and the bars shorten, down to a stub, before the runes
            // column is squeezed.
            float attrNeed = 200.f;
            float col2W = std::clamp(bandAvail * 0.5f, 300.f, 400.f);
            if (build)
            {
                float longest = 0.f;
                for (const auto& attr : build->attributes)
                    if (const char* an = SkillDatabase::GetAttributeName(attr.first); an && an[0])
                        longest = std::max(longest, ImGui::CalcTextSize(an).x);
                const float nameOff = ImGui::CalcTextSize("00-00").x + 12.f + 6.f + ImGui::CalcTextSize("00-00+0+0").x + 12.f;
                attrNeed = nameOff + longest + 10.f;
                const float wanted = attrNeed + 150.f >= 150.f / 0.36f ? attrNeed + 150.f : attrNeed / 0.64f;
                col2W = std::max(col2W, wanted);
            }
            col2W = std::max(std::min(col2W, bandAvail - 240.f), attrNeed + 40.f);
            const float attrBarMax = std::max(30.f, col2W - attrNeed);
            const float col3X = col2X + col2W + kColGap;
            const float col3W = std::max(170.f, right - col3X);
            const float headRight = col3X - kColGap;

            // ── Who this is ──────────────────────────────────────────────────────────────────────
            //
            // A panel that can be opened four times over has to say whose sheet it is inside its
            // own frame, where the eye already is.
            const float iconS = 26.f;
            const float nameX = o.x + iconS + 14.f;
            const float headerH = std::max(iconS + 8.f, bigSize + 6.f + lineH) + 2.f;
            if (dev && ard->primaryProf >= 1)
                if (ImTextureID prof = LoadProfIcon(dev, ard->primaryProf))
                {
                    const float iy = o.y + (headerH - iconS) * 0.5f;
                    dl->AddImage(prof, ImVec2(o.x, iy), ImVec2(o.x + iconS, iy + iconS));
                }

            std::string subtitle = ProfessionName(ard->primaryProf);
            if (ard->secondaryProf > 0)
                subtitle += std::string(" / ") + ProfessionName(ard->secondaryProf);
            {
                std::string guild;
                if (meta && meta->guild_id > 0)
                    if (auto git = m_matchMeta.guilds.find(std::to_string(meta->guild_id)); git != m_matchMeta.guilds.end())
                        guild = git->second.name + (git->second.tag.empty() ? std::string() : " [" + git->second.tag + "]");
                if (guild.empty() && !ard->guildTag.empty()) guild = "[" + ard->guildTag + "]";
                if (!guild.empty()) subtitle += (subtitle.empty() ? "" : "  \xC2\xB7  ") + guild;
            }

            const float buttonLeft = headRight;

            {
                const float textW = std::max(40.f, buttonLeft - 16.f - nameX);
                const std::string bigName = NameWithoutSlot(ard->playerName);
                ImFont* nf = pickFont(bigFont, bigName);
                const float ns = sizeOf(nf);
                const float top = o.y + (headerH - (ns + 6.f + lineH)) * 0.5f;
                dl->AddText(nf, ns, ImVec2(nameX, std::round(top)), look::Title,
                            Ellipsize(nf, ns, bigName, textW).c_str());
                dl->AddText(ImVec2(nameX, std::round(top + ns + 6.f)), look::Meta,
                            Ellipsize(bodyFont, bodySize, subtitle, textW).c_str());
            }

            // ── The bar he was seen playing ──────────────────────────────────────────────────────
            //
            // The match metadata lists the skills the recording saw this player use, which is not
            // the same as the eight he brought: a skill he never pressed leaves no trace at all. So
            // the row is eight slots whatever happens and the count beside it says how many of them
            // are known, rather than quietly showing a five-skill bar as if it were the build.
            std::vector<int> bar;
            {
                std::unordered_set<int> placed;
                if (meta)
                    for (int sid : meta->used_skills)
                    {
                        const int resolved = m_skillView.ResolvePvpSkillId(sid);
                        if (resolved > 0 && placed.insert(resolved).second) bar.push_back(resolved);
                    }

                // Anything he was seen casting that the metadata missed still belongs on the bar.
                for (const auto& use : ard->skillUseHistory)
                {
                    const int resolved = m_skillView.ResolvePvpSkillId(use.skillId);
                    if (resolved > 0 && placed.insert(resolved).second) bar.push_back(resolved);
                }

                if (bar.size() > 1)
                    bar = m_skillView.SortSkillsForDisplay(bar, ard->primaryProf, ard->secondaryProf);
                if (bar.size() > 8) bar.resize(8);
            }

            constexpr float kSkillCell = 36.f;
            constexpr float kSkillGap  = 6.f;
            const float skTop = o.y + headerH + 12.f;
            dl->AddText(ImVec2(o.x, std::round(skTop + (kSkillCell - lineH) * 0.5f)), kHeadingGold, "Skills");
            {
                const std::string seen = std::format("{} of 8 observed", bar.size());
                const float seenX = headRight - ImGui::CalcTextSize(seen.c_str()).x;
                if (seenX > nameX + 8.f * (kSkillCell + kSkillGap) + 6.f)
                    dl->AddText(ImVec2(seenX, std::round(skTop + (kSkillCell - lineH) * 0.5f)), look::Meta, seen.c_str());
            }
            for (int i = 0; i < 8; ++i)
            {
                const ImVec2 tl(nameX + i * (kSkillCell + kSkillGap), skTop);
                const ImVec2 br(tl.x + kSkillCell, tl.y + kSkillCell);
                dl->AddRectFilled(tl, br, look::CellBg, 3.f);

                const int sid = (i < (int)bar.size()) ? bar[i] : 0;
                const SkillInfo* si = (sid > 0) ? m_skillView.Get(sid) : nullptr;

                if (ImTextureID icon = SkillIcon(dev, sid))
                    dl->AddImage(icon, ImVec2(tl.x + 2.f, tl.y + 2.f), ImVec2(br.x - 2.f, br.y - 2.f));
                else if (!si)
                {
                    const float qw = ImGui::CalcTextSize("?").x;
                    dl->AddText(ImVec2(tl.x + (kSkillCell - qw) * 0.5f, tl.y + (kSkillCell - lineH) * 0.5f),
                                look::Slot, "?");
                }
                dl->AddRect(tl, br, look::CellLine, 3.f);

                // No name under the icon: eight of them at forty pixels wide is two lines of shrunken
                // text apiece. The card on hover says the rest, and says it properly.
                ImGui::PushID(3000 + i);
                ImGui::SetCursorScreenPos(tl);
                ImGui::InvisibleButton("##skill", ImVec2(kSkillCell, kSkillCell));
                if (ImGui::IsItemHovered())
                {
                    dl->AddRect(tl, br, look::CellHover, 3.f, 0, 1.6f);
                    if (si) DrawGameSkillTooltip(sid, ard->agent_id, nullptr, -1.f, true);
                    else    ImGui::SetTooltip("This player was never seen using an eighth skill.");
                }
                ImGui::PopID();
            }
            const float ruleY1 = skTop + kSkillCell + 14.f;
            dl->AddLine(ImVec2(o.x, ruleY1), ImVec2(headRight, ruleY1), look::RowRule);

            // ── The middle band: the character, his armour and ranks, what the tool worked out ────
            //
            // Three columns: what he looks like, what the recording says he wore and what his skills
            // say he trained, and the runes and insignias - which the recording never sends, so they
            // keep a column of their own: the difference between reading a fact and reading a guess.
            const float bandTop = ruleY1 + 14.f;

            // The character. Dragging turns him; a double-click turns him back; the arrows under him
            // turn him by an eighth. A fixed size, so a window being resized never rebuilds his target.
            float col1Bottom = bandTop;
            {
                const ImVec2 ptl(o.x, bandTop);
                const ImVec2 pbr(o.x + kPortraitW, bandTop + kPortraitH);
                const uint16_t firstMain = sets.empty() ? 0 : sets[0].mainId;
                const uint16_t firstOff  = sets.empty() ? 0 : sets[0].offId;
                const ImTextureID portrait = RequestCharacterPortrait(
                    panel.uid, ard->agent_id, (int)(pbr.x - ptl.x), (int)(pbr.y - ptl.y), firstMain, firstOff);
                DrawCharacterPortraitImage(dl, portrait, ptl, pbr);

                ImGui::SetCursorScreenPos(ptl);
                ImGui::InvisibleButton("##portrait", ImVec2(pbr.x - ptl.x, pbr.y - ptl.y));
                auto pit = m_characterPortraits.find(panel.uid);
                if (pit != m_characterPortraits.end())
                {
                    if (ImGui::IsItemActive())
                        pit->second.yaw += ImGui::GetIO().MouseDelta.x * 0.012f;
                    if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                        pit->second.yaw = 0.f;
                }
                // The game's camera-turn cursor (texture_130532.dds) while he is hovered or turned.
                SetItemCursor(ImGui::GetItemID(), CursorMode::CameraLook);

                // "Rotate", between an arrow each way.
                const float hintY = pbr.y + 8.f;
                const char* word = "Rotate";
                const float wordW = ImGui::CalcTextSize(word).x;
                const float arrowS = 20.f;
                const float rowW = arrowS + 10.f + wordW + 10.f + arrowS;
                const float rx = o.x + (kPortraitW - rowW) * 0.5f;
                for (int side = 0; side < 2; ++side)
                {
                    const ImVec2 a0(side == 0 ? rx : rx + rowW - arrowS, hintY);
                    ImGui::SetCursorScreenPos(a0);
                    ImGui::PushID(side);
                    const bool click = ImGui::InvisibleButton("##turn", ImVec2(arrowS, arrowS));
                    const bool hov = ImGui::IsItemHovered();
                    ImGui::PopID();
                    if (click && pit != m_characterPortraits.end())
                        pit->second.yaw += (side == 0 ? -1.f : 1.f) * 3.14159265f * 0.25f;
                    if (hov) ImGui::SetTooltip(side == 0 ? "Turn left" : "Turn right");
                    // The game's circling arrow (texture_277156.dds, 256 x 128: lit at x 147..163, at rest
                    // at x 170..186, y 51..65), as it is for a turn to the left and mirrored for the right.
                    if (ImTextureID sheet = TexturesDir().empty() ? nullptr
                            : ArtFromPath(dev, TexturesDir() / "Toolbar" / "texture_277156.dds"))
                    {
                        const float u0 = (hov ? 147.f : 170.f) / 256.f, u1 = (hov ? 163.f : 186.f) / 256.f;
                        const ImVec2 p0(std::round(a0.x + (arrowS - 16.f) * 0.5f), std::round(a0.y + (arrowS - 14.f) * 0.5f));
                        dl->AddImage(sheet, p0, ImVec2(p0.x + 16.f, p0.y + 14.f),
                                     ImVec2(side == 0 ? u0 : u1, 51.f / 128.f), ImVec2(side == 0 ? u1 : u0, 65.f / 128.f));
                    }
                }
                dl->AddText(ImVec2(rx + arrowS + 10.f, std::round(hintY + (arrowS - lineH) * 0.5f)), look::Labels, word);
                col1Bottom = hintY + arrowS;

                // ── Export to Wardrobe ─────────────────────────────────────────────────── [2026-09-30] ──
                //
                // The player's look - face, hair, colours, height, every worn piece and its dyes - saved
                // in the Wardrobe, after a yes / no: on the Wardrobe character of the player's name as a
                // new look, or on a new character made for it. The game's export arrow (Textures\Toolbar\
                // ui_template_actions.png: 128x64, the green arrow at rest at x 76..93 and lit at 51..68,
                // y 2..19), and the prompt's check and cross (confirm_yesno.png: the check on the top row,
                // the cross below, each at rest on the left and lit on the right).
                {
                    const std::filesystem::path toolbar = TexturesDir().empty() ? std::filesystem::path()
                                                                                : TexturesDir() / "Toolbar";
                    ImTextureID actions = toolbar.empty() ? nullptr : ArtFromPath(dev, toolbar / "ui_template_actions.png");
                    ImTextureID yesno = toolbar.empty() ? nullptr : ArtFromPath(dev, toolbar / "confirm_yesno.png");

                    // A framed button with a picture and a word; the picture lit under the pointer.
                    auto pictureButton = [&](const char* id, const char* word, ImTextureID sheet, ImVec2 uvRest0,
                                             ImVec2 uvRest1, ImVec2 uvLit0, ImVec2 uvLit1, ImVec2 at) -> bool
                    {
                        const float icon = lineH;
                        const float pad = 8.f;
                        const ImVec2 size(pad * 2.f + (sheet ? icon + 6.f : 0.f) + ImGui::CalcTextSize(word).x, lineH + 8.f);
                        ImGui::SetCursorScreenPos(at);
                        const bool clicked = ImGui::InvisibleButton(id, size);
                        const bool hovered = ImGui::IsItemHovered();
                        const bool held = ImGui::IsItemActive();
                        ImDrawList* bdl = ImGui::GetWindowDrawList();
                        const ImVec2 mx(at.x + size.x, at.y + size.y);
                        bdl->AddRectFilled(at, mx, held ? look::Hex(0x1c1b17)
                                                        : (hovered ? look::Hex(0x3a362c) : look::Hex(0x2a2823)), 4.f);
                        bdl->AddRect(at, mx, hovered ? look::Hex(0xc5aa70) : look::Hex(0x6f6553), 4.f);
                        float x = at.x + pad;
                        if (sheet)
                        {
                            const ImVec2 p0(x, at.y + (size.y - icon) * 0.5f);
                            bdl->AddImage(sheet, p0, ImVec2(p0.x + icon, p0.y + icon), hovered ? uvLit0 : uvRest0,
                                          hovered ? uvLit1 : uvRest1);
                            x += icon + 6.f;
                        }
                        bdl->AddText(ImVec2(x, at.y + (size.y - lineH) * 0.5f), hovered ? look::PlayerOn : look::Title, word);
                        return clicked;
                    };

                    const char* label = "Export to Wardrobe";
                    const float buttonW = 16.f + lineH + 6.f + ImGui::CalcTextSize(label).x;
                    const float buttonH = lineH + 8.f;
                    const ImVec2 at(std::round(o.x + (kPortraitW - buttonW) * 0.5f), hintY + arrowS + 10.f);
                    if (pictureButton("##to_wardrobe", label, actions, ImVec2(76.f / 128.f, 2.f / 64.f),
                                      ImVec2(93.f / 128.f, 19.f / 64.f), ImVec2(51.f / 128.f, 2.f / 64.f),
                                      ImVec2(68.f / 128.f, 19.f / 64.f), at))
                        ImGui::OpenPopup("##to_wardrobe_prompt");
                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip("Save this player's look in the Wardrobe");

                    // What the export said, for a few seconds, under the button.
                    const double age = ImGui::GetTime() - panel.exportAt;
                    if (!panel.exportMessage.empty() && age >= 0.0 && age < 6.0)
                    {
                        const float fade = age < 5.0 ? 1.f : static_cast<float>(6.0 - age);
                        const ImVec2 textSize = ImGui::CalcTextSize(panel.exportMessage.c_str());
                        const ImU32 colour = panel.exportOk ? IM_COL32(120, 200, 120, static_cast<int>(255 * fade))
                                                            : IM_COL32(230, 110, 100, static_cast<int>(255 * fade));
                        dl->AddText(ImVec2(std::max(o.x, o.x + (kPortraitW - textSize.x) * 0.5f), at.y + buttonH + 6.f), colour,
                                    panel.exportMessage.c_str());
                    }

                    // The prompt.
                    ImGui::SetNextWindowPos(ImVec2(at.x, at.y + buttonH + 6.f), ImGuiCond_Appearing);
                    if (ImGui::BeginPopupModal("##to_wardrobe_prompt", nullptr,
                                               ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                                   ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove))
                    {
                        ImGui::TextUnformatted("Export this character's look to the Wardrobe?");
                        ImGui::Dummy(ImVec2(0.f, 6.f));
                        const ImVec2 row = ImGui::GetCursorScreenPos();
                        bool yes = pictureButton("##to_wardrobe_yes", "Yes", yesno, ImVec2(0.f, 0.f), ImVec2(0.5f, 0.5f),
                                                 ImVec2(0.5f, 0.f), ImVec2(1.f, 0.5f), row);
                        const float yesW = ImGui::GetItemRectSize().x;
                        const bool no = pictureButton("##to_wardrobe_no", "No", yesno, ImVec2(0.f, 0.5f), ImVec2(0.5f, 1.f),
                                                      ImVec2(0.5f, 0.5f), ImVec2(1.f, 1.f), ImVec2(row.x + yesW + 8.f, row.y));
                        if (ImGui::IsKeyPressed(ImGuiKey_Enter, false) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, false))
                            yes = true;
                        if (yes)
                        {
                            std::string message;
                            panel.exportOk = ExportLookToWardrobe(ard->agent_id, ard->playerName, message);
                            panel.exportMessage = message;
                            panel.exportAt = ImGui::GetTime();
                            ImGui::CloseCurrentPopup();
                        }
                        else if (no || ImGui::IsKeyPressed(ImGuiKey_Escape, false))
                        {
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndPopup();
                    }
                    col1Bottom = at.y + buttonH;
                }
            }

            // Armour, then the ranks under it.
            float col2Bottom = bandTop;
            {
                dl->AddText(ImVec2(col2X, bandTop), kHeadingGold, "Armor");
                HelpMarker(ImVec2(col2X, bandTop), "Armor", TipArmour);

                constexpr float kArmourCell = 28.f;
                constexpr float kArmourPitch = 33.f;
                const float rowsTop = bandTop + lineH + 8.f;
                for (int i = 0; i < (int)std::size(kArmourSlots); ++i)
                {
                    const float ry = rowsTop + i * kArmourPitch;
                    float backfilledFrom = -1.f;
                    const Equipment::ItemDef* item = equipment.FindAtTime(
                        ard->agent_id, kArmourSlots[i].slot, t, &backfilledFrom);

                    ImGui::PushID(2000 + i);
                    drawCell(dl, ImVec2(col2X, ry + (kArmourPitch - kArmourCell) * 0.5f), kArmourCell, item,
                             "not worn", kArmourSlots[i].label, backfilledFrom);
                    ImGui::PopID();

                    const ArmourNames::Piece* piece = item ? ArmourNames::Find(item->modelFileId) : nullptr;
                    const std::string pieceName = piece ? piece->name : kArmourSlots[i].label;
                    dl->AddText(ImVec2(col2X + kArmourCell + 14.f, std::round(ry + (kArmourPitch - lineH) * 0.5f)),
                                piece ? look::Title : look::Labels,
                                Ellipsize(bodyFont, bodySize, pieceName, col2W - kArmourCell - 14.f).c_str());
                    dl->AddLine(ImVec2(col2X + kArmourCell + 8.f, ry + kArmourPitch - 0.5f),
                                ImVec2(col2X + col2W, ry + kArmourPitch - 0.5f), look::RowRule);
                }
                const float armourBottom = rowsTop + (float)std::size(kArmourSlots) * kArmourPitch;

                // The ranks, under the armour they were read beside.
                col2Bottom = DrawAttributeBlock(dev, dl, ImVec2(col2X, armourBottom + kAttrHeadGap), col2W,
                                                build, ard->primaryProf, m_skillView, muted, attrBarMax);
            }

            // ── What the tool worked out: runes, and the insignias it can name ───────────────────
            float col3Bottom = bandTop;
            bool likelySurvivor = false;
            {
                const float col3Right = col3X + col3W;
                ImGui::SetCursorScreenPos(ImVec2(col3X, o.y));
                ImGui::BeginGroup();
                ImGui::PushTextWrapPos(col3Right - ImGui::GetWindowPos().x + ImGui::GetScrollX());

                auto rule = [&]() {
                    ImGui::Dummy(ImVec2(col3W, 3.f));
                    const float ry = ImGui::GetCursorScreenPos().y;
                    dl->AddLine(ImVec2(col3X, ry), ImVec2(col3Right, ry), look::RowRule);
                    ImGui::Dummy(ImVec2(col3W, 4.f));
                };

                const ImVec2 headPos = ImGui::GetCursorScreenPos();
                ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(kHeadingGold), "Runes & insignias");
                const ImVec2 afterHead = ImGui::GetCursorScreenPos();
                HelpMarker(headPos, "Runes & insignias", TipRunes);
                ImGui::SetCursorScreenPos(afterHead);
                ImGui::Dummy(ImVec2(col3W, 2.f));

                if (!ard->armourSolved)
                {
                    ImGui::TextColored(metaV4, "Not enough readings to measure this player's runes.");
                }
                else
                {
                    // What the ranks require, handed to the health side. A rank above 12 can only
                    // have come from a rune, so the attribute solve knows runes must be there that
                    // the health could never point to on its own -- a minor rune costs nothing at
                    // all, and two superiors cost the same 150 whichever attributes they sit on.
                    HealthModel::RuneConstraints runes;
                    if (build)
                    {
                        for (const auto& [attrId, tier] : build->runeTier)
                            if (tier > 0) runes.tiers.emplace_back(attrId, tier);
                        runes.headgearAttribute = build->headgearAttribute;

                        // The solve stores them in a hash map, so sort: a list that reorders itself
                        // between two players reads as two different answers.
                        std::sort(runes.tiers.begin(), runes.tiers.end());
                    }

                    auto builds = HealthModel::ArmourCandidates(ard->solvedArmourHealth, 6, runes);

                    // The set to show first is the one the attribute solve settled on: every paid
                    // rune the health proves sits on a rank beside it, and what it could not place -
                    // and the Survivor it needed - is counted on the build. Several sets can host the
                    // same named runes; leading with another one would print "A major rune" next to
                    // ranks that already account for it.
                    if (build && build->armourKnown && !runes.tiers.empty())
                    {
                        int namedMajors = 0, namedSuperiors = 0;
                        for (const auto& [attrId, tier] : runes.tiers)
                        {
                            if (tier == 2) ++namedMajors;
                            else if (tier >= 3) ++namedSuperiors;
                        }
                        std::stable_partition(builds.begin(), builds.end(),
                            [&](const HealthModel::ArmourBuild& b) {
                                return b.majorRunes - namedMajors == build->unplacedMajorRunes &&
                                       b.superiorRunes - namedSuperiors == build->unplacedSuperiorRunes &&
                                       b.survivor == build->survivorHealth;
                            });
                    }

                    // The ranks ask for runes this armour cannot host. Both halves are worth showing:
                    // the sets that do reach the measured health, and the sentence saying why they
                    // disagree with the ranks beside them.
                    std::string runeClash;
                    if (builds.empty() && !runes.tiers.empty())
                    {
                        builds = HealthModel::ArmourCandidates(ard->solvedArmourHealth, 6);
                        if (!builds.empty())
                        {
                            runeClash = "The ranks need runes this armour health cannot pay for.";
                            if (build)
                                for (const std::string& line : build->contradictions)
                                    if (line.rfind("Runes needed for", 0) == 0) { runeClash = line; break; }
                        }
                    }

                    if (builds.empty())
                    {
                        ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f),
                                           "No rune set adds %+d health.", ard->solvedArmourHealth);
                    }
                    else
                    {
                        likelySurvivor = builds.front().survivor != 0;
                        const ImVec2 setHead = ImGui::GetCursorScreenPos();
                        ImGui::TextColored(titleV4, builds.size() == 1 ? "Only one possible setup"
                                                                      : "Most likely setup");
                        // The measurement the column rests on: said on hover, no longer in a box.
                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip("%+d max health from runes\nMeasured from %d readings",
                                              ard->solvedArmourHealth, ard->armourObservations);
                        if (builds.size() > 1)
                        {
                            const std::string badge = std::format("1 of {}", builds.size());
                            dl->AddText(ImVec2(col3Right - ImGui::CalcTextSize(badge.c_str()).x, setHead.y),
                                        look::Meta, badge.c_str());
                        }
                        ImGui::Dummy(ImVec2(col3W, 2.f));

                        const auto entries = BuildEntries(dev, builds.front(), ard->primaryProf);
                        for (size_t e = 0; e < entries.size(); ++e)
                        {
                            const BuildEntry& en = entries[e];
                            ImGui::BeginGroup();
                            if (en.icon) ImGui::Image(en.icon, RuneIconSize(en.square));
                            else         ImGui::Dummy(RuneIconSize(en.square));
                            ImGui::EndGroup();

                            ImGui::SameLine(0.f, 12.f);
                            ImGui::BeginGroup();
                            ImGui::TextColored(RarityVec(en.rarity), "%s", en.name.c_str());
                            if (!en.gain.empty())
                                ImGui::TextColored(RarityVec(en.rarity), "%s", en.gain.c_str());
                            // The health cost still has to be visible where there is one - it is what
                            // the whole armour solve is measured in - but a minor rune has none, and
                            // saying "+0 health" about it three times over read as a bug.
                            if (en.health != 0 || en.gain.empty())
                                ImGui::TextColored(en.health >= 0 ? ImVec4(0.55f, 0.85f, 0.60f, 1.f)
                                                                  : ImVec4(0.90f, 0.55f, 0.55f, 1.f),
                                                   "%+d health", en.health);
                            ImGui::EndGroup();
                            if (e + 1 < entries.size()) rule();
                        }

                        if (builds.size() > 1)
                        {
                            rule();
                            const std::string more = std::format("{} other possible setups", builds.size() - 1);
                            ImGui::PushStyleColor(ImGuiCol_Text, titleV4);
                            const bool open = ImGui::TreeNode(more.c_str());
                            ImGui::PopStyleColor();
                            if (open)
                            {
                                for (size_t i = 1; i < builds.size(); ++i)
                                    ImGui::BulletText("%s", builds[i].label.c_str());
                                ImGui::TreePop();
                            }
                        }

                        if (!runeClash.empty())
                        {
                            ImGui::Spacing();
                            ImGui::TextColored(ImVec4(1.f, 0.4f, 0.4f, 1.f), "%s", runeClash.c_str());
                        }
                    }
                }

                // Runes with no attribute and no health cost that the solve proved another way (the
                // conditions this player wore ran short of their casters' duration). Drawn like a
                // major rune - common art, purple name - and marked as inferred; the tooltip quotes
                // the evidence the solve wrote.
                if (build && !build->inferredRunes.empty())
                {
                    rule();
                    for (const AttributeModel::PlayerBuild::InferredRune& r : build->inferredRunes)
                    {
                        ImGui::BeginGroup();
                        if (ImTextureID icon = RuneIcon(dev, "All", "Major")) ImGui::Image(icon, RuneIconSize(false));
                        else                                                  ImGui::Dummy(RuneIconSize(false));
                        ImGui::SameLine(0.f, 12.f);
                        ImGui::BeginGroup();
                        ImGui::TextColored(RarityVec(Equipment::Rarity::Purple), "%s", r.name.c_str());
                        // The rune's own item text, as the game's tooltip words it.
                        static const std::pair<const char*, const char*> kRuneLines[] = {
                            { "Rune of Clarity",     "Reduces Blind duration on you by 20% (Non-stacking)" },
                            { "Rune of Clarity",     "Reduces Weakness duration on you by 20% (Non-stacking)" },
                            { "Rune of Restoration", "Reduces Bleeding duration on you by 20% (Non-stacking)" },
                            { "Rune of Restoration", "Reduces Crippled duration on you by 20% (Non-stacking)" },
                        };
                        for (const auto& [rune, line] : kRuneLines)
                            if (r.name == rune) ImGui::TextUnformatted(line);
                        ImGui::TextColored(metaV4, "inferred");
                        ImGui::EndGroup();
                        ImGui::EndGroup();

                        if (ImGui::IsItemHovered())
                            ImGui::SetTooltip(
                                "Inferred, not seen: %s.\n\n"
                                "The recording never shows armour runes. This one is read off how long\n"
                                "conditions lasted on this player, against the rank their casters show\n"
                                "everywhere else. It costs no health and takes one of the five rune slots.",
                                r.evidence.c_str());
                    }
                }

                // Insignias. The one the tool can name outright is the Stonefist: runes are inferred
                // from health and stay possibilities, but a knockdown that lasts three seconds
                // instead of two can be nothing else. It is drawn whether or not the armour health
                // solved, since the knockdowns say it on their own. Primary Warriors only: the
                // insignia is Warrior armour, and one character wears at most one of it.
                rule();
                ImGui::TextColored(titleV4, "Insignias");
                if (build && ard->primaryProf == 1 && build->stonefist.detected)
                {
                    ImGui::Dummy(ImVec2(col3W, 2.f));
                    ImGui::BeginGroup();
                    if (ImTextureID icon = StonefistIcon(dev)) ImGui::Image(icon, RuneIconSize(true));
                    else                                       ImGui::Dummy(RuneIconSize(true));
                    ImGui::SameLine(0.f, 12.f);
                    ImGui::BeginGroup();
                    ImGui::TextColored(RarityVec(Equipment::Rarity::Blue), "Stonefist Insignia");
                    ImGui::TextColored(metaV4, "knockdowns last 3s, not 2s");
                    ImGui::EndGroup();
                    ImGui::EndGroup();

                    if (ImGui::IsItemHovered())
                        ImGui::SetTooltip(
                            "Measured, not guessed: %d of the %d knockdowns this player caused that\n"
                            "we could time lasted the extra second.\n\n"
                            "Only knockdowns from skills whose length is the game's standard two\n"
                            "seconds are counted, so Backbreaker and the 2...3 second skills are\n"
                            "left out of it.",
                            build->stonefist.longOnes, build->stonefist.knockdowns);
                }
                else if (likelySurvivor)
                    ImGui::TextColored(metaV4, "Survivor, in the setup above");
                else
                    ImGui::TextColored(metaV4, "Not determined");

                ImGui::PopTextWrapPos();
                ImGui::EndGroup();
                col3Bottom = ImGui::GetItemRectMax().y;
            }

            const float bandBottom = std::max({ col1Bottom, col2Bottom, col3Bottom });
            dl->AddLine(ImVec2(o.x + kPortraitW + kColGap * 0.5f, bandTop),
                        ImVec2(o.x + kPortraitW + kColGap * 0.5f, bandBottom), look::RowRule);
            dl->AddLine(ImVec2(col3X - kColGap * 0.5f, o.y), ImVec2(col3X - kColGap * 0.5f, bandBottom),
                        look::RowRule);

            // ── Weapon combinations ─────────────────────────────────────────────────────────────
            //
            // Every set BuildWeaponSets found, with how long it was in his hands and - on the other
            // tab - how much damage he took holding it. Counted from the match start to the playhead
            // or over the whole match (in spoiler-free mode, up to the furthest moment watched).
            const float ruleY2 = bandBottom + 16.f;
            dl->AddLine(ImVec2(o.x, ruleY2), ImVec2(right, ruleY2), look::RowRule);
            const float wTop = ruleY2 + 14.f;

            const bool byDamage = panel.weaponsByDamage;
            const float horizon = SpoilerHorizon();
            const float scopeEnd = panel.weaponsWholeMatch ? std::min(m_replayCtx.maxReplayTime, horizon)
                                                           : std::min(t, horizon);
            const int nSets = (int)sets.size();
            const int heldNow = wtl.BucketAt(t) - 1;    // the set in his hands at the playhead (-1 none)

            std::vector<float> setTime((size_t)nSets);
            std::vector<long long> setDamage((size_t)nSets);
            float totalTime = wtl.TimeUpTo(0, scopeEnd);
            long long totalDamage = wtl.DamageUpTo(0, scopeEnd);
            for (int k = 0; k < nSets; ++k)
            {
                setTime[(size_t)k] = wtl.TimeUpTo(k + 1, scopeEnd);
                setDamage[(size_t)k] = wtl.DamageUpTo(k + 1, scopeEnd);
                totalTime += setTime[(size_t)k];
                totalDamage += setDamage[(size_t)k];
            }
            // How many times each set was taken in hand: every change of hands onto it, from the
            // match start to the end of what is counted (the set held as the match starts counts once).
            std::vector<int> setSwaps((size_t)nSets, 0);
            for (size_t h = 0; h < wtl.held.size(); ++h)
            {
                const int bucket = wtl.held[h].second;
                if (bucket < 1 || bucket > nSets || wtl.held[h].first > scopeEnd) continue;
                const float until = h + 1 < wtl.held.size() ? wtl.held[h + 1].first : FLT_MAX;
                if (until > m_displayTimeOffset) ++setSwaps[(size_t)(bucket - 1)];
            }

            // Deaths and skill uses, each put on the set that was in his hands: a death on the set of
            // his last living snapshot, a use on the set held as it started (cancelled uses left out).
            // Recorded events only, from the match start. Kept per player and rebuilt when the
            // recording behind it grows; each frame only counts what falls inside the scope.
            struct SetEvents
            {
                size_t snaps = 0, uses = 0, held = 0;
                std::vector<std::pair<float, int>> deaths;                  // (time, set)
                std::vector<std::pair<float, std::pair<int, int>>> casts;   // (time, (set, skill))
            };
            static std::unordered_map<const AgentReplayData*, SetEvents> s_setEvents;
            if (s_setEvents.size() > 32 && s_setEvents.find(ard) == s_setEvents.end()) s_setEvents.clear();
            SetEvents& events = s_setEvents[ard];
            if (events.snaps != ard->snapshots.size() || events.uses != ard->skillUseHistory.size() ||
                events.held != wtl.held.size())
            {
                events.snaps = ard->snapshots.size();
                events.uses = ard->skillUseHistory.size();
                events.held = wtl.held.size();
                events.deaths.clear();
                events.casts.clear();
                for (size_t i = 1; i < ard->snapshots.size(); ++i)
                {
                    const auto& cur = ard->snapshots[i];
                    const auto& prev = ard->snapshots[i - 1];
                    if (cur.is_dead && !prev.is_dead && cur.time >= m_displayTimeOffset)
                        events.deaths.emplace_back(cur.time, wtl.BucketAt(prev.time) - 1);
                }
                for (const auto& use : ard->skillUseHistory)
                {
                    if (use.wasCancelled || use.startTime < m_displayTimeOffset) continue;
                    const int skill = m_skillView.ResolvePvpSkillId(use.skillId);
                    if (skill > 0) events.casts.emplace_back(use.startTime, std::make_pair(wtl.BucketAt(use.startTime) - 1, skill));
                }
            }
            std::vector<int> setDeaths((size_t)nSets, 0);
            std::vector<std::map<int, int>> setSkills((size_t)nSets);
            for (const auto& [when, set] : events.deaths)
                if (when <= scopeEnd && set >= 0 && set < nSets) ++setDeaths[(size_t)set];
            for (const auto& [when, what] : events.casts)
                if (when <= scopeEnd && what.first >= 0 && what.first < nSets)
                    ++setSkills[(size_t)what.first][what.second];

            const float unknownTime = wtl.TimeUpTo(0, scopeEnd);
            const long long unknownDamage = wtl.DamageUpTo(0, scopeEnd);

            // The heading line: title, count, and the two switches at the right.
            const float segH = lineH + 10.f;
            float headY = wTop;
            {
                ImFont* hf = bodyFont;
                const float hs = bodySize;
                const float rowMid = headY + segH * 0.5f;
                const char* heading = "Weapon combinations";
                const float hw = hf->CalcTextSizeA(hs, FLT_MAX, 0.f, heading).x;
                dl->AddText(hf, hs, ImVec2(o.x, std::round(rowMid - hs * 0.5f)), kHeadingGold, heading);
                float hx = o.x + hw + 14.f;
                dl->AddLine(ImVec2(hx, rowMid - lineH * 0.5f), ImVec2(hx, rowMid + lineH * 0.5f), look::PanelLine);
                hx += 14.f;
                const std::string observed = std::format("{} observed", nSets);
                dl->AddText(ImVec2(hx, std::round(rowMid - lineH * 0.5f)), look::Meta, observed.c_str());
                hx += ImGui::CalcTextSize(observed.c_str()).x;
                // The (?) after it: HelpMarker measures the heading in the current font, so it is
                // handed an empty one at the right spot.
                HelpMarker(ImVec2(hx + 2.f, std::round(rowMid - lineH * 0.5f)), "", TipWeaponSets);

                // Segmented switches, the selected half filled.
                // The game's small pictures (texture_277156.dds, 256 x 128) and the Battle Ledger's
                // "damage taken" armour, on this window's device.
                const std::filesystem::path texDir = TexturesDir();
                ImTextureID uiSheet = texDir.empty() ? nullptr : ArtFromPath(dev, texDir / "Toolbar" / "texture_277156.dds");
                ImTextureID dmgInArt = texDir.empty() ? nullptr : ArtFromPath(dev, texDir / "Match library" / "Dmg_In-removebg-preview.png");
                ImTextureID playheadArt = texDir.empty() ? nullptr : ArtFromPath(dev, texDir / "Toolbar" / "videotimeline.png");
                constexpr float kSegPic = 16.f;
                auto segWidth = [&](const char* a, const char* b) {
                    return ImGui::CalcTextSize(a).x + ImGui::CalcTextSize(b).x + 4.f * 14.f + 2.f * (kSegPic + 6.f);
                };
                auto segmented = [&](const char* id, ImVec2 at, const char* a, const char* b, bool& second,
                                     const char* tipA, const char* tipB, bool coloured = false) {
                    const float picW = kSegPic + 6.f;
                    const float wa = ImGui::CalcTextSize(a).x + 28.f + picW, wb = ImGui::CalcTextSize(b).x + 28.f + picW;
                    dl->AddRectFilled(at, ImVec2(at.x + wa + wb, at.y + segH), look::BtnOff, 4.f);
                    dl->AddRect(at, ImVec2(at.x + wa + wb, at.y + segH), look::BtnOffLine, 4.f);
                    ImGui::PushID(id);
                    for (int s = 0; s < 2; ++s)
                    {
                        const ImVec2 s0(s == 0 ? at.x : at.x + wa, at.y);
                        const float sw = s == 0 ? wa : wb;
                        const bool on = (s == 1) == second;
                        ImGui::SetCursorScreenPos(s0);
                        ImGui::PushID(s);
                        if (ImGui::InvisibleButton("##seg", ImVec2(sw, segH))) second = (s == 1);
                        const bool hov = ImGui::IsItemHovered();
                        ImGui::PopID();
                        if (hov) ImGui::SetTooltip("%s", s == 0 ? tipA : tipB);
                        // On the sort switch each half keeps its own colour, lit or not: gold for the
                        // time, red for the damage, the colours of the bars under it.
                        const bool redHalf = coloured && s == 1;
                        if (on)
                        {
                            dl->AddRectFilled(s0, ImVec2(s0.x + sw, s0.y + segH), redHalf ? look::Hex(0x5a302c) : look::BtnOn, 4.f);
                            dl->AddRect(s0, ImVec2(s0.x + sw, s0.y + segH), redHalf ? look::Hex(0xde8178, 0xa0) : look::BtnOnLine, 4.f);
                        }
                        else if (hov)
                            dl->AddRectFilled(s0, ImVec2(s0.x + sw, s0.y + segH), look::Hex(0xffffff, 0x0c), 4.f);
                        const char* word = s == 0 ? a : b;
                        // The clock for the time (lit at x 4..19, at rest at x 28..43, y 75..90), the
                        // ledger's armour for the damage taken.
                        {
                            const ImVec2 p0(s0.x + 12.f, std::round(s0.y + (segH - kSegPic) * 0.5f));
                            const ImVec2 p1(p0.x + kSegPic, p0.y + kSegPic);
                            if (s == 0 && uiSheet)
                                dl->AddImage(uiSheet, p0, p1, ImVec2((on ? 4.f : 28.f) / 256.f, 75.f / 128.f),
                                             ImVec2((on ? 19.f : 43.f) / 256.f, 90.f / 128.f));
                            else if (s == 1 && dmgInArt)
                                dl->AddImage(dmgInArt, ImVec2(p0.x + 1.f, p0.y), ImVec2(p1.x - 1.f, p1.y), ImVec2(0.f, 0.f),
                                             ImVec2(1.f, 1.f), on ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 140));
                        }
                        dl->AddText(ImVec2(s0.x + 14.f + picW, std::round(s0.y + (segH - lineH) * 0.5f)),
                                    !coloured ? (on ? look::BtnOnText : look::BtnOffText)
                                              : redHalf ? (on ? look::Hex(0xf6c9c2) : look::Hex(0xc98a82))
                                                        : (on ? look::Hex(0xf2dfa8) : look::Hex(0xbfa66a)),
                                    word);
                    }
                    ImGui::PopID();
                };

                // The scope: two picture cells. A timeline with its playhead (videotimeline.png, 68 x 68,
                // the bar and marker at x 8..60, y 11..51): the table stops at the playhead. The game's
                // book (lit at x 98..119, at rest at x 122..143, y 73..95): the whole match, the default.
                const float scopeCell = segH + 8.f;
                const float scopeW = scopeCell * 2.f;
                {
                    const ImVec2 at(right - scopeW, headY);
                    dl->AddRectFilled(at, ImVec2(right, headY + segH), look::BtnOff, 4.f);
                    dl->AddRect(at, ImVec2(right, headY + segH), look::BtnOffLine, 4.f);
                    ImGui::PushID("##weapon_scope");
                    for (int c = 0; c < 2; ++c)
                    {
                        const ImVec2 c0(at.x + scopeCell * c, headY), c1(c0.x + scopeCell, headY + segH);
                        const bool on = (c == 1) == panel.weaponsWholeMatch;
                        ImGui::SetCursorScreenPos(c0);
                        ImGui::PushID(c);
                        if (ImGui::InvisibleButton("##cell", ImVec2(scopeCell, segH))) panel.weaponsWholeMatch = (c == 1);
                        const bool hov = ImGui::IsItemHovered();
                        ImGui::PopID();
                        if (on)
                        {
                            dl->AddRectFilled(c0, c1, look::BtnOn, 4.f);
                            dl->AddRect(c0, c1, look::BtnOnLine, 4.f);
                        }
                        else if (hov)
                            dl->AddRectFilled(c0, c1, look::Hex(0xffffff, 0x0c), 4.f);
                        const ImVec2 mid((c0.x + c1.x) * 0.5f, (c0.y + c1.y) * 0.5f);
                        if (c == 0 && playheadArt)
                            dl->AddImage(playheadArt, ImVec2(std::round(mid.x - 11.f), std::round(mid.y - 8.5f)),
                                         ImVec2(std::round(mid.x - 11.f) + 22.f, std::round(mid.y - 8.5f) + 17.f),
                                         ImVec2(8.f / 68.f, 11.f / 68.f), ImVec2(60.f / 68.f, 51.f / 68.f),
                                         on ? IM_COL32_WHITE : IM_COL32(255, 255, 255, 130));
                        else if (c == 1 && uiSheet)
                            dl->AddImage(uiSheet, ImVec2(std::round(mid.x - 8.f), std::round(mid.y - 8.5f)),
                                         ImVec2(std::round(mid.x - 8.f) + 16.f, std::round(mid.y - 8.5f) + 17.f),
                                         ImVec2((on ? 98.f : 122.f) / 256.f, 73.f / 128.f),
                                         ImVec2((on ? 119.f : 143.f) / 256.f, 95.f / 128.f));
                        if (hov)
                            ImGui::SetTooltip("%s", c == 0 ? "Until now: count from the match start up to the playhead"
                                                           : "Whole match");
                    }
                    ImGui::PopID();
                }
                const float sortW = segWidth("Time equipped", "Damage taken");
                segmented("##weapon_sort", ImVec2(right - scopeW - 10.f - sortW, headY), "Time equipped",
                          "Damage taken", panel.weaponsByDamage, "Longest held first",
                          "Most damage taken while held first", true);
            }

            // Columns, shared by the header line and the rows. Room is kept for the rows' scrollbar
            // whether it shows or not, so the two always line up.
            constexpr float kRowH = 36.f;
            constexpr float kWCell = 30.f;
            const float listW = W;
            const float valueRight = o.x + listW - 22.f;
            const float barX = o.x + listW * 0.52f;
            const float barW = listW * 0.20f;
            const float pctRight = barX + barW + 64.f;
            const float durRight = valueRight - 96.f;    // the duration beside the damage, on that tab

            const float colHeadY = headY + segH + 12.f;
            dl->AddText(ImVec2(o.x + 10.f, colHeadY), look::Labels, "Weapons");
            // Over the rows' picture slots (the same widths the rows use): the swaps, then - past the
            // skull's slot - the skills.
            {
                const float tagX0 = o.x + 10.f + kWCell * 2.f + 6.f + 16.f;
                const float swapSlotW = 15.f + 4.f + ImGui::CalcTextSize("000").x + 12.f;
                const float deathSlotW = 16.f + 4.f + ImGui::CalcTextSize("00").x + 12.f;
                const float skillsX = tagX0 + swapSlotW + deathSlotW;
                if (tagX0 + ImGui::CalcTextSize("Swap").x < barX - 10.f)
                    dl->AddText(ImVec2(tagX0, colHeadY), look::Labels, "Swap");
                if (skillsX + ImGui::CalcTextSize("Skill used").x < barX - 10.f)
                    dl->AddText(ImVec2(skillsX, colHeadY), look::Labels, "Skill used");
            }
            dl->AddText(ImVec2(barX, colHeadY), byDamage ? look::Hex(0xc98a82) : look::Hex(0xbfa66a),
                        byDamage ? "Damage taken" : "Time equipped");
            {
                const char* valueHead = byDamage ? "Damage" : "Duration";
                dl->AddText(ImVec2(valueRight - ImGui::CalcTextSize(valueHead).x, colHeadY), look::Labels, valueHead);
                if (byDamage && durRight - ImGui::CalcTextSize("Time").x > pctRight + 16.f)
                    dl->AddText(ImVec2(durRight - ImGui::CalcTextSize("Time").x, colHeadY), look::Labels, "Time");
            }
            const float listTop = colHeadY + lineH + 8.f;

            // Order: longest held, or most damage taken while held; BuildWeaponSets' order on a tie.
            std::vector<int> order((size_t)nSets);
            for (int k = 0; k < nSets; ++k) order[(size_t)k] = k;
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                return byDamage ? setDamage[(size_t)a] > setDamage[(size_t)b] : setTime[(size_t)a] > setTime[(size_t)b];
            });

            // As many rows as the sheet has room for under the heading, footer included (two at the
            // least): a window pulled taller shows every set, and only what does not fit scrolls.
            const float footerH = 4.f + 10.f + lineH + 10.f;
            const float sheetBottom = ImGui::GetWindowPos().y + ImGui::GetWindowContentRegionMax().y;
            const float roomRows = (sheetBottom - (listTop + ImGui::GetScrollY()) - footerH) / kRowH;
            const int visible = std::max(1, std::min(nSets, std::max(2, (int)std::floor(roomRows))));
            ImGui::SetCursorScreenPos(ImVec2(o.x, listTop));
            ImGui::BeginChild("##weapon_rows", ImVec2(listW, visible * kRowH), ImGuiChildFlags_None, 0);
            {
                ImDrawList* rdl = ImGui::GetWindowDrawList();
                const float x0 = ImGui::GetCursorScreenPos().x;
                const float y0 = ImGui::GetCursorScreenPos().y;
                if (nSets == 0)
                {
                    rdl->AddText(ImVec2(x0 + 10.f, y0 + (kRowH - lineH) * 0.5f), look::Labels,
                                 "No weapon set was recorded for this player.");
                }
                for (int r = 0; r < nSets; ++r)
                {
                    const int k = order[(size_t)r];
                    const WeaponSetEntry& ws = sets[(size_t)k];
                    const float ry = y0 + r * kRowH;
                    const bool active = k == heldNow;
                    const ImVec2 r0(x0, ry), r1(x0 + listW - 12.f, ry + kRowH);

                    if (active)
                    {
                        rdl->AddRectFilledMultiColor(r0, r1, look::SelA, look::SelB, look::SelB, look::SelA);
                        rdl->AddRectFilled(r0, ImVec2(r0.x + 3.f, r1.y), look::SelAccent);
                    }
                    rdl->AddLine(ImVec2(r0.x, r1.y - 0.5f), ImVec2(r1.x, r1.y - 0.5f), look::RowRule);

                    // One weapon set, with its mods spelled out in the tooltip on each cell. A bundle
                    // is read at the moment its set was first seen: the server reuses item ids, and
                    // the id's newest record can be a different bundle.
                    const bool isBundle = (ws.bundleType != BundleType::Unknown);
                    const Equipment::ItemDef* main = isBundle ? equipment.FindByAgentItemId(ws.mainId, ws.firstSeen)
                                                              : equipment.FindByAgentItemId(ws.mainId);
                    const Equipment::ItemDef* off  = equipment.FindByAgentItemId(ws.offId);
                    ImTextureID bundleIcon = isBundle ? WeaponSetBundleIcon(dev, ws.bundleType, ard->teamId) : nullptr;

                    const float cellY = ry + (kRowH - kWCell) * 0.5f;
                    ImGui::PushID(1000 + k);
                    drawCell(rdl, ImVec2(x0 + 10.f, cellY), kWCell, main, "no weapon", "Main hand", -1.f, bundleIcon);
                    if (ws.offId != 0)
                        drawCell(rdl, ImVec2(x0 + 10.f + kWCell + 6.f, cellY), kWCell, off, "no offhand", "Off hand");
                    ImGui::PopID();

                    const float textY = std::round(ry + (kRowH - lineH) * 0.5f);
                    const float nameX0 = x0 + 10.f + kWCell * 2.f + 6.f + 16.f;
                    // Beside the cells, as far as the column has room, in pictures (the cells say what
                    // the set is, so it carries no name): how many times it
                    // was taken in hand (the two arrows), deaths holding it (the combat log's skull),
                    // and the three skills he used most with it, each with its count.
                    // Each in a slot of fixed width, so the skulls and the skill icons stand in columns
                    // down the list: the swap and death slots are kept even when a row has neither.
                    struct Tag { int kind; int value; int skill; std::string text; float iconW; float x; float w; };
                    std::vector<Tag> tags;
                    const float digit3 = ImGui::CalcTextSize("000").x;
                    float slotX = 0.f;
                    auto addSlot = [&](int kind, int value, int skill, float iconW, float numberW) {
                        const float slotW = iconW + 4.f + numberW + 12.f;
                        if (value > 0) tags.push_back({ kind, value, skill, std::to_string(value), iconW, slotX, slotW });
                        slotX += slotW;
                    };
                    addSlot(0, setSwaps[(size_t)k], 0, 15.f, digit3);
                    addSlot(1, setDeaths[(size_t)k], 0, 16.f, ImGui::CalcTextSize("00").x);
                    {
                        std::vector<std::pair<int, int>> top(setSkills[(size_t)k].begin(), setSkills[(size_t)k].end());
                        std::stable_sort(top.begin(), top.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
                        for (size_t ti = 0; ti < top.size() && ti < 3; ++ti) addSlot(2, top[ti].second, top[ti].first, 20.f, digit3);
                    }
                    const float tagRoom = barX - 20.f - nameX0;
                    while (!tags.empty() && tags.back().x + tags.back().w - 12.f > tagRoom) tags.pop_back();
                    {
                        const float midY = ry + kRowH * 0.5f;
                        int tagIndex = 0;
                        for (const Tag& tag : tags)
                        {
                            const ImVec2 i0(nameX0 + tag.x, std::round(midY - tag.iconW * 0.5f));
                            const ImVec2 i1(i0.x + tag.iconW, i0.y + tag.iconW);
                            ImU32 numberColour = look::Labels;
                            if (tag.kind == 0)
                            {
                                // The game's own two arrows (ui_template_actions.png, 128 x 64: at rest at
                                // x 26..45, y 25..45).
                                const std::filesystem::path sheet = TexturesDir().empty() ? std::filesystem::path()
                                    : TexturesDir() / "Toolbar" / "ui_template_actions.png";
                                if (ImTextureID arrows = sheet.empty() ? nullptr : ArtFromPath(dev, sheet))
                                    rdl->AddImage(arrows, i0, i1, ImVec2(26.f / 128.f, 25.f / 64.f), ImVec2(45.f / 128.f, 45.f / 64.f));
                            }
                            else if (tag.kind == 1)
                            {
                                numberColour = look::Hex(0xde8178);
                                // The game's own skull (texture_9131.dds, 128 x 32 in 16 px cells: the sixth).
                                if (ImTextureID sheet = TexturesDir().empty() ? nullptr
                                        : ArtFromPath(dev, TexturesDir() / "DDS" / "texture_9131.dds"))
                                    rdl->AddImage(sheet, i0, i1, ImVec2(80.f / 128.f, 0.f), ImVec2(96.f / 128.f, 16.f / 32.f));
                            }
                            else
                            {
                                rdl->AddRectFilled(i0, i1, look::CellBg, 2.f);
                                if (ImTextureID icon = SkillIcon(dev, tag.skill)) rdl->AddImage(icon, i0, i1);
                                rdl->AddRect(i0, i1, look::CellLine, 2.f);
                            }
                            rdl->AddText(ImVec2(i1.x + 4.f, textY), numberColour, tag.text.c_str());

                            ImGui::PushID(5000 + k * 8 + tagIndex++);
                            ImGui::SetCursorScreenPos(ImVec2(i0.x, ry + 4.f));
                            ImGui::InvisibleButton("##tag", ImVec2(tag.w - 8.f, kRowH - 8.f));
                            if (ImGui::IsItemHovered())
                            {
                                if (tag.kind == 0)      ImGui::SetTooltip("Number of swaps: %d", tag.value);
                                else if (tag.kind == 1) ImGui::SetTooltip("Died holding it %d time%s", tag.value, tag.value == 1 ? "" : "s");
                                else                    DrawGameSkillTooltip(tag.skill, ard->agent_id, nullptr, -1.f, true);
                            }
                            ImGui::PopID();
                        }
                    }

                    // The bar: its share of the counted time, or of the damage taken.
                    const double share = byDamage ? (totalDamage > 0 ? (double)setDamage[(size_t)k] / (double)totalDamage : 0.0)
                                                  : (totalTime > 0.f ? (double)setTime[(size_t)k] / (double)totalTime : 0.0);
                    const float by0 = ry + kRowH * 0.5f - 5.f, by1 = ry + kRowH * 0.5f + 5.f;
                    rdl->AddRectFilled(ImVec2(barX, by0), ImVec2(barX + barW, by1), look::Track, 2.f);
                    if (share > 0.0)
                        rdl->AddRectFilled(ImVec2(barX, by0), ImVec2(barX + std::max(2.f, barW * (float)share), by1),
                                           byDamage ? (active ? look::Hex(0xe08a80) : look::Hex(0xc9766c))
                                                    : (active ? look::FillActive : look::Fill), 2.f);

                    const std::string pct = Percent(share);
                    rdl->AddText(ImVec2(pctRight - ImGui::CalcTextSize(pct.c_str()).x, textY), look::Title, pct.c_str());
                    const std::string dur = ShortClock(setTime[(size_t)k]);
                    if (byDamage)
                    {
                        const std::string dmg = (wtl.ledgerState & 1) ? GroupThousands(setDamage[(size_t)k]) : std::string("-");
                        rdl->AddText(ImVec2(valueRight - ImGui::CalcTextSize(dmg.c_str()).x, textY), look::Title, dmg.c_str());
                        const float durW = ImGui::CalcTextSize(dur.c_str()).x;
                        if (durRight - durW > pctRight + 16.f)
                            rdl->AddText(ImVec2(durRight - durW, textY), look::Labels, dur.c_str());
                    }
                    else
                        rdl->AddText(ImVec2(valueRight - ImGui::CalcTextSize(dur.c_str()).x, textY), look::Title, dur.c_str());
                }
                ImGui::SetCursorScreenPos(ImVec2(x0, y0 + std::max(1, nSets) * kRowH));
                ImGui::Dummy(ImVec2(1.f, 0.f));
            }
            ImGui::EndChild();

            // The footer: how much of the list shows, what no set accounts for, what was counted.
            const float footRule = listTop + visible * kRowH + 4.f;
            dl->AddLine(ImVec2(o.x, footRule), ImVec2(right, footRule), look::RowRule);
            const float footY = footRule + 10.f;
            {
                const std::string showing = std::format("Showing {} of {} combinations", nSets ? visible : 0, nSets);
                dl->AddText(ImVec2(o.x + 10.f, footY), look::Meta, showing.c_str());

                std::string counted;
                if (scopeEnd < m_displayTimeOffset)
                    counted = "The match has not started";
                else if (panel.weaponsWholeMatch)
                    counted = horizon < m_replayCtx.maxReplayTime ? std::format("Up to {} (spoiler-free)", MatchClock(scopeEnd - m_displayTimeOffset))
                                                                 : std::string("Whole match");
                else
                    counted = std::format("{} up to {}", byDamage ? "Damage taken" : "Time equipped",
                                          MatchClock(scopeEnd - m_displayTimeOffset));
                const float cw = ImGui::CalcTextSize(counted.c_str()).x;
                const ImVec2 cpos(right - cw, footY);
                dl->AddText(cpos, look::Meta, counted.c_str());
                if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(cpos, ImVec2(right, footY + lineH)))
                    ImGui::SetTooltip(
                        "Counted from the match start, while he was alive.\n"
                        "A stretch of more than %.0f s with no snapshot is not counted.\n"
                        "Damage taken is the Statistics page's: every hit on him from foes and the map,\n"
                        "degeneration included, his own sacrifices apart. Each hit goes to the set in his\n"
                        "hands at that moment.",
                        kHeldGapCap);

                const std::string unknown = byDamage
                    ? std::format("Unknown equipment: {}  \xC2\xB7  {} damage",
                                  Percent(totalDamage > 0 ? (double)unknownDamage / (double)totalDamage : 0.0),
                                  GroupThousands(unknownDamage))
                    : std::format("Unknown equipment: {}  \xC2\xB7  {}",
                                  Percent(totalTime > 0.f ? unknownTime / totalTime : 0.0), ShortClock(unknownTime));
                const float uw = ImGui::CalcTextSize(unknown.c_str()).x;
                const float ux = std::round((o.x + right) * 0.5f - uw * 0.5f);
                dl->AddText(ImVec2(ux, footY), look::Meta, unknown.c_str());
                dl->AddLine(ImVec2(right - cw - 18.f, footY), ImVec2(right - cw - 18.f, footY + lineH), look::PanelLine);
                if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2(ux, footY), ImVec2(ux + uw, footY + lineH)))
                    ImGui::SetTooltip("Empty hands, or a weapon pair held too briefly to count as a set\n"
                                      "(fewer than three snapshots in a row).");
            }

            // Reserve what was drawn, so the sheet scrolls to its content rather than clipping it.
            ImGui::SetCursorScreenPos(ImVec2(o.x, footY + lineH + 10.f));
            ImGui::Dummy(ImVec2(W, 1.f));
        }
        ImGui::EndChild();

        ImGui::End();
        ImGui::PopStyleVar(kVars);
        ImGui::PopStyleColor(kColours);
    }

    // Closing a panel drops it, so the vector holds only live ones and the ids stay unique.
    std::erase_if(m_characterPanels, [](const CharacterPanelInstance& c) { return !c.open; });
}

// ---------------------------------------------------------------------------
// DEV TOOL: GWO_CHARACTER_SHOT=<folder>[|<match seconds>[|<party slot>]] with GWO_ATTR_BATCH=<list of
// match folders>. Each replay window opens off every monitor at 1600x900, waits for the match's
// intro to pass, puts the playhead at that point of the match (default 3:20), opens a character
// panel on the player in that party slot (default: the blue team's first) and pictures it:
// character_panel.png (time equipped, up to the playhead), then character_panel_damage.png (damage
// taken, whole match). No input is ever sent.
// ---------------------------------------------------------------------------

void ReplayWindow::ProcessCharacterShot()
{
    if (s_characterShotDir.empty() || m_characterShotStage >= 99 || m_liveMode) return;
    if (m_loadingPhase != LoadingPhase::Ready) return;

    const double now = ImGui::GetTime();
    auto shoot = [&](const char* name) {
        m_characterShotPath = s_characterShotDir / name;
        m_characterShotPending = true;
    };
    auto panel = [&]() -> CharacterPanelInstance* {
        for (CharacterPanelInstance& c : m_characterPanels)
            if (c.uid == m_characterShotUid) return &c;
        return nullptr;
    };

    if (m_characterShotStage == 0)
    {
        m_characterShotAt = now + 9.0;   // the match plays: its intro card is gone by then
        m_characterShotStage = 1;
        return;
    }
    if (now < m_characterShotAt) return;

    switch (m_characterShotStage)
    {
    case 1:
    {
        m_replayCtx.isPlaying = false;
        m_debugTimeline = std::clamp(m_displayTimeOffset + s_characterShotAt, 0.f,
                                     std::max(1.f, m_replayCtx.maxReplayTime));
        int agent = -1;
        for (const auto* ids : { &m_team1PlayerIds, &m_team2PlayerIds })
            for (int id : *ids)
                if (auto it = m_replayCtx.agents.find(id);
                    agent < 0 && it != m_replayCtx.agents.end() && it->second.playerNumber == s_characterShotSlot)
                    agent = id;
        OpenCharacterPanel(agent);
        m_characterShotUid = m_characterPanels.back().uid;
        m_characterShotAt = now + 1.0;
        m_characterShotStage = 2;
        return;
    }
    case 2:
    {
        const std::string id = std::format("###char_panel_{}", m_characterShotUid);
        ImGui::SetWindowPos(id.c_str(), ImVec2(16.f, 16.f));
        ImGui::SetWindowSize(id.c_str(), ImVec2(1220.f, 868.f));
        m_characterShotAt = now + 5.0;   // the portrait renders, the textures arrive
        m_characterShotStage = 3;
        return;
    }
    case 3:
        shoot("character_panel.png");
        m_characterShotAt = now + 0.5;
        m_characterShotStage = 4;
        return;
    case 4:
        if (CharacterPanelInstance* c = panel())
        {
            c->weaponsByDamage = true;
            c->weaponsWholeMatch = true;
        }
        m_characterShotAt = now + 1.0;
        m_characterShotStage = 5;
        return;
    case 5:
        shoot("character_panel_damage.png");
        m_characterShotAt = now + 0.5;
        m_characterShotStage = 6;
        return;
    default:
        m_characterShotStage = 99;
        RunLog::Line("character-shot: pictured '%s'", m_matchMeta.folder_name.c_str());
        return;
    }
}

void ReplayWindow::SaveCharacterShot()
{
    m_characterShotPending = false;
    DirectX::ScratchImage img;
    if (FAILED(DirectX::CaptureTexture(m_deviceResources->GetD3DDevice(), m_deviceResources->GetD3DDeviceContext(),
                                       m_deviceResources->GetRenderTarget(), img)))
        return;
    DirectX::SaveToWICFile(*img.GetImage(0, 0, 0), DirectX::WIC_FLAGS_NONE,
                           DirectX::GetWICCodec(DirectX::WIC_CODEC_PNG), m_characterShotPath.c_str());
    RunLog::Line("character-shot: picture '%s'", m_characterShotPath.string().c_str());
}
