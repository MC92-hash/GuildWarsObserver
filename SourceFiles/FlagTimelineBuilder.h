#pragma once
#include "ReplayMapData.h"
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <cstdint>
#include <algorithm>
#include <cfloat>

// ---------------------------------------------------------------------------
// Flag Timeline — reconstructed from StoC flag_events.txt
// ---------------------------------------------------------------------------

enum class FlagTeam : uint8_t { Blue = 0, Red = 1 };

enum class FlagTimelineEventType : uint8_t {
    Spawn,        // flag appears at base (match start, after stick, after return)
    Pickup,       // same-team player picks up flag
    Drop,         // carrier drops flag (death or manual)
    Stick,        // carrier places flag on flagstand
    Return,       // opposing team touches dropped flag, teleports to base
    GroundSpawn   // flag appears on ground after drop
};

enum class FlagLocation : uint8_t {
    Base,         // sitting at team's neutral spawn point
    Carried,      // held by a player (no world agent)
    Ground,       // dropped on the ground
    Stand         // placed on a flagstand (tower or obelisk — check standAgentId)
};

enum class StandOwner : uint8_t { Neutral, Blue, Red };

// One entry per flag state change
struct FlagTimelineEvent {
    float                  time = 0.f;
    FlagTeam               flagTeam = FlagTeam::Blue;
    FlagTimelineEventType  eventType = FlagTimelineEventType::Spawn;
    FlagLocation           newLocation = FlagLocation::Base;

    int   actorAgentId    = -1;   // player who performed the action
    int   carrierAgentId  = -1;   // player carrying (-1 if not carried)
    float x = 0, y = 0, z = 0;   // world position (base/ground/stand coords)

    int   flagWorldAgentId = -1;  // ground agent ID when dropped
    int   standAgentId     = -1;  // flagstand gadget ID (for stick events)
};

// Per-team state machine output
struct FlagTeamTimeline {
    FlagTeam team = FlagTeam::Blue;
    float spawnX = 0, spawnY = 0, spawnZ = 0;

    std::vector<FlagTimelineEvent> events; // sorted by time

    FlagLocation locationAtTime(float t) const;
    int          carrierAtTime(float t) const;
    void         positionAtTime(float t, float& outX, float& outY, float& outZ) const;
};

// ---------------------------------------------------------------------------
// Non-flag bundles — vine seeds on Druid's Isle, repair kits on Warrior's Isle.
// They travel through the same StoC packets as flags, so they are reconstructed
// alongside them, but they behave alike and unlike flags: neither belongs to a
// team (either side can carry one), both get a fresh agent id every time they are
// dropped, and both are consumed for good once spent on the map object they feed.
// So they are tracked per item id rather than per team, and share one timeline.
// ---------------------------------------------------------------------------

enum class BundleLocation : uint8_t {
    Base,      // at its initial spawn point, untouched
    Carried,   // held by a player (no world agent exists)
    Ground,    // dropped, a new world agent exists
    Consumed   // spent on a bridge / catapult; gone for the rest of the match
};

struct BundleTimelineEvent {
    float          time = 0.f;
    BundleLocation newLocation = BundleLocation::Base;

    int   actorAgentId   = -1;   // player who picked up / dropped / spent it
    int   carrierAgentId = -1;   // player carrying (-1 if not carried)
    float x = 0, y = 0, z = 0;   // world position

    // True when a pickup packet named the carrier, false when it was inferred from
    // proximity. Good enough to draw either way, but only a named carrier may
    // override the flag state machine.
    bool  carrierConfirmed = false;

    int   worldAgentId = -1;     // ground agent id after a drop
};

struct BundleTimeline {
    int        itemId = 0;       // 47/48 on Druid's Isle, 59/60 on Warrior's Isle
    BundleType type = BundleType::Unknown;
    float spawnX = 0, spawnY = 0, spawnZ = 0;
    bool  spawnResolved = false; // false when no world agent revealed the spawn point

    std::vector<BundleTimelineEvent> events; // sorted by time

    BundleLocation locationAtTime(float t) const;
    int            carrierAtTime(float t) const;
    void           positionAtTime(float t, float& outX, float& outY, float& outZ) const;
};

// Flagstand control change
struct StandControlEvent {
    float      time = 0.f;
    StandOwner owner = StandOwner::Neutral;
    int        standAgentId = -1;
    float      moraleExpiry = 0.f;  // time when the 120s morale boost ends
};

struct StandTimeline {
    float standX = 0, standY = 0, standZ = 0;
    int   standAgentId = -1;
    std::vector<StandControlEvent> events;

    StandOwner ownerAtTime(float t) const;
};

// A ritualist urn in its carrier's hands, from the cast that created it until it
// is put down. endTime is -1 when the recording ends with it still held.
struct AshesHold {
    float startTime = 0.f;
    float endTime   = -1.f;
    int   skillId        = 0;
    int   carrierAgentId = -1;
};

// The world item an urn leaves behind for the moment it is on the ground. Ashes
// are destroyed on landing, so the span is very short — under two seconds, and
// usually a single snapshot. Kept so the item can be told apart from a carryable
// and named where it fell.
struct AshesDrop {
    float startTime = 0.f;
    float endTime   = 0.f;
    float x = 0, y = 0, z = 0;
    int   skillId        = 0;
    int   carrierAgentId = -1;
};

// Top-level output
struct FlagTimeline {
    FlagTeamTimeline teams[2];  // [0]=blue, [1]=red
    StandTimeline    stand;     // tower flagstand
    StandTimeline    obelisk;   // obelisk flagstand (Isle of Meditation); stays empty on other maps
    std::vector<FlagTimelineEvent> allEvents; // merged, sorted chronologically
    std::unordered_set<int> allFlagItemIds;   // all item_ids from FLAG_ITEM events
    // Vine seeds / repair kits; empty on maps without them.
    std::vector<BundleTimeline> bundles;
    // [GIFT] Parting Gift (December): one timeline per Gift of Battle, not per item id - the ids are
    // recycled from one gift to the next. Ground -> Carried -> Consumed (used or vanished), with a
    // Ground again when its carrier dies holding it. Empty in every other month.
    std::vector<BundleTimeline> gifts;
    // Ritualist urns, on every map — they are not carryables, but they have to
    // be recognised here or they are reconstructed as one.
    std::vector<AshesHold> ashesHolds;
    std::vector<AshesDrop> ashesDrops;
    bool valid = false;
};

// Builder — reconstructs FlagTimeline from raw StoC data
class FlagTimelineBuilder {
public:
    struct Input {
        const FlagEventData*                            flagEvents = nullptr;
        const std::vector<LifecycleEvent>*              lifecycle  = nullptr;
        const std::vector<MapObjectEvent>*              mapObject  = nullptr;
        // Needed to tell a bundle that was spent on its map object (a vine bridge
        // growing, a catapult being repaired) from one merely dropped on the ground.
        const std::vector<DoorEvent>*                   doorEvents = nullptr;
        const std::unordered_map<int, AgentReplayData>* agents     = nullptr;
        // Ritualist item spells are the only way ashes reach a player's hands, so
        // this is what separates a dropped urn from a dropped carryable.
        const std::vector<SkillActivationEvent>*        skills     = nullptr;
        // Tells flags from map bundles. Item ids are recycled between the two, so
        // without this every classification here is a coin flip.
        const FlagItemRegistry*                         flagItems  = nullptr;
        // [GIFT] The match's Gift of Battle timelines (BuildGifts), carried into the result as they
        // are. Their windows must already be in flagItems, so no phase here takes a gift for a flag
        // or for the map's own bundle.
        const std::vector<BundleTimeline>*              gifts      = nullptr;
        int mapId = 0;
    };

    static FlagTimeline Build(const Input& input);

    // [GIFT] Parting Gift (December flux): every death drops a Gift of Battle on the corpse. Call only in
    // a Parting Gift match; agents must already be split into incarnations and the lifecycle remapped.
    struct GiftInput {
        const std::unordered_map<int, AgentReplayData>* agents     = nullptr;
        const std::vector<LifecycleEvent>*              lifecycle  = nullptr;   // may be empty
        const FlagEventData*                            flagEvents = nullptr;   // the pickup packets
        const Equipment::Data*                          equipment  = nullptr;   // names a picked-up gift
    };
    static std::vector<BundleTimeline> BuildGifts(const GiftInput& input);
    // The stretch of the match each gift existed for, for FlagItemRegistry::SetGifts.
    static std::vector<GiftWindow> GiftWindows(const std::vector<BundleTimeline>& gifts);
    // Each stretch a player held a gift: from the pickup to the drop that used it (`used`), to the
    // landing that took it from him (a death), or FLT_MAX when the recording ends with it held.
    // Sorted by start.
    struct GiftCarry { int carrier = -1; float start = 0.f; float end = FLT_MAX; bool used = false; };
    static std::vector<GiftCarry> GiftCarries(const std::vector<BundleTimeline>& gifts);
};
