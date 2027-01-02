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

// The point of a-b nearest `p`.
Pos OnSegment(Pos a, Pos b, Pos p)
{
    const float x = b.x - a.x, z = b.z - a.z, l = x * x + z * z;
    const float t = l > 0 ? std::clamp(((p.x - a.x) * x + (p.z - a.z) * z) / l, 0.f, 1.f) : 0.f;
    return {a.x + x * t, a.z + z * t};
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
        case InsertBy::HelicopterJump:
            return "Jump from a helicopter";
        case InsertBy::PlaneJump:
            return "Jump from a plane";
        default:
            return "As suggested";
    }
}

std::vector<InsertionOption> InsertionOptions(const CampaignState& state, const MissionOffer& o, bool airDefence)
{
    std::vector<InsertionOption> options(6);
    for (int k = 0; k < 6; k++)
    {
        options[k].by = InsertBy(k);
    }
    if (!InsertionChoosable(o))
    {
        for (int k = 1; k < 6; k++)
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
    helicopter.notes = {"+Anywhere there is room to land, and quick: the ground in between does not matter",
                        "-The loudest: everyone near the landing zone knows you are there"};
    if (o.type != MissionType::Recon)
    {
        helicopter.notes.insert(helicopter.notes.begin() + 1,
                                "+On the objective itself: its defenders are shaken for half a minute, and the fire teams go "
                                "straight in");
    }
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
    InsertionOption& jump = options[4];
    jump.allowed = helicopter.allowed;
    jump.why = helicopter.why;
    jump.notes = {"+No landing zone needed, and the helicopter never stops over them",
                  "-You come down scattered, the wind carrying you, and regroup on the ground",
                  "-Under a parachute for half a minute, in plain sight by day"};
    InsertionOption& plane = options[5];
    plane.allowed = HeldFeature(state, FeatureAirfield);
    plane.why = plane.allowed ? "" : "no airfield held";
    plane.notes = {"+Too high for his air defences, and nobody hears you come",
                   "-Scattered wider than from a helicopter, and longer under the parachute"};
    if (!o.roadIn)
    {
        jump.notes.push_back("-No road in from our lines: " + std::to_string(AirliftRideCost) + " manpower");
        plane.notes.push_back(jump.notes.back());
    }
    return options;
}

float InsertionNearest(const MissionOffer& o, InsertBy by)
{
    const bool recon = o.type == MissionType::Recon;
    return by == InsertBy::Vehicle      ? VehicleNearest
           : by == InsertBy::Helicopter ? (recon ? HelicopterNearestRecon : 0.f)
           : ComesByAir(by)             ? (recon ? HelicopterNearestRecon : JumpNearest)
           : recon                      ? FootNearestRecon
                                        : FootNearest;
}

bool ComesByAir(InsertBy by)
{
    return by == InsertBy::Helicopter || by == InsertBy::HelicopterJump || by == InsertBy::PlaneJump;
}

bool LandsHot(const MissionOffer& o)
{
    return o.insertBy == InsertBy::Helicopter && o.insertionMoved && Distance(o.insertion, o.objective) < HotLanding;
}

Pos GroundWayIn(const MissionOffer& o)
{
    return o.insertionMoved && o.suggested && ComesByAir(o.insertBy) ? o.suggestedInsertion : o.insertion;
}

bool EscortGoes(const MissionOffer& o, Ride ride)
{
    return o.airSupport && !o.landing && (o.type == MissionType::Assault || o.type == MissionType::Rescue) &&
           (ride == Ride::Blackhawk || ride == Ride::BlackhawkJump);
}

bool CiviliansPresent(const Site& site)
{
    return site.kind == SiteKind::Capital || site.kind == SiteKind::City || site.kind == SiteKind::Village;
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
    // (a helicopter may put him down among them)
    return !(by == InsertBy::Helicopter && o.type != MissionType::Recon) && KnownEnemyWithin(state, at, InsertionClear)
               ? "Too near an enemy position we know of."
               : "";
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
    if (o.teamPlan[std::clamp(team, 0, DeltaTeam)].vehicle >= 0)
    {
        return {TeamNearest, 2000};
    }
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

std::string NoVehicleTeams(const CampaignState& state, const MissionOffer& o)
{
    if (!TeamsPlannable(o) || o.boat)
    {
        return "the mission has no way in for them";
    }
    return !o.roadIn && SitesHeld(state) < ArmourSitesHeld ? "no road in from our lines" : "";
}

std::vector<Reinforcement> ReinforcementsExpected(const CampaignState& state, const MissionOffer& o)
{
    std::vector<Reinforcement> coming;
    if (o.type != MissionType::Assault)
    {
        return coming;
    }
    std::vector<const Unit*> patrols;
    for (const Intel& i : state.intel)
    {
        const Unit* u = state.FindUnit(i.unitId);
        if (!u || u->side != Side::East || u->strength <= 0 || u->kind != UnitKind::Patrol)
        {
            continue;
        }
        patrols.push_back(u);
        // (on its road somewhere: between its nearest to the objective and its
        // farthest still in reach)
        const bool road = Distance(u->pos, u->route) > 1;
        const Pos close = road ? OnSegment(u->pos, u->route, o.objective) : i.pos;
        const float nearest = Distance(close, o.objective);
        if (nearest > ReinforceReach || (road && nearest < ReinforceWith))
        {
            continue;
        }
        const float farthest =
            road ? std::min(ReinforceReach, std::max(Distance(u->pos, o.objective), Distance(u->route, o.objective))) : nearest;
        Reinforcement r;
        r.known = true;
        r.from = close;
        r.low = i.low;
        r.high = i.high;
        r.soonest = std::max(1, int(nearest / ReinforceSpeed / 60));
        r.latest = std::max(r.soonest + 1, int(std::ceil(farthest / ReinforceSpeed / 60)) + 1);
        coming.push_back(r);
    }
    std::sort(coming.begin(), coming.end(), [](const Reinforcement& a, const Reinforcement& b) { return a.soonest < b.soonest; });
    coming.resize(std::min(coming.size(), size_t(ReinforceMost)));
    // the roads to the objective from his sites with no patrol of his we know of on them
    for (const RoadLink& l : state.roads)
    {
        const Site* other = l.a == o.siteId ? state.FindSite(l.b) : l.b == o.siteId ? state.FindSite(l.a) : nullptr;
        if (!other || other->owner != Side::East || Distance(other->pos, o.objective) > ReinforceReach ||
            std::any_of(patrols.begin(), patrols.end(),
                        [&](const Unit* u) { return Distance(OnSegment(u->pos, u->route, other->pos), other->pos) < 600; }))
        {
            continue;
        }
        Reinforcement r;
        r.from = other->pos;
        const float metres = std::min(ReinforceReach, std::max(l.length, Distance(other->pos, o.objective)));
        r.soonest = std::max(1, int(metres / 2 / ReinforceSpeed / 60));
        r.latest = std::max(r.soonest + 1, int(std::ceil(metres / ReinforceSpeed / 60)) + 1);
        coming.push_back(r);
    }
    return coming;
}

std::string ReinforcementText(const Reinforcement& r)
{
    const std::string men = r.low == r.high ? std::to_string(r.high) : std::to_string(r.low) + "-" + std::to_string(r.high);
    return (r.known ? "infantry, " + men : std::string("possible, strength unknown")) + ", in " + std::to_string(r.soonest) + "-" +
           std::to_string(r.latest) + " min";
}

bool EscapeRoute(const CampaignState& state, const MissionOffer& o, Pos& to)
{
    const Unit* refuge = o.type == MissionType::Assault ? RefugeFrom(state, o.objective, o.siteId) : nullptr;
    const Site* site = refuge ? state.FindSite(refuge->siteId) : nullptr;
    if (!site)
    {
        return false;
    }
    to = site->pos;
    return true;
}

bool GarrisonBreaks(int start, int alive, bool shaken)
{
    return start >= RoutFrom && alive > 0 && alive * (shaken ? 2 : 4) <= start;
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
    p.special = o.special;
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
        if (int(o.type) != p.type || o.special != p.special || o.siteId != p.siteId || o.targetUnitId != p.unitId || Distance(o.objective, p.objective) > 1)
        {
            continue;
        }
        KeepSuggestion(o);
        if (InsertionChoosable(o))
        {
            const InsertBy by = InsertBy(std::clamp(p.insertBy, 0, 5));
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
        const bool vehicle = p.vehicle >= 0 && p.vehicle < SquadVehicleCount && CannotHaveVehicle(state, SquadVehicle(p.vehicle)).empty() &&
                             o.friendlySupport > 0 && !o.landing &&
                             state.requisition >= SquadVehicleCost(SquadVehicle(p.vehicle));
        o.squadVehicle = vehicle ? p.vehicle : -1;
        o.squadVehicleFor = std::clamp(p.vehicleFor, 0, 1);
        o.artillery = o.strikeGranted || (o.artilleryAvailable && p.artillery);
        o.airSupport = o.airAvailable ? p.air : o.airSupport;
        o.casBought = o.strikeGranted ? o.casBought : p.cas & o.casAvailable;
        if (TeamsPlannable(o))
        {
            std::copy(std::begin(p.teams), std::end(p.teams), std::begin(o.teamPlan));
            for (TeamPlan& team : o.teamPlan)
            {
                if (team.vehicle >= 0 && (!CannotHaveVehicle(state, SquadVehicle(team.vehicle)).empty() ||
                                          !NoVehicleTeams(state, o).empty()))
                {
                    team.vehicle = -1;
                }
            }
        }
        return int(k);
    }
    return -1;
}

} // namespace Poseidon::Campaign
