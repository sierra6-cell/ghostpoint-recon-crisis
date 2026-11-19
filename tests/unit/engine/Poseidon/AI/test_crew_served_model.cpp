#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/AI/CrewServedModel.hpp>

using namespace Poseidon::CrewServed;
using Catch::Approx;

TEST_CASE("Crew served: the Carl Gustav is a loaded weapon", "[crewserved]")
{
    const LoadedWeapon* cg = FindLoaded("carlgustavlauncher");
    REQUIRE(cg != nullptr);
    CHECK(cg->reloadSpeed > 1);
    CHECK(cg->steady < 1);
    CHECK(FindLoaded("LAWLauncher") == nullptr);
    // the AT-4 Spigot derives from it in config, but is not (yet) one
    CHECK(FindLoaded("AT4Launcher") == nullptr);
}

TEST_CASE("Crew served: the loader keeps close at the gunner's right, out of the back-blast", "[crewserved]")
{
    const LoadedWeapon& cg = *FindLoaded("CarlGustavLauncher");
    const Vec2 gunner{100, 100};
    const Vec2 north{0, 1};
    const Vec2 spot = LoaderSpot(gunner, north);
    CHECK(spot.x == Approx(100.7f)); // right of north is east
    CHECK(spot.z <= 100);
    CHECK(spot.z > 99.7f);
    CHECK(Distance(spot, gunner) < cg.holdRange);
    CHECK(cg.holdRange < cg.loaderRange);
    CHECK(cg.aloneHold > 0);
    CHECK_FALSE(InBackBlast(cg, gunner, north, spot));
    CHECK(InBackBlast(cg, gunner, north, {100, 90}));        // straight behind
    CHECK(InBackBlast(cg, gunner, north, {103, 90}));        // a little off the line
    CHECK_FALSE(InBackBlast(cg, gunner, north, {110, 95}));  // well to the side
    CHECK_FALSE(InBackBlast(cg, gunner, north, {100, 60}));  // past the danger area
    CHECK_FALSE(InBackBlast(cg, gunner, north, {100, 110})); // in front
}

TEST_CASE("Crew served: the assistant is a team mate with rounds and no launcher", "[crewserved]")
{
    const Vec2 gunner{0, 0};
    std::vector<LoaderCandidate> c = {
        {1, {2, 0}, true, true, false, 3, false}, // near, other team
        {2, {6, 0}, true, true, true, 3, false},  // his team
        {3, {1, 0}, true, true, true, 0, false},  // no rounds
        {4, {1, 0}, true, true, true, 3, true},   // a second gunner
        {5, {1, 0}, false, true, true, 3, false}, // dead
        {6, {1, 0}, true, false, true, 3, false}, // in a vehicle
    };
    CHECK(PickLoader(gunner, c) == 2);
    c[1].rounds = 0; // out of rounds: the next best
    CHECK(PickLoader(gunner, c) == 1);
    c[1].rounds = 3;
    // once chosen he stays, while he qualifies
    CHECK(PickLoader(gunner, c, 1) == 1);
    c[0].alive = false;
    CHECK(PickLoader(gunner, c, 1) == 2);
    CHECK(PickLoader(gunner, {}) == -1);
}

TEST_CASE("Crew served: the M2 is set up from its receiver and tripod", "[crewserved]")
{
    const DeployedWeapon* m2 = FindDeployed("M2");
    REQUIRE(m2 != nullptr);
    int part = -1;
    CHECK(FindByPart("gr_m2tripod", &part) == m2);
    CHECK(part == 1);
    CHECK(FindByVehicle("GR_M2Medium") == m2);
    CHECK(FindByVehicle("M2StaticMG") == nullptr); // the stock gun stays the stock one
    CHECK(FindByPart("GR_M4") == nullptr);

    const std::vector<Carrier> team = {
        {1, {0, 0}, true, true, {"GR_M4", "GR_M2Tripod"}},
        {2, {5, 0}, true, true, {"GR_M4", "GR_M2Receiver"}},
        {3, {8, 0}, true, true, {"GR_M4", "GR_M2Ammo"}},
        {4, {3, 0}, true, true, {"GR_M4", "GR_M2Ammo"}},      // a nearer second ammunition bearer
        {5, {60, 0}, true, true, {"GR_M4", "GR_M2Receiver"}}, // too far
    };
    PartCarriers carriers = FindCarriers(*m2, {0, 0}, team, 1);
    CHECK(carriers.carrier == std::vector<int>{2, 1, 4});
    CHECK(CanSetUp(*m2, carriers));

    const std::vector<int> roles = AssignRoles(carriers, 1);
    CHECK(roles[static_cast<int>(Role::Gunner)] == 1);
    CHECK(roles[static_cast<int>(Role::Assistant)] == 2);
    CHECK(roles[static_cast<int>(Role::AmmoBearer)] == 4);

    // without the receiver there is no gun
    std::vector<Carrier> noReceiver = team;
    noReceiver[1].alive = false;
    noReceiver[4].alive = false;
    CHECK_FALSE(CanSetUp(*m2, FindCarriers(*m2, {0, 0}, noReceiver, 1)));
    // without the barrel bag (the barrel and the ammunition) it doesn't go up
    std::vector<Carrier> noBarrel = {team[0], team[1]};
    carriers = FindCarriers(*m2, {0, 0}, noBarrel, 1);
    CHECK(carriers.carrier[2] == -1);
    CHECK_FALSE(CanSetUp(*m2, carriers));
}

TEST_CASE("Crew served: one man carries one part", "[crewserved]")
{
    const DeployedWeapon& m2 = *FindDeployed("M2");
    // he has both receiver and tripod: he still counts for one
    const std::vector<Carrier> one = {{1, {0, 0}, true, true, {"GR_M2Receiver", "GR_M2Tripod"}}};
    CHECK_FALSE(CanSetUp(m2, FindCarriers(m2, {0, 0}, one, 1)));
}

TEST_CASE("Crew served: the team's spots round the gun", "[crewserved]")
{
    const Vec2 gun{50, 50};
    const Vec2 east{1, 0};
    const Vec2 gunner = TeamSpot(Role::Gunner, gun, east);
    CHECK(gunner.x < gun.x); // behind it
    CHECK(gunner.z == Approx(gun.z));
    const Vec2 assistant = TeamSpot(Role::Assistant, gun, east);
    CHECK(assistant.z > gun.z); // left of east is north
    CHECK(Distance(assistant, gun) < FindDeployed("M2")->assistantRange);
    const Vec2 bearer = TeamSpot(Role::AmmoBearer, gun, east);
    CHECK(bearer.x < assistant.x);
}

TEST_CASE("Crew served: setting up waits for the team, then works", "[crewserved]")
{
    const DeployedWeapon& m2 = *FindDeployed("M2");
    SetupClock clock;
    Advance(clock, 5, false);
    CHECK_FALSE(Working(clock));
    CHECK(Progress(m2, clock) == 0);
    Advance(clock, 1, true);
    CHECK(Working(clock));
    // a straggler afterwards doesn't stop the work
    Advance(clock, m2.setupTime, false);
    CHECK(Progress(m2, clock) == 1);

    SetupClock late;
    Advance(late, WalkLimit + 1, false); // nobody came: whoever is there sets it up
    CHECK(Working(late));
    Advance(late, 1, false);
    CHECK(Progress(m2, late) > 0);
}

TEST_CASE("Crew served: the TOW is set up from its traverse, tripod and sights", "[crewserved]")
{
    const DeployedWeapon* tow = FindDeployed("TOW");
    REQUIRE(tow != nullptr);
    int part = -1;
    CHECK(FindByPart("GR_TOWSight", &part) == tow);
    CHECK(part == 2);
    CHECK(FindByVehicle("GR_TOW") == tow);
    CHECK(tow->partsNeeded == 3);
    CHECK(tow->ammoAdds);       // the missiles' carrier brings his on top of the two spares
    CHECK_FALSE(FindDeployed("M2")->ammoAdds);

    std::vector<Carrier> team = {
        {1, {0, 0}, true, true, {"GR_M4", "GR_TOWTraverse"}},
        {2, {3, 0}, true, true, {"GR_M4", "GR_TOWTripod"}},
        {3, {5, 0}, true, true, {"GR_M4", "GR_TOWSight"}},
        {4, {6, 0}, true, true, {"GR_M4", "GR_TOWMissiles"}},
    };
    PartCarriers carriers = FindCarriers(*tow, {0, 0}, team, 1);
    CHECK(carriers.carrier == std::vector<int>{1, 2, 3, 4});
    CHECK(CanSetUp(*tow, carriers));
    // without the missiles' man: still (the spares)
    team.pop_back();
    carriers = FindCarriers(*tow, {0, 0}, team, 1);
    CHECK(CanSetUp(*tow, carriers));
    // without the sights: not
    team.pop_back();
    carriers = FindCarriers(*tow, {0, 0}, team, 1);
    CHECK_FALSE(CanSetUp(*tow, carriers));
}

TEST_CASE("Crew served: a mortar is set up from its tube, mount and base plate, its bearers bringing the rounds", "[crewserved]")
{
    for (const char* name : {"M252", "Podnos"})
    {
        const DeployedWeapon* mortar = FindDeployed(name);
        REQUIRE(mortar != nullptr);
        CHECK(mortar->mixedRounds);
        CHECK(mortar->partsNeeded == 3);
        CHECK_FALSE(FindDeployed("TOW")->mixedRounds);
    }
    const DeployedWeapon* m252 = FindDeployed("M252");
    CHECK(FindByVehicle("GR_M252") == m252);
    std::vector<Carrier> team = {
        {1, {0, 0}, true, true, {"GR_M4", "GR_M252Tube"}},
        {2, {3, 0}, true, true, {"GR_M4", "GR_M252Mount"}},
        {3, {5, 0}, true, true, {"GR_M4", "GR_M252BasePlate"}},
        {4, {6, 0}, true, true, {"GR_M4", "GR_M252Ammo"}},
    };
    PartCarriers carriers = FindCarriers(*m252, {0, 0}, team, 1);
    CHECK(carriers.carrier == std::vector<int>{1, 2, 3, 4});
    CHECK(CanSetUp(*m252, carriers));
    // without the second bearer: still (his rounds missing)
    team.resize(3);
    carriers = FindCarriers(*m252, {0, 0}, team, 1);
    CHECK(carriers.carrier == std::vector<int>{1, 2, 3, -1});
    CHECK(CanSetUp(*m252, carriers));
    // without the base plate: not
    team.resize(2);
    carriers = FindCarriers(*m252, {0, 0}, team, 1);
    CHECK_FALSE(CanSetUp(*m252, carriers));
}
