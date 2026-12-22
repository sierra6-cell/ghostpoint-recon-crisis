#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Poseidon/Graphics/Rendering/Effects/ColumnSheets.hpp>
#include <Poseidon/Graphics/Rendering/Effects/StandingSheet.hpp>
#include <Poseidon/World/Entities/Weapons/RifleAction.hpp>
#include <Poseidon/World/Entities/Weapons/StoppageClear.hpp>

using Catch::Approx;
using namespace Poseidon;

TEST_CASE("Dust cover: shut it is as modelled, open it lies out and down", "[rifle-action]")
{
    for (const float way : {-1.0f, 1.0f}) // (a model either way round)
    {
        const Vector3 back(0, 0, way), right(-way, 0, 0), hinge = right * 0.006f + Vector3(0, 0.09f, 0.1f);
        const Vector3 top = hinge + Vector3(0, 0.02f, 0);
        CHECK(RifleAction::Cover(back, hinge, 0).FastTransform(top).Distance(top) < 1e-5f);
        const Matrix4 open = RifleAction::Cover(back, hinge, 1);
        CHECK(open.FastTransform(hinge).Distance(hinge) < 1e-5f);
        const Vector3 lies = open.FastTransform(top) - hinge;
        CHECK(lies.DotProduct(right) > 0.005f);
        CHECK(lies.Y() < -0.015f);
        CHECK(lies.Size() == Approx(0.02f).margin(1e-5f));
    }
}

TEST_CASE("Bolt held back goes home once its catch is struck", "[rifle-action]")
{
    CHECK(RifleAction::LetGo(0, 0.39f, 0.04f, 0.07f) == Approx(0.07f));
    CHECK(RifleAction::LetGo(0.38f, 0.39f, 0.04f, 0.07f) == Approx(0.07f));
    CHECK(RifleAction::LetGo(0.44f, 0.39f, 0.04f, 0.07f) == 0.0f);
}

TEST_CASE("Stoppage cleared: the handle goes all the way back and home, the weapon level again", "[rifle-action]")
{
    using namespace StoppageClear;
    for (const Kind kind : {Right, Over, OverOptic, Rear})
    {
        const float travel = 0.07f;
        float most = 0, wasBack = 0, wasCant = 0;
        for (float t = 0; t <= Time(kind); t += 0.005f)
        {
            const float back = Pulled(kind, t - Lead, travel), cant = Canting(kind, t);
            most = std::max(most, back);
            CHECK(std::fabs(cant - wasCant) < 0.03f);
            CHECK(back >= 0);
            // (pulled only once it is canted)
            CHECK((back <= 0 || cant > 0.9f));
            wasBack = back, wasCant = cant;
        }
        CHECK(most == Approx(travel).margin(1e-3f));
        CHECK(wasBack == 0.0f);
        CHECK(Canting(kind, Time(kind)) == Approx(0).margin(1e-5f));
        CHECK(SoundAt(kind) < ReleaseAt(kind));
        CHECK(ReleaseAt(kind) < Time(kind) - Lead);
        CHECK(Time(kind) < 2.0f);
    }
}

TEST_CASE("Stoppage cleared: the handle stays back while the key is held, then goes home", "[rifle-action]")
{
    using namespace StoppageClear;
    for (const Kind kind : {Right, Over, OverOptic, Rear})
    {
        const float travel = 0.07f;
        CHECK(Pulled(kind, HoldAt(kind), travel) == Approx(travel).margin(1e-4f));
        // held for two seconds: there all the while, the gesture not over
        float since = -Lead;
        int reached = 0;
        for (int i = 0; i < 600; i++)
        {
            const float was = since;
            since = Advance(kind, since, 1.0f / 60, true);
            reached += was < HoldAt(kind) && since >= HoldAt(kind);
            CHECK(since <= HoldAt(kind) + 1e-6f);
        }
        CHECK(reached == 1);
        CHECK(Pulled(kind, since, travel) == Approx(travel).margin(1e-4f));
        // let go: on through the release and home, never caught again
        for (int i = 0; i < 120; i++)
        {
            since = Advance(kind, since, 1.0f / 60, i < 1);
        }
        CHECK(since > Time(kind) - Lead);
        CHECK(Pulled(kind, since, travel) == 0.0f);
        // a tap's worth (let go before the hand got there): no wait
        CHECK(Advance(kind, 0.1f, 0.05f, false) == Approx(0.15f));
    }
}

TEST_CASE("Stoppage cleared: the left hand goes to the handle and back without a jump", "[rifle-action]")
{
    for (const float way : {-1.0f, 1.0f}) // (the weapon's model either way round)
    {
        for (const float arm : {-1.0f, 1.0f})
        {
            const Vector3 back(way, 0, 0), up(0, 1, 0), right = back.CrossProduct(up), wrist(arm * 0.638f, 1.42f, 0);
            const Vector3 tip = up * 0.1f - right * 0.02f;
            // under the fore-end, the palm up, the fingers ahead and to the right
            const Vector3 fingers = (right * 0.6f - back * 0.8f).Normalized();
            Matrix4 rest = MIdentity;
            rest.SetDirectionAside(fingers * arm);
            rest.SetDirectionUp(-up);
            rest.SetDirection((fingers * arm).CrossProduct(-up));
            rest.SetPosition(VZero);
            rest.SetPosition(back * -0.3f - up * 0.05f - right * 0.08f - rest.Rotate(wrist));
            const auto hand = [&](float since) { return StoppageClear::LeftHand(rest, wrist, tip, back, since, 0.07f); };
            CHECK(hand(0).FastTransform(wrist).Distance(rest.FastTransform(wrist)) < 1e-4f);
            CHECK(hand(StoppageClear::Home).DirectionUp().Distance(rest.DirectionUp()) < 1e-3f);
            Matrix4 was = hand(0);
            for (float t = 0.01f; t <= StoppageClear::Home; t += 0.01f)
            {
                const Matrix4 now = hand(t);
                CHECK(now.DirectionUp().Size() == Approx(1).margin(1e-3f));
                CHECK(now.DirectionUp().Distance(was.DirectionUp()) < 0.25f);
                CHECK(now.DirectionAside().Distance(was.DirectionAside()) < 0.25f);
                CHECK(now.FastTransform(wrist).Distance(was.FastTransform(wrist)) < 0.05f);
                was = now;
            }
            // on it: the wrist a hand's length to its left, above it; gone back with it
            const Vector3 on = hand(StoppageClear::Pull).FastTransform(wrist) - tip;
            CHECK(on.DotProduct(right) < -0.07f);
            CHECK(on.Y() > 0);
            const Vector3 gone =
                hand(StoppageClear::Release).FastTransform(wrist) - hand(StoppageClear::Pull).FastTransform(wrist);
            CHECK(gone.DotProduct(back) == Approx(0.07f).margin(1e-3f));
        }
    }
}

TEST_CASE("Rounds burning off go off 0.5 to 1.5 m from the middle, none below it", "[blast]")
{
    for (int i = 0; i < 1000; i++)
    {
        float off[3];
        EffectTuning::PopOffset((i % 10) / 9.0f, (i / 10 % 10) / 9.0f, (i / 100) / 9.0f, off);
        const float out = std::sqrt(off[0] * off[0] + off[1] * off[1] + off[2] * off[2]);
        CHECK(out > 0.499f);
        CHECK(out < 1.501f);
        CHECK(off[1] >= 0);
    }
}

TEST_CASE("Smoke column stays on its foot and turns smoothly as he walks by", "[blast]")
{
    StandingSheet s;
    s.foot = Vector3(100, 5, 200);
    s.tall = 22, s.wide = 11, s.reach = 33;
    s.drift = Vector3(0.6f, 0, 0.2f);
    Vector3 was = VZero;
    for (int i = 0; i <= 200; i++)
    {
        // past it at 4 m
        const Vector3 eye(90 + i * 0.1f, 6.7f, 204);
        const Standing::Facing f = Standing::Face(s, eye);
        const Vector3 middle = (Standing::Point(s, f, 0, 1) + Standing::Point(s, f, 1, 1)) * 0.5f;
        CHECK(middle.Distance(s.foot) < 1e-3f);
        CHECK(f.side.Size() == Approx(1).margin(1e-4f));
        CHECK(std::fabs(f.side.Y()) < 1e-5f);
        if (i > 0)
        {
            CHECK(f.side.Distance(was) < 0.06f);
        }
        was = f.side;
        // its top where the wind has it, the same from everywhere on the ground
        const Vector3 top = (Standing::Point(s, f, 0, 0) + Standing::Point(s, f, 1, 0)) * 0.5f;
        CHECK(top.Distance(Standing::Middle(s, 22)) < 1e-2f);
    }
}

TEST_CASE("Smoke column shows its drawn side to the camera from all round", "[blast]")
{
    // (the engine draws only what goes clockwise on the screen)
    StandingSheet s;
    s.foot = Vector3(100, 5, 200);
    s.tall = 22, s.wide = 11, s.reach = 33;
    s.drift = Vector3(0.6f, 0, 0.2f);
    for (int turn = 0; turn < 24; turn++)
    {
        for (const float height : {1.7f, 60.0f})
        {
            const float a = turn * 0.2618f;
            const Vector3 eye = s.foot + Vector3(40 * std::cos(a), height, 40 * std::sin(a));
            const Vector3 ahead = (s.foot + VUp * 11 - eye).Normalized();
            const Vector3 right = VUp.CrossProduct(ahead).Normalized(), up = ahead.CrossProduct(right);
            // (looking north, its right is east)
            CHECK(Vector3(0, 1, 0).CrossProduct(Vector3(0, 0, 1)).X() > 0.99f);
            const Standing::Facing f = Standing::Face(s, eye);
            const auto screen = [&](float u, float v)
            {
                const Vector3 to = Standing::Point(s, f, u, v) - eye;
                return Vector3(to.DotProduct(right) / to.DotProduct(ahead), -to.DotProduct(up) / to.DotProduct(ahead), 0);
            };
            const Vector3 piece[4] = {screen(0, 0), screen(1, 0), screen(1, 1), screen(0, 1)};
            CHECK(Standing::Clockwise(piece, 4, [](const Vector3& p) { return p; }));
            CHECK(piece[3].X() < piece[2].X());
            CHECK(piece[0].Y() < piece[3].Y());
        }
    }
    const Vector3 square[4] = {Vector3(-1, -1, 0), Vector3(1, -1, 0), Vector3(1, 1, 0), Vector3(-1, 1, 0)}; // (DrawSprite's)
    CHECK(Standing::Clockwise(square, 4, [](const Vector3& p) { return p; }));
    const Vector3 back[4] = {square[3], square[2], square[1], square[0]};
    CHECK(!Standing::Clockwise(back, 4, [](const Vector3& p) { return p; }));
}

TEST_CASE("Smoke column's pieces are cut where they come too near", "[blast]")
{
    struct P
    {
        float x, z;
    };
    P piece[8] = {{0, 2}, {1, 2}, {1, -2}, {0, -2}};
    const auto depth = [](const P& p) { return p.z; };
    const auto mix = [](const P& a, const P& b, float t) { return P{a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t}; };
    REQUIRE(Standing::CutNear(piece, 4, 0.5f, depth, mix) == 4);
    for (int i = 0; i < 4; i++)
    {
        CHECK(piece[i].z >= 0.4999f);
    }
    P behind[8] = {{0, -1}, {1, -1}, {1, -2}, {0, -2}};
    CHECK(Standing::CutNear(behind, 4, 0.5f, depth, mix) == 0);
    CHECK(Standing::CloseFade(0.5f) == 0);
    CHECK(Standing::CloseFade(10) == 1);
}

TEST_CASE("Smoke column: every layer at one scale and gone at one height", "[blast]")
{
    for (int wreck = 0; wreck < 20; wreck++)
    {
        StandingSheet own;
        own.foot = Vector3(100 + wreck * 13.7f, 5, 200 + wreck * 7.1f);
        own.tall = 27, own.wide = 13.5f, own.reach = 40;
        for (float now = 0; now < 60; now += 0.7f)
        {
            StandingSheet sheets[Standing::MaxSheets];
            const int n = Standing::ColumnSheets(own, 2, now, 0.37f, sheets);
            REQUIRE(n <= Standing::MaxSheets);
            float least = 1e6f, most = 0;
            for (int i = 0; i < n; i++)
            {
                const StandingSheet& s = sheets[i];
                CHECK(s.column == sheets[0].column);
                // (nothing of it past there)
                CHECK(Standing::ColumnFade(s, 0.3f, s.column, 20) == Approx(0).margin(1e-4f));
                CHECK(s.vFrom >= -1e-4f);
                CHECK(s.vTo <= 1.0001f);
                // (m of smoke for each m of picture, across and up)
                const float up = s.tall / (2 * (s.vTo - s.vFrom)), across = s.wide;
                CHECK(up / across < 1.35f);
                CHECK(up / across > 0.95f);
                least = std::min(least, across), most = std::max(most, across);
            }
            CHECK(most / least < 2.7f);
        }
    }
}

TEST_CASE("Smoke column: each wreck's its own, always the same one", "[blast]")
{
    float lowest = 10, highest = 0;
    for (int i = 0; i < 40; i++)
    {
        const Vector3 foot(1000 + i * 9.3f, 0, 2000 - i * 4.7f);
        const Standing::Character a = Standing::CharacterOf(foot), b = Standing::CharacterOf(foot);
        CHECK(a.top == b.top);
        for (const float x : {a.top, a.wide, a.thick, a.pace})
        {
            CHECK(x >= 0.74f);
            CHECK(x <= 1.31f);
        }
        lowest = std::min(lowest, a.top), highest = std::max(highest, a.top);
    }
    CHECK(highest - lowest > 0.25f);
}

TEST_CASE("Smoke column rolls inside its sheets, still at their edges, soft over the ground", "[blast]")
{
    StandingSheet s;
    s.tall = 18, s.wide = 14, s.column = 36, s.billow = 0.055f, s.from = 5;
    float moved = 0;
    for (float churn = 0; churn < 6.3f; churn += 0.3f)
    {
        s.churn = churn;
        for (const float x : {0.0f, 1.0f})
        {
            CHECK(Standing::Rolled(s, x, 0.4f).u == Approx(x).margin(1e-5f));
            CHECK(Standing::Rolled(s, 0.4f, x).v == Approx(x).margin(1e-5f));
        }
        const Standing::Taken t = Standing::Rolled(s, 0.25f, 0.5f);
        moved = std::max(moved, std::fabs(t.u - 0.25f));
        CHECK(std::fabs(t.u - 0.25f) < 0.09f);
        CHECK(std::fabs(t.v - 0.5f) < 0.09f);
    }
    CHECK(moved > 0.03f);
    CHECK(Standing::ColumnFade(s, 0.5f, 14, -1) == 0);
    CHECK(Standing::ColumnFade(s, 0.5f, 14, 0.5f) < 0.25f);
    CHECK(Standing::ColumnFade(s, 0.5f, 14, 5) == Approx(1));
}

TEST_CASE("Smoke column leans downwind more the higher it goes, its foot on the wreck", "[blast]")
{
    StandingSheet s;
    s.foot = Vector3(0, 0, 0);
    s.drift = Vector3(0.5f, 0, 0);
    s.reach = 40;
    CHECK(Standing::Middle(s, 0).Distance(s.foot) < 1e-4f);
    const float low = Standing::Middle(s, 5).X() / 5, high = Standing::Middle(s, 30).X() / 30;
    CHECK(low > 0);
    CHECK(high > 2 * low);
}

TEST_CASE("Smoke column: sunlit side lighter, sooty foot, greyer top, fire glow at night", "[blast]")
{
    StandingSheet s;
    s.foot = Vector3(0, 0, 0);
    s.tall = 27;
    s.wide = 8;
    s.column = 27;
    s.glow = 1;
    s.reach = 40;
    const Vector3 eye(0, 2, -60); // looking north at it
    const Standing::Facing f = Standing::Face(s, eye);
    const Vector3 sunEast(1, 0, 0);
    const bool eastOnRight = f.side.X() > 0;
    const Standing::Tone left = Standing::ToneAt(s, f, 0.1f, 15, sunEast, 1);
    const Standing::Tone right = Standing::ToneAt(s, f, 0.9f, 15, sunEast, 1);
    CHECK((eastOnRight ? right.shade > left.shade : left.shade > right.shade));
    // (the sun behind the camera: the lit side seen, lighter than with the sun behind it)
    CHECK(Standing::ToneAt(s, f, 0.5f, 15, Vector3(0, 0, -1), 1).shade >
          Standing::ToneAt(s, f, 0.5f, 15, Vector3(0, 0, 1), 1).shade);
    CHECK(Standing::ToneAt(s, f, 0.5f, 25, sunEast, 1).grey > Standing::ToneAt(s, f, 0.5f, 2, sunEast, 1).grey);
    CHECK(Standing::ToneAt(s, f, 0.5f, 0.5f, sunEast, 1).glow == 0);
    CHECK(Standing::ToneAt(s, f, 0.5f, 0.5f, sunEast, 0).glow > 0.5f);
    CHECK(Standing::ToneAt(s, f, 0.5f, 20, sunEast, 0).glow == 0);
}
