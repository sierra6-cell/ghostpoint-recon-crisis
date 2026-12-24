#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/LauncherReload.hpp>

using namespace Poseidon;
using namespace Poseidon::LauncherReload;
using Catch::Approx;

namespace
{
// The left arm and the M4's launcher on the gun's bone, as the files have them
// (`turned` 1) and half round, as the engine loads them (-1), standing.
struct Setup
{
    Arm arm;
    Place at;
    Vector3 left, shoulder;
    Matrix4 animated;
    float reach = 0.495f;
};

Setup Standing(float turned)
{
    auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
    Setup s;
    s.arm.hold = Matrix4(MIdentity);
    s.arm.hold.SetDirectionAside(v(-0.8604f, 0.5032f, 0.0810f) * turned);
    s.arm.hold.SetDirectionUp(v(-0.5070f, -0.8612f, -0.0353f));
    s.arm.hold.SetDirection(v(0.0519f, -0.0715f, 0.9961f) * turned);
    s.arm.rest = s.arm.hold;
    s.arm.wrist = v(0.6382f, 1.4202f, -0.0711f);
    s.at.barrel = v(-1.011f, 1.411f, -0.091f);
    s.at.round = v(-1.027f, 1.411f, -0.116f);
    s.at.back = v(1, 0, 0);
    s.at.up = v(0, 0, -1);
    s.left = v(0, -1, 0);
    s.shoulder = v(-0.637f, 1.181f, -0.172f);
    s.animated = OnBarrel(s.arm, s.at, -0.02f);
    return s;
}
} // namespace

TEST_CASE("the launcher's barrel opens all the way and shuts again", "[launcherreload][weapon]")
{
    for (const Times& when : Of)
    {
        CHECK(Slid(when, 0) == Approx(0).margin(1e-6));
        CHECK(Slid(when, when.grip) == Approx(0).margin(1e-6));
        CHECK(Slid(when, when.open) == Approx(Travel));
        CHECK(Slid(when, when.in) == Approx(Travel));
        CHECK(Slid(when, when.shut) == Approx(0).margin(1e-6));
        CHECK(when.done < 1);
        CHECK_FALSE(CaseOut(when, when.grip));
        CHECK(CaseOut(when, when.open - 0.01f));
        CHECK(CaseOut(when, when.done));
    }
}

TEST_CASE("the left hand goes with the barrel and brings the round to the breech", "[launcherreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Standing(turned);
        auto wrist = [&](const Matrix4& hand) { return hand.FastTransform(s.arm.wrist); };
        for (const Times& when : Of)
        {
            INFO("turned " << turned);
            const Vector3 shut = wrist(Hand(s.arm, s.at, when, s.animated, when.grip));
            const Vector3 open = wrist(Hand(s.arm, s.at, when, s.animated, when.open - 1e-4f));
            CHECK((shut - open).DotProduct(s.at.back) == Approx(Travel).margin(0.002));
            // behind what it holds, below it; with the round, to its left
            CHECK((shut - s.at.barrel).DotProduct(s.at.back) > 0.03f);
            const Vector3 in = wrist(Hand(s.arm, s.at, when, s.animated, when.in)) - (s.at.round - s.at.back * Travel);
            CHECK(in.DotProduct(s.at.back) > 0.05f);
            CHECK(in.DotProduct(s.left) > 0.02f);
            // no jump anywhere
            Vector3 was = wrist(Hand(s.arm, s.at, when, s.animated, 0));
            for (float t = 0.0025f; t < 1; t += 0.0025f)
            {
                const Vector3 now = wrist(Hand(s.arm, s.at, when, s.animated, t));
                INFO("at " << t);
                CHECK(now.Distance(was) < 0.03f);
                was = now;
            }
        }
    }
}

TEST_CASE("the weapon is drawn back until the arm reaches the open barrel", "[launcherreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Standing(turned);
        const Times& when = Of[0];
        const Vector3 drawn = Drawn(s.arm, s.at, when, s.shoulder, s.reach, when.open);
        CHECK(drawn.DotProduct(s.at.back) > 0.005f);
        CHECK(drawn.DotProduct(s.at.back) <= MostBack + 1e-4f);
        CHECK(drawn.DotProduct(s.at.up) == Approx(-Lowered));
        const Vector3 wrist = OnBarrel(s.arm, s.at, Travel).FastTransform(s.arm.wrist) + drawn;
        CHECK(wrist.Distance(s.shoulder) < s.reach);
        CHECK(Drawn(s.arm, s.at, when, s.shoulder, s.reach, 0).SquareSize() == Approx(0).margin(1e-8));
        CHECK(Drawn(s.arm, s.at, when, s.shoulder, s.reach, 1).SquareSize() == Approx(0).margin(1e-8));
    }
}

TEST_CASE("A launcher barrel that swings out takes its breech to the left about its pivot", "[weapons][launcher]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        Setup s = Standing(turned);
        // (the AG36's: its pivot near the muzzle, 25 cm ahead of the breech)
        s.at.pivot = s.at.barrel - s.at.back * 0.25f;
        s.at.swing = SwingAngle;
        const Vector3 breech = s.at.round;
        CHECK(Opened(s.at, breech, 0).Distance(breech) == Approx(0).margin(1e-6));
        CHECK(Opened(s.at, s.at.pivot, Travel).Distance(s.at.pivot) == Approx(0).margin(1e-6));
        const Vector3 open = Opened(s.at, breech, Travel);
        CHECK((open - breech).DotProduct(s.left) > 0.1f);
        CHECK(open.Distance(s.at.pivot) == Approx(breech.Distance(s.at.pivot)).margin(1e-5));
        // (the round goes in along the swung bore, from behind it)
        const Vector3 back = OpenedBack(s.at, Travel);
        CHECK(back.DotProduct(s.at.back) == Approx(std::cos(SwingAngle)).margin(1e-4));
        // (a sliding one is as it was)
        Setup slide = Standing(turned);
        CHECK(Opened(slide.at, breech, Travel).Distance(breech - slide.at.back * Travel) == Approx(0).margin(1e-6));
    }
}
