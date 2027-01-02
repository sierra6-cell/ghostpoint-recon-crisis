#pragma once

#include <Poseidon/Foundation/Math/Math3DP.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <utility>
#include <vector>

// Aiming through a magnified scope, its magnified picture shows in the eyepiece
// of the scope's own model, the rest of the rifle round it as the eye behind the
// scope sees it (Man::AimScopeWeapon, Man::DrawScopeWeapon, World::DrawScopeRifle).
namespace Poseidon::ScopeEyepiece
{
using Foundation::Matrix4;
using Foundation::Vector3;

// The picture's radius in a scope's eyepiece (screen heights): wider in the
// long-range scopes (their pictures' own painted rings begin at 0.42). The
// largest reticle (the 1P78's range scale) still fits in the smaller.
inline float GlassOf(const char* name)
{
    return strcmp(name, "scope") == 0 ? 0.415f : 0.36f;
}

// The scope's shadow: off the middle, the eye loses a side of the picture. What it
// still sees is a disc moved `ShadowShift` times as far as the scope is, dark from
// `ShadowFrom` to `ShadowTo` of the picture's radius.
constexpr float ShadowShift = 2.5f;
constexpr float ShadowFrom = 0.94f;
constexpr float ShadowTo = 1.16f;
// How a scope is to look through: its exit pupil (mm; the wider, the further off its
// middle the eye may go before the shadow comes) and its eye relief (mm; the nearer
// its eyepiece, the more it goes about before the eye). The night sights' (a screen
// seen through a magnifier) taken as wide.
struct Look
{
    float pupil, relief;
};
inline Look LookOf(const char* name)
{
    constexpr struct
    {
        const char* name;
        Look look;
    } Known[] = {{"pso", {6, 68}},         {"sight_pso", {6, 68}},       {"sight_1p78", {8.9f, 68}},
                 {"sight_1pn58", {10, 68}}, {"att_optic_acog", {8, 38}}, {"att_optic_anpvs4", {10, 68}},
                 {"att_optic_susat", {5.5f, 30}}, {"att_optic_l5a1", {10, 68}}, {"att_optic_elcan", {8.2f, 60}},
                 {"sight_aug", {16, 70}},         {"att_optic_suit", {6, 30}},  {"att_optic_z51", {10, 68}},
                 // (the Hensoldts on the G3s: 4x24 and 6x42; the G36's NSA 80 and the British CWS,
                 // night sights; 12-24)
                 {"att_optic_zf4", {6, 80}},      {"att_optic_zf6", {7, 80}},   {"att_optic_nsa80", {10, 50}},
                 {"att_optic_cws", {10, 40}}};
    for (const auto& known : Known)
    {
        if (strncmp(name, known.name, strlen(known.name)) == 0)
        {
            return known.look;
        }
    }
    return {4, 86}; // (the 10x40s)
}
// What each does to the shadow's way and to the scope's own (1: the PSO-1's), gently.
inline float ShadowBy(const Look& look)
{
    return std::sqrt(6 / look.pupil);
}
inline float MoveBy(const Look& look)
{
    return std::sqrt(68 / look.relief);
}

// The reticle and what is seen behind it are both far away for the eye (its focal
// plane, the first or the second, makes no odds in a scope of one power): they stay
// on the point of aim as the scope goes about before the eye, its eyepiece passing
// over them. So does the edge of the field, a stop in the reticle's own plane, just
// out of sight behind the eyepiece's while that is in the middle: of the picture's radius.
constexpr float FieldFrom = 1.01f, FieldTo = 1.04f;

// The picture's edge is as wide over the model's (screen heights).
constexpr float Edge = 0.008f;
// The eye's distance behind it (m): further than a real one's, for more of the
// rifle to show.
constexpr float EyeRelief = 0.26f;
// How far the scope may move off the middle of the screen, kicked by a shot or
// left behind by a fast turn (screen heights).
constexpr float KickMost = 0.05f;
constexpr float LagMost = 0.045f;

// Whether a weapon model's selection (in lower case) is a magnified scope.
inline bool IsScope(const char* name)
{
    for (const char* prefix : {"pso", "sight_pso", "sight_1p78", "sight_1pn58", "att_optic_acog", "att_optic_anpvs4",
                               "att_optic_susat", "att_optic_l5a1", "att_optic_elcan", "sight_aug", "att_optic_suit",
                               "att_optic_z51", "att_optic_zf4", "att_optic_zf6", "att_optic_cws"})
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
    float lens = 0;   // the lens's in it, in a rubber eyecup or the bare tube (0: the end is flat)
    float depth = 0;  // how far in it is (m)
    float shown = 0;  // how much of a rubber eyecup shows round the picture (0: as CupShown)
};

// The eyepiece's own radius on the screen, for its lens to be as large as the
// picture, the tube round it. A flat end a little larger than the picture: it has
// eight corners, none of its sides may show inside. So too a rubber eyecup, its
// lens half as wide: at the lens's size it would hide the weapon and most of the
// view, so no more of it than this shows round the picture (the PSO-1's and the
// AN/PVS-4's thick ones a little more).
constexpr float CupShown = 0.08f;
constexpr float ThickCupShown = 0.11f;
constexpr float ElcanCupShown = 0.16f; // (the ELCANs' wide eyecup, 12-22)
// (the ELCAN's eyepiece lens sits below its eyecup's middle, by design: 3.3 mm on the
// user's model, its inner ring)
constexpr float ElcanLensDrop = 0.0033f;
inline float LensDropOf(const char* name)
{
    return strncmp(name, "att_optic_elcan", 15) == 0 ? ElcanLensDrop : 0.0f;
}
inline float CupOf(const char* name)
{
    if (strncmp(name, "att_optic_elcan", 15) == 0)
    {
        return ElcanCupShown;
    }
    for (const char* prefix :
         {"pso", "sight_pso", "att_optic_anpvs4", "att_optic_l5a1", "att_optic_z51", "att_optic_nsa80", "att_optic_cws"})
    {
        if (strncmp(name, prefix, strlen(prefix)) == 0)
        {
            return ThickCupShown;
        }
    }
    return CupShown;
}
inline float Ring(float glass, const Eyepiece& eyepiece)
{
    const float flat = glass / 0.92f;
    if (eyepiece.lens <= 0)
    {
        return flat;
    }
    const float fitted = glass * eyepiece.radius / eyepiece.lens * (EyeRelief + eyepiece.depth) / EyeRelief;
    return std::max(flat, std::min(fitted, glass + (eyepiece.shown > 0 ? eyepiece.shown : CupShown)));
}

// The largest round ring of many corners in a slice of a scope's points across
// the bore (x to the side, y up): its middle and radius, or a radius of 0.
struct Ring2
{
    float x = 0, y = 0, radius = 0;
};
inline Ring2 FindRing(std::vector<std::pair<float, float>> slice)
{
    std::sort(slice.begin(), slice.end());
    slice.erase(std::unique(slice.begin(), slice.end(),
                            [](const auto& a, const auto& b)
                            { return std::fabs(a.first - b.first) + std::fabs(a.second - b.second) < 1e-4f; }),
                slice.end());
    const size_t n = slice.size();
    Ring2 best;
    int most = 11; // (12 corners at least)
    for (size_t i = 0; n <= 96 && i < n; i++)
    {
        for (size_t j = i + 1; j < n; j++)
        {
            for (size_t k = j + 1; k < n; k++)
            {
                const float ax = slice[j].first - slice[i].first, ay = slice[j].second - slice[i].second;
                const float bx = slice[k].first - slice[i].first, by = slice[k].second - slice[i].second;
                const float d = 2 * (ax * by - ay * bx);
                if (std::fabs(d) < 1e-5f)
                {
                    continue; // (as good as in a line)
                }
                const float a = ax * ax + ay * ay, b = bx * bx + by * by;
                const float ux = (by * a - ay * b) / d, uy = (ax * b - bx * a) / d;
                const float radius = std::hypot(ux, uy);
                if (radius < 0.008f || radius > 0.05f)
                {
                    continue;
                }
                const float x = slice[i].first + ux, y = slice[i].second + uy;
                int on = 0;
                for (const auto& p : slice)
                {
                    on += std::fabs(std::hypot(p.first - x, p.second - y) - radius) < 0.02f * radius ? 1 : 0;
                }
                if (on > most || (on == most && radius > best.radius * 1.02f && best.radius > 0))
                {
                    most = on;
                    best = {x, y, radius};
                }
            }
        }
    }
    return best;
}

// The scope's rear end among its points: `back` the way from the muzzle to the
// stock, level. Where something else reaches further back than the eyepiece (a
// lens cap swung up over it), the first round ring in front of that.
inline Eyepiece Find(const Vector3* points, int n, const Vector3& back)
{
    constexpr float End = 0.001f; // (the ring's points within this of the rearmost)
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
    float radius = 0.5f * std::max(high[0] - low[0], high[1] - low[1]);
    if (const float narrow = 0.5f * std::min(high[0] - low[0], high[1] - low[1]); found < 6 || narrow < 0.85f * radius)
    {
        constexpr float Furthest = 0.03f, Step = 0.0005f;
        for (float from = 0; from < Furthest; from += Step)
        {
            std::vector<std::pair<float, float>> slice;
            for (int i = 0; i < n; i++)
            {
                const float depth = rear - points[i].DotProduct(back);
                if (depth >= from && depth < from + End)
                {
                    slice.emplace_back(points[i].DotProduct(side), points[i].DotProduct(up));
                }
            }
            if (const Ring2 ring = slice.size() >= 12 ? FindRing(slice) : Ring2(); ring.radius > 0)
            {
                radius = ring.radius;
                low[0] = ring.x - radius, high[0] = ring.x + radius;
                low[1] = ring.y - radius, high[1] = ring.y + radius;
                found = static_cast<int>(slice.size());
                float edge = from + End; // (how far in its own points begin)
                for (int i = 0; i < n; i++)
                {
                    const float depth = rear - points[i].DotProduct(back);
                    const float out = std::hypot(points[i].DotProduct(side) - ring.x, points[i].DotProduct(up) - ring.y);
                    if (depth >= from && std::fabs(out - radius) < 0.02f * radius)
                    {
                        edge = std::min(edge, depth);
                    }
                }
                rear -= edge;
                break;
            }
        }
    }
    if (found < 6 || radius < 0.008f || radius > 0.05f)
    {
        return eyepiece;
    }
    eyepiece.radius = radius;
    eyepiece.centre = back * rear + side * (0.5f * (low[0] + high[0])) + up * (0.5f * (low[1] + high[1]));
    // an eyecup: the points close behind its edge drawn in to a much smaller lens;
    // else a tube, straight in from the inside of its rear ring to the lens
    constexpr float In = 0.002f, CupTo = 0.012f, TubeTo = 0.024f, CupMost = 0.75f, Straight = 0.05f;
    float lens = CupMost * radius, tube = radius;
    auto out = [&](int i)
    {
        const Vector3 off = points[i] - eyepiece.centre;
        return std::hypot(off.DotProduct(side), off.DotProduct(up));
    };
    for (int i = 0; i < n; i++)
    {
        const float depth = rear - points[i].DotProduct(back);
        if (depth > In && depth < CupTo && out(i) < lens && out(i) > 0.3f * radius)
        {
            lens = eyepiece.lens = out(i);
            eyepiece.depth = depth;
        }
        if (std::fabs(depth) < End)
        {
            tube = std::min(tube, out(i));
        }
    }
    for (int i = 0; i < n && lens == CupMost * radius && tube < 0.97f * radius; i++)
    {
        const float depth = rear - points[i].DotProduct(back);
        if (depth > std::max(In, eyepiece.depth) && depth < TubeTo && std::fabs(out(i) / tube - 1) < Straight)
        {
            eyepiece.lens = tube;
            eyepiece.depth = depth;
        }
    }
    return eyepiece;
}

// The same of a scope whose eyepiece is turned aside from the bore (the British CWS's, its
// eyecup facing back and out to the left): its rear end looked for along ways turned from
// `back` about the upright, up to 60 degrees either way, the nearest to the bore first.
inline Eyepiece FindTurned(const Vector3* points, int n, const Vector3& back)
{
    const Vector3 up(0, 1, 0);
    const Vector3 side = up.CrossProduct(back);
    for (int step = 1; step <= 12; step++)
    {
        for (const float sign : {1.0f, -1.0f})
        {
            const float angle = sign * step * 5 * 3.14159265f / 180;
            const Vector3 way = back * std::cos(angle) + side * std::sin(angle);
            if (const Eyepiece found = Find(points, n, way); found.radius > 0)
            {
                return found;
            }
        }
    }
    return {};
}

// The same of a weapon whose scope is no part of its own: the points above the
// bore (`height`) end in a round ring of many corners, or it is not shown so.
inline Eyepiece FindFixed(const Vector3* points, int n, const Vector3& back, float height)
{
    std::vector<Vector3> above;
    float rear = -1e6f;
    for (int i = 0; i < n; i++)
    {
        if (points[i].Y() > height)
        {
            above.push_back(points[i]);
            rear = std::max(rear, points[i].DotProduct(back));
        }
    }
    const Eyepiece found = Find(above.data(), static_cast<int>(above.size()), back);
    int corners = 0;
    for (const Vector3& p : above)
    {
        if (found.radius > 0 && p.DotProduct(back) > rear - 0.001f)
        {
            const Vector3 off = p - found.centre;
            const float out = (off - back * off.DotProduct(back)).Size();
            if (out < 0.8f * found.radius || out > 1.05f * found.radius)
            {
                return {};
            }
            corners++;
        }
    }
    return corners >= 12 ? found : Eyepiece();
}

// How far from the middle of the scope's picture the view under it is looked at (screen
// heights), for nothing past it to be drawn: its lens (`warp` < 0: the engine's own;
// EngineGL33_Scope.cpp's LensWarp, LensWarpGain) shows more than its circle at the
// rim, blurred by `blur`, and a little over for what looks at its neighbours.
inline float SeenRadius(float radius, float warp, float blur)
{
    const float bend = warp < 0 ? 0.08f : warp * 1.35f;
    return radius * (1 + 1.4f * bend + 0.004f) + blur + 0.02f;
}

// Half the view's height at the distance 1, for the eyepiece to show `ring` large.
inline float ViewHalfHeight(float radius, float ring)
{
    return radius / EyeRelief / (2 * ring);
}

// Where the weapon's model is for the eye at `camera`: its eyepiece ahead of it,
// `right` and `up` off the middle (screen heights), the bore along the view.
inline Matrix4 Frame(const Matrix4& camera, const Eyepiece& eyepiece, const Vector3& back, float right, float up,
                     float ring)
{
    Matrix4 bore;
    bore.SetIdentity();
    bore.SetDirectionAndUp(back * -1.0f, Vector3(0, 1, 0));
    Matrix4 view;
    view.SetIdentity();
    view.SetDirectionAndUp(camera.Direction(), camera.DirectionUp());
    Matrix4 frame = view * bore.InverseRotation();
    const float metres = eyepiece.radius / ring;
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
    return off.SquareSize() < 0.02f * 0.02f ? off : Vector3(0, 0, 0); // (more: not that view)
}

// His eye is not fixed to the scope either: it drifts off its middle line as the
// aim moves, and the shadow comes in from the side, whatever the scope itself does.
// What counts is how fast what he sees through it moves (`rate` rad/s of a view
// `height` high, as a tangent): a slow turn of a strong scope shows it too. In
// screen heights, `most` never passed.
constexpr float EyeMost = 0.15f, EyeGain = 0.12f;
inline float Soft(float value, float most)
{
    return most * std::tanh(value / most);
}
inline float EyeDrift(float drift, float rate, float height, float dt)
{
    const float target = -Soft(EyeGain * rate / std::max(height, 0.02f), EyeMost);
    return drift + (target - drift) * (1 - std::exp(-8.0f * dt));
}
// The scope itself goes about before the eye with it, over the reticle and what is seen
// (which stay on the aim); the shadow has the rest of the drift and the scope's own way.
constexpr float ScopeShare = 0.4f, ShadowShare = 0.15f;
// And holding still, a little, slowly: his head and the rifle are never quite at one
// (screen heights, right and up; lying down, with a strong scope, about all there is).
constexpr float WanderAside = 0.010f, WanderUp = 0.013f;
inline std::pair<float, float> Wander(double time)
{
    const auto wave = [&](double perSecond, double from)
    { return static_cast<float>(std::sin(std::fmod(time * perSecond + from, 1.0) * 6.283185307)); };
    return {WanderAside * (0.6f * wave(0.13, 0) + 0.4f * wave(0.31, 0.2)),
            WanderUp * (0.65f * wave(0.23, 0.6) + 0.35f * wave(0.41, 0.1))};
}
// Where it is as he first looks in: it settles from there.
constexpr float EyeFirst[2] = {0.05f, -0.10f};

// On the move the scope goes about before his eye with his stride, which the eye does
// not quite follow: `bob` 1 at a jog, `phase` the gait cycle's; right and up.
constexpr float StrideAside = 0.018f, StrideUp = 0.012f;
inline std::pair<float, float> Stride(float bob, float phase)
{
    const float angle = 2 * 3.14159265f * phase, by = std::clamp(bob, 0.0f, 1.0f);
    return {StrideAside * by * std::sin(angle), StrideUp * by * std::sin(2 * angle)};
}

// How far the shadow's clear disc is off the picture's middle: for the scope `at` off
// the screen's and the eye `drift` off the scope's; some of the picture always left.
constexpr float ShadowMost = 0.22f;
// (`drift` all of it, the scope's own share of it in `at` already)
inline float ShadowOff(float at, float drift, float by = 1)
{
    return Soft((at * ShadowShift + drift * ShadowShare) * by, ShadowMost);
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
    const float target = std::clamp(-0.03f * rate, -LagMost, LagMost);
    return lag + (target - lag) * (1 - std::exp(-10.0f * dt));
}

// Binoculars (Man::AimScopeWeapon) are drawn so too, round their picture: their rear before
// the eye, as the engine holds them looking along +z. Their eyepieces are their rearmost
// points (within RearDepth of the last): the middle of those, and how far they reach from it
// across and up (m; across 0: no points).
struct BinocularRear
{
    Vector3 centre = Vector3(0, 0, 0);
    float across = 0, up = 0;
};
constexpr float RearDepth = 0.005f;
inline BinocularRear FindBinocularRear(const Vector3* points, int n)
{
    BinocularRear rear;
    if (n <= 0)
    {
        return rear;
    }
    float last = 1e6f;
    for (int i = 0; i < n; i++)
    {
        last = std::min(last, points[i].Z());
    }
    float x0 = 1e6f, x1 = -1e6f, y0 = 1e6f, y1 = -1e6f;
    for (int i = 0; i < n; i++)
    {
        if (points[i].Z() <= last + RearDepth)
        {
            x0 = std::min(x0, points[i].X()), x1 = std::max(x1, points[i].X());
            y0 = std::min(y0, points[i].Y()), y1 = std::max(y1, points[i].Y());
        }
    }
    rear.centre = Vector3(0.5f * (x0 + x1), 0.5f * (y0 + y1), last);
    rear.across = 0.5f * (x1 - x0);
    rear.up = 0.5f * (y1 - y0);
    return rear;
}
// The binoculars' picture (the stock one's at 4:3): two rounds to either side of the middle
// (screen heights); how far they are from the eye (m), and how much they rise and fall with
// his breath.
constexpr float BinocularApart = 0.1773f, BinocularRound = 0.43f;
constexpr float BinocularDistance = 0.08f, BinocularBreath = 0.004f;
// How many metres a screen height is at their rear, for the eyepieces (reaching `across` from
// their middle) to show round the picture: round its two rounds, or round the one eyepiece of
// a laser device (`glass`, as a scope's).
inline float BinocularMetres(float across, bool monocular, float glass)
{
    const float shown = monocular ? glass * 1.15f : (BinocularApart + BinocularRound) * 1.04f;
    return across / shown;
}

// A laser rangefinder's readout: the range in metres, four digits, or "----" where nothing
// answered within its reach (`range` < 0, or past `most`).
inline void RangeText(char (&out)[8], float range, float most)
{
    if (range < 0 || range > most)
    {
        std::snprintf(out, sizeof(out), "----");
        return;
    }
    std::snprintf(out, sizeof(out), "%4d", std::min(9999, static_cast<int>(range + 0.5f)));
}
} // namespace Poseidon::ScopeEyepiece
