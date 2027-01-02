// The wounded in the campaign (the medic system): what they cost, and back from
// the hospital.
#include <Poseidon/Game/Campaign/CampaignModel.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string>

using namespace Poseidon::Campaign;

namespace
{
using Of = MissionResult::WoundedOf;

CampaignState State()
{
    CampaignState s;
    s.world = "eden";
    s.rank = 5;
    s.manpower = 50;
    EnsureRoster(s);
    return s;
}

bool Said(const std::vector<std::string>& lines, const std::string& text)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(text) != std::string::npos; });
}
} // namespace

TEST_CASE("A wounded man costs what a lost one does", "[campaign][wounded]")
{
    MissionOffer o;
    o.lossCost = 5;
    MissionResult lost, hurt;
    lost.friendlyLost = 1;
    lost.supportLost = 1;
    hurt.wounded = {{Of::Team, -1, true, 5}, {Of::Support, -1, false, 20}};
    CHECK(LossManpower(o, hurt) == LossManpower(o, lost));
    int earned = 0, points = 0, same = 0;
    RankPointsFor(o, hurt, earned, points);
    RankPointsFor(o, MissionResult(), earned, same);
    CHECK(points == same); // (brought back: nothing off his rank)
}

TEST_CASE("The roster's wounded stay off the teams until they are back", "[campaign][wounded]")
{
    CampaignState s = State();
    const int leader = s.roster[0].id, other = s.roster[1].id, home = s.roster[2].id;
    const size_t men = s.roster.size();
    MissionOffer o;
    o.lossCost = 5;
    MissionResult r;
    r.minutes = 60;
    r.wounded = {{Of::Team, leader, true, 5}, {Of::Team, home, false, 0}, {Of::Support, -1, true, 3}};
    std::vector<std::string> lines;
    TakeWounded(s, o, r, lines);
    CHECK(s.roster.size() == men - 1);
    REQUIRE(InHospital(s, leader));
    CHECK(!InHospital(s, other));
    CHECK(Said(lines, "leads the team now"));
    CHECK(Said(lines, "going home"));
    CHECK(std::count_if(s.roster.begin(), s.roster.end(), [](const RosterEntry& e) { return e.leader; }) == 1);
    CHECK(!AssignTeam(s, leader, 1));

    // saved and loaded
    CampaignState back;
    REQUIRE(Load(Save(s), back));
    REQUIRE(back.hospital.size() == 2);
    CHECK(InHospital(back, leader)->back == InHospital(s, leader)->back);

    const int manpower = s.manpower;
    s.minutes += 4 * 24 * 60;
    lines.clear();
    ReturnWounded(s, lines);
    CHECK(s.hospital.size() == 1);
    CHECK(s.manpower == manpower + OtherSquadLossCost(5));
    CHECK(InHospital(s, leader));
    s.minutes += 2 * 24 * 60;
    ReturnWounded(s, lines);
    CHECK(s.hospital.empty());
    CHECK(s.manpower == manpower + OtherSquadLossCost(5) + 5);
    CHECK(AssignTeam(s, leader, 1));
}

TEST_CASE("The whole team in hospital: somebody still leads", "[campaign][wounded]")
{
    CampaignState s = State();
    MissionResult r;
    for (const RosterEntry& e : s.roster)
    {
        r.wounded.push_back({Of::Team, e.id, true, 10});
    }
    std::vector<std::string> lines;
    TakeWounded(s, MissionOffer(), r, lines);
    CHECK(TeamCount(s) == 1);
}
