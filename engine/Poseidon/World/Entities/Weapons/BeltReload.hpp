#pragma once

// A belt-fed gun reloaded by hand, with a feed cover of its own (the owner 12-15, the
// M240, as it is taught). Empty or nearly: the right hand draws the cocking
// handle back and pushes it forward again (it has no spring), the left one opens
// the feed cover, takes the box off, sweeps the tray, puts a new box on, lays its
// belt on the tray and shuts the cover. With more left: the cover stays shut, the
// belt is parted outside the tray, the box changed and the new belt linked on.
//
// A stoppage cleared (Drill): cocked, the cover opened, the belt drawn off the tray
// back into its box (the box stays on), the tray swept with the gun canted to the left,
// the cover shut; the trigger pulled on the empty gun and the handle drawn again; the
// cover opened again, the belt laid back on the tray and the cover shut.
//
// Everything is in the weapon model's frame; times are seconds.

#include <Poseidon/World/Entities/Weapons/LauncherReload.hpp>

namespace Poseidon::BeltReload
{
using Foundation::Matrix4;
using Foundation::Vector3;

constexpr int Few = 5;    // fewer rounds than this left: the cover opened
constexpr int Tray = 5;   // the rounds that stay when it is not, 1 to this
constexpr int Most = 13;  // rounds that show at all, at the most (the M249's; Place::rounds)
constexpr int Least = 8;  // and at the least (the M240's)
constexpr int Links = 18; // links of an empty belt that stays in one piece, at the most (the PKM's)

constexpr float CoverAngle = 95 * 3.14159265f / 180;
constexpr float SightDown = 0.012f; // metres a sight on the cover may go under its hinge, ahead of it
constexpr float Travel = 0.10f;     // metres the cocking handle comes back
constexpr float Fist = 0.128f;      // the right hand on the pistol grip, as BoltHandle's
constexpr float PastTip = 0.010f;   // and on the handle
constexpr float BoxDown = 0.13f, BoxOut = 0.05f; // metres the box goes before it is away from the gun
constexpr float Swept = 0.14f;      // metres the tray's rounds are pushed
constexpr float Ahead = 0.07f, Down = 0.15f, Muzzle = 12 * 3.14159265f / 180; // how the gun is held for it, off its bipod

// The right hand at the handle, drawing, back, pushing, forward, at the grip.
constexpr float Handle = 0.42f, Draw = 0.50f, Drawn = 0.78f, Push = 0.86f, Forward = 1.10f, Grip = 1.55f;

// The left hand, once the right one is back on the grip and has settled there
// Times: `box` on the old box, `off` it away, `vest` there, `out` with the
// new one, `under` the gun, `in` it on, `rest` back where it holds the gun.
struct Times
{
    float cover, opened;     // on the cover, it open
    float link, parted;      // on the belt, it apart
    float box, off, gone;    // (`gone`: the box out of sight)
    float sweep, swept;
    float out, under, in;
    float belt, laid;        // on the new belt, it on the tray
    float top, shut;         // on the cover again, it shut
    float again, linked;     // on the two belts, they one
    float rest;
    // a stoppage's drill (Drill) only: on the belt and it back in the box, the cover
    // on and shut the first time, the empty gun fired and cocked again, the cover
    // on and open the second time
    float lift, lifted;
    float close, closed;
    float dry, cock;
    float cover2, opened2;
};
constexpr float Start = Grip + 0.15f;
constexpr Times Open = {2.15f, 2.70f, 0, 0, 3.25f, 3.55f, 4.00f, 4.75f, 5.20f, 6.05f,
                        6.55f, 6.80f, 7.20f, 7.75f, 8.20f, 8.55f, 0, 0, 9.10f};
constexpr Times Quick = {0, 0, 0.50f, 0.65f, 1.00f, 1.30f, 1.75f, 0, 0, 1.95f,
                         2.50f, 2.75f, 0, 0, 0, 0, 3.20f, 3.40f, 3.95f};
constexpr Times Drill = {2.15f, 2.70f, 0,     0,     0,     0,     0,     4.05f, 4.50f, 0,
                         0,     0,     8.90f, 9.45f, 9.85f, 10.20f, 0,    0,     10.75f,
                         3.05f, 3.65f, 4.95f, 5.30f, 5.75f, 5.95f, 8.00f, 8.55f};
constexpr float Vest = 5.85f; // (the open one's: at the vest after the sweep)

// Which of them (`open`): 0 the cover kept shut, 1 opened, Clearing the stoppage drill.
constexpr int Clearing = 2;
inline const Times& Of(int open)
{
    return open == Clearing ? Drill : open ? Open : Quick;
}


// A place along a belt: where, the way its round or link points and the way on to the
// next one (across it).
struct Spot
{
    Vector3 at, axis, out;
};

// The gun: the way back along the bore, the cover's hinge and where it is taken,
// the cocking handle's tip, the box's middle and half its width, its rounds.
struct Place
{
    Vector3 back, hinge, cover, tip, box;
    float boxHalf = 0.056f;
    float open = CoverAngle;  // how far the cover goes (less where its sight would meet the barrel: Opens)
    int rounds = Least;       // of its belt that show
    Vector3 round[Most + 1];  // (from 1)
    // a belt fed from the right that stays in one piece (BeltReloadRight.hpp): its empty
    // links, and the places from its last round to its last link
    bool fromRight = false;
    int links = 0;
    float boxFront = 0; // the box's front, along `back`
    float boxLow = 0;   // and its underside
    // its cocking handle stands upright (the MG3's, "bolt_handle_upright"): the hand that takes
    // it turned a quarter round the upright, counterclockwise seen from above (AtHandle)
    bool upright = false;
    Spot spot[Most + Links];

    // the rounds of a new belt drawn out of the box, 1 to this: the rest stick out of
    // it as it comes
    int Laid() const { return rounds - 2; }
    // whether the box hangs at its left side, where the hand holds it, not under it
    bool BoxAtSide() const { return box.DotProduct(back.CrossProduct(Vector3(0, 1, 0))) < -0.05f; }

    Vector3 To(float along, float height, float right) const
    {
        const Vector3 up(0, 1, 0);
        return back * along + up * height + back.CrossProduct(up) * right;
    }
};

inline float Smooth(float from, float to, float t)
{
    return MagazineGripping::BoltCatch::Smooth(from, to, t);
}

// How far the drill cants the gun, its top to the left, as the tray is swept (radians).
constexpr float SweepCant = 0.35f;
inline float Cant(int open, float t)
{
    return open == Clearing ? SweepCant * Smooth(Drill.lifted, Drill.sweep, t) * (1 - Smooth(Drill.swept, Drill.close, t))
                            : 0;
}

// How far the cover can turn, `sight` a point of what is on it.
inline float Opens(const Place& at, const Vector3& sight, float most)
{
    const float ahead = (at.hinge - sight).DotProduct(at.back), over = sight.Y() - at.hinge.Y();
    constexpr float Step = 5 * 3.14159265f / 180;
    for (float angle = 0; angle < most - 1e-3f; angle += Step)
    {
        const float c = std::cos(angle + Step), s = std::sin(angle + Step);
        if (over * c - ahead * s < -SightDown && ahead * c + over * s > 0)
        {
            return angle;
        }
    }
    return most;
}

// A sight on a bracket hinged along the gun beside the cover (the PKP's, "sightmounthinge"): how
// far it has swung out of the cover's way (0 home, 1 out) as the cover is `angle` of `open`.
// It goes out in the cover's first turn and comes home in its last, snapping shut.
constexpr float SightSwingUntil = 0.3f; // of the cover's turn
inline float SightSwing(float angle, float open)
{
    if (open <= 0)
    {
        return 0;
    }
    const float f = std::clamp(angle / (open * SightSwingUntil), 0.0f, 1.0f);
    return f * f * (3 - 2 * f);
}

inline float Cover(const Place& at, int open, float t)
{
    const Times& k = Of(open);
    if (open == Clearing)
    {
        return at.open * (Smooth(k.cover + 0.05f, k.opened, t) * (1 - Smooth(k.close + 0.03f, k.closed, t)) +
                          Smooth(k.cover2 + 0.05f, k.opened2, t) * (1 - Smooth(k.top + 0.03f, k.shut, t)));
    }
    return open ? at.open * Smooth(k.cover + 0.05f, k.opened, t) * (1 - Smooth(k.top + 0.03f, k.shut, t)) : 0;
}

inline float Pulled(int open, float t)
{
    const auto once = [](float t) { return Travel * Smooth(Draw, Drawn, t) * (1 - Smooth(Push, Forward, t)); };
    return open == Clearing ? once(t) + once(t - Drill.cock) : open ? once(t) : 0;
}

// How far the gun is in the pose it is reloaded in, 0 to 1.
inline float Held(int open, float t)
{
    return Smooth(0, 0.45f, t) * (1 - Smooth(Of(open).rest - 0.5f, Of(open).rest, t));
}

// How the gun is moved for it (the man's frame): the muzzle up about the pistol
// grip, `front` level ahead of him.
inline Matrix4 Lowered(const Vector3& grip, const Vector3& front, float by)
{
    const Vector3 axis = front.CrossProduct(Vector3(0, 1, 0));
    const float c = std::cos(Muzzle * by), s = std::sin(Muzzle * by);
    const auto turn = [&](const Vector3& v)
    { return v * c + axis.CrossProduct(v) * s + axis * (axis.DotProduct(v) * (1 - c)); };
    Matrix4 m = MIdentity;
    m.SetDirectionAside(turn(Vector3(1, 0, 0)));
    m.SetDirectionUp(turn(Vector3(0, 1, 0)));
    m.SetDirection(turn(Vector3(0, 0, 1)));
    m.SetPosition(grip - turn(grip) + (front * Ahead - Vector3(0, Down, 0)) * by);
    return m;
}

// The cover (and the sight on it) turned about its hinge, its rear end up.
inline Matrix4 Turned(const Place& at, float angle)
{
    const Vector3 axis = at.back.CrossProduct(Vector3(0, 1, 0));
    const float c = std::cos(angle), s = std::sin(angle);
    const auto turn = [&](const Vector3& v)
    { return v * c + axis.CrossProduct(v) * s + axis * (axis.DotProduct(v) * (1 - c)); };
    Matrix4 m = MIdentity;
    m.SetDirectionAside(turn(Vector3(1, 0, 0)));
    m.SetDirectionUp(turn(Vector3(0, 1, 0)));
    m.SetDirection(turn(Vector3(0, 0, 1)));
    m.SetPosition(at.hinge - turn(at.hinge));
    return m;
}

// A turn by `angle` about `axis` (a unit one) through `point`.
inline Matrix4 TurnedAbout(const Vector3& point, const Vector3& axis, float angle)
{
    const float c = std::cos(angle), s = std::sin(angle);
    const auto turn = [&](const Vector3& v)
    { return v * c + axis.CrossProduct(v) * s + axis * (axis.DotProduct(v) * (1 - c)); };
    Matrix4 m = MIdentity;
    m.SetDirectionAside(turn(Vector3(1, 0, 0)));
    m.SetDirectionUp(turn(Vector3(0, 1, 0)));
    m.SetDirection(turn(Vector3(0, 0, 1)));
    m.SetPosition(point - turn(point));
    return m;
}

inline Matrix4 Moved(const Matrix4& m, const Vector3& by)
{
    Matrix4 moved = m;
    moved.SetPosition(m.Position() + by);
    return moved;
}

// A hand with what it holds at `spot`, the fingers along `fingers`, the palm
// towards `palm` (`like`: any pose of that hand, for which hand it is).
inline Matrix4 Pose(const Matrix4& like, const Vector3& wrist, const Vector3& spot, const Vector3& fingers,
                    const Vector3& palm, float along, float thick)
{
    const float way = like.DirectionAside().DotProduct(like.DirectionUp().CrossProduct(like.Direction())) < 0 ? -1.0f : 1.0f;
    const Vector3 f = fingers.Normalized(), p = (palm - f * palm.DotProduct(f)).Normalized();
    Matrix4 hand = like;
    hand.SetDirectionAside(f * (wrist.X() < 0 ? -1.0f : 1.0f));
    hand.SetDirectionUp(-p);
    hand.SetDirection(hand.DirectionAside().CrossProduct(hand.DirectionUp()) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(spot - f * along - p * thick - hand.Rotate(wrist));
    return hand;
}

// Between two poses (`share` of the way), the wrist `out` off the line half way.
inline Matrix4 Between(const Matrix4& a, const Matrix4& b, const Vector3& wrist, float share, const Vector3& out)
{
    const float way = a.DirectionAside().DotProduct(a.DirectionUp().CrossProduct(a.Direction())) < 0 ? -1.0f : 1.0f;
    const Vector3 to =
        a.FastTransform(wrist) * (1 - share) + b.FastTransform(wrist) * share + out * (4 * share * (1 - share));
    const Vector3 f = (a.DirectionAside() * (1 - share) + b.DirectionAside() * share).Normalized();
    Vector3 up = a.DirectionUp() * (1 - share) + b.DirectionUp() * share;
    up = (up - f * up.DotProduct(f)).Normalized();
    Matrix4 hand = a;
    hand.SetDirectionAside(f);
    hand.SetDirectionUp(up);
    hand.SetDirection(f.CrossProduct(up) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}

// The left hand on the box in its place.
inline Matrix4 OnBox(const Place& at, const Matrix4& like, const Vector3& wrist)
{
    return Pose(like, wrist, at.box, at.To(-0.9f, 0.15f, 0.35f), at.To(0, 0, 1), 0.11f, 0.03f + at.boxHalf);
}

// The left hand at `t`: `rest` as it holds the gun, `vest` as the reload's
// animation has it at the vest.
inline Matrix4 LeftHand(const Place& at, int open, const Matrix4& rest, const Matrix4& vest, const Vector3& wrist, float t)
{
    const Times& k = Of(open);
    const Vector3 up = at.To(0, 1, 0), left = at.To(0, 0, -1), away = at.To(0, -BoxDown, -BoxOut);
    const auto way = [&](float from, float to, const Matrix4& a, const Matrix4& b, const Vector3& out)
    { return Between(a, b, wrist, Smooth(from, to, t), out); };
    const auto cover = [&](float angle)
    {
        return Turned(at, angle) * Pose(rest, wrist, at.cover, at.To(-0.75f, 0.35f, 0.3f), at.To(0.1f, 0, 1), 0.115f, 0.03f);
    };
    const auto flat = [&](const Vector3& spot)
    { return Pose(rest, wrist, spot, at.To(-0.35f, -0.1f, 0.9f), at.To(0, -1, 0), 0.135f, 0.028f); };
    const Matrix4 box = OnBox(at, rest, wrist);
    // to the vest and back, ahead round his side: the elbow stays down and out
    const Vector3 round = at.To(-0.12f, -0.08f, 0), roundTray = at.To(-0.28f, -0.18f, 0.03f);
    // the box's part, the same in both
    const auto boxes = [&](const Matrix4& before, float from, const Matrix4& after, float to, const Vector3& over)
    {
        return t < k.box     ? way(from, k.box, before, box, over)
               : t < k.off   ? Moved(box, away * Smooth(k.box + 0.05f, k.off, t))
               : t < k.gone  ? way(k.off, k.gone, Moved(box, away), vest, round)
               : t < k.out   ? vest
               : t < k.under ? way(k.out, k.under, vest, Moved(box, away), round)
               : t < k.in    ? Moved(box, away * (1 - Smooth(k.under, k.in, t)))
                             : way(k.in, to, box, after, over);
    };
    if (!open)
    {
        const Matrix4 link = Pose(rest, wrist, at.round[6] + left * 0.008f, at.To(-0.8f, -0.1f, 0.6f),
                                  at.To(0.1f, -0.75f, 0.65f), 0.135f, 0.028f);
        const Vector3 snap = at.To(0, -0.015f, -0.02f);
        return t < k.link     ? way(0, k.link, rest, link, left * 0.04f)
               : t < k.parted ? Moved(link, snap * Smooth(k.link, k.parted, t))
               : t < k.again  ? boxes(Moved(link, snap), k.parted, link, k.again, left * 0.05f)
               : t < k.linked ? link
                              : way(k.linked, k.rest, link, rest, left * 0.03f);
    }
    const Vector3 tray = at.round[1] + at.To(0.01f, 0.012f, 0.005f), clear = left * (Swept - 0.01f);
    if (t < k.cover)
    {
        return way(Start, k.cover, rest, cover(0), left * 0.04f + up * 0.02f);
    }
    if (t < k.opened)
    {
        return cover(Cover(at, open, t));
    }
    if (t >= k.gone && t < k.out)
    {
        return t < k.sweep   ? way(k.gone, k.sweep, vest, flat(tray), roundTray)
               : t < k.swept ? flat(tray + clear * Smooth(k.sweep, k.swept, t))
                             : way(k.swept, Vest, flat(tray + clear), vest, roundTray);
    }
    const auto belt = [&](float u)
    {
        return flat(at.round[at.Laid() + 1] * (1 - u) + at.round[1] * u + at.To(0, 0.010f + 0.08f * u * (1 - u), -0.01f));
    };
    if (open == Clearing && t < k.belt)
    {
        // the belt back into its box, the tray swept, the cover shut; the hand on the
        // gun as it is fired and cocked; the cover opened again
        return t < k.lift         ? way(k.opened, k.lift, cover(at.open), belt(1), left * 0.05f)
               : t < k.lifted     ? belt(1 - Smooth(k.lift + 0.05f, k.lifted, t))
               : t < k.sweep      ? way(k.lifted, k.sweep, belt(0), flat(tray), up * 0.04f)
               : t < k.swept      ? flat(tray + clear * Smooth(k.sweep, k.swept, t))
               : t < k.close      ? way(k.swept, k.close, flat(tray + clear), cover(at.open), left * 0.06f)
               : t < k.closed     ? cover(Cover(at, open, t))
               : t < k.dry        ? way(k.closed, k.dry, cover(0), rest, left * 0.04f)
               : t < k.cover2 - 0.45f ? rest
               : t < k.cover2     ? way(k.cover2 - 0.45f, k.cover2, rest, cover(0), left * 0.04f + up * 0.02f)
               : t < k.opened2    ? cover(Cover(at, open, t))
                                  : way(k.opened2, k.belt, cover(at.open), belt(0), left * 0.07f);
    }
    if (t < k.belt)
    {
        return boxes(cover(at.open), k.opened, belt(0), k.belt, left * 0.07f);
    }
    return t < k.laid           ? belt(Smooth(k.belt + 0.05f, k.laid, t))
           : t < k.top          ? way(k.laid, k.top, belt(1), cover(at.open), left * 0.06f)
           : t < k.shut + 0.05f ? cover(Cover(at, open, t))
                                : way(k.shut + 0.05f, k.rest, cover(0), rest, left * 0.04f);
}

// The right hand `there` (0 to 1) of the way from `rest`, as it has the pistol grip, to
// the handle: palm up, the fingers round it from below, `back` metres behind its place.
inline Matrix4 AtHandle(const Place& at, const Matrix4& rest, float there, float back);

// Drawing the handle and pushing it forward again.
inline Matrix4 RightHand(const Place& at, int open, const Matrix4& rest, float t)
{
    // (the drill's second time from Drill.cock on)
    const float u = open == Clearing && t >= Drill.cock ? t - Drill.cock : t;
    return AtHandle(at, rest, open ? Smooth(0, Handle, u) * (1 - Smooth(Forward, Grip, u)) : 0, Pulled(open, t));
}

inline Matrix4 AtHandle(const Place& at, const Matrix4& rest, float there, float back)
{
    if (there <= 0)
    {
        return rest;
    }
    const Vector3 up(0, 1, 0), right = at.back.CrossProduct(up);
    const float roll = -there * 3.14159265f / 2, c = std::cos(roll), s = std::sin(roll);
    // (an upright handle: then a quarter round the upright, the back towards the right; 12-26,
    // the MG3's, which the belt reloads and clearing take by this, not BoltHandle::Hand)
    const float twist = at.upright ? there * 3.14159265f / 2 : 0, tc = std::cos(twist), ts = std::sin(twist);
    const auto turn = [&](const Vector3& v)
    {
        const float x = v.DotProduct(at.back), y = v.DotProduct(up), z = v.DotProduct(right);
        const Vector3 r = at.back * x + up * (y * c + z * s) + right * (z * c - y * s);
        const float rx = r.DotProduct(at.back), ry = r.DotProduct(up), rz = r.DotProduct(right);
        return at.back * (rx * tc - rz * ts) + up * ry + right * (rz * tc + rx * ts);
    };
    const Vector3 fist = at.back * Fist - up * 0.02f;
    const Vector3 to = fist * (1 - there) + (at.tip + right * PastTip + at.back * back) * there +
                       right * (0.28f * there * (1 - there));
    Matrix4 hand = rest;
    hand.SetDirectionAside(turn(rest.DirectionAside()));
    hand.SetDirectionUp(turn(rest.DirectionUp()));
    hand.SetDirection(turn(rest.Direction()));
    hand.SetPosition(turn(rest.Position() - fist) + to);
    return hand;
}

// How far a round (or link) jumps as a shot pulls the belt on, `since` it: not at all
// to the `still`th from the feed, the more the further out, the `last`th the most. The
// jump travels down the belt, WaveStep seconds later at each further from the feed.
constexpr float JumpMost = 0.015f, JumpTime = 0.07f, WaveStep = 0.008f;
constexpr int StillRounds = 4, StillLinks = 2;
inline float Jump(int n, int still, int last, float since, float strength)
{
    since -= WaveStep * n;
    if (n <= still || since < 0 || since >= JumpTime)
    {
        return 0;
    }
    return JumpMost * strength * std::min(static_cast<float>(n - still) / std::max(last - still, 1), 1.0f) *
           std::sin(3.14159265f * since / JumpTime);
}

// The last shots, the latest first: how long since each (less than 0: none), and how
// hard it threw the belt. The waves of several are still going down a long one.
struct Shots
{
    static constexpr int Count = 4;
    float since[Count] = {-1, -1, -1, -1};
    float strength[Count] = {};
};
inline float Jump(int n, int still, int last, const Shots& shots)
{
    float most = 0;
    for (int i = 0; i < Shots::Count; i++)
    {
        most = std::max(most, Jump(n, still, last, shots.since[i], shots.strength[i]));
    }
    return most;
}

// Whether a box is there to see, and whether it goes with the hand.
inline bool BoxShown(int open, float t)
{
    return open == Clearing || t < Of(open).gone || t >= Of(open).out;
}
inline bool BoxInHand(int open, float t)
{
    return open != Clearing && BoxShown(open, t) && t >= Of(open).box && t < Of(open).in;
}

// The belt's Nth round: there, and how it has moved. `left` the rounds still in the
// old belt, `fresh` those in the new one, `box` how its box has moved.
struct Round
{
    bool shown = false;
    Matrix4 moved = MIdentity;
};
inline Round RoundAt(const Place& at, int open, int n, int left, int fresh, const Matrix4& box, float t)
{
    const Times& k = Of(open);
    Round round;
    if (open == Clearing && t < k.belt)
    {
        // drawn back into the box by the hand going from the tray to it: the one at the tray
        // first, the one nearest the box last (12-24: they went the other way); the rest stay in it
        const float back = Smooth(k.lift + 0.05f, k.lifted, t) * at.Laid();
        round.shown = n <= left && (n > at.Laid() || back < n - 0.35f);
        return round;
    }
    if (t >= k.out)
    {
        if (!open && n <= Tray)
        {
            round.shown = true; // (the old belt's, linked on)
        }
        else if (open && n <= at.Laid())
        {
            // out of the box behind the hand, the first of them last in its place
            const float drawn = Smooth(k.belt + 0.05f, k.laid, t) * at.Laid();
            round.shown = n <= fresh && drawn >= at.Laid() + 0.65f - n;
        }
        else
        {
            round.shown = n <= fresh;
            round.moved = box;
        }
        return round;
    }
    if (n > left)
    {
        return round;
    }
    if (!open)
    {
        round.shown = n <= Tray || BoxShown(open, t);
        round.moved = n <= Tray ? Matrix4(MIdentity) : box;
        return round;
    }
    // swept off the tray's left, down over its edge
    const float by = Swept * Smooth(k.sweep, k.swept, t);
    round.shown = t < k.swept - 0.02f;
    round.moved.SetPosition(at.To(0, by > 0.05f ? -0.5f * (by - 0.05f) : 0, -by));
    return round;
}
} // namespace Poseidon::BeltReload
