#pragma once

// What working the weapon does to the view along its sights: the bolt of a bolt
// action turned up, drawn back and pushed home, a handle pulled, a double
// magazine taken out, turned and pushed in. The view (and a scope before the
// eye) is nudged and settles again; the aim itself stays (Man::InsideCamera,
// Man::AimScopeWeapon).

#include <Poseidon/World/Entities/Weapons/BoltAction.hpp>
#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>

#include <algorithm>

namespace Poseidon::HandlingMotion
{
// Off its rest: to the right and up (screen heights, so a scope's magnified view
// moves no more on the screen than plain sights'), rolled over to the right (rad).
struct Push
{
    float right = 0, up = 0, roll = 0;

    Push operator+(const Push& with) const { return {right + with.right, up + with.up, roll + with.roll}; }
};

// The bolt, turned up and drawn back (BoltAction::Motion) by the right hand.
inline Push Bolt(const BoltAction::Motion& now)
{
    return {0.022f * now.back - 0.014f * now.open, 0.012f * now.open + 0.030f * now.back, -0.030f * now.open};
}

// A bolt handle or cocking handle, `pulled` (0..1) of its way back.
inline Push Handle(float pulled)
{
    return {0.020f * pulled, 0.026f * pulled, 0.018f * pulled};
}

// A bolt catch struck by the left hand, `since` seconds from the magazine's being in.
inline Push Slap(float since)
{
    using namespace MagazineGripping::BoltCatch;
    const float hit = Smooth(Beside, MagazineGripping::BoltCatch::Slap, since) *
                      (1 - Smooth(MagazineGripping::BoltCatch::Slap, Time, since));
    return {0.020f * hit, -0.008f * hit, 0.014f * hit};
}

// A fire selector turned, `since` seconds ago (below 0: not): as a bolt catch
// struck, but by a finger.
inline Push Click(float since)
{
    using MagazineGripping::BoltCatch::Smooth;
    constexpr float Pressed = 0.05f, Over = 0.15f;
    const float hit = since < 0 ? 0 : Smooth(0, Pressed, since) * (1 - Smooth(Pressed, Over, since));
    return {-0.009f * hit, -0.004f * hit, -0.007f * hit};
}

// A double magazine's flip, `t` of it done: pulled down out of the well between
// `reach` and `down`, the weapon lighter and tipped while it is turned, and
// pushed up into the well at `in`.
inline Push Flip(float t, float reach, float down, float in)
{
    using MagazineGripping::BoltCatch::Smooth;
    const float tug = Smooth(reach - 0.04f, reach + 0.06f, t) * (1 - Smooth(reach + 0.06f, down, t));
    const float held = Smooth(reach + 0.04f, down, t) * (1 - Smooth(in - 0.08f, in + 0.10f, t));
    const float home = Smooth(in - 0.07f, in, t) * (1 - Smooth(in, in + 0.14f, t));
    return {-0.010f * held, -0.032f * tug + 0.010f * held + 0.034f * home, -0.025f * held};
}

// The view following a push, a little springy: it goes past and settles.
class Spring
{
  public:
    void Step(const Push& to, float dt)
    {
        constexpr float Longest = 1 / 120.0f;
        for (float left = std::min(dt, 0.25f); left > 0; left -= Longest)
        {
            const float step = std::min(left, Longest);
            Axis(_at.right, _speed.right, to.right, step);
            Axis(_at.up, _speed.up, to.up, step);
            Axis(_at.roll, _speed.roll, to.roll, step);
        }
    }
    void Reset() { _at = _speed = Push(); }
    const Push& At() const { return _at; }

  private:
    static void Axis(float& at, float& speed, float to, float dt)
    {
        constexpr float Stiff = 24, Damping = 0.55f; // (rad/s; of critical)
        speed += (Stiff * Stiff * (to - at) - 2 * Damping * Stiff * speed) * dt;
        at += speed * dt;
    }
    Push _at, _speed;
};
} // namespace Poseidon::HandlingMotion
