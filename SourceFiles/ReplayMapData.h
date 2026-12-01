#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <filesystem>
#include <vector>
#include <span>
#include <unordered_map>
#include <atomic>
#include <mutex>

#include "EquipmentData.h"

// map_id (from match metadata infos.json) -> FFNA file ID inside gw.dat
// Isle of Wurms (metadata map_id 532 / 534): South Health Shrine capture radius (game units).
inline constexpr float kWurmsShrineCaptureRadius = 1010.f;

// Holding the South Health Shrine grants the whole team this much maximum health, wherever its
// members are standing. Isle of Wurms only.
inline constexpr int kWurmsShrineHealthBonus = 120;

// The client's skill for that bonus (GWCA Southern_Health_Shrine_Bonus; Gw.exe skill table: type 5,
// icons DAT 232061 64x64 / 384519 128x128). Its icon is Textures/Skill_Icons/[1669] - ..., from 384519.
inline constexpr int kSouthernHealthShrineBonusSkillId = 1669;

inline bool IsIsleOfWurmsMap(int metadataMapId)
{
    return metadataMapId == 532 || metadataMapId == 534;
}

inline uint32_t GetDatMapId(int metadataMapId)
{
    switch (metadataMapId)
    {
    case 171: return 0x1F1FC;  // Warrior's Isle
    case 172: return 0x1F208;  // Hunter's Isle
    case 173: return 0x1F22C;  // Wizard's Isle
    case 167: return 0x1F24D;  // Burning Isle
    case 170: return 0x1F265;  // Frozen Isle
    case 174: return 0x1F268;  // Nomad's Isle
    case 168: return 0x1F27A;  // Druid's Isle
    case 175: return 0x1F29B;  // Isle of the Dead
    case 358: return 0x28784;  // Isle of Meditation
    case 355: return 0x2661F;  // Isle of Weeping Stone
    case 356: return 0x26625;  // Isle of Jade
    case 357: return 0x28736;  // Imperial Isle
    case 533: return 0x33056;  // Uncharted Isle
    case 534: return 0x3321C;  // Isle of Wurms
    case 541: return 0x3314E;  // Corrupted Isle
    case 542: return 0x334A2;  // Isle of Solitude
    case 2:   return 0x2FED;   // DEV Test Arena (the Trials sandbox, maps_constant_data.h)
    default:  return 0;
    }
}

enum class AgentType : uint8_t { Unknown, Player, NPC, Gadget, Flag, Spirit, Item, ObeliskFlagStand };

inline const char* AgentTypeName(AgentType t)
{
    switch (t) {
    case AgentType::Player:            return "Player";
    case AgentType::NPC:               return "NPC";
    case AgentType::Gadget:            return "Gadget";
    case AgentType::Flag:              return "Flag";
    case AgentType::Spirit:            return "Spirit";
    case AgentType::Item:              return "Item";
    case AgentType::ObeliskFlagStand:  return "Obelisk Flag Stand";
    default:                           return "Unknown";
    }
}

// Per-map flag item_id pairs. Returns true if the given item_id is a flag
// on the specified map. Flags must never be interpolated — they snap to
// their exact recorded snapshot positions.
inline bool IsFlagItemId(int mapId, uint32_t itemId)
{
    if (itemId == 0) return false;
    switch (mapId) {
    case 167: return itemId == 57 || itemId == 58;   // Burning Isle
    case 168: return itemId == 45 || itemId == 46;   // Druid's Isle
    case 170: return itemId == 49 || itemId == 50;   // Frozen Isle
    case 171: return itemId == 67 || itemId == 68;   // Warrior's Isle
    case 174: return itemId == 45 || itemId == 46;   // Nomad's Isle
    case 175: return itemId == 45 || itemId == 46;   // Isle of the Dead
    case 355: return itemId == 61 || itemId == 62;   // Isle of Weeping Stone
    case 356: return itemId == 61 || itemId == 62;   // Isle of Jade
    case 357: return itemId == 65 || itemId == 66;   // Imperial Isle
    case 358: return itemId == 61 || itemId == 62;   // Isle of Meditation
    case 533: return itemId == 69 || itemId == 70;   // Uncharted Isle
    case 534: return itemId == 61 || itemId == 62;   // Isle of Wurms
    case 541: return itemId == 73 || itemId == 74;   // Corrupted Isle
    case 542: return itemId == 61 || itemId == 62;   // Isle of Solitude
    default:  return false;
    }
}

// ---------------------------------------------------------------------------
// Ritualist spirit lookup: model_id → { skill_id, display_name }
// ---------------------------------------------------------------------------

struct SpiritInfo
{
    int         skillId;
    const char* name;
};

inline const SpiritInfo* LookupSpirit(uint32_t modelId)
{
    static const struct { uint32_t modelId; SpiritInfo info; } table[] = {
        { 4275, { 3005, "Spirit of Union" } },
        { 4279, { 3020, "Spirit of Wanderlust" } },
        { 4264, { 3006, "Spirit of Shadowsong" } },
        { 4265, { 3007, "Spirit of Pain" } },
        { 4274, { 3016, "Spirit of Shelter" } },
        { 4273, { 3015, "Spirit of Earthbind" } },
        { 4267, { 3009, "Spirit of Soothing" } },
        { 5770, { 3025, "Spirit of Recovery" } },
        { 4271, { 3013, "Spirit of Recuperation" } },
        { 5904, { 3099, "Spirit of Rejuvenation" } },
        { 4269, { 3012, "Spirit of Life" } },
        { 4270, { 3011, "Spirit of Preservation" } },
        { 4277, { 3018, "Spirit of Restoration" } },
        { 4272, { 3014, "Spirit of Dissonance" } },
        { 4268, { 3010, "Spirit of Displacement" } },
        { 4276, { 3017, "Spirit of Disenchantment" } },
        { 5771, { 3023, "Spirit of Anguish" } },
        { 4289, { 997,  "Spirit of Famine" } },
        { 2937, { 475,  "Spirit of Quickening Zephyr" } },
        { 2938, { 476,  "Spirit of Nature's Renewal" } },
        { 2939, { 477,  "Spirit of Muddy Terrain" } },
        { 2927, { 464,  "Spirit of Edge of Extinction" } },
        { 2929, { 467,  "Spirit of Fertile Season" } },
        { 5767, { 1472, "Spirit of Toxicity" } },
        { 2936, { 474,  "Spirit of Energizing Wind" } },
        { 4266, { 3008, "Spirit of Destruction" } },
        { 5773, { 3022, "Spirit of Gaze of Fury" } },
        { 5905, { 3038, "Spirit of Agony" } },
        { 4278, { 3019, "Spirit of Bloodsong" } },
        { 5766, { 1730, "Spirit of Infuriating Heat" } },
        { 4286, { 1213, "Spirit of Tranquility" } },
        { 2932, { 470,  "Spirit of Predatory Season" } },
        { 2934, { 472,  "Spirit of Favorable Winds" } },
        { 2931, { 469,  "Spirit of Primal Echoes" } },
        { 4283, { 961,  "Spirit of Lacerate" } },
        { 2925, { 462,  "Spirit of Winter" } },
        { 2926, { 463,  "Spirit of Winnowing" } },
        { 2928, { 465,  "Spirit of Greater Conflagration" } },
        { 4288, { 466,  "Spirit of Conflagration" } },
        { 2930, { 468,  "Spirit of Symbiosis" } },
        { 2933, { 471,  "Spirit of Frozen Soil" } },
        { 4285, { 870,  "Spirit of Pestilence" } },
        { 4290, { 947,  "Spirit of Brambles" } },
        { 5769, { 1473, "Spirit of Quicksand" } },
        { 5768, { 1725, "Spirit of Roaring Winds" } },
        { 4287, { 1212, "Spirit of Equinox" } },
    };
    for (auto& e : table)
        if (e.modelId == modelId) return &e.info;
    return nullptr;
}

// ---------------------------------------------------------------------------
// Spirit overwrite distance (game units). If two spirits of the same
// model_id and team are within this distance, the older one is destroyed.
//
// Ranger Nature Rituals:  overwrite within 3500 units
// Ritualist Binding Rituals: overwrite within 2512 units
// ---------------------------------------------------------------------------

inline float GetSpiritOverwriteDist(uint32_t modelId)
{
    switch (modelId) {
    // --- Ranger Nature Rituals ---
    case 2927: // Edge of Extinction
    case 2929: // Fertile Season
    case 2932: // Predatory Season
    case 2936: // Energizing Wind
    case 2937: // Quickening Zephyr
    case 2938: // Nature's Renewal
    case 2939: // Muddy Terrain
    case 4289: // Famine
    case 5767: // Toxicity
    case 5766: // Infuriating Heat
    case 4286: // Tranquility
    case 2934: // Favorable Winds
    case 2931: // Primal Echoes
    case 4283: // Lacerate
    case 2925: // Winter
    case 2926: // Winnowing
    case 2928: // Greater Conflagration
    case 4288: // Conflagration
    case 2930: // Symbiosis
    case 2933: // Frozen Soil
    case 4285: // Pestilence
    case 4290: // Brambles
    case 5769: // Quicksand
    case 5768: // Roaring Winds
    case 4287: // Equinox
        return 3500.f;

    // --- Ritualist Binding Rituals ---
    default:
        return 2512.f;
    }
}

// ---------------------------------------------------------------------------
// Spirit type classification: nature ritual vs binding ritual
// ---------------------------------------------------------------------------

inline bool IsNatureRitual(uint32_t modelId)
{
    switch (modelId) {
    case 2925: case 2926: case 2927: case 2928: case 2929: case 2930:
    case 2931: case 2932: case 2933: case 2934: case 2936: case 2937:
    case 2938: case 2939: case 4283: case 4285: case 4286: case 4287:
    case 4288: case 4289: case 4290: case 5766: case 5767: case 5768:
    case 5769:
        return true;
    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// Offensive binding ritual classification (attack/disrupt spirits)
// ---------------------------------------------------------------------------

inline bool IsOffensiveBindingRitual(uint32_t modelId)
{
    switch (modelId) {
    case 5905: // Agony
    case 5771: // Anguish
    case 4278: // Bloodsong
    case 4265: // Pain
    case 4279: // Wanderlust
    case 4264: // Shadowsong
    case 4266: // Destruction
    case 4272: // Dissonance
    case 4276: // Disenchantment
    case 5773: // Gaze of Fury
        return true;
    default:
        return false;
    }
}

// ---------------------------------------------------------------------------
// Agent model_id + type -> .dat file hash for 3D model lookup
// Returns 0 if no model is available for this agent.
// ---------------------------------------------------------------------------

// ---------------------------------------------------------------------------
// Player model variant tables — multiple models per profession+gender
// ---------------------------------------------------------------------------

// AN ENTRY HERE IS A SKELETON, NOT JUST A LOOK.
//
// The model picked here is what a recorded player is drawn as until their real character is
// composed - and then it stays on as the RIG that character is posed by. So an entry has to sit on
// the same skeleton the profession's armour binds to. A named NPC that happens to be, say, a
// Necromancer by story is not necessarily built on the Necromancer skeleton, and when it is not,
// the composed character rests correctly and deforms the moment it animates.
//
// Five entries were measured doing exactly that and are removed. Four of the five sat on the
// generic male Warrior skeleton, which is the shape of the mistake: a named NPC of some other
// profession that was simply built on the common rig.
//
//   Eve             (female Necromancer)   sat on the female Assassin/Ele/Paragon/Rit skeleton
//   Ghavin          (male Necromancer)     sat on the male Warrior skeleton
//   General Morgahn (male Paragon)         sat on the male Warrior skeleton
//   Alsacien        (male Dervish)         sat on the male Warrior skeleton
//   Argo            (male Elementalist)    sat on the male Warrior skeleton
//
// EVERY ENTRY BELOW HAS NOW BEEN MEASURED, not just the ones a match happened to draw: the audit
// under GWO_AUDIT_MODEL_POOLS loads all of them in one run and prints each one's skeleton. After
// the five removals every pool resolves to exactly ONE skeleton, and each of those matches the
// pair the profession's armour binds to. Skeletons are shared between professions - male Monk and
// Mesmer are one rig, male Paragon and Ritualist another, female Ranger and Warrior a third - so
// "two pools agree" is normal and only disagreement INSIDE a pool is the defect.
//
// Re-run the audit after changing this table. A mismatched character is refused rather than drawn
// wrong, so a mistake here costs that player their character, not the frame.
//
// Losing an entry costs variety, never correctness: for a composed player this model is only the
// rig, and for an uncomposed one it is one of several equally arbitrary look-alikes.
inline std::span<const uint32_t> GetPlayerModelVariants(int primaryProf, bool isFemale)
{
    // Female variants
    static constexpr uint32_t kWarF[]  = { 0x1FBC4, 0x3BD9E, 0x26C53, 0x22B54 };       // Devona, Timera, Zaishen Fighter, Adepte
    static constexpr uint32_t kRanF[]  = { 0x1FC35, 0x1C801, 0x2D2E2 };                 // Reyna, Lulu Xan, Aurora
    static constexpr uint32_t kMonF[]  = { 0x1C7EE, 0x1FC32, 0x2D22C };                    // Lina, Alesia, Sister Tai
    static constexpr uint32_t kNecF[]  = { 0x2D225 };                                   // Su. (Eve 0x1FB82 REMOVED: see the skeleton note below)
    static constexpr uint32_t kEleF[]  = { 0x1FBBF, 0x26C50, 0x1C835, 0x560D8, 0x2D126, 0x29997 }; // Cynn, Zaishen Mage, Luzy Fiera, Suzu, Danika, Blahks
    static constexpr uint32_t kMesF[]  = { 0x4C460, 0x3BD99 };                          // Gwen, (unnamed)
    static constexpr uint32_t kAssF[]  = { 0x3BC80, 0x2D15C, 0x2D37F };                 // Zenmai, Nika, Fuu Rin
    static constexpr uint32_t kRitF[]  = { 0x4C476, 0x2D1A3, 0x2D136 };                 // Xandra, Narcissia, Nuno
    static constexpr uint32_t kParF[]  = { 0x4C449, 0x3BCD0 };                          // Hayda, Kormir
    static constexpr uint32_t kDerF[]  = { 0x3BD6A };                                   // Melonni

    // Male variants
    static constexpr uint32_t kWarM[]  = { 0x1FC11, 0x2D2A4, 0x1C828, 0x2D341, 0x1FBCD, 0x22B45 }; // Stefan, Lukas, Duke Barradin, Seaguard Eli, Prince Rurik, Captain Miken
    static constexpr uint32_t kRanM[]  = { 0x1FBBA, 0x26C56 };                          // Aidan, Zaishen Archer
    static constexpr uint32_t kMonM[]  = { 0x26C4D };                                   // Zaishen Healer
    static constexpr uint32_t kNecM[]  = { 0x3BBC6 };                                   // Olias. (Ghavin 0x2D3D1 REMOVED: see the skeleton note below)
    static constexpr uint32_t kEleM[]  = { 0x1FC2F, 0x2D236 };                          // Orion, Headmaster Vhang. (Argo 0x2D155 REMOVED: see the skeleton note below)
    static constexpr uint32_t kMesM[]  = { 0x2D21E };                                   // Lo Sha
    static constexpr uint32_t kAssM[]  = { 0x2D217 };                                   // Panaku
    static constexpr uint32_t kRitM[]  = { 0x2D2F3, 0x2D2A9 };                          // Professor Gai, Aeson
    static constexpr uint32_t kParM[]  = { 0x3BD8E };                                   // Sogolon. (General Morgahn 0x3BCF7 REMOVED: see the skeleton note below)
    static constexpr uint32_t kDerM[]  = { 0x4C454 };                                   // Kahmu. (Alsacien 0x560E2 REMOVED: see the skeleton note below)

    // GW internal profession IDs: 1=W 2=R 3=Mo 4=N 5=Me 6=E 7=A 8=Rt 9=P 10=D
    if (isFemale) {
        switch (primaryProf) {
        case 1:  return kWarF;  case 2:  return kRanF;  case 3:  return kMonF;
        case 4:  return kNecF;  case 5:  return kMesF;  case 6:  return kEleF;
        case 7:  return kAssF;  case 8:  return kRitF;  case 9:  return kParF;
        case 10: return kDerF;
        default: return {};
        }
    } else {
        switch (primaryProf) {
        case 1:  return kWarM;  case 2:  return kRanM;  case 3:  return kMonM;
        case 4:  return kNecM;  case 5:  return kMesM;  case 6:  return kEleM;
        case 7:  return kAssM;  case 8:  return kRitM;  case 9:  return kParM;
        case 10: return kDerM;
        default: return {};
        }
    }
}

// ---------------------------------------------------------------------------
// Dervish avatar forms
//
// StoC/model_events.txt reports the model a player is wearing as an NPC model id
// (AgentLiving::transmog_npc_id), and 0 when they are back in their own skin. The five
// avatar forms sit in one contiguous block of .dat character models, five file numbers
// apart and in model-id order.
//
// Anything else - a costume, a tonic, any other transmog - returns 0 and keeps the base
// skin on screen, which is the honest answer for a model we have no file for.
// ---------------------------------------------------------------------------

inline uint32_t LookupAvatarFileHash(uint32_t avatarModelId)
{
    switch (avatarModelId) {
    case 7:  return 0x32AE0; // Avatar of Balthazar
    case 8:  return 0x32AE5; // Avatar of Dwayna
    case 9:  return 0x32AEA; // Avatar of Grenth
    case 10: return 0x32AEF; // Avatar of Lyssa
    case 11: return 0x32AF4; // Avatar of Melandru
    default: return 0;
    }
}

inline const char* AvatarFormName(uint32_t avatarModelId)
{
    switch (avatarModelId) {
    case 7:  return "Avatar of Balthazar";
    case 8:  return "Avatar of Dwayna";
    case 9:  return "Avatar of Grenth";
    case 10: return "Avatar of Lyssa";
    case 11: return "Avatar of Melandru";
    default: return "";
    }
}

// " [pool: Necromancer female]" for a model that is a stand-in, "" for anything else. Used by the
// pool audit so each skeleton line says which pool claimed the model - a model whose skeleton does
// not match the rest of its pool is the defect being looked for, and naming the pool is what makes
// the line readable without a second lookup.
inline std::string DescribePlayerModelPool(uint32_t fileHash)
{
    static constexpr const char* kProfNames[] = {
        "", "Warrior", "Ranger", "Monk", "Necromancer", "Mesmer",
        "Elementalist", "Assassin", "Ritualist", "Paragon", "Dervish"};
    for (int prof = 1; prof <= 10; prof++) {
        for (int sex = 0; sex < 2; sex++) {
            for (uint32_t candidate : GetPlayerModelVariants(prof, sex != 0)) {
                if (candidate != fileHash) continue;
                return std::string(" [pool: ") + kProfNames[prof] +
                    (sex != 0 ? " female]" : " male]");
            }
        }
    }
    return {};
}

// Which pool a stand-in came from, as numbers. The audit above establishes that every entry belongs
// to exactly ONE pool, so this is unambiguous. False for any model that is not a player stand-in.
inline bool PlayerModelPoolIdentity(uint32_t fileHash, int& profOut, int& sexOut)
{
    for (int prof = 1; prof <= 10; prof++) {
        for (int sex = 0; sex < 2; sex++) {
            for (uint32_t candidate : GetPlayerModelVariants(prof, sex != 0)) {
                if (candidate != fileHash) continue;
                profOut = prof;
                sexOut = sex;
                return true;
            }
        }
    }
    return false;
}

inline uint32_t LookupPlayerFileHash(int primaryProf, bool isFemale, int variantIndex = 0)
{
    auto variants = GetPlayerModelVariants(primaryProf, isFemale);
    if (variants.empty()) return 0;
    return variants[variantIndex % variants.size()];
}

// ---------------------------------------------------------------------------
// Ranger pets
//
// A pet arrives in the recording as an ordinary living NPC: agent_model_type 0x2000, its
// owner's team id, and a model id. That id says both which animal it is and which of the
// evolutions it reached, but the evolution is only a name - every Racing Beetle shares one
// .dat model - so the name is per model id and the model file is per species.
//
// Model ids and file numbers come from the game client; each file was confirmed to be the
// right creature by decoding its TEXFN textures (beetle carapace, moa feathers, spider,
// wolf pelt). A pet whose id is not listed stays an Unknown agent, which is the honest
// answer for a species we have no model for.
// ---------------------------------------------------------------------------

enum class PetEvolution : uint8_t { Hearty, Playful, Elder, Aggressive, Dire };

struct PetInfo
{
    uint32_t     modelId;
    const char*  name;       // what the party window shows
    uint32_t     fileHash;   // .dat model, shared by every evolution of the species
    PetEvolution evolution;  // decides its maximum health
};

// One row per model id the client can report. Everything about a pet is read from here, so a new
// species is one block of rows and nothing else.
inline constexpr PetInfo kPets[] = {
    { 940,  "Elder Racing Beetle",      0x442AB, PetEvolution::Elder      },
    { 941,  "Playful Racing Beetle",    0x442AB, PetEvolution::Playful    },
    { 946,  "Hearty Racing Beetle",     0x442AB, PetEvolution::Hearty     },
    { 947,  "Dire Racing Beetle",       0x442AB, PetEvolution::Dire       },
    { 950,  "Aggressive Racing Beetle", 0x442AB, PetEvolution::Aggressive },
    { 952,  "Dire Racing Beetle",       0x442AB, PetEvolution::Dire       },

    { 836,  "Elder Moa Bird",           0x4131,  PetEvolution::Elder      },
    { 838,  "Aggressive Moa Bird",      0x4131,  PetEvolution::Aggressive },
    { 840,  "Dire Moa Bird",            0x4131,  PetEvolution::Dire       },

    { 608,  "Playful Black Widow",      0x22B68, PetEvolution::Playful    },
    { 611,  "Dire Black Widow",         0x22B68, PetEvolution::Dire       },
    { 612,  "Elder Black Widow",        0x22B68, PetEvolution::Elder      },
    { 614,  "Aggressive Black Widow",   0x22B68, PetEvolution::Aggressive },
    { 615,  "Hearty Black Widow",       0x22B68, PetEvolution::Hearty     },

    { 1122, "Elder Wolf",               0x1FB89, PetEvolution::Elder      },
    { 1123, "Playful Wolf",             0x1FB89, PetEvolution::Playful    },
    { 1124, "Aggressive Wolf",          0x1FB89, PetEvolution::Aggressive },
    { 1128, "Hearty Wolf",              0x1FB89, PetEvolution::Hearty     },
    { 1129, "Dire Wolf",                0x1FB89, PetEvolution::Dire       },
};

inline const PetInfo* LookupPet(uint32_t modelId)
{
    for (const PetInfo& p : kPets)
        if (p.modelId == modelId) return &p;
    return nullptr;
}

inline const char* LookupPetName(uint32_t modelId)
{
    const PetInfo* p = LookupPet(modelId);
    return p ? p->name : nullptr;
}

inline uint32_t LookupPetFileHash(uint32_t modelId)
{
    const PetInfo* p = LookupPet(modelId);
    return p ? p->fileHash : 0;
}

inline bool IsPetModelId(uint32_t modelId) { return LookupPet(modelId) != nullptr; }

// Health the evolution adds to a pet's level health, the way a primary Dervish's +25 is added:
// Hearty 540, Playful 510, Elder 480, Aggressive 450, Dire 420 against the 480 every level 20
// creature starts from.
//
// Measured, not assumed. Damage packets are fractions of the target's maximum, so the maximum is
// whichever number turns them into whole health. Across three matches the packets aimed at a Dire
// pet fit 420 and nothing else (33/33, 19/19). After one of those pets died, its packets fit 348
// -- exactly 420 - 72, the same 15%-of-480 step a player's death penalty takes, rather than the
// 357 that 15% of the pet's own 420 would give. That is why the modifier goes on top of the level
// health and morale keeps applying to the level health underneath it.
inline int PetHealthModifier(PetEvolution e)
{
    switch (e) {
    case PetEvolution::Hearty:     return  60;
    case PetEvolution::Playful:    return  30;
    case PetEvolution::Elder:      return   0;
    case PetEvolution::Aggressive: return -30;
    case PetEvolution::Dire:       return -60;
    default:                       return   0;
    }
}

// ---------------------------------------------------------------------------
// Summoned minions
//
// A minion arrives the way a pet does: a living NPC on its master's team, identified only by
// its model id. Unlike a pet it has no evolution and no health model of its own, and unlike
// every other NPC it leaves no corpse - the game removes it the moment it dies, which is why
// IsNpcHiddenWhenDead answers true for every row here and each drawing site asks before
// leaving a body on the map.
//
// One row per model id. Each file number was checked in Gw.dat to be a character model
// (GEOM TEXFN on stream 2, BB8geo on stream 0), the same shape as the Bone Horror's, so a
// row that fails to render is a wrong id rather than a wrong kind of file. Models render at
// their .dat native size: the game does not scale them and there is no measured height to
// fit them to.
// ---------------------------------------------------------------------------

struct MinionInfo
{
    uint32_t    modelId;
    const char* name;      // what the party window shows
    uint32_t    fileHash;  // .dat model
};

inline constexpr MinionInfo kMinions[] = {
    { 2280, "Bone Horror",         0xBE07  },
    { 2281, "Bone Fiend",          0xC419  },
    { 2282, "Bone Minion",         0xBE07  }, // shares the Bone Horror model
    { 4261, "Vampiric Horror",     0xBE07  }, // shares the Bone Horror model
    { 4260, "Flesh Golem",         0x29A1B },
    { 5764, "Shambling Horror",    0x3BB32 },
    { 5765, "Jagged Horror",       0x3BB33 },
    { 5711, "Vabbi Peasant",       0x32C38 },
    { 4765, "Istani Peasant",      0x3BDEE },
    { 3300, "Canthan Peasant",     0x2D1B2 },
    { 3308, "Canthan Peasant",     0x2D1C1 },
    { 1492, "Unsuccessful Novice", 0x1C80D },
    { 6453, "Norn Commander",      0x4CA0B },
};

inline const MinionInfo* LookupMinion(uint32_t modelId)
{
    for (const MinionInfo& m : kMinions)
        if (m.modelId == modelId) return &m;
    return nullptr;
}

inline const char* LookupMinionName(uint32_t modelId)
{
    const MinionInfo* m = LookupMinion(modelId);
    return m ? m->name : nullptr;
}

inline uint32_t LookupMinionFileHash(uint32_t modelId)
{
    const MinionInfo* m = LookupMinion(modelId);
    return m ? m->fileHash : 0;
}

inline bool IsMinionModelId(uint32_t modelId) { return LookupMinion(modelId) != nullptr; }

// ---------------------------------------------------------------------------
// Guild hall henchmen (Battle Isles guild hall, the ones a GvG party can fill its slots with)
//
// Captured in the guild hall with the toolbox NpcCapture plugin (2026-10-16, map 276): model id is
// the agent's player_number, the same id every recording carries. fileHash is the NPC's first
// model file (NPC::model_files[0]), the renderable mesh; NPC::model_file_id is kept as
// npcModelFileId for reference only - it is shared by unrelated henchmen (0x1C601 by nine of them)
// and some are ~1 MB, so it is the skeleton/animation side, not the mesh.
//
// Skill bars are the wiki's (List of Guild Halls henchmen); a recording's own bar wins when it has
// one. Errol Hyl is the wiki's "Etron" bar (same skills as his own page).
// ---------------------------------------------------------------------------

struct HenchmanInfo
{
    uint32_t    modelId;
    const char* name;            // what the party window shows
    uint32_t    fileHash;        // .dat mesh (NPC::model_files[0])
    uint32_t    npcModelFileId;  // NPC::model_file_id, reference only
    int         profession;      // primary; henchmen have no secondary
    int         skills[8];
};

inline constexpr HenchmanInfo kHenchmen[] = {
    { 31, "Pudash [Swordsman Henchman]",          0x1C828, 0x1C604, 1,  { 2, 182, 319, 332, 346, 384, 851, 1415 } },
    { 32, "Dahlia [Magehunter Henchman]",         0x32C1F, 0x1C601, 1,  { 2, 331, 332, 352, 952, 1404, 1414, 1697 } },
    { 33, "Disenmaedel [Raging Henchman]",        0x2D260, 0x1C601, 1,  { 2, 231, 319, 332, 337, 340, 831, 2197 } },
    { 34, "Errol Hyl [Crippling Henchman]",       0x1C825, 0x1C603, 2,  { 2, 393, 399, 402, 426, 435, 456, 1727 } },
    { 36, "Lulu Xan [Magebane Henchman]",         0x1C801, 0x3212,  2,  { 2, 392, 399, 406, 435, 453, 1726, 1727 } },
    { 38, "Tannaros [Punishing Henchman]",        0x1C7CC, 0x1C604, 5,  { 2, 1542, 25, 26, 28, 62, 878, 1995 } },
    { 39, "Cassie Santi [Inspired Henchman]",     0x32C33, 0x31D00, 5,  { 2, 44, 813, 859, 879, 1059, 1343, 1347 } },
    { 40, "Redemptor Frohs [Healer Henchman]",    0x2D283, 0x1C603, 3,  { 258, 282, 292, 887, 1515, 1540, 2003, 2061 } },
    { 41, "Julyia [Protection Henchman]",         0x1C805, 0x1C601, 3,  { 258, 276, 299, 301, 307, 371, 1114, 2063 } },
    { 42, "Bellicus [Corruptor Henchman]",        0x1FC0D, 0x2288E, 4,  { 2, 117, 135, 149, 955, 1362, 2057, 2188 } },
    { 43, "Dirk Shadowrise [Curses Henchman]",    0x1C7A7, 0x227D3, 4,  { 2, 101, 108, 123, 135, 142, 955, 1365 } },
    { 44, "Vincent Evan [Air Henchman]",          0x560D3, 0x3AAA,  6,  { 162, 200, 225, 791, 793, 1219, 1367, 1369 } },
    { 45, "Luzy Fiera [Fire Henchman]",           0x1C835, 0x1C601, 6,  { 2, 11, 180, 184, 187, 189, 191, 1662 } },
    { 46, "Motoko Kai [Shattering Henchman]",     0x2D31A, 0x1C601, 6,  { 180, 208, 235, 791, 809, 1382, 1999, 2192 } },
    { 47, "Hinata [Icy Henchman]",                0x2D339, 0x1C601, 6,  { 2, 180, 204, 208, 211, 235, 1098, 1382 } },
    { 48, "Kah Xan [Assassin Henchman]",          0x528FC, 0x528F7, 7,  { 2, 344, 776, 777, 778, 1043, 1644, 1990 } },
    { 49, "Narcissia [Spirit Henchman]",          0x2D1A3, 0x1C601, 8,  { 787, 793, 981, 1219, 1228, 1234, 1265, 1750 } },
    { 50, "Zen Siert [Wounding Henchman]",        0x29975, 0x1C601, 10, { 2, 321, 1484, 1509, 1536, 1762, 1764, 2200 } },
    { 53, "Blenkeh [Motivation Henchman]",        0x3BDD5, 0x1C601, 9,  { 2, 1551, 1557, 1577, 1578, 1605, 1774, 1782 } },
    { 54, "Aurora Allesandra [Cruel Henchman]",   0x4C515, 0x3F8F,  9,  { 2, 1548, 1551, 1558, 1589, 1601, 1774, 2017 } },
};

inline const HenchmanInfo* LookupHenchman(uint32_t modelId)
{
    for (const HenchmanInfo& h : kHenchmen)
        if (h.modelId == modelId) return &h;
    return nullptr;
}

inline bool IsHenchmanModelId(uint32_t modelId) { return LookupHenchman(modelId) != nullptr; }

// ---------------------------------------------------------------------------
// Halloween GvG NPC disguises
//
// During the Halloween event (Oct 18 - Nov 2, SeasonalEvents.h) the client draws the GvG NPCs as
// undead PvE creatures. The recording does not show it: the agents keep their own model ids and
// NPC records, and the disguise is a transmog (AgentLiving::transmog_npc_id) that only the client
// knows about. So it is applied by the match's date. Captured with the NpcCapture plugin on
// 2026-10-30 (map 248): transmog NPC id -> that NPC's model_files[0]. The archers' disguise NPC
// has no model_files; its model_file_id is the whole model.
// ---------------------------------------------------------------------------

inline uint32_t LookupHalloweenNpcFileHash(uint32_t modelId)
{
    switch (modelId) {
    case 170: return 0x268A6; // Guild Lord        (transmog 0x2161)
    case 172: return 0x22A97; // Bodyguard         (transmog 0x215C)
    case 173:                 // Footman           (transmog 0x2160)
    case 174: return 0x1C83D; // Knight            (transmog 0x2160)
    case 175:                 // Archer            (transmog 0x215E)
    case 176: return 0xA0CE;  // Archer            (transmog 0x215F)
    }
    return 0;
}

// The archer disguise is an old-format model: every stage is blend 0, but its texture's clear
// texels (the leg spikes' gaps) are holes in the client. Without this they draw black.
constexpr uint32_t kTextureTypeAlphaCutout = 0x40000u; // OldModelPixelShader, blend-0 stages
inline bool HalloweenDisguiseNeedsCutout(uint32_t fileHash) { return fileHash == 0xA0CE; }

// Hand bones of the disguises whose hands are not the five three-bone fingers the weapon socket
// rule looks for (four two-bone fingers instead), measured from their bone trees 2026-10-30.
// negativeX / positiveX are the bind-pose sides, as in GW::Animation::WeaponSocket.
inline bool LookupHalloweenHandBones(uint32_t fileHash, int32_t& negativeX, int32_t& positiveX)
{
    switch (fileHash) {
    case 0xA0CE:  negativeX = 12; positiveX = 27; return true; // Archer
    case 0x22A97: negativeX = 48; positiveX = 62; return true; // Bodyguard
    }
    return false;
}

// THE TRIALS MANNEQUIN. Reserved pseudo model ids no recording carries: a live match (Trials) gives
// them to the agents it draws with the training mannequin's mesh, whatever their type.
inline constexpr uint32_t kTrialsMannequinModelIdFirst = 0x7FFF0001u;
inline constexpr uint32_t kTrialsMannequinModelIdLast  = 0x7FFF00FFu;
inline constexpr uint32_t kTrialsMannequinFileHash     = 0x29966u;
inline bool IsTrialsMannequinModelId(uint32_t modelId)
{
    return modelId >= kTrialsMannequinModelIdFirst && modelId <= kTrialsMannequinModelIdLast;
}

inline uint32_t LookupAgentFileHash(AgentType type, uint32_t modelId,
                                     int primaryProf = 0, bool isFemale = false,
                                     bool halloween = false)
{
    if (IsTrialsMannequinModelId(modelId)) return kTrialsMannequinFileHash;
    if (halloween && type == AgentType::NPC)
        if (uint32_t disguise = LookupHalloweenNpcFileHash(modelId)) return disguise;
    if (type == AgentType::Player)
        return LookupPlayerFileHash(primaryProf, isFemale);
    if (type == AgentType::Spirit) {
        if (IsNatureRitual(modelId)) return 0x22A34;
        if (IsOffensiveBindingRitual(modelId)) return 0x2D408;
        return 0x2D44E; // Defensive binding rituals (all remaining)
    }
    if (type == AgentType::NPC) {
        switch (modelId) {
        case 168: return 0x1FC00; // Lesser Flame Sentinel (Druid's Isle)
        case 170: return 0x2D161; // Guild Lord
        case 172: return 0x2D236; // Bodyguard
        case 173: return 0x26C4A; // Footman (same model as Knight)
        case 174: return 0x26C4A; // Knight
        case 175: case 176: return 0x2D18A; // Archer
        }
        if (uint32_t minion = LookupMinionFileHash(modelId)) return minion;
        if (uint32_t pet = LookupPetFileHash(modelId)) return pet;
        if (const HenchmanInfo* h = LookupHenchman(modelId)) return h->fileHash;
    }
    return 0;
}

// ---------------------------------------------------------------------------
// Combined model info: file hash + GWCA height + NPC adjustment scale
// Used to compute accurate per-model-type scaling in the replay window.
// ---------------------------------------------------------------------------

struct AgentModelInfo {
    uint32_t fileHash;
    float    targetHeight;   // game-unit height from GWCA (0 = unknown)
    float    npcAdjustment;  // scale multiplier (1.0 = 100%, 1.3 = 130%)
    // When > 0, the model is uniformly scaled so its rendered height matches
    // this value (using the mesh's measured native height), instead of using
    // npcAdjustment. Used for models whose .dat native size differs from their
    // real in-game dimensions.
    float    fitHeight = 0.f;
};

inline AgentModelInfo LookupPlayerModelInfo(int primaryProf, bool isFemale)
{
    uint32_t hash = LookupPlayerFileHash(primaryProf, isFemale);
    if (hash == 0) return { 0, 0.f, 1.0f };
    float height = isFemale ? 73.640617f : 75.844055f;
    if (!isFemale && (primaryProf == 1 || primaryProf == 3 || primaryProf == 5))
        height = 75.734184f;
    return { hash, height, 1.0f };
}

// Avatar models are authored at the size the game shows them at, so they render at their
// native height with no adjustment - the same rule the player models follow.
inline AgentModelInfo LookupAvatarModelInfo(uint32_t avatarModelId)
{
    return { LookupAvatarFileHash(avatarModelId), 0.f, 1.0f };
}

inline AgentModelInfo LookupAgentModelInfo(AgentType type, uint32_t modelId,
                                            int primaryProf = 0, bool isFemale = false,
                                            bool halloween = false)
{
    if (IsTrialsMannequinModelId(modelId)) return { kTrialsMannequinFileHash, 0.f, 1.0f };
    // A disguise is drawn at its own native size, times the NPC's own adjustment (the Guild
    // Lord's 130% belongs to his NPC record, which the transmog keeps).
    if (halloween && type == AgentType::NPC) {
        if (uint32_t disguise = LookupHalloweenNpcFileHash(modelId))
            return { disguise, 0.f, modelId == 170 ? 1.3f : 1.0f };
    }
    if (type == AgentType::Player)
        return LookupPlayerModelInfo(primaryProf, isFemale);
    if (type == AgentType::Spirit) {
        if (IsNatureRitual(modelId))
            return { 0x22A34, 73.917145f, 0.8f };   // Nature rituals (0x50 = 80%)
        if (IsOffensiveBindingRitual(modelId))
            return { 0x2D408, 95.705956f, 1.0f };   // Offensive binding rituals
        return { 0x2D44E, 84.404671f, 1.0f };       // Defensive binding rituals
    }
    if (type == AgentType::NPC) {
        switch (modelId) {
        // Lesser Flame Sentinel: real in-game height ~329.73 (fit to it)
        case 168: return { 0x1FC00, 329.731781f, 1.0f, 329.731781f };
        case 170: return { 0x2D161, 98.454437f, 1.3f };  // Guild Lord (0x82 = 130%)
        case 172: return { 0x2D236, 75.844055f, 1.0f };  // Bodyguard
        case 173: return { 0x26C4A, 75.734184f, 1.0f };  // Footman
        case 174: return { 0x26C4A, 75.734184f, 1.0f };  // Knight
        case 175:
        case 176: return { 0x2D18A, 72.0f,      1.0f };  // Archer
        }
        // Minions and pets render at their .dat native size: the game does not scale them,
        // and there is no measured GWCA height to fit them to.
        if (uint32_t minion = LookupMinionFileHash(modelId)) return { minion, 0.f, 1.0f };
        if (uint32_t pet = LookupPetFileHash(modelId)) return { pet, 0.f, 1.0f };
        // Henchman meshes are the PvE henchmen the player stand-ins already use, authored at size.
        if (const HenchmanInfo* h = LookupHenchman(modelId)) return { h->fileHash, 0.f, 1.0f };
    }
    return { 0, 0.f, 1.0f };
}

// ---------------------------------------------------------------------------
// Spirit effect range (game units) for drawing range circles
// ---------------------------------------------------------------------------

inline float GetSpiritRange(uint32_t modelId)
{
    switch (modelId) {
    // Binding Rituals
    case 5905: return 1012.f;  // Agony
    case 5771: return 322.f;   // Anguish
    case 4278: return 322.f;   // Bloodsong
    case 4266: return 322.f;   // Destruction
    case 4276: return 322.f;   // Disenchantment
    case 4268: return 2512.f;  // Displacement
    case 4272: return 322.f;   // Dissonance
    case 4273: return 2512.f;  // Earthbind
    case 5773: return 322.f;   // Gaze of Fury
    case 4269: return 2512.f;  // Life
    case 4270: return 322.f;   // Preservation
    case 5770: return 2512.f;  // Recovery
    case 4271: return 2512.f;  // Recuperation
    case 5904: return 1012.f;  // Rejuvenation
    case 4277: return 2512.f;  // Restoration
    case 4264: return 322.f;   // Shadowsong
    case 4274: return 2512.f;  // Shelter
    case 4267: return 2512.f;  // Soothing
    case 4275: return 2512.f;  // Union
    case 4279: return 322.f;   // Wanderlust
    case 4265: return 322.f;   // Pain

    // Nature Rituals (all 3500)
    case 2925: case 2926: case 2927: case 2928: case 2929: case 2930:
    case 2931: case 2932: case 2933: case 2934: case 2936: case 2937:
    case 2938: case 2939: case 4283: case 4285: case 4286: case 4287:
    case 4288: case 4289: case 4290: case 5766: case 5767: case 5768:
    case 5769:
        return 3500.f;

    default: return 0.f;
    }
}

inline const char* LookupNpcName(uint32_t modelId)
{
    switch (modelId) {
    case 168: return "Lesser Flame Sentinel";
    case 170: return "Guild Lord";
    case 172: return "Bodyguard";
    case 173: return "Footman";
    case 174: return "Knight";
    case 175: return "Archer";
    case 176: return "Archer";
    }
    if (const char* minion = LookupMinionName(modelId)) return minion;
    return LookupPetName(modelId);
}

// NPCs (summoned minions) that should disappear from the world/minimap when
// dead, instead of persisting like a Player grave or a faded NPC corpse.
inline bool IsNpcHiddenWhenDead(uint32_t modelId)
{
    return IsMinionModelId(modelId);
}

// ---------------------------------------------------------------------------
// Guild hall NPC maximum health
//
// The eight NPCs that come with the guild hall have a fixed maximum, and it is fixed in a
// stronger sense than a player's: they wear no armour, carry no runes or insignias, swap no
// weapon sets, and take no player morale. Nothing in a match moves these numbers except Deep
// Wound, which is a percentage taken off the end like it is for everyone, and - for the Guild
// Lord alone - his team's morale boosts: about +1% each, up to ten (measured 2026-10-26; the
// steps are in LordAggressiveness::kLordHealthByBoosts). This table is the unboosted value.
//
// That is why they are a lookup rather than a solve. The forward model exists because a
// player's maximum is a sum of unknowns; an Archer's is a constant, and running it through
// armour solving or packet decimals can only turn a known number into an estimated one.
//
// The Guild Lord's 1680 is the whole of his health but not the whole of his survivability.
// His Amulet of Protection caps how fast he can lose it: 25 health per second at 0:00, rising
// over the first 12 minutes to 300 per second, and anything past the cap is healed back once a
// second. So raw damage dealt to a Lord and health actually taken off him are different
// quantities -- early damage especially, where most of a spike is refunded. The cap changes
// nothing here (a maximum is a maximum), but it is the reason a Lord's health bar falls far
// slower than the damage numbers aimed at it suggest.
//
// Returns 0 for any model id that is not one of these NPCs, including summoned minions and
// pets, whose health is built elsewhere.
// ---------------------------------------------------------------------------

inline uint32_t LookupGuildNpcMaxHealth(uint32_t modelId)
{
    switch (modelId) {
    case 170: return 1680; // Guild Lord
    case 172: return 521;  // Bodyguard - the wiki says 480, but every packet on him since Oct 15, 2026
                           // (3,403 in 54 matches) is a whole share of 521, all match long
    case 173: return 480;  // Footman
    case 174: return 480;  // Knight
    case 175:
    case 176: return 480;  // Archer
    default:  return 0;
    }
}

inline bool IsGuildNpcModelId(uint32_t modelId) { return LookupGuildNpcMaxHealth(modelId) != 0; }

inline const char* LookupGadgetName(uint32_t gadgetId)
{
    switch (gadgetId) {
    case 1:    return "Resurrection Shrine";
    case 2:    return "Chest";
    case 5:    return "Signpost";
    case 7:    return "Gate";
    case 8:    return "Catapult";
    case 9:    return "Door";
    case 10:   return "Gate";
    case 12:   return "Merchant";
    case 13:   return "Banner";
    case 17:   return "Morale Boost";
    case 19:   return "Victory/Defeat Point";
    case 26:   return "Altar";
    case 29:   return "Siege Weapon";
    case 31:   return "Spectral Essence";
    case 32:   return "Light of Deldrimor";
    case 33:   return "Dwarven Resurrection Shrine";
    case 34:   return "Beacon of Droknar";
    case 111:  return "Tower Flag Stand";
    case 321:  return "Gate lever";
    case 323:  return "Gate lever";
    case 1323: return "Gate lever";
    case 1324: return "Gate lever";
    case 2675: return "Miasma";
    case 3873: return "Gate lever";
    case 3877: return "Obelisk Flag Stand";
    case 3879: return "Tower Flag Stand";
    case 4203: return "Tower Flag Stand";
    case 4217: return "Resurrection Shrine";
    case 4218: return "Resurrection Shrine";
    case 1299: return "Vine Bridge";
    case 4334: return "Acid Trap";
    case 4558: return "Stone Spores";
    case 4645: return "Gate Lock";
    case 4646: return "Gate Lock";
    case 4647: return "Gate Lock";
    case 4648: return "Gate Lock";
    case 4649: return "Gate Lock";
    case 4650: return "Gate Lock";
    case 4651: return "Gate Lock";
    case 4652: return "Gate Lock";
    case 4720: return "Obelisk Flag Stand";
    case 4721: return "Gate Lock";
    case 4722: return "Gate Lock";
    case 4725: return "Gate lever";
    case 5988: return "Southern Health Shrine";
    default:   return nullptr;
    }
}

// ---------------------------------------------------------------------------
// Full calibration transform for aligning GWCA agent positions with GWMB meshes.
//
// Pipeline (applied in order):
//   0. Base remap  – GWCA (x,y,z_height) → GWMB (x, z_height, y)
//   1. Axis swaps  – swap pairs of axes (debug exploration)
//   2. Axis flips  – negate X / Y / Z independently
//   3. Rotation    – around Y axis (up)
//   4. Offset      – translate
//   5. Scale
// ---------------------------------------------------------------------------

struct MapTransform
{
    float offsetX = 0.f, offsetY = 0.f, offsetZ = 0.f;
    float scaleX  = 1.f, scaleY  = 1.f, scaleZ  = 1.f;
    float rotationDegrees = 0.f;
    bool  flipX = false;
    bool  flipY = false;
    bool  flipZ = false;
    bool  swapYZ = false;
    bool  swapXZ = false;
    bool  swapXY = false;
};

// Calibration result: only Flip Y is needed to align GWCA agent positions
// with GWMB map meshes. No offsets, scaling, or rotation required.
inline MapTransform GetDefaultMapTransform()
{
    MapTransform t;
    t.flipY = true;
    return t;
}

// Per-snapshot data for a single agent at a single point in time.
// Field order matches EXPORTS_CONVENTIONS.md "Agent State Snapshots".
struct AgentSnapshot
{
    float time = 0.f;
    float x = 0.f, y = 0.f, z = 0.f;
    float rotation = 0.f;
    uint32_t weapon_id = 0;
    uint32_t model_id = 0;
    uint32_t gadget_id = 0;
    bool is_alive = false;
    bool is_dead = false;
    float health_pct = 0.f;
    bool is_knocked = false;
    uint32_t max_hp = 0;
    bool has_condition = false;
    bool has_deep_wound = false;
    bool has_bleeding = false;
    bool has_crippled = false;
    bool has_blind = false;
    bool has_poison = false;
    bool has_hex = false;
    bool has_degen_hex = false;
    bool has_enchantment = false;
    bool has_weapon_spell = false;
    bool is_holding = false;
    bool is_casting = false;
    uint32_t skill_id = 0;
    uint8_t weapon_item_type = 0;
    uint8_t offhand_item_type = 0;
    uint16_t weapon_item_id = 0;
    uint16_t offhand_item_id = 0;
    float move_x = 0.f;
    float move_y = 0.f;
    uint16_t visual_effects = 0;
    uint8_t team_id = 0;
    uint16_t weapon_type = 0;
    float weapon_attack_speed = 0.f;
    float attack_speed_modifier = 0.f;
    uint8_t dagger_status = 0;
    float hp_pips = 0.f;
    uint32_t model_state = 0;
    uint32_t animation_code = 0;
    uint32_t animation_id = 0;
    float animation_speed = 0.f;
    float animation_type = 0.f;
    uint32_t in_spirit_range = 0;
    uint16_t agent_model_type = 0;
    uint32_t item_id = 0;
    uint32_t item_extra_type = 0;
    uint32_t gadget_extra_type = 0;
    bool is_moving = false;
    bool is_attacking = false;

    // Whether the client was actually being told this agent's max_hp at this instant, i.e. whether
    // the recorder's camera was on them. Without it a stale value is indistinguishable from a live
    // one: max_hp is sticky, so once known it is stamped on every later line, long after the player
    // has swapped sets, died or taken a morale boost. Only present in recordings made from
    // 2026-08-22; older ones leave it false, which is the safe reading.
    bool max_hp_is_live = false;

    std::string raw_line;
};

// MOVE_TO_POINT target extracted from StoC agent movement events.
// Sorted by time; used as authoritative movement anchors in interpolation.
struct MoveToPointEvent
{
    float time = 0.f;
    float targetX = 0.f;
    float targetY = 0.f;
};

// A change to the model (appearance) a player is wearing, from StoC/model_events.txt.
// modelId is an NPC model id, 0 when the player is back in their own skin.
struct ModelChangeEvent
{
    float    time = 0.f;
    int      agent_id = 0;
    uint32_t modelId = 0;
};

// A time interval during which an agent was casting a skill.
// Built from StoC SKILL_ACTIVATED / SKILL_FINISHED / SKILL_STOPPED events.
struct CastInterval
{
    float start = 0.f;
    float end   = 0.f;
    int   skillId = 0;
};

// A single skill use event for driving the floating skill icon display.
// Covers both cast (activated→finished) and instant skills.
struct SkillUseEvent
{
    float startTime = 0.f;
    float endTime   = 0.f;   // same as startTime for instant skills
    float fullCastDuration = 0.f; // theoretical full cast time (from successful casts)
    int   skillId   = 0;
    int   targetId  = -1;    // resolved target agent id (-1 = self/none)
    bool  isInstant      = false;
    bool  wasCancelled   = false;  // true if SKILL_STOPPED / ATTACK_SKILL_STOPPED
    bool  wasInterrupted = false;  // true if a matching INTERRUPTED event was found, or a knockdown stopped it
    float rechargeDuration = 0.f;  // precomputed actual recharge (may differ from DB if fast recast)
    bool  wasFastRecast    = false; // true if next cast happened before normal recharge expired
    // The landing line's index in StoCData::skill (file order), -1 when the use did not land on a
    // line of that file (attack skills, implicit closes). Two landings in one server tick keep the
    // order the server sent them in: an enchantment or hex whose line comes before a removal's in the
    // same tick is already on and can be the one it takes (EffectTimeline's removals, 2026-11-25).
    int   landingSeq       = -1;
};

// Tracks one lifecycle incarnation of an agent (agent IDs are recycled by the game)
struct AgentIncarnation {
    int originalAgentId;
    float startTime;
    float endTime;   // FLT_MAX if no AGENT_REMOVE observed
};

struct AgentReplayData
{
    int agent_id = 0;
    int originalAgentId = -1; // -1 = this IS the original; >= 0 = split from that agent
    float lifecycleStart = -1.f; // AGENT_ADD time (-1 if unknown)
    float lifecycleEnd   = -1.f; // AGENT_REMOVE time (-1 if unknown)
    std::vector<AgentSnapshot> snapshots;

    AgentType type = AgentType::Unknown;
    std::string categoryName;
    std::string playerName;
    std::string guildTag;
    uint8_t  teamId = 0;
    uint32_t modelId = 0;
    uint16_t agentModelType = 0;
    int      playerNumber = 0;
    int      primaryProf  = 0;
    int      secondaryProf = 0;
    int      playerLevel  = 0;
    bool     isFemale     = false;
    std::string partyBarLabel;
    std::string cachedLabel; // pre-computed once after agent classification

    // Spirit-specific metadata
    int      spiritSkillId = 0;
    std::string spiritSkillName;

    // Incarnation break indices (snapshot indices where INCARNATION_BREAK was found)
    std::vector<int> incarnationBreaks;

    // Per-agent MOVE_TO_POINT events (built from StoC after both parsers finish)
    std::vector<MoveToPointEvent> moveEvents;

    // Model (appearance) changes for this agent, sorted by time. Only players transform, and
    // in a GvG only into one of the five Dervish avatar forms. An empty vector means either the
    // agent never transformed or the recording predates model tracking; both read the same way,
    // as "wearing the base skin throughout".
    std::vector<ModelChangeEvent> modelChanges;

    // The NPC model this agent is wearing at t, 0 for their own skin. Step function over
    // modelChanges: the server reports each change once and it holds until the next one.
    uint32_t modelIdAtTime(float t) const
    {
        if (modelChanges.empty() || t < modelChanges.front().time) return 0;
        auto it = std::upper_bound(modelChanges.begin(), modelChanges.end(), t,
            [](float v, const ModelChangeEvent& e) { return v < e.time; });
        return (--it)->modelId;
    }

    // Transient spirit overlap state (recomputed each frame, not serialized)
    bool  overlapHidden       = false;
    float overlapDistNewest   = 0.f;   // distance to the newest spirit of same type+team
    float overlapThreshold    = 0.f;   // 2.7 × spirit radius
    bool  overlapIsNewest     = false;  // true if this is the newest of its group

    // Transient LOD state (set by DrawAgentCylinders, read by DrawAgentOverlay)
    // 0=Dot, 1=Pillar, 2=Cylinder
    int currentLOD = 2;

    // Per-agent casting intervals (built from StoC skill events)
    std::vector<CastInterval> castHistory;

    // Per-agent skill use timeline for floating icon display (includes instants)
    std::vector<SkillUseEvent> skillUseHistory;

    // Knockdown intervals (built from is_knocked snapshot transitions)
    struct KnockdownInterval { float start; float end; };
    std::vector<KnockdownInterval> knockdownIntervals;

    // Max HP solved from combat damage/heal decimals (MaxHpSolver), keyed by
    // the equipped weapon set rather than by a time window.
    //
    // Max HP is a property of the equipment, not of an interval: a player
    // swaps between the same two or three sets all match long, and every swap
    // back restores an earlier value. A time-segmented model has to re-solve
    // from scratch after each swap and cannot reuse what it already knows,
    // which fragments the evidence below the acceptance threshold. Keying by
    // the set means every observation of a set -- whenever it happened --
    // contributes to the same answer.
    enum class MaxHpSource : uint8_t {
        None,
        Lattice,          // integer-fit sieve over damage/heal decimals
        SkillBreakpoint,  // inverted skill attribute-rank table (exact)
        DivineFavor,      // inverted Divine Favor bonus table (exact)
    };

    struct SolvedMaxHp {
        uint32_t    maxHp          = 0;
        int         observations   = 0;   // observations in this weapon-set bucket
        int         supporting     = 0;   // observations agreeing with maxHp
        float       medianResidual = 0.f;
        bool        accepted       = false;
        MaxHpSource source         = MaxHpSource::None;
        float       firstSeen      = 0.f;
        float       lastSeen       = 0.f;
    };
    // weapon-set key (see WeaponSetKey) -> solved value
    std::unordered_map<uint64_t, SolvedMaxHp> solvedMaxHpByWeaponSet;

    // Divine Favor rank solved for this agent as a CASTER (primary Monks
    // only), -1 when unsolved. Produced by MaxHpSolver's Divine Favor channel
    // and consumed by AttributeDeducer, so the rank is derived once and both
    // passes agree on it by construction.
    int solvedDivineFavorRank    = -1;
    int solvedDivineFavorSupport = 0;   // packets backing that rank

    // Health granted by this player's armour: runes and insignias summed. The one term of the
    // max-HP recipe the game never sends, and the only one that has to be solved -- but it is a
    // single integer for the whole match, because nobody changes armour mid-GvG. Solved by
    // HealthModel::SolveArmour from camera-fresh readings; see HealthModel.h.
    int  solvedArmourHealth  = 0;
    bool armourSolved        = false;
    int  armourSupport       = 0;   // readings agreeing with the solved value
    int  armourObservations  = 0;   // readings the solve had to work with

    // Per snapshot: does the recorded max_hp here describe the state here? The field is sticky --
    // the server pushes it when it feels like it and the camera flag only says where the camera
    // was, not that the number was refreshed -- so a reading can be minutes old and describe a
    // weapon set, a morale level or a Deep Wound that has since gone. Filled by the armour solve;
    // empty until then, which callers read as "unknown, do not trust the reading".
    std::vector<uint8_t> maxHpDescribesNow;

    // Effective max HP over time, reconstructed from the corrected packet
    // denominators (see CorrectMaxHpForPacket).
    //
    // The recorded max_hp field is very nearly static: across the local
    // archive it moved at 0.1% of 17992 weapon-set switches and 3.2% of 1128
    // Deep Wound applications. Reading it directly is why the party bar does
    // not respond to either. The per-packet correction already recovers the
    // true denominator wherever a damage or heal lands, so this timeline is
    // that answer carried across the gaps between packets.
    //
    // Built from non-Deep-Wound packets only, so entries are the UNREDUCED
    // value and the Deep Wound reduction is applied on top at lookup.
    struct EffectiveMaxHp { float time = 0.f; uint32_t maxHp = 0; };
    std::vector<EffectiveMaxHp> effectiveMaxHp;   // sorted, step function

    uint32_t effectiveMaxHpAtTime(float t) const
    {
        if (effectiveMaxHp.empty()) return 0;
        if (t <= effectiveMaxHp.front().time) return effectiveMaxHp.front().maxHp;
        auto it = std::upper_bound(effectiveMaxHp.begin(), effectiveMaxHp.end(), t,
            [](float v, const EffectiveMaxHp& s) { return v < s.time; });
        return (--it)->maxHp;
    }

    // Deep Wound reduces maximum health by 20%, capped at 100. Confirmed exactly against every
    // recorded transition where the observer captured the refreshed value (540->440, 565->465,
    // 588->488, 550->450...).
    //
    // The 20% is TRUNCATED, not rounded. Settled on two camera-fresh transitions that separate the
    // two: 458 -> 367 (cut 91, not 92) and 488 -> 391 (cut 97, not 98). Rounding was 1 HP high
    // whenever m < 500 and m mod 5 is 3 or 4. Integer division is the exact truncation, so no
    // floating point is involved.
    static uint32_t ApplyDeepWound(uint32_t m)
    {
        if (m == 0) return m;
        uint32_t cut = std::min<uint32_t>(100, m / 5);
        return (m > cut) ? (m - cut) : 1u;
    }

    // Whole health shown on every bar, so that no two bars can disagree about the same player.
    //
    // ROUNDED, not truncated: the recorder stores the fraction with three decimals, so a true
    // 5/550 comes back as 0.009 and 4.95 HP. Truncating read 33-49% of whole values 1 HP low;
    // rounding recovers all of them for any maximum below 1000.
    //
    // Only a dead agent reads 0. A recording holds 0.000 for a living player both when under 0.05%
    // of his health is left and while the client's own value is 0 ahead of the death flag, and
    // measured players came back from 0.000 up to 5 s later.
    static uint32_t DisplayHp(const AgentSnapshot& snap, uint32_t maxHp)
    {
        if (snap.is_dead || maxHp == 0) return 0;
        const long hp = std::lround(std::clamp(snap.health_pct, 0.f, 1.f) * static_cast<float>(maxHp));
        return std::max<uint32_t>(1, static_cast<uint32_t>(hp));
    }

    // max_hp as it read just before the Deep Wound episode covering t began.
    // Used to tell an unreduced value from one the recording already reduced,
    // so the 20% is never applied twice.
    uint32_t maxHpBeforeDeepWound(float t) const
    {
        int idx = snapshotIndexAtTime(t);
        if (idx < 0 || !snapshots[idx].has_deep_wound) return 0;
        for (int i = idx; i >= 0; --i)
            if (!snapshots[i].has_deep_wound)
                return snapshots[i].max_hp;
        return 0;
    }

    // Packs the four equipment fields the recording carries into one key.
    // Mirrors the signature gvg.report keys its max-HP table by
    // (weapon/offhand item id + item type); item ids alone are not enough
    // because two different shields can share an id slot across sessions.
    static uint64_t WeaponSetKey(const AgentSnapshot& s)
    {
        return ((uint64_t)s.weapon_item_id   << 32)
             | ((uint64_t)s.offhand_item_id  << 16)
             | ((uint64_t)s.weapon_item_type << 8)
             |  (uint64_t)s.offhand_item_type;
    }

    // Index of the last snapshot at or before t (0 if t precedes them all).
    int snapshotIndexAtTime(float t) const
    {
        if (snapshots.empty()) return -1;
        if (t >= snapshots.back().time) return (int)snapshots.size() - 1;
        if (t <= snapshots.front().time) return 0;
        int lo = 0, hi = (int)snapshots.size() - 1;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1;
        }
        return lo;
    }

    // Weapon set equipped at time t, or 0 when there is no snapshot.
    uint64_t weaponSetKeyAtTime(float t) const
    {
        int idx = snapshotIndexAtTime(t);
        return (idx < 0) ? 0ull : WeaponSetKey(snapshots[idx]);
    }

    float knockdownTiltAtTime(float t) const
    {
        constexpr float FALL = 0.15f;
        constexpr float RISE = 0.15f;
        if (knockdownIntervals.empty()) return 0.f;
        // Binary search for the interval closest to t
        int lo = 0, hi = static_cast<int>(knockdownIntervals.size()) - 1, best = -1;
        while (lo <= hi) {
            int mid = lo + (hi - lo) / 2;
            if (knockdownIntervals[mid].start <= t + FALL) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        if (best < 0) return 0.f;
        const auto& kd = knockdownIntervals[best];
        if (t < kd.start) return 0.f;
        if (t > kd.end + RISE) return 0.f;
        float elapsed = t - kd.start;
        if (elapsed < FALL) {
            float p = elapsed / FALL;
            p = p * p * (3.f - 2.f * p);
            return 90.f * p;
        }
        if (t <= kd.end) return 90.f;
        float riseT = (t - kd.end) / RISE;
        if (riseT < 1.f) {
            riseT = riseT * riseT * (3.f - 2.f * riseT);
            return 90.f * (1.f - riseT);
        }
        return 0.f;
    }

    bool isCastingAtTime(float t) const
    {
        // Binary search: find last interval with start <= t, then check if it covers t.
        auto it = std::upper_bound(castHistory.begin(), castHistory.end(), t,
            [](float v, const CastInterval& ci) { return v < ci.start; });
        if (it == castHistory.begin()) return false;
        --it;
        return t <= it->end;
    }

    int castingSkillAtTime(float t) const
    {
        auto it = std::upper_bound(castHistory.begin(), castHistory.end(), t,
            [](float v, const CastInterval& ci) { return v < ci.start; });
        if (it == castHistory.begin()) return 0;
        --it;
        return (t <= it->end) ? it->skillId : 0;
    }

    bool isKnockedDownAtTime(float t) const
    {
        auto it = std::upper_bound(knockdownIntervals.begin(), knockdownIntervals.end(), t,
            [](float v, const KnockdownInterval& kd) { return v < kd.start; });
        if (it == knockdownIntervals.begin()) return false;
        --it;
        return t <= it->end;
    }

    const KnockdownInterval* knockdownIntervalAtTime(float t) const
    {
        auto it = std::upper_bound(knockdownIntervals.begin(), knockdownIntervals.end(), t,
            [](float v, const KnockdownInterval& kd) { return v < kd.start; });
        if (it == knockdownIntervals.begin()) return nullptr;
        --it;
        return (t <= it->end) ? &*it : nullptr;
    }

    // Returns the solved max_hp for the weapon set equipped at time t, or 0
    // when that set was never solved or failed acceptance.
    uint32_t solvedMaxHpAtTime(float t) const
    {
        if (solvedMaxHpByWeaponSet.empty()) return 0;
        auto it = solvedMaxHpByWeaponSet.find(weaponSetKeyAtTime(t));
        if (it == solvedMaxHpByWeaponSet.end()) return 0;
        return it->second.accepted ? it->second.maxHp : 0;
    }

    // Full solved record for the weapon set equipped at time t (provenance and
    // vote counts included), or nullptr. Used by the debug window.
    const SolvedMaxHp* solvedMaxHpRecordAtTime(float t) const
    {
        auto it = solvedMaxHpByWeaponSet.find(weaponSetKeyAtTime(t));
        return (it == solvedMaxHpByWeaponSet.end()) ? nullptr : &it->second;
    }

    const CastInterval* castIntervalAtTime(float t) const
    {
        auto it = std::upper_bound(castHistory.begin(), castHistory.end(), t,
            [](float v, const CastInterval& ci) { return v < ci.start; });
        if (it == castHistory.begin()) return nullptr;
        --it;
        return (t <= it->end) ? &*it : nullptr;
    }

    // The game's cast bar fills (Textures/Game_UI/Castbar = DAT 205419-205422). Green while
    // casting, yellow once the skill fires (instants show a full yellow bar), purple when
    // interrupted. The game has no cancel colour; the replay shows red (the loading-bar fill).
    enum class CastBarSkin : uint8_t { None, Casting, Executed, Interrupted, Cancelled };

    // Combined visual state for skill icon + cast bar (always in sync).
    struct SkillVisual {
        int   skillId     = 0;
        float alpha       = 0.f;   // shared icon+bar opacity
        bool  isCasting   = false;  // currently filling the bar
        float progress    = 0.f;   // 0..1 bar fill
        bool  cancelled   = false;  // self-cancel (red)
        bool  interrupted = false;  // enemy interrupt (purple)
        CastBarSkin skin     = CastBarSkin::None;
        CastBarSkin prevSkin = CastBarSkin::None;  // drawn over `skin`, fading out
        float prevSkinAlpha  = 0.f;                // 0..1
        float flash          = 0.f;                // 0..1 glow round the bar
        bool  flashPurple    = false;              // interrupt glow, else the yellow one
    };

    // Timings decoded from Gw.exe (UiCtlProgress / GmSkMonitor / GmSkWarmup): fade in 0.1 s; on
    // the result the colour cross-fades over 0.3 s and the glow rises over 0.2 s then falls over
    // 1.0 s (smoothstep); the bar fades out over 1 s after the skill fires, 2 s after an interrupt.
    SkillVisual skillVisualAtTime(float t) const
    {
        constexpr float FADE_IN        = 0.1f;
        constexpr float FADE_EXECUTED  = 1.0f;
        constexpr float FADE_INTERRUPT = 2.0f;
        constexpr float CROSS_FADE     = 0.3f;
        constexpr float FLASH_UP       = 0.2f;
        constexpr float FLASH_DOWN     = 1.0f;
        auto smooth = [](float x) { x = std::clamp(x, 0.f, 1.f); return x * x * (3.f - 2.f * x); };
        if (skillUseHistory.empty()) return {};
        int lo = 0, hi = static_cast<int>(skillUseHistory.size()) - 1, best = -1;
        while (lo <= hi) {
            int mid = lo + (hi - lo) / 2;
            if (skillUseHistory[mid].startTime <= t) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        if (best < 0) return {};
        const auto& ev = skillUseHistory[best];
        if (t < ev.startTime) return {};

        const float dur     = ev.endTime - ev.startTime;   // actual cast time
        const float fullDur = (ev.fullCastDuration > 0.001f) ? ev.fullCastDuration : dur;
        const bool  instant = ev.isInstant || dur <= 0.001f;
        const bool  stopped = ev.wasInterrupted || ev.wasCancelled;
        const float fadeOut = (!instant && stopped) ? FADE_INTERRUPT : FADE_EXECUTED;
        if (t > ev.endTime + fadeOut) return {};

        SkillVisual sv;
        sv.skillId = ev.skillId;
        sv.alpha   = std::min((t - ev.startTime) / FADE_IN, 1.f);

        if (!instant && t < ev.endTime) {
            sv.isCasting = true;
            sv.skin      = CastBarSkin::Casting;
            // A cast that completed fills over its own measured time, so a sped-up cast (fast
            // casting, "next spell casts faster") sweeps smoothly to the end. A stopped cast has
            // no end of its own, so it runs against the FULL cast time and stops part-way.
            const float span = stopped ? fullDur : dur;
            sv.progress  = std::min((t - ev.startTime) / std::max(span, 0.001f), 1.f);
            return sv;
        }

        const float since = t - ev.endTime;
        sv.alpha *= 1.f - since / fadeOut;
        sv.interrupted = !instant && ev.wasInterrupted;
        sv.cancelled   = !instant && ev.wasCancelled && !ev.wasInterrupted;
        if (sv.interrupted)     sv.skin = CastBarSkin::Interrupted;
        else if (sv.cancelled)  sv.skin = CastBarSkin::Cancelled;
        else                    sv.skin = CastBarSkin::Executed;
        sv.progress = (sv.interrupted || sv.cancelled)
            ? std::min(dur / std::max(fullDur, 0.001f), 1.f)   // frozen where it stopped
            : 1.f;
        if (!instant) {
            sv.prevSkin      = CastBarSkin::Casting;
            sv.prevSkinAlpha = 1.f - smooth(since / CROSS_FADE);
        }
        // Only the interrupt glow: the game's yellow "skill fired" glow is left out by choice.
        if (sv.interrupted) {
            sv.flashPurple = true;
            sv.flash = since < FLASH_UP ? smooth(since / FLASH_UP)
                                        : 1.f - smooth((since - FLASH_UP) / FLASH_DOWN);
        }
        return sv;
    }

    // Convenience wrapper for code that only needs skillId + alpha
    std::pair<int, float> skillIconAtTime(float t) const
    {
        auto sv = skillVisualAtTime(t);
        return { sv.skillId, sv.alpha };
    }

    // Returns {targetId, alpha} for the laser line.
    // Laser visible during cast time only (+ 0.3s fade after cast end for non-instant).
    // For instant skills: 0.5s flash then 0.3s fade.
    struct LaserInfo { int targetId; float alpha; };
    LaserInfo skillLaserAtTime(float t) const
    {
        if (skillUseHistory.empty()) return { -1, 0.f };
        int lo = 0, hi = static_cast<int>(skillUseHistory.size()) - 1, best = -1;
        while (lo <= hi) {
            int mid = lo + (hi - lo) / 2;
            if (skillUseHistory[mid].startTime <= t) { best = mid; lo = mid + 1; }
            else hi = mid - 1;
        }
        if (best < 0) return { -1, 0.f };
        const auto& ev = skillUseHistory[best];
        if (ev.targetId <= 0 || ev.targetId == agent_id) return { -1, 0.f };
        if (t < ev.startTime) return { -1, 0.f };

        constexpr float FADE = 0.3f;
        if (ev.isInstant) {
            constexpr float FLASH = 0.5f;
            float age = t - ev.startTime;
            if (age < FLASH) return { ev.targetId, 1.0f };
            if (age < FLASH + FADE) return { ev.targetId, 1.0f - (age - FLASH) / FADE };
            return { -1, 0.f };
        }
        if (t <= ev.endTime) return { ev.targetId, 1.0f };
        float age = t - ev.endTime;
        if (age < FADE) return { ev.targetId, 1.0f - age / FADE };
        return { -1, 0.f };
    }

    // Returns true if the agent is dead at time t, based on the nearest
    // snapshot's is_dead flag. Resurrection is handled automatically because
    // a new snapshot with is_dead=false will appear at the res location.
    bool isDeadAtTime(float t) const
    {
        if (snapshots.empty()) return false;
        if (t <= snapshots.front().time) return snapshots.front().is_dead;
        if (t >= snapshots.back().time)  return snapshots.back().is_dead;
        int lo = 0, hi = static_cast<int>(snapshots.size()) - 1;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1;
        }
        return snapshots[lo].is_dead;
    }

    bool isAliveAtTime(float t) const
    {
        if (snapshots.empty()) return false;
        if (t <= snapshots.front().time) return snapshots.front().is_alive;
        if (t >= snapshots.back().time)  return snapshots.back().is_alive;
        int lo = 0, hi = static_cast<int>(snapshots.size()) - 1;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1;
        }
        return snapshots[lo].is_alive;
    }

    float healthPctAtTime(float t) const
    {
        if (snapshots.empty()) return 0.f;
        if (t <= snapshots.front().time) return snapshots.front().health_pct;
        if (t >= snapshots.back().time)  return snapshots.back().health_pct;
        int lo = 0, hi = static_cast<int>(snapshots.size()) - 1;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1;
        }
        return snapshots[lo].health_pct;
    }

    uint32_t maxHpAtTime(float t) const
    {
        if (snapshots.empty()) return 0;
        // Binary search for the last snapshot at or before t
        int idx = 0;
        if (t >= snapshots.back().time) {
            idx = (int)snapshots.size() - 1;
        } else if (t > snapshots.front().time) {
            int lo = 0, hi = (int)snapshots.size() - 1;
            while (lo < hi) { int mid = lo + (hi - lo + 1) / 2; if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1; }
            idx = lo;
        }

        if (snapshots[idx].max_hp > 0) return snapshots[idx].max_hp;

        // max_hp unknown at this time — scan forward for the earliest known value
        for (int i = idx + 1; i < (int)snapshots.size(); ++i) {
            if (snapshots[i].max_hp > 0) return snapshots[i].max_hp;
        }
        // Also scan backward in case only earlier snapshots have it
        for (int i = idx - 1; i >= 0; --i) {
            if (snapshots[i].max_hp > 0) return snapshots[i].max_hp;
        }
        return 0;
    }

    // Returns the time at which the current death sequence began.
    // Walk backwards from the snapshot at time t to find the first is_dead
    // snapshot in this contiguous death run. Used to freeze position at death.
    float deathTransitionTime(float t) const
    {
        if (snapshots.empty()) return t;
        int lo = 0, hi = static_cast<int>(snapshots.size()) - 1;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1;
        }
        while (lo > 0 && snapshots[lo - 1].is_dead) lo--;
        return snapshots[lo].time;
    }

    // Returns the time at which is_alive first became false in the current
    // contiguous not-alive run ending at snapshot time t.  Used by spirits
    // where is_alive may go false without is_dead going true (overwrite/despawn).
    float notAliveTransitionTime(float t) const
    {
        if (snapshots.empty()) return t;
        int lo = 0, hi = static_cast<int>(snapshots.size()) - 1;
        while (lo < hi) {
            int mid = lo + (hi - lo + 1) / 2;
            if (snapshots[mid].time <= t) lo = mid; else hi = mid - 1;
        }
        while (lo > 0 && !snapshots[lo - 1].is_alive) lo--;
        return snapshots[lo].time;
    }

    // Visibility rule for summoned minions (e.g. Bone Horror): the agent is
    // only shown while it actually exists AND is alive. It is hidden when:
    //   - the current time is outside its recorded snapshot span,
    //   - the current time is outside its lifecycle window (removed / not yet
    //     spawned) — i.e. the agent ID no longer exists,
    //   - it is flagged dead, or
    //   - its HP has dropped to 0.
    // Unlike spirits, no overlap de-duplication is applied, so any number of
    // living minions can be visible simultaneously.
    bool isMinionVisibleAtTime(float t) const
    {
        if (snapshots.empty()) return false;
        if (t < snapshots.front().time || t > snapshots.back().time) return false;
        if (lifecycleStart >= 0.f && t < lifecycleStart) return false;
        if (lifecycleEnd   >= 0.f && t > lifecycleEnd)   return false;
        if (isDeadAtTime(t)) return false;
        if (healthPctAtTime(t) <= 0.f) return false;
        return true;
    }
};

// ClassifyAgents only makes a henchman model id an NPC once the recording agrees it is one.
inline bool IsHenchmanAgent(const AgentReplayData& a)
{
    return a.type == AgentType::NPC && IsHenchmanModelId(a.modelId);
}

// ---------------------------------------------------------------------------
// Combat log row (built from merged StoC streams)
// ---------------------------------------------------------------------------

enum class CombatLogCategory : uint8_t {
    Skill, Damage, Heal, Interrupt, KnockDown, Death, Block, BasicAttack, Jumbo, Other
};

struct CombatLogRow {
    float       time        = 0.f;
    int         casterId    = 0;
    int         targetId    = 0;
    int         skillId     = 0;
    bool        cancelled   = false;
    bool        interrupted = false;
    int         interrupterId = 0;
    float       valuePct    = 0.f;
    int         valueAbs    = 0;
    int         combatIndex = -1;   // the StoCData::combat packet valuePct came from, -1 for none
    int         jumboTeam   = 0;
    CombatLogCategory category = CombatLogCategory::Skill;
    std::string eventType;
    int         damageType  = 0;
};

// ---------------------------------------------------------------------------
// StoC event structures
// ---------------------------------------------------------------------------

enum class StoCCategory : uint8_t
{
    AgentMovement, Skill, AttackSkill, BasicAttack, Combat, Jumbo, Unknown, Lifecycle, MapObject, DoorEvent, FlagEvent, _Count
};

inline const char* StoCCategoryName(StoCCategory c)
{
    switch (c) {
    case StoCCategory::AgentMovement: return "Agent Movement";
    case StoCCategory::Skill:         return "Skill Events";
    case StoCCategory::AttackSkill:   return "Attack Skill Events";
    case StoCCategory::BasicAttack:   return "Basic Attack Events";
    case StoCCategory::Combat:        return "Combat Events";
    case StoCCategory::Jumbo:         return "Jumbo Messages";
    case StoCCategory::Unknown:       return "Unknown Events";
    case StoCCategory::Lifecycle:     return "Lifecycle Events";
    case StoCCategory::MapObject:     return "Map Object Events";
    case StoCCategory::DoorEvent:     return "Door Events";
    case StoCCategory::FlagEvent:     return "Flag Events";
    default:                          return "?";
    }
}

struct AgentMovementEvent
{
    float time = 0.f;
    int   agent_id = 0;
    float x = 0.f;
    float y = 0.f;
    float plane = 0.f;
    std::string raw_line;
};

struct SkillActivationEvent
{
    float       time = 0.f;
    std::string type;
    int         skill_id = 0;
    int         caster_id = 0;
    int         target_id = 0;
    std::string raw_line;
};

struct AttackSkillEvent
{
    float       time = 0.f;
    std::string type;
    int         skill_id = 0;
    int         caster_id = 0;
    int         target_id = 0;
    std::string raw_line;
};

struct BasicAttackEvent
{
    float       time = 0.f;
    std::string type;
    int         caster_id = 0;
    int         target_id = 0;
    int         skill_id = 0;
    std::string raw_line;
};

struct CombatEvent
{
    float       time = 0.f;
    std::string type;
    int         caster_id = 0;
    int         target_id = 0;
    float       value = 0.f;
    int         damage_type = 0;
    std::string raw_line;

    bool IsDamageOrHeal() const { return type == "DAMAGE" || type == "HEAL"; }
};

struct JumboMessageEvent
{
    float       time = 0.f;
    std::string message;
    int         party_value = 0;
    std::string raw_line;
};

struct UnknownEvent
{
    float       time = 0.f;
    std::string raw_line;
};

struct StoCLordDamageEvent
{
    float time            = 0.f;
    int   caster_id       = 0;
    int   target_id       = 0;
    float value           = 0.f;
    int   damage_type     = 0;
    int   attacking_team  = 0;
    int   damage          = 0;
    int   damage_after    = 0;
};

// ---------------------------------------------------------------------------
// Bundle type classification for items that can be picked up as bundles
// ---------------------------------------------------------------------------

// GiftOfBattle: the bundle a death drops under the December flux, Parting Gift. Appended last so the
// numbers the older types print as (the --export-flag-timeline dump) stay what they were.
enum class BundleType : uint8_t { Unknown, Flag, RepairKit, VineSeed, GiftOfBattle };

inline const char* BundleTypeName(BundleType bt)
{
    switch (bt) {
    case BundleType::Flag:         return "Flag";
    case BundleType::RepairKit:    return "Repair Kit";
    case BundleType::VineSeed:     return "Vine Seed";
    case BundleType::GiftOfBattle: return "Gift of Battle";
    default:                       return nullptr;
    }
}

// The Gift of Battle's model file, as the equipment stream names it when a player picks one up. Its
// inventory icon lives in the same file (EquipmentIcons).
inline constexpr uint32_t kGiftOfBattleModelFileId = 158375;

// [GIFT] The Gift of Battle's skill (GWCA Gift_of_Battle): the effect its holder carries, and what the
// drop heals with. The recording has no effect packet for it and the skill database no row, so the
// replay names it, gives it the flux icon and the wiki's description.
inline constexpr int   kGiftOfBattleSkillId  = 3404;
inline constexpr float kGiftOfBattleDuration = 30.f;
inline constexpr int   kGiftOfBattleHeal     = 100;    // flat, to every ally in the area (owner, 2026-12-01)
inline constexpr const char* kGiftOfBattleDescription =
    "For 30 seconds, you move 33% faster while holding this bundle. When you drop this bundle, all allies "
    "in the area are healed for 100 Health, and all foes in the area are set on fire for 8 seconds.";

// [GIFT] One Gift of Battle's life: from the moment it landed on a corpse until it was used, vanished
// or the recording ended. Item ids are recycled - in the test match of 2026-12-01 id 379 is a ritualist
// urn, then a gift, then a second gift - so a gift is a stretch of time for an id, never the id itself.
struct GiftWindow
{
    uint32_t itemId = 0;
    float    start  = 0.f;
    float    end    = FLT_MAX;
};

// The carryable a map hands out besides its flags. Item ids cannot answer this:
// the server recycles them freely, so an id that is a repair kit early in a match
// can be a respawned flag later. The map, on the other hand, is fixed.
inline BundleType MapBundleType(int mapId)
{
    switch (mapId) {
    case 168: return BundleType::VineSeed;   // Druid's Isle
    case 171:                                // Warrior's Isle
    case 172:                                // Hunter's Isle
    case 173: return BundleType::RepairKit;  // Wizard's Isle
    default:  return BundleType::Unknown;
    }
}

// Time-blind fallback, for replays recorded before flag packets were captured.
// Use FlagItemRegistry::Classify wherever the packets are available.
inline BundleType LookupBundleType(int mapId, uint32_t itemId)
{
    if (itemId == 0) return BundleType::Unknown;
    if (IsFlagItemId(mapId, itemId)) return BundleType::Flag;
    return MapBundleType(mapId);
}

// ---------------------------------------------------------------------------
// Lifecycle events (AGENT_ADD / AGENT_REMOVE from lifecycle_events.txt)
// ---------------------------------------------------------------------------

struct LifecycleEvent
{
    float    time = 0.f;
    int      agent_id = 0;
    bool     isAdd = true;
    uint32_t agent_type = 0;
    int      type_code = 0;
    float    x = 0, y = 0, z = 0;
    float    speed = 0;
};

// ---------------------------------------------------------------------------
// Speech bubbles (from speech_bubble_events.txt)
// ---------------------------------------------------------------------------

// A line the server made an agent say over its head. `words` is the Guild Wars encoded string,
// one wchar per encoded word; the recorder writes it as UTF-8, so it decodes back word for word.
struct SpeechBubbleEvent
{
    float        time = 0.f;
    int          agent_id = 0;
    std::wstring words;
};

// ---------------------------------------------------------------------------
// Map object manipulation events (from manipulate_map_object_events.txt)
// ---------------------------------------------------------------------------

struct MapObjectEvent
{
    float    time = 0.f;
    uint32_t object_id = 0;
    int      animation_type = 0;
    int      animation_stage = 0;
    bool     isState = false;
    int      state = 0;
    int      unk1 = 0;
};

// ---------------------------------------------------------------------------
// Door events (from door_events.txt)
// ---------------------------------------------------------------------------

struct DoorEvent
{
    float    time = 0.f;
    uint32_t object_id = 0;
    bool     isState = false;
    int      animation_type = 0;
    int      animation_stage = 0;
    int      status = 0;
    int      state = 0;
};

// One captured sound (auto-attack, footstep, skill cue, dialog, music) from
// StoC/sound_events.txt. Position/timing/file_id are exactly what the recording
// client's own audio engine used - no inference needed. See
// GWToolboxpp's SOUND_RECORDING_PLAYBACK_PLAN.md / EXPORTS_CONVENTIONS.md.
struct SoundLogEvent
{
    float    time = 0.f;
    uint32_t file_id = 0;
    uint8_t  sound_type = 0;   // SND_TYPE: 0=Background,1=Effects,2=UI,3=Music,4=Dialog
    uint32_t flags = 0;        // raw SoundProps::flags bitfield
    float    x = 0.f, y = 0.f, z = 0.f;
    bool     positional = false; // (flags & 0x1400) == 0x1400; false => play non-spatialized
    int      cause_agent_id = 0; // best-guess correlated actor, 0 if uncorrelated
    int      cause_skill_id = 0;
    // cam_dist/cam_angle intentionally not carried over: QA-only fields relative to the
    // *recording* camera, meaningless for replay (which uses whatever camera is active now).
};

// ---------------------------------------------------------------------------
// Energy events (from energy_events.txt)
//
// The recorder points the camera at an agent right after a cast and reports the energy the
// effect moved, never the cast cost: value id 54 carries gains and losses only. So the stream
// is a ruler for the attribute that scaled the effect, not an energy model.
//
// `skillId` is the watch's skill, or the 2 s attribution ring's guess, or 0 when the payout
// arrived too late to be tied to anything (Signet of Recall, Renewing Surge, Chaos Storm ticks).
// `causeId` is who caused the change - the agent itself for self gains and for chant refunds -
// and `agentId` is whose energy actually moved.
// ---------------------------------------------------------------------------

struct EnergySample
{
    float time    = 0.f;
    int   skillId = 0;
    int   causeId = 0;
    int   agentId = 0;
    int   delta   = 0;
};

// One summary line per (caster, skill) pair, written when the recording ends. `mode` is the
// value the pair settled on; min == max says the pair is constant and safe to trust, a spread
// says it either genuinely varies or the attribution ring picked up a second source.
//
// Recordings made before the spread was added carry only samples and mode; the parser leaves
// min and max equal to mode there, which reads as "constant" - the honest default, since those
// recordings say nothing either way.
// A conditional payout the recorder watched through its window and never saw: the Elementalist
// "Glow" spells pay 5 + Energy Storage/2 only when the target carries a condition no recording can
// see, so the recorder writes down each cast's answer -- an ENERGY_SAMPLE when it paid, this line
// when it did not. Recordings from 2026-10-06 on.
struct EnergyNoPay
{
    float time     = 0.f;
    int   skillId  = 0;
    int   casterId = 0;
};

// A RES_SAMPLE line (recorder 2026-10-14): the camera held a resurrected player and read his vitals.
//   RES_SAMPLE;skill;caster;agent;energy;maxEnergy;health;maxHealth;delay_ms
//              [;energyFrac;healthFrac;eSrc/hSrc[;energyDelta;deltaCount]]
// `time` is the reading, `delay_ms` after the player was seen alive (landing = time - delay).
// energy/maxEnergy are absolute only when `energySource` is "living" or "mapagent" with a maximum
// of at least 2; health/maxHealth when `healthSource` is "living" or "mapagent". `energyDelta` is
// the sum of the energy changes the server sent for the body while the camera held it, valid when
// `deltaCount` >= 1. Older recordings carry 9 or 12 fields; what they lack stays at its default.
struct ResurrectionSample
{
    float       time       = 0.f;
    int         skillId    = 0;
    int         casterId   = 0;
    int         agentId    = 0;
    int         energy     = -1;
    int         maxEnergy  = 0;
    int         health     = -1;
    int         maxHealth  = 0;
    int         delayMs    = 0;
    float       energyFrac = -1.f;
    float       healthFrac = -1.f;
    std::string energySource;   // "living", "mapagent", "fraction"; empty in the 9-field lines
    std::string healthSource;
    int         energyDelta = 0;
    int         deltaCount  = 0;   // 0: no delta seen (or a recording from before the field)

    float LandingTime() const { return time - (float)delayMs / 1000.f; }
    bool  EnergyAbsolute() const
    {
        return maxEnergy >= 2 && energy >= 0 && (energySource == "living" || energySource == "mapagent");
    }
    bool  HealthAbsolute() const
    {
        return maxHealth >= 1 && health >= 0 && (healthSource == "living" || healthSource == "mapagent");
    }
};

// A SKILL_DAMAGE line: the server naming the skill behind the damage packet an agent just took. It
// shares that packet's millisecond, and the server only sends it for the agent the recording camera
// follows.
struct SkillDamageEvent
{
    float time     = 0.f;
    int   victimId = 0;
    int   skillId  = 0;
};

// A visual_effect_events line (recorder 2026-10-07): a visual attached to or removed from an agent
// (VISUAL_ADD / VISUAL_REMOVE), a one-shot skill visual (VISUAL_ON_AGENT / VISUAL_ON_TARGET), or
// the agent's state bitmap (AGENT_STATE) at the packet's exact time.
struct VisualEffectEvent
{
    enum class Kind : uint8_t { Add, Remove, OnAgent, OnTarget, State };
    float time    = 0.f;
    Kind  kind    = Kind::Add;
    int   agentId = 0;
    int   value   = 0;   // the visual id, or the state bitmap
    int   otherId = 0;   // the second agent the packet names, 0 when none
};

// A PROJECTILE line: something the agent shot left its hands. The only record of when a ranged
// attack skill fires -- the server never sends ATTACK_SKILL_FINISHED for one.
struct ProjectileEvent
{
    float    time     = 0.f;
    int      sourceId = 0;
    float    flight   = 0.f;   // seconds in the air; 0 when not recorded
    float    destX    = 0.f;   // where it comes down, game coordinates
    float    destY    = 0.f;
    uint32_t look     = UINT32_MAX;   // the recording's projectile look id; UINT32_MAX when absent
    bool     isAttack = false;
};

// A PLAY_EFFECT line: a visual the server played at a map point (agent 0 when it has no source).
struct PlayEffectEvent
{
    float    time     = 0.f;
    int      agentId  = 0;
    uint32_t effectId = 0;
    float    x = 0.f, y = 0.f;
};

struct EnergyCoverage
{
    int skillId  = 0;
    int casterId = 0;
    int samples  = 0;
    int mode     = 0;
    int minValue = 0;
    int maxValue = 0;
};

// ---------------------------------------------------------------------------
// Flag events (from flag_events.txt — GvG flag StoC packets)
// ---------------------------------------------------------------------------

struct FlagPickupEvent
{
    float time = 0.f;
    int   item_id = 0;
    int   player_agent_id = 0;
    int   team_code = 0;
    std::string raw_line;
};

struct FlagDropEvent
{
    float time = 0.f;
    int   player_agent_id = 0;
    int   team_code = 0;
    std::string raw_line;
};

struct FlagStateEvent
{
    float    time = 0.f;
    int      team_code = 0;
    int      item_id = 0;
    uint32_t state = 0;
    std::string raw_line;
};

struct FlagItemEvent
{
    float    time = 0.f;
    int      item_id = 0;
    int      model_id = 0;
    uint32_t extra_id = 0;
    int      type = 0;
    std::string raw_line;
};

struct FlagStandEvent
{
    float time = 0.f;
    int   stand_agent_id = 0;
    int   sub_field = 0;
    int   value = 0;
    std::string raw_line;
};

struct FlagSpawnEvent
{
    float time = 0.f;
    int   agent_id = 0;
    int   unk = 0;
    int   object_id = 0;
    std::string raw_line;
};

struct FlagAnnounceEvent
{
    float time = 0.f;
    int   action = 0;      // 0=RETURN, 1=STICK
    int   template_id = 0;
    int   team = 0;        // 0=unknown, 1=blue, 2=red
    std::string raw_line;
};

struct FlagEventData
{
    std::vector<FlagPickupEvent>   pickups;
    std::vector<FlagDropEvent>     drops;
    std::vector<FlagStateEvent>    states;
    std::vector<FlagItemEvent>     items;
    std::vector<FlagStandEvent>    stands;
    std::vector<FlagSpawnEvent>    spawns;
    std::vector<FlagAnnounceEvent> announces;

    bool empty() const {
        return pickups.empty() && drops.empty() && states.empty()
            && items.empty() && stands.empty() && spawns.empty()
            && announces.empty();
    }
    int totalCount() const {
        return static_cast<int>(pickups.size() + drops.size() + states.size()
            + items.size() + stands.size() + spawns.size() + announces.size());
    }
};

// ---------------------------------------------------------------------------
// Flag item registry — which item ids are flags, and from when
// ---------------------------------------------------------------------------

// A FLAG_ITEM packet is the server announcing that an item id is a flag from
// that moment on. Ids are recycled between flags and map bundles, so asking
// whether one is a flag is only meaningful with a time attached: on Warrior's
// Isle a single id is routinely a repair kit for the first minutes of a match
// and a respawned flag afterwards.
class FlagItemRegistry
{
public:
    void Build(const std::vector<FlagItemEvent>& items, int mapId)
    {
        m_mapId = mapId;
        m_firstDeclared.clear();
        m_colourWords.clear();
        for (const auto& e : items)
        {
            uint32_t id = static_cast<uint32_t>(e.item_id);
            auto it = m_firstDeclared.find(id);
            if (it == m_firstDeclared.end() || e.time < it->second)
                m_firstDeclared[id] = e.time;
            if (e.extra_id == kRedFlagColourWord || e.extra_id == kBlueFlagColourWord)
                m_colourWords[id].emplace_back(e.time, static_cast<uint16_t>(e.extra_id));
        }
        for (auto& [id, words] : m_colourWords)
            std::sort(words.begin(), words.end());
    }

    // The team colour the server gave this flag item, as the client's old packed colour word (the
    // FLAG_ITEM packet's extra id): red 0xE038 (the identity), blue 0xE9A0. 0 when it never said.
    uint16_t ColourWordAt(uint32_t itemId, float time) const
    {
        auto it = m_colourWords.find(itemId);
        if (it == m_colourWords.end() || it->second.empty()) return 0;
        constexpr float kTolerance = 1.0f;
        uint16_t word = it->second.front().second;   // a snapshot stamped before the first packet
        for (const auto& [t, w] : it->second)
            if (t <= time + kTolerance) word = w;
        return word;
    }

    // [GIFT] The Gift of Battle windows of a Parting Gift match (FlagTimelineBuilder::BuildGifts).
    // Empty in every other match, which leaves every answer below exactly as it was.
    void SetGifts(std::vector<GiftWindow> gifts) { m_gifts = std::move(gifts); }

    bool IsGiftAt(uint32_t itemId, float time) const
    {
        if (itemId == 0 || m_gifts.empty()) return false;
        // The same slack the flag check allows: a snapshot can be stamped a hair off the packet.
        constexpr float kTolerance = 0.25f;
        for (const auto& g : m_gifts)
            if (g.itemId == itemId && time >= g.start - kTolerance && time <= g.end + kTolerance)
                return true;
        return false;
    }

    bool IsFlagAt(uint32_t itemId, float time) const
    {
        if (itemId == 0) return false;
        // A gift can inherit an id a flag had earlier in the match; while it is a gift it is not a flag.
        if (IsGiftAt(itemId, time)) return false;
        // Replays recorded before flag_events existed have nothing to go on, so
        // fall back to the per-map table there.
        if (m_firstDeclared.empty()) return IsFlagItemId(m_mapId, itemId);

        auto it = m_firstDeclared.find(itemId);
        if (it == m_firstDeclared.end()) return false;
        // An agent snapshot can be stamped a hair before the packet explaining it.
        constexpr float kTolerance = 1.0f;
        return it->second <= time + kTolerance;
    }

    // What the given item id is at the given moment. A Parting Gift gift is recognised first, since it
    // lands on any map; anything else carryable that is not a flag is whatever bundle the map hands out.
    BundleType Classify(uint32_t itemId, float time) const
    {
        if (itemId == 0) return BundleType::Unknown;
        if (IsGiftAt(itemId, time)) return BundleType::GiftOfBattle;
        if (IsFlagAt(itemId, time)) return BundleType::Flag;
        return MapBundleType(m_mapId);
    }

private:
    static constexpr uint32_t kRedFlagColourWord  = 57400;   // 0xE038
    static constexpr uint32_t kBlueFlagColourWord = 59808;   // 0xE9A0
    std::unordered_map<uint32_t, float> m_firstDeclared;
    std::unordered_map<uint32_t, std::vector<std::pair<float, uint16_t>>> m_colourWords;
    std::vector<GiftWindow> m_gifts;
    int m_mapId = 0;
};

// ---------------------------------------------------------------------------
// Bundle carry interval — tracks what a player is holding over time
// ---------------------------------------------------------------------------

struct BundleCarryInterval
{
    float      startTime = 0.f;
    float      endTime   = FLT_MAX;
    BundleType type      = BundleType::Unknown;
    int        itemAgentId = -1;
};

struct StoCData
{
    std::vector<AgentMovementEvent>     agentMovement;
    std::vector<SkillActivationEvent>   skill;
    std::vector<AttackSkillEvent>       attackSkill;
    std::vector<BasicAttackEvent>       basicAttack;
    std::vector<CombatEvent>            combat;
    std::vector<JumboMessageEvent>      jumbo;
    std::vector<UnknownEvent>           unknown;
    std::vector<StoCLordDamageEvent>    lordDamage;
    std::vector<LifecycleEvent>         lifecycle;
    std::vector<SpeechBubbleEvent>      speechBubbles;
    std::vector<MapObjectEvent>         mapObject;
    std::vector<DoorEvent>              doorEvents;
    FlagEventData                       flagEvents;
    std::vector<SoundLogEvent>          soundEvents;
    std::vector<ModelChangeEvent>       modelEvents;
    std::vector<EnergySample>           energySamples;
    std::vector<EnergyCoverage>         energyCoverage;
    std::vector<EnergyNoPay>            energyNoPay;
    std::vector<ResurrectionSample>     resurrectionSamples;
    std::vector<SkillDamageEvent>       skillDamage;
    std::vector<VisualEffectEvent>      visualEffects;
    std::vector<ProjectileEvent>        projectiles;
    std::vector<PlayEffectEvent>        playEffects;
    Equipment::Data                     equipment;
};

struct StoCParseProgress
{
    std::atomic<int>  files_done{ 0 };
    std::atomic<int>  files_total{ 0 };
    std::atomic<bool> finished{ false };
    std::atomic<bool> has_error{ false };

    std::mutex mutex;
    StoCData   data;
    std::vector<std::string> errors;
};

// ---------------------------------------------------------------------------

struct AgentParseProgress
{
    std::atomic<int> files_done{ 0 };
    std::atomic<int> files_total{ 0 };
    std::atomic<bool> finished{ false };
    std::atomic<bool> has_error{ false };

    std::mutex mutex;
    std::unordered_map<int, AgentReplayData> agents;
    std::vector<std::string> errors;
};

// ---------------------------------------------------------------------------
// Interpolation settings
// ---------------------------------------------------------------------------

enum class InterpolationMode : uint8_t { OriginalLinear, Improved };

struct InterpolationSettings
{
    InterpolationMode mode = InterpolationMode::OriginalLinear;
    bool  enabled              = true;   // master on/off (off = snap to nearest)
    bool  showRawSnapshots     = false;  // grey dots at raw snapshot positions
    bool  showInterpolatedLine = false;  // line between raw and interpolated
    bool  showMoveAnchors      = false;  // yellow dots at MOVE_TO_POINT targets
    bool  showCastingFreeze    = false;  // purple ring when agent is frozen by casting
    bool  showDeadFreeze       = false;  // black dot when agent is frozen by death
    float gapThreshold         = 0.4f;   // seconds; gaps larger than this trigger prediction
    float velocityInfluence    = 1.0f;   // 0..1 blending weight for MOVE_TO_POINT prediction
};

struct ReplayContext
{
    std::filesystem::path matchFolderPath;
    int mapId = 0;
    uint32_t datMapId = 0;
    bool mapLoaded = false;

    // Agent snapshot data (populated asynchronously)
    std::unordered_map<int, AgentReplayData> agents;
    bool agentsLoaded = false;
    std::shared_ptr<AgentParseProgress> agentParseProgress;

    // StoC event data (populated asynchronously)
    StoCData stocData;
    bool stocLoaded = false;
    std::shared_ptr<StoCParseProgress> stocParseProgress;

    float maxReplayTime = 0.f;

    // Per-map calibration transform (loaded from file, tunable at runtime)
    MapTransform mapTransform;

    // Interpolation configuration
    InterpolationSettings interpSettings;

    // Playback state (Phase 3 timeline controller)
    bool  isPlaying      = false;
    bool  loopPlayback   = false;
    float playbackSpeed  = 1.0f;
    int   speedIndex     = 3;        // index into kReplaySpeeds
};

// The playback speed steps, shared by the speed menu and the speed hotkeys.
inline constexpr float       kReplaySpeeds[]      = { 0.25f, 0.5f, 0.75f, 1.0f, 1.5f, 2.0f, 4.0f, 8.0f };
inline constexpr const char* kReplaySpeedLabels[] = { "0.25x","0.5x","0.75x","1x","1.5x","2x","4x","8x" };
inline constexpr int         kReplaySpeedCount    = 8;
