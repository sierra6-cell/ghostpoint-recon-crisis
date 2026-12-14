#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Entities/Weapons/WeaponLowering.hpp>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Matrix4;
using Foundation::Vector3;

TEST_CASE("WeaponLowering: the muzzle goes down about the shoulder, either way he faces", "[weapon]")
{
    const Vector3 shoulder(0.15f, 1.46f, 0.04f);
    for (const Vector3& front : {Vector3(0, 0, 1), Vector3(0, 0, -1), Vector3(0.6f, 0, -0.8f)})
    {
        const Matrix4 turn = WeaponLowering::Turn(shoulder, front, WeaponLowering::Down);
        CHECK(turn.FastTransform(shoulder).Distance(shoulder) < 1e-4f);
        const Vector3 muzzle = turn.FastTransform(shoulder + front * 0.7f);
        CHECK(shoulder.Y() - muzzle.Y() == Approx(0.7f * std::sin(WeaponLowering::Down)).margin(1e-4));
        CHECK((muzzle - shoulder).DotProduct(front) > 0.4f);
        // (a turn: nothing stretched or mirrored)
        CHECK(muzzle.Distance(shoulder) == Approx(0.7f).margin(1e-4));
        CHECK(turn.DirectionAside().CrossProduct(turn.DirectionUp()).DotProduct(turn.Direction()) == Approx(1).margin(1e-4));
    }
}

TEST_CASE("WeaponLowering: looking down, not into his own legs; by nothing, unchanged", "[weapon]")
{
    CHECK(WeaponLowering::Angle(0) == Approx(WeaponLowering::Down));
    CHECK(WeaponLowering::Angle(0.8f) == Approx(WeaponLowering::Down));
    CHECK(WeaponLowering::Angle(-0.9f) + 0.9f <= WeaponLowering::Steepest + 1e-4f);
    CHECK(WeaponLowering::Angle(-1.5f) == 0);
    const Vector3 p(0.3f, 1.2f, 0.5f);
    CHECK(WeaponLowering::Turn(p, Vector3(0, 0, 1), 0).FastTransform(Vector3(1, 2, 3)).Distance(Vector3(1, 2, 3)) < 1e-5f);
}
