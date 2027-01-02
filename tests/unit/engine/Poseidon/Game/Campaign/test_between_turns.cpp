#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Game/Campaign/BetweenTurns.hpp>
#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/PositionPlan.hpp>
#include <Poseidon/Game/Campaign/Unattended.hpp>

#include <algorithm>
#include <string>
#include <vector>

using namespace Poseidon::Campaign;

namespace
{
// Our base and a village; his village near it (garrison 9, known), his capital
// behind it (30), and his airfield further off that nobody has looked at.
CampaignState War()
{
    CampaignState s;
    s.world = "Test";
    s.seed = s.rng = 7;
    s.landed = true;
    s.baseSiteId = 1;
    s.turn = 20;
    s.rank = 3;
    s.manpower = 60;
    s.requisition = 1000;
    s.westAir = s.eastAir = 0;
    s.between.points = 20;
    struct
    {
        Pos at;
        SiteKind kind;
        Side side;
        uint32_t features;
        int men;
    } const sites[] = {{{2000, 6000}, SiteKind::Village, Side::West, 0, 0},
                       {{4000, 6000}, SiteKind::Village, Side::West, 0, 0},
                       {{6000, 6000}, SiteKind::Village, Side::East, 0, 9},
                       {{8500, 6000}, SiteKind::Capital, Side::East, 0, 30},
                       {{5000, 9000}, SiteKind::Local, Side::East, FeatureAirfield, 12}};
    int id = 0;
    for (const auto& x : sites)
    {
        Site site;
        site.id = ++id;
        site.name = "Site" + std::to_string(id);
        site.pos = x.at;
        site.kind = x.kind;
        site.owner = x.side;
        site.features = x.features;
        s.sites.push_back(site);
        if (x.men)
        {
            Unit g;
            g.id = 100 + id;
            g.side = Side::East;
            g.strength = g.startStrength = x.men;
            g.pos = g.route = x.at;
            g.siteId = id;
            s.units.push_back(g);
        }
    }
    Unit team;
    team.id = s.playerUnitId = 150;
    team.side = Side::West;
    team.kind = UnitKind::Recon;
    team.strength = team.startStrength = 4;
    team.pos = {4000, 6000};
    s.units.push_back(team);
    Intel i;
    i.unitId = 103;
    i.pos = {6000, 6000};
    i.low = 8;
    i.high = 10;
    i.turn = 20;
    i.confidence = 0.9f;
    s.intel.push_back(i);
    s.nextId = 200;
    EnsureRoster(s);
    return s;
}

int Men(const CampaignState& s, int unit)
{
    const Unit* u = s.FindUnit(unit);
    return u ? u->strength : 0;
}

const MissionOffer* Offer(const std::vector<MissionOffer>& offers, const std::string& title)
{
    for (const MissionOffer& o : offers)
    {
        if (o.title.find(title) != std::string::npos)
        {
            return &o;
        }
    }
    return nullptr;
}

bool Says(const std::vector<std::string>& lines, const std::string& what)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
}

int Attack(CampaignState& s, int site, int men)
{
    Unit a;
    a.id = s.nextId++;
    a.side = Side::East;
    a.kind = UnitKind::Counterattack;
    a.strength = a.startStrength = men;
    a.guards = site;
    a.pos = {s.FindSite(site)->pos.x + 1300, s.FindSite(site)->pos.z};
    s.units.push_back(a);
    return a.id;
}

int Saboteurs(CampaignState& s)
{
    Unit a;
    a.id = s.nextId++;
    a.side = Side::East;
    a.kind = UnitKind::Spetsnaz;
    a.strength = a.startStrength = 5;
    a.guards = 1;
    a.pos = {3000, 7000};
    s.units.push_back(a);
    Intel i;
    i.unitId = a.id;
    i.pos = a.pos;
    i.low = 4;
    i.high = 6;
    i.turn = s.turn;
    i.confidence = 0.8f;
    s.intel.push_back(i);
    return a.id;
}

FieldPosition& Camp(CampaignState& s, Side side, PositionKind kind, Pos at)
{
    FieldPosition p;
    p.id = s.nextId++;
    p.side = side;
    p.kind = kind;
    p.pos = at;
    p.strength = 6;
    p.known = true;
    p.siteId = 3;
    s.positions.push_back(p);
    return s.positions.back();
}
} // namespace

TEST_CASE("Operations points come in each turn, for sites and for intel", "[campaign][between]")
{
    CampaignState s = War();
    const std::vector<MissionOffer> offers = Offers(s);
    const MissionOffer* assault = Offer(offers, "Assault Site3");
    REQUIRE(assault);
    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.documents = true;
    const std::vector<std::string> lines = Apply(s, *assault, r);
    CHECK(s.between.points == 20 + OpsPerTurn + OpsForSite + OpsForDocuments);
    CHECK(Says(lines, "Operations points +"));
    MissionOffer recon;
    recon.type = MissionType::Recon;
    MissionResult seen;
    seen.objectiveDone = true;
    CHECK(OpsForIntel(recon, seen) == OpsForRecon);
    ReportLine right;
    right.right = true;
    seen.report = {right, right, right};
    CHECK(OpsForIntel(recon, seen) == OpsForRecon + OpsForReport);
}

TEST_CASE("A site is strengthened a level a turn, and holds better for it", "[campaign][between]")
{
    CampaignState s = War();
    Attack(s, 2, 16);
    const float before = PlanUnattended(s, nullptr).front().chance;
    const int holders = Holders(s, *s.FindSite(2));
    CHECK_FALSE(CannotUpgrade(s, 3).empty()); // (his)
    REQUIRE(UpgradeSite(s, 2));
    CHECK(UpgradeOf(s, 2) == 1);
    CHECK(s.between.points == 20 - UpgradeCost(1));
    CHECK(Holders(s, *s.FindSite(2)) == holders + UpgradeMen(1));
    CHECK(CannotUpgrade(s, 2) == "one level a turn");
    s.turn++;
    REQUIRE(UpgradeSite(s, 2));
    s.turn++;
    REQUIRE(UpgradeSite(s, 2));
    CHECK(UpgradeOf(s, 2) == 3);
    CHECK_FALSE(CannotUpgrade(s, 2).empty());
    CHECK(PlanUnattended(s, nullptr).front().chance > before);
    s.between.points = 0;
    CHECK(CannotUpgrade(s, 1).find("needs") == 0);
}

TEST_CASE("A hard defence costs a level, a site lost all of them", "[campaign][between]")
{
    CampaignState s = War();
    Attack(s, 2, 16);
    s.between.upgrades[2] = {2, 18};
    const std::vector<MissionOffer> offers = Offers(s);
    const MissionOffer* defend = Offer(offers, "Defend Site2");
    REQUIRE(defend);
    CampaignState easy = s, hard = s, lost = s;
    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    Apply(easy, *defend, r);
    CHECK(UpgradeOf(easy, 2) == 2);
    r.garrisonLost = HardFoughtLosses;
    Apply(hard, *defend, r);
    CHECK(UpgradeOf(hard, 2) == 1);
    r.objectiveDone = false;
    Apply(lost, *defend, r);
    CHECK(lost.FindSite(2)->owner == Side::East);
    CHECK(lost.between.upgrades.count(2) == 0);
}

TEST_CASE("Whoever defends a site has its mortars, or those of a pit near it", "[campaign][between]")
{
    CampaignState s = War();
    s.rank = 0;
    const Pos at = s.FindSite(2)->pos;
    CHECK_FALSE(MortarsFor(s, 2, at).there);
    FieldPosition& pit = Camp(s, Side::West, PositionKind::MortarPit, {at.x - 2000, at.z});
    CHECK(MortarsFor(s, 2, at).there);
    CHECK_FALSE(MortarsFor(s, 2, at).own);
    pit.pos.x -= 1000;
    CHECK_FALSE(MortarsFor(s, 2, at).there);
    s.between.upgrades[2] = {3, 1};
    CHECK(MortarsFor(s, 2, at).own);
}

TEST_CASE("Artillery on an area weakens a garrison, by how well it is known, and never takes the site", "[campaign][between]")
{
    std::string why;
    int known = 0, unknown = 0;
    for (uint32_t seed = 1; seed <= 30; seed++)
    {
        CampaignState s = War();
        s.rank = 0; // (at any rank)
        s.seed = s.rng = seed * 2654435761u;
        CampaignState blind = s;
        blind.intel.clear();
        REQUIRE(AreaFireAvailable(s, {6050, 6000}, &why));
        const std::vector<std::string> lines = AreaFireMission(s, {6050, 6000});
        CHECK(Says(lines, "the garrison of Site3"));
        CHECK(Men(s, 103) >= 2);
        CHECK(s.FindSite(3)->owner == Side::East);
        CHECK(Shaken(s, 103));
        CHECK(DefenceAlert(s, {6000, 6000}, s.minutes));
        known += 9 - Men(s, 103);
        CHECK(Says(AreaFireMission(blind, {6050, 6000}), "No one saw"));
        unknown += 9 - Men(blind, 103);
        // once every few turns
        CHECK_FALSE(AreaFireAvailable(s, {6050, 6000}, &why));
        CHECK(why.find("fired lately") != std::string::npos);
    }
    CHECK(known > 2 * unknown);
    CHECK(known > 30);
    CampaignState s = War();
    CHECK_FALSE(AreaFireAvailable(s, {4200, 6000}, &why)); // (on our own)
    CHECK(why == "too near our own men");
    CHECK_FALSE(AreaFireAvailable(s, {2000, 19000}, &why));
    s.requisition = AreaFireCost - 1;
    CHECK_FALSE(AreaFireAvailable(s, {6050, 6000}, &why));
}

TEST_CASE("Shelling a town costs rank points and requisition, a military site nothing", "[campaign][between]")
{
    CampaignState s = War();
    s.rankPoints = 40;
    CHECK_FALSE(TownWarning(s, {6000, 6000}).empty());
    CHECK(TownWarning(s, {5000, 9000}).empty()); // (the airfield)
    CHECK(TownWarning(s, {5000, 7500}).empty()); // (open country)
    CampaignState field = s;
    AreaFireMission(s, {6000, 6000});
    CHECK(s.rankPoints == 40 - ShelledRank);
    CHECK(s.requisition == 1000 - AreaFireCost - ShelledRequisition);
    AreaFireMission(field, {5000, 9000});
    CHECK(field.rankPoints == 40);
    CHECK(field.requisition == 1000 - AreaFireCost);
}

TEST_CASE("His positions shelled move, or are gone from that spot for good", "[campaign][between]")
{
    int moved = 0, gone = 0;
    for (uint32_t seed = 1; seed <= 40; seed++)
    {
        CampaignState s = War();
        s.seed = s.rng = seed * 2654435761u;
        const Pos at{5500, 7800};
        const int id = Camp(s, Side::East, PositionKind::PatrolCamp, at).id;
        AreaFireMission(s, at);
        const FieldPosition* p = FindFieldPosition(s, id);
        if (!p)
        {
            gone++;
            REQUIRE(s.between.spoiled.size() == 1);
            CHECK(Distance(s.between.spoiled[0], at) < 1);
        }
        else if (p->leaving)
        {
            moved++;
        }
    }
    CHECK(moved > 0);
    CHECK(gone > 0);
}

TEST_CASE("The battery can sink his missile ship from the campaign map, before the special forces are there", "[campaign][between]")
{
    int sunk = 0, hurt = 0;
    for (uint32_t seed = 1; seed <= 40; seed++)
    {
        CampaignState s = War();
        s.seed = s.rng = seed * 2654435761u;
        s.rank = 1;
        s.shipBerth.siteId = 3;
        s.shipBerth.pos = {6900, 5200};
        s.shipBerth.shore = {6800, 5300};
        REQUIRE(MissileShipIn(s));
        const std::vector<MissionOffer> offers = Offers(s);
        CHECK_FALSE(Offer(offers, "missile ship")); // (not a regular squad's any more)
        for (const Asset& a : EnemyAssets(s))
        {
            if (a.kind == AssetKind::MissileShip)
            {
                std::string why;
                REQUIRE(HqFireAvailable(s, a, &why));
                HqFireMission(s, a.id);
                break;
            }
        }
        sunk += s.shipBerth.sunk;
        hurt += !s.shipBerth.sunk && ShipLaunchersOut(s) == 1;
    }
    CHECK(sunk > 10);
    CHECK(hurt > 4);
    CampaignState s = War();
    s.shipBerth.siteId = 3;
    s.shipBerth.pos = {6900, 5200};
    s.shipBerth.shore = {6800, 5300};
    const std::vector<MissionOffer> offers = Offers(s);
    const MissionOffer* raid = Offer(offers, "missile ship");
    REQUIRE(raid);
    CHECK(raid->special == SpecialForces);
}

TEST_CASE("The special teams come with rank, cost points and go out once a turn", "[campaign][between]")
{
    CampaignState s = War();
    s.rank = 1;
    CHECK_FALSE(SpecialBlocked(s, SniperPair).empty());
    s.rank = 2;
    CHECK(SpecialBlocked(s, SniperPair).empty());
    CHECK_FALSE(SpecialBlocked(s, SpecialForces).empty());
    s.rank = 3;
    CHECK(SpecialBlocked(s, SpecialForces).empty());
    std::vector<MissionOffer> offers = Offers(s);
    CHECK(Offer(offers, "Special Forces: deep recon of Site5"));
    CHECK(Offer(offers, "Special Forces: mark artillery targets at Site3"));
    const MissionOffer* officer = Offer(offers, "Sniper pair: kill the officer at Site3");
    REQUIRE(officer);
    CHECK(officer->officer);
    const MissionOffer kill = *officer;
    MissionResult r;
    r.objectiveDone = true;
    r.officerKilled = true;
    r.friendlyStart = 2;
    const int turn = s.turn, manpower = s.manpower, operations = s.operations;
    Apply(s, kill, r);
    // the turn goes on, and so do its missions
    CHECK(s.turn == turn);
    CHECK(s.manpower == manpower);
    CHECK(s.operations == operations);
    CHECK(s.between.points == 20 - SpecialCost[SniperPair]);
    CHECK(Shaken(s, 103));
    CHECK(SpecialBlocked(s, SniperPair) == "out already this turn");
    offers = Offers(s);
    CHECK(Offer(offers, "Assault Site3"));
    CHECK_FALSE(Offer(offers, "Sniper pair"));
    CHECK(Offer(offers, "Special Forces"));
    s.turn++;
    CHECK(SpecialBlocked(s, SniperPair).empty());
}

TEST_CASE("An assault on offer stays on offer after a special team's recon finds more of them", "[campaign][between]")
{
    CampaignState s = War();
    s.FindUnit(103)->strength = 17;
    std::vector<MissionOffer> offers = Offers(s);
    REQUIRE(Offer(offers, "Assault Site3"));
    const MissionOffer* mark = Offer(offers, "Special Forces: mark artillery targets at Site3");
    REQUIRE(mark);
    const MissionOffer went = *mark;
    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.spotted.push_back({103, 17, {6000, 6000}});
    Apply(s, went, r);
    CHECK(s.FindIntel(103)->high > 12);
    CHECK(Offer(Offers(s), "Assault Site3"));
}

TEST_CASE("The special teams have men of their own, and losses keep them in", "[campaign][between]")
{
    CampaignState s = War();
    const size_t regulars = s.roster.size();
    const std::string leader = s.roster.front().name;
    const std::vector<MissionOffer> offers = Offers(s);
    const MissionOffer* recon = Offer(offers, "Special Forces: deep recon");
    REQUIRE(recon);
    UseRoster(s, SpecialForces);
    REQUIRE(s.roster.size() == 4);
    CHECK(s.between.regulars.size() == regulars);
    CHECK(TeamCount(s) == 4);
    bool law = false, at4 = false;
    for (const RosterEntry& r : s.roster)
    {
        law = law || r.weapons[2] == "LAWLauncher";
        at4 = at4 || r.weapons[2] == "GR_AT4";
        for (const std::string& w : r.weapons)
        {
            CHECK((w.empty() || SpecialWeapon(SpecialForces, w)));
        }
    }
    CHECK(law);
    CHECK(at4);
    // (saved with the team out: everyone where he was)
    CampaignState loaded;
    REQUIRE(Load(Save(s), loaded));
    CHECK(loaded.between.rosterOut == SpecialForces);
    CHECK(loaded.roster.size() == 4);
    CHECK(loaded.between.regulars.size() == regulars);

    MissionResult r;
    r.objectiveDone = true;
    r.friendlyStart = 4;
    r.friendlyLost = 1;
    r.soldiersLost = {s.roster[2].id};
    const std::string dead = s.roster[2].name;
    r.alerted = true;
    const std::vector<std::string> lines = Apply(s, *recon, r);
    CHECK(Says(lines, dead));
    CHECK(s.between.rosterOut == SpecialNone);
    CHECK(s.roster.size() == regulars);
    CHECK(s.roster.front().name == leader);
    CHECK(s.between.teams[SpecialForces].roster.size() == 3);
    CHECK(DefenceAlert(s, recon->objective, s.minutes));
    s.turn++;
    CHECK(SpecialBlocked(s, SpecialForces).find("making up its losses") == 0);
    s.turn += SpecialRebuild + 1;
    CHECK(SpecialBlocked(s, SpecialForces).empty());
    UseRoster(s, SpecialForces);
    CHECK(s.roster.size() == 4); // (made up to strength)
    UseRoster(s, SpecialNone);
    CHECK(s.roster.front().name == leader);
}

TEST_CASE("What the special teams carry", "[campaign][between]")
{
    CHECK(SpecialWeapon(SpecialForces, "GR_MP5SD"));
    CHECK(SpecialWeapon(SpecialForces, "LAWLauncher"));
    CHECK_FALSE(SpecialWeapon(SpecialForces, "GR_M249"));
    CHECK_FALSE(SpecialWeapon(SpecialForces, "GR_TOWTripod"));
    CHECK_FALSE(SpecialWeapon(SpecialForces, "GR_M24"));
    CHECK(SpecialWeapon(SniperPair, "GR_M24"));
    CHECK_FALSE(SpecialWeapon(SniperPair, "GR_AT4"));
}

TEST_CASE("Charlie goes after the saboteurs on its own, and is not there for the mission", "[campaign][between]")
{
    int stopped = 0;
    for (uint32_t seed = 1; seed <= 40; seed++)
    {
        CampaignState s = War();
        s.seed = s.rng = seed * 2654435761u;
        const int id = Saboteurs(s);
        const float chance = HuntChance(s, id);
        CHECK(chance > 0.2f);
        CHECK(chance < 0.8f);
        CHECK(Offer(Offers(s), "Special Forces: hunt the saboteurs"));
        const std::vector<std::string> lines = SendHunters(s, id);
        REQUIRE_FALSE(lines.empty());
        CHECK(TeamAway(s));
        CHECK(s.manpower <= 60 - SupportTeamCost);
        stopped += Men(s, id) == 0;
        std::string why;
        CHECK(HuntChance(s, id, &why) < 0);
        for (const MissionOffer& o : Offers(s))
        {
            CHECK(o.friendlySupport <= FireTeam);
        }
        if (Men(s, id) > 0)
        {
            // (no one else goes)
            for (const Unattended& u : PlanUnattended(s, nullptr))
            {
                CHECK((u.id != id || u.teams == 0));
            }
        }
    }
    CHECK(stopped > 8);
    CHECK(stopped < 32);
}

TEST_CASE("What was done between turns is saved", "[campaign][between]")
{
    CampaignState s = War();
    s.between.upgrades[2] = {2, 19};
    s.between.spoiled.push_back({5000, 5100});
    s.between.huntTurn = 20;
    s.between.hunted = 77;
    s.between.assaults = {3};
    s.between.assaultsTurn = 20;
    s.between.teams[SniperPair].usedTurn = 20;
    s.between.teams[SpecialForces].readyTurn = 24;
    Shake(s, 103, 2);
    Alarm(s, {6000, 6000}, 2);
    CampaignState l;
    REQUIRE(Load(Save(s), l));
    CHECK(l.between.points == 20);
    CHECK(UpgradeOf(l, 2) == 2);
    CHECK(l.between.spoiled.size() == 1);
    CHECK(TeamAway(l));
    CHECK(l.between.hunted == 77);
    CHECK(l.between.assaults == std::vector<int>{3});
    CHECK(l.between.teams[SniperPair].usedTurn == 20);
    CHECK(l.between.teams[SpecialForces].readyTurn == 24);
    CHECK(Shaken(l, 103));
    CHECK(Alarmed(l, {6000, 6500}));
}
