#include <Poseidon/Game/Campaign/PositionEffects.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
bool Overlook(PositionKind k)
{
    return k == PositionKind::OverlookForest || k == PositionKind::OverlookHill;
}

bool Outpost(PositionKind k)
{
    return k == PositionKind::HillOutpost || k == PositionKind::WoodedHill;
}

bool SameFamily(PositionKind a, PositionKind b)
{
    return a == b || (Overlook(a) && Overlook(b)) || (Outpost(a) && Outpost(b));
}

float View(const FieldPosition& p)
{
    return p.ready * (Outpost(p.kind) ? HighGroundView : Overlook(p.kind) ? OverlookView : 0.0f);
}
} // namespace

float PositionReady(const CampaignState& state, Side side, PositionKind kind, Pos at, float range)
{
    float best = 0;
    for (const FieldPosition& p : state.positions)
    {
        if (p.side == side && SameFamily(p.kind, kind) && Distance(p.pos, at) <= range)
        {
            best = std::max(best, p.ready);
        }
    }
    return best;
}

float SingleReady(const CampaignState& state, Side side, PositionKind kind)
{
    const float ready = PositionReady(state, side, kind, {}, 1e9f);
    if (ready > 0)
    {
        return ready;
    }
    const bool lost = std::any_of(state.positionGaps.begin(), state.positionGaps.end(),
                                  [&](const PositionGap& g) { return g.side == side && g.kind == kind; });
    return lost ? 0.0f : -1.0f;
}

bool PositionWatches(const CampaignState& state, Side side, Pos at)
{
    return std::any_of(state.positions.begin(), state.positions.end(),
                       [&](const FieldPosition& p) { return p.side == side && Distance(p.pos, at) <= View(p); });
}

float PositionMisses(const CampaignState& state, Side side, Pos at, float woods)
{
    float miss = 1;
    for (const FieldPosition& p : state.positions)
    {
        miss *= p.side == side && Distance(p.pos, at) <= View(p) ? 1 - PositionSees * woods : 1.0f;
    }
    return miss;
}

bool OverlookWarns(const CampaignState& state, Side side, Pos at)
{
    return PositionReady(state, side, PositionKind::OverlookForest, at, OverlookView) >= 0.5f;
}

int PositionHolders(const CampaignState& state, Side side, const Site& site)
{
    return int(std::lround(2 * PositionReady(state, side, PositionKind::OverlookForest, site.pos, OverlookView) +
                           3 * PositionReady(state, side, PositionKind::HillOutpost, site.pos, OutpostHelps) +
                           2 * PositionReady(state, side, PositionKind::MortarPit, site.pos, MortarHelps)));
}

float GunsWeigh(const CampaignState& state, Side side, Pos at)
{
    return 1 + GunWeight * PositionReady(state, side, PositionKind::Artillery, at, GunReach);
}

std::optional<Pos> BatteryAt(const CampaignState& state)
{
    for (const FieldPosition& p : state.positions)
    {
        if (p.side == Side::West && p.kind == PositionKind::Artillery)
        {
            return p.pos;
        }
    }
    const Site* base = state.FindSite(state.baseSiteId);
    if (SingleReady(state, Side::West, PositionKind::Artillery) == 0 || !base)
    {
        return std::nullopt;
    }
    return base->pos;
}

float FireChance(const CampaignState& state, float chance, Pos target)
{
    const float guns = SingleReady(state, Side::West, PositionKind::Artillery);
    const float command = PositionReady(state, Side::West, PositionKind::CommandPost, target, CommandReach);
    const float scaled = chance * (guns < 0 ? 1.0f : 0.5f + 0.5f * guns);
    return command > 0 ? std::max(scaled, std::min(0.9f, scaled + 0.15f * command)) : scaled;
}

int FireCooldown(const CampaignState& state, Pos target, int cooldown)
{
    const bool quick = PositionReady(state, Side::West, PositionKind::CommandPost, target, CommandReach) >= 1;
    return std::max(1, cooldown - (quick ? 1 : 0));
}

bool PositionFireAvailable(const CampaignState& state, const FieldPosition& p, std::string* why)
{
    const std::optional<Pos> battery = BatteryAt(state);
    const char* no = nullptr;
    if (state.rank < ArtilleryRank)
    {
        no = "no battery of ours to call on yet";
    }
    else if (!battery)
    {
        no = "the battery was destroyed, and is not replaced yet";
    }
    else if (p.side != Side::East || !p.known)
    {
        no = "not located";
    }
    else if (Distance(*battery, p.pos) > ArtilleryRange)
    {
        no = "out of the battery's range";
    }
    else if (state.turn - state.lastHqFireTurn < FireCooldown(state, p.pos, HqFireCooldown))
    {
        no = "the battery fired lately";
    }
    else if (state.requisition < PositionFireCost)
    {
        no = "not enough requisition";
    }
    if (no && why)
    {
        *why = no;
    }
    return !no;
}

std::vector<std::string> PositionFireMission(CampaignState& state, int id)
{
    const FieldPosition* p = FindFieldPosition(state, id);
    if (!p || !PositionFireAvailable(state, *p, nullptr))
    {
        return {};
    }
    state.requisition -= PositionFireCost;
    state.lastHqFireTurn = state.turn;
    const std::string what = "his " + std::string(PositionName(p->kind)) + " at grid " + GridText(p->pos);
    const std::string cost = " (-" + std::to_string(PositionFireCost) + " requisition).";
    std::vector<std::string> lines;
    if (WarRoll(state) >= FireChance(state, PositionFireHit, p->pos))
    {
        lines.push_back("Papa Bear: the battery fired on " + what + ": the rounds fell wide" + cost);
    }
    else if (WarRoll(state) < PositionFireKill)
    {
        lines.push_back("Papa Bear: the battery destroyed " + what + cost);
        const std::vector<std::string> more = PositionLost(state, id, Side::None);
        lines.insert(lines.end(), more.begin(), more.end());
    }
    else
    {
        lines.push_back("Papa Bear: the battery hit " + what + ": men down there, and he will likely move what is left" + cost);
        PositionHeld(state, id, p->strength * 2 / 3);
    }
    state.log.insert(state.log.end(), lines.begin(), lines.end());
    return lines;
}

std::vector<std::string> PositionShelling(CampaignState& state)
{
    std::vector<std::string> lines;
    for (const FieldPosition& p : state.positions)
    {
        if (p.side != Side::West || !p.known || p.leaving)
        {
            continue;
        }
        const float guns = PositionReady(state, Side::East, PositionKind::Artillery, p.pos, GunReach);
        if (guns <= 0 || WarRoll(state) >= ShellingChance * guns)
        {
            continue;
        }
        const int id = p.id, had = p.strength;
        const int lost = std::min(had, 1 + int(WarRoll(state) * 4));
        const bool destroyed = WarRoll(state) < PositionFireKill || lost >= had;
        const int down = destroyed ? std::max(lost, had / 2) : lost;
        state.manpower = std::max(0, state.manpower - down);
        lines.push_back("Papa Bear: his guns " + std::string(destroyed ? "destroyed our " : "shelled our ") + PositionName(p.kind) +
                        " at grid " + GridText(p.pos) + " (-" + std::to_string(down) + " manpower)." +
                        (destroyed ? "" : " It held."));
        if (destroyed)
        {
            const std::vector<std::string> more = PositionLost(state, id, Side::None);
            lines.insert(lines.end(), more.begin(), more.end());
        }
        else
        {
            PositionHeld(state, id, had - down);
        }
        break; // (one a turn)
    }
    return lines;
}

std::vector<std::string> PositionDisrupts(CampaignState& state, Side side, PositionKind kind, bool lost)
{
    const bool west = side == Side::West;
    if (kind == PositionKind::VehiclePool && !west && lost)
    {
        // (what was being repaired there is gone with it)
        CampaignState::ArmourPool& pool = state.armour;
        const size_t gone = pool.repairs.size();
        for (const auto& repair : pool.repairs)
        {
            pool.lost[repair.first]++;
        }
        pool.repairs.clear();
        return {"His vehicle pool is gone" + (gone ? ", and " + std::to_string(gone) + " damaged vehicle" + (gone == 1 ? "" : "s") +
                                                         " in it" : std::string()) +
                ": no new armour for him until he has another."};
    }
    CampaignState::ProngPlan& plan = west ? state.westProng : state.eastProng;
    const Site* staging = plan.staging >= 0 ? state.FindSite(plan.staging) : nullptr;
    const bool camp = kind == PositionKind::MainCamp;
    if (!staging || !(camp || (kind == PositionKind::CommandPost && lost)))
    {
        return {};
    }
    std::vector<std::string> lines;
    if (camp)
    {
        plan.readyTurn++;
        if (west)
        {
            lines.push_back("Papa Bear: with the HQ camp " + std::string(lost ? "hit" : "on the move") + ", our attack from " +
                            staging->name + " waits a turn.");
        }
        return lines;
    }
    if (west)
    {
        lines.push_back("Papa Bear: without the command post, our attack from " + staging->name + " is off.");
    }
    else if (plan.known)
    {
        lines.push_back("Without his command post, the enemy's massing at " + staging->name + " breaks up.");
    }
    plan.staging = -1;
    plan.targets.clear();
    plan.readyTurn = -1;
    plan.known = false;
    plan.hit = false;
    plan.lastTurn = state.turn;
    return lines;
}

std::string ReadyText(const FieldPosition& p)
{
    if (p.ready >= 1)
    {
        return {};
    }
    const int turns = std::max(1, int(std::ceil((1 - p.ready) / std::max(p.gain, 0.05f) - 0.01f)));
    return std::to_string(int(std::lround(p.ready * 100))) + "% set up, full " +
           (turns == 1 ? std::string("next turn") : "in " + std::to_string(turns) + " turns");
}

const char* PositionDoes(PositionKind kind)
{
    switch (kind)
    {
        case PositionKind::MainCamp: return "reserves, and staging for attacks";
        case PositionKind::VehiclePool: return "armour repaired and replaced";
        case PositionKind::Artillery: return "fire missions; weighs in on fights within 8 km";
        case PositionKind::CommandPost: return "attacks on two fronts; quicker, surer fire missions near it";
        case PositionKind::OverlookForest:
        case PositionKind::OverlookHill: return "warns its town; sees patrols within 1.5 km";
        case PositionKind::HillOutpost:
        case PositionKind::WoodedHill: return "sees 3 km round it; helps the sites near it hold";
        case PositionKind::PatrolCamp: return "more patrols, further, through narrower gaps";
        case PositionKind::Ambush: return "waits by a road for what comes along it";
        case PositionKind::MortarPit: return "helps the sites within 2.5 km hold";
        case PositionKind::SupplyPoint: return "what is set up within 5 km is ready sooner";
        case PositionKind::AirDefence: return "shoots at aircraft near it";
    }
    return "";
}

} // namespace Poseidon::Campaign
