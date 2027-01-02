// The sample mission's campaign (Sample.hpp).
#include <Poseidon/Game/Campaign/Sample.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
constexpr float BaseNear = 900, BaseFar = 2800; // m from the town: room for a way in, within a mission's reach
constexpr float BaseBest = 1600;
constexpr float CapitalNear = 2500; // (a town this near the capital has its men on it at once)
constexpr size_t SitesOurs = 7;     // (enough for every vehicle that needs no port or fuel)
constexpr int BaseGarrison = 8;

const Site* BaseFor(const CampaignState& state, const Site& town)
{
    const Site* best = nullptr;
    float least = 0;
    for (const Site& s : state.sites)
    {
        const float d = Distance(s.pos, town.pos);
        if (s.id == town.id || s.kind == SiteKind::Capital || d < BaseNear || d > BaseFar)
        {
            continue;
        }
        const float cost = std::fabs(d - BaseBest) + (s.kind == SiteKind::Hill ? 300.f : 0.f);
        if (!best || cost < least)
        {
            best = &s;
            least = cost;
        }
    }
    return best;
}

Unit* GarrisonAt(CampaignState& state, int site)
{
    return const_cast<Unit*>(state.GarrisonOf(site));
}

// A site ours, as if taken turns ago: its garrison our men.
void MakeOurs(CampaignState& state, Site& site)
{
    for (Unit& u : state.units)
    {
        if (u.siteId == site.id && u.side == Side::East)
        {
            u.strength = 0;
            state.intel.erase(std::remove_if(state.intel.begin(), state.intel.end(),
                                             [&](const Intel& i) { return i.unitId == u.id; }),
                              state.intel.end());
        }
    }
    site.owner = Side::West;
    Unit ours;
    ours.id = state.nextId++;
    ours.side = Side::West;
    ours.strength = ours.startStrength = BaseGarrison;
    ours.pos = ours.route = site.pos;
    ours.siteId = site.id;
    state.units.push_back(ours);
}
} // namespace

std::vector<int> SampleTowns(const CampaignState& state)
{
    const Site* capital = nullptr;
    for (const Site& s : state.sites)
    {
        capital = s.kind == SiteKind::Capital ? &s : capital;
    }
    std::vector<std::pair<float, int>> towns;
    for (const Site& s : state.sites)
    {
        const Site* base =
            (s.kind == SiteKind::City || s.kind == SiteKind::Village) && !s.features ? BaseFor(state, s) : nullptr;
        if (base)
        {
            const bool near = capital && Distance(capital->pos, s.pos) < CapitalNear;
            towns.emplace_back(std::fabs(Distance(base->pos, s.pos) - BaseBest) + (near ? 4000.f : 0.f) +
                                   (s.kind == SiteKind::City ? 0.f : 500.f),
                               s.id);
        }
    }
    std::sort(towns.begin(), towns.end());
    std::vector<int> ids;
    for (const auto& [cost, id] : towns)
    {
        ids.push_back(id);
    }
    return ids;
}

bool PrepareSample(CampaignState& state, int town, int garrison)
{
    const Site* target = state.FindSite(town);
    const Site* base = target ? BaseFor(state, *target) : nullptr;
    if (!base)
    {
        return false;
    }
    const int baseId = base->id;
    const Pos at = target->pos, home = base->pos;
    state.turn = 3;
    state.minutes = 3 * 24 * 60 + 7 * 60; // (the plan's two hours on: in the morning's light)
    state.landed = true;
    state.baseSiteId = baseId;

    // ours: the base and the places nearest it, none closer to the town than the base is
    std::vector<std::pair<float, int>> places;
    for (const Site& s : state.sites)
    {
        if (s.id != town && s.kind != SiteKind::Capital &&
            (s.id == baseId || Distance(s.pos, at) >= Distance(home, at)))
        {
            places.emplace_back(Distance(s.pos, home), s.id);
        }
    }
    std::sort(places.begin(), places.end());
    places.resize(std::min(places.size(), SitesOurs));
    for (const auto& [distance, id] : places)
    {
        for (Site& s : state.sites)
        {
            if (s.id == id)
            {
                MakeOurs(state, s);
            }
        }
    }
    for (Unit& u : state.units)
    {
        if (u.id == state.playerUnitId)
        {
            u.pos = u.route = home;
        }
    }

    // the town: his, and reconned
    for (Site& s : state.sites)
    {
        if (s.id == town)
        {
            s.owner = Side::East;
            s.scoutedTurn = state.turn;
        }
    }
    if (!GarrisonAt(state, town))
    {
        Unit u;
        u.id = state.nextId++;
        u.strength = garrison;
        u.pos = u.route = at;
        u.siteId = town;
        state.units.push_back(u);
    }
    for (Intel& i : state.intel)
    {
        i.turn = state.turn;
        i.seenAt = state.minutes; // (what is known of the rest: as good as it was)
    }
    // (on offer whatever its size and the line between: as one offered already this turn is)
    state.between.assaults = {town};
    state.between.assaultsTurn = state.turn;
    SetSampleGarrison(state, garrison);

    // the player and what he has to hand
    state.rank = RankCount - 1;
    state.rankPoints = 0;
    state.promotedTo = -1;
    state.requisition = 5000;
    state.manpower = 300;
    state.between.points = 20;
    for (const ArmoryItem& item : Armory())
    {
        if (std::find(state.unlocked.begin(), state.unlocked.end(), item.id) == state.unlocked.end())
        {
            state.unlocked.push_back(item.id);
        }
    }
    EnsureRoster(state);
    for (const char* kit : {"Rifleman", "Support", "Specialist", "Sniper"})
    {
        Recruit(state, kit);
    }
    const int out = MaxTeam(state.rank);
    for (size_t i = 0; i < state.roster.size(); i++)
    {
        RosterEntry& r = state.roster[i];
        r.missions = 4;
        if (r.team == 0 && TeamCount(state) < out)
        {
            AssignTeam(state, r.id, 2);
        }
    }
    state.requisition = 5000; // (the men came free)
    state.log = {"Sample mission: an assault on " + state.FindSite(town)->name + ". Your own campaign is not changed by it."};
    return true;
}

int SampleTown(const CampaignState& state)
{
    return state.between.assaults.size() == 1 ? state.between.assaults[0] : -1;
}

void SetSampleGarrison(CampaignState& state, int garrison)
{
    Unit* u = SampleTown(state) >= 0 ? GarrisonAt(state, SampleTown(state)) : nullptr;
    if (!u)
    {
        return;
    }
    u->strength = u->startStrength = garrison;
    state.intel.erase(std::remove_if(state.intel.begin(), state.intel.end(),
                                     [&](const Intel& i) { return i.unitId == u->id; }),
                      state.intel.end());
    Intel i;
    i.unitId = u->id;
    i.pos = u->pos;
    i.kind = u->kind;
    i.low = std::max(1, garrison - 2);
    i.high = garrison + 1;
    i.turn = state.turn;
    i.confidence = 0.9f;
    i.seenAt = state.minutes;
    state.intel.push_back(i);
}

void KeepSampleOffer(const CampaignState& state, std::vector<MissionOffer>& offers)
{
    const int town = SampleTown(state);
    offers.erase(std::remove_if(offers.begin(), offers.end(),
                                [&](const MissionOffer& o)
                                { return o.type != MissionType::Assault || o.special || o.siteId != town || !o.stages.empty(); }),
                 offers.end());
}
} // namespace Poseidon::Campaign
