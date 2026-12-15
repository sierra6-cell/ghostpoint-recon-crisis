#pragma once

// A glove's cuff going with the forearm (Yev 12-14): the models have the whole
// glove on the hand's bone, its flared end, 5 cm up the forearm, swung about
// with every bend of the wrist.
//
// Not by the forearm's own weight: the animations turn the hand about the arm
// on its bone alone (130 degrees and more from the forearm on a rifle's
// fore-end), and the glove would be wrung between the two. The cuff lies along
// the forearm but is turned about it as the hand is.

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>
#include <map>
#include <tuple>
#include <vector>

namespace Poseidon::GloveCuff
{
using Foundation::Matrix4;
using Foundation::Vector3;

constexpr float Reach = 0.06f; // metres from the wrist's joint, up the arm all cuff, down the hand none

// How much of a point of the hand's is the cuff's, `along` metres out from the
// wrist (less than 0: up the forearm).
inline float Share(float along)
{
    const float x = std::clamp((along + Reach) / (2 * Reach), 0.0f, 1.0f);
    return 1 - x * x * (3 - 2 * x);
}

// `bone` moved and turned so that the point at `from` is at `to`, and what lay
// along `was` from there lies along `is` (unit vectors).
inline Matrix4 Swing(const Matrix4& bone, const Vector3& from, const Vector3& to, const Vector3& was, const Vector3& is)
{
    const Vector3 axis = was.CrossProduct(is);
    const float c = was.DotProduct(is);
    const auto turn = [&](const Vector3& v)
    { return c < -0.999f ? v : v * c + axis.CrossProduct(v) + axis * (axis.DotProduct(v) / (1 + c)); };
    Matrix4 out = bone;
    out.SetDirectionAside(turn(bone.DirectionAside()));
    out.SetDirectionUp(turn(bone.DirectionUp()));
    out.SetDirection(turn(bone.Direction()));
    out.SetPosition(turn(bone.Position() - from) + to);
    return out;
}

// The cuff's bone, the hand and the forearm as they are: `elbow` and `wrist`
// the joints as modelled.
inline Matrix4 Bone(const Matrix4& hand, const Matrix4& forearm, const Vector3& elbow, const Vector3& wrist)
{
    const Vector3 at = hand.FastTransform(wrist), arm = wrist - elbow;
    const Vector3 was = hand.Rotate(arm), is = forearm.Rotate(arm);
    if (was.SquareSize() < 1e-8f || is.SquareSize() < 1e-8f)
    {
        return hand;
    }
    return Swing(hand, at, at, was.Normalized(), is.Normalized());
}

// The cuff kept over the sleeve (Yev 12-15): its end ring rounded out a little
// past the sleeve's girth, and the sleeve's end drawn in under it, so that
// however the wrist turns the sleeve comes out from inside the glove. Offsets
// for the points as modelled (0: left alone), each to go with the point's own
// bones. `hand`/`forearm` the points' weights, `faces` the polygons' points.
constexpr float Over = 0.004f; // metres the cuff stands off the sleeve, and the sleeve in under it

inline std::vector<Vector3> Overlap(const std::vector<Vector3>& pos, const std::vector<float>& hand,
                                    const std::vector<float>& forearm, const std::vector<std::vector<int>>& faces,
                                    const Vector3& wrist, const Vector3& along)
{
    const size_t n = pos.size();
    std::vector<Vector3> out(n, Vector3(0, 0, 0));
    // (a point may be there more than once, split for its texture: all of it the same)
    std::map<std::tuple<int, int, int>, int> same;
    std::vector<int> spot(n);
    for (size_t i = 0; i < n; i++)
    {
        const auto key = std::make_tuple(static_cast<int>(std::lround(pos[i].X() * 1e4f)),
                                         static_cast<int>(std::lround(pos[i].Y() * 1e4f)),
                                         static_cast<int>(std::lround(pos[i].Z() * 1e4f)));
        spot[i] = same.emplace(key, static_cast<int>(same.size())).first->second;
    }
    std::vector<char> nearArm(same.size(), 0), sleeve(same.size(), 0);
    for (const std::vector<int>& f : faces)
    {
        bool anyArm = false, allSleeve = !f.empty();
        for (const int i : f)
        {
            anyArm |= forearm[i] > 0;
            allSleeve &= forearm[i] >= 0.5f && hand[i] == 0;
        }
        for (const int i : f)
        {
            nearArm[spot[i]] |= anyArm;
            sleeve[spot[i]] |= allSleeve;
        }
    }
    std::vector<float> x(n), r(n);
    std::vector<Vector3> out_(n);
    for (size_t i = 0; i < n; i++)
    {
        x[i] = (pos[i] - wrist).DotProduct(along);
        out_[i] = pos[i] - wrist - along * x[i];
        r[i] = out_[i].Size();
    }
    // the cuff: all the hand's and touching no polygon of the arm's, up the arm
    float end = 1e10f;
    std::vector<size_t> cuff;
    for (size_t i = 0; i < n; i++)
    {
        if (hand[i] >= 0.9f && !nearArm[spot[i]] && x[i] < -0.01f)
        {
            cuff.push_back(i);
            end = std::min(end, x[i]);
        }
    }
    if (cuff.empty())
    {
        return out;
    }
    // the sleeve's girth where the cuff ends
    float girth = 0;
    int ring = 0;
    for (size_t i = 0; i < n; i++)
    {
        if (sleeve[spot[i]] && x[i] > end - 0.05f && x[i] <= end + 0.003f)
        {
            girth += r[i];
            ring++;
        }
    }
    if (!ring)
    {
        return out;
    }
    girth /= ring;
    for (const size_t i : cuff)
    {
        if (r[i] < girth + Over && r[i] > 1e-4f)
        {
            out[i] = out_[i] * ((girth + Over - r[i]) / r[i]);
        }
    }
    for (size_t i = 0; i < n; i++)
    {
        if (sleeve[spot[i]] && x[i] > end - 0.05f && x[i] <= end + 0.03f)
        {
            const float to = std::max(x[i], end + 1.5f * Over), in = std::min(r[i], girth - Over);
            out[i] = along * (to - x[i]) + (r[i] > 1e-6f ? out_[i] * ((in - r[i]) / r[i]) : Vector3(0, 0, 0));
        }
    }
    return out;
}
} // namespace Poseidon::GloveCuff
