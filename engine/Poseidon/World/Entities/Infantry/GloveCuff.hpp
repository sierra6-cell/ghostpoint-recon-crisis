#pragma once

// A glove's cuff going with the forearm (the owner 12-14): the models have the whole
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

// The cuff kept over the sleeve (the owner 12-15): its end rounded out a little past
// the sleeve's girth, and the sleeve's end drawn in under it, so that however
// the wrist turns the sleeve comes out from inside the glove. A glove that ends
// inside the sleeve is kept in there instead. Offsets for the points as modelled
// (0: left alone), each to go with the point's own bones. `hand`/`forearm` the
// points' weights, `faces` the polygons' points.
constexpr float Over = 0.004f;  // metres the cuff stands off the sleeve
constexpr float Inside = 0.005f; // and the sleeve in under the narrowest of it
constexpr float Wide = 0.09f;    // what is further from the arm's line is not the sleeve

struct Points
{
    std::vector<float> x, r;    // out from the wrist along the arm, and from its line
    std::vector<Vector3> aside; // from the line
    std::vector<char> arm, sleeve;
    std::vector<const std::vector<int>*> sleeves; // the sleeve's polygons
};

// (a point may be there more than once, split for its texture: all of it the same)
inline Points Sorted(const std::vector<Vector3>& pos, const std::vector<float>& hand, const std::vector<float>& forearm,
                     const std::vector<std::vector<int>>& faces, const Vector3& wrist, const Vector3& along)
{
    const size_t n = pos.size();
    Points p;
    std::map<std::tuple<int, int, int>, int> same;
    std::vector<int> spot(n);
    for (size_t i = 0; i < n; i++)
    {
        const auto key = std::make_tuple(static_cast<int>(std::lround(pos[i].X() * 1e4f)),
                                         static_cast<int>(std::lround(pos[i].Y() * 1e4f)),
                                         static_cast<int>(std::lround(pos[i].Z() * 1e4f)));
        spot[i] = same.emplace(key, static_cast<int>(same.size())).first->second;
        p.x.push_back((pos[i] - wrist).DotProduct(along));
        p.aside.push_back(pos[i] - wrist - along * p.x[i]);
        p.r.push_back(p.aside[i].Size());
    }
    std::vector<char> arm(same.size(), 0), sleeve(same.size(), 0);
    for (const std::vector<int>& f : faces)
    {
        bool anyArm = false, allSleeve = !f.empty();
        for (const int i : f)
        {
            anyArm |= forearm[i] >= 0.9f && hand[i] < 0.05f;
            allSleeve &= forearm[i] >= 0.3f && hand[i] < 0.05f;
        }
        for (const int i : f)
        {
            arm[spot[i]] |= anyArm;
            sleeve[spot[i]] |= allSleeve;
        }
        if (allSleeve)
        {
            p.sleeves.push_back(&f);
        }
    }
    for (size_t i = 0; i < n; i++)
    {
        p.arm.push_back(arm[spot[i]]);
        p.sleeve.push_back(sleeve[spot[i]]);
    }
    return p;
}

// `i` brought to `r` metres from the arm's line
inline Vector3 ToRadius(const Points& p, size_t i, float r)
{
    return p.r[i] > 1e-4f ? p.aside[i] * ((r - p.r[i]) / p.r[i]) : Vector3(0, 0, 0);
}

// The other way about: the glove's end drawn in within the sleeve's.
inline std::vector<Vector3> Under(const Points& p, const std::vector<float>& hand)
{
    const size_t n = p.x.size();
    std::vector<Vector3> out(n, Vector3(0, 0, 0));
    const auto there = [&](size_t i) { return p.sleeve[i] && std::fabs(p.x[i]) < 0.05f && p.r[i] < 0.1f; };
    int count = 0;
    float end = -1e10f, narrow = 1e10f;
    for (size_t i = 0; i < n; i++)
    {
        if (there(i))
        {
            count++;
            end = std::max(end, p.x[i]);
        }
    }
    if (count < 3)
    {
        return out;
    }
    for (size_t i = 0; i < n; i++)
    {
        if (there(i) && p.x[i] > end - 0.012f)
        {
            narrow = std::min(narrow, p.r[i]);
        }
    }
    narrow *= 0.8f;
    for (size_t i = 0; i < n; i++)
    {
        if (hand[i] >= 0.5f && p.x[i] < end + 0.002f && p.x[i] > -0.06f && p.r[i] > narrow)
        {
            out[i] = ToRadius(p, i, narrow);
        }
    }
    return out;
}

inline std::vector<Vector3> Overlap(const std::vector<Vector3>& pos, const std::vector<float>& hand,
                                    const std::vector<float>& forearm, const std::vector<std::vector<int>>& faces,
                                    const Vector3& wrist, const Vector3& along)
{
    const size_t n = pos.size();
    const Points p = Sorted(pos, hand, forearm, faces, wrist, along);
    std::vector<Vector3> out(n, Vector3(0, 0, 0));
    // the glove up the arm from the wrist, and its end there (the lip)
    std::vector<size_t> glove, lip, cuff;
    float end = 1e10f;
    for (size_t i = 0; i < n; i++)
    {
        if (hand[i] >= 0.9f && p.x[i] < -0.01f)
        {
            glove.push_back(i);
            end = std::min(end, p.x[i]);
        }
    }
    if (glove.size() < 3)
    {
        return Under(p, hand);
    }
    std::vector<float> ends;
    float lipRadius = 0, lipFar = -1e10f;
    for (const size_t i : glove)
    {
        if (p.x[i] < end + 0.016f)
        {
            lip.push_back(i);
            ends.push_back(p.x[i]);
            lipRadius += p.r[i];
            lipFar = std::max(lipFar, p.x[i]);
        }
        if (p.x[i] < end + 0.016f || !p.arm[i])
        {
            cuff.push_back(i);
        }
    }
    lipRadius /= lip.size();
    std::sort(ends.begin(), ends.end());
    end = (ends[ends.size() / 2] + ends[(ends.size() - 1) / 2]) / 2;
    // the sleeve's girth where the cuff ends: its surface cut there
    float girth = 0;
    int cuts = 0;
    for (const std::vector<int>* f : p.sleeves)
    {
        for (size_t k = 0; k < f->size(); k++)
        {
            const int a = (*f)[k], b = (*f)[(k + 1) % f->size()];
            if ((p.x[a] - end) * (p.x[b] - end) < 0 && std::max(std::fabs(p.x[a]), std::fabs(p.x[b])) < 0.2f)
            {
                const float t = (end - p.x[a]) / (p.x[b] - p.x[a]);
                const float r = (p.aside[a] * (1 - t) + p.aside[b] * t).Size();
                if (r < Wide)
                {
                    girth += r;
                    cuts++;
                }
            }
        }
    }
    if (cuts < 3)
    {
        return out;
    }
    girth /= cuts;
    if (lipRadius < 0.85f * girth)
    {
        return Under(p, hand);
    }
    for (const size_t i : cuff)
    {
        if (p.r[i] < girth + Over)
        {
            out[i] = ToRadius(p, i, girth + Over);
        }
    }
    // the narrowest the cuff is there, in the middle of its flat sides
    const Vector3 u = along.CrossProduct(Vector3(0.3f, 0.5f, 0.8f)).Normalized(), v = along.CrossProduct(u);
    std::vector<float> round;
    float narrow = 1e10f, gap = 0;
    for (const size_t i : lip)
    {
        const Vector3 at = p.aside[i] + out[i];
        round.push_back(std::atan2(at.DotProduct(v), at.DotProduct(u)));
        narrow = std::min(narrow, at.Size());
    }
    std::sort(round.begin(), round.end());
    for (size_t k = 0; k < round.size(); k++)
    {
        gap = std::max(gap, k + 1 < round.size() ? round[k + 1] - round[k] : round[0] + 6.2831853f - round[k]);
    }
    const float within = std::max(narrow * std::cos(std::min(gap, 2.1f) / 2) - Inside, 0.5f * girth);
    // the sleeve's end just inside the cuff; what is up the arm of it narrows toward it
    for (size_t i = 0; i < n; i++)
    {
        if (p.sleeve[i] && p.r[i] < 0.1f && p.x[i] > end - 0.05f && p.x[i] < 0.05f)
        {
            const float to = p.x[i] > end - 0.012f ? std::clamp(p.x[i], lipFar + 0.002f, lipFar + 0.006f) : p.x[i];
            const float k = std::clamp((to - (end - 0.05f)) / 0.05f, 0.0f, 1.0f);
            const float most = girth * 1.25f * (1 - k) + within * k;
            out[i] = along * (to - p.x[i]) + (p.r[i] > most ? ToRadius(p, i, most) : Vector3(0, 0, 0));
        }
    }
    return out;
}
} // namespace Poseidon::GloveCuff
