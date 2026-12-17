#pragma once

// A pump worked by the left hand, which holds the weapon by it while its muzzle
// is the one to fire (the MasterKey under an M4 or M16): after each shot drawn
// back, the case thrown out there, and pushed forward again; once after its
// shells are loaded. It can fire only after that (Magazine::_reload).
// (Man::SimulatePump, Man::LeftArmPump; the part "..._masterkey_pump")

#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>
#include <algorithm>

namespace Poseidon::PumpAction
{
using Foundation::Matrix4;
using Foundation::Vector3;

constexpr float Cycle = 0.8f; // seconds from the shot until it is forward again (the config's reloadTime)
constexpr float Draw = 0.17f, Drawn = 0.37f, Push = 0.44f, Shut = 0.65f;
constexpr float BackSound = 0.20f, ForwardSound = 0.50f;
constexpr float Travel = 0.07f;        // metres it comes back
constexpr float Take = 0.35f;          // seconds for the hand to be on it, its muzzle chosen
constexpr float Rear = 0.030f;         // the middle of the hand, ahead of the pump's rear end
constexpr float ShoulderAhead = 0.10f; // the most the shoulder comes forward for it

// How far back it is, 0 to 1.
inline float Back(float t)
{
    using MagazineGripping::BoltCatch::Smooth;
    return t <= 0 || t >= Cycle ? 0 : Smooth(Draw, Drawn, t) * (1 - Smooth(Push, Shut, t));
}

// How far through it he is, `t` a moment ago: no further than leaves the weapon
// ready to fire as it ends (`reload` the seconds until it is; 0: with no round left).
inline float Next(float t, float dt, float reload)
{
    return reload > 0 ? std::max(t, Cycle - reload) : t + dt;
}

// The left hand as it holds the fore-end (`held`, turned so), round a pump of
// half thickness `half` about `spot` instead.
inline Matrix4 Hand(const Matrix4& held, const Vector3& wrist, const Vector3& spot, float half)
{
    using namespace MagazineGripping;
    const Vector3 fingers = held.DirectionAside().Normalized() * (wrist.X() < 0 ? -1.0f : 1.0f);
    const Vector3 palm = -held.DirectionUp().Normalized();
    Matrix4 hand = held;
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(spot - fingers * Foregrip::Along - palm * (Foregrip::Thick + half) - hand.Rotate(wrist));
    return hand;
}
} // namespace Poseidon::PumpAction
