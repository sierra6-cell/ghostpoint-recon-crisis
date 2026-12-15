#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/ReloadHeight.hpp>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Matrix4;
using Foundation::Vector3;

namespace
{
// The standing reload: the weapon 38 cm under the eye and its muzzle (-x of the
// bone) down, from 21 cm aiming. `turned` -1: as the engine turns it.
struct Pose
{
    ReloadHeight::Place now, aiming;
    Vector3 front, muzzle;
};

Matrix4 Gun(const Vector3& muzzle, const Vector3& at, float turned)
{
    Matrix4 gun = Matrix4(MIdentity);
    const Vector3 aside = -muzzle.Normalized() * turned;
    Vector3 top = Vector3(0, 1, 0);
    top = (top - aside * top.DotProduct(aside)).Normalized();
    gun.SetDirectionAside(aside);
    gun.SetDirectionUp(top);
    gun.SetDirection(aside.CrossProduct(top));
    gun.SetPosition(at);
    return gun;
}

Pose Standing(float turned)
{
    Pose p;
    p.front = Vector3(0, 0, -turned);
    p.muzzle = Vector3(-turned, 0, 0);
    const Vector3 eye(0, 1.5f, 0);
    p.now = {Gun(p.front * 0.94f - Vector3(0, 0.30f, 0), eye + p.front * 0.16f - Vector3(0, 0.38f, 0), turned), eye};
    p.aiming = {Gun(p.front, eye + p.front * 0.23f - Vector3(0, 0.21f, 0), turned), eye};
    return p;
}
} // namespace

TEST_CASE("a weapon being reloaded stays up before him, its muzzle up", "[reloadheight][weapon]")
{
    for (const float turned : {1.0f, -1.0f})
    {
        const Pose p = Standing(turned);
        const Vector3 middle(0, 0, 0);
        const Matrix4 gun =
            ReloadHeight::Raised(p.now, p.aiming, middle, ReloadHeight::Up, ReloadHeight::Ahead, 1);
        const Vector3 at = gun.FastTransform(middle) - p.now.eye;
        INFO("turned " << turned);
        CHECK(at.Y() > -0.17f);
        CHECK(at.Y() < -0.10f);
        CHECK(at.DotProduct(p.front) > 0.30f);
        CHECK(at.DotProduct(p.front) < 0.38f);
        const Vector3 muzzle = gun.Rotate(p.muzzle);
        CHECK(muzzle.Y() > 0);
        CHECK(muzzle.DotProduct(p.front) > 0.95f);
        // (turned, not stretched or mirrored)
        CHECK(gun.DirectionAside().DotProduct(gun.DirectionUp().CrossProduct(gun.Direction())) == Approx(1).margin(1e-3));
    }
}

TEST_CASE("a weapon being reloaded is as animated at the ends, and never lowered", "[reloadheight][weapon]")
{
    Pose p = Standing(-1);
    const Vector3 middle(0.1f, 0.2f, 0.3f);
    CHECK(ReloadHeight::Raised(p.now, p.aiming, middle, 0.08f, 0.12f, 0).Position().Distance(p.now.gun.Position()) < 1e-6f);
    p.now.gun.SetPosition(p.now.eye);
    const float was = p.now.gun.FastTransform(middle).Y();
    CHECK(ReloadHeight::Raised(p.now, p.aiming, middle, 0.08f, 0.12f, 1).FastTransform(middle).Y() >= was - 1e-4f);
    CHECK(ReloadHeight::HandGoes(0.05f) == Approx(1));
    CHECK(ReloadHeight::HandGoes(0.6f) == Approx(0));
}

TEST_CASE("a weapon held far out comes back until the left elbow is bent", "[reloadheight][weapon]")
{
    const Vector3 front(0, -0.2f, -0.5f), level(0, 0, -1); // (its height does not matter)
    const float length = 0.5f, most = length * ReloadHeight::BentReach;
    CHECK(ReloadHeight::Back(Vector3(0.1f, -0.1f, -0.3f), front, length) == 0);
    for (const float far_ : {0.46f, 0.50f, 0.55f})
    {
        const Vector3 reach(0.1f, -0.1f, -far_);
        const float back = ReloadHeight::Back(reach, front, length);
        CHECK(back > 0);
        CHECK((reach - level * back).Size() == Approx(most).margin(1e-4));
    }
    CHECK(ReloadHeight::Back(Vector3(0, 0, -2), front, length) <= ReloadHeight::BackMost);
}
