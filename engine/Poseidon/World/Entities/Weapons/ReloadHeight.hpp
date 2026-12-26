#pragma once

// The weapon kept up as it is reloaded: where it goes, from how he holds it
// aiming and how the reload's animation has it.

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>

// Ghost Recon's reload takes the weapon down to the waist (20 cm under where it
// began, prone with the muzzle in the ground): out of his own sight, the
// magazine's change with it. It stays before his chest instead, a little ahead,
// the muzzle up, where he sees what he does (the owner 12-14).
namespace Poseidon::ReloadHeight
{
using Foundation::Matrix4;
using Foundation::Vector3;

// How much of the animation's drop is taken out: 0 as animated, 1 none of it left.
constexpr float Keep = 0.9f;

constexpr float Up = 0.08f, Ahead = 0.12f;         // metres, from where it is aiming
constexpr float GripUp = 0.13f, GripAhead = 0.24f; // with the magazine in the pistol grip (the Uzi's): nearer to him
constexpr float ProneAhead = 0.05f, GripProneAhead = 0.12f; // prone, as far as his left arm reaches the magazine
constexpr float Muzzle = 0.314f;                   // radians up
constexpr float Turned = 0.6f;                     // of the way to that from the animation's turn
constexpr float Rise = 0.35f, Lower = 0.32f;       // seconds, at the reload's ends
constexpr float At = 0.16f, Away = 0.40f;          // metres: the left hand goes with the weapon within, not beyond

struct Place
{
    Matrix4 gun; // the weapon's bone
    Vector3 eye;
};

// The weapon's bone for `now` (as animated) with `aiming` how the animation
// begins; `middle`: the weapon's middle on its bone; `by` 0..1. Ahead is told
// from where the weapon is before the eye, not from the model's axes (the engine
// turns animations half round).
inline Matrix4 Raised(const Place& now, const Place& aiming, const Vector3& middle, float up, float ahead, float by)
{
    const Vector3 held = aiming.gun.FastTransform(middle) - aiming.eye;
    Vector3 front(held.X(), 0, held.Z());
    if (by <= 0 || front.SquareSize() < 1e-6f)
    {
        return now.gun;
    }
    front.Normalize();
    const Vector3 was = now.gun.FastTransform(middle);
    Vector3 move = (held + Vector3(0, up, 0) + front * ahead - (was - now.eye)) * (Keep * by);
    move = Vector3(move.X(), std::max(move.Y(), 0.0f), move.Z()); // (never down)

    // the muzzle up from as he aims: front to up, about the line across him
    const float c = std::cos(Muzzle), s = std::sin(Muzzle), t = Turned * by;
    const auto tilt = [&](const Vector3& v)
    {
        const float f = v.DotProduct(front), y = v.Y();
        return v + front * (f * c - y * s - f) + Vector3(0, y * c + f * s - y, 0);
    };
    const float way = now.gun.DirectionAside().DotProduct(now.gun.DirectionUp().CrossProduct(now.gun.Direction()));
    const Vector3 dir =
        (now.gun.Direction().Normalized() * (1 - t) + tilt(aiming.gun.Direction().Normalized()) * t).Normalized();
    Vector3 top = now.gun.DirectionUp().Normalized() * (1 - t) + tilt(aiming.gun.DirectionUp().Normalized()) * t;
    top = (top - dir * top.DotProduct(dir)).Normalized();
    Matrix4 gun = now.gun;
    gun.SetDirection(dir);
    gun.SetDirectionUp(top);
    gun.SetDirectionAside(top.CrossProduct(dir) * (way < 0 ? -1.0f : 1.0f));
    gun.SetPosition(Vector3(0, 0, 0));
    gun.SetPosition(was + move - gun.Rotate(middle));
    return gun;
}

// How far back toward him the weapon comes (metres, level, against `front`) so
// that the left wrist, `reach` from its shoulder, is no further than BentReach
// of the arm's `length`: held by the front (a foregrip) and up before him, the
// arm would be straight, its elbow locked (the owner 12-15).
constexpr float BentReach = 0.94f, BackMost = 0.16f;
inline float Back(const Vector3& reach, const Vector3& front, float length)
{
    const Vector3 level(front.X(), 0, front.Z());
    const float most = length * BentReach, over = reach.SquareSize() - most * most;
    if (over <= 0 || level.SquareSize() < 1e-6f)
    {
        return 0;
    }
    const float ahead = reach.DotProduct(level.Normalized()), left = ahead * ahead - over;
    return std::clamp(left > 0 ? ahead - std::sqrt(left) : ahead, 0.0f, BackMost);
}

// How far the left hand goes with the weapon, its wrist `off` metres from where
// it holds it.
inline float HandGoes(float off)
{
    const float x = std::clamp((off - At) / (Away - At), 0.0f, 1.0f);
    return 1 - x * x * (3 - 2 * x);
}
} // namespace Poseidon::ReloadHeight
