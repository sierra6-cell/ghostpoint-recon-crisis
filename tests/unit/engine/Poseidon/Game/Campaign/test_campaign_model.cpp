#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Game/Campaign/CampaignModel.hpp>
#include <Poseidon/Game/Campaign/Unattended.hpp>
#include <Poseidon/World/Terrain/Precipitation.hpp>

#include <algorithm>
#include <iterator>
#include <cmath>
#include <string>
#include <vector>

using namespace Poseidon::Campaign;

namespace
{
// A small island: a capital in the middle, towns, villages and hills round it.
std::vector<SiteSeed> Island()
{
    return {
        {"Capital", SiteKind::Capital, {6000, 6000}},    {"North Town", SiteKind::City, {6000, 9500}},
        {"South Town", SiteKind::City, {6200, 2500}},    {"Westend", SiteKind::Village, {1200, 6100}},
        {"Eastend", SiteKind::Village, {11000, 6000}},   {"Far North", SiteKind::Village, {2000, 11000}},
        {"Far South", SiteKind::Village, {10500, 1200}}, {"Mill", SiteKind::Local, {3500, 4000}},
        {"Hill 210", SiteKind::Hill, {1500, 2000}},      {"Hill 305", SiteKind::Hill, {9000, 10500}},
        {"Hill 150", SiteKind::Hill, {4500, 8000}},
    };
}

int Strength(const CampaignState& s, Side side)
{
    int n = 0;
    for (const Unit& u : s.units)
    {
        n += u.side == side ? u.strength : 0;
    }
    return n;
}
} // namespace

TEST_CASE("Campaign: the same seed gives the same war", "[campaign]")
{
    const CampaignState a = Generate("Eden", Island(), 42);
    const CampaignState b = Generate("Eden", Island(), 42);
    CHECK(Save(a) == Save(b));
    const CampaignState c = Generate("Eden", Island(), 43);
    CHECK(Save(a) != Save(c));
}

TEST_CASE("Campaign: the East holds the capital and towns, NATO is not yet ashore", "[campaign]")
{
    const CampaignState s = Generate("Eden", Island(), 7);
    REQUIRE(s.sites.size() == Island().size());
    for (const Site& site : s.sites)
    {
        if (site.kind == SiteKind::Capital || site.kind == SiteKind::City)
        {
            CHECK(site.owner == Side::East);
            REQUIRE(s.GarrisonOf(site.id));
            CHECK(s.GarrisonOf(site.id)->strength >= (site.kind == SiteKind::Capital ? 70 : 25));
        }
        CHECK(site.owner != Side::West);
    }
    CHECK_FALSE(s.landed);
    REQUIRE(s.FindUnit(s.playerUnitId));
    CHECK(s.FindUnit(s.playerUnitId)->strength == 4);
    CHECK(Strength(s, Side::East) > 100);
}

TEST_CASE("Campaign: three to five landing zones spread round the coast, each with an outpost", "[campaign]")
{
    const CampaignState s = Generate("Eden", Island(), 7);
    REQUIRE(s.landingSites.size() >= 3);
    CHECK(s.landingSites.size() <= 5);
    for (int id : s.landingSites)
    {
        const Site* site = s.FindSite(id);
        REQUIRE(site);
        CHECK(Distance(site->pos, {6000, 6000}) >= 2500);
        for (int other : s.landingSites)
        {
            CHECK((other == id || Distance(site->pos, s.FindSite(other)->pos) >= 2000));
        }
        REQUIRE(s.GarrisonOf(id));
        CHECK(s.GarrisonOf(id)->strength >= 5);
        CHECK(s.GarrisonOf(id)->strength <= 8);
        // known from overflights
        CHECK(s.FindIntel(s.GarrisonOf(id)->id));
    }
    const auto offers = Offers(s);
    CHECK(offers.size() == s.landingSites.size());
    for (const MissionOffer& o : offers)
    {
        CHECK(o.landing);
        CHECK(o.type == MissionType::Assault);
        CHECK(Distance(o.insertion, o.objective) > 500);
        // the whole route is inside the boundary, with room to spare
        CHECK(Distance(o.centre, o.insertion) + 300 < o.boundary);
        CHECK(Distance(o.centre, o.objective) + 300 < o.boundary);
    }
}

TEST_CASE("Campaign: no landing on an islet or inland; each landing says what speaks for and against it",
          "[campaign]")
{
    auto seeds = Island();
    for (SiteSeed& seed : seeds)
    {
        seed.coast = 3000; // inland
    }
    seeds[3].coast = 200;        // Westend: on the coast
    seeds[5].coast = 100;        // Far North: on the coast
    seeds[6].coast = 100;        // Far South: on the coast, but an islet
    seeds[6].mainland = false;
    const CampaignState s = Generate("Eden", seeds, 7);
    REQUIRE(s.landingSites.size() == 2);
    for (int id : s.landingSites)
    {
        const std::string& name = s.FindSite(id)->name;
        CHECK((name == "Westend" || name == "Far North"));
    }
    const auto offers = Offers(s);
    REQUIRE(offers.size() == 2);
    bool shortest = false, farthest = false;
    for (const MissionOffer& o : offers)
    {
        REQUIRE(o.notes.size() >= 3);
        for (const std::string& note : o.notes)
        {
            REQUIRE_FALSE(note.empty());
            CHECK((note[0] == '+' || note[0] == '-' || note[0] == ' '));
            shortest = shortest || note.find("shortest way to Capital") != std::string::npos;
            farthest = farthest || note.find("farthest from Capital") != std::string::npos;
        }
    }
    CHECK(shortest);
    CHECK(farthest);
}

namespace
{
// A base in the west, an enemy village on the way east, another past it and
// one off to the side; all three known to intel and small enough to assault.
CampaignState Front()
{
    CampaignState s;
    s.world = "Test";
    s.landed = true;
    s.sites = {{1, "Base", SiteKind::Hill, {1000, 6000}, Side::West},
               {2, "Near", SiteKind::Village, {2500, 6000}, Side::East},
               {3, "Far", SiteKind::Village, {3800, 6100}, Side::East},
               {4, "Side", SiteKind::Village, {1300, 8000}, Side::East},
               {5, "Capital", SiteKind::Capital, {9000, 6000}, Side::East}};
    int id = 10;
    for (int site = 2; site <= 5; site++)
    {
        Unit u;
        u.id = id++;
        u.strength = u.startStrength = site == 5 ? 80 : 6;
        u.pos = s.sites[site - 1].pos;
        u.siteId = site;
        s.units.push_back(u);
        Intel i;
        i.unitId = u.id;
        i.pos = u.pos;
        i.low = site == 5 ? 60 : 4;
        i.high = site == 5 ? 100 : 8;
        i.confidence = 0.5f;
        s.intel.push_back(i);
    }
    Unit team;
    team.id = id++;
    team.side = Side::West;
    team.kind = UnitKind::Recon;
    team.strength = 4;
    team.pos = {1000, 6000};
    s.units.push_back(team);
    s.playerUnitId = team.id;
    s.nextId = id;
    return s;
}

bool Offered(const std::vector<MissionOffer>& offers, const std::string& title)
{
    return std::any_of(offers.begin(), offers.end(), [&](const MissionOffer& o) { return o.title == title; });
}
} // namespace

TEST_CASE("Campaign: missions go out from the base, never past the enemy on the way", "[campaign]")
{
    CampaignState s = Front();
    auto offers = Offers(s);
    CHECK(Offered(offers, "Assault Near"));
    CHECK(Offered(offers, "Assault Side"));
    CHECK_FALSE(Offered(offers, "Assault Far")); // Near is in the way
    CHECK_FALSE(Offered(offers, "Recon Far"));
    for (const MissionOffer& o : offers)
    {
        // out from the base: the insertion is between the base and the objective
        CHECK(Distance(o.insertion, {1000, 6000}) < Distance(o.objective, {1000, 6000}));
    }

    // Near taken (and its garrison gone): Far is next
    s.sites[1].owner = Side::West;
    s.units[0].strength = 0;
    offers = Offers(s);
    CHECK(Offered(offers, "Assault Far"));
}

TEST_CASE("Campaign: support comes in fire teams of 4, one or two by the enemy", "[campaign]")
{
    CHECK(SupportFor(3) == 0);
    CHECK(SupportFor(5) == 0);
    CHECK(SupportFor(6) == 4);
    CHECK(SupportFor(9) == 4);
    CHECK(SupportFor(10) == 8);
    CHECK(SupportFor(40) == 8);
    CHECK(SupportText(4) == "a fire team of 4 (Bravo)");
    CHECK(SupportText(8) == "two fire teams of 4 (Bravo and Charlie)");
    // offers follow it, as far as manpower allows (requisition has no say)
    CampaignState s = Front(); // Near, Side: intel 4-8
    s.requisition = 0;
    s.manpower = 50;
    for (const MissionOffer& o : Offers(s))
    {
        if (o.type == MissionType::Assault)
        {
            CHECK(o.friendlySupport == SupportFor(8));
            CHECK(o.supportWanted == SupportFor(8));
        }
    }
    // no manpower to spare: none sent, and the offer says so
    s.requisition = 500;
    s.manpower = SupportTeamCost - 1;
    for (const MissionOffer& o : Offers(s))
    {
        if (o.type == MissionType::Assault)
        {
            CHECK(o.friendlySupport == 0);
            CHECK(o.brief.find("manpower allows none") != std::string::npos);
        }
    }
    // a team sent and two of it lost, one of the player's: manpower, not
    // requisition; a site taken brings it back; the landing's sending is free
    MissionOffer assault;
    assault.type = MissionType::Assault;
    assault.friendlySupport = 4;
    MissionResult r;
    r.friendlyStart = 4;
    MissionResult lost = r;
    lost.supportLost = 2;
    lost.friendlyLost = 1;
    CHECK(ManpowerFor(assault, lost) == -SupportTeamCost - SupportLossCost - 2 * OtherSquadLossCost(SupportLossCost));
    CHECK(OtherSquadLossCost(SupportLossCost) < SupportLossCost);
    CHECK(OtherSquadLossCost(HospitalLossCost) < HospitalLossCost);
    // (requisition only as before: less for not bringing the whole team back)
    CHECK(RequisitionFor(assault, lost) == RequisitionFor(assault, r) - (RequisitionTeamBack - RequisitionTeamBack * 3 / 4));
    MissionResult won = r;
    won.objectiveDone = true;
    CHECK(ManpowerFor(assault, won) == ManpowerForSite - SupportTeamCost);
    assault.landing = true;
    CHECK(ManpowerFor(assault, r) == 0);

    // saved
    CampaignState back;
    s.manpower = 37;
    REQUIRE(Load(Save(s), back));
    CHECK(back.manpower == 37);
    CHECK(CampaignState{}.manpower == ManpowerStart);
}

TEST_CASE("Campaign: patrols on the roads between towns, checkpoints at crossroads out of town", "[campaign]")
{
    const std::vector<Pos> crossroads = {
        {3000, 7000}, // out in the country
        {3100, 7300}, // too close to the first
        {6000, 6200}, // in the capital
    };
    const CampaignState s = Generate("Eden", Island(), 9, crossroads);
    int patrols = 0, checkpoints = 0;
    for (const Unit& u : s.units)
    {
        if (u.kind == UnitKind::Patrol)
        {
            patrols++;
            CHECK(u.strength >= 3);
            CHECK(u.strength <= 5);
            // from one town to another
            CHECK(Distance(u.pos, u.route) > 500);
            CHECK(Distance(u.pos, u.route) <= 3500);
            CHECK_FALSE(s.FindIntel(u.id));
        }
        if (u.kind == UnitKind::Checkpoint)
        {
            checkpoints++;
            CHECK(Distance(u.pos, {3000, 7000}) < 1);
            CHECK(u.strength >= 3);
            CHECK(u.strength <= 4);
            CHECK_FALSE(s.FindIntel(u.id));
        }
    }
    CHECK(patrols >= 3);
    CHECK(patrols <= 10);
    CHECK(checkpoints == 1);

    // their routes are saved
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    for (const Unit& u : s.units)
    {
        CHECK(Distance(back.FindUnit(u.id)->route, u.route) < 1);
    }

    // seen by one of them on the way: the garrison warned, fewer points
    MissionOffer o = Offers(s).front();
    MissionResult quiet;
    quiet.objectiveDone = true;
    quiet.friendlyStart = 4;
    MissionResult seen = quiet;
    seen.alerted = true;
    CHECK(RequisitionFor(o, seen) == RequisitionFor(o, quiet) - 25);
}

TEST_CASE("Campaign: commotion brings more and bigger patrols round the objective", "[campaign]")
{
    CampaignState s = Front();
    // one patrol of 4 on a road east of Far: within 3 km of Near, not of Side
    Unit patrol;
    patrol.id = 90;
    patrol.kind = UnitKind::Patrol;
    patrol.strength = patrol.startStrength = 4;
    patrol.pos = {4500, 6000};
    patrol.route = {5500, 6000};
    s.units.push_back(patrol);
    const auto offers = Offers(s);
    const auto near = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return o.title == "Assault Near"; });
    const auto recon = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return o.title == "Recon Side"; });
    REQUIRE(near != offers.end());
    REQUIRE(recon != offers.end());
    auto patrols = [](const CampaignState& c)
    {
        return std::count_if(c.units.begin(), c.units.end(),
                             [](const Unit& u) { return u.kind == UnitKind::Patrol && u.strength > 0; });
    };

    // a quiet recon: nothing changes
    CampaignState quiet = s;
    MissionResult r;
    r.friendlyStart = 4;
    r.objectiveDone = true;
    Apply(quiet, *recon, r);
    CHECK(quiet.FindUnit(90)->strength == 4);

    // a recon that was seen: +1
    CampaignState seen = s;
    MissionResult spotted = r;
    spotted.alerted = true;
    Apply(seen, *recon, spotted);
    CHECK(seen.FindUnit(90)->strength == 4); // Side is 2 km off its road: no
    CampaignState seenNear = s;
    MissionOffer reconNear = *near;
    reconNear.type = MissionType::Recon;
    Apply(seenNear, reconNear, spotted);
    CHECK(seenNear.FindUnit(90)->strength == 5);

    // assaults: +2 each, up to 8; and with only the one patrol round, a new
    // one comes out between the nearest enemy towns
    CampaignState hot = s;
    const auto before = patrols(hot);
    const auto lines = Apply(hot, *near, r);
    CHECK(hot.FindUnit(90)->strength == 6);
    CHECK(patrols(hot) == before + 1);
    CHECK(std::any_of(lines.begin(), lines.end(),
                      [](const std::string& l) { return l.find("stepped up its patrols") != std::string::npos; }));
    for (int i = 0; i < 3; i++)
    {
        Apply(hot, *near, r);
    }
    CHECK(hot.FindUnit(90)->strength == 8);
}

TEST_CASE("Campaign: insertions stay between the base and the objective", "[campaign]")
{
    CampaignState s = Front();
    auto offers = Offers(s);
    const Pos base{1000, 6000};
    // nothing usable within 1 km of the line from the base, except well round
    // the far side of each objective
    PlaceInsertions(offers,
                    [&](const MissionOffer& o, Pos p)
                    {
                        return Distance(p, base) > Distance(o.objective, base) ? 0.f : InsertionUnusable;
                    });
    for (const MissionOffer& o : offers)
    {
        // kept where they were (nothing usable on the base's side): never
        // moved round behind the objective
        CHECK(Distance(o.insertion, base) < Distance(o.objective, base));
    }
    // a spot near woods wins over the first one
    auto woods = Offers(s);
    const MissionOffer first = woods.front();
    PlaceInsertions(woods, [&](const MissionOffer& o, Pos p)
                    { return o.id == first.id ? Distance(p, {first.objective.x, first.objective.z + 400}) : 0.f; });
    CHECK(Distance(woods.front().insertion, {first.objective.x, first.objective.z + 400}) <
          Distance(first.insertion, {first.objective.x, first.objective.z + 400}));
    const float off = std::fabs(std::atan2(woods.front().insertion.x - first.objective.x,
                                           woods.front().insertion.z - first.objective.z) -
                                std::atan2(first.insertion.x - first.objective.x, first.insertion.z - first.objective.z));
    CHECK(off <= 1.05f); // at most 60 degrees round
}

TEST_CASE("Campaign: a checkpoint known on the way in is an assault's secondary objective", "[campaign]")
{
    CampaignState s = Front();
    // a checkpoint by the road into Near, known to intel (seen on a recon)
    Unit checkpoint;
    checkpoint.id = 91;
    checkpoint.kind = UnitKind::Checkpoint;
    checkpoint.strength = checkpoint.startStrength = 3;
    checkpoint.pos = {2000, 6250};
    s.units.push_back(checkpoint);
    Intel seen;
    seen.unitId = 91;
    seen.kind = UnitKind::Checkpoint;
    seen.pos = checkpoint.pos;
    seen.low = seen.high = 3;
    seen.confidence = 0.8f;
    s.intel.push_back(seen);

    const auto offers = Offers(s);
    const auto near = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return o.title == "Assault Near"; });
    const auto side = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return o.title == "Assault Side"; });
    REQUIRE(near != offers.end());
    REQUIRE(side != offers.end());
    CHECK(near->secondaryUnitId == 91);
    CHECK(side->secondaryUnitId == -1); // far off its way in
    CHECK(Distance(near->centre, near->secondary) + 250 < near->boundary); // inside the mission area
    CHECK(OrdersFor(s, *near).objectives.size() == 3);

    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    MissionResult cleared = r;
    cleared.secondaryDone = true;
    CHECK(RequisitionFor(*near, cleared) == RequisitionFor(*near, r) + 40);
    // the insertion moved: the secondary still inside
    auto moved = offers;
    PlaceInsertions(moved, [](const MissionOffer& o, Pos p) { return o.secondaryUnitId >= 0 ? Distance(p, {1900, 5700}) : 0.f; });
    for (const MissionOffer& o : moved)
    {
        if (o.secondaryUnitId >= 0)
        {
            CHECK(Distance(o.centre, o.secondary) + 250 < o.boundary);
        }
    }
}

TEST_CASE("Campaign: the command post's documents pin down the garrisons near it", "[campaign]")
{
    CampaignState s = Front();
    const auto offers = Offers(s);
    auto near = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return o.title == "Assault Near"; });
    REQUIRE(near != offers.end());
    const int farId = s.units[1].id; // Far: 1.3 km past Near, intel 4-8 at 0.5

    CampaignState with = s;
    MissionResult r;
    r.offerId = near->id;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.documents = true;
    const auto lines = Apply(with, *near, r);
    // (Near's survivors fell back to Far: the documents tell its strength now)
    const Intel* far = with.FindIntel(farId);
    REQUIRE(far);
    const int strength = with.FindUnit(farId)->strength;
    CHECK(far->low <= strength);
    CHECK(far->high >= strength);
    CHECK(far->high - far->low <= 2);
    CHECK(std::any_of(lines.begin(), lines.end(),
                      [](const std::string& l) { return l.find("Documents from the command post") == 0; }));

    MissionResult plain = r;
    plain.documents = false;
    CHECK(RequisitionFor(*near, r) == RequisitionFor(*near, plain) + 25);
}

TEST_CASE("Campaign: every mission has orders and objectives", "[campaign]")
{
    const CampaignState landing = Generate("Eden", Island(), 3);
    for (const MissionOffer& o : Offers(landing))
    {
        const Orders orders = OrdersFor(landing, o);
        CHECK_FALSE(orders.enemy.empty());
        CHECK_FALSE(orders.friendly.empty());
        CHECK(orders.friendly.find("Black Hawk") != std::string::npos);
        CHECK(orders.mission.find(landing.FindSite(o.siteId)->name) != std::string::npos);
        CHECK_FALSE(orders.intent.empty());
        CHECK_FALSE(orders.execution.empty());
        CHECK_FALSE(orders.support.empty());
        CHECK_FALSE(orders.command.empty());
        CHECK(orders.objectives.size() == 2);
    }
    const CampaignState s = Front();
    for (const MissionOffer& o : Offers(s))
    {
        const Orders orders = OrdersFor(s, o);
        CHECK(orders.friendly.find("Base") != std::string::npos); // our nearest base
        CHECK(orders.objectives.size() == 2);
    }
}

TEST_CASE("Campaign: before the landing the big garrisons are known, roughly", "[campaign]")
{
    const CampaignState s = Generate("Eden", Island(), 7);
    for (const Unit& u : s.units)
    {
        if (u.side != Side::East || u.siteId < 0)
        {
            continue;
        }
        const Site* site = s.FindSite(u.siteId);
        if (site->kind == SiteKind::Capital || site->kind == SiteKind::City || u.strength >= 6)
        {
            const Intel* i = s.FindIntel(u.id);
            REQUIRE(i);
            CHECK(i->low <= u.strength);
            CHECK(i->high >= u.strength);
            CHECK(i->confidence < 0.6f); // still worth a recon
        }
    }
}

TEST_CASE("Campaign: insertion points move off ground the game cannot use", "[campaign]")
{
    const CampaignState s = Generate("Eden", Island(), 7);
    auto offers = Offers(s);
    REQUIRE_FALSE(offers.empty());
    const auto before = offers;
    // the sea is east of x = 1300 for this test, and nothing is usable near
    // the far side of the island
    const auto dry = [](Pos p) { return p.x < 1300 || (p.x > 2000 && p.x < 10800); };
    PlaceInsertions(offers, dry);
    for (size_t k = 0; k < offers.size(); k++)
    {
        const MissionOffer& o = offers[k];
        if (dry(before[k].insertion))
        {
            CHECK(o.insertion.x == before[k].insertion.x);
            CHECK(o.insertion.z == before[k].insertion.z);
            continue;
        }
        if (!dry(o.insertion))
        {
            continue; // no usable spot at all: kept as it was
        }
        const float d0 = Distance(before[k].insertion, before[k].objective);
        const float d = Distance(o.insertion, o.objective);
        CHECK(d >= d0 * 0.6f - 1);
        CHECK(d <= d0 * 1.3f + 1);
        CHECK(Distance(o.centre, o.insertion) + 300 < o.boundary);
        CHECK(Distance(o.centre, o.objective) + 300 < o.boundary);
    }
    // nothing usable: unchanged
    auto stuck = Offers(s);
    PlaceInsertions(stuck, [](Pos) { return false; });
    CHECK(stuck.front().insertion.x == before.front().insertion.x);
}

TEST_CASE("Campaign: a won landing gives a base, intel and points; a lost one changes nothing but the turn",
          "[campaign]")
{
    CampaignState s = Generate("Eden", Island(), 11);
    const MissionOffer landing = Offers(s).front();
    const Unit* garrison = s.GarrisonOf(landing.siteId);
    REQUIRE(garrison);
    const int garrisonId = garrison->id;
    const int enemy = garrison->strength;

    CampaignState lost = s;
    MissionResult fail;
    fail.offerId = landing.id;
    fail.friendlyStart = 4;
    fail.friendlyLost = 4;
    Apply(lost, landing, fail);
    CHECK_FALSE(lost.landed);
    CHECK(lost.turn == 1);
    CHECK(lost.FindSite(landing.siteId)->owner == Side::East);
    CHECK(lost.requisition == 0);

    MissionResult win;
    win.offerId = landing.id;
    win.objectiveDone = true;
    win.friendlyStart = 4;
    win.friendlyLost = 1;
    win.enemyLosses.push_back({garrisonId, enemy});
    const auto lines = Apply(s, landing, win);
    CHECK(s.landed);
    CHECK(s.FindSite(landing.siteId)->owner == Side::West);
    CHECK_FALSE(s.GarrisonOf(landing.siteId));
    CHECK(s.requisition == 100 + RequisitionPerKill * enemy + RequisitionTeamBack * 3 / 4);
    CHECK(s.FindUnit(s.playerUnitId)->strength == 4); // replacements
    CHECK_FALSE(lines.empty());

    // ashore: new offers come from the base outwards
    const auto offers = Offers(s);
    REQUIRE_FALSE(offers.empty());
    int far = 0;
    for (const MissionOffer& o : offers)
    {
        CHECK_FALSE(o.landing);
        CHECK(o.siteId != landing.siteId);
        // beyond 3 km only the two nearest recons, so the war never stalls
        if (Distance(o.objective, s.FindSite(landing.siteId)->pos) > 3000)
        {
            CHECK(o.type == MissionType::Recon);
            far++;
        }
    }
    CHECK(far <= 2);
}

TEST_CASE("Campaign: spotted units become estimates, not counts, and intel ages", "[campaign]")
{
    int low = 0, high = 0;
    EstimateFromSeen(5, UnitKind::Infantry, low, high);
    CHECK(low == 5);
    CHECK(high > 5);
    EstimateFromSeen(0, UnitKind::Infantry, low, high);
    CHECK(high == 0);

    CampaignState s = Generate("Eden", Island(), 5);
    const MissionOffer landing = Offers(s).front();
    // a patrol seen on the way in
    const Unit* patrol = nullptr;
    for (const Unit& u : s.units)
    {
        if (u.kind == UnitKind::Patrol)
        {
            patrol = &u;
        }
    }
    REQUIRE(patrol);
    const int patrolId = patrol->id;
    REQUIRE_FALSE(s.FindIntel(patrolId));
    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.spotted.push_back({patrolId, 3, {100, 200}});
    Apply(s, landing, r);
    const Intel* i = s.FindIntel(patrolId);
    REQUIRE(i);
    CHECK(i->seen == 3);
    CHECK(i->low == 3);
    CHECK(i->high >= 4);
    const float fresh = i->confidence;

    // a turn with nothing seen: the report grows stale
    const auto offers = Offers(s);
    REQUIRE_FALSE(offers.empty());
    MissionResult quiet;
    quiet.friendlyStart = 4;
    Apply(s, offers.front(), quiet);
    REQUIRE(s.FindIntel(patrolId));
    CHECK(s.FindIntel(patrolId)->confidence < fresh);
}

TEST_CASE("Campaign: the save file round-trips", "[campaign]")
{
    CampaignState s = Generate("Eden", Island(), 99);
    const MissionOffer landing = Offers(s).front();
    MissionResult win;
    win.objectiveDone = true;
    win.friendlyStart = 4;
    Apply(s, landing, win);
    const std::string text = Save(s);
    CampaignState back;
    REQUIRE(Load(text, back));
    CHECK(Save(back) == text);
    CHECK(back.landed);
    CHECK(back.sites.size() == s.sites.size());
    CHECK(back.FindSite(s.sites.front().id)->name == s.sites.front().name);

    CampaignState untouched = s;
    CHECK_FALSE(Load("not a campaign", untouched));
    CHECK(Save(untouched) == text);
}

TEST_CASE("Campaign: echelons by strength", "[campaign]")
{
    CHECK(EchelonFor(4) == Echelon::Team);
    CHECK(EchelonFor(9) == Echelon::Squad);
    CHECK(EchelonFor(30) == Echelon::Platoon);
    CHECK(EchelonFor(80) == Echelon::Company);
}

TEST_CASE("Campaign: the clock runs through days and months", "[campaign]")
{
    CampaignState s;
    s.startYear = 1999;
    s.startMonth = 7;
    s.startDay = 30;
    CHECK(ClockText(s, 4 * 60 + 30) == "30 Jul 1999 04:30");
    CHECK(ClockText(s, 2 * 1440 + 23 * 60 + 5) == "1 Aug 1999 23:05");
    s.startMonth = 12;
    s.startDay = 31;
    CHECK(ClockText(s, 1440) == "1 Jan 2000 00:00");
    s.startYear = 2000;
    s.startMonth = 2;
    s.startDay = 28;
    CHECK(ClockText(s, 1440) == "29 Feb 2000 00:00");
}

TEST_CASE("Campaign: the start date picked is a real one, and kept in the save", "[campaign]")
{
    CampaignState s;
    SetStartDate(s, 2001, 2, 31);
    CHECK(ClockText(s, 0) == "28 Feb 2001 00:00");
    SetStartDate(s, 2004, 2, 31);
    CHECK(ClockText(s, 0) == "29 Feb 2004 00:00");
    SetStartDate(s, 12, 14, 0);
    CHECK((s.startYear == FirstStartYear && s.startMonth == 12 && s.startDay == 1));
    s = Generate("Eden", Island(), 99);
    SetStartDate(s, 1987, 12, 24);
    CampaignState loaded;
    REQUIRE(Load(Save(s), loaded));
    CHECK(ClockText(loaded, 0) == "24 Dec 1987 00:00");
}

TEST_CASE("Campaign: first light by the time of year", "[campaign]")
{
    CampaignState s; // (July)
    CHECK(FirstLight(s, 0) == 4 * 60 + 30);
    SetStartDate(s, 1999, 6, 1);
    CHECK(FirstLight(s, 0) == 4 * 60 + 30);
    SetStartDate(s, 1999, 12, 21);
    CHECK(FirstLight(s, 0) >= 6 * 60 + 30);
    CHECK(FirstLight(s, 0) <= 6 * 60 + 45);
    CHECK(StartTime(MissionType::Assault, 2 * 60, FirstLight(s, 0)) == FirstLight(s, 0));
}

TEST_CASE("Campaign: assaults go in at first light, recons after dark", "[campaign]")
{
    const int64_t day = 3 * 1440;
    CHECK(StartTime(MissionType::Assault, day + 10 * 60) == day + 10 * 60);
    CHECK(StartTime(MissionType::Assault, day + 23 * 60) == day + 1440 + 4 * 60 + 30);
    CHECK(StartTime(MissionType::Assault, day + 2 * 60) == day + 4 * 60 + 30);
    CHECK(StartTime(MissionType::Recon, day + 10 * 60) == day + 20 * 60 + 30);
    CHECK(StartTime(MissionType::Recon, day + 2 * 60) == day + 2 * 60);
    CHECK(StartTime(MissionType::Recon, day + 21 * 60) == day + 21 * 60);
}

TEST_CASE("Campaign: missions move the clock on and stale intel fades by the hour", "[campaign]")
{
    CampaignState s = Generate("Eden", Island(), 21);
    CHECK(ClockText(s, s.minutes) == "17 Jul 1999 04:30");
    const MissionOffer landing = Offers(s).front();
    CHECK(landing.start == s.minutes); // the landing goes in at once
    REQUIRE_FALSE(s.intel.empty());
    // a report on the capital, not refreshed by this mission
    int capitalUnit = -1;
    for (const Unit& u : s.units)
    {
        if (u.kind == UnitKind::Headquarters)
        {
            capitalUnit = u.id;
        }
    }
    REQUIRE(s.FindIntel(capitalUnit));
    const float before = s.FindIntel(capitalUnit)->confidence;

    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.minutes = 90;
    Apply(s, landing, r);
    // 90 minutes of mission, then 4 hours consolidating
    CHECK(s.minutes == landing.start + 90 + 4 * 60);
    REQUIRE(s.FindIntel(capitalUnit));
    CHECK(s.FindIntel(capitalUnit)->confidence < before);

    // the next missions are planned from there, at their proper hour
    for (const MissionOffer& o : Offers(s))
    {
        CHECK(o.start >= s.minutes + 120);
        const int64_t m = o.start % 1440;
        if (o.type == MissionType::Recon)
        {
            CHECK((m < 6 * 60 || m >= 19 * 60));
        }
        else
        {
            CHECK((m >= 4 * 60 + 30 && m < 22 * 60));
        }
    }
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.minutes == s.minutes);
    CHECK(Save(back) == Save(s));
}

TEST_CASE("Campaign: requisition buys from the armory, as the sites held allow", "[campaign]")
{
    CampaignState s = Front(); // one site held: the base
    s.requisition = 160;
    // locked: not in the gear screen
    CHECK_FALSE(WeaponAllowed(s, "GR_M240"));
    CHECK_FALSE(WeaponAllowed(s, "gr_m240nv"));
    CHECK_FALSE(OptionAllowed(s, "AN/PVS-4"));
    CHECK_FALSE(OptionAllowed(s, "Suppressed"));
    CHECK_FALSE(OptionAllowed(s, "Suppressor", "Rifleman"));
    // (a pistol's suppressor: from the start)
    CHECK(OptionAllowed(s, "Suppressor", "Rifleman", true));
    CHECK(OptionAllowed(s, "Suppressor (KAC)", "", true));
    CHECK(WeaponAllowed(s, "GR_M92FSSD"));
    CHECK(WeaponAllowed(s, "GR_Glock17SD"));
    CHECK_FALSE(WeaponAllowed(s, "GR_MP5SD"));
    CHECK_FALSE(WeaponAllowed(s, "GR_M4CCO"));
    CHECK_FALSE(WeaponAllowed(s, "GR_M4_c"));
    CHECK(OptionAllowed(s, "Reflex")); // (from the start)
    CHECK_FALSE(OptionAllowed(s, "CCO"));
    CHECK_FALSE(OptionAllowed(s, "ACOG"));
    CHECK_FALSE(OptionAllowed(s, "Double"));
    CHECK_FALSE(KitAllowed(s, "Sniper"));
    CHECK_FALSE(WeaponAllowed(s, "GR_SR25"));
    // the OICW: not at all
    CHECK_FALSE(WeaponAllowed(s, "GR_OICW"));
    CHECK_FALSE(WeaponAllowed(s, "GR_OICWGL"));
    CHECK_FALSE(OptionAllowed(s, "MasterKey"));
    CHECK_FALSE(WeaponAllowed(s, "GR_SA80"));
    CHECK_FALSE(WeaponAllowed(s, "GR_MM1"));
    CHECK_FALSE(KitAllowed(s, "BlackOps"));
    // and the rest there from the start
    CHECK(WeaponAllowed(s, "GR_M249"));
    CHECK(WeaponAllowed(s, "GR_M60"));
    CHECK(WeaponAllowed(s, "GR_M4"));
    CHECK(WeaponAllowed(s, "GR_M24"));
    CHECK(OptionAllowed(s, "Iron sights"));
    CHECK(OptionAllowed(s, "Single"));
    CHECK(OptionAllowed(s, "Scope"));
    CHECK(KitAllowed(s, "Rifleman"));
    CHECK(KitAllowed(s, "Support"));

    CHECK(CannotUnlock(s, "nvscope_rifleman") == "needs 2 sites held");
    CHECK(CannotUnlock(s, "sr25") == "needs Snipers first");
    CHECK(CannotUnlock(s, "m240").empty());
    REQUIRE(Unlock(s, "m240"));
    CHECK(s.requisition == 10);
    CHECK(WeaponAllowed(s, "GR_M240"));
    CHECK_FALSE(WeaponAllowed(s, "GR_M240NV")); // the night scope is its own item
    CHECK(CannotUnlock(s, "m240") == "unlocked");
    CHECK(CannotUnlock(s, "suppressors") == "needs 300 requisition");
    CHECK_FALSE(Unlock(s, "suppressors"));
    CHECK(s.requisition == 10);
    CHECK(s.log.back().find("requisitioned M240 for the gunners") != std::string::npos);

    // the snipers, then the SR-25 on top
    s.requisition = 550;
    REQUIRE(Unlock(s, "sniper"));
    CHECK(KitAllowed(s, "sniper"));
    CHECK_FALSE(WeaponAllowed(s, "GR_SR25"));
    CHECK(CannotUnlock(s, "sr25").empty());
    REQUIRE(Unlock(s, "sr25"));
    CHECK(WeaponAllowed(s, "GR_SR25"));
    CHECK(s.requisition == 0);

    // saved
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(Unlocked(back, "m240"));
    CHECK_FALSE(Unlocked(back, "suppressors"));
}

TEST_CASE("Campaign: the recon report sets the intel and pays for what it got right", "[campaign]")
{
    Pos p;
    REQUIRE(ParseGrid("025060", p));
    CHECK(p.x == 2550);
    CHECK(p.z == 6050);
    CHECK(ParseGrid(" 025 060 ", p));
    CHECK_FALSE(ParseGrid("02506", p));
    CHECK_FALSE(ParseGrid("Ca52", p));
    CHECK(GridText({2599, 6001}) == "025060");
    // roughly right: within about a third, at least one either way
    CHECK(ReportRight(6, 6));
    CHECK(ReportRight(5, 6));
    CHECK(ReportRight(8, 6));
    CHECK_FALSE(ReportRight(9, 6));
    CHECK(ReportRight(2, 1));
    CHECK_FALSE(ReportRight(1, 0)); // nothing there

    CampaignState s = Front();
    const int nearId = s.units[0].id; // Near: 6 at 2500,6000, intel 4-8
    MissionOffer recon;
    recon.id = 99;
    recon.type = MissionType::Recon;
    recon.siteId = 2;
    recon.objective = {2500, 6000};
    MissionResult r;
    r.offerId = recon.id;
    r.objectiveDone = true;
    r.friendlyStart = 4;

    MissionResult reported = r;
    ReportLine infantry;
    infantry.count = 12; // over-reported: intel takes it all the same
    infantry.pos = {2550, 6050};
    ReportLine truck;
    truck.kind = ReportKind::Vehicles;
    truck.count = 1;
    truck.pos = {2550, 6050};
    truck.right = true;
    reported.report = {infantry, truck};
    CHECK(RequisitionFor(recon, reported) == RequisitionFor(recon, r) + ReportReward);
    // manpower too: the recon itself, and the right line by how big it is
    CHECK(ManpowerFor(recon, r) == ReconManpower);
    CHECK(ManpowerFor(recon, reported) == ReconManpower + 2);
    ReportLine tanks;
    tanks.kind = ReportKind::Armour;
    CHECK(ReportLineManpower(tanks) == 3);
    ReportLine few;
    few.count = 3;
    CHECK(ReportLineManpower(few) == 1);
    few.count = 12;
    CHECK(ReportLineManpower(few) == 3);

    CampaignState with = s;
    const auto lines = Apply(with, recon, reported);
    const Intel* near = with.FindIntel(nearId);
    REQUIRE(near);
    CHECK(near->low <= 12);
    CHECK(near->high >= 12);
    CHECK(near->low > 8);
    CHECK(std::any_of(lines.begin(), lines.end(),
                      [](const std::string& l) { return l.find("Recon report: 1 of 2 lines") == 0; }));
    // with no report: a line says so, and the intel stays as it was
    CampaignState without = s;
    const auto plain = Apply(without, recon, r);
    CHECK(without.FindIntel(nearId)->high == 8);
    CHECK(std::any_of(plain.begin(), plain.end(),
                      [](const std::string& l) { return l.find("No recon report") == 0; }));
}

TEST_CASE("Campaign: a patrol in the report counts where it was seen, and along its road", "[campaign]")
{
    // three walking east, a square a snapshot (100 m)
    std::vector<ReportSnapshot> history;
    for (int t = 0; t < 5; t++)
    {
        ReportSnapshot s;
        for (int m = 0; m < 3; m++)
        {
            s.push_back({ReportKind::Infantry, {2050.f + t * 100 + m * 3, 6050}});
        }
        s.push_back({ReportKind::Vehicles, {2500, 6400}});
        history.push_back(s);
    }
    ReportLine seen;
    seen.count = 3;
    REQUIRE(ParseGrid("020060", seen.pos)); // where they were at first
    int actual = 0;
    CHECK(ReportLineRight(seen, history, actual));
    CHECK(actual == 3);
    CHECK(ReportCount(history.back(), ReportKind::Infantry, seen.pos) == 0); // gone on since
    ReportLine elsewhere = seen;
    REQUIRE(ParseGrid("030070", elsewhere.pos));
    CHECK_FALSE(ReportLineRight(elsewhere, history, actual));
    ReportLine car;
    car.kind = ReportKind::Vehicles;
    car.count = 1;
    REQUIRE(ParseGrid("025064", car.pos));
    CHECK(ReportLineRight(car, history, actual));

    // intel: a patrol reported halfway along its road is that patrol
    CampaignState s = Front();
    Unit patrol;
    patrol.id = s.nextId++;
    patrol.kind = UnitKind::Patrol;
    patrol.strength = 4;
    patrol.pos = {2500, 7500};
    patrol.route = {4500, 7500};
    s.units.push_back(patrol);
    MissionOffer recon;
    recon.id = 98;
    recon.type = MissionType::Recon;
    recon.siteId = 2;
    recon.objective = {2500, 6000};
    MissionResult r;
    r.offerId = recon.id;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    ReportLine onRoad;
    onRoad.count = 4;
    onRoad.pos = {3550, 7550};
    r.report = {onRoad};
    Apply(s, recon, r);
    const Intel* i = s.FindIntel(patrol.id);
    REQUIRE(i);
    CHECK(i->low <= 4);
    CHECK(i->high >= 4);
}

TEST_CASE("Campaign: the weather comes in fronts on the clock, not at random", "[campaign]")
{
    CampaignState s;
    s.seed = 12345;
    // the same hour, the same weather
    const Weather a = WeatherAt(s, 3000), b = WeatherAt(s, 3000);
    CHECK(a.overcast == b.overcast);
    CHECK(a.fog == b.fog);
    // over two weeks: clear spells and rain both, changing slowly
    bool clear = false, rain = false;
    float steepest = 0;
    Weather last = WeatherAt(s, 0);
    for (int64_t m = 60; m < 14 * 24 * 60; m += 60)
    {
        const Weather w = WeatherAt(s, m);
        CHECK(w.overcast >= 0);
        CHECK(w.overcast <= 1);
        CHECK(w.fog <= 0.6f);
        clear = clear || w.overcast < 0.3f;
        rain = rain || w.rain > 0.5f;
        steepest = std::max(steepest, std::abs(w.overcast - last.overcast));
        last = w;
    }
    CHECK(clear);
    CHECK(rain);
    CHECK(steepest < 0.15f); // never from clear to storm in an hour
    CHECK(WeatherText({0.1f, 0, 0}) == "clear");
    CHECK(WeatherText({0.9f, 0.3f, 0.5f}) == "rain, mist");
    CHECK(WeatherText({0.9f, 0.3f, 0.8f}) == "heavy rain, mist");
    CHECK(WeatherText({0.7f, 0, 0.2f}) == "overcast, showers");
}

TEST_CASE("Precipitation: none under light cloud, showers and downpours under heavy", "[campaign]")
{
    namespace Rain = Poseidon::Precipitation;
    CHECK(Rain::Most(0.5f) == 0);
    CHECK(Rain::Most(0.62f) == 0);
    CHECK(Rain::Most(0.9f) > 0.999f);
    CHECK(Rain::Most(1.0f) == 1);
    int showers = 0, downpours = 0;
    for (int i = 0; i < 100; i++)
    {
        for (int k = 0; k <= 10; k++)
        {
            const float rain = Rain::Spell(1, (i + 0.5f) / 100, k / 10.0f);
            CHECK(rain > 0.1f);
            CHECK(rain <= 1);
            // never more than the clouds allow
            CHECK(Rain::Spell(0.3f, (i + 0.5f) / 100, k / 10.0f) <= 0.3f);
            showers += rain <= 0.401f, downpours += rain >= 0.749f;
        }
    }
    CHECK(showers >= 300);
    CHECK(downpours >= 400);
    CHECK(Rain::Downpour(0.3f) == 0);
    CHECK(Rain::Downpour(0.95f) == 1);
    CHECK(Rain::Thunder(0.6f) == 0);
    CHECK(Rain::Thunder(1) > 0.2f);
    // the campaign's skies: dry most of the time, yet downpours in any month
    CampaignState s;
    for (int seed : {12345, 777001, 998877})
    {
        s.seed = seed;
        int dry = 0, heavy = 0, light = 0, all = 0;
        for (int64_t m = 0; m < 30 * 24 * 60; m += 30, all++)
        {
            const Weather w = WeatherAt(s, m);
            dry += w.rain < 0.1f, heavy += w.rain >= 0.65f, light += w.rain >= 0.1f && w.rain < 0.35f;
        }
        CHECK(dry > all / 2);
        CHECK(heavy > all / 25);
        CHECK(light > all / 25);
    }
}

TEST_CASE("Campaign: a saved loadout's removed weapons become what replaced them", "[campaign]")
{
    CHECK(CurrentWeaponClass("GR_M9") == "GR_M92FS");
    CHECK(CurrentWeaponClass("GR_M92FS") == "GR_M92FS");
    CHECK(CurrentWeaponClass("GR_AN94_i") == "GR_AK74");
    // (Ghost Recon's own grenadiers' rifles and Aimpoint M4: the user's)
    CHECK(CurrentWeaponClass("GR_M16GL") == "GR_M16_ig");
    CHECK(CurrentWeaponClass("GR_OICWGL") == "GR_M16_ig");
    CHECK(CurrentWeaponClass("GR_AK74GL") == "GR_AK74_ig");
    CHECK(CurrentWeaponClass("GR_M4CCO") == "GR_M4_c");
    CHECK(CurrentWeaponClass("GR_M16_igl") == "GR_M16_igl");
    CHECK(CurrentWeaponClass("GR_M16_rg") == "GR_M16_rg");
    CHECK(CurrentWeaponClass("GR_VSS") == "GR_VSS");
    CHECK(CurrentWeaponClass("GR_VSS_rx") == "GR_ASVal_r");
    CHECK(CurrentWeaponClass("GR_VSS_qt") == "GR_VSS");
    CHECK(CurrentWeaponClass("GR_VSS_qx") == "GR_VSS");
    CHECK(CurrentWeaponClass("GR_VSS_nx") == "GR_VSS_n");
    CHECK(CurrentWeaponClass("GR_ASVal_iy") == "GR_ASVal");
    CHECK(CurrentWeaponClass("GR_ASVal_ry") == "GR_ASVal_r");
    CHECK(CurrentWeaponClass("GR_ASVal_ij") == "GR_ASVal_ij");
    CHECK(CurrentWeaponClass("M16") == "M16");
    CampaignState s = Front(), back;
    s.roster.push_back({1, "Rifleman", {"GR_OICW", "GR_M1911", ""}, {{5}, {3}, {}}, "A. Shaw", 2, 1, true});
    REQUIRE(Load(Save(s), back));
    REQUIRE(back.roster.size() == 1);
    CHECK(back.roster[0].weapons[0] == "GR_M4");
    CHECK(back.roster[0].weapons[1] == "GR_M92FS");
    CHECK(back.roster[0].counts[0] == std::vector<int>{5});
}

TEST_CASE("Campaign: the roster's classes and loadouts are saved", "[campaign]")
{
    CampaignState s = Front();
    s.roster.push_back({1, "Sniper", {"GR_M24_v", "GR_M92FS", ""}, {{5}, {3}, {}}, "A. Shaw", 2, 1, true});
    s.roster.push_back({3, "", {"GR_M249", "", "GR_AT4"}, {{4}, {}, {2}}, "B. Tate", 0, 0, false});
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    REQUIRE(back.roster.size() == 2);
    CHECK(back.roster[0].kit == "Sniper");
    CHECK(back.roster[0].weapons[0] == "GR_M24_v");
    CHECK(back.roster[0].weapons[2].empty());
    CHECK(back.roster[0].counts[0] == std::vector<int>{5});
    CHECK(back.roster[1].kit.empty());
    CHECK(back.roster[1].weapons[1].empty());
    CHECK(back.roster[1].counts[2] == std::vector<int>{2});
    CHECK(Save(back) == Save(s));
}

TEST_CASE("Campaign: each callsign's losses are kept over the campaign", "[campaign]")
{
    CHECK(FireTeamCallsign(0) == "Bravo");
    CHECK(FireTeamCallsign(1) == "Charlie");
    CampaignState s = Front();
    MissionOffer assault;
    assault.id = 97;
    assault.type = MissionType::Assault;
    assault.siteId = 2;
    assault.objective = {2500, 6000};
    assault.friendlySupport = 8;
    MissionResult r;
    r.offerId = assault.id;
    r.friendlyStart = 4;
    r.friendlyLost = 1;
    r.supportLost = 3;
    r.fireTeamLost = {2, 1};
    const auto lines = Apply(s, assault, r);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l == "Bravo: 2 killed (2 in 1 mission)."; }));
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l.find("Alpha: 1 killed") == 0; }));
    // and again, one team: the totals add up
    assault.friendlySupport = 4;
    r.friendlyLost = 0;
    r.supportLost = 1;
    r.fireTeamLost = {}; // (the game did not say whose: the first's)
    Apply(s, assault, r);
    REQUIRE(s.teams.size() == 3);
    CHECK(s.teams[0].callsign == "Alpha");
    CHECK(s.teams[0].missions == 2);
    CHECK(s.teams[0].lost == 1);
    CHECK(s.teams[1].callsign == "Bravo");
    CHECK(s.teams[1].lost == 3);
    CHECK(s.teams[2].missions == 1);
    // saved
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    REQUIRE(back.teams.size() == 3);
    CHECK(back.teams[1].callsign == "Bravo");
    CHECK(back.teams[1].lost == 3);
    CHECK(back.teams[1].missions == 2);
    // a save from before the stock callsigns: Rapier, Hammer 1 and 2
    std::string old = Save(s);
    auto rename = [&](const std::string& from, const std::string& to)
    {
        const size_t at = old.find(" " + from + "\n");
        REQUIRE(at != std::string::npos);
        old.replace(at + 1, from.size(), to);
    };
    rename("Alpha", "Rapier");
    rename("Bravo", "Hammer 1");
    rename("Charlie", "Hammer 2");
    CampaignState earlier;
    REQUIRE(Load(old, earlier));
    REQUIRE(earlier.teams.size() == 3);
    CHECK(earlier.teams[0].callsign == "Alpha");
    CHECK(earlier.teams[1].callsign == "Bravo");
    CHECK(earlier.teams[2].callsign == "Charlie");
}

TEST_CASE("Campaign: strategic points are held in strength, worth more, and give while held", "[campaign]")
{
    CHECK(SiteValue(0) == 100);
    CHECK(SiteValue(FeatureAirfield) == 200);
    CHECK(SiteManpower(FeaturePort) == ManpowerForSite + 30);
    CHECK(SiteManpowerPerTurn(0) == 1);
    CHECK(SiteManpowerPerTurn(FeatureAirfield) > SiteManpowerPerTurn(FeatureFuel));
    CHECK(FeatureText(FeatureAirfield | FeatureFuel) == "airfield, fuel station");
    // generated: always held, more strongly
    std::vector<SiteSeed> seeds = {{"Capital", SiteKind::Capital, {9000, 6000}},
                                   {"Town", SiteKind::Village, {3000, 6000}},
                                   {"Airfield", SiteKind::Local, {5000, 9000}, true, 3000, FeatureAirfield}};
    const CampaignState g = Generate("Test", seeds, 7);
    const Site* airfield = nullptr;
    for (const Site& s : g.sites)
    {
        airfield = s.name == "Airfield" ? &s : airfield;
    }
    REQUIRE(airfield);
    CHECK(airfield->features == FeatureAirfield);
    REQUIRE(g.GarrisonOf(airfield->id));
    CHECK(g.GarrisonOf(airfield->id)->strength >= 4 + GarrisonFor(FeatureAirfield));
    // saved
    CampaignState back;
    REQUIRE(Load(Save(g), back));
    CHECK(back.FindSite(airfield->id)->features == FeatureAirfield);

    // an older campaign: the points added (a town's feature, a new site)
    CampaignState s = Front();
    const int before = int(s.sites.size());
    const int nearStrength = s.units[0].strength;
    std::vector<SiteSeed> later = {{"Near", SiteKind::Village, {2500, 6000}, true, 3000, FeatureFuel},
                                   {"Port", SiteKind::Local, {5000, 5000}, true, 100, FeaturePort}};
    CHECK(AddFeatures(s, later) == 2);
    CHECK(AddFeatures(s, later) == 0); // (once)
    CHECK(int(s.sites.size()) == before + 1);
    CHECK(s.units[0].strength == nearStrength + GarrisonFor(FeatureFuel));

    // held: the port pays every turn; a hospital makes losses cheaper
    for (Site& site : s.sites)
    {
        if (site.name == "Port")
        {
            site.owner = Side::West;
        }
    }
    const auto offers = Offers(s);
    REQUIRE(!offers.empty());
    const MissionOffer o = offers.front();
    CHECK(o.lossCost == SupportLossCost);
    MissionResult r;
    r.offerId = o.id;
    r.friendlyStart = 4;
    const int req = s.requisition, man = s.manpower;
    Apply(s, o, r);
    CHECK(s.manpower >= man + PortManpower - (o.landing ? 0 : o.friendlySupport / FireTeam * SupportTeamCost));
    CHECK(s.requisition >= req + PortRequisition);
    s.sites[0].features |= FeatureHospital; // the base
    for (const MissionOffer& next : Offers(s))
    {
        CHECK(next.lossCost == HospitalLossCost);
    }
}

TEST_CASE("Campaign: the enemy digs in as towns fall: strongpoints, then treeline defence lines", "[campaign]")
{
    CampaignState s = Front(); // the base, Near/Far/Side (6 each), the capital (80)
    CHECK(EnemyPosture(s) == 0);
    // towns taken since the landing
    auto take = [&](const std::string& name, Pos at)
    {
        Site site;
        site.id = s.nextId++;
        site.name = name;
        site.kind = SiteKind::Village;
        site.pos = at;
        site.owner = Side::West;
        s.sites.push_back(site);
    };
    take("A", {1000, 4000});
    take("B", {1000, 3000});
    CHECK(EnemyPosture(s) == 1);
    take("C", {1000, 2000});
    take("D", {1000, 1000});
    CHECK(EnemyPosture(s) == 2);

    const int capitalUnit = s.units[3].id; // 80 at the capital
    const int nearUnit = s.units[0].id;    // 6 at Near: too few to dig in
    MissionOffer recon;
    recon.id = 96;
    recon.type = MissionType::Recon;
    recon.siteId = 3; // Far
    recon.objective = {3800, 6100};
    MissionResult r;
    r.offerId = recon.id;
    r.friendlyStart = 4;
    const auto lines = Apply(s, recon, r);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l.find("digging in") != std::string::npos; }));
    std::vector<const Unit*> dug;
    for (const Unit& u : s.units)
    {
        if (u.kind == UnitKind::DefenceLine && u.strength > 0)
        {
            dug.push_back(&u);
        }
    }
    REQUIRE(dug.size() == 2); // the capital's two (the villages are too weak)
    for (const Unit* u : dug)
    {
        CHECK(u->guards == 5);
        CHECK(u->siteId == -1);
        CHECK(u->strength >= 3);
        CHECK(std::abs(Distance(u->pos, {9000, 6000}) - DefenceLineOut) < 1);
    }
    CHECK(s.FindUnit(capitalUnit)->strength == 80 - dug[0]->strength - dug[1]->strength);
    CHECK(s.FindUnit(nearUnit)->strength == 6);
    // saved
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(Save(back) == Save(s));

    // the capital taken: its lines fall back with it (to the nearest garrison)
    for (Site& site : s.sites)
    {
        if (site.id == 5)
        {
            site.owner = Side::West;
        }
    }
    s.units[3].strength = 0;
    Apply(s, recon, r);
    for (const Unit& u : s.units)
    {
        if (u.kind == UnitKind::DefenceLine && u.guards == 5) // (the men gone to another town may dig in there)
        {
            CHECK(u.strength == 0);
        }
    }
    // alert: within 3 km of a fight in the last day
    s.lastFight = {3800, 6100};
    s.lastFightAt = 1000;
    CHECK(DefenceAlert(s, {4000, 6000}, 1500));
    CHECK_FALSE(DefenceAlert(s, {4000, 6000}, 1000 + 25 * 60));
    CHECK_FALSE(DefenceAlert(s, {9000, 6000}, 1500));

    // sites won back by the enemy: it goes by the most ever taken, and stays dug in
    CHECK(s.mostTaken >= 4);
    for (Site& site : s.sites)
    {
        if (site.name == "C" || site.name == "D" || site.id == 5)
        {
            site.owner = Side::East;
        }
    }
    CHECK(SitesTaken(s) == 2);
    CHECK(EnemyPosture(s) == 2);
    CampaignState reloaded;
    REQUIRE(Load(Save(s), reloaded));
    CHECK(reloaded.mostTaken == s.mostTaken);
    CHECK(EnemyPosture(reloaded) == 2);
}

TEST_CASE("Campaign: the M2 team goes with an assault for manpower, once two sites are held", "[campaign]")
{
    CampaignState s = Front(); // one site held: the base
    s.manpower = 100;
    s.rank = DeltaRank; // (a Specialist's)
    for (const MissionOffer& o : Offers(s))
    {
        CHECK_FALSE(o.m2Available);
    }
    Site taken;
    taken.id = s.nextId++;
    taken.name = "Taken";
    taken.pos = {1000, 4000};
    taken.owner = Side::West;
    s.sites.push_back(taken);
    bool any = false;
    for (const MissionOffer& o : Offers(s))
    {
        CHECK(o.m2Available == (o.type == MissionType::Assault));
        any = any || o.m2Available;
    }
    CHECK(any);
    // sent: its cost, its losses, its own record (Delta)
    {
        CampaignState pfc = s;
        pfc.rank = 0;
        for (const MissionOffer& o : Offers(pfc))
        {
            CHECK_FALSE(o.m2Available); // (not a PFC's)
        }
    }
    MissionOffer assault;
    assault.id = 95;
    assault.type = MissionType::Assault;
    assault.siteId = 2;
    assault.objective = {2500, 6000};
    assault.m2Team = true;
    MissionResult r;
    r.offerId = assault.id;
    r.friendlyStart = 4;
    r.m2Lost = 1;
    CHECK(ManpowerFor(assault, r) == -M2TeamCost - OtherSquadLossCost(SupportLossCost));
    const auto lines = Apply(s, assault, r);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l == "Delta: 1 killed (1 in 1 mission)."; }));
    // too little manpower: not on offer
    s.manpower = M2TeamCost - 1;
    for (const MissionOffer& o : Offers(s))
    {
        CHECK_FALSE(o.m2Available);
    }
}

namespace
{
// Front(), with Near taken (ours), the main base at the Hill, and Far's
// garrison big enough to spare men; Side at its ceiling, so the only move
// left to the East is the counterattack.
CampaignState Counterattackable()
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.sites[1].owner = Side::West;
    s.units[0].strength = 0;
    s.units[1].strength = s.units[1].startStrength = 20; // Far
    s.units[2].strength = ReinforceCap;                  // Side
    return s;
}

bool Says(const std::vector<std::string>& lines, const std::string& text)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(text) != std::string::npos; });
}
} // namespace

TEST_CASE("Enemy turn: a counterattack forms up, is known, and is offered to defend", "[campaign]")
{
    CampaignState s = Counterattackable();
    const auto lines = EnemyTurn(s);
    CHECK(Says(lines, "retake Near"));
    const Unit* attack = PendingCounterattack(s);
    REQUIRE(attack);
    CHECK(attack->guards == 2);
    CHECK(attack->side == Side::East);
    CHECK(attack->siteId == -1);
    CHECK(attack->strength == 14);                    // 12 + 2 for the site taken
    CHECK(s.GarrisonOf(3)->strength == 10); // Far keeps half
    CHECK(s.GarrisonOf(4)->strength == 6); // Side's spare makes up the rest
    CHECK(std::abs(Distance(attack->pos, {2500, 6000}) - CounterattackFormUp) < 1);
    REQUIRE(s.FindIntel(attack->id));
    CHECK(s.FindIntel(attack->id)->high >= attack->strength);

    const auto offers = Offers(s);
    REQUIRE_FALSE(offers.empty());
    CHECK(offers[0].type == MissionType::Defend);
    CHECK(offers[0].siteId == 2);
    CHECK(offers[0].targetUnitId == attack->id);
    CHECK(offers[0].title == "Defend Near");
    CHECK(offers[0].start == s.minutes + 120); // the enemy does not wait for first light
    CHECK(offers[0].friendlySupport == 2 * FireTeam);
    const Orders orders = OrdersFor(s, offers[0]);
    CHECK(orders.mission.find("Hold Near") != std::string::npos);
    CHECK(orders.objectives.size() == 2);

    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(Save(back) == Save(s));
    CHECK(PendingCounterattack(back));
    CHECK(back.baseSiteId == 1);
    CHECK(back.lastCounterattackTurn == s.lastCounterattackTurn);

    // only one at a time, and not again for a while
    const int id = attack->id;
    // (unanswered: it goes in, as likely to be held as its brief says; here it
    // is not, test_unattended.cpp)
    for (int k = 1; s.FindSite(2)->owner == Side::West && k < 50; k++)
    {
        CampaignState t = s;
        t.rng = uint32_t(k) * 2654435761u;
        EnemyTurn(t);
        if (t.FindSite(2)->owner == Side::East)
        {
            s = t;
        }
    }
    CHECK(s.FindSite(2)->owner == Side::East);
    REQUIRE(s.GarrisonOf(2));
    CHECK(s.GarrisonOf(2)->id == id);
    CHECK(s.GarrisonOf(2)->kind == UnitKind::Infantry);
    CHECK(s.manpower == ManpowerStart - (CounterattackHolders + UnattendedTeams) * OtherSquadLossCost(SupportLossCost));
    CHECK_FALSE(PendingCounterattack(s));
}

TEST_CASE("Enemy turn: the main base is never counterattacked", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    for (Unit& u : s.units)
    {
        u.strength = u.startStrength = 40;
    }
    EnemyTurn(s);
    CHECK_FALSE(PendingCounterattack(s));
}

TEST_CASE("Enemy turn: a counterattack defended", "[campaign]")
{
    CampaignState s = Counterattackable();
    EnemyTurn(s);
    const Unit* attack = PendingCounterattack(s);
    REQUIRE(attack);
    const int men = attack->strength, id = attack->id;
    MissionOffer o = Offers(s)[0];
    MissionResult r;
    r.offerId = o.id;
    r.friendlyStart = 4;

    SECTION("held: the survivors fall back, the site stays ours")
    {
        const int before = s.requisition;
        const int far = s.GarrisonOf(3)->strength;
        r.objectiveDone = true;
        r.enemyLosses.push_back({id, men - 3});
        const auto lines = Apply(s, o, r);
        CHECK(Says(lines, "Near held"));
        CHECK(s.FindSite(2)->owner == Side::West);
        CHECK_FALSE(PendingCounterattack(s));
        CHECK_FALSE(s.FindUnit(id));
        CHECK(s.GarrisonOf(3)->strength == far + 3); // Far, the nearest
        CHECK(s.requisition - before >= DefendReward + RequisitionPerKill * (men - 3));
    }
    SECTION("lost: they are its garrison")
    {
        r.objectiveDone = false;
        r.enemyLosses.push_back({id, 2});
        const auto lines = Apply(s, o, r);
        CHECK(Says(lines, "in enemy hands"));
        CHECK(s.FindSite(2)->owner == Side::East);
        REQUIRE(s.GarrisonOf(2));
        CHECK(s.GarrisonOf(2)->id == id);
        CHECK(s.GarrisonOf(2)->strength == men - 2);
        CHECK(s.FindIntel(id));
        CHECK_FALSE(PendingCounterattack(s));
    }
}

TEST_CASE("Enemy turn: the front is reinforced from the rear, unseen unless watched", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.lastCounterattackTurn = 0; // (no counterattack this turn)
    s.hqField = true; // (the HQ camp already out in the field, unknown to him)
    s.hqPos = {300, 5000};

    SECTION("out of sight: intel does not change")
    {
        s.units[0].strength = ReinforceCap; // Near
        s.units[2].strength = ReinforceCap; // Side
        const Intel before = *s.FindIntel(s.units[1].id);
        const auto lines = EnemyTurn(s);
        CHECK(lines.empty());
        CHECK(s.units[1].strength == ReinforceCap); // Far: 6 + 4
        CHECK(s.units[3].strength == 76);           // from the capital
        CHECK(s.FindIntel(s.units[1].id)->high == before.high);
    }
    SECTION("watched from a site of ours: reported")
    {
        s.units[1].strength = ReinforceCap; // Far
        s.units[2].strength = ReinforceCap; // Side
        const auto lines = EnemyTurn(s);
        CHECK(Says(lines, "move into Near"));
        CHECK(s.units[0].strength == ReinforceCap);
        CHECK(s.FindIntel(s.units[0].id)->low == ReinforceCap - 2);
    }
    SECTION("never past the ceiling")
    {
        for (int k = 0; k < 8; k++)
        {
            EnemyTurn(s);
        }
        for (int k = 0; k < 3; k++)
        {
            CHECK(s.units[k].strength <= ReinforceCap);
        }
    }
}

TEST_CASE("Enemy turn: a town that cannot be held is given up, a rearguard left", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.lastCounterattackTurn = 0;
    s.units[0].startStrength = 12;
    s.units[0].strength = 5;            // Near: half gone, the base 1.5 km off
    s.units[1].strength = ReinforceCap; // Far
    s.units[2].strength = ReinforceCap; // Side
    Unit line;
    line.id = 77;
    line.kind = UnitKind::DefenceLine;
    line.strength = 3;
    line.pos = {2300, 6000};
    line.guards = 2;
    s.units.push_back(line);
    const auto lines = EnemyTurn(s);
    CHECK(Says(lines, "pulling out of Near"));
    CHECK(s.units[0].strength == Rearguard);
    CHECK(s.FindSite(2)->owner == Side::East);
    CHECK(s.units[1].strength == ReinforceCap + 3 + 3); // to Far: the garrison's three and the line's
    CHECK_FALSE(s.FindUnit(77));
}

TEST_CASE("Air war: a crew of ours down is rescued first, or taken prisoner if left", "[campaign]")
{
    CampaignState s = Front();
    s.manpower = 100;
    // our Cobra lost on an assault, 2 of its crew alive
    MissionOffer assault;
    assault.id = 90;
    assault.type = MissionType::Assault;
    assault.siteId = 2;
    assault.objective = {2500, 6000};
    MissionResult r;
    r.offerId = assault.id;
    r.friendlyStart = 4;
    r.aircraftDown.push_back({Side::West, {2200, 6400}, 2, "Cobra"});
    const int air = s.westAir;
    auto lines = Apply(s, assault, r);
    CHECK(s.westAir == std::max(0, air - 1));
    REQUIRE(s.downed.size() == 1);
    CHECK(Says(lines, "Our Cobra was lost: 2 of its crew alive on the ground."));
    // the rescue comes first
    const auto offers = Offers(s);
    REQUIRE_FALSE(offers.empty());
    CHECK(offers.front().type == MissionType::Rescue);
    CHECK(offers.front().downedId == s.downed.front().id);
    CHECK_FALSE(OrdersFor(s, offers.front()).objectives.empty());

    // rescued: manpower and requisition
    CampaignState rescued = s;
    MissionResult saved;
    saved.offerId = offers.front().id;
    saved.objectiveDone = true;
    saved.friendlyStart = 4;
    saved.crewRescued = 2;
    const int manpower = rescued.manpower, requisition = rescued.requisition;
    CHECK(ManpowerFor(offers.front(), saved) == RescueManpower);
    lines = Apply(rescued, offers.front(), saved);
    CHECK(rescued.downed.empty());
    CHECK(rescued.prisoners.empty());
    CHECK(rescued.manpower >= manpower + RescueManpower); // (and the turn's replacements)
    CHECK(rescued.requisition == requisition + RescueReward + RequisitionTeamBack);
    CHECK(Says(lines, "2 of the Cobra crew brought out"));

    // left for another mission: taken prisoner at the nearest garrison, and the East on alert
    CampaignState left = s;
    MissionOffer recon;
    recon.id = 91;
    recon.type = MissionType::Recon;
    recon.siteId = 4;
    recon.objective = {1300, 8000};
    MissionResult quiet;
    quiet.offerId = recon.id;
    quiet.friendlyStart = 4;
    lines = Apply(left, recon, quiet);
    CHECK(left.downed.empty());
    REQUIRE(left.prisoners.size() == 1);
    CHECK(left.prisoners.front().count == 2);
    CHECK(left.prisoners.front().siteId == 2); // Near, the nearest garrison
    CHECK(DefenceAlert(left, {9000, 6000}, left.minutes));
    CHECK(Says(lines, "taken prisoner: held at Near"));
    // freed when Near is taken
    MissionOffer take = assault;
    take.id = 92;
    MissionResult won;
    won.offerId = take.id;
    won.objectiveDone = true;
    won.friendlyStart = 4;
    won.enemyLosses.push_back({10, 6});
    const int before = left.manpower;
    lines = Apply(left, take, won);
    CHECK(left.prisoners.empty());
    CHECK(Says(lines, "2 of our aircrew freed at Near"));
    CHECK(left.manpower >= before + 2 * FreedManpower);
}

TEST_CASE("Air war: an enemy crew down is hunted; taken, they talk; let go, they warn", "[campaign]")
{
    CampaignState s = Front();
    s.downed.push_back({s.nextId++, Side::East, {2600, 6900}, 2, 0, "Hind"});
    const auto offers = Offers(s);
    REQUIRE_FALSE(offers.empty());
    const MissionOffer hunt = offers.front();
    CHECK(hunt.type == MissionType::Hunt);
    CHECK(hunt.airSupport);           // the spotter overhead, free
    CHECK_FALSE(hunt.airAvailable);
    CHECK(ManpowerFor(hunt, MissionResult{}) == 0);

    CampaignState taken = s;
    MissionResult r;
    r.offerId = hunt.id;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.crewCaptured = 1;
    r.crewKilled = 1;
    const int requisition = taken.requisition;
    auto lines = Apply(taken, hunt, r);
    CHECK(taken.requisition == requisition + CaptureReward + HuntKillReward + RequisitionTeamBack);
    CHECK(Says(lines, "They talk"));
    CHECK_FALSE(DefenceAlert(taken, {9000, 6000}, taken.minutes));

    CampaignState got = s;
    MissionResult away;
    away.offerId = hunt.id;
    away.friendlyStart = 4;
    lines = Apply(got, hunt, away);
    CHECK(Says(lines, "got back to their lines"));
    CHECK(DefenceAlert(got, {9000, 6000}, got.minutes));
}

TEST_CASE("Air war: a Cobra goes along for manpower; Hinds come to strategic sites; replacements", "[campaign]")
{
    CampaignState s = Front();
    s.manpower = 100;
    s.sites[1].features = FeatureAirfield; // Near
    s.mostTaken = 4;                       // the East on guard: its Hinds always come
    bool cobra = false, hind = false;
    for (const MissionOffer& o : Offers(s))
    {
        cobra = cobra || o.airAvailable;
        hind = hind || (o.enemyAir && o.siteId == 2);
        CHECK((!o.airAvailable || o.type != MissionType::Recon));
    }
    CHECK(cobra);
    CHECK(hind);
    MissionOffer o;
    o.type = MissionType::Assault;
    o.airSupport = true;
    CHECK(ManpowerFor(o, MissionResult{}) == -AirSupportCost);
    // none left: none to send
    s.westAir = 0;
    for (const MissionOffer& offer : Offers(s))
    {
        CHECK_FALSE(offer.airAvailable);
    }
    CHECK(AirCap(s, Side::East) == EastAirStart + AirfieldAircraft);
    CHECK(AirCap(s, Side::West) == WestAirStart);
}

TEST_CASE("Air war: aircraft, crews down and prisoners are saved", "[campaign]")
{
    CampaignState s = Front();
    s.westAir = 3;
    s.eastAir = 1;
    s.eastAlertUntil = 7;
    s.downed.push_back({41, Side::West, {1234, 5678}, 2, 600, "Cobra"});
    s.prisoners.push_back({3, 2});
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.westAir == 3);
    CHECK(back.eastAir == 1);
    CHECK(back.eastAlertUntil == 7);
    REQUIRE(back.downed.size() == 1);
    CHECK(back.downed[0].aircraft == "Cobra");
    CHECK(back.downed[0].crew == 2);
    CHECK(back.downed[0].side == Side::West);
    REQUIRE(back.prisoners.size() == 1);
    CHECK(back.prisoners[0].siteId == 3);
    CHECK(Save(back) == Save(s));
}

TEST_CASE("Campaign: the ACOG and the night scope are bought class by class", "[campaign]")
{
    CampaignState s = Front();
    s.sites.push_back({90, "Taken", SiteKind::Village, {1000, 4000}, Side::West}); // two sites held
    s.requisition = 1000;
    CHECK_FALSE(OptionAllowed(s, "ACOG", "Rifleman"));
    REQUIRE(Unlock(s, "acog_rifleman"));
    CHECK(OptionAllowed(s, "ACOG", "Rifleman"));
    CHECK_FALSE(OptionAllowed(s, "ACOG", "Support"));
    CHECK_FALSE(OptionAllowed(s, "ELCAN", "Support")); // (the machine guns')
    CHECK_FALSE(OptionAllowed(s, "ACOG", "Sniper"));
    CHECK(CannotUnlock(s, "acog_sniper") == "needs Snipers first");
    CHECK_FALSE(OptionAllowed(s, "AN/PVS-4", "Rifleman"));
    CHECK_FALSE(WeaponAllowed(s, "GR_M240NV"));
    REQUIRE(Unlock(s, "nvscope_support"));
    CHECK(WeaponAllowed(s, "GR_M240NV"));
    CHECK(OptionAllowed(s, "AN/PVS-4", "Support"));
    CHECK_FALSE(OptionAllowed(s, "AN/PVS-4", "Rifleman"));
    // a campaign that bought them before: every class has them
    CampaignState old = Front();
    old.unlocked = {"acog", "nvscope"};
    CHECK(OptionAllowed(old, "ACOG", "Sniper"));
    CHECK(OptionAllowed(old, "AN/PVS-4", "Rifleman"));
}

TEST_CASE("Rank: points for missions done, less for men lost and being seen; promotion, no demotion", "[campaign]")
{
    CampaignState s = Front();
    CHECK(s.rank == 0);
    CHECK(std::string(RankAbbrev(s.rank)) == "PFC");
    CHECK(MaxTeam(0) == 4);
    CHECK(MaxTeam(1) == 6);
    CHECK(MaxTeam(2) == 8);
    MissionOffer assault;
    assault.id = 1;
    assault.type = MissionType::Assault;
    assault.siteId = 2;
    assault.objective = {2500, 6000};
    MissionResult won;
    won.objectiveDone = true;
    won.friendlyStart = 4;
    won.friendlyLost = 1;
    won.supportLost = 1;
    int earned = 0, lost = 0;
    RankPointsFor(assault, won, earned, lost);
    CHECK(earned == RankAssault);
    CHECK(lost == RankPerManLost + RankPerOtherLost);
    // a recon: its report's right lines count; being seen costs
    MissionOffer recon;
    recon.type = MissionType::Recon;
    MissionResult seen;
    seen.objectiveDone = true;
    seen.alerted = true;
    seen.report = {{ReportKind::Infantry, 4, {}, true}, {ReportKind::Armour, 1, {}, true}, {ReportKind::Infantry, 2, {}, false}};
    RankPointsFor(recon, seen, earned, lost);
    CHECK(earned == RankRecon + 2 * RankPerReportLine);
    CHECK(lost == RankSeenOnRecon);

    // promoted at the threshold, the rest carried over, told once
    s.rankPoints = RankThreshold(0) - 10;
    auto lines = Apply(s, assault, won);
    CHECK(s.rank == 1);
    CHECK(s.promotedTo == 1);
    CHECK(s.rankPoints == RankThreshold(0) - 10 + RankAssault - RankPerManLost - RankPerOtherLost - RankThreshold(0));
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l == "Promoted to Specialist."; }));
    CHECK_FALSE(RankPerks(1).empty());
    // a bad mission: down to none toward the next, never below the rank
    MissionResult lostAll;
    lostAll.friendlyStart = 4;
    lostAll.friendlyLost = 4;
    s.promotedTo = -1;
    Apply(s, assault, lostAll);
    CHECK(s.rank == 1);
    CHECK(s.rankPoints == 0);
    CHECK(s.promotedTo == -1);
    // saved
    s.rankPoints = 17;
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.rank == 1);
    CHECK(back.rankPoints == 17);
}

TEST_CASE("Roster: named soldiers in fire teams, recruited, out by rank, struck off when killed", "[campaign]")
{
    CampaignState s = Generate("Eden", Island(), 5);
    REQUIRE(s.roster.size() == 4 + StartReserves);
    CHECK(TeamCount(s) == 4);
    int leaders = 0;
    for (const RosterEntry& r : s.roster)
    {
        CHECK_FALSE(r.name.empty());
        leaders += r.leader ? 1 : 0;
    }
    CHECK(leaders == 1);
    // a PFC takes 4 out: a reserve cannot go too
    const RosterEntry reserve = s.roster.back();
    CHECK(reserve.team == 0);
    CHECK_FALSE(AssignTeam(s, reserve.id, 2));
    // one back, then the reserve can
    const RosterEntry& second = s.roster[1];
    REQUIRE(AssignTeam(s, second.id, 0));
    REQUIRE(AssignTeam(s, reserve.id, 2));
    CHECK(TeamCount(s) == 4);
    // the leader stays out
    CHECK_FALSE(AssignTeam(s, s.roster.front().id, 0));
    // a Specialist takes 6
    s.rank = 1;
    REQUIRE(AssignTeam(s, second.id, 3));
    CHECK(TeamCount(s) == 5);
    // recruits for requisition
    s.requisition = 100;
    CHECK(CannotRecruit(s, "Rifleman").empty());
    REQUIRE(Recruit(s, "Rifleman"));
    CHECK(s.requisition == 100 - RecruitCost("Rifleman"));
    CHECK(s.roster.back().team == 0);
    CHECK_FALSE(s.roster.back().name.empty());
    CHECK_FALSE(CannotRecruit(s, "Sniper").empty()); // (the class not unlocked)
    // a mission: the dead struck off, the leader replaced, the rest more experienced
    const int leaderId = s.roster.front().id;
    MissionOffer o;
    o.type = MissionType::Recon;
    o.siteId = -1;
    MissionResult r;
    r.friendlyStart = 5;
    r.friendlyLost = 1;
    r.soldiersLost = {leaderId};
    const auto lines = Apply(s, o, r);
    for (const RosterEntry& e : s.roster)
    {
        CHECK(e.id != leaderId);
        CHECK(e.missions == (e.team > 0 ? 1 : 0));
    }
    int leadersNow = 0;
    for (const RosterEntry& e : s.roster)
    {
        leadersNow += e.leader ? 1 : 0;
    }
    CHECK(leadersNow == 1);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l.find("Killed in action") == 0; }));
    CHECK(SoldierSkill(0) < SoldierSkill(4));
    // saved
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    REQUIRE(back.roster.size() == s.roster.size());
    CHECK(back.roster[0].name == s.roster[0].name);
    CHECK(back.roster[0].team == s.roster[0].team);
    CHECK(Save(back) == Save(s));
}

TEST_CASE("Insertion: driven, flown or on foot, by the mission, the ground and the team's size", "[campaign]")
{
    CampaignState s = Generate("Eden", Island(), 7);
    MissionOffer o;
    o.type = MissionType::Assault;
    o.id = 2;
    InsertionGround g;
    // the landing: a Black Hawk
    o.landing = true;
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::Blackhawk);
    o.landing = false;
    // in the woods, or where vehicles would be heard: on foot
    g.open = false;
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::Foot);
    g.open = true;
    g.outOfSight = false;
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::Foot);
    g.outOfSight = true;
    // early on: HMMWVs (three men in each) or a truck
    for (Site& site : s.sites)
    {
        if (site.id != s.baseSiteId)
        {
            site.owner = Side::East;
        }
    }
    const InsertionPlan early = PlanInsertion(s, o, 7, g);
    CHECK((early.ride == Ride::Humvees || early.ride == Ride::Truck));
    if (early.ride == Ride::Humvees)
    {
        CHECK(early.vehicles == 3);
    }
    // a few sites held: an M2A2 for 6, an M113 for 8, a truck for more
    int held = 0;
    for (Site& site : s.sites)
    {
        if (site.id != s.baseSiteId && held < ArmourSitesHeld)
        {
            site.owner = Side::West;
            held++;
        }
    }
    REQUIRE(SitesHeld(s) >= ArmourSitesHeld);
    CHECK(PlanInsertion(s, o, 6, g).ride == Ride::M2A2);
    CHECK(PlanInsertion(s, o, 8, g).ride == Ride::M113);
    CHECK(PlanInsertion(s, o, 10, g).ride == Ride::Truck);
    CHECK(RideStays(Ride::M113));
    CHECK_FALSE(RideStays(Ride::Truck));
    // a recon: HMMWVs where they can drive, else on foot
    o.type = MissionType::Recon;
    CHECK(PlanInsertion(s, o, 4, g).ride == Ride::Humvees);
    CHECK(PlanInsertion(s, o, 4, g).vehicles == 2);
    g.flat = false;
    CHECK(PlanInsertion(s, o, 4, g).ride == Ride::Foot);
    g.flat = true;
    // a rescue: a Black Hawk, unless AA is near
    o.type = MissionType::Rescue;
    s.westAir = 2;
    CHECK(PlanInsertion(s, o, 4, g).ride == Ride::Blackhawk);
    g.airDefence = true;
    CHECK(PlanInsertion(s, o, 4, g).ride == Ride::Humvees);
    CHECK(InsertionText(PlanInsertion(s, o, 4, g), 4) == "4 men, inserted by 2 HMMWVs");
}

TEST_CASE("Artillery: a Sergeant's, in range; 6 figures area fire, 8 precision; Danger Close within 600 m", "[campaign]")
{
    FireMission m;
    std::string why;
    REQUIRE(PlanFireMission("034 071", Round::HE, {}, m, why));
    CHECK_FALSE(m.precision);
    CHECK(m.target.x == 3450.f);
    CHECK(m.target.z == 7150.f);
    CHECK(m.rounds == 8);
    CHECK_FALSE(m.dangerClose);
    REQUIRE(PlanFireMission("03420715", Round::HE, {{3450, 7600}}, m, why));
    CHECK(m.precision);
    CHECK(m.target.x == 3425.f);
    CHECK(m.spread < 20);
    CHECK(m.dangerClose);
    CHECK_FALSE(PlanFireMission("12345", Round::Smoke, {}, m, why));
    CHECK_FALSE(why.empty());
    CHECK(GridText8({3425, 7155}) == "03420715");

    // offered to a Sergeant with the requisition for it, paid for after
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.requisition = 1000;
    s.rank = 2;
    for (const MissionOffer& o : Offers(s))
    {
        CHECK_FALSE(o.artilleryAvailable);
    }
    s.rank = ArtilleryRank;
    bool any = false;
    for (const MissionOffer& o : Offers(s))
    {
        any = any || o.artilleryAvailable;
    }
    CHECK(any);
    MissionOffer o;
    o.type = MissionType::Recon;
    MissionResult r;
    const int without = RequisitionFor(o, r);
    o.artillery = true;
    CHECK(RequisitionFor(o, r) == without - ArtilleryCost);
}

TEST_CASE("CAS: bought by a Sergeant; each aircraft fears its AA; one lost sits out two assaults", "[campaign]")
{
    using A = CasAircraft;
    using T = AirThreat;
    CHECK(CasThreatened(A::UH60, {T::BMP2}));
    CHECK_FALSE(CasThreatened(A::UH60, {T::T72}));
    CHECK(CasThreatened(A::UH60, {T::T72, T::T72}));
    CHECK_FALSE(CasThreatened(A::AH1, {T::BMP2}));
    CHECK(CasThreatened(A::AH1, {T::Shilka}));
    CHECK_FALSE(CasThreatened(A::AH64, {T::Shilka, T::BMP2}));
    CHECK(CasThreatened(A::AH64, {T::Strela}));
    CHECK_FALSE(CasThreatened(A::A10, {T::Strela, T::Shilka}));

    CampaignState s = Front();
    s.baseSiteId = 1;
    s.requisition = 1000;
    MissionOffer o;
    o.type = MissionType::Assault;
    s.rank = 2;
    CHECK(CasAvailableFor(s, o) == 0);
    s.rank = ArtilleryRank;
    const uint32_t bits = CasAvailableFor(s, o);
    CHECK((bits & (1u << int(A::UH60))));
    CHECK((bits & (1u << int(A::AH1))));
    CHECK_FALSE((bits & (1u << int(A::AH64)))); // (no airfield held)
    // bought, and lost
    o.casBought = 1u << int(A::AH1);
    MissionResult r;
    const int base = RequisitionFor(MissionOffer{}, r);
    r.casLost = {int(A::AH1)};
    CHECK(RequisitionFor(o, r) == base - CasCost(A::AH1) - CasLossRequisition);
    Apply(s, o, r);
    CHECK(s.casGrounded[int(A::AH1)] == CasGroundedAssaults);
    CHECK_FALSE((CasAvailableFor(s, o) & (1u << int(A::AH1))));
    // two assaults later it flies again
    MissionResult quiet;
    MissionOffer plain;
    plain.type = MissionType::Assault;
    Apply(s, plain, quiet);
    Apply(s, plain, quiet);
    CHECK(s.casGrounded[int(A::AH1)] == 0);
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(Save(back) == Save(s));
}

TEST_CASE("Support squads' kit: types, options bought once, each man's class and weapon", "[campaign]")
{
    CampaignState s = Front();
    s.requisition = 1000;
    CHECK(TeamOptionOwned(s, TeamType::Grenadier, 0));
    CHECK_FALSE(TeamOptionOwned(s, TeamType::Grenadier, 1));
    CHECK_FALSE(TeamOptionOwned(s, TeamType::Sniper, 0));
    CHECK(TeamOptionPrice(s, TeamType::Sniper, 0) == TeamTypeCost);
    CHECK_FALSE(BuyTeamOption(s, TeamType::Sniper, 1).empty()); // (the type first)
    CHECK(BuyTeamOption(s, TeamType::Sniper, 0).empty());
    CHECK(BuyTeamOption(s, TeamType::Sniper, 2).empty());
    CHECK(s.requisition == 1000 - TeamTypeCost - TeamOptionCost);
    CHECK(TeamOptionPrice(s, TeamType::Sniper, 2) == 0);
    const auto snipers = TeamKitMen(TeamType::Sniper, 2);
    REQUIRE(snipers.size() == 4);
    CHECK(std::string(snipers[0].weapon) == "GR_M82");
    const auto support = TeamKitMen(TeamType::Support, 1);
    CHECK(std::string(support[0].weapon) == "GR_M249");
    CHECK(std::string(support[1].weapon) == "GR_M240");
    s.supportKit[1][0] = int(TeamType::AT);
    s.supportKit[1][1] = 1;
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.supportKit[1][0] == int(TeamType::AT));
    CHECK(back.supportKit[1][1] == 1);
}

TEST_CASE("A squad's vehicle: bought for the mission, three times its price and manpower when lost", "[campaign]")
{
    MissionOffer o;
    o.type = MissionType::Assault;
    MissionResult r;
    const int base = RequisitionFor(o, r);
    const int manpower = ManpowerFor(o, r);
    o.squadVehicle = int(SquadVehicle::M2A2);
    CHECK(RequisitionFor(o, r) == base - SquadVehicleCost(SquadVehicle::M2A2));
    r.squadVehicleLost = true;
    CHECK(RequisitionFor(o, r) == base - 3 * SquadVehicleCost(SquadVehicle::M2A2));
    CHECK(ManpowerFor(o, r) == manpower - SquadVehicleLossManpower);
    CHECK(std::string(SquadVehicleClass(SquadVehicle::M1A1)) == "M1Abrams");
}

TEST_CASE("Enemy adaptation: lessons from how we fight, his answers", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    EnemyAdaptation a = AdaptationOf(s);
    CHECK_FALSE(a.nightOptics);
    CHECK(a.armour == 0);
    CHECK(a.airlift == 0);
    // seen on two recons: night scopes
    MissionOffer recon;
    recon.type = MissionType::Recon;
    MissionResult seen;
    seen.alerted = true;
    Apply(s, recon, seen);
    Apply(s, recon, seen);
    CHECK(s.lessons.reconSpotted == 2);
    CHECK(AdaptationOf(s).nightOptics);
    // counterattacks beaten off: armour, as far as the rank allows
    s.lessons.counterattacksFailed = 5;
    s.rank = 0;
    CHECK(AdaptationOf(s).armour == 1);
    s.rank = 5;
    CHECK(AdaptationOf(s).armour == 4);
    CHECK(std::string(ArmourClassFor(4)) == "T72");
    // towns lost: helicopters, heavier as he loses aircraft
    s.mostTaken = 2;
    s.eastAir = 3;
    CHECK(!AdaptationOf(s).hindP);
    CHECK(AdaptationOf(s).airlift == 1);
    s.lessons.aircraftLost = 4;
    CHECK(AdaptationOf(s).airlift == 3);
    // (the Mi-24P joins the V once he has lost aircraft)
    CHECK(AdaptationOf(s).hindP);
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.lessons.aircraftLost == 4);
    CHECK(back.lessons.reconSpotted == 2);
}

TEST_CASE("Offensive: planned with a foothold, reconned first, objectives in order, the reserve unused counterattacks",
          "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    // a foothold: three towns taken, and the enemy bringing up armour
    s.sites.push_back({6, "Uptown", SiteKind::Village, {1500, 7000}, Side::West});
    s.sites.push_back({7, "Downtown", SiteKind::Village, {1500, 5000}, Side::West});
    s.sites.push_back({8, "Oldtown", SiteKind::Village, {1200, 6500}, Side::West});
    s.sites.push_back({9, "Port", SiteKind::Local, {5000, 6000}, Side::East, -1, FeaturePort});
    Unit port;
    port.id = s.nextId++;
    port.strength = port.startStrength = 10;
    port.pos = {5000, 6000};
    port.siteId = 9;
    s.units.push_back(port);
    s.intel.push_back({port.id, port.pos, UnitKind::Infantry, 0, 8, 12, 0, 0.5f});
    s.mostTaken = 3;
    s.lessons.counterattacksFailed = 1;
    s.rank = 2;
    s.manpower = 60;
    s.rank = 1;
    CHECK_FALSE(OffensiveBlocked(s).empty());
    s.rank = 2;
    REQUIRE(OffensiveBlocked(s).empty());
    std::vector<std::string> lines;
    OffensivePlan(s, lines);
    REQUIRE(s.offensive.target == 9);
    REQUIRE(s.offensive.stages == std::vector<int>{2, 3, 9});
    const Unit* reserve = s.FindUnit(s.offensive.reserveId);
    REQUIRE(reserve);
    CHECK(reserve->kind == UnitKind::Reserve);
    CHECK(reserve->strength >= OffensiveReserveMin);
    // each objective reconned first
    CHECK(OffensiveReconsNeeded(s).size() == 3);
    CHECK(Offered(Offers(s), "Recon Near (offensive)"));
    for (int id : s.offensive.stages)
    {
        s.FindSite(id)->scoutedTurn = s.turn;
    }
    CHECK(OffensiveReconsNeeded(s).empty());
    const std::vector<MissionOffer> offers = Offers(s);
    const auto offensive = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return IsOffensive(o); });
    REQUIRE(offensive != offers.end());
    CHECK(offensive->title == "Offensive: Port");
    CHECK(offensive->siteId == 2);
    CHECK(offensive->stages.size() == 3);
    CHECK(offensive->friendlySupport == OffensiveSupport);
    CHECK(Distance(offensive->centre, {5000, 6000}) + 300 < offensive->boundary);
    // saved and loaded
    {
        CampaignState back;
        REQUIRE(Load(Save(s), back));
        CHECK(back.offensive.stages == s.offensive.stages);
        CHECK(back.offensive.reserveId == s.offensive.reserveId);
    }
    // one of three taken, the reserve never sent: the rest cost, the port is
    // reinforced, and the reserve counterattacks what was taken
    MissionResult r;
    r.objectiveDone = true;
    r.stagesTaken = 1;
    int earned = 0, lost = 0;
    RankPointsFor(*offensive, r, earned, lost);
    CHECK(earned == RankAssault);
    CHECK(lost == 2 * OffensiveFailRank);
    const int portBefore = s.GarrisonOf(9)->strength;
    Apply(s, *offensive, r);
    CHECK(s.FindSite(2)->owner == Side::West);
    CHECK(s.FindSite(3)->owner == Side::East);
    int portNow = s.GarrisonOf(9)->strength; // (and the lines it digs in round it)
    for (const Unit& u : s.units)
    {
        portNow += u.kind == UnitKind::DefenceLine && u.guards == 9 ? u.strength : 0;
    }
    CHECK(portNow == portBefore + 2 * OffensiveFailReinforce);
    CHECK(s.offensive.target == -1);
    CHECK(s.offensive.counterFrom == 2);
    CHECK_FALSE(OffensiveBlocked(s).empty());
    EnemyTurn(s);
    const Unit* attack = PendingCounterattack(s);
    REQUIRE(attack);
    CHECK(attack->guards == 2);
    CHECK(s.FindSite(2)->owner == Side::West); // (not taken yet: a Defend mission first)
    CHECK(s.offensive.counterFrom == -1);
}

TEST_CASE("Front: gaps between his sites, an attack through one cuts off his forward garrisons", "[campaign]")
{
    CampaignState s;
    s.world = "Test";
    s.landed = true;
    s.baseSiteId = 1;
    s.sites = {{1, "Base", SiteKind::Village, {1000, 6000}, Side::West},
               {2, "South", SiteKind::Village, {2500, 5000}, Side::East},
               {3, "North", SiteKind::Village, {2500, 7000}, Side::East},
               {4, "Deep", SiteKind::Village, {3900, 6000}, Side::East},
               {5, "Capital", SiteKind::Capital, {9000, 6000}, Side::East}};
    s.roads = {{1, 2, 1800}, {1, 3, 1800}, {2, 4, 1700}, {3, 4, 1700}, {4, 5, 5200}};
    int id = 10;
    for (int site = 2; site <= 5; site++)
    {
        Unit u;
        u.id = id++;
        u.strength = u.startStrength = site == 5 ? 60 : 6;
        u.pos = s.sites[site - 1].pos;
        u.siteId = site;
        s.units.push_back(u);
        Intel i;
        i.unitId = u.id;
        i.pos = u.pos;
        i.low = 5;
        i.high = site == 5 ? 70 : 8;
        i.confidence = 0.8f;
        s.intel.push_back(i);
    }
    Unit team;
    team.id = id++;
    team.side = Side::West;
    team.kind = UnitKind::Recon;
    team.strength = 4;
    team.pos = {1000, 6000};
    s.units.push_back(team);
    s.playerUnitId = team.id;
    s.nextId = id;

    // between South and North, 2 km apart: a gap of 1.4 km, wide enough to attack through
    CHECK(FrontGap(s, {1000, 6000}, *s.FindSite(4)) == 1400);
    CHECK(FrontGap(s, {1000, 6000}, *s.FindSite(2)) == -1); // (nothing in front of South)
    CHECK(Supplied(s, 2));
    const std::vector<MissionOffer> offers = Offers(s);
    const auto deep = std::find_if(offers.begin(), offers.end(),
                                   [](const MissionOffer& o) { return o.title == "Attack through the gap: Deep"; });
    REQUIRE(deep != offers.end());
    CHECK_FALSE(deep->roadIn); // (its roads go to South, North and the capital)
    InsertionGround ground;
    CHECK(PlanInsertion(s, *deep, 6, ground).ride == Ride::Blackhawk);
    ground.airDefence = true;
    CHECK(PlanInsertion(s, *deep, 6, ground).ride == Ride::Foot);
    // a gap of 0.8 km only: a recon, not an attack
    s.sites[1].pos = {2500, 5400};
    s.sites[2].pos = {2500, 6600};
    s.units[0].pos = s.sites[1].pos;
    s.units[1].pos = s.sites[2].pos;
    CHECK(std::fabs(FrontGap(s, {1000, 6000}, *s.FindSite(4)) - 600) < 1);
    s.sites[1].pos = {2500, 5000};
    s.sites[2].pos = {2500, 7000};
    s.units[0].pos = s.sites[1].pos;
    s.units[1].pos = s.sites[2].pos;

    // Deep taken: South and North are cut off from their supply roads
    MissionResult won;
    won.objectiveDone = true;
    won.friendlyStart = 4;
    const std::vector<std::string> lines = Apply(s, *deep, won);
    CHECK(s.FindSite(4)->owner == Side::West);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l.rfind("Cut off from their supply", 0) == 0; }));
    const Unit* south = s.GarrisonOf(2);
    REQUIRE(south);
    CHECK(south->morale < 1);
    // Deep itself is beyond the team's reach: no Defend mission for it
    CHECK(OutOfReach(s, 4));
    CHECK_FALSE(OutOfReach(s, 1));
    {
        CampaignState back;
        REQUIRE(Load(Save(s), back));
        CHECK(back.roads.size() == s.roads.size());
        CHECK(back.GarrisonOf(2)->morale < 1);
    }
    Unit attack;
    attack.id = s.nextId++;
    attack.kind = UnitKind::Counterattack;
    attack.strength = 10;
    attack.pos = {5200, 6000};
    attack.guards = 4;
    s.units.push_back(attack);
    for (const MissionOffer& o : Offers(s))
    {
        CHECK(o.type != MissionType::Defend);
    }
}

TEST_CASE("Scout patrols: sent through our front, home with what they saw; seen, intercepted", "[campaign]")
{
    SetWoodsProbe(nullptr);
    {
        // sent from a garrison with men to spare, to a site of ours
        CampaignState s = Front();
        s.baseSiteId = 1;
        s.units[0].strength = 10; // Near
        int sent = 0;
        for (int k = 0; k < 20 && !sent; k++)
        {
            ScoutPatrols(s);
            for (const Unit& u : s.units)
            {
                sent += u.kind == UnitKind::Scout && u.strength > 0 ? 1 : 0;
            }
        }
        REQUIRE(sent == 1);
        const auto scout = std::find_if(s.units.begin(), s.units.end(), [](const Unit& u) { return u.kind == UnitKind::Scout; });
        CHECK(scout->guards == 1);
        CHECK(scout->strength <= ScoutMen);
    }
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.westAir = 1;
    Unit scout;
    scout.id = s.nextId++;
    scout.kind = UnitKind::Scout;
    scout.strength = scout.startStrength = 4;
    scout.pos = {1800, 6000};
    scout.route = {1000, 6000};
    scout.guards = 1;
    s.units.push_back(scout);
    {
        // there and back: what it saw known to him
        CampaignState walk = s;
        ScoutPatrols(walk);
        const Unit* u = walk.FindUnit(scout.id);
        REQUIRE(u);
        CHECK(u->guards == -3); // (seen Base: home now)
        for (int k = 0; k < 3 && walk.FindUnit(scout.id)->strength > 0; k++)
        {
            ScoutPatrols(walk);
        }
        CHECK(walk.FindUnit(scout.id)->strength == 0);
        CHECK(std::find(walk.eastKnows.begin(), walk.eastKnows.end(), 1) != walk.eastKnows.end());
        CampaignState back;
        REQUIRE(Load(Save(walk), back));
        CHECK(back.eastKnows == walk.eastKnows);
    }
    // seen this turn: an intercept on offer
    Intel seen;
    seen.unitId = scout.id;
    seen.pos = scout.pos;
    seen.kind = UnitKind::Scout;
    seen.low = 3;
    seen.high = 5;
    seen.turn = s.turn;
    seen.confidence = 0.7f;
    s.intel.push_back(seen);
    const std::vector<MissionOffer> offers = Offers(s);
    const auto intercept = std::find_if(offers.begin(), offers.end(),
                                        [](const MissionOffer& o) { return o.type == MissionType::Intercept; });
    REQUIRE(intercept != offers.end());
    CHECK(intercept->title == "Intercept: enemy recon patrol");
    CHECK(intercept->airSupport); // (the Black Hawk overhead)
    CHECK(intercept->start == s.minutes + 120);
    CHECK(OrdersFor(s, *intercept).objectives.size() == 2);
    // two taken, one killed, one away: they talk, and what it saw goes home
    MissionResult r;
    r.crewCaptured = 2;
    r.crewKilled = 1;
    r.objectiveDone = true;
    const int requisition = RequisitionFor(*intercept, r);
    CHECK(requisition >= ScoutCaptureReward + ScoutKillReward);
    const std::vector<std::string> lines = Apply(s, *intercept, r);
    CHECK(std::any_of(lines.begin(), lines.end(), [](const std::string& l) { return l.find("taken prisoner") != std::string::npos; }));
    CHECK(std::find(s.eastKnows.begin(), s.eastKnows.end(), 1) != s.eastKnows.end());
}

TEST_CASE("Saboteurs: our assets he knows of, his Spetsnaz put down after one, stopped or not", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.westAir = 1;
    s.eastAir = 2;
    s.mostTaken = 2; // (on guard)
    s.turn = SpetsnazFirstTurn;
    const std::vector<Asset> assets = OurAssets(s);
    CHECK(assets.size() == AssetKindCount - 5); // (not his ship and submarine; all at the base: no military base or fuel station of ours; no roads, no convoys; the Scud and General Guba his alone)
    for (const Asset& a : assets)
    {
        CHECK_FALSE(AssetKnown(s, a));
    }
    // none known: no saboteurs
    for (int k = 0; k < 10; k++)
    {
        SpetsnazOps(s);
    }
    CHECK(std::none_of(s.units.begin(), s.units.end(), [](const Unit& u) { return u.kind == UnitKind::Spetsnaz; }));
    // the base seen by a patrol of his: all of it known; a team put down
    s.eastKnows = {1};
    std::vector<std::string> lines;
    // (by day: none; they come by night)
    s.minutes = s.minutes / 1440 * 1440 + 9 * 60;
    for (int k = 0; k < 20; k++)
    {
        CHECK(SpetsnazOps(s).empty());
    }
    s.minutes += 12 * 60; // 21:00
    for (int k = 0; k < 20 && lines.empty(); k++)
    {
        lines = SpetsnazOps(s);
    }
    REQUIRE_FALSE(lines.empty());
    CHECK(lines[0].find("put men down") != std::string::npos);
    const auto team = std::find_if(s.units.begin(), s.units.end(), [](const Unit& u) { return u.kind == UnitKind::Spetsnaz; });
    REQUIRE(team != s.units.end());
    CHECK(team->strength == SpetsnazMen);
    CHECK(s.FindIntel(team->id));
    CHECK(s.lastSpetsnazTurn == s.turn);
    {
        CampaignState back;
        s.eastAssets = {42};
        REQUIRE(Load(Save(s), back));
        CHECK(back.lastSpetsnazTurn == s.turn);
        CHECK(back.eastAssets == s.eastAssets);
    }
    const auto offers = Offers(s);
    const auto stop = std::find_if(offers.begin(), offers.end(), [](const MissionOffer& o) { return o.type == MissionType::Saboteurs; });
    REQUIRE(stop != offers.end());
    CHECK(stop->airSupport);
    CHECK(stop->boundary >= 1800);
    CHECK(PlanInsertion(s, *stop, 4, InsertionGround()).ride == Ride::Foot); // (the HMMWV is at the site)
    // not stopped: the next turn they destroy it, and go home
    {
        CampaignState unanswered = s;
        const int requisition = unanswered.requisition = 500, manpower = unanswered.manpower = 100;
        const std::vector<std::string> struck = SpetsnazOps(unanswered);
        CHECK(std::any_of(struck.begin(), struck.end(), [](const std::string& l) { return l.find("destroyed by saboteurs") != std::string::npos; }));
        CHECK((unanswered.requisition < requisition || unanswered.manpower < manpower || unanswered.westAir == 0));
        CHECK(unanswered.FindUnit(team->id)->strength == 0);
    }
    // stopped: three killed, two taken; what they tell
    MissionResult r;
    r.objectiveDone = true;
    r.crewKilled = 3;
    r.crewCaptured = 2;
    CHECK(RequisitionFor(*stop, r) >= SaboteurCaptureReward + 3 * SaboteurKillReward);
    const std::vector<std::string> told = Apply(s, *stop, r);
    CHECK(std::any_of(told.begin(), told.end(), [](const std::string& l) { return l.find("taken prisoner") != std::string::npos; }));
    CHECK(std::none_of(told.begin(), told.end(), [](const std::string& l) { return l.find("destroyed by saboteurs") != std::string::npos; }));
}

TEST_CASE("Enemy armour: the ladder by counterattacks, his stock, losses for good, repairs, caution", "[campaign]")
{
    using V = EnemyVehicle;
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.rank = 5;
    auto with = [&](int counterattacks)
    {
        s.armour.counterattacks = counterattacks;
        return CounterattackVehicles(s);
    };
    CHECK(with(1) == std::vector<V>{V::Truck});
    CHECK(with(2) == std::vector<V>{V::Truck});
    CHECK(with(3) == (std::vector<V>{V::Truck, V::BMP1}));
    CHECK(with(4) == (std::vector<V>{V::BMP1, V::BMP1}));
    CHECK(with(5) == (std::vector<V>{V::BMP1, V::BMP2}));
    CHECK(with(6) == (std::vector<V>{V::BMP2, V::BMP2}));
    CHECK(with(7) == (std::vector<V>{V::BMP2, V::T72}));
    CHECK(with(9) == (std::vector<V>{V::T72, V::T72}));
    // (a Corporal: no tanks)
    s.rank = 2;
    CHECK(with(9) == (std::vector<V>{V::BMP2, V::BMP2}));
    s.rank = 5;
    // his BMP-2s gone: BMP-1s instead
    s.armour.stock[int(V::BMP2)] = 1;
    CHECK(with(6) == (std::vector<V>{V::BMP2, V::BMP1}));
    // back from a fight: one destroyed, one damaged, one abandoned
    s.armour.stock[int(V::T72)] = 4;
    const auto lines = ArmourBack(s, {{int(V::T72), int(VehicleFate::Destroyed)}, {int(V::T72), int(VehicleFate::Damaged)},
                                      {int(V::BMP2), int(VehicleFate::Abandoned)}, {int(V::BMP1), int(VehicleFate::Intact)}});
    CHECK(s.armour.stock[int(V::T72)] == 2);
    CHECK(s.armour.lost[int(V::T72)] == 1);
    CHECK(s.armour.abandoned[int(V::BMP2)] == 1);
    CHECK(s.armour.repairs.size() == 1);
    CHECK(ArmourCautious(s));
    CHECK(lines.size() >= 3);
    {
        CampaignState back;
        REQUIRE(Load(Save(s), back));
        CHECK(back.armour.stock[int(V::T72)] == 2);
        CHECK(back.armour.repairs == s.armour.repairs);
        CHECK(back.armour.counterattacks == s.armour.counterattacks);
    }
    // repaired: back in his stock after a few turns
    for (int k = 0; k <= ArmourRepairTurns + 1; k++)
    {
        s.turn++;
        EnemyTurn(s);
    }
    CHECK(s.armour.repairs.empty());
    CHECK(s.armour.stock[int(V::T72)] == 3);
}

TEST_CASE("Offensive: the high-value objective last, lesser ones on the way, none with a straight way in", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.sites.push_back({6, "Uptown", SiteKind::Village, {1500, 7000}, Side::West});
    s.sites.push_back({7, "Downtown", SiteKind::Village, {1500, 5000}, Side::West});
    s.sites.push_back({8, "Oldtown", SiteKind::Village, {1200, 6500}, Side::West});
    // a port north of Uptown, nothing between
    s.sites.push_back({9, "Port", SiteKind::Local, {1500, 9000}, Side::East, -1, FeaturePort});
    Unit port;
    port.id = s.nextId++;
    port.strength = port.startStrength = 10;
    port.pos = {1500, 9000};
    port.siteId = 9;
    s.units.push_back(port);
    s.mostTaken = 3;
    s.lessons.counterattacksFailed = 1;
    s.rank = 2;
    s.manpower = 60;
    // (Side is in the way: take it off for a straight way in)
    s.sites[3].owner = Side::West;
    REQUIRE(OffensiveBlocked(s).empty());
    std::vector<std::string> lines;
    OffensivePlan(s, lines);
    CHECK(s.offensive.target != 9); // (a straight way in: an assault, not an offensive)
    for (int id : s.offensive.stages)
    {
        const Site* on = s.FindSite(id);
        CHECK((id == s.offensive.target || !(on->features || on->kind == SiteKind::City || on->kind == SiteKind::Capital)));
    }
}

TEST_CASE("Multi-prong attacks: his at two of ours at once, resources shared, the other decided; ours; broken up",
          "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.mostTaken = 2; // (on guard)
    s.manpower = 60;
    s.requisition = 300;
    s.sites.push_back({6, "North Post", SiteKind::Village, {2000, 7500}, Side::West});
    s.sites.push_back({7, "South Post", SiteKind::Local, {2000, 4500}, Side::West, -1, FeatureFuel});
    s.units[0].strength = 20; // Near: men to spare
    // his plan, massed: both go in at once
    s.eastProng.staging = 2;
    s.eastProng.targets = {6, 7};
    s.eastProng.readyTurn = s.turn;
    const std::vector<std::string> launched = EastProngTurn(s);
    REQUIRE(s.eastProng.attacks.size() == 2);
    CHECK(Says(launched, "at once"));
    // a Defend for each, the resources shared by worth
    const std::vector<MissionOffer> offers = Offers(s);
    std::vector<MissionOffer> defends;
    std::copy_if(offers.begin(), offers.end(), std::back_inserter(defends),
                 [](const MissionOffer& o) { return o.type == MissionType::Defend; });
    REQUIRE(defends.size() == 2);
    CHECK(defends[0].prong == 0);
    CHECK(defends[0].allotManpower + defends[1].allotManpower <= s.manpower);
    CHECK(defends[0].allotManpower + defends[1].allotManpower >= s.manpower - 1);
    const MissionOffer& fuel = defends[0].siteId == 7 ? defends[0] : defends[1];
    const MissionOffer& other = defends[0].siteId == 7 ? defends[1] : defends[0];
    CHECK(fuel.allotManpower > other.allotManpower); // (the fuel station is worth more)
    CHECK(fuel.title.find("(and North Post)") != std::string::npos);
    // the player holds the fuel station; the other is decided by strength
    MissionResult held;
    held.objectiveDone = true;
    CampaignState after = s;
    Apply(after, fuel, held);
    const std::vector<std::string> lines = EnemyTurn(after);
    CHECK((Says(lines, "North Post held against his attack") || Says(lines, "North Post fell to his attack")));
    CHECK(after.eastProng.attacks.empty());
    {
        CampaignState back;
        REQUIRE(Load(Save(s), back));
        CHECK(back.eastProng.attacks == s.eastProng.attacks);
    }
    // his massing broken up by our attack at his staging area
    {
        CampaignState t = Front();
        t.baseSiteId = 1;
        t.eastProng.staging = 2;
        t.eastProng.targets = {1};
        t.eastProng.readyTurn = t.turn + 2;
        MissionOffer near;
        near.type = MissionType::Assault;
        near.siteId = 2;
        near.objective = t.sites[1].pos;
        std::vector<std::string> out;
        ProngAfterMission(t, near, MissionResult(), out);
        CHECK(t.eastProng.staging == -1);
        CHECK(Says(out, "broke up the enemy's massing"));
    }
    // ours, massed: a prong for the player, the other decided after
    {
        CampaignState t = Front();
        t.baseSiteId = 1;
        t.manpower = 80;
        t.westProng.staging = 1;
        t.westProng.targets = {2, 4};
        t.westProng.readyTurn = t.turn;
        const std::vector<MissionOffer> ours = Offers(t);
        const auto prong = std::find_if(ours.begin(), ours.end(), [](const MissionOffer& o) { return o.prong == 1; });
        REQUIRE(prong != ours.end());
        CHECK(prong->title.rfind("Two-pronged attack: ", 0) == 0);
        std::vector<std::string> out;
        ProngAfterMission(t, *prong, MissionResult(), out);
        CHECK((Says(out, "Our other prong took") || Says(out, "Our other prong was beaten off")));
        CHECK(t.westProng.staging == -1);
    }
}

TEST_CASE("Spetsnaz recon: through a wide gap by helicopter, 1 km short of its target, hard to see", "[campaign]")
{
    SetWoodsProbe(nullptr);
    int spetsnaz = 0, patrols = 0;
    for (uint32_t seed = 1; seed <= 40; seed++)
    {
        CampaignState s = Front();
        s.rng = seed;
        s.baseSiteId = 1;
        s.mostTaken = 2;
        s.eastAir = 2;
        s.units[0].strength = 10;
        ScoutPatrols(s);
        for (const Unit& u : s.units)
        {
            if (u.kind == UnitKind::Scout && u.strength > 0)
            {
                patrols++;
                if (IsSpetsnazScout(u))
                {
                    spetsnaz++;
                    CHECK(std::fabs(Distance(u.pos, u.route) - 1000) < 1);
                }
            }
        }
    }
    CHECK(patrols > 0);
    CHECK(spetsnaz > 0);
    CHECK(spetsnaz < patrols);
}

TEST_CASE("Campaign: HQ assets: his found by recon, raided or shelled; each loss cuts radio or slows reinforcements",
          "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    // (his HQ: the Capital's garrison; Near his military base)
    for (Unit& u : s.units)
    {
        if (u.siteId == 5)
        {
            u.kind = UnitKind::Headquarters;
        }
    }
    s.sites[1].features |= FeatureMilitaryBase;
    const std::vector<Asset> his = EnemyAssets(s);
    REQUIRE(his.size() == 4); // (General Guba with them)
    const Asset* post = nullptr;
    const Asset* track = nullptr;
    const Asset* scud = nullptr;
    for (const Asset& a : his)
    {
        if (a.kind != AssetKind::Commander)
        {
            (a.kind == AssetKind::CommandPost ? post : a.kind == AssetKind::Scud ? scud : track) = &a;
        }
    }
    REQUIRE(scud);
    CHECK(scud->siteId == 5); // (his rearmost)
    REQUIRE(post);
    REQUIRE(track);
    CHECK(post->siteId == 5);
    CHECK(track->siteId == 2);
    // not located yet: no raid, no fire mission
    CHECK_FALSE(EnemyAssetKnown(s, *track));
    std::string why;
    CHECK_FALSE(HqFireAvailable(s, *track, &why));
    for (const MissionOffer& o : Offers(s))
    {
        CHECK(o.type != MissionType::Raid);
    }
    // Near scouted: its BRM-1K is known, raided, shelled
    s.sites[1].scoutedTurn = s.turn;
    CHECK(EnemyAssetKnown(s, *track));
    bool raid = false;
    for (const MissionOffer& o : Offers(s))
    {
        raid = raid || (o.type == MissionType::Raid && o.raidAsset == track->id);
    }
    CHECK(raid);
    s.requisition = 200;
    CHECK(HqFireAvailable(s, *track, &why));
    // its loss: his reinforcements slowed, it gone until replaced
    const auto lines = EnemyAssetDestroyed(s, AssetKind::CommandTrack, "destroyed");
    CHECK_FALSE(lines.empty());
    CHECK(EastReinforceSlow(s));
    CHECK(EnemyAssets(s).size() == 3); // (and General Guba)
    // his command post's: his radio net down
    EnemyAssetDestroyed(s, AssetKind::CommandPost, "destroyed");
    CHECK(EastRadioDown(s));
    CHECK(EnemyAssets(s).size() == 2);
    // his Scud: in play while we can hunt it; strikes only a site of ours he knows of
    s.lastScudTurn = -100;
    s.mostTaken = 5;
    s.westAir = 0;
    s.rank = 0;
    CHECK_FALSE(ScudInPlay(s));
    s.westAir = 1;
    CHECK(ScudInPlay(s));
    s.eastKnows.clear();
    CHECK(ScudStrikes(s).empty());
    s.eastKnows.push_back(1);
    CHECK_FALSE(ScudStrikes(s).empty());
    s.lastScudTurn = -100;
    EnemyAssetDestroyed(s, AssetKind::Scud, "destroyed");
    CHECK(EnemyAssets(s).size() == 1); // (General Guba alone)
    CHECK(ScudStrikes(s).empty());
    // replaced once it is over
    s.turn += ScudReplaceTurns + 2;
    CHECK(EnemyAssets(s).size() == 4);
    // saved and read back
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.eastRadioDownUntil == s.eastRadioDownUntil);
    CHECK(back.eastReinforceSlowUntil == s.eastReinforceSlowUntil);
    CHECK(back.eastHqLost == 1);
}

TEST_CASE("Campaign: the enemy gives up scouting, sabotage and retaking where he keeps failing", "[campaign]")
{
    CampaignState s = Front();
    // recon patrols: after ScoutGiveUp stopped going to Base
    s.scoutsStopped[1] = ScoutGiveUp - 1;
    CHECK_FALSE(GaveUpScouting(s, 1));
    s.scoutsStopped[1] = ScoutGiveUp;
    CHECK(GaveUpScouting(s, 1));
    // saboteurs: after SaboteurGiveUp stopped going for an asset
    s.saboteursStopped[7] = SaboteurGiveUp;
    CHECK(GaveUpSabotage(s, 7));
    CHECK_FALSE(GaveUpSabotage(s, 8));
    // counterattacks: once beaten off, only a bigger one comes; after
    // RetakeGiveUp none
    std::vector<std::string> lines;
    CHECK_FALSE(GaveUpRetaking(s, 1, 10));
    RetakeFailed(s, 1, 12, lines);
    CHECK(GaveUpRetaking(s, 1, 12));
    CHECK_FALSE(GaveUpRetaking(s, 1, 16));
    CHECK(lines.empty());
    RetakeFailed(s, 1, 16, lines);
    CHECK(GaveUpRetaking(s, 1, 24));
    CHECK(lines.size() == 1);
    // saved
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(GaveUpScouting(back, 1));
    CHECK(GaveUpSabotage(back, 7));
    CHECK(back.retakes[1].failed == 2);
    CHECK(back.retakes[1].men == 16);
    CHECK(Save(back) == Save(s));
    // the site his again: forgotten
    s.sites[0].owner = Side::East;
    ForgetGivenUp(s);
    CHECK_FALSE(GaveUpScouting(s, 1));
    CHECK_FALSE(GaveUpRetaking(s, 1, 8));
}

TEST_CASE("HQ camp: out into the field, clear of every site; moves when he knows of it", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    SECTION("the first move: out of the base, in our area, away from the front")
    {
        const auto lines = MoveHq(s, false);
        REQUIRE(s.hqField);
        CHECK(Says(lines, "moves out of Base into the field"));
        for (const Site& site : s.sites)
        {
            CHECK(Distance(site.pos, s.hqPos) >= HqClearOfSites);
        }
        CHECK(Distance(s.sites[0].pos, s.hqPos) <= HqWithinOurs);
        CHECK(Distance(s.sites[1].pos, s.hqPos) >= HqFromFront);
        CHECK_FALSE(HqKnown(s));
        CHECK(HqWhere(s).find("grid ") == 0);
    }
    SECTION("unknown to him: it stays; known: the whole camp moves, its assets with it")
    {
        MoveHq(s, false);
        const Pos was = s.hqPos;
        CHECK(MoveHq(s, false).empty());
        bool track = false;
        for (const Asset& a : OurAssets(s))
        {
            if (a.field && a.kind == AssetKind::CommandTrack)
            {
                track = true;
                CHECK(Distance(a.pos, s.hqPos) < 30);
                s.eastAssets.push_back(a.id);
            }
        }
        REQUIRE(track);
        CHECK(HqKnown(s));
        const auto lines = MoveHq(s, false);
        CHECK(Says(lines, "the enemy knows where our HQ is"));
        CHECK(Distance(was, s.hqPos) >= 1500);
        CHECK_FALSE(HqKnown(s)); // (the new camp's ids: not his)
    }
}

TEST_CASE("Radar BRM-1Ks: signals on a bearing, quiet while moving, reported, destroyed, taken", "[campaign]")
{
    CampaignState s = Front();
    s.baseSiteId = 1;
    s.turn = RadarFirstTurn;
    const auto lines = RadarTurn(s);
    REQUIRE(s.radars.size() == 1);
    const Radar r = s.radars[0];
    CHECK(Says(lines, "emitter " + RadarName(r) + ", a faint radar signal"));
    float ours = 1e9f;
    for (const Site& site : s.sites)
    {
        CHECK(Distance(site.pos, r.pos) >= 500);
        ours = site.owner == Side::West ? std::min(ours, Distance(site.pos, r.pos)) : ours;
    }
    CHECK(ours >= 1500);
    CHECK(ours <= RadarRange);

    SECTION("the bearing points at it from the grid given")
    {
        const std::string& line = *std::find_if(lines.begin(), lines.end(), [](const std::string& l)
                                                { return l.find("radar signal") != std::string::npos; });
        const size_t g = line.find("grid ") + 5;
        // (6 figures, the owner 12-10: the observer at the middle of its square)
        const std::string six = line.substr(g, 6);
        REQUIRE(std::all_of(six.begin(), six.end(), [](char c) { return c >= '0' && c <= '9'; }));
        const Pos at{std::stoi(six.substr(0, 3)) * 100.f + 50, std::stoi(six.substr(3, 3)) * 100.f + 50};
        const int bearing = std::stoi(line.substr(line.find("bearing ") + 8, 3));
        float a = std::atan2(r.pos.x - at.x, r.pos.z - at.z) * 57.29578f;
        a = a < 0 ? a + 360 : a;
        CHECK(std::abs(std::remainder(a - bearing, 360.f)) < 1.5f);
    }
    SECTION("it moves when due: no signal, then up somewhere new")
    {
        s.radarNextTurn = 100; // (no second one meanwhile)
        s.turn = r.moveTurn;
        const auto moved = RadarTurn(s);
        CHECK(Says(moved, "has gone off the air"));
        CHECK_FALSE(Says(moved, "faint radar signal"));
        REQUIRE(s.radars.size() >= 1);
        CHECK(Distance(s.radars[0].pos, r.pos) >= 1000);
        s.turn = s.radars[0].quietUntil;
        CHECK(Says(RadarTurn(s), "faint radar signal"));
    }
    SECTION("a recon's armour line in its square reports it; seen, it moves")
    {
        MissionOffer o;
        o.type = MissionType::Recon;
        o.siteId = 2;
        o.radarId = r.id;
        MissionResult res;
        res.report.push_back({ReportKind::Armour, 1, {r.pos.x + 40, r.pos.z - 30}, true});
        const int before = s.requisition;
        auto done = Apply(s, o, res);
        CHECK(Says(done, "is the radar BRM-1K"));
        CHECK(s.requisition >= before + RadarReportReward);
        REQUIRE(FindRadar(s, r.id));
        CHECK(FindRadar(s, r.id)->reported);
        MissionResult seen;
        seen.radarSpotted = true;
        Apply(s, o, seen);
        // (moved: a new designation, its old bearings no longer its)
        CHECK_FALSE(FindRadar(s, r.id));
        REQUIRE(s.radars.size() == 1);
        CHECK_FALSE(RadarActive(s, s.radars[0]));
        CHECK_FALSE(s.radars[0].reported);
    }
    SECTION("destroyed on a recon: reward, maybe less with the garrison alerted; its logs")
    {
        MissionOffer o;
        o.type = MissionType::Recon;
        o.siteId = 2;
        o.radarId = r.id;
        MissionResult res;
        res.radarIntel = true;
        res.radarDestroyed = true;
        res.alerted = true;
        s.eastKnows.push_back(1);
        const int men = s.GarrisonOf(2)->strength;
        const int turn = s.turn;
        auto done = Apply(s, o, res);
        CHECK(Says(done, "radar logs"));
        CHECK(Says(done, "watched Base"));
        CHECK(Says(done, "is destroyed"));
        CHECK(s.GarrisonOf(2)->strength == men + RadarAlertMen);
        CHECK_FALSE(FindRadar(s, r.id));
        CHECK(s.radarNextTurn >= turn + RadarReplaceTurns);
    }
    SECTION("taken on an assault")
    {
        MissionOffer o;
        o.type = MissionType::Assault;
        o.siteId = 2;
        o.radarId = r.id;
        MissionResult res;
        res.radarCaptured = true;
        CHECK(Says(Apply(s, o, res), "is ours, intact"));
        CHECK_FALSE(FindRadar(s, r.id));
    }
    SECTION("the battery on a reported one")
    {
        s.rank = ArtilleryRank;
        s.requisition = 500;
        std::string why;
        CHECK_FALSE(RadarFireAvailable(s, s.radars[0], &why));
        s.radars[0].reported = true;
        REQUIRE(RadarFireAvailable(s, s.radars[0], &why));
        CHECK_FALSE(RadarFireMission(s, r.id).empty());
        CHECK(s.lastHqFireTurn == s.turn);
    }
    SECTION("saved and loaded")
    {
        s.radars[0].reported = true;
        CampaignState t;
        REQUIRE(Load(Save(s), t));
        REQUIRE(t.radars.size() == 1);
        CHECK(t.radars[0].id == r.id);
        CHECK(t.radars[0].reported);
        CHECK(t.radarSerial == s.radarSerial);
    }
    SECTION("an offer whose area takes it in")
    {
        s.turn++;
        for (const MissionOffer& o : Offers(s))
        {
            if (o.radarId == r.id)
            {
                CHECK(Distance(o.centre, r.pos) < o.boundary);
            }
        }
    }
}

TEST_CASE("weapons stop more often where morale is low", "[campaign][stoppage]")
{
    CampaignState s;
    Site site;
    site.id = 1;
    site.pos = {0, 0};
    site.owner = Side::East;
    s.sites.push_back(site);
    Unit u;
    u.id = 2;
    u.side = Side::East;
    u.strength = 8;
    u.pos = {100, 0};
    u.morale = 0.5f;
    s.units.push_back(u);
    // (no roads known: supplied)
    CHECK(AreaStoppageFactor(s, {0, 0}, Side::East) == 1.5f);
    CHECK(AreaStoppageFactor(s, {0, 0}, Side::West) == 1.0f);
    CHECK(AreaStoppageFactor(s, {StoppageReach * 2, 0}, Side::East) == 1.0f);
}

namespace
{
// Ashore, with his missile ship and submarine in at North Town.
CampaignState WithMoorings()
{
    CampaignState s = Generate("Eden", Island(), 7);
    s.landed = true;
    s.turn = SubArriveTurn;
    s.rank = ArtilleryRank;
    s.westAir = 3;
    s.manpower = s.requisition = 2000;
    for (Site& site : s.sites)
    {
        if (site.name == "Westend" || site.name == "Hill 150")
        {
            site.owner = Side::West;
            s.baseSiteId = site.name == "Westend" ? site.id : s.baseSiteId;
        }
        if (site.name == "North Town")
        {
            site.owner = Side::East;
            s.shipBerth = {site.id, {6000, 9900}, 1.5707963f, {6033, 9850}, false};
            s.subBerth = {site.id, {6400, 10100}, 1.5707963f, {6400, 9900}, false};
        }
    }
    return s;
}

const Asset* AssetOf(const std::vector<Asset>& assets, AssetKind kind)
{
    for (const Asset& a : assets)
    {
        if (a.kind == kind)
        {
            return &a;
        }
    }
    return nullptr;
}
} // namespace

TEST_CASE("Campaign: his missile ship keeps our helicopters out until it is sunk", "[campaign][moorings]")
{
    CampaignState s = WithMoorings();
    REQUIRE(MissileShipIn(s));
    CHECK(ShipKeepsHelicoptersOut(s, Pos{6000, 9500}));
    CHECK_FALSE(ShipKeepsHelicoptersOut(s, Pos{6200, 2500}));

    MissionOffer o;
    o.type = MissionType::Assault;
    o.objective = {6000, 9500};
    o.insertion = {5400, 9000};
    for (Site& site : s.sites)
    {
        if (site.name == "Eastend")
        {
            site.owner = Side::West; // (the A-10 and the AH-64 need an airfield)
            site.features |= FeatureAirfield;
        }
    }
    using A = CasAircraft;
    CHECK(CasAvailableFor(s, o) == (1u << int(A::A10)));

    // no Black Hawk in, though the ground is good for one
    InsertionGround ground;
    ground.open = ground.outOfSight = ground.flat = true;
    ground.airDefence = false;
    o.type = MissionType::Rescue;
    CHECK(PlanInsertion(s, o, 4, ground).ride != Ride::Blackhawk);

    const std::vector<Asset> his = EnemyAssets(s);
    const Asset* ship = AssetOf(his, AssetKind::MissileShip);
    REQUIRE(ship);
    CHECK(EnemyAssetKnown(s, *ship)); // (it gives itself away)
    CHECK(HqFireAvailable(s, *ship, nullptr)); // (the battery can go for it: the owner 12-29)

    const int before = s.requisition;
    EnemyAssetDestroyed(s, AssetKind::MissileShip, "sunk");
    CHECK(s.requisition == before + EnemyShipReward);
    CHECK_FALSE(MissileShipIn(s));
    CHECK(PlanInsertion(s, o, 4, ground).ride == Ride::Blackhawk);
    o.type = MissionType::Assault;
    CHECK((CasAvailableFor(s, o) & (1u << int(A::AH1))));
    CHECK_FALSE(AssetOf(EnemyAssets(s), AssetKind::MissileShip));
}

TEST_CASE("Campaign: the missile ship is in only once we are ashore, a while on, by a site he holds",
          "[campaign][moorings]")
{
    CampaignState s = WithMoorings();
    s.turn = ShipArriveTurn - 1;
    CHECK_FALSE(MissileShipIn(s));
    s.turn = ShipArriveTurn;
    CHECK(MissileShipIn(s));
    CHECK_FALSE(SubmarineIn(s));
    s.landed = false;
    CHECK_FALSE(MissileShipIn(s));
    s.landed = true;
    s.FindSite(s.shipBerth.siteId)->owner = Side::West;
    CHECK_FALSE(MissileShipIn(s));
    s.shipBerth.siteId = -1;
    CHECK_FALSE(MissileShipIn(s));
}

TEST_CASE("Campaign: the submarine is struck by fire the team calls, once a recon has found it", "[campaign][moorings]")
{
    CampaignState s = WithMoorings();
    Site* site = s.FindSite(s.subBerth.siteId);
    site->scoutedTurn = -1;
    auto strikes = [&]
    {
        std::vector<MissionOffer> found;
        for (const MissionOffer& o : Offers(s))
        {
            if (o.strikeGranted && !o.special)
            {
                found.push_back(o);
            }
        }
        return found;
    };
    CHECK(strikes().empty());
    site->scoutedTurn = s.turn;
    const std::vector<MissionOffer> found = strikes();
    REQUIRE(found.size() == 1);
    CHECK(found[0].type == MissionType::Raid);
    CHECK(found[0].artillery);
    CHECK_FALSE(found[0].artilleryAvailable); // (given, not sold)
    CHECK(Distance(found[0].objective, s.subBerth.shore) < 1);

    MissionResult r;
    r.offerId = found[0].id;
    r.objectiveDone = r.enemySubHit = true;
    r.friendlyStart = 4;
    Apply(s, found[0], r);
    CHECK(s.subBerth.sunk);
    CHECK_FALSE(s.shipBerth.sunk);
}

TEST_CASE("Campaign: the missile ship's launchers knocked out, its reach is less till they are repaired",
          "[campaign][moorings]")
{
    CampaignState s = WithMoorings();
    REQUIRE(MissileShipIn(s));
    const Pos near = {s.shipBerth.pos.x + 0.25f * ShipAaRange, s.shipBerth.pos.z};
    const Pos far = {s.shipBerth.pos.x + 0.75f * ShipAaRange, s.shipBerth.pos.z};
    CHECK(ShipKeepsHelicoptersOut(s, near));
    CHECK(ShipKeepsHelicoptersOut(s, far));
    const MissionOffer offer = Offers(s).front();
    MissionResult r;
    r.friendlyStart = 4;
    r.enemyShipLaunchers = 1;
    Apply(s, offer, r);
    REQUIRE_FALSE(s.shipBerth.sunk);
    CHECK(ShipLaunchersOut(s) == 1);
    CHECK(ShipAaReach(s) == ShipAaRange / 2);
    // kept in the save
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(ShipLaunchersOut(back) == 1);
    CHECK(back.shipRepairedTurn == s.shipRepairedTurn);
    // the other one too: nothing left to fire, for several turns, then repaired
    CampaignState both = s;
    both.shipLaunchersOut = 2;
    CHECK_FALSE(ShipKeepsHelicoptersOut(both, both.shipBerth.pos));
    both.turn = both.shipRepairedTurn - 1;
    CHECK_FALSE(ShipKeepsHelicoptersOut(both, both.shipBerth.pos));
    both.turn = both.shipRepairedTurn;
    CHECK(ShipKeepsHelicoptersOut(both, both.shipBerth.pos));
    CHECK(both.shipRepairedTurn - s.turn >= ShipLauncherRepair);
}

TEST_CASE("Campaign: a charge aboard the missile ship silences it, afloat", "[campaign][moorings]")
{
    CampaignState s = WithMoorings();
    const MissionOffer offer = Offers(s).front();
    MissionResult r;
    r.friendlyStart = 4;
    r.enemyShipCrippled = true;
    Apply(s, offer, r);
    CHECK_FALSE(s.shipBerth.sunk);
    CHECK(ShipLaunchersOut(s) == ShipLaunchers);
    CHECK(ShipAaReach(s) == 0);
    CHECK(s.shipRepairedTurn - s.turn >= ShipCrippledRepair);
}

TEST_CASE("Campaign: the berths are kept in the save", "[campaign][moorings]")
{
    CampaignState s = WithMoorings();
    s.shipBerth.sunk = true;
    s.shipReported = true;
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(back.shipBerth.siteId == s.shipBerth.siteId);
    CHECK(back.shipBerth.sunk);
    CHECK_FALSE(back.subBerth.sunk);
    CHECK(back.shipReported);
    CHECK(Distance(back.subBerth.pos, s.subBerth.pos) < 1);
    CHECK(Save(back) == Save(s));
}

TEST_CASE("Campaign: a berth has deep water under the whole hull and a jetty that reaches the shore",
          "[campaign][moorings]")
{
    Site site;
    site.id = 3;
    site.pos = {5000, 5000};
    // the sea to the north of z 5200, 1 in 10 either side of it
    const auto height = [](Pos p) { return (5200 - p.z) * 0.1f; };
    const auto clear = [](Pos) { return true; };
    const auto ship = FindShipBerth(site, height, clear);
    REQUIRE(ship);
    CHECK(ship->siteId == 3);
    const Pos fore{std::sin(ship->facing), std::cos(ship->facing)};
    for (float l : {-ShipHalfLength, 0.f, ShipHalfLength})
    {
        CHECK(height({ship->pos.x + fore.x * l, ship->pos.z + fore.z * l}) < -1.5f);
    }
    // its left side, with the gangway, to the land
    const Pos way = ShoreWay(*ship), foot = BrowFoot(*ship);
    CHECK(height({ship->pos.x + way.x * 100, ship->pos.z + way.z * 100}) > height(ship->pos));
    CHECK(way.z < -0.9f);                                // (south, where the land is)
    CHECK(Distance(foot, ship->shore) < Distance(ship->pos, site.pos)); // (and this shore, not another)
    CHECK(Distance(foot, ship->pos) > ShipBrowOut);
    CHECK(height(ship->shore) >= JettyTop);
    CHECK(Distance(foot, ship->shore) <= JettyLongest);

    const auto sub = FindSubBerth(site, height, clear, *ship);
    REQUIRE(sub);
    CHECK(height(sub->pos) < -2.5f);
    CHECK(Distance(sub->pos, ship->pos) >= 250);

    // nothing by a site inland, nor in the shallows
    CHECK_FALSE(FindShipBerth(site, [](Pos) { return 20.f; }, clear));
    CHECK_FALSE(FindShipBerth(site, [](Pos p) { return p.z > 5200 ? -0.5f : 3.f; }, clear));
}
