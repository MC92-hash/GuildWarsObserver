#include "pch.h"
#include "TeamColors.h"
#include "FlagTimelineBuilder.h"
#include "RitualistAshes.h"
#include <algorithm>
#include <unordered_map>

// ---------------------------------------------------------------------------
// Query functions
// ---------------------------------------------------------------------------

static int BinarySearchLatest(const auto& events, float t)
{
    if (events.empty()) return -1;
    if (t < events.front().time) return -1;
    int lo = 0, hi = static_cast<int>(events.size()) - 1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if (events[mid].time <= t) lo = mid; else hi = mid - 1;
    }
    return lo;
}

FlagLocation FlagTeamTimeline::locationAtTime(float t) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) return FlagLocation::Base;
    return events[idx].newLocation;
}

int FlagTeamTimeline::carrierAtTime(float t) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) return -1;
    return events[idx].carrierAgentId;
}

void FlagTeamTimeline::positionAtTime(float t, float& outX, float& outY, float& outZ) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) {
        outX = spawnX; outY = spawnY; outZ = spawnZ;
        return;
    }
    outX = events[idx].x;
    outY = events[idx].y;
    outZ = events[idx].z;
}

BundleLocation BundleTimeline::locationAtTime(float t) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) return BundleLocation::Base;
    return events[idx].newLocation;
}

int BundleTimeline::carrierAtTime(float t) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) return -1;
    return events[idx].carrierAgentId;
}

void BundleTimeline::positionAtTime(float t, float& outX, float& outY, float& outZ) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) {
        outX = spawnX; outY = spawnY; outZ = spawnZ;
        return;
    }
    outX = events[idx].x;
    outY = events[idx].y;
    outZ = events[idx].z;
}

StandOwner StandTimeline::ownerAtTime(float t) const
{
    int idx = BinarySearchLatest(events, t);
    if (idx < 0) return StandOwner::Neutral;
    return events[idx].owner;
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

static constexpr uint32_t kBlueExtraId = 59808;
static constexpr uint32_t kRedExtraId  = 57400;

static constexpr int kTeamCodeBlue = 20;
static constexpr int kTeamCodeRed  = 21;

static FlagTeam TeamFromExtraId(uint32_t extraId)
{
    return (extraId == kRedExtraId) ? FlagTeam::Red : FlagTeam::Blue;
}

static int TeamIndex(FlagTeam t) { return static_cast<int>(t); }

static int ResolveTeamFromItemMap(int itemId, const std::unordered_map<int, FlagTeam>& itemTeamMap)
{
    auto it = itemTeamMap.find(itemId);
    if (it != itemTeamMap.end()) return TeamIndex(it->second);
    return -1;
}

static int ResolveTeamFromPlayer(int playerAgentId, const std::unordered_map<int, AgentReplayData>* agents)
{
    if (!agents) return -1;
    auto it = agents->find(playerAgentId);
    if (it == agents->end()) return -1;
    return Team::Index01(it->second.teamId);
}

static int ResolveTeamFromCode(int teamCode)
{
    if (teamCode == kTeamCodeBlue) return 0;
    if (teamCode == kTeamCodeRed)  return 1;
    return -1;
}

static bool GetAgentPosition(int agentId, const std::unordered_map<int, AgentReplayData>* agents,
                             float time, float& outX, float& outY, float& outZ)
{
    if (!agents) return false;
    auto it = agents->find(agentId);
    if (it == agents->end() || it->second.snapshots.empty()) return false;
    const auto& snaps = it->second.snapshots;

    if (snaps.size() == 1 || time <= snaps.front().time) {
        outX = snaps.front().x; outY = snaps.front().y; outZ = snaps.front().z;
        return true;
    }
    if (time >= snaps.back().time) {
        outX = snaps.back().x; outY = snaps.back().y; outZ = snaps.back().z;
        return true;
    }

    int lo = 0, hi = static_cast<int>(snaps.size()) - 1;
    while (lo < hi) {
        int mid = lo + (hi - lo + 1) / 2;
        if (snaps[mid].time <= time) lo = mid; else hi = mid - 1;
    }
    outX = snaps[lo].x; outY = snaps[lo].y; outZ = snaps[lo].z;
    return true;
}

static bool GetAgentFirstPos(int agentId, const std::unordered_map<int, AgentReplayData>* agents,
                             float& outX, float& outY, float& outZ)
{
    if (!agents) return false;
    auto it = agents->find(agentId);
    if (it == agents->end() || it->second.snapshots.empty()) return false;
    outX = it->second.snapshots.front().x;
    outY = it->second.snapshots.front().y;
    outZ = it->second.snapshots.front().z;
    return true;
}

static bool FindLifecycleAddPos(int agentId, float time,
                                const std::vector<LifecycleEvent>* lifecycle,
                                float& outX, float& outY)
{
    if (!lifecycle) return false;
    for (auto& ev : *lifecycle) {
        if (ev.isAdd && ev.agent_id == agentId && std::abs(ev.time - time) < 1.0f) {
            outX = ev.x;
            outY = ev.y;
            return true;
        }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Build
// ---------------------------------------------------------------------------

FlagTimeline FlagTimelineBuilder::Build(const Input& input)
{
    FlagTimeline result;
    result.valid = false;
    // [GIFT] Built beforehand from the agents alone, so they stand even without a flag stream.
    if (input.gifts) result.gifts = *input.gifts;

    if (!input.flagEvents || input.flagEvents->empty())
        return result;

    const auto& fe = *input.flagEvents;

    // Item ids are recycled between flags and the map's own bundle, so every
    // "what is this item" question below has to carry the time it is asked about.
    FlagItemRegistry localRegistry;
    if (!input.flagItems) localRegistry.Build(fe.items, input.mapId);
    const FlagItemRegistry& itemReg = input.flagItems ? *input.flagItems : localRegistry;

    // Phase 1: Collect all flag item_ids (team map built incrementally in Phase 4)
    std::unordered_map<int, FlagTeam> itemTeamMap;
    for (auto& e : fe.items)
        result.allFlagItemIds.insert(e.item_id);

    // Phase 2: Resolve base spawn positions
    // Strategy: for each team's first FLAG_ITEM, find its world agent via
    // lifecycle AGENT_ADD, then read the spawn coordinates. Multiple fallbacks.
    bool spawnResolved[2] = { false, false };

    for (auto& e : fe.items) {
        int ti = -1;
        if (e.extra_id == kBlueExtraId) ti = 0;
        else if (e.extra_id == kRedExtraId) ti = 1;
        if (ti < 0) continue;
        if (spawnResolved[ti]) continue;

        // Try 1: lifecycle AGENT_ADD with flag type_code near this time
        if (input.lifecycle) {
            for (auto& lc : *input.lifecycle) {
                if (!lc.isAdd) continue;
                if (std::abs(lc.time - e.time) > 2.0f) continue;
                if (itemReg.IsFlagAt(static_cast<uint32_t>(lc.type_code), lc.time)) {
                    result.teams[ti].spawnX = lc.x;
                    result.teams[ti].spawnY = lc.y;
                    result.teams[ti].spawnZ = 0;
                    float ax, ay, az;
                    if (GetAgentFirstPos(lc.agent_id, input.agents, ax, ay, az))
                        result.teams[ti].spawnZ = az;
                    spawnResolved[ti] = true;
                    break;
                }
            }
        }

        // Try 2: any lifecycle AGENT_ADD near FLAG_ITEM time whose agent has
        // a matching item_id in its snapshots (catches non-standard type_codes)
        if (!spawnResolved[ti] && input.lifecycle && input.agents) {
            for (auto& lc : *input.lifecycle) {
                if (!lc.isAdd) continue;
                if (std::abs(lc.time - e.time) > 2.0f) continue;
                auto ait = input.agents->find(lc.agent_id);
                if (ait == input.agents->end() || ait->second.snapshots.empty()) continue;
                if (ait->second.snapshots.front().item_id == static_cast<uint32_t>(e.item_id)) {
                    result.teams[ti].spawnX = lc.x;
                    result.teams[ti].spawnY = lc.y;
                    result.teams[ti].spawnZ = ait->second.snapshots.front().z;
                    spawnResolved[ti] = true;
                    break;
                }
            }
        }

        // Try 3: scan agent snapshots for an agent whose item_id matches
        if (!spawnResolved[ti] && input.agents) {
            for (auto& [aid, ard] : *input.agents) {
                if (ard.snapshots.empty()) continue;
                if (ard.snapshots.front().item_id == static_cast<uint32_t>(e.item_id)) {
                    result.teams[ti].spawnX = ard.snapshots.front().x;
                    result.teams[ti].spawnY = ard.snapshots.front().y;
                    result.teams[ti].spawnZ = ard.snapshots.front().z;
                    spawnResolved[ti] = true;
                    break;
                }
            }
        }

        // Try 4: use item_id directly as agent_id (initial flag agent_id == item_id)
        if (!spawnResolved[ti]) {
            float ax, ay, az;
            if (GetAgentFirstPos(e.item_id, input.agents, ax, ay, az)) {
                result.teams[ti].spawnX = ax;
                result.teams[ti].spawnY = ay;
                result.teams[ti].spawnZ = az;
                spawnResolved[ti] = true;
            }
        }
    }

    // Phase 3: Resolve flagstand position and agent ID
    // The tower flagstand is identified by value=120000 (morale timer) in FLAG_STAND events.
    // Other stand_agent_ids (e.g. 1, 2) are neutral flag spawn points, not the tower.
    int towerStandId = -1;
    for (auto& e : fe.stands) {
        if (e.value == 120000) { towerStandId = e.stand_agent_id; break; }
    }
    // Fallback: find a "Tower Flag Stand" gadget in the agents map
    if (towerStandId < 0 && input.agents) {
        for (auto& [aid, ard] : *input.agents) {
            if (ard.categoryName == "Tower Flag Stand" && !ard.snapshots.empty()) {
                towerStandId = aid;
                break;
            }
        }
    }
    if (towerStandId >= 0) {
        result.stand.standAgentId = towerStandId;
        float sx, sy, sz;
        if (GetAgentFirstPos(towerStandId, input.agents, sx, sy, sz)) {
            result.stand.standX = sx;
            result.stand.standY = sy;
            result.stand.standZ = sz;
        }
    }

    // Phase 3b: Resolve obelisk flagstand position and agent ID
    int obeliskStandId = -1;
    if (input.agents) {
        for (auto& [aid, ard] : *input.agents) {
            if (ard.categoryName == "Obelisk Flag Stand" && !ard.snapshots.empty()) {
                obeliskStandId = aid;
                break;
            }
        }
    }
    if (obeliskStandId >= 0) {
        result.obelisk.standAgentId = obeliskStandId;
        float sx, sy, sz;
        if (GetAgentFirstPos(obeliskStandId, input.agents, sx, sy, sz)) {
            result.obelisk.standX = sx;
            result.obelisk.standY = sy;
            result.obelisk.standZ = sz;
        }
    }

    // Phase 3b: Ritualist urns. Ashes enter a player's hands only by casting an
    // item spell, never by picking anything up, so each hold is matched back to
    // the cast that created it. Only the *start* of the hold is matched: casting
    // takes up to six seconds and other skills stretch it, but how long the urn
    // is then carried is unbounded, so the end comes from the carrier's own
    // snapshots instead of any timer.
    // Every ashes cast, kept whether or not a hold was ever seen for it. Ashes are
    // routinely cast and dropped again inside a single snapshot interval — that is
    // the whole point of Kaolai — so the hold leaves no trace in the carrier's
    // snapshots and only the cast itself remains as evidence.
    std::vector<std::pair<float, int>> ashesCasts;   // (time, caster)

    if (input.skills && input.agents)
    {
        // Generous enough for the longest item spell plus whatever is slowing the
        // caster down; a cast is consumed once matched, so a single one cannot
        // account for two holds.
        constexpr float kMaxCastSeconds = 10.f;

        std::unordered_map<int, std::vector<std::pair<float, int>>> castsByCaster;
        for (const auto& ev : *input.skills) {
            if (!LookupAshesSkill(ev.skill_id)) continue;
            castsByCaster[ev.caster_id].emplace_back(ev.time, ev.skill_id);
            ashesCasts.emplace_back(ev.time, ev.caster_id);
        }
        std::sort(ashesCasts.begin(), ashesCasts.end());

        for (auto& [casterId, casts] : castsByCaster)
        {
            auto ait = input.agents->find(casterId);
            if (ait == input.agents->end()) continue;
            const auto& snaps = ait->second.snapshots;
            if (snaps.size() < 2) continue;

            std::sort(casts.begin(), casts.end());
            std::vector<char> used(casts.size(), 0);

            auto holdsBundle = [](const AgentSnapshot& s) {
                return s.weapon_type == 0 && s.weapon_item_type == kBundleHeldItemType;
            };

            int   heldSkill = 0;
            float heldSince = 0.f;
            for (size_t i = 1; i < snaps.size(); i++)
            {
                const bool was = holdsBundle(snaps[i - 1]);
                const bool now = holdsBundle(snaps[i]);

                if (!was && now) {
                    // Newest unconsumed cast that could still be this hold.
                    heldSkill = 0;
                    heldSince = snaps[i].time;
                    for (size_t c = casts.size(); c-- > 0; ) {
                        if (used[c]) continue;
                        if (casts[c].first > snaps[i].time) continue;
                        if (casts[c].first < snaps[i].time - kMaxCastSeconds) break;
                        used[c] = 1;
                        heldSkill = casts[c].second;
                        break;
                    }
                }
                else if (was && !now && heldSkill) {
                    AshesHold hold;
                    hold.startTime      = heldSince;
                    hold.endTime        = snaps[i].time;
                    hold.skillId        = heldSkill;
                    hold.carrierAgentId = casterId;
                    result.ashesHolds.push_back(hold);
                    heldSkill = 0;
                }
            }

            // Still holding when the recording stopped.
            if (heldSkill) {
                AshesHold hold;
                hold.startTime      = heldSince;
                hold.endTime        = -1.f;
                hold.skillId        = heldSkill;
                hold.carrierAgentId = casterId;
                result.ashesHolds.push_back(hold);
            }
        }

        std::sort(result.ashesHolds.begin(), result.ashesHolds.end(),
                  [](const AshesHold& a, const AshesHold& b) { return a.startTime < b.startTime; });
    }

    // True for the world item an urn leaves behind for the instant it is on the
    // ground. Measured against the recordings: a dropped urn appears within 80
    // units of its carrier and inside a tenth of a second, while the nearest
    // unrelated item to show up near a ritualist was 1800 units away.
    //
    // The carrier's position is resampled at the item's own timestamp rather than
    // read off the drop: the release is only seen at whatever snapshot follows it,
    // by which point a running carrier can be hundreds of units past the spot
    // where the urn actually landed.
    //
    // A carryable dropped by that same ritualist is unaffected — its hold began
    // with a pickup, so no cast was ever matched to it and it produces no drop.
    // Match the world items those urns leave behind. Measured against the
    // recordings: a dropped urn appears within 80 units of its carrier and inside
    // a tenth of a second, while the nearest unrelated item to show up near a
    // ritualist was 1800 units away.
    //
    // The carrier's position is resampled at the item's own timestamp rather than
    // read off the release: the release is only seen at whatever snapshot follows
    // it, by which point a running carrier can be hundreds of units past the spot
    // where the urn actually landed.
    //
    // A carryable dropped by that same ritualist is unaffected — its hold began
    // with a pickup, so no cast was ever matched to it and it produces no hold.
    //
    // Runs for every map, not just the ones handing out bundles: the urn has to be
    // recognised anywhere for it to be drawn and named as one.
    std::unordered_set<int> ashesItemAgents;
    if (input.agents && !(result.ashesHolds.empty() && ashesCasts.empty()))
    {
        constexpr float kDropWindow  = 3.f;
        constexpr float kDropRadius  = 400.f;
        // Cast to urn-on-the-ground when the hold was never sampled: the longest
        // item spell plus a moment to put it down. A hold that outlasts this is
        // long enough to be sampled, and is caught by its release instead.
        constexpr float kCastToDropWindow = 10.f;

        for (const auto& [aid, ard] : *input.agents)
        {
            if (ard.snapshots.empty()) continue;
            const auto& s0 = ard.snapshots.front();
            if (s0.item_id == 0) continue;
            // [GIFT] A ritualist dying with an urn drops it beside the Gifts of Battle that the deaths
            // around him spill on the same spot: those are gifts, not his urn.
            if (itemReg.IsGiftAt(s0.item_id, s0.time)) continue;

            auto nearCarrier = [&](int carrierId) {
                float px, py, pz;
                if (!GetAgentPosition(carrierId, input.agents, s0.time, px, py, pz)) return false;
                const float dx = px - s0.x, dy = py - s0.y;
                return dx * dx + dy * dy <= kDropRadius * kDropRadius;
            };

            int matchedSkill = 0, matchedCarrier = -1;
            for (const auto& h : result.ashesHolds) {
                if (h.endTime < 0.f) continue;
                if (std::abs(h.endTime - s0.time) > kDropWindow) continue;
                if (!nearCarrier(h.carrierAgentId)) continue;
                matchedSkill = h.skillId; matchedCarrier = h.carrierAgentId;
                break;
            }
            if (!matchedSkill) {
                for (const auto& [castTime, casterId] : ashesCasts) {
                    if (s0.time < castTime || s0.time > castTime + kCastToDropWindow) continue;
                    if (!nearCarrier(casterId)) continue;
                    matchedCarrier = casterId;
                    // The cast's own skill, since no hold was ever seen for it.
                    for (const auto& ev : *input.skills)
                        if (ev.caster_id == casterId && ev.time == castTime &&
                            LookupAshesSkill(ev.skill_id)) { matchedSkill = ev.skill_id; break; }
                    break;
                }
            }
            if (!matchedSkill) continue;

            ashesItemAgents.insert(aid);

            AshesDrop drop;
            drop.startTime      = s0.time;
            drop.endTime        = ard.snapshots.back().time;
            drop.x = s0.x; drop.y = s0.y; drop.z = s0.z;
            drop.skillId        = matchedSkill;
            drop.carrierAgentId = matchedCarrier;
            result.ashesDrops.push_back(drop);
        }

        std::sort(result.ashesDrops.begin(), result.ashesDrops.end(),
                  [](const AshesDrop& a, const AshesDrop& b) { return a.startTime < b.startTime; });
    }

    // Phase 3c: Resolve non-flag bundles (vine seeds, repair kits). They travel
    // through the same pickup/drop packets as flags, so they have to be
    // reconstructed here or they would be mistaken for flag carries.
    //
    // Which ids belong to bundles has to be read off the world agents rather than
    // a table: the server recycles ids, so the same number can be a repair kit for
    // the first minutes of a match and a respawned flag afterwards. An agent is a
    // bundle when its id was not a declared flag at the moment the agent appeared.
    BundleType mapBundle = MapBundleType(input.mapId);

    // The strongbox burst a dying guild lord spills is recognised below, and has to
    // stay recognised in Phase 3d: the spans there are read off the same agents, so
    // a loot drop that inherited a bundle's item id would otherwise come back as one
    // last sighting of the bundle. Declared out here so both phases share it.
    constexpr float kStrongboxNearDrop = 3.f;
    std::vector<float> strongboxDrops;

    if (mapBundle != BundleType::Unknown && input.agents)
    {
        struct Candidate { int itemId; float firstSeen; float x, y, z; };
        std::vector<Candidate> found;

        for (auto& [aid, ard] : *input.agents) {
            if (ard.snapshots.empty()) continue;
            const auto& s0 = ard.snapshots.front();
            if (s0.item_id == 0) continue;
            if (itemReg.IsFlagAt(s0.item_id, s0.time)) continue;
            if (ashesItemAgents.count(aid)) continue;
            // [GIFT] A Gift of Battle is not the map's bundle; it has its own timeline.
            if (itemReg.IsGiftAt(s0.item_id, s0.time)) continue;

            int itemId = static_cast<int>(s0.item_id);
            auto it = std::find_if(found.begin(), found.end(),
                [&](const Candidate& c) { return c.itemId == itemId; });
            if (it == found.end())
                found.push_back({ itemId, s0.time, s0.x, s0.y, s0.z });
            else if (s0.time < it->firstSeen)
                *it = { itemId, s0.time, s0.x, s0.y, s0.z };
        }

        // Killing the Guild Lord ends the match and spills the guild's strongboxes:
        // half a dozen or more items hit the ground in the same instant, each with its
        // own fresh id, and none of them is ever picked up. Nothing in the item record
        // marks them as loot — their ids look exactly like a bundle's, so each one
        // otherwise becomes its own "Repair Kit" marker for the whole replay. What sets
        // them apart is that they arrive together and they arrive late.
        //
        // The burst is timed off the lifecycle stream, not off the agents: every drop
        // shares one AGENT_ADD timestamp there, whereas the agents' own first snapshots
        // scatter over a couple of seconds around it and cannot be grouped reliably.
        // Real carryables trickle in one or two at a time; the closest genuine case is
        // Druid's Isle, whose four vine seeds spawn together at match start, so the
        // burst has to be bigger than that *and* land near the end of the recording.
        //
        // Matched per sighting rather than per id: the server recycles ids, so a
        // strongbox can carry the same id as a real bundle from earlier in the match,
        // and discarding that id outright would take the genuine kit with it.
        constexpr int   kItemTypeCode       = 4;
        constexpr int   kStrongboxMinBurst  = 5;
        constexpr float kStrongboxEndWindow = 15.f;

        float recordingEnd = 0.f;
        for (auto& [aid, ard] : *input.agents)
            if (!ard.snapshots.empty())
                recordingEnd = std::max(recordingEnd, ard.snapshots.back().time);

        std::vector<float> itemAddTimes;
        if (input.lifecycle)
            for (const auto& ev : *input.lifecycle)
                if (ev.isAdd && ev.type_code == kItemTypeCode)
                    itemAddTimes.push_back(ev.time);
        std::sort(itemAddTimes.begin(), itemAddTimes.end());

        for (size_t i = 0; i < itemAddTimes.size(); ) {
            size_t j = i;
            while (j < itemAddTimes.size() && itemAddTimes[j] == itemAddTimes[i]) j++;
            if (static_cast<int>(j - i) >= kStrongboxMinBurst &&
                itemAddTimes[i] >= recordingEnd - kStrongboxEndWindow)
                strongboxDrops.push_back(itemAddTimes[i]);
            i = j;
        }

        if (!strongboxDrops.empty())
            std::erase_if(found, [&](const Candidate& c) {
                for (float t : strongboxDrops)
                    if (std::abs(c.firstSeen - t) <= kStrongboxNearDrop) return true;
                return false;
            });

        std::sort(found.begin(), found.end(),
            [](const Candidate& a, const Candidate& b) { return a.itemId < b.itemId; });

        for (auto& c : found) {
            BundleTimeline bt;
            bt.itemId = c.itemId;
            bt.type   = mapBundle;
            bt.spawnX = c.x; bt.spawnY = c.y; bt.spawnZ = c.z;
            bt.spawnResolved = true;
            result.bundles.push_back(bt);
        }
    }

    // Phase 3d: Build each bundle's timeline from its own world agents. A bundle
    // only has an agent while it is lying on the ground, so each agent's snapshot
    // span is one "on the ground" interval and the gaps between them are carries.
    // This is the same data Phase 3c reads, which avoids depending on lifecycle
    // agent ids: those are rewritten by SplitRecycledAgents before the builder ever
    // sees them. The flag packets cannot drive this: FLAG_DROP is never sent for
    // bundles and the weapon_type transitions the flag machine relies on are not
    // always recorded.
    if (!result.bundles.empty() && input.agents)
    {
        // Snapshots stop at the end of the recording, so a bundle still lying on the
        // ground then must not be turned into a carry.
        float replayEnd = 0.f;
        for (auto& [aid, ard] : *input.agents) {
            if (ard.snapshots.empty()) continue;
            replayEnd = std::max(replayEnd, ard.snapshots.back().time);
        }

        // A ground span ends for two very different reasons: somebody took the
        // bundle, or the recording simply stopped hearing about it because no
        // observed player was near enough. Only the first sends AGENT_REMOVE, and
        // reading the second as a pickup glues the bundle to a player who never
        // touched it for the rest of the match.
        bool haveLifecycle = input.lifecycle && !input.lifecycle->empty();

        auto findRemoveTime = [&](int agentId, float notBefore) -> float {
            if (!haveLifecycle) return -1.f;
            for (auto& lc : *input.lifecycle) {
                if (lc.isAdd) continue;
                if (lc.agent_id != agentId) continue;
                if (lc.time < notBefore) continue;
                return lc.time;
            }
            return -1.f;
        };

        // A bundle is consumed rather than merely dropped when the map object it
        // feeds reacts: a vine bridge growing (animation_type 16) for a seed, a
        // catapult being repaired (animation_type 2) for a repair kit. A seed goes
        // into the bridge the instant it leaves the ground, but a repair kit is
        // carried to the catapult, so the reaction can come a minute after the
        // pickup and the search has to run forward rather than around the pickup.
        // Each object is fed by exactly one bundle, so claim the event to stop two
        // bundles both matching it. The events show up in either stream depending
        // on the map, so both are searched.
        auto consumerType = [](BundleType bt) {
            return (bt == BundleType::VineSeed) ? 16 : 2;
        };
        std::vector<char> doorClaimed, objClaimed;
        if (input.doorEvents) doorClaimed.assign(input.doorEvents->size(), 0);
        if (input.mapObject)  objClaimed.assign(input.mapObject->size(), 0);

        // Earliest unclaimed reaction at or after `from`, or -1 if there is none.
        auto claimConsumerAfter = [&](float from, int animType) -> float {
            float    best       = -1.f;
            uint32_t bestObject = 0;
            bool     haveBest   = false;

            auto scan = [&](auto* list, std::vector<char>& claimed) {
                if (!list) return;
                for (size_t i = 0; i < list->size(); ++i) {
                    const auto& ev = (*list)[i];
                    if (claimed[i]) continue;
                    if (ev.isState) continue;
                    if (ev.animation_type != animType) continue;
                    if (ev.animation_stage != 2) continue;
                    if (ev.time < from - 1.0f) continue;
                    if (haveBest && ev.time >= best) continue;
                    best       = ev.time;
                    bestObject = ev.object_id;
                    haveBest   = true;
                }
            };
            scan(input.doorEvents, doorClaimed);
            scan(input.mapObject, objClaimed);

            if (!haveBest) return -1.f;

            // One reaction, but the recorder files it in both streams, so claiming a
            // single row leaves its twin free for the next bundle to read as a second
            // consumption that never happened. Claim every copy of the same reaction
            // - same object, same instant - at once.
            auto claimAll = [&](auto* list, std::vector<char>& claimed) {
                if (!list) return;
                for (size_t i = 0; i < list->size(); ++i) {
                    const auto& ev = (*list)[i];
                    if (claimed[i] || ev.isState) continue;
                    if (ev.animation_type != animType) continue;
                    if (ev.animation_stage != 2) continue;
                    if (ev.object_id != bestObject) continue;
                    if (std::abs(ev.time - best) > 1e-3f) continue;
                    claimed[i] = 1;
                }
            };
            claimAll(input.doorEvents, doorClaimed);
            claimAll(input.mapObject, objClaimed);

            return best;
        };

        // A player already holding a flag has no free hands, so they cannot be the
        // one who took the bundle. Naming one anyway is the most damaging mistake
        // available here, because a bundle carry suppresses that player's flag drop
        // synthesis and would leave their flag stuck to them for the rest of the
        // match. Derive the flag holds from the packets so the guess below can rule
        // those players out.
        struct HoldSpan { float start, end; };
        std::unordered_map<int, std::vector<HoldSpan>> flagHolds;
        for (auto& pe : fe.pickups)
        {
            if (!itemReg.IsFlagAt(static_cast<uint32_t>(pe.item_id), pe.time))
                continue;

            float end = FLT_MAX;
            for (auto& other : fe.pickups)
                if (other.player_agent_id == pe.player_agent_id && other.time > pe.time)
                    end = std::min(end, other.time);
            for (auto& de : fe.drops)
                if (de.player_agent_id == pe.player_agent_id && de.time > pe.time)
                    end = std::min(end, de.time);
            // Hands free again, when the recording caught it.
            if (input.agents) {
                auto hit = input.agents->find(pe.player_agent_id);
                if (hit != input.agents->end()) {
                    for (auto& s : hit->second.snapshots) {
                        if (s.time <= pe.time) continue;
                        if (s.weapon_type != 0) { end = std::min(end, s.time); break; }
                    }
                }
            }
            flagHolds[pe.player_agent_id].push_back({ pe.time, end });
        }

        auto holdsFlagAt = [&](int pid, float t) -> bool {
            auto hit = flagHolds.find(pid);
            if (hit == flagHolds.end()) return false;
            for (auto& h : hit->second)
                if (t >= h.start && t < h.end) return true;
            return false;
        };

        // Whoever took the bundle: the pickup packet names them, otherwise fall back
        // to the closest player, which covers pickups the server did not announce.
        // The two are not equally trustworthy, so say which one this was and let
        // callers decide how much weight to give it.
        struct Taker { int id = -1; bool confirmed = false; };

        // Whoever is seen holding this exact bundle between two of its sightings.
        //
        // A carried bundle empties the weapon field and puts its own item id there, so a
        // player's snapshots say plainly whether the thing in their hands is this bundle.
        // That is a far better answer than the nearest body, and it is the only one that
        // can tell a pickup nobody announced from a bundle that never moved at all.
        auto whoIsHoldingIt = [&](int itemId, float from, float until) -> int {
            if (!input.agents) return -1;
            for (const auto& [aid, ard] : *input.agents) {
                if (ard.type != AgentType::Player) continue;
                for (const auto& s : ard.snapshots) {
                    if (s.time < from - 1.0f) continue;
                    if (s.time > until) break;
                    if (s.weapon_type == 0 && static_cast<int>(s.weapon_item_id) == itemId)
                        return aid;
                }
            }
            return -1;
        };

        auto resolveTaker = [&](int itemId, float t, float gx, float gy) -> Taker {
            int   packetTaker = -1;
            float packetDt    = 2.0f;
            for (auto& pe : fe.pickups) {
                if (pe.item_id != itemId) continue;
                float dt = std::abs(pe.time - t);
                if (dt > packetDt) continue;
                packetDt    = dt;
                packetTaker = pe.player_agent_id;
            }
            if (packetTaker >= 0) return { packetTaker, true };

            int   best = -1;
            float bestSq = 600.f * 600.f;
            for (auto& [aid, ard] : *input.agents) {
                if (ard.type != AgentType::Player) continue;
                if (holdsFlagAt(aid, t)) continue;
                float px, py, pz;
                if (!GetAgentPosition(aid, input.agents, t, px, py, pz)) continue;
                float dx = px - gx, dy = py - gy;
                float d2 = dx * dx + dy * dy;
                if (d2 >= bestSq) continue;
                bestSq = d2;
                best = aid;
            }
            return { best, false };
        };

        struct GroundSpan {
            float start, end, x, y, z;
            int   agentId;        // the ground agent the span is named after
            int   originAgentId;  // its pre-split id, shared by every incarnation of it
            int   snapshotCount;
            // Every agent id the span covers once stragglers have been folded in. The
            // removal that ended it can be filed under any one of them.
            std::vector<int> agentIds;
        };

        // The last span of each bundle, resolved after the main loop. Whether a
        // bundle was spent on its map object depends on which reaction is still
        // unclaimed, so the bundle that left the ground latest gets first choice —
        // otherwise an early pickup can steal a reaction that belongs to a later one.
        struct FinalDeparture {
            size_t bundleIndex;
            float  time;
            float  x, y, z;
        };
        std::vector<FinalDeparture> finals;

        for (size_t bi = 0; bi < result.bundles.size(); ++bi)
        {
            auto& bundle = result.bundles[bi];
            std::vector<GroundSpan> spans;
            for (auto& [aid, ard] : *input.agents) {
                if (ard.snapshots.empty()) continue;
                const auto& s0 = ard.snapshots.front();
                if (static_cast<int>(s0.item_id) != bundle.itemId) continue;
                // Once this id has been handed to a flag it is no longer this
                // bundle, however many times it lands on the ground afterwards.
                if (itemReg.IsFlagAt(s0.item_id, s0.time)) continue;
                // Nor is a ritualist urn that borrowed the id for an instant.
                if (ashesItemAgents.count(aid)) continue;
                // [GIFT] Nor a Gift of Battle that borrowed it.
                if (itemReg.IsGiftAt(s0.item_id, s0.time)) continue;
                spans.push_back({ s0.time, ard.snapshots.back().time,
                                  s0.x, s0.y, s0.z, aid,
                                  ard.originalAgentId >= 0 ? ard.originalAgentId : aid,
                                  static_cast<int>(ard.snapshots.size()),
                                  { aid } });
            }
            std::sort(spans.begin(), spans.end(),
                [](const GroundSpan& a, const GroundSpan& b) { return a.start < b.start; });

            // A strongbox that inherited this item id is loot, not the bundle. Phase 3c
            // keeps it out of the candidate list; keeping it out here too stops the
            // bundle ending the match lying on the loot pile, and stops that sighting
            // - which nobody ever picks up - from becoming the last span and robbing
            // the real last pickup of its consumed check. Dropped only while something
            // else remains, so a bundle can never lose every span it had.
            if (!strongboxDrops.empty())
            {
                std::vector<GroundSpan> kept;
                for (auto& sp : spans) {
                    bool isLoot = false;
                    for (float t : strongboxDrops)
                        if (std::abs(sp.start - t) <= kStrongboxNearDrop) { isLoot = true; break; }
                    if (!isLoot) kept.push_back(sp);
                }
                if (!kept.empty()) spans.swap(kept);
            }

            // The recorder can sample a world item once more a moment after the server
            // removed it, and marks the break that leaves behind; SplitRecycledAgents
            // then files the straggler as its own incarnation, which reads here as the
            // bundle being dropped a second time on the same tile. Worse, the removal
            // is remapped onto that straggler, so it no longer names the span it ended
            // and arrives too early to close the straggler's own - and the bundle stays
            // on the ground for the rest of the match, under whoever is carrying it.
            //
            // Fold such a tail back into the span it grew out of. Only a tail that
            // resolves no removal of its own qualifies, so a genuine second drop, which
            // always has one, is never swallowed.
            constexpr float kStragglerRadius   = 4.f;
            constexpr int   kStragglerMaxSnaps = 2;
            constexpr float kStragglerWindow   = 30.f;

            std::vector<GroundSpan> joined;
            for (auto& sp : spans)
            {
                if (!joined.empty()
                    && sp.snapshotCount <= kStragglerMaxSnaps
                    && sp.originAgentId == joined.back().originAgentId
                    && sp.start - joined.back().end <= kStragglerWindow
                    && std::abs(sp.x - joined.back().x) <= kStragglerRadius
                    && std::abs(sp.y - joined.back().y) <= kStragglerRadius
                    && findRemoveTime(sp.agentId, sp.start) < 0.f)
                {
                    joined.back().end = std::max(joined.back().end, sp.end);
                    joined.back().agentIds.push_back(sp.agentId);
                    continue;
                }
                joined.push_back(sp);
            }
            spans.swap(joined);

            if (spans.empty()) {
                // Nothing to go on. Fall back to a single Base event so the bundle
                // at least shows where Phase 3c found it.
                if (!bundle.spawnResolved) continue;
                BundleTimelineEvent ev;
                ev.newLocation = BundleLocation::Base;
                ev.x = bundle.spawnX; ev.y = bundle.spawnY; ev.z = bundle.spawnZ;
                bundle.events.push_back(ev);
                continue;
            }

            bundle.spawnX = spans.front().x;
            bundle.spawnY = spans.front().y;
            bundle.spawnZ = spans.front().z;
            bundle.spawnResolved = true;

            for (size_t i = 0; i < spans.size(); ++i)
            {
                const auto& sp = spans[i];
                bool isLast = (i + 1 == spans.size());

                BundleTimelineEvent onGround;
                onGround.time         = sp.start;
                onGround.newLocation  = (i == 0) ? BundleLocation::Base
                                                 : BundleLocation::Ground;
                onGround.x = sp.x; onGround.y = sp.y; onGround.z = sp.z;
                onGround.worldAgentId = sp.agentId;
                bundle.events.push_back(onGround);

                // Departure is the removal, not the last snapshot: the two differ
                // by a moment when the bundle is taken, and the removal is missing
                // altogether when the span merely fell out of recording range.
                // Any incarnation the span covers may be the one the removal ended
                // up filed under, so all of them are asked and the earliest wins.
                float departTime = -1.f;
                for (int id : sp.agentIds) {
                    float t = findRemoveTime(id, sp.start);
                    if (t < 0.f) continue;
                    if (departTime < 0.f || t < departTime) departTime = t;
                }
                if (departTime < 0.f) {
                    if (haveLifecycle) continue;
                    // No lifecycle to consult; the old heuristic is all there is.
                    if (isLast && sp.end >= replayEnd - 2.0f) continue;
                    departTime = sp.end;
                }

                if (isLast) {
                    finals.push_back({ bi, departTime, sp.x, sp.y, sp.z });
                    continue;
                }

                // A removal does not prove anybody took it. The server also sends one when
                // it stops reporting an item, and about twelve seconds later sends it
                // straight back, on the same tile, untouched — every Druid's Isle recording
                // here has at least one. Read at face value that hands the seed to whoever
                // stood nearest, which is usually the player who just put it down, and
                // leaves a "Vine Seed" label floating over them for those twelve seconds.
                //
                // Three readings, each answering where the one before it cannot:
                //   1. the server named a taker — nothing beats that
                //   2. a player's own snapshots hold this exact item — names them too
                //   3. the next sighting is on the same tile — then it never left the
                //      ground; somewhere else, and someone carried it there unseen.
                const GroundSpan& next = spans[i + 1];
                Taker taker = resolveTaker(bundle.itemId, departTime, sp.x, sp.y);
                if (!taker.confirmed)
                {
                    const int holder = whoIsHoldingIt(bundle.itemId, departTime, next.start);
                    if (holder >= 0) {
                        // Their own hands, which beats the nearest-body guess outright.
                        taker.id = holder;
                    } else {
                        constexpr float kSameTile = 8.f;
                        if (std::abs(next.x - sp.x) <= kSameTile &&
                            std::abs(next.y - sp.y) <= kSameTile)
                            continue;   // it was lying here the whole time
                    }
                }

                BundleTimelineEvent left;
                left.time = departTime;
                left.x = sp.x; left.y = sp.y; left.z = sp.z;
                left.newLocation      = BundleLocation::Carried;
                left.actorAgentId     = taker.id;
                left.carrierAgentId   = taker.id;
                left.carrierConfirmed = taker.confirmed;
                bundle.events.push_back(left);
            }
        }

        std::sort(finals.begin(), finals.end(),
            [](const FinalDeparture& a, const FinalDeparture& b) { return a.time > b.time; });

        for (auto& f : finals)
        {
            auto& bundle = result.bundles[f.bundleIndex];
            float consumeAt = claimConsumerAfter(f.time, consumerType(bundle.type));

            // Spent the instant it left the ground — a seed dropped straight into
            // a vine bridge never passes through anyone's hands.
            constexpr float kImmediate = 2.5f;
            bool immediate = (consumeAt >= 0.f && consumeAt <= f.time + kImmediate);

            if (!immediate) {
                Taker taker = resolveTaker(bundle.itemId, f.time, f.x, f.y);
                BundleTimelineEvent carried;
                carried.time = f.time;
                carried.x = f.x; carried.y = f.y; carried.z = f.z;
                carried.newLocation      = BundleLocation::Carried;
                carried.actorAgentId     = taker.id;
                carried.carrierAgentId   = taker.id;
                carried.carrierConfirmed = taker.confirmed;
                bundle.events.push_back(carried);
            }

            if (consumeAt >= 0.f) {
                BundleTimelineEvent spent;
                spent.time = std::max(consumeAt, f.time);
                spent.x = f.x; spent.y = f.y; spent.z = f.z;
                spent.newLocation = BundleLocation::Consumed;
                bundle.events.push_back(spent);
            }
        }
    }

    // Phase 4: Merge and process events chronologically
    struct RawEvent {
        float time;
        int   code;
        int   index;
        int   priority;
    };

    std::vector<RawEvent> merged;
    merged.reserve(fe.totalCount());

    auto priorityForCode = [](int code) -> int {
        switch (code) {
        case 3: return 0;  // ITEM
        case 4: return 1;  // STAND
        case 2: return 2;  // STATE
        case 5: return 3;  // SPAWN
        case 0: return 4;  // PICKUP
        case 1: return 5;  // DROP
        case 6: return 6;  // ANNOUNCE
        default: return 99;
        }
    };

    for (int i = 0; i < static_cast<int>(fe.pickups.size()); i++)
        merged.push_back({ fe.pickups[i].time, 0, i, priorityForCode(0) });
    for (int i = 0; i < static_cast<int>(fe.drops.size()); i++)
        merged.push_back({ fe.drops[i].time, 1, i, priorityForCode(1) });
    for (int i = 0; i < static_cast<int>(fe.states.size()); i++)
        merged.push_back({ fe.states[i].time, 2, i, priorityForCode(2) });
    for (int i = 0; i < static_cast<int>(fe.items.size()); i++)
        merged.push_back({ fe.items[i].time, 3, i, priorityForCode(3) });
    for (int i = 0; i < static_cast<int>(fe.stands.size()); i++)
        merged.push_back({ fe.stands[i].time, 4, i, priorityForCode(4) });
    for (int i = 0; i < static_cast<int>(fe.spawns.size()); i++)
        merged.push_back({ fe.spawns[i].time, 5, i, priorityForCode(5) });
    for (int i = 0; i < static_cast<int>(fe.announces.size()); i++)
        merged.push_back({ fe.announces[i].time, 6, i, priorityForCode(6) });

    std::stable_sort(merged.begin(), merged.end(), [](const RawEvent& a, const RawEvent& b) {
        if (a.time != b.time) return a.time < b.time;
        return a.priority < b.priority;
    });

    int   carrier[2]      = { -1, -1 };
    float carrierSince[2] = { 0.f, 0.f };
    int   lastItemId[2]   = { -1, -1 };
    float lastGroundPos[2][3] = { {0,0,0}, {0,0,0} };

    struct SpawnInfo { int objectId; float time; };
    std::unordered_map<int, SpawnInfo> recentSpawns;

    // The bundle timelines are already complete, so "is this player holding a seed
    // or a repair kit right now" is just a query. FLAG_DROP carries no item id and
    // the weapon_type transitions the flag machine scans for are ambiguous when a
    // player has held both kinds of bundle, so every such site consults this first.
    auto bundleCarriedBy = [&](int playerId, float t) -> bool {
        if (playerId < 0) return false;
        // The packets that ask this question arrive a few milliseconds before the
        // snapshot stream the bundle timeline is built from catches up, so look
        // slightly ahead rather than demanding the two agree to the millisecond.
        const float q = t + 0.5f;
        auto carriedIn = [&](const std::vector<BundleTimeline>& list) -> bool {
            for (auto& bundle : list) {
                const BundleTimelineEvent* cur = nullptr;
                for (auto& ev : bundle.events) {
                    if (ev.time > q) break;
                    cur = &ev;
                }
                if (!cur) continue;
                if (cur->newLocation != BundleLocation::Carried) continue;
                if (cur->carrierAgentId != playerId) continue;
                // An inferred carrier is enough to draw the bundle on someone, but not
                // to silence this player's flag handling: if the guess is wrong, the
                // flag would never come off them again. A missed suppression only costs
                // a synthesized drop, which later events can still correct.
                if (!cur->carrierConfirmed) continue;
                return true;
            }
            return false;
        };
        // [GIFT] A Gift of Battle fills the hands like a seed or a kit.
        return carriedIn(result.bundles) || carriedIn(result.gifts);
    };

    // Phase 4a: A recording that starts after a flag was picked up. The pickup packet was sent
    // before anyone was listening, so the packets alone leave the flag at its base until the
    // next one and credit its capture to nobody. Only a flag already in a player's hands in the
    // first seconds of the recording is touched here; every other recording is left as it was.
    //
    // The carrier is read off the snapshots: hands holding the very item id the server declared
    // as that team's flag when the recording began. The base position Phase 2 found is wrong in
    // the same recordings, since it looks for the flag lying at its base at that moment and it
    // is not there, so it is taken instead from the flag reappearing at base after the first
    // capture or return of that team.
    if (input.agents)
    {
        constexpr float kStartWindow  = 3.0f;   // how long after the start a carrier is looked for
        constexpr float kSameInstant  = 1.0f;   // a snapshot stamped a hair off its packet

        float t0 = FLT_MAX;
        for (const auto& [aid, ard] : *input.agents)
            if (!ard.snapshots.empty()) t0 = std::min(t0, ard.snapshots.front().time);

        for (int ti = 0; ti < 2 && t0 < FLT_MAX; ti++)
        {
            const uint32_t colour = (ti == 0) ? kBlueExtraId : kRedExtraId;

            // The team's flag item as declared when the recording began.
            int flagItem = -1;
            for (const auto& fi : fe.items)
                if (fi.extra_id == colour && fi.time <= t0 + kSameInstant) flagItem = fi.item_id;
            if (flagItem < 0) continue;

            // A pickup of that item in the same window means the packets saw it after all.
            bool packetSeen = false;
            for (const auto& pe : fe.pickups)
                if (pe.item_id == flagItem && pe.time <= t0 + kStartWindow) packetSeen = true;
            if (packetSeen) continue;

            auto holdsFlag = [&](const AgentSnapshot& s) {
                return s.weapon_type == 0 && s.weapon_item_type == kBundleHeldItemType &&
                       s.weapon_item_id == static_cast<uint16_t>(flagItem) && !s.is_dead;
            };

            int   holder = -1;
            float holderAt = 0.f, hx = 0, hy = 0, hz = 0;
            const std::vector<AgentSnapshot>* holderSnaps = nullptr;
            size_t holderIdx = 0;
            for (const auto& [aid, ard] : *input.agents)
            {
                if (ard.type != AgentType::Player) continue;
                if (Team::Index01(ard.teamId) != ti) continue;
                // The first snapshot of every agent reads as empty hands holding item 0.
                for (size_t k = 1; k < ard.snapshots.size(); ++k)
                {
                    const auto& s = ard.snapshots[k];
                    if (s.time > t0 + kStartWindow) break;
                    if (!holdsFlag(s)) continue;
                    if (holder < 0 || s.time < holderAt) {
                        holder = aid; holderAt = s.time; hx = s.x; hy = s.y; hz = s.z;
                        holderSnaps = &ard.snapshots; holderIdx = k;
                    }
                    break;
                }
            }
            if (holder < 0) continue;

            // Where this carry ends: the first time the hands let go of the flag for good (a
            // single snapshot of empty hands between two full ones is sampling, not a drop),
            // or the carrier dies.
            constexpr float kFlicker = 1.0f;
            float releaseAt = -1.f, rx = 0, ry = 0, rz = 0;
            for (size_t k = holderIdx + 1; k < holderSnaps->size(); ++k)
            {
                const auto& s = (*holderSnaps)[k];
                if (holdsFlag(s)) continue;
                bool regained = false;
                if (!s.is_dead)
                    for (size_t j = k + 1; j < holderSnaps->size() && (*holderSnaps)[j].time <= s.time + kFlicker; ++j)
                        if (holdsFlag((*holderSnaps)[j])) { regained = true; break; }
                if (regained) continue;
                releaseAt = s.time; rx = s.x; ry = s.y; rz = s.z;
                break;
            }

            // A packet at that moment (the capture, a return, the next pickup, a drop) ends the
            // carry by itself, exactly as for any carry the packets saw start. Without one, the
            // drop is recorded here, since nothing later would date it correctly.
            bool packetEndsIt = releaseAt < 0.f;
            if (!packetEndsIt)
            {
                constexpr float kPacketNear = 1.0f;
                auto isNear = [&](float t) { return std::abs(t - releaseAt) <= kPacketNear; };
                for (const auto& an : fe.announces) {
                    if (!isNear(an.time)) continue;
                    const int team = Team::Index01(an.team);
                    if (team < 0) continue;
                    // A capture names the capturing team; a return names the team returning the
                    // other side's flag.
                    if ((an.action == 1 && team == ti) || (an.action == 0 && 1 - team == ti))
                        packetEndsIt = true;
                }
                for (const auto& de : fe.drops)
                    if (de.player_agent_id == holder && isNear(de.time)) packetEndsIt = true;
                for (const auto& pe : fe.pickups)
                    if (isNear(pe.time) && ResolveTeamFromPlayer(pe.player_agent_id, input.agents) == ti)
                        packetEndsIt = true;
                // Obelisk captures arrive as a FLAG_STAND packet with the team's new flag item.
                for (const auto& fi : fe.items)
                    if (fi.extra_id == colour && isNear(fi.time)) packetEndsIt = true;
            }

            // Already carried when the recording began, so the carry starts with it.
            FlagTimelineEvent fte;
            fte.time           = t0;
            fte.flagTeam       = static_cast<FlagTeam>(ti);
            fte.eventType      = FlagTimelineEventType::Pickup;
            fte.newLocation    = FlagLocation::Carried;
            fte.actorAgentId   = holder;
            fte.carrierAgentId = holder;
            fte.x = hx; fte.y = hy; fte.z = hz;
            result.teams[ti].events.push_back(fte);

            if (packetEndsIt)
            {
                carrier[ti]      = holder;
                carrierSince[ti] = t0;
                lastItemId[ti]   = flagItem;
            }
            else
            {
                FlagTimelineEvent dropEv;
                dropEv.time           = releaseAt;
                dropEv.flagTeam       = static_cast<FlagTeam>(ti);
                dropEv.eventType      = FlagTimelineEventType::Drop;
                dropEv.newLocation    = FlagLocation::Ground;
                dropEv.actorAgentId   = holder;
                dropEv.carrierAgentId = -1;
                dropEv.x = rx; dropEv.y = ry; dropEv.z = rz;
                result.teams[ti].events.push_back(dropEv);
                lastGroundPos[ti][0] = rx; lastGroundPos[ti][1] = ry; lastGroundPos[ti][2] = rz;
            }

            // The base: where a fresh flag of this team's colour appears, in the instant the
            // server declares it after a capture or a return.
            bool baseFound = false;
            for (const auto& fi : fe.items)
            {
                if (fi.extra_id != colour || fi.time <= t0 + kSameInstant) continue;
                for (const auto& [aid, ard] : *input.agents)
                {
                    if (ard.type == AgentType::Player) continue;
                    uint32_t prevItem = 0;
                    for (const auto& s : ard.snapshots)
                    {
                        if (s.item_id == prevItem) continue;
                        prevItem = s.item_id;
                        if (s.item_id != static_cast<uint32_t>(fi.item_id)) continue;
                        if (std::abs(s.time - fi.time) > kSameInstant) continue;
                        result.teams[ti].spawnX = s.x;
                        result.teams[ti].spawnY = s.y;
                        result.teams[ti].spawnZ = s.z;
                        baseFound = true;
                        break;
                    }
                    if (baseFound) break;
                }
                if (baseFound) break;
            }
        }
    }

    for (auto& raw : merged)
    {
        switch (raw.code)
        {
        case 3: // FLAG_ITEM
        {
            auto& e = fe.items[raw.index];
            if (e.extra_id == kBlueExtraId || e.extra_id == kRedExtraId)
                itemTeamMap[e.item_id] = TeamFromExtraId(e.extra_id);
            break;
        }

        case 5: // FLAG_SPAWN
        {
            auto& e = fe.spawns[raw.index];
            recentSpawns[e.agent_id] = { e.object_id, e.time };
            break;
        }

        case 0: // FLAG_PICKUP
        {
            auto& e = fe.pickups[raw.index];

            // The server reuses this packet for every bundle, not just flags.
            // Route non-flag bundles away from the flag state machine, otherwise
            // carrying one shows up as carrying a flag. Maps with no bundle of
            // their own keep the old behaviour and treat everything as a flag.
            BundleType pickedType = itemReg.Classify(static_cast<uint32_t>(e.item_id), e.time);

            // Seeds and repair kits already have their own timelines from Phase 3d, and a
            // Gift of Battle its own from BuildGifts. On a map without a bundle of its own
            // a gift would otherwise be taken for the picker's team flag.
            if (pickedType == BundleType::VineSeed || pickedType == BundleType::RepairKit ||
                pickedType == BundleType::GiftOfBattle)
            {
                recentSpawns.erase(e.player_agent_id);
                break;
            }

            int ti = ResolveTeamFromPlayer(e.player_agent_id, input.agents);
            if (ti < 0) ti = ResolveTeamFromItemMap(e.item_id, itemTeamMap);
            if (ti < 0) ti = ResolveTeamFromCode(e.team_code);
            if (ti < 0) break;

            // If this team already has a carrier, synthesize a DROP.
            // Find the actual drop moment by scanning the carrier's snapshots for
            // the weapon_type transition (0 = holding bundle -> non-zero = dropped).
            // Only scan within the current carry period (since carrierSince).
            // Skip the scan if that player is holding a bundle now: the transition
            // would belong to the bundle, not to this flag.
            if (carrier[ti] >= 0 && !bundleCarriedBy(carrier[ti], e.time)) {
                float dx = 0, dy = 0, dz = 0;
                float dropTime = e.time - 0.001f;
                bool dropPosFound = false;
                float scanLowerBound = carrierSince[ti];

                if (input.agents) {
                    auto cit = input.agents->find(carrier[ti]);
                    if (cit != input.agents->end() && !cit->second.snapshots.empty()) {
                        const auto& snaps = cit->second.snapshots;
                        int idx = static_cast<int>(snaps.size()) - 1;
                        for (int k = idx; k >= 0; --k) {
                            if (snaps[k].time <= e.time) { idx = k; break; }
                        }
                        for (int k = idx; k >= 1; --k) {
                            if (snaps[k].time < scanLowerBound) break;
                            if (snaps[k].weapon_type != 0 && snaps[k - 1].weapon_type == 0) {
                                dx = snaps[k].x;
                                dy = snaps[k].y;
                                dz = snaps[k].z;
                                dropTime = snaps[k].time;
                                dropPosFound = true;
                                break;
                            }
                            if (snaps[k].is_dead && !snaps[k - 1].is_dead) {
                                dx = snaps[k].x;
                                dy = snaps[k].y;
                                dz = snaps[k].z;
                                dropTime = snaps[k].time;
                                dropPosFound = true;
                                break;
                            }
                        }
                    }
                }
                if (!dropPosFound)
                    GetAgentPosition(carrier[ti], input.agents, e.time, dx, dy, dz);

                FlagTimelineEvent dropEv;
                dropEv.time           = dropTime;
                dropEv.flagTeam       = static_cast<FlagTeam>(ti);
                dropEv.eventType      = FlagTimelineEventType::Drop;
                dropEv.newLocation    = FlagLocation::Ground;
                dropEv.actorAgentId   = carrier[ti];
                dropEv.carrierAgentId = -1;
                dropEv.x = dx; dropEv.y = dy; dropEv.z = dz;
                result.teams[ti].events.push_back(dropEv);
                lastGroundPos[ti][0] = dx; lastGroundPos[ti][1] = dy; lastGroundPos[ti][2] = dz;
                carrier[ti] = -1;
            }

            float px = 0, py = 0, pz = 0;
            GetAgentPosition(e.player_agent_id, input.agents, e.time, px, py, pz);

            FlagTimelineEvent fte;
            fte.time           = e.time;
            fte.flagTeam       = static_cast<FlagTeam>(ti);
            fte.eventType      = FlagTimelineEventType::Pickup;
            fte.newLocation    = FlagLocation::Carried;
            fte.actorAgentId   = e.player_agent_id;
            fte.carrierAgentId = e.player_agent_id;
            fte.x = px; fte.y = py; fte.z = pz;
            result.teams[ti].events.push_back(fte);

            carrier[ti] = e.player_agent_id;
            carrierSince[ti] = e.time;
            lastItemId[ti] = e.item_id;
            // Clear stale SPAWN data from this pickup so a same-time DROP
            // doesn't use the pickup's object_id for position resolution
            recentSpawns.erase(e.player_agent_id);
            break;
        }

        case 1: // FLAG_DROP
        {
            auto& e = fe.drops[raw.index];

            // This packet does not say what was dropped. If the player is carrying a
            // seed or a repair kit, that is what is being put down, and Phase 3d has
            // already recorded it.
            if (bundleCarriedBy(e.player_agent_id, e.time))
                break;

            int ti = ResolveTeamFromPlayer(e.player_agent_id, input.agents);
            if (ti < 0) ti = ResolveTeamFromCode(e.team_code);
            if (ti < 0) {
                for (int t = 0; t < 2; t++) {
                    if (carrier[t] == e.player_agent_id) { ti = t; break; }
                }
            }
            if (ti < 0) break;

            // You cannot drop a flag you are not holding. The server sends this
            // packet to whoever picked up a repair kit as well, and taking that at
            // face value teleports the real carrier's flag to wherever the kit lay.
            if (carrier[ti] >= 0 && carrier[ti] != e.player_agent_id) break;

            // Skip spurious drops: the GW server sometimes fires a FLAG_DROP
            // shortly after a PICKUP even though the player keeps holding the
            // flag. Validate using agent snapshot: if weapon_type is still 0
            // (holding bundle) ~1s after the alleged drop, it's bogus.
            if (carrier[ti] == e.player_agent_id && input.agents) {
                auto cit = input.agents->find(e.player_agent_id);
                if (cit != input.agents->end() && !cit->second.snapshots.empty()) {
                    const auto& snaps = cit->second.snapshots;
                    float checkTime = e.time + 1.0f;
                    const AgentSnapshot* checkSnap = nullptr;
                    for (int k = static_cast<int>(snaps.size()) - 1; k >= 0; --k) {
                        if (snaps[k].time <= checkTime) { checkSnap = &snaps[k]; break; }
                    }
                    if (checkSnap && checkSnap->time > e.time && checkSnap->weapon_type == 0)
                        break;
                }
            }

            float dx = 0, dy = 0, dz = 0;
            bool posFound = false;

            auto spawnIt = recentSpawns.find(e.player_agent_id);
            if (spawnIt != recentSpawns.end() && std::abs(spawnIt->second.time - e.time) < 1.0f) {
                int objId = spawnIt->second.objectId;
                float lx, ly;
                if (FindLifecycleAddPos(objId, e.time, input.lifecycle, lx, ly)) {
                    dx = lx; dy = ly;
                    float az;
                    if (GetAgentFirstPos(objId, input.agents, lx, ly, az))
                        dz = az;
                    posFound = true;
                }
                if (!posFound) {
                    posFound = GetAgentFirstPos(objId, input.agents, dx, dy, dz);
                }
            }
            if (!posFound) {
                posFound = GetAgentPosition(e.player_agent_id, input.agents, e.time, dx, dy, dz);
            }

            FlagTimelineEvent fte;
            fte.time           = e.time;
            fte.flagTeam       = static_cast<FlagTeam>(ti);
            fte.eventType      = FlagTimelineEventType::Drop;
            fte.newLocation    = FlagLocation::Ground;
            fte.actorAgentId   = e.player_agent_id;
            fte.carrierAgentId = -1;
            fte.x = dx; fte.y = dy; fte.z = dz;

            if (spawnIt != recentSpawns.end() && std::abs(spawnIt->second.time - e.time) < 1.0f)
                fte.flagWorldAgentId = spawnIt->second.objectId;

            result.teams[ti].events.push_back(fte);
            lastGroundPos[ti][0] = dx; lastGroundPos[ti][1] = dy; lastGroundPos[ti][2] = dz;
            carrier[ti] = -1;
            break;
        }

        case 6: // FLAG_ANNOUNCE
        {
            auto& e = fe.announces[raw.index];
            if (e.action == 1) // STICK
            {
                int ti = Team::Index01(e.team);
                if (ti < 0) break;

                FlagTimelineEvent stickEv;
                stickEv.time           = e.time;
                stickEv.flagTeam       = static_cast<FlagTeam>(ti);
                stickEv.eventType      = FlagTimelineEventType::Stick;
                stickEv.newLocation    = FlagLocation::Stand;
                stickEv.actorAgentId   = carrier[ti];
                stickEv.carrierAgentId = -1;
                stickEv.x = result.stand.standX;
                stickEv.y = result.stand.standY;
                stickEv.z = result.stand.standZ;
                stickEv.standAgentId = result.stand.standAgentId;
                result.teams[ti].events.push_back(stickEv);

                FlagTimelineEvent spawnEv;
                spawnEv.time        = e.time + 0.001f;
                spawnEv.flagTeam    = static_cast<FlagTeam>(ti);
                spawnEv.eventType   = FlagTimelineEventType::Spawn;
                spawnEv.newLocation = FlagLocation::Base;
                spawnEv.x = result.teams[ti].spawnX;
                spawnEv.y = result.teams[ti].spawnY;
                spawnEv.z = result.teams[ti].spawnZ;
                result.teams[ti].events.push_back(spawnEv);

                StandControlEvent sc;
                sc.time          = e.time;
                sc.owner         = Team::IndexIsRed(ti) ? StandOwner::Red : StandOwner::Blue;
                sc.standAgentId  = result.stand.standAgentId;
                sc.moraleExpiry  = e.time + 120.f;
                result.stand.events.push_back(sc);

                carrier[ti] = -1;
            }
            else if (e.action == 0) // RETURN
            {
                int returnTeam = Team::Index01(e.team);
                if (returnTeam < 0) break;
                int flagTeam = 1 - returnTeam;

                // If the flag team still has a carrier, the DROP event was
                // missing from the raw data. Synthesize one using the
                // carrier's weapon_type transition or death. Skip the scan when
                // that player is now carrying a bundle, since the transition would
                // then belong to the bundle.
                if (carrier[flagTeam] >= 0 && !bundleCarriedBy(carrier[flagTeam], e.time)) {
                    float dx = 0, dy = 0, dz = 0;
                    float dropTime = e.time - 0.001f;
                    bool dropPosFound = false;
                    float scanLower = carrierSince[flagTeam];

                    if (input.agents) {
                        auto cit = input.agents->find(carrier[flagTeam]);
                        if (cit != input.agents->end() && !cit->second.snapshots.empty()) {
                            const auto& snaps = cit->second.snapshots;
                            int idx = static_cast<int>(snaps.size()) - 1;
                            for (int k = idx; k >= 0; --k) {
                                if (snaps[k].time <= e.time) { idx = k; break; }
                            }
                            for (int k = idx; k >= 1; --k) {
                                if (snaps[k].time < scanLower) break;
                                if (snaps[k].weapon_type != 0 && snaps[k - 1].weapon_type == 0) {
                                    dx = snaps[k].x; dy = snaps[k].y; dz = snaps[k].z;
                                    dropTime = snaps[k].time;
                                    dropPosFound = true;
                                    break;
                                }
                                if (snaps[k].is_dead && !snaps[k - 1].is_dead) {
                                    dx = snaps[k].x; dy = snaps[k].y; dz = snaps[k].z;
                                    dropTime = snaps[k].time;
                                    dropPosFound = true;
                                    break;
                                }
                            }
                        }
                    }
                    if (!dropPosFound)
                        GetAgentPosition(carrier[flagTeam], input.agents, e.time, dx, dy, dz);

                    FlagTimelineEvent dropEv;
                    dropEv.time           = dropTime;
                    dropEv.flagTeam       = static_cast<FlagTeam>(flagTeam);
                    dropEv.eventType      = FlagTimelineEventType::Drop;
                    dropEv.newLocation    = FlagLocation::Ground;
                    dropEv.actorAgentId   = carrier[flagTeam];
                    dropEv.carrierAgentId = -1;
                    dropEv.x = dx; dropEv.y = dy; dropEv.z = dz;
                    result.teams[flagTeam].events.push_back(dropEv);
                    lastGroundPos[flagTeam][0] = dx;
                    lastGroundPos[flagTeam][1] = dy;
                    lastGroundPos[flagTeam][2] = dz;
                }

                // Detect which opposing player performed the return by checking
                // animation_code and proximity to the flag ground position
                static constexpr uint32_t kReturnAnimCodes[] = {
                    3002646805u, 3002646795u, 3002646789u
                };
                static constexpr float kReturnProxDistSq = 200.f * 200.f;
                int returnActorId = -1;

                float gx = lastGroundPos[flagTeam][0];
                float gy = lastGroundPos[flagTeam][1];

                if (input.agents && (gx != 0.f || gy != 0.f)) {
                    uint8_t returnTeamId = Team::FromIndex01(returnTeam);
                    float tLo = e.time - 1.0f;
                    float tHi = e.time + 1.0f;

                    for (auto& [aid, ard] : *input.agents) {
                        if (ard.teamId != returnTeamId) continue;
                        if (ard.snapshots.empty()) continue;
                        if (ard.type != AgentType::Player) continue;

                        const auto& snaps = ard.snapshots;
                        bool found = false;
                        for (int k = 0; k < static_cast<int>(snaps.size()); ++k) {
                            if (snaps[k].time < tLo) continue;
                            if (snaps[k].time > tHi) break;

                            bool animMatch = false;
                            for (uint32_t ac : kReturnAnimCodes) {
                                if (snaps[k].animation_code == ac) { animMatch = true; break; }
                            }
                            if (!animMatch) continue;

                            float pdx = snaps[k].x - gx;
                            float pdy = snaps[k].y - gy;
                            if (pdx * pdx + pdy * pdy <= kReturnProxDistSq) {
                                returnActorId = aid;
                                found = true;
                                break;
                            }
                        }
                        if (found) break;
                    }
                }

                FlagTimelineEvent retEv;
                retEv.time        = e.time;
                retEv.flagTeam    = static_cast<FlagTeam>(flagTeam);
                retEv.eventType   = FlagTimelineEventType::Return;
                retEv.newLocation = FlagLocation::Base;
                retEv.actorAgentId = returnActorId;
                retEv.x = result.teams[flagTeam].spawnX;
                retEv.y = result.teams[flagTeam].spawnY;
                retEv.z = result.teams[flagTeam].spawnZ;
                result.teams[flagTeam].events.push_back(retEv);

                carrier[flagTeam] = -1;
            }
            break;
        }

        case 4: // FLAG_STAND — detect obelisk captures
        {
            if (obeliskStandId < 0) break;
            auto& e = fe.stands[raw.index];
            if (e.stand_agent_id != obeliskStandId) break;
            if (e.sub_field != 0 || e.value != 4) break;

            // Determine capturing team from the concurrent FLAG_ITEM event
            // (more reliable than carrier check when both teams carry simultaneously).
            int ti = -1;
            for (auto& fi : fe.items) {
                if (std::abs(fi.time - e.time) > 0.01f) continue;
                if (fi.extra_id == kBlueExtraId)      { ti = 0; break; }
                else if (fi.extra_id == kRedExtraId)   { ti = 1; break; }
            }

            // Fallback: check which team currently has a carrier
            if (ti < 0) {
                for (int t = 0; t < 2; t++) {
                    if (carrier[t] >= 0) { ti = t; break; }
                }
            }
            if (ti < 0) break;

            FlagTimelineEvent stickEv;
            stickEv.time           = e.time;
            stickEv.flagTeam       = static_cast<FlagTeam>(ti);
            stickEv.eventType      = FlagTimelineEventType::Stick;
            stickEv.newLocation    = FlagLocation::Stand;
            stickEv.actorAgentId   = carrier[ti];
            stickEv.carrierAgentId = -1;
            stickEv.x = result.obelisk.standX;
            stickEv.y = result.obelisk.standY;
            stickEv.z = result.obelisk.standZ;
            stickEv.standAgentId = obeliskStandId;
            result.teams[ti].events.push_back(stickEv);

            FlagTimelineEvent spawnEv;
            spawnEv.time        = e.time + 0.001f;
            spawnEv.flagTeam    = static_cast<FlagTeam>(ti);
            spawnEv.eventType   = FlagTimelineEventType::Spawn;
            spawnEv.newLocation = FlagLocation::Base;
            spawnEv.x = result.teams[ti].spawnX;
            spawnEv.y = result.teams[ti].spawnY;
            spawnEv.z = result.teams[ti].spawnZ;
            result.teams[ti].events.push_back(spawnEv);

            StandControlEvent sc;
            sc.time         = e.time;
            sc.owner        = Team::IndexIsRed(ti) ? StandOwner::Red : StandOwner::Blue;
            sc.standAgentId = obeliskStandId;
            sc.moraleExpiry = 0.f;
            result.obelisk.events.push_back(sc);

            carrier[ti] = -1;
            break;
        }

        default:
            break;
        }
    }

    // Phase 4b: Synthesize drops for carriers still active after all events.
    // The GW server sometimes omits FLAG_DROP packets. If no subsequent pickup
    // or return cleared the carrier, scan snapshots for the weapon_type
    // transition (0 -> non-zero) or death to find the actual drop moment.
    for (int ti = 0; ti < 2; ti++) {
        if (carrier[ti] < 0 || !input.agents) continue;

        // If this player has since picked up a bundle, the transition below would
        // describe the bundle instead of the flag.
        if (bundleCarriedBy(carrier[ti], carrierSince[ti])) continue;

        auto cit = input.agents->find(carrier[ti]);
        if (cit == input.agents->end() || cit->second.snapshots.empty()) continue;

        const auto& snaps = cit->second.snapshots;
        float scanLower = carrierSince[ti];
        float dropTime = -1.f;
        float dx = 0, dy = 0, dz = 0;

        for (int k = 1; k < static_cast<int>(snaps.size()); ++k) {
            if (snaps[k].time < scanLower) continue;
            if (snaps[k].weapon_type != 0 && snaps[k - 1].weapon_type == 0) {
                dropTime = snaps[k].time;
                dx = snaps[k].x; dy = snaps[k].y; dz = snaps[k].z;
                break;
            }
            if (snaps[k].is_dead && !snaps[k - 1].is_dead) {
                dropTime = snaps[k].time;
                dx = snaps[k].x; dy = snaps[k].y; dz = snaps[k].z;
                break;
            }
        }

        if (dropTime >= 0.f) {
            FlagTimelineEvent dropEv;
            dropEv.time           = dropTime;
            dropEv.flagTeam       = static_cast<FlagTeam>(ti);
            dropEv.eventType      = FlagTimelineEventType::Drop;
            dropEv.newLocation    = FlagLocation::Ground;
            dropEv.actorAgentId   = carrier[ti];
            dropEv.carrierAgentId = -1;
            dropEv.x = dx; dropEv.y = dy; dropEv.z = dz;
            result.teams[ti].events.push_back(dropEv);
            lastGroundPos[ti][0] = dx; lastGroundPos[ti][1] = dy; lastGroundPos[ti][2] = dz;
            carrier[ti] = -1;
        }
    }

    // Phase 5: Build stand control from MAP_OBJECT overcap events
    if (input.mapObject && result.stand.standAgentId >= 0) {
        uint32_t standObjId = static_cast<uint32_t>(result.stand.standAgentId);
        for (auto& mo : *input.mapObject) {
            if (mo.isState || mo.object_id != standObjId) continue;
            if (mo.animation_stage == 2) {
                bool alreadyHandled = false;
                for (auto& sc : result.stand.events) {
                    if (std::abs(sc.time - mo.time) < 0.5f) { alreadyHandled = true; break; }
                }
                if (!alreadyHandled) {
                    StandControlEvent sc;
                    sc.time  = mo.time;
                    sc.owner = StandOwner::Neutral;
                    sc.standAgentId = result.stand.standAgentId;
                    result.stand.events.push_back(sc);
                }
            }
        }
        std::stable_sort(result.stand.events.begin(), result.stand.events.end(),
            [](const StandControlEvent& a, const StandControlEvent& b) { return a.time < b.time; });
    }

    // Phase 5b: Build obelisk stand control from MAP_OBJECT overcap events
    if (input.mapObject && result.obelisk.standAgentId >= 0) {
        uint32_t obeliskObjId = static_cast<uint32_t>(result.obelisk.standAgentId);
        for (auto& mo : *input.mapObject) {
            if (mo.isState || mo.object_id != obeliskObjId) continue;
            if (mo.animation_stage == 2) {
                bool alreadyHandled = false;
                for (auto& sc : result.obelisk.events) {
                    if (std::abs(sc.time - mo.time) < 0.5f) { alreadyHandled = true; break; }
                }
                if (!alreadyHandled) {
                    StandControlEvent sc;
                    sc.time  = mo.time;
                    sc.owner = StandOwner::Neutral;
                    sc.standAgentId = result.obelisk.standAgentId;
                    result.obelisk.events.push_back(sc);
                }
            }
        }
        std::stable_sort(result.obelisk.events.begin(), result.obelisk.events.end(),
            [](const StandControlEvent& a, const StandControlEvent& b) { return a.time < b.time; });
    }

    // Phase 6: Insert initial spawn events
    // Every team whose flag exists must start with a Spawn. Use the first
    // FLAG_ITEM time if available, otherwise time=0.
    for (int ti = 0; ti < 2; ti++) {
        result.teams[ti].team = static_cast<FlagTeam>(ti);

        // A flag nobody ever touches produces no events at all, but it still needs
        // its Spawn so consumers know it is sitting at its base. Phase 2 only sets
        // spawnResolved when a real world agent carried the flag's item id, so this
        // cannot invent a flag on a map that has none.
        if (result.teams[ti].events.empty() && !spawnResolved[ti]) continue;

        bool hasEarlySpawn = false;
        for (auto& ev : result.teams[ti].events) {
            if (ev.eventType == FlagTimelineEventType::Spawn) {
                hasEarlySpawn = true;
                break;
            }
        }
        if (!hasEarlySpawn) {
            // Find the earliest FLAG_ITEM time for this team to use as spawn time
            float spawnTime = 0.f;
            FlagTeam ft = static_cast<FlagTeam>(ti);
            for (auto& e : fe.items) {
                auto it = itemTeamMap.find(e.item_id);
                if (it != itemTeamMap.end() && it->second == ft) {
                    spawnTime = e.time;
                    break;
                }
            }

            FlagTimelineEvent initEv;
            initEv.time        = spawnTime;
            initEv.flagTeam    = ft;
            initEv.eventType   = FlagTimelineEventType::Spawn;
            initEv.newLocation = FlagLocation::Base;
            initEv.x = result.teams[ti].spawnX;
            initEv.y = result.teams[ti].spawnY;
            initEv.z = result.teams[ti].spawnZ;
            result.teams[ti].events.insert(result.teams[ti].events.begin(), initEv);
        }

        std::stable_sort(result.teams[ti].events.begin(), result.teams[ti].events.end(),
            [](const FlagTimelineEvent& a, const FlagTimelineEvent& b) { return a.time < b.time; });
    }

    for (auto& bundle : result.bundles)
        std::stable_sort(bundle.events.begin(), bundle.events.end(),
            [](const BundleTimelineEvent& a, const BundleTimelineEvent& b) { return a.time < b.time; });

    // Build merged allEvents
    for (int ti = 0; ti < 2; ti++)
        for (auto& ev : result.teams[ti].events)
            result.allEvents.push_back(ev);
    std::stable_sort(result.allEvents.begin(), result.allEvents.end(),
        [](const FlagTimelineEvent& a, const FlagTimelineEvent& b) { return a.time < b.time; });

    // Phase 7: An urn hold, as drawn, ends where the item in the ritualist's hands changes. A
    // ritualist who picks up the flag (or a bundle) while holding an urn trades one for the other
    // without ever being seen empty-handed, so the hold Phase 3b found runs on over the carry and
    // the urn is drawn instead of the flag. Only a change that comes with a pickup packet from
    // that player ends the hold: a fresh urn cast over the last one also changes the item, and
    // that one is still an urn. Done last, on the drawn holds only: every phase above has
    // already used them as they were, so nothing it decided changes.
    if (input.agents)
    {
        constexpr float kPickupNear = 1.5f;
        for (auto& hold : result.ashesHolds)
        {
            auto cit = input.agents->find(hold.carrierAgentId);
            if (cit == input.agents->end()) continue;
            const auto& snaps = cit->second.snapshots;

            auto pickedUpNear = [&](float t) {
                for (const auto& pe : fe.pickups)
                    if (pe.player_agent_id == hold.carrierAgentId && std::abs(pe.time - t) <= kPickupNear)
                        return true;
                return false;
            };

            bool     haveItem = false;
            uint16_t heldItem = 0;
            for (const auto& s : snaps)
            {
                if (s.time < hold.startTime) continue;
                if (hold.endTime >= 0.f && s.time >= hold.endTime) break;
                const bool full = s.weapon_type == 0 && s.weapon_item_type == kBundleHeldItemType;
                if (!full) continue;
                if (!haveItem) { heldItem = s.weapon_item_id; haveItem = true; continue; }
                if (s.weapon_item_id == heldItem) continue;
                if (pickedUpNear(s.time)) { hold.endTime = s.time; break; }
                heldItem = s.weapon_item_id;   // another urn, still held
            }
        }

        // The other way round: an urn cast while the hands already hold the flag or a bundle
        // replaces it with no empty hands in between, so Phase 3b never saw that hold begin. The
        // urn arrives as the item in hand changing after the cast with no pickup packet behind it,
        // and stays until the hands empty or change again.
        constexpr float kCastToHold = 10.f;
        const size_t cutHolds = result.ashesHolds.size();
        for (const auto& [castTime, casterId] : ashesCasts)
        {
            bool covered = false;
            for (size_t h = 0; h < cutHolds; ++h)
            {
                const AshesHold& hold = result.ashesHolds[h];
                if (hold.carrierAgentId != casterId) continue;
                const float end = hold.endTime < 0.f ? FLT_MAX : hold.endTime;
                if ((hold.startTime >= castTime && hold.startTime <= castTime + kCastToHold) ||
                    (hold.startTime <= castTime && castTime <= end)) { covered = true; break; }
            }
            if (covered) continue;

            auto cit = input.agents->find(casterId);
            if (cit == input.agents->end()) continue;
            const auto& snaps = cit->second.snapshots;

            auto pickedUpNear = [&](float t) {
                for (const auto& pe : fe.pickups)
                    if (pe.player_agent_id == casterId && std::abs(pe.time - t) <= kPickupNear) return true;
                return false;
            };
            auto full = [](const AgentSnapshot& s) {
                return s.weapon_type == 0 && s.weapon_item_type == kBundleHeldItemType;
            };

            for (size_t k = 1; k < snaps.size(); ++k)
            {
                const auto& s = snaps[k];
                if (s.time <= castTime) continue;
                if (s.time > castTime + kCastToHold) break;
                const auto& prev = snaps[k - 1];
                if (!full(prev) || !full(s) || s.weapon_item_id == prev.weapon_item_id) continue;
                if (pickedUpNear(s.time)) break;

                int skillId = 0;
                if (input.skills)
                    for (const auto& ev : *input.skills)
                        if (ev.caster_id == casterId && ev.time == castTime && LookupAshesSkill(ev.skill_id))
                        { skillId = ev.skill_id; break; }
                if (!skillId) break;

                AshesHold hold;
                hold.startTime      = s.time;
                hold.endTime        = -1.f;
                hold.skillId        = skillId;
                hold.carrierAgentId = casterId;
                for (size_t j = k + 1; j < snaps.size(); ++j)
                    if (!full(snaps[j]) || snaps[j].weapon_item_id != s.weapon_item_id)
                    { hold.endTime = snaps[j].time; break; }
                result.ashesHolds.push_back(hold);
                break;
            }
        }
        std::sort(result.ashesHolds.begin(), result.ashesHolds.end(),
                  [](const AshesHold& a, const AshesHold& b) { return a.startTime < b.startTime; });
    }

    result.valid = true;
    return result;
}

// ---------------------------------------------------------------------------
// [GIFT] Parting Gift (December flux): the Gift of Battle
//
// Every death drops one on the corpse, players' and henchmen's alike. The recording never says
// "gift". What it shows, in the test match of 2026-12-01 (Wizard's Isle, 9 gifts):
//   - a new item lands on the corpse in the millisecond of the death (lifecycle AGENT_ADD 6-12 ms
//     before the dead snapshot, 0-141 units away), BESIDE whatever bundle the victim was holding,
//     which lands on the same tile in the same instant under the id the victim held;
//   - the pickup packet names the taker, and only then does the equipment stream name the item:
//     "Gift of Battle", model file 158375;
//   - using it puts it at the holder's feet and removes it in the same millisecond, and heals the
//     holder's party in earshot for 100 - with no skill packet;
//   - left alone it vanishes (the wiki: about 10 s).
// Ids are recycled freely - 379 was a ritualist urn, then a gift, then another gift - so each gift
// is followed from its own landing, never looked up by id alone.
// ---------------------------------------------------------------------------

namespace
{
struct GiftDeath
{
    float    time = 0.f;
    float    x = 0.f, y = 0.f;
    uint16_t held[2] = { 0, 0 };   // the bundle in the victim's hands just before and at the death
};

struct GiftLanding
{
    float    time = 0.f;
    uint32_t itemId = 0;
    float    x = 0.f, y = 0.f, z = 0.f;
    int      agentId = -1;       // the world agent: original id (lifecycle) or incarnation (snapshots)
    float    removeTime = -1.f;  // when it left the ground, -1 when the recording does not say
    bool     instant = false;    // added and removed in the same moment: a gift being used
};

bool HoldsItem(const AgentSnapshot& s, uint32_t itemId)
{
    return !s.is_dead && s.weapon_type == 0 && s.weapon_item_id != 0 &&
           static_cast<uint32_t>(s.weapon_item_id) == itemId;
}
}

std::vector<BundleTimeline> FlagTimelineBuilder::BuildGifts(const GiftInput& in)
{
    std::vector<BundleTimeline> gifts;
    if (!in.agents) return gifts;
    const auto& agents = *in.agents;

    constexpr int   kItemTypeCode = 4;
    constexpr float kDeathWindow  = 0.5f;    // landing vs the death instant (measured 6-12 ms)
    constexpr float kCorpseRadius = 150.f;   // landing vs the corpse (measured 0-141)
    constexpr float kGroundLife   = 15.f;    // an untouched gift is gone after about 10 s
    constexpr float kPickupSlack  = 0.05f;   // a pickup packet can share the landing's millisecond
    constexpr float kHandsSlack   = 2.f;     // the taker's snapshots catch up with the packet
    constexpr float kInstant      = 0.05f;   // add and remove this close together: used, not dropped
    constexpr float kDefWindow    = 1.f;     // an ITEM_DEF prompted by the pickup lands this close
    constexpr float kGiftLifetime = 10.f;    // the wiki: an untouched gift disappears after about 10 s
    constexpr float kSameTile     = 8.f;     // a lying item's later snapshots on its own spot

    // Every death, and what the victim was holding as it fell.
    std::vector<GiftDeath> deaths;
    for (const auto& [aid, ard] : agents)
    {
        const auto& s = ard.snapshots;
        for (size_t k = 1; k < s.size(); ++k)
        {
            if (!s[k].is_dead || s[k - 1].is_dead) continue;
            GiftDeath d;
            d.time = s[k].time;
            d.x = s[k].x; d.y = s[k].y;
            if (s[k - 1].weapon_type == 0) d.held[0] = s[k - 1].weapon_item_id;
            if (s[k].weapon_type == 0)     d.held[1] = s[k].weapon_item_id;
            deaths.push_back(d);
        }
    }

    // Every item landing. The lifecycle stream times them to the millisecond and says when each left
    // the ground; without it, each item agent's first and last snapshot have to do.
    std::vector<GiftLanding> landings;
    const bool haveLifecycle = in.lifecycle && !in.lifecycle->empty();
    if (haveLifecycle)
    {
        std::unordered_map<int, size_t> open;   // agent id -> its landing still on the ground
        for (const auto& ev : *in.lifecycle)
        {
            if (ev.isAdd)
            {
                open.erase(ev.agent_id);
                if (ev.type_code != kItemTypeCode) continue;
                GiftLanding l;
                l.time = ev.time;
                l.itemId = ev.agent_type;   // an item's AGENT_ADD carries its item id there
                l.x = ev.x; l.y = ev.y; l.z = ev.z;
                l.agentId = ev.agent_id;
                open[ev.agent_id] = landings.size();
                landings.push_back(l);
            }
            else if (auto it = open.find(ev.agent_id); it != open.end())
            {
                GiftLanding& l = landings[it->second];
                l.removeTime = ev.time;
                l.instant = ev.time - l.time <= kInstant;
                open.erase(it);
            }
        }
    }
    else
    {
        // A lying item is sampled seldom - often once - so its last snapshot says nothing about when it
        // left the ground: removeTime stays unknown.
        for (const auto& [aid, ard] : agents)
        {
            if (ard.snapshots.empty() || ard.snapshots.front().item_id == 0) continue;
            const auto& s0 = ard.snapshots.front();
            GiftLanding l;
            l.time = s0.time;
            l.itemId = s0.item_id;
            l.x = s0.x; l.y = s0.y; l.z = s0.z;
            l.agentId = aid;
            landings.push_back(l);
        }
    }
    float recordingEnd = 0.f;
    for (const auto& [aid, ard] : agents)
        if (!ard.snapshots.empty()) recordingEnd = std::max(recordingEnd, ard.snapshots.back().time);
    std::stable_sort(landings.begin(), landings.end(),
                     [](const GiftLanding& a, const GiftLanding& b) { return a.time < b.time; });

    // The world agent the replay drew for a landing: with the lifecycle, the incarnation of its
    // original agent that holds this item at that moment.
    auto worldAgentOf = [&](const GiftLanding& l) -> int {
        if (!haveLifecycle) return l.agentId;
        int   best = -1;
        float bestDt = 1.f;
        for (const auto& [aid, ard] : agents)
        {
            if (aid != l.agentId && ard.originalAgentId != l.agentId) continue;
            if (ard.snapshots.empty() || ard.snapshots.front().item_id != l.itemId) continue;
            const float dt = std::abs(ard.snapshots.front().time - l.time);
            if (dt < bestDt) { bestDt = dt; best = aid; }
        }
        return best;
    };

    // The equipment record the pickup at `t` prompted for this id: its model says what the item is.
    // 0 when the stream has none (the client already knew the id, or no equipment stream).
    auto modelNamedAtPickup = [&](uint32_t itemId, float t) -> uint32_t {
        if (!in.equipment || !in.equipment->loaded || itemId > 0xFFFFu) return 0;
        const Equipment::ItemDef* def =
            in.equipment->FindByAgentItemId(static_cast<uint16_t>(itemId), t + kDefWindow);
        if (!def || std::abs(def->firstSeen - t) > kDefWindow) return 0;
        return def->modelFileId;
    };

    struct Taker { float time = -1.f; int agent = -1; bool confirmed = false; };
    // The pickup packet that took the item off the ground between `from` and `until`.
    auto packetTaker = [&](uint32_t itemId, float from, float until) -> Taker {
        Taker t;
        if (in.flagEvents)
            for (const auto& pe : in.flagEvents->pickups)
            {
                if (static_cast<uint32_t>(pe.item_id) != itemId) continue;
                if (pe.time < from - kPickupSlack || pe.time > until) continue;
                if (t.agent >= 0 && pe.time >= t.time) continue;
                t = { pe.time, pe.player_agent_id, true };
            }
        return t;
    };
    // Who took it: the packet names them; otherwise whoever is first seen with it in their hands.
    auto findTaker = [&](uint32_t itemId, float from, float until) -> Taker {
        Taker t = packetTaker(itemId, from, until);
        if (t.agent >= 0) return t;
        for (const auto& [aid, ard] : agents)
            for (const auto& s : ard.snapshots)
            {
                if (s.time < from) continue;
                if (s.time > until || (t.agent >= 0 && s.time >= t.time)) break;
                if (HoldsItem(s, itemId)) { t = { s.time, aid, false }; break; }
            }
        return t;
    };

    auto isNewGift = [&](const GiftLanding& l) -> bool {
        bool onCorpse = false;
        for (const auto& d : deaths)
        {
            if (std::abs(d.time - l.time) > kDeathWindow) continue;
            // The bundle a dying agent was holding falls beside the gift, under its own id. Asked of
            // every death in that instant: two corpses can share a tile.
            if (static_cast<uint32_t>(d.held[0]) == l.itemId || static_cast<uint32_t>(d.held[1]) == l.itemId)
                return false;
            const float dx = d.x - l.x, dy = d.y - l.y;
            if (dx * dx + dy * dy <= kCorpseRadius * kCorpseRadius) onCorpse = true;
        }
        // A flag being (re)declared is a flag, wherever it lands.
        if (in.flagEvents)
            for (const auto& fi : in.flagEvents->items)
                if (static_cast<uint32_t>(fi.item_id) == l.itemId && std::abs(fi.time - l.time) <= kDefWindow)
                    return false;

        // Once picked up, the item is named: that settles it either way.
        const Taker taker = packetTaker(l.itemId, l.time, l.time + kGroundLife);
        if (taker.agent >= 0)
            if (const uint32_t model = modelNamedAtPickup(l.itemId, taker.time))
                return model == kGiftOfBattleModelFileId;
        return onCorpse;
    };

    std::vector<char> claimed(landings.size(), 0);
    // The landing of `itemId` that ends `carrier`'s carry: in [from, until], at the carrier's feet,
    // not yet claimed. The place matters - a later gift can be handed the same id elsewhere.
    constexpr float kAtFeet = 300.f;
    auto nextLanding = [&](uint32_t itemId, int carrier, float from, float until) -> int {
        for (size_t i = 0; i < landings.size(); ++i)
        {
            if (claimed[i] || landings[i].itemId != itemId) continue;
            if (landings[i].time < from) continue;
            if (landings[i].time > until) break;
            float px, py, pz;
            if (GetAgentPosition(carrier, &agents, landings[i].time, px, py, pz))
            {
                const float dx = px - landings[i].x, dy = py - landings[i].y;
                if (dx * dx + dy * dy > kAtFeet * kAtFeet) continue;
            }
            return static_cast<int>(i);
        }
        return -1;
    };

    for (size_t li = 0; li < landings.size(); ++li)
    {
        if (claimed[li] || !isNewGift(landings[li])) continue;
        claimed[li] = 1;

        BundleTimeline gift;
        gift.itemId = static_cast<int>(landings[li].itemId);
        gift.type   = BundleType::GiftOfBattle;
        gift.spawnX = landings[li].x; gift.spawnY = landings[li].y; gift.spawnZ = landings[li].z;
        gift.spawnResolved = true;

        const uint32_t itemId = landings[li].itemId;
        GiftLanding ground = landings[li];
        // One pass per stretch on the ground; a carrier who dies with it puts it down again.
        for (int guard = 0; guard < 16; ++guard)
        {
            BundleTimelineEvent lying;
            lying.time = ground.time;
            lying.newLocation = BundleLocation::Ground;
            lying.x = ground.x; lying.y = ground.y; lying.z = ground.z;
            lying.worldAgentId = worldAgentOf(ground);
            gift.events.push_back(lying);

            const float until = ground.removeTime >= 0.f ? ground.removeTime + kPickupSlack
                                                         : ground.time + kGroundLife;
            const Taker taker = findTaker(itemId, ground.time, until);

            // The same item seen again on its own spot before it left (a straggler snapshot, or a later
            // incarnation when there is no lifecycle) is this stretch on the ground, not a new landing.
            const float leftAt = taker.agent >= 0 ? taker.time : until;
            for (size_t k = 0; k < landings.size(); ++k)
            {
                if (claimed[k] || landings[k].itemId != itemId) continue;
                if (landings[k].time < ground.time || landings[k].time > leftAt + 1.f) continue;
                if (std::abs(landings[k].x - ground.x) > kSameTile || std::abs(landings[k].y - ground.y) > kSameTile)
                    continue;
                claimed[k] = 1;
            }

            if (taker.agent < 0)
            {
                // Nobody took it. It vanished when it left the ground; without the lifecycle that moment
                // is not recorded, so the wiki's lifetime stands in. Else it still lies there at the end.
                float goneAt = ground.removeTime;
                if (goneAt < 0.f && !haveLifecycle && ground.time + kGiftLifetime < recordingEnd)
                    goneAt = ground.time + kGiftLifetime;
                if (goneAt >= 0.f)
                {
                    BundleTimelineEvent gone;
                    gone.time = goneAt;
                    gone.newLocation = BundleLocation::Consumed;
                    gone.x = ground.x; gone.y = ground.y; gone.z = ground.z;
                    gift.events.push_back(gone);
                }
                break;
            }

            BundleTimelineEvent carried;
            carried.time = taker.time;
            carried.newLocation = BundleLocation::Carried;
            carried.actorAgentId = taker.agent;
            carried.carrierAgentId = taker.agent;
            carried.carrierConfirmed = taker.confirmed;
            carried.x = ground.x; carried.y = ground.y; carried.z = ground.z;
            gift.events.push_back(carried);

            // When the hands empty: the first snapshot after the carry is seen without it.
            float lastHeld = -1.f, handsEmpty = -1.f, ex = ground.x, ey = ground.y, ez = ground.z;
            bool  died = false;
            if (auto cit = agents.find(taker.agent); cit != agents.end())
            {
                for (const auto& s : cit->second.snapshots)
                {
                    if (s.time < taker.time - 0.1f) continue;
                    if (lastHeld < 0.f)
                    {
                        if (s.time > taker.time + kHandsSlack) break;
                        if (HoldsItem(s, itemId)) lastHeld = s.time;
                        continue;
                    }
                    if (HoldsItem(s, itemId)) { lastHeld = s.time; continue; }
                    handsEmpty = s.time;
                    died = s.is_dead;
                    ex = s.x; ey = s.y; ez = s.z;
                    break;
                }
            }
            if (lastHeld >= 0.f && handsEmpty < 0.f)
                break;   // still in their hands when the recording ends

            // The landing that emptied the hands: a use (gone at once), a drop, or the fall from a
            // dying carrier. Without the hands to go by, the next landing of the id decides.
            const float from = lastHeld >= 0.f ? lastHeld : taker.time;
            const float to   = handsEmpty >= 0.f ? handsEmpty + 0.5f : FLT_MAX;
            const int   next = nextLanding(itemId, taker.agent, from, to);
            if (next >= 0 && !landings[next].instant)
            {
                claimed[next] = 1;
                ground = landings[next];
                continue;   // on the ground again
            }

            BundleTimelineEvent spent;
            spent.newLocation = BundleLocation::Consumed;
            spent.actorAgentId = died ? -1 : taker.agent;
            if (next >= 0)
            {
                claimed[next] = 1;
                spent.time = landings[next].time;
                spent.x = landings[next].x; spent.y = landings[next].y; spent.z = landings[next].z;
            }
            else
            {
                if (handsEmpty < 0.f) break;   // never seen leaving the hands
                spent.time = handsEmpty;
                spent.x = ex; spent.y = ey; spent.z = ez;
            }
            gift.events.push_back(spent);
            break;
        }
        gifts.push_back(std::move(gift));
    }
    return gifts;
}

std::vector<GiftWindow> FlagTimelineBuilder::GiftWindows(const std::vector<BundleTimeline>& gifts)
{
    std::vector<GiftWindow> windows;
    windows.reserve(gifts.size());
    for (const auto& g : gifts)
    {
        if (g.events.empty()) continue;
        GiftWindow w;
        w.itemId = static_cast<uint32_t>(g.itemId);
        w.start  = g.events.front().time;
        w.end    = g.events.back().newLocation == BundleLocation::Consumed ? g.events.back().time : FLT_MAX;
        windows.push_back(w);
    }
    return windows;
}

std::vector<FlagTimelineBuilder::GiftCarry> FlagTimelineBuilder::GiftCarries(const std::vector<BundleTimeline>& gifts)
{
    std::vector<GiftCarry> carries;
    for (const auto& g : gifts)
        for (size_t i = 0; i < g.events.size(); i++)
        {
            const BundleTimelineEvent& ev = g.events[i];
            if (ev.newLocation != BundleLocation::Carried || ev.carrierAgentId < 0) continue;
            GiftCarry c;
            c.carrier = ev.carrierAgentId;
            c.start   = ev.time;
            if (i + 1 < g.events.size())
            {
                c.end  = g.events[i + 1].time;
                c.used = g.events[i + 1].newLocation == BundleLocation::Consumed;
            }
            carries.push_back(c);
        }
    std::sort(carries.begin(), carries.end(), [](const GiftCarry& a, const GiftCarry& b) { return a.start < b.start; });
    return carries;
}
