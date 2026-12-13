#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Matrix4;
using Foundation::Vector3;

namespace
{
// The left hand in Ghost Recon's reload on the gun, and the M4's magazine there,
// as the files have them: the gun's muzzle to -x, its upright -z. `x` and `z`
// -1: as the engine turns them half round when it loads them.
struct Reload
{
    Matrix4 hold;
    Vector3 wrist, up, magazine;
    Vector3 back; // the way from the muzzle to the stock
    Vector3 left; // the soldier's
};

Reload Loaded(float turned)
{
    auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
    Reload r;
    r.hold = Matrix4(MIdentity);
    r.hold.SetDirectionAside(v(-0.8604f, 0.5032f, 0.0810f) * turned);
    r.hold.SetDirectionUp(v(-0.5070f, -0.8612f, -0.0353f));
    r.hold.SetDirection(v(0.0519f, -0.0715f, 0.9961f) * turned);
    r.wrist = v(0.6382f, 1.4202f, -0.0711f);
    r.up = v(0, 0, -1);
    r.magazine = v(-0.876f, 1.410f, 0.05f);
    r.back = v(1, 0, 0);
    r.left = v(0, -1, 0);
    return r;
}
} // namespace

TEST_CASE("the hand's wrist is behind the magazine it holds, to its left", "[magazinegrip][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Reload r = Loaded(turned);
        const Matrix4 hand = MagazineGripping::Grip(r.hold, r.wrist, r.up, r.magazine, 0.009f);
        const Vector3 wrist = hand.FastTransform(r.wrist) - r.magazine;
        INFO("turned " << turned << ": back " << wrist.DotProduct(r.back) << ", left " << wrist.DotProduct(r.left));
        CHECK(wrist.DotProduct(r.back) > 0.08f);
        CHECK(wrist.DotProduct(r.back) < 0.16f);
        CHECK(std::fabs(wrist.DotProduct(r.left)) > 0.03f);
        // a point of the hand where the fingers close, 13.5 cm out from the wrist
        // and under it: on the magazine
        const Vector3 closed = r.wrist + Vector3(0.135f * turned, -0.051f, 0);
        CHECK(hand.FastTransform(closed).Distance(r.magazine) < 0.001f);
    }
}

TEST_CASE("the hand holds the same with the animation turned half round", "[magazinegrip][weapon]")
{
    const Reload file = Loaded(1), engine = Loaded(-1);
    const Matrix4 a = MagazineGripping::Grip(file.hold, file.wrist, file.up, file.magazine, 0.009f);
    const Matrix4 b = MagazineGripping::Grip(engine.hold, engine.wrist, engine.up, engine.magazine, 0.009f);
    const Vector3 p(0.75f, 1.38f, -0.09f), q(-0.75f, 1.38f, 0.09f);
    const Vector3 at = a.FastTransform(p), turned = b.FastTransform(q);
    CHECK(turned.X() == Approx(-at.X()).margin(1e-4));
    CHECK(turned.Y() == Approx(at.Y()).margin(1e-4));
    CHECK(turned.Z() == Approx(-at.Z()).margin(1e-4));
}

TEST_CASE("the hand goes from the magazine to the bolt catch clear of the receiver, and strikes it", "[magazinegrip][weapon]")
{
    using namespace MagazineGripping::BoltCatch;
    for (const float turned : {1.0f, -1.0f})
    {
        const Reload r = Loaded(turned);
        const Matrix4 grip = MagazineGripping::Grip(r.hold, r.wrist, r.up, r.magazine, 0.009f);
        // up the gun and a little back, as the M4's catch from where its magazine is held
        const Vector3 at = r.magazine + r.up * 0.124f + r.back * 0.052f;
        CHECK(Hand(r.hold, r.wrist, r.up, grip, at, 0).Position().Distance(grip.Position()) < 1e-5f);
        const Vector3 knuckles = r.wrist + Vector3(KnucklesAlong * turned, -KnucklesThick, 0);
        for (const float t : {Slap, Time})
        {
            CHECK(Hand(r.hold, r.wrist, r.up, grip, at, t).FastTransform(knuckles).Distance(at) < 0.001f);
        }
        const Matrix4 beside = Hand(r.hold, r.wrist, r.up, grip, at, Beside);
        CHECK(beside.FastTransform(knuckles).Distance(at) == Approx(Clear).margin(1e-3));
        // off to the side his hand is on, away from the gun
        const float side = (grip.FastTransform(r.wrist) - r.magazine).DotProduct(r.left);
        CHECK((beside.FastTransform(knuckles) - at).DotProduct(r.left) * side > 0);
    }
}

TEST_CASE("the right hand racks the bolt handle and takes the grip again", "[magazinegrip][weapon]")
{
    using namespace MagazineGripping::BoltHandle;
    for (const float turned : {1.0f, -1.0f}) // (-1: a model turned half round)
    {
        auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
        const Vector3 back = v(1, 0, 0), tip = v(-0.063f, 0.0635f, 0.029f), fist = v(Fist, 0, 0);
        Matrix4 rest = MIdentity;
        rest.SetPosition(v(0.25f, -0.03f, 0));
        const Vector3 held = rest.InverseGeneral().FastTransform(fist);
        const Vector3 under = rest.InverseGeneral().FastTransform(fist + v(0, 0, -0.04f)); // (the fingers, to the left)
        CHECK(Hand(rest, tip, back, 0).Position().Distance(rest.Position()) < 1e-5f);
        CHECK(Hand(rest, tip, back, Time).Position().Distance(rest.Position()) < 1e-5f);
        const Matrix4 grab = Hand(rest, tip, back, Grab);
        CHECK(grab.FastTransform(held).Distance(tip + v(0, 0, PastTip)) < 1e-4f);
        // palm down: what was to the left under the hand now, his wrist still behind it
        CHECK((grab.FastTransform(under) - grab.FastTransform(held)).Distance(Vector3(0, -0.04f, 0)) < 1e-4f);
        CHECK((grab.Position() - tip).DotProduct(back) > 0.08f);
        const Matrix4 pulled = Hand(rest, tip, back, Back);
        CHECK((pulled.Position() - grab.Position()).Distance(back * Travel) < 1e-4f);
        // out to the right on the way, not through the receiver
        CHECK(Hand(rest, tip, back, Grab / 2).FastTransform(held).DotProduct(v(0, 0, 1)) > 0.06f);
    }
    CHECK(Pulled(Pull) == 0);
    CHECK(Pulled(Back) == Approx(Travel));
    CHECK(Pulled(Release + Home) == Approx(0).margin(1e-5));
}

TEST_CASE("the MP5's cocking handle: drawn back, up into its notch, slapped down", "[magazinegrip][weapon]")
{
    using namespace Poseidon::MagazineGripping;
    for (const float turned : {1.0f, -1.0f}) // (-1: turned half round, as the engine has the animations)
    {
        auto v = [&](float x, float y, float z) { return Vector3(x * turned, y, z * turned); };
        const CockingHandle::Place at{v(-0.109f, 0.072f, -0.027f), v(-0.033f, 0.092f, -0.016f), v(1, 0, 0)};
        Matrix4 hold = MIdentity;
        const Vector3 wrist(turned * -0.3f, 0, 0), up(0, 1, 0);
        CHECK(CockingHandle::Drawn(at, CockingHandle::Pull) == Catch::Approx(0).margin(1e-5));
        CHECK(CockingHandle::Drawn(at, CockingHandle::Back) == Catch::Approx(0.076f).margin(1e-4));
        CHECK(CockingHandle::Weight(0) == 0);
        CHECK(CockingHandle::Weight(CockingHandle::Back) == Catch::Approx(1));
        CHECK(CockingHandle::Weight(CockingHandle::Time) == Catch::Approx(0).margin(1e-5));
        // the hand goes back with the handle, then up with it
        auto draw = [&](float t) { return CockingHandle::Draw(hold, wrist, up, at, t).FastTransform(wrist); };
        const Vector3 back = draw(CockingHandle::Back) - draw(CockingHandle::Pull);
        CHECK(back.Distance(v(0.076f, 0, 0)) < 1e-3f);
        const Vector3 lifted = draw(CockingHandle::Up) - draw(CockingHandle::Back);
        CHECK(lifted.Y() == Catch::Approx(0.02f).margin(1e-3));
        // the slap comes down on it, and through
        auto slap = [&](float t) { return CockingHandle::Slap(hold, wrist, up, hold, at, t).FastTransform(wrist); };
        CHECK(slap(BoltCatch::Beside).Y() - slap(BoltCatch::Slap + 0.04f).Y() > 0.09f);
    }
}

TEST_CASE("a handle over the top is pulled back and let go, the weapon canted left", "[magazinegrip]")
{
    using namespace Poseidon::MagazineGripping;
    CHECK(OverTop::Pulled(0) == 0);
    CHECK(std::fabs(OverTop::Pulled(OverTop::Release - 0.001f) - OverTop::Travel) < 1e-4f);
    CHECK(OverTop::Pulled(OverTop::Time) < 1e-4f);

    // muzzle to -x, so right is back x up = +z
    const Vector3 back(1, 0, 0), up(0, 1, 0), pivot(0.1f, 0.2f, 0.3f);
    const Matrix4 roll = OverTop::Roll(back, up, pivot, OverTop::Cant);
    CHECK(roll.FastTransform(pivot).Distance(pivot) < 1e-5f);
    const Vector3 top = roll.Rotate(up);
    CHECK(top.DotProduct(back.CrossProduct(up)) < -0.2f); // to the left
    CHECK(std::fabs(top.Size() - 1) < 1e-5f);

    // the left hand a short weapon holds further back; not at the pouch
    const Vector3 rest(ShortFront::RestBack, ShortFront::RestUp, ShortFront::RestRight);
    CHECK(ShortFront::Weight(rest, back) == 1);
    CHECK(ShortFront::Weight(rest + Vector3(0.1f, -0.3f, 0), back) == 0);
}
