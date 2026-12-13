#include <catch2/catch_test_macros.hpp>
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
