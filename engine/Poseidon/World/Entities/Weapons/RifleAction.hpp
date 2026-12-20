#pragma once

// A rifle whose bolt goes back by itself, inside, its charging handle still (the M4, the
// M16), and the cover over the port it is seen in. The cover is shut until the first
// shot; the bolt throws it open and it stays so, until he shuts it on putting the rifle
// away for another weapon.

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::RifleAction
{
using Foundation::Vector3;

constexpr float CoverOpen = 2.72f;   // radians from shut, out and down to its stop
constexpr float CoverThrown = 0.04f; // s it takes, sprung

// The cover `open` (0 shut, 1 open) about the point `hinge` on its lower edge. `back`: the
// way back along the bore, level.
inline Matrix4 Cover(const Vector3& back, const Vector3& hinge, float open)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float angle = CoverOpen * std::clamp(open, 0.0f, 1.0f), c = std::cos(angle), s = std::sin(angle);
    const auto turned = [&](const Vector3& v)
    {
        const float r = v.DotProduct(right), u = v.DotProduct(up);
        return right * (r * c + u * s) + up * (u * c - r * s) + back * v.DotProduct(back);
    };
    Matrix4 turn = MIdentity;
    turn.SetDirectionAside(turned(Vector3(1, 0, 0)));
    turn.SetDirectionUp(turned(Vector3(0, 1, 0)));
    turn.SetDirection(turned(Vector3(0, 0, 1)));
    turn.SetPosition(hinge - turned(hinge));
    return turn;
}

// The bolt held back by an empty magazine: how far, `since` s into letting it go by its
// catch, which is struck at `struck` and the bolt home `home` s later.
inline float LetGo(float since, float struck, float home, float travel)
{
    return travel * (1 - std::clamp((since - struck) / home, 0.0f, 1.0f));
}
} // namespace Poseidon::RifleAction
