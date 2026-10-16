#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <cmath>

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
    CHECK(Classify(at) == HandlingClass::Launcher);
}

TEST_CASE("Config handling entry overrides the inferred class", "[weapons][handling]")
{
    HandlingClass c = HandlingClass::Rifle;
    CHECK(ParseHandling("LIGHT", c));
    CHECK(c == HandlingClass::Light);
    CHECK(ParseHandling("rifleGL", c));
    CHECK(c == HandlingClass::RifleGL);
    CHECK(ParseHandling("Launcher", c));
    CHECK(c == HandlingClass::Launcher);
    CHECK(ParseHandling("rifleGL", c));
    CHECK_FALSE(ParseHandling("medium", c));
    CHECK(c == HandlingClass::RifleGL);
    CHECK(ParseHandling("Launcher", c));
    CHECK(c == HandlingClass::Launcher);
    CHECK(ParseHandling("rifleGL", c));
    CHECK_FALSE(ParseHandling(nullptr, c));
}

TEST_CASE("Floating zone and gun inertia scale with weight", "[weapons][handling]")
{
    CHECK(FloatZone(HandlingClass::Light) > 0.0f);
    CHECK(FloatZone(HandlingClass::Light) < FloatZone(HandlingClass::Rifle));
    CHECK(FloatZone(HandlingClass::Rifle) < FloatZone(HandlingClass::RifleGL));
    CHECK(FloatZone(HandlingClass::RifleGL) < FloatZone(HandlingClass::Heavy));
    CHECK(FloatZone(HandlingClass::Heavy) < FloatZone(HandlingClass::Launcher));

    CHECK(InstantFollow(HandlingClass::Light));
    CHECK_FALSE(InstantFollow(HandlingClass::Rifle));
    CHECK(FollowAcceleration(HandlingClass::Rifle) > FollowAcceleration(HandlingClass::RifleGL));
    CHECK(FollowAcceleration(HandlingClass::RifleGL) > FollowAcceleration(HandlingClass::Heavy));
    CHECK(FollowAcceleration(HandlingClass::Heavy) > FollowAcceleration(HandlingClass::Launcher));
}

// Frames until the gun settles on an aim 10 degrees away, tracking the largest overshoot.
static int FramesToSettle(HandlingClass h, float& overshoot)
{
    const float target = 0.1745f;
    const float dt = 1.0f / 60;
    float rot = 0, speed = 0;
    overshoot = 0;
    for (int frame = 1; frame <= 600; frame++)
    {
        rot += FollowStep(target, rot, speed, 16, FollowAcceleration(h), 5, dt);
        if (rot - target > overshoot)
        {
            overshoot = rot - target;
        }
        if (std::fabs(target - rot) < 1e-3f && std::fabs(speed) < 1e-2f)
        {
            return frame;
        }
    }
    return 600;
}

TEST_CASE("Heavier guns take longer to reach the aim and brake onto it", "[weapons][handling]")
{
    float overshoot;
    int rifle = FramesToSettle(HandlingClass::Rifle, overshoot);
    CHECK(overshoot < 0.001f);
    int gl = FramesToSettle(HandlingClass::RifleGL, overshoot);
    CHECK(overshoot < 0.001f);
    int mg = FramesToSettle(HandlingClass::Heavy, overshoot);
    CHECK(overshoot < 0.001f);
    int at = FramesToSettle(HandlingClass::Launcher, overshoot);
    CHECK(overshoot < 0.001f);
    CHECK(rifle < gl);
    CHECK(gl < mg);
    CHECK(mg < at);
    CHECK(at < 600);
}

TEST_CASE("Sway grows with weight and shrinks from standing to prone", "[weapons][handling]")
{
    for (HandlingClass h : {HandlingClass::Light, HandlingClass::Rifle, HandlingClass::RifleGL, HandlingClass::Heavy,
                            HandlingClass::Launcher})
    {
        CHECK(SwayFactor(h, Stance::Standing, false, false) > SwayFactor(h, Stance::Kneeling, false, false));
        CHECK(SwayFactor(h, Stance::Kneeling, false, false) > SwayFactor(h, Stance::Prone, false, false));
        // still there prone and rested, without a bipod
        CHECK(SwayFactor(h, Stance::Prone, false, false) > 0);
        CHECK(SwayFactor(h, Stance::Kneeling, false, true) == SwayFactor(h, Stance::Prone, false, false));
        CHECK(BreathSwayAmplitude(h, Stance::Prone, false, false, 0) > 0);
    }
    HandlingClass order[] = {HandlingClass::Light, HandlingClass::Rifle, HandlingClass::RifleGL, HandlingClass::Heavy,
                             HandlingClass::Launcher};
    for (int i = 1; i < 5; i++)
    {
        CHECK(SwayFactor(order[i - 1], Stance::Standing, false, false) <
              SwayFactor(order[i], Stance::Standing, false, false));
    }
    CHECK(BreathSwayAmplitude(HandlingClass::Rifle, Stance::Standing, false, false, 1) >
          BreathSwayAmplitude(HandlingClass::Rifle, Stance::Standing, false, false, 0) * 2);
}

TEST_CASE("Bipods on machine guns and sniper rifles remove sway prone or on cover", "[weapons][handling]")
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

    CHECK(SwayFactor(HandlingClass::Heavy, Stance::Prone, true, false) == 0);
    CHECK(SwayFactor(HandlingClass::Heavy, Stance::Kneeling, true, true) == 0);
    CHECK(BreathSwayAmplitude(HandlingClass::Heavy, Stance::Standing, true, true, 1) == 0);
    // A bipod does nothing standing or kneeling in the open.
    CHECK(SwayFactor(HandlingClass::Heavy, Stance::Standing, true, false) ==
          SwayFactor(HandlingClass::Heavy, Stance::Standing, false, false));
    CHECK(SwayFactor(HandlingClass::Heavy, Stance::Kneeling, true, false) ==
          SwayFactor(HandlingClass::Heavy, Stance::Kneeling, false, false));
}

TEST_CASE("The breathing cycle follows the breathing sound", "[weapons][handling]")
{
    CHECK(BreathPeriod(4.0f, 1.0f) == 4.0f);
    CHECK(BreathPeriod(4.0f, 0.5f) == 8.0f);
    CHECK(BreathPeriod(0, 1.0f) == DefaultBreathSeconds);

    float phase = 0;
    for (int i = 0; i < 300; i++)
    {
        phase = AdvanceBreathPhase(phase, 0.01f, 4.0f);
    }
    CHECK(std::fabs(phase - 0.75f) < 1e-3f);
    phase = AdvanceBreathPhase(phase, 1.0f, 4.0f);
    CHECK((phase < 1e-3f || phase > 1 - 1e-3f));

    float up, side;
    BreathOffset(0.25f, 1.0f, up, side);
    CHECK(std::fabs(up - 1.0f) < 1e-4f);
    CHECK(std::fabs(side) < 1e-4f);
    BreathOffset(0.75f, 1.0f, up, side);
    CHECK(std::fabs(up + 1.0f) < 1e-4f);
}
