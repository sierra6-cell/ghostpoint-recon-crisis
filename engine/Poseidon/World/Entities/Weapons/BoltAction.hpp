#pragma once

// A bolt action worked by the right hand (the owner 12-12: the M24's, the hunting
// rifle's): after a shot the bolt turned up, drawn back (the case thrown out
// only then), pushed home and turned down; and in a reload, the rifle left in
// the left hand, held open while the rounds go in one by one.
// (Man::RightArmBolt; the weapon's part "bolt", WeaponType::TurnBolt)

#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>
#include <algorithm>
#include <cmath>

namespace Poseidon::BoltAction
{
using Foundation::Matrix4;
using Foundation::Vector3;

// Seconds from the shot: the time between shots, when the bolt is all the way
// back, and until when a reload can go on from it.
constexpr float Cycle = 1.6f, Eject = 0.68f, Join = 0.69f;
// A reload's, whatever its gesture's length: these many seconds of it
constexpr float ReloadTime = 4.78f;
constexpr int Rounds = 5;
constexpr float FirstRound = 1.75f, RoundTime = 0.37f;
// When the bolt's own sounds start (the owner 12-14: they came after the movement). Each
// recording is heard some way in: the opening's knob from 0.10 s and its slide
// 0.28 to 0.43 s, the closing's slide home 0.17 to 0.24 s and knob 0.27 to 0.34 s.
constexpr float OpenSound = 0.25f, CloseSound = 3.99f, ShotCloseSound = 1.05f;
constexpr float Travel = 0.105f;  // metres the bolt comes back
constexpr float Quarter = 1.5707963f; // it turns up

// How far the bolt is turned up and drawn back (0..1), and where the right hand
// is: parts of 1, the pistol grip the rest.
struct Motion
{
    float open = 0, back = 0;
    float knob = 0, load = 0, pouch = 0;
    float press = 0; // a round pushed down (0..1)
};

inline float Step(float from, float to, float t)
{
    return MagazineGripping::BoltCatch::Smooth(from, to, t);
}

inline Motion AfterShot(float t)
{
    Motion m;
    if (t <= 0 || t >= Cycle)
    {
        return m;
    }
    m.open = Step(0.36f, 0.50f, t) * (1 - Step(1.30f, 1.43f, t));
    m.back = Step(0.52f, Eject, t) * (1 - Step(1.08f, 1.28f, t));
    m.knob = Step(0.08f, 0.34f, t) * (1 - Step(1.43f, Cycle, t));
    return m;
}

inline Motion Reload(float t)
{
    Motion m;
    if (t <= 0 || t >= ReloadTime)
    {
        return m;
    }
    // (opened as after a shot: one right after the last round goes on from it)
    m.open = Step(0.36f, 0.50f, t) * (1 - Step(4.26f, 4.39f, t));
    m.back = Step(0.52f, Eject, t) * (1 - Step(3.98f, 4.22f, t));
    const float pouch = Step(0.78f, 1.15f, t), load = Step(1.30f, 1.70f, t), again = Step(3.62f, 3.94f, t);
    m.knob = Step(0.08f, 0.34f, t) * (1 - pouch) + again * (1 - Step(4.42f, 4.75f, t));
    m.pouch = pouch * (1 - load);
    m.load = load * (1 - again);
    const float since = t - FirstRound;
    if (since > 0 && since < Rounds * RoundTime)
    {
        m.press = std::sin(3.14159265f * std::fmod(since, RoundTime) / RoundTime);
    }
    return m;
}

// The weapon's: the bolt's axis (its front end), the middle of its knob, closed,
// and the way back along the bore; in the model's frame. (Right is told from
// `back`, as in BoltHandle::Hand.)
struct Place
{
    Vector3 axis, knob, back;
    float lift = Quarter; // (how far it turns up: the L96A1's 60 degrees)
};

// `v` turned by `angle` about the bore, what is to the right going up.
inline Vector3 Turn(const Vector3& back, const Vector3& v, float angle)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float c = std::cos(angle), s = std::sin(angle);
    const float x = v.DotProduct(back), y = v.DotProduct(up), z = v.DotProduct(right);
    return back * x + up * (y * c + z * s) + right * (z * c - y * s);
}

// The bolt out of its closed place.
inline Matrix4 Bolt(const Place& at, const Motion& m)
{
    const float angle = at.lift * m.open;
    Matrix4 moved = MIdentity;
    moved.SetDirectionAside(Turn(at.back, Vector3(1, 0, 0), angle));
    moved.SetDirectionUp(Turn(at.back, Vector3(0, 1, 0), angle));
    moved.SetDirection(Turn(at.back, Vector3(0, 0, 1), angle));
    moved.SetPosition(at.axis - Turn(at.back, at.axis, angle) + at.back * (Travel * m.back));
    return moved;
}

// Its end cap's (the L96A1's): back with it, not turned.
inline Matrix4 Slide(const Place& at, const Motion& m)
{
    Matrix4 moved = MIdentity;
    moved.SetPosition(at.back * (Travel * m.back));
    return moved;
}

// The right hand, in the model's frame, from `rest` (as it has the pistol grip).
// `low`: prone, the pouch not under the ground.
inline Matrix4 Hand(const Matrix4& rest, const Place& at, const Motion& m, bool low)
{
    const Vector3 up(0, 1, 0), right = at.back.CrossProduct(up);
    // (the point of the hand, as it has the grip, that takes the knob: between
    // the thumb and the first finger)
    const Vector3 fist = at.back * MagazineGripping::BoltHandle::Fist + up * 0.03f;
    const float grip = 1 - m.knob - m.load - m.pouch;
    const Vector3 knob = Bolt(at, m).FastTransform(at.knob);
    const Vector3 load = at.axis + at.back * 0.125f + up * (0.035f - 0.016f * m.press) + right * 0.052f;
    const Vector3 pouch = at.back * 0.2375f - up * (low ? 0.08f : 0.24f) + right * 0.0975f;
    const float off = 0.10f * (m.knob * grip + (m.knob + m.pouch) * m.load); // (clear of the stock on its way)
    const Vector3 to = fist * grip + knob * m.knob + load * m.load + pouch * m.pouch + right * off;
    // (palm half down on the closed bolt, over with it as it turns, 1 rad at the port)
    const float roll = m.knob * (0.35f + 1.22f * m.open) + m.load * 1.15f + m.pouch * 0.5f;
    Matrix4 hand = rest;
    hand.SetDirectionAside(Turn(at.back, rest.DirectionAside(), roll));
    hand.SetDirectionUp(Turn(at.back, rest.DirectionUp(), roll));
    hand.SetDirection(Turn(at.back, rest.Direction(), roll));
    hand.SetPosition(Turn(at.back, rest.Position() - fist, roll) + to);
    return hand;
}
} // namespace Poseidon::BoltAction
