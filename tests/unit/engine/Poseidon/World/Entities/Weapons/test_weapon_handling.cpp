#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

using namespace Poseidon::WeaponHandling;

static WeaponTraits Rifle()
{
    WeaponTraits t;
    t.magazineAmmo = 30;
    return t;
}

TEST_CASE("Weapons are classified by weight from their config traits", "[weapons][handling]")
{
    WeaponTraits pistol;
    pistol.handGun = true;
    pistol.magazineAmmo = 8;
    CHECK(Classify(pistol) == HandlingClass::Light);

    CHECK(Classify(Rifle()) == HandlingClass::Rifle);

    WeaponTraits rifleGL = Rifle();
    rifleGL.muzzles = 2;
    CHECK(Classify(rifleGL) == HandlingClass::RifleGL);

    WeaponTraits mg = Rifle();
    mg.magazineAmmo = 100;
    CHECK(Classify(mg) == HandlingClass::Heavy);

    WeaponTraits at;
    at.launcher = true;
    at.magazineAmmo = 1;
    CHECK(Classify(at) == HandlingClass::Heavy);
}

TEST_CASE("Config handling entry overrides the inferred class", "[weapons][handling]")
{
    HandlingClass c = HandlingClass::Rifle;
    CHECK(ParseHandling("LIGHT", c));
    CHECK(c == HandlingClass::Light);
    CHECK(ParseHandling("rifleGL", c));
    CHECK(c == HandlingClass::RifleGL);
    CHECK_FALSE(ParseHandling("medium", c));
    CHECK(c == HandlingClass::RifleGL);
    CHECK_FALSE(ParseHandling(nullptr, c));
}

TEST_CASE("Floating zone and follow speed scale with weight", "[weapons][handling]")
{
    CHECK(FloatZone(HandlingClass::Light) == 0.0f);
    CHECK(FloatZone(HandlingClass::Light) < FloatZone(HandlingClass::Rifle));
    CHECK(FloatZone(HandlingClass::Rifle) < FloatZone(HandlingClass::RifleGL));
    CHECK(FloatZone(HandlingClass::RifleGL) < FloatZone(HandlingClass::Heavy));

    CHECK(InstantFollow(HandlingClass::Light));
    CHECK_FALSE(InstantFollow(HandlingClass::Rifle));
    CHECK(FollowFactor(HandlingClass::Rifle) > FollowFactor(HandlingClass::RifleGL));
    CHECK(FollowFactor(HandlingClass::RifleGL) > FollowFactor(HandlingClass::Heavy));
}

TEST_CASE("Sway grows with weight and shrinks from standing to prone", "[weapons][handling]")
{
    for (HandlingClass h : {HandlingClass::Light, HandlingClass::Rifle, HandlingClass::RifleGL, HandlingClass::Heavy})
    {
        CHECK(SwayFactor(h, Stance::Standing, false) > SwayFactor(h, Stance::Kneeling, false));
        CHECK(SwayFactor(h, Stance::Kneeling, false) > SwayFactor(h, Stance::Prone, false));
    }
    CHECK(SwayFactor(HandlingClass::Light, Stance::Standing, false) <
          SwayFactor(HandlingClass::Rifle, Stance::Standing, false));
    CHECK(SwayFactor(HandlingClass::RifleGL, Stance::Standing, false) <
          SwayFactor(HandlingClass::Heavy, Stance::Standing, false));
}

TEST_CASE("Bipods on machine guns and sniper rifles steady the weapon prone", "[weapons][handling]")
{
    WeaponTraits mg = Rifle();
    mg.magazineAmmo = 100;
    CHECK(HasBipod(mg, Classify(mg)));

    WeaponTraits sniper = Rifle();
    sniper.magazineAmmo = 5;
    sniper.minOpticsZoom = 0.07f;
    CHECK(HasBipod(sniper, Classify(sniper)));

    CHECK_FALSE(HasBipod(Rifle(), HandlingClass::Rifle));
    WeaponTraits at;
    at.launcher = true;
    CHECK_FALSE(HasBipod(at, Classify(at)));

    CHECK(SwayFactor(HandlingClass::Heavy, Stance::Prone, true) <
          SwayFactor(HandlingClass::Heavy, Stance::Prone, false) * 0.5f);
    // A bipod does nothing standing or kneeling (kneeling next to cover comes later).
    CHECK(SwayFactor(HandlingClass::Heavy, Stance::Standing, true) ==
          SwayFactor(HandlingClass::Heavy, Stance::Standing, false));
}
