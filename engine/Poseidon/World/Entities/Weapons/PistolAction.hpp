#pragma once

// What moves on a pistol, and a rifle's fire selector: the hammer falls with the
// shot, the slide comes back over it, cocking it again, and goes home; after the
// last round it stays back until it is let go in the reload. The selector turns to
// the mode chosen.

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::PistolAction
{
using Foundation::Matrix4;
using Foundation::Vector3;

// Seconds from the shot: the hammer is down until Fall, the slide all the way back
// from Open, going home again from Shut on, there at Home. (A little slower than a
// real one's, to be seen.)
constexpr float Fall = 0.014f, Open = 0.038f, Shut = 0.050f, Home = 0.095f;
// The slide has the hammer cocked this far back (0..1).
constexpr float Cocks = 0.5f;
constexpr float Travel = 0.045f; // metres, where a pistol does not say

// How far back the slide is (0..1), `since` seconds after a shot (below 0: none),
// `held`: the last round's, it stays there.
inline float Slide(float since, bool held)
{
    if (since < 0)
    {
        return held ? 1.0f : 0.0f;
    }
    const float back = std::clamp((since - Fall) / (Open - Fall), 0.0f, 1.0f);
    return held ? back : std::min(back, std::clamp((Home - since) / (Home - Shut), 0.0f, 1.0f));
}

// How far the hammer is cocked (0: on the pin).
inline float Hammer(float since)
{
    if (since < 0 || since >= Open)
    {
        return 1;
    }
    return std::clamp((since - Fall) / (Open - Fall) / Cocks, 0.0f, 1.0f);
}

// Let go in the reload: `since` of the gesture after it (below 0: still held).
constexpr float LetGo = 0.02f;
inline float Released(float since)
{
    return std::clamp(1 - since / LetGo, 0.0f, 1.0f);
}

// The magazine in the left hand while the pistol is reloaded: out of the grip and
// into it straight, over Straight of the gesture, `Drop` metres; on from there (or
// up to there) as the hand has it, over Join more. Where it is not there, in the
// middle: at the pouch.
constexpr float Straight = 0.05f, Join = 0.05f, Drop = 0.12f;
struct Pouch
{
    float from, to;
};
constexpr Pouch AtPouch[3] = {{0.26f, 0.52f}, {0.29f, 0.41f}, {0.31f, 0.46f}};

// `held`: how the hand has moved it from its place, `along`: the way out of the
// grip; `off`: how far from the moment it is in its place (of the gesture).
inline Matrix4 Magazine(const Matrix4& held, const Vector3& along, float off)
{
    const auto smooth = [](float x)
    {
        x = std::clamp(x, 0.0f, 1.0f);
        return x * x * (3 - 2 * x);
    };
    const float hand = smooth((off - Straight) / Join);
    const Vector3 straight = along * (Drop * smooth(off / Straight));
    Matrix4 m = MIdentity;
    const Vector3 up = (Vector3(0, 1, 0) * (1 - hand) + held.DirectionUp() * hand).Normalized();
    Vector3 front = Vector3(0, 0, 1) * (1 - hand) + held.Direction() * hand;
    front = (front - up * front.DotProduct(up)).Normalized();
    m.SetDirectionUp(up);
    m.SetDirection(front);
    m.SetDirectionAside(up.CrossProduct(front));
    m.SetPosition(straight * (1 - hand) + held.Position() * hand);
    return m;
}

// A turn about the line across the weapon through `pivot`, `angle` (radians) up
// and back: a hammer's top to the rear, the front end of a selector's lever up.
// `back`: the way back along the bore, level.
inline Matrix4 Turn(const Vector3& back, const Vector3& pivot, float angle)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float c = std::cos(angle), s = std::sin(angle);
    const auto turned = [&](const Vector3& v)
    {
        const float b = v.DotProduct(back), u = v.DotProduct(up);
        return back * (b * c + u * s) + up * (u * c - b * s) + right * v.DotProduct(right);
    };
    Matrix4 turn = MIdentity;
    turn.SetDirectionAside(turned(Vector3(1, 0, 0)));
    turn.SetDirectionUp(turned(Vector3(0, 1, 0)));
    turn.SetDirection(turned(Vector3(0, 0, 1)));
    turn.SetPosition(pivot - turned(pivot));
    return turn;
}

// A tilting barrel's (a Browning-type pistol's, the Mk 23's: the part "pistol_barrel",
// about the point "barrel_pivot" at its front): it goes back locked to the slide for
// Locked metres, then its rear drops on the cam, the muzzle tipping up relative to it,
// all the way over Unlock more, TiltAngle (radians) in all; it stays there while the
// slide goes on, and locks up again on the slide's way home. `slide`: metres back.
constexpr float Locked = 0.004f, Unlock = 0.004f, TiltAngle = 0.03f;
inline Matrix4 Barrel(const Vector3& back, const Vector3& pivot, float slide)
{
    const float shift = std::clamp(slide, 0.0f, Locked);
    const float tilt = TiltAngle * std::clamp((slide - Locked) / Unlock, 0.0f, 1.0f);
    // (turned about its front, its rear going down: then back with the slide)
    Matrix4 m = Turn(back, pivot, tilt);
    m.SetPosition(m.Position() + back * shift);
    return m;
}

// A fire selector: its places, and how fast it is turned from one to another (rad/s).
enum Select
{
    Safe,
    Auto,
    Single,
    Selects
};
constexpr float SelectorSpeed = 5.0f;

inline float Toward(float from, float to, float most)
{
    return from + std::clamp(to - from, -most, most);
}

// A tumbling case: how it turns (rad/s, along its own up, aside and length), for
// three random numbers 0..1 and its length (the stock rifle case's 5.2 cm).
constexpr float CaseLength = 0.052f;
inline Vector3 Tumble(float a, float b, float c, float length)
{
    const float size = std::sqrt(CaseLength / std::clamp(length, 0.02f, 0.3f));
    const float turn = (28 + 22 * a) * size, way = 6.2831853f * b;
    return Vector3(turn * std::cos(way), turn * std::sin(way), (c - 0.5f) * 30 * size);
}
} // namespace Poseidon::PistolAction
