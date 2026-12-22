#pragma once

// A belt gun fed from its right, whose belt does not come apart (the PKM): the left
// hand keeps holding the gun and the right one does all of it. The cover is opened
// every time. What is left of the old belt, its rounds and the empty links that have
// come out on the left, is drawn back into its box (five rounds or more) or thrown
// out to the left (fewer). Then the box is changed, the new belt laid in, the cover
// shut, and only then the gun is cocked.
//
// A stoppage cleared (Drill): cocked, the cover opened, the belt drawn back into its
// box (the box stays on), the loose round pulled out into the feed cradle taken out and
// thrown away (one less), the tray swept with the gun canted to the right, the cover
// shut; the trigger pulled on the empty gun and the handle drawn again; the cover
// opened again, the belt laid back in and the cover shut.
//
// The belt is a chain of places, from the last round that shows, at the box, to the
// last link, at the end of the empty part: it moves by sliding along them, each round
// and link turned as the place it comes to.

#include <Poseidon/World/Entities/Weapons/BeltReload.hpp>

namespace Poseidon::BeltRight
{
using BeltReload::Place;
using BeltReload::Round;
using BeltReload::Smooth;
using Foundation::Matrix4;
using Foundation::Vector3;

enum Kind
{
    None,  // (another gun's reload)
    Empty, // no round left
    Few,   // the rest thrown out to the left
    Many,  // the rest drawn back into the box
    Drill, // a stoppage cleared
};

inline Kind KindOf(int left)
{
    return left <= 0 ? Empty : left < BeltReload::Few ? Few : Many;
}

// `cover` on the cover, `opened` it open; `take` on the first round, `cleared` the
// rest out of the gun, `stowed` and all of it in the box; then as BeltReload's, and
// the handle: on it, drawn, back, pushed, forward, the hand home on the grip (`rest`);
// and only then the left one back to its own place (`done`).
struct Times
{
    float cover, opened;
    float take, cleared, stowed;
    float box, off, gone, out, under, in;
    float belt, laid;
    float top, shut;
    float handle, draw, drawn, push, forward, rest, done;
};

constexpr Times From(float take, float cleared, float stowed, float box)
{
    return {0.50f,       1.05f,       take,        cleared,     stowed,      box,         box + 0.30f,
            box + 0.75f, box + 0.95f, box + 1.45f, box + 1.70f, box + 2.10f, box + 2.75f, box + 3.20f,
            box + 3.55f, box + 4.00f, box + 4.08f, box + 4.36f, box + 4.44f, box + 4.68f, box + 5.20f,
            box + 5.68f};
}
// The drill's: the hand from the grip to the handle and back (CockFrom on from
// `cock`), as the reload's handle times; and its own steps.
struct DrillTimes
{
    float cover, opened;
    float take, cleared, stowed;
    float grab, grabbed, tossed;
    float sweep, swept;
    float top, shut;
    float dry, cock;
    float cover2, opened2;
    float belt, laid;
    float top2, shut2;
    float rest, done;
};
constexpr DrillTimes Clearing = {2.05f, 2.60f, 3.00f, 3.80f, 4.45f, 4.80f, 5.00f, 5.40f, 5.60f, 6.05f, 6.50f,
                                 6.85f, 7.30f, 7.50f, 9.60f, 10.15f, 10.55f, 11.10f, 11.50f, 11.85f, 12.35f, 12.85f};
// the hand on the handle, drawing it, back, pushing, forward, home: from the start of each
constexpr float AtHandle = 0.45f, Draw = 0.53f, Drawn = 0.81f, Push = 0.89f, Forward = 1.13f, Home = 1.65f;
constexpr Times DrillSteps()
{
    Times t{};
    t.rest = Clearing.rest;
    t.done = Clearing.done;
    return t;
}
constexpr Times Steps[] = {From(0, 0, 0, 1.55f), From(0, 0, 0, 1.55f), From(1.45f, 1.90f, 1.90f, 2.40f),
                           From(1.45f, 2.25f, 2.90f, 3.20f), DrillSteps()};

inline const Times& Of(Kind kind)
{
    return Steps[kind];
}

constexpr float FallTime = 1.2f;  // the empty belt's, from the last shot to its last link
constexpr float Thrown = 0.13f;   // metres the hand throws the rest to the left
constexpr float Stuffed = 0.035f; // and pushes it into the box
constexpr float Hook = 0.022f;    // the hand on the handle, behind the belt that hangs by it
constexpr float Out = 2;          // the new belt's rounds that stick out of its box
// how far ahead of the box the left wrist is, and how far it may be moved for it
constexpr float Clear = 0.06f, ClearHeld = 0.045f, ForwardMost = 0.12f, BackMost = 0.05f;
// how the box leaves the gun: down, back and out to the right, as far as his arm goes
constexpr float BoxDown = 0.11f, BoxBack = 0.05f, BoxOut = 0.03f;

// The belt's part of place `index` (Place::spot: 0 the last round's) `slide` places on.
inline Matrix4 Moved(const Place& at, int index, float slide)
{
    const int last = at.rounds + at.links - 1;
    const float to = index + slide;
    const int a = std::clamp(static_cast<int>(std::floor(to)), 0, last - 1);
    const float f = to - a, share = std::clamp(f, 0.0f, 1.0f);
    const BeltReload::Spot &p = at.spot[a], &q = at.spot[a + 1], &own = at.spot[index];
    BeltReload::Spot now;
    now.at = p.at + (q.at - p.at) * f; // (and on in line past either end)
    now.axis = (p.axis * (1 - share) + q.axis * share).Normalized();
    now.out = p.out * (1 - share) + q.out * share;
    now.out = (now.out - now.axis * now.out.DotProduct(now.axis)).Normalized();
    const Vector3 third = now.axis.CrossProduct(now.out), ownThird = own.axis.CrossProduct(own.out);
    const auto moved = [&](const Vector3& v)
    {
        return now.axis * v.DotProduct(own.axis) + now.out * v.DotProduct(own.out) + third * v.DotProduct(ownThird);
    };
    Matrix4 m = MIdentity;
    m.SetDirectionAside(moved(Vector3(1, 0, 0)));
    m.SetDirectionUp(moved(Vector3(0, 1, 0)));
    m.SetDirection(moved(Vector3(0, 0, 1)));
    m.SetPosition(now.at - moved(own.at));
    return m;
}

inline int RoundPlace(const Place& at, int n)
{
    return at.rounds - n;
}
inline int LinkPlace(const Place& at, int n)
{
    return at.rounds - 1 + n;
}

inline Round Slid(const Place& at, int index, float slide)
{
    Round r;
    const float to = index + slide;
    r.shown = to > -0.5f && to < at.rounds + at.links - 0.5f;
    r.moved = r.shown ? Moved(at, index, slide) : Matrix4(MIdentity);
    return r;
}

// Places the empty belt has slid out, `since` the last shot (less than 0: long ago).
inline float Fallen(const Place& at, float since)
{
    return at.links * (since < 0 ? 1.0f : std::clamp(since / FallTime, 0.0f, 1.0f));
}

// Whether the cover over the links' way out stands open on them.
inline bool PortOpen(int links, float fallen, float cover)
{
    return links >= 2 && fallen < 1.5f && cover <= 0;
}

inline float Cover(const Place& at, Kind kind, float t)
{
    if (kind == Drill)
    {
        const DrillTimes& d = Clearing;
        return at.open * (Smooth(d.cover + 0.05f, d.opened, t) * (1 - Smooth(d.top + 0.03f, d.shut, t)) +
                          Smooth(d.cover2 + 0.05f, d.opened2, t) * (1 - Smooth(d.top2 + 0.03f, d.shut2, t)));
    }
    const Times& k = Of(kind);
    return at.open * Smooth(k.cover + 0.05f, k.opened, t) * (1 - Smooth(k.top + 0.03f, k.shut, t));
}

inline float Pulled(Kind kind, float t)
{
    if (kind == Drill)
    {
        const auto once = [](float u)
        { return BeltReload::Travel * Smooth(Draw, Drawn, u) * (1 - Smooth(Push, Forward, u)); };
        return once(t) + once(t - Clearing.cock);
    }
    const Times& k = Of(kind);
    return BeltReload::Travel * Smooth(k.draw, k.drawn, t) * (1 - Smooth(k.push, k.forward, t));
}

inline float Held(Kind kind, float t)
{
    return Smooth(0, 0.45f, t) * (1 - Smooth(Of(kind).rest, Of(kind).done, t));
}

// How far the drill cants the gun, its top to the right, as the tray is swept (radians,
// less than 0: to the right).
inline float Cant(Kind kind, float t)
{
    const DrillTimes& d = Clearing;
    return kind == Drill ? -BeltReload::SweepCant * Smooth(d.tossed, d.sweep, t) * (1 - Smooth(d.swept, d.top, t)) : 0;
}

// Places the old belt has slid on (the new one, once it is there, short of its own).
inline float Slide(const Place& at, Kind kind, int links, float t)
{
    const Times& k = Of(kind);
    if (kind == Drill)
    {
        const DrillTimes& d = Clearing;
        return t >= d.belt ? -(at.rounds - Out) * (1 - Smooth(d.belt + 0.05f, d.laid, t))
                           : -(at.rounds - 1) * Smooth(d.take + 0.08f, d.cleared, t) -
                                 (links + 1) * Smooth(d.cleared - 0.05f, d.stowed, t);
    }
    if (t >= k.out)
    {
        return -(at.rounds - Out) * (1 - Smooth(k.belt + 0.05f, k.laid, t));
    }
    if (kind == Few)
    {
        const float x = std::clamp((t - k.take - 0.08f) / (k.cleared + 0.25f - k.take - 0.08f), 0.0f, 1.0f);
        return (at.rounds + at.links) * x * std::sqrt(x);
    }
    return kind == Many ? -(at.rounds - 1) * Smooth(k.take + 0.08f, k.cleared, t) -
                              (links + 1) * Smooth(k.cleared - 0.05f, k.stowed, t)
                        : 0;
}

// The right hand with the belt's first round, that round at place `index`: from above
// on the tray, from its right side where it hangs.
inline Matrix4 OnBelt(const Place& at, const Matrix4& like, const Vector3& wrist, float index, const Vector3& off)
{
    const float u = std::clamp(1 - index / (at.rounds - 1), 0.0f, 1.0f);
    const int a = std::clamp(static_cast<int>(index), 0, at.rounds - 2);
    const Vector3 spot = at.spot[a].at + (at.spot[a + 1].at - at.spot[a].at) * (index - a);
    return BeltReload::Pose(like, wrist, spot + at.To(0.01f, 0.010f * (1 - u), 0.008f * u) + off,
                            at.To(-0.35f, -0.1f - 0.35f * u, -0.9f + 0.45f * u), at.To(0, -1 + 0.45f * u, -0.8f * u),
                            0.135f, 0.026f);
}

// The right hand on the box in its place.
inline Matrix4 OnOldBox(const Place& at, const Matrix4& like, const Vector3& wrist)
{
    return BeltReload::Pose(like, wrist, at.box + at.back * 0.02f, at.To(-0.9f, 0.1f, -0.2f), at.To(0, 0, -1), 0.11f,
                            0.03f + at.boxHalf);
}

// The right hand at `t`: `rest` as it has the pistol grip, `vest` where it takes the
// new box from.
inline Matrix4 RightHand(const Place& at, Kind kind, int links, const Matrix4& rest, const Matrix4& vest,
                         const Vector3& wrist, float t)
{
    const Times& k = Of(kind);
    const Vector3 up = at.To(0, 1, 0), right = at.To(0, 0, 1), none = at.To(0, 0, 0);
    const Vector3 away = at.To(BoxBack, -BoxDown, BoxOut);
    const auto way = [&](float from, float to, const Matrix4& a, const Matrix4& b, const Vector3& out)
    { return BeltReload::Between(a, b, wrist, Smooth(from, to, t), out); };
    const auto cover = [&](float angle)
    {
        return BeltReload::Turned(at, angle) *
               BeltReload::Pose(rest, wrist, at.cover, at.To(-0.75f, 0.35f, -0.3f), at.To(0.1f, 0, -1), 0.115f, 0.03f);
    };
    const auto belt = [&](float index, const Vector3& off) { return OnBelt(at, rest, wrist, index, off); };
    const float first = static_cast<float>(at.rounds - 1);
    const Matrix4 box = OnOldBox(at, rest, wrist);
    const auto handle = [&](float there) { return BeltReload::AtHandle(at, rest, there, Pulled(kind, t) + Hook); };
    if (kind == Drill)
    {
        const DrillTimes& d = Clearing;
        // the handle drawn and pushed home, the hand back on the grip (`u` from its start)
        const auto cocking = [&](float u) { return handle(Smooth(0, AtHandle, u) * (1 - Smooth(Forward, Home, u))); };
        const auto pushed = [&](float u) { return belt(0, at.To(0, -Stuffed * u, 0)); };
        const Matrix4 cradle = belt(first, at.To(0, 0.012f, 0));
        const Matrix4 thrown = BeltReload::Moved(cradle, at.To(0, -0.05f, 0.18f));
        const auto swept = [&](float u) { return belt(first, right * (BeltReload::Swept * u)); };
        return t < Home         ? cocking(t)
               : t < d.cover    ? way(Home, d.cover, rest, cover(0), right * 0.05f + up * 0.02f)
               : t < d.opened   ? cover(Cover(at, kind, t))
               : t < d.take     ? way(d.opened, d.take, cover(at.open), belt(first, none), right * 0.05f)
               : t < d.cleared  ? belt(first * (1 - Smooth(d.take + 0.08f, d.cleared, t)), none)
               : t < d.stowed   ? pushed(Smooth(d.cleared, d.stowed, t))
               : t < d.grab     ? way(d.stowed, d.grab, pushed(1), cradle, up * 0.03f)
               : t < d.grabbed  ? cradle
               : t < d.tossed   ? way(d.grabbed, d.tossed, cradle, thrown, up * 0.05f)
               : t < d.sweep    ? way(d.tossed, d.sweep, thrown, swept(0), up * 0.04f)
               : t < d.swept    ? swept(Smooth(d.sweep, d.swept, t))
               : t < d.top      ? way(d.swept, d.top, swept(1), cover(at.open), right * 0.06f)
               : t < d.shut + 0.05f ? cover(Cover(at, kind, t))
               : t < d.dry      ? way(d.shut + 0.05f, d.dry, cover(0), rest, right * 0.04f)
               : t < d.cock     ? rest
               : t < d.cock + Home ? cocking(t - d.cock)
               : t < d.cover2   ? way(d.cock + Home, d.cover2, rest, cover(0), right * 0.05f + up * 0.02f)
               : t < d.opened2  ? cover(Cover(at, kind, t))
               : t < d.belt     ? way(d.opened2, d.belt, cover(at.open), belt(Out - 1, none), right * 0.07f)
               : t < d.laid     ? belt(first + Slide(at, kind, links, t), none)
               : t < d.top2     ? way(d.laid, d.top2, belt(first, none), cover(at.open), right * 0.06f)
               : t < d.shut2 + 0.05f ? cover(Cover(at, kind, t))
                                     : way(d.shut2 + 0.05f, d.rest, cover(0), rest, right * 0.04f);
    }
    if (t < k.cover)
    {
        return way(0, k.cover, rest, cover(0), right * 0.05f + up * 0.02f);
    }
    if (t < k.opened)
    {
        return cover(Cover(at, kind, t));
    }
    // what is left of the old belt
    Matrix4 before = cover(at.open);
    float from = k.opened;
    if (kind == Few)
    {
        const auto thrown = [&](float u)
        { return belt(first, at.To(0, 0.12f * u * (1 - u) - 0.02f * u, -Thrown * u)); };
        if (t < k.take)
        {
            return way(k.opened, k.take, before, thrown(0), right * 0.05f);
        }
        if (t < k.cleared)
        {
            return thrown(Smooth(k.take + 0.08f, k.cleared, t));
        }
        before = thrown(1), from = k.cleared;
    }
    else if (kind == Many)
    {
        const auto pushed = [&](float u) { return belt(0, at.To(0, -Stuffed * u, 0)); };
        if (t < k.take)
        {
            return way(k.opened, k.take, before, belt(first, none), right * 0.05f);
        }
        if (t < k.cleared)
        {
            return belt(first * (1 - Smooth(k.take + 0.08f, k.cleared, t)), none);
        }
        if (t < k.stowed)
        {
            return pushed(Smooth(k.cleared, k.stowed, t));
        }
        before = pushed(1), from = k.stowed;
    }
    // to the vest and back round his side, as the left one
    const Vector3 round = at.To(-0.06f, -0.06f, 0.04f);
    if (t < k.belt)
    {
        return t < k.box     ? way(from, k.box, before, box, right * 0.09f)
               : t < k.off   ? BeltReload::Moved(box, away * Smooth(k.box + 0.05f, k.off, t))
               : t < k.gone  ? way(k.off, k.gone, BeltReload::Moved(box, away), vest, round)
               : t < k.out   ? vest
               : t < k.under ? way(k.out, k.under, vest, BeltReload::Moved(box, away), round)
               : t < k.in    ? BeltReload::Moved(box, away * (1 - Smooth(k.under, k.in, t)))
                             : way(k.in, k.belt, box, belt(Out - 1, none), right * 0.07f);
    }
    if (t < k.laid)
    {
        return belt(first + Slide(at, kind, links, t), none);
    }
    return t < k.top            ? way(k.laid, k.top, belt(first, none), cover(at.open), right * 0.06f)
           : t < k.shut + 0.05f ? cover(Cover(at, kind, t))
           : t < k.handle       ? way(k.shut + 0.05f, k.handle, cover(0), handle(1), right * 0.09f)
                                : handle(1 - Smooth(k.forward, k.rest, t));
}

// How far the left hand, its wrist at `wrist`, is moved along the gun: forward, clear of
// the box and of the links that hang by it; and while it alone holds the gun (`held`),
// nearer its middle, as far as they leave it room.
inline Vector3 LeftMoved(const Place& at, const Vector3& wrist, float held)
{
    const float room = at.boxFront - wrist.DotProduct(at.back);
    const float forward = std::clamp(room - Clear, -ForwardMost, 0.0f);
    return at.back * (forward * (1 - held) + std::clamp(room - ClearHeld, -ForwardMost, BackMost) * held);
}

inline bool BoxShown(Kind kind, float t)
{
    return kind == Drill || t < Of(kind).gone || t >= Of(kind).out;
}
inline bool BoxInHand(Kind kind, float t)
{
    return kind != Drill && BoxShown(kind, t) && t >= Of(kind).box && t < Of(kind).in;
}

// The belt's Nth round and Nth link, `left` rounds and `links` in the old one, `fresh`
// rounds in the new one, `box` how its box has moved.
inline Round RoundAt(const Place& at, Kind kind, int n, int left, int links, int fresh, const Matrix4& box, float t)
{
    if (kind == Drill)
    {
        return n <= left ? Slid(at, RoundPlace(at, n), Slide(at, kind, links, t)) : Round();
    }
    if (t >= Of(kind).out)
    {
        Round r = Slid(at, RoundPlace(at, n), Slide(at, kind, links, t));
        r.shown = r.shown && n <= fresh;
        r.moved = box * r.moved;
        return r;
    }
    return n <= left ? Slid(at, RoundPlace(at, n), Slide(at, kind, links, t)) : Round();
}
inline Round LinkAt(const Place& at, Kind kind, int n, int links, float fallen, float t)
{
    const float out = kind == Drill ? Clearing.belt : Of(kind).out;
    return n <= links && t < out ? Slid(at, LinkPlace(at, n), kind == Empty ? fallen : Slide(at, kind, links, t))
                                 : Round();
}
} // namespace Poseidon::BeltRight
