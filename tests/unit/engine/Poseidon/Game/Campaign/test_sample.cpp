// The sample mission: a campaign set up for one assault on a town.
#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Game/Campaign/Sample.hpp>

using namespace Poseidon::Campaign;

namespace
{
std::vector<SiteSeed> Island()
{
    return {{"Capital", SiteKind::Capital, {9000, 9000}}, {"Town", SiteKind::City, {4000, 4000}, true, 900},
            {"West", SiteKind::Village, {2500, 4000}, true, 300}, {"South", SiteKind::Village, {2400, 2600}, true, 300},
            {"Hill", SiteKind::Hill, {1500, 3900}}, {"East", SiteKind::Village, {5600, 4500}},
            {"Castle", SiteKind::Village, {7000, 4000}, true, 500, FeatureHospital}, {"Alone", SiteKind::Village, {500, 9500}}};
}
CampaignState Made(int garrison = 12)
{
    CampaignState s = Generate("Test", Island(), 7, {});
    const std::vector<int> towns = SampleTowns(s);
    REQUIRE_FALSE(towns.empty());
    REQUIRE(PrepareSample(s, towns[0], garrison));
    return s;
}
} // namespace

TEST_CASE("The sample mission is played at a town with a base in reach", "[campaign][sample]")
{
    const CampaignState s = Generate("Test", Island(), 7, {});
    const std::vector<int> towns = SampleTowns(s);
    REQUIRE_FALSE(towns.empty());
    CHECK(s.FindSite(towns[0])->name == "Town");
    for (int id : towns)
    {
        CHECK(s.FindSite(id)->name != "Capital");
        CHECK(s.FindSite(id)->name != "Castle"); // (a strategic point)
        CHECK(s.FindSite(id)->name != "Hill");
        CHECK(s.FindSite(id)->name != "Alone"); // (nothing near it)
    }
}

TEST_CASE("The sample mission offers the assault on its town and nothing else", "[campaign][sample]")
{
    for (int garrison : SampleGarrisons)
    {
        CampaignState s = Made(garrison);
        std::vector<MissionOffer> offers = Offers(s);
        KeepSampleOffer(s, offers);
        REQUIRE(offers.size() == 1);
        CHECK(offers[0].type == MissionType::Assault);
        CHECK(offers[0].siteId == SampleTown(s));
        CHECK(offers[0].title == "Assault Town");
        CHECK(s.GarrisonOf(SampleTown(s))->strength == garrison);
        const int hour = ClockAt(s, offers[0].start).hour;
        CHECK(hour >= 7);
        CHECK(hour <= 16);
        if (garrison >= 12)
        {
            CHECK(offers[0].friendlySupport == 8);
            CHECK(offers[0].m2Available);
        }
    }
}

TEST_CASE("The sample mission has a full roster, the top rank and the whole armory", "[campaign][sample]")
{
    const CampaignState s = Made();
    CHECK(s.landed);
    CHECK(s.rank == RankCount - 1);
    CHECK(TeamCount(s) == MaxTeam(s.rank));
    CHECK(s.roster.size() > size_t(TeamCount(s)));
    bool medicOut = false;
    for (const RosterEntry& r : s.roster)
    {
        medicOut = medicOut || (r.kit == "Medic" && r.team > 0);
    }
    CHECK(medicOut);
    CHECK(KitAllowed(s, "Medic"));
    CHECK(KitAllowed(s, "Engineer"));
    for (const ArmoryItem& item : Armory())
    {
        CHECK(Unlocked(s, item.id));
    }
    CHECK(s.FindSite(s.baseSiteId)->owner == Side::West);
    CHECK(s.GarrisonOf(s.baseSiteId)->side == Side::West);
}

TEST_CASE("The sample mission is the same after its save is read, and can be changed", "[campaign][sample]")
{
    const CampaignState s = Made();
    CampaignState again;
    REQUIRE(Load(Save(s), again));
    CHECK(SampleTown(again) == SampleTown(s));
    SetSampleGarrison(again, 24);
    std::vector<MissionOffer> offers = Offers(again);
    KeepSampleOffer(again, offers);
    REQUIRE(offers.size() == 1);
    CHECK(again.FindIntel(again.GarrisonOf(SampleTown(again))->id)->high == 25);
}

TEST_CASE("The sample mission is won and lost like any assault", "[campaign][sample]")
{
    CampaignState s = Made();
    std::vector<MissionOffer> offers = Offers(s);
    KeepSampleOffer(s, offers);
    REQUIRE(offers.size() == 1);
    MissionResult r;
    r.objectiveDone = true;
    const int town = SampleTown(s);
    CHECK_FALSE(Apply(s, offers[0], r).empty());
    CHECK(s.FindSite(town)->owner == Side::West);
}
