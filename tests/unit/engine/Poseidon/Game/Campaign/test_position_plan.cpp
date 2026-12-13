#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/PositionMissions.hpp>
#include <Poseidon/Game/Campaign/PositionPlan.hpp>

#include <algorithm>
#include <cmath>
#include <set>

using namespace Poseidon::Campaign;

namespace
{
// Level ground with copses 200 m wide every 400 m, and hills every 1500 m.
struct Island : Ground
{
    float Height(Pos p) const override
    {
        const float x = std::remainder(p.x - 750, 1500.0f), z = std::remainder(p.z - 750, 1500.0f);
        return 50 + 60 * std::exp(-(x * x + z * z) / (300.0f * 300.0f));
    }
    bool Dry(Pos) const override { return true; }
    bool Woods(Pos p) const override { return std::fmod(p.x, 400.0f) < 200 && std::fmod(p.z, 400.0f) < 200; }
    bool Road(Pos p) const override { return std::fmod(p.z, 1600.0f) < 50; }
    bool Clear(Pos, float) const override { return true; }
    float Size() const override { return 12800; }
};

CampaignState War(uint32_t seed)
{
    CampaignState s;
    s.world = "test";
    s.seed = seed;
    s.landed = true;
    s.turn = 5;
    s.requisition = 800;
    for (int i = 0; i < 10; i++)
    {
        Site site;
        site.id = i;
        site.name = "Site " + std::to_string(i);
        site.kind = i % 4 == 3 ? SiteKind::Hill : SiteKind::Village;
        site.pos = {2000.0f + 2000 * (i % 5), i < 5 ? 5000.0f : 7200.0f};
        site.owner = i % 5 < 2 ? Side::West : Side::East;
        s.sites.push_back(site);
        Unit u;
        u.id = s.nextId++;
        u.side = site.owner;
        u.strength = 15;
        u.pos = site.pos;
        u.siteId = i;
        s.units.push_back(u);
    }
    return s;
}

float FromSite(const CampaignState& s, Pos p, Side owner)
{
    float d = 1e6f;
    for (const Site& site : s.sites)
    {
        d = site.owner == owner ? std::min(d, Distance(site.pos, p)) : d;
    }
    return d;
}

std::string Layout(const CampaignState& s)
{
    std::string text;
    for (const FieldPosition& p : s.positions)
    {
        text += std::to_string(int(p.side)) + "/" + std::to_string(int(p.kind)) + "@" + GridText(p.pos) + " ";
    }
    return text;
}

// The first campaign that has one of `kind` on the first turn.
CampaignState WarWith(const Island& island, PositionKind kind, Side side, int& id)
{
    for (uint32_t seed = 1; seed < 60; seed++)
    {
        CampaignState s = War(seed);
        PositionTurn(s, island);
        for (const FieldPosition& p : s.positions)
        {
            if (p.kind == kind && p.side == side)
            {
                id = p.id;
                return s;
            }
        }
    }
    FAIL("no such position in any campaign");
    return {};
}
} // namespace

TEST_CASE("Position plan: another campaign, other positions; the same one, the same", "[campaign][positions]")
{
    Island island;
    std::set<std::string> layouts;
    for (uint32_t seed = 1; seed <= 6; seed++)
    {
        CampaignState a = War(seed), b = War(seed);
        PositionTurn(a, island);
        PositionTurn(b, island);
        CHECK(Layout(a) == Layout(b));
        CHECK_FALSE(a.positions.empty());
        layouts.insert(Layout(a));
        for (const Side side : {Side::West, Side::East})
        {
            CHECK(std::count_if(a.positions.begin(), a.positions.end(), [&](const FieldPosition& p) { return p.side == side; }) <=
                  PositionLimit(a, side));
        }
        // once a turn
        const std::string before = Layout(a);
        PositionTurn(a, island);
        CHECK(Layout(a) == before);
    }
    CHECK(layouts.size() == 6);
}

TEST_CASE("Position plan: patrol camps on the line, the command post behind it", "[campaign][positions]")
{
    Island island;
    int camps = 0, posts = 0;
    for (uint32_t seed = 1; seed <= 20; seed++)
    {
        CampaignState s = War(seed);
        PositionTurn(s, island);
        for (const FieldPosition& p : s.positions)
        {
            const Side foe = p.side == Side::West ? Side::East : Side::West;
            const float ours = FromSite(s, p.pos, p.side), his = FromSite(s, p.pos, foe);
            if (p.kind == PositionKind::PatrolCamp)
            {
                camps++;
                CHECK(his - ours <= 950);
                CHECK(his - ours >= -750);
                CHECK(his > 750);
            }
            if (p.kind == PositionKind::CommandPost)
            {
                posts++;
                CHECK(his > 1150);
                CHECK(ours < his * 1.25f);
            }
        }
    }
    CHECK(camps > 0);
    CHECK(posts > 0);
}

TEST_CASE("Position plan: one that held moves, and is lost to the enemy again", "[campaign][positions]")
{
    Island island;
    for (const Side side : {Side::West, Side::East})
    {
        int id = 0;
        CampaignState s = WarWith(island, PositionKind::PatrolCamp, side, id);
        const Pos was = FindFieldPosition(s, id)->pos;
        PositionFought(s, id, 2, side == Side::West ? Side::East : Side::West);
        REQUIRE(FindFieldPosition(s, id));
        CHECK(FindFieldPosition(s, id)->known);
        s.turn++;
        PositionTurn(s, island);
        if (const FieldPosition* p = FindFieldPosition(s, id))
        {
            CHECK(Distance(p->pos, was) >= 450);
            CHECK_FALSE(p->known);
        }
        for (const FieldPosition& p : s.positions)
        {
            CHECK(Distance(p.pos, was) > 100);
        }
    }
}

TEST_CASE("Position plan: an outpost holds its hill unless another is near", "[campaign][positions]")
{
    Island island;
    int id = 0;
    CampaignState s = WarWith(island, PositionKind::HillOutpost, Side::East, id);
    const Pos was = FindFieldPosition(s, id)->pos;
    PositionHeld(s, id, 6);
    struct Alone : Island // (no other hill)
    {
        Pos hill;
        float Height(Pos p) const override { return 50 + 60 * std::exp(-std::pow(Distance(p, hill) / 300, 2.0f)); }
    } alone;
    alone.hill = was;
    CampaignState other = s;
    other.turn++;
    PositionTurn(other, alone);
    REQUIRE(FindFieldPosition(other, id));
    CHECK(Distance(FindFieldPosition(other, id)->pos, was) < 1);
    CHECK_FALSE(FindFieldPosition(other, id)->leaving);
}

TEST_CASE("Position plan: destroyed, none there for a while; an outpost taken is the taker's", "[campaign][positions]")
{
    Island island;
    int id = 0;
    CampaignState s = WarWith(island, PositionKind::PatrolCamp, Side::East, id);
    const int site = FindFieldPosition(s, id)->siteId;
    PositionFought(s, id, 8, Side::West);
    CHECK_FALSE(FindFieldPosition(s, id));
    for (int k = 1; k < PositionGapTurns; k++)
    {
        s.turn++;
        PositionTurn(s, island);
        CHECK(std::none_of(s.positions.begin(), s.positions.end(), [&](const FieldPosition& p)
                           { return p.side == Side::East && p.kind == PositionKind::PatrolCamp && p.siteId == site; }));
    }
    s = WarWith(island, PositionKind::HillOutpost, Side::East, id);
    PositionFought(s, id, 10, Side::West);
    REQUIRE(FindFieldPosition(s, id));
    CHECK(FindFieldPosition(s, id)->side == Side::West);
}

TEST_CASE("Position plan: the front gone on, the positions behind it are given up", "[campaign][positions]")
{
    Island island;
    CampaignState s = War(3);
    PositionTurn(s, island);
    for (Site& site : s.sites)
    {
        site.owner = Side::West;
    }
    s.turn++;
    PositionTurn(s, island);
    CHECK(std::none_of(s.positions.begin(), s.positions.end(), [](const FieldPosition& p)
                       { return p.side == Side::East || p.kind == PositionKind::PatrolCamp; }));
}

TEST_CASE("Position plan: kept in the save", "[campaign][positions]")
{
    Island island;
    CampaignState s = War(2);
    PositionTurn(s, island);
    REQUIRE_FALSE(s.positions.empty());
    PositionFought(s, s.positions.front().id, 1, Side::West);
    s.positionGaps.push_back({Side::East, PositionKind::CommandPost, 4, 9});
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    CHECK(Layout(back) == Layout(s));
    CHECK(back.positionsTurn == s.positionsTurn);
    CHECK(back.positions.front().leaving);
    CHECK(back.positions.front().strength == s.positions.front().strength);
    REQUIRE(back.positionGaps.size() == s.positionGaps.size());
    CHECK(back.positionGaps.back().until == 9);
}

TEST_CASE("Position plan: a garrison is a mix, every gun it can man is manned", "[campaign][positions]")
{
    auto count = [](const std::vector<GarrisonMan>& list, Duty d)
    { return int(std::count_if(list.begin(), list.end(), [&](const GarrisonMan& m) { return m.duty == d; })); };
    auto has = [](const std::vector<GarrisonMan>& list, const std::string& cls)
    { return std::any_of(list.begin(), list.end(), [&](const GarrisonMan& m) { return cls == m.kit.soldierClass; }); };
    const auto overlook = PositionGarrison(Side::West, 5, 1, 2, false);
    REQUIRE(overlook.size() == 5);
    CHECK(count(overlook, Duty::Gun) == 1);
    CHECK(count(overlook, Duty::Post) == 2);
    CHECK(count(overlook, Duty::Round) == 2);
    CHECK(has(overlook, "SoldierWMG"));
    CHECK(has(overlook, "SoldierWG"));
    CHECK(has(overlook, "SoldierWLAW"));
    const auto post = PositionGarrison(Side::East, 16, 4, 4, true);
    REQUIRE(post.size() == 16);
    CHECK(count(post, Duty::Gun) == 4);
    CHECK(count(post, Duty::Post) == 4);
    CHECK(count(post, Duty::Round) == 4);
    CHECK(has(post, "SoldierEMedic"));
    CHECK(has(post, "SoldierEAT"));
    CHECK(PositionGarrison(Side::East, 1, 4, 6, false).size() == 1);
}

TEST_CASE("Position plan: the more threatened, the denser his positions", "[campaign][positions]")
{
    Island island;
    CampaignState calm = War(1);
    CampaignState pressed = calm;
    pressed.mostTaken = 4;
    pressed.westPressure = pressed.turn;
    pressed.offensive.target = 7;
    pressed.eastAlertUntil = pressed.turn + 2;
    pressed.lessons.reconSpotted = 3;
    for (Unit& u : pressed.units)
    {
        u.startStrength = u.side == Side::East ? 20 : u.strength;
    }
    CHECK(EastThreat(calm) < 0.3f);
    CHECK(EastThreat(pressed) > EastThreat(calm) + 0.4f);
    CHECK(EastThreat(pressed) <= 1);
    CHECK(PositionLimit(pressed, Side::East) > PositionLimit(calm, Side::East));
    CHECK(PositionLimit(pressed, Side::West) == PositionLimit(calm, Side::West));
    CHECK(PositionMen(pressed, Side::East, PositionKind::HillOutpost) > PositionMen(calm, Side::East, PositionKind::HillOutpost));
    int few = 0, many = 0;
    for (uint32_t seed = 1; seed <= 12; seed++)
    {
        for (const bool threat : {false, true})
        {
            CampaignState s = threat ? pressed : calm;
            s.seed = seed;
            PositionTurn(s, island);
            (threat ? many : few) += int(std::count_if(s.positions.begin(), s.positions.end(),
                                                       [](const FieldPosition& p) { return p.side == Side::East; }));
        }
    }
    CHECK(many > few + 12);
}

TEST_CASE("Position plan: an overlook goes when its town falls", "[campaign][positions]")
{
    Island island;
    for (uint32_t seed = 1; seed <= 10; seed++)
    {
        CampaignState s = War(seed);
        PositionTurn(s, island);
        s.sites[2].owner = Side::West;
        s.turn++;
        PositionTurn(s, island);
        CHECK(std::none_of(s.positions.begin(), s.positions.end(), [&](const FieldPosition& p)
                           { return p.side == Side::East && p.siteId == 2 && p.sinceTurn < s.turn &&
                                    (p.kind == PositionKind::OverlookForest || p.kind == PositionKind::OverlookHill); }));
    }
}

namespace
{
FieldPosition& Put(CampaignState& s, Side side, PositionKind kind, Pos at)
{
    FieldPosition p;
    p.id = s.nextId++;
    p.side = side;
    p.kind = kind;
    p.pos = at;
    p.siteId = 0;
    p.strength = PositionMen(kind);
    s.positions.push_back(p);
    return s.positions.back();
}
} // namespace

TEST_CASE("Position effects: a replacement takes turns to set up, a move one", "[campaign][positions]")
{
    Island island;
    int id = -1;
    CampaignState s = WarWith(island, PositionKind::CommandPost, Side::East, id);
    CHECK(FindFieldPosition(s, id)->ready == 1);
    CHECK(SingleReady(s, Side::East, PositionKind::CommandPost) == 1);
    // destroyed: nothing of it left till a new one is up, and that one slowly
    PositionLost(s, id, Side::None);
    CHECK(SingleReady(s, Side::East, PositionKind::CommandPost) == 0);
    std::vector<float> ready;
    for (int i = 0; i < 30 && (ready.empty() || ready.back() < 1); i++)
    {
        s.turn++;
        PositionTurn(s, island);
        const float r = SingleReady(s, Side::East, PositionKind::CommandPost);
        if (r > 0)
        {
            ready.push_back(r);
        }
        else if (i > PositionGapTurns + 4)
        {
            break; // (none set up in its place in time: no penalty left after)
        }
    }
    if (!ready.empty())
    {
        CHECK(ready.front() == ReplacedReady);
        CHECK(ready.back() == 1);
        CHECK(int(ready.size()) == ReplacedTurnsBig + 1);
        CHECK(std::is_sorted(ready.begin(), ready.end()));
    }
    // moved after it held: one turn at half
    s = WarWith(island, PositionKind::CommandPost, Side::East, id);
    PositionHeld(s, id, 10);
    s.turn++;
    PositionTurn(s, island);
    if (FindFieldPosition(s, id))
    {
        CHECK(FindFieldPosition(s, id)->ready == MovedReady);
        s.turn++;
        PositionTurn(s, island);
        CHECK(FindFieldPosition(s, id)->ready == 1);
    }
}

TEST_CASE("Position effects: watching, holding and guns, as far as it is set up", "[campaign][positions]")
{
    CampaignState s = War(3);
    const Pos at = s.sites[2].pos;
    CHECK_FALSE(PositionWatches(s, Side::East, at));
    CHECK(PositionHolders(s, Side::East, s.sites[2]) == 0);
    CHECK(GunsWeigh(s, Side::East, at) == 1);
    Put(s, Side::East, PositionKind::HillOutpost, {at.x + 1800, at.z});
    CHECK(PositionWatches(s, Side::East, at));
    CHECK_FALSE(PositionWatches(s, Side::West, at));
    CHECK(PositionHolders(s, Side::East, s.sites[2]) == 3);
    s.positions.back().ready = 0.25f;
    CHECK_FALSE(PositionWatches(s, Side::East, at));
    CHECK(PositionHolders(s, Side::East, s.sites[2]) == 1);
    Put(s, Side::East, PositionKind::OverlookHill, {at.x + 400, at.z});
    CHECK(OverlookWarns(s, Side::East, at));
    CHECK(DefenceAlert(s, at, s.minutes));
    s.positions.back().ready = 0.25f;
    CHECK_FALSE(OverlookWarns(s, Side::East, at));
    Put(s, Side::East, PositionKind::Artillery, {at.x + 4000, at.z});
    CHECK(GunsWeigh(s, Side::East, at) == 1 + GunWeight);
    s.positions.back().ready = 0.5f;
    CHECK(GunsWeigh(s, Side::East, at) == 1 + GunWeight / 2);
}

TEST_CASE("Position effects: our battery is the artillery position, and gone with it", "[campaign][positions]")
{
    CampaignState s = War(3);
    s.baseSiteId = 0;
    s.rank = ArtilleryRank;
    s.lastHqFireTurn = -100;
    REQUIRE(BatteryAt(s)); // (never had one: the base's, as before)
    CHECK(BatteryAt(s)->x == s.sites[0].pos.x);
    const int guns = Put(s, Side::West, PositionKind::Artillery, {1500, 6000}).id;
    CHECK(BatteryAt(s)->x == 1500);
    const int his = Put(s, Side::East, PositionKind::HillOutpost, {7000, 6000}).id;
    CHECK_FALSE(PositionFireAvailable(s, *FindFieldPosition(s, his), nullptr)); // (not located)
    FindFieldPosition(s, his)->known = true;
    CHECK(PositionFireAvailable(s, *FindFieldPosition(s, his), nullptr));
    const int had = s.requisition;
    CHECK_FALSE(PositionFireMission(s, his).empty());
    CHECK(s.requisition == had - PositionFireCost);
    s.turn += 5;
    PositionLost(s, guns, Side::None);
    CHECK_FALSE(BatteryAt(s));
}

TEST_CASE("Position effects: losing the command post breaks up the attack, the main camp delays it", "[campaign][positions]")
{
    for (const Side side : {Side::West, Side::East})
    {
        CampaignState s = War(3);
        CampaignState::ProngPlan& plan = side == Side::West ? s.westProng : s.eastProng;
        plan.staging = side == Side::West ? 1 : 2;
        plan.targets = {2, 7};
        plan.readyTurn = 7;
        const int camp = Put(s, side, PositionKind::MainCamp, {3000, 6000}).id;
        const int post = Put(s, side, PositionKind::CommandPost, {4000, 6000}).id;
        PositionLost(s, camp, Side::None);
        CHECK(plan.readyTurn == 8);
        CHECK(plan.staging >= 0);
        PositionLost(s, post, Side::None);
        CHECK(plan.staging < 0);
    }
}

TEST_CASE("Position effects: saved and read back", "[campaign][positions]")
{
    CampaignState s = War(3), t;
    s.hqReady = 0.5f;
    s.positionsTurn = 5;
    Put(s, Side::East, PositionKind::PatrolCamp, {7000, 6000}).ready = 0.25f;
    s.positions.back().gain = 0.15f;
    s.positions.back().launchers = 2;
    s.positions.back().mortars = 1;
    REQUIRE(Load(Save(s), t));
    REQUIRE(t.positions.size() == 1);
    CHECK(t.positions[0].ready == 0.25f);
    CHECK(t.positions[0].gain == 0.15f);
    CHECK(t.positions[0].launchers == 2);
    CHECK(t.positions[0].mortars == 1);
    CHECK(t.hqReady == 0.5f);
}

TEST_CASE("Position plan: hill outposts stand by the front, and follow it", "[campaign][positions]")
{
    Island island;
    auto behind = [](const CampaignState& s, const FieldPosition& p)
    { return (FromSite(s, p.pos, p.side == Side::West ? Side::East : Side::West) - FromSite(s, p.pos, p.side)) / 2; };
    auto hill = [](const FieldPosition& p) { return p.kind == PositionKind::HillOutpost || p.kind == PositionKind::WoodedHill; };
    int moved = 0;
    for (uint32_t seed = 1; seed <= 20; seed++)
    {
        CampaignState s = War(seed);
        PositionTurn(s, island);
        std::vector<FieldPosition> before;
        for (const FieldPosition& p : s.positions)
        {
            if (hill(p))
            {
                CHECK(behind(s, p) <= 2500);
                before.push_back(p);
            }
        }
        // the front two sites further on: ours are in the rear now
        for (const int id : {2, 7, 3, 8})
        {
            s.sites[id].owner = Side::West;
        }
        s.turn++;
        PositionTurn(s, island);
        for (const FieldPosition& p : s.positions)
        {
            if (hill(p))
            {
                CHECK(behind(s, p) <= 2500);
                moved += std::any_of(before.begin(), before.end(), [&](const FieldPosition& b)
                                     { return b.id == p.id && b.side == Side::West && Distance(b.pos, p.pos) > 600; });
            }
        }
    }
    CHECK(moved > 0);
}

TEST_CASE("Position plan: who rests, where", "[campaign][positions]")
{
    CampaignState s = War(3);
    auto at = [&](Side side, PositionKind kind, Pos pos)
    {
        FieldPosition p;
        p.side = side;
        p.kind = kind;
        p.pos = pos;
        return p;
    };
    // (sites: ours at x 2000 and 4000, his from 6000 on)
    CHECK(PositionStance(s, at(Side::East, PositionKind::HillOutpost, {9000, 6000})) == Stance::Rest);
    CHECK(PositionStance(s, at(Side::East, PositionKind::CommandPost, {6200, 6000})) == Stance::Front);
    CHECK(PositionStance(s, at(Side::East, PositionKind::OverlookHill, {5000, 5000})) == Stance::Stealth);
    CHECK(PositionStance(s, at(Side::East, PositionKind::PatrolCamp, {9000, 6000})) == Stance::Stealth);
    CHECK(PositionStance(s, at(Side::West, PositionKind::HillOutpost, {1000, 6000})) == Stance::Guard);
    CHECK(PositionStance(s, at(Side::West, PositionKind::MainCamp, {1000, 6000})) == Stance::Rest);
    FieldPosition hit = at(Side::East, PositionKind::HillOutpost, {9000, 6000});
    hit.hitTurn = s.turn - 1;
    CHECK(PositionStance(s, hit) == Stance::Guard);

    CHECK(OffDuty(Stance::Rest, Side::East, 10, false) == 5);
    CHECK(OffDuty(Stance::Rest, Side::East, 10, true) > 5);
    CHECK(OffDuty(Stance::Guard, Side::West, 16, false) == 0);
    CHECK(OffDuty(Stance::Front, Side::West, 16, false) == 0);
    CHECK(OffDuty(Stance::Stealth, Side::East, 16, true) == 0);
    CHECK(OffDuty(Stance::Front, Side::East, 5, true) == 0); // (nobody alone)

    for (const int men : {5, 8, 10, 16, 24})
    {
        const std::vector<GarrisonMan> before = PositionGarrison(Side::East, men, 4, 4, false);
        std::vector<GarrisonMan> list = before;
        const int off = OffDuty(Stance::Rest, Side::East, men, true);
        StandDown(list, off);
        auto count = [](const std::vector<GarrisonMan>& l, Duty d)
        { return int(std::count_if(l.begin(), l.end(), [&](const GarrisonMan& m) { return m.duty == d; })); };
        CHECK(int(list.size()) == men);
        CHECK(count(list, Duty::Gun) == count(before, Duty::Gun));
        CHECK(count(list, Duty::Rest) <= off);
        CHECK(count(list, Duty::Round) % 2 == count(before, Duty::Round) % 2);
        CHECK((count(before, Duty::Round) < 2 || count(list, Duty::Round) >= 2));
    }
}

TEST_CASE("Position plan: heavy weapons by threat, and by what the side has", "[campaign][positions]")
{
    Island island;
    int id = -1;
    CampaignState s = WarWith(island, PositionKind::CommandPost, Side::West, id);
    const FieldPosition post = *FindFieldPosition(s, id);
    CampaignState early = s; // (two sites taken at most: no armour expected yet)
    for (size_t i = 1; i < early.sites.size(); i++)
    {
        early.sites[i].owner = Side::East;
    }
    CHECK(LaunchersWanted(early, post) == 0);
    s.mostTaken = 4;
    CHECK(LaunchersWanted(s, post) == 2);
    s.requisition = HeavyKeeps; // (poor: machine guns only)
    for (int i = 0; i < 4; i++)
    {
        s.turn++;
        PositionTurn(s, island);
    }
    for (const FieldPosition& p : s.positions)
    {
        CHECK((p.side == Side::East || p.launchers + p.mortars == 0));
    }
    s.requisition = 2000;
    for (int i = 0; i < 12; i++)
    {
        s.turn++;
        PositionTurn(s, island);
    }
    int ours = 0, his = 0, men = 0;
    for (const FieldPosition& p : s.positions)
    {
        (p.side == Side::West ? ours : his) += p.launchers + p.mortars;
        CHECK((p.kind != PositionKind::PatrolCamp || p.launchers + p.mortars == 0));
    }
    for (const Unit& u : s.units)
    {
        men += u.side == Side::East ? u.strength : 0;
    }
    CHECK(ours > 0);
    CHECK(his <= 2 + men / 30);

    auto placed = PlacePosition(island, post.kind, post.pos, post.turn);
    REQUIRE(placed);
    const std::vector<PlacedPiece> heavy = HeavyWeapons(island, *placed, 2, 1);
    CHECK(heavy.size() == 3);
    for (const PlacedPiece& h : heavy)
    {
        CHECK(Distance(h.at, placed->at) < 60);
        for (const PlacedPiece& other : placed->pieces)
        {
            CHECK(Distance(h.at, other.at) >= 3.5f);
        }
    }
}

TEST_CASE("Position missions: found, raided, defended", "[campaign][positions]")
{
    Island island;
    int id = -1;
    auto offer = [](const CampaignState& s, MissionType type, int position)
    {
        for (const MissionOffer& o : PositionOffers(s))
        {
            if (o.type == type && o.positionId == position)
            {
                return o;
            }
        }
        return MissionOffer{};
    };
    // one of his close to a site of ours, the only one
    auto only = [&](PositionKind kind, Side side)
    {
        CampaignState s = WarWith(island, kind, side, id);
        FieldPosition p = *FindFieldPosition(s, id);
        for (const Site& site : s.sites)
        {
            if (site.owner == Side::West)
            {
                p.pos = {site.pos.x + 900, site.pos.z};
            }
        }
        s.positions = {p};
        return s;
    };

    SECTION("a recon finds it; only then can it be raided")
    {
        CampaignState s = only(PositionKind::CommandPost, Side::East);
        CHECK(offer(s, MissionType::Raid, id).positionId < 0);
        MissionOffer recon;
        int suspected = 0;
        for (int i = 0; i < 40; i++, s.turn++)
        {
            const MissionOffer o = offer(s, MissionType::Recon, id);
            if (o.positionId == id)
            {
                recon = o;
                suspected++;
                CHECK(Distance(o.objective, s.positions[0].pos) <= PositionRough + 1);
            }
        }
        CHECK(suspected > 5); // (some turns, not all)
        CHECK(suspected < 35);
        MissionResult r;
        PositionMission(s, recon, r);
        CHECK_FALSE(s.positions[0].known);
        r.objectiveDone = true;
        PositionMission(s, recon, r);
        CHECK(s.positions[0].known);
        CHECK(offer(s, MissionType::Raid, id).positionId == id);
        CHECK(offer(s, MissionType::Recon, id).positionId < 0);
    }
    SECTION("a raid: destroyed, or held and moving; an outpost changes hands")
    {
        CampaignState s = only(PositionKind::CommandPost, Side::East);
        s.positions[0].known = true;
        s.positions[0].strength = 12;
        const MissionOffer raid = offer(s, MissionType::Raid, id);
        REQUIRE(raid.positionId == id);
        MissionResult r;
        r.positionLost = 3;
        CampaignState held = s;
        PositionMission(held, raid, r);
        REQUIRE(held.positions.size() == 1);
        CHECK(held.positions[0].leaving);
        CHECK(held.positions[0].strength == 9);
        r.objectiveDone = true;
        PositionMission(s, raid, r);
        CHECK(s.positions.empty());

        CampaignState hill = only(PositionKind::HillOutpost, Side::East);
        hill.positions[0].known = true;
        PositionMission(hill, offer(hill, MissionType::Raid, id), r);
        REQUIRE(hill.positions.size() == 1);
        CHECK(hill.positions[0].side == Side::West);
    }
    SECTION("he comes for one of ours he knows of")
    {
        CampaignState s = only(PositionKind::CommandPost, Side::West);
        for (Unit& u : s.units)
        {
            u.startStrength = 15;
            u.strength = 30;
        }
        CampaignState quiet = s;
        for (int i = 0; i < 10; i++, quiet.turn++)
        {
            EnemyTurn(quiet); // (not known: left alone)
            for (const Unit& u : quiet.units)
            {
                CHECK((TargetPosition(u) < 0 || quiet.positions[0].known));
            }
        }
        int came = 0;
        for (uint32_t seed = 1; seed <= 40; seed++)
        {
            CampaignState t = s;
            t.seed = seed;
            t.rng = seed * 7919;
            t.lastCounterattackTurn = t.turn; // (between his counterattacks on the sites)
            t.positions[0].known = true;
            EnemyTurn(t);
            const auto attack = std::find_if(t.units.begin(), t.units.end(), [](const Unit& u) { return TargetPosition(u) >= 0; });
            if (attack == t.units.end())
            {
                continue;
            }
            came++;
            const MissionOffer defend = offer(t, MissionType::Defend, id);
            REQUIRE(defend.positionId == id);
            CHECK(defend.targetUnitId == attack->id);
            MissionResult r;
            r.objectiveDone = true;
            CampaignState held = t;
            PositionMission(held, defend, r);
            REQUIRE(FindFieldPosition(held, id));
            CHECK(FindFieldPosition(held, id)->leaving);
            CHECK(held.FindUnit(defend.targetUnitId)->strength == 0);
            CampaignState lost = t;
            PositionMission(lost, defend, MissionResult{});
            CHECK_FALSE(FindFieldPosition(lost, id));
            // (nobody went: settled the turn after)
            t.turn++;
            EnemyTurn(t);
            const Unit* after = t.FindUnit(defend.targetUnitId);
            CHECK((!after || after->strength == 0));
        }
        CHECK(came > 2);
        CHECK(came < 40);
    }
}

TEST_CASE("Position plan: our HQ camp and its vehicle pool stand clear of each other", "[campaign][positions]")
{
    Island island;
    int full = 0, pools = 0;
    for (int i = 0; i < 40; i++)
    {
        const Pos at{2500.0f + 170 * i, 6100.0f + 90 * (i % 7)};
        const auto hq = PlaceHq(island, at);
        if (!hq)
        {
            continue;
        }
        full++;
        CHECK(Distance(hq->camp.at, at) <= HqShift + 1);
        for (const Piece needed : {Piece::CommandTruck, Piece::CommandTrack, Piece::Ammo, Piece::MapTable})
        {
            CHECK(std::any_of(hq->camp.pieces.begin(), hq->camp.pieces.end(), [&](const PlacedPiece& p) { return p.piece == needed; }));
        }
        if (hq->pool)
        {
            pools++;
            for (const PlacedPiece& a : hq->pool->pieces)
            {
                for (const PlacedPiece& b : hq->camp.pieces)
                {
                    CHECK(Distance(a.at, b.at) >= 12);
                }
            }
        }
    }
    CHECK(full > 0);
    CHECK(pools > 0);
}

TEST_CASE("Position plan: what a mortar pit and a supply point do", "[campaign][positions]")
{
    CampaignState s = War(1);
    const Site town = s.sites[0];
    const int alone = PositionHolders(s, Side::West, town);
    FieldPosition pit;
    pit.id = s.nextId++;
    pit.side = Side::West;
    pit.kind = PositionKind::MortarPit;
    pit.pos = {town.pos.x + 1500, town.pos.z};
    s.positions = {pit};
    CHECK(PositionHolders(s, Side::West, town) == alone + 2);
    CHECK(PositionHolders(s, Side::East, town) == alone);
    for (const PositionKind k : {PositionKind::MortarPit, PositionKind::SupplyPoint, PositionKind::AirDefence, PositionKind::Artillery})
    {
        s.positions[0].kind = k;
        s.mostTaken = 4;
        CHECK(LaunchersWanted(s, s.positions[0]) == 0);
    }
    // saved and read again, the new kinds too
    s.positions[0].kind = PositionKind::AirDefence;
    CampaignState t;
    REQUIRE(Load(Save(s), t));
    REQUIRE(t.positions.size() == 1);
    CHECK(t.positions[0].kind == PositionKind::AirDefence);
}

TEST_CASE("Position effects: the enemy's vehicle pool lost, his armour waits for another", "[campaign][positions]")
{
    auto turns = [](CampaignState s, int n)
    {
        for (int i = 0; i < n; i++)
        {
            s.turn++;
            EnemyTurn(s);
        }
        return s.armour;
    };
    CampaignState s = War(3);
    s.sites.back().owner = Side::East;
    s.sites.back().features |= FeatureMilitaryBase;
    s.armour.stock[1] = 5;
    s.armour.repairs = {{1, s.turn + 1}, {3, s.turn + 1}};
    const int tanks = s.armour.stock[3] = 1;
    CHECK(turns(s, 3).stock[3] >= tanks + 1); // (none ever: as before)
    FieldPosition pool;
    pool.id = s.nextId++;
    pool.side = Side::East;
    pool.kind = PositionKind::VehiclePool;
    pool.pos = s.sites.back().pos;
    s.positions = {pool};
    CHECK(turns(s, 3).stock[3] >= tanks + 1);
    const std::vector<std::string> lines = PositionLost(s, pool.id, Side::None);
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].find("2 damaged vehicles") != std::string::npos);
    CHECK(s.armour.repairs.empty());
    CHECK(s.armour.lost[3] == 1);
    CHECK(SingleReady(s, Side::East, PositionKind::VehiclePool) == 0);
    CHECK(turns(s, 3).stock[1] == 5);
    CHECK(turns(s, 3).stock[3] == tanks);
}

TEST_CASE("Position effects: our HQ camp hit by a Scud takes turns to recover", "[campaign][positions]")
{
    CampaignState s = War(5);
    CHECK(HqReplacements(s) == 1);
    s.hqReady = 0.5f; // (moved: no fewer replacements)
    CHECK(HqReplacements(s) == 1);
    s.hqReady = HqStruckReady;
    s.hqGain = (1 - HqStruckReady) / HqStruckTurns;
    CampaignState t;
    REQUIRE(Load(Save(s), t));
    CHECK(std::fabs(t.hqGain - s.hqGain) < 0.001f);
    int n = 0;
    for (float last = 0; s.hqReady < 1 && n < 20; n++)
    {
        CHECK(HqReplacements(s) < 1);
        CHECK(s.hqReady > last);
        last = s.hqReady;
        s.lastScudTurn = s.turn; // (no other hit meanwhile)
        EnemyTurn(s);
    }
    CHECK(n == HqStruckTurns);
    CHECK(HqReplacements(s) == 1);
}
