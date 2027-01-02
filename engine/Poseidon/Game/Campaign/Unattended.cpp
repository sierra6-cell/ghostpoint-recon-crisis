#include <Poseidon/Game/Campaign/Unattended.hpp>

#include <Poseidon/Game/Campaign/BetweenTurns.hpp>
#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/PositionMissions.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
constexpr float DefenderEdge = 0.8f; // (whoever attacks, his men worth this much: Prevails)

struct Case
{
    Unattended u;
    float worth = 0;
    float dugIn = 1;     // the men there worth this much more
    bool reached = true; // teams and vehicles can get there
};

float Chance(const Case& c)
{
    const Unattended& u = c.u;
    const bool fight = u.type == MissionType::Defend || u.type == MissionType::Rescue;
    float ours = float(u.holders) * c.dugIn + float(u.teams * FireTeam) + float(u.vehicles ? UnattendedArmour : 0);
    ours += fight && u.aircraft ? float(UnattendedAir) : 0.f;
    ours *= !fight && u.aircraft ? UnattendedSpotter : 1.f;
    ours *= u.guns ? 1 + UnattendedGuns : 1.f;
    // (nobody to send after them: no chance)
    if (ours <= 0 || (u.type == MissionType::Rescue && !u.teams))
    {
        return 0;
    }
    const float a = ours * (u.type == MissionType::Defend ? 1.f : DefenderEdge);
    const float b = u.theirs * (u.type == MissionType::Defend ? DefenderEdge : 1.f);
    return std::clamp(a / std::max(a + b, 0.01f), 0.f, 0.95f);
}

float Order(MissionType type)
{
    return type == MissionType::Defend      ? 400.f
           : type == MissionType::Saboteurs ? 300.f
           : type == MissionType::Rescue    ? 200.f
           : type == MissionType::Hunt      ? 100.f
                                            : 0.f;
}

std::vector<Case> Cases(const CampaignState& state, const MissionOffer* taken)
{
    std::vector<Case> cases;
    for (const Unit& unit : state.units)
    {
        if (unit.side != Side::East || unit.strength <= 0 || (taken && taken->targetUnitId == unit.id))
        {
            continue;
        }
        Case c;
        c.u.id = unit.id;
        c.u.at = unit.pos;
        c.u.theirs = float(unit.strength);
        if (unit.kind == UnitKind::Counterattack)
        {
            c.u.type = MissionType::Defend;
            if (const int id = TargetPosition(unit); id >= 0)
            {
                const auto p = std::find_if(state.positions.begin(), state.positions.end(),
                                            [&](const FieldPosition& f) { return f.id == id; });
                if (p == state.positions.end() || p->side != Side::West)
                {
                    continue;
                }
                c.u.at = p->pos;
                c.u.holders = p->strength;
                c.dugIn = 1 + 0.5f * p->ready;
                c.worth = 60;
            }
            else
            {
                const Site* site = state.FindSite(unit.guards);
                if (!site || site->owner != Side::West)
                {
                    continue;
                }
                c.u.at = site->pos;
                c.u.holders = Holders(state, *site);
                // (one of his attacks on several fronts: what the player left of his share)
                if (HisProngAttack(state, unit.id))
                {
                    c.u.holders += state.eastProng.bonusMen / std::max(1, int(state.eastProng.attacks.size()) - 1);
                }
                c.dugIn = 1 + 0.15f * float(UpgradeOf(state, site->id));
                c.worth = SiteWorth(state, *site);
                c.reached = !OutOfReach(state, site->id);
            }
            c.u.theirs *= GunsWeigh(state, Side::East, c.u.at);
        }
        else if (unit.kind == UnitKind::Spetsnaz)
        {
            // what they came for: its guards (they are hard to catch)
            c.u.type = MissionType::Saboteurs;
            c.u.theirs *= 2;
            c.u.holders = CutGarrisonHolders;
            // (Charlie has been after them already: no one else goes)
            c.reached = !(TeamAway(state) && state.between.hunted == unit.id);
            for (const Asset& a : OurAssets(state))
            {
                if (a.id == unit.guards)
                {
                    c.u.at = a.pos;
                }
            }
        }
        else if (unit.kind == UnitKind::Scout)
        {
            // only one seen this turn can be gone after
            const Intel* seen = state.FindIntel(unit.id);
            if (!seen || seen->turn < state.turn)
            {
                continue;
            }
            c.u.type = MissionType::Intercept;
            c.u.theirs *= IsSpetsnazScout(unit) ? 3.f : 1.5f;
        }
        else
        {
            continue;
        }
        cases.push_back(c);
    }
    for (const Downed& d : state.downed)
    {
        if (d.crew <= 0 || (taken && taken->downedId == d.id))
        {
            continue;
        }
        Case c;
        c.u.type = d.side == Side::West ? MissionType::Rescue : MissionType::Hunt;
        c.u.id = d.id;
        c.u.at = d.pos;
        // who is out looking for them, or how hard they are to find
        c.u.theirs = 6;
        for (const Unit& g : state.units)
        {
            if (g.side == Side::East && g.siteId >= 0 && g.strength > 0 && Distance(g.pos, d.pos) < 2000)
            {
                c.u.theirs = 10;
            }
        }
        cases.push_back(c);
    }
    std::stable_sort(cases.begin(), cases.end(), [](const Case& a, const Case& b)
                     { return Order(a.u.type) + a.worth / 10 > Order(b.u.type) + b.worth / 10; });
    return cases;
}
} // namespace

std::vector<Unattended> PlanUnattended(const CampaignState& state, const MissionOffer* taken)
{
    // what there is to send, less what goes with the player
    const int with = taken ? taken->friendlySupport / FireTeam : 0;
    int teams = std::max(0, std::min(UnattendedTeams - with - (TeamAway(state) ? 1 : 0), std::max(0, state.manpower) / SupportTeamCost - with));
    int aircraft = std::max(0, state.westAir - (taken && taken->airSupport ? 1 : 0));
    const std::optional<Pos> battery = BatteryAt(state);
    bool guns = battery && !(taken && taken->artillery);
    bool vehicles = CannotHaveVehicle(state, SquadVehicle::M2A2).empty() && !(taken && taken->squadVehicle >= 0);
    for (const FieldPosition& p : state.positions)
    {
        vehicles = vehicles || (p.side == Side::West && p.kind == PositionKind::VehiclePool && p.ready >= 0.5f &&
                                !(taken && taken->squadVehicle >= 0));
    }
    std::vector<Unattended> plan;
    for (Case& c : Cases(state, taken))
    {
        Unattended& u = c.u;
        const bool attacked = u.type == MissionType::Defend;
        auto enough = [&] { return Chance(c) >= UnattendedEnough; };
        if (attacked && guns && !enough() && Distance(*battery, u.at) <= ArtilleryRange)
        {
            u.guns = true;
            guns = false;
        }
        if ((attacked || u.type == MissionType::Rescue) && c.reached && vehicles && !enough())
        {
            u.vehicles = true;
            vehicles = false;
        }
        while (c.reached && teams > 0 && !enough())
        {
            u.teams++;
            teams--;
        }
        // (a helicopter: never where the ship's missiles reach; over a hunt only with men on the ground)
        if (aircraft > 0 && !enough() && (attacked || u.teams > 0 || u.holders > 0) && !ShipKeepsHelicoptersOut(state, u.at))
        {
            u.aircraft = true;
            aircraft--;
        }
        u.chance = Chance(c);
        plan.push_back(u);
    }
    return plan;
}

Unattended UnattendedFor(const CampaignState& state, int id)
{
    for (const Unattended& u : state.unattended)
    {
        if (u.id == id)
        {
            return u;
        }
    }
    for (Case& c : Cases(state, nullptr))
    {
        if (c.u.id == id)
        {
            c.u.chance = Chance(c);
            return c.u;
        }
    }
    return {};
}

std::string UnattendedForces(const Unattended& u)
{
    std::vector<std::string> parts;
    if (u.holders > 0)
    {
        parts.push_back(std::to_string(u.holders) + " men there");
    }
    if (u.teams > 0)
    {
        parts.push_back(u.teams == 1 ? "a fire team" : std::to_string(u.teams) + " fire teams");
    }
    if (u.vehicles)
    {
        parts.push_back("vehicles");
    }
    if (u.guns)
    {
        parts.push_back("the battery");
    }
    if (u.aircraft)
    {
        parts.push_back("a helicopter");
    }
    std::string text;
    for (size_t k = 0; k < parts.size(); k++)
    {
        text += (k == 0 ? "" : k + 1 == parts.size() ? " and " : ", ") + parts[k];
    }
    return text.empty() ? "no one to send" : text;
}

std::string UnattendedText(const Unattended& u)
{
    const int percent = int(std::lround(u.chance * 20)) * 5;
    const char* good = u.type == MissionType::Defend      ? "it holds"
                       : u.type == MissionType::Saboteurs ? "they are stopped"
                       : u.type == MissionType::Rescue    ? "the crew is brought out"
                       : u.type == MissionType::Hunt      ? "the crew is caught"
                                                          : "it is caught";
    return " If you go elsewhere: " +
           (percent <= 0 ? std::string("no chance that ") : "about " + std::to_string(percent) + "% that ") + good + " (" +
           UnattendedForces(u) + ").";
}

} // namespace Poseidon::Campaign
