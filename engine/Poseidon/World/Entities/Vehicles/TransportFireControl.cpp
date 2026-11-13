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
#include <cstring>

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

namespace
{
// a letter (or digit, or '.') in strokes, `w` wide and `h` high, its top left at (x, y)
void DrawLetter(float x, float y, float w, float h, char c, PackedColor color)
{
    struct Stroke
    {
        float x0, y0, x1, y1;
    };
    static const Stroke A[] = {{0, 1, 0, 0.3f}, {0, 0.3f, 0.5f, 0}, {0.5f, 0, 1, 0.3f}, {1, 0.3f, 1, 1}, {0, 0.6f, 1, 0.6f}};
    static const Stroke P[] = {{0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 1, 0.5f}, {1, 0.5f, 0, 0.5f}};
    static const Stroke H[] = {{0, 0, 0, 1}, {1, 0, 1, 1}, {0, 0.5f, 1, 0.5f}};
    static const Stroke E[] = {{0, 0, 0, 1}, {0, 0, 1, 0}, {0, 0.5f, 0.8f, 0.5f}, {0, 1, 1, 1}};
    static const Stroke T[] = {{0, 0, 1, 0}, {0.5f, 0, 0.5f, 1}};
    static const Stroke O[] = {{0, 0, 1, 0}, {1, 0, 1, 1}, {1, 1, 0, 1}, {0, 1, 0, 0}};
    static const Stroke W[] = {{0, 0, 0.25f, 1}, {0.25f, 1, 0.5f, 0.45f}, {0.5f, 0.45f, 0.75f, 1}, {0.75f, 1, 1, 0}};
    static const Stroke M[] = {{0, 1, 0, 0}, {0, 0, 0.5f, 0.5f}, {0.5f, 0.5f, 1, 0}, {1, 0, 1, 1}};
    static const Stroke G[] = {{1, 0, 0, 0}, {0, 0, 0, 1}, {0, 1, 1, 1}, {1, 1, 1, 0.55f}, {1, 0.55f, 0.5f, 0.55f}};
    static const Stroke Dot[] = {{0.4f, 0.9f, 0.6f, 0.9f}, {0.4f, 1, 0.6f, 1}};
    const Stroke* strokes = nullptr;
    int n = 0;
    switch (c)
    {
        case 'A': strokes = A, n = 5; break;
        case 'P': strokes = P, n = 4; break;
        case 'H': strokes = H, n = 3; break;
        case 'E': strokes = E, n = 4; break;
        case 'T': strokes = T, n = 2; break;
        case 'O': strokes = O, n = 4; break;
        case 'W': strokes = W, n = 4; break;
        case 'M': strokes = M, n = 4; break;
        case 'G': strokes = G, n = 5; break;
        case '.': strokes = Dot, n = 2; break;
        default:
            DrawSegments(x, y, w, h, c, color);
            return;
    }
    for (int i = 0; i < n; i++)
    {
        GEngine->DrawLine(Line2DPixel(x + strokes[i].x0 * w, y + strokes[i].y0 * h, x + strokes[i].x1 * w,
                                      y + strokes[i].y1 * h),
                          color, color);
    }
}

void DrawLabel(float x, float y, float w, float h, const char* text, PackedColor color)
{
    for (int i = 0; text[i]; i++)
    {
        const float cw = text[i] == '.' ? w * 0.5f : w;
        DrawLetter(x, y, cw, h, text[i], color);
        x += cw + w * 0.45f;
    }
}
} // namespace

// The Bradley's integrated sight (fireControl=3): the 25 mm gun's reticle
// (its circle a mil across, the lead lines 2.5 mils apart, the ranging stadia
// under it, marked 3.0 to 0.5 km) at the sight's centre, the TOW's crosshair
// off it (missileSightOffset[], where the missile is flown: Tank::MissileSight).
// By day both, the gun's yellow, the TOW's black; through the thermal sight the
// selected weapon's only, red. Below: the lased range in hundreds of metres,
// the ammunition selected beside it (HE, or TOW). No lead from the fire control.
void Transport::DrawBradleySight(float w, float h, float mil)
{
    const bool thermal = GEngine->GetThermal() != 0;
    bool tow = false;
    bool mg = false;
    {
        const int selected = SelectedWeapon();
        const WeaponModeType* mode = selected >= 0 ? GetWeaponMode(selected) : nullptr;
        tow = mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile;
        mg = mode && mode->_ammo && !tow && mode->_ammo->_simulation == AmmoShotBullet &&
             strstr(static_cast<const char*>(mode->_ammo->GetName()), "7_6") != nullptr;
    }
    const PackedColor red(Color(1.0f, 0.15f, 0.1f, 1));
    const PackedColor gunColor = thermal ? red : PackedColor(Color(1.0f, 0.93f, 0.55f, 1));
    const PackedColor towColor = thermal ? red : PackedColor(Color(0, 0, 0, 1));
    const float cx = w * 0.5f, cy = h * 0.5f;
    auto line = [&](float ox, float oy, float x0, float y0, float x1, float y1, PackedColor color, int thick)
    {
        for (int t = 0; t < thick; t++)
        {
            const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
            const float dx = flat ? 0 : t, dy = flat ? t : 0;
            GEngine->DrawLine(Line2DPixel(ox + x0 * mil + dx, oy + y0 * mil + dy, ox + x1 * mil + dx, oy + y1 * mil + dy),
                              color, color);
        }
    };
    if (!thermal || !tow)
    {
        // the gun's reticle
        line(cx, cy, -2.5f, 0, -0.5f, 0, gunColor, 2);
        line(cx, cy, 0.5f, 0, 2.5f, 0, gunColor, 2);
        line(cx, cy, 0, -2.5f, 0, -0.5f, gunColor, 2);
        line(cx, cy, 0, 0.5f, 0, 2.5f, gunColor, 2);
        for (float side : {-1.0f, 1.0f})
        {
            line(cx, cy, side * 2.5f, -1.5f, side * 5, -1.5f, gunColor, 2);
            line(cx, cy, side * 2.5f, 1.5f, side * 5, 1.5f, gunColor, 2);
            line(cx, cy, side * 7.5f, 0, side * 10, 0, gunColor, 2);
        }
        const int around = 16;
        for (int i = 0; i < around; i++)
        {
            const float a0 = 6.2831853f * i / around, a1 = 6.2831853f * (i + 1) / around;
            line(cx, cy, std::cos(a0) * 0.5f, std::sin(a0) * 0.5f, std::cos(a1) * 0.5f, std::sin(a1) * 0.5f, gunColor, 1);
        }
        GEngine->DrawLine(Line2DPixel(cx - 1, cy, cx + 1, cy), gunColor, gunColor);
        // the ranging stadia: a vehicle's hull between the base line and the
        // sloping line where it fits is at the range marked there
        const float x0 = -6.9f, x1 = 6.94f, base = 7.78f, s0 = 7.22f, s1 = 4.47f;
        line(cx, cy, x0, base, x1, base, gunColor, 2);
        line(cx, cy, x0, s0, x1, s1, gunColor, 2);
        const struct
        {
            float x;
            const char* label;
        } marks[] = {{-6.9f, "3.0"}, {-5.53f, "2.0"}, {-1.41f, "1.0"}, {6.94f, "0.5"}};
        for (const auto& m : marks)
        {
            const float y = s0 + (s1 - s0) * (m.x - x0) / (x1 - x0);
            line(cx, cy, m.x, y, m.x, y - 0.56f, gunColor, 2);
            // (3.0's to the left of its mark, 2.0 close by)
            const float lh = 0.55f * mil, lw = lh * 0.55f, width = lw * 2.5f + lw * 0.9f;
            const float lx = m.x < -6 ? cx + m.x * mil - width : cx + m.x * mil - width * 0.5f;
            DrawLabel(lx, cy + (y - 0.7f) * mil - lh, lw, lh, m.label, gunColor);
        }
    }
    if (!thermal || tow)
    {
        // the TOW's crosshair across the whole sight, heavy past 10.5 mils out
        // (but below)
        const float ox = cx + Type()->_missileSightX * mil, oy = cy + Type()->_missileSightY * mil;
        const float far = 2 * std::max(w, h) / mil;
        line(ox, oy, -far, 0, -10.5f, 0, towColor, 4);
        line(ox, oy, 10.5f, 0, far, 0, towColor, 4);
        line(ox, oy, 0, -far, 0, -10.5f, towColor, 4);
        line(ox, oy, 0, 10.5f, 0, far, towColor, 1);
        line(ox, oy, -10.5f, 0, 10.5f, 0, towColor, 1);
        line(ox, oy, 0, -10.5f, 0, 10.5f, towColor, 1);
    }
    // the range (hundreds of metres) and the ammunition, below the sight
    const PackedColor text = thermal ? red : gunColor;
    const float dh = h * 0.05f, dw = dh * 0.5f, gap = dw * 0.55f;
    char range[8];
    if (_fcNoReturn)
    {
        snprintf(range, sizeof(range), "--");
    }
    else
    {
        snprintf(range, sizeof(range), "%2d",
                 std::min(99, static_cast<int>(std::lround(SightRangeFor(GetMagazineSlot(std::max(SelectedWeapon(), 0))._weapon) / 100))));
    }
    const float tx = cx - (dw + gap * 0.5f), ty = h * 0.86f;
    for (int i = 0; range[i]; i++)
    {
        DrawSegments(tx + i * (dw + gap), ty, dw, dh, range[i], text);
    }
    const float lh = dh * 0.28f, lw = lh * 0.8f;
    auto column = [&](float x, const char* letters)
    {
        const int n = static_cast<int>(strlen(letters));
        const float top = ty + dh * 0.5f - n * lh * 0.65f;
        for (int i = 0; i < n; i++)
        {
            DrawLetter(x, top + i * lh * 1.3f, lw, lh, letters[i], text);
        }
    };
    if (tow)
    {
        column(tx - dw * 1.6f, "TOW");
    }
    else
    {
        column(tx + 2 * (dw + gap) + dw * 0.9f, mg ? "MG" : "HE");
    }
}

// The Vulcan's lead-computing sight (fireControl=4): an amber-red reflector
// reticle, a 60-mil and a 15-mil circle about its pip. With its radar on (the
// lights key), whatever is in the outer circle (the nearest to its centre,
// within 5 km) is ranged all the time, the gun zeroed to it, and the reticle
// drawn back by the lead (the turret's rate times the rounds' time of flight),
// so held on the target the rounds go where it will be.
void Transport::DrawVulcanSight(float w, float h, float mil, float perRad)
{
    const Camera& cam = *GScene->GetCamera();
    const Vector3 eye = cam.Position(), sight = cam.Direction().Normalized();
    const float cone = 30 * MilsToRad;
    if (_fcRadar)
    {
        const EntityAI* best = nullptr;
        float bestAngle = cone, bestRange = 0;
        for (int i = 0; i < GWorld->NVehicles(); i++)
        {
            const EntityAI* ai = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
            if (!ai || ai == this || ai->IsDammageDestroyed())
            {
                continue;
            }
            const Vector3 to = ai->AimingPosition() - eye;
            const float range = to.Size();
            if (range < 50 || range > 5000)
            {
                continue;
            }
            const float angle = std::acos(std::clamp((to * sight) / range, -1.0f, 1.0f));
            if (angle < bestAngle)
            {
                best = ai;
                bestAngle = angle;
                bestRange = range;
            }
        }
        _fcNoReturn = best == nullptr;
        if (best)
        {
            _fcRange = std::round(bestRange / 5) * 5;
        }
        float yawRate = 0, pitchRate = 0, speed, drag;
        FireControlRound(speed, drag);
        const int selected = std::max(SelectedWeapon(), 0);
        if (best && selected < NMagazineSlots() && FireControlRate(FireControlRateTime, yawRate, pitchRate))
        {
            const float tof = FlightTime(SightRangeFor(GetMagazineSlot(selected)._weapon), speed, drag);
            _fcLeadX = std::clamp(yawRate * tof, -0.06f, 0.06f);
            _fcLeadY = std::clamp(pitchRate * tof, -0.06f, 0.06f);
        }
        else
        {
            _fcLeadX = _fcLeadY = 0;
        }
    }
    const PackedColor amber(Color(1.0f, 0.42f, 0.08f, 1));
    const float cx = w * 0.5f - _fcLeadX * perRad, cy = h * 0.5f + _fcLeadY * perRad;
    for (float r : {30.0f, 7.5f})
    {
        const int around = r > 10 ? 64 : 32;
        for (int i = 0; i < around; i++)
        {
            const float a0 = 6.2831853f * i / around, a1 = 6.2831853f * (i + 1) / around;
            for (int t = 0; t < 2; t++)
            {
                const float rr = r * mil + t;
                GEngine->DrawLine(Line2DPixel(cx + std::cos(a0) * rr, cy + std::sin(a0) * rr, cx + std::cos(a1) * rr,
                                              cy + std::sin(a1) * rr),
                                  amber, amber);
            }
        }
    }
    GEngine->DrawLine(Line2DPixel(cx - 1.5f, cy, cx + 1.5f, cy), amber, amber);
    GEngine->DrawLine(Line2DPixel(cx, cy - 1.5f, cx, cy + 1.5f), amber, amber);
    // the radar's range below, while it is on
    if (_fcRadar)
    {
        const float dh = h * 0.035f, dw = dh * 0.5f, gap = dw * 0.55f;
        char text[8];
        snprintf(text, sizeof(text), _fcNoReturn ? "----" : "%4d", static_cast<int>(_fcRange));
        const float tx = w * 0.5f - 2 * (dw + gap), ty = h * 0.84f;
        for (int i = 0; text[i]; i++)
        {
            DrawSegments(tx + i * (dw + gap), ty, dw, dh, text[i], amber);
        }
    }
}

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
    // the Vulcan's radar: on (ranging what is in the sight, all the time) or off
    if (Type()->_fireControl == 4)
    {
        _fcRadar = !_fcRadar;
        _fcLeadX = _fcLeadY = 0;
        return true;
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
    if (Type()->_fireControl == 3)
    {
        DrawBradleySight(w, h, mil);
        return;
    }
    if (Type()->_fireControl == 4)
    {
        DrawVulcanSight(w, h, mil, perRad);
        return;
    }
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
