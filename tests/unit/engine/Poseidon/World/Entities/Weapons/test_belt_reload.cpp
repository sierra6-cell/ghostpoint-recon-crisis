#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/BeltReload.hpp>

using namespace Poseidon;
using namespace Poseidon::BeltReload;
using Catch::Approx;

namespace
{
// The M240 in its model's frame, the muzzle at -x as the files have it (`turned` 1)
// and half round (-1), with his left hand under it.
struct Setup
{
    Place at;
    Matrix4 rest, vest, right;
    Vector3 wrist;
};

Setup Gun(float turned)
{
    Setup s;
    s.at.back = Vector3(turned, 0, 0);
    const auto v = [&](float x, float y, float z) { return s.at.To(x, y, z); };
    s.at.hinge = v(-0.102f, 0.094f, -0.005f);
    s.at.tip = v(0.0105f, 0.036f, 0.043f);
    s.at.cover = v(0.085f, 0.088f, -0.030f);
    s.at.box = v(-0.052f, -0.022f, -0.084f);
    const float heights[] = {0, 0.0785f, 0.0785f, 0.0785f, 0.0785f, 0.075f, 0.069f, 0.0605f, 0.0515f};
    const float across[] = {0, -0.006f, -0.015f, -0.023f, -0.030f, -0.038f, -0.044f, -0.048f, -0.049f};
    for (int n = 1; n <= s.at.rounds; n++)
    {
        s.at.round[n] = v(-0.053f, heights[n], across[n]);
    }
    s.wrist = Vector3(0.638f * turned, 1.42f, -0.071f * turned);
    const Matrix4 any = MIdentity;
    s.rest = Pose(any, s.wrist, v(-0.15f, -0.02f, -0.03f), v(-0.8f, 0.3f, 0.5f), v(0, 0.8f, 0.5f), 0.1f, 0.03f);
    s.vest = Pose(any, s.wrist, v(0.15f, -0.35f, -0.15f), v(0.3f, -0.8f, 0.5f), v(0.8f, 0.2f, 0.5f), 0.1f, 0.03f);
    s.right = Pose(any, s.wrist * -1, v(0.128f, -0.02f, 0), v(-0.8f, -0.3f, -0.3f), v(0, 0, -1), 0.1f, 0.03f);
    return s;
}

Vector3 Local(const Place& at, const Vector3& v)
{
    return Vector3(v.DotProduct(at.back), v.Y(), v.DotProduct(at.back.CrossProduct(Vector3(0, 1, 0))));
}
} // namespace

TEST_CASE("the reload's steps come one after the other", "[beltreload][weapon]")
{
    const float open[] = {0,         Handle,    Draw,       Drawn,    Push,      Forward,   Grip,
                          Open.cover, Open.opened, Open.box, Open.off, Open.gone, Open.sweep, Open.swept,
                          Vest,      Open.out,  Open.under, Open.in,  Open.belt, Open.laid, Open.top,
                          Open.shut, Open.rest};
    for (size_t i = 1; i < std::size(open); i++)
    {
        CHECK(open[i] > open[i - 1]);
    }
    const float quick[] = {0,         Quick.link,  Quick.parted, Quick.box, Quick.off,    Quick.gone,
                           Quick.out, Quick.under, Quick.in,     Quick.again, Quick.linked, Quick.rest};
    for (size_t i = 1; i < std::size(quick); i++)
    {
        CHECK(quick[i] > quick[i - 1]);
    }
}

TEST_CASE("the cover opens upwards about its hinge and shuts again, only in the long reload", "[beltreload][weapon]")
{
    const Place gun = Gun(1).at;
    CHECK(Cover(gun, true, Grip) == 0);
    CHECK(Cover(gun, true, Open.opened) == Approx(CoverAngle));
    CHECK(Cover(gun, true, Open.laid) == Approx(CoverAngle));
    CHECK(Cover(gun, true, Open.shut) == Approx(0).margin(1e-5));
    CHECK(Cover(gun, false, 2) == 0);
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        const Matrix4 up = Turned(s.at, CoverAngle);
        CHECK(up.FastTransform(s.at.hinge).Distance(s.at.hinge) < 1e-5f);
        CHECK(up.FastTransform(s.at.cover).Y() > s.at.cover.Y() + 0.15f);
        // (the gun's muzzle up the same way round)
        const Matrix4 held = Lowered(Vector3(0, 1, 0), -s.at.back, 1);
        CHECK(held.Rotate(-s.at.back).Y() > 0.1f);
    }
}

TEST_CASE("the cocking handle is drawn and pushed forward by the right hand", "[beltreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        CHECK(Pulled(true, Draw) == 0);
        CHECK(Pulled(true, Drawn) == Approx(Travel));
        CHECK(Pulled(true, Forward) == Approx(0).margin(1e-6));
        // forward with the hand: both moved by the same from back to forward
        const Vector3 was = RightHand(s.at, true, s.right, Drawn).Position();
        const Vector3 now = RightHand(s.at, true, s.right, Forward).Position();
        CHECK(Local(s.at, was - now).X() == Approx(Travel).margin(1e-4));
        CHECK(RightHand(s.at, true, s.right, Grip).Position().Distance(s.right.Position()) < 1e-4f);
        CHECK(RightHand(s.at, false, s.right, Drawn).Position().Distance(s.right.Position()) < 1e-6f);
    }
}

TEST_CASE("the left hand goes round the belt gun without a jump", "[beltreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        for (const bool open : {true, false})
        {
            const float end = Of(open).rest, step = 0.005f;
            Matrix4 was = LeftHand(s.at, open, s.rest, s.vest, s.wrist, 0);
            CHECK(was.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 1e-4f);
            for (float t = step; t <= end; t += step)
            {
                const Matrix4 now = LeftHand(s.at, open, s.rest, s.vest, s.wrist, t);
                INFO("open " << open << " at " << t);
                // (no faster than 4 m/s, nor 20 degrees in a step)
                REQUIRE(now.FastTransform(s.wrist).Distance(was.FastTransform(s.wrist)) < 4 * step);
                REQUIRE(now.DirectionAside().DotProduct(was.DirectionAside()) > 0.94f);
                REQUIRE(now.DirectionUp().DotProduct(was.DirectionUp()) > 0.94f);
                REQUIRE(now.DirectionAside().Size() == Approx(1).margin(1e-3));
                was = now;
            }
            CHECK(was.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 0.01f);
        }
    }
}

TEST_CASE("the left hand waits for the right one to be back on the grip", "[beltreload][weapon]")
{
    const Setup s = Gun(1);
    CHECK(Start > Grip + 0.1f);
    for (float t = 0; t <= Start; t += 0.05f)
    {
        CHECK(LeftHand(s.at, true, s.rest, s.vest, s.wrist, t).Position().Distance(s.rest.Position()) < 1e-4f);
    }
    CHECK(LeftHand(s.at, true, s.rest, s.vest, s.wrist, Open.cover).Position().Distance(s.rest.Position()) > 0.05f);
}

TEST_CASE("half round, the belt gun's hands are the same", "[beltreload][weapon]")
{
    const Setup a = Gun(1), b = Gun(-1);
    for (const bool open : {true, false})
    {
        for (float t = 0; t < Of(open).rest; t += 0.1f)
        {
            const Vector3 p = LeftHand(a.at, open, a.rest, a.vest, a.wrist, t).FastTransform(a.wrist);
            const Vector3 q = LeftHand(b.at, open, b.rest, b.vest, b.wrist, t).FastTransform(b.wrist);
            CHECK(Local(a.at, p).Distance(Local(b.at, q)) < 1e-3f);
        }
    }
}

TEST_CASE("nearly empty, the tray is swept and the new belt laid on it", "[beltreload][weapon]")
{
    const Setup s = Gun(1);
    Matrix4 box = MIdentity;
    box.SetPosition(Vector3(0, -1, 0));
    const auto seen = [&](float t, int left, int fresh)
    {
        std::string rounds;
        for (int n = 1; n <= s.at.rounds; n++)
        {
            rounds += RoundAt(s.at, true, n, left, fresh, box, t).shown ? char('0' + n) : '-';
        }
        return rounds;
    };
    CHECK(seen(0, 3, 100) == "123-----");
    CHECK(seen(Open.sweep, 3, 100) == "123-----");
    CHECK(seen(Open.swept, 3, 100) == "--------");
    CHECK(RoundAt(s.at, true, 1, 3, 100, box, Open.swept - 0.1f).moved.Position().Z() < -0.05f); // (off to the left)
    CHECK(seen(Open.out, 0, 100) == "------78"); // two stick out of the new box
    CHECK(seen((Open.belt + Open.laid) / 2 + 0.05f, 0, 100) == "---45678");
    CHECK(seen(Open.laid, 0, 100) == "12345678");
    CHECK(seen(Open.rest, 0, 4) == "1234----"); // (a belt of four)
    CHECK(RoundAt(s.at, true, 7, 0, 100, box, Open.out).moved.Position().Y() == Approx(-1));
    CHECK(RoundAt(s.at, true, 1, 0, 100, box, Open.laid).moved.Position().Y() == Approx(0).margin(1e-6));
}

TEST_CASE("with more left, five rounds stay and the box takes the others", "[beltreload][weapon]")
{
    const Setup s = Gun(1);
    Matrix4 box = MIdentity;
    box.SetPosition(Vector3(0, -1, 0));
    for (float t = 0; t < Quick.rest; t += 0.05f)
    {
        for (int n = 1; n <= s.at.rounds; n++)
        {
            const Round round = RoundAt(s.at, false, n, 40, 100, box, t);
            CHECK(round.shown == (n <= Tray || BoxShown(false, t)));
            CHECK(round.moved.Position().Y() == Approx(n <= Tray ? 0 : -1));
        }
    }
    CHECK_FALSE(RoundAt(s.at, false, 7, 6, 100, box, 0).shown);
    CHECK(BoxInHand(false, Quick.box));
    CHECK_FALSE(BoxShown(false, Quick.gone));
    CHECK(BoxInHand(false, Quick.out));
    CHECK_FALSE(BoxInHand(false, Quick.in));
}

namespace
{
// The M249: its box under the receiver, thirteen rounds of its belt to be seen
Setup Saw(float turned)
{
    Setup s = Gun(turned);
    const auto v = [&](float x, float y, float z) { return s.at.To(x, y, z); };
    s.at.hinge = v(-0.034f, 0.107f, -0.0185f);
    s.at.tip = v(-0.0087f, 0.0867f, 0.0519f);
    s.at.cover = v(0.184f, 0.116f, -0.053f);
    s.at.box = v(0.023f, -0.0165f, -0.0135f);
    s.at.boxHalf = 0.0835f;
    s.at.rounds = 13;
    const float heights[] = {0, .103f, .103f, .103f, .102f, .099f, .0935f, .086f, .0785f, .071f, .063f, .056f, .048f, .041f};
    const float across[] = {0,       -.024f,  -.032f, -.040f,  -.048f, -.0555f, -.061f,
                            -.0645f, -.067f, -.070f, -.072f, -.0735f, -.076f, -.078f};
    for (int n = 1; n <= s.at.rounds; n++)
    {
        s.at.round[n] = v(0.0235f, heights[n], across[n]);
    }
    return s;
}
} // namespace

TEST_CASE("the M249's longer belt and the box under it are worked the same way", "[beltreload][weapon]")
{
    CHECK(Gun(1).at.BoxAtSide());
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Saw(turned);
        CHECK_FALSE(s.at.BoxAtSide());
        for (const bool open : {true, false})
        {
            Matrix4 was = LeftHand(s.at, open, s.rest, s.vest, s.wrist, 0);
            constexpr float Step = 0.005f;
            for (float t = Step; t <= Of(open).rest; t += Step)
            {
                const Matrix4 now = LeftHand(s.at, open, s.rest, s.vest, s.wrist, t);
                INFO("open " << open << " at " << t);
                REQUIRE(now.FastTransform(s.wrist).Distance(was.FastTransform(s.wrist)) < 4 * Step);
                was = now;
            }
        }
        // (two of the new belt stick out of its box, the rest come with the hand)
        const auto seen = [&](float t)
        {
            int n = 0;
            for (int i = 1; i <= s.at.rounds; i++)
            {
                n += RoundAt(s.at, true, i, 0, 200, MIdentity, t).shown;
            }
            return n;
        };
        CHECK(seen(Open.out) == 2);
        CHECK(seen(Open.laid) == 13);
    }
}

TEST_CASE("a sight over the cover's hinge keeps it from opening into the barrel", "[beltreload][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Place at = Saw(turned).at;
        CHECK(Opens(at, at.To(0.09f, 0.2f, 0), CoverAngle) == Approx(CoverAngle)); // (an ACOG's, behind it)
        const float angle = Opens(at, at.To(-0.062f, 0.123f, 0), CoverAngle);      // (the AN/PVS-4's front)
        CHECK(angle > 0.7f);
        CHECK(angle < 1.1f);
    }
}

TEST_CASE("a stoppage's drill: the steps come one after the other", "[beltreload][weapon][stoppage]")
{
    const Times& d = Drill;
    const float steps[] = {0,      Grip,    d.cover, d.opened, d.lift, d.lifted, d.sweep, d.swept, d.close,
                           d.closed, d.dry, d.cock,  d.cock + Grip, d.cover2, d.opened2, d.belt, d.laid, d.top,
                           d.shut, d.rest};
    for (size_t i = 1; i < std::size(steps); i++)
    {
        INFO("step " << i);
        CHECK(steps[i] > steps[i - 1]);
    }
}

TEST_CASE("a stoppage's drill opens the cover twice and cocks the gun twice", "[beltreload][weapon][stoppage]")
{
    const Place gun = Gun(1).at;
    const Times& d = Drill;
    CHECK(Cover(gun, Clearing, Grip) == 0);
    CHECK(Cover(gun, Clearing, d.lifted) == Approx(CoverAngle));
    CHECK(Cover(gun, Clearing, d.dry) == Approx(0).margin(1e-5));
    CHECK(Cover(gun, Clearing, d.laid) == Approx(CoverAngle));
    CHECK(Cover(gun, Clearing, d.rest) == Approx(0).margin(1e-5));
    CHECK(Pulled(Clearing, Drawn) == Approx(Travel));
    CHECK(Pulled(Clearing, d.dry) == 0);
    CHECK(Pulled(Clearing, d.cock + Drawn) == Approx(Travel));
    // canted to the left only while the tray is swept
    CHECK(Cant(Clearing, d.opened) == 0);
    CHECK(Cant(Clearing, (d.sweep + d.swept) / 2) == Approx(SweepCant));
    CHECK(Cant(Clearing, d.closed) == 0);
    CHECK(Cant(true, (d.sweep + d.swept) / 2) == 0);
}

TEST_CASE("a stoppage's drill draws the belt back into its box and lays it on again", "[beltreload][weapon][stoppage]")
{
    const Place gun = Gun(1).at;
    const Times& d = Drill;
    const int left = 50;
    CHECK(BoxShown(Clearing, d.swept));
    CHECK_FALSE(BoxInHand(Clearing, d.swept));
    for (int n = 1; n <= gun.rounds; n++)
    {
        INFO("round " << n);
        CHECK(RoundAt(gun, Clearing, n, left, left, MIdentity, d.lift).shown);
        CHECK(RoundAt(gun, Clearing, n, left, left, MIdentity, d.sweep).shown == (n > gun.Laid()));
        CHECK(RoundAt(gun, Clearing, n, left, left, MIdentity, d.rest).shown);
    }
}

TEST_CASE("a stoppage's drill moves the hands without a jump", "[beltreload][weapon][stoppage]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Setup s = Gun(turned);
        const float step = 0.005f;
        Matrix4 left = LeftHand(s.at, Clearing, s.rest, s.vest, s.wrist, 0);
        Matrix4 right = RightHand(s.at, Clearing, s.right, 0);
        for (float t = step; t <= Drill.rest; t += step)
        {
            const Matrix4 l = LeftHand(s.at, Clearing, s.rest, s.vest, s.wrist, t);
            const Matrix4 r = RightHand(s.at, Clearing, s.right, t);
            INFO("at " << t);
            REQUIRE(l.FastTransform(s.wrist).Distance(left.FastTransform(s.wrist)) < 4 * step);
            REQUIRE(l.DirectionAside().DotProduct(left.DirectionAside()) > 0.94f);
            REQUIRE(r.FastTransform(s.wrist * -1).Distance(right.FastTransform(s.wrist * -1)) < 4 * step);
            left = l, right = r;
        }
        CHECK(left.FastTransform(s.wrist).Distance(s.rest.FastTransform(s.wrist)) < 0.01f);
        CHECK(right.FastTransform(s.wrist * -1).Distance(s.right.FastTransform(s.wrist * -1)) < 0.01f);
    }
}

TEST_CASE("BeltReload: a hinged sight swings out in the cover's first turn and home in its last", "[weapons][belt]")
{
    const float open = CoverAngle;
    CHECK(SightSwing(0, open) == 0.0f);
    CHECK(SightSwing(open * SightSwingUntil, open) == Catch::Approx(1.0f));
    CHECK(SightSwing(open, open) == Catch::Approx(1.0f));
    const float half = SightSwing(open * SightSwingUntil / 2, open);
    CHECK(half > 0.3f);
    CHECK(half < 0.7f);
    CHECK(SightSwing(0.1f, 0) == 0.0f);
    // (about an axis along the gun through the hinge: the hinge stays, the top goes out)
    const Vector3 hinge(-0.022f, 0.08f, 0.016f), along(0, 0, -1);
    const Matrix4 m = TurnedAbout(hinge, along, 3.14159265f / 2);
    CHECK(m.FastTransform(hinge).Distance(hinge) < 1e-5f);
    const Vector3 top = m.FastTransform(hinge + Vector3(0, 0.1f, 0));
    CHECK(std::abs(top.Y() - hinge.Y()) < 1e-4f);
    CHECK(std::abs(top.X() - hinge.X()) == Catch::Approx(0.1f).margin(1e-4f));
}
