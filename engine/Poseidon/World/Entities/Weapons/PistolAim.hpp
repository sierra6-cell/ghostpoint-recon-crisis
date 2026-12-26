#pragma once

// A pistol brought down to the level of his aim while he looks along its sights or
// fires it: kneeling, Ghost Recon's ready pose holds it up before his face, which
// stays for the rest of the time (the owner 12-26).

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>

namespace Poseidon::PistolAim
{
using Foundation::Vector3;

constexpr float Time = 0.2f;     // seconds, down to the aim or back up
constexpr float Hold = 1.5f;     // seconds aimed after his last shot
constexpr float Steepest = 1.4f; // radians: no more than this brought down

// How far it is turned down to the level (radians), pointing `muzzle` (model
// space, y up): its own rise, none if it points level or down.
inline float Angle(const Vector3& muzzle)
{
    const float level = std::sqrt(muzzle.X() * muzzle.X() + muzzle.Z() * muzzle.Z());
    if (level < 1e-4f && muzzle.Y() <= 0)
    {
        return 0;
    }
    return std::clamp(std::atan2(muzzle.Y(), level), 0.0f, Steepest);
}

// How far it is on its way down, a step of `dt` on from `now`, `aiming` or not.
inline float Step(float now, bool aiming, float dt)
{
    return std::clamp(now + (aiming ? dt : -dt) / Time, 0.0f, 1.0f);
}

// Aimed: looking along its sights, or a shot fired `sinceShot` seconds ago (less
// than 0: none).
inline bool Aiming(bool sights, float sinceShot)
{
    return sights || (sinceShot >= 0 && sinceShot < Hold);
}
} // namespace Poseidon::PistolAim
