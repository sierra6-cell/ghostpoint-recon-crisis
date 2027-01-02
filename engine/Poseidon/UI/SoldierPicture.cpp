#include <Poseidon/UI/SoldierPicture.hpp>

#include <algorithm>
#include <cmath>
#include <functional>

namespace Poseidon::SoldierPicture
{
using namespace Casualty;

namespace
{
constexpr float Pi = 3.14159265f;

uint8_t PartOf(Place p)
{
    return uint8_t(1 + int(p.region) * 3 + int(p.side));
}
Place PlaceOf(uint8_t part)
{
    return {Region((part - 1) / 3), Side((part - 1) % 3)};
}
bool IsTrunk(Region r)
{
    return r == Region::Chest || r == Region::Abdomen || r == Region::Groin;
}
bool IsLeg(Region r)
{
    return r == Region::Thigh || r == Region::Calf || r == Region::Foot;
}
bool IsArmPart(Region r)
{
    return r == Region::Shoulder || r == Region::UpperArm || r == Region::Forearm || r == Region::Hand;
}
bool SameLimb(Place a, Place b)
{
    return a.side == b.side && ((IsArmPart(a.region) && IsArmPart(b.region)) || (IsLeg(a.region) && IsLeg(b.region)));
}

Vec Sub(Vec a, Vec b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
float Dot(Vec a, Vec b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec Cross(Vec a, Vec b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec Unit(Vec a)
{
    const float d = std::sqrt(Dot(a, a));
    return d > 1e-12f ? Vec{a.x / d, a.y / d, a.z / d} : Vec{0, 0, 1};
}

// The same pattern every time: 0..1 by pixel cell.
float Noise(int x, int y)
{
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xffff) / 65535.0f;
}
float SmoothNoise(float x, float y)
{
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx), fy = fy * fy * (3 - 2 * fy);
    const float a = Noise(ix, iy) * (1 - fx) + Noise(ix + 1, iy) * fx;
    const float b = Noise(ix, iy + 1) * (1 - fx) + Noise(ix + 1, iy + 1) * fx;
    return a * (1 - fy) + b * fy;
}

float SkinAt(const Skin& skin, float u, float v, bool& clear)
{
    u -= std::floor(u), v -= std::floor(v);
    const int x = std::clamp(int(u * skin.width), 0, skin.width - 1);
    const int y = std::clamp(int(v * skin.height), 0, skin.height - 1);
    const uint8_t* p = &skin.rgba[(size_t(y) * skin.width + x) * 4];
    clear = p[3] < 128;
    return (0.3f * p[0] + 0.59f * p[1] + 0.11f * p[2]) / 255.0f;
}

Point AtPixel(const Picture& p, float x, float y)
{
    return {(p.midY - y) / p.length, (x - p.headX) / p.length};
}

// The pixels that `want` takes: their middle, and the one of them nearest it.
bool Middle(const Picture& p, const std::function<bool(Place, Point)>& want, Point& middle)
{
    double sx = 0, sy = 0;
    size_t n = 0;
    std::vector<Point> found;
    for (int y = 0; y < p.height; y += 2)
    {
        for (int x = 0; x < p.width; x += 2)
        {
            const uint8_t part = p.part[size_t(y) * p.width + x];
            const Point at = AtPixel(p, x + 0.5f, y + 0.5f);
            if (part && want(PlaceOf(part), at))
            {
                sx += at.x, sy += at.y, n++;
                found.push_back(at);
            }
        }
    }
    if (n < 4)
    {
        return false;
    }
    const Point c{float(sx / n), float(sy / n)};
    middle = *std::min_element(found.begin(), found.end(), [&](Point a, Point b) { return Away(a, c) < Away(b, c); });
    return true;
}

// Which way a limb lies at a place: from the trunk outwards.
Point AxisOf(const Picture& p, Place place, Point at)
{
    double xx = 0, xy = 0, yy = 0;
    for (int y = 0; y < p.height; y += 2)
    {
        for (int x = 0; x < p.width; x += 2)
        {
            const uint8_t part = p.part[size_t(y) * p.width + x];
            if (!part || !(SameLimb(PlaceOf(part), place)))
            {
                continue;
            }
            const Point q = AtPixel(p, x + 0.5f, y + 0.5f);
            if (Away(q, at) < 0.1f)
            {
                xx += (q.x - at.x) * (q.x - at.x), xy += (q.x - at.x) * (q.y - at.y), yy += (q.y - at.y) * (q.y - at.y);
            }
        }
    }
    const float angle = 0.5f * float(std::atan2(2 * xy, xx - yy));
    Point axis{std::cos(angle), std::sin(angle)};
    if (xx + yy <= 0 || std::fabs(axis.y) < 0.5f)
    {
        return {0, 1};
    }
    return axis.y < 0 ? Point{-axis.x, -axis.y} : axis;
}
} // namespace

float Away(Point a, Point b)
{
    return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y));
}

bool Normalize(Mesh& mesh)
{
    float top = 1e9f, soles = -1e9f;
    double middle = 0;
    int trunk = 0;
    for (const Vertex& v : mesh.vertices)
    {
        if (!v.known)
        {
            continue;
        }
        top = v.place.region == Region::Head ? std::min(top, v.at.y) : top;
        soles = IsLeg(v.place.region) ? std::max(soles, v.at.y) : soles;
        if (IsTrunk(v.place.region))
        {
            middle += v.at.x;
            trunk++;
        }
    }
    const float size = soles - top;
    if (trunk == 0 || !(size > 1e-3f) || size > 1e6f)
    {
        return false;
    }
    const float mid = float(middle / trunk);
    for (Vertex& v : mesh.vertices)
    {
        v.at = {(v.at.x - mid) / size, (v.at.y - top) / size, v.at.z / size};
    }
    return true;
}

void LayArms(Mesh& mesh)
{
    for (const Side side : {Side::Left, Side::Right})
    {
        const float out = side == Side::Left ? 1.0f : -1.0f;
        // the shoulder: what moves with both the arm and the trunk, else the
        // upper arm's inner end
        Vec joint;
        float n = 0;
        const auto add = [](Vec& sum, float& count, Vec v) { sum.x += v.x, sum.y += v.y, sum.z += v.z, count++; };
        for (const Vertex& v : mesh.vertices)
        {
            if (v.known && v.arm > 0.15f && v.arm < 0.85f && v.at.x * out > 0)
            {
                add(joint, n, v.at);
            }
        }
        if (n < 3)
        {
            joint = {}, n = 0;
            float inner = 1e9f;
            for (const Vertex& v : mesh.vertices)
            {
                if (v.known && v.place.side == side && v.place.region == Region::UpperArm)
                {
                    inner = std::min(inner, v.at.x * out);
                }
            }
            for (const Vertex& v : mesh.vertices)
            {
                if (v.known && v.place.side == side && v.place.region == Region::UpperArm && v.at.x * out < inner + 0.04f)
                {
                    add(joint, n, v.at);
                }
            }
        }
        Vec hand;
        float hands = 0;
        for (const Region end : {Region::Hand, Region::Forearm})
        {
            if (hands > 0)
            {
                break;
            }
            for (const Vertex& v : mesh.vertices)
            {
                if (v.known && v.place.side == side && v.place.region == end)
                {
                    add(hand, hands, v.at);
                }
            }
        }
        if (n == 0 || hands == 0)
        {
            continue;
        }
        joint = {joint.x / n, joint.y / n, joint.z / n};
        hand = {hand.x / hands, hand.y / hands, hand.z / hands};
        Vec d = Sub(hand, joint);
        // turned about the shoulder by `angle`, in the plane of two axes
        const auto turn = [&](float Vec::*a, float Vec::*b, float angle)
        {
            const float c = std::cos(angle), s = std::sin(angle);
            for (Vertex& v : mesh.vertices)
            {
                if (!v.known || v.arm <= 0 || v.at.x * out <= 0)
                {
                    continue;
                }
                const Vec r = Sub(v.at, joint);
                v.at.*a += v.arm * (r.*a * c - r.*b * s - r.*a);
                v.at.*b += v.arm * (r.*a * s + r.*b * c - r.*b);
                const Vec m = v.normal;
                v.normal.*a = m.*a + v.arm * (m.*a * c - m.*b * s - m.*a);
                v.normal.*b = m.*b + v.arm * (m.*a * s + m.*b * c - m.*b);
            }
            const Vec r = d;
            d.*a = r.*a * c - r.*b * s;
            d.*b = r.*a * s + r.*b * c;
        };
        const float forward = std::atan2(d.z, std::sqrt(d.x * d.x + d.y * d.y));
        if (std::fabs(forward) > 0.3f)
        {
            // down from before him (or behind), in the plane it reaches in
            const float length = std::sqrt(Dot(d, d));
            const float a = std::atan2(d.z, d.y); // from straight down
            if (length > 1e-4f)
            {
                turn(&Vec::y, &Vec::z, -a);
            }
        }
        const float from = std::atan2(d.x * out, d.y); // out from straight down
        constexpr float Least = 0.25f, Most = 0.55f;
        const float to = std::clamp(from, Least, Most);
        if (to != from)
        {
            turn(&Vec::y, &Vec::x, (to - from) * out);
        }
    }
}

Mesh PlainFigure()
{
    struct Piece
    {
        Point a, b;
        float ra, rb;
        Region region;
    };
    static const Piece body[] = {
        {{0, 0.047f}, {0, 0.095f}, 0.047f, 0.038f, Region::Head},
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
        {{0.084f, 0.945f}, {0.098f, 0.983f}, 0.020f, 0.017f, Region::Foot},
    };
    Mesh mesh;
    constexpr int Around = 20, Along = 14;
    for (const Piece& p : body)
    {
        for (const float side : {1.0f, -1.0f})
        {
            const Vec a{p.a.x * side, p.a.y, 0}, b{p.b.x * side, p.b.y, 0};
            const Vec axis = Unit(Sub(b, a)), across = Unit({axis.y, -axis.x, 0});
            const int first = int(mesh.vertices.size());
            for (int i = 0; i <= Along; i++)
            {
                // a round end, the tapering side, a round end
                const bool upper = i <= Along / 2;
                const float t = Pi * (float(upper ? i : i - 1) / float(Along - 1) - 0.5f);
                const Vec o = upper ? a : b;
                const float r = upper ? p.ra : p.rb, s = std::sin(t), c = std::cos(t);
                for (int k = 0; k < Around; k++)
                {
                    const float w = 2 * Pi * k / Around;
                    Vertex v;
                    v.normal = {axis.x * s + across.x * c * std::cos(w), axis.y * s + across.y * c * std::cos(w), c * std::sin(w)};
                    v.at = {o.x + v.normal.x * r, o.y + v.normal.y * r, v.normal.z * r};
                    v.known = true;
                    const bool limb = IsArmPart(p.region) || IsLeg(p.region);
                    v.place = {p.region, !limb ? Side::Middle : side > 0 ? Side::Left : Side::Right};
                    v.arm = IsArmPart(p.region) ? 1.0f : 0.0f;
                    mesh.vertices.push_back(v);
                }
            }
            for (int i = 0; i < Along; i++)
            {
                for (int k = 0; k < Around; k++)
                {
                    const int q = first + i * Around + k, r = first + i * Around + (k + 1) % Around;
                    mesh.triangles.push_back({{q, r, q + Around}, -1});
                    mesh.triangles.push_back({{r, r + Around, q + Around}, -1});
                }
            }
        }
    }
    return mesh;
}

Picture Render(const Mesh& mesh, int length)
{
    Picture out;
    Vec lo{1e9f, 1e9f, 0}, hi{-1e9f, -1e9f, 0};
    for (const Triangle& t : mesh.triangles)
    {
        for (const int c : t.corner)
        {
            const Vec& p = mesh.vertices[c].at;
            lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), 0};
            hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), 0};
        }
    }
    if (hi.x <= lo.x || hi.y <= lo.y || length < 16)
    {
        return out;
    }
    // (an aerial or the like may stand out of him: only so far)
    lo = {std::max(lo.x, -0.6f), std::max(lo.y, -0.08f), 0};
    hi = {std::min(hi.x, 0.6f), std::min(hi.y, 1.05f), 0};
    constexpr int Margin = 4, Fine = 2; // each pixel from Fine x Fine
    out.length = float(length);
    out.width = int(std::ceil((hi.y - lo.y) * length)) + 2 * Margin;
    out.height = int(std::ceil((hi.x - lo.x) * length)) + 2 * Margin;
    out.headX = Margin - lo.y * length;
    out.midY = Margin + hi.x * length;
    const int w = out.width * Fine, h = out.height * Fine;
    std::vector<float> depth(size_t(w) * h, -1e9f), lum(size_t(w) * h, 0);
    std::vector<uint8_t> part(size_t(w) * h, 0);
    const Vec light = Unit({0.45f, -0.35f, 0.82f}); // from above and the left
    for (const Triangle& t : mesh.triangles)
    {
        const Vertex* v[3];
        float px[3], py[3];
        for (int c = 0; c < 3; c++)
        {
            v[c] = &mesh.vertices[t.corner[c]];
            px[c] = (out.headX + v[c]->at.y * length) * Fine;
            py[c] = (out.midY - v[c]->at.x * length) * Fine;
        }
        const float area = (px[1] - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (py[1] - py[0]);
        if (std::fabs(area) < 1e-6f)
        {
            continue;
        }
        Vec flat = Unit(Cross(Sub(v[1]->at, v[0]->at), Sub(v[2]->at, v[0]->at)));
        flat = flat.z < 0 ? Vec{-flat.x, -flat.y, -flat.z} : flat;
        const Skin* skin = t.skin >= 0 && mesh.skins[t.skin].width > 0 ? &mesh.skins[t.skin] : nullptr;
        const int x0 = std::max(0, int(std::floor(std::min({px[0], px[1], px[2]})))), x1 = std::min(w - 1, int(std::ceil(std::max({px[0], px[1], px[2]}))));
        const int y0 = std::max(0, int(std::floor(std::min({py[0], py[1], py[2]})))), y1 = std::min(h - 1, int(std::ceil(std::max({py[0], py[1], py[2]}))));
        for (int y = y0; y <= y1; y++)
        {
            for (int x = x0; x <= x1; x++)
            {
                const float fx = x + 0.5f, fy = y + 0.5f;
                float k[3];
                k[1] = ((fx - px[0]) * (py[2] - py[0]) - (px[2] - px[0]) * (fy - py[0])) / area;
                k[2] = ((px[1] - px[0]) * (fy - py[0]) - (fx - px[0]) * (py[1] - py[0])) / area;
                k[0] = 1 - k[1] - k[2];
                if (k[0] < -1e-4f || k[1] < -1e-4f || k[2] < -1e-4f)
                {
                    continue;
                }
                const float z = k[0] * v[0]->at.z + k[1] * v[1]->at.z + k[2] * v[2]->at.z;
                const size_t i = size_t(y) * w + x;
                if (z <= depth[i])
                {
                    continue;
                }
                float tone = 0.55f;
                if (skin)
                {
                    bool clear = false;
                    tone = SkinAt(*skin, k[0] * v[0]->u + k[1] * v[1]->u + k[2] * v[2]->u,
                                  k[0] * v[0]->v + k[1] * v[1]->v + k[2] * v[2]->v, clear);
                    if (clear)
                    {
                        continue;
                    }
                }
                Vec m{};
                for (int c = 0; c < 3; c++)
                {
                    m = {m.x + k[c] * v[c]->normal.x, m.y + k[c] * v[c]->normal.y, m.z + k[c] * v[c]->normal.z};
                }
                // (models have them pointing in or out: the way the face is seen)
                m = Dot(m, m) > 1e-6f ? Unit(m) : flat;
                m = Dot(m, flat) < 0 ? Vec{-m.x, -m.y, -m.z} : m;
                depth[i] = z;
                lum[i] = (0.06f + tone) * (0.35f + 0.75f * std::max(0.0f, Dot(m, light)));
                const Vertex* near = k[0] >= k[1] && k[0] >= k[2] ? v[0] : k[1] >= k[2] ? v[1] : v[2];
                for (int c = 0; c < 3 && !near->known; c++)
                {
                    near = v[c];
                }
                Place place = near->known ? near->place : Place{Region::Chest, Side::Middle};
                if (IsTrunk(place.region))
                {
                    place.side = py[0] * k[0] + py[1] * k[1] + py[2] * k[2] < out.midY * Fine ? Side::Left : Side::Right;
                }
                part[i] = PartOf(place);
            }
        }
    }
    // the fine pixels together
    const size_t size = size_t(out.width) * out.height;
    out.value.assign(size, 0);
    out.cover.assign(size, 0);
    out.part.assign(size, 0);
    std::vector<float> seen;
    for (int y = 0; y < out.height; y++)
    {
        for (int x = 0; x < out.width; x++)
        {
            const size_t o = size_t(y) * out.width + x;
            int n = 0;
            float sum = 0, nearest = -1e9f;
            for (int f = 0; f < Fine * Fine; f++)
            {
                const size_t i = size_t(y * Fine + f / Fine) * w + x * Fine + f % Fine;
                if (part[i])
                {
                    n++;
                    sum += lum[i];
                    if (depth[i] > nearest)
                    {
                        nearest = depth[i];
                        out.part[o] = part[i];
                    }
                }
            }
            if (n > 0)
            {
                out.cover[o] = float(n) / (Fine * Fine);
                out.value[o] = sum / n;
                seen.push_back(out.value[o]);
            }
        }
    }
    if (seen.size() < 16)
    {
        return {};
    }
    // the greys spread out and a bright edge, as the weapon pictures have them
    std::sort(seen.begin(), seen.end());
    const float dark = seen[seen.size() * 4 / 100], bright = seen[seen.size() * 97 / 100];
    const float range = std::max(0.12f, bright - dark);
    for (int y = 0; y < out.height; y++)
    {
        for (int x = 0; x < out.width; x++)
        {
            const size_t o = size_t(y) * out.width + x;
            if (out.cover[o] <= 0)
            {
                continue;
            }
            float v = 0.16f + 0.74f * std::clamp((out.value[o] - dark) / range, 0.0f, 1.0f);
            for (const auto& d : {std::pair{-1, 0}, std::pair{1, 0}, std::pair{0, -1}, std::pair{0, 1}})
            {
                const int nx = x + d.first, ny = y + d.second;
                if (nx < 0 || ny < 0 || nx >= out.width || ny >= out.height || out.cover[size_t(ny) * out.width + nx] < 0.5f)
                {
                    v = std::max(v, 0.95f);
                }
            }
            out.value[o] = v;
            const Region region = PlaceOf(out.part[o]).region;
            if (region == Region::Head)
            {
                out.chin = std::max(out.chin, AtPixel(out, x + 0.5f, 0).y);
            }
        }
    }
    return out;
}

Point PointOf(const Picture& picture, Place place)
{
    Point p;
    const bool one = place.side == Side::Middle; // (both sides of it)
    const auto at = [&](Region region, Side side, bool both)
    { return Middle(picture, [&](Place q, Point) { return q.region == region && (both || q.side == side); }, p); };
    switch (place.region)
    {
        case Region::Face:
        {
            const float from = picture.chin * 0.55f;
            if (Middle(picture, [&](Place q, Point a) { return q.region == Region::Head && a.y > from; }, p))
            {
                return p;
            }
            return {0, 0.095f};
        }
        case Region::Head:
        {
            const float to = picture.chin * 0.55f;
            if (Middle(picture, [&](Place q, Point a) { return q.region == Region::Head && a.y <= to; }, p))
            {
                return p;
            }
            return {0, 0.04f};
        }
        case Region::Neck:
            return at(Region::Neck, Side::Middle, true) ? p : Point{0, picture.chin + 0.012f};
        case Region::Shoulder:
        {
            if (at(Region::Shoulder, place.side, one))
            {
                return p;
            }
            // (no bone of its own: the upper arm's top)
            float top = 1e9f;
            const auto upper = [&](Place q) { return q.region == Region::UpperArm && (one || q.side == place.side); };
            Middle(picture, [&](Place q, Point a) { return upper(q) && (top = std::min(top, a.y), true); }, p);
            if (Middle(picture, [&](Place q, Point a) { return upper(q) && a.y < top + 0.035f; }, p))
            {
                return p;
            }
            break;
        }
        case Region::Hand:
        {
            if (at(Region::Hand, place.side, one))
            {
                return p;
            }
            float end = -1e9f;
            const auto fore = [&](Place q) { return q.region == Region::Forearm && (one || q.side == place.side); };
            Middle(picture, [&](Place q, Point a) { return fore(q) && (end = std::max(end, a.y), true); }, p);
            if (Middle(picture, [&](Place q, Point a) { return fore(q) && a.y > end - 0.03f; }, p))
            {
                return p;
            }
            break;
        }
        case Region::Chest:
            // (not the shoulders, which move with it)
            if (Middle(picture, [&](Place q, Point a) { return q.region == Region::Chest && (one || q.side == place.side) && std::fabs(a.x) < 0.085f; }, p))
            {
                return p;
            }
            break;
        default:
            if (at(place.region, place.side, one))
            {
                return p;
            }
            break;
    }
    // (his model has no such part: about where it is on a man)
    static const float down[] = {0.04f, 0.095f, 0.145f, 0.255f, 0.385f, 0.48f, 0.215f, 0.29f, 0.41f, 0.515f, 0.60f, 0.80f, 0.962f};
    static_assert(int(Region::Foot) == 12, "the order of the regions");
    const float out = IsArmPart(place.region) ? 0.15f : IsLeg(place.region) ? 0.07f : 0.03f;
    return {place.side == Side::Left ? out : place.side == Side::Right ? -out : 0.0f, down[std::clamp(int(place.region), 0, 12)]};
}

Point WoundPoint(const Picture& picture, const State& state, size_t i)
{
    const Place place = state.injuries[i].place;
    const Point p = PointOf(picture, place);
    int before = 0;
    for (size_t j = 0; j < i; j++)
    {
        before += state.injuries[j].place == place ? 1 : 0;
    }
    if (before == 0)
    {
        return p;
    }
    const Point axis = IsArmPart(place.region) || IsLeg(place.region) ? AxisOf(picture, place, p) : Point{0, 1};
    const float along = 0.03f * float((before + 1) / 2) * (before % 2 ? 1.0f : -1.0f);
    return {p.x + axis.x * along, p.y + axis.y * along};
}

bool PlaceAt(const Picture& picture, Point p, Place& place)
{
    const float x = picture.headX + p.y * picture.length, y = picture.midY - p.x * picture.length;
    const int reach = int(0.02f * picture.length); // (a click just beside him counts)
    int best = reach * reach + 1;
    for (int dy = -reach; dy <= reach; dy++)
    {
        for (int dx = -reach; dx <= reach; dx++)
        {
            const int ix = int(std::floor(x)) + dx, iy = int(std::floor(y)) + dy;
            if (ix < 0 || iy < 0 || ix >= picture.width || iy >= picture.height || dx * dx + dy * dy >= best)
            {
                continue;
            }
            if (const uint8_t part = picture.part[size_t(iy) * picture.width + ix])
            {
                best = dx * dx + dy * dy;
                place = PlaceOf(part);
            }
        }
    }
    if (best > reach * reach)
    {
        return false;
    }
    if (place.region == Region::Head && p.y > picture.chin * 0.55f)
    {
        place.region = Region::Face;
    }
    if (place.region == Region::Abdomen || place.region == Region::Groin)
    {
        place.side = Side::Middle;
    }
    return true;
}

uint32_t PaintKey(const State& state, bool dead)
{
    uint32_t key = dead ? 2166136261u : 16777619u;
    const auto add = [&](int v) { key = (key ^ uint32_t(v + 1)) * 16777619u; };
    for (const Injury& i : state.injuries)
    {
        add(int(i.place.region));
        add(int(i.place.side));
        add(int(i.kind));
        add(i.dressings > 0);
        add(i.tourniquet);
        add(i.splinted);
        add(LossOf(i) * i.minutes > 15);
    }
    return key;
}

std::vector<uint8_t> Paint(const Picture& picture, const State& state, bool dead)
{
    struct Colour
    {
        float r, g, b;
    };
    // (the green of the screen's pictures, GreenTheme::Ink)
    const Colour ink{110, 215, 100};
    const float L = picture.length;
    const size_t size = size_t(picture.width) * picture.height;
    std::vector<Colour> rgb(size);
    std::vector<float> alpha = picture.cover;
    for (size_t i = 0; i < size; i++)
    {
        const float v = picture.value[i];
        rgb[i] = {ink.r * v, ink.g * v, ink.b * v};
    }
    // over what is there, `c` lit as he is there
    const auto blend = [&](size_t i, Colour c, float part, float low)
    {
        const float lit = low + (1 - low) * picture.value[i];
        rgb[i] = {rgb[i].r + (c.r * lit - rgb[i].r) * part, rgb[i].g + (c.g * lit - rgb[i].g) * part, rgb[i].b + (c.b * lit - rgb[i].b) * part};
    };
    // every pixel within `reach` of `c`, with its point
    const auto around = [&](Point c, float reach, const std::function<void(size_t, Point)>& f)
    {
        const int cx = int(picture.headX + c.y * L), cy = int(picture.midY - c.x * L), r = int(reach * L) + 1;
        for (int y = std::max(0, cy - r); y <= std::min(picture.height - 1, cy + r); y++)
        {
            for (int x = std::max(0, cx - r); x <= std::min(picture.width - 1, cx + r); x++)
            {
                f(size_t(y) * picture.width + x, AtPixel(picture, x + 0.5f, y + 0.5f));
            }
        }
    };
    const auto soft = [&](float inside) { return std::clamp(inside * L + 0.5f, 0.0f, 1.0f); }; // (an edge a pixel wide)

    for (size_t n = 0; n < state.injuries.size(); n++)
    {
        const Injury& injury = state.injuries[n];
        const Point c = WoundPoint(picture, state, n);
        const bool dressed = injury.dressings > 0;
        const bool bleeding = LossOf(injury) * injury.minutes > 15;
        if (injury.kind == Kind::Burns)
        {
            around(c, 0.16f, [&](size_t i, Point p)
                   {
                       const float far = std::sqrt((p.x - c.x) * (p.x - c.x) / 0.0121f + (p.y - c.y) * (p.y - c.y) / 0.0196f);
                       const float patch = SmoothNoise(p.x * 60 + 7, p.y * 60) * 0.6f + SmoothNoise(p.x * 170, p.y * 170) * 0.4f;
                       const float burnt = std::clamp((1.15f - far - 0.6f * patch) * 5, 0.0f, 1.0f);
                       blend(i, dressed ? Colour{205, 205, 185} : patch > 0.55f ? Colour{190, 70, 40} : Colour{95, 40, 25}, burnt * (dressed ? 0.7f : 0.85f), 0.25f);
                   });
            continue;
        }
        const bool limb = IsArmPart(injury.place.region) || IsLeg(injury.place.region);
        const Point axis = limb ? AxisOf(picture, injury.place, c) : Point{0, 1};
        const auto along = [&](Point p) { return (p.x - c.x) * axis.x + (p.y - c.y) * axis.y; };
        const auto across = [&](Point p) { return (p.x - c.x) * axis.y - (p.y - c.y) * axis.x; };
        const auto onLimb = [&](size_t i)
        { return picture.part[i] && SameLimb(PlaceOf(picture.part[i]), injury.place); };
        // how far out from its middle the limb goes here: pouches and the sleeve's
        // edge, which move with the trunk, are bound in with it
        float half = 0;
        if (limb)
        {
            around(c, 0.08f, [&](size_t i, Point p) { half = onLimb(i) && std::fabs(along(p)) < 0.012f ? std::max(half, std::fabs(across(p))) : half; });
        }
        const auto bound = [&](size_t i, Point p) { return onLimb(i) || (picture.part[i] && std::fabs(across(p)) < half * (IsArmPart(injury.place.region) ? 0.7f : 1.0f)); };
        const bool head = injury.place.region == Region::Head || injury.place.region == Region::Face;

        // his blood in the cloth: a ragged stain with a dark middle
        const float stain = (bleeding ? 0.034f : 0.021f);
        around(c, stain * 1.5f, [&](size_t i, Point p)
               {
                   const float d = Away(p, c);
                   const float rag = 0.72f + 0.55f * SmoothNoise(p.x * 75 + float(n) * 9, p.y * 75) + 0.18f * SmoothNoise(p.x * 260, p.y * 260);
                   const float in = std::clamp((stain * rag - d) / (stain * 0.22f), 0.0f, 1.0f);
                   const Colour blood = d < 0.006f ? Colour{60, 5, 5} : bleeding ? Colour{215, 25, 20} : Colour{150, 22, 18};
                   blend(i, blood, in * 0.92f, 0.35f);
               });
        const Colour cloth{225, 225, 205};
        if (dressed)
        {
            // a bandage round the limb or the head, a pad taped on elsewhere
            constexpr float Half = 0.026f, Pad = 0.027f;
            around(c, limb || head ? 0.14f : Pad * 1.7f, [&](size_t i, Point p)
                   {
                       const float a = along(p), b = across(p);
                       float in = 0, shade = 1;
                       if (limb || head)
                       {
                           const bool his = limb ? bound(i, p) : picture.part[i] && PlaceOf(picture.part[i]).region == Region::Head;
                           in = his ? soft(Half - std::fabs(a + 0.15f * b)) : 0;
                           const float turns = (a + 0.35f * b) / 0.012f; // its windings
                           shade = 0.78f + 0.22f * std::min(1.0f, std::fabs(turns - std::round(turns)) * 5);
                       }
                       else
                       {
                           const float tape = std::min(Pad * 1.55f - std::fabs(b), 0.0045f - std::fabs(std::fabs(a) - Pad * 0.55f));
                           in = soft(std::max(tape, std::min(Pad - std::fabs(b), Pad - std::fabs(a))));
                           shade = std::max(std::fabs(a), std::fabs(b)) > Pad - 0.002f ? 0.72f : 1.0f;
                       }
                       blend(i, {cloth.r * shade, cloth.g * shade, cloth.b * shade}, in, 0.45f);
                       if (bleeding && in > 0)
                       {
                           const float d = Away(p, c) + 0.01f * SmoothNoise(p.x * 120, p.y * 120);
                           blend(i, {190, 30, 25}, in * std::clamp((0.021f - d) * 90, 0.0f, 0.85f), 0.45f);
                       }
                   });
        }
        if (injury.tourniquet && limb)
        {
            // above the wound, as far up as the limb goes
            float top = 0;
            around(c, 0.13f, [&](size_t i, Point p) { top = onLimb(i) && std::fabs(across(p)) < 0.02f ? std::min(top, along(p)) : top; });
            const float at = std::max(-0.06f, top + 0.014f);
            around(c, 0.15f, [&](size_t i, Point p)
                   {
                       const float a = along(p) - at;
                       blend(i, {20, 30, 15}, bound(i, p) ? soft(0.0105f - std::fabs(a)) : 0, 0.5f);
                       blend(i, {235, 185, 60}, bound(i, p) ? soft(0.0080f - std::fabs(a)) : 0, 0.5f);
                       // (its stick)
                       const float stick = std::min(0.0032f - std::fabs(a - 0.35f * across(p)), 0.017f - std::fabs(across(p)));
                       blend(i, {35, 30, 20}, onLimb(i) ? soft(stick) : 0, 0.6f);
                   });
        }
        if (injury.splinted && limb)
        {
            float side = 0.012f;
            around(c, 0.1f, [&](size_t i, Point p) { side = onLimb(i) && std::fabs(along(p)) < 0.01f ? std::max(side, std::fabs(across(p))) : side; });
            around(c, 0.15f, [&](size_t i, Point p)
                   {
                       const float a = std::fabs(along(p)), b = std::fabs(across(p));
                       const float board = soft(std::min(0.082f - a, 0.0062f - std::fabs(b - side)));
                       const float tie = soft(std::min(side - b, 0.0042f - std::fabs(a - 0.055f)));
                       if (board > 0)
                       {
                           const float lit = 0.75f + 0.25f * SmoothNoise(along(p) * 40, across(p) * 900);
                           rgb[i] = {rgb[i].r + (205 * lit - rgb[i].r) * board, rgb[i].g + (170 * lit - rgb[i].g) * board, rgb[i].b + (100 * lit - rgb[i].b) * board};
                           alpha[i] = std::max(alpha[i], board);
                       }
                       else if (onLimb(i))
                       {
                           blend(i, cloth, tie, 0.45f);
                       }
                   });
        }
    }
    std::vector<uint8_t> out(size * 4, 0);
    const float life = dead ? 0.45f : 1.0f;
    for (size_t i = 0; i < size; i++)
    {
        out[i * 4] = uint8_t(std::clamp(rgb[i].r * life, 0.0f, 255.0f));
        out[i * 4 + 1] = uint8_t(std::clamp(rgb[i].g * life, 0.0f, 255.0f));
        out[i * 4 + 2] = uint8_t(std::clamp(rgb[i].b * life, 0.0f, 255.0f));
        out[i * 4 + 3] = uint8_t(std::clamp(alpha[i], 0.0f, 1.0f) * 255);
    }
    return out;
}
} // namespace Poseidon::SoldierPicture
