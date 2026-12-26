#pragma once

// Where the left hand goes to hold a magazine, worked out from the arm and the
// magazine alone.

#include <Poseidon/World/Entities/Weapons/DoubleMagazine.hpp>

namespace Poseidon::MagazineGripping
{
using Foundation::Matrix4;
using Foundation::Vector3;

// The hand (turned as `hold`, its wrist at `wrist`, as in the reload) on a
// magazine whose middle is at `magazine` and whose side is `half` from there;
// `up` the gun's upright.
//
// In the reload the fingers come in 30 degrees across the gun; turned back about
// its upright they lie along the magazine, closing at its front edge, the palm
// (under the hand with the arm out to the side, as the model is made) to its
// side.
//
// Which way the fingers point is taken from the wrist, out along the arm from
// the body's middle, never from the model's +x: the engine turns animations half
// round as it loads them, and +x is then back up the arm. (The hand was put as
// far ahead of the magazine as it should have been behind: the owner, 12-12.)
// (`along`, `thick`: what of the hand is at `magazine`, from the wrist out along
// the fingers and down out of the palm: where they close on a magazine)
inline Matrix4 Grip(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Vector3& magazine, float half,
                    float along = 0.135f, float thick = 0.042f)
{
    constexpr float Turned = -25 * 3.14159265f / 180;
    DoubleMagazine::Move turn;
    turn.turns = true;
    turn.axis = up.Normalized();
    turn.angle = Turned;
    Matrix4 hand = hold;
    hand.SetPosition(Vector3(0, 0, 0));
    hand = turn.At(1) * hand;
    const Vector3 fingers = hand.DirectionAside() * (wrist.X() < 0 ? -1.0f : 1.0f), palm = -hand.DirectionUp();
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(magazine - fingers * along - palm * (thick + half) - hand.Rotate(wrist));
    return hand;
}

// A wrist bends only so far (the owner 12-14: the hands lay flat across a forearm that
// came straight up, now that the weapon is kept up in a reload).
namespace Wrist
{
constexpr float Bend = 30 * 3.14159265f / 180; // the most of it, between the forearm and the fingers
constexpr float Along = 0.12f, Thick = 0.035f; // what it is turned about, as Grip's: where the fingers close
// or about the heel of the hand, for a hand that pushes with it (the FAL's handle, StoppageClear::SideHand)
constexpr float HeelAlong = 0.03f, HeelThick = 0.02f;

// An arm as it is now: where its shoulder and elbow are, the length of its parts.
struct Arm
{
    Vector3 shoulder, elbow;
    float upper, lower;
};

// Which way the forearm points with the wrist brought to `at`, the elbow kept to
// the side it is on now (as Man::ReachLeftArm bends it).
inline Vector3 Forearm(const Arm& arm, const Vector3& at)
{
    Vector3 reach = at - arm.shoulder;
    const float length =
        std::clamp(reach.Size(), std::fabs(arm.upper - arm.lower) + 0.01f, (arm.upper + arm.lower) * 0.999f);
    reach.Normalize();
    const float along = (arm.upper * arm.upper - arm.lower * arm.lower + length * length) / (2 * length);
    Vector3 side = arm.elbow - arm.shoulder;
    side = side - reach * side.DotProduct(reach);
    if (side.SquareSize() < 1e-6f)
    {
        side = Vector3(0, -1, 0) + reach * reach.Y();
    }
    side.Normalize();
    const Vector3 elbow =
        arm.shoulder + reach * along + side * std::sqrt(std::max(arm.upper * arm.upper - along * along, 0.0f));
    return (arm.shoulder + reach * length - elbow).Normalized();
}

// Which way off the line from the shoulder to the wrist (`reach`, unit) the elbow
// goes: `side` as it is, by `weight` hung down and `out` (level, away from his
// body) instead. An arm reaching straight down has it out; never in or up, where
// it turned over as the hand crossed his body.
inline Vector3 Hung(const Vector3& side, const Vector3& reach, const Vector3& out, float weight)
{
    const Vector3 down(0, -1.5f * (1 - reach.Y() * reach.Y()), 0);
    const auto across = [&](const Vector3& v) { return v - reach * v.DotProduct(reach); };
    const Vector3 hung = across(down + out);
    if (weight <= 0 || hung.SquareSize() < 1e-6f)
    {
        return side;
    }
    const Vector3 to = across(side * (1 - weight) + hung.Normalized() * weight);
    return to.SquareSize() < 1e-6f ? hung.Normalized() : to.Normalized();
}

inline Vector3 Fingers(const Matrix4& hand, const Vector3& wrist)
{
    return (hand.DirectionAside() * (wrist.X() < 0 ? -1.0f : 1.0f)).Normalized();
}

// `hand` turned about what it holds (`along` the fingers from the wrist, `thick` into the
// palm) until its wrist (at `wrist` on it) bends no more than `most`.
inline Matrix4 Eased(const Matrix4& hand, const Vector3& wrist, const Arm& arm, float most = Bend, float along = Along,
                     float thick = Thick)
{
    const Vector3 hold = wrist + Vector3(wrist.X() < 0 ? -along : along, -thick, 0);
    const Vector3 held = hand.FastTransform(hold);
    Matrix4 eased = hand;
    // (the forearm comes round with the wrist: a few steps)
    for (int i = 0; i < 12; i++)
    {
        const Vector3 fingers = Fingers(eased, wrist), forearm = Forearm(arm, eased.FastTransform(wrist));
        const float bend = std::acos(std::clamp(fingers.DotProduct(forearm), -1.0f, 1.0f));
        const Vector3 axis = forearm.CrossProduct(fingers);
        if (bend <= most + 0.01f || axis.SquareSize() < 1e-8f)
        {
            break;
        }
        const Vector3 a = axis.Normalized();
        const float angle = (most - bend) * 0.7f, c = std::cos(angle), s = std::sin(angle);
        const auto turned = [&](const Vector3& v)
        { return v * c + a.CrossProduct(v) * s + a * (a.DotProduct(v) * (1 - c)); };
        eased.SetDirectionAside(turned(eased.DirectionAside()));
        eased.SetDirectionUp(turned(eased.DirectionUp()));
        eased.SetDirection(turned(eased.Direction()));
        eased.SetPosition(Vector3(0, 0, 0));
        eased.SetPosition(held - eased.Rotate(hold));
    }
    return eased;
}
} // namespace Wrist

// The bolt let go with the bolt catch after an empty magazine's change (the owner
// 12-12): seconds from the new magazine's being in until his hand is beside the
// catch, has struck it, and goes back to the rifle.
namespace BoltCatch
{
constexpr float Beside = 0.30f, Slap = 0.39f, Time = 0.46f;
constexpr float Clear = 0.045f; // metres off the receiver on his way to it
// the knuckles of the half closed hand strike it
constexpr float KnucklesAlong = 0.125f, KnucklesThick = 0.055f;

inline float Smooth(float from, float to, float t)
{
    const float x = std::clamp((t - from) / (to - from), 0.0f, 1.0f);
    return x * x * (3 - 2 * x);
}

// The hand `since` seconds from the magazine (as `grip` has it) on to the catch
// at `at`: up beside it clear of the receiver, then in.
inline Matrix4 Hand(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Matrix4& grip, const Vector3& at,
                    float since)
{
    const Matrix4 strike = Grip(hold, wrist, up, at, 0, KnucklesAlong, KnucklesThick);
    const float over = Smooth(0, Beside, since);
    // (the back of the hand is away from the gun)
    const float off = Clear * Smooth(0, Beside * 0.4f, since) * (1 - Smooth(Beside, Slap, since));
    Matrix4 hand = strike; // (turned alike)
    hand.SetPosition(grip.Position() * (1 - over) + strike.Position() * over + strike.DirectionUp() * off);
    return hand;
}
} // namespace BoltCatch

// The MP5's cocking handle, its magazine empty (the owner 12-13): before the old one
// comes out the left hand draws the handle back and turns it up into its notch;
// the new one in, it slaps it down out of there and the bolt goes home (the HK
// slap, in BoltCatch's time). Seconds from the reload's start until the hand has
// the handle, has it back, has it up in the notch (shown there from Swap on),
// and is back; the rest of the reload waits until Held.
namespace CockingHandle
{
constexpr float Grab = 0.30f, Pull = 0.34f, Back = 0.52f, Swap = 0.59f, Up = 0.66f, Held = 0.70f, Time = 0.95f;
constexpr float Sound = 0.36f;
// the fingers' hold of it, as Grip's
constexpr float Along = 0.115f, Thick = 0.042f;
// the slap: the hand's lower edge comes down on it from Rise over it, Low past it
constexpr float SlapAlong = 0.105f, SlapThick = 0.030f, Edge = 0.040f, Rise = 0.05f, Low = 0.03f, Out = 0.042f;

struct Place
{
    Vector3 front, rear, back; // the handle forward and in its notch; the way back along the bore
};

// How far back it is (metres), still turned down.
inline float Drawn(const Place& at, float since)
{
    return (at.rear - at.front).DotProduct(at.back) * BoltCatch::Smooth(Pull, Back, since);
}

inline float Weight(float since)
{
    return BoltCatch::Smooth(0, Grab, since) * (1 - BoltCatch::Smooth(Held, Time, since));
}

inline Matrix4 Draw(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Place& at, float since)
{
    const float lift = BoltCatch::Smooth(Back, Up, since), there = Weight(since);
    const Vector3 drawn = at.front + at.back * Drawn(at, since);
    const Vector3 left = up.CrossProduct(at.back);
    const Vector3 to = drawn * (1 - lift) + at.rear * lift + left * (0.16f * there * (1 - there));
    return Grip(hold, wrist, up, to, 0, Along, Thick);
}

inline Matrix4 Slap(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Matrix4& grip, const Place& at,
                    float since)
{
    using namespace BoltCatch;
    const Vector3 left = up.CrossProduct(at.back);
    const float over = Smooth(0, Beside, since), down = Smooth(Beside, BoltCatch::Slap + 0.04f, since);
    const Vector3 to = at.rear + left * Out + up * (Edge + Rise * (1 - down) - Low * down);
    Matrix4 hand = Grip(hold, wrist, up, to, 0, SlapAlong, SlapThick);
    // (out round the magazine and the receiver on its way up)
    hand.SetPosition(grip.Position() * (1 - over) + hand.Position() * over + left * (0.2f * over * (1 - over)));
    return hand;
}
} // namespace CockingHandle

// The bolt racked by its handle after an empty magazine's change (the owner 12-12: the
// Kalashnikovs', SVD's, VSS's, M82's and M14's): seconds from the new magazine's
// being in until the right hand has the handle, begins to pull, has it back, lets
// it go, is off, and has the pistol grip again.
namespace BoltHandle
{
constexpr float Grab = 0.32f, Pull = 0.38f, Back = 0.52f, Release = 0.56f, Time = 0.80f;
constexpr float Sound = 0.40f;   // (the pull's; the bolt goes home in it at the release)
constexpr float Home = 0.04f;    // the bolt forward again, after the release
constexpr float Travel = 0.09f;  // metres it comes back (a whole bolt carrier further: "bolt_handle_rear")
constexpr float Clear = 0.07f;   // metres the hand is out to the side on its way
constexpr float Until = 0.97f;   // of the gesture: it waits there for him to be done
constexpr float Fist = 0.128f;   // the middle of the hand on the pistol grip, behind the model's origin
constexpr float PastTip = 0.010f; // the hand's middle, to the right of the handle's tip

// How far back the handle is.
inline float Pulled(float since, float travel = Travel)
{
    return since < Release ? travel * BoltCatch::Smooth(Pull, Back, since)
                           : travel * std::clamp(1 - (since - Release) / Home, 0.0f, 1.0f);
}

// ... where the empty magazine held it back: there until he lets it go.
constexpr float Tug = 0.004f; // metres further, to let it go
inline float Held(float since, float travel)
{
    return travel * (since < Release ? 1.0f : std::clamp(1 - (since - Release) / Home, 0.0f, 1.0f));
}

// How far back it goes by itself with each shot, where it is a part of the bolt
// carrier: `sinceShot` seconds after it (below 0: none), `interval` seconds from
// one shot to the next. Back at once and forward again, home before the next.
constexpr float ShotBack = 0.018f, ShotHeld = 0.034f; // all the way back, from and until
constexpr float ShotLeast = 0.055f, ShotMost = 0.085f; // the whole of it
inline float Cycled(float sinceShot, float interval, float travel = Travel)
{
    const float whole = std::clamp(interval * 0.85f, ShotLeast, ShotMost);
    if (sinceShot <= 0 || sinceShot >= whole)
    {
        return 0;
    }
    return travel * std::min({1.0f, sinceShot / ShotBack, (whole - sinceShot) / (whole - ShotHeld)});
}

// The right hand, in the weapon model's frame, from `rest` (as it has the pistol
// grip) to the handle, whose tip is at `tip`: rolled over, palm down, the fingers
// in front of it, back with it, and down to the grip again. `back`: the model's
// way back along the bore. (Right is told from it, not from the model's +z: the
// engine turns some models half round.) `rolled`: how much of the quarter turn over it
// takes; `twisted`, of a quarter turn round the upright, counterclockwise seen from above
// (an upright handle's, the MG3's: not rolled but twisted, the fist round it as round the
// grip, the palm to the back and the fingers hooked round its front: 12-25).
inline Matrix4 Hand(const Matrix4& rest, const Vector3& tip, const Vector3& back, float since, float travel = Travel,
                    float rolled = 1, float twisted = 0)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float there = BoltCatch::Smooth(0, Grab, since) * (1 - BoltCatch::Smooth(Release, Time, since));
    const float roll = there * rolled * 3.14159265f / 2, c = std::cos(roll), s = std::sin(roll);
    const float twist = there * twisted * 3.14159265f / 2, tc = std::cos(twist), ts = std::sin(twist);
    auto turn = [&](const Vector3& v)
    {
        const float x = v.DotProduct(back), y = v.DotProduct(up), z = v.DotProduct(right);
        const Vector3 r = back * x + up * (y * c + z * s) + right * (z * c - y * s);
        // (then round the upright: the back towards the right, the right to the front)
        const float rx = r.DotProduct(back), ry = r.DotProduct(up), rz = r.DotProduct(right);
        return back * (rx * tc - rz * ts) + up * ry + right * (rz * tc + rx * ts);
    };
    const Vector3 fist = back * Fist;
    const Vector3 at = tip + right * PastTip + back * (travel * BoltCatch::Smooth(Pull, Back, since));
    const Vector3 to = fist * (1 - there) + at * there + right * (Clear * 4 * there * (1 - there));
    Matrix4 hand = rest;
    hand.SetDirectionAside(turn(rest.DirectionAside()));
    hand.SetDirectionUp(turn(rest.DirectionUp()));
    hand.SetDirection(turn(rest.Direction()));
    hand.SetPosition(turn(rest.Position() - fist) + to);
    return hand;
}
} // namespace BoltHandle

// A handle pulled over the top of the weapon by the left hand (the owner 12-13: the
// Uzi's and the 9A-91's), from the new magazine's being in, as the bolt catch's
// slap: up over the weapon, palm down, the fingers across it and round the
// handle, back with it, and let go.
namespace OverTop
{
constexpr float Grab = 0.38f, Pull = 0.43f, Back = 0.57f, Release = 0.61f, Time = 0.66f;
constexpr float Sound = 0.45f;
constexpr float Travel = 0.07f;
constexpr float Along = 0.120f, Thick = 0.032f; // the fingers' hold of it, as Grip's
constexpr float Over = 0.07f, Out = 0.30f;      // metres above it on the way; how far out round the weapon

// the weapon canted to the left for it, its top to the hand (the owner 12-13;
// radians), by Canted, and back as the hand goes home
constexpr float Cant = 0.30f, Canted = 0.30f;

// With an optic over the handle (the owner 12-13, the 9A-91's): the weapon canted 75
// degrees, the hand goes up round the optic and takes the handle from the right
// side, now the top one (HandRound); it takes longer, and is back round the
// optic before it goes to the weapon.
namespace Round
{
constexpr float Grab = 0.55f, Pull = 0.60f, Back = 0.74f, Release = 0.78f, Time = 1.12f;
constexpr float Sound = 0.62f;
constexpr float Cant = 1.309f, Canted = 0.36f;
constexpr float Along = 0.120f, Thick = 0.045f;
// metres further out as it passes over; held over the handle before it comes down
constexpr float Bulge = 0.12f, Lift = 0.10f;
// of its way there: round by Passed; the fingers turned to the handle from TurnFrom
// to Turned; down on it from Down; after the pull that much of it back
constexpr float Passed = 0.70f, TurnFrom = 0.50f, Turned = 0.85f, Down = 0.75f, Home = 0.70f;
} // namespace Round

struct Times
{
    float grab, pull, back, release, time, sound, cant, canted;
};
inline Times TimesOf(bool optic)
{
    return optic ? Times{Round::Grab, Round::Pull, Round::Back, Round::Release, Round::Time, Round::Sound, Round::Cant, Round::Canted}
                 : Times{Grab, Pull, Back, Release, Time, Sound, Cant, Canted};
}

// A turn of `angle` about the line along `back` through `pivot`, the top (`up`)
// to the left.
inline Matrix4 Roll(const Vector3& back, const Vector3& up, const Vector3& pivot, float angle)
{
    const Vector3 b = back.Normalized(), right = b.CrossProduct(up).Normalized(), top = right.CrossProduct(b);
    const float c = std::cos(angle), s = std::sin(angle);
    const auto turned = [&](const Vector3& v)
    {
        const float r = v.DotProduct(right), u = v.DotProduct(top);
        return b * v.DotProduct(b) + right * (r * c - u * s) + top * (u * c + r * s);
    };
    Matrix4 roll = MIdentity;
    roll.SetDirectionAside(turned(Vector3(1, 0, 0)));
    roll.SetDirectionUp(turned(Vector3(0, 1, 0)));
    roll.SetDirection(turned(Vector3(0, 0, 1)));
    roll.SetPosition(pivot - turned(pivot));
    return roll;
}

inline float Pulled(float since, bool optic = false, float travel = Travel)
{
    const Times at = TimesOf(optic);
    return since < at.release ? travel * BoltCatch::Smooth(at.pull, at.back, since)
                              : travel * std::clamp(1 - (since - at.release) / BoltHandle::Home, 0.0f, 1.0f);
}

// (`handle`: its middle; `back`: the way back along the bore; as Grip's frame)
inline Matrix4 Hand(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Matrix4& grip,
                    const Vector3& handle, const Vector3& back, float since, float travel = Travel)
{
    const Vector3 right = back.CrossProduct(up);
    const Vector3 fingers = (right * 0.85f - back * 0.5f - up * 0.12f).Normalized();
    Vector3 palm = -up;
    palm = (palm - fingers * palm.DotProduct(fingers)).Normalized();
    // (the hand's own axes, the way round `hold` has them)
    const Vector3 aside = fingers * (wrist.X() < 0 ? -1.0f : 1.0f);
    const float way =
        hold.DirectionAside().DotProduct(hold.DirectionUp().CrossProduct(hold.Direction())) < 0 ? -1.0f : 1.0f;
    const float over = BoltCatch::Smooth(0, Grab, since);
    const Vector3 up1 = (grip.DirectionUp() * (1 - over) - palm * over).Normalized();
    Vector3 aside1 = grip.DirectionAside() * (1 - over) + aside * over;
    aside1 = (aside1 - up1 * aside1.DotProduct(up1)).Normalized();
    Matrix4 hand = hold;
    hand.SetDirectionAside(aside1);
    hand.SetDirectionUp(up1);
    hand.SetDirection(aside1.CrossProduct(up1) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    // its hold of the handle, and its wrist at the magazine
    const Vector3 at = handle + back * (travel * BoltCatch::Smooth(Pull, Back, since)) +
                       up * (Over * (1 - BoltCatch::Smooth(0.6f * Grab, Grab, since)));
    const Vector3 there = at - fingers * Along - palm * Thick;
    const Vector3 from = grip.FastTransform(wrist);
    const Vector3 to = from * (1 - over) + there * over - right * (Out * over * (1 - over));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}

// As Hand, with an optic over the handle (Round). The fingers stay along the
// weapon until it is past the optic, the hand rolling round with its way.
inline Matrix4 HandRound(const Matrix4& hold, const Vector3& wrist, const Vector3& up, const Matrix4& grip,
                         const Vector3& handle, const Vector3& back, float since, float travel = Travel)
{
    using BoltCatch::Smooth;
    const Vector3 right = back.CrossProduct(up);
    const float p = since < Round::Release
                        ? std::min(since / Round::Grab, 1.0f)
                        : 1 - Round::Home * std::min((since - Round::Release) / (Round::Time - Round::Release), 1.0f);
    const float go = Smooth(0, Round::Passed, p), turn = Smooth(Round::TurnFrom, Round::Turned, p);
    const float lift = Round::Lift * Smooth(0.3f, 0.6f, p) * (1 - Smooth(Round::Down, 1, p));
    const Vector3 fingers = (up * -0.80f - right * 0.42f - back * 0.35f).Normalized();
    Vector3 palm = -right;
    palm = (palm - fingers * palm.DotProduct(fingers)).Normalized();
    // its wrist at the magazine and at the handle: round the line along the bore
    // through the handle, from under the weapon's left, over its top, to its right
    const float pulled = travel * Smooth(Round::Pull, Round::Back, since) * (1 - Smooth(Round::Release, Round::Time, since));
    const Vector3 from = grip.FastTransform(wrist) - handle;
    const Vector3 there = back * pulled - fingers * Round::Along - palm * Round::Thick;
    constexpr float Circle = 2 * 3.14159265f;
    float a0 = std::atan2(from.DotProduct(right), from.DotProduct(up));
    const float a1 = std::atan2(there.DotProduct(right), there.DotProduct(up));
    a0 -= a0 > 0 ? Circle : 0;
    const float angle = a0 * (1 - go) + a1 * go;
    const float out = std::hypot(from.DotProduct(right), from.DotProduct(up)) * (1 - go) +
                      std::hypot(there.DotProduct(right), there.DotProduct(up)) * go + Round::Bulge * 4 * go * (1 - go);
    const Vector3 to = handle + back * (from.DotProduct(back) * (1 - go) + there.DotProduct(back) * go) +
                       up * (out * std::cos(angle)) + right * (out * std::sin(angle) + lift);
    const float c = std::cos(angle - a0), s = std::sin(angle - a0);
    const auto rolled = [&](const Vector3& v)
    {
        const float u = v.DotProduct(up), r = v.DotProduct(right);
        return back * v.DotProduct(back) + up * (u * c - r * s) + right * (r * c + u * s);
    };
    const Vector3 aside = fingers * (wrist.X() < 0 ? -1.0f : 1.0f);
    const float way =
        hold.DirectionAside().DotProduct(hold.DirectionUp().CrossProduct(hold.Direction())) < 0 ? -1.0f : 1.0f;
    const Vector3 up1 = (rolled(grip.DirectionUp()) * (1 - turn) - palm * turn).Normalized();
    Vector3 aside1 = rolled(grip.DirectionAside()) * (1 - turn) + aside * turn;
    aside1 = (aside1 - up1 * aside1.DotProduct(up1)).Normalized();
    Matrix4 hand = hold;
    hand.SetDirectionAside(aside1);
    hand.SetDirectionUp(up1);
    hand.SetDirection(aside1.CrossProduct(up1) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}
} // namespace OverTop

// A weapon much shorter in front than a rifle (the Uzi): the left hand as far
// back along it as `by` (metres) from where the rifles' animations have it,
// while it is there (its wrist near Rest: back, up and right of the model's
// origin); not while it is off at the pouch. How much of that:
namespace ShortFront
{
constexpr float RestBack = -0.045f, RestUp = -0.027f, RestRight = -0.079f;
inline float Weight(const Vector3& wrist, const Vector3& back)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    return 1 - BoltCatch::Smooth(0.10f, 0.20f,
                                 wrist.Distance(back * RestBack + up * RestUp + right * RestRight));
}
} // namespace ShortFront

// A belt-fed gun with its box on the left, where the rifles' animations have the
// left wrist (the M240's): the hand further right and lower, under the receiver,
// so that less of it is in the box. In the model's axes.
namespace BeltFront
{
constexpr float Right = 0.035f, Down = 0.025f;
inline Vector3 Aside(const Vector3& back)
{
    const Vector3 up(0, 1, 0);
    return back.CrossProduct(up) * Right - up * Down;
}
} // namespace BeltFront

// A vertical foregrip under the fore-end (the owner 12-14): the left hand round it as
// a fist round a post, the palm against its left side, the thumb up, the fingers
// ahead of it and closing on its right; in line with the forearm, as far as it
// may lean on the grip.
namespace Foregrip
{
constexpr float Along = 0.114f, Thick = 0.021f; // the hollow of the hand, as Grip's: the grip's middle
constexpr float Height = 0.045f;                // metres over the grip's foot: the fist's middle
constexpr float Column = 0.06f;                 // what of it is the grip, over the foot (its clamp is above)
constexpr float Lean = 15 * 3.14159265f / 180;
constexpr float ShoulderAhead = 0.06f; // the most the shoulder comes forward for one out of reach (prone)

// The way up a grip whose top is `lean` (radians) ahead of its foot.
inline Vector3 Axis(const Vector3& up, const Vector3& front, float lean)
{
    return up * std::cos(lean) + front * std::sin(lean);
}

// The hand, turned the way round as `rest` is (it on the gun), with its wrist at
// `wrist`; `spot` the grip's middle, `up`, `front` and `right` the weapon's; all
// where `arm` is.
inline Matrix4 Hand(const Matrix4& rest, const Vector3& wrist, const Wrist::Arm& arm, const Vector3& spot,
                    const Vector3& up, const Vector3& front, const Vector3& right)
{
    const float out = wrist.X() < 0 ? -1.0f : 1.0f;
    const float way = rest.DirectionAside().DotProduct(rest.DirectionUp().CrossProduct(rest.Direction())) < 0 ? -1.0f : 1.0f;
    const float most = std::sin(Lean);
    Vector3 fingers = front;
    Matrix4 hand = rest;
    // (the forearm comes round with the wrist: a few steps)
    for (int i = 0; i < 12; i++)
    {
        const Vector3 thumb = (up - fingers * up.DotProduct(fingers)).Normalized();
        Vector3 palm = thumb.CrossProduct(fingers);
        if (palm.DotProduct(right) < 0)
        {
            palm = -palm;
        }
        hand.SetDirectionAside(fingers * out);
        hand.SetDirectionUp(-palm);
        hand.SetDirection((fingers * out).CrossProduct(-palm) * way);
        hand.SetPosition(Vector3(0, 0, 0));
        hand.SetPosition(spot - fingers * Along - palm * Thick - hand.Rotate(wrist));
        const Vector3 forearm = Wrist::Forearm(arm, hand.FastTransform(wrist));
        const Vector3 flat = forearm - up * forearm.DotProduct(up);
        if (flat.SquareSize() < 1e-4f || flat.DotProduct(front) < 0)
        {
            break;
        }
        const float lean = std::clamp(forearm.DotProduct(up), -most, most);
        const Vector3 along = flat.Normalized() * std::sqrt(1 - lean * lean) + up * lean;
        fingers = (fingers * 0.4f + along * 0.6f).Normalized();
    }
    return hand;
}

// How far the shoulder comes forward (`most` at the most) so that the wrist is at `at`.
inline Vector3 Shoulder(const Wrist::Arm& arm, const Vector3& at, float most = ShoulderAhead)
{
    const Vector3 reach = at - arm.shoulder;
    const float length = reach.Size(), shy = length - (arm.upper + arm.lower) * 0.955f;
    return shy <= 0 ? Vector3(0, 0, 0) : reach * (std::min(shy, most) / length);
}
} // namespace Foregrip
} // namespace Poseidon::MagazineGripping
