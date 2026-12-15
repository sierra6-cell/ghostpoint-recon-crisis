#pragma once

#include <Poseidon/Foundation/Math/Math3DP.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

// Aiming through a magnified scope, its magnified picture shows in the eyepiece
// of the scope's own model, the rest of the rifle round it as the eye behind the
// scope sees it (Man::AimScopeWeapon, Man::DrawScopeWeapon, World::DrawScopeRifle).
namespace Poseidon::ScopeEyepiece
{
using Foundation::Matrix4;
using Foundation::Vector3;

// The picture's radius in the eyepiece, the model's eyepiece's own (a little
// larger: its ring has few corners, none of them may show inside) and the dark
// rim's over them, in screen heights. The largest reticle (the 1P78's range
// scale) still fits in it.
constexpr float Glass = 0.36f;
constexpr float Ring = 0.38f;
constexpr float Rim = 0.41f;
// The eye's distance behind it (m): further than a real one's, for more of the
// rifle to show.
constexpr float EyeRelief = 0.26f;
// How far the scope may move off the middle of the screen, kicked by a shot or
// left behind by a fast turn (screen heights).
constexpr float KickMost = 0.05f;
constexpr float LagMost = 0.03f;

// Whether a weapon model's selection (in lower case) is a magnified scope.
inline bool IsScope(const char* name)
{
    for (const char* prefix : {"pso", "sight_pso", "sight_1p78", "sight_1pn58", "att_optic_acog", "att_optic_anpvs4"})
    {
        if (strncmp(name, prefix, strlen(prefix)) == 0)
        {
            return true;
        }
    }
    return strcmp(name, "scope") == 0; // (not its mount or its cover)
}

struct Eyepiece
{
    Vector3 centre = Vector3(0, 0, 0);
    float radius = 0; // (0: none found)
};

// The scope's rear end among its points: `back` the way from the muzzle to the
// stock, level.
inline Eyepiece Find(const Vector3* points, int n, const Vector3& back)
{
    constexpr float End = 0.006f; // (the ring's points within this of the rearmost)
    const Vector3 up(0, 1, 0);
    const Vector3 side = up.CrossProduct(back);
    float rear = -1e6f;
    for (int i = 0; i < n; i++)
    {
        rear = std::max(rear, points[i].DotProduct(back));
    }
    float low[2] = {1e6f, 1e6f}, high[2] = {-1e6f, -1e6f};
    int found = 0;
    for (int i = 0; i < n; i++)
    {
        if (points[i].DotProduct(back) < rear - End)
        {
            continue;
        }
        const float at[2] = {points[i].DotProduct(side), points[i].DotProduct(up)};
        for (int k = 0; k < 2; k++)
        {
            low[k] = std::min(low[k], at[k]);
            high[k] = std::max(high[k], at[k]);
        }
        found++;
    }
    Eyepiece eyepiece;
    const float radius = 0.5f * std::max(high[0] - low[0], high[1] - low[1]);
    if (found < 6 || radius < 0.008f || radius > 0.05f)
    {
        return eyepiece;
    }
    eyepiece.radius = radius;
    eyepiece.centre = back * rear + side * (0.5f * (low[0] + high[0])) + up * (0.5f * (low[1] + high[1]));
    return eyepiece;
}

// Half the view's height at the distance 1, for the eyepiece to show `Ring` large.
inline float ViewHalfHeight(float radius)
{
    return radius / EyeRelief / (2 * Ring);
}

// Where the weapon's model is for the eye at `camera`: its eyepiece ahead of it,
// `right` and `up` off the middle (screen heights), the bore along the view.
inline Matrix4 Frame(const Matrix4& camera, const Eyepiece& eyepiece, const Vector3& back, float right, float up)
{
    Matrix4 bore;
    bore.SetIdentity();
    bore.SetDirectionAndUp(back * -1.0f, Vector3(0, 1, 0));
    Matrix4 view;
    view.SetIdentity();
    view.SetDirectionAndUp(camera.Direction(), camera.DirectionUp());
    Matrix4 frame = view * bore.InverseRotation();
    const float metres = eyepiece.radius / Ring;
    const Vector3 at = camera.Position() + view.Direction() * EyeRelief + view.DirectionAside() * (right * metres) +
                       view.DirectionUp() * (up * metres);
    frame.SetPosition(at - frame.Rotate(eyepiece.centre));
    return frame;
}

// What to add to where a mesh is drawn (its place less the camera's) for it to be
// where it truly is from the eye: out in the world a place is only kept to a
// quarter of a millimetre or so, and the gun before the eye shook by that much
// as either moved. `body`: the man's transform, `at` and `eye` in his own frame;
// `placed` and `camera`: the two places, rounded, in the world.
inline Vector3 ViewCorrection(const Matrix4& body, const Vector3& at, const Vector3& eye, const Vector3& placed,
                              const Vector3& camera)
{
    const Vector3 off = body.Rotate(at - eye) - (placed - camera);
    return off.SquareSize() < 0.004f * 0.004f ? off : Vector3(0, 0, 0); // (more: not that view)
}

// How fast the view turns (rad/s), from its turn this frame, smoothed: the
// mouse's own steps differ from frame to frame, and the scope shook with them.
inline float TurnRate(float rate, float turned, float dt)
{
    return rate + (turned / dt - rate) * (1 - std::exp(-12.0f * dt));
}

// A scope left behind as the weapon turns at `rate` (rad/s), `dt` later.
inline float Lag(float lag, float rate, float dt)
{
    const float target = std::clamp(-0.02f * rate, -LagMost, LagMost);
    return lag + (target - lag) * (1 - std::exp(-10.0f * dt));
}
} // namespace Poseidon::ScopeEyepiece
