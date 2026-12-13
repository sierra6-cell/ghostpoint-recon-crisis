#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/BoltAction.hpp>

using namespace Poseidon;
using namespace Poseidon::BoltAction;
using Catch::Approx;

TEST_CASE("the bolt is turned up, drawn back, pushed home and turned down, in that order", "[boltaction][weapon]")
{
    for (const bool reload : {false, true})
    {
        auto at = [&](float t) { return reload ? Reload(t) : AfterShot(t); };
        const float end = reload ? ReloadTime : Cycle;
        for (float t = 0; t < end; t += 0.01f)
        {
            const Motion m = at(t);
            INFO((reload ? "reload " : "shot ") << t);
            // never back but turned all the way up, never moved but by the hand
            // (or left open while it loads)
            if (m.back > 0.001f)
            {
                CHECK(m.open > 0.98f);
            }
            if (m.open > 0.001f && m.open < 0.999f)
            {
                CHECK(m.knob > 0.98f);
            }
            if (m.back > 0.001f && m.back < 0.999f)
            {
                CHECK(m.knob > 0.98f);
            }
            CHECK(m.knob + m.load + m.pouch <= 1.0001f);
        }
        CHECK(at(Eject).back == Approx(1));
        CHECK(at(end - 0.001f).open == Approx(0).margin(1e-4));
        CHECK(at(end - 0.001f).knob == Approx(0).margin(1e-3));
    }
    // a reload goes on from a shot's bolt
    for (float t = 0; t < Join; t += 0.05f)
    {
        CHECK(AfterShot(t).open == Approx(Reload(t).open));
        CHECK(AfterShot(t).back == Approx(Reload(t).back));
        CHECK(AfterShot(t).knob == Approx(Reload(t).knob));
    }
    // open all the while the rounds go in
    CHECK(FirstRound + Rounds * RoundTime < 3.62f);
}

TEST_CASE("the knob goes from the right side down to the right side up, and the hand with it", "[boltaction][weapon]")
{
    for (const float turned : {1.0f, -1.0f}) // (-1: a model turned half round)
    {
        auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
        const Place at{v(-0.0425f, 0.0688f, -0.0225f), v(0.1254f, 0.0336f, 0.0113f), v(1, 0, 0)}; // the M24's
        Motion m;
        m.open = 1;
        const Vector3 up = Bolt(at, m).FastTransform(at.knob) - at.axis;
        CHECK(up.Y() == Approx(0.0338f).margin(1e-3));
        CHECK(up.DotProduct(v(0, 0, 1)) == Approx(0.0352f).margin(1e-3));
        m.back = 1;
        CHECK((Bolt(at, m).FastTransform(at.axis) - at.axis).Distance(at.back * Travel) < 1e-5f);

        Matrix4 rest = MIdentity;
        rest.SetPosition(v(0.25f, -0.03f, 0));
        const Vector3 fist = rest.InverseGeneral().FastTransform(v(MagazineGripping::BoltHandle::Fist, 0.03f, 0));
        CHECK(Hand(rest, at, Motion(), false).Position().Distance(rest.Position()) < 1e-5f);
        for (const float t : {0.35f, 0.43f, 0.6f, 0.8f, 1.2f, 1.35f})
        {
            const Motion now = AfterShot(t);
            CHECK(Hand(rest, at, now, false).FastTransform(fist).Distance(Bolt(at, now).FastTransform(at.knob)) < 2e-3f);
        }
    }
}
