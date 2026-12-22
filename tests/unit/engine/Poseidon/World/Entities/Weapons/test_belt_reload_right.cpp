#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/BeltReloadRight.hpp>

using namespace Poseidon;
using namespace Poseidon::BeltRight;
using Catch::Approx;

namespace
{
// The PKM in its model's frame, the muzzle at -x (`turned` 1) and half round (-1):
// ten rounds up from the box on its right, 18 links down on its left.
struct Setup
{
    Place at;
    Matrix4 rest, vest;
    Vector3 wrist;
};

Setup Gun(float turned)
{
    Setup s;
    Place& at = s.at;
    at.back = Vector3(turned, 0, 0);
    const auto v = [&](float x, float y, float z) { return at.To(x, y, z); };
    at.hinge = v(-0.261f, 0.128f, 0.001f);
    at.tip = v(-0.156f, 0.062f, 0.039f);
    at.cover = v(0.012f, 0.115f, 0.028f);
    at.box = v(-0.204f, -0.006f, -0.001f);
    at.boxHalf = 0.092f;
    at.boxFront = -0.236f;
    at.rounds = 10, at.links = 18, at.fromRight = true;
    const auto set = [&](int i, const Vector3& p) { at.spot[i].at = p, at.spot[i].axis = -at.back; };
    for (int n = 1; n <= 10; n++)
    {
        set(10 - n, v(-0.205f, n < 4 ? 0.115f : 0.115f - 0.0105f * (n - 3), 0.003f + 0.0125f * std::min(n - 1, 3) +
                                                                                0.004f * std::max(n - 4, 0)));
    }
    for (int n = 1; n <= 18; n++)
    {
        set(9 + n, v(-0.203f - 0.003f * std::max(n - 9, 0), 0.114f - 0.0115f * (n - 1), -0.009f - 0.003f * (n - 1)));
    }
    for (int i = 0; i < 28; i++)
    {
        const Vector3 on = at.spot[std::min(i + 1, 27)].at - at.spot[std::max(i - 1, 0)].at;
        at.spot[i].out = (on - at.spot[i].axis * on.DotProduct(at.spot[i].axis)).Normalized();
    }
    s.wrist = Vector3(-0.638f * turned, 1.42f, 0.071f * turned);
    const Matrix4 any = MIdentity;
    s.rest = BeltReload::Pose(any, s.wrist, v(0, -0.02f, 0), v(-0.8f, -0.3f, -0.3f), v(0, 0, -1), 0.1f, 0.03f);
    s.vest = BeltReload::Pose(any, s.wrist, v(0.1f, -0.35f, 0.2f), v(-0.3f, -0.8f, -0.5f), v(-0.8f, 0.2f, -0.5f), 0.1f, 0.03f);
    return s;
}

Vector3 Local(const Place& at, const Vector3& v)
{
    return Vector3(v.DotProduct(at.back), v.Y(), v.DotProduct(at.back.CrossProduct(Vector3(0, 1, 0))));
}
constexpr Kind Kinds[] = {Empty, Few, Many};
} // namespace

TEST_CASE("the PKM's reload is by what is left of its belt", "[beltreload][weapon]")
{
    CHECK(KindOf(0) == Empty);
    CHECK(KindOf(1) == Few);
    CHECK(KindOf(4) == Few);
    CHECK(KindOf(5) == Many);
}

TEST_CASE("the PKM is cocked after its belt is in and its cover shut", "[beltreload][weapon]")
{
    const Place at = Gun(1).at;
    for (const Kind kind : Kinds)
    {
        const Times& k = Of(kind);
        const float steps[] = {0,     k.cover, k.opened, k.box,    k.off,  k.gone,  k.out,  k.under,   k.in, k.belt,
                               k.laid, k.top,  k.shut,   k.handle, k.draw, k.drawn, k.push, k.forward, k.rest, k.done};
        for (size_t i = 1; i < std::size(steps); i++)
        {
            CHECK(steps[i] > steps[i - 1]);
        }
        // (the left hand leaves its hold only once the right one is on the grip)
        CHECK(Held(kind, k.rest) == Approx(1));
        CHECK(Held(kind, k.done) == Approx(0).margin(1e-6));
        CHECK(Pulled(kind, k.shut) == 0);
        CHECK(Pulled(kind, k.drawn) == Approx(BeltReload::Travel));
        CHECK(Pulled(kind, k.forward) == Approx(0).margin(1e-6));
        CHECK(Cover(at, kind, 0) == 0);
        CHECK(Cover(at, kind, k.opened) == Approx(at.open));
        CHECK(Cover(at, kind, k.laid) == Approx(at.open));
        CHECK(Cover(at, kind, k.shut) == Approx(0).margin(1e-5));
    }
    CHECK(Of(Few).take > Of(Few).opened);
    CHECK(Of(Many).stowed < Of(Many).box);
}

TEST_CASE("the right hand goes round the PKM without a jump", "[beltreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        for (const Kind kind : Kinds)
        {
            const float step = 0.005f;
            Matrix4 was = RightHand(s.at, kind, 18, s.rest, s.vest, s.wrist, 0);
            CHECK(was.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 1e-4f);
            for (float t = step; t <= Of(kind).rest; t += step)
            {
                const Matrix4 now = RightHand(s.at, kind, 18, s.rest, s.vest, s.wrist, t);
                INFO("kind " << kind << " at " << t);
                REQUIRE(now.FastTransform(s.wrist).Distance(was.FastTransform(s.wrist)) < 4.5f * step);
                REQUIRE(now.DirectionAside().DotProduct(was.DirectionAside()) > 0.94f);
                REQUIRE(now.DirectionUp().DotProduct(was.DirectionUp()) > 0.94f);
                was = now;
            }
            CHECK(was.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 0.01f);
        }
    }
}

TEST_CASE("the left hand keeps clear of the PKM's box", "[beltreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Place at = Gun(turned).at;
        for (const float wrist : {-0.35f, -0.30f, -0.25f})
        {
            const float held = wrist + LeftMoved(at, at.To(wrist, 0, 0), 1).DotProduct(at.back);
            CHECK(held <= at.boxFront - ClearHeld + 1e-5f);
            CHECK(held >= wrist - ForwardMost);
            CHECK(wrist + LeftMoved(at, at.To(wrist, 0, 0), 0).DotProduct(at.back) <= at.boxFront - Clear + 1e-5f);
        }
        CHECK(LeftMoved(at, at.To(-0.35f, 0, 0), 0).Size() < 1e-5f);
        CHECK(LeftMoved(at, at.To(-0.35f, 0, 0), 1).DotProduct(at.back) > 0.02f);
    }
}

TEST_CASE("a belt in one piece slides along its own places", "[beltreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Place at = Gun(turned).at;
        for (int i = 0; i < 28; i++)
        {
            CHECK(Moved(at, i, 0).FastTransform(at.spot[i].at).Distance(at.spot[i].at) < 1e-5f);
            CHECK(Moved(at, i, 0).Rotate(Vector3(0, 1, 0)).Distance(Vector3(0, 1, 0)) < 1e-4f);
        }
        // a round becomes a link's place, and back
        CHECK(Moved(at, 9, 5).FastTransform(at.spot[9].at).Distance(at.spot[14].at) < 1e-5f);
        CHECK(Moved(at, 14, -5).FastTransform(at.spot[14].at).Distance(at.spot[9].at) < 1e-5f);
    }
}

TEST_CASE("the empty belt falls out, its first link's place the first to empty", "[beltreload][weapon]")
{
    const Place at = Gun(1).at;
    CHECK(Fallen(at, 0) == 0);
    CHECK(Fallen(at, FallTime) == 18);
    CHECK(Fallen(at, -1) == 18);
    CHECK(FallTime >= 1.0f);
    CHECK(FallTime <= 1.5f);
    // half way, the places still taken are the last ones
    const float slid = Fallen(at, FallTime / 2);
    for (int n = 1; n <= 18; n++)
    {
        const Round r = LinkAt(at, Empty, n, 18, slid, 0);
        CHECK(r.shown == (n <= 9));
        if (r.shown)
        {
            CHECK(r.moved.FastTransform(at.spot[9 + n].at).Distance(at.spot[18 + n].at) < 1e-4f);
        }
    }
    CHECK(PortOpen(2, 0, 0));
    CHECK(!PortOpen(1, 0, 0));
    CHECK(!PortOpen(18, 2, 0));
    CHECK(!PortOpen(18, 0, 0.1f));
}

TEST_CASE("what is left of the belt goes back into the box, or out to the left", "[beltreload][weapon]")
{
    const Place at = Gun(1).at;
    const Times& many = Of(Many);
    const Matrix4 still = MIdentity;
    // the last link's place empties first, and links come after the first round
    const float half = (many.take + many.cleared) / 2;
    int links = 0;
    for (int n = 1; n <= 18; n++)
    {
        const Round r = LinkAt(at, Many, n, 18, 0, half);
        links += r.shown;
        if (n == 1)
        {
            CHECK(Local(at, r.moved.FastTransform(at.spot[10].at)).Z() > Local(at, at.spot[10].at).Z() + 0.01f);
        }
        CHECK(!LinkAt(at, Many, n, 18, 0, many.stowed).shown);
    }
    CHECK(links == 18);
    for (int n = 1; n <= 10; n++)
    {
        CHECK(RoundAt(at, Many, n, 40, 18, 100, still, 0).shown);
        CHECK(!RoundAt(at, Many, n, 40, 18, 100, still, many.stowed).shown);
        CHECK(RoundAt(at, Few, n, 3, 18, 100, still, 0).shown == (n <= 3));
        CHECK(!RoundAt(at, Few, n, 3, 18, 100, still, Of(Few).box).shown);
        for (const Kind kind : Kinds)
        {
            CHECK(RoundAt(at, kind, n, 0, 18, 100, still, Of(kind).laid).shown);
            CHECK(RoundAt(at, kind, n, 0, 18, 100, still, Of(kind).out).shown == (n <= 2));
        }
    }
    const Round thrown = RoundAt(at, Few, 1, 3, 18, 100, still, Of(Few).cleared - 0.1f);
    CHECK(thrown.shown);
    CHECK(Local(at, thrown.moved.FastTransform(at.spot[9].at)).Z() < -0.02f);
}

TEST_CASE("a shot throws the belt up, the further from the feed the more", "[beltreload][weapon]")
{
    using BeltReload::Jump, BeltReload::JumpTime, BeltReload::StillRounds, BeltReload::StillLinks, BeltReload::WaveStep;
    const auto top = [](int n) { return n * WaveStep + JumpTime / 2; };
    for (int n = 1; n <= 4; n++)
    {
        CHECK(Jump(n, StillRounds, 10, top(n), 1) == 0);
    }
    CHECK(Jump(2, StillLinks, 18, top(2), 1) == 0);
    CHECK(Jump(3, StillLinks, 18, top(3), 1) > 0);
    CHECK(Jump(7, StillRounds, 10, top(7), 1) > Jump(6, StillRounds, 10, top(6), 1));
    CHECK(Jump(10, StillRounds, 10, top(10), 1) == Approx(0.015f));
    CHECK(Jump(18, StillLinks, 18, top(18), 1) == Approx(0.015f));
    CHECK(Jump(10, StillRounds, 10, 10 * WaveStep + JumpTime, 1) == 0);
    CHECK(Jump(10, StillRounds, 10, -1, 1) == 0);
    // in a wave: nothing at the far end yet as it starts near the feed
    CHECK(Jump(5, StillRounds, 10, 6 * WaveStep, 1) > 0);
    CHECK(Jump(10, StillRounds, 10, 6 * WaveStep, 1) == 0);
    // the shot before this one still going down the belt, none of it higher than one
    BeltReload::Shots shots;
    CHECK(Jump(18, StillLinks, 18, shots) == 0);
    shots.since[0] = 0.05f, shots.strength[0] = 1;
    shots.since[1] = top(18), shots.strength[1] = 1;
    CHECK(Jump(18, StillLinks, 18, shots) == Approx(0.015f));
}

TEST_CASE("the PKM's stoppage drill moves the right hand without a jump", "[beltreload][weapon][stoppage]")
{
    const DrillTimes& d = Clearing;
    const float steps[] = {0, Home, d.cover, d.opened, d.take, d.cleared, d.stowed, d.grab, d.grabbed, d.tossed,
                           d.sweep, d.swept, d.top, d.shut, d.dry, d.cock, d.cock + Home, d.cover2, d.opened2,
                           d.belt, d.laid, d.top2, d.shut2, d.rest, d.done};
    for (size_t i = 1; i < std::size(steps); i++)
    {
        INFO("step " << i);
        CHECK(steps[i] > steps[i - 1]);
    }
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        const float step = 0.005f;
        Matrix4 was = RightHand(s.at, Drill, 18, s.rest, s.vest, s.wrist, 0);
        CHECK(was.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 1e-4f);
        for (float t = step; t <= d.rest; t += step)
        {
            const Matrix4 now = RightHand(s.at, Drill, 18, s.rest, s.vest, s.wrist, t);
            INFO("at " << t);
            REQUIRE(now.FastTransform(s.wrist).Distance(was.FastTransform(s.wrist)) < 4.5f * step);
            REQUIRE(now.DirectionAside().DotProduct(was.DirectionAside()) > 0.94f);
            REQUIRE(now.DirectionUp().DotProduct(was.DirectionUp()) > 0.94f);
            was = now;
        }
        CHECK(was.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 0.01f);
    }
    CHECK(Cover(Gun(1).at, Drill, d.swept) == Approx(Gun(1).at.open));
    CHECK(Cover(Gun(1).at, Drill, d.dry) == Approx(0).margin(1e-5));
    CHECK(Cant(Drill, (d.sweep + d.swept) / 2) == Approx(-BeltReload::SweepCant));
    CHECK(Pulled(Drill, d.cock + Drawn) == Approx(BeltReload::Travel));
    CHECK(BoxShown(Drill, d.swept));
    CHECK_FALSE(BoxInHand(Drill, d.swept));
}
