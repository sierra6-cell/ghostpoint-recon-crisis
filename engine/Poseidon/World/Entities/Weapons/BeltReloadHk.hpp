#pragma once

// The HK21's belt, changed by hand (12-24). Its feed cover is hinged at its front and
// swings down at the rear, and the box hangs on the cover and goes down with it.
//
// Empty (Thread): the cover stays shut. The left hand takes the empty box off and puts a
// new one on, takes the new belt's end out of it and pushes it, the pull tab on its first
// round, through the gap between the cover and the tray from the left, the rounds coming
// out of the box behind it one by one, until the tab sticks out on the right; the right
// hand takes the tab and pulls the belt the rest of the way into its place.
//
// Rounds left (Swap): the left hand swings the cover down (the box with it), pushes the
// belt back into the box, takes the box off the open cover and puts a new one on, draws
// its belt out of it over the open cover and swings the whole of it, cover, box and belt,
// up shut.
//
// A stoppage (Clear): the cover swung down with its box and belt, and up again.
//
// All end with the HK slap: the left hand pulls the charging handle back, locks it in its
// notch and slaps it forward. The left hand does all but the pull; the right one stays on
// the pistol grip.
//
// Everything is in the weapon model's frame; times are seconds.

#include <Poseidon/World/Entities/Weapons/BeltReload.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::BeltHk
{
using BeltReload::Between;
using BeltReload::Moved;
using BeltReload::Place;
using BeltReload::Pose;
using BeltReload::Round;
using BeltReload::Smooth;
using Foundation::Matrix4;
using Foundation::Vector3;

enum Kind
{
    None,   // (another gun's reload)
    Thread, // the belt run out: the cover kept shut, the new belt threaded through
    Swap,   // rounds left: the cover swung down with its box
    Clear,  // a stoppage: the cover down and up, the belt and box left on it
};

inline Kind KindOf(int left, bool stoppage = false)
{
    return stoppage && left > 0 ? Clear : left <= 0 ? Thread : Swap;
}

constexpr float CoverDown = 40 * 3.14159265f / 180; // how far the cover swings down
constexpr float PullBy = 1.2f;                       // rounds of the belt the right hand pulls through (Thread)
constexpr float BoxDown = 0.10f, BoxOut = 0.06f;    // the box off its hooks: down, and out to the left

// The left hand: (Swap, Clear) on the cover, it down, (Swap) the belt pushed back into the
// box; on the box, it off, gone to the vest, out with the new one, under the gun, on;
// (Swap) on the belt's end, it drawn over the cover; (Swap, Clear) on the cover, it shut;
// (Thread) on the belt's end, it through; the right hand (Thread) on the tab, it pulled,
// back on the grip; the left hand on the charging handle, it back in its notch, slapped
// forward, back where it holds the gun (`rest`).
struct Times
{
    float cover, opened, drawn;
    float box, off, gone, out, under, in;
    float belt, laid, top, shut;
    float tab, pushed, grab, pull, grip;
    float handle, back, slap, rest;
};
constexpr Times ThreadTimes = {0, 0, 0, 0.45f, 0.75f, 1.15f, 1.85f, 2.25f, 2.55f, 0, 0, 0, 0,
                               2.95f, 3.65f, 3.95f, 4.30f, 4.70f, 4.60f, 4.95f, 5.35f, 5.85f};
constexpr Times SwapTimes = {0.45f, 0.85f, 1.45f, 1.55f, 1.85f, 2.25f, 2.95f, 3.35f, 3.65f, 4.05f, 4.75f, 4.95f, 5.35f,
                             0,     0,     0,     0,     0,     5.65f, 6.00f, 6.40f, 6.90f};
constexpr Times ClearTimes = {0.45f, 0.85f, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1.35f, 1.75f,
                              0,     0,     0, 0, 0, 2.05f, 2.40f, 2.80f, 3.30f};
inline const Times& Of(Kind kind)
{
    return kind == Thread ? ThreadTimes : kind == Clear ? ClearTimes : SwapTimes;
}
inline float Length(Kind kind)
{
    return Of(kind).rest;
}

// The cover's angle (BeltReload::Turned's: less than 0 its rear down).
inline float Cover(Kind kind, float t)
{
    if (kind != Swap && kind != Clear)
    {
        return 0;
    }
    const Times& k = Of(kind);
    return -CoverDown * Smooth(k.cover + 0.05f, k.opened, t) * (1 - Smooth(k.top + 0.05f, k.shut, t));
}

// Whether the box is there to see, and whether it is in the hand (never in a stoppage's).
inline bool BoxShown(Kind kind, float t)
{
    return kind == Clear || t < Of(kind).gone || t >= Of(kind).out;
}
inline bool BoxInHand(Kind kind, float t)
{
    return kind != Clear && BoxShown(kind, t) && t >= Of(kind).box && t < Of(kind).in;
}

// Where along the belt's way a round is: 1 at the first round's place (at the feed), the
// last's at the box, more than that inside it, between them as far between the two.
inline Vector3 Path(const Place& at, float u)
{
    const int n = std::max(at.rounds, 2);
    const int i = std::clamp(static_cast<int>(std::floor(u)), 1, n - 1);
    const float f = u - i;
    return at.round[i] + (at.round[i + 1] - at.round[i]) * f;
}
// How far a belt is from its place, in rounds towards the box (the new one's, Lead; the
// old one going back, Swap: OldLead). Past the rounds that show it is inside the box.
inline float Hidden(const Place& at)
{
    return at.rounds + 1.0f;
}
inline float Lead(const Place& at, Kind kind, float t)
{
    const Times& k = Of(kind);
    const float out = at.rounds - 0.5f; // (its first round just out of the box)
    if (kind == Thread)
    {
        return t < k.tab      ? Hidden(at)
               : t < k.pushed ? out + (PullBy - out) * Smooth(k.tab + 0.05f, k.pushed, t)
               : t < k.pull   ? PullBy * (1 - Smooth(k.grab, k.pull, t))
                              : 0.0f;
    }
    if (kind == Swap)
    {
        return t < k.belt ? Hidden(at) : out * (1 - Smooth(k.belt + 0.05f, k.laid, t));
    }
    return 0;
}
inline float OldLead(const Place& at, Kind kind, float t)
{
    const Times& k = Of(kind);
    return kind == Swap ? Hidden(at) * Smooth(k.opened + 0.05f, k.drawn, t) : 0.0f;
}

// The charging handle in the slap: 0 forward at rest, else how far it is back (0 to 1),
// and whether the hand has it folded out (open) or it is locked in its notch.
struct Handle
{
    float back = 0;
    bool open = false, locked = false;
};
inline Handle HandleAt(Kind kind, float t)
{
    const Times& k = Of(kind);
    Handle h;
    if (t < k.handle || t >= k.slap)
    {
        return h;
    }
    h.back = Smooth(k.handle + 0.05f, k.back, t);
    h.locked = t >= k.back;
    h.open = !h.locked;
    return h;
}

// The places it needs, on the gun: the cover's rear, under it (where it is taken), the
// tab's place, the charging handle forward and in its notch.
struct Extra
{
    Vector3 coverRear, tab, handleFront, handleRear;
};

// The new belt's tab, on its first round: where it is moved to, `lead` rounds from its place
// (the cover's turn not in it).
inline Vector3 TabAt(const Place& at, const Extra& x, float lead)
{
    return x.tab + Path(at, 1 + lead) - at.round[1];
}
inline bool TabShown(const Place& at, Kind kind, float t)
{
    return (kind == Thread || kind == Swap) && Lead(at, kind, t) < at.rounds + 0.5f;
}
inline Matrix4 TabMoved(const Place& at, const Extra& x, Kind kind, float t)
{
    return BeltReload::Turned(at, Cover(kind, t)) *
           Matrix4(MTranslation, TabAt(at, x, Lead(at, kind, t)) - x.tab);
}

// The left hand at `t`: `rest` as it holds the gun, `vest` as the reload's animation has
// it at the vest.
inline Matrix4 LeftHand(const Place& at, const Extra& x, Kind kind, const Matrix4& rest, const Matrix4& vest,
                        const Vector3& wrist, float t)
{
    const Times& k = Of(kind);
    const Vector3 left = at.To(0, 0, -1), up = at.To(0, 1, 0);
    const auto way = [&](float from, float to, const Matrix4& a, const Matrix4& b, const Vector3& out)
    { return Between(a, b, wrist, Smooth(from, to, t), out); };
    // (turned with the cover)
    const auto turned = [&](const Matrix4& hand, float angle) { return BeltReload::Turned(at, angle) * hand; };
    const Matrix4 underCover =
        Pose(rest, wrist, x.coverRear - up * 0.012f, at.To(-0.3f, 0, 1), at.To(0, 1, 0), 0.10f, 0.025f);
    const Matrix4 box = BeltReload::OnBox(at, rest, wrist);
    const Vector3 away = at.To(0, -BoxDown, -BoxOut), round = at.To(-0.12f, -0.08f, 0);
    // (the belt's end, its tab, held in the fingertips from the left, `lead` rounds from its
    // place, the palm down over it: 12-25, it was under it palm up)
    const auto tab = [&](float lead)
    { return Pose(rest, wrist, TabAt(at, x, lead) + left * 0.012f, at.To(0, 0, 1), at.To(0, -1, 0), 0.115f, 0.02f); };
    // (under the box, the palm up to it, to swing the cover up shut with it: Swap)
    const Matrix4 underBox = Pose(rest, wrist, Vector3(at.box.X(), at.boxLow, at.box.Z()), at.To(0.1f, 0, 1),
                                  at.To(0, 1, 0), 0.10f, 0.02f);
    const Matrix4 handle = Pose(rest, wrist, x.handleFront, at.To(-0.2f, 0, 1), at.To(0, 0, 1), 0.105f, 0.022f);
    const auto onHandle = [&](float back)
    { return Moved(handle, (x.handleRear - x.handleFront) * back); };
    const Matrix4 opened = turned(underCover, -CoverDown);
    // the box's part: off, to the vest, a new one on (on the open cover, Swap)
    const float boxAngle = kind == Swap ? -CoverDown : 0;
    const Matrix4 onBox = turned(box, boxAngle);
    const Vector3 boxAway = BeltReload::Turned(at, boxAngle).Rotate(away);
    const auto boxes = [&](const Matrix4& before, float from) -> Matrix4
    {
        return t < k.box     ? way(from, k.box, before, onBox, left * 0.04f)
               : t < k.off   ? Moved(onBox, boxAway * Smooth(k.box + 0.05f, k.off, t))
               : t < k.gone  ? way(k.off, k.gone, Moved(onBox, boxAway), vest, round)
               : t < k.out   ? vest
               : t < k.under ? way(k.out, k.under, vest, Moved(onBox, boxAway), round)
                             : Moved(onBox, boxAway * (1 - Smooth(k.under, k.in, t)));
    };
    const float out = at.rounds - 0.5f;
    if (t >= k.handle - 0.3f)
    {
        // the slap: from where it was to the handle, back, locked, slapped, home
        const Matrix4 from = kind == Thread ? tab(PullBy) : kind == Swap ? underBox : underCover;
        if (t < k.handle)
        {
            return way(k.handle - 0.3f, k.handle, from, handle, left * 0.04f + up * 0.03f);
        }
        if (t < k.back)
        {
            return onHandle(Smooth(k.handle + 0.05f, k.back, t));
        }
        if (t < k.slap - 0.12f)
        {
            // (off it, the palm up to it to slap it)
            return way(k.back, k.slap - 0.12f, onHandle(1), Moved(onHandle(1), left * 0.05f + up * 0.02f), VZero);
        }
        if (t < k.slap)
        {
            return way(k.slap - 0.12f, k.slap, Moved(onHandle(1), left * 0.05f + up * 0.02f), onHandle(0), VZero);
        }
        return way(k.slap, k.rest, onHandle(0), rest, left * 0.03f);
    }
    if (kind == Thread)
    {
        if (t < k.in)
        {
            return boxes(rest, 0);
        }
        return t < k.tab      ? way(k.in, k.tab, onBox, tab(out), left * 0.04f)
               : t < k.pushed ? tab(Lead(at, kind, t))
                              : tab(PullBy);
    }
    // Swap and Clear: the cover down; (Swap) the belt into the box, the boxes, the belt
    // over; the cover up
    if (t < k.cover)
    {
        return way(0, k.cover, rest, underCover, left * 0.04f);
    }
    if (t < k.opened)
    {
        return turned(underCover, Cover(kind, t));
    }
    if (kind == Clear)
    {
        return t < k.top ? opened : t < k.shut ? turned(underCover, Cover(kind, t)) : underCover;
    }
    // (the belt pushed back down into the box, the hand along it)
    const Matrix4 belt =
        turned(Pose(rest, wrist, at.round[at.rounds / 2], at.To(-0.2f, -0.2f, 1), at.To(0, -1, 0), 0.12f, 0.025f),
               -CoverDown);
    if (t < k.drawn)
    {
        return t < (k.opened + k.drawn) / 2 ? way(k.opened, (k.opened + k.drawn) / 2, opened, belt, left * 0.03f)
                                            : Moved(belt, -up * 0.03f * Smooth((k.opened + k.drawn) / 2, k.drawn, t));
    }
    if (t < k.in)
    {
        return boxes(Moved(belt, -up * 0.03f), k.drawn);
    }
    // (the new belt's end out of the box and over the cover, the hand on its tab)
    const auto drawing = [&](float lead) { return turned(tab(lead), -CoverDown); };
    return t < k.belt   ? way(k.in, k.belt, onBox, drawing(out), left * 0.05f)
           : t < k.laid ? drawing(Lead(at, kind, t))
           : t < k.top  ? way(k.laid, k.top, drawing(0), turned(underBox, -CoverDown), left * 0.04f - up * 0.03f)
           : t < k.shut ? turned(underBox, Cover(kind, t))
                        : underBox;
}

// The right hand (Thread): off the grip to the tab, pulling it to the right, back.
inline Matrix4 RightHand(const Place& at, const Extra& x, Kind kind, const Matrix4& rest, const Vector3& wrist,
                         float t)
{
    const Times& k = Of(kind);
    if (kind != Thread || t < k.pushed || t >= k.grip)
    {
        return rest;
    }
    const Vector3 right = at.To(0, 0, 1);
    const auto tab = [&](float lead)
    { return Pose(rest, wrist, TabAt(at, x, lead) + right * 0.012f, at.To(0, 0, -1), at.To(0, 1, 0), 0.11f, 0.02f); };
    if (t < k.grab)
    {
        return Between(rest, tab(PullBy), wrist, Smooth(k.pushed, k.grab, t), right * 0.05f);
    }
    if (t < k.pull)
    {
        return tab(Lead(at, kind, t));
    }
    return Between(tab(0), rest, wrist, Smooth(k.pull, k.grip, t), right * 0.05f);
}

// How far the gun is in the pose it is reloaded in, 0 to 1.
inline float Held(Kind kind, float t)
{
    return Smooth(0, 0.45f, t) * (1 - Smooth(Of(kind).rest - 0.5f, Of(kind).rest, t));
}

// The belt's Nth round: there, and how it has moved (`left` the rounds still in the old
// belt, `fresh` those of the new one). A belt `lead` rounds off its place: each round that
// far along the way to the box, not shown once inside it.
inline Round RoundAt(const Place& at, Kind kind, int n, int left, int fresh, float t)
{
    const Times& k = Of(kind);
    const Matrix4 cover = BeltReload::Turned(at, Cover(kind, t));
    const auto along = [&](float lead, int most)
    {
        Round r;
        const float u = n + lead;
        r.shown = n <= most && u < at.rounds + 0.5f;
        r.moved = cover * Matrix4(MTranslation, Path(at, std::min(u, at.rounds + 0.5f)) - at.round[n]);
        return r;
    };
    if (kind == Clear)
    {
        Round r;
        r.shown = n <= left;
        r.moved = cover;
        return r;
    }
    if (kind == Swap && t < k.drawn)
    {
        return along(OldLead(at, kind, t), left);
    }
    return along(Lead(at, kind, t), fresh);
}

// The box: how it is moved (`hand` the hand's own move, BoxInHand), on the cover as it turns.
inline Matrix4 BoxMoved(const Place& at, Kind kind, const Matrix4& hand, float t)
{
    return BoxInHand(kind, t) ? hand : BeltReload::Turned(at, Cover(kind, t));
}
} // namespace Poseidon::BeltHk
