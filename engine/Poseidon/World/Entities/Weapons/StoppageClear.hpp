#pragma once

// A self-loading rifle's stoppage cleared by hand: the weapon canted to the left, its
// handle pulled and held back as long as the key is, the round in the chamber thrown out
// (one less in the magazine), then let go. (There are no stoppages yet.)

#include <Poseidon/World/Entities/Weapons/MagazineGrip.hpp>

#include <algorithm>

namespace Poseidon::StoppageClear
{
using Foundation::Matrix4;
using Foundation::Vector3;
using MagazineGripping::BoltCatch::Smooth;

// Whose hand, and where the handle is.
enum Kind
{
    None,
    Right,     // on the right side: the right hand, as it racks one (BoltHandle)
    Over,      // on top of the weapon: the left hand
    OverOptic, // ... round an optic above it (OverTop::Round)
    Rear,      // at the receiver's rear, under the sights (the M4's): the left hand
    Tube,      // a cocking handle on a tube over the barrel (the MP5's): the left hand
    Side,      // out of the receiver's left side at the bore's height (the FAL's): the left hand
               // hooked over it, the weapon canted to the left as the others
    Slide,     // a pistol's slide: the left hand pinches its rear and pulls it back a little, the
               // right hand pushes the pistol forward the rest of the way (12-26)
};

// Of a pistol's slide's travel, what the right hand's push does (the left hand's pull the rest);
// and the pistol as it is cleared, out of the eye line: lowered, in towards his middle, canted
// to the left about its bore and its muzzle a little up (the owner 12-26)
constexpr float SlidePush = 0.6f, PistolDown = 0.08f, PistolIn = 0.03f, PistolCant = 0.55f, PistolUp = 0.12f;

// A turn by `angle` about `axis` (a unit one) through `point`.
inline Matrix4 Turned(const Vector3& point, const Vector3& axis, float angle)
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

constexpr float Lead = 0.18f;                 // s the cant has before the hand sets off
constexpr float Cant = 0.75f, Canted = 0.30f; // radians, its top to the left; s it takes
constexpr float Level = 0.30f;                // s it takes back, at the end
constexpr float Rested = 0.15f;               // of the cant, the bipod on the ground
constexpr float Press = 0.30f;                // s the reload key is held for it

// The left hand's, seconds from its setting off.
constexpr float Grab = 0.40f, Pull = 0.46f, Back = 0.60f, Release = 0.64f, Home = 1.00f;
constexpr float Sound = 0.48f;
constexpr float RoundHome = 0.35f; // (round an optic: from OverTop::Round::Time on)

// Seconds of the whole of it.
inline float Time(Kind kind)
{
    const float hand = kind == Right       ? MagazineGripping::BoltHandle::Time
                       : kind == OverOptic ? MagazineGripping::OverTop::Round::Time + RoundHome
                                           : Home;
    return Lead + hand + 0.05f;
}

// How far it is canted, 0..1, `t` seconds in.
inline float Canting(Kind kind, float t)
{
    const float end = Time(kind);
    return Smooth(0, Canted, t) * (1 - Smooth(end - Level, end, t));
}

// How far back the handle is, metres, `since` the hand set off.
inline float Pulled(Kind kind, float since, float travel)
{
    if (kind == None || since <= 0)
    {
        return 0;
    }
    if (kind == Right)
    {
        return MagazineGripping::BoltHandle::Pulled(since, travel);
    }
    if (kind == OverOptic)
    {
        return MagazineGripping::OverTop::Pulled(since, true, travel);
    }
    // (a pistol's slide snaps forward)
    const float home = kind == Slide ? 0.04f : MagazineGripping::BoltHandle::Home;
    return since < Release ? travel * Smooth(Pull, Back, since) : travel * std::clamp(1 - (since - Release) / home, 0.0f, 1.0f);
}

// When the pull is heard, and when the handle is let go.
inline float SoundAt(Kind kind)
{
    return kind == Right       ? MagazineGripping::BoltHandle::Sound
           : kind == OverOptic ? MagazineGripping::OverTop::Round::Sound
                               : Sound;
}
inline float ReleaseAt(Kind kind)
{
    return kind == Right       ? MagazineGripping::BoltHandle::Release
           : kind == OverOptic ? MagazineGripping::OverTop::Round::Release
                               : Release;
}

// Where the handle waits, fully back, while the reload key is still held ("since" the
// hand set off): the round out of it then, and let go only once the key is.
inline float HoldAt(Kind kind)
{
    return ReleaseAt(kind) - 0.02f;
}

// The hand's time `deltaT` on from `since`: kept at HoldAt while the key is `held`.
inline float Advance(Kind kind, float since, float deltaT, bool held)
{
    const float now = since + deltaT;
    return held && since <= HoldAt(kind) ? std::min(now, HoldAt(kind)) : now;
}

// How far from his eye and down (metres) the weapon goes with it: a handle at its rear
// needs the room before his face.
struct Away
{
    float ahead, down;
};
inline Away AwayOf(Kind kind, int stance, bool rested)
{
    if (rested)
    {
        return {kind == Rear ? 0.04f : 0.0f, 0};
    }
    if (kind == Rear)
    {
        return stance == 2 ? Away{0.10f, -0.03f} : stance == 1 ? Away{0.12f, 0.03f} : Away{0.12f, 0.07f};
    }
    return stance == 2 ? Away{0.03f, 0} : Away{0.04f, 0.04f};
}

// A handle out of the left side (Side), the left hand from `rest` to it and back, in the
// weapon model's frame: hooked over it from above and outside, as on the G3 (the owner 12-26),
// the fingers down and in, the palm to the back, the knob (`tip`) in the curl of the fingers
// and pulled back with them. The fingers end at the receiver's side: across it they went
// through the rifle (12-26), and pushed with the heel the hand stood off it.
inline Matrix4 SideHand(const Matrix4& rest, const Vector3& wrist, const Vector3& tip, const Vector3& back, float since,
                        float travel)
{
    // (Index: the hand moved across its width so that the index finger, not the little finger,
    // is the one on the knob, the owner 12-26; seen from above in the game)
    constexpr float Along = 0.12f, Thick = 0.032f, Lift = 0.05f, Out = 0.30f, Index = -0.045f;
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float go = Smooth(0, Grab, since) * (1 - Smooth(Release, Home, since));
    const Vector3 fingers = (right * 0.50f - up * 0.78f - back * 0.30f).Normalized();
    Vector3 palm = back;
    palm = (palm - fingers * palm.DotProduct(fingers)).Normalized();
    const float out = wrist.X() < 0 ? -1.0f : 1.0f;
    const float way = rest.DirectionAside().DotProduct(rest.DirectionUp().CrossProduct(rest.Direction())) < 0 ? -1.0f : 1.0f;
    const auto blend = [go](const Vector3& a, const Vector3& b) { return a * (1 - go) + b * go; };
    const Vector3 up1 = blend(rest.DirectionUp(), -palm).Normalized();
    Vector3 aside1 = blend(rest.DirectionAside(), fingers * out);
    aside1 = (aside1 - up1 * aside1.DotProduct(up1)).Normalized();
    // (in from above and outside it, and up and out again once it is let go)
    const float lift = since < Release ? 1 - Smooth(0.6f * Grab, Grab, since) : Smooth(Release, Release + 0.12f, since);
    const Vector3 at = tip + back * (travel * Smooth(Pull, Back, since)) + (up - right) * (Lift * lift);
    const Vector3 there = at - fingers * Along - palm * Thick + fingers.CrossProduct(palm) * Index;
    const Vector3 to = rest.FastTransform(wrist) * (1 - go) + there * go - right * (Out * go * (1 - go));
    Matrix4 hand = rest;
    hand.SetDirectionAside(aside1);
    hand.SetDirectionUp(up1);
    hand.SetDirection(aside1.CrossProduct(up1) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}

// A pistol's slide (Slide), the left hand from `rest` to it and back, in the pistol model's frame:
// over its top from behind, the palm down, the fingers down its right side and the thumb its
// left, pinching it at its rear (`grip`: the middle of its top there) and moving with it as it
// goes back.
inline Matrix4 SlideHand(const Matrix4& rest, const Vector3& wrist, const Vector3& grip, const Vector3& back, float since,
                         float travel)
{
    // (Left: the hand moved off the top to the slide's left, so that the thumb and index finger
    // pinch it, not the palm over it, the owner 12-26)
    constexpr float Along = 0.075f, Thick = 0.028f, Lift = 0.04f, Out = 0.12f, Left = 0.025f;
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float go = Smooth(0, Grab, since) * (1 - Smooth(Release, Home, since));
    const Vector3 fingers = (right * 0.70f - up * 0.62f - back * 0.20f).Normalized();
    Vector3 palm = -up;
    palm = (palm - fingers * palm.DotProduct(fingers)).Normalized();
    // (rolled about the fingers so that the little finger's side is up off the slide: the ring
    // and little fingers' knuckles went into it, the owner 12-27)
    constexpr float Roll = 0.25f, Raise = 0.004f;
    palm = palm * std::cos(Roll) + fingers.CrossProduct(palm) * std::sin(Roll);
    const float out = wrist.X() < 0 ? -1.0f : 1.0f;
    const float way = rest.DirectionAside().DotProduct(rest.DirectionUp().CrossProduct(rest.Direction())) < 0 ? -1.0f : 1.0f;
    const auto blend = [go](const Vector3& a, const Vector3& b) { return a * (1 - go) + b * go; };
    const Vector3 up1 = blend(rest.DirectionUp(), -palm).Normalized();
    Vector3 aside1 = blend(rest.DirectionAside(), fingers * out);
    aside1 = (aside1 - up1 * aside1.DotProduct(up1)).Normalized();
    // (down onto it from above and behind, and up off it once it is let go)
    const float lift = since < Release ? 1 - Smooth(0.6f * Grab, Grab, since) : Smooth(Release, Release + 0.12f, since);
    const Vector3 at = grip + back * Pulled(Slide, since, travel) + (up + back * 0.5f) * (Lift * lift);
    const Vector3 there = at - fingers * Along - palm * Thick - right * Left - up * (0.3f * Left - Raise);
    const Vector3 to = rest.FastTransform(wrist) * (1 - go) + there * go + up * (Out * go * (1 - go));
    Matrix4 hand = rest;
    hand.SetDirectionAside(aside1);
    hand.SetDirectionUp(up1);
    hand.SetDirection(aside1.CrossProduct(up1) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}

// The left hand, in the weapon model's frame, from `rest` (as it holds the fore-end, its
// wrist at `wrist`) to the handle, whose middle is at `tip`, and back: past its left side,
// palm first to it, then down, the fingers across the weapon and in front of the handle.
// `back`: the way back along the bore.
inline Matrix4 LeftHand(const Matrix4& rest, const Vector3& wrist, const Vector3& tip, const Vector3& back, float since,
                        float travel)
{
    constexpr float Along = 0.12f, Thick = 0.032f, Lift = 0.05f, Out = 0.35f;
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    const float go = Smooth(0, Grab, since) * (1 - Smooth(Release, Home, since));
    const Vector3 fingers = (right * 0.85f - back * 0.5f - up * 0.12f).Normalized();
    Vector3 palm = back * 0.15f - up;
    palm = (palm - fingers * palm.DotProduct(fingers)).Normalized();
    // (half way round: the fingers ahead, the palm to the weapon)
    const Vector3 fingersBy = (right * 0.25f - back * 0.9f + up * 0.25f).Normalized();
    const Vector3 palmBy = (right - fingersBy * right.DotProduct(fingersBy)).Normalized();
    const auto bent = [go](const Vector3& a, const Vector3& by, const Vector3& b)
    { return a * ((1 - go) * (1 - go)) + by * (2 * go * (1 - go)) + b * (go * go); };
    const float out = wrist.X() < 0 ? -1.0f : 1.0f;
    const float way = rest.DirectionAside().DotProduct(rest.DirectionUp().CrossProduct(rest.Direction())) < 0 ? -1.0f : 1.0f;
    const Vector3 up1 = bent(rest.DirectionUp(), -palmBy, -palm).Normalized();
    Vector3 aside1 = bent(rest.DirectionAside(), fingersBy * out, fingers * out);
    aside1 = (aside1 - up1 * aside1.DotProduct(up1)).Normalized();
    const float lift = since < Release ? 1 - Smooth(0.6f * Grab, Grab, since) : Smooth(Release, Release + 0.12f, since);
    const Vector3 at = tip + back * (travel * Smooth(Pull, Back, since)) + up * (Lift * lift);
    const Vector3 there = at - fingers * Along - palm * Thick;
    const Vector3 to = rest.FastTransform(wrist) * (1 - go) + there * go - right * (Out * go * (1 - go));
    Matrix4 hand = rest;
    hand.SetDirectionAside(aside1);
    hand.SetDirectionUp(up1);
    hand.SetDirection(aside1.CrossProduct(up1) * way);
    hand.SetPosition(Vector3(0, 0, 0));
    hand.SetPosition(to - hand.Rotate(wrist));
    return hand;
}

// How much of the left hand's way is at the handle, 0..1: there its wrist is eased.
inline float Busy(Kind kind, float since)
{
    const float end = kind == OverOptic ? MagazineGripping::OverTop::Round::Time + RoundHome : Home;
    return Smooth(0, 0.2f, since) * (1 - Smooth(end - (kind == OverOptic ? RoundHome : 0.2f), end, since));
}
} // namespace Poseidon::StoppageClear
