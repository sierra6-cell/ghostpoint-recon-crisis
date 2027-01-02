#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/BipodPart.hpp>
#include <Poseidon/World/Entities/Weapons/ReticleLight.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponHandling.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

using namespace Poseidon::WeaponHandling;
namespace BipodPart = Poseidon::BipodPart;
namespace ReticleLight = Poseidon::ReticleLight;

static WeaponTraits Rifle()
{
    WeaponTraits t;
    t.magazineAmmo = 30;
    return t;
}

static constexpr HandlingClass ClassesByWeight[] = {HandlingClass::Light,         HandlingClass::Rifle,
                                             HandlingClass::RifleAttached, HandlingClass::LightLauncher,
                                             HandlingClass::MachineGun,    HandlingClass::Launcher};
static constexpr int NumClasses = 6;

TEST_CASE("Weapons are classified by weight from their config traits", "[weapons][handling]")
{
    WeaponTraits pistol;
    pistol.handGun = true;
    pistol.magazineAmmo = 8;
    CHECK(Classify(pistol) == HandlingClass::Light);

    CHECK(Classify(Rifle()) == HandlingClass::Rifle);

    WeaponTraits rifleGL = Rifle();
    rifleGL.muzzles = 2;
    CHECK(Classify(rifleGL) == HandlingClass::RifleAttached);

    WeaponTraits sniper = Rifle();
    sniper.magazineAmmo = 5;
    sniper.minOpticsZoom = 0.07f;
    CHECK(Classify(sniper) == HandlingClass::RifleAttached);

    WeaponTraits mg = Rifle();
    mg.magazineAmmo = 100;
    CHECK(Classify(mg) == HandlingClass::MachineGun);

    WeaponTraits law;
    law.launcher = true;
    law.magazineAmmo = 1;
    law.magazineSlots = 2;
    CHECK(Classify(law) == HandlingClass::LightLauncher);

    WeaponTraits at;
    at.launcher = true;
    at.magazineAmmo = 1;
    at.magazineSlots = 6;
    CHECK(Classify(at) == HandlingClass::Launcher);
}

TEST_CASE("Config handling entry overrides the inferred class", "[weapons][handling]")
{
    HandlingClass c = HandlingClass::Rifle;
    CHECK(ParseHandling("LIGHT", c));
    CHECK(c == HandlingClass::Light);
    CHECK(ParseHandling("rifleGL", c));
    CHECK(c == HandlingClass::RifleAttached);
    CHECK(ParseHandling("heavy", c));
    CHECK(c == HandlingClass::MachineGun);
    CHECK(ParseHandling("launcher", c));
    CHECK(c == HandlingClass::Launcher);
    CHECK_FALSE(ParseHandling("medium", c));
    CHECK(c == HandlingClass::Launcher);
    CHECK_FALSE(ParseHandling(nullptr, c));
}

TEST_CASE("Floating zone scales with weight", "[weapons][handling]")
{
    CHECK(FloatZone(HandlingClass::Light) == 0.0f);
    CHECK(FloatZone(HandlingClass::Light) < FloatZone(HandlingClass::Rifle));
    CHECK(FloatZone(HandlingClass::Rifle) < FloatZone(HandlingClass::RifleAttached));
    CHECK(FloatZone(HandlingClass::RifleAttached) < FloatZone(HandlingClass::MachineGun));
}

// Seconds for the gun to settle within 1 mrad of a still aim `distance` radians away.
static float SettleTime(HandlingClass handling, float distance)
{
    float pos = 0, speed = 0;
    const float dt = 1.0f / 60;
    for (int frame = 1; frame < 600; frame++)
    {
        StepFollow(pos, speed, distance, 0, Follow(handling), dt);
        if (std::fabs(distance - pos) < 1e-3f && std::fabs(speed) < 0.05f)
        {
            return frame * dt;
        }
    }
    return 1e10f;
}

TEST_CASE("Heavier weapons take longer to get moving and to settle on the aim", "[weapons][handling]")
{
    CHECK(InstantFollow(HandlingClass::Light));
    for (int i = 1; i < NumClasses; i++)
    {
        CHECK_FALSE(InstantFollow(ClassesByWeight[i]));
    }
    for (int i = 1; i < NumClasses - 1; i++)
    {
        CHECK(Follow(ClassesByWeight[i]).accel > Follow(ClassesByWeight[i + 1]).accel);
        CHECK(SettleTime(ClassesByWeight[i], 0.5f) < SettleTime(ClassesByWeight[i + 1], 0.5f));
        CHECK(SettleTime(ClassesByWeight[i], 0.05f) < SettleTime(ClassesByWeight[i + 1], 0.05f));
    }
    // a big swing with a heavy launcher is slow but finishes within two and a half seconds
    CHECK(SettleTime(HandlingClass::Launcher, 0.5f) < 2.5f);
}

TEST_CASE("The gun is behind the aim about half as long as its row alone has it", "[weapons][handling]")
{
    // the aim swung 30 degrees in a quarter of a second: how long after it the gun is there
    const auto late = [](const FollowLimits& limits)
    {
        const float dt = 1.0f / 120, whole = 30 * 3.14159265f / 180;
        float pos = 0, speed = 0, aimSpeed = 0, last = 0, done = 0;
        for (int i = 1; i < 600; i++)
        {
            const float x = std::min(i * dt / 0.25f, 1.0f), aim = whole * x * x * (3 - 2 * x);
            aimSpeed += ((aim - last) / dt - aimSpeed) * std::min(dt * 20, 1.0f);
            last = aim;
            StepFollow(pos, speed, aim, aimSpeed, limits, dt);
            done = std::fabs(aim - pos) > 0.005f ? i * dt : done;
        }
        return done - 0.25f;
    };
    for (const HandlingClass handling : {HandlingClass::Rifle, HandlingClass::MachineGun, HandlingClass::Launcher})
    {
        const ClassTuning row = Params(handling);
        const float was = late({row.accel, row.maxSpeed, row.accelRampDeg * 3.14159265f / 180}), is = late(Follow(row));
        INFO(HandlingClassName(handling) << ' ' << was << " s, now " << is);
        CHECK(is < 0.65f * was);
        CHECK(is > 0.3f * was);
    }
}

TEST_CASE("A weapon balanced further back, or with a foregrip, turns quicker", "[weapons][handling]")
{
    CHECK(Quickness(UsualBalance, false) == Catch::Approx(1));
    CHECK(Quickness(0, false) > Quickness(0.15f, false));
    CHECK(Quickness(0.15f, false) > Quickness(0.24f, false));
    CHECK(Quickness(0.15f, true) > Quickness(0.15f, false));
    const ClassTuning plain = ForWeapon(HandlingClass::Rifle, nullptr, 4);
    const ClassTuning back = ForWeapon(HandlingClass::Rifle, nullptr, 4, Quickness(0, false));
    CHECK(Follow(back).accel > Follow(plain).accel);
    CHECK(Follow(back).maxSpeed > Follow(plain).maxSpeed);
    // (its breathing sway is its weight's alone)
    CHECK(back.breathRested == plain.breathRested);
}

TEST_CASE("A heavy weapon kicks up less and aside more, a foregrip only less", "[weapons][handling]")
{
    const Kick rifle = KickOf(4, false), gun = KickOf(11.4f, false), gripped = KickOf(4, true);
    CHECK(rifle.up == Catch::Approx(1));
    CHECK(rifle.aside == Catch::Approx(0).margin(1e-5));
    CHECK(rifle.seen == Catch::Approx(1));
    CHECK(gun.up < 0.65f);
    CHECK(gun.up + gun.aside == Catch::Approx(1));
    CHECK(gun.seen < 0.4f);
    CHECK(KickOf(30, false).up == Catch::Approx(KickLeast));
    // (inversely as the weight, 12-31: a 3 kg carbine a third more than a 4 kg rifle, a pistol at most)
    CHECK(KickOf(3, false).up == Catch::Approx(4.0f / 3));
    CHECK(KickOf(1, false).up == Catch::Approx(KickMost));
    CHECK(gripped.up < rifle.up);
    CHECK(gripped.aside == rifle.aside);
    const AimShift a = RecoilShift(1, 0.9f), b = RecoilShift(1, 0.9f, gun), c = RecoilShift(1, 0.9f, gripped);
    CHECK(b.elevation < a.elevation);
    CHECK(b.turn > a.turn);
    CHECK(c.elevation < a.elevation);
    CHECK(c.turn == Catch::Approx(a.turn));
}

TEST_CASE("The gun settles without overshooting", "[weapons][handling]")
{
    for (int i = 1; i < NumClasses; i++)
    {
        float pos = 0, speed = 0, maxPos = 0;
        for (int frame = 0; frame < 240; frame++)
        {
            StepFollow(pos, speed, 0.3f, 0, Follow(ClassesByWeight[i]), 1.0f / 60);
            maxPos = std::max(maxPos, pos);
        }
        CHECK(pos == Catch::Approx(0.3f).margin(1e-3));
        CHECK(maxPos <= 0.3f);
    }
}

TEST_CASE("A steadily moving aim is matched in speed once the gun catches up", "[weapons][handling]")
{
    float pos = 0, speed = 0, aim = 0;
    const float aimSpeed = 1.0f, dt = 1.0f / 60;
    for (int frame = 0; frame < 180; frame++)
    {
        aim += aimSpeed * dt;
        StepFollow(pos, speed, aim, aimSpeed, Follow(HandlingClass::MachineGun), dt);
    }
    CHECK(speed == Catch::Approx(aimSpeed).margin(0.05));
    CHECK(aim - pos < 0.02f);
}

TEST_CASE("Random sway grows with weight and shrinks from standing to prone", "[weapons][handling]")
{
    for (HandlingClass h : ClassesByWeight)
    {
        CHECK(SwayFactor(h, Stance::Standing, false) > SwayFactor(h, Stance::Kneeling, false));
        CHECK(SwayFactor(h, Stance::Kneeling, false) > SwayFactor(h, Stance::Prone, false));
        CHECK(SwayFactor(h, Stance::Prone, false) > 0);
    }
    for (int i = 0; i < NumClasses - 1; i++)
    {
        CHECK(SwayFactor(ClassesByWeight[i], Stance::Standing, false) < SwayFactor(ClassesByWeight[i + 1], Stance::Standing, false));
    }
}

static float BreathAmplitude(HandlingClass h, Stance stance, bool bipod, bool cover, float winded)
{
    // phase 0.25 is the top of the breath
    return BreathingSway(h, stance, bipod, cover, winded, 0.25f).elevation;
}

TEST_CASE("Breathing sway is biggest standing, scales with weight and never stops", "[weapons][handling]")
{
    for (int i = 1; i < NumClasses; i++)
    {
        HandlingClass h = ClassesByWeight[i];
        float standing = BreathAmplitude(h, Stance::Standing, false, false, 0);
        float kneeling = BreathAmplitude(h, Stance::Kneeling, false, false, 0);
        float prone = BreathAmplitude(h, Stance::Prone, false, false, 0);
        CHECK(standing > kneeling);
        CHECK(kneeling > prone);
        CHECK(prone > 0);
        // resting on cover is as steady as prone
        CHECK(BreathAmplitude(h, Stance::Kneeling, false, true, 0) == Catch::Approx(prone));
        // winded after a sprint
        CHECK(BreathAmplitude(h, Stance::Standing, false, false, 1) > standing * 2.5f);
    }
    for (int i = 0; i < NumClasses - 1; i++)
    {
        CHECK(BreathAmplitude(ClassesByWeight[i], Stance::Standing, false, false, 0) <
              BreathAmplitude(ClassesByWeight[i + 1], Stance::Standing, false, false, 0));
        CHECK(BreathAmplitude(ClassesByWeight[i], Stance::Standing, false, false, 1) <
              BreathAmplitude(ClassesByWeight[i + 1], Stance::Standing, false, false, 1));
    }
    // a machine gun standing sways well over twice as much as a rifle
    CHECK(BreathAmplitude(HandlingClass::MachineGun, Stance::Standing, false, false, 0) >
          2 * BreathAmplitude(HandlingClass::Rifle, Stance::Standing, false, false, 0));
}

TEST_CASE("Pistols and SMGs only sway when winded", "[weapons][handling]")
{
    for (Stance s : {Stance::Standing, Stance::Kneeling, Stance::Prone})
    {
        CHECK(BreathAmplitude(HandlingClass::Light, s, false, false, 0) == 0);
        CHECK(BreathAmplitude(HandlingClass::Light, s, false, false, 0.5f) > 0);
    }
    CHECK(RestingJitter(HandlingClass::Light) == 0);
    CHECK(RestingJitter(HandlingClass::Rifle) > 0);

    WeaponTraits smg = Rifle();
    smg.initSpeed = 400;
    CHECK(Classify(smg) == HandlingClass::Light);
    WeaponTraits rifle = Rifle();
    rifle.initSpeed = 900;
    CHECK(Classify(rifle) == HandlingClass::Rifle);
}

TEST_CASE("Bipods remove sway only when prone or resting on cover", "[weapons][handling]")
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

    const HandlingClass h = HandlingClass::MachineGun;
    CHECK(SwayFactor(h, Stance::Prone, true) == 0);
    CHECK(SwayFactor(h, Stance::Kneeling, true, true) == 0);
    CHECK(BreathAmplitude(h, Stance::Prone, true, false, 1) == 0);
    CHECK(BreathAmplitude(h, Stance::Standing, true, true, 1) == 0);
    // bipod not resting on anything: no help
    CHECK(SwayFactor(h, Stance::Standing, true) == SwayFactor(h, Stance::Standing, false));
    CHECK(BreathAmplitude(h, Stance::Kneeling, true, false, 0) ==
          BreathAmplitude(h, Stance::Kneeling, false, false, 0));
}

TEST_CASE("Sway keeps time with the breathing sound", "[weapons][handling]")
{
    // slow and calm at rest, panting in time with the breathing loop when winded
    CHECK(BreathPeriod(1.16f, 1.0f, 0) > 4.0f);
    CHECK(BreathPeriod(1.16f, 1.0f, 1) == Catch::Approx(1.16f));
    CHECK(BreathPeriod(1.16f, 1.0f, 0.25f) < BreathPeriod(1.16f, 1.0f, 0));
    CHECK(BreathPeriod(1.16f, 1.0f, 0.25f) > BreathPeriod(1.16f, 1.0f, 1));
    CHECK(BreathPeriod(0, 1.0f, 1) > 0);

    SwayOffset start = BreathingSway(HandlingClass::Rifle, Stance::Standing, false, false, 0.5f, 0);
    SwayOffset end = BreathingSway(HandlingClass::Rifle, Stance::Standing, false, false, 0.5f, 1);
    CHECK(start.elevation == Catch::Approx(end.elevation).margin(1e-6));
    CHECK(start.turn == Catch::Approx(end.turn).margin(1e-6));
}

TEST_CASE("Being winded lasts longer than tiredness", "[weapons][handling]")
{
    // straight up with tiredness
    CHECK(UpdateWinded(0.2f, 0.8f, 0, 0.1f) == 0.8f);

    // then recovers more slowly
    float tired = 1, winded = 1;
    const float recovery = 0.05f, dt = 0.1f;
    int tiredSteps = 0, windedSteps = 0;
    for (int i = 0; i < 2000 && winded > 0; i++)
    {
        tired = std::max(0.0f, tired - recovery * dt);
        winded = UpdateWinded(winded, tired, recovery, dt);
        tiredSteps += tired > 0;
        windedSteps += winded > 0;
        CHECK(winded >= tired);
    }
    CHECK(windedSteps > tiredSteps * 2);
}

TEST_CASE("A short sprint already makes sway clearly bigger", "[weapons][handling]")
{
    float rested = BreathingSway(HandlingClass::Rifle, Stance::Standing, false, false, 0, 0.25f).elevation;
    float shortSprint = BreathingSway(HandlingClass::Rifle, Stance::Standing, false, false, 0.25f, 0.25f).elevation;
    CHECK(shortSprint > rested * 2);
}

TEST_CASE("Bipods soak up recoil only when resting", "[weapons][handling]")
{
    CHECK(RecoilFactor(HandlingClass::MachineGun, true, Stance::Prone, false) < 0.2f);
    CHECK(RecoilFactor(HandlingClass::MachineGun, true, Stance::Kneeling, true) < 0.5f);
    CHECK(RecoilFactor(HandlingClass::MachineGun, true, Stance::Standing, false) == 1.0f);
    // without a resting bipod the stance sets it: less recoil kneeling and prone
    CHECK(RecoilFactor(HandlingClass::MachineGun, false, Stance::Prone, false) < 1.0f);
    CHECK(RecoilFactor(HandlingClass::MachineGun, false, Stance::Kneeling, false) >
          RecoilFactor(HandlingClass::MachineGun, false, Stance::Prone, false));
    CHECK(RecoilFactor(HandlingClass::MachineGun, false, Stance::Standing, false) == 1.0f);
}

TEST_CASE("A quick flick and stop settles without wobbling", "[weapons][handling]")
{
    // aim swings 0.3 rad in 0.1 s and stops; the gun must not swing back and forth
    for (int i = 1; i < NumClasses; i++)
    {
        float pos = 0, speed = 0, aim = 0, aimSpeed = 0, maxPos = 0;
        const float dt = 1.0f / 60;
        int reversals = 0;
        float lastSpeed = 0;
        for (int frame = 0; frame < 300; frame++)
        {
            float newAim = frame < 6 ? aim + 0.05f : aim;
            // smoothed like Man::MoveWeapons
            aimSpeed += ((newAim - aim) / dt - aimSpeed) * std::min(dt * 20, 1.0f);
            aim = newAim;
            StepFollow(pos, speed, aim, aimSpeed, Follow(ClassesByWeight[i]), dt);
            maxPos = std::max(maxPos, pos);
            if (speed * lastSpeed < 0 && std::fabs(speed) > 0.01f)
            {
                reversals++;
            }
            lastSpeed = speed;
        }
        CHECK(reversals == 0);
        CHECK(maxPos <= 0.3f + 1e-6f); // stops on the aim, not past it
        CHECK(pos == Catch::Approx(0.3f).margin(1e-3));
    }
}

TEST_CASE("Infantry machine guns fire a wider cone", "[weapons][handling]")
{
    CHECK(Dispersion(HandlingClass::MachineGun, 0.0007f) > 0.0007f);
    CHECK(Dispersion(HandlingClass::MachineGun, 0.0007f) == Catch::Approx(0.00125f));
    CHECK(Dispersion(HandlingClass::Rifle, 0.0007f) == 0.0007f);
}

// Restores the built-in tuning when a test is done with it.
struct TuningGuard
{
    ~TuningGuard() { CurrentTuning() = DefaultTuning(); }
};

TEST_CASE("Tuning changes apply immediately", "[weapons][handling][tuning]")
{
    TuningGuard guard;
    Tuning& tuning = CurrentTuning();
    ClassTuning& rifle = tuning.classes[static_cast<int>(HandlingClass::Rifle)];

    rifle.recoil[static_cast<int>(Stance::Kneeling)] = 0.5f;
    CHECK(RecoilFactor(HandlingClass::Rifle, false, Stance::Kneeling, false) == 0.5f);
    CHECK(RecoilFactor(HandlingClass::Rifle, false, Stance::Standing, false) == 1.0f);

    rifle.spread = 2;
    CHECK(Dispersion(HandlingClass::Rifle, 0.001f) == Catch::Approx(0.002f));

    rifle.accel = 0;
    CHECK(InstantFollow(HandlingClass::Rifle));

    tuning.swayStance[static_cast<int>(Stance::Kneeling)] = 0;
    CHECK(SwayFactor(HandlingClass::Rifle, Stance::Kneeling, false) == 0);
}

TEST_CASE("A weapon can have its own tuning row", "[weapons][handling][tuning]")
{
    TuningGuard guard;
    CHECK(FindOverride("M60") == nullptr);
    CHECK(&Params(HandlingClass::MachineGun, "M60") == &Params(HandlingClass::MachineGun));

    ClassTuning* m60 = AddOverride("M60", HandlingClass::MachineGun);
    REQUIRE(m60 != nullptr);
    CHECK(m60->accel == Params(HandlingClass::MachineGun).accel);
    m60->accel = 0.5f;
    CHECK(Follow(Params(HandlingClass::MachineGun, "m60")).accel == Catch::Approx(0.5f * QuickerAccel));
    CHECK(Follow(Params(HandlingClass::MachineGun, "PK")).accel == Follow(HandlingClass::MachineGun).accel);

    RemoveOverride("M60");
    CHECK(FindOverride("M60") == nullptr);
}

TEST_CASE("Tuning saves and loads", "[weapons][handling][tuning]")
{
    TuningGuard guard;
    const char* path = "temp_weapon_tuning.cfg";
    Tuning changed = DefaultTuning();
    changed.classes[static_cast<int>(HandlingClass::Launcher)].recoil[2] = 0.25f;
    changed.breathAmplitude = 0.004f;
    changed.windedRecovery = 0.1f;
    CurrentTuning() = changed;
    ClassTuning* own = AddOverride("CarlGustav", HandlingClass::Launcher);
    REQUIRE(own != nullptr);
    own->maxSpeed = 0.75f;
    REQUIRE(SaveTuning(path, CurrentTuning()));

    Tuning loaded = DefaultTuning();
    REQUIRE(LoadTuning(path, loaded));
    std::remove(path);
    CHECK(loaded.classes[static_cast<int>(HandlingClass::Launcher)].recoil[2] == 0.25f);
    CHECK(loaded.breathAmplitude == Catch::Approx(0.004f));
    CHECK(loaded.windedRecovery == Catch::Approx(0.1f));
    REQUIRE(loaded.weaponCount == 1);
    CHECK(std::string(loaded.weapons[0].name) == "CarlGustav");
    CHECK(loaded.weapons[0].params.maxSpeed == 0.75f);
    CHECK(loaded.weapons[0].params.accel == Params(HandlingClass::Launcher).accel);
    CHECK(LoadTuning("does_not_exist.cfg", loaded) == false);
}

TEST_CASE("A tuning file may list only what it changes", "[weapons][handling][tuning]")
{
    const char* path = "temp_weapon_tuning_partial.cfg";
    std::FILE* file = std::fopen(path, "w");
    REQUIRE(file != nullptr);
    std::fputs("# comment\nmachineGun.recoilProne = 0.5  # trailing\nrifle.nonsense = 3\nbogus line\n"
               "global.swayKneeling = 0.6\n",
               file);
    std::fclose(file);
    Tuning loaded = DefaultTuning();
    loaded.classes[0].sway = 99; // reset by the load
    REQUIRE(LoadTuning(path, loaded));
    std::remove(path);
    CHECK(loaded.classes[static_cast<int>(HandlingClass::MachineGun)].recoil[2] == 0.5f);
    CHECK(loaded.swayStance[1] == 0.6f);
    CHECK(loaded.classes[0].sway == DefaultTuning().classes[0].sway);
    CHECK(loaded.classes[static_cast<int>(HandlingClass::Rifle)].accel ==
          DefaultTuning().classes[static_cast<int>(HandlingClass::Rifle)].accel);
}

TEST_CASE("Moving adds recoil and every shot leaves the aim a little off", "[weapons][handling]")
{
    CHECK(MovingRecoil(0) == Catch::Approx(1));
    CHECK(MovingRecoil(100) == Catch::Approx(DefaultTuning().recoilMoving));
    CHECK(MovingRecoil(2) > 1);
    CHECK(MovingRecoil(2) < MovingRecoil(4));

    // the aim is left higher, to the left or right, more with more recoil
    AimShift left = RecoilShift(1, 0.0f);
    AimShift right = RecoilShift(1, 0.99f);
    CHECK(left.elevation > 0);
    CHECK(left.turn < 0);
    CHECK(right.turn > 0);
    CHECK(RecoilShift(2, 0.0f).elevation == Catch::Approx(2 * left.elevation));
    CHECK(RecoilShift(0, 0.5f).elevation == 0);
}

TEST_CASE("Rounds fired from under the sights meet the line of sight at the zero", "[weapons][handling]")
{
    CHECK(ZeroRange(900) == 300);
    CHECK(ZeroRange(400) == 100);
    CHECK(ZeroRange(300) == 25);

    // muzzle 8 cm under the eye, sighting level along +z; a 900 m/s round with
    // the engine's bullet drag and gravity
    const float muzzle[3] = {0, -0.08f, 0.6f}, eye[3] = {0, 0, 0}, sight[3] = {0, 0, 1};
    const float v = 900, drag = -0.0005f;
    float dir[3];
    ZeroedDirection(muzzle, eye, sight, 300, v, drag, 1, dir);
    CHECK(dir[1] > 0);                              // fired a little up
    CHECK(std::fabs(dir[0]) < 1e-6f);               // not aside
    // fly it the same way and find it on the line of sight at 300 m
    float p[3] = {muzzle[0], muzzle[1], muzzle[2]}, s[3] = {dir[0] * v, dir[1] * v, dir[2] * v};
    float heightAt100 = 0;
    while (p[2] < 300)
    {
        const float speed = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        const float dt = 0.0005f;
        float a[3] = {s[0] * speed * drag, s[1] * speed * drag - 9.81f, s[2] * speed * drag};
        const float before = p[2];
        for (int k = 0; k < 3; k++)
        {
            p[k] += s[k] * dt;
            s[k] += a[k] * dt;
        }
        if (before < 100 && p[2] >= 100)
        {
            heightAt100 = p[1];
        }
    }
    CHECK(std::fabs(p[1]) < 0.02f); // on the line at the zero, within 2 cm
    CHECK(heightAt100 > 0);         // above it on the way (crossed it near the muzzle)
}

TEST_CASE("A gun on a swaying aim stays on it, whatever its weight", "[weapons][handling]")
{
    // standing still, the breathing sway alone, frames of uneven length: the gun
    // used to drop off the aim and snap back onto it
    for (const HandlingClass handling : {HandlingClass::Rifle, HandlingClass::RifleAttached, HandlingClass::LightLauncher,
                                         HandlingClass::MachineGun, HandlingClass::Launcher})
    {
        for (const int fps : {40, 60, 90, 144})
        {
            float pos = 0, speed = 0, aimSpeed = 0, last = 0, phase = 0, most = 0;
            for (int i = 0; i < fps * 20; i++)
            {
                const float dt = (1 + 0.2f * std::sin(i * 2.3f)) / fps;
                phase = std::fmod(phase + dt / 4.5f, 1.0f);
                const float aim = BreathingSway(handling, Stance::Standing, false, false, 0, phase).elevation;
                aimSpeed += ((aim - last) / dt - aimSpeed) * std::min(dt * 20, 1.0f);
                last = aim;
                StepFollow(pos, speed, aim, aimSpeed, Follow(handling), dt);
                if (i > 2 * fps) // (the heaviest takes over a second to catch it first)
                    most = std::max(most, std::fabs(aim - pos));
            }
            INFO(HandlingClassName(handling) << " at " << fps);
            CHECK(most < 1e-5f);
        }
    }
}

TEST_CASE("The mouse's uneven steps are let out evenly, none lost", "[weapons]")
{
    float left = 0, out = 0, in = 0, least = 1, most = 0;
    for (int i = 0; i < 200; i++)
    {
        const float moved = i % 4 == 3 ? 0.03f : 0.02f;
        in += moved;
        const float step = Poseidon::WeaponHandling::EaseMouse(left, moved, 1 / 60.0f);
        out += step;
        if (i > 50)
        {
            least = std::min(least, step);
            most = std::max(most, step);
        }
    }
    CHECK(most - least < 0.005f); // (from 0.01)
    for (int i = 0; i < 60; i++)
    {
        out += Poseidon::WeaponHandling::EaseMouse(left, 0, 1 / 60.0f);
    }
    CHECK(std::fabs(out - in) < 1e-4f);
    CHECK(left == 0);
    left = 0.5f;
    CHECK(Poseidon::WeaponHandling::EaseMouse(left, 0.1f, -1) == 0.6f);
    CHECK(left == 0);
}

TEST_CASE("A weapon's weight sets its inertia and breathing sway", "[weapons][handling][weight]")
{
    TuningGuard guard;
    // a typical one of each class as its class's row
    const ClassTuning rifle = ForWeapon(HandlingClass::Rifle, nullptr, RifleKg);
    CHECK(rifle.accel == Catch::Approx(Params(HandlingClass::Rifle).accel));
    CHECK(rifle.breathRested == Catch::Approx(Params(HandlingClass::Rifle).breathRested));
    CHECK(ForWeapon(HandlingClass::MachineGun, nullptr, MachineGunKg).accel ==
          Catch::Approx(Params(HandlingClass::MachineGun).accel));
    // the rest of the row its class's
    CHECK(rifle.recoil[0] == Params(HandlingClass::Rifle).recoil[0]);
    CHECK(rifle.floatZoneDeg == Params(HandlingClass::Rifle).floatZoneDeg);

    // each attachment makes it slower to turn and sway more
    float accel = 1e9f, breath = -1;
    for (const float kg : {3.4f, 4.0f, 5.4f, 7.1f, 12.0f, 15.5f})
    {
        const ClassTuning t = ForWeapon(HandlingClass::Rifle, nullptr, kg);
        CHECK(t.accel < accel);
        CHECK(t.breathRested > breath);
        accel = t.accel, breath = t.breathRested;
    }
    // a pistol and a bare SMG quick and still
    CHECK(ForWeapon(HandlingClass::Light, nullptr, 1.1f).breathRested == 0);
    CHECK(ForWeapon(HandlingClass::Light, nullptr, 3.3f).breathRested == 0);
    CHECK(InstantFollow(ForWeapon(HandlingClass::Light, nullptr, 3.3f)));

    // never easier than a lighter one, whatever the rows say
    CurrentTuning().classes[static_cast<int>(HandlingClass::Launcher)].breathRested = 0.5f;
    CHECK(ForWeapon(HandlingClass::Launcher, nullptr, 18).breathRested >=
          ForWeapon(HandlingClass::MachineGun, nullptr, 11).breathRested);
}

TEST_CASE("A row saved before weapons had weights leaves them their weight", "[weapons][handling][weight]")
{
    TuningGuard guard;
    const char* path = "temp_weapon_tuning_weights.cfg";
    std::FILE* file = std::fopen(path, "w");
    REQUIRE(file != nullptr);
    std::fputs("weapon.GR_M240.accel = 3.3\nweapon.GR_M240.breathRested = 1\nweapon.GR_M240.spread = 2\n", file);
    std::fclose(file);
    REQUIRE(LoadTuning(path, CurrentTuning()));
    const ClassTuning byWeight = ForWeapon(HandlingClass::MachineGun, nullptr, 15);
    ClassTuning mine = ForWeapon(HandlingClass::MachineGun, "GR_M240", 15);
    CHECK(mine.accel == Catch::Approx(byWeight.accel));
    CHECK(mine.breathRested == Catch::Approx(byWeight.breathRested));
    CHECK(mine.spread == 2);
    // saved again, still its weight's
    REQUIRE(SaveTuning(path, CurrentTuning()));
    REQUIRE(LoadTuning(path, CurrentTuning()));
    CHECK(ForWeapon(HandlingClass::MachineGun, "GR_M240", 15).accel == Catch::Approx(byWeight.accel));
    // edited: its own from then on
    ClassTuning* row = EditOverride("GR_M240", HandlingClass::MachineGun, 15);
    REQUIRE(row != nullptr);
    CHECK(row->accel == Catch::Approx(byWeight.accel));
    row->accel = 2.5f;
    REQUIRE(SaveTuning(path, CurrentTuning()));
    REQUIRE(LoadTuning(path, CurrentTuning()));
    std::remove(path);
    CHECK(ForWeapon(HandlingClass::MachineGun, "GR_M240", 15).accel == 2.5f);
}

TEST_CASE("A bipod's parts are told by their names", "[weapons]")
{
    for (const char* name : {"bipodbase_collapsed", "bipodleft_collapsed", "bipodright_collapsed", "bipodleft",
                             "bipod_right", "bipod", "bipod_base_closed"})
    {
        CHECK(BipodPart::Of(name) == BipodPart::Folded);
    }
    for (const char* name : {"bipodbase_extended", "bipodleft_extended", "bipodright_extended", "bipodleftopen",
                             "bipod_right_open", "bipodopen", "bipod_base_open"})
    {
        CHECK(BipodPart::Of(name) == BipodPart::Open);
    }
    for (const char* name : {"bipodbase", "magazine", "stock_collapsed"})
    {
        CHECK(BipodPart::Of(name) == BipodPart::None);
    }
}

TEST_CASE("A sight's lamp comes on as it gets dark", "[weapons]")
{
    CHECK(ReticleLight::Lit(0) == 0);
    CHECK(ReticleLight::Lit(0.3f) > 0);
    CHECK(ReticleLight::Lit(0.3f) < 1);
    CHECK(ReticleLight::Lit(1) == 1);
}
