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

#include <Poseidon/World/Entities/Weapons/Shots.hpp>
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
#include <Poseidon/Audio/SoundScene.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>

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
constexpr float T72LaserCooldown = 3.0f;       // s between the T-72B's lasings (the 1A40-1's shortened)
// the laser's red mark (and so where it ranges): a little below and right of
// the aiming chevron's point, Soviet mils (+ right, + down)
constexpr float T72LaserMark[2] = {0.0f, -4.0f}; // (the rangefinder's small circle above the chevron)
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

// (the Soviet sights' engraved figures: round, as their reticles' are, not a
// display's segments; set while one of those sights draws, Yev 11-22)
bool GRoundDigits = false;

// a round figure (0-9, '-'): strokes and arcs in its box, `w` wide, `h` high,
// its top left at (x, y)
bool DrawRoundDigit(float x, float y, float w, float h, char c, PackedColor color)
{
    std::vector<std::pair<float, float>> pts;
    auto flush = [&]()
    {
        for (size_t i = 1; i < pts.size(); i++)
        {
            const float x0 = x + pts[i - 1].first * w, y0 = y + pts[i - 1].second * h;
            const float x1 = x + pts[i].first * w, y1 = y + pts[i].second * h;
            GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), color, color);
            GEngine->DrawLine(Line2DPixel(x0 + 1, y0, x1 + 1, y1), color, color);
        }
        pts.clear();
    };
    // (an arc about (cx, cy), radii rx, ry, from a0 to a1 degrees, 90 the top)
    auto arc = [&](float cx, float cy, float rx, float ry, float a0, float a1)
    {
        const int n = std::max(3, static_cast<int>(std::fabs(a1 - a0) / 20.0f));
        for (int i = 0; i <= n; i++)
        {
            const float a = (a0 + (a1 - a0) * i / n) * (H_PI / 180.0f);
            pts.emplace_back(cx + rx * std::cos(a), cy - ry * std::sin(a));
        }
    };
    auto to = [&](float px, float py) { pts.emplace_back(px, py); };
    switch (c)
    {
        case '0': arc(0.5f, 0.5f, 0.48f, 0.5f, 90, 450); break;
        case '1': to(0.22f, 0.22f), to(0.58f, 0), to(0.58f, 1); break;
        case '2': arc(0.5f, 0.28f, 0.46f, 0.28f, 165, -25), to(0, 1), to(1, 1); break;
        case '3':
            arc(0.48f, 0.26f, 0.42f, 0.26f, 150, -90);
            arc(0.48f, 0.74f, 0.48f, 0.26f, 90, -150);
            break;
        case '4': to(0.78f, 1), to(0.78f, 0), to(0, 0.7f), to(1, 0.7f); break;
        case '5': to(0.92f, 0), to(0.16f, 0), to(0.1f, 0.46f), arc(0.5f, 0.68f, 0.47f, 0.32f, 140, -150); break;
        case '6':
            arc(0.5f, 0.68f, 0.47f, 0.32f, 0, 360);
            flush();
            to(0.85f, 0.06f), to(0.55f, 0), to(0.2f, 0.16f), to(0.05f, 0.5f), to(0.03f, 0.68f);
            break;
        case '7': to(0, 0), to(1, 0), to(0.38f, 1); break;
        case '8':
            arc(0.5f, 0.25f, 0.4f, 0.25f, 0, 360);
            flush();
            arc(0.5f, 0.73f, 0.48f, 0.27f, 0, 360);
            break;
        case '9':
            arc(0.5f, 0.32f, 0.47f, 0.32f, 0, 360);
            flush();
            to(0.97f, 0.32f), to(0.95f, 0.5f), to(0.8f, 0.84f), to(0.45f, 1), to(0.15f, 0.94f);
            break;
        case '-': to(0.15f, 0.5f), to(0.85f, 0.5f); break;
        default: return false;
    }
    flush();
    return true;
}

// a seven-segment digit (or '-'), `w` wide, `h` high, its top left at (x, y)
void DrawSegments(float x, float y, float w, float h, char c, PackedColor color)
{
    if (GRoundDigits && DrawRoundDigit(x, y, w, h, c, color))
    {
        return;
    }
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
    // (Soviet sights' letters: Б (b), К (K), П (p), Ф (f))
    static const Stroke Be[] = {{1, 0, 0, 0}, {0, 0, 0, 1}, {0, 1, 1, 1}, {1, 1, 1, 0.5f}, {1, 0.5f, 0, 0.5f}};
    static const Stroke K[] = {{0, 0, 0, 1}, {0, 0.5f, 1, 0}, {0, 0.5f, 1, 1}};
    static const Stroke Pe[] = {{0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 1, 1}};
    static const Stroke Ef[] = {{0.5f, 0, 0.5f, 1}, {0, 0.25f, 1, 0.25f}, {1, 0.25f, 1, 0.7f}, {1, 0.7f, 0, 0.7f}, {0, 0.7f, 0, 0.25f}};
    static const Stroke R[] = {{0, 1, 0, 0}, {0, 0, 1, 0}, {1, 0, 1, 0.5f}, {1, 0.5f, 0, 0.5f}, {0.3f, 0.5f, 1, 1}};
    static const Stroke D[] = {{0, 0, 0, 1}, {0, 0, 0.65f, 0}, {0.65f, 0, 1, 0.3f}, {1, 0.3f, 1, 0.7f}, {1, 0.7f, 0.65f, 1}, {0.65f, 1, 0, 1}};
    static const Stroke S[] = {{1, 0, 0, 0}, {0, 0, 0, 0.5f}, {0, 0.5f, 1, 0.5f}, {1, 0.5f, 1, 1}, {1, 1, 0, 1}};
    static const Stroke C[] = {{1, 0, 0, 0}, {0, 0, 0, 1}, {0, 1, 1, 1}};
    static const Stroke L[] = {{0, 0, 0, 1}, {0, 1, 1, 1}};
    static const Stroke N[] = {{0, 1, 0, 0}, {0, 0, 1, 1}, {1, 1, 1, 0}};
    static const Stroke U[] = {{0, 0, 0, 1}, {0, 1, 1, 1}, {1, 1, 1, 0}};
    static const Stroke I[] = {{0.5f, 0, 0.5f, 1}, {0.2f, 0, 0.8f, 0}, {0.2f, 1, 0.8f, 1}};
    static const Stroke Uu[] = {{0, 0, 0.5f, 0.55f}, {1, 0, 0.25f, 1}};
    static const Stroke B[] = {{0, 0, 0, 1}, {0, 0, 0.8f, 0}, {0.8f, 0, 0.8f, 0.5f}, {0, 0.5f, 1, 0.5f}, {1, 0.5f, 1, 1}, {1, 1, 0, 1}};
    static const Stroke V[] = {{0, 0, 0.5f, 1}, {0.5f, 1, 1, 0}};
    static const Stroke X[] = {{0, 0, 1, 1}, {1, 0, 0, 1}};
    static const Stroke F[] = {{0, 0, 0, 1}, {0, 0, 1, 0}, {0, 0.5f, 0.8f, 0.5f}};
    // (the Strela's: И (i), З (z))
    static const Stroke Ii[] = {{0, 0, 0, 1}, {0, 1, 1, 0}, {1, 0, 1, 1}};
    static const Stroke Ze[] = {{0, 0, 1, 0}, {1, 0, 1, 1}, {0.3f, 0.5f, 1, 0.5f}, {1, 1, 0, 1}};
    const Stroke* strokes = nullptr;
    int n = 0;
    switch (c)
    {
        case 'R': strokes = R, n = 5; break;
        case 'D': strokes = D, n = 6; break;
        case 'S': strokes = S, n = 5; break;
        case 'C': strokes = C, n = 3; break;
        case 'L': strokes = L, n = 2; break;
        case 'N': strokes = N, n = 3; break;
        case 'U': strokes = U, n = 3; break;
        case 'I': strokes = I, n = 3; break;
        case 'B': strokes = B, n = 6; break;
        case 'V': strokes = V, n = 2; break;
        case 'X': strokes = X, n = 2; break;
        case 'F': strokes = F, n = 3; break;
        case 'y': strokes = Uu, n = 2; break; // (Cyrillic У)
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
        case 'b': strokes = Be, n = 5; break;
        case 'K': strokes = K, n = 3; break;
        case 'p': strokes = Pe, n = 3; break;
        case 'f': strokes = Ef, n = 5; break;
        case 'i': strokes = Ii, n = 3; break;
        case 'z': strokes = Ze, n = 4; break;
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

// (a round sight's picture through the thermal channel: the dark round it, drawn
// before the channel's pass and turned its green, black again; its rim softened
// in steps from clear to black)
void DrawThermalSurround(float w, float h)
{
    const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * 0.475f, soft = h * 0.06f;
    const float band = 3;
    for (int ring = 0; ring < 8; ring++)
    {
        const float r = R - soft + soft * (ring + 1) / 8.0f;
        const PackedColor shade(Color(0, 0, 0, ring == 7 ? 1.0f : 0.16f));
        for (float y = 0; y < h; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = dy < r ? std::sqrt(r * r - dy * dy) : 0.0f;
            GEngine->Draw2D(mip, shade, Rect2DAbs(0, y, std::max(cx - half, 0.0f), band));
            GEngine->Draw2D(mip, shade, Rect2DAbs(cx + half, y, std::max(w - cx - half, 0.0f), band));
        }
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
    // (the M6's Stingers: not the TOW's crosshair; the sight's own reticle, the
    // seeker's marks over it)
    bool stinger = false;
    {
        const int selected = SelectedWeapon();
        const WeaponModeType* mode = selected >= 0 ? GetWeaponMode(selected) : nullptr;
        stinger = tow && mode->_ammo->airLock;
        tow = tow && !stinger;
    }
    const PackedColor red(Color(1.0f, 0.15f, 0.1f, 1));
    const PackedColor gunColor = thermal ? red : PackedColor(Color(1.0f, 0.93f, 0.55f, 1));
    const PackedColor towColor = thermal ? red : PackedColor(Color(0, 0, 0, 1));
    const float cx = w * 0.5f, cy = h * 0.5f;
    // (the sight's round field: a line kept within it, false if none of it is)
    const float field = h * 0.465f;
    auto inField = [&](float& ax, float& ay, float& bx, float& by)
    {
        const float dx = bx - ax, dy = by - ay, fx = ax - cx, fy = ay - cy;
        const float a = dx * dx + dy * dy, b = 2 * (fx * dx + fy * dy), c = fx * fx + fy * fy - field * field;
        if (a < 1e-6f)
        {
            return c <= 0;
        }
        const float disc = b * b - 4 * a * c;
        if (disc <= 0)
        {
            return false;
        }
        const float root = std::sqrt(disc);
        const float t0 = std::max((-b - root) / (2 * a), 0.0f), t1 = std::min((-b + root) / (2 * a), 1.0f);
        if (t0 >= t1)
        {
            return false;
        }
        bx = ax + dx * t1, by = ay + dy * t1;
        ax = ax + dx * t0, ay = ay + dy * t0;
        return true;
    };
    auto line = [&](float ox, float oy, float x0, float y0, float x1, float y1, PackedColor color, int thick)
    {
        for (int t = 0; t < thick; t++)
        {
            const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
            const float dx = flat ? 0 : t, dy = flat ? t : 0;
            float ax = ox + x0 * mil + dx, ay = oy + y0 * mil + dy, bx = ox + x1 * mil + dx, by = oy + y1 * mil + dy;
            if (inField(ax, ay, bx, by))
            {
                GEngine->DrawLine(Line2DPixel(ax, ay, bx, by), color, color);
            }
        }
    };
    if (stinger)
    {
        DrawStingerMarks(w, h, mil, thermal ? red : gunColor);
    }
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
    // (only with TOWs aboard: not the M6's, Stingers in their place)
    bool hasTow = false;
    for (int i = 0; i < NMagazineSlots() && !hasTow; i++)
    {
        const WeaponModeType* m = GetWeaponMode(i);
        hasTow = m && m->_ammo && m->_ammo->_simulation == AmmoShotMissile && !m->_ammo->airLock;
    }
    if ((!thermal && hasTow) || tow)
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
    if (stinger)
    {
        column(tx - dw * 1.6f, "STG");
    }
    else if (tow)
    {
        column(tx - dw * 1.6f, "TOW");
    }
    else
    {
        column(tx + 2 * (dw + gap) + dw * 0.9f, mg ? "MG" : "HE");
    }
}

// The M6's Stinger symbology (its Stinger Vision Module on the ISU, as the
// Avenger's driven reticle: no drawing of the real one is public): the seeker's
// search field round the sight's centre (SeekerCircle), dashed; the seeker's
// mark where it looks, a small diamond on the aircraft it tracks, a box round
// it once locked; at the top the state (SRCH, TRK, LOCK) and the missiles
// ready in the pod.
void Transport::DrawStingerMarks(float w, float h, float mil, PackedColor color, bool russian)
{
    const float cx = w * 0.5f, cy = h * 0.5f;
    const float perRad = mil / MilsToRad;
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), color, color);
        GEngine->DrawLine(Line2DPixel(x0 + 1, y0, x1 + 1, y1), color, color);
        GEngine->DrawLine(Line2DPixel(x0, y0 + 1, x1, y1 + 1), color, color);
    };
    const float r = EffectTuning::SeekerCircle * (H_PI / 180) * perRad;
    for (int i = 0; i < 24; i += 2)
    {
        const float a0 = 6.2831853f * i / 24, a1 = 6.2831853f * (i + 1) / 24;
        line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r);
    }
    // where the seeker looks: on its target, else the sight's centre
    float sx = cx, sy = cy;
    if (const EntityAI* target = _seekerTarget.GetLink(); target && _seekerState > 0 && GScene && GScene->GetCamera())
    {
        const Camera& cam = *GScene->GetCamera();
        const Vector3 to = target->AimingPosition() - cam.Position();
        const float ahead = to.DotProduct(cam.Direction());
        if (ahead > 1)
        {
            sx = cx + to.DotProduct(cam.DirectionAside()) / ahead * perRad;
            sy = cy - to.DotProduct(cam.DirectionUp()) / ahead * perRad;
        }
    }
    const float d = 1.2f * mil;
    line(sx - d, sy, sx, sy - d);
    line(sx, sy - d, sx + d, sy);
    line(sx + d, sy, sx, sy + d);
    line(sx, sy + d, sx - d, sy);
    if (_seekerState == 2)
    {
        const float b = 2.6f * mil;
        line(sx - b, sy - b, sx + b, sy - b);
        line(sx + b, sy - b, sx + b, sy + b);
        line(sx + b, sy + b, sx - b, sy + b);
        line(sx - b, sy + b, sx - b, sy - b);
    }
    // the state, the missiles ready
    int ready = 0;
    if (const int selected = SelectedWeapon(); selected >= 0 && selected < NMagazineSlots())
    {
        if (const Magazine* magazine = GetMagazineSlot(selected)._magazine)
        {
            ready = magazine->_ammo;
        }
    }
    char text[16];
    // (the Strela's in Russian: ЗАХВАТ, СОПР, ПОИСК; the stroke letters' codes)
    const char* state = russian ? (_seekerState == 2 ? "zAXBAT" : _seekerState == 1 ? "COpP" : "pOiCK")
                                : (_seekerState == 2 ? "LOCK" : _seekerState == 1 ? "TRK" : "SRCH");
    snprintf(text, sizeof(text), "%s %d", state, ready);
    const float lh = h * 0.026f, lw = lh * 0.55f;
    // (the Strela's under the seeker's circle, on the ground's lighter ground, not
    // up among the trees and sky its black was lost against)
    const float lx = cx - std::strlen(text) * lw * 0.72f, ly = russian ? cy + h * 0.2f : cy - h * 0.36f;
    // (the Strela's lit amber: a dark edge under it, read against light sky
    // and dark trees alike; Yev 11-26)
    if (russian)
    {
        const PackedColor shadow(Color(0, 0, 0, 0.75f));
        DrawLabel(lx + 1.5f, ly + 1.5f, lw, lh, text, shadow);
    }
    DrawLabel(lx, ly, lw, lh, text, color);
}

// The 9P31's sight (BRDM-2 Strela-1, fireControl 15; Yev 11-25): an optical
// sight's fine cross across the field, broken at the middle, a ring of the
// seeker's field (the dashed circle, DrawStingerMarks) with its mark on the
// aircraft it tracks, the lock box, and the state and the missiles ready
// above; the tone by the seeker (InGameUI::SeekerLock)
void Transport::DrawStrelaSight(float w, float h, float mil)
{
    const float cx = w * 0.5f, cy = h * 0.5f;
    // (lit, amber, as the Fagot's 9Sh119; Yev 11-26)
    const PackedColor ink(Color(1.0f, 0.42f, 0.08f, 1));
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        GEngine->DrawLine(Line2DPixel(cx + x0 * mil, cy + y0 * mil, cx + x1 * mil, cy + y1 * mil), ink, ink);
    };
    line(-60, 0, -4, 0);
    line(4, 0, 60, 0);
    line(0, -60, 0, -4);
    line(0, 4, 0, 60);
    line(-1, 0, 1, 0);
    line(0, -1, 0, 1);
    DrawStingerMarks(w, h, mil, ink, true);
}

// The TOW's ITAS (fireControl=6; TC 3-22.32): the display's picture, 4:3, the
// day sight's or the thermal's (white hot), wide (4x) or narrow (12x). The
// crosshair: in the wide view across its middle third (the narrow view's
// field), in the narrow across all of it; black by day, white through the
// thermal. Its text: the mode at the top left (SURV; MANUAL ENGAGE with a
// missile ready, the arming lever up: and the missile, TOW 2A, at the bottom
// left), the state at the top right (DAY or NIGHT, WFOV or NFOV, LAST: the
// laser's last return), the laser's range under the crosshair (to 5 m).
void Transport::DrawITASSight(float w, float h)
{
    const bool thermal = GEngine->GetThermal() != 0;
    const Camera& cam = *GScene->GetCamera();
    const bool wide = cam.Left() > 0.1f; // (4x: 0.175; 12x: 0.058)
    const float dh = h * 0.92f, dw = std::min(w * 0.96f, dh * 4.0f / 3.0f);
    const float x0 = (w - dw) * 0.5f, y0 = (h - dh) * 0.5f, cx = w * 0.5f, cy = h * 0.5f;
    // (the display's surround: black)
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, y0));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, y0 + dh, w, h - y0 - dh));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, y0, x0, dh));
        GEngine->Draw2D(mip, black, Rect2DAbs(x0 + dw, y0, w - x0 - dw, dh));
    }
    const PackedColor hair = thermal ? PackedColor(Color(1, 1, 1, 1)) : PackedColor(Color(0.02f, 0.02f, 0.02f, 1));
    const PackedColor text(Color(0.85f, 1.0f, 0.85f, 1));
    const PackedColor shadow(Color(0, 0, 0, 0.8f));
    auto line = [&](float ax, float ay, float bx, float by, PackedColor color)
    {
        const bool flat = std::fabs(by - ay) < std::fabs(bx - ax);
        GEngine->DrawLine(Line2DPixel(ax, ay, bx, by), color, color);
        GEngine->DrawLine(Line2DPixel(ax + (flat ? 0 : 1), ay + (flat ? 1 : 0), bx + (flat ? 0 : 1), by + (flat ? 1 : 0)),
                          color, color);
    };
    // the crosshair
    const float hx = wide ? dw / 6 : dw / 2, hy = wide ? dh / 6 : dh / 2;
    line(cx - hx, cy, cx + hx, cy, hair);
    line(cx, cy - hy, cx, cy + hy, hair);
    // the display's edge
    const PackedColor edge(Color(0.3f, 0.3f, 0.3f, 1));
    GEngine->DrawLine(Line2DPixel(x0, y0, x0 + dw, y0), edge, edge);
    GEngine->DrawLine(Line2DPixel(x0 + dw, y0, x0 + dw, y0 + dh), edge, edge);
    GEngine->DrawLine(Line2DPixel(x0 + dw, y0 + dh, x0, y0 + dh), edge, edge);
    GEngine->DrawLine(Line2DPixel(x0, y0 + dh, x0, y0), edge, edge);
    // the text
    static Ref<Font> font;
    if (!font)
    {
        font = GEngine->LoadFont(GetFontID("tahomaB48"));
    }
    if (!font)
    {
        return;
    }
    const float size = 0.028f;
    auto say = [&](float px, float py, const char* s, bool right = false, bool centred = false)
    {
        float x = px / w;
        const float width = GEngine->GetTextWidth(size, font, s);
        if (right)
        {
            x -= width;
        }
        else if (centred)
        {
            x -= width * 0.5f;
        }
        GEngine->DrawText(Point2DFloat(x + 1.5f / w, py / h + 1.5f / h), size, font, shadow, s);
        GEngine->DrawText(Point2DFloat(x, py / h), size, font, text, s);
    };
    auto box = [&](float bx, float by, float bw, float bh)
    {
        GEngine->DrawLine(Line2DPixel(bx, by, bx + bw, by), text, text);
        GEngine->DrawLine(Line2DPixel(bx + bw, by, bx + bw, by + bh), text, text);
        GEngine->DrawLine(Line2DPixel(bx + bw, by + bh, bx, by + bh), text, text);
        GEngine->DrawLine(Line2DPixel(bx, by + bh, bx, by), text, text);
    };
    // (a missile ready: the selected launcher loaded, not being reloaded)
    bool armed = false;
    {
        const int selected = std::max(SelectedWeapon(), 0);
        if (selected < NMagazineSlots())
        {
            const MagazineSlot& slot = GetMagazineSlot(selected);
            const WeaponModeType* mode = GetWeaponMode(selected);
            armed = slot._magazine && slot._magazine->_ammo > 0 && slot._magazine->_reloadMagazine <= 0 && mode &&
                    mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile;
        }
    }
    const float line1 = y0 + dh * 0.03f, lineH = h * size * 1.1f, pad = dw * 0.02f;
    const char* modeText = armed || _guidedShot ? "MANUAL ENGAGE" : "SURV";
    const float modeW = GEngine->GetTextWidth(size, font, modeText) * w;
    box(x0 + pad - 4, line1 - 2, modeW + 8, lineH + 2);
    say(x0 + pad, line1, modeText);
    const char* state[] = {thermal ? "NIGHT" : "DAY", wide ? "WFOV" : "NFOV", "LAST"};
    char stateText[32];
    snprintf(stateText, sizeof(stateText), "%s  %s  %s", state[0], state[1], state[2]);
    const float stateW = GEngine->GetTextWidth(size, font, stateText) * w;
    box(x0 + dw - pad - stateW - 4, line1 - 2, stateW + 8, lineH + 2);
    say(x0 + dw - pad, line1, stateText, true);
    if (armed || _guidedShot)
    {
        say(x0 + pad, y0 + dh * 0.94f - lineH, "TOW 2A");
    }
    // the range, to 5 m (lased: none yet, or no return)
    char range[24];
    if (_fcLasedAt < 0 || _fcNoReturn)
    {
        snprintf(range, sizeof(range), "RNG ----");
    }
    else
    {
        snprintf(range, sizeof(range), "RNG %04d", static_cast<int>(std::lround(_fcRange / 5) * 5));
    }
    say(cx, y0 + dh * 0.82f, range, false, true);
}

// The M1A2's CITV as its commander sees it on his display, its symbology fixed
// on the screen (a video picture, not a telescope's reticle): a thin cross open
// in the middle, the CITV's line; at the top left "CITV" and its mode, SCAN
// (looking on his own), DESIG while he designates (the override held, the gun
// slewing to his line) and GLOS once the gun is on it (the CITV's gun line of
// sight: the gun and the gunner's sight follow his); at the top right its field
// (WFOV or NFOV) and, through the thermal channel, its polarity (WHOT, BHOT);
// under the cross the range last lased; at the bottom right a hull from above,
// its front up, the gun's line solid and the CITV's dashed. (Public sources say
// little of the real display: the layout follows the M1A2's simulators.)
void Transport::DrawCitvSight(float w, float h, float gunYaw, float citvYaw, int mode)
{
    const int thermal = GEngine->GetThermal();
    // (through the thermal channel the dark round the picture turned the
    // channel's green by the pass: black again, its edge softened in steps)
    if (thermal)
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        // (the picture 4:3 in the middle of any screen: its sides by the height)
        const float x0 = w * 0.5f - h * 0.587f, x1 = w * 0.5f + h * 0.587f, y0 = h * 0.145f, y1 = h * 0.855f, soft = h * 0.04f;
        for (int step = 0; step < 8; step++)
        {
            const float in = soft * (7 - step) / 8.0f;
            const PackedColor shade(Color(0, 0, 0, step == 7 ? 1.0f : 0.16f));
            const float l = x0 + in, r = x1 - in, t = y0 + in, b = y1 - in;
            GEngine->Draw2D(mip, shade, Rect2DAbs(0, 0, w, t));
            GEngine->Draw2D(mip, shade, Rect2DAbs(0, b, w, h - b));
            GEngine->Draw2D(mip, shade, Rect2DAbs(0, t, l, b - t));
            GEngine->Draw2D(mip, shade, Rect2DAbs(r, t, w - r, b - t));
        }
    }
    const PackedColor ink(Color(0.9f, 0.95f, 0.9f, 1));
    // (on the commander's screen, the picture shrunk to its pixels: thick, larger)
    const int thick = _pipThick ? 2 : 0;
    const float big = _pipThick ? 1.8f : 1.0f;
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        for (int d = -thick; d <= thick; d++)
        {
            GEngine->DrawLine(Line2DPixel(x0 + d, y0, x1 + d, y1), ink, ink);
            GEngine->DrawLine(Line2DPixel(x0, y0 + d, x1, y1 + d), ink, ink);
        }
    };
    const float cx = w * 0.5f, cy = h * 0.5f;
    // the cross
    const float gap = h * 0.012f * big, arm = h * 0.07f * big;
    line(cx - arm, cy, cx - gap, cy);
    line(cx + gap, cy, cx + arm, cy);
    line(cx, cy - arm, cx, cy - gap);
    line(cx, cy + gap, cx, cy + arm);
    // the text
    const float lh = h * 0.022f * big, lw = lh * 0.55f;
    auto text = [&](float x, float y, const char* s, bool right)
    {
        const float width = std::strlen(s) * lw * 1.45f;
        for (int d = -thick / 2; d <= thick / 2; d++)
        {
            DrawLabel((right ? x - width : x) + d, y, lw, lh, s, ink);
            DrawLabel((right ? x - width : x), y + d, lw, lh, s, ink);
        }
    };
    const float left = cx - h * 0.56f, right = cx + h * 0.56f, top = cy - h * 0.32f;
    text(left, top, "CITV", false);
    text(left, top + lh * 1.6f, mode == 0 ? "SCAN" : mode == 1 ? "DESIG" : "GLOS", false);
    const float fov = GScene && GScene->GetCamera() ? GScene->GetCamera()->Top() : 0.1f;
    text(right, top, fov > 0.06f ? "WFOV" : "NFOV", true);
    if (thermal)
    {
        text(right, top + lh * 1.6f, thermal == 2 ? "BHOT" : "WHOT", true);
    }
    if (_fcLasedAt >= 0 && _fcRange > 0)
    {
        char range[8];
        std::snprintf(range, sizeof(range), "%d", static_cast<int>(_fcRange + 0.5f));
        text(cx - std::strlen(range) * lw * 0.72f, cy + arm + lh * 0.8f, range, false);
    }
    // the hull, the gun's line and the CITV's
    const float hx = cx + h * 0.48f, hy = cy + h * 0.27f, hw = h * 0.025f, hl = h * 0.045f;
    line(hx - hw, hy - hl, hx + hw, hy - hl);
    line(hx + hw, hy - hl, hx + hw, hy + hl);
    line(hx + hw, hy + hl, hx - hw, hy + hl);
    line(hx - hw, hy + hl, hx - hw, hy - hl);
    const float len = h * 0.065f;
    line(hx, hy, hx + std::sin(gunYaw) * len, hy - std::cos(gunYaw) * len);
    for (int k = 0; k < 6; k += 2)
    {
        const float a = len * k / 6.0f, b = len * (k + 1) / 6.0f;
        line(hx + std::sin(citvYaw) * a, hy - std::cos(citvYaw) * a, hx + std::sin(citvYaw) * b,
             hy - std::cos(citvYaw) * b);
    }
}

// The M1's Gunner's Auxiliary Sight, its gunner's backup with his primary
// sight shot away: an 8x telescope boresighted to the gun, by day only, no
// laser, no computer, no lead. Its fixed reticle (as M1 Tank Platoon II's
// manual has it, and the real one): the aiming cross (the gun's line), its
// horizontal arm marked for lead every 2.5 mils; a section of range lines for
// each kind of round, laid off by its own fall (the sabot's under the cross,
// the HEAT's to its left), every 400 m from 800 to 2,800 m (numbered in
// hundreds, 8 to 28); and two stadia at the right, a full-height tank's (2.3 m)
// and one hull down (1.2 m), their marks the same ranges. The gunner reads the
// range off the stadia, then lays the line for it, for his round, on the target.
void Transport::DrawGASSight(float w, float h, float perRad)
{
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * 0.46f;
    GEngine->ApplySightLens(cx / h, 0.5f, R / h, 0.05f, 0.002f, -1.0f);
    const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
    {
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
    }
    const PackedColor ink(Color(0.02f, 0.02f, 0.02f, 1));
    // (etched marks, two pixels wide to read against the picture)
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink);
        GEngine->DrawLine(Line2DPixel(x0 + (flat ? 0 : 1), y0 + (flat ? 1 : 0), x1 + (flat ? 0 : 1), y1 + (flat ? 1 : 0)), ink, ink);
    };
    const float mil = perRad * MilsToRad;
    auto label = [&](float x, float y, int number)
    {
        char text[8];
        snprintf(text, sizeof(text), "%d", number);
        DrawLabel(x, y, 0.9f * mil, 1.6f * mil, text, ink);
    };
    // the aiming cross, open in the middle; the lead marks along its arm
    line(cx - 40 * mil, cy, cx - 2 * mil, cy);
    line(cx + 2 * mil, cy, cx + 40 * mil, cy);
    line(cx, cy - 30 * mil, cx, cy - 2 * mil);
    for (int k = 1; k <= 4; k++)
    {
        const float x = 2.5f * k * mil, tick = (k % 2 == 0 ? 1.5f : 0.8f) * mil;
        line(cx - x, cy - tick, cx - x, cy);
        line(cx + x, cy - tick, cx + x, cy);
    }
    // each kind of round's section: its speed and drag, from the gun's
    // magazines (the fast one the sabot's, under the cross; the other the HEAT's)
    struct Round
    {
        float speed = 0, drag = 0.0002f;
    } sabot, heat;
    // (every magazine it carries, not only those loaded)
    for (int i = 0; i < NMagazines(); i++)
    {
        const Magazine* magazine = GetMagazine(i);
        const MagazineType* type = magazine ? magazine->_type.GetRef() : nullptr;
        const WeaponModeType* mode = type && type->_modes.Size() > 0 ? type->_modes[0] : nullptr;
        if (!mode || !mode->_ammo || mode->_ammo->_simulation != AmmoShotShell || mode->_ammo->hit < 100)
        {
            continue;
        }
        Round r;
        r.speed = type->_initSpeed;
        if (const ParamEntry* friction = type->_parClass->FindEntry("bulletAirFriction"))
        {
            r.drag = -static_cast<float>(*friction);
        }
        // (by its ammunition's name, else its speed: a sabot's the fast one)
        std::string name = static_cast<const char*>(mode->_ammo->GetName());
        for (char& ch : name)
        {
            ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        }
        const bool isHeat = name.find("heat") != std::string::npos || (name.find("shell") == std::string::npos && r.speed < 1300);
        (isHeat ? heat : sabot) = r;
    }
    auto section = [&](const Round& r, float x)
    {
        if (r.speed <= 0)
        {
            return;
        }
        float lastY = cy;
        for (int range = 800; range <= 2800; range += 400)
        {
            const float t = FlightTime(static_cast<float>(range), r.speed, r.drag);
            const float y = cy + std::atan2(0.5f * G_CONST * t * t, static_cast<float>(range)) * perRad;
            const bool major = (range / 400) % 2 == 0;
            const float half = (major ? 5.0f : 3.0f) * mil;
            line(x - half, y, x + half, y);
            if (major)
            {
                label(x + half + 1.0f * mil, y - 0.9f * mil, range / 100);
            }
            line(x, lastY, x, y);
            lastY = y;
        }
    };
    section(sabot, cx);
    section(heat, cx - 16 * mil);
    // (each section named at its foot)
    auto foot = [&](const Round& r, float x, const char* name)
    {
        if (r.speed <= 0)
        {
            return;
        }
        const float t = FlightTime(2800.0f, r.speed, r.drag);
        const float y = cy + std::atan2(0.5f * G_CONST * t * t, 2800.0f) * perRad;
        DrawLabel(x - 0.45f * mil, y + 1.2f * mil, 0.9f * mil, 1.6f * mil, name, ink);
    };
    foot(heat, cx - 16 * mil, "H");
    foot(sabot, cx, "S");
    // the stadia: a 2.3 m tall target's height at 800 to 2,800 m, and one hull
    // down (1.2 m), each from its base line
    auto stadia = [&](float sx, float base, float height)
    {
        line(sx - 1 * mil, base, sx + 22 * mil, base);
        for (int i = 0; i < 6; i++)
        {
            const float range = 800.0f + 400.0f * i;
            const float x = sx + i * 4.2f * mil;
            line(x, base, x, base - height / range * perRad);
            label(x - 0.9f * mil, base + 0.8f * mil, static_cast<int>(range / 100));
        }
    };
    stadia(cx + 20 * mil, cy + 10 * mil, 2.3f);
    stadia(cx + 20 * mil, cy + 20 * mil, 1.2f);
    DrawLabel(cx - 38 * mil, cy + R * 0.82f - 2 * mil, 0.9f * mil, 1.6f * mil, "GAS", ink);
}

// The T-72B's sights (fireControl=7), its 1A40-1: the TPD-K1 by day (8x, 9
// degrees; its marks in Soviet mils, 6000 a turn) and the 1K13-49's night
// channel (nightOptics: 5.5x, an image intensifier, softer and grainier, bent
// at its rim). By day: the lateral scale at the aiming chevron (a tick every
// mil, a dash every 4, a chevron every 8, to 32 each side, the dashes
// numbered), the coaxial gun's ladder under it (every 100 m, the even ones
// numbered 4 to 18; the HE marks 46 and 50 off it), the stadia at the lower
// right (a 2.7 m target, 500 to 4,000 m), the laser's red mark under the
// chevron (out after each lasing until the laser can fire again), and in the
// dark band at the top the range drum (hundreds of metres against a fixed
// index), the READY lamp and the UVBU's lead (mils, + right) when a moving
// target was lased. The gun laid for the range by the fire control (the
// round's superelevation), the lead laid off by hand on the scale. At night:
// | | chevron | |, the selected round's range scale on the left and the
// coaxial gun's on the right, each against its index for the range set
// (Page Up, Page Down), the image green.
void Transport::DrawTPDK1Sight(float w, float h, float perRad)
{
    const bool night = GWorld && GWorld->NightSightOn();
    const float sm = perRad * 6.2831853f / 6000.0f; // pixels per Soviet mil
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * 0.47f;
    // the lens: by day a little soft at the rim; the night channel's tube
    // softer, grainy, its picture green
    GEngine->ApplySightLens(cx / h, 0.5f, R / h, night ? 0.09f : 0.04f, night ? 0.006f : 0.0015f, night ? 0.3f : -1.0f);
    // the field's round edge: black past it
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
        // (the day sight's top, above the scale: clear glass; lit red when the
        // laser is ready, below, Yev 11-22)
    }
    // (by day black, etched; in the dark its lamp lights it, a dull orange)
    const bool dusk = GScene && GScene->MainLight() && GScene->MainLight()->NightEffect() > 0.3f;
    const PackedColor ink(night  ? Color(0.85f, 1.0f, 0.8f, 1)
                          : dusk ? Color(0.95f, 0.5f, 0.2f, 1)
                                 : Color(0.03f, 0.03f, 0.03f, 1));
    auto line = [&](float x0, float y0, float x1, float y1, PackedColor c)
    {
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), c, c);
        const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
        // (thin, as the etched marks are: one pixel)
    };
    auto label = [&](float x, float y, const char* text, PackedColor c, float size = 1.6f)
    {
        // (centred on x, its top at y; size in Soviet mils)
        const float lh = size * sm, lw = lh * 0.55f;
        const float width = static_cast<float>(strlen(text)) * lw * 1.45f - lw * 0.45f;
        DrawLabel(x - width * 0.5f, y, lw, lh, text, c);
    };
    auto chevron = [&](float x, float y, float half, float drop, PackedColor c)
    {
        line(x - half, y + drop, x, y, c);
        line(x, y, x + half, y + drop, c);
    };
    // a round's angle above the bore for a range (its slot's speed and drag)
    auto superelevation = [&](int slot, float range)
    {
        if (slot < 0 || slot >= NMagazineSlots())
        {
            return 0.0f;
        }
        const MagazineSlot& s = GetMagazineSlot(slot);
        float speed = 900, drag = 0.0005f;
        if (s._magazine && s._magazine->_type)
        {
            speed = s._magazine->_type->_initSpeed;
            if (const ParamEntry* friction = s._magazine->_type->_parClass->FindEntry("bulletAirFriction"))
            {
                drag = -static_cast<float>(*friction);
            }
        }
        const float t = FlightTime(range, speed, drag);
        return std::atan2(0.5f * G_CONST * t * t, std::max(range, 1.0f));
    };
    auto lower = [](const char* s)
    {
        std::string out(s ? s : "");
        for (char& c : out)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return out;
    };
    // a gun round's kind by its ballistics: APFSDS fast (б), HE its blast
    // most of its harm (О), HEAT the rest (К)
    auto kindOf = [&](int slot)
    {
        const WeaponModeType* mode = slot >= 0 && slot < NMagazineSlots() ? GetWeaponMode(slot) : nullptr;
        const MagazineSlot& s = GetMagazineSlot(std::clamp(slot, 0, std::max(NMagazineSlots() - 1, 0)));
        if (!mode || !mode->_ammo || !s._magazine || !s._magazine->_type)
        {
            return 'O';
        }
        if (s._magazine->_type->_initSpeed >= 1300)
        {
            return 'b';
        }
        return mode->_ammo->indirectHit >= 0.5f * mode->_ammo->hit ? 'O' : 'K';
    };
    // the coaxial gun, the HE round, the selected round and its kind
    int coax = -1, he = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        const MagazineSlot& s = GetMagazineSlot(i);
        if (!mode || !mode->_ammo)
        {
            continue;
        }
        if (mode->_ammo->_simulation == AmmoShotBullet)
        {
            const bool heavy = s._weapon && strstr(static_cast<const char*>(s._weapon->GetName()), "NSV");
            if (coax < 0 && !heavy)
            {
                coax = i;
            }
        }
        else if (he < 0 && s._magazine && kindOf(i) == 'O')
        {
            he = i;
        }
    }
    const int selected = std::max(SelectedWeapon(), 0);
    const char kind = kindOf(selected);
    (void)lower;
    const float now = Glob.time.toFloat();
    if (!night)
    {
        // the lateral scale
        for (int m = -32; m <= 32; m++)
        {
            if (m == 0)
            {
                continue;
            }
            const float x = cx + m * sm;
            if (m % 8 == 0)
            {
                chevron(x, cy, 1.2f * sm, 1.6f * sm, ink);
            }
            else if (m % 4 == 0)
            {
                line(x, cy, x, cy + 1.6f * sm, ink);
            }
            else
            {
                line(x, cy, x, cy + 0.6f * sm, ink);
            }
            char text[4];
            if (m % 4 == 0)
            {
                snprintf(text, sizeof(text), "%d", std::abs(m));
                label(x, cy - 2.6f * sm, text, ink, 1.4f);
            }
            else if (std::abs(m) >= 10 && std::abs(m) % 4 == 2)
            {
                snprintf(text, sizeof(text), "%d", std::abs(m));
                label(x, cy + 2.4f * sm, text, ink, 1.4f);
            }
        }
        // the aiming chevron
        chevron(cx, cy, 4.0f * sm, 4.0f * sm, ink);
        // the coaxial gun's ladder: a small chevron every 100 m from 300 to
        // 1,800 m, the even ones numbered on the left, its line from 600 m
        if (coax >= 0)
        {
            float lineTop = 0, lineBottom = 0;
            for (int r = 3; r <= 18; r++)
            {
                const float y = cy + superelevation(coax, r * 100.0f) * perRad;
                // (each a little left of the line, the upper ones curving in to it)
                const float off = (0.4f + 1.1f * (r - 3) / 15.0f) * sm;
                chevron(cx - off, y, 0.7f * sm, 0.7f * sm, ink);
                if (r == 6)
                {
                    lineTop = y;
                }
                lineBottom = y;
                if (r == 3 || r % 2 == 0)
                {
                    char text[4];
                    snprintf(text, sizeof(text), "%d", r);
                    label(cx - off - 3.4f * sm, y - 0.55f * sm, text, ink, 1.1f);
                }
            }
            line(cx, lineTop, cx, lineBottom + 3.0f * sm, ink);
            label(cx - 2.0f * sm, lineBottom + 3.5f * sm, "p", ink, 1.4f);
            // (the HE round's 4,600 and 5,000 m, the range dumped)
            if (he >= 0)
            {
                for (const int r : {46, 50})
                {
                    const float y = cy + superelevation(he, r * 100.0f) * perRad;
                    if (y < cy + R * 0.9f)
                    {
                        line(cx, y, cx + 1.5f * sm, y, ink);
                        char text[4];
                        snprintf(text, sizeof(text), "%d", r);
                        label(cx + 3.6f * sm, y - 0.7f * sm, text, ink, 1.4f);
                    }
                }
                label(cx + 2.0f * sm, lineBottom + 3.5f * sm, "Of", ink, 1.4f);
            }
        }
        // the stadia: a 2.7 m target's height at 4,000 to 500 m, on a baseline
        {
            // (an inverted T for each range: its foot on the line, its stem
            // the target's height there)
            const float base = cy + 20.0f * sm, x0 = cx + 10.0f * sm;
            int i = 0;
            for (int r = 40; r >= 5; r -= 5, i++)
            {
                const float x = x0 + i * 3.0f * sm;
                const float tall = 2.7f / (r * 100.0f) * (6000.0f / 6.2831853f) * sm;
                line(x, base, x, base - tall, ink);
                line(x - 0.8f * sm, base, x + 0.8f * sm, base, ink);
                char text[4];
                snprintf(text, sizeof(text), "%d", r);
                label(x, base + 0.8f * sm, text, ink, 1.2f);
            }
        }
        // the rangefinder's small circle above the chevron (the laser lases
        // there): lit red while the laser is ready, gone while it is not
        const bool laserReady = _fcLasedAt < 0 || now - _fcLasedAt >= T72LaserCooldown;
        if (laserReady)
        {
            const PackedColor red(Color(1.0f, 0.12f, 0.08f, 1));
            const float mx = cx + T72LaserMark[0] * sm, my = cy + T72LaserMark[1] * sm, r = 0.8f * sm;
            const int n = 16;
            for (int i = 0; i < n; i++)
            {
                const float a0 = 6.2831853f * i / n, a1 = 6.2831853f * (i + 1) / n;
                line(mx + std::cos(a0) * r, my + std::sin(a0) * r, mx + std::cos(a1) * r, my + std::sin(a1) * r, red);
            }
        }
        // the top: the range scale on a circle larger than the field, centred
        // above it, only its lower edge in view, and the curved index on it;
        // inside it, concentric, the laser's red ready ring (out after each
        // lasing until the laser can fire again); the READY lamp, the lead
        {
            // (etched black on clear glass, as the rest of the reticle, Yev
            // 11-22: no longer light on a dark band)
            const PackedColor lit = ink;
            const float bandY = cy - R * 0.80f, spacing = 6.0f * sm;
            const float range = _fcRange;
            const float halfWidth = R * 0.38f;
            const float ringR = 2.2f * R, ringY = bandY - ringR; // (its centre, above the field)
            // (the laser ready: the glass above its red ring lit red, half see-through)
            if (laserReady)
            {
                const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
                const PackedColor glow(Color(1.0f, 0.1f, 0.06f, 0.33f));
                const float rr = ringR - 1.6f * sm;
                for (float y = cy - R; y < cy; y += 2)
                {
                    const float yy = y + 1 - ringY, fy = y + 1 - cy;
                    if (yy >= rr)
                    {
                        break;
                    }
                    const float half = std::min(std::sqrt(std::max(rr * rr - yy * yy, 0.0f)),
                                                std::sqrt(std::max(R * R - fy * fy, 0.0f)));
                    if (half > 0)
                    {
                        GEngine->Draw2D(mip, glow, Rect2DAbs(cx - half, y, half * 2, 2));
                    }
                }
            }
            auto onRing = [&](float radius, float x, float& px, float& py)
            {
                // (the point at arc length x - cx along the circle of `radius`)
                const float a = (x - cx) / radius;
                px = cx + radius * std::sin(a), py = ringY + radius * std::cos(a);
            };
            for (int k = static_cast<int>(range / 100) - 5; k <= static_cast<int>(range / 100) + 5; k++)
            {
                if (k < 0 || k > 40)
                {
                    continue;
                }
                const float x = cx + (k * 100.0f - range) / 100.0f * spacing;
                if (std::fabs(x - cx) > halfWidth * 1.3f)
                {
                    continue;
                }
                float ax, ay, bx, by;
                onRing(ringR, x, ax, ay);
                onRing(ringR + 1.2f * sm, x, bx, by);
                line(ax, ay, bx, by, lit);
                const float xm = x + spacing * 0.5f;
                if (k < 40 && std::fabs(xm - cx) < halfWidth * 1.3f)
                {
                    onRing(ringR, xm, ax, ay);
                    onRing(ringR + 0.6f * sm, xm, bx, by);
                    line(ax, ay, bx, by, lit);
                }
                char text[4];
                snprintf(text, sizeof(text), "%d", k);
                onRing(ringR + 2.8f * sm, x, ax, ay);
                label(ax, ay - 0.8f * sm, text, lit, 1.6f);
            }
            // (the scale's own circle, and the index: a short arc on it at the middle)
            for (float x = cx - halfWidth * 1.3f; x < cx + halfWidth * 1.3f; x += 0.5f * sm)
            {
                float ax, ay, bx, by;
                onRing(ringR, x, ax, ay);
                onRing(ringR, x + 0.5f * sm, bx, by);
                line(ax, ay, bx, by, lit);
            }
            for (float x = cx - 1.5f * sm; x < cx + 1.5f * sm; x += 0.25f * sm)
            {
                float ax, ay, bx, by;
                onRing(ringR - 0.6f * sm, x, ax, ay);
                onRing(ringR - 0.6f * sm, x + 0.25f * sm, bx, by);
                line(ax, ay, bx, by, lit);
            }
            {
                float ax, ay, bx, by;
                onRing(ringR - 0.6f * sm, cx, ax, ay);
                onRing(ringR + 0.6f * sm, cx, bx, by);
                line(ax, ay, bx, by, lit);
            }
            // (the laser ready: a red ring just inside the scale's)
            if (_fcLasedAt < 0 || now - _fcLasedAt >= T72LaserCooldown)
            {
                const PackedColor red(Color(1.0f, 0.12f, 0.08f, 1));
                for (float x = cx - halfWidth * 1.5f; x < cx + halfWidth * 1.5f; x += 0.5f * sm)
                {
                    float ax, ay, bx, by;
                    onRing(ringR - 1.6f * sm, x, ax, ay);
                    onRing(ringR - 1.6f * sm, x + 0.5f * sm, bx, by);
                    GEngine->DrawLine(Line2DPixel(ax, ay, bx, by), red, red);
                    GEngine->DrawLine(Line2DPixel(ax, ay + 1, bx, by + 1), red, red);
                }
            }
            // READY: the gun loaded
            bool ready = false;
            if (selected < NMagazineSlots())
            {
                const MagazineSlot& s = GetMagazineSlot(selected);
                ready = s._magazine && s._magazine->_ammo > 0 && s._magazine->_reloadMagazine <= 0 && s._magazine->_reload <= 0;
            }
            const PackedColor lamp(ready ? Color(1.0f, 0.2f, 0.1f, 1) : Color(0.25f, 0.05f, 0.04f, 1));
            for (float d = 0; d < 0.9f * sm; d += 1.0f)
            {
                GEngine->DrawLine(Line2DPixel(cx - 0.9f * sm, bandY - 2.6f * sm + d, cx + 0.9f * sm, bandY - 2.6f * sm + d),
                                  lamp, lamp);
            }
            // the UVBU's lead, for a while after the lasing that worked it out
            if (_fcLeadShown && now - _fcLasedAt < 10)
            {
                char text[12];
                snprintf(text, sizeof(text), "%s%.1f", _fcLeadMils >= 0 ? "" : "-", std::fabs(_fcLeadMils));
                // (in the field's bottom right corner, clear of the scale's numbers: Yev 11-22)
                label(cx + R * 0.6f, cy + R * 0.62f, text, ink, 2.0f);
            }
            // (the round: its letter on the left)
            const char letter[2] = {kind, 0};
            label(cx - halfWidth - 4.0f * sm, bandY + 0.4f * sm, letter, lit, 2.0f);
        }
        return;
    }
    // the night channel: | | chevron | |
    for (const float m : {-8.0f, -4.0f, 4.0f, 8.0f})
    {
        line(cx + m * sm, cy - 0.5f * sm, cx + m * sm, cy + 2.5f * sm, ink);
    }
    chevron(cx, cy, 2.0f * sm, 2.0f * sm, ink);
    // the selected round's scale on the left, the coaxial gun's on the right,
    // each against its index at the chevron's height for the range set
    struct Scale
    {
        int slot;
        float x;
        char letter;
        float from, to, step, set;
    };
    const Scale scales[] = {
        {selected, -18.0f, kind, kind == 'b' ? 0.0f : 600.0f, kind == 'b' ? 2200.0f : 2000.0f, 200.0f, _fcRange},
        {coax, 18.0f, 'p', 400.0f, 800.0f, 200.0f, 0.0f},
    };
    for (const Scale& sc : scales)
    {
        if (sc.slot < 0)
        {
            continue;
        }
        const float x = cx + sc.x * sm, side = sc.x < 0 ? -1.0f : 1.0f;
        const float setAngle = sc.set > 0 ? superelevation(sc.slot, sc.set) : 0.0f;
        float top = 1e9f, bottom = -1e9f;
        for (float r = sc.from; r <= sc.to + 1; r += sc.step)
        {
            const float y = cy + (superelevation(sc.slot, std::max(r, 1.0f)) - setAngle) * perRad;
            top = std::min(top, y), bottom = std::max(bottom, y);
            const int hundreds = static_cast<int>(std::lround(r / 100));
            const bool numbered =
                sc.letter == 'b' ? (hundreds == 0 || hundreds == 10 || hundreds == 18) : (hundreds % 4 == 0);
            line(x, y, x + side * (numbered ? 1.6f : 0.8f) * sm, y, ink);
            if (numbered)
            {
                char text[4];
                snprintf(text, sizeof(text), "%d", hundreds);
                label(x + side * 3.4f * sm, y - 0.7f * sm, text, ink, 1.4f);
            }
        }
        line(x, top, x, bottom, ink);
        // its index (at the chevron's height) and its letter under it
        line(x - side * 2.4f * sm, cy, x - side * 0.8f * sm, cy, ink);
        const char letter[2] = {sc.letter, 0};
        label(x, bottom + 1.5f * sm, letter, ink, 1.6f);
    }
}

// The BMPs' gunner sights (fireControl=8): the BMP-2's BPK-2-42 (6x) and the
// BMP-1's 1PN22M1, alike enough to share a picture: no rangefinder, the range
// set on the dial (the mouse wheel, Page Up, Page Down) against the fixed
// indices; the marks in Soviet mils. The centre | | chevron | | (4 mils
// apart); the main gun's rounds' scales left (AP or HEAT) and right (HE), the
// coaxial gun's further right, each turned against its index at the chevron's
// height for the range set (the farther, the lower); the stadia at the lower
// left (a 2.7 m target, 600 to 2,000 m). Black by day, its lamp's dull orange
// in the dark; the night channel (the night vision key) green, its reticle the
// centre only (its narrow field shows no scales).

// The T-55's sight's aiming mark (fire control 14, DrawTSh2Sight): the plate
// lowered by the loaded round's drop at the range set; the round fired so as
// to come down where the lowered chevron looks at that range (Yev 11-22: it
// struck off the mark)
bool Transport::PlateSight(float& range, float& drop) const
{
    if (Type()->_fireControl != 14 || _fcRange <= 0)
    {
        return false;
    }
    const int slot = SelectedWeapon();
    const Magazine* magazine = slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
    if (!magazine || !magazine->_type)
    {
        return false;
    }
    const float speed = magazine->_type->_initSpeed;
    float drag = 0.0005f;
    if (const ParamEntry* friction = magazine->_type->_parClass->FindEntry("bulletAirFriction"))
    {
        drag = -static_cast<float>(*friction);
    }
    auto superelevation = [&](float r)
    {
        const float t = FlightTime(r, speed, drag);
        return std::atan2(0.5f * G_CONST * t * t, std::max(r, 1.0f));
    };
    range = _fcRange;
    drop = superelevation(range) - superelevation(1.0f);
    return true;
}

// The T-55's TSh2B-32P (fireControl 14), after the reference Yev gave: black
// lines on the light field. A horizontal line across the field just above
// the middle, and standing on it four range scales, each its rounds' (БР the
// AP, БК the HEAT, ОФ the HE, ПТ the coaxial gun), hundreds of metres numbered
// either side alternately, short ticks between, closer toward the bottom as
// the drop grows: the range set on the dial (Page Up, Page Down) is where each
// crosses the line, the scales moving with it. Under the line the lead scale's
// small chevrons, the aiming chevron in the middle with a long line rising to
// it from below, and at the lower right the stadia for a 2.7 m target (ПВ).
void Transport::DrawTSh2Sight(float w, float h, float perRad)
{
    const float sm = perRad * 6.2831853f / 6000.0f;
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * 0.47f;
    GEngine->ApplySightLens(cx / h, 0.5f, R / h, 0.04f, 0.0015f, -1.0f);
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
    }
    const bool dusk = GScene && GScene->MainLight() && GScene->MainLight()->NightEffect() > 0.3f;
    const PackedColor ink(dusk ? Color(0.95f, 0.5f, 0.2f, 1) : Color(0.03f, 0.03f, 0.03f, 1));
    auto line = [&](float x0, float y0, float x1, float y1) { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink); };
    auto label = [&](float x, float y, const char* text, float size)
    {
        const float lh = size * sm, lw = lh * 0.55f;
        const float width = static_cast<float>(strlen(text)) * lw * 1.45f - lw * 0.45f;
        DrawLabel(x - width * 0.5f, y, lw, lh, text, ink);
    };
    auto chevron = [&](float x, float y, float half, float drop)
    {
        line(x - half, y + drop, x, y);
        line(x, y, x + half, y + drop);
    };
    auto superelevation = [&](int slot, float range)
    {
        float speed = 900, drag = 0.0005f;
        // (1000 and up: a magazine carried, by its index, loaded or not)
        const Magazine* magazine = slot >= 1000 && slot - 1000 < NMagazines() ? GetMagazine(slot - 1000)
                                   : slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef()
                                                                          : nullptr;
        if (magazine && magazine->_type)
        {
            speed = magazine->_type->_initSpeed;
            if (const ParamEntry* friction = magazine->_type->_parClass->FindEntry("bulletAirFriction"))
            {
                drag = -static_cast<float>(*friction);
            }
        }
        const float t = FlightTime(range, speed, drag);
        return std::atan2(0.5f * G_CONST * t * t, std::max(range, 1.0f));
    };
    // its rounds: the AP, the HEAT, the HE (the gun's magazines carried, each
    // its scale whichever is loaded), the coaxial gun
    int ap = -1, heat = -1, he = -1, coax = -1;
    for (int i = 0; i < NMagazines(); i++)
    {
        const Magazine* m = GetMagazine(i);
        const AmmoType* a = m && m->_type && m->_type->_modes.Size() > 0 ? m->_type->_modes[0]->_ammo : nullptr;
        if (!a || a->_simulation != AmmoShotShell)
        {
            continue;
        }
        int& kind = Poseidon::IsShapedCharge(a) ? heat : a->hit < 100 ? he : ap;
        kind = kind < 0 ? 1000 + i : kind;
    }
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        if (!mode || !mode->_ammo)
        {
            continue;
        }
        const AmmoType* a = mode->_ammo;
        if (a->_simulation == AmmoShotBullet)
        {
            coax = coax < 0 ? i : coax;
        }
        else if (Poseidon::IsShapedCharge(a))
        {
            heat = heat < 0 ? i : heat;
        }
        else if (a->hit < 100) // (the tank guns' stock solid shot, ShellNN, hit 100 and up)
        {
            he = he < 0 ? i : he;
        }
        else
        {
            ap = ap < 0 ? i : ap;
        }
    }
    // The TSh2B-32P as it works (btvt.narod.ru, Yev 11-22): the horizontal
    // line across the field the only fixed thing in it; the whole reticle
    // plate (the range scales, the aiming chevron and its lead row, the
    // stadia) one piece, moved down as the range is set, until the range on
    // the loaded round's scale stands on the line. The gun stays on the sight's
    // axis (SightRangeFor: none for fire control 14): laying the lowered
    // chevron on the target raises the gun by the round's drop. The scales'
    // marks spaced by each round's true drop, so their ranges on the line
    // differ as their rounds fly.
    // (the chevron, at the range set to 0, on the sight's axis, the screen's middle:
    // it had stood 0.12 R above it, the rounds striking under it; Yev 11-22)
    const float lineY = cy - 0.1f * R;
    {
        const float half = std::sqrt(std::max(R * R - Square(0.1f * R), 0.0f));
        line(cx - half, lineY, cx + half, lineY);
    }
    struct Scale
    {
        int slot;
        float x;
        const char* name;
        int maxHundreds;
        int leftFrom, leftStep, rightFrom, rightStep;
    };
    const Scale scales[] = {
        {ap, cx - 0.39f * R, "bP", 40, 8, 8, 4, 8},
        {heat, cx - 0.13f * R, "bK", 30, 4, 4, 2, 4},
        {he, cx + 0.16f * R, "Of", 40, 4, 4, 2, 4},
        {coax, cx + 0.39f * R, "pT", 20, 1, 2, 2, 2},
    };
    const float set = std::max(_fcRange, 0.0f);
    // (the loaded round: the plate lowered by its drop at the range set)
    const int loaded = SelectedWeapon();
    int laid = -1;
    for (const Scale& s : scales)
    {
        laid = laid < 0 && s.slot == loaded ? loaded : laid;
    }
    laid = laid >= 0 ? laid : (ap >= 0 ? ap : heat >= 0 ? heat : he);
    auto drop = [&](int slot, float range) // (rad above the bore line at the range set)
    { return range <= 1.0f ? 0.0f : superelevation(slot, range) - superelevation(slot, 1.0f); };
    const float lowered = laid >= 0 ? drop(laid, set) * perRad : 0.0f;
    // (inside the field only)
    auto inField = [&](float x, float y) { return Square(x - cx) + Square(y - cy) < Square(R * 0.985f); };
    auto clipped = [&](float x0, float y0, float x1, float y1)
    {
        if (inField(x0, y0) && inField(x1, y1))
        {
            line(x0, y0, x1, y1);
        }
    };
    auto text = [&](float x, float y, float lh, const char* s, bool right)
    {
        const float lw = lh * 0.55f, width = static_cast<float>(strlen(s)) * lw * 1.45f - lw * 0.45f;
        const float x0 = right ? x : x - width;
        if (inField(x0, y) && inField(x0 + width, y + lh))
        {
            DrawLabel(x0, y, lw, lh, s, ink);
        }
    };
    // the range scales, each its round's: its zero on the line with the range
    // set at 0; the marks above it, each as much higher as its round drops
    // there; lowered with the plate, marks below the line staying in sight
    for (const Scale& s : scales)
    {
        if (s.slot < 0)
        {
            continue;
        }
        auto at = [&](int hundreds) { return lineY + lowered - drop(s.slot, hundreds * 100.0f) * perRad; };
        const float tick = 0.035f * R, lh = 0.032f * R;
        float last = at(0);
        for (int r = 0; r <= s.maxHundreds; r++)
        {
            const float y = at(r);
            if (r > 0)
            {
                clipped(s.x, last, s.x, y);
            }
            last = y;
            const bool left = r >= s.leftFrom && (r - s.leftFrom) % s.leftStep == 0;
            const bool right = r >= s.rightFrom && (r - s.rightFrom) % s.rightStep == 0;
            char num[4];
            snprintf(num, sizeof(num), "%d", r);
            if (left)
            {
                clipped(s.x - tick, y, s.x, y);
                text(s.x - tick - 0.01f * R, y - lh * 0.5f, lh, num, false);
            }
            else if (right)
            {
                clipped(s.x, y, s.x + tick, y);
                text(s.x + tick + 0.01f * R, y - lh * 0.5f, lh, num, true);
            }
            else if (r > 0)
            {
                clipped(s.x - 0.4f * tick, y, s.x + 0.4f * tick, y);
            }
        }
        // (its name under its zero)
        const float zero = at(0), nh = 0.042f * R;
        const float lw = nh * 0.55f, width = static_cast<float>(strlen(s.name)) * lw * 1.45f - lw * 0.45f;
        text(s.x + width * 0.5f, zero + 0.02f * R, nh, s.name, false);
    }
    // the aiming chevron (at the range set to 0 just under the line, on the
    // sight's axis there) and the lead row through it: a chevron every 0.17 R,
    // between each two a short tick, a longer one, a short one; lowered with
    // the plate
    const float aimY = cy + lowered;
    {
        const float step = 0.17f * R, chev = 0.035f * R;
        for (int i = -3; i <= 3; i++)
        {
            const float x = cx + i * step;
            clipped(x - chev, aimY + chev, x, aimY);
            clipped(x, aimY, x + chev, aimY + chev);
            if (i < 3)
            {
                for (int t = 1; t <= 3; t++)
                {
                    const float tx = x + step * t / 4;
                    clipped(tx, aimY, tx, aimY + (t == 2 ? 0.035f : 0.02f) * R);
                }
            }
        }
        // (the aiming chevron's shaft rising from below)
        clipped(cx, aimY + 0.02f * R, cx, aimY + 0.25f * R);
    }
    // the stadia under the lead row, right of the shaft (ПВ, a 2.7 m target):
    // a curve, its height over the base the target's at each range, 10 to 30
    // hundred metres along it; lowered with the plate
    {
        const float x0 = cx + 0.20f * R, base = aimY + 0.20f * R, dx = 0.035f * R;
        float px = 0, py = 0;
        for (int r = 10; r <= 30; r++)
        {
            const float x = x0 + (r - 10) * dx * 0.5f;
            const float y = base - 2.7f / (r * 100.0f) * perRad;
            if (r > 10)
            {
                clipped(px, py, x, y);
            }
            px = x, py = y;
            if (r % 2 == 0)
            {
                clipped(x, base, x, base - 0.012f * R);
            }
            if (r % 4 == 2)
            {
                char num[4];
                snprintf(num, sizeof(num), "%d", r);
                text(x + 0.016f * R, y - 0.05f * R, 0.03f * R, num, false);
            }
        }
        clipped(x0, base, x0 + 10 * dx, base);
        text(x0 + 10 * dx + 0.02f * R, base - 0.06f * R, 0.035f * R, "pB", true);
        text(x0 + 10 * dx + 0.02f * R, base + 0.01f * R, 0.035f * R, "2.7", true);
    }
}

void Transport::DrawBPKSight(float w, float h, float perRad)
{
    const bool night = GEngine->GetNightVision();
    const float sm = perRad * 6.2831853f / 6000.0f;
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * (night ? 0.36f : 0.47f);
    GEngine->ApplySightLens(cx / h, 0.5f, R / h, night ? 0.08f : 0.04f, night ? 0.005f : 0.0015f, night ? 0.3f : -1.0f);
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
    }
    const bool dusk = GScene && GScene->MainLight() && GScene->MainLight()->NightEffect() > 0.3f;
    const PackedColor ink(night  ? Color(0.85f, 1.0f, 0.8f, 1)
                          : dusk ? Color(0.95f, 0.5f, 0.2f, 1)
                                 : Color(0.03f, 0.03f, 0.03f, 1));
    auto line = [&](float x0, float y0, float x1, float y1) { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink); };
    auto label = [&](float x, float y, const char* text, float size = 1.6f)
    {
        const float lh = size * sm, lw = lh * 0.55f;
        const float width = static_cast<float>(strlen(text)) * lw * 1.45f - lw * 0.45f;
        DrawLabel(x - width * 0.5f, y, lw, lh, text, ink);
    };
    auto superelevation = [&](int slot, float range)
    {
        if (slot < 0 || slot >= NMagazineSlots())
        {
            return 0.0f;
        }
        const MagazineSlot& s = GetMagazineSlot(slot);
        float speed = 900, drag = 0.0005f;
        if (s._magazine && s._magazine->_type)
        {
            speed = s._magazine->_type->_initSpeed;
            if (const ParamEntry* friction = s._magazine->_type->_parClass->FindEntry("bulletAirFriction"))
            {
                drag = -static_cast<float>(*friction);
            }
        }
        const float t = FlightTime(range, speed, drag);
        return std::atan2(0.5f * G_CONST * t * t, std::max(range, 1.0f));
    };
    // the centre
    for (const float m : {-8.0f, -4.0f, 4.0f, 8.0f})
    {
        line(cx + m * sm, cy, cx + m * sm, cy + 2.0f * sm);
    }
    line(cx - 2.0f * sm, cy + 2.0f * sm, cx, cy);
    line(cx, cy, cx + 2.0f * sm, cy + 2.0f * sm);
    if (night)
    {
        return;
    }
    // the guns and their rounds: the main gun's kinds by their ballistics
    int coax = -1, ap = -1, he = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        const MagazineSlot& s = GetMagazineSlot(i);
        if (!mode || !mode->_ammo || !s._magazine || !s._magazine->_type)
        {
            continue;
        }
        // (the coaxial gun by its name, a machine gun; the main gun's rounds,
        // shells or the BMP-2's 30 mm bullets, by their blast)
        std::string weapon = s._weapon ? std::string(static_cast<const char*>(s._weapon->GetName())) : std::string();
        for (char& c : weapon)
        {
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        if (mode->_ammo->_simulation == AmmoShotMissile)
        {
            continue;
        }
        if (weapon.find("machinegun") != std::string::npos || weapon.find("pk") != std::string::npos)
        {
            coax = coax < 0 ? i : coax;
        }
        else if (mode->_ammo->_simulation == AmmoShotShell || mode->_ammo->_simulation == AmmoShotBullet)
        {
            const bool blast = mode->_ammo->indirectHit >= 0.5f * mode->_ammo->hit;
            (blast ? he : ap) = (blast ? he : ap) < 0 ? i : (blast ? he : ap);
        }
    }
    // the missile selected: its own sight's picture (the BMP-2's Konkurs, the
    // 9Sh119M1)
    if (const WeaponModeType* chosen = GetWeaponMode(std::max(SelectedWeapon(), 0));
        chosen && chosen->_ammo && chosen->_ammo->_simulation == AmmoShotMissile)
    {
        // the cross, broken about the middle; three rings
        line(cx - R, cy, cx - 6.0f * sm, cy);
        line(cx + 6.0f * sm, cy, cx + R, cy);
        line(cx, cy - R, cx, cy - 6.0f * sm);
        line(cx, cy + 6.0f * sm, cx, cy + R);
        for (const float r : {2.0f, 5.0f, 12.0f})
        {
            const int n = 40;
            for (int k = 0; k < n; k++)
            {
                const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
                line(cx + std::cos(a0) * r * sm, cy + std::sin(a0) * r * sm, cx + std::cos(a1) * r * sm,
                     cy + std::sin(a1) * r * sm);
            }
        }
        // the stadia (a 2.5 m target): up and left of the middle, 500 m to 4 km,
        // stepping down towards the line
        int k = 0;
        for (const int r : {5, 10, 15, 20, 30, 40})
        {
            const float x = cx - (30.0f - k * 4.0f) * sm, base = cy - (12.0f - k * 1.6f) * sm;
            const float tall = 2.5f / (r * 100.0f) * (6000.0f / 6.2831853f) * sm;
            line(x - 0.6f * sm, base, x + 0.6f * sm, base);
            line(x, base, x, base - tall);
            char text[4];
            snprintf(text, sizeof(text), "%d", r);
            label(x, base + 0.5f * sm, text, 1.1f);
            k++;
        }
        return;
    }
    const float set = _fcRange > 0 ? _fcRange : 1000.0f;
    struct Scale
    {
        int slot;
        float x;     // mils from the centre
        float to;    // metres
        int every;   // hundreds a label
    };
    const Scale scales[] = {{ap, -26.0f, 2000.0f, 4}, {he, 30.0f, 4000.0f, 4}, {coax, 42.0f, 2000.0f, 2}};
    for (const Scale& sc : scales)
    {
        if (sc.slot < 0)
        {
            continue;
        }
        const float x = cx + sc.x * sm, side = sc.x < 0 ? -1.0f : 1.0f;
        const float setAngle = superelevation(sc.slot, set);
        float top = 1e9f, bottom = -1e9f;
        for (int r = 2; r * 100 <= sc.to; r++)
        {
            const float y = cy + (superelevation(sc.slot, r * 100.0f) - setAngle) * perRad;
            if (std::fabs(y - cy) > R * 0.85f)
            {
                continue;
            }
            top = std::min(top, y), bottom = std::max(bottom, y);
            const bool numbered = r % sc.every == 0;
            line(x, y, x + side * (numbered ? 1.6f : 0.8f) * sm, y);
            if (numbered)
            {
                char text[4];
                snprintf(text, sizeof(text), "%d", r);
                label(x + side * 3.2f * sm, y - 0.6f * sm, text, 1.2f);
            }
        }
        if (top < bottom)
        {
            line(x, top, x, bottom);
        }
        // its fixed index at the chevron's height
        line(x - side * 2.6f * sm, cy, x - side * 0.8f * sm, cy);
    }
    // the stadia
    {
        const float base = cy + 16.0f * sm, x0 = cx - 34.0f * sm;
        line(x0 - sm, base, x0 + 22.0f * sm, base);
        int i = 0;
        for (int r = 20; r >= 6; r -= 2, i++)
        {
            const float x = x0 + i * 3.0f * sm;
            const float tall = 2.7f / (r * 100.0f) * (6000.0f / 6.2831853f) * sm;
            line(x, base, x, base - tall);
            line(x - 0.5f * sm, base - tall, x + 0.5f * sm, base - tall);
            char text[4];
            snprintf(text, sizeof(text), "%d", r);
            label(x, base + 0.8f * sm, text, 1.1f);
        }
    }
}

// The T-80B's 1G42 (fireControl=9), its 1A33 fire control: laser ranging
// (the lights key), the lead worked out and laid off by the computer as the
// gunner tracks (the M1's way: the aiming mark drawn back by it, the gun
// ahead). Its picture: the aiming mark (a small box over a chevron, a stroke
// down from it), the lateral scale (ticks every 2 mils, chevrons every 8), the
// machine gun's scale down the stroke (200 to 1,600 m) and the stadia at the
// right (a 2.7 m target, 1,200 to 2,800 m); in the window at the bottom the
// round's letter, the range in four digits and the three "number of targets"
// circles (the returns), the gun-ready lamp to its left, the commander's
// designation lamp to its right.
void Transport::Draw1G42Sight(float w, float h, float perRad)
{
    const bool night = GEngine->GetNightVision();
    const float sm = perRad * 6.2831853f / 6000.0f;
    // (the 1A33's computer lays the lead into the gun, the aiming mark left on the
    // target: leadInGun, the T-80BV's)
    const float cx = w * 0.5f - (LeadInGun() ? 0 : _fcLeadX) * perRad, cy = h * 0.5f, R = h * 0.47f;
    GEngine->ApplySightLens(w * 0.5f / h, 0.5f, R / h, night ? 0.08f : 0.04f, night ? 0.005f : 0.0015f, night ? 0.3f : -1.0f);
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        const float mx = w * 0.5f;
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, mx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(mx + half, y, w - mx - half, band));
        }
    }
    const bool dusk = GScene && GScene->MainLight() && GScene->MainLight()->NightEffect() > 0.3f;
    const PackedColor ink(night  ? Color(0.85f, 1.0f, 0.8f, 1)
                          : dusk ? Color(0.95f, 0.5f, 0.2f, 1)
                                 : Color(0.03f, 0.03f, 0.03f, 1));
    auto line = [&](float x0, float y0, float x1, float y1, PackedColor c)
    { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), c, c); };
    auto label = [&](float x, float y, const char* text, PackedColor c, float size = 1.4f)
    {
        const float lh = size * sm, lw = lh * 0.55f;
        const float width = static_cast<float>(strlen(text)) * lw * 1.45f - lw * 0.45f;
        DrawLabel(x - width * 0.5f, y, lw, lh, text, c);
    };
    auto superelevation = [&](int slot, float range)
    {
        // (1000 and up: a magazine carried, by its index, loaded or not)
        const Magazine* magazine = slot >= 1000 && slot - 1000 < NMagazines() ? GetMagazine(slot - 1000)
                                   : slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef()
                                                                          : nullptr;
        if (!magazine)
        {
            return 0.0f;
        }
        float speed = 900, drag = 0.0005f;
        if (magazine->_type)
        {
            speed = magazine->_type->_initSpeed;
            if (const ParamEntry* friction = magazine->_type->_parClass->FindEntry("bulletAirFriction"))
            {
                drag = -static_cast<float>(*friction);
            }
        }
        const float t = FlightTime(range, speed, drag);
        return std::atan2(0.5f * G_CONST * t * t, std::max(range, 1.0f));
    };
    // the aiming mark: a small box on a chevron
    line(cx - 3.0f * sm, cy + 3.0f * sm, cx, cy, ink);
    line(cx, cy, cx + 3.0f * sm, cy + 3.0f * sm, ink);
    line(cx - 0.8f * sm, cy - 0.8f * sm, cx + 0.8f * sm, cy - 0.8f * sm, ink);
    line(cx + 0.8f * sm, cy - 0.8f * sm, cx + 0.8f * sm, cy - 2.4f * sm, ink);
    line(cx + 0.8f * sm, cy - 2.4f * sm, cx - 0.8f * sm, cy - 2.4f * sm, ink);
    line(cx - 0.8f * sm, cy - 2.4f * sm, cx - 0.8f * sm, cy - 0.8f * sm, ink);
    // the lateral scale
    for (int m = -24; m <= 24; m += 2)
    {
        if (m == 0)
        {
            continue;
        }
        const float x = cx + m * sm;
        if (m % 8 == 0)
        {
            line(x - 1.0f * sm, cy + 1.4f * sm, x, cy, ink);
            line(x, cy, x + 1.0f * sm, cy + 1.4f * sm, ink);
        }
        else
        {
            line(x, cy, x, cy + 0.8f * sm, ink);
        }
    }
    // the machine gun's scale down the stroke
    int coax = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotBullet)
        {
            const MagazineSlot& s = GetMagazineSlot(i);
            const bool heavy = s._weapon && strstr(static_cast<const char*>(s._weapon->GetName()), "NSV");
            if (!heavy)
            {
                coax = coax < 0 ? i : coax;
            }
        }
    }
    if (coax >= 0)
    {
        float bottom = cy + 3.0f * sm;
        for (int r = 2; r <= 16; r += 2)
        {
            const float y = cy + superelevation(coax, r * 100.0f) * perRad;
            const float side = (r / 2) % 2 ? -1.0f : 1.0f;
            line(cx, y, cx + side * 1.2f * sm, y, ink);
            char text[4];
            snprintf(text, sizeof(text), "%d", r);
            label(cx + side * 2.8f * sm, y - 0.6f * sm, text, ink, 1.1f);
            bottom = std::max(bottom, y);
        }
        line(cx, cy + 3.0f * sm, cx, bottom, ink);
        label(cx - 2.2f * sm, bottom + 1.2f * sm, "p", ink, 1.2f);
    }
    // the stadia, right of centre
    {
        const float base = cy + 14.0f * sm, x0 = cx + 14.0f * sm;
        line(x0 - sm, base, x0 + 14.0f * sm, base, ink);
        int i = 0;
        for (int r = 28; r >= 12; r -= 4, i++)
        {
            const float x = x0 + i * 3.0f * sm;
            const float tall = 2.7f / (r * 100.0f) * (6000.0f / 6.2831853f) * sm;
            line(x, base, x, base - tall, ink);
            line(x - 0.5f * sm, base - tall, x + 0.5f * sm, base - tall, ink);
            char text[4];
            snprintf(text, sizeof(text), "%d", r);
            label(x, base + 0.8f * sm, text, ink, 1.0f);
        }
        label(x0 + 7.0f * sm, base + 2.6f * sm, "2.7", ink, 1.0f);
    }
    // the upper half, after the manual's drawing of the 1G42's field (Tankograd's
    // T-80 article): the fixed horizontal line across it, for laying by hand,
    // and against it the hand-set scales, moving with the range set (the HE's
    // О and the HEAT's К upright right of centre, the APFSDS's Б a dashed
    // line slanting up to the left), hundreds of metres numbered
    {
        // (its marks in mils as the reticle has them at 9x, the field 8.4 degrees:
        // the drawing's circle some 70 mils across its radius)
        const float Rm = 70.0f * sm;
        const float lineY = h * 0.5f - 0.40f * Rm, mx = w * 0.5f;
        const float half = std::sqrt(std::max(R * R - Square(0.40f * Rm), 0.0f));
        line(mx - half, lineY, mx + half, lineY, ink);
        // (every round the gun has carried, loaded or not: its magazines, 1000 + index)
        int apRound = -1, heatRound = -1, heRound = -1;
        for (int i = 0; i < NMagazines(); i++)
        {
            const Magazine* m = GetMagazine(i);
            const AmmoType* a = m && m->_type && m->_type->_modes.Size() > 0 ? m->_type->_modes[0]->_ammo : nullptr;
            if (!a || a->_simulation != AmmoShotShell)
            {
                continue;
            }
            int& slot = Poseidon::IsShapedCharge(a) ? heatRound : a->hit < 100 ? heRound : apRound;
            slot = slot < 0 ? 1000 + i : slot;
        }
        const float set = std::max(_fcRange, 1.0f);
        const float top = std::max(h * 0.5f - 0.92f * Rm, h * 0.5f - 0.95f * R);
        auto upright = [&](int slot, float x, int maxHundreds, const char* letter)
        {
            if (slot < 0)
            {
                return;
            }
            const float zero = superelevation(slot, set);
            auto at = [&](int hundreds) { return lineY - (superelevation(slot, hundreds * 100.0f) - zero) * perRad; };
            line(x, std::max(at(maxHundreds), top), x, std::min(at(0), h * 0.5f - 0.15f * Rm), ink);
            for (int r = 0; r <= maxHundreds; r += 2)
            {
                const float y = at(r);
                if (y < top || y > h * 0.5f - 0.15f * Rm)
                {
                    continue;
                }
                const bool numbered = r % 4 == 0;
                line(x - (numbered ? 1.2f : 0.6f) * sm, y, x + (numbered ? 1.2f : 0.6f) * sm, y, ink);
                if (numbered)
                {
                    char text[4];
                    snprintf(text, sizeof(text), "%d", r);
                    const bool left = r % 8 == 0;
                    label(x + (left ? -3.2f : 3.2f) * sm, y - 0.6f * sm, text, ink, 1.1f);
                }
            }
            label(x, h * 0.5f - 0.12f * Rm, letter, ink, 1.6f);
        };
        upright(heRound, mx + 0.19f * Rm, 40, "O");
        upright(heatRound, mx + 0.41f * Rm, 28, "K");
        // (the APFSDS's: dashes along a slant, 0 at the left)
        if (apRound >= 0)
        {
            // (a straight slant, as the manual draws it: rising 0.07 of its radius over its
            // 3,000 m, moved up and down so the range set crosses the line)
            const float setF = std::clamp(set / 3000.0f, 0.0f, 1.0f);
            const float x0 = mx - 0.71f * Rm, x1 = mx - 0.19f * Rm;
            for (int r = 0; r <= 30; r += 2)
            {
                const float f = r / 30.0f;
                const float x = x0 + (x1 - x0) * f;
                const float y = lineY - 0.07f * Rm * (f - setF);
                if (y < top || y > h * 0.5f - 0.15f * Rm)
                {
                    continue;
                }
                line(x, y, x + (x1 - x0) / 30.0f, y - 0.07f * Rm / 15.0f, ink);
                if (r % 4 == 0 || r == 6 || r == 10)
                {
                    char text[4];
                    snprintf(text, sizeof(text), "%d", r);
                    label(x, y - 2.0f * sm, text, ink, 1.0f);
                }
            }
            label(x0, h * 0.5f - 0.12f * Rm, "b", ink, 1.6f);
        }
    }
    // the window at the bottom: the round's letter, the range, the returns;
    // the lamps either side
    {
        const PackedColor lit(Color(0.95f, 0.35f, 0.15f, 1));
        const float wy = h * 0.5f + R * 0.72f, wx = w * 0.5f;
        int selected = std::max(SelectedWeapon(), 0);
        char kind = 'O';
        if (selected < NMagazineSlots())
        {
            const WeaponModeType* mode = GetWeaponMode(selected);
            const MagazineSlot& s = GetMagazineSlot(selected);
            if (mode && mode->_ammo && s._magazine && s._magazine->_type)
            {
                kind = s._magazine->_type->_initSpeed >= 1300                          ? 'b'
                       : mode->_ammo->indirectHit >= 0.5f * mode->_ammo->hit ? 'O'
                                                                            : 'K';
            }
        }
        const char letter[2] = {kind, 0};
        label(wx - 9.0f * sm, wy, letter, lit, 2.2f);
        char text[8];
        if (_fcLasedAt < 0 || _fcNoReturn)
        {
            snprintf(text, sizeof(text), "----");
        }
        else
        {
            snprintf(text, sizeof(text), "%04d", static_cast<int>(std::lround(_fcRange)));
        }
        label(wx + 1.0f * sm, wy, text, lit, 2.2f);
        const int returns = _fcLasedAt < 0 || _fcNoReturn ? 0 : 1;
        for (int k = 0; k < 3; k++)
        {
            const float x = wx - 2.0f * sm + k * 3.0f * sm, y = wy + 3.4f * sm, r = 0.6f * sm;
            const PackedColor c = k < returns ? lit : PackedColor(Color(0.3f, 0.1f, 0.05f, 1));
            for (int i = 0; i < 8; i++)
            {
                const float a0 = 6.2831853f * i / 8, a1 = 6.2831853f * (i + 1) / 8;
                line(x + std::cos(a0) * r, y + std::sin(a0) * r, x + std::cos(a1) * r, y + std::sin(a1) * r, c);
            }
        }
        // the gun loaded: its lamp; the commander laying the gun: his
        bool ready = false;
        if (selected < NMagazineSlots())
        {
            const MagazineSlot& s = GetMagazineSlot(selected);
            ready = s._magazine && s._magazine->_ammo > 0 && s._magazine->_reloadMagazine <= 0 && s._magazine->_reload <= 0;
        }
        const PackedColor off(Color(0.25f, 0.06f, 0.03f, 1));
        for (float d = 0; d < 1.0f * sm; d += 1.0f)
        {
            line(wx - 16.0f * sm, wy + d, wx - 14.0f * sm, wy + d, ready ? lit : off);
            line(wx + 14.0f * sm, wy + d, wx + 16.0f * sm, wy + d, off);
        }
    }
}

// The BRDM-2's (and BTR's) 1PZ-2 sight (fireControl=5): a vertical line the
// sight's height, a horizontal line its width, crossing at the aiming point;
// the range scales of both guns (the KPVT's on the left, the PKT's on the
// right, in hundreds of metres to 2 km) drawn where the line lies across them
// for the range set (Page Up, Page Down: the line set to a range, both guns
// shooting to it as their scales say); the deflection scale along the line
// (every 5 mils, numbered every 10); at the wide setting (1.2x) the
// anti-aircraft rings and the 500 m bar above them. Black, lit green at night.
void Transport::DrawPZ2Sight(float w, float h, float mil, float perRad)
{
    const bool lit = GEngine->GetThermal() != 0 || GEngine->GetNightVision();
    const PackedColor ink(lit ? Color(0.35f, 1.0f, 0.35f, 1) : Color(0.02f, 0.02f, 0.02f, 1));
    const float cx = w * 0.5f, cy = h * 0.5f;
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink);
    };
    auto thick = [&](float x0, float y0, float x1, float y1)
    {
        line(x0, y0, x1, y1);
        const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
        line(x0 + (flat ? 0 : 1), y0 + (flat ? 1 : 0), x1 + (flat ? 0 : 1), y1 + (flat ? 1 : 0));
    };
    // the cross: the vertical line and the horizontal one, the sight's height and width
    thick(cx, 0, cx, h);
    thick(0, cy, w, cy);
    // the deflection scale along the line
    for (int m = -40; m <= 40; m += 5)
    {
        if (m == 0)
        {
            continue;
        }
        const float x = cx + m * mil, t = (m % 10 == 0 ? 4.0f : 2.5f) * mil;
        line(x, cy - t, x, cy);
        if (m % 20 == 0)
        {
            char label[4];
            snprintf(label, sizeof(label), "%d", std::abs(m) / 10);
            const float lh = 2.2f * mil, lw = lh * 0.55f;
            DrawLabel(x - lw * 0.5f, cy - t - lh - 1.0f * mil, lw, lh, label, ink);
        }
    }
    // the range scales: each gun's angle above the line for its range, the
    // selected one's set range on the line
    auto superelevation = [&](int slot, float range)
    {
        if (slot < 0 || slot >= NMagazineSlots())
        {
            return 0.0f;
        }
        const MagazineSlot& s = GetMagazineSlot(slot);
        float speed = 900, drag = 0.0005f;
        if (s._magazine && s._magazine->_type)
        {
            speed = s._magazine->_type->_initSpeed;
            if (const ParamEntry* friction = s._magazine->_type->_parClass->FindEntry("bulletAirFriction"))
            {
                drag = -static_cast<float>(*friction);
            }
        }
        const float t = FlightTime(range, speed, drag);
        return std::atan2(0.5f * G_CONST * t * t, std::max(range, 1.0f));
    };
    int kpvt = -1, pkt = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const MagazineSlot& s = GetMagazineSlot(i);
        const float speed = s._magazine && s._magazine->_type ? s._magazine->_type->_initSpeed : 0;
        const WeaponModeType* mode = GetWeaponMode(i);
        if (!mode || !mode->_ammo || mode->_ammo->_simulation != AmmoShotBullet)
        {
            continue;
        }
        const bool heavy = mode->_ammo->hit >= 20 || (s._weapon && strstr(static_cast<const char*>(s._weapon->GetName()), "KPV"));
        (heavy ? kpvt : pkt) = (heavy ? kpvt : pkt) < 0 ? i : (heavy ? kpvt : pkt);
        (void)speed;
    }
    const int selected = std::max(SelectedWeapon(), 0);
    const float set = SightRangeFor(selected < NMagazineSlots() ? GetMagazineSlot(selected)._weapon : nullptr);
    const float setAngle = superelevation(selected, set);
    const struct
    {
        int slot;
        float x;
        char letter;
    } scales[] = {{kpvt, -26.0f, 'K'}, {pkt, 26.0f, 'P'}};
    for (const auto& sc : scales)
    {
        if (sc.slot < 0)
        {
            continue;
        }
        const float x = cx + sc.x * mil;
        const float lh = 2.0f * mil, lw = lh * 0.55f;
        float top = cy, bottom = cy;
        for (int r = 0; r <= 20; r++)
        {
            // (the range r lies on the line when the line is set to it: the
            // farther, the lower the scale)
            const float y = cy + (superelevation(sc.slot, std::max(r * 100.0f, 1.0f)) - setAngle) * perRad;
            top = std::min(top, y), bottom = std::max(bottom, y);
            const float t = (r % 2 == 0 ? 3.0f : 1.5f) * mil;
            line(x - (sc.x < 0 ? t : 0), y, x + (sc.x < 0 ? 0 : t), y);
            if (r % 2 == 0 && r > 0)
            {
                char label[4];
                snprintf(label, sizeof(label), "%d", r);
                const float width = static_cast<float>(strlen(label)) * lw * 1.4f;
                const float lx = sc.x < 0 ? x - t - width - 0.8f * mil : x + t + 0.8f * mil;
                DrawLabel(lx, y - lh * 0.5f, lw, lh, label, ink);
            }
        }
        line(x, top, x, bottom);
        // (whose scale: K, P, under it)
        char letter[2] = {sc.letter, 0};
        DrawLabel(x - lw * 0.5f, bottom + 1.5f * mil, lw, lh, letter, ink);
    }
    // the wide setting: the anti-aircraft rings, the KPVT's 500 m bar above
    // the deflection scale
    const Camera& cam = *GScene->GetCamera();
    if (cam.Left() > 0.35f)
    {
        for (const float r : {80.0f, 160.0f})
        {
            const int n = 72;
            for (int i = 0; i < n; i++)
            {
                const float a0 = 6.2831853f * i / n, a1 = 6.2831853f * (i + 1) / n;
                line(cx + std::cos(a0) * r * mil, cy + std::sin(a0) * r * mil, cx + std::cos(a1) * r * mil,
                     cy + std::sin(a1) * r * mil);
            }
        }
        const float bar = cy - (superelevation(kpvt >= 0 ? kpvt : selected, 500) - setAngle) * perRad;
        thick(cx - 6 * mil, std::min(bar, cy - 8 * mil), cx + 6 * mil, std::min(bar, cy - 8 * mil));
        const float lh = 2.0f * mil, lw = lh * 0.55f;
        DrawLabel(cx + 7 * mil, std::min(bar, cy - 8 * mil) - lh * 0.5f, lw, lh, "5", ink);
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
        // (locked and tracked, the Shilka's: the gun led by the tracker itself, the
        // reticle on the target)
        if (best && !_sightTrack && selected < NMagazineSlots() && FireControlRate(FireControlRateTime, yawRate, pitchRate))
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
    // (only within the sight's round field: a lead past its edge not drawn there)
    const float field = h * 0.465f;
    auto inField = [&](float x, float y) { return std::hypot(x - w * 0.5f, y - h * 0.5f) <= field; };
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
                if (!inField(cx + std::cos(a0) * rr, cy + std::sin(a0) * rr) ||
                    !inField(cx + std::cos(a1) * rr, cy + std::sin(a1) * rr))
                {
                    continue;
                }
                GEngine->DrawLine(Line2DPixel(cx + std::cos(a0) * rr, cy + std::sin(a0) * rr, cx + std::cos(a1) * rr,
                                              cy + std::sin(a1) * rr),
                                  amber, amber);
            }
        }
    }
    if (inField(cx, cy))
    {
        GEngine->DrawLine(Line2DPixel(cx - 1.5f, cy, cx + 1.5f, cy), amber, amber);
    GEngine->DrawLine(Line2DPixel(cx, cy - 1.5f, cx, cy + 1.5f), amber, amber);
    }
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

// A mortar's sight (fire control 10; the M64A1's, the MPM-44M's), looking
// level as the tube is laid: its crosshair, the deflection scale along it, the
// range set (the wheel, 50 m a step), the tube's elevation and bearing in mils
// and the round loaded.
void Transport::DrawMortarSight(float w, float h, float perRad)
{
    const float sm = perRad * 6.2831853f / 6400.0f;
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * 0.45f;
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
    }
    const bool dusk = GScene && GScene->MainLight() && GScene->MainLight()->NightEffect() > 0.3f;
    const PackedColor ink(dusk ? Color(0.95f, 0.5f, 0.2f, 1) : Color(0.03f, 0.03f, 0.03f, 1));
    auto line = [&](float x0, float y0, float x1, float y1) { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink); };
    // the crosshair, broken about its middle; the deflection marks every 10 mils
    line(cx - R, cy, cx - 4 * sm, cy);
    line(cx + 4 * sm, cy, cx + R, cy);
    line(cx, cy - R, cx, cy - 4 * sm);
    line(cx, cy + 4 * sm, cx, cy + R);
    for (int m = -100; m <= 100; m += 10)
    {
        if (m == 0)
        {
            continue;
        }
        const float tall = (m % 50 == 0 ? 3.0f : 1.5f) * sm;
        line(cx + m * sm, cy - tall, cx + m * sm, cy + tall);
    }
    // the settings
    const int slot = SelectedWeapon();
    const Vector3 bore = GetWeaponDirection(std::max(slot, 0));
    const float elev = std::asin(std::clamp(bore.Y(), -1.0f, 1.0f)) * 6400.0f / 6.2831853f;
    float bearing = std::atan2(bore.X(), bore.Z()) * 6400.0f / 6.2831853f;
    bearing = bearing < 0 ? bearing + 6400 : bearing;
    const Magazine* magazine =
        slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
    char text[96];
    snprintf(text, sizeof(text), "RANGE %4.0f M   CHG %d   ELEV %4.0f   AZ %4.0f", _fcRange > 0 ? _fcRange : 500.0f,
             std::max(MortarCharge(), 0), elev, bearing);
    const float lh = 1.8f * sm, lw = lh * 0.55f;
    const float width = static_cast<float>(strlen(text)) * lw * 1.45f;
    DrawLabel(cx - width * 0.5f, cy + R * 0.72f, lw, lh, text, ink);
    // the time of flight; the last round's splash counted down
    {
        const float tof = MortarFlightTime(), splash = MortarSplashIn();
        if (splash > -3 && splash <= 5 * 60)
        {
            snprintf(text, sizeof(text), splash > 0 ? "SHOT OUT  SPLASH IN %.0f" : "SPLASH", splash);
        }
        else
        {
            snprintf(text, sizeof(text), "TIME OF FLIGHT %.0f S", std::max(tof, 0.0f));
        }
        const float wd = static_cast<float>(strlen(text)) * lw * 1.45f;
        DrawLabel(cx - wd * 0.5f, cy - R * 0.8f, lw, lh, text, ink);
    }
    if (magazine && magazine->_type)
    {
        snprintf(text, sizeof(text), "%s  %d", static_cast<const char*>(magazine->_type->GetDisplayName()),
                 magazine->_ammo);
        const float wd = static_cast<float>(strlen(text)) * lw * 1.45f;
        DrawLabel(cx - wd * 0.5f, cy + R * 0.72f + lh * 1.8f, lw, lh, text, ink);
    }
}

// A howitzer's direct-fire telescope (the M198's M138, the D-30's OP4M-45):
// looking along the tube, its crosshair laid on the target; the deflection
// marks every 5 mils either way for the lead, the range set on its scale
// (the tube raised by it, the full charge) and the round loaded.
void Transport::DrawHowitzerTelescope(float w, float h, float perRad)
{
    const float sm = perRad * 6.2831853f / 6400.0f;
    const float cx = w * 0.5f, cy = h * 0.5f, R = h * 0.42f;
    {
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
    }
    const bool dusk = GScene && GScene->MainLight() && GScene->MainLight()->NightEffect() > 0.3f;
    const PackedColor ink(dusk ? Color(0.95f, 0.5f, 0.2f, 1) : Color(0.03f, 0.03f, 0.03f, 1));
    auto line = [&](float x0, float y0, float x1, float y1) { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink); };
    // the crosshair: the horizontal hair whole, the vertical one up from below
    // to the aiming point and down from above to a gap over it
    line(cx - R, cy, cx + R, cy);
    line(cx, cy, cx, cy + R);
    line(cx, cy - R, cx, cy - 12 * sm);
    for (int m = -50; m <= 50; m += 5)
    {
        if (m == 0)
        {
            continue;
        }
        const float tall = (m % 10 == 0 ? 2.0f : 1.0f) * sm;
        line(cx + m * sm, cy - tall, cx + m * sm, cy);
    }
    // the settings
    const int slot = SelectedWeapon();
    const Magazine* magazine =
        slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
    char text[96];
    snprintf(text, sizeof(text), "DIRECT FIRE   RANGE %4.0f M", _fcDirectRange);
    const float lh = 1.8f * sm, lw = lh * 0.55f;
    float width = static_cast<float>(strlen(text)) * lw * 1.45f;
    DrawLabel(cx - width * 0.5f, cy + R * 0.72f, lw, lh, text, ink);
    if (magazine && magazine->_type)
    {
        snprintf(text, sizeof(text), "%s  %d", static_cast<const char*>(magazine->_type->GetDisplayName()),
                 magazine->_ammo);
        width = static_cast<float>(strlen(text)) * lw * 1.45f;
        DrawLabel(cx - width * 0.5f, cy + R * 0.72f + lh * 1.8f, lw, lh, text, ink);
    }
}

// The commander's machine gun's collimator (the NSVT's K10-T): an orange dot
// and the rings a crossing aircraft is led by (the inner for a slow one, the
// outer a fast), seen against the sky.
void Transport::DrawCollimatorSight(float w, float h, float perRad)
{
    const float sm = perRad * 6.2831853f / 6400.0f;
    const float cx = w * 0.5f, cy = h * 0.5f;
    // (its round glass: the view through it, the housing dark about it)
    {
        const float R = h * 0.48f;
        GEngine->ApplySightLens(cx / h, 0.5f, R / h, 0.03f, 0.001f, -1.0f);
        const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const PackedColor black(Color(0, 0, 0, 1));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
        GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
        const float band = 3;
        for (float y = cy - R; y < cy + R; y += band)
        {
            const float dy = std::fabs(y + band * 0.5f - cy);
            const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
            GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
        }
    }
    const PackedColor ink(Color(1.0f, 0.55f, 0.15f, 0.9f));
    auto line = [&](float x0, float y0, float x1, float y1) { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink); };
    line(cx - 1.2f * sm, cy, cx + 1.2f * sm, cy);
    line(cx, cy - 1.2f * sm, cx, cy + 1.2f * sm);
    for (const float r : {35.0f, 70.0f})
    {
        const int n = 48;
        for (int k = 0; k < n; k++)
        {
            const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
            line(cx + std::cos(a0) * r * sm, cy + std::sin(a0) * r * sm, cx + std::cos(a1) * r * sm,
                 cy + std::sin(a1) * r * sm);
        }
    }
}

// The M60A3 commander's M36E1 periscope, laid with his M85, its daylight
// window: the 8x optic's field as a red ring in the unity window, and the
// stadia: a vertical range scale right of the aiming cross, in hundreds of
// metres, each mark where the .50's drop at that range puts it (the mark
// laid on the target, the gun is elevated for it). No rangefinder, no
// computer: the range by eye, the fire walked on by the tracers.
void Transport::DrawM36E1Sight(float w, float h, float perRad)
{
    const float cx = w * 0.5f, cy = h * 0.5f, mil = perRad * 6.2831853f / 6400.0f;
    const PackedColor ink(Color(0.1f, 0.1f, 0.08f, 0.9f));
    const PackedColor red(Color(0.9f, 0.15f, 0.1f, 0.8f));
    auto line = [&](float x0, float y0, float x1, float y1, PackedColor c)
    { GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), c, c); };
    // (in the unity window, wide: the 8x optic's field, about 7.5 degrees, its
    // ring, and the aiming cross; through the 8x optic the stadia)
    const bool unity = perRad < h * 0.5f / 0.3f;
    if (unity)
    {
        const float r = 0.0654f * perRad;
        const int n = 64;
        for (int k = 0; k < n; k++)
        {
            const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
            line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r, red);
        }
    }
    // the aiming cross, open in the middle
    if (unity)
    {
        line(cx - 30 * mil, cy, cx - 5 * mil, cy, ink);
        line(cx + 5 * mil, cy, cx + 30 * mil, cy, ink);
        line(cx, cy - 30 * mil, cx, cy - 5 * mil, ink);
        line(cx, cy + 5 * mil, cx, cy + 30 * mil, ink);
        return;
    }
    line(cx - 12 * mil, cy, cx - 2 * mil, cy, ink);
    line(cx + 2 * mil, cy, cx + 12 * mil, cy, ink);
    line(cx, cy - 12 * mil, cx, cy - 2 * mil, ink);
    // the range scale: the rounds' drop at each range (the gun's ammunition:
    // its speed, the bullets' air friction, flown out)
    float speed = 890;
    const int slot = CommanderGunSlot();
    if (slot >= 0 && GetMagazineSlot(slot)._magazine && GetMagazineSlot(slot)._magazine->_type)
    {
        speed = std::max(100.0f, GetMagazineSlot(slot)._magazine->_type->_initSpeed);
    }
    float drop[20] = {};
    {
        float x = 0, y = 0, vx = speed, vy = 0;
        const float dt = 0.002f, friction = -0.0005f;
        int next = 1;
        while (next < 20 && x < 2000 && vx > 1)
        {
            const float v = std::sqrt(vx * vx + vy * vy);
            vx += vx * v * friction * dt, vy += (vy * v * friction - 9.81f) * dt;
            x += vx * dt, y += vy * dt;
            if (x >= next * 100.0f)
            {
                drop[next++] = -y / x;
            }
        }
    }
    const float sx = cx + 4 * mil;
    const float th = std::clamp(3.2f * mil, 7.0f, 14.0f);
    float lastTick = cy, lastLabel = -1e9f;
    line(sx, cy, sx, cy + drop[18] * perRad, ink);
    char text[8];
    for (int r = 2; r <= 18; r += 2)
    {
        const float y = cy + drop[r] * perRad;
        if (y - lastTick < 2.5f && r > 2)
        {
            continue; // (crowded: the near ones close together)
        }
        lastTick = y;
        line(sx, y, sx + 3 * mil, y, ink);
        // (its number where there is room for it: every other, or fewer, near)
        if (y - lastLabel >= th * 1.3f)
        {
            lastLabel = y;
            std::snprintf(text, sizeof(text), "%d", r);
            DrawLabel(sx + 4 * mil, y - th * 0.5f, th * 0.55f, th, text, ink);
        }
    }
    // the deflection marks: 5-mil leads either side, on the horizontal
    for (int k = 1; k <= 4; k++)
    {
        line(cx - 2 * mil - k * 5 * mil, cy - 1.5f * mil, cx - 2 * mil - k * 5 * mil, cy + 1.5f * mil, ink);
    }
    (void)w;
}

// The ground (or the sea) along `dir` from `from`, within 8 km (false: none).
static bool SightGround(Vector3Par from, Vector3Par dir, Vector3& at)
{
    if (!GLandscape)
    {
        return false;
    }
    const float t = GLandscape->IntersectWithGroundOrSea(&at, from, dir.Normalized(), 0, 8000);
    return t <= 8000;
}

void Transport::ToggleSightTrack()
{
    if (_sightTrack)
    {
        ReleaseSight("Sight free");
        return;
    }
    StartSightTrack(false);
}

void Transport::ReleaseSight(const char* why)
{
    _sightTrack = false;
    _sightTarget = nullptr;
    // (a missile the aircraft's sight guides, the Su-25's: its target lost with
    // the lock, flying on unguided; config missileNeedsLock, Yev 11-24)
    if (const ParamEntry* needs = Type()->_par->FindEntry("missileNeedsLock"); needs && static_cast<int>(*needs))
    {
        if (Missile* missile = dyn_cast<Missile>(_guidedShot.GetLink()))
        {
            missile->LoseTarget();
        }
    }
    if (why)
    {
        GlobalShowMessage(2000, why);
    }
}

// L: the vehicle nearest the sight's centre within its box (SightLockAt's cone)
// of those its crew know of, held; none: the ground there, held
bool Transport::SightLockAt(Vector3Par eye, Vector3Par dir)
{
    const Vector3 look = dir.Normalized();
    if (std::getenv("GPDBG_LOCK"))
    {
        LOG_INFO(AI, "GPDBG lock eye {:.1f} {:.1f} {:.1f} look {:.3f} {:.3f} {:.3f} nose {:.3f} {:.3f} {:.3f}", eye.X(), eye.Y(),
                 eye.Z(), look.X(), look.Y(), look.Z(), Direction().X(), Direction().Y(), Direction().Z());
    }
    AIUnit* who = GunnerUnit() ? GunnerUnit() : PilotUnit();
    AIGroup* group = who ? who->GetGroup() : nullptr;
    EntityAI* best = nullptr;
    // (the Ka-50's Shkval, laid by the whole aircraft: a wider box)
    const float cone = Type()->_par->FindEntry("pilotSightLock") ? 2.5f : EffectTuning::SightLockCone;
    float bestCos = std::cos(cone * 0.0174533f);
    // (the gun selected: men too, tracked as they move, not the ground where
    // they stood; Yev 11-26, the AH-64's gun lock on infantry was off them)
    bool gun = false;
    if (const int w = SelectedWeapon(); w >= 0 && w < NMagazineSlots())
    {
        const WeaponModeType* mode = GetWeaponMode(w);
        gun = mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotBullet;
    }
    // (the Mi-24's sight, fire control 12: it holds its point on the ground
    // against the helicopter's own movement, and tracks nothing that moves;
    // Yev 12-02)
    const bool pointOnly = Type()->_fireControl == 12 && !Type()->_par->FindEntry("pilotSightLock"); // (not the Ka-50's Shkval)
    if (group && !pointOnly)
    {
        const TargetList& targets = group->GetTargetList();
        for (int i = 0; i < targets.Size(); i++)
        {
            const Target* t = targets[i];
            EntityAI* it = t && t->idExact ? t->idExact.GetLink() : nullptr;
            if (!it || it == this || t->destroyed || it->IsDammageDestroyed() || (dyn_cast<Person>(it) && !gun))
            {
                continue;
            }
            const Vector3 to = it->AimingPosition() - eye;
            const float d = to.Size();
            if (d < 20 || d > 8000)
            {
                continue;
            }
            const float c = to.DotProduct(look) / d;
            if (std::getenv("GPDBG_LOCK"))
            {
                LOG_INFO(AI, "GPDBG lock candidate {} at {:.0f} m, {:.2f} deg off", (const char*)it->GetType()->GetName(), d,
                         std::acos(std::clamp(c, -1.0f, 1.0f)) * 57.29578f);
            }
            if (c > bestCos)
            {
                bestCos = c;
                best = it;
            }
        }
    }
    // (a seeker's own lock, the A-10's Maverick: any vehicle it sees near its
    // line, known or not; the ground between not in the way)
    if (!best && Type()->_par->FindEntry("pilotSightLockView") && GLandscape)
    {
        for (int i = 0; i < GWorld->NVehicles(); i++)
        {
            EntityAI* it = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
            if (!it || it == this || it->IsDammageDestroyed() || dyn_cast<Person>(it))
            {
                continue;
            }
            const Vector3 to = it->AimingPosition() - eye;
            const float d = to.Size();
            if (d < 50 || d > 8000)
            {
                continue;
            }
            const float c = to.DotProduct(look) / d;
            if (c <= bestCos)
            {
                continue;
            }
            Vector3 ground;
            if (GLandscape->IntersectWithGroundOrSea(&ground, eye, to / d, 0, d - 5) < d - 5)
            {
                continue; // (behind a hill)
            }
            bestCos = c;
            best = it;
        }
    }
    if (best)
    {
        if (std::getenv("GPDBG_LOCK"))
        {
            LOG_INFO(AI, "GPDBG lock target {:.1f} {:.1f} {:.1f}", best->Position().X(), best->Position().Y(), best->Position().Z());
        }
        _sightTarget = best;
        _sightTrack = true;
        _sightTrackPoint = best->AimingPosition();
        _sightTrackDir = VZero;
        _seekerRefSet = false; // (the seeker back to its rest, the same spot each time)
        GlobalShowMessage(2000, "Target tracked");
        return true;
    }
    Vector3 at;
    if (!SightGround(eye, look, at))
    {
        GlobalShowMessage(2000, "Sight: no ground to hold");
        return false;
    }
    _sightTarget = nullptr;
    _sightTrack = true;
    _sightTrackPoint = at;
    _sightTrackDir = VZero;
    _seekerRefSet = false; // (the seeker back to its rest, the same spot each time)
    GlobalShowMessage(2000, "Sight stabilized on the ground");
    return true;
}

// the point held, for the cockpit screen's camera; out of the sight's limits
// (config sightLimits[]: degrees left and right, up, down) let go
bool Transport::UpdateSightPoint(Vector3Par eye, Vector3& at)
{
    if (!_sightTrack)
    {
        return false;
    }
    if (_sightTarget)
    {
        if (_sightTarget->IsDammageDestroyed())
        {
            _sightTarget = nullptr; // (held where it was)
        }
        else
        {
            _sightTrackPoint = _sightTarget->AimingPosition();
        }
    }
    const Vector3 to = _sightTrackPoint - eye;
    if (to.SquareSize() < 1)
    {
        return false;
    }
    if (const ParamEntry* limits = Type()->_par->FindEntry("sightLimits"); limits && limits->GetSize() >= 3)
    {
        const Vector3 m = DirectionWorldToModel(to);
        const float az = std::atan2(m.X(), m.Z()) * 57.29578f;
        const float el = std::atan2(m.Y(), std::sqrt(m.X() * m.X() + m.Z() * m.Z())) * 57.29578f;
        if (std::fabs(az) > static_cast<float>((*limits)[0]) || el > static_cast<float>((*limits)[1]) ||
            el < -static_cast<float>((*limits)[2]))
        {
            ReleaseSight("Track lost: out of the sight's limits");
            return false;
        }
    }
    at = _sightTrackPoint;
    return true;
}

// the V-80's pilot's lights key: the Shkval locked on what is in its box ahead
// (along the screen's camera), or let go
bool Transport::PilotSightLock()
{
    const ParamEntry* lock = Type()->_par->FindEntry("pilotSightLock");
    if (!lock || static_cast<int>(*lock) == 0)
    {
        return false;
    }
    if (_sightTrack)
    {
        ReleaseSight("Sight free");
        return true;
    }
    // (along what he aims at: his view's line from his eye, in his sight or
    // through the head-up display; not the Shkval's resting line, below it)
    if (GScene && GScene->GetCamera() && GWorld->CameraOn() == this && GWorld->FocusOn() &&
        GWorld->FocusOn()->GetPerson() == _driver)
    {
        const Camera& cam = *GScene->GetCamera();
        // (in his sight its middle; through the head-up display its datum, the boresight;
        // pilotSightLockView: where he looks, the A-10's Maverick)
        Vector3 dir = GWorld->GetCameraType() == CamGunner ? cam.Direction() : Direction();
        // (pilotSightLockView, the A-10's Maverick: SeekerDirection)
        if (Vector3 seeker; GWorld->GetCameraType() == CamInternal && SeekerDirection(seeker))
        {
            dir = seeker;
        }
        SightLockAt(cam.Position(), dir.Normalized());
        return true;
    }
    Vector3 eye = Position();
    if (const ParamEntry* at = Type()->_par->FindEntry("pipEye"); at && at->GetSize() >= 3)
    {
        eye = PositionModelToWorld(Vector3((*at)[0], (*at)[1], (*at)[2]));
    }
    SightLockAt(eye, (Direction() - VUp * 0.12f).Normalized());
    return true;
}

float Transport::PipZoom() const
{
    // (or the TADS's gunner on a locked target: TadsLocked)
    if (!_sightTrack && !TadsLocked())
    {
        return 1;
    }
    const ParamEntry* zoom = Type()->_par->FindEntry("pipZoomLocked");
    return zoom ? std::max(1.0f, static_cast<float>(*zoom)) : 3.0f;
}

bool Transport::StartSightTrack(bool quiet)
{
    if (!GScene || !GScene->GetCamera())
    {
        return false;
    }
    const Camera& cam = *GScene->GetCamera();
    Vector3 at;
    if (!SightGround(cam.Position(), cam.Direction(), at))
    {
        if (!quiet)
        {
            GlobalShowMessage(2000, "Sight: no ground to hold");
        }
        return false;
    }
    _sightTrack = true;
    _sightTrackPoint = at;
    _sightTrackDir = VZero;
    _seekerRefSet = false; // (the seeker back to its rest, the same spot each time)
    if (!quiet)
    {
        GlobalShowMessage(2000, "Sight stabilized on the ground");
    }
    return true;
}

// The Mi-24's missiles: its player gunner's launched only with the Raduga's ПУСК lit
bool Transport::LaunchAuthorized(int weapon) const
{
    if (Type()->_fireControl != 12 || !GunnerUnit() || !GunnerUnit()->IsAnyPlayer())
    {
        return true;
    }
    const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
    if (!mode || !mode->_ammo || mode->_ammo->_simulation != AmmoShotMissile || !mode->_ammo->manualControl)
    {
        return true;
    }
    return _gunnerLaunch;
}

void Transport::UpdateGunnerSight(bool inSight)
{
    bool launch = false;
    if (inSight && Type()->_fireControl == 12)
    {
        // (its range along its line, all the time: where it looks)
        if (GScene && GScene->GetCamera())
        {
            const Camera& cam = *GScene->GetCamera();
            Vector3 hit;
            _raduRange = SightGround(cam.Position(), cam.Direction(), hit) ? cam.Position().Distance(hit) : -1;
        }
        const int weapon = SelectedWeapon();
        const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        Vector3 aimed = _sightTrackPoint;
        if (!_sightTrack && GScene && GScene->GetCamera() && _raduRange > 0)
        {
            aimed = GScene->GetCamera()->Position() + GScene->GetCamera()->Direction() * _raduRange;
        }
        if ((_sightTrack || _raduRange > 0) && ammo && ammo->_simulation == AmmoShotMissile)
        {
            const Vector3 to = aimed - Position();
            const Vector3 ahead = Direction();
            float off = std::atan2(to.X(), to.Z()) - std::atan2(ahead.X(), ahead.Z());
            while (off > 3.1415927f)
            {
                off -= 6.2831853f;
            }
            while (off < -3.1415927f)
            {
                off += 6.2831853f;
            }
            const float reach = ammo->maxControlRange > 0 ? ammo->maxControlRange : 5000.0f;
            launch = std::fabs(off) < EffectTuning::GunnerLaunchCone * 0.0174533f && to.Size() < reach;
        }
    }
    _gunnerLaunch = launch;
    if (launch && !_gunnerTone && GSoundScene)
    {
        const ParamEntry* config = Pars.FindEntry("CfgGRBullets");
        const ParamEntry* entry = config ? config->FindEntry("seekerLock") : nullptr;
        if (entry)
        {
            _gunnerTone = GSoundScene->OpenAndPlay2D(GetSoundName(RString(*entry)), EffectTuning::SeekerToneVolume, 1);
        }
    }
    else if (!launch)
    {
        _gunnerTone.Free();
    }
}

bool Transport::TrackSight(Vector3Par eye, Vector3& dir)
{
    if (!_sightTrack)
    {
        return false;
    }
    if (_sightTarget && !_sightTarget->IsDammageDestroyed())
    {
        const Vector3 to = _sightTarget->AimingPosition() - eye;
        if (to.SquareSize() > 1)
        {
            _sightTrackPoint = _sightTarget->AimingPosition();
            dir = to.Normalized();
            _sightTrackDir = dir;
            return true;
        }
    }
    // (his own move since: the point carried to where he now aims)
    if (_sightTrackDir.SquareSize() > 0.5f && dir.Normalized().Distance2(_sightTrackDir) > Square(0.0004f))
    {
        Vector3 at;
        if (SightGround(eye, dir, at))
        {
            _sightTrackPoint = at;
        }
    }
    const Vector3 to = _sightTrackPoint - eye;
    if (to.SquareSize() < 1)
    {
        return false;
    }
    dir = to.Normalized();
    _sightTrackDir = dir;
    return true;
}

// An attack helicopter's gunner's sight: the AH-64's TADS (fire control 11: a
// broken crosshair with its gates, white, green through the FLIR; the range
// lased), the Mi-24's Raduga-Sh (12: the missile's cross in its circle, the
// stadia, black), the AH-1's TSU (13: its ring and pipper, the cross, orange);
// "STAB" while the sight is held on the ground (F).
void Transport::DrawHeliGunnerSight(float w, float h, float perRad)
{
    const int kind = Type()->_fireControl;
    const float sm = perRad * 6.2831853f / 6400.0f;
    const float cx = w * 0.5f, cy = h * 0.5f;
    const bool thermal = GEngine->GetThermal() != 0;
    const PackedColor ink(kind == 11 ? (thermal ? Color(0.45f, 1.0f, 0.4f, 1) : Color(0.95f, 0.95f, 0.95f, 1))
                          : kind == 12 ? Color(0.05f, 0.05f, 0.05f, 1)
                                       : Color(1.0f, 0.5f, 0.12f, 1));
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink);
        for (float d = _pipThick ? 1.0f : 9.0f; d <= 1.0f; d += 2.0f)
        {
            GEngine->DrawLine(Line2DPixel(x0 + d, y0 + d, x1 + d, y1 + d), ink, ink);
            GEngine->DrawLine(Line2DPixel(x0 - d, y0 - d, x1 - d, y1 - d), ink, ink);
        }
    };
    auto ring = [&](float r)
    {
        const int n = 48;
        for (int k = 0; k < n; k++)
        {
            const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
            line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r);
        }
    };
    auto text = [&](float x, float y, const char* t)
    {
        const float lh = std::max(1.8f * sm, h * 0.022f), lw = lh * 0.55f;
        DrawLabel(x, y, lw, lh, t, ink);
    };
    const float span = h * 0.45f;
    char tsuText[16];
    {
        const int sw = SelectedWeapon();
        const WeaponModeType* sm2 = sw >= 0 && sw < NMagazineSlots() ? GetWeaponMode(sw) : nullptr;
        const bool gunSel = sm2 && sm2->_ammo && sm2->_ammo->_simulation == AmmoShotBullet && !(Type()->_par->FindEntry("fixedGun") && static_cast<int>(*Type()->_par->FindEntry("fixedGun")) != 0);
        // (a monocular's round field: the AH-1's always, the Mi-24's but with the
        // gun's collimator; not on a cockpit screen's picture)
        if (!_pipThick && (kind == 13 || (kind == 12 && !gunSel)))
        {
            const float R = h * 0.47f;
            GEngine->ApplySightLens(cx / h, 0.5f, R / h, 0.04f, 0.0015f, -1.0f);
            const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
            const PackedColor black(Color(0, 0, 0, 1));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, 0, w, cy - R));
            GEngine->Draw2D(mip, black, Rect2DAbs(0, cy + R, w, h - cy - R));
            const float band = 3;
            for (float y = cy - R; y < cy + R; y += band)
            {
                const float dy = std::fabs(y + band * 0.5f - cy);
                const float half = std::sqrt(std::max(R * R - dy * dy, 0.0f));
                GEngine->Draw2D(mip, black, Rect2DAbs(0, y, cx - half, band));
                GEngine->Draw2D(mip, black, Rect2DAbs(cx + half, y, w - cx - half, band));
            }
        }
    }
    if (kind == 11)
    {
        const float gap = 6 * sm;
        line(cx - span, cy, cx - gap, cy);
        line(cx + gap, cy, cx + span, cy);
        line(cx, cy - span, cx, cy - gap);
        line(cx, cy + gap, cx, cy + span);
        // the gates: four corners about the middle
        const float g = 14 * sm, l = 5 * sm;
        for (const float sx : {-1.0f, 1.0f})
        {
            for (const float sy : {-1.0f, 1.0f})
            {
                line(cx + sx * g, cy + sy * g, cx + sx * (g - l), cy + sy * g);
                line(cx + sx * g, cy + sy * g, cx + sx * g, cy + sy * (g - l));
            }
        }
    }
    else if (kind == 12)
    {
        // the Mi-24V's 9S475 Raduga-Sh (Soviet mils, 6000 a turn), as the manual
        // draws it: the open pipper (0.5 mil across, its strokes out from it), the
        // crosses on the axes at 5, 10 and 13 mils, the short tick from 2 to 2.5
        // mils left; above left the stadia line with its marks: "10" 2.5 mils
        // over it (a 2.5 m target at 1,000 m between them), "50" 0.5 mil (at
        // 5,000 m). With the gun selected, the KPS-53AV collimator instead: its
        // amber dashed ring, the aiming ring, the hairs from the dot.
        const float m = perRad * 6.2831853f / 6000.0f;
        const int weapon = SelectedWeapon();
        const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
        // (the Mi-24P's gunner has no gun of his own: never its collimator)
        const bool gunSight = mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotBullet && !(Type()->_par->FindEntry("fixedGun") && static_cast<int>(*Type()->_par->FindEntry("fixedGun")) != 0);
        if (gunSight)
        {
            const PackedColor amber(Color(1.0f, 0.62f, 0.15f, 1));
            auto aline = [&](float x0, float y0, float x1, float y1)
            {
                GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), amber, amber);
                if (_pipThick)
                {
                    GEngine->DrawLine(Line2DPixel(x0 + 1, y0 + 1, x1 + 1, y1 + 1), amber, amber);
                }
            };
            const float outer = 40 * m, inner = 10 * m;
            for (int k = 0; k < 36; k += 2)
            {
                const float a0 = 6.2831853f * k / 36, a1 = 6.2831853f * (k + 1) / 36;
                aline(cx + std::cos(a0) * outer, cy + std::sin(a0) * outer, cx + std::cos(a1) * outer,
                      cy + std::sin(a1) * outer);
            }
            for (int k = 0; k < 32; k++)
            {
                const float a0 = 6.2831853f * k / 32, a1 = 6.2831853f * (k + 1) / 32;
                aline(cx + std::cos(a0) * inner, cy + std::sin(a0) * inner, cx + std::cos(a1) * inner,
                      cy + std::sin(a1) * inner);
            }
            aline(cx - outer, cy, cx - inner, cy);
            aline(cx + inner, cy, cx + outer, cy);
            aline(cx, cy - outer, cx, cy - inner);
            aline(cx, cy + inner, cx, cy + outer);
            aline(cx - 1, cy, cx + 1, cy);
            aline(cx, cy - 1, cx, cy + 1);
        }
        else
        {
            // the pipper
            const float r = 0.25f * m;
            const int n = 12;
            for (int k = 0; k < n; k++)
            {
                const float a0 = 6.2831853f * k / n, a1 = 6.2831853f * (k + 1) / n;
                line(cx + std::cos(a0) * r, cy + std::sin(a0) * r, cx + std::cos(a1) * r, cy + std::sin(a1) * r);
            }
            for (const float sx : {-1.0f, 1.0f})
            {
                line(cx + sx * 0.6f * m, cy - 0.6f * m, cx + sx * 2.0f * m, cy - 2.0f * m);
                line(cx + sx * 0.6f * m, cy + 0.6f * m, cx + sx * 1.4f * m, cy + 1.4f * m);
            }
            // the crosses on the axes
            const float c = 0.6f * m;
            auto cross = [&](float x, float y)
            {
                line(x - c, y, x + c, y);
                line(x, y - c, x, y + c);
            };
            for (const float d : {5.0f, 10.0f, 13.0f})
            {
                cross(cx - d * m, cy);
                cross(cx + d * m, cy);
                cross(cx, cy - d * m);
                cross(cx, cy + d * m);
            }
            line(cx - 2.5f * m, cy, cx - 2.0f * m, cy);
            line(cx - 2.0f * m, cy - 0.4f * m, cx - 2.0f * m, cy + 0.4f * m);
            // the stadia line and its marks
            const float ly = cy - 7 * m, lx0 = cx - 26 * m, lx1 = cx - 14 * m;
            for (float d = -0.5f; d <= 0.5f; d += 1.0f)
            {
                line(lx0, ly + d, lx1, ly + d);
            }
            auto mark = [&](float x, float above, const char* label)
            {
                const float y = ly - above * m;
                line(x - 0.8f * m, y, x + 0.8f * m, y);
                line(x, y, x, y - 1.6f * m);
                DrawLabel(x + 0.6f * m, y - 2.4f * m, 1.1f * m, 2.0f * m, label, ink);
            };
            mark(lx0 + 1.2f * m, 2.5f, "10");
            mark(lx1 - 1.2f * m, 0.5f, "50");
        }
    }
    else
    {
        // the AH-1's TSU (TM 1-1520-236-10): its round field, thin crosshairs
        // across it with a 0.4 mil gap at the centre (a 54 in square at the
        // TOW's 3,750 m); at LO (2x) a ring round the centre showing the HI
        // field; at HI (13x) the stadia on the horizontal hair, 2 mils apart
        // within 10, then every 10 mils, taller; the laser's range in its box
        // at the bottom; the battle flags G (gun), A (armed), R (rockets, TOW)
        // at the field's edge
        const float field = h * 0.46f;
        const float gap = 0.2f * sm;
        ring(field);
        line(cx - field, cy, cx - gap, cy);
        line(cx + gap, cy, cx + field, cy);
        line(cx, cy - field, cx, cy - gap);
        line(cx, cy + gap, cx, cy + field);
        float hiFov = 0.054f, top = 1;
        if (const ParamEntry* optics = Type()->_par->FindEntry("ViewOptics"))
        {
            if (const ParamEntry* e = optics->FindEntry("minFov"))
            {
                hiFov = *e;
            }
        }
        if (GScene && GScene->GetCamera())
        {
            top = GScene->GetCamera()->Top();
        }
        if (top > hiFov * 1.5f)
        {
            ring(perRad * hiFov); // (LO: the HI field)
        }
        else
        {
            for (int k = 1; k * 2 <= 40; k++)
            {
                const int mils = k * 2;
                if (mils > 10 && mils % 10)
                {
                    continue;
                }
                const float tall = (mils % 10 ? 1.0f : 2.2f) * sm;
                for (const float sx : {-1.0f, 1.0f})
                {
                    const float x = cx + sx * mils * sm;
                    if (std::fabs(x - cx) < field)
                    {
                        line(x, cy - tall, x, cy + tall);
                    }
                }
            }
        }
        // the range box (the laser's: L)
        {
            const float bw = std::max(16.0f * sm, h * 0.14f), bh = std::max(3.2f * sm, h * 0.035f);
            const float bx = cx - bw / 2, by = cy + field * 0.86f - bh;
            line(bx, by, bx + bw, by);
            line(bx, by + bh, bx + bw, by + bh);
            line(bx, by, bx, by + bh);
            line(bx + bw, by, bx + bw, by + bh);
            for (const float side : {-1.0f, 1.0f})
            {
                const float x0 = side < 0 ? bx - bw * 0.35f : bx + bw * 1.05f;
                for (const float f : {0.35f, 0.65f})
                {
                    line(x0, by + bh * f, x0 + bw * 0.3f, by + bh * f);
                }
            }
            if (_fcRange > 0 || _fcNoReturn)
            {
                if (_fcNoReturn)
                {
                    snprintf(tsuText, sizeof(tsuText), "----");
                }
                else
                {
                    snprintf(tsuText, sizeof(tsuText), "%04.0f", std::min(_fcRange, 9995.0f));
                }
                text(cx - bw * 0.3f, by + bh * 0.15f, tsuText);
            }
        }
        // the battle flags: G the gun selected, R the rockets or the TOW, A armed
        // (rounds in what is selected)
        {
            const int weapon = SelectedWeapon();
            const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
            const AmmoType* ammo = mode ? mode->_ammo : nullptr;
            const Magazine* mag = weapon >= 0 && weapon < NMagazineSlots() ? GetMagazineSlot(weapon)._magazine.GetRef()
                                                                            : nullptr;
            const bool gun = ammo && ammo->_simulation == AmmoShotBullet;
            const bool rocket = ammo && (ammo->_simulation == AmmoShotMissile || ammo->_simulation == AmmoShotRocket);
            const bool armed = mag && mag->_ammo > 0;
            const float fs = std::max(3.0f * sm, h * 0.034f);
            auto flag = [&](float x, float y, const char* letter)
            {
                line(x - fs / 2, y - fs / 2, x + fs / 2, y - fs / 2);
                line(x - fs / 2, y + fs / 2, x + fs / 2, y + fs / 2);
                line(x - fs / 2, y - fs / 2, x - fs / 2, y + fs / 2);
                line(x + fs / 2, y - fs / 2, x + fs / 2, y + fs / 2);
                text(x - fs * 0.28f, y - fs * 0.4f, letter);
            };
            if (gun)
            {
                flag(cx, cy - field * 0.9f, "G");
            }
            if (armed)
            {
                flag(cx - field * 0.9f, cy, "A");
            }
            if (rocket)
            {
                flag(cx + field * 0.9f, cy, "R");
            }
        }
    }
    char t[48];
    if (_fcRange > 0 && kind == 11)
    {
        snprintf(t, sizeof(t), "%c%04.0f", _fcNoReturn ? '*' : 'R', _fcRange);
        text(cx - 30 * sm, cy + span * 0.85f, t);
    }
    // (the Raduga: the range to the point it holds, all the time; the launch cue)
    const int selected = SelectedWeapon();
    const WeaponModeType* selectedMode =
        selected >= 0 && selected < NMagazineSlots() ? GetWeaponMode(selected) : nullptr;
    const bool raduGun = selectedMode && selectedMode->_ammo && selectedMode->_ammo->_simulation == AmmoShotBullet && !(Type()->_par->FindEntry("fixedGun") && static_cast<int>(*Type()->_par->FindEntry("fixedGun")) != 0);
    if (kind == 12 && !raduGun && GScene && GScene->GetCamera())
    {
        const float to = _sightTrack ? GScene->GetCamera()->Position().Distance(_sightTrackPoint) : _raduRange;
        if (to > 0)
        {
            snprintf(t, sizeof(t), "%04.0f", std::min(std::round(to / 5) * 5, 9995.0f));
            text(cx - 30 * sm, cy + span * 0.8f, t);
        }
        if (_gunnerLaunch)
        {
            text(cx - 30 * sm, cy - span * 0.8f, "pyCK");
        }
    }
    // held on the ground (L): the track gate round the centre, and its word
    if (_sightTrack && _sightTarget && kind == 11 && GScene && GScene->GetCamera())
    {
        const float d = std::max(GScene->GetCamera()->Position().Distance(_sightTarget->AimingPosition()), 1.0f);
        const float b = std::max(perRad * _sightTarget->GetRadius() * 0.6f / d, 10 * sm);
        line(cx - b, cy - b, cx + b, cy - b);
        line(cx - b, cy + b, cx + b, cy + b);
        line(cx - b, cy - b, cx - b, cy + b);
        line(cx + b, cy - b, cx + b, cy + b);
    }
    if (_sightTrack && kind != 12) // (the Raduga holds on its own: no gate)
    {
        const float g = (kind == 12 ? 5.0f : 7.0f) * sm, l = 2.5f * sm;
        for (const float sx : {-1.0f, 1.0f})
        {
            for (const float sy : {-1.0f, 1.0f})
            {
                line(cx + sx * g, cy + sy * g, cx + sx * (g - l), cy + sy * g);
                line(cx + sx * g, cy + sy * g, cx + sx * g, cy + sy * (g - l));
            }
        }
        text(cx + 20 * sm, cy + span * 0.85f, kind == 11 ? "TRK" : kind == 12 ? "LOCK" : "TRACK");
    }
}

void Transport::DrawPipReticle()
{
    // (the M1A2's commander's screen: the CITV's symbology on its picture, or
    // the gunner's reticle on his sight's, the CITV down)
    if (const ParamEntry* commander = Type()->_par->FindEntry("pipCommander");
        commander && static_cast<int>(*commander) != 0 && GScene && GScene->GetCamera())
    {
        const float h = GEngine->Height(), w = GEngine->Width();
        float gunYaw = 0, citvYaw = 0;
        int mode = 0;
        _pipThick = true;
        if (CitvSymbology(gunYaw, citvYaw, mode))
        {
            DrawCitvSight(w, h, gunYaw, citvYaw, mode);
        }
        else if (CitvBroken())
        {
            const float perRad = h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f);
            DrawM32Reticle(w, h, perRad * MilsToRad, perRad);
        }
        _pipThick = false;
        return;
    }
    if (const ParamEntry* reticle = Type()->_par->FindEntry("pipReticle"); GScene && GScene->GetCamera() && reticle)
    {
        const float h = GEngine->Height(), w = GEngine->Width();
        // (pipReticle 2: the A-10's Maverick TV)
        if (static_cast<int>(*reticle) == 2)
        {
            DrawMaverickTv(w, h, h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f));
            return;
        }
        DrawShkvalReticle(w, h, h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f));
        return;
    }
    if (!HeliGunnerSight() || !GScene || !GScene->GetCamera())
    {
        return;
    }
    const float h = GEngine->Height(), w = GEngine->Width();
    const float perRad = h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f);
    _pipThick = true;
    DrawHeliGunnerSight(w, h, perRad);
    _pipThick = false;
}

// The V-80's Shkval screen (as the Ka-50's): the crosshair broken round the
// tracking box at its centre, the range and the mode below; drawn into the
// screen's picture (the TV's 4:3 middle), white
void Transport::DrawShkvalReticle(float w, float h, float perRad)
{
    const PackedColor ink(Color(0.95f, 0.95f, 0.95f, 1));
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        for (float d = -1; d <= 1; d += 1)
        {
            GEngine->DrawLine(Line2DPixel(x0 + d, y0, x1 + d, y1), ink, ink);
            GEngine->DrawLine(Line2DPixel(x0, y0 + d, x1, y1 + d), ink, ink);
        }
    };
    const float cx = w * 0.5f, cy = h * 0.5f;
    const float box = h * 0.045f, reach = h * 0.3f;
    // the box
    line(cx - box, cy - box, cx + box, cy - box);
    line(cx - box, cy + box, cx + box, cy + box);
    line(cx - box, cy - box, cx - box, cy + box);
    line(cx + box, cy - box, cx + box, cy + box);
    // the hairs, from beyond it
    const float gap = box * 1.6f;
    line(cx - reach, cy, cx - gap, cy);
    line(cx + gap, cy, cx + reach, cy);
    line(cx, cy - reach, cx, cy - gap);
    line(cx, cy + gap, cx, cy + reach);
    // the ticks on them, every quarter
    for (int k = 1; k <= 3; k++)
    {
        const float o = gap + (reach - gap) * k / 4.0f, t = h * 0.012f;
        line(cx - o, cy - t, cx - o, cy + t);
        line(cx + o, cy - t, cx + o, cy + t);
        line(cx - t, cy - o, cx + t, cy - o);
        line(cx - t, cy + o, cx + t, cy + o);
    }
    const float lh = h * 0.05f, lw = lh * 0.55f;
    char t[32];
    if (_sightTrack && GScene && GScene->GetCamera())
    {
        const float range = std::round(GScene->GetCamera()->Position().Distance(_sightTrackPoint) / 10) * 10;
        snprintf(t, sizeof(t), "%04.0f", std::min(range, 9990.0f));
        DrawLabel(cx - lw * 3, cy + reach + lh * 0.4f, lw, lh, t, ink);
        // (a vehicle held: the gate drawn inside the box too)
        if (_sightTarget)
        {
            const float g = box * 0.6f;
            line(cx - g, cy - g, cx + g, cy - g);
            line(cx - g, cy + g, cx + g, cy + g);
            line(cx - g, cy - g, cx - g, cy + g);
            line(cx + g, cy - g, cx + g, cy + g);
        }
    }
    (void)perRad;
}

void Transport::StartMuzzleVents(int weapon)
{
    const ParamEntry* list = Type()->_par->FindEntry("muzzleVents");
    const WeaponType* w = weapon >= 0 && weapon < NMagazineSlots() ? GetMagazineSlot(weapon)._weapon : nullptr;
    if (!list || !w)
    {
        return;
    }
    bool vented = false;
    for (int i = 0; i < list->GetSize(); i++)
    {
        vented = vented || stricmp(RString((*list)[i]), w->GetName()) == 0;
    }
    if (!vented)
    {
        return;
    }
    if (!_ventLoaded)
    {
        for (auto& vent : _ventClouds)
        {
            vent.Load((*Type()->_par) >> "MGunClouds");
            EffectTuning::TuneGunSmoke(vent);
        }
        _ventLoaded = true;
    }
    for (auto& vent : _ventClouds)
    {
        vent.Start(EffectTuning::GunSmokeTime * EffectTuning::VentSmoke);
    }
}

// the vents' smoke: out to either side across the bore at the muzzle, a little forward
void Transport::SimulateMuzzleVents(Vector3Par at, Vector3Par dir, float deltaT)
{
    if (!_ventLoaded)
    {
        return;
    }
    Vector3 side = dir.CrossProduct(VUp);
    side = side.SquareSize() > 1e-6f ? side.Normalized() : VAside;
    // (a big gun's brake: its puffs as big as config muzzleVentSize says, thrown harder)
    static const RStringB sizeName("muzzleVentSize");
    const ParamEntry* sized = Type()->_par ? Type()->_par->FindEntry(sizeName) : nullptr;
    const float size = sized ? static_cast<float>(*sized) : 0.35f, push = size / 0.35f;
    for (int v = 0; v < 2; v++)
    {
        if (!_ventClouds[v].Active())
        {
            continue;
        }
        const Vector3 out = v ? side : -side;
        _ventClouds[v].Simulate(at + out * 0.06f * push,
                                Speed() * 0.7f + out * EffectTuning::VentSmokeSpeed * std::sqrt(push) + dir * 1.0f * std::sqrt(push),
                                size, deltaT);
    }
}

namespace
{
// a cockpit's panel lamp: light only, nothing of it drawn
class CockpitLamp: public LightPointOnVehicle
{
    public:
    CockpitLamp(Object* vehicle, Vector3Par position)
        : LightPointOnVehicle(nullptr, Color(0.85f, 0.72f, 0.55f), Color(0.08f, 0.07f, 0.05f), vehicle, position)
    {
    }
    void ToDraw(ClipFlags, bool) override {}
};
} // namespace

// The panel lit (its lamps and the screens' glow) at night with the power on,
// seen from the cockpit: a dim lamp ahead of and below the pilot's eye
void Transport::CockpitLight(bool on)
{
    const bool air = GetType()->IsKindOf(VehicleTypes.New("Air"));
    const bool want = on && air && !_isDead && ScreensPowered() && GScene && GScene->MainLight() &&
                      GScene->MainLight()->NightEffect() > EffectTuning::CockpitLightNight;
    if (!want)
    {
        if (_cockpitLight)
        {
            _cockpitLight->Switch(false);
        }
        return;
    }
    if (!_cockpitLight)
    {
        Vector3 eye = VZero;
        if (Shape* memory = _shape->MemoryLevel(); memory && Type()->_driverOpticsPos >= 0)
        {
            eye = memory->Pos(memory->NamedSel(Type()->_driverOpticsPos)[0]);
        }
        const Vector3 at = eye + Vector3(0, -0.3f, 0.55f);
        CockpitLamp* lamp = new CockpitLamp(this, at);
        lamp->SetBrightness(EffectTuning::CockpitLightBrightness);
        _cockpitLight = lamp;
        GScene->AddLight(lamp);
    }
    _cockpitLight->Switch(true);
}

void Transport::HeliSightLock()
{
    if (_sightTrack)
    {
        ToggleSightTrack(); // (let go)
        return;
    }
    if (CanLase())
    {
        LaseRange();
    }
    // (the AH-1F's TSU: stabilized, no tracker; held on the ground where it
    // looks, the gunner tracking a target himself)
    if (Type()->_fireControl == 13)
    {
        StartSightTrack(false);
        return;
    }
    if (GScene && GScene->GetCamera() && SightLockAt(GScene->GetCamera()->Position(), GScene->GetCamera()->Direction()))
    {
        // (and zoomed in: the narrow field, the pilot's screen with it)
        if (const ParamEntry* optics = Type()->_par->FindEntry("ViewOptics"))
        {
            if (const ParamEntry* minFov = optics->FindEntry("minFov"))
            {
                GWorld->SetOpticsFov(*minFov);
            }
        }
    }
}

bool Transport::HasFireControl() const
{
    return Type()->_fireControl > 0;
}

bool Transport::CanLase() const
{
    // (the 1PZ-2 has no rangefinder: its range set by hand)
    // (nor have the BMPs' BPKs: their ranges set by hand on the dial)
    // (nor has a mortar's: fire control 10; nor the 9P31's optical sight, 15)
    // (nor with the gunner's day sight shot away: the laser was in it)
    if (_sightHit[0] >= 1 && HasFireControl())
    {
        return false;
    }
    return (HasFireControl() && Type()->_fireControl != 5 && Type()->_fireControl != 8 && Type()->_fireControl != 14 &&
            Type()->_fireControl != 10 && Type()->_fireControl != 12 && Type()->_fireControl != 15) ||
           Type()->_pilotSight == 3;
}

// a shot this vehicle fired: a guided missile's kept (its wire, as long as it flies)
void Transport::NoteShot(Object* shot, const AmmoType* ammo)
{
    if (ammo && ammo->_simulation == AmmoShotMissile)
    {
        _seekerRefSet = false; // (a launch: the seeker back to its rest)
        // (the missile its own seeker, the A-10A's Maverick: the sight let go at
        // once, the missile left to guide itself; config seekerUnlockOnLaunch,
        // Yev 11-24)
        if (const ParamEntry* unlock = Type()->_par->FindEntry("seekerUnlockOnLaunch");
            unlock && static_cast<int>(*unlock) && _sightTrack && (ammo->irLock || ammo->laserLock))
        {
            _sightTrack = false;
            _sightTarget = nullptr;
        }
    }
    if (ammo && ammo->_simulation == AmmoShotMissile &&
        (ammo->manualControl || ammo->irLock || ammo->laserLock || ammo->maxControlRange > 0))
    {
        _guidedShot = shot;
        _guidedShotAt = Glob.time.toFloat();
    }
}

// Where a round fired now from `weapon` (rockets, or the cannon's shells)
// would come down: flown as the engine flies it until it meets the ground; a
// rocket as Missile::Simulate (it keeps the aircraft's attitude it left with:
// its launch speed along it, its motor after initTime for thrustTime, fading
// over its last quarter, its drag in its own frame, heavy across it, so it
// flies along its axis and sinks slowly, gravity), a shell as ShotShell::Simulate (along the gun, its drag
// 0.0005 v squared, gravity times coefGravity); false if not within 15 s.
bool Transport::PredictRocketImpact(int weapon, Vector3& impact, float atRange, Vector3* at) const
{
    const WeaponModeType* mode = GetWeaponMode(weapon);
    const MagazineSlot& slot = GetMagazineSlot(weapon);
    if (!mode || !mode->_ammo || !slot._magazine || !slot._magazine->_type || !GLandscape)
    {
        return false;
    }
    const AmmoType& ammo = *mode->_ammo;
    const bool rocket = ammo._simulation == AmmoShotMissile;
    Vector3 dir = GetWeaponDirection(weapon); // (a rocket: its pods' angle, rocketPitch)
    if (dir.SquareSize() < 0.5f)
    {
        dir = Direction();
    }
    float coefGravity = 1;
    if (const ParamEntry* entry = ammo.GetParamEntry().FindEntry("coefGravity"); entry && !rocket)
    {
        coefGravity = *entry;
    }
    const Vector3 aside = DirectionAside(), up = dir.CrossProduct(aside).Normalized();
    Vector3 pos = PositionModelToWorld(GetWeaponPoint(weapon));
    const Vector3 start = pos;
    Vector3 vel = Speed() + dir * slot._magazine->_type->_initSpeed;
    float initTime = ammo.initTime, thrustTime = ammo.thrustTime;
    // (a bullet lives 3 s: ShotBullet)
    const float life = ammo._simulation == AmmoShotBullet ? 3.0f : 15.0f;
    const float dt = 0.02f;
    for (float t = 0; t < life; t += dt)
    {
        const float v = vel.Size();
        if (!rocket)
        {
            vel += (vel * (v * -0.0005f) + Vector3(0, -G_CONST * coefGravity, 0)) * dt;
            const Vector3 next = pos + vel * dt;
            const float ground = GLandscape->SurfaceYAboveWater(next.X(), next.Z());
            if (next.Y() <= ground)
            {
                impact = next;
                impact[1] = ground;
                return true;
            }
            pos = next;
            continue;
        }
        Vector3 accel(0, -G_CONST, 0);
        if (initTime > 0)
        {
            initTime -= dt;
        }
        else if (thrustTime > 0)
        {
            float fade = 1;
            if (4 * thrustTime < ammo.thrustTime)
            {
                fade = 4 * thrustTime / ammo.thrustTime;
            }
            accel += dir * (ammo.thrust * fade);
            thrustTime -= dt;
        }
        vel += accel * dt;
        // (where it is as far as atRange: there, along the way)
        if (at && atRange > 0 && pos.Distance(start) >= atRange)
        {
            *at = pos;
            return true;
        }
        // (the engine's drag, in the missile's frame, per unit of mass: never
        // more than stops it in that axis)
        const float k = ammo.sideAirFriction * 0.1f * dt;
        auto damp = [&](Vector3Par axis, bool across)
        {
            const float s = vel.DotProduct(axis), a = std::fabs(s);
            const float drag = across ? (5e-4f * a * a * a + 10 * a * a + 10 * a) * k
                                      : (1e-5f * a * a * a + 0.01f * a * a + 2 * a) * k;
            vel -= axis * (s - (s > 0 ? 1 : -1) * std::max(a - drag, 0.0f));
        };
        damp(dir, false);
        damp(aside, true);
        damp(up, true);
        const Vector3 next = pos + vel * dt;
        const float ground = GLandscape->SurfaceYAboveWater(next.X(), next.Z());
        if (next.Y() <= ground)
        {
            impact = next;
            impact[1] = ground;
            return true;
        }
        pos = next;
    }
    return false;
}

// The Ka-50's ILS-31 head-up display, as DCS draws it: the aircraft's datum
// mark; the horizon and the pitch ladder every 10 degrees (dashed below),
// rolling with the aircraft; the heading tape across the top (marks every 5
// degrees, numbers every 10, the caret at the heading); the speed (km/h) at
// the left and the height over the ground (m) at the right; the Shkval's line
// of sight, a small square (the range to its point at its side, TRK on a
// vehicle, STB on the ground), and the range scale up the left (0 to 8 km,
// the Vikhr's 8 km at its top) with its caret; with the gun selected, its
// ring where its rounds would go.
template <class ToScreen, class Seg, class Line, class Arc>
void Transport::DrawKa50Hud(const Camera& cam, float w, float h, float mil, ToScreen& toScreen, Seg& seg, Line& line,
                            Arc& arc, const float (*glass)[2], int glassN)
{
    const PackedColor green(Color(0.3f, 1.0f, 0.45f, 0.9f));
    const Vector3 eye = cam.Position();
    // the aircraft's axis on the screen: the display's datum
    float ax, ay;
    if (!toScreen(eye + Direction() * 1000, ax, ay))
    {
        return;
    }
    float bx = ax, by = ay;
    // (its field: the ILS-31's, about 13 by 11 degrees; on its glass, the
    // glass's extent, its marks made smaller to fit)
    float x0 = bx - 115 * mil, x1 = bx + 115 * mil, y0 = by - 100 * mil, y1 = by + 100 * mil;
    float m = mil;
    if (glassN >= 3)
    {
        bx = by = 0;
        x0 = x1 = glass[0][0], y0 = y1 = glass[0][1];
        for (int i = 0; i < glassN; i++)
        {
            bx += glass[i][0] / glassN, by += glass[i][1] / glassN;
            x0 = std::min(x0, glass[i][0]), x1 = std::max(x1, glass[i][0]);
            y0 = std::min(y0, glass[i][1]), y1 = std::max(y1, glass[i][1]);
        }
        // (the glass's sides behind its frame's posts, its foot behind the
        // projector's housing: the part seen between them)
        const float gw = x1 - x0, gh = y1 - y0;
        x0 += gw * 0.08f, x1 -= gw * 0.08f, y1 -= gh * 0.09f;
        m = mil * std::min(1.0f, std::min((x1 - x0) / (230 * mil), (y1 - y0) / (200 * mil)));
    }
    // (a line on the display: within the part of the glass seen, then its outline)
    auto hseg = [&](float u0, float v0, float u1, float v1)
    {
        float t0 = 0, t1 = 1;
        const float du = u1 - u0, dv = v1 - v0;
        const float p[4] = {-du, du, -dv, dv}, q[4] = {u0 - x0, x1 - u0, v0 - y0, y1 - v0};
        for (int i = 0; i < 4; i++)
        {
            if (std::fabs(p[i]) < 1e-6f)
            {
                if (q[i] < 0)
                {
                    return;
                }
                continue;
            }
            const float t = q[i] / p[i];
            p[i] < 0 ? t0 = std::max(t0, t) : t1 = std::min(t1, t);
        }
        if (t0 <= t1)
        {
            seg(u0 + du * t0, v0 + dv * t0, u0 + du * t1, v0 + dv * t1);
        }
    };
    // (the display conformal: its datum the aircraft's boresight, which the
    // pilot sees through the glass's lower part; the lights key locks along it)
    bx = ax, by = ay;
    const float dx = bx - ax, dy = by - ay;
    // (a point in the world on the display: where it is seen, moved with the datum)
    auto toHud = [&](Vector3Par world, float& x, float& y)
    {
        if (!toScreen(world, x, y))
        {
            return false;
        }
        x += dx, y += dy;
        return true;
    };
    auto mark = [&](float cx, float cy, float u0, float v0, float u1, float v1)
    { hseg(cx + u0 * m, cy + v0 * m, cx + u1 * m, cy + v1 * m); };
    auto ring = [&](float cx, float cy, float r)
    {
        for (int i = 0; i < 24; i++)
        {
            const float a0 = 6.2831853f * i / 24, a1 = 6.2831853f * (i + 1) / 24;
            mark(cx, cy, std::sin(a0) * r, -std::cos(a0) * r, std::sin(a1) * r, -std::cos(a1) * r);
        }
    };
    const float ch = 14 * m, cw = ch * 0.6f, gap = cw * 0.45f;
    auto text = [&](float x, float y, const char* s, int align) // (-1 left, 0 centre, 1 right)
    {
        const float width = std::strlen(s) * (cw + gap) - gap;
        float cx = align < 0 ? x : align > 0 ? x - width : x - width * 0.5f;
        // (the glass's only: letters off it left out)
        if (cx < x0 || cx + width > x1 || y < y0 || y + ch > y1)
        {
            return;
        }
        for (const char* c = s; *c; c++, cx += cw + gap)
        {
            DrawLetter(cx, y, cw, ch, *c, green);
        }
    };
    if (std::getenv("GPDBG_HUD"))
    {
        LOG_INFO(AI, "GPDBG hud glass {} box {:.0f} {:.0f} {:.0f} {:.0f} bore {:.0f} {:.0f} mil {:.3f} m {:.3f}", glassN, x0, y0, x1, y1, bx, by, mil, m);
        const LODShape* shape = GetShape();
        LOG_INFO(AI, "GPDBG shape min {:.2f} {:.2f} {:.2f} max {:.2f} {:.2f} {:.2f} centre {:.2f} {:.2f} {:.2f}", shape->Min().X(),
                 shape->Min().Y(), shape->Min().Z(), shape->Max().X(), shape->Max().Y(), shape->Max().Z(),
                 shape->BoundingCenter().X(), shape->BoundingCenter().Y(), shape->BoundingCenter().Z());
    }
    char buffer[16];
    // the datum: the aircraft's W
    mark(bx, by, -14, 0, -6, 0);
    mark(bx, by, -6, 0, -3, 4);
    mark(bx, by, -3, 4, 0, 0);
    mark(bx, by, 0, 0, 3, 4);
    mark(bx, by, 3, 4, 6, 0);
    mark(bx, by, 6, 0, 14, 0);
    // the horizon and the pitch scale (in the world: the heading's direction
    // at each elevation, either side; on the glass where it reaches)
    const Vector3 ahead = Direction();
    const float heading = std::atan2(ahead.X(), ahead.Z());
    auto at = [&](float az, float el)
    { return eye + Vector3(std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)) * 1000; };
    const float deg = 0.0174533f, narrow = m / mil;
    for (int p = -30; p <= 30; p += 10)
    {
        const float half = (p == 0 ? 9 : 4) * deg * narrow, inner = p == 0 ? 0 : 1.5f * deg * narrow;
        for (const float side : {-1.0f, 1.0f})
        {
            float px, py, qx, qy;
            if (!toHud(at(heading + side * inner, p * deg), px, py) || !toHud(at(heading + side * half, p * deg), qx, qy))
            {
                continue;
            }
            if (p < 0)
            {
                // (dashed below the horizon)
                for (int k = 0; k < 4; k += 2)
                {
                    hseg(px + (qx - px) * k / 4, py + (qy - py) * k / 4, px + (qx - px) * (k + 1) / 4,
                        py + (qy - py) * (k + 1) / 4);
                }
            }
            else
            {
                hseg(px, py, qx, qy);
            }
            if (p != 0 && side > 0)
            {
                snprintf(buffer, sizeof(buffer), "%d", std::abs(p));
                text(qx + cw, qy - ch * 0.5f, buffer, -1);
            }
        }
    }
    // the heading tape
    {
        const float ty = y0 + 6 * m + ch, span = 30 * deg, scale = (x1 - x0) * 0.5f / span;
        const float hdg = heading < 0 ? heading + 6.2831853f : heading;
        const float cx = (x0 + x1) * 0.5f;
        for (int d = 0; d < 360; d += 5)
        {
            float off = d * deg - hdg;
            while (off > 3.1415927f)
            {
                off -= 6.2831853f;
            }
            while (off < -3.1415927f)
            {
                off += 6.2831853f;
            }
            if (std::fabs(off) > span * 0.8f)
            {
                continue;
            }
            const float x = cx + off * scale;
            const float tall = d % 10 == 0 ? 3 * m : 1.5f * m;
            hseg(x, ty, x, ty + tall);
            if (d % 10 == 0)
            {
                snprintf(buffer, sizeof(buffer), "%d", d / 10);
                text(x, ty - ch - 1 * m, buffer, 0);
            }
        }
        hseg(cx, ty + 4 * m, cx - 2 * m, ty + 7 * m);
        hseg(cx, ty + 4 * m, cx + 2 * m, ty + 7 * m);
    }
    // the speed and the height
    {
        const float ty = by - ch * 0.5f;
        snprintf(buffer, sizeof(buffer), "%d", static_cast<int>(std::lround(Speed().Size() * 3.6f)));
        text(x0 + 4 * m, ty, buffer, -1);
        if (GLandscape)
        {
            const float above = Position().Y() - GLandscape->SurfaceYAboveWater(Position().X(), Position().Z());
            snprintf(buffer, sizeof(buffer), "%d", std::max(0, static_cast<int>(std::lround(above))));
            text(x1 - 4 * m, ty, buffer, 1);
        }
    }
    // the Shkval's line of sight and the range scale
    {
        Vector3 sight = eye + (Direction() - VUp * 0.12f).Normalized() * 1000;
        float range = -1;
        if (_sightTrack)
        {
            sight = _sightTrackPoint;
            range = eye.Distance(_sightTrackPoint);
        }
        float sx, sy;
        if (toHud(sight, sx, sy))
        {
            sx = std::clamp(sx, x0 + 8 * m, x1 - 8 * m);
            sy = std::clamp(sy, y0 + 26 * m, y1 - 8 * m);
            const float b = 4 * m;
            hseg(sx - b, sy - b, sx + b, sy - b);
            hseg(sx - b, sy + b, sx + b, sy + b);
            hseg(sx - b, sy - b, sx - b, sy + b);
            hseg(sx + b, sy - b, sx + b, sy + b);
            // (a vehicle held: a second box inside it; the ground held: the box alone)
            if (_sightTrack && _sightTarget)
            {
                const float i = b * 0.55f;
                hseg(sx - i, sy - i, sx + i, sy - i);
                hseg(sx - i, sy + i, sx + i, sy + i);
                hseg(sx - i, sy - i, sx - i, sy + i);
                hseg(sx + i, sy - i, sx + i, sy + i);
            }
        }
        // (the scale: 0 to 8 km up the left)
        const float sx0 = x0 + 6 * m, top = by - 40 * m, bottom = by + 40 * m;
        hseg(sx0, top, sx0, bottom);
        for (int km = 0; km <= 8; km += 2)
        {
            const float y = bottom - (bottom - top) * km / 8.0f;
            hseg(sx0, y, sx0 + 2 * m, y);
        }
        if (range > 0)
        {
            const float y = bottom - (bottom - top) * std::min(range, 8000.0f) / 8000.0f;
            hseg(sx0 + 3 * m, y, sx0 + 6 * m, y - 2 * m);
            hseg(sx0 + 3 * m, y, sx0 + 6 * m, y + 2 * m);
            snprintf(buffer, sizeof(buffer), "%.1f", range / 1000.0f);
            text(sx0 + 7 * m, y - ch * 0.5f, buffer, -1);
        }
    }
    // the gun's ring where its rounds go (the gun selected)
    {
        const int weapon = SelectedWeapon();
        const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
        if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotBullet)
        {
            float gx, gy;
            if (toHud(PositionModelToWorld(GetWeaponPoint(weapon)) + GetWeaponDirection(weapon) * 1000, gx, gy))
            {
                ring(gx, gy, 9);
                hseg(gx - 1, gy, gx + 2, gy);
            }
        }
    }
    (void)line, (void)arc, (void)w, (void)h;
}

// The A-10A's head-up display, drawn on its glass and seen through it alone,
// conformal: the gun cross on the boresight; the flight path marker where the
// aircraft goes, the pitch ladder about it (5-degree bars, dashed below the
// horizon); the heading scale at the foot; the airspeed (knots) left, the
// altitude (feet) right, above the boresight. By the weapon selected: the gun's pipper where its
// rounds would strike the ground now (continuously computed), with the range;
// the bombs' pipper where one released now would land, the bomb fall line
// from the flight path marker to it (release with the pipper on the target);
// the Maverick's seeker: where it looks, and once locked a diamond on its
// target. The mode bottom left: GUN, CCIP, MAV.
template <class ToScreen, class Seg, class Line, class Arc>
void Transport::DrawA10Hud(const Camera& cam, float w, float h, float mil, ToScreen& toScreen, Seg& seg, Line& line,
                           Arc& arc, const float (*glass)[2], int glassN)
{
    const PackedColor green(Color(0.35f, 1.0f, 0.45f, 0.9f));
    const Vector3 eye = cam.Position();
    float bx, by;
    if (!toScreen(eye + Direction() * 1000, bx, by))
    {
        return;
    }
    // (the glass's extent: the scales placed on it)
    float x0 = bx - 110 * mil, x1 = bx + 110 * mil, y0 = by - 110 * mil, y1 = by + 110 * mil;
    if (glassN >= 3)
    {
        x0 = x1 = glass[0][0], y0 = y1 = glass[0][1];
        for (int i = 1; i < glassN; i++)
        {
            x0 = std::min(x0, glass[i][0]), x1 = std::max(x1, glass[i][0]);
            y0 = std::min(y0, glass[i][1]), y1 = std::max(y1, glass[i][1]);
        }
    }
    const float m = mil;
    const float ch = std::clamp(9 * m, 7.0f, 16.0f), cw = ch * 0.6f, gap = cw * 0.45f;
    auto text = [&](float x, float y, const char* s, int align) // (-1 left, 0 centre, 1 right)
    {
        const float width = std::strlen(s) * (cw + gap) - gap;
        float cx = align < 0 ? x : align > 0 ? x - width : x - width * 0.5f;
        if (cx < x0 || cx + width > x1 || y < y0 || y + ch > y1)
        {
            return;
        }
        for (const char* c = s; *c; c++, cx += cw + gap)
        {
            DrawLetter(cx, y, cw, ch, *c, green);
        }
    };
    auto mark = [&](float cx, float cy, float u0, float v0, float u1, float v1)
    { seg(cx + u0 * m, cy + v0 * m, cx + u1 * m, cy + v1 * m); };
    auto ring = [&](float cx, float cy, float r)
    {
        for (int i = 0; i < 24; i++)
        {
            const float a0 = 6.2831853f * i / 24, a1 = 6.2831853f * (i + 1) / 24;
            mark(cx, cy, std::sin(a0) * r, -std::cos(a0) * r, std::sin(a1) * r, -std::cos(a1) * r);
        }
    };
    char buffer[16];
    // the gun cross
    mark(bx, by, -6, 0, -2, 0);
    mark(bx, by, 2, 0, 6, 0);
    mark(bx, by, 0, -6, 0, -2);
    mark(bx, by, 0, 2, 0, 6);
    // the flight path marker
    float fx = bx, fy = by;
    if (Speed().SquareSize() > 25 && toScreen(eye + Speed().Normalized() * 1000, fx, fy))
    {
        ring(fx, fy, 4);
        mark(fx, fy, -12, 0, -4, 0);
        mark(fx, fy, 4, 0, 12, 0);
        mark(fx, fy, 0, -4, 0, -8);
    }
    // the pitch ladder (in the world: at the heading, each 5 degrees, either side)
    const Vector3 ahead = Direction();
    const float heading = std::atan2(ahead.X(), ahead.Z());
    const float deg = 0.0174533f;
    auto at = [&](float az, float el)
    { return eye + Vector3(std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)) * 1000; };
    for (int p = -40; p <= 40; p += 5)
    {
        const float half = (p == 0 ? 12 : 5) * deg, inner = p == 0 ? 0 : 2 * deg;
        for (const float side : {-1.0f, 1.0f})
        {
            float px, py, qx, qy;
            if (!toScreen(at(heading + side * inner, p * deg), px, py) || !toScreen(at(heading + side * half, p * deg), qx, qy))
            {
                continue;
            }
            if (p < 0)
            {
                for (int k = 0; k < 4; k += 2)
                {
                    seg(px + (qx - px) * k / 4, py + (qy - py) * k / 4, px + (qx - px) * (k + 1) / 4, py + (qy - py) * (k + 1) / 4);
                }
            }
            else
            {
                seg(px, py, qx, qy);
            }
            // (the bar's end turned towards the horizon)
            if (p != 0)
            {
                seg(qx, qy, qx, qy + (p > 0 ? 3 : -3) * m);
            }
            if (p != 0 && side > 0)
            {
                snprintf(buffer, sizeof(buffer), "%d", std::abs(p));
                text(qx + cw * 0.5f, qy - ch * 0.5f, buffer, -1);
            }
        }
    }
    // the heading scale, along the foot (above the mode)
    {
        const float ty = y1 - 2 * ch - 14 * m, span = 15 * deg, scale = (x1 - x0) * 0.4f / span;
        const float hdg = heading < 0 ? heading + 6.2831853f : heading;
        const float cx = (x0 + x1) * 0.5f;
        for (int d = 0; d < 360; d += 5)
        {
            float off = d * deg - hdg;
            while (off > 3.1415927f)
            {
                off -= 6.2831853f;
            }
            while (off < -3.1415927f)
            {
                off += 6.2831853f;
            }
            if (std::fabs(off) > span)
            {
                continue;
            }
            const float x = cx + off * scale;
            seg(x, ty, x, ty - (d % 10 == 0 ? 3 : 1.5f) * m);
            if (d % 10 == 0)
            {
                snprintf(buffer, sizeof(buffer), "%02d", d / 10);
                text(x, ty + m, buffer, 0);
            }
        }
        seg(cx, ty - 4 * m, cx - 2 * m, ty - 7 * m);
        seg(cx, ty - 4 * m, cx + 2 * m, ty - 7 * m);
    }
    // the airspeed (knots) and the altitude (feet)
    {
        const float ty = by - ch - 18 * m;
        snprintf(buffer, sizeof(buffer), "%d", static_cast<int>(std::lround(Speed().Size() * 1.94384f)));
        text(x0 + 6 * m, ty, buffer, -1);
        snprintf(buffer, sizeof(buffer), "%d", static_cast<int>(std::lround(Position().Y() * 3.28084f / 10)) * 10);
        text(x1 - 6 * m, ty, buffer, 1);
    }
    // the weapon selected
    const int weapon = SelectedWeapon();
    const WeaponModeType* mode = weapon >= 0 && weapon < NMagazineSlots() ? GetWeaponMode(weapon) : nullptr;
    const AmmoType* ammo = mode ? mode->_ammo : nullptr;
    const Magazine* magazine = weapon >= 0 && weapon < NMagazineSlots() ? GetMagazineSlot(weapon)._magazine : nullptr;
    const char* modeName = "";
    // (where a flight from `from` at `v`, with its own drag, meets the ground;
    // false: not within `life` seconds)
    auto impact = [&](Vector3 p, Vector3 v, float life, bool bomb, float side, Vector3& hit, float& time)
    {
        const float dt = 0.02f;
        for (float t = 0; t < life; t += dt)
        {
            const float s = v.Size();
            Vector3 a(0, -G_CONST, 0);
            if (bomb)
            {
                // (a free-fall bomb's drag along its flight: Missile::Simulate's)
                a -= v.Normalized() * ((s * s * s * 1e-5f + s * s * 0.01f + s * 2) * side * 0.1f);
            }
            else
            {
                a += v * (s * -0.0005f);
            }
            v += a * dt;
            const Vector3 next = p + v * dt;
            if (GLandscape && next.Y() <= GLandscape->SurfaceYAboveWater(next.X(), next.Z()))
            {
                hit = next;
                time = t;
                return true;
            }
            p = next;
        }
        return false;
    };
    if (ammo && ammo->_simulation == AmmoShotBullet && magazine && magazine->_type)
    {
        modeName = "GUN";
        Vector3 hit;
        float time;
        const Vector3 from = PositionModelToWorld(GetWeaponCenter(weapon));
        const Vector3 v = Speed() + GetWeaponDirection(weapon) * magazine->_type->_initSpeed;
        float gx, gy;
        // (the rounds live 3 s: beyond, no pipper)
        if (impact(from, v, 3.0f, false, 0, hit, time) && toScreen(hit, gx, gy))
        {
            ring(gx, gy, 10);
            mark(gx, gy, -0.5f, 0, 0.5f, 0);
            const float range = hit.Distance(from);
            snprintf(buffer, sizeof(buffer), "%.1f", range * 3.28084f / 1000);
            text(gx + 12 * m, gy - ch * 0.5f, buffer, -1);
        }
    }
    else if (ammo && ammo->_simulation == AmmoShotMissile && ammo->thrustTime <= 0)
    {
        modeName = "CCIP";
        Vector3 hit;
        float time;
        float gx, gy;
        const bool found = impact(Position(), Speed(), 60.0f, true, ammo->sideAirFriction, hit, time);
        if (found && std::getenv("GPDBG_CCIP"))
        {
            LOG_INFO(AI, "GPDBG ccip at {:.1f} {:.1f} {:.1f} predicts {:.1f} {:.1f} {:.1f} in {:.2f} s", Position().X(),
                     Position().Y(), Position().Z(), hit.X(), hit.Y(), hit.Z(), time);
        }
        if (found && toScreen(hit, gx, gy))
        {
            // (the bomb fall line, from the flight path marker down to the pipper)
            seg(fx, fy + 4 * m, gx, gy - 6 * m);
            ring(gx, gy, 6);
            mark(gx, gy, -0.5f, 0, 0.5f, 0);
            // (the pipper off the glass: held at its foot, crossed)
            if (gy > y1 && glassN >= 3)
            {
                const float cy = y1 - 8 * m, cx = std::clamp(gx, x0 + 8 * m, x1 - 8 * m);
                mark(cx, cy, -5, -5, 5, 5);
                mark(cx, cy, -5, 5, 5, -5);
            }
        }
    }
    else if (ammo && ammo->_simulation == AmmoShotMissile)
    {
        modeName = "MAV";
        float sx, sy;
        if (_sightTrack && toScreen(_sightTrackPoint, sx, sy))
        {
            // (locked: a diamond on what it holds)
            mark(sx, sy, 0, -7, 7, 0);
            mark(sx, sy, 7, 0, 0, 7);
            mark(sx, sy, 0, 7, -7, 0);
            mark(sx, sy, -7, 0, 0, -7);
        }
        else
        {
            // (where it would lock: its seeker's line, a small square)
            Vector3 seeker;
            float cx, cy;
            if (SeekerDirection(seeker) && toScreen(eye + seeker * 1000, cx, cy))
            {
                mark(cx, cy, -4, -4, 4, -4);
                mark(cx, cy, 4, -4, 4, 4);
                mark(cx, cy, 4, 4, -4, 4);
                mark(cx, cy, -4, 4, -4, -4);
            }
        }
    }
    text(x0 + 6 * m, y1 - ch - 6 * m, modeName, -1);
    if (_sightTrack && ammo && ammo->_simulation == AmmoShotMissile && ammo->thrustTime > 0)
    {
        text(x1 - 6 * m, y1 - ch - 6 * m, "LOCK", 1);
    }
    (void)line, (void)arc, (void)green;
}

// The A-10's Maverick seeker, unlocked (pilotSightLockView): along the
// boresight, turned as far as the pilot has turned his head from its rest
// (the cockpit view rests a little down, on the head-up display)
bool Transport::SeekerDirection(Vector3& dir) const
{
    if (!Type()->_par->FindEntry("pilotSightLockView") || !GScene || !GScene->GetCamera() || GWorld->CameraOn() != this ||
        GWorld->GetCameraType() != CamInternal)
    {
        return false;
    }
    const Vector3 m = DirectionWorldToModel(GScene->GetCamera()->Direction());
    const float az = std::atan2(m.X(), m.Z()), el = std::atan2(m.Y(), std::hypot(m.X(), m.Z()));
    // (turned as far as his head has turned since it last rested, after a lock
    // let go or a launch: from where his head was then, so it always starts
    // from the same spot; Yev 11-22, after a launch it had been far off)
    if (!_seekerRefSet)
    {
        _seekerRefAz = az, _seekerRefEl = el;
        _seekerRefSet = true;
    }
    // (its rest some degrees under the aircraft's axis, where a dive puts the
    // target: pilotSightLockDown, 6 by default; Yev 11-22, it looked too high)
    float down = 6;
    if (const ParamEntry* entry = Type()->_par->FindEntry("pilotSightLockDown"))
    {
        down = *entry;
    }
    // (boresighted: fixed on the head-up display, the aircraft pointed at the
    // target, not the pilot's head; Yev 11-26, it wandered over the HUD as he
    // looked about)
    (void)az, (void)el;
    const float laz = 0, lel = -down * (H_PI / 180);
    dir = DirectionModelToWorld(Vector3(std::sin(laz) * std::cos(lel), std::sin(lel), std::cos(laz) * std::cos(lel)));
    return true;
}

// The Maverick's TV picture on the A-10's screen: the cross broken round its
// middle and, locked, the track gates closed on it; black, read against the
// hazy picture
void Transport::DrawMaverickTv(float w, float h, float perRad)
{
    const PackedColor ink(Color(0.02f, 0.02f, 0.02f, 1));
    const float t = std::max(2.0f, h / 300);
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        for (float k = 0; k < t; k += 1)
        {
            const float dx = std::fabs(y1 - y0) > std::fabs(x1 - x0) ? k : 0, dy = dx == 0 ? k : 0;
            GEngine->DrawLine(Line2DPixel(x0 + dx, y0 + dy, x1 + dx, y1 + dy), ink, ink);
        }
    };
    const float cx = w * 0.5f, cy = h * 0.5f, s = h * 0.05f;
    line(cx - h * 0.4f, cy, cx - s * 1.6f, cy);
    line(cx + s * 1.6f, cy, cx + h * 0.4f, cy);
    line(cx, cy - h * 0.4f, cx, cy - s * 1.6f);
    line(cx, cy + s * 1.6f, cx, cy + h * 0.4f);
    if (_sightTrack)
    {
        for (const float sx : {-1.0f, 1.0f})
        {
            for (const float sy : {-1.0f, 1.0f})
            {
                line(cx + sx * s, cy + sy * s, cx + sx * s * 0.5f, cy + sy * s);
                line(cx + sx * s, cy + sy * s, cx + sx * s, cy + sy * s * 0.5f);
            }
        }
    }
    (void)perRad;
}

// The AH-1F's pilot's head-up display (after the AirCav description of it):
// the boresight on the armament datum line; in rocket mode the direct rocket
// reticle where the rockets would come down (a ring, a dot, mil ticks); the
// gunner's line-of-sight cue (crosshairs where his sight looks); in TOW mode
// the launch box, upright until the gunner's sight is within it, then
// lying, the nose-up and nose-down arrows, the cue's X flashing while out;
// the azimuth scale with the turret's pointer; torque, range, heading and
// altitude in the corners. Marks at the glass's edge stop there under an X.
template <class ToScreen, class Seg, class Line, class Arc>
void Transport::DrawAH1Hud(const Camera& cam, float w, float h, float mil, ToScreen& toScreen, Seg& seg, Line& line,
                           Arc& arc, const float (*glass)[2], int glassN)
{
    const PackedColor green(Color(0.35f, 1.0f, 0.4f, 0.9f));
    const Vector3 eye = cam.Position();
    // the armament datum line: through the glass's middle (the model's glass
    // sits below the pilot's line along the fuselage), else the aircraft's axis
    Vector3 datum = Direction();
    if (glassN >= 3)
    {
        float gx = 0, gy = 0;
        for (int i = 0; i < glassN; i++)
        {
            gx += glass[i][0] / glassN, gy += glass[i][1] / glassN;
        }
        const Vector3 v((gx - w * 0.5f) / (w * 0.5f * cam.InvLeft()), -(gy - h * 0.5f) / (h * 0.5f * cam.InvTop()), 1);
        // (in the aircraft's frame, so it stays with the aircraft)
        datum = DirectionWorldToModel(cam.Transform().Orientation() * v.Normalized());
        datum = DirectionModelToWorld(datum);
    }
    float bx, by;
    if (!toScreen(eye + datum * 1000, bx, by))
    {
        return;
    }
    // the glass's extent on the screen (else 120 mils about the boresight)
    float x0 = bx - 120 * mil, x1 = bx + 120 * mil, y0 = by - 120 * mil, y1 = by + 120 * mil;
    if (glassN >= 3)
    {
        x0 = x1 = glass[0][0], y0 = y1 = glass[0][1];
        for (int i = 1; i < glassN; i++)
        {
            x0 = std::min(x0, glass[i][0]), x1 = std::max(x1, glass[i][0]);
            y0 = std::min(y0, glass[i][1]), y1 = std::max(y1, glass[i][1]);
        }
    }
    const float inset = 14 * mil;
    // (a mark kept within the glass; true if it had to be stopped at its edge)
    auto pin = [&](float& x, float& y)
    {
        const float cx = std::clamp(x, x0 + inset, x1 - inset), cy = std::clamp(y, y0 + inset + 22 * mil, y1 - inset);
        const bool stopped = cx != x || cy != y;
        x = cx, y = cy;
        return stopped;
    };
    auto cross = [&](float x, float y) // the caution X
    {
        line(x, y, -9, -9, 9, 9);
        line(x, y, -9, 9, 9, -9);
    };
    // the boresight reference
    line(bx, by, -16, 0, -6, 0);
    line(bx, by, 6, 0, 16, 0);
    line(bx, by, 0, -10, 0, -4);
    seg(bx - 1, by, bx + 2, by);
    // the weapons: rockets, the TOW
    int rockets = -1, missiles = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        if (!mode || !mode->_ammo || mode->_ammo->_simulation != AmmoShotMissile)
        {
            continue;
        }
        const AmmoType& ammo = *mode->_ammo;
        const bool guided = ammo.manualControl || ammo.irLock || ammo.laserLock || ammo.maxControlRange > 0;
        if (!guided && rockets < 0)
        {
            rockets = i;
        }
        if (guided && missiles < 0)
        {
            missiles = i;
        }
    }
    const int selected = SelectedWeapon();
    const bool rocketMode = selected >= 0 && selected == rockets;
    const bool towMode = selected >= 0 && selected == missiles;
    // the gunner's sight line: the player gunner's, else his target, else his turret
    Vector3 los = Direction();
    bool haveLos = false;
    {
        Vector3 from, sight;
        const Target* target = GetFireTarget();
        if (MissileSight(from, sight))
        {
            los = sight, haveLos = true;
        }
        else if (target && target->idExact)
        {
            los = (target->idExact->AimingPosition() - eye).Normalized(), haveLos = true;
        }
        else if (_gunner)
        {
            for (int i = 0; i < NMagazineSlots(); i++)
            {
                const WeaponModeType* mode = GetWeaponMode(i);
                if (mode && mode->_ammo && mode->_ammo->_simulation != AmmoShotMissile)
                {
                    los = GetWeaponDirection(i), haveLos = true;
                    break;
                }
            }
        }
    }
    // (the sight line in the aircraft's frame, from the datum: azimuth right,
    // elevation up)
    const Vector3 rel = DirectionWorldToModel(los), ref = DirectionWorldToModel(datum);
    const float losAz = std::atan2(rel.X(), rel.Z()) - std::atan2(ref.X(), ref.Z());
    const float losEl = std::atan2(rel.Y(), std::hypot(rel.X(), rel.Z())) - std::atan2(ref.Y(), std::hypot(ref.X(), ref.Z()));
    // the rocket reticles: direct, where they would come down; indirect (when
    // they would not come down in sight: the target far, the nose up), where
    // the boresight must be laid for them to come down on the gunner's target
    bool directShown = false;
    if (rocketMode)
    {
        Vector3 impact;
        float rx, ry;
        const bool predicted = PredictRocketImpact(rockets, impact) && toScreen(impact, rx, ry);
        const bool inSight = predicted && rx >= x0 + inset && rx <= x1 - inset && ry >= y0 + inset + 22 * mil &&
                             ry <= y1 - inset;
        // (out of sight with nothing to aim at: the direct one, stopped at the edge)
        const bool direct = predicted && (inSight || (!haveLos && !GetFireTarget()));
        if (direct)
        {
            directShown = true;
            const bool stopped = pin(rx, ry);
            arc(rx, ry, 10, 0, 6.2831853f, false);
            seg(rx - 1, ry, rx + 2, ry);
            for (const float t : {-30.0f, -20.0f, 20.0f, 30.0f})
            {
                line(rx, ry, t, -3, t, 3);
            }
            line(rx, ry, -30, 0, -10, 0);
            line(rx, ry, 10, 0, 30, 0);
            if (stopped)
            {
                cross(rx, ry);
            }
        }
        // (the target: the gunner's, else where his sight meets the ground)
        Vector3 target;
        bool haveTarget = false;
        if (const Target* t = GetFireTarget(); t && t->idExact)
        {
            target = t->idExact->AimingPosition(), haveTarget = true;
        }
        else if (haveLos && GLandscape)
        {
            haveTarget = GLandscape->IntersectWithGroundOrSea(&target, eye, los, 0, 8000) <= 8000;
        }
        Vector3 along;
        if (!directShown && haveTarget &&
            PredictRocketImpact(rockets, impact, target.Distance(PositionModelToWorld(GetWeaponPoint(rockets))), &along))
        {
            // (the rockets' drop at the target's range, in the aircraft's
            // frame, laid the other way from the target's direction)
            const Vector3 start = PositionModelToWorld(GetWeaponPoint(rockets));
            const Vector3 axis = DirectionWorldToModel(Direction()), fall = DirectionWorldToModel(along - start);
            const Vector3 toTarget = DirectionWorldToModel(target - start);
            const float dropAz = std::atan2(fall.X(), fall.Z()) - std::atan2(axis.X(), axis.Z());
            const float dropEl = std::atan2(fall.Y(), std::hypot(fall.X(), fall.Z())) -
                                 std::atan2(axis.Y(), std::hypot(axis.X(), axis.Z()));
            const float az = std::atan2(toTarget.X(), toTarget.Z()) - dropAz;
            const float el = std::atan2(toTarget.Y(), std::hypot(toTarget.X(), toTarget.Z())) - dropEl;
            const Vector3 release = DirectionModelToWorld(Vector3(std::sin(az) * std::cos(el), std::sin(el), std::cos(az) * std::cos(el)));
            // (the boresight's offset from the axis kept: laid on it, the axis is where it must be)
            const Vector3 offset = datum - Direction();
            float ix, iy;
            if (toScreen(eye + (release + offset).Normalized() * 1000, ix, iy))
            {
                const bool stopped = pin(ix, iy);
                // (a diamond, a dot, the release point)
                line(ix, iy, 0, -12, 12, 0);
                line(ix, iy, 12, 0, 0, 12);
                line(ix, iy, 0, 12, -12, 0);
                line(ix, iy, -12, 0, 0, -12);
                seg(ix - 1, iy, ix + 2, iy);
                if (stopped)
                {
                    cross(ix, iy);
                }
            }
        }
    }
    // the TOW's launch box: the gunner's sight within it, the missile can go
    bool towReady = false;
    if (towMode)
    {
        constexpr float BoxAz = 0.05f, BoxEl = 0.08f; // radians, either side
        towReady = haveLos && std::fabs(losAz) < BoxAz && std::fabs(losEl) < BoxEl;
        // (upright before, lying once ready: 1:1 in azimuth and elevation)
        const float hw = (towReady ? BoxEl : BoxAz) / MilsToRad, hh = (towReady ? BoxAz : BoxEl) / MilsToRad;
        line(bx, by, -hw, -hh, hw, -hh);
        line(bx, by, hw, -hh, hw, hh);
        line(bx, by, hw, hh, -hw, hh);
        line(bx, by, -hw, hh, -hw, -hh);
        // the nose up or down to bring the sight into it, lower left
        if (haveLos && std::fabs(losEl) >= BoxEl)
        {
            const float ax = x0 + inset + 6 * mil, ay = y1 - inset - 20 * mil;
            const float s = losEl > 0 ? 1.0f : -1.0f; // (pointing up on the screen: nose up)
            line(ax, ay, 0, 8 * s, 0, -8 * s);
            line(ax, ay, 0, -8 * s, -5, -3 * s);
            line(ax, ay, 0, -8 * s, 5, -3 * s);
        }
    }
    // the TOW's post-launch window: from 1.5 s after the launch while the
    // missile flies on its wire
    if (_guidedShot && Glob.time.toFloat() - _guidedShotAt > 1.5f)
    {
        line(bx, by, -90, -35, 90, -35);
        line(bx, by, 90, -35, 90, 35);
        line(bx, by, 90, 35, -90, 35);
        line(bx, by, -90, 35, -90, -35);
    }
    // the gunner's line-of-sight cue
    if (haveLos)
    {
        float gx, gy;
        if (toScreen(eye + los * 1000, gx, gy))
        {
            const bool stopped = pin(gx, gy);
            line(gx, gy, -14, 0, -5, 0);
            line(gx, gy, 5, 0, 14, 0);
            line(gx, gy, 0, -14, 0, -5);
            line(gx, gy, 0, 5, 0, 14);
            const bool flash = std::fmod(Glob.uiTime.toFloat() * 4, 1.0f) < 0.5f;
            if (stopped || (towMode && !towReady && flash))
            {
                cross(gx, gy);
            }
        }
    }
    // the azimuth scale along the top, the turret's pointer under it
    {
        const float sy = y0 + inset + 6 * mil, half = (x1 - x0) * 0.5f - inset;
        const float cx = (x0 + x1) * 0.5f;
        seg(cx - half, sy, cx + half, sy);
        for (const float deg : {-110.0f, -90.0f, -60.0f, -30.0f, 0.0f, 30.0f, 60.0f, 90.0f, 110.0f})
        {
            const float x = cx + deg / 110 * half;
            seg(x, sy - (deg == 0 ? 6 : 4) * mil, x, sy);
        }
        if (haveLos)
        {
            const float deg = std::clamp(losAz * 57.29578f, -110.0f, 110.0f);
            const float x = cx + deg / 110 * half;
            seg(x, sy + 1, x - 3 * mil, sy + 6 * mil);
            seg(x, sy + 1, x + 3 * mil, sy + 6 * mil);
            seg(x - 3 * mil, sy + 6 * mil, x + 3 * mil, sy + 6 * mil);
        }
    }
    // the corners: torque, range, heading, altitude
    {
        const float ch = 7 * mil, cw = ch * 0.6f, gap = cw * 0.45f;
        auto text = [&](float x, float y, const char* s, bool right)
        {
            const float width = std::strlen(s) * (cw + gap) - gap;
            float cx = right ? x - width : x;
            for (const char* c = s; *c; c++, cx += cw + gap)
            {
                DrawLetter(cx, y, cw, ch, *c, green);
            }
        };
        char buffer[16];
        const float tx0 = x0 + inset, tx1 = x1 - inset, ty0 = y0 + inset + 10 * mil, ty1 = y1 - inset - ch;
        if (const float torque = DisplayTorque(); torque >= 0)
        {
            snprintf(buffer, sizeof(buffer), "%d", static_cast<int>(std::lround(std::clamp(torque, 0.0f, 145.0f))));
            text(tx0, ty0, buffer, false);
        }
        // (L: the gunner's laser, its last minute's range; F: the fire
        // control's, to his target)
        if (_fcLasedAt >= 0 && Glob.time.toFloat() - _fcLasedAt < 60 && !_fcNoReturn && _fcRange > 0)
        {
            snprintf(buffer, sizeof(buffer), "L%d", static_cast<int>(std::lround(std::min(_fcRange, 9990.0f) / 10) * 10));
            text(tx1, ty0, buffer, true);
        }
        else if (const Target* target = GetFireTarget(); target && target->idExact)
        {
            const float range = target->idExact->Position().Distance(Position());
            if (range < 9995)
            {
                snprintf(buffer, sizeof(buffer), "F%d", static_cast<int>(std::lround(range / 10) * 10));
                text(tx1, ty0, buffer, true);
            }
        }
        const Vector3 dir = Direction();
        int heading = static_cast<int>(std::lround(std::atan2(dir.X(), dir.Z()) * 57.29578f));
        heading = (heading % 360 + 360) % 360;
        snprintf(buffer, sizeof(buffer), "%03d", heading);
        text(tx0, ty1, buffer, false);
        if (GLandscape)
        {
            const float feet = (Position().Y() - GLandscape->SurfaceYAboveWater(Position().X(), Position().Z())) * 3.2808f;
            if (feet < 1500)
            {
                snprintf(buffer, sizeof(buffer), "%d", std::max(0, static_cast<int>(std::lround(feet / 5)) * 5));
                text(tx1, ty1, buffer, true);
            }
        }
    }
    // the target locked (the gunner's sight held on it): a diamond over it,
    // stopped at the glass's edge under the X (Yev 11-22)
    const Target* fireTarget = GetFireTarget();
    if (_sightTrack || (towMode && fireTarget && fireTarget->idExact))
    {
        const Vector3 at = _sightTrack ? (_sightTarget ? _sightTarget->AimingPosition() : _sightTrackPoint)
                                       : fireTarget->idExact->AimingPosition();
        float tx, ty;
        if (toScreen(at, tx, ty))
        {
            const bool stopped = pin(tx, ty);
            line(tx, ty, 0, -14, 14, 0);
            line(tx, ty, 14, 0, 0, 14);
            line(tx, ty, 0, 14, -14, 0);
            line(tx, ty, -14, 0, 0, -14);
            if (stopped)
            {
                cross(tx, ty);
            }
        }
    }
}

// The Mi-24's pilot's gunsight (pilotSight), drawn while he looks out of the
// cockpit: amber, as its reflector sight. Its fixed reticle on the aircraft's
// axis (a 60-mil ring, an 18-mil ring and a pip, the cross ticked every 20
// mils); the moving reticle where the rockets would come down (a cross with an
// arc at its right whose length is the range to there, out to 4 km, two
// ticks on its circle marking the rockets' firing range, pilotSightRange[]:
// within it the arc is drawn whole, outside dashed); the
// missile's reticle where the gunner aims the missile (the cross alone). The
// pilot lays the fixed reticle on it; within the inner ring, a tone: the
// missile can be launched.
void Transport::DrawPilotSight()
{
    const Camera& cam = *GScene->GetCamera();
    const float w = static_cast<float>(GEngine->Width()), h = static_cast<float>(GEngine->Height());
    const float perRad = 0.5f * w * cam.InvLeft();
    const float mil = perRad * MilsToRad;
    const Matrix4 inv = cam.GetInvTransform();
    auto toScreen = [&](Vector3Par world, float& x, float& y)
    {
        const Vector3 rel = inv.FastTransform(world);
        if (rel.Z() < 1)
        {
            return false;
        }
        x = w * 0.5f + rel.X() / rel.Z() * w * 0.5f * cam.InvLeft();
        y = h * 0.5f - rel.Y() / rel.Z() * h * 0.5f * cam.InvTop();
        return true;
    };
    const PackedColor amber(Color(1.0f, 0.68f, 0.2f, 1));
    const PackedColor dim(Color(0.8f, 0.52f, 0.14f, 0.5f));
    PackedColor ink = amber;
    // the sight's glass (pilotSightGlass, its faces' texture in the cockpit
    // the pilot sees): the reticles show through it only, each line clipped to
    // its outline on the screen
    // (its faces' corners on the screen, then the outline round them all: the
    // glass is a few faces, its top rounded)
    float glass[130][2];
    int glassN = 0;
    std::pair<float, float> corners[64];
    int cornerN = 0;
    bool glassBehind = false;
    if (const RString& name = Type()->_pilotSightGlass; name.GetLength() > 0)
    {
        const int level = InsideLOD(CamInternal);
        const Shape* shape = level >= 0 ? GetShape()->Level(level) : nullptr;
        for (Offset o = shape ? shape->BeginFaces() : Offset(), e = shape ? shape->EndFaces() : Offset(); shape && o < e;
             shape->NextFace(o))
        {
            const Poly& face = shape->Face(o);
            const Texture* texture = face.GetTexture();
            if (!texture || stricmp(texture->Name(), name) != 0 || face.N() < 3)
            {
                continue;
            }
            for (int i = 0; i < face.N() && cornerN < 64; i++)
            {
                // (close to the eye: projected as near as it is)
                const Vector3 rel = inv.FastTransform(PositionModelToWorld(shape->Pos(face.GetVertex(i))));
                if (rel.Z() <= 0.01f)
                {
                    glassBehind = true;
                    continue;
                }
                corners[cornerN] = {w * 0.5f + rel.X() / rel.Z() * w * 0.5f * cam.InvLeft(), h * 0.5f - rel.Y() / rel.Z() * h * 0.5f * cam.InvTop()};
                cornerN++;
            }
        }
        // (the outline: the convex hull, Andrew's monotone chain)
        if (!glassBehind && cornerN >= 3)
        {
            std::sort(corners, corners + cornerN);
            auto cross = [](const float* o, const float* a, const std::pair<float, float>& b)
            { return (a[0] - o[0]) * (b.second - o[1]) - (a[1] - o[1]) * (b.first - o[0]); };
            int k = 0;
            for (int i = 0; i < cornerN; i++)
            {
                while (k >= 2 && cross(glass[k - 2], glass[k - 1], corners[i]) <= 0)
                {
                    k--;
                }
                glass[k][0] = corners[i].first, glass[k][1] = corners[i].second, k++;
            }
            for (int i = cornerN - 2, lower = k + 1; i >= 0; i--)
            {
                while (k >= lower && cross(glass[k - 2], glass[k - 1], corners[i]) <= 0)
                {
                    k--;
                }
                glass[k][0] = corners[i].first, glass[k][1] = corners[i].second, k++;
            }
            glassN = std::max(k - 1, 0);
        }
    }
    // (a line within the glass's outline, Cyrus-Beck: false if none of it is)
    auto clip = [&](float& x0, float& y0, float& x1, float& y1)
    {
        if (glassN < 3)
        {
            return true;
        }
        float cx = 0, cy = 0;
        for (int i = 0; i < glassN; i++)
        {
            cx += glass[i][0] / glassN, cy += glass[i][1] / glassN;
        }
        float t0 = 0, t1 = 1;
        const float dx = x1 - x0, dy = y1 - y0;
        for (int i = 0; i < glassN; i++)
        {
            const float* a = glass[i];
            const float* b = glass[(i + 1) % glassN];
            // (the edge's normal, turned towards the inside)
            float nx = -(b[1] - a[1]), ny = b[0] - a[0];
            if (nx * (cx - a[0]) + ny * (cy - a[1]) < 0)
            {
                nx = -nx, ny = -ny;
            }
            const float num = nx * (x0 - a[0]) + ny * (y0 - a[1]);
            const float den = nx * dx + ny * dy;
            if (std::fabs(den) < 1e-6f)
            {
                if (num < 0)
                {
                    return false;
                }
                continue;
            }
            const float t = -num / den;
            if (den > 0)
            {
                t0 = std::max(t0, t);
            }
            else
            {
                t1 = std::min(t1, t);
            }
            if (t0 > t1)
            {
                return false;
            }
        }
        const float ax = x0 + dx * t0, ay = y0 + dy * t0;
        x1 = x0 + dx * t1, y1 = y0 + dy * t1;
        x0 = ax, y0 = ay;
        return true;
    };
    auto seg = [&](float x0, float y0, float x1, float y1)
    {
        if (clip(x0, y0, x1, y1))
        {
            GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink);
            GEngine->DrawLine(Line2DPixel(x0 + 1, y0 + 1, x1 + 1, y1 + 1), ink, ink);
        }
    };
    auto line = [&](float cx, float cy, float x0, float y0, float x1, float y1)
    {
        seg(cx + x0 * mil, cy + y0 * mil, cx + x1 * mil, cy + y1 * mil);
    };
    auto arc = [&](float cx, float cy, float r, float from, float to, bool dashed)
    {
        const int n = std::max(4, static_cast<int>((to - from) / 0.1f));
        for (int i = 0; i < n; i++)
        {
            if (dashed && i % 2)
            {
                continue;
            }
            const float a0 = from + (to - from) * i / n, a1 = from + (to - from) * (i + 1) / n;
            line(cx, cy, std::sin(a0) * r, -std::cos(a0) * r, std::sin(a1) * r, -std::cos(a1) * r);
        }
    };
    // pilotSight 5: the A-10A's, green
    if (Type()->_pilotSight == 5)
    {
        ink = PackedColor(Color(0.35f, 1.0f, 0.45f, 0.9f));
        DrawA10Hud(cam, w, h, mil, toScreen, seg, line, arc, glass, glassN);
        return;
    }
    // pilotSight 4: the Ka-50's, green
    if (Type()->_pilotSight == 4)
    {
        ink = PackedColor(Color(0.3f, 1.0f, 0.45f, 0.9f));
        DrawKa50Hud(cam, w, h, mil, toScreen, seg, line, arc, glass, glassN);
        return;
    }
    // pilotSight 3: the AH-1F's head-up display, green
    if (Type()->_pilotSight == 3)
    {
        ink = PackedColor(Color(0.35f, 1.0f, 0.4f, 0.9f));
        DrawAH1Hud(cam, w, h, mil, toScreen, seg, line, arc, glass, glassN);
        return;
    }
    // the fixed reticle, dimmer: the moving ones read against it
    ink = dim;
    float fx, fy;
    const Vector3 eye = cam.Position();
    if (!toScreen(eye + Direction() * 1000, fx, fy))
    {
        return;
    }
    arc(fx, fy, 60, 0, 6.2831853f, false);
    arc(fx, fy, 18, 0, 6.2831853f, false);
    seg(fx - 1, fy, fx + 2, fy);
    line(fx, fy, -140, 0, -18, 0);
    line(fx, fy, 18, 0, 140, 0);
    line(fx, fy, 0, -140, 0, -18);
    line(fx, fy, 0, 18, 0, 140);
    for (int t = 20; t <= 140; t += 20)
    {
        if (t == 60)
        {
            continue;
        }
        line(fx, fy, -t, -4, -t, 4);
        line(fx, fy, t, -4, t, 4);
        line(fx, fy, -4, -t, 4, -t);
        line(fx, fy, -4, t, 4, t);
    }
    ink = amber;
    // the moving reticle: where the rockets would come down (or the cannon's
    // shells, the cannon selected)
    int rockets = -1, missiles = -1;
    for (int i = 0; i < NMagazineSlots(); i++)
    {
        const WeaponModeType* mode = GetWeaponMode(i);
        const MagazineSlot& slot = GetMagazineSlot(i);
        if (!mode || !mode->_ammo || !slot._magazine || slot._magazine->_ammo <= 0)
        {
            continue;
        }
        // (rockets load as missiles: the unguided ones)
        const AmmoType& ammo = *mode->_ammo;
        if (ammo._simulation == AmmoShotMissile && !ammo.manualControl && !ammo.irLock && !ammo.laserLock &&
            ammo.maxControlRange <= 0 && rockets < 0)
        {
            rockets = i;
        }
        // (the gunner's guided missile: wire or radio beam, the Shturm's (maxControlRange, not
        // manualControl: Yev 11-22, no tone), not a seeker's)
        if (mode->_ammo->_simulation == AmmoShotMissile && !mode->_ammo->irLock &&
            (mode->_ammo->manualControl || mode->_ammo->maxControlRange > 0) && missiles < 0)
        {
            missiles = i;
        }
    }
    // (pilotSight 2: the cannon is the pilot's, fixed: the Mi-24P's)
    if (const int selected = SelectedWeapon(); Type()->_pilotSight >= 2 && selected >= 0 && selected < NMagazineSlots())
    {
        const WeaponModeType* mode = GetWeaponMode(selected);
        const MagazineSlot& slot = GetMagazineSlot(selected);
        if (mode && mode->_ammo && slot._magazine && slot._magazine->_ammo > 0 &&
            (mode->_ammo->_simulation == AmmoShotBullet || mode->_ammo->_simulation == AmmoShotShell))
        {
            rockets = selected;
        }
    }
    // only the selected weapon's (the rockets', the cannon's, the missile's): the
    // others' marks off
    {
        const int selected = SelectedWeapon();
        if (rockets != selected)
        {
            rockets = -1;
        }
        if (missiles != selected)
        {
            missiles = -1;
        }
    }
    // (the moving marks stay within the sight's glass, as the real sight's
    // do: pinned at its edge, pilotSightField mils about the fixed reticle)
    const float field = Type()->_pilotSightField * mil;
    auto pin = [&](float& x, float& y)
    {
        const float d = std::hypot(x - fx, y - fy);
        if (d > field)
        {
            x = fx + (x - fx) * field / d;
            y = fy + (y - fy) * field / d;
        }
    };
    Vector3 impact;
    float mx, my;
    if (rockets >= 0 && PredictRocketImpact(rockets, impact) && toScreen(impact, mx, my))
    {
        pin(mx, my);
        line(mx, my, -30, 0, -6, 0);
        line(mx, my, 6, 0, 30, 0);
        line(mx, my, 0, -30, 0, -6);
        line(mx, my, 0, 6, 0, 30);
        const float range = std::min(impact.Distance(Position()), 4000.0f);
        const float minRange = Type()->_pilotSightMinRange, maxRange = Type()->_pilotSightMaxRange;
        const bool inRange = range >= minRange && range <= maxRange;
        arc(mx, my, 45, 0, 3.1415927f * range / 4000, !inRange);
        // (the firing range's ticks, outside the circle)
        for (const float mark : {minRange, maxRange})
        {
            const float a = 3.1415927f * std::min(mark, 4000.0f) / 4000;
            line(mx, my, std::sin(a) * 45, -std::cos(a) * 45, std::sin(a) * 55, -std::cos(a) * 55);
        }
    }
    // (no gunner, a seeker's missile chosen, the Su-25's: the cross on the
    // target locked, its sight held on a point the cross there; Yev 11-24)
    if (!_gunner && missiles < 0)
    {
        const int selected = SelectedWeapon();
        const WeaponModeType* mode = selected >= 0 && selected < NMagazineSlots() ? GetWeaponMode(selected) : nullptr;
        const Target* target = GetFireTarget();
        if (mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotMissile &&
            (mode->_ammo->irLock || mode->_ammo->laserLock) && (_sightTrack || (target && target->idExact)))
        {
            Vector3 aim = _sightTrack ? (_sightTarget ? _sightTarget->AimingPosition() : _sightTrackPoint)
                                      : target->idExact->AimingPosition();
            float ax, ay;
            if (toScreen(aim, ax, ay))
            {
                pin(ax, ay);
                line(ax, ay, -40, 0, -8, 0);
                line(ax, ay, 8, 0, 40, 0);
                line(ax, ay, 0, -40, 0, -8);
                line(ax, ay, 0, 8, 0, 40);
            }
        }
    }
    // the missile's reticle: where the gunner aims it; a tone once the fixed
    // reticle is on it
    bool onIt = false;
    if (missiles >= 0 && _gunner)
    {
        // the player gunner's sight line (the one his missile is kept on),
        // else his target, else where his sight (the turret's gun) looks
        Vector3 aim, from, sight;
        const Target* target = GetFireTarget();
        // (first the target locked: the cross on it, not on the nose; Yev 11-22,
        // it stayed in the middle when the pilot flew the missile)
        if (_sightTrack)
        {
            aim = _sightTarget ? _sightTarget->AimingPosition() : _sightTrackPoint;
        }
        else if (target && target->idExact && !(Gunner() && Gunner()->QIsManual()))
        {
            aim = target->idExact->AimingPosition();
        }
        else if (MissileSight(from, sight))
        {
            aim = from + sight * 2000;
        }
        else if (target && target->idExact)
        {
            aim = target->idExact->AimingPosition();
        }
        else
        {
            int gun = 0;
            for (int i = 0; i < NMagazineSlots(); i++)
            {
                const WeaponModeType* mode = GetWeaponMode(i);
                if (mode && mode->_ammo && mode->_ammo->_simulation != AmmoShotMissile)
                {
                    gun = i;
                    break;
                }
            }
            aim = PositionModelToWorld(GetWeaponPoint(missiles)) + GetWeaponDirection(gun) * 2000;
        }
        float ax, ay;
        if (toScreen(aim, ax, ay))
        {
            pin(ax, ay);
            line(ax, ay, -30, 0, -6, 0);
            line(ax, ay, 6, 0, 30, 0);
            line(ax, ay, 0, -30, 0, -6);
            line(ax, ay, 0, 6, 0, 30);
            onIt = std::hypot(ax - fx, ay - fy) < 18 * mil;
        }
    }
    if (std::getenv("GPDBG_TONE"))
    {
        static int k = 0;
        if (k++ % 60 == 0)
        {
            LOG_INFO(AI, "GPDBG tone missiles {} selected {} gunner {} onIt {} tone {}", missiles, SelectedWeapon(),
                     _gunner ? 1 : 0, onIt, _sightTone ? 1 : 0);
        }
    }
    if (onIt && !_sightTone && GSoundScene)
    {
        const ParamEntry* config = Pars.FindEntry("CfgGRBullets");
        const ParamEntry* entry = config ? config->FindEntry("seekerLock") : nullptr;
        if (entry)
        {
            _sightTone = GSoundScene->OpenAndPlay2D(GetSoundName(RString(*entry)), EffectTuning::SeekerToneVolume, 1);
            if (std::getenv("GPDBG_TONE"))
            {
                LOG_INFO(AI, "GPDBG tone opened");
            }
        }
    }
    else if (!onIt)
    {
        _sightTone.Free();
    }
}

// the sight's yaw and pitch now, kept for the turret's rate
void Transport::TrackFireControl()
{
    if (NMagazineSlots() <= 0)
    {
        return;
    }
    // (the gun's own way, as the computer's rate sensors take it: the gunner's
    // tracking or the commander's laying it from his sight alike)
    const Vector3 dir = GetWeaponDirection(std::max(SelectedWeapon(), 0));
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

void Transport::UpdateFireControl()
{
    if (!HasFireControl())
    {
        return;
    }
    TrackFireControl();
    // the lead (the M1's computer; the T-80B's 1A33 likewise: fireControl 9),
    // from the gun's rate while it is laid on, however it is laid
    if ((Type()->_fireControl == 1 || Type()->_fireControl == 9) && _fcRange > 0)
    {
        float yawRate = 0, pitchRate = 0, speed, drag;
        FireControlRound(speed, drag);
        const int selected = std::max(SelectedWeapon(), 0);
        if (selected < NMagazineSlots() && FireControlRate(FireControlRateTime, yawRate, pitchRate))
        {
            const float tof = FlightTime(SightRangeFor(GetMagazineSlot(selected)._weapon), speed, drag);
            _fcLeadX = std::clamp(yawRate * tof, -FireControlMaxLead, FireControlMaxLead);
            // (azimuth lead only, as the M1's and the M60A3's computers give: the
            // sight's pitch while laying on, put into the lead, threw rounds short)
            _fcLeadY = 0;
            (void)pitchRate;
        }
        else
        {
            _fcLeadX = _fcLeadY = 0;
        }
    }
}

bool Transport::LeadInGun() const
{
    const ParamEntry* entry = Type()->_par->FindEntry("leadInGun");
    return entry && static_cast<int>(*entry) != 0;
}

bool Transport::LaseRange()
{
    if (!CanLase() || !GScene || !GScene->GetCamera() || !GLandscape)
    {
        return false;
    }
    // the Vulcan's radar: on (ranging what is in the sight, all the time) or off
    if (Type()->_fireControl == 4)
    {
        // (the Shilka's, radarTrack: locked on what is in the sight's circle and
        // tracking it, the turret laid after it, ranged and led all the time;
        // again, let go; Yev 11-26)
        if (Type()->_par->FindEntry("radarTrack"))
        {
            if (_sightTrack)
            {
                ReleaseSight("Radar: lock released");
                _fcRadar = false;
                _fcLeadX = _fcLeadY = 0;
                return true;
            }
            const Camera& cam = *GScene->GetCamera();
            const Vector3 eye = cam.Position(), sight = cam.Direction().Normalized();
            EntityAI* best = nullptr;
            float bestAngle = 30 * MilsToRad;
            for (int i = 0; i < GWorld->NVehicles(); i++)
            {
                EntityAI* ai = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
                if (!ai || ai == this || ai->IsDammageDestroyed() || dyn_cast<Person>(ai))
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
                }
            }
            if (!best)
            {
                GlobalShowMessage(2000, "Radar: nothing in the circle to lock on");
                return false;
            }
            _fcRadar = true;
            _sightTarget = best;
            _sightTrack = true;
            _sightTrackPoint = best->AimingPosition();
            _sightTrackDir = VZero;
            GlobalShowMessage(2000, "Radar: target locked and tracked");
            return true;
        }
        _fcRadar = !_fcRadar;
        _fcLeadX = _fcLeadY = 0;
        return true;
    }
    // the T-72B's laser: once in T72LaserCooldown s (its red mark out meanwhile)
    if (Type()->_fireControl == 7 && _fcLasedAt >= 0 && Glob.time.toFloat() - _fcLasedAt < T72LaserCooldown)
    {
        return false;
    }
    const Camera& cam = *GScene->GetCamera();
    const Vector3 from = cam.Position();
    // (the T-72B's laser along its red mark, a little off the chevron's point)
    Vector3 dir = cam.Direction().Normalized();
    if (Type()->_fireControl == 7)
    {
        const float toRad = 6.2831853f / 6000.0f;
        dir = (dir + cam.DirectionAside() * (T72LaserMark[0] * toRad) - cam.DirectionUp() * (T72LaserMark[1] * toRad))
                  .Normalized();
    }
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
        _fcLasedAt = Glob.time.toFloat();
    }
    if (Type()->_fireControl == 7)
    {
        _fcLasedAt = Glob.time.toFloat(); // (the cooldown from the lasing, a return or none)
        // the UVBU: the lead from the tracking while lasing, in Soviet mils to
        // the half mil (31.5 at most), for him to lay off on the scale
        float yawRate = 0, pitchRate = 0, speed, drag;
        FireControlRound(speed, drag);
        _fcLeadMils = 0;
        _fcLeadShown = false;
        if (!_fcNoReturn && FireControlRate(FireControlTrackTime, yawRate, pitchRate))
        {
            const float tof = FlightTime(_fcRange, speed, drag);
            const float mils = yawRate * tof * (6000.0f / 6.2831853f);
            _fcLeadMils = std::clamp(std::round(mils * 2) / 2, -31.5f, 31.5f);
            _fcLeadShown = std::fabs(_fcLeadMils) >= 0.5f;
        }
        _fcLeadX = _fcLeadY = 0;
        return true;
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
            // (azimuth lead only, as the M1's and the M60A3's computers give: the
            // sight's pitch while laying on, put into the lead, threw rounds short)
            _fcLeadY = 0;
            (void)pitchRate;
        }
        else
        {
            _fcLeadX = _fcLeadY = 0;
        }
    }
    return true;
}

// The AH-64's IHADSS, its pilot's flight symbology in his right eye, green:
// the heading tape across the top (every 10 degrees, numbered every 30), the
// airspeed (knots) at the left and the radar altitude (feet) at the right,
// with its bar below 200 ft, the horizon line (gapped round the middle) as
// the aircraft pitches and rolls, the torque (%) at the lower left, and his
// line of sight's cross in the middle. The AH-64A's a little blurred, as its
// analogue display; the D's crisper.
void Transport::DrawIhadss()
{
    const float w = static_cast<float>(GEngine->Width()), h = static_cast<float>(GEngine->Height());
    const ParamEntry* kind = Type()->_par->FindEntry("pilotIhadss");
    const bool analogue = !kind || static_cast<int>(*kind) == 1;
    const PackedColor ink(Color(0.35f, 1.0f, 0.45f, analogue ? 0.75f : 0.9f));
    const PackedColor glow(Color(0.35f, 1.0f, 0.45f, 0.25f));
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        GEngine->DrawLine(Line2DPixel(x0, y0, x1, y1), ink, ink);
        if (analogue)
        {
            GEngine->DrawLine(Line2DPixel(x0 + 1, y0 + 1, x1 + 1, y1 + 1), glow, glow);
        }
    };
    static Ref<Font> font;
    if (!font)
    {
        font = GEngine->LoadFont(GetFontID("tahomaB48"));
    }
    const float size = 0.024f;
    auto text = [&](float x, float y, const char* s, int align) // (align: -1 left, 0 centre, 1 right)
    {
        if (!font)
        {
            return;
        }
        const float tw = GEngine->GetTextWidth(size, font, s);
        const float tx = align < 0 ? x / w : align > 0 ? x / w - tw : x / w - 0.5f * tw;
        GEngine->DrawText(Point2DFloat(tx, y / h - 0.5f * size), size, font, ink, s);
    };
    char s[32];
    const float cx = 0.5f * w, cy = 0.5f * h, u = h / 600.0f; // (u: a pixel at 600 lines)

    // the helmet display's field (its sight's, the PNVS's: 40 by 30 degrees): its
    // symbology kept in it, as the real IHADSS's is (Yev 11-22)
    Poseidon::AspectSettings aspect;
    GEngine->GetAspectSettings(aspect);
    const float capture = std::min(w, h * 4.0f / 3.0f) / w;
    const float seen = 0.364f * aspect.leftFOV * capture; // (the captured picture's half-width tangent)
    const float bw = floatMin(w * seen / floatMax(GScene->GetCamera()->Left(), 0.05f), w), bh = bw * 3 / 4;
    const float top = cy - 0.5f * bh;

    // the PNVS's picture (World::DrawPipScreen's, slewed after his head): a
    // box over his view, see-through, its corners rounded; the A's analogue
    // 4:3, the D's 640x480 stretched to 16:9
    // (the PNVS's picture kept apart, the screen's texture drawing it here only:
    // the cockpit screen meanwhile the TADS's; Yev 11-26, 11-27)
    Texture* picture = GWorld->PnvsOn() ? GWorld->PipTexture() : nullptr;
    if (picture)
    {
        GEngine->FlushQueues();
        GEngine->ShowKeptPip(true);
    }
    if (picture)
    {
        // (as wide on his screen as the PNVS sees, 40 degrees across, so the
        // picture lies over the ground it shows: the capture the frame's
        // middle 4:3, World::DrawPipScreen's field over the frame's width)
        // (its frame's half-width tangent 0.364 times the screen's aspect
        // factor, Camera::SetPerspectiveForView; the capture its middle 4:3;
        // the box as wide on his screen as that much of his own field)
        (void)analogue;
        const float x0 = cx - 0.5f * bw, y0 = cy - 0.5f * bh;
        float uv[4] = {0, 0, 1, 1};
        if (const ParamEntry* rect = Type()->_par->FindEntry("pipScreenUV"); rect && rect->GetSize() >= 4)
        {
            for (int i = 0; i < 4; i++)
            {
                uv[i] = (*rect)[i];
            }
        }
        if (const ParamEntry* mirror = Type()->_par->FindEntry("pipMirror"); mirror && static_cast<int>(*mirror) != 0)
        {
            std::swap(uv[0], uv[2]);
        }
        Draw2DPars pars;
        pars.mip = GEngine->TextBank()->UseMipmap(picture, 0, 0);
        pars.spec = NoZBuf | IsAlpha | IsAlphaFog | ClampU | ClampV;
        pars.SetColor(PackedColor(Color(1, 1, 1, std::getenv("GPDBG_PNVS_OPAQUE") ? 1.0f : analogue ? 0.55f : 0.65f)));
        // (in strips, each as wide as the rounded corners leave it)
        const float radius = 0.09f * bh;
        const int corner = 8;
        auto strip = [&](float ya, float yb)
        {
            const float mid = 0.5f * (ya + yb) - y0;
            const float fromEdge = std::min(mid, bh - mid);
            float inset = 0;
            if (fromEdge < radius)
            {
                const float d = radius - fromEdge;
                inset = radius - std::sqrt(std::max(radius * radius - d * d, 0.0f));
            }
            const float xa = x0 + inset, xb = x0 + bw - inset;
            const float ua = uv[0] + (uv[2] - uv[0]) * (inset / bw), ub = uv[2] - (uv[2] - uv[0]) * (inset / bw);
            const float va = uv[1] + (uv[3] - uv[1]) * ((ya - y0) / bh), vb = uv[1] + (uv[3] - uv[1]) * ((yb - y0) / bh);
            pars.uTL = picture->UToLogical(ua), pars.vTL = picture->VToLogical(va);
            pars.uTR = picture->UToLogical(ub), pars.vTR = picture->VToLogical(va);
            pars.uBL = picture->UToLogical(ua), pars.vBL = picture->VToLogical(vb);
            pars.uBR = picture->UToLogical(ub), pars.vBR = picture->VToLogical(vb);
            Rect2DAbs rect;
            rect.x = xa, rect.y = ya, rect.w = xb - xa, rect.h = yb - ya;
            GEngine->Draw2D(pars, rect);
        };
        for (int i = 0; i < corner; i++)
        {
            strip(y0 + radius * i / corner, y0 + radius * (i + 1) / corner);
        }
        strip(y0 + radius, y0 + bh - radius);
        for (int i = 0; i < corner; i++)
        {
            strip(y0 + bh - radius + radius * i / corner, y0 + bh - radius + radius * (i + 1) / corner);
        }
        GEngine->FlushQueues();
        GEngine->ShowKeptPip(false);
    }
    // (the symbology over the PNVS's picture too)
    if (!GWorld->IhadssOn() && !GWorld->PnvsOn())
    {
        return;
    }

    // the heading tape
    const Vector3 fwd = Direction();
    const float heading = std::fmod(std::atan2(fwd.X(), fwd.Z()) * (180.0f / H_PI) + 360.0f, 360.0f);
    const float tapeY = top + 0.08f * bh, perDeg = 0.42f * bw / 30.0f;
    for (int d = static_cast<int>(heading) - 30; d <= static_cast<int>(heading) + 30; d++)
    {
        if (d % 10 != 0)
        {
            continue;
        }
        const float x = cx + (d - heading) * perDeg;
        const int deg = (d % 360 + 360) % 360;
        line(x, tapeY, x, tapeY + (deg % 30 == 0 ? 10 : 6) * u);
        if (deg % 30 == 0)
        {
            const char* named = deg == 0 ? "N" : deg == 90 ? "E" : deg == 180 ? "S" : deg == 270 ? "W" : nullptr;
            snprintf(s, sizeof(s), "%s", named ? named : std::to_string(deg / 10).c_str());
            text(x, tapeY - 12 * u, s, 0);
        }
    }
    line(cx, tapeY + 13 * u, cx - 5 * u, tapeY + 20 * u);
    line(cx, tapeY + 13 * u, cx + 5 * u, tapeY + 20 * u);

    // airspeed and radar altitude
    const float knots = Speed().Size() * 1.9438f;
    const float ground = GLandscape->SurfaceYAboveWater(Position().X(), Position().Z());
    const float feet = std::max(Position().Y() - ground + (GetShape() ? GetShape()->Min().Y() : 0), 0.0f) * 3.2808f;
    snprintf(s, sizeof(s), "%d", static_cast<int>(knots + 0.5f));
    text(cx - 0.4f * bw, cy, s, 1);
    snprintf(s, sizeof(s), "%d", feet < 50 ? static_cast<int>(feet + 0.5f) : static_cast<int>(feet / 10 + 0.5f) * 10);
    text(cx + 0.4f * bw, cy, s, -1);
    if (feet < 200)
    {
        // (its bar: 0 at the bottom, 200 ft at the top)
        const float bx = cx + 0.36f * bw, barTop = cy - 60 * u, bottom = cy + 60 * u;
        line(bx, barTop, bx, bottom);
        const float level = bottom - (bottom - barTop) * std::clamp(feet / 200.0f, 0.0f, 1.0f);
        line(bx - 4 * u, level, bx - 4 * u, bottom);
        line(bx - 2 * u, level, bx - 2 * u, bottom);
    }
    // torque
    snprintf(s, sizeof(s), "%d%%", static_cast<int>(std::clamp(DisplayTorque(), 0.0f, 130.0f) + 0.5f));
    text(cx - 0.4f * bw, cy + 0.3f * bh, s, 1);

    // the horizon: pitched and rolled with the aircraft, gapped round the middle
    const Camera& cam = *GScene->GetCamera();
    const float perRad = 0.5f * w * cam.InvLeft();
    const Vector3 up = DirectionUp();
    const float pitch = std::asin(std::clamp(fwd.Y(), -1.0f, 1.0f));
    const Vector3 aside = DirectionAside();
    const float roll = std::atan2(aside.Y(), up.Y());
    const float hy = cy + pitch * perRad;
    const float ca = std::cos(roll), sa = std::sin(roll);
    for (int side : {-1, 1})
    {
        const float a = 40 * u * side, b = 140 * u * side;
        line(cx + a * ca, hy + a * sa, cx + b * ca, hy + b * sa);
    }
    // (more of the real IHADSS's, TM 1-1520-238-10 table 4-1, Yev 11-22)
    const float perRadY = 0.5f * h * cam.InvTop();
    const Matrix4 toCam = cam.GetInvTransform();
    auto project = [&](Vector3Par world, float& sx, float& sy)
    {
        const Vector3 l = toCam.FastTransform(world);
        if (l.Z() < 0.5f)
        {
            return false;
        }
        sx = cx + l.X() / l.Z() * perRad, sy = cy - l.Y() / l.Z() * perRadY;
        // (only what is in the display's field)
        return std::fabs(sx - cx) < 0.5f * bw && std::fabs(sy - cy) < 0.5f * bh;
    };
    auto dashed = [&](float x0, float y0, float x1, float y1)
    {
        for (int i = 0; i < 6; i += 2)
        {
            line(x0 + (x1 - x0) * i / 6, y0 + (y1 - y0) * i / 6, x0 + (x1 - x0) * (i + 1) / 6, y0 + (y1 - y0) * (i + 1) / 6);
        }
    };
    // "FLIR" over the torque with the PNVS on
    if (GWorld->PnvsOn())
    {
        text(cx - 0.4f * bw, cy + 0.22f * bh, "FLIR", 1);
    }
    // the vertical speed: a pointer on the radar altitude's scale's left, a
    // thousand feet a minute either way
    {
        const float fpm = std::clamp(Speed().Y() * 196.85f, -1000.0f, 1000.0f);
        const float bx = cx + 0.36f * bw - 10 * u, y = cy - fpm / 1000.0f * 60 * u;
        line(bx, y, bx - 6 * u, y - 4 * u);
        line(bx, y, bx - 6 * u, y + 4 * u);
        line(bx - 6 * u, y - 4 * u, bx - 6 * u, y + 4 * u);
        for (int t : {-1000, -500, 500, 1000})
        {
            const float ty = cy - t / 1000.0f * 60 * u;
            line(bx + 2 * u, ty, bx + 5 * u, ty);
        }
    }
    // the velocity vector: from his reticle, the ground speed over the nose
    // (forward up, right right), 60 knots its full length; the acceleration
    // cue a small circle at its tip
    {
        const Vector3 v = DirectionWorldToModel(Speed());
        const float full = 60.0f / 1.9438f, len = 90 * u;
        float tx = std::clamp(v.X() / full, -1.0f, 1.0f) * len, ty = -std::clamp(v.Z() / full, -1.0f, 1.0f) * len;
        if (std::fabs(tx) + std::fabs(ty) > 2 * u)
        {
            line(cx, cy, cx + tx, cy + ty);
        }
        const int n = 10;
        for (int i = 0; i < n; i++)
        {
            const float a0 = 6.2831853f * i / n, a1 = 6.2831853f * (i + 1) / n;
            line(cx + tx + std::cos(a0) * 3 * u, cy + ty + std::sin(a0) * 3 * u, cx + tx + std::cos(a1) * 3 * u,
                 cy + ty + std::sin(a1) * 3 * u);
        }
    }
    // the skid ball between its two lines, low in the middle: out to the side
    // as the aircraft slips
    {
        const Vector3 v = DirectionWorldToModel(Speed());
        const float slip = v.Size() > 2 ? std::clamp(v.X() / v.Size() * 3, -1.0f, 1.0f) : 0.0f;
        const float by = cy + 0.2f * bh;
        line(cx - 8 * u, by - 5 * u, cx - 8 * u, by + 5 * u);
        line(cx + 8 * u, by - 5 * u, cx + 8 * u, by + 5 * u);
        const float bx = cx + slip * 24 * u;
        for (int i = 0; i < 8; i++)
        {
            const float a0 = 6.2831853f * i / 8, a1 = 6.2831853f * (i + 1) / 8;
            line(bx + std::cos(a0) * 4 * u, by + std::sin(a0) * 4 * u, bx + std::cos(a1) * 4 * u, by + std::sin(a1) * 4 * u);
        }
    }
    // the field of regard: the sensor's limits a box low in the middle (120
    // degrees either way, 30 up, 60 down), in it where he looks, a small box
    // (the head tracker), and where the lock is, a dot
    {
        const float fx = cx, fy = cy + 0.33f * bh, hw = 0.09f * bw, hh = hw * 90.0f / 240.0f;
        const float top = fy - hh * (30.0f / 45.0f), bottom = fy + hh * (60.0f / 45.0f);
        line(fx - hw, top, fx + hw, top);
        line(fx - hw, bottom, fx + hw, bottom);
        line(fx - hw, top, fx - hw, bottom);
        line(fx + hw, top, fx + hw, bottom);
        auto inBox = [&](Vector3Par world, float& bx, float& by)
        {
            const Vector3 d = DirectionWorldToModel(world).Normalized();
            const float az = std::atan2(d.X(), d.Z()) * (180.0f / H_PI), el = std::asin(std::clamp(d.Y(), -1.0f, 1.0f)) * (180.0f / H_PI);
            bx = fx + std::clamp(az / 120.0f, -1.0f, 1.0f) * hw;
            by = fy - std::clamp(el, -60.0f, 30.0f) / 45.0f * hh;
        };
        float hx, hy2;
        inBox(cam.Direction(), hx, hy2);
        line(hx - 3 * u, hy2 - 2 * u, hx + 3 * u, hy2 - 2 * u);
        line(hx - 3 * u, hy2 + 2 * u, hx + 3 * u, hy2 + 2 * u);
        line(hx - 3 * u, hy2 - 2 * u, hx - 3 * u, hy2 + 2 * u);
        line(hx + 3 * u, hy2 - 2 * u, hx + 3 * u, hy2 + 2 * u);
        Vector3 at;
        const bool locked = _sightTrack;
        if (locked)
        {
            at = _sightTarget ? _sightTarget->AimingPosition() : _sightTrackPoint;
            float lx, ly;
            inBox(at - cam.Position(), lx, ly);
            line(lx - 1, ly, lx + 1, ly);
            line(lx, ly - 1, lx, ly + 1);
            // (and the cued line of sight: a dashed cross on it where it is in view)
            float sx, sy;
            if (project(at, sx, sy))
            {
                dashed(sx - 18 * u, sy, sx - 5 * u, sy);
                dashed(sx + 5 * u, sy, sx + 18 * u, sy);
                dashed(sx, sy - 18 * u, sx, sy - 5 * u);
                dashed(sx, sy + 5 * u, sx, sy + 18 * u);
            }
        }
    }
    // the weapon in hand: rockets' steering cursor, an I-beam where the nose
    // points (the rockets go that way: turned till it is on his reticle);
    // missiles' constraints box round his reticle, solid inside their limits,
    // dashed outside, large when locked; and the high action display's line
    {
        const int slot = SelectedWeapon();
        const WeaponModeType* mode = slot >= 0 && slot < NMagazineSlots() ? GetWeaponMode(slot) : nullptr;
        const AmmoType* ammo = mode ? mode->_ammo : nullptr;
        const Magazine* magazine = slot >= 0 && slot < NMagazineSlots() ? GetMagazineSlot(slot)._magazine.GetRef() : nullptr;
        const char* weapon = "PGUN";
        // (rockets load as unguided missiles: Yev 11-22, the Hydras showed no pip)
        const bool guided = ammo && (ammo->manualControl || ammo->irLock || ammo->laserLock || ammo->maxControlRange > 0);
        const bool rockets = ammo && (ammo->_simulation == AmmoShotRocket || (ammo->_simulation == AmmoShotMissile && !guided));
        // (a pip: a small circle with a dot, where the round will come down)
        auto pip = [&](float x, float y, float r)
        {
            for (int i = 0; i < 12; i++)
            {
                const float a0 = 6.2831853f * i / 12, a1 = 6.2831853f * (i + 1) / 12;
                line(x + std::cos(a0) * r, y + std::sin(a0) * r, x + std::cos(a1) * r, y + std::sin(a1) * r);
            }
            line(x - 1, y, x + 1, y);
        };
        if (rockets)
        {
            weapon = "PRKT";
            float nx, ny;
            if (project(cam.Position() + GetWeaponDirection(slot) * 1000.0f, nx, ny))
            {
                const float half = 16 * u;
                line(nx, ny - half, nx, ny + half);
                line(nx - 6 * u, ny - half, nx + 6 * u, ny - half);
                line(nx - 6 * u, ny + half, nx + 6 * u, ny + half);
            }
            // (where they would come down now)
            Vector3 impact;
            if (PredictRocketImpact(slot, impact) && project(impact, nx, ny))
            {
                pip(nx, ny, 7 * u);
            }
        }
        else if (ammo && ammo->_simulation != AmmoShotMissile)
        {
            // the gun's pip: where its rounds come down (the ground along the
            // gun), else 1000 m along it
            Vector3 impact;
            float gx, gy;
            const bool down = PredictRocketImpact(slot, impact) && impact.Distance(Position()) < 4000;
            if (project(down ? impact : PositionModelToWorld(GetWeaponPoint(slot)) + GetWeaponDirection(slot) * 1000.0f, gx, gy))
            {
                pip(gx, gy, 5 * u);
                line(gx - 10 * u, gy, gx - 6 * u, gy);
                line(gx + 6 * u, gy, gx + 10 * u, gy);
            }
        }
        else if (ammo && ammo->_simulation == AmmoShotMissile)
        {
            weapon = "PMSL";
            // (locked: the sight held on it, or the missile's own lock, the
            // Longbow's radar Hellfire's: a diamond over the target)
            const Target* locked0 = GetFireTarget();
            const bool locked = _sightTrack || (locked0 && locked0->idExact);
            if (!_sightTrack && locked0 && locked0->idExact)
            {
                float lx, ly;
                if (project(locked0->idExact->AimingPosition(), lx, ly))
                {
                    const float d = 12 * u;
                    line(lx, ly - d, lx + d, ly);
                    line(lx + d, ly, lx, ly + d);
                    line(lx, ly + d, lx - d, ly);
                    line(lx - d, ly, lx, ly - d);
                }
            }
            const Vector3 look = DirectionWorldToModel(cam.Direction()).Normalized();
            const bool inside = std::fabs(std::atan2(look.X(), look.Z())) < 20.0f * (H_PI / 180.0f);
            const float bw2 = (locked ? 40 : 22) * u, bh2 = (locked ? 30 : 16) * u;
            auto edge = [&](float x0, float y0, float x1, float y1) { inside ? line(x0, y0, x1, y1) : dashed(x0, y0, x1, y1); };
            edge(cx - bw2, cy - bh2, cx + bw2, cy - bh2);
            edge(cx - bw2, cy + bh2, cx + bw2, cy + bh2);
            edge(cx - bw2, cy - bh2, cx - bw2, cy + bh2);
            edge(cx + bw2, cy - bh2, cx + bw2, cy + bh2);
        }
        // the high action display: sight, range (its source), weapon, rounds
        const float hadY = cy + 0.45f * bh;
        text(cx - 0.4f * bw, hadY, GWorld->PnvsOn() ? "P-NVS" : "P-HMD", -1);
        if (_fcRange > 0)
        {
            snprintf(s, sizeof(s), "%s%d", _fcNoReturn ? "M" : "*", static_cast<int>(_fcRange));
        }
        else
        {
            snprintf(s, sizeof(s), "%s", "M----");
        }
        text(cx - 0.12f * bw, hadY, s, 0);
        text(cx + 0.12f * bw, hadY, weapon, 0);
        if (magazine)
        {
            snprintf(s, sizeof(s), "%d", static_cast<int>(magazine->_ammo));
            text(cx + 0.4f * bw, hadY, s, 1);
        }
        if (_sightTrack)
        {
            text(cx - 0.4f * bw, hadY - 0.07f * bh, _sightTarget ? "TARGET LOCKED" : "TARGET STORED", -1);
        }
    }
    // his line of sight
    line(cx - 14 * u, cy, cx - 4 * u, cy);
    line(cx + 4 * u, cy, cx + 14 * u, cy);
    line(cx, cy - 14 * u, cx, cy - 4 * u);
    line(cx, cy + 4 * u, cx, cy + 14 * u);
}

void Transport::DrawFireControl()
{
    // (a Soviet sight's figures round: the BRDM's, the T-72B's, the BMPs', the
    // T-80B's, the T-55's, the Mi-24's)
    struct RoundDigits
    {
        explicit RoundDigits(int fc)
        {
            GRoundDigits = fc == 5 || fc == 7 || fc == 8 || fc == 9 || fc == 12 || fc == 14;
        }
        ~RoundDigits() { GRoundDigits = false; }
    } roundDigits(Type()->_fireControl);
    // the AH-64's pilot's helmet sight on (the optics key: World::IhadssOn)
    if ((GWorld->IhadssOn() || GWorld->PnvsOn()) && GWorld->GetCameraType() == CamInternal && GWorld->CameraOn() == this && GScene &&
        GScene->GetCamera() && GWorld->FocusOn() && (GWorld->FocusOn()->GetPerson() == _driver || GWorld->FocusOn()->GetPerson() == _gunner))
    {
        DrawIhadss();
    }
    // the pilot's gunsight, looking out of the cockpit (the gunner's own sight
    // below: the Mi-24's, the AH-1's)
    if (Type()->_pilotSight && GWorld->FocusOn() && GWorld->FocusOn()->GetPerson() != _gunner)
    {
        if (GWorld->GetCameraType() == CamInternal && GWorld->CameraOn() == this && GScene && GScene->GetCamera() &&
            GWorld->FocusOn()->GetPerson() == _driver)
        {
            DrawPilotSight();
        }
        // (the Ka-50's pilot in his sight: the Shkval's own picture marks)
        else if (Type()->_pilotSight == 4 && GWorld->GetCameraType() == CamGunner && GWorld->CameraOn() == this &&
                 GScene && GScene->GetCamera() && GWorld->FocusOn()->GetPerson() == _driver)
        {
            const float h = GEngine->Height(), w = GEngine->Width();
            DrawShkvalReticle(w, h, h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f));
        }
        else
        {
            _sightTone.Free();
        }
        return;
    }
    // the commander out at his machine gun, aiming along it: its collimator (not
    // a gun with sights of its own: the M1s' M2, its iron sights its optics model)
    const ParamEntry* gunSight = Type()->_par->FindEntry("commanderGunOpticsModel");
    const bool collimator = !gunSight || stricmp(RString(*gunSight), "optika_empty") == 0;
    if (collimator && GWorld->GetCameraType() == CamGunner && GWorld->CameraOn() == this && GScene && GScene->GetCamera() &&
        GWorld->FocusOn() && GWorld->FocusOn()->GetPerson() == _commander && CommanderOutAtGun())
    {
        const float h = GEngine->Height(), w = GEngine->Width();
        const float perRad = h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f);
        DrawCollimatorSight(w, h, perRad);
        return;
    }
    // the commander at his gun from inside, in his periscope laid with it: its
    // reticle (commanderGunReticle 1, the M60A3's M36E1)
    if (const ParamEntry* reticle = Type()->_par->FindEntry("commanderGunReticle");
        reticle && static_cast<int>(*reticle) == 1 && GWorld->GetCameraType() == CamGunner && GWorld->CameraOn() == this &&
        GScene && GScene->GetCamera() && GWorld->FocusOn() && GWorld->FocusOn()->GetPerson() == _commander &&
        IsCommanderHidden() && CommanderGunFromInside())
    {
        const float h = GEngine->Height(), w = GEngine->Width();
        DrawM36E1Sight(w, h, h * 0.5f / std::max(GScene->GetCamera()->Top(), 0.01f));
        return;
    }
    // the M1A2's commander in his CITV: its display's symbology
    if (GWorld->GetCameraType() == CamGunner && GWorld->CameraOn() == this && GScene && GScene->GetCamera() &&
        GWorld->FocusOn() && GWorld->FocusOn()->GetPerson() == _commander)
    {
        float gunYaw = 0, citvYaw = 0;
        int mode = 0;
        // (both his sights down, the M1A2's CITV and the gunner's: nothing to see)
        if (CommanderBlind())
        {
            const MipInfo mip = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
            GEngine->Draw2D(mip, PackedColor(Color(0, 0, 0, 1)), Rect2DAbs(0, 0, GEngine->Width(), GEngine->Height()));
            return;
        }
        if (CitvSymbology(gunYaw, citvYaw, mode))
        {
            DrawCitvSight(GEngine->Width(), GEngine->Height(), gunYaw, citvYaw, mode);
            return;
        }
    }
    if (!HasFireControl() || GWorld->GetCameraType() != CamGunner || GWorld->CameraOn() != this || !GScene ||
        !GScene->GetCamera())
    {
        return;
    }
    AIUnit* unit = GWorld->FocusOn();
    // (the commander through the gunner's sight: its reticle as the gunner sees it)
    if (!unit || (unit->GetPerson() != _gunner && !(unit->GetPerson() == _commander && CommanderInGunnerSight())))
    {
        return;
    }
    if (const char* at = std::getenv("GPDBG_LASE"); at && Glob.time.toFloat() > std::atof(at) && _fcLasedAt < 0)
    {
        LaseRange();
        LOG_INFO(AI, "GPDBG lased {:.0f} (no return {})", _fcRange, _fcNoReturn);
    }
    // (tests: the gunner's selected gun fired once at this time, as his trigger would)
    if (const char* at = std::getenv("GPDBG_FIRE"))
    {
        static float firedAt = -1;
        const float now = Glob.time.toFloat();
        if (now > std::atof(at) && firedAt < 0)
        {
            firedAt = now;
            const bool fired = FireWeapon(std::max(SelectedWeapon(), 0), nullptr);
            LOG_INFO(AI, "GPDBG fired {} range {:.0f} lead {:.4f} gun lead {:.4f}", fired, _fcRange, _fcLeadX, GunLead());
        }
    }
    const Camera& cam = *GScene->GetCamera();
    const float w = static_cast<float>(GEngine->Width()), h = static_cast<float>(GEngine->Height());
    const float perRad = 0.5f * w * cam.InvLeft();
    const float mil = perRad * MilsToRad; // pixels per mil
    // (through a thermal sight: the sight's black surround, drawn before the
    // FLIR picture is made and coloured by it, black again over it, its rim
    // soft as the eyepiece's)
    // (not the AH-64's TADS, fire control 11, nor the TOW's ITAS, 6: their
    // pictures square, as by day; Yev 11-25)
    if (GEngine->GetThermal() && !BackupSight(_gunner) && Type()->_fireControl != 11 && Type()->_fireControl != 6)
    {
        DrawThermalSurround(w, h);
    }
    // (his day sight shot away: his backup's picture; the T-80's night
    // channel's reticle as the T-72's)
    if (const int backup = BackupSight(_gunner))
    {
        if (backup == 2)
        {
            DrawGASSight(w, h, perRad);
            return;
        }
        if (Type()->_fireControl == 9)
        {
            DrawTPDK1Sight(w, h, perRad);
            return;
        }
    }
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
    if (Type()->_fireControl == 5)
    {
        DrawPZ2Sight(w, h, mil, perRad);
        return;
    }
    if (Type()->_fireControl == 6)
    {
        DrawITASSight(w, h);
        return;
    }
    if (Type()->_fireControl == 15)
    {
        DrawStrelaSight(w, h, mil);
        return;
    }
    if (Type()->_fireControl == 7)
    {
        DrawTPDK1Sight(w, h, perRad);
        return;
    }
    // (the T-55's TSh2B-32P, fireControl 14: the same kind of picture, its
    // rounds' scales against their indices, the range set on the dial)
    if (Type()->_fireControl == 14)
    {
        DrawTSh2Sight(w, h, perRad);
        return;
    }
    if (Type()->_fireControl == 8)
    {
        DrawBPKSight(w, h, perRad);
        return;
    }
    if (Type()->_fireControl == 9)
    {
        Draw1G42Sight(w, h, perRad);
        return;
    }
    if (Type()->_fireControl == 10)
    {
        if (_fcDirect && HasDirectTelescope())
        {
            DrawHowitzerTelescope(w, h, perRad);
            return;
        }
        DrawMortarSight(w, h, perRad);
        return;
    }
    // (an attack helicopter's gunner's: the AH-64's TADS, the Mi-24's Raduga,
    // the AH-1's TSU)
    if (Type()->_fireControl >= 11 && Type()->_fireControl <= 13)
    {
        DrawHeliGunnerSight(w, h, perRad);
        return;
    }
    DrawM32Reticle(w, h, mil, perRad);
}

} // namespace Poseidon

namespace Poseidon
{
// The player gunner in the TOW's ITAS (fireControl 6): looking at its display,
// none of the launcher (its eye inside the sight's housing) in the picture;
// a howitzer's gunner at his sights likewise, the cradle and shield beside
// his eye not across his view
bool Transport::HidesSelfInOptics() const
{
    if (Type()->_fireControl != 6 && !HasDirectTelescope())
    {
        return false;
    }
    AIUnit* unit = GWorld->FocusOn();
    return unit && unit->GetPerson() == _gunner;
}
// The M1's gunner's sight's reticle (the M32's), the range below it: in his
// sight, and on the M1A2's commander's screen with its CITV down
void Transport::DrawM32Reticle(float w, float h, float mil, float perRad)
{
    // the reticle, drawn back by the lead (the M1A2's: left on the target, the
    // lead in the gun)
    const bool leadInGun = LeadInGun();
    const float cx = w * 0.5f - (leadInGun ? 0 : _fcLeadX) * perRad, cy = h * 0.5f + (leadInGun ? 0 : _fcLeadY) * perRad;
    const bool thermal = GEngine->GetThermal() != 0;
    const PackedColor color(thermal ? Color(0.4f, 1.0f, 0.35f, 1) : Color(1.0f, 0.12f, 0.08f, 1));
    auto line = [&](float x0, float y0, float x1, float y1)
    {
        // (mils, right and down from the reticle's centre; two pixels thick)
        const Line2DPixel l(cx + x0 * mil, cy + y0 * mil, cx + x1 * mil, cy + y1 * mil);
        const bool flat = std::fabs(y1 - y0) < std::fabs(x1 - x0);
        // (two pixels thick; on the commander's screen four)
        for (int d = _pipThick ? -2 : 0; d <= (_pipThick ? 2 : 1); d++)
        {
            GEngine->DrawLine(Line2DPixel(l.beg.x + (flat ? 0 : d), l.beg.y + (flat ? d : 0), l.end.x + (flat ? 0 : d),
                                          l.end.y + (flat ? d : 0)),
                              color, color);
        }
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

namespace Poseidon
{
float Transport::SeekerGimbal() const
{
    if (!Type()->_par || !Type()->_par->FindEntry("pilotSightLockView"))
    {
        return 0;
    }
    float degrees = 30;
    if (const ParamEntry* g = Type()->_par->FindEntry("pilotSightGimbal"))
    {
        degrees = *g;
    }
    return degrees * (H_PI / 180.0f);
}
} // namespace Poseidon
