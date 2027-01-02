#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Game/Campaign/PatrolPlan.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace Poseidon::Campaign;

namespace
{
// Open, gently rolling ground with the sea to the west and a wood in the north.
class Meadow : public Ground
{
  public:
    float Height(Pos p) const override { return 20 + 6 * std::sin(p.x / 300) + 6 * std::cos(p.z / 260); }
    bool Dry(Pos p) const override { return p.x > 800; }
    bool Woods(Pos p) const override { return p.z > 3350 && p.z < 3500; }
    bool Road(Pos p) const override { return std::fabs(p.z - 3000) < 25; }
    bool Clear(Pos, float) const override { return true; }
    float Size() const override { return 6000; }
};

int Men(const GarrisonSplit& s)
{
    int n = s.core;
    for (const auto& g : s.groups)
    {
        n += g.second;
    }
    return n;
}

ReportSnapshot Group(ReportSnapshot s, ReportKind kind, int group, int men, Pos at, Pos home)
{
    for (int k = 0; k < men; k++)
    {
        ReportSighting m;
        m.kind = kind;
        m.pos = {at.x + 3 * k, at.z};
        m.group = group;
        m.unitId = 7 + group;
        m.hasHome = true;
        m.home = home;
        s.push_back(m);
    }
    return s;
}

ReportLine Line(ReportKind kind, int count, Pos at)
{
    ReportLine l;
    l.kind = kind;
    l.count = count;
    l.pos = at;
    return l;
}
} // namespace

TEST_CASE("Patrols: the same men in smaller groups", "[campaign][patrols]")
{
    for (int men = 0; men <= 24; men++)
    {
        const GarrisonSplit s = SplitGarrison(men, false);
        CHECK(Men(s) == men);
        CHECK(s.core >= std::min(men, 4));
        int roving = 0;
        for (const auto& [role, n] : s.groups)
        {
            CHECK(n >= 2);
            CHECK(n <= 3);
            roving += role == PatrolRole::Roving ? 1 : 0;
        }
        CHECK(roving <= (men >= SecondRovingFrom ? 2 : men >= RovingFrom ? 1 : 0));
        for (const auto& g : SplitGarrison(men, true).groups)
        {
            CHECK(g.first == PatrolRole::Square);
        }
    }
    const GarrisonSplit full = SplitGarrison(24, false);
    for (PatrolRole role : {PatrolRole::Square, PatrolRole::Post, PatrolRole::Roving, PatrolRole::OffDuty})
    {
        CHECK(std::any_of(full.groups.begin(), full.groups.end(), [&](const auto& g) { return g.first == role; }));
    }
}

TEST_CASE("Patrols: each on its square, the posts watching a way in, none on the landing", "[campaign][patrols]")
{
    const Meadow ground;
    const Pos objective{3000, 3000}, insertion{3000, 2100};
    const std::vector<Pos> ways = {{5000, 3000}, {1200, 3000}};
    int away = 0;
    for (uint32_t seed = 1; seed <= 30; seed++)
    {
        const std::vector<PatrolGroup> plan =
            PlanPatrols(ground, SplitGarrison(24, false), objective, insertion, ways, {}, seed * 7919u);
        CHECK(plan.size() == SplitGarrison(24, false).groups.size()); // (room for all)
        for (const PatrolGroup& g : plan)
        {
            CHECK(Distance(g.home, insertion) >= 250);
            for (Pos p : g.loop)
            {
                CHECK(ground.Dry(p));
                CHECK(Distance(p, g.home) <= (g.role == PatrolRole::Roving ? RovingReach : SquareRound));
            }
            const float d = Distance(g.home, objective);
            if (g.role == PatrolRole::Square)
            {
                CHECK(Distance(g.home, SquareMiddle(g.home)) < 1);
                CHECK(g.loop.size() >= 3);
                CHECK(d <= SquareFar + 75);
                away += d > 400 ? 1 : 0;
            }
            else if (g.role == PatrolRole::Post)
            {
                // (up or down the road)
                CHECK(std::fabs(std::sin(g.facing / 57.29578f)) > 0.7f);
            }
            else if (g.role == PatrolRole::OffDuty)
            {
                CHECK(d >= OffDutyNear - 1);
                CHECK(d <= OffDutyFar + 1);
            }
        }
    }
    CHECK(away > 20);
}

TEST_CASE("Recon report: infantry goes by its groups", "[campaign][patrols]")
{
    const Pos objective{3050, 3050}, square{3450, 3050};
    // eight at the objective; a patrol of three on its square, seen 150 m off it
    // by another pair; a roving three, far out when seen
    ReportSnapshot s = Group({}, ReportKind::Infantry, 1, 8, objective, objective);
    s = Group(s, ReportKind::Infantry, 2, 3, {3600, 3050}, square);
    s = Group(s, ReportKind::Infantry, 3, 2, {3640, 3060}, {3950, 3050});
    s = Group(s, ReportKind::Roving, 4, 3, {3050, 3500}, objective);
    const std::vector<ReportSnapshot> history = {s};
    std::vector<int> actual;
    auto right = [&](std::vector<ReportLine> lines)
    {
        ScoreReport(lines, history, actual);
        return lines;
    };

    // the three by their square, by where they were seen, or with the others there
    CHECK(right({Line(ReportKind::Infantry, 3, square)})[0].right);
    CHECK(right({Line(ReportKind::Infantry, 3, square)})[0].unitId == 9);
    CHECK(right({Line(ReportKind::Infantry, 3, {3650, 3050})})[0].right);
    CHECK(right({Line(ReportKind::Infantry, 5, {3650, 3050})})[0].right);
    CHECK_FALSE(right({Line(ReportKind::Infantry, 12, {3650, 3050})})[0].right);
    CHECK_FALSE(right({Line(ReportKind::Infantry, 3, {3050, 4050})})[0].right);

    // both groups there, a line each; the same one not twice
    const auto two = right({Line(ReportKind::Infantry, 3, {3650, 3050}), Line(ReportKind::Infantry, 2, {3650, 3050})});
    CHECK(two[0].right);
    CHECK(two[1].right);
    const auto twice = right({Line(ReportKind::Infantry, 8, objective), Line(ReportKind::Infantry, 8, objective)});
    CHECK(twice[0].right);
    CHECK_FALSE(twice[1].right);

    // the roving patrol: within 500 m of where it roves or was seen, and only as one
    CHECK(right({Line(ReportKind::Roving, 3, objective)})[0].right);
    CHECK(right({Line(ReportKind::Roving, 3, {3050, 3950})})[0].right);
    CHECK_FALSE(right({Line(ReportKind::Roving, 3, {4050, 3050})})[0].right);
    CHECK_FALSE(right({Line(ReportKind::Infantry, 3, {3050, 3550})})[0].right);
}
