// (the precompiled header's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>

#include <Poseidon/UI/TreatDiagram.hpp>

#include <Poseidon/UI/GreenTheme.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::TreatDiagram
{
using namespace Casualty;

namespace
{
constexpr float HalfWidth = 0.285f; // his hands, out from the middle

// the limbs and trunk as rounded pieces: from, to, how thick at each
struct Piece
{
    Point a, b;
    float ra, rb;
    Region region;
};
const Piece Body[] = {
    {{0, 0.055f}, {0, 0.095f}, 0.047f, 0.038f, Region::Head},
    {{0, 0.12f}, {0, 0.165f}, 0.024f, 0.030f, Region::Neck},
    {{0.045f, 0.205f}, {0.045f, 0.30f}, 0.052f, 0.056f, Region::Chest},
    {{0.03f, 0.33f}, {0.03f, 0.42f}, 0.056f, 0.056f, Region::Abdomen},
    {{0.035f, 0.44f}, {0.035f, 0.485f}, 0.058f, 0.058f, Region::Groin},
    {{0.105f, 0.20f}, {0.118f, 0.22f}, 0.036f, 0.034f, Region::Shoulder},
    {{0.125f, 0.225f}, {0.165f, 0.345f}, 0.031f, 0.025f, Region::UpperArm},
    {{0.168f, 0.355f}, {0.212f, 0.465f}, 0.025f, 0.016f, Region::Forearm},
    {{0.217f, 0.485f}, {0.238f, 0.545f}, 0.020f, 0.012f, Region::Hand},
    {{0.055f, 0.50f}, {0.070f, 0.69f}, 0.050f, 0.033f, Region::Thigh},
    {{0.072f, 0.72f}, {0.082f, 0.915f}, 0.034f, 0.018f, Region::Calf},
    {{0.084f, 0.945f}, {0.098f, 0.98f}, 0.020f, 0.017f, Region::Foot},
};

Point Mirror(Point p, int side)
{
    return {p.x * side, p.y};
}

// How far `p` is from a piece's surface (less than 0: in it).
float Outside(const Piece& piece, int side, Point p)
{
    const Point a = Mirror(piece.a, side), b = Mirror(piece.b, side);
    const float dx = b.x - a.x, dy = b.y - a.y;
    const float t = std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / std::max(1e-6f, dx * dx + dy * dy), 0.0f, 1.0f);
    return Away(p, {a.x + dx * t, a.y + dy * t}) - (piece.ra + (piece.rb - piece.ra) * t);
}
} // namespace

float Away(Point a, Point b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
}

Point PointOf(Place place)
{
    Point p;
    switch (place.region)
    {
        case Region::Head:
            p = {0, 0.04f};
            break;
        case Region::Face:
            p = {0, 0.095f};
            break;
        case Region::Neck:
            p = {0.008f, 0.145f};
            break;
        case Region::Chest:
            p = {0.05f, 0.255f};
            break;
        case Region::Abdomen:
            p = {0, 0.385f};
            break;
        case Region::Groin:
            p = {0.03f, 0.48f};
            break;
        case Region::Shoulder:
            p = {0.108f, 0.215f};
            break;
        case Region::UpperArm:
            p = {0.147f, 0.29f};
            break;
        case Region::Forearm:
            p = {0.19f, 0.41f};
            break;
        case Region::Hand:
            p = {0.228f, 0.515f};
            break;
        case Region::Thigh:
            p = {0.064f, 0.60f};
            break;
        case Region::Calf:
            p = {0.077f, 0.80f};
            break;
        case Region::Foot:
            p = {0.09f, 0.962f};
            break;
        default:
            break;
    }
    if (place.side == Side::Right)
    {
        p.x = -p.x;
    }
    else if (place.side == Side::Middle && place.region == Region::Chest)
    {
        p = {0, 0.30f}; // (the burns: all over him)
    }
    return p;
}

Point WoundPoint(const State& state, size_t i)
{
    Point p = PointOf(state.injuries[i].place);
    int before = 0;
    for (size_t j = 0; j < i; j++)
    {
        before += state.injuries[j].place == state.injuries[i].place ? 1 : 0;
    }
    p.y += 0.03f * float((before + 1) / 2) * (before % 2 ? 1.0f : -1.0f);
    return p;
}

bool PlaceAt(Point p, Place& place)
{
    float best = 0.02f;
    bool found = false;
    for (const Piece& piece : Body)
    {
        for (int side : {1, -1})
        {
            const float d = Outside(piece, side, p);
            if (d < best)
            {
                best = d;
                found = true;
                place.region = piece.region;
                const bool middle = piece.region == Region::Head || piece.region == Region::Neck ||
                                    piece.region == Region::Abdomen || piece.region == Region::Groin;
                place.side = middle ? Side::Middle : p.x >= 0 ? Side::Left : Side::Right;
            }
        }
    }
    if (found && place.region == Region::Head && p.y > 0.075f)
    {
        place.region = Region::Face;
    }
    return found;
}

View Fit(ImVec2 at, ImVec2 room)
{
    View view;
    view.length = std::max(10.0f, std::min(room.x * 0.94f, room.y * 0.96f / (2 * HalfWidth)));
    view.head = ImVec2(at.x + (room.x - view.length) / 2, at.y + room.y / 2);
    return view;
}

ImVec2 ToScreen(const View& v, Point p)
{
    // (turned counterclockwise: his left, the right of a figure seen from the
    // front, comes up)
    return ImVec2(v.head.x + p.y * v.length, v.head.y - p.x * v.length);
}

Point FromScreen(const View& v, ImVec2 s)
{
    return {(v.head.y - s.y) / v.length, (s.x - v.head.x) / v.length};
}

void Draw(ImDrawList* list, const View& view, const State& state, int picked, float time, bool dead)
{
    const float L = view.length;
    const auto at = [&](Point p) { return ToScreen(view, p); };
    const auto piece = [&](const Piece& p, int side, float grow, ImU32 colour)
    {
        const ImVec2 a = at(Mirror(p.a, side)), b = at(Mirror(p.b, side));
        const float ra = p.ra * L + grow, rb = p.rb * L + grow;
        list->AddCircleFilled(a, ra, colour, 32);
        list->AddCircleFilled(b, rb, colour, 32);
        const float dx = b.x - a.x, dy = b.y - a.y, d = std::max(1e-3f, std::sqrt(dx * dx + dy * dy));
        // (the sides touch both circles)
        const float s = std::clamp((ra - rb) / d, -0.99f, 0.99f), c = std::sqrt(1 - s * s);
        const ImVec2 u(dx / d, dy / d), n(-u.y, u.x);
        const auto edge = [&](ImVec2 o, float r, float sign) { return ImVec2(o.x + (u.x * s + n.x * c * sign) * r, o.y + (u.y * s + n.y * c * sign) * r); };
        const ImVec2 quad[4] = {edge(a, ra, 1), edge(b, rb, 1), edge(b, rb, -1), edge(a, ra, -1)};
        list->AddConvexPolyFilled(quad, 4, colour);
    };
    const float edge = std::max(1.5f, L * 0.0025f);
    for (const float grow : {edge, 0.0f}) // (first a little larger: what is left of it is the outline)
    {
        for (const Piece& p : Body)
        {
            for (int side : {1, -1})
            {
                piece(p, side, grow, grow > 0 ? GreenTheme::Ink : IM_COL32(12, 42, 16, 255));
            }
        }
    }

    // bones, faint
    const ImU32 bone = IM_COL32(95, 150, 95, 120), vessel = IM_COL32(165, 45, 40, 170), organ = IM_COL32(120, 80, 50, 110),
                lung = IM_COL32(70, 130, 110, 90);
    const float thin = std::max(1.0f, L * 0.0022f);
    const auto line = [&](std::initializer_list<Point> points, int side, ImU32 colour, float width)
    {
        ImVec2 pts[12];
        int n = 0;
        for (const Point& p : points)
        {
            pts[n++] = at(Mirror(p, side));
        }
        list->AddPolyline(pts, n, colour, 0, width);
    };
    const auto oval = [&](Point c, float rx, float ry, ImU32 colour, bool filled)
    {
        // (rx across him, ry along him)
        filled ? list->AddEllipseFilled(at(c), ImVec2(ry * L, rx * L), colour, 0, 24) : list->AddEllipse(at(c), ImVec2(ry * L, rx * L), colour, 0, 24, thin);
    };
    for (int side : {1, -1})
    {
        oval({0.044f * side, 0.265f}, 0.032f, 0.060f, lung, true);
        for (int r = 0; r < 6; r++) // ribs
        {
            const float y = 0.205f + 0.022f * r, w = 0.072f - 0.004f * std::fabs(r - 3.0f);
            line({{0.006f, y + 0.004f}, {w * 0.5f, y - 0.004f}, {w, y + 0.012f}}, side, bone, thin);
        }
        line({{0.005f, 0.185f}, {0.10f, 0.19f}}, side, bone, thin * 1.4f);                        // collarbone
        line({{0.118f, 0.215f}, {0.163f, 0.348f}}, side, bone, thin * 2.4f);                      // upper arm
        line({{0.161f, 0.36f}, {0.207f, 0.467f}}, side, bone, thin * 1.6f);                       // forearm, its two
        line({{0.172f, 0.358f}, {0.218f, 0.463f}}, side, bone, thin * 1.4f);
        line({{0.0f, 0.43f}, {0.055f, 0.435f}, {0.062f, 0.475f}, {0.012f, 0.50f}}, side, bone, thin * 1.4f); // pelvis
        line({{0.066f, 0.49f}, {0.071f, 0.70f}}, side, bone, thin * 3.0f);                        // thigh
        line({{0.070f, 0.725f}, {0.081f, 0.92f}}, side, bone, thin * 2.2f);                       // shin
        line({{0.082f, 0.73f}, {0.090f, 0.915f}}, side, bone, thin * 1.2f);
        oval({0.0715f * side, 0.712f}, 0.012f, 0.012f, bone, true);                               // kneecap
        // the big arteries
        line({{0.004f, 0.245f}, {0.008f, 0.19f}, {0.011f, 0.13f}}, side, vessel, thin * 1.5f);
        line({{0.008f, 0.19f}, {0.09f, 0.20f}, {0.125f, 0.24f}, {0.155f, 0.345f}, {0.20f, 0.465f}, {0.22f, 0.51f}}, side, vessel, thin * 1.3f);
        line({{0.0f, 0.42f}, {0.032f, 0.475f}, {0.050f, 0.56f}, {0.060f, 0.70f}, {0.074f, 0.90f}, {0.088f, 0.96f}}, side, vessel, thin * 1.5f);
    }
    line({{0, 0.13f}, {0, 0.43f}}, 1, bone, thin * 2.5f); // spine
    line({{0.004f, 0.25f}, {0.002f, 0.42f}}, 1, vessel, thin * 2.0f);
    oval({0.016f, 0.262f}, 0.016f, 0.020f, IM_COL32(165, 45, 40, 150), true); // heart
    oval({-0.030f, 0.335f}, 0.034f, 0.016f, organ, true);                     // liver
    oval({0.030f, 0.340f}, 0.020f, 0.016f, organ, true);                      // stomach
    for (int r = 0; r < 4; r++)                                               // gut
    {
        oval({0, 0.375f + 0.018f * r}, 0.036f, 0.008f, organ, false);
    }
    for (int side : {1, -1}) // face
    {
        oval({0.015f * side, 0.068f}, 0.007f, 0.004f, bone, true);
    }
    line({{-0.012f, 0.108f}, {0.012f, 0.108f}}, 1, bone, thin);

    // what was done for him, then his wounds
    for (size_t i = 0; i < state.injuries.size(); i++)
    {
        const Injury& injury = state.injuries[i];
        const Point p = WoundPoint(state, i);
        const ImVec2 s = at(p);
        const float r = 0.011f * L;
        if (injury.kind == Kind::Burns)
        {
            oval(p, 0.075f, 0.10f, injury.dressings > 0 ? IM_COL32(200, 200, 180, 60) : IM_COL32(190, 80, 30, 70), true);
        }
        else
        {
            // (the stain shows him where to look)
            const bool bleeding = LossOf(injury) * injury.minutes > 15;
            list->AddCircleFilled(s, r * (bleeding ? 1.7f + 0.15f * std::sin(time * 4 + float(i)) : 1.2f), IM_COL32(150, 20, 15, bleeding ? 190 : 110), 24);
            if (injury.dressings > 0)
            {
                list->AddRectFilled(ImVec2(s.x - r * 1.3f, s.y - r * 1.3f), ImVec2(s.x + r * 1.3f, s.y + r * 1.3f), IM_COL32(205, 205, 185, 210), r * 0.3f);
            }
        }
        if (injury.tourniquet)
        {
            // across the limb, above the wound
            const float y = p.y - 0.05f;
            const float half = injury.place.region == Region::Thigh ? 0.05f : 0.032f;
            const float middle = p.x * (IsArm(injury.place.region) ? 0.90f : 0.97f);
            list->AddLine(at({middle - half, y}), at({middle + half, y}), GreenTheme::Accent, 0.011f * L);
        }
        if (injury.splinted)
        {
            list->AddLine(at({p.x + 0.022f, p.y - 0.06f}), at({p.x + 0.022f, p.y + 0.06f}), IM_COL32(190, 160, 90, 255), 0.007f * L);
        }
        if (injury.found)
        {
            const bool on = int(i) == picked;
            list->AddCircle(s, r * 2.3f, on ? GreenTheme::Accent : GreenTheme::Ink, 24, on ? thin * 2.5f : thin * 1.5f);
        }
    }
    if (dead)
    {
        list->AddRectFilled(ImVec2(view.head.x, view.head.y - HalfWidth * L), ImVec2(view.head.x + L, view.head.y + HalfWidth * L), IM_COL32(6, 20, 8, 130));
    }
}
} // namespace Poseidon::TreatDiagram
