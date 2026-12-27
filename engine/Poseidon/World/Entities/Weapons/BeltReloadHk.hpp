#pragma once

// The HK21's belt, changed by hand (12-24). Its feed cover is hinged at its front and
// swings down at the rear, and the box hangs on the cover and goes down with it.
//
// All begin with the left hand pulling the charging handle back and locking it in its notch,
// the bolt held open the whole reload (to let the barrel cool: 12-25), and end with the HK
// slap: the left hand back on the locked handle and slapping it forward.
//
// Empty (Thread): the cover stays shut. The left hand takes the empty box off and puts a
// new one on, takes the new belt's end out of it and pushes it, the pull tab on its first
// round, through the gap between the cover and the tray from the left, the rounds coming
// out of the box behind it one by one, until the tab sticks out on the right, and goes back
// to where it holds the gun; only then the right hand takes the tab and pulls the belt the
// rest of the way into its place.
//
// Rounds left (Swap): the left hand swings the cover down (the box with it), pushes the
// belt back into the box, takes the box off the open cover and puts a new one on, draws
// its belt out of it over the open cover and swings the whole of it, cover, box and belt,
// up shut.
//
// A stoppage (Clear): as Swap, but the box left on: the cover down, the belt pushed back
// into the box, the tray swept, the same belt drawn out over the cover again, all of it
// swung up shut.
//
// The left hand does all but the tab's pull; the right one stays on the pistol grip.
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
    Clear,  // a stoppage: the cover down, the belt into the box, the tray swept, the belt back
};

inline Kind KindOf(int left, bool stoppage = false)
{
    return stoppage && left > 0 ? Clear : left <= 0 ? Thread : Swap;
}

constexpr float CoverDown = 40 * 3.14159265f / 180; // how far the cover swings down
constexpr float PullBy = 1.2f;                       // rounds of the belt the right hand pulls through (Thread)
constexpr float BoxDown = 0.10f, BoxOut = 0.06f;    // the box off its hooks: down, and out to the left

// The left hand: on the charging handle, it back and locked; (Swap, Clear) on the cover, it
// down, the belt pushed back into the box; (Swap, Thread) on the box, it off, gone to the
// vest, out with the new one, under the gun, on; (Clear) the tray swept; (Swap, Clear) on the
// belt's end, it drawn over the cover; on the cover, it shut; (Thread) on the belt's end, it
// through, back where it holds the gun (`rest`); the right hand (Thread) on the tab, it
// pulled, back on the grip; the left hand on the locked handle, it slapped forward, back
// where it holds the gun.
struct Times
{
    float lock, locked;
    float cover, opened, drawn;
    float box, off, gone, out, under, in;
    float belt, laid, top, shut;
    float sweep, swept;
    float tab, pushed, home, grab, pull, grip;
    float handle, back, slap, rest;
};
constexpr Times ThreadTimes = {0.30f, 0.65f, 0,     0,     0,     1.15f, 1.45f, 1.85f, 2.55f, 2.95f, 3.25f, 0, 0, 0, 0,
                               0,     0,     3.65f, 4.35f, 4.75f, 5.10f, 5.45f, 5.85f, 6.20f, 6.45f, 6.85f, 7.35f};
constexpr Times SwapTimes = {0.30f, 0.65f, 1.20f, 1.60f, 2.20f, 2.30f, 2.60f, 3.00f, 3.70f, 4.10f, 4.40f, 4.80f, 5.50f,
                             5.70f, 6.10f, 0,     0,     0,     0,     0,     0,     0,     0,     6.40f, 6.65f, 7.05f,
                             7.55f};
constexpr Times ClearTimes = {0.30f, 0.65f, 1.20f, 1.60f, 2.20f, 0,     0,     0,     0,     0,     0,     3.30f, 4.00f,
                              4.20f, 4.60f, 2.40f, 3.00f, 0,     0,     0,     0,     0,     0,     4.90f, 5.15f, 5.55f,
                              6.05f};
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
    if (kind == Swap || kind == Clear)
    {
        return t < k.belt ? Hidden(at) : out * (1 - Smooth(k.belt + 0.05f, k.laid, t));
    }
    return 0;
}
inline float OldLead(const Place& at, Kind kind, float t)
{
    const Times& k = Of(kind);
    return kind == Swap || kind == Clear ? Hidden(at) * Smooth(k.opened + 0.05f, k.drawn, t) : 0.0f;
}

// The charging handle: 0 forward at rest, else how far it is back (0 to 1), and whether the
// hand has it folded out (open, pulled back at the start) or it is locked in its notch (the
// whole reload, until the slap).
struct Handle
{
    float back = 0;
    bool open = false, locked = false;
};
inline Handle HandleAt(Kind kind, float t)
{
    const Times& k = Of(kind);
    Handle h;
    if (t >= k.slap)
    {
        return h;
    }
    h.back = Smooth(k.lock + 0.05f, k.locked, t);
    h.locked = t >= k.locked;
    h.open = !h.locked && t >= k.lock; // (folded out once the hand has it)
    return h;
}

// The places it needs, on the gun: the cover's rear, under it (where it is taken), the
// tab's place, the charging handle forward and in its notch.
struct Extra
{
    Vector3 coverRear, tab, handleFront, handleRear;
};

// How far right of the tab the right hand takes it (m): it reached 5 to 8 cm too far
// across the gun for it (the owner 12-27)
constexpr float TabTakenRight = 0.012f + 0.05f;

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
    // the start: to the handle, it pulled back and locked
    if (t < k.lock)
    {
        return way(0, k.lock, rest, handle, left * 0.04f + up * 0.03f);
    }
    if (t < k.locked)
    {
        return onHandle(Smooth(k.lock + 0.05f, k.locked, t));
    }
    if (t >= k.handle - 0.3f)
    {
        // the slap: from where it was to the locked handle, slapped, home
        const Matrix4 from = kind == Thread ? rest : underBox;
        if (t < k.handle)
        {
            return way(k.handle - 0.3f, k.handle, from, onHandle(1), left * 0.04f + up * 0.03f);
        }
        if (t < k.back)
        {
            return onHandle(1);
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
            return boxes(onHandle(1), k.locked);
        }
        // (the belt through, then the hand back on the gun before the right one takes the tab)
        return t < k.tab      ? way(k.in, k.tab, onBox, tab(out), left * 0.04f)
               : t < k.pushed ? tab(Lead(at, kind, t))
               : t < k.home   ? way(k.pushed, k.home, tab(PullBy), rest, left * 0.04f + up * 0.02f)
                              : rest;
    }
    // Swap and Clear: the cover down; the belt into the box; (Swap) the boxes, (Clear) the
    // tray swept; the belt over; the cover up
    if (t < k.cover)
    {
        return way(k.locked, k.cover, onHandle(1), underCover, left * 0.04f);
    }
    if (t < k.opened)
    {
        return turned(underCover, Cover(kind, t));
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
    // (the belt's end out of the box and over the cover, the hand on it: a new one's, Swap)
    const auto drawing = [&](float lead) { return turned(tab(lead), -CoverDown); };
    if (kind == Clear)
    {
        // (the tray swept with the fingers, across and back, the palm down)
        const Matrix4 tray =
            Pose(rest, wrist, at.round[1] + up * 0.012f, at.To(0, 0, 1), at.To(0, -1, 0), 0.115f, 0.02f);
        const auto sweeping = [&](float u) { return Moved(tray, left * (0.035f * std::sin(6.2831853f * u))); };
        if (t < k.sweep)
        {
            return way(k.drawn, k.sweep, Moved(belt, -up * 0.03f), sweeping(0), up * 0.03f);
        }
        if (t < k.swept)
        {
            return sweeping(Smooth(k.sweep, k.swept, t));
        }
        if (t < k.belt)
        {
            return way(k.swept, k.belt, sweeping(1), drawing(out), left * 0.05f);
        }
    }
    else if (t < k.in)
    {
        return boxes(Moved(belt, -up * 0.03f), k.drawn);
    }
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
    // (only once the left hand is back on the gun: 12-25)
    if (kind != Thread || t < k.home || t >= k.grip)
    {
        return rest;
    }
    const Vector3 right = at.To(0, 0, 1);
    const float out = TabTakenRight;
    const auto tab = [&](float lead)
    { return Pose(rest, wrist, TabAt(at, x, lead) + right * out, at.To(0, 0, -1), at.To(0, 1, 0), 0.11f, 0.02f); };
    if (t < k.grab)
    {
        return Between(rest, tab(PullBy), wrist, Smooth(k.home, k.grab, t), right * 0.05f);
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
    if ((kind == Swap || kind == Clear) && t < k.drawn)
    {
        return along(OldLead(at, kind, t), left);
    }
    // (a stoppage's: the same belt out again)
    return along(Lead(at, kind, t), kind == Clear ? left : fresh);
}

// The box: how it is moved (`hand` the hand's own move, BoxInHand), on the cover as it turns.
inline Matrix4 BoxMoved(const Place& at, Kind kind, const Matrix4& hand, float t)
{
    return BoxInHand(kind, t) ? hand : BeltReload::Turned(at, Cover(kind, t));
}
} // namespace Poseidon::BeltHk
