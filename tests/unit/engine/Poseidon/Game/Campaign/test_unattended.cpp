#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/Unattended.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace Poseidon::Campaign;

namespace
{
// Two sites of ours by the base, one of his with men to spare behind them.
CampaignState Held()
{
    CampaignState s;
    s.seed = s.rng = 7;
    s.landed = true;
    s.baseSiteId = 1;
    s.turn = 20;
    s.manpower = 60;
    s.westAir = 0;
    s.eastAir = 0;
    const Pos at[] = {{1000, 6000}, {3000, 6000}, {3000, 9000}, {6500, 6000}};
    for (int k = 0; k < 4; k++)
    {
        Site site;
        site.id = k + 1;
        site.name = "Site" + std::to_string(k + 1);
        site.pos = at[k];
        site.kind = k == 3 ? SiteKind::Capital : SiteKind::Village;
        site.owner = k == 3 ? Side::East : Side::West;
        s.sites.push_back(site);
    }
    Unit g;
    g.id = 100;
    g.side = Side::East;
    g.kind = UnitKind::Infantry;
    g.strength = g.startStrength = 30;
    g.pos = at[3];
    g.siteId = 4;
    s.units.push_back(g);
    Unit team;
    team.id = s.playerUnitId = 101;
    team.side = Side::West;
    team.kind = UnitKind::Recon;
    team.strength = team.startStrength = 4;
    team.pos = at[0];
    s.units.push_back(team);
    s.world = "Test";
    s.nextId = 200;
    return s;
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

const Unattended* Find(const std::vector<Unattended>& plan, int id)
{
    const auto u = std::find_if(plan.begin(), plan.end(), [&](const Unattended& x) { return x.id == id; });
    return u == plan.end() ? nullptr : &*u;
}

bool Says(const std::vector<std::string>& lines, const std::string& what)
{
    return std::any_of(lines.begin(), lines.end(), [&](const std::string& l) { return l.find(what) != std::string::npos; });
}
} // namespace

TEST_CASE("Unattended: each asset goes to one urgent mission a turn", "[campaign][unattended]")
{
    CampaignState s = Held();
    const int a = Attack(s, 2, 24), b = Attack(s, 3, 24);
    const std::vector<Unattended> plan = PlanUnattended(s, nullptr);
    REQUIRE(plan.size() == 2);
    const Unattended *ua = Find(plan, a), *ub = Find(plan, b);
    REQUIRE(ua);
    REQUIRE(ub);
    CHECK(int(ua->guns) + int(ub->guns) == 1);
    CHECK(ua->teams + ub->teams <= UnattendedTeams);
    CHECK(ua->holders >= CutGarrisonHolders);

    // what goes with the player is not there for the others
    MissionOffer mine;
    mine.targetUnitId = a;
    mine.friendlySupport = 2 * FireTeam;
    mine.artillery = true;
    const std::vector<Unattended> rest = PlanUnattended(s, &mine);
    REQUIRE(rest.size() == 1);
    CHECK(rest[0].id == b);
    CHECK_FALSE(rest[0].guns);
    CHECK(rest[0].teams <= 1);

    // no manpower, no teams: a worse chance
    s.manpower = 0;
    s.positionGaps.clear();
    const std::vector<Unattended> poor = PlanUnattended(s, nullptr);
    CHECK(Find(poor, a)->teams == 0);
    CHECK(Find(poor, a)->chance + Find(poor, b)->chance < ua->chance + ub->chance);
}

TEST_CASE("Unattended: the attack decided as often as its brief says", "[campaign][unattended]")
{
    CampaignState s = Held();
    const int id = Attack(s, 2, 16);
    float chance = -1;
    for (const MissionOffer& o : Offers(s))
    {
        if (o.targetUnitId == id)
        {
            chance = o.withoutYou;
            CHECK(o.brief.find("If you go elsewhere: about ") != std::string::npos);
        }
    }
    REQUIRE(chance > 0.2f);
    REQUIRE(chance < 0.95f);
    int held = 0;
    for (uint32_t seed = 1; seed <= 400; seed++)
    {
        CampaignState t = s;
        t.rng = seed * 2654435761u;
        const int before = t.manpower;
        const std::vector<std::string> lines = EnemyTurn(t);
        CHECK((Says(lines, "held against his attack without you") || Says(lines, "fell to his attack")));
        CHECK(t.manpower < before);
        CHECK(t.unattended.empty());
        held += t.FindSite(2)->owner == Side::West ? 1 : 0;
    }
    CHECK(std::fabs(held / 400.f - chance) < 0.1f);
}

TEST_CASE("Unattended: saboteurs, his recon and crews gone after; no one to send, no chance", "[campaign][unattended]")
{
    CampaignState s = Held();
    s.westAir = 1;
    Unit scout;
    scout.id = s.nextId++;
    scout.side = Side::East;
    scout.kind = UnitKind::Scout;
    scout.strength = scout.startStrength = 4;
    scout.pos = {4000, 6000};
    scout.route = {3000, 6000};
    scout.guards = 2;
    s.units.push_back(scout);
    CHECK(PlanUnattended(s, nullptr).empty()); // (not seen: nobody knows)
    Intel i;
    i.unitId = scout.id;
    i.turn = s.turn;
    i.pos = scout.pos;
    s.intel.push_back(i);
    s.downed.push_back({s.nextId++, Side::West, {3500, 7000}, 2, 0, "Cobra"});
    const std::vector<Unattended> plan = PlanUnattended(s, nullptr);
    REQUIRE(plan.size() == 2);
    CHECK(plan[0].type == MissionType::Rescue); // (our crew first)
    CHECK(plan[0].chance > 0);
    s.manpower = 0;
    s.westAir = 0;
    for (const Unattended& u : PlanUnattended(s, nullptr))
    {
        CHECK(u.chance == 0);
        CHECK(UnattendedText(u).find("no chance") != std::string::npos);
    }
}

TEST_CASE("Enemy teams: one a turn of any kind, two turns with none after", "[campaign][unattended]")
{
    SetWoodsProbe(nullptr);
    int teams = 0, saboteurs = 0;
    for (uint32_t seed = 1; seed <= 12; seed++)
    {
        CampaignState s = Held();
        s.rng = seed * 7919u;
        s.turn = 1;
        s.mostTaken = 3;
        s.eastAir = 2;
        int last = -100, lastSab = -100;
        for (; s.turn < 40; s.turn++)
        {
            s.sites[0].owner = s.sites[1].owner = s.sites[2].owner = Side::West;
            s.eastKnows = s.turn % 2 ? std::vector<int>{1} : std::vector<int>{};
            s.saboteursStopped.clear();
            s.scoutsStopped.clear();
            s.units[0].strength = 30;
            s.minutes = int64_t(s.turn) * 1440 + 21 * 60;
            const int next = s.nextId;
            EnemyTurn(s);
            int in = 0;
            for (const Unit& u : s.units)
            {
                if (u.id >= next && (u.kind == UnitKind::Scout || u.kind == UnitKind::Spetsnaz))
                {
                    in++;
                    teams++;
                    CHECK(s.turn - last >= EnemyTeamGap);
                    last = s.turn;
                    if (u.kind == UnitKind::Spetsnaz)
                    {
                        saboteurs++;
                        CHECK(s.turn >= SpetsnazFirstTurn);
                        CHECK(s.turn - lastSab >= SpetsnazCooldown);
                        lastSab = s.turn;
                    }
                }
            }
            CHECK(in <= 1);
        }
    }
    CHECK(teams > 20);
    CHECK(saboteurs > 5);
    CHECK(saboteurs < teams);
}

TEST_CASE("Scud: as close as his word of our HQ, which he goes on with until he looks again", "[campaign][unattended]")
{
    CampaignState s = Held();
    s.mostTaken = 3;
    s.westAir = 1;
    s.hqField = true;
    s.hqPos = {1000, 5000};
    s.hqMoves = 2;
    HqSighted(s, ScudErrorSeen);
    CHECK(ScudError(s) == ScudErrorSeen);
    {
        CampaignState back;
        REQUIRE(Load(Save(s), back));
        CHECK(ScudError(back) == ScudErrorSeen);
        CHECK(back.scudAimMove == s.hqMoves);
        CHECK(back.lastTeamTurn == s.lastTeamTurn);
    }
    // seen this turn: on it
    CampaignState fresh = s;
    fresh.lastScudTurn = -100;
    const std::vector<std::string> hit = ScudStrikes(fresh);
    REQUIRE_FALSE(hit.empty());
    CHECK(Says(hit, "a Scud hit our HQ"));
    CHECK(fresh.scudAimSet); // (he is not told)
    // an old word: wide, often of no effect
    int none = 0, near = 0;
    for (uint32_t seed = 1; seed <= 60; seed++)
    {
        CampaignState old = s;
        old.rng = seed * 2654435761u;
        old.turn += 8;
        old.lastScudTurn = -100;
        const int before = old.manpower;
        const std::vector<std::string> lines = ScudStrikes(old);
        none += Says(lines, "no harm done") && old.manpower == before ? 1 : 0;
        near += Says(lines, "just short of our HQ") ? 1 : 0;
        CHECK(old.scudAimSet);
    }
    CHECK(none > 20);
    CHECK(near > 2);
    // the HQ gone from there: the same place again
    CampaignState gone = s;
    gone.hqPos = {3500, 3000};
    gone.hqMoves++;
    gone.lastScudTurn = -100;
    CHECK(Says(ScudStrikes(gone), "It has moved since"));
    CHECK(gone.scudAimSet);
    gone.turn += ScudCooldown;
    CHECK(Says(ScudStrikes(gone), "It has moved since"));
    // ... until a patrol of his walks by the empty field
    Unit scout;
    scout.id = gone.nextId++;
    scout.side = Side::East;
    scout.kind = UnitKind::Scout;
    scout.strength = scout.startStrength = 4;
    scout.pos = {2000, 5000};
    scout.route = {1000, 5000};
    scout.guards = 1;
    gone.units.push_back(scout);
    ScoutPatrols(gone);
    CHECK_FALSE(gone.scudAimSet);
}
