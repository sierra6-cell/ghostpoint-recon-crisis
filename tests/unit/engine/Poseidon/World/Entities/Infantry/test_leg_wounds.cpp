#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Infantry/LegWounds.hpp>

using namespace Poseidon::LegWounds;

TEST_CASE("leg wounds: one bad leg limps, both crawl", "[legs]")
{
    Legs legs;
    legs.Before(0);
    legs.pending = 2.5f; // a rifle round, its side known afterwards
    legs.Settle(true);
    CHECK_FALSE(legs.BothBroken());
    CHECK(CanStand(1.0f, legs, true));
    CHECK_FALSE(CanStand(1.0f, legs, false)); // moves without limps: the stock crawl

    // the same leg again: no worse
    legs.Before(1.0f);
    legs.Hit(true, 2);
    CHECK(CanStand(1.0f, legs, true));

    legs.Before(1.0f);
    legs.Hit(false, 2);
    CHECK_FALSE(CanStand(1.0f, legs, true));
}

TEST_CASE("leg wounds: patched up starts again", "[legs]")
{
    Legs legs;
    legs.HitBoth(1);
    CHECK_FALSE(CanStand(1.0f, legs, true));
    CHECK(CanStand(0, legs, true)); // healed
    legs.Before(0);
    legs.Hit(false, 1);
    CHECK(CanStand(1.0f, legs, true));
}

TEST_CASE("leg wounds: the limp for each move on foot", "[legs]")
{
    CHECK(LimpOf("CombatWalkF") == "GRLimpCombatWalkF");
    CHECK(LimpOf("CombatRunLF") == "GRLimpCombatRunLF");
    CHECK(LimpOf("CombatSprintF") == "GRLimpCombatRunF"); // no sprinting
    CHECK(LimpOf("CrouchSprintRF") == "GRLimpCrouchRunRF");
    CHECK(LimpOf("HandGunCrouchWalkB") == "GRLimpHandGunCrouchWalkB");
    CHECK(LimpOf("WeaponStandSprintF") == "GRLimpWeaponStandRunF");
    CHECK(LimpOf("Combat").empty());
    CHECK(LimpOf("LyingCrawlF").empty());
    CHECK(LimpOf("CombatRunFToLying").empty());
    CHECK(LimpOf("CombatRunThrowGrenadeStart").empty());
    CHECK(LimpOf("GRLimpCombatWalkF").empty());
}
