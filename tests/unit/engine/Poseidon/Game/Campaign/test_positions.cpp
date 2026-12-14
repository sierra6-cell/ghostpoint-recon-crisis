#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Game/Campaign/Positions.hpp>

#include <cmath>

using namespace Poseidon::Campaign;

namespace
{
// Flat ground at 50 m, a town in the middle (5000, 5000), woods north of
// z = 5300 (a notch of open ground in them by x = 6500), a road through the
// town from west to east, and a hill at (3000, 3000).
struct Island : Ground
{
    bool trees = false; // single trees everywhere: room for nothing

    float Height(Pos p) const override
    {
        return 50 + 60 * std::exp(-std::pow(Distance(p, {3000, 3000}) / 250, 2.0f));
    }
    bool Dry(Pos) const override { return true; }
    bool Woods(Pos p) const override
    {
        const bool notch = p.x >= 6450 && p.x < 6600 && p.z < 5500;
        return p.z >= 5300 && p.z < 6500 && !notch;
    }
    bool Road(Pos p) const override { return p.z >= 5000 && p.z < 5050; }
    bool Clear(Pos, float) const override { return !trees; }
    float Size() const override { return 10000; }
};

PositionRequest Request(PositionKind kind, Pos near, float reach = 1500)
{
    PositionRequest r;
    r.kind = kind;
    r.near = near;
    r.reach = reach;
    r.towns = {{5000, 5000}};
    return r;
}

float Apart(float a, float b)
{
    return std::fabs(std::remainder(a - b, 360.0f));
}
} // namespace

TEST_CASE("Positions: turned as a whole, what belongs together stays together", "[campaign][positions]")
{
    Island island;
    for (int k = 0; k < PositionKindCount; k++)
    {
        const auto kind = static_cast<PositionKind>(k);
        if (kind == PositionKind::WoodedHill) // (its guns go to the edges of the wood it is in)
        {
            continue;
        }
        const Pos at{8000, 3000};
        const auto straight = PlacePosition(island, kind, at, 0), turned = PlacePosition(island, kind, at, 105);
        REQUIRE(straight);
        REQUIRE(turned);
        REQUIRE(straight->pieces.size() == turned->pieces.size());
        for (size_t i = 0; i < straight->pieces.size(); i++)
        {
            CHECK(straight->pieces[i].piece == turned->pieces[i].piece);
            CHECK(Apart(turned->pieces[i].facing, straight->pieces[i].facing + 105) < 0.1f);
            for (size_t j = 0; j < i; j++)
            {
                CHECK(std::fabs(Distance(straight->pieces[i].at, straight->pieces[j].at) -
                                Distance(turned->pieces[i].at, turned->pieces[j].at)) < 0.05f);
            }
        }
    }
}

TEST_CASE("Positions: no room, none", "[campaign][positions]")
{
    Island island;
    island.trees = true;
    CHECK_FALSE(PlacePosition(island, PositionKind::MainCamp, {8000, 3000}, 0));
    CHECK_FALSE(FindPosition(island, Request(PositionKind::CommandPost, {6500, 5400}), {}));
}

TEST_CASE("Positions: an overlook stands at the edge of the woods facing its town", "[campaign][positions]")
{
    Island island;
    const auto p = FindPosition(island, Request(PositionKind::OverlookForest, {5000, 5000}, 700), {});
    REQUIRE(p);
    CHECK(Apart(p->facing, 180) < 31);
    CHECK(p->at.z > 5295);
    CHECK(p->at.z < 5350);
    // the next one elsewhere
    const auto other = FindPosition(island, Request(PositionKind::OverlookForest, {5000, 5000}, 700), {*p});
    REQUIRE(other);
    CHECK(Distance(other->at, p->at) > 200);
}

TEST_CASE("Positions: a command post lies in the bend of the woods, away from the town", "[campaign][positions]")
{
    Island island;
    const auto p = FindPosition(island, Request(PositionKind::CommandPost, {6500, 5400}), {});
    REQUIRE(p);
    CHECK(Distance(p->at, {5000, 5000}) >= 600);
    CHECK(Distance(p->at, {6525, 5400}) < 200);
}

TEST_CASE("Positions: a patrol camp looks away from the town", "[campaign][positions]")
{
    Island island;
    const auto p = FindPosition(island, Request(PositionKind::PatrolCamp, {5000, 6400}), {});
    REQUIRE(p);
    const float town = std::atan2(5000 - p->at.x, 5000 - p->at.z) * 57.29578f;
    CHECK(Apart(p->facing, town) > 80);
}

TEST_CASE("Positions: a fire team waits well off, out of the enemy's sight", "[campaign][positions]")
{
    const Island island;
    const Pos objective{5000, 5000}, approach{6500, 5000};
    const std::vector<Pos> enemy = {{5000, 5000}, {5000, 5090}, {5090, 5000}, {5000, 4910}, {4910, 5000}};
    const auto first = FindStepOff(island, objective, approach, 0, {}, enemy);
    REQUIRE(first);
    CHECK(first->woods);
    CHECK(Distance(first->at, objective) >= StepOffNear);
    CHECK(first->seenBy == 0);
    for (const Pos& e : enemy)
    {
        CHECK(Distance(first->at, e) >= StepOffClear);
        CHECK_FALSE(Sees(island, e, first->at, 1.7f, 1.7f));
    }
    // the other flank is open ground in sight: there, but further off
    const auto second = FindStepOff(island, objective, approach, -first->side, {first->at}, enemy);
    REQUIRE(second);
    CHECK(Distance(second->at, first->at) >= 150);
    CHECK((second->seenBy == 0 || second->woods || Distance(second->at, objective) >= StepOffSeen));
}

TEST_CASE("Positions: an outpost holds the hilltop", "[campaign][positions]")
{
    Island island;
    const auto p = FindPosition(island, Request(PositionKind::HillOutpost, {3300, 3300}), {});
    REQUIRE(p);
    CHECK(Distance(p->at, {3000, 3000}) < 120);
}

TEST_CASE("Positions: the artillery lays on the enemy", "[campaign][positions]")
{
    Island island;
    PositionRequest r = Request(PositionKind::Artillery, {7000, 3500});
    r.front = Pos{7000, 9000};
    const auto p = FindPosition(island, r, {});
    REQUIRE(p);
    CHECK(Apart(p->facing, std::atan2(7000 - p->at.x, 9000 - p->at.z) * 57.29578f) < 31);
}

TEST_CASE("Positions: each side has a class for every piece", "[campaign][positions]")
{
    for (int k = 0; k <= static_cast<int>(Piece::Howitzer); k++)
    {
        CHECK(PieceClass(static_cast<Piece>(k), Side::West)[0]);
        CHECK(PieceClass(static_cast<Piece>(k), Side::East)[0]);
    }
}

TEST_CASE("Positions: bushes hide the guns and block none of them", "[campaign][positions]")
{
    Island island;
    for (const PositionKind kind : {PositionKind::OverlookForest, PositionKind::OverlookHill, PositionKind::HillOutpost,
                                    PositionKind::PatrolCamp, PositionKind::CommandPost})
    {
        const auto straight = PlacePosition(island, kind, {8000, 3000}, 0), turned = PlacePosition(island, kind, {8000, 3000}, 90);
        REQUIRE(straight);
        REQUIRE(turned);
        const auto bushes = Concealment(island, *straight), other = Concealment(island, *turned);
        CHECK(bushes.size() >= 3);
        REQUIRE(bushes.size() == other.size());
        for (size_t i = 0; i < bushes.size(); i++)
        {
            CHECK(std::fabs(Distance(bushes[i].at, straight->at) - Distance(other[i].at, turned->at)) < 0.1f);
            for (const PlacedPiece& p : straight->pieces)
            {
                if (p.piece == Piece::MachineGun && Distance(p.at, bushes[i].at) < BushView)
                {
                    const float way = std::atan2(bushes[i].at.x - p.at.x, bushes[i].at.z - p.at.z) * 57.29578f;
                    CHECK(Apart(way, p.facing) >= BushArc - 0.1f);
                }
            }
        }
    }
}
