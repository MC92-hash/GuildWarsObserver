#pragma once

#include <cstdint>

// ---------------------------------------------------------------------------
// MAP PROPS THAT LOOP AN AMBIENT ANIMATION (2026-12-01): banners, sails, trees, plants, wheels...
// Every guild hall's props whose model moves bones on the ambient segment D2AA1677, on the
// gadget "on" segment 35E6AE29, or with no segment at all. Generated from the files (a census of
// the 16 halls); doors, gadget states driven by events and props the replay already animates
// elsewhere are not here. Each plays its loop range on the replay's timeline (MapRenderer:
// paused with the replay, at its speed, the same pose after a seek).
// ---------------------------------------------------------------------------
struct MapAmbientProp
{
    uint32_t file;
    uint32_t startUnits, endUnits;   // the loop, in animation units (100000 = 1 s)
};

inline constexpr MapAmbientProp kMapAmbientProps[] = {
    {0xCB05u, 16666u, 666666u},   // Hunter's Isle/Warrior's Isle/Wizard's Isle: ambient D2AA1677
    {0xE64Au, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x12FFEu, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x13004u, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x1310Bu, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x1BAE1u, 0u, 1200000u},   // Warrior's Isle: clip keys
    {0x1F1D1u, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x1F1D2u, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x1F1DFu, 33333u, 1000000u},   // Warrior's Isle: gadget on
    {0x1F1E2u, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x1F1E4u, 0u, 333333u},   // Warrior's Isle: ambient D2AA1677
    {0x1EB3Bu, 33333u, 1000000u},   // Hunter's Isle: gadget on
    {0x1B6C7u, 33333u, 1000000u},   // Wizard's Isle: gadget on
    {0x1B72Au, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B7B2u, 0u, 1666666u},   // Wizard's Isle: clip keys
    {0x1B7E2u, 0u, 1000000u},   // Wizard's Isle: ambient D2AA1677
    {0x1B7E6u, 0u, 1000000u},   // Wizard's Isle: ambient D2AA1677
    {0x1B837u, 0u, 1000000u},   // Wizard's Isle: ambient D2AA1677
    {0x1B839u, 0u, 1000000u},   // Wizard's Isle: ambient D2AA1677
    {0x1B83Eu, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B83Fu, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B87Bu, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B87Cu, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B87Du, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B8E2u, 0u, 433333u},   // Wizard's Isle: ambient D2AA1677
    {0x1B923u, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1B98Fu, 0u, 1666666u},   // Wizard's Isle: ambient D2AA1677
    {0x1BA17u, 0u, 1000000u},   // Wizard's Isle: ambient D2AA1677
    {0x1BA71u, 0u, 1000000u},   // Wizard's Isle: ambient D2AA1677
    {0x1E817u, 33333u, 1000000u},   // Burning Isle/Isle of the Dead: gadget on
    {0x1EEB1u, 0u, 1000000u},   // Burning Isle: clip keys
    {0x1F232u, 33333u, 1000000u},   // Burning Isle: gadget on
    {0x22123u, 0u, 6666667u},   // Burning Isle: ambient D2AA1677
    {0x22127u, 0u, 6666667u},   // Burning Isle: ambient D2AA1677
    // Frozen Isle's gate locks (0x2E72) and their chains (0x1795A, 0x1F24E) stay static: their "gadget on" loop swung the locks (owner, 2026-12-01).
    {0x4883u, 0u, 1666666u},   // Frozen Isle: ambient D2AA1677
    {0x163FBu, 16666u, 116666u},   // Frozen Isle: gadget on
    {0x1E980u, 33333u, 1000000u},   // Frozen Isle: gadget on
    {0x1C33Bu, 33333u, 1000000u},   // Nomad's Isle: gadget on
    {0x1E6FEu, 33333u, 1000000u},   // Nomad's Isle: gadget on
    {0x2A89u, 0u, 1000000u},   // Druid's Isle: clip keys
    {0x2A8Au, 0u, 1066666u},   // Druid's Isle: clip keys
    {0x2AAFu, 0u, 666666u},   // Druid's Isle: ambient D2AA1677
    {0x2BDCu, 0u, 200000u},   // Druid's Isle: ambient D2AA1677
    {0x2C68u, 0u, 666666u},   // Druid's Isle: ambient D2AA1677
    {0x1E786u, 33333u, 1000000u},   // Druid's Isle: gadget on
    {0x25AB4u, 0u, 4836666u},   // Isle of Meditation: clip keys
    {0x25AD4u, 0u, 666666u},   // Isle of Meditation: clip keys
    {0x25C48u, 0u, 1000000u},   // Isle of Meditation: ambient D2AA1677
    {0x25DC6u, 0u, 666666u},   // Isle of Meditation: clip keys
    {0x2874Du, 33333u, 1000000u},   // Isle of Meditation: gadget on
    {0x28776u, 0u, 866666u},   // Isle of Meditation: clip keys
    {0x2645Bu, 33333u, 1000000u},   // Isle of Weeping Stone: gadget on
    {0x14294u, 0u, 1000000u},   // Isle of Jade: clip keys
    {0x285F5u, 33333u, 1000000u},   // Isle of Jade: gadget on
    {0x285F8u, 33333u, 1000000u},   // Isle of Jade: gadget on
    // 0x32F1A (Uncharted Isle's beacon tower) stays static: its loop swung the whole tower; the effect player draws the flame (owner, 2026-12-01).
    {0x32F33u, 33333u, 1000000u},   // Uncharted Isle: gadget on
    {0x32F95u, 0u, 333333u},   // Uncharted Isle: ambient D2AA1677
    {0x32FA0u, 0u, 3333333u},   // Uncharted Isle: ambient D2AA1677
    {0x32FA1u, 0u, 3333333u},   // Isle of Solitude/Uncharted Isle: ambient D2AA1677
    {0x32FAFu, 0u, 3333333u},   // Isle of Solitude/Uncharted Isle: ambient D2AA1677
    {0x32FB4u, 0u, 583333u},   // Uncharted Isle: ambient D2AA1677
    {0x32FB8u, 0u, 1000000u},   // Uncharted Isle: clip keys
    {0x32FBBu, 0u, 3333333u},   // Uncharted Isle: ambient D2AA1677
    {0x32FBEu, 0u, 3333333u},   // Uncharted Isle: ambient D2AA1677
    {0x32FD2u, 0u, 1000000u},   // Uncharted Isle: clip keys
    {0x3301Du, 0u, 3333333u},   // Isle of Solitude/Uncharted Isle: ambient D2AA1677
    {0x3301Eu, 0u, 3333333u},   // Isle of Solitude/Uncharted Isle: ambient D2AA1677
    {0x3301Fu, 0u, 3333333u},   // Isle of Solitude/Uncharted Isle: ambient D2AA1677
    {0x3C16Bu, 0u, 1166666u},   // Uncharted Isle: ambient D2AA1677
    {0x3C190u, 0u, 333333u},   // Uncharted Isle: ambient D2AA1677
    {0x330C3u, 33333u, 1000000u},   // Isle of Wurms: gadget on
    {0x33162u, 0u, 3333333u},   // Isle of Wurms: ambient D2AA1677
    {0x33163u, 0u, 3333333u},   // Isle of Wurms: ambient D2AA1677
    {0x3319Au, 33333u, 1000000u},   // Isle of Wurms: gadget on
    {0x330DBu, 0u, 333333u},   // Corrupted Isle: ambient D2AA1677
    {0x3C207u, 33333u, 1000000u},   // Corrupted Isle: gadget on
    {0x3C22Eu, 0u, 1000000u},   // Corrupted Isle: clip keys
    {0x33013u, 0u, 1500000u},   // Isle of Solitude: ambient D2AA1677
    {0x33298u, 0u, 333333u},   // Isle of Solitude: ambient D2AA1677
    {0x3329Fu, 0u, 333333u},   // Isle of Solitude: ambient D2AA1677
    {0x332D0u, 0u, 2000000u},   // Isle of Solitude: ambient D2AA1677
    {0x332E0u, 0u, 333333u},   // Isle of Solitude: ambient D2AA1677
    {0x33307u, 0u, 1500000u},   // Isle of Solitude: ambient D2AA1677
    {0x33353u, 33333u, 1000000u},   // Isle of Solitude: gadget on
};

inline const MapAmbientProp* FindMapAmbientProp(uint32_t file)
{
    for (const MapAmbientProp& p : kMapAmbientProps)
        if (p.file == file)
            return &p;
    return nullptr;
}
