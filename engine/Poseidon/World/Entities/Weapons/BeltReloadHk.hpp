#pragma once

// The HK21's belt, changed by hand (12-24). Its feed cover is hinged at its front and
// swings down at the rear, and the box hangs on the cover and goes down with it.
//
// Empty (Thread): the cover stays shut. The left hand takes the empty box off and puts a
// new one on, takes the new belt's end and pushes its tab through the gap between the
// cover and the tray from the left, until it sticks out on the right; the right hand
// takes the tab and pulls the belt through into its place.
//
// Rounds left (Swap): the left hand swings the cover down (the box with it), draws the
// belt back into the box, takes the box off the open cover and puts a new one on, lays
// its belt over the open cover and swings the whole of it, cover, box and belt, up shut.
//
// Both end with the HK slap: the left hand pulls the charging handle back, locks it in
// its notch and slaps it forward. The left hand does all but the pull; the right one
// stays on the pistol grip.
//
// Everything is in the weapon model's frame; times are seconds.

#include <Poseidon/World/Entities/Weapons/BeltReload.hpp>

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
};

inline Kind KindOf(int left)
{
    return left <= 0 ? Thread : Swap;
}

constexpr float CoverDown = 40 * 3.14159265f / 180; // how far the cover swings down
constexpr float Threaded = 0.11f; // metres the new belt comes in from the left as it is threaded
constexpr float Pulled = 0.035f;  // of which the right hand pulls the last
constexpr float BoxDown = 0.10f, BoxOut = 0.06f; // the box off its hooks: down, and out to the left

// The left hand: (Swap) on the cover, it down, the belt drawn back into the box; on
// the box, it off, gone to the vest, out with the new one, under the gun, on; (Swap)
// on the belt, it laid over the cover, on the cover, it shut; (Thread) on the belt's
// tab, it through; the right hand (Thread) on the tab, it pulled, back on the grip; the
// left hand on the charging handle, it back in its notch, slapped forward, back where
// it holds the gun (`rest`).
struct Times
{
    float cover, opened, drawn;
    float box, off, gone, out, under, in;
    float belt, laid, top, shut;
    float tab, pushed, grab, pull, grip;
    float handle, back, slap, rest;
};
constexpr Times ThreadTimes = {0, 0, 0, 0.45f, 0.75f, 1.15f, 1.85f, 2.25f, 2.55f, 0, 0, 0, 0,
                               2.95f, 3.45f, 3.75f, 4.10f, 4.50f, 4.40f, 4.75f, 5.15f, 5.65f};
constexpr Times SwapTimes = {0.45f, 0.85f, 1.35f, 1.45f, 1.75f, 2.15f, 2.85f, 3.25f, 3.55f, 3.95f, 4.45f, 4.65f, 5.05f,
                             0,     0,     0,     0,     0,     5.35f, 5.70f, 6.10f, 6.60f};
inline const Times& Of(Kind kind)
{
    return kind == Thread ? ThreadTimes : SwapTimes;
}
inline float Length(Kind kind)
{
    return Of(kind).rest;
}

// The cover's angle (BeltReload::Turned's: less than 0 its rear down).
inline float Cover(Kind kind, float t)
{
    if (kind != Swap)
    {
        return 0;
    }
    const Times& k = Of(kind);
    return -CoverDown * Smooth(k.cover + 0.05f, k.opened, t) * (1 - Smooth(k.top + 0.05f, k.shut, t));
}

// Whether the box is there to see, and whether it is in the hand.
inline bool BoxShown(Kind kind, float t)
{
    return t < Of(kind).gone || t >= Of(kind).out;
}
inline bool BoxInHand(Kind kind, float t)
{
    return BoxShown(kind, t) && t >= Of(kind).box && t < Of(kind).in;
}

// How far the belt is off its place, to the left (Thread: coming in from the left).
inline float BeltOff(Kind kind, float t)
{
    const Times& k = Of(kind);
    if (kind != Thread || t < k.out)
    {
        return 0;
    }
    if (t < k.tab)
    {
        return Threaded;
    }
    if (t < k.pull)
    {
        return Threaded - (Threaded - Pulled) * Smooth(k.tab + 0.05f, k.pushed, t) - Pulled * Smooth(k.grab, k.pull, t);
    }
    return 0;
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
    // (the belt's end, the tab, held from below in the fingertips, left of its place)
    const auto tab = [&](float off)
    { return Pose(rest, wrist, x.tab + left * off, at.To(0, 0, 1), at.To(0, 1, 0), 0.115f, 0.02f); };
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
    if (t >= k.handle - 0.3f)
    {
        // the slap: from where it was to the handle, back, locked, slapped, home
        const Matrix4 from = kind == Swap ? underCover : tab(Pulled);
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
        return t < k.tab  ? way(k.in, k.tab, onBox, tab(Threaded), left * 0.04f)
               : t < k.pushed ? tab(BeltOff(kind, t))
                              : tab(Threaded - (Threaded - Pulled));
    }
    // Swap: the cover down, the belt into the box, the boxes, the belt over, the cover up
    if (t < k.cover)
    {
        return way(0, k.cover, rest, underCover, left * 0.04f);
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
    if (t < k.in)
    {
        return boxes(Moved(belt, -up * 0.03f), k.drawn);
    }
    const Matrix4 laying = turned(
        Pose(rest, wrist, at.round[1] + up * 0.01f, at.To(-0.35f, -0.1f, 0.9f), at.To(0, -1, 0), 0.135f, 0.028f),
        -CoverDown);
    return t < k.belt   ? way(k.in, k.belt, onBox, Moved(laying, left * 0.04f), left * 0.05f)
           : t < k.laid ? Moved(laying, left * (0.04f * (1 - Smooth(k.belt, k.laid, t))))
           : t < k.top  ? way(k.laid, k.top, laying, opened, left * 0.04f)
           : t < k.shut ? turned(underCover, Cover(kind, t))
                        : underCover;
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
    const Matrix4 tab = Pose(rest, wrist, x.tab + right * 0.012f, at.To(0, 0, -1), at.To(0, 1, 0), 0.11f, 0.02f);
    const float pulled = Pulled * Smooth(k.grab, k.pull, t);
    if (t < k.grab)
    {
        return Between(rest, Moved(tab, -right * Pulled), wrist, Smooth(k.pushed, k.grab, t), right * 0.05f);
    }
    if (t < k.pull)
    {
        return Moved(tab, right * (pulled - Pulled));
    }
    return Between(tab, rest, wrist, Smooth(k.pull, k.grip, t), right * 0.05f);
}

// How far the gun is in the pose it is reloaded in, 0 to 1.
inline float Held(Kind kind, float t)
{
    return Smooth(0, 0.45f, t) * (1 - Smooth(Of(kind).rest - 0.5f, Of(kind).rest, t));
}

// The belt's Nth round: there, and how it has moved (`left` the rounds still in the old
// belt, `fresh` those of the new one, `box` how its box has moved).
inline Round RoundAt(const Place& at, Kind kind, int n, int left, int fresh, const Matrix4& box, float t)
{
    const Times& k = Of(kind);
    Round r;
    const Vector3 toLeft = at.To(0, 0, -1);
    if (kind == Thread)
    {
        // the new belt, from the box in, coming in from the left
        r.shown = t >= k.in && n <= fresh;
        r.moved = Matrix4(MTranslation, toLeft * BeltOff(kind, t));
        if (t >= k.in && t < k.tab)
        {
            r.moved = box * r.moved; // (still with the box as it comes on)
        }
        return r;
    }
    const Matrix4 cover = BeltReload::Turned(at, Cover(kind, t));
    if (t < k.drawn)
    {
        // the old belt, pushed back into the box from its end at the tray
        const float back = Smooth(k.opened, k.drawn, t) * at.rounds;
        r.shown = n <= left && back < at.rounds + 0.65f - n;
        r.moved = cover;
        return r;
    }
    if (t < k.belt)
    {
        return r; // (in the box)
    }
    // the new one laid over the open cover, the first of them last, then shut with it
    const float laid = Smooth(k.belt, k.laid, t) * at.rounds;
    r.shown = n <= fresh && laid >= at.rounds + 0.35f - n;
    r.moved = cover;
    (void)box;
    return r;
}

// The box: how it is moved (`hand` the hand's own move, BoxInHand), on the cover as it turns.
inline Matrix4 BoxMoved(const Place& at, Kind kind, const Matrix4& hand, float t)
{
    return BoxInHand(kind, t) ? hand : BeltReload::Turned(at, Cover(kind, t));
}

// The belt's tab (Thread): shown from the new belt on until the reload ends, moved as its rounds.
inline bool TabShown(Kind kind, float t)
{
    return kind == Thread && t >= Of(kind).in;
}
} // namespace Poseidon::BeltHk
