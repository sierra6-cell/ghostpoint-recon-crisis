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
        CHECK_FALSE(InsertionProblem(s, o, by, near).empty());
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
