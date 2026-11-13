// A tank's fire control (config fireControl): the gunner's laser rangefinder
// (the lights key in his sight), the range set on his guns, the lead for a
// moving target and the reticle (the M32 periscope's, in mils) drawn over the
// sight: red in the day sight, green through the thermal sight, the range
// below it.
//
// fireControl=1 (the M1's): the lead follows the turret as the gunner tracks,
//   the turret's rate times the round's time of flight to the set range.
// fireControl=2 (the M60's): the gunner tracks, then lases; the lead from his
//   last 1.5 seconds of tracking is set then and stays until he lases again.
//
// The reticle is drawn back by the lead: holding it on the target, the sight's
// centre (where the round goes, zeroed at the range: EntityAI::FireWeapon) is
// ahead of it.

#include <Poseidon/Core/Application.hpp>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/AI/AI.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Poseidon
{

namespace
{
constexpr float FireControlBattlesight = 1000; // m, before the first lasing
constexpr float FireControlTrackTime = 1.5f;   // s of tracking the M60's lead is taken from
constexpr float FireControlRateTime = 0.35f;   // s the M1's turret rate is taken over
constexpr float FireControlMaxLead = 0.02f;    // rad
constexpr float MilsToRad = 6.2831853f / 6400; // NATO mils

// the round's time of flight to `range` (drag as the engine's: speed loses
// k * speed^2 per second)
float FlightTime(float range, float speed, float drag)
{
    speed = std::max(speed, 1.0f);
    if (drag < 1e-6f)
    {
        return range / speed;
    }
    return (std::exp(drag * range) - 1) / (drag * speed);
}

// a seven-segment digit (or '-'), `w` wide, `h` high, its top left at (x, y)
void DrawSegments(float x, float y, float w, float h, char c, PackedColor color)
{
    // segments: a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle
    static const char* const digits[] = {"abcdef", "bc", "abdeg", "abcdg", "bcfg", "acdfg", "acdefg", "abc", "abcdefg", "abcdfg"};
    const char* on = c == '-' ? "g" : (c >= '0' && c <= '9') ? digits[c - '0'] : "";
    const float m = h * 0.5f;
    for (const char* s = on; *s; s++)
    {
        float x0 = x, y0 = y, x1 = x, y1 = y;
        switch (*s)
        {
            case 'a': x1 = x + w; break;
            case 'b': x0 = x1 = x + w; y1 = y + m; break;
            case 'c': x0 = x1 = x + w; y0 = y + m; y1 = y + h; break;
            case 'd': y0 = y1 = y + h; x1 = x + w; break;
            case 'e': y0 = y + m; y1 = y + h; break;
            case 'f': y1 = y + m; break;
            case 'g': y0 = y1 = y + m; x1 = x + w; break;
        }
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), color, color);
        GEngine->DrawLine(Line2DPixel(x0 + 1, y0 + 1, x1 + 1, y1 + 1), color, color);
    }
}
} // namespace

bool Transport::HasFireControl() const
{
    return Type()->_fireControl > 0;
}

// the sight's yaw and pitch now, kept for the turret's rate
void Transport::TrackFireControl()
{
    if (!GScene || !GScene->GetCamera())
    {
        return;
    }
    const Vector3 dir = GScene->GetCamera()->Direction();
    const float now = Glob.time.toFloat();
    FireControlSample sample{now, std::atan2(dir.X(), dir.Z()), std::asin(std::clamp(dir.Y(), -1.0f, 1.0f))};
    if (!_fcTrack.empty() && now - _fcTrack.back().time < 0.02f)
    {
        return;
    }
    _fcTrack.push_back(sample);
    while (!_fcTrack.empty() && now - _fcTrack.front().time > FireControlTrackTime + 0.5f)
    {
        _fcTrack.erase(_fcTrack.begin());
    }
}

// the sight's angular rate (rad/s, right and up) over the last `over` seconds
bool Transport::FireControlRate(float over, float& yawRate, float& pitchRate) const
{
    if (_fcTrack.size() < 2)
    {
        return false;
    }
    const FireControlSample& last = _fcTrack.back();
    const FireControlSample* first = &_fcTrack.front();
    for (const auto& s : _fcTrack)
    {
        if (last.time - s.time <= over)
        {
            first = &s;
            break;
        }
    }
    const float dt = last.time - first->time;
    if (dt < 0.1f)
    {
        return false;
    }
    float dyaw = last.yaw - first->yaw;
    dyaw = std::remainder(dyaw, 6.2831853f);
    yawRate = dyaw / dt;
    pitchRate = (last.pitch - first->pitch) / dt;
    return true;
}

// the round of the selected weapon: its speed and drag
void Transport::FireControlRound(float& speed, float& drag) const
{
    speed = 1000;
    drag = 0.0005f;
    const int selected = SelectedWeapon();
    if (selected < 0 || selected >= NMagazineSlots())
    {
        return;
    }
    const MagazineSlot& slot = GetMagazineSlot(selected);
    if (slot._magazine && slot._magazine->_type)
    {
        speed = slot._magazine->_type->_initSpeed;
        if (const ParamEntry* friction = slot._magazine->_type->_parClass->FindEntry("bulletAirFriction"))
        {
            drag = -static_cast<float>(*friction);
        }
    }
}

bool Transport::LaseRange()
{
    if (!HasFireControl() || !GScene || !GScene->GetCamera() || !GLandscape)
    {
        return false;
    }
    const Camera& cam = *GScene->GetCamera();
    const Vector3 from = cam.Position();
    const Vector3 dir = cam.Direction().Normalized();
    const float maxRange = Type()->_laserRangeMax;
    // the ground, or the nearest thing before it (not this tank)
    Vector3 ground;
    const float t = GLandscape->IntersectWithGroundOrSea(&ground, from, dir, 0, maxRange);
    bool hit = t <= maxRange;
    Vector3 to = hit ? ground : from + dir * maxRange;
    CollisionBuffer collision;
    GLandscape->ObjectCollision(collision, nullptr, this, from, to, 0.05f);
    float nearest = from.Distance2(to);
    for (int i = 0; i < collision.Size(); i++)
    {
        const CollisionInfo& info = collision[i];
        if (!info.object)
        {
            continue;
        }
        const Vector3 at = info.object->PositionModelToTop(info.pos);
        if (from.Distance2(at) < nearest)
        {
            nearest = from.Distance2(at);
            hit = true;
        }
    }
    const float range = std::sqrt(nearest);
    // (under 200 m the rangefinder gives no range: a return off the muzzle's blast)
    _fcNoReturn = !hit || range < 200;
    if (!_fcNoReturn)
    {
        _fcRange = std::round(range / 5) * 5;
    }
    // the M60's: the lead from the tracking just done, kept until the next lasing
    if (Type()->_fireControl == 2)
    {
        float yawRate = 0, pitchRate = 0, speed, drag;
        FireControlRound(speed, drag);
        if (FireControlRate(FireControlTrackTime, yawRate, pitchRate))
        {
            const float tof = FlightTime(SightRangeFor(GetMagazineSlot(std::max(SelectedWeapon(), 0))._weapon), speed, drag);
            _fcLeadX = std::clamp(yawRate * tof, -FireControlMaxLead, FireControlMaxLead);
            _fcLeadY = std::clamp(pitchRate * tof, -FireControlMaxLead, FireControlMaxLead);
        }
        else
        {
            _fcLeadX = _fcLeadY = 0;
        }
    }
    return true;
}

void Transport::DrawFireControl()
{
    if (!HasFireControl() || GWorld->GetCameraType() != CamGunner || GWorld->CameraOn() != this || !GScene ||
        !GScene->GetCamera())
    {
        return;
    }
    AIUnit* unit = GWorld->FocusOn();
    if (!unit || unit->GetPerson() != _gunner)
    {
        return;
    }
    TrackFireControl();
    // the lead
    if (Type()->_fireControl == 1)
    {
        float yawRate = 0, pitchRate = 0, speed, drag;
        FireControlRound(speed, drag);
        const int selected = std::max(SelectedWeapon(), 0);
        if (selected < NMagazineSlots() && FireControlRate(FireControlRateTime, yawRate, pitchRate))
        {
            const float tof = FlightTime(SightRangeFor(GetMagazineSlot(selected)._weapon), speed, drag);
            _fcLeadX = std::clamp(yawRate * tof, -FireControlMaxLead, FireControlMaxLead);
            _fcLeadY = std::clamp(pitchRate * tof, -FireControlMaxLead, FireControlMaxLead);
        }
        else
        {
            _fcLeadX = _fcLeadY = 0;
        }
    }
    const Camera& cam = *GScene->GetCamera();
    const float w = static_cast<float>(GEngine->Width()), h = static_cast<float>(GEngine->Height());
    const float perRad = 0.5f * w * cam.InvLeft();
    const float mil = perRad * MilsToRad; // pixels per mil
    // the reticle, drawn back by the lead
    const float cx = w * 0.5f - _fcLeadX * perRad, cy = h * 0.5f + _fcLeadY * perRad;
    const bool thermal = GEngine->GetThermal() != 0;
    const PackedColor color(thermal ? Color(0.4f, 1.0f, 0.35f, 1) : Color(1.0f, 0.12f, 0.08f, 1));
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        // (mils, right and down from the reticle's centre; two pixels thick)
        const Line2DPixel l(cx + x0 * mil, cy + y0 * mil, cx + x1 * mil, cy + y1 * mil);
        GEngine->DrawLine(l, color, color);
        const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
        GEngine->DrawLine(Line2DPixel(l.beg.x + (flat ? 0 : 1), l.beg.y + (flat ? 1 : 0), l.end.x + (flat ? 0 : 1),
                                      l.end.y + (flat ? 1 : 0)),
                          color, color);
    };
    // the M32's: the cross's arms from 1 to 5 mils, the circle of 1 mil about
    // the aiming point, the ticks above and below (1 to 2 and 4 to 6 mils), the
    // bars 5 to 10 mils out 2 mils above and below, the outer bars 15 to 20 mils
    line(-5, 0, -1, 0);
    line(1, 0, 5, 0);
    line(0, -2, 0, -1);
    line(0, -6, 0, -4);
    line(0, 1, 0, 2);
    line(0, 4, 0, 6);
    for (float side : {-1.0f, 1.0f})
    {
        line(side * 5, -2, side * 10, -2);
        line(side * 5, 2, side * 10, 2);
        line(side * 15, 0, side * 20, 0);
    }
    const int around = 20;
    for (int i = 0; i < around; i++)
    {
        const float a0 = 6.2831853f * i / around, a1 = 6.2831853f * (i + 1) / around;
        const Line2DPixel l(cx + std::cos(a0) * mil, cy + std::sin(a0) * mil, cx + std::cos(a1) * mil,
                            cy + std::sin(a1) * mil);
        GEngine->DrawLine(l, color, color);
    }
    GEngine->DrawLine(Line2DPixel(cx - 1, cy, cx + 1, cy), color, color);
    // the range below, the rangefinder's mark to its left: fixed on the screen
    const float dh = h * 0.04f, dw = dh * 0.5f, gap = dw * 0.55f;
    char text[8];
    if (_fcNoReturn)
    {
        snprintf(text, sizeof(text), "----");
    }
    else
    {
        snprintf(text, sizeof(text), "%4d", static_cast<int>(SightRangeFor(GetMagazineSlot(std::max(SelectedWeapon(), 0))._weapon)));
    }
    const float tx = w * 0.5f - 2 * (dw + gap), ty = h * 0.5f + h * 0.28f;
    for (int i = 0; text[i]; i++)
    {
        DrawSegments(tx + i * (dw + gap), ty, dw, dh, text[i], color);
    }
    const float sq = dh * 0.4f, sx = tx - dw * 2.2f, sy = ty - dh * 0.6f;
    GEngine->DrawLine(Line2DPixel(sx, sy, sx + sq, sy), color, color);
    GEngine->DrawLine(Line2DPixel(sx + sq, sy, sx + sq, sy + sq), color, color);
    GEngine->DrawLine(Line2DPixel(sx + sq, sy + sq, sx, sy + sq), color, color);
    GEngine->DrawLine(Line2DPixel(sx, sy + sq, sx, sy), color, color);
}

} // namespace Poseidon
