#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Game/Campaign/MissionPlan.hpp>

using namespace Poseidon::Campaign;

namespace
{
MissionOffer Assault()
{
    MissionOffer o;
    o.type = MissionType::Assault;
    o.siteId = 3;
    o.objective = {5000, 5000};
    o.insertion = {5000, 4200}; // from the south
    o.centre = {5000, 4600};
    o.boundary = 1000;
    o.friendlySupport = 2 * FireTeam;
    return o;
}
InsertionGround Good()
{
    return InsertionGround();
}
} // namespace

TEST_CASE("Mission plan: on foot only from our side, by vehicle from any", "[campaign][plan]")
{
    CampaignState s;
    MissionOffer o = Assault();
    KeepSuggestion(o);
    const Pos north{5000, 5900}, east{5680, 4600}, near{5000, 4750};
    CHECK_FALSE(InsertionProblem(s, o, InsertBy::Foot, north).empty());
    CHECK(InsertionProblem(s, o, InsertBy::Foot, {5300, 4300}).empty());
    CHECK(InsertionProblem(s, o, InsertBy::Foot, east).empty()); // just within the limit
    CHECK(InsertionProblem(s, o, InsertBy::Vehicle, north).empty());
    CHECK(InsertionProblem(s, o, InsertBy::Helicopter, north).empty());
    for (InsertBy by : {InsertBy::Foot, InsertBy::Vehicle, InsertBy::Helicopter})
    {
        // (a helicopter onto the objective itself, the owner 12-29)
        CHECK(InsertionProblem(s, o, by, near).empty() == (by == InsertBy::Helicopter));
        CHECK_FALSE(InsertionProblem(s, o, by, {5000, 1000}).empty());
    }
}

TEST_CASE("Mission plan: not on top of an enemy intel knows of", "[campaign][plan]")
{
    CampaignState s;
    MissionOffer o = Assault();
    Unit u;
    u.id = 9;
    u.side = Side::East;
    u.strength = 4;
    u.pos = {5200, 4200};
    s.units.push_back(u);
    // (not known: it is not given away)
    CHECK(InsertionProblem(s, o, InsertBy::Foot, {5150, 4200}).empty());
    Intel i;
    i.unitId = 9;
    i.pos = u.pos;
    s.intel.push_back(i);
    CHECK_FALSE(InsertionProblem(s, o, InsertBy::Foot, {5150, 4200}).empty());
}

TEST_CASE("Mission plan: the mission area follows the point, and goes back", "[campaign][plan]")
{
    MissionOffer o = Assault();
    MoveInsertion(o, {5000, 6500});
    CHECK(Distance(o.centre, o.insertion) < o.boundary);
    CHECK(Distance(o.centre, {5000, 4200}) < o.boundary);
    CHECK(FlankRoute(o));
    const float wide = o.boundary;
    MoveInsertion(o, {5000, 4100});
    CHECK(o.boundary < wide);
    CHECK_FALSE(FlankRoute(o));
    ResetInsertion(o);
    CHECK(o.insertion.z == 4200);
    CHECK(o.boundary == 1000);
}

TEST_CASE("Mission plan: the ride is the one chosen, when it can be had", "[campaign][plan]")
{
    CampaignState s;
    s.westAir = 2;
    MissionOffer o = Assault();
    o.insertBy = InsertBy::Foot;
    CHECK(PlanInsertion(s, o, 6, Good()).ride == Ride::Foot);
    o.insertBy = InsertBy::Helicopter;
    CHECK(PlanInsertion(s, o, 6, Good()).ride == Ride::Blackhawk);
    InsertionGround g = Good();
    g.airDefence = true;
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::Foot);
    CHECK_FALSE(InsertionOptions(s, o, true)[3].allowed);
    CHECK(InsertionOptions(s, o, false)[3].allowed);
    s.westAir = 0;
    CHECK_FALSE(InsertionOptions(s, o, false)[3].allowed);
    o.insertBy = InsertBy::Vehicle;
    CHECK(PlanInsertion(s, o, 6, Good()).ride != Ride::Foot);
    o.roadIn = false;
    CHECK_FALSE(InsertionOptions(s, o, false)[2].allowed);
    CHECK(PlanInsertion(s, o, 6, Good()).ride == Ride::Foot);
}

TEST_CASE("Mission plan: a defence and the landing are not his to choose", "[campaign][plan]")
{
    CampaignState s;
    s.westAir = 2;
    MissionOffer o = Assault();
    o.type = MissionType::Defend;
    CHECK_FALSE(InsertionChoosable(o));
    o = Assault();
    o.landing = true;
    CHECK_FALSE(InsertionChoosable(o));
    CHECK_FALSE(InsertionOptions(s, o, false)[1].allowed);
}

TEST_CASE("Mission plan: kept through a save, for the same mission the same turn", "[campaign][plan]")
{
    CampaignState s;
    s.world = "Eden";
    s.turn = 5;
    s.westAir = 1;
    MissionOffer o = Assault();
    o.m2Available = true;
    KeepSuggestion(o);
    o.insertBy = InsertBy::Helicopter;
    MoveInsertion(o, {5900, 5100});
    o.friendlySupport = FireTeam;
    o.m2Team = true;
    o.deltaKind = 1;
    o.teamPlan[0].placed = true;
    o.teamPlan[0].at = {5400, 5200};
    o.teamPlan[0].watch = 270;
    o.teamPlan[0].go = TeamGo::Radio;
    o.teamPlan[0].task = TeamTask::CutOff;
    o.teamPlan[0].route = {{{5800, 5300}, 0, 0, 1}, {{5600, 5300}, 2, 4, 0}};
    o.teamPlan[1].vehicle = int(SquadVehicle::Jeep);
    o.teamPlan[2].started = true;
    o.teamPlan[2].start = {6000, 5000};
    o.teamPlan[2].fire = FireRule::Area;
    o.teamPlan[2].reposition = true;
    KeepPlan(s, o);

    CampaignState loaded;
    REQUIRE(Load(Save(s), loaded));
    CHECK(loaded.plan.turn == 5);

    MissionOffer other = Assault();
    other.siteId = 8;
    MissionOffer fresh = Assault();
    fresh.m2Available = true;
    std::vector<MissionOffer> offers = {other, fresh};
    loaded.westAir = 1;
    REQUIRE(RecallPlan(loaded, offers) == 1);
    CHECK(offers[1].insertBy == InsertBy::Helicopter);
    CHECK(Distance(offers[1].insertion, {5900, 5100}) < 1);
    CHECK(offers[1].friendlySupport == FireTeam);
    CHECK(offers[1].supportOffered == 2 * FireTeam);
    CHECK(offers[1].m2Team);
    CHECK(offers[1].deltaKind == 1);
    CHECK_FALSE(offers[0].insertionMoved);
    const TeamPlan& bravo = offers[1].teamPlan[0];
    CHECK(bravo.placed);
    CHECK(Distance(bravo.at, {5400, 5200}) < 1);
    CHECK(bravo.watch == 270);
    CHECK(bravo.go == TeamGo::Radio);
    CHECK(bravo.task == TeamTask::CutOff);
    REQUIRE(bravo.route.size() == 2);
    CHECK(bravo.route[0].stance == 1);
    CHECK(bravo.route[1].pace == 2);
    CHECK(bravo.route[1].rules == 4);
    CHECK_FALSE(offers[1].teamPlan[1].placed);
    CHECK(loaded.plan.teams[1].vehicle == int(SquadVehicle::Jeep));
    CHECK(offers[1].teamPlan[1].vehicle == -1); // (no site held: none to be had)
    CHECK(offers[1].teamPlan[2].started);
    CHECK(offers[1].teamPlan[2].fire == FireRule::Area);
    CHECK(offers[1].teamPlan[2].reposition);

    offers = {Assault()};
    loaded.turn = 6;
    CHECK(RecallPlan(loaded, offers) == -1);
}

TEST_CASE("Mission plan: Delta takes a team's place only when there is no manpower for both", "[campaign][plan]")
{
    MissionOffer o = Assault();
    KeepSuggestion(o);
    CHECK(PlannedSupport(o) == 2 * FireTeam);
    o.m2Team = o.m2DropsTeam = true;
    CHECK(PlannedSupport(o) == FireTeam);
    o.friendlySupport = FireTeam; // (one left at home already)
    CHECK(PlannedSupport(o) == FireTeam);
}

TEST_CASE("Mission plan: what sends a team in is its SOP", "[campaign][plan]")
{
    for (const TeamGo go : {TeamGo::Opens, TeamGo::AtOnce, TeamGo::Contact, TeamGo::Radio})
    {
        CHECK(TeamGoes(go, true, false, false, false)); // (the radio call always does)
        CHECK_FALSE(TeamGoes(go, false, false, false, false));
        CHECK(TeamGoes(go, false, true, false, false) == (go != TeamGo::Radio));
        CHECK(TeamGoes(go, false, false, true, false) == (go == TeamGo::Contact));
        CHECK(TeamGoes(go, false, false, false, true) == (go == TeamGo::AtOnce));
    }
}

TEST_CASE("Mission plan: a team waits in reach, clear of the enemy we know of", "[campaign][plan]")
{
    CampaignState s;
    MissionOffer o = Assault();
    const Pos obj = o.objective;
    CHECK_FALSE(TeamPlaceProblem(s, o, 0, {obj.x + 100, obj.z}).empty());
    CHECK(TeamPlaceProblem(s, o, 0, {obj.x + 400, obj.z}).empty());
    CHECK_FALSE(TeamPlaceProblem(s, o, 1, {obj.x + 1300, obj.z}).empty());
    // Delta by its weapon
    o.deltaKind = int(DeltaKind::M2);
    CHECK_FALSE(TeamPlaceProblem(s, o, DeltaTeam, {obj.x + 1000, obj.z}).empty());
    o.deltaKind = int(DeltaKind::Mortar);
    CHECK(TeamPlaceProblem(s, o, DeltaTeam, {obj.x + 1000, obj.z}).empty());
    Unit enemy;
    enemy.id = 31;
    enemy.side = Side::East;
    enemy.strength = 6;
    s.units.push_back(enemy);
    Intel seen;
    seen.unitId = 31;
    seen.pos = {obj.x + 400, obj.z};
    s.intel.push_back(seen);
    CHECK_FALSE(TeamPlaceProblem(s, o, 0, {obj.x + 430, obj.z}).empty());
    CHECK(TeamPlaceProblem(s, o, 0, {obj.x + 400, obj.z + 150}).empty());
    CHECK_FALSE(DeltaStartProblem(s, o, {obj.x + 400, obj.z + 150}).empty());
}

TEST_CASE("Mission plan: vehicles come with the campaign's progress, not with rank", "[campaign][plan]")
{
    CampaignState s;
    s.rank = 5;
    CHECK_FALSE(CannotHaveVehicle(s, SquadVehicle::Jeep).empty());
    for (int i = 0; i < 8; i++)
    {
        Site site;
        site.id = i + 1;
        site.owner = i < 4 ? Side::West : Side::East;
        site.features = i == 4 ? FeatureFuel : i == 5 ? FeaturePort : 0;
        s.sites.push_back(site);
    }
    s.rank = 0;
    CHECK(CannotHaveVehicle(s, SquadVehicle::Jeep).empty());
    CHECK(CannotHaveVehicle(s, SquadVehicle::M113).empty());
    CHECK(CannotHaveVehicle(s, SquadVehicle::M60) == "needs a fuel station");
    s.sites[4].owner = Side::West;
    CHECK(CannotHaveVehicle(s, SquadVehicle::M60).empty());
    CHECK(CannotHaveVehicle(s, SquadVehicle::M2A2).empty());
    CHECK(CannotHaveVehicle(s, SquadVehicle::M1A1) == "needs a port");
    // (an island with no port: none asked for)
    s.sites[5].features = 0;
    CHECK(CannotHaveVehicle(s, SquadVehicle::M1A1).empty());
    CHECK(CannotHaveVehicle(s, SquadVehicle::M1A2) == "needs 7 sites held");
}

TEST_CASE("Mission plan: a team that is a vehicle is paid for, and dearer lost", "[campaign][plan]")
{
    MissionOffer o = Assault();
    o.friendlySupport = 2 * FireTeam;
    MissionResult r;
    const int base = RequisitionFor(o, r), men = ManpowerFor(o, r);
    o.teamPlan[1].vehicle = int(SquadVehicle::M60);
    CHECK(RequisitionFor(o, r) == base - SquadVehicleCost(SquadVehicle::M60));
    r.teamVehiclesLost = {int(SquadVehicle::M60)};
    CHECK(RequisitionFor(o, r) == base - 3 * SquadVehicleCost(SquadVehicle::M60));
    CHECK(ManpowerFor(o, r) == men - SquadVehicleLossManpower);
    // (Charlie not going: nor is its vehicle)
    o.friendlySupport = FireTeam;
    CHECK(VehiclesGoing(o).empty());
}

TEST_CASE("Mission plan: his help, by what intel knows, and where his men run", "[campaign][plan]")
{
    CampaignState s;
    const MissionOffer o = Assault();
    const Pos obj = o.objective;
    Site target, near, far;
    target.id = o.siteId;
    target.pos = obj;
    near.id = 51;
    near.pos = {obj.x + 2000, obj.z};
    far.id = 52;
    far.pos = {obj.x, obj.z + 5000};
    target.owner = near.owner = far.owner = Side::East;
    s.sites = {target, near, far};
    s.roads = {{o.siteId, 51, 2200}, {o.siteId, 52, 5200}};
    // a road nobody has looked at: it may bring someone
    std::vector<Reinforcement> coming = ReinforcementsExpected(s, o);
    REQUIRE(coming.size() == 1);
    CHECK_FALSE(coming[0].known);
    CHECK(coming[0].latest > coming[0].soonest);
    // a patrol known on it: that one, with its men and when
    Unit patrol;
    patrol.id = 60;
    patrol.side = Side::East;
    patrol.kind = UnitKind::Patrol;
    patrol.strength = 5;
    patrol.pos = {obj.x + 1800, obj.z};
    patrol.route = {obj.x + 2400, obj.z};
    s.units.push_back(patrol);
    Intel i;
    i.unitId = 60;
    i.pos = patrol.pos;
    i.low = 4;
    i.high = 6;
    s.intel.push_back(i);
    coming = ReinforcementsExpected(s, o);
    REQUIRE(coming.size() == 1);
    CHECK(coming[0].known);
    CHECK(coming[0].high == 6);
    CHECK(coming[0].soonest == int(1800 / ReinforceSpeed / 60));
    // where they run: the nearest garrison still standing
    Pos to;
    CHECK_FALSE(EscapeRoute(s, o, to));
    for (int id : {51, 52})
    {
        Unit g;
        g.id = 70 + id;
        g.side = Side::East;
        g.strength = 8;
        g.siteId = id;
        g.pos = id == 51 ? near.pos : far.pos;
        s.units.push_back(g);
    }
    REQUIRE(EscapeRoute(s, o, to));
    CHECK(Distance(to, near.pos) < 1);
    CHECK(GarrisonBreaks(12, 3));
    CHECK_FALSE(GarrisonBreaks(12, 4));
    CHECK_FALSE(GarrisonBreaks(4, 1));
}

TEST_CASE("Mission plan: down on the objective by helicopter, and by parachute", "[campaign][plan]")
{
    CampaignState s;
    s.westAir = 1;
    MissionOffer o = Assault();
    KeepSuggestion(o);
    const Pos from = o.insertion;
    Site town;
    town.id = 3;
    town.kind = SiteKind::Village;
    town.owner = Side::East;
    s.sites.push_back(town);
    // onto it by helicopter, among his men too; a recon stays off, a jump lands short
    o.insertBy = InsertBy::Helicopter;
    CHECK(InsertionProblem(s, o, InsertBy::Helicopter, o.objective).empty());
    CHECK_FALSE(InsertionProblem(s, o, InsertBy::HelicopterJump, o.objective).empty());
    MoveInsertion(o, {o.objective.x + 50, o.objective.z});
    CHECK(LandsHot(o));
    CHECK(Distance(GroundWayIn(o), from) < 1); // (the vehicles still from our side)
    o.type = MissionType::Recon;
    CHECK_FALSE(InsertionProblem(s, o, InsertBy::Helicopter, o.objective).empty());
    o.type = MissionType::Assault;
    // his air defences keep helicopters out, not the plane; that takes an airfield
    CHECK_FALSE(InsertionOptions(s, o, true)[4].allowed);
    CHECK(InsertionOptions(s, o, false)[4].allowed);
    CHECK_FALSE(InsertionOptions(s, o, true)[5].allowed);
    InsertionGround g = Good();
    g.airDefence = true;
    o.insertBy = InsertBy::PlaneJump;
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::Foot);
    s.sites[0].owner = Side::West;
    s.sites[0].features = FeatureAirfield;
    CHECK(InsertionOptions(s, o, true)[5].allowed);
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::PlaneJump);
    CHECK(InsertionText(PlanInsertion(s, o, 6, g), 6) == "6 men, inserted by parachute from a plane");
    // the Cobra escorts a helicopter, not a plane
    o.airSupport = true;
    CHECK(EscortGoes(o, Ride::Blackhawk));
    CHECK_FALSE(EscortGoes(o, Ride::PlaneJump));
    CHECK(CiviliansPresent(s.sites[0]));
}
