#include <Poseidon/Game/Campaign/MissionPlan.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
// Degrees between the ways from the objective to `a` and to `b`.
float TurnBetween(Pos objective, Pos a, Pos b)
{
    const float x = std::atan2(a.x - objective.x, a.z - objective.z), y = std::atan2(b.x - objective.x, b.z - objective.z);
    const float d = std::fabs(x - y) * 57.29578f;
    return d > 180 ? 360 - d : d;
}

std::string Metres(float m)
{
    return std::to_string(int(std::lround(m))) + " m";
}

Pos Suggested(const MissionOffer& o)
{
    return o.suggested ? o.suggestedInsertion : o.insertion;
}

// Intel has the enemy within `clear` of `at`.
bool KnownEnemyWithin(const CampaignState& state, Pos at, float clear)
{
    for (const Intel& i : state.intel)
    {
        const Unit* u = state.FindUnit(i.unitId);
        if (u && u->side == Side::East && u->strength > 0 && Distance(i.pos, at) < clear)
        {
            return true;
        }
    }
    return std::any_of(state.positions.begin(), state.positions.end(), [&](const FieldPosition& f)
                       { return f.side == Side::East && f.known && Distance(f.pos, at) < clear; });
}
} // namespace

bool InsertionChoosable(const MissionOffer& o)
{
    return !o.landing && !o.boat && !o.strikeGranted &&
           (o.type == MissionType::Assault || o.type == MissionType::Recon || o.type == MissionType::Raid ||
            o.type == MissionType::Rescue);
}

void KeepSuggestion(MissionOffer& o)
{
    if (o.suggested)
    {
        return;
    }
    o.suggested = true;
    o.suggestedInsertion = o.insertion;
    o.suggestedCentre = o.centre;
    o.suggestedBoundary = o.boundary;
    o.supportOffered = o.friendlySupport;
}

const char* InsertByName(InsertBy by)
{
    switch (by)
    {
        case InsertBy::Foot:
            return "On foot";
        case InsertBy::Vehicle:
            return "By vehicle";
        case InsertBy::Helicopter:
            return "By helicopter";
        default:
            return "As suggested";
    }
}

std::vector<InsertionOption> InsertionOptions(const CampaignState& state, const MissionOffer& o, bool airDefence)
{
    std::vector<InsertionOption> options(4);
    options[0].by = InsertBy::Suggested;
    options[1].by = InsertBy::Foot;
    options[2].by = InsertBy::Vehicle;
    options[3].by = InsertBy::Helicopter;
    if (!InsertionChoosable(o))
    {
        for (int k = 1; k < 4; k++)
        {
            options[k].allowed = false;
            options[k].why = "the mission decides it";
        }
        return options;
    }
    options[1].notes = {"+Nothing for the enemy to hear or see coming",
                        "-Only from our side of the objective, and the longest walk"};
    InsertionOption& vehicle = options[2];
    vehicle.notes = {"+From any side: round his flank, lights off", "-Engines carry: the nearer, the likelier you are heard",
                     "-Needs open ground to drive in over"};
    if (!o.roadIn && SitesHeld(state) < ArmourSitesHeld)
    {
        vehicle.allowed = false;
        vehicle.why = "no road in from our lines, and no tracked vehicles until we hold " +
                      std::to_string(ArmourSitesHeld) + " sites";
    }
    else if (!o.roadIn)
    {
        vehicle.notes.push_back("-No road in from our lines: " + std::to_string(TrackedRideCost) + " manpower");
    }
    InsertionOption& helicopter = options[3];
    helicopter.notes = {"+From any side, and quick: the ground in between does not matter",
                        "-The loudest: everyone near the landing zone knows you are there"};
    if (!o.roadIn)
    {
        helicopter.notes.push_back("-No road in from our lines: " + std::to_string(AirliftRideCost) + " manpower");
    }
    helicopter.allowed = false;
    if (state.westAir <= 0)
    {
        helicopter.why = "no helicopters with the task force";
    }
    else if (ShipKeepsHelicoptersOut(state, o))
    {
        helicopter.why = "his missile ship keeps helicopters out";
    }
    else if (airDefence)
    {
        helicopter.why = "air defences near";
    }
    else
    {
        helicopter.allowed = true;
    }
    return options;
}

float InsertionNearest(const MissionOffer& o, InsertBy by)
{
    return by == InsertBy::Vehicle      ? VehicleNearest
           : by == InsertBy::Helicopter ? HelicopterNearest
           : o.type == MissionType::Recon ? FootNearestRecon
                                          : FootNearest;
}

std::string InsertionProblem(const CampaignState& state, const MissionOffer& o, InsertBy by, Pos at)
{
    const float d = Distance(at, o.objective);
    if (const float least = InsertionNearest(o, by); d < least)
    {
        return "At least " + Metres(least) + " from the objective.";
    }
    if (d > InsertionFarthest)
    {
        return "No more than " + Metres(InsertionFarthest) + " from the objective.";
    }
    if (by == InsertBy::Foot && TurnBetween(o.objective, at, Suggested(o)) > FootTurn)
    {
        return "On foot you come from our side of the objective.";
    }
    return KnownEnemyWithin(state, at, InsertionClear) ? "Too near an enemy position we know of." : "";
}

void MoveInsertion(MissionOffer& o, Pos at)
{
    KeepSuggestion(o);
    o.insertion = at;
    o.insertionMoved = true;
    // (the area as it was, which has all it needs in it, and out to him)
    o.centre = o.suggestedCentre;
    o.boundary = std::max(o.suggestedBoundary, Distance(o.centre, at) + 350);
}

void ResetInsertion(MissionOffer& o)
{
    o.insertBy = InsertBy::Suggested;
    o.insertionMoved = false;
    if (o.suggested)
    {
        o.insertion = o.suggestedInsertion;
        o.centre = o.suggestedCentre;
        o.boundary = o.suggestedBoundary;
    }
}

bool FlankRoute(const MissionOffer& o)
{
    return o.insertionMoved && TurnBetween(o.objective, o.insertion, Suggested(o)) > FootTurn;
}

int PlannedSupport(const MissionOffer& o)
{
    const int offered = o.supportOffered >= 0 ? o.supportOffered : o.friendlySupport;
    return o.m2Team && o.m2DropsTeam ? std::min(o.friendlySupport, std::max(0, offered - FireTeam)) : o.friendlySupport;
}

bool TeamsPlannable(const MissionOffer& o)
{
    return !o.landing && (o.type == MissionType::Assault || o.type == MissionType::Recon || o.type == MissionType::Raid ||
                          o.type == MissionType::Rescue);
}

Reach TeamReach(const MissionOffer& o, int team)
{
    if (team != DeltaTeam)
    {
        return {};
    }
    switch (DeltaKind(o.deltaKind))
    {
        case DeltaKind::M2:
            return {200, 900};
        case DeltaKind::TOW:
            return {300, 2000};
        case DeltaKind::Mortar:
            return {300, 2500};
        default:
            return {200, 2500};
    }
}

std::string TeamPlaceProblem(const CampaignState& state, const MissionOffer& o, int team, Pos at)
{
    const Reach reach = TeamReach(o, team);
    const float d = Distance(at, o.objective);
    if (d < reach.nearest)
    {
        return "At least " + Metres(reach.nearest) + " from the objective.";
    }
    if (d > reach.farthest)
    {
        return "No more than " + Metres(reach.farthest) + " from the objective.";
    }
    return KnownEnemyWithin(state, at, TeamClear) ? "Too near an enemy position we know of." : "";
}

std::string DeltaStartProblem(const CampaignState& state, const MissionOffer& o, Pos at)
{
    const float d = Distance(at, o.objective);
    if (d < FootNearest)
    {
        return "At least " + Metres(FootNearest) + " from the objective.";
    }
    if (d > InsertionFarthest)
    {
        return "No more than " + Metres(InsertionFarthest) + " from the objective.";
    }
    return KnownEnemyWithin(state, at, InsertionClear) ? "Too near an enemy position we know of." : "";
}

bool TeamGoes(TeamGo go, bool radio, bool opened, bool underFire, bool inPosition)
{
    switch (go)
    {
        case TeamGo::AtOnce:
            return radio || opened || inPosition;
        case TeamGo::Contact:
            return radio || opened || underFire;
        case TeamGo::Radio:
            return radio;
        default:
            return radio || opened;
    }
}

const char* TeamGoName(TeamGo go)
{
    static const char* const names[] = {"when the assault opens", "at once, when in position", "on contact", "on the radio call only"};
    return names[std::clamp(int(go), 0, 3)];
}

const char* TeamRoleName(TeamRole role)
{
    static const char* const names[] = {"Assault", "Support by fire", "Anti-tank"};
    return names[std::clamp(int(role), 0, 2)];
}

const char* TeamTaskName(TeamTask task)
{
    static const char* const names[] = {"Attack", "Suppress", "Cut off"};
    return names[std::clamp(int(task), 0, 2)];
}

const char* FireRuleName(FireRule rule)
{
    static const char* const names[] = {"aimed and area fire", "aimed fire only", "area fire only"};
    return names[std::clamp(int(rule), 0, 2)];
}

std::string TeamPlanText(const TeamPlan& p)
{
    std::string does;
    if (p.task == TeamTask::Suppress)
    {
        does = "Fires on the objective from its position";
    }
    else if (p.task == TeamTask::CutOff)
    {
        does = "Holds its position and stops whoever leaves the objective or comes to it";
    }
    else
    {
        does = p.role == TeamRole::SupportByFire ? "Closes up to a firing position and fires on the objective"
               : p.role == TeamRole::AntiTank    ? "Goes for his vehicles first, then the objective"
                                                 : "Attacks the objective";
    }
    switch (p.go)
    {
        case TeamGo::AtOnce:
            return does + ", as soon as it is in position.";
        case TeamGo::Contact:
            return does + ", on the radio call, once the assault opens or once it is fired at.";
        case TeamGo::Radio:
            return does + ", on the radio call only. Fired at, it fires back and stays.";
        default:
            return does + ", on the radio call or once the assault opens.";
    }
}

void KeepPlan(CampaignState& state, const MissionOffer& o)
{
    CampaignState::Plan& p = state.plan;
    p.turn = state.turn;
    p.type = int(o.type);
    p.siteId = o.siteId;
    p.unitId = o.targetUnitId;
    p.objective = o.objective;
    p.insertBy = int(o.insertBy);
    p.moved = o.insertionMoved;
    p.insertion = o.insertion;
    p.support = o.friendlySupport;
    p.delta = o.m2Team ? o.deltaKind : -1;
    p.vehicle = o.squadVehicle;
    p.vehicleFor = o.squadVehicleFor;
    p.artillery = o.artillery;
    p.air = o.airSupport;
    p.cas = o.casBought;
    std::copy(std::begin(o.teamPlan), std::end(o.teamPlan), std::begin(p.teams));
}

int RecallPlan(const CampaignState& state, std::vector<MissionOffer>& offers)
{
    const CampaignState::Plan& p = state.plan;
    if (p.turn != state.turn)
    {
        return -1;
    }
    for (size_t k = 0; k < offers.size(); k++)
    {
        MissionOffer& o = offers[k];
        if (int(o.type) != p.type || o.siteId != p.siteId || o.targetUnitId != p.unitId || Distance(o.objective, p.objective) > 1)
        {
            continue;
        }
        KeepSuggestion(o);
        if (InsertionChoosable(o))
        {
            const InsertBy by = InsertBy(std::clamp(p.insertBy, 0, 3));
            const std::vector<InsertionOption> options = InsertionOptions(state, o, false);
            if (options[size_t(by)].allowed)
            {
                o.insertBy = by;
                if (p.moved)
                {
                    MoveInsertion(o, p.insertion);
                }
            }
        }
        o.friendlySupport = std::clamp(p.support, 0, o.friendlySupport);
        o.m2Team = o.m2Available && p.delta >= 0;
        o.deltaKind = o.m2Team ? std::clamp(p.delta, 0, DeltaKindCount - 1) : o.deltaKind;
        const bool vehicle = p.vehicle >= 0 && p.vehicle < SquadVehicleCount && state.rank >= SquadVehicleRank &&
                             o.friendlySupport > 0 && !o.landing &&
                             state.requisition >= SquadVehicleCost(SquadVehicle(p.vehicle));
        o.squadVehicle = vehicle ? p.vehicle : -1;
        o.squadVehicleFor = std::clamp(p.vehicleFor, 0, 1);
        o.artillery = o.artilleryAvailable && p.artillery;
        o.airSupport = o.airAvailable ? p.air : o.airSupport;
        o.casBought = o.strikeGranted ? o.casBought : p.cas & o.casAvailable;
        if (TeamsPlannable(o))
        {
            std::copy(std::begin(p.teams), std::end(p.teams), std::begin(o.teamPlan));
        }
        return int(k);
    }
    return -1;
}

} // namespace Poseidon::Campaign
