#pragma once

// The weapon held low, the muzzle to the ground before him (double Ctrl; the owner 12-14).

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>

namespace Poseidon::WeaponLowering
{
using Foundation::Matrix4;
using Foundation::Vector3;

constexpr float Down = 0.75f;    // radians, the muzzle down from where it is aimed
constexpr float Steepest = 1.2f; // radians: no further down than this, looking down
constexpr float Time = 0.35f;    // seconds, down or up
constexpr float Ready = 0.15f;   // of the way down at most: he can fire

// How far down, aiming `elevation` up.
inline float Angle(float elevation)
{
    return std::clamp(Steepest + elevation, 0.0f, Down);
}

// What takes the weapon and both hands down, turned about `shoulder` (the right
// one, where the stock is): `front` ahead of him.
inline Matrix4 Turn(const Vector3& shoulder, const Vector3& front, float angle)
{
    Matrix4 turn = Matrix4(MIdentity);
    Vector3 ahead(front.X(), 0, front.Z());
    if (angle <= 0 || ahead.SquareSize() < 1e-6f)
    {
        return turn;
    }
    ahead.Normalize();
    const float c = std::cos(angle), s = std::sin(angle);
    const auto tilt = [&](const Vector3& v)
    {
        const float f = v.DotProduct(ahead), y = v.Y();
        return v + ahead * (f * c + y * s - f) + Vector3(0, y * c - f * s - y, 0);
    };
    turn.SetDirectionAside(tilt(Vector3(1, 0, 0)));
    turn.SetDirectionUp(tilt(Vector3(0, 1, 0)));
    turn.SetDirection(tilt(Vector3(0, 0, 1)));
    turn.SetPosition(shoulder - tilt(shoulder));
    return turn;
}
} // namespace Poseidon::WeaponLowering
