#pragma once

// A helicopter's cockpit screens (config mfdPages, the MH-60K's): what is
// drawn on them, worked out from how it flies. Two pages, 172 by 100 units
// each, y down: the flight page (attitude, heading, speed, altitude, climb)
// and the systems page (torque, rotor, fuel, what is damaged, gun and cabin).
// Everything is a filled convex shape, the figures' strokes too, so that a
// page looks the same in the game and drawn by a test.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace Poseidon::MfdPages
{
constexpr float Width = 172, Height = 100;
// where the pages are in the screens' texture: one over the other, as wide as
// their shape needs of a 4:3 picture (the MH-60K's model has the same figures)
constexpr float PageU = 0.645f, PageV = 0.5f;

struct Flight
{
    float pitch = 0, roll = 0; // degrees; nose up, right side down
    float heading = 0;         // degrees from north
    float knots = 0;
    float radarFeet = 0, baroFeet = 0; // over what is below, over the sea
    float climb = 0;                   // feet a minute
    float torque = 0, rotor = 0, fuel = 0; // 1: a hundred percent
    float engineHit = 0, mainRotorHit = 0, tailRotorHit = 0, hullHit = 0, avionicsHit = 0; // 0 to 1
    bool engineOut = false;
    int rounds = -1; // its gun's (-1: no gun)
    const char* gun = "GUN"; // (what they are: its gun, its rockets)
    int aboard = 0, seats = 0;
};

enum class Ink
{
    Black,
    Sky,
    Ground,
    White,
    Green,
    Dim,
    Yellow,
    Red,
    Cyan
};

struct Pt
{
    float x, y;
};
struct Patch
{
    Ink ink;
    std::vector<Pt> points; // convex
};
using Page = std::vector<Patch>;

// whether its corners run clockwise as seen (y down)
inline bool Clockwise(const Patch& shape)
{
    float twice = 0;
    for (size_t i = 0; i < shape.points.size(); i++)
    {
        const Pt &a = shape.points[i], &b = shape.points[(i + 1) % shape.points.size()];
        twice += a.x * b.y - b.x * a.y;
    }
    return twice >= 0;
}

inline void Line(Page& page, Ink ink, Pt a, Pt b, float thick = 0.7f)
{
    const float dx = b.x - a.x, dy = b.y - a.y, l = std::hypot(dx, dy);
    if (l < 1e-4f)
    {
        return;
    }
    // (drawn out by half its thickness at each end: corners closed)
    const float k = thick * 0.5f / l, ex = dx * k, ey = dy * k, nx = -ey, ny = ex;
    page.push_back({ink,
                    {{a.x - ex + nx, a.y - ey + ny},
                     {b.x + ex + nx, b.y + ey + ny},
                     {b.x + ex - nx, b.y + ey - ny},
                     {a.x - ex - nx, a.y - ey - ny}}});
}

inline void Rect(Page& page, Ink ink, float x0, float y0, float x1, float y1)
{
    page.push_back({ink, {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}}});
}

inline void Frame(Page& page, Ink ink, float x0, float y0, float x1, float y1, float thick = 0.7f)
{
    Line(page, ink, {x0, y0}, {x1, y0}, thick);
    Line(page, ink, {x1, y0}, {x1, y1}, thick);
    Line(page, ink, {x1, y1}, {x0, y1}, thick);
    Line(page, ink, {x0, y1}, {x0, y0}, thick);
}

// a character's strokes: polylines, a pair of digits a point (column 0 to 4, row
// 0 to 6), a space between two
inline const char* Glyph(char c)
{
    switch (c)
    {
        case '0': return "103041453616050110";
        case '1': return "112026 1636";
        case '2': return "01103041420646";
        case '3': return "0110304142334445361605 1333";
        case '4': return "36300444";
        case '5': return "400002324345361605";
        case '6': return "30100105163645433202";
        case '7': return "004016";
        case '8': return "103041423313020110 1304051636454433";
        case '9': return "43130201103041453616";
        case 'A': return "0602204246 0444";
        case 'B': return "000636454433 0030414233 0333";
        case 'C': return "4130100105163645";
        case 'D': return "00062644422000";
        case 'E': return "40000646 0333";
        case 'F': return "400006 0333";
        case 'G': return "41301001051636454424";
        case 'H': return "0006 4046 0343";
        case 'I': return "1030 2026 1636";
        case 'K': return "0006 400346";
        case 'L': return "000646";
        case 'M': return "0600234046";
        case 'N': return "06004640";
        case 'O': return "103041453616050110";
        case 'P': return "06003041423303";
        case 'Q': return "103041453616050110 2446";
        case 'R': return "06003041423303 2346";
        case 'S': return "413010010213334445361605";
        case 'T': return "0040 2026";
        case 'U': return "000516364540";
        case 'V': return "002640";
        case 'W': return "0016233640";
        case 'X': return "0046 4006";
        case 'Y': return "002340 2326";
        case '-': return "0343";
        case '+': return "0343 2125";
        case '/': return "0640";
        case '%': return "0640 0010110100 3545463635";
        case '.': return "1626";
        default: return "";
    }
}

// a glyph's polylines
inline std::vector<std::vector<Pt>> Strokes(char c)
{
    std::vector<std::vector<Pt>> lines(1);
    for (const char* s = Glyph(c); *s; s++)
    {
        if (*s == ' ')
        {
            lines.emplace_back();
            continue;
        }
        lines.back().push_back({static_cast<float>(s[0] - '0'), static_cast<float>(s[1] - '0')});
        s++;
    }
    return lines;
}

// `h` high, its middle at `y`; `align`: -1 from x on, 0 about it, 1 up to it
inline float TextWidth(const char* text, float h)
{
    return std::strlen(text) * h * 0.86f - h * 0.24f;
}
inline void Text(Page& page, Ink ink, float x, float y, float h, const char* text, int align = -1)
{
    const float width = TextWidth(text, h), sx = h * 0.62f / 4, sy = h / 6;
    float left = align < 0 ? x : align > 0 ? x - width : x - width * 0.5f;
    for (const char* c = text; *c; c++, left += h * 0.86f)
    {
        for (const auto& line : Strokes(*c))
        {
            for (size_t i = 1; i < line.size(); i++)
            {
                Line(page, ink, {left + line[i - 1].x * sx, y - h * 0.5f + line[i - 1].y * sy},
                     {left + line[i].x * sx, y - h * 0.5f + line[i].y * sy}, std::max(0.6f, h * 0.12f));
            }
        }
    }
}

// what of a convex shape is on the side of the line a*x + b*y >= c
inline std::vector<Pt> Cut(const std::vector<Pt>& shape, float a, float b, float c)
{
    std::vector<Pt> out;
    for (size_t i = 0; i < shape.size(); i++)
    {
        const Pt p = shape[i], q = shape[(i + 1) % shape.size()];
        const float dp = a * p.x + b * p.y - c, dq = a * q.x + b * q.y - c;
        if (dp >= 0)
        {
            out.push_back(p);
        }
        if ((dp >= 0) != (dq >= 0))
        {
            const float t = dp / (dp - dq);
            out.push_back({p.x + (q.x - p.x) * t, p.y + (q.y - p.y) * t});
        }
    }
    return out;
}

// the attitude's window, its middle and how far a degree of pitch is on it
constexpr float AttX0 = 44, AttX1 = 128, AttY0 = 17, AttY1 = 85;
constexpr float AttX = 86, AttY = 51, PerDegree = 1.25f;

// Where on the page a point of the world's sphere ahead is: `along` units
// along the horizon, `up` degrees over it (the horizon falls as the nose
// rises, and turns against the roll)
inline Pt OnAttitude(const Flight& f, float along, float up)
{
    const float r = f.roll * 3.14159265f / 180, c = std::cos(r), s = std::sin(r), v = (up - f.pitch) * PerDegree;
    return {AttX + along * c - v * s, AttY - along * s - v * c};
}

inline int Whole(float v) { return static_cast<int>(std::lround(v)); }
inline int HeadingOf(float degrees) { return ((Whole(degrees) % 360) + 360) % 360; }

inline Ink TorqueInk(float torque) { return torque > 1.1f ? Ink::Red : torque > 1.0f ? Ink::Yellow : Ink::Green; }
inline Ink RotorInk(float rotor) { return rotor < 0.85f ? Ink::Red : rotor < 0.95f ? Ink::Yellow : Ink::Green; }
inline Ink FuelInk(float fuel) { return fuel < 0.1f ? Ink::Red : fuel < 0.25f ? Ink::Yellow : Ink::Green; }

// a part's state by its damage
inline Ink StateInk(float hit) { return hit >= 0.9f ? Ink::Red : hit >= 0.2f ? Ink::Yellow : Ink::Green; }
inline const char* StateText(float hit) { return hit >= 0.9f ? "FAIL" : hit >= 0.2f ? "DMG" : "OK"; }

inline Page FlightPage(const Flight& f)
{
    Page page;
    char s[24];
    Rect(page, Ink::Black, 0, 0, Width, Height);
    // the sky over the horizon, the ground under it
    const std::vector<Pt> window{{AttX0, AttY0}, {AttX1, AttY0}, {AttX1, AttY1}, {AttX0, AttY1}};
    {
        const Pt on = OnAttitude(f, 0, 0), over = OnAttitude(f, 0, 1);
        const float a = over.x - on.x, b = over.y - on.y, c = a * on.x + b * on.y;
        for (const bool sky : {true, false})
        {
            const float side = sky ? 1.0f : -1.0f;
            if (auto part = Cut(window, side * a, side * b, side * c); part.size() >= 3)
            {
                page.push_back({sky ? Ink::Sky : Ink::Ground, std::move(part)});
            }
        }
    }
    // (a line within the window only)
    auto inside = [&](Ink ink, Pt p, Pt q, float thick)
    {
        Page one;
        Line(one, ink, p, q, thick);
        for (Patch& shape : one)
        {
            auto cut = Cut(shape.points, 1, 0, AttX0);
            cut = Cut(cut, -1, 0, -AttX1);
            cut = Cut(cut, 0, 1, AttY0);
            cut = Cut(cut, 0, -1, -AttY1);
            if (cut.size() >= 3)
            {
                page.push_back({ink, std::move(cut)});
            }
        }
    };
    inside(Ink::White, OnAttitude(f, -90, 0), OnAttitude(f, 90, 0), 0.8f);
    for (int p = -80; p <= 80; p += 10)
    {
        if (p == 0)
        {
            continue;
        }
        const float half = p % 20 ? 7.0f : 12.0f;
        inside(Ink::White, OnAttitude(f, -half, static_cast<float>(p)), OnAttitude(f, half, static_cast<float>(p)), 0.6f);
        if (const Pt at = OnAttitude(f, half + 5, static_cast<float>(p));
            p % 20 == 0 && at.x > AttX0 + 4 && at.x < AttX1 - 4 && at.y > AttY0 + 9 && at.y < AttY1 - 4)
        {
            snprintf(s, sizeof(s), "%d", std::abs(p));
            Text(page, Ink::White, at.x, at.y, 4, s, 0);
        }
    }
    // the roll: marks round the top, the pointer the world's up
    constexpr float R = 30;
    auto around = [](float degrees, float r)
    {
        const float a = degrees * 3.14159265f / 180;
        return Pt{AttX + std::sin(a) * r, AttY - std::cos(a) * r};
    };
    for (const int a : {-60, -45, -30, -20, -10, 0, 10, 20, 30, 45, 60})
    {
        const float d = static_cast<float>(a);
        Line(page, Ink::White, around(d, R), around(d, a % 30 ? R + 2 : R + 3.5f), 0.6f);
    }
    {
        const float up = std::clamp(-f.roll, -65.0f, 65.0f);
        page.push_back({Ink::Yellow, {around(up, R - 0.5f), around(up + 4, R - 5), around(up - 4, R - 5)}});
    }
    // the aircraft
    for (const float side : {-1.0f, 1.0f})
    {
        Line(page, Ink::Yellow, {AttX + side * 7, AttY}, {AttX + side * 20, AttY}, 1.4f);
        Line(page, Ink::Yellow, {AttX + side * 7, AttY}, {AttX + side * 7, AttY + 3}, 1.4f);
    }
    Rect(page, Ink::Yellow, AttX - 0.9f, AttY - 0.9f, AttX + 0.9f, AttY + 0.9f);
    Frame(page, Ink::Dim, AttX0, AttY0, AttX1, AttY1);
    // the heading: its tape, 60 degrees across
    for (int d = static_cast<int>(std::ceil((f.heading - 29) / 10)) * 10; d <= f.heading + 29; d += 10)
    {
        const float x = AttX + (d - f.heading) * 1.4f;
        Line(page, Ink::White, {x, 13}, {x, 15.5f}, 0.6f);
        const int h = HeadingOf(static_cast<float>(d));
        if (h % 30 == 0 && std::fabs(x - AttX) > 14)
        {
            const char* named = h == 0 ? "N" : h == 90 ? "E" : h == 180 ? "S" : h == 270 ? "W" : nullptr;
            snprintf(s, sizeof(s), "%02d", h / 10);
            Text(page, Ink::White, x, 9, 4.5f, named ? named : s, 0);
        }
    }
    Frame(page, Ink::Green, AttX - 9.5f, 3, AttX + 9.5f, 12.5f);
    snprintf(s, sizeof(s), "%03d", HeadingOf(f.heading));
    Text(page, Ink::Green, AttX, 7.8f, 6, s, 0);
    // the speed
    Text(page, Ink::Dim, 21, 36, 5, "KT", 0);
    Frame(page, Ink::Green, 5, 43, 38, 59);
    snprintf(s, sizeof(s), "%d", Whole(f.knots));
    Text(page, Ink::Green, 34.5f, 51, 9, s, 1);
    // the altitude: the radar's, up to 1500 feet; the barometer's under it
    Text(page, Ink::Dim, 153, 36, 5, "RALT", 0);
    Frame(page, Ink::Green, 138, 43, 169, 59);
    if (f.radarFeet < 1500)
    {
        snprintf(s, sizeof(s), "%d", std::max(Whole(f.radarFeet), 0));
        Text(page, f.radarFeet < 50 && f.knots > 40 ? Ink::Yellow : Ink::Green, 166, 51, 8, s, 1);
    }
    else
    {
        Text(page, Ink::Dim, 153.5f, 51, 8, "---", 0);
    }
    snprintf(s, sizeof(s), "B%d", std::max(Whole(f.baroFeet / 10) * 10, 0));
    Text(page, Ink::White, 169, 66, 5, s, 1);
    // the climb: a bar from the middle, 2000 feet a minute at its ends
    Line(page, Ink::Dim, {133, AttY - 26}, {133, AttY + 26}, 0.6f);
    for (int k = -2; k <= 2; k++)
    {
        Line(page, Ink::White, {131.5f, AttY - k * 13.0f}, {134.5f, AttY - k * 13.0f}, 0.6f);
    }
    {
        const float to = AttY - std::clamp(f.climb / 2000, -1.0f, 1.0f) * 26;
        Rect(page, f.climb < -1500 ? Ink::Yellow : Ink::Green, 132, std::min(to, AttY), 134, std::max(to, AttY) + 0.4f);
    }
    // torque, rotor, fuel along the bottom
    auto figure = [&](float x, const char* name, float value, Ink ink)
    {
        Text(page, Ink::Dim, x, 93, 5, name);
        snprintf(s, sizeof(s), "%d%%", Whole(value * 100));
        Text(page, ink, x + TextWidth(name, 5) + 3, 93, 6, s);
    };
    figure(5, "TRQ", f.torque, TorqueInk(f.torque));
    figure(66, "NR", f.rotor, RotorInk(f.rotor));
    figure(125, "FUEL", f.fuel, FuelInk(f.fuel));
    return page;
}

inline Page SystemsPage(const Flight& f)
{
    Page page;
    char s[24];
    Rect(page, Ink::Black, 0, 0, Width, Height);
    Text(page, Ink::Cyan, 39, 7, 5.5f, "ENGINE", 0);
    Text(page, Ink::Cyan, 126, 7, 5.5f, "SYSTEMS", 0);
    Line(page, Ink::Dim, {80, 3}, {80, 97}, 0.6f);
    // the gauges: a bar each, its marks every 20 percent
    auto gauge = [&](float x, const char* name, float value, float full, Ink ink)
    {
        constexpr float Top = 24, Bottom = 82;
        const float per = (Bottom - Top) / full;
        Frame(page, Ink::Dim, x - 4, Top, x + 4, Bottom);
        Rect(page, ink, x - 3.2f, Bottom - std::clamp(value, 0.0f, full) * per, x + 3.2f, Bottom - 0.4f);
        for (float t = 0; t <= full + 0.01f; t += 0.2f)
        {
            Line(page, Ink::White, {x + 5, Bottom - t * per}, {x + 7.5f, Bottom - t * per}, 0.6f);
        }
        if (full > 1)
        {
            Line(page, Ink::Red, {x - 4, Bottom - per}, {x + 7.5f, Bottom - per}, 0.8f);
        }
        snprintf(s, sizeof(s), "%d", Whole(value * 100));
        Text(page, ink, x, 17, 6, s, 0);
        Text(page, Ink::White, x, 91, 5, name, 0);
    };
    gauge(14, "TRQ", f.torque, 1.2f, TorqueInk(f.torque));
    gauge(40, "NR", f.rotor, 1.2f, RotorInk(f.rotor));
    gauge(64, "FUEL", f.fuel, 1.0f, FuelInk(f.fuel));
    // what it is made of
    float y = 19;
    auto state = [&](const char* name, float hit, const char* text)
    {
        Text(page, Ink::White, 86, y, 5, name);
        Text(page, StateInk(hit), 169, y, 5, text, 1);
        y += 10;
    };
    state("ENGINE", f.engineOut ? 1 : f.engineHit, f.engineOut ? "OUT" : StateText(f.engineHit));
    state("MAIN ROTOR", f.mainRotorHit, StateText(f.mainRotorHit));
    state("TAIL ROTOR", f.tailRotorHit, StateText(f.tailRotorHit));
    state("FUEL TANK", f.hullHit, f.hullHit >= 0.2f ? "LEAK" : "OK");
    state("AVIONICS", f.avionicsHit, StateText(f.avionicsHit));
    Line(page, Ink::Dim, {84, 68}, {169, 68}, 0.6f);
    if (f.rounds >= 0)
    {
        Text(page, Ink::White, 86, 77, 5, f.gun);
        snprintf(s, sizeof(s), "%d", f.rounds);
        Text(page, f.rounds == 0 ? Ink::Red : f.rounds < 300 ? Ink::Yellow : Ink::Green, 169, 77, 5, s, 1);
    }
    if (f.seats > 0)
    {
        Text(page, Ink::White, 86, 88, 5, "CABIN");
        snprintf(s, sizeof(s), "%d/%d", f.aboard, f.seats);
        Text(page, Ink::Green, 169, 88, 5, s, 1);
    }
    return page;
}
} // namespace Poseidon::MfdPages
