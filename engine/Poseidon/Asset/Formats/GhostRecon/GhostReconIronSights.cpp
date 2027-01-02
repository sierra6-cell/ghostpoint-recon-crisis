#include <Poseidon/Asset/Formats/GhostRecon/GhostReconIronSights.hpp>

#include <algorithm>
#include <cmath>
#include <atomic>
#include <functional>
#include <thread>
#include <string>

namespace Poseidon::Asset::Formats::GhostRecon
{
namespace
{
// Shapes are signed distance fields in milliradians at the eye (x right, y
// up, 0 = point of aim): negative inside. Real sizes become angles by
// dividing millimetres by the distance from the eye in metres.
using Sdf = std::function<float(float x, float y)>;

float Len(float x, float y)
{
    return std::sqrt(x * x + y * y);
}

Sdf Box(float cx, float cy, float hx, float hy, float round = 0)
{
    return [=](float x, float y)
    {
        float qx = std::fabs(x - cx) - hx + round, qy = std::fabs(y - cy) - hy + round;
        return Len(std::max(qx, 0.0f), std::max(qy, 0.0f)) + std::min(std::max(qx, qy), 0.0f) - round;
    };
}

// Box by its edges.
Sdf Rect(float left, float bottom, float right, float top, float round = 0)
{
    return Box((left + right) / 2, (bottom + top) / 2, (right - left) / 2, (top - bottom) / 2, round);
}

Sdf Circle(float cx, float cy, float r)
{
    return [=](float x, float y) { return Len(x - cx, y - cy) - r; };
}

Sdf Ring(float cx, float cy, float r, float wall)
{
    return [=](float x, float y) { return std::fabs(Len(x - cx, y - cy) - r) - wall / 2; };
}

// A line `width` wide from (ax, ay) to (bx, by), round-ended.
Sdf Line(float ax, float ay, float bx, float by, float width)
{
    return [=](float x, float y)
    {
        float px = x - ax, py = y - ay, dx = bx - ax, dy = by - ay;
        float h = std::clamp((px * dx + py * dy) / std::max(dx * dx + dy * dy, 1e-9f), 0.0f, 1.0f);
        return Len(px - dx * h, py - dy * h) - width / 2;
    };
}

// Closed polygon (any winding).
Sdf Polygon(std::vector<std::pair<float, float>> v)
{
    return [v](float x, float y)
    {
        float d = 1e30f, s = 1;
        for (size_t i = 0, j = v.size() - 1; i < v.size(); j = i, i++)
        {
            float ex = v[j].first - v[i].first, ey = v[j].second - v[i].second;
            float wx = x - v[i].first, wy = y - v[i].second;
            float h = std::clamp((wx * ex + wy * ey) / (ex * ex + ey * ey), 0.0f, 1.0f);
            d = std::min(d, Len(wx - ex * h, wy - ey * h));
            bool c1 = y >= v[i].second, c2 = y < v[j].second, c3 = ex * wy > ey * wx;
            if ((c1 && c2 && c3) || (!c1 && !c2 && !c3))
            {
                s = -s;
            }
        }
        return s * d;
    };
}

Sdf Union(std::vector<Sdf> parts)
{
    return [parts](float x, float y)
    {
        float d = 1e30f;
        for (const Sdf& p : parts)
        {
            d = std::min(d, p(x, y));
        }
        return d;
    };
}

Sdf Minus(Sdf a, Sdf b)
{
    return [a, b](float x, float y) { return std::max(a(x, y), -b(x, y)); };
}

Sdf Intersect(Sdf a, Sdf b)
{
    return [a, b](float x, float y) { return std::max(a(x, y), b(x, y)); };
}

Sdf MirrorX(Sdf a)
{
    return [a](float x, float y) { return a(std::fabs(x), y); };
}

// Hollow rectangle: a frame `wall` thick inside the edges.
Sdf Frame(float left, float bottom, float right, float top, float wall)
{
    return Minus(Rect(left, bottom, right, top), Rect(left + wall, bottom + wall, right - wall, top - wall));
}

// The receiver (or whatever carries the rear sight) under the sights, `halfWidth`
// wide at `top` and widening toward the eye at the bottom of the view.
Sdf Toward(float halfWidth, float top)
{
    return Polygon({{-halfWidth, top}, {halfWidth, top}, {halfWidth * 2.5f + 60, -400}, {-halfWidth * 2.5f - 60, -400}});
}

// Text in seven-segment strokes (digits and '.'), `h` tall, bottom left at (x, y).
Sdf Text(const std::string& text, float x, float y, float h, float stroke)
{
    static const unsigned char Segments[10] = {0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F};
    std::vector<Sdf> parts;
    const float w = h * 0.5f;
    for (char c : text)
    {
        if (c == '.')
        {
            parts.push_back(Circle(x + stroke * 0.6f, y + stroke * 0.6f, stroke * 0.7f));
            x += stroke * 2.5f;
            continue;
        }
        if (c == '-')
        {
            parts.push_back(Line(x, y + h / 2, x + w, y + h / 2, stroke));
            x += w * 1.6f;
            continue;
        }
        if (c < '0' || c > '9')
        {
            x += w * 1.5f;
            continue;
        }
        unsigned char s = Segments[c - '0'];
        const float m = y + h / 2, t = y + h;
        // a top, b top right, c bottom right, d bottom, e bottom left, f top left, g middle
        const float seg[7][4] = {{x, t, x + w, t},         {x + w, t, x + w, m}, {x + w, m, x + w, y}, {x, y, x + w, y},
                                 {x, m, x, y},             {x, t, x, m},         {x, m, x + w, m}};
        for (int i = 0; i < 7; i++)
        {
            if (s & (1 << i))
            {
                parts.push_back(Line(seg[i][0], seg[i][1], seg[i][2], seg[i][3], stroke));
            }
        }
        x += w * 1.6f;
    }
    return Union(parts);
}

struct Color
{
    float r, g, b, a;
};
// The pictures are stored with 4 bits per channel, so colours sit exactly on
// its levels (n/15): between levels, dark greys round to tinted ones.
constexpr float Level(int n)
{
    return n / 15.0f;
}
// Blued steel: the front sight, sharp, and the rear sight near the eye, out of
// focus. Not colours but markers (negative red): Picture::Add draws parts in
// them as bevelled metal lit from above (Bevel).
constexpr Color FrontMetal{-1, 0, 0, 1};
constexpr Color RearMetal{-2, 0, 0, 1};
constexpr Color Ink{0, 0, 0, 1};
constexpr Color WhiteDot{Level(14), Level(14), Level(13), 1};
constexpr Color Glass{Level(8), Level(10), Level(11), Level(1)}; // a launcher's clear plastic front sight
constexpr Color Black{0, 0, 0, 1};
constexpr Color Glove{Level(2), Level(2), Level(1), 1};
// Tritium-lit reticle parts (amber, as the ACOG's, the SUSAT's and the reflex's dot).
constexpr Color Tritium{Level(15), Level(6), Level(1), 1};
// The ELCAN's lit tip: green, as its own lamp lights it.
constexpr Color ElcanGreen{Level(3), Level(14), Level(4), 1};
// The night sight's reticle, light green: black would be lost on the dark image.
constexpr Color NightGreen{Level(8), Level(15), Level(8), 1};

// A colour over the picture (mrad): shaded metal, lit and dark faces.
using Shade = std::function<Color(float x, float y)>;

struct Layer
{
    Sdf shape;
    Color color;
    float blur;  // half-width of the soft edge (mrad); 0 = as sharp as the pixels allow
    Shade shade; // when set, the colour at each point (its alpha the coverage)
};

// Grey of 4-bit level n (fractional levels are dithered between their neighbours).
Color Grey(float n, float alpha = 1)
{
    const float v = std::clamp(n, 0.0f, 15.0f) / 15;
    return {v, v, v, alpha};
}

// A metal part lit from above and a little from the left (as the reference
// photographs mostly are): its face at grey level `base`, and within `width`
// of its outline the edges lighter where they face the light and darker where
// they face away (`light` levels at most), so its thickness shows. A part
// drawn out of focus passes its blur: the band starts inside the soft edge.
Shade Bevel(Sdf s, float base, float width, float light = 3, float blur = 0)
{
    return [s, base, width, light, blur](float x, float y)
    {
        const float d = s(x, y);
        const float e = std::max(width * 0.25f, 0.05f);
        float gx = s(x + e, y) - s(x - e, y), gy = s(x, y + e) - s(x, y - e);
        const float gl = Len(gx, gy);
        if (gl > 0)
        {
            gx /= gl, gy /= gl;
        }
        const float facing = gx * -0.45f + gy * 0.89f;            // the outward edge toward the light
        const float edge = std::clamp(1 + (d + blur) / width, 0.0f, 1.0f); // 1 at the outline
        return Grey(base + light * edge * edge * facing);
    };
}

class Picture
{
public:
    // Far to near: later layers cover earlier ones.
    void Add(Sdf shape, Color color, float blur = 0)
    {
        if (color.r == FrontMetal.r)
        {
            Shade metal = Bevel(shape, 0.8f, 1.0f, 4.0f, blur);
            _layers.push_back({std::move(shape), color, blur, std::move(metal)});
            return;
        }
        if (color.r == RearMetal.r)
        {
            Shade metal = Bevel(shape, 0.9f, blur * 0.8f + 2, 3.5f, blur);
            _layers.push_back({std::move(shape), color, blur, std::move(metal)});
            return;
        }
        _layers.push_back({std::move(shape), color, blur, nullptr});
    }

    // Shaded: the colour varies over the shape.
    void Add(Sdf shape, Shade shade, float blur = 0)
    {
        _layers.push_back({std::move(shape), Color{0, 0, 0, 1}, blur, std::move(shade)});
    }

    // The sights brought closer to the eye than they are, drawn k times bigger
    // about the point of aim (iron sights: true size they are small on a
    // screen).
    void BringCloser(float k)
    {
        _closer = k;
    }

    // Everything drawn so far kept inside `clip` (a telescope's reticle inside its field).
    void ClipAll(const Sdf& clip)
    {
        for (Layer& l : _layers)
        {
            Sdf shape = l.shape;
            l.shape = [shape, clip](float x, float y) { return std::max(shape(x, y), clip(x, y)); };
        }
    }

    std::vector<uint8_t> Render(const SightPictureOptions& options) const
    {
        const int w = options.width, h = options.height;
        const float tanY = options.tanHalfFov * 0.75f, tanX = tanY * options.aspect;
        // A screen pixel's size in mrad (the picture is stretched to the screen,
        // whose pixels are square: the vertical size is the screen's).
        // (and in the drawing's units, which a sight brought closer magnifies)
        const float pixel = 2 * std::atan(tanY) * 1000 / h / _closer;
        std::vector<uint8_t> out(static_cast<size_t>(w) * h * 4, 0);
        // rows shared out over the processor's threads (the shapes are pure functions)
        std::atomic<int> next{0};
        auto rows = [&]()
        {
            for (int py = next++; py < h; py = next++)
            {
                const float y = std::atan((1 - (py + 0.5f) * 2 / h) * tanY) * 1000 / _closer;
                for (int px = 0; px < w; px++)
                {
                    const float x = std::atan(((px + 0.5f) * 2 / w - 1) * tanX) * 1000 / _closer;
                    float r = 0, g = 0, b = 0, a = 0; // premultiplied
                    for (const Layer& l : _layers)
                    {
                        const float soft = std::max(l.blur, pixel * 0.6f);
                        const float d = l.shape(x, y);
                        if (d >= soft)
                        {
                            continue;
                        }
                        const Color c = l.shade ? l.shade(x, y) : l.color;
                        float t = std::clamp((soft - d) / (2 * soft), 0.0f, 1.0f);
                        float cover = t * t * (3 - 2 * t) * c.a;
                        r = c.r * cover + r * (1 - cover);
                        g = c.g * cover + g * (1 - cover);
                        b = c.b * cover + b * (1 - cover);
                        a = cover + a * (1 - cover);
                    }
                    uint8_t* o = &out[(static_cast<size_t>(py) * w + px) * 4];
                    if (a > 0)
                    {
                        // the 4-bit levels the texture keeps, chosen here with an ordered
                        // dither (the same on every channel, so greys stay grey): shading
                        // needs more levels than that, and the dither hides the steps;
                        // colours on a level stay on it
                        static const int bayer[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
                        const float dither = (bayer[py % 4][px % 4] + 0.5f) / 16;
                        auto level = [dither](float v)
                        {
                            const int n = static_cast<int>(std::floor(std::clamp(v, 0.0f, 1.0f) * 15 + 1e-4f + dither * 0.999f));
                            return static_cast<uint8_t>(std::min(n, 15) * 17);
                        };
                        o[0] = level(r / a);
                        o[1] = level(g / a);
                        o[2] = level(b / a);
                        o[3] = static_cast<uint8_t>(std::clamp(a, 0.0f, 1.0f) * 255 + 0.5f);
                    }
                }
            }
        };
        std::vector<std::thread> threads;
        for (unsigned t = 1; t < std::max(1u, std::thread::hardware_concurrency()); t++)
        {
            threads.emplace_back(rows);
        }
        rows();
        for (auto& t : threads)
        {
            t.join();
        }
        return out;
    }

private:
    std::vector<Layer> _layers;
    float _closer = 1;
};

// Millimetres at `metres` from the eye, in mrad.
constexpr float At(float mm, float metres)
{
    return mm / metres;
}

// A peep (aperture) rear sight close to the eye, as the eye sees it focused on
// the front sight: a soft dark ring round a bright hole, over the plate and
// whatever carries it.
void Peep(Picture& p, float hole, float blur, Sdf body)
{
    p.Add(Minus(std::move(body), Circle(0, 0, hole)), RearMetal, blur);
}

// The top of a launcher tube under the sights, out of focus at the bottom of the view.
Sdf LauncherTube()
{
    return Rect(-200, -420, 200, -150, 60);
}

// A telescope's eyepiece, as the eye sees it a few centimetres behind it: the
// clear field, round (or the rounded square of a sight in a carry handle), in
// a dark, out-of-focus housing that fades out into the view around it (the
// engine's picture-in-picture surroundings show past it).
enum class Eyepiece
{
    Round,
    Square,
};

void ScopeField(Picture& p, const IronSightOptions& options, Eyepiece shape = Eyepiece::Round, float size = 1)
{
    const float half = std::atan(options.tanHalfFov * 0.75f) * 1000;
    Sdf field;
    if (shape == Eyepiece::Round)
    {
        field = Circle(0, 0, half * 0.84f * size);
    }
    else
    {
        field = Box(0, 0, half * 0.74f * size, half * 0.68f * size, half * 0.22f * size);
    }
    p.ClipAll(field); // the reticle ends at the field's edge
    // the housing: dark, its inner edge soft, its outer edge softer still
    const float wall = half * 0.2f;
    Sdf housing = [field, wall](float x, float y)
    {
        const float d = field(x, y);
        return std::max(-d, d - wall);
    };
    p.Add(housing, Color{Level(1), Level(1), Level(1), 1}, half * 0.035f);
    Sdf rim = [field, wall](float x, float y) { return std::fabs(field(x, y) - wall * 1.25f) - wall * 0.35f; };
    p.Add(rim, Color{Level(1), Level(1), Level(1), Level(9)}, half * 0.09f);
}

void M16(Picture& p)
{
    // Front sight 0.58 m from the eye (500 mm sight radius): 1.8 mm square post
    // between the base's triangular protective ears.
    const float f = 0.58f;
    p.Add(Union({Rect(-At(0.9f, f), -40, At(0.9f, f), 0),
                 MirrorX(Polygon({{11.5f, 2}, {14, 2}, {24, -26}, {11.5f, -26}})),
                 Polygon({{-24, -26}, {24, -26}, {34, -70}, {-34, -70}})}),
          FrontMetal);
    // A2 rear sight in the carry handle, 8 cm from the eye: an out-of-focus ring
    // with its protective ears, over the handle.
    Peep(p, 34, 16,
         Union({Rect(-80, -120, 80, 85, 30), MirrorX(Rect(80, -110, 120, 30, 18)), Rect(-120, -400, 120, -95, 20)}));
}

// Trijicon reflex (Ghost Recon's M4 and M16 carry one): through the tube,
// 15 cm from the eye and out of focus, the front sight post just under the
// lit dot (lower co-witness), the dot the point of aim; the lens faintly tinted.
void Reflex(Picture& p, Color dot)
{
    const float f = 0.58f;
    const float postTop = -3; // the post just under the dot
    p.Add(Union({Rect(-At(0.9f, f), postTop - 40, At(0.9f, f), postTop),
                 MirrorX(Polygon({{11.5f, postTop + 2}, {14, postTop + 2}, {24, postTop - 26}, {11.5f, postTop - 26}})),
                 Polygon({{-24, postTop - 26}, {24, postTop - 26}, {34, postTop - 70}, {-34, postTop - 70}})}),
          FrontMetal);
    const float field = 140; // the tube's clear field, as it fills the view at the cheek
    p.Add(Circle(0, 0, field), Color{Level(7), Level(10), Level(8), Level(1)}); // lens tint
    p.Add(Circle(0, 0, 1.6f), dot, 0.5f); // the dot (4 MOA)
    // the tube, its hood and mount, and the receiver under it, all out of focus
    p.Add(Minus(Union({Circle(0, 0, field + 60), Rect(-70, -400, 70, -field, 20), Toward(60, -field - 20)}),
                Circle(0, 0, field)),
          RearMetal, 16);
}

// AK pattern, as the eye sees it focused on the front sight (from photographs
// down the sights): the front post between round, open-topped ears, sharp; the
// rear sight leaf with its U-notch on the rear sight block, out of focus; and
// the dust cover's rounded top running back to the eye, blurred and shiny
// along its crown. Every part bevelled (Bevel). Distances from the eye to the
// rear and front sights (m).
void AK(Picture& p, float rear, float front)
{
    // the front sight, sharp: a 2 mm post with a rounded top between the hood's
    // ears (13 mm across, 2.2 mm thick, open on top), on the sight base
    const float post = At(1.0f, front), earR = At(6.5f, front), wall = At(2.2f, front);
    const float earTop = At(1.5f, front);
    Sdf postShape = Union({Rect(-post, -At(14, front), post, -post), Circle(0, -post, post)});
    Sdf ears = Intersect(Ring(0, -earR * 0.4f, earR + wall / 2, wall), Rect(-100, -100, 100, earTop));
    Sdf base = Rect(-At(9, front), -At(30, front), At(9, front), -At(10, front), At(1, front));
    Sdf frontSight = Union({postShape, ears, base});
    p.Add(frontSight, Bevel(frontSight, 0.8f, wall * 0.45f, 4.0f));

    // the rear sight block under the leaf, its sloping sides, out of focus
    const float coverTop = -At(22, rear), coverHalf = At(17, rear);
    const float blockTop = -At(8, rear), blockHalf = At(13, rear);
    Sdf block = Polygon({{-blockHalf, blockTop}, {blockHalf, blockTop}, {blockHalf * 1.25f, coverTop - 4},
                         {-blockHalf * 1.25f, coverTop - 4}});
    p.Add(block, Bevel(block, 1.3f, At(3, rear), 2.0f, At(1.5f, rear)), At(1.5f, rear));

    // the leaf, 21 mm wide and 2 mm thick, its notch 2.6 mm wide and 2 mm deep,
    // round-bottomed; out of focus, its top face and the notch's walls lit
    const float hw = At(10.5f, rear), notch = At(1.3f, rear), depth = At(2.0f, rear);
    Sdf cut = Union({Rect(-notch, -depth + notch, notch, 10), Circle(0, -depth + notch, notch)});
    Sdf leaf = Minus(Rect(-hw, blockTop - 2, hw, 0, At(0.8f, rear)), cut);
    p.Add(leaf, Bevel(leaf, 0.9f, At(1.6f, rear), 3.5f, At(1.0f, rear)), At(1.0f, rear));

    // the dust cover, nearest the eye: from the rear sight block (its front
    // 22 mm under the sight line) back past the cheek, its crown widening as
    // it nears the eye, shiny along the top
    Sdf cover = Polygon({{-coverHalf, coverTop}, {coverHalf, coverTop}, {coverHalf + 450, coverTop - 600},
                         {-coverHalf - 450, coverTop - 600}});
    Shade coverShade = [coverTop, coverHalf](float x, float y)
    {
        const float half = coverHalf + std::max(coverTop - y, 0.0f) * 0.75f;
        const float across = x / half;                                     // -1..1 over the crown
        const float sheen = std::exp(-across * across * 9);                // the light along the crown
        const float toward = std::clamp((coverTop - y) / 300, 0.0f, 1.0f); // nearer the eye
        return Grey(1.4f + 3.0f * sheen * (1 - 0.5f * toward) - 0.8f * std::fabs(across) + 0.4f * toward);
    };
    p.Add(cover, coverShade, At(4, 0.18f));
}

void MP5(Picture& p)
{
    // Front ring hood 0.41 m from the eye (340 mm radius plus the drum): a ring
    // of 11 mm bore round a 1.8 mm post whose tip is the ring's centre.
    const float f = 0.41f;
    const float ring = At(6.2f, f), wall = At(1.6f, f);
    p.Add(Union({Ring(0, 0, ring, wall), Rect(-At(0.9f, f), -ring, At(0.9f, f), 0),
                 Rect(-At(2.5f, f), -At(14, f), At(2.5f, f), -ring),
                 Polygon({{-At(6, f), -At(14, f)}, {At(6, f), -At(14, f)}, {At(9, f), -At(30, f)},
                          {-At(9, f), -At(30, f)}})}),
          FrontMetal);
    // Rotary drum 7 cm from the eye between its protective wings; the front
    // ring sits inside its blurred aperture.
    Peep(p, 40, 14, Union({Circle(0, -10, 80), MirrorX(Rect(85, -150, 130, 20, 20)), Rect(-135, -400, 135, -70, 25)}));
}

void M249(Picture& p)
{
    const float f = 0.61f;
    p.Add(Union({Rect(-At(1.1f, f), -At(25, f), At(1.1f, f), 0),
                 MirrorX(Polygon({{At(6, f), 0}, {At(8, f), 0}, {At(10, f), -At(16, f)}, {At(6, f), -At(16, f)}})),
                 Rect(-At(10, f), -At(40, f), At(10, f), -At(16, f))}),
          FrontMetal);
    // Peep on the feed cover, 12 cm from the eye, between the tall guard wings
    // and the windage and elevation drums, over the feed cover.
    const float r = 0.12f;
    Peep(p, 30, 12,
         Union({Rect(-65, -110, 65, 55, 15), MirrorX(Rect(At(17, r), -110, At(21, r), At(13, r), 12)),
                MirrorX(Box(At(13, r), -At(6, r), At(4, r), At(7, r), 10)), Rect(-160, -400, 160, -90, 15)}));
}

void MG3(Picture& p)
{
    // Barleycorn 0.78 m from the eye (430 mm radius).
    const float f = 0.78f;
    p.Add(Polygon({{0, 0}, {At(2, f), -At(3.5f, f)}, {At(2, f), -At(20, f)}, {-At(2, f), -At(20, f)},
                   {-At(2, f), -At(3.5f, f)}}),
          FrontMetal);
    // V-notch tangent leaf 0.35 m from the eye; the receiver below.
    const float r = 0.35f;
    Sdf leaf = Rect(-At(11, r), -At(22, r), At(11, r), 0);
    Sdf v = Polygon({{0, -At(2.5f, r)}, {At(4, r), 10}, {-At(4, r), 10}});
    p.Add(Union({Minus(leaf, v), Toward(At(20, r), -At(15, r))}), RearMetal, At(0.6f, r));
}

void M60(Picture& p)
{
    // Blade on the barrel, 0.79 m from the eye.
    const float f = 0.79f;
    p.Add(Rect(-At(1.2f, f), -At(18, f), At(1.2f, f), 0), FrontMetal);
    // Peep in the raised leaf, 0.25 m from the eye, its base and the receiver below.
    const float r = 0.25f;
    Peep(p, 16, 7,
         Union({Rect(-At(7, r), -At(12, r), At(7, r), At(6, r), 6),
                Rect(-At(9, r), -At(30, r), At(9, r), -At(11, r), 3), Toward(At(22, r), -At(28, r))}));
}

// Pistols at arm's length: rear sight `rear` m and front sight `front` m from the eye.
void Pistol(Picture& p, float rear, float front, float blade, float notch, float block, float slide, bool dots)
{
    p.Add(Rect(-At(blade / 2, front), -At(6, front), At(blade / 2, front), 0), FrontMetal);
    if (dots)
    {
        p.Add(Circle(0, -At(1.7f, front), At(1.1f, front)), WhiteDot);
    }
    Sdf sight = Minus(Rect(-At(block / 2, rear), -At(4, rear), At(block / 2, rear), 0),
                      Rect(-At(notch / 2, rear), -At(3, rear), At(notch / 2, rear), 5));
    // the slide's back face and the frame below it
    Sdf body = Union({Rect(-At(slide / 2, rear), -At(32, rear), At(slide / 2, rear), -At(3, rear), At(2, rear)),
                      Rect(-At(slide / 2 - 4, rear), -400, At(slide / 2 - 4, rear), -At(30, rear), At(2, rear))});
    p.Add(Union({sight, body}), RearMetal, At(0.4f, rear));
    if (dots)
    {
        const float dx = At(notch / 2 + 3, rear);
        p.Add(Union({Circle(-dx, -At(1.8f, rear), At(1.1f, rear)), Circle(dx, -At(1.8f, rear), At(1.1f, rear))}),
              WhiteDot, At(0.4f, rear));
    }
    // gloved hands round the grip, below the slide
    p.Add(Union({Rect(-80, -400, 80, -At(36, rear), 35), Rect(-At(slide / 2 + 6, rear), -At(60, rear), -At(slide / 2 - 8, rear), -At(30, rear), 8)}),
          Glove, 6);
}

// A range in hundreds of metres as the sights mark it: "1", "1.5", "2".
std::string Hundreds(float range)
{
    const int tens = static_cast<int>(range / 10 + 0.5f);
    std::string s = std::to_string(tens / 10);
    if (tens % 10)
    {
        s += "." + std::to_string(tens % 10);
    }
    return s;
}

float LowestMark(const IronSightOptions& o)
{
    return o.marks.empty() ? 20 : o.marks.back().drop;
}

void Law(Picture& p, const IronSightOptions& o)
{
    // Front sight 0.65 m from the eye: clear plastic in a flip-up frame with a
    // range ladder down its middle printed in red-brown (the M72's: a line every
    // 25 m, every 50 m numbered in metres) and lead crosses for a target crossing
    // at 15 mph either side of the numbered lines from 100 m. Hold the line for
    // the range on the target.
    float hw = 30;
    for (const RangeMark& m : o.marks)
    {
        if (m.range <= 200)
        {
            hw = std::max(hw, m.lead + 8);
        }
    }
    const float top = 14, bottom = -LowestMark(o) - 14;
    p.Add(Rect(-hw, bottom, hw, top), Glass);
    const float line = 0.45f;
    std::vector<Sdf> ink = {Line(0, top, 0, bottom, line), Line(-3, 0, 3, 0, line)};
    for (const RangeMark& m : o.marks)
    {
        const float y = -m.drop;
        const int metres = static_cast<int>(m.range + 0.5f);
        const bool hundred = metres % 100 == 0, numbered = metres % 50 == 0;
        const float half = hundred ? 6 : numbered ? 4 : 2.5f;
        ink.push_back(Line(-half, y, half, y, line));
        if (!numbered)
        {
            continue; // (a 25 m line: short, unnumbered)
        }
        ink.push_back(Text(std::to_string(metres), half + 1.5f, y - 1.2f, 2.4f, 0.35f));
        if (m.range >= 100 && m.lead < hw - 2)
        {
            for (float side : {-1.0f, 1.0f})
            {
                ink.push_back(Line(side * m.lead, y - 2, side * m.lead, y + 2, line));
                ink.push_back(Line(side * m.lead - 2, y, side * m.lead + 2, y, line));
            }
        }
    }
    p.Add(Union(ink), Color{Level(9), Level(4), Level(2), 1}); // red-brown print
    p.Add(Union({Frame(-hw - 3, bottom - 3, hw + 3, top + 3, 3), Rect(-6, -400, 6, bottom - 2)}), FrontMetal);
    // Rear peep on the flip-up sight, 6 cm from the eye, over the tube.
    Peep(p, 100, 25, Union({Rect(-150, -170, 150, 140, 50), LauncherTube()}));
}

void Rpg75(Picture& p, const IronSightOptions& o)
{
    // Front sight 0.6 m from the eye: an open frame with an aiming wire for each
    // range (marked in hundreds of metres; the 200 m wire across the frame,
    // marked into quarters for leading a crossing target) and, below them,
    // windows for judging range to a tank 6 m long and 2 m tall at 100, 150 and
    // 200 m.
    const float hw = 36, top = 12, wire = 0.5f;
    const float floorY = -LowestMark(o) - 30, bottom = floorY - 4;
    std::vector<Sdf> marks;
    for (const RangeMark& m : o.marks)
    {
        const float y = -m.drop;
        const bool main = static_cast<int>(m.range + 0.5f) == 200;
        const float half = main ? hw : 12;
        marks.push_back(Line(-half, y, half, y, wire));
        marks.push_back(Text(Hundreds(m.range), half + 1.5f, y - 1.5f, 3, 0.45f));
        if (main)
        {
            marks.push_back(Line(-hw / 2, y - 3, -hw / 2, y + 3, wire * 2));
            marks.push_back(Line(hw / 2, y - 3, hw / 2, y + 3, wire * 2));
        }
    }
    marks.push_back(Line(0, 4, 0, -LowestMark(o) - 3, wire));
    const struct
    {
        float range;
        const char* label;
    } windows[] = {{100, "1"}, {150, "1.5"}, {200, "2"}};
    for (const auto& w : windows)
    {
        float halfLen = 3000 / w.range, height = 2000 / w.range;
        marks.push_back(Frame(-halfLen, floorY, halfLen, floorY + height, wire));
        marks.push_back(Text(w.label, halfLen + 1.5f, floorY + height - 3, 3, 0.45f));
    }
    p.Add(Union(marks), Ink);
    p.Add(Union({Frame(-hw - 3, bottom - 3, hw + 9, top, 3), Rect(-5, -400, 5, bottom - 2)}), FrontMetal);
    Peep(p, 100, 25, Union({Rect(-150, -170, 150, 140, 50), LauncherTube()}));
}

void CarlGustav(Picture& p, const IronSightOptions& o)
{
    // 3x telescope: a cross with lead marks every 10 mrad along the horizontal
    // and the range ladder (hundreds of metres) under the centre, where the
    // HEAT round falls at each range.
    const float t = 0.3f;
    std::vector<Sdf> r = {Line(-200, 0, -4, 0, t), Line(4, 0, 200, 0, t), Line(0, 4, 0, 200, t),
                          Line(0, -4, 0, -LowestMark(o) - 6, t), Circle(0, 0, 0.5f)};
    for (int i = 1; i <= 4; i++)
    {
        float x = i * 10.0f, h = i % 2 ? 1.5f : 2.5f;
        r.push_back(Line(-x, -h, -x, h, t));
        r.push_back(Line(x, -h, x, h, t));
    }
    for (size_t i = 0; i < o.marks.size(); i++)
    {
        const RangeMark& m = o.marks[i];
        float hw = std::max(2.0f, 6 - static_cast<float>(i) * 0.5f);
        r.push_back(Line(-hw, -m.drop, hw, -m.drop, t));
        r.push_back(Text(Hundreds(m.range), -hw - 4.5f, -m.drop - 1.5f, 3, 0.35f));
    }
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}

void Fagot(Picture& p, const IronSightOptions& o)
{
    // 9Sh119(M1) 10x, its 5 degree field: a fine crosshair across the field, the
    // aiming mark a small cross in a circle at its middle (held on the target's
    // middle till the missile strikes), and the range finder's marks below it on
    // the right: a tank 2.3 m tall between the line and the mark at 500, 1000,
    // 1500, 2000 m (as published: no drawing of the real one; the owner 11-25)
    const float t = 0.08f;
    std::vector<Sdf> r = {Line(-60, 0, -3.2f, 0, t), Line(3.2f, 0, 60, 0, t), Line(0, -60, 0, -3.2f, t),
                          Line(0, 3.2f, 0, 60, t),   Ring(0, 0, 2.6f, 0.12f),   Line(-1.2f, 0, 1.2f, 0, t),
                          Line(0, -1.2f, 0, 1.2f, t)};
    for (const float range : {500.0f, 1000.0f, 1500.0f, 2000.0f})
    {
        const float h = 2300.0f / range, x = 7.5f + range / 500.0f * 3.0f; // (mils)
        r.push_back(Line(x, 0, x, -h, t));
        r.push_back(Line(x - 0.6f, -h, x + 0.6f, -h, t));
        r.push_back(Text(Hundreds(range), x - 1.0f, -h - 2.4f, 1.8f, 0.22f));
    }
    // (lit, amber: the owner 11-26)
    p.Add(Union(r), Tritium);
    ScopeField(p, o);
}

void At4(Picture& p)
{
    // Pop-up front sight 0.7 m from the eye: a post between two guards.
    const float f = 0.7f;
    p.Add(Union({Rect(-At(1.2f, f), -At(30, f), At(1.2f, f), 0), MirrorX(Rect(At(12, f), -At(30, f), At(15, f), At(3, f))),
                 Rect(-At(15, f), -At(36, f), At(15, f), -At(30, f))}),
          FrontMetal);
    Peep(p, 58, 22, Union({Rect(-105, -150, 105, 110, 40), LauncherTube()}));
}

void Pgo(Picture& p, const IronSightOptions& o)
{
    // PGO-7-pattern optical sight: a column of aiming chevrons, one where the
    // rocket falls at each range (hundreds of metres), the lead line through
    // the first with marks every 10 mrad, and the range finder for a target
    // 2.7 m tall (hundreds of metres).
    const float t = 0.35f;
    std::vector<Sdf> r;
    for (size_t i = 0; i < o.marks.size(); i++)
    {
        const float d = -o.marks[i].drop;
        r.push_back(Line(-2.5f, d - 2.5f, 0, d, t));
        r.push_back(Line(0, d, 2.5f, d - 2.5f, t));
        r.push_back(Text(Hundreds(o.marks[i].range), 3.5f, d - 2, 3, 0.35f));
        if (i == 0)
        {
            r.push_back(Line(-40, d, -6, d, t));
            r.push_back(Line(6, d, 40, d, t));
            for (int k = 1; k <= 4; k++)
            {
                r.push_back(Line(-k * 10.0f, d, -k * 10.0f, d - 2.5f, t));
                r.push_back(Line(k * 10.0f, d, k * 10.0f, d - 2.5f, t));
            }
        }
    }
    r.push_back(Line(0, -LowestMark(o) - 4, 0, -LowestMark(o) - 20, t));
    const float baseY = -30, x0 = -80;
    r.push_back(Line(x0, baseY, x0 + 52, baseY, t));
    float px = x0, py = baseY + 2700 / 200.0f;
    for (int hundreds = 2; hundreds <= 10; hundreds += 2)
    {
        float x = x0 + (hundreds - 2) * 6.5f, y = baseY + 2700 / (hundreds * 100.0f);
        r.push_back(Line(px, py, x, y, t));
        r.push_back(Line(x, baseY, x, baseY - 1.5f, t));
        r.push_back(Text(std::to_string(hundreds), x - (hundreds >= 10 ? 2.6f : 0.8f), baseY - 5.5f, 3, 0.35f));
        px = x;
        py = y;
    }
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}

void Acog(Picture& p, const IronSightOptions& o)
{
    // ACOG TA01 4x32: a lit chevron whose tip is the point of aim, a fine post
    // below it with bullet-drop lines for 400 to 800 m (5.56 mm, numbered in
    // hundreds), each as wide as a man (19 inches) at that range: where the
    // rounds strike (o.marks, the game's flight of the M855, zeroed at 100 m
    // on the chevron's tip), else the M855's published drops.
    const float t = 0.25f;
    std::vector<Sdf> r = {Line(0, 0, -2.4f, -2.4f, 0.6f), Line(0, 0, 2.4f, -2.4f, 0.6f)};
    p.Add(Union(r), Tritium);
    std::vector<Sdf> k = {Line(0, -3, 0, -45, t), Line(-60, 0, -12, 0, t), Line(12, 0, 60, 0, t)};
    struct Bdc
    {
        int hundreds;
        float drop;
    };
    std::vector<Bdc> bdc = {{4, 2.6f}, {5, 4.6f}, {6, 7.2f}, {7, 10.2f}, {8, 13.5f}}; // M855, mrad below the aim
    if (!o.marks.empty())
    {
        bdc.clear();
        for (const RangeMark& m : o.marks)
        {
            bdc.push_back({static_cast<int>(m.range / 100 + 0.5f), m.drop});
        }
    }
    // (the numbers no taller than the lines are apart)
    float gap = 2.4f;
    for (size_t i = 1; i < bdc.size(); i++)
    {
        gap = std::min(gap, bdc[i].drop - bdc[i - 1].drop);
    }
    const float digit = std::clamp(gap * 0.85f, 0.6f, 2.0f);
    for (const auto& b : bdc)
    {
        const float hw = 480.0f / (b.hundreds * 100) / 2; // 19 in (0.48 m) wide at the range
        k.push_back(Line(-hw, -b.drop, hw, -b.drop, t));
        k.push_back(Text(std::to_string(b.hundreds), hw + 0.6f, -b.drop - digit / 2, digit, std::max(0.15f, 0.125f * digit)));
    }
    p.Add(Union(k), Ink);
    ScopeField(p, o);
}

void Susat(Picture& p, const IronSightOptions& o)
{
    // SUSAT L9A1 4x: a tapered black pointer rising from the bottom of the
    // field, its tip (lit) the point of aim.
    p.Add(Polygon({{0, 0}, {2.2f, -9}, {4.5f, -200}, {-4.5f, -200}, {-2.2f, -9}}), Ink);
    p.Add(Polygon({{0, 0}, {1.3f, -4}, {-1.3f, -4}}), Tritium);
    // (the field as large as the other scopes', the picture-in-picture
    // aperture's: the surroundings show round it)
    ScopeField(p, o);
}

void Suit(Picture& p, const IronSightOptions& o)
{
    // SUIT L2A1 4x: a tapered black pointer coming down from the top of the field,
    // its tip (lit by tritium) the point of aim.
    p.Add(Polygon({{0, 0}, {2.0f, 8}, {4.2f, 200}, {-4.2f, 200}, {-2.0f, 8}}), Ink);
    p.Add(Polygon({{0, 0}, {1.2f, 3.6f}, {-1.2f, 3.6f}}), Tritium);
    ScopeField(p, o);
}

void Elcan(Picture& p, const IronSightOptions& o)
{
    // ELCAN C79 (and the M145, its machine-gun model) 3.4x: a black post
    // tapering up from the bottom of the field to a lit triangle whose point is
    // the aim; two horizontal ranging lines either side, the lower through the
    // point, 2.5 mrad apart (a head, 0.25 m, fills the gap at 100 m; head and
    // shoulders, 0.5 m, at 200 m; a whole man, 1.5 m, at 600 m), the lower
    // going on fine to the field's edge;
    // bullet-drop marks out from the post's sides where the rounds strike at
    // 400 to 800 m (o.marks), numbered in hundreds.
    const float t = 0.22f;
    p.Add(Polygon({{-1.1f, -3.0f}, {1.1f, -3.0f}, {3.6f, -200}, {-3.6f, -200}}), Ink);
    p.Add(Polygon({{0, 0}, {1.05f, -2.9f}, {-1.05f, -2.9f}}), ElcanGreen);
    std::vector<Sdf> k = {Line(-60, 0, -3.5f, 0, t),     Line(3.5f, 0, 60, 0, t),
                          Line(-22, 0, -3.5f, 0, 2 * t), Line(3.5f, 0, 22, 0, 2 * t),
                          Line(-22, 2.5f, -3.5f, 2.5f, 2 * t), Line(3.5f, 2.5f, 22, 2.5f, 2 * t)};
    std::vector<RangeMark> marks = o.marks;
    if (marks.empty())
    {
        marks = {{400, 2.6f, 0}, {500, 4.6f, 0}, {600, 7.2f, 0}, {700, 10.2f, 0}, {800, 13.5f, 0}}; // M855
    }
    float gap = 2.4f;
    for (size_t i = 1; i < marks.size(); i++)
    {
        gap = std::min(gap, marks[i].drop - marks[i - 1].drop);
    }
    const float digit = std::clamp(gap * 0.8f, 0.6f, 1.8f);
    for (const RangeMark& m : marks)
    {
        // (the post's half-width there)
        const float post = 1.1f + (3.6f - 1.1f) * (m.drop - 3.0f) / 197.0f;
        k.push_back(Line(-post - 2.2f, -m.drop, -post, -m.drop, t));
        k.push_back(Line(post, -m.drop, post + 2.2f, -m.drop, t));
        k.push_back(Text(Hundreds(m.range), post + 2.8f, -m.drop - digit / 2, digit, std::max(0.12f, 0.12f * digit)));
    }
    p.Add(Union(k), Ink);
    ScopeField(p, o);
}

void C79(Picture& p, const IronSightOptions& o)
{
    // ELCAN C79 3.4x, as the Canadian Forces' (the user's picture): a thick post rising
    // from below the middle to a pointed tip, lit, the aim; a fine horizontal line
    // through the tip, broken either side (8.5 mrad each way of the tip, then gaps
    // to 18-27.5 mrad); a short step 2.3 mrad below it, right of the post (2.3 to
    // 8.5 mrad), for ranging. No drop marks: the drum sets the range.
    const float t = 0.35f, post = 0.8f, point = 2.2f;
    p.Add(Polygon({{-post, -point}, {post, -point}, {post, -30.5f}, {-post, -30.5f}}), Ink);
    p.Add(Polygon({{0, 0}, {post, -point}, {-post, -point}}), ElcanGreen);
    p.Add(Union({Line(-8.5f, 0, -1.2f, 0, t), Line(1.2f, 0, 8.5f, 0, t), Line(-27.5f, 0, -18, 0, t),
                 Line(18, 0, 27.5f, 0, t), Line(2.3f, -2.3f, 8.5f, -2.3f, t)}),
          Ink);
    ScopeField(p, o);
}

void Aug(Picture& p, const IronSightOptions& o)
{
    // Steyr AUG 1.5x: a black ring; a man (1.8 m) at 300 m fills it, from its
    // inner edge to its inner edge.
    p.Add(Ring(0, 0, 3.7f, 1.4f), Ink);
    ScopeField(p, o);
}

void G36(Picture& p, const IronSightOptions& o)
{
    // G36 3x (its manual, "Optical sight reticle"): a ring whose inside is a 1.75 m man
    // at 400 m across (4.4 mrad), aimed with up to 200 m, its outer sides the lead for a
    // walker crossing at 200 m; a level line out to either side, to see a canted rifle;
    // below, on a post, the aim for 400 m and crossmarks for 600 and 800 m as tall as
    // a 1.75 m man there, numbered in hundreds (12-25: the ring was 12 mrad across).
    const float t = 0.25f, inside = 1.75f / 0.4f / 2;
    std::vector<Sdf> r = {Ring(0, 0, inside + t / 2, t), Circle(0, 0, 0.35f), Line(-30, 0, -inside - 4, 0, t),
                          Line(inside + 4, 0, 30, 0, t)};
    // (each where its round strikes, zeroed for 200 m: o.marks; one inside the ring, 400 m's,
    // the post's tip, numbered beside it; below it each a metre wide there)
    float tip = inside + t, low = inside + t;
    for (const RangeMark& m : o.marks)
    {
        const float hw = 500.0f / m.range, tall = 1750.0f / m.range;
        if (m.drop < inside)
        {
            tip = m.drop;
            r.push_back(Text(Hundreds(m.range), 0.6f, -m.drop - 0.45f, 0.9f, 0.11f));
            continue;
        }
        const float digit = 1.4f;
        r.push_back(Line(-hw, -m.drop, hw, -m.drop, t));
        if (m.range >= 600)
        {
            r.push_back(Line(0, -m.drop + tall / 2, 0, -m.drop - tall / 2, t));
        }
        r.push_back(Text(Hundreds(m.range), hw + 0.7f, -m.drop - digit / 2, digit, 0.12f * digit));
        low = std::max(low, m.drop + (m.range >= 600 ? tall / 2 : 0));
    }
    r.push_back(Line(0, -tip, 0, -low - 3, t * 0.8f));
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}
void Pvs4(Picture& p, const IronSightOptions& o)
{
    // AN/PVS-4 3.6x on a machine gun: a fine crosshair broken round a small
    // centre dot, stadia every 5 mrad on the horizontal, and range bars below
    // the aim for 400 to 1000 m (7.62 mm NATO, numbered in hundreds).
    const float t = 0.25f;
    std::vector<Sdf> r = {Circle(0, 0, 0.5f),          Line(-55, 0, -2.5f, 0, t), Line(2.5f, 0, 55, 0, t),
                          Line(0, 2.5f, 0, 55, t),     Line(0, -2.5f, 0, -55, t)};
    for (int s = 5; s <= 25; s += 5)
    {
        r.push_back(Line(-s, -1.2f, -s, 1.2f, t));
        r.push_back(Line(s, -1.2f, s, 1.2f, t));
    }
    const std::vector<RangeMark> old = {{400, 2.2f, 0}, {600, 5.0f, 0}, {800, 9.0f, 0}, {1000, 14.5f, 0}};
    for (const RangeMark& m : o.oldMarks ? old : o.marks)
    {
        const float hw = 1000.0f / m.range; // a vehicle-wide 2 m at the range
        r.push_back(Line(-hw, -m.drop, hw, -m.drop, t));
        r.push_back(Text(Hundreds(m.range), hw + 1, -m.drop - 1, 2, 0.25f));
    }
    p.Add(Union(r), NightGreen);
    ScopeField(p, o);
}

// The British Common Weapon Sight (Pilkington's Kite family, 1990s) 4x: a
// narrow upright chevron about 7 mrad wide and tall, its tip the point of aim,
// and a short bar out to each side just over the tip, the pair about 13 mrad
// across (as measured on a photo through a Kite's eyepiece, about 1 mrad a
// pixel). Seen through a 9 degree field, the reticle in the tube's colour.
void Cws(Picture& p, const IronSightOptions& o)
{
    const float t = 0.3f;
    std::vector<Sdf> r = {Line(-3.5f, -7, 0, 0, t), Line(0, 0, 3.5f, -7, t), Line(-6.5f, 0.8f, -1.0f, 0.8f, t),
                          Line(1.0f, 0.8f, 6.5f, 0.8f, t)};
    p.Add(Union(r), NightGreen);
    ScopeField(p, o);
}

// Hensoldt ZF 4x24 (Fero Z24, the G3's and HK21's claw-mounted scope): a heavy post rising
// from the bottom of the field to a point, the aim, and heavy bars in from either side
// stopping short of it (the "German" post and bars), the range set on the drum, 100 to 600 m.
void Zf4(Picture& p, const IronSightOptions& o)
{
    p.Add(Polygon({{0, 0}, {0.9f, -2.4f}, {0.9f, -200}, {-0.9f, -200}, {-0.9f, -2.4f}}), Ink);
    p.Add(Union({Rect(-200, -0.45f, -6.5f, 0.45f), Rect(6.5f, -0.45f, 200, 0.45f)}), Ink);
    ScopeField(p, o);
}

// Hensoldt ZF 6x42 (the PSG-1's): a fine crosshair, heavy posts out from it beyond 12 mrad to
// the left, right and below, and a small ring round the aim lit for the dusk.
void Zf6(Picture& p, const IronSightOptions& o)
{
    const float t = 0.12f;
    p.Add(Union({Line(-12, 0, -1.6f, 0, t), Line(1.6f, 0, 12, 0, t), Line(0, -12, 0, -1.6f, t), Line(0, 1.6f, 0, 40, t),
                 Rect(-200, -0.5f, -12, 0.5f), Rect(12, -0.5f, 200, 0.5f), Rect(-0.5f, -200, 0.5f, -12)}),
          Ink);
    p.Add(Ring(0, 0, 1.45f, 0.22f), Tritium);
    ScopeField(p, o);
}

// The Fero Z51 (Zeiss/Eltro, the Bundeswehr's G3, MG3 and Panzerfaust night sight, two
// cascaded first-generation tubes): no lines, only lit marks (as its manual's reticle
// figure and a photo through its eyepiece show them): a dot, the G3 zeroed on it at 100 m;
// below it a pair of short dashes either side of the line for 200 m and another for 400 m;
// then two rows of three T marks (a bar on a short stem) for the anti-tank launcher, their
// middle one the aim, the outer two the leads for a target crossing at 18 km/h, the rows
// about 15 mrad apart and the outer marks 20 mrad out (estimated from the photo's proportions).
void Z51(Picture& p, const IronSightOptions& o)
{
    const float t = 0.35f;
    std::vector<Sdf> r = {Circle(0, 0, 0.45f)};
    for (const float y : {-1.5f, -4.5f})
    {
        r.push_back(Line(-1.9f, y, -0.7f, y, t));
        r.push_back(Line(0.7f, y, 1.9f, y, t));
    }
    for (const float y : {-15.4f, -30.4f})
    {
        for (const float x : {-20.0f, 0.0f, 20.0f})
        {
            r.push_back(Line(x - 1.2f, y, x + 1.2f, y, t));
            r.push_back(Line(x, y, x, y - 1.4f, t));
        }
    }
    p.Add(Union(r), NightGreen);
    ScopeField(p, o);
}

// OKP-7 (AK-74, on the side rail): a red dot in a wide window with square-cut
// corners, the housing round it 12 cm from the eye and out of focus; through
// the window the rifle's own front sight below the dot.
void Okp7(Picture& p)
{
    const float f = 0.71f; // the AK's front sight
    const float post = At(1.0f, f);
    p.Add(Union({Rect(-post, -At(14, f) - 6, post, -6), Circle(0, -6, post)}), FrontMetal);
    const float hw = 210, hh = 120; // the window, as it fills the view at the cheek
    Sdf window = Box(0, 0, hw, hh, 18);
    p.Add(window, Color{Level(8), Level(9), Level(10), Level(1)}); // lens tint
    p.Add(Circle(0, 0, 1.4f), Color{Level(15), Level(1), Level(1), 1}, 0.5f);
    p.Add(Minus(Union({Box(0, 0, hw + 70, hh + 60, 30), Rect(-90, -420, 90, -hh, 20)}), window), RearMetal, 16);
}

// The 1P78's marks before they came from the game's flight of each round, twice
// as far down as the AK-74's (IronSightOptions::oldMarks).
const std::vector<RangeMark> OldAkScopeDrops = {{400, 1.8f, 0}, {500, 4.1f, 0}, {600, 6.9f, 0}, {700, 10.4f, 0}};

// A Russian scope's range finder, bottom left: the curve under which a man's
// height (1.7 m) fits at each range, marked 2 to 10 (hundreds of metres).
std::vector<Sdf> RussianRangeFinder(float t, float x0, float baseY)
{
    std::vector<Sdf> r = {Line(x0, baseY, x0 + 40, baseY, t)};
    float px = x0, py = baseY + 1700 / 200.0f;
    for (int hundreds = 2; hundreds <= 10; hundreds += 2)
    {
        const float x = x0 + (hundreds - 2) * 5.0f, y = baseY + 1700 / (hundreds * 100.0f);
        r.push_back(Line(px, py, x, y, t));
        r.push_back(Line(x, baseY, x, baseY - 1.2f, t));
        r.push_back(Text(std::to_string(hundreds), x - (hundreds >= 10 ? 2.0f : 0.6f), baseY - 4.5f, 2.4f, 0.28f));
        px = x, py = y;
    }
    return r;
}

// 1P78 Kashtan 2.8x: an aiming chevron, its tip the point of aim (the weapon's
// zero), short drop bars below it for the ranges beyond (numbered in hundreds),
// and the range finder; reticle lit red.
void Kashtan(Picture& p, const IronSightOptions& o)
{
    const float t = 0.35f;
    const Color lit{Level(14), Level(2), Level(1), 1};
    // (a small chevron, so the 400 m bar under it stays clear; each bar where
    // the round is at its range, its number to the left, no taller than the
    // bars are apart)
    p.Add(Union({Line(0, 0, -1.4f, -1.2f, 0.4f), Line(0, 0, 1.4f, -1.2f, 0.4f)}), lit);
    std::vector<Sdf> r;
    const std::vector<RangeMark>& marks = o.oldMarks ? OldAkScopeDrops : o.marks;
    float gap = 1.8f;
    for (size_t i = 1; i < marks.size(); i++)
    {
        gap = std::min(gap, marks[i].drop - marks[i - 1].drop);
    }
    // (an AK-74's barely a milliradian apart: finer bars and numbers)
    const float digit = std::min(1.5f, 0.83f * gap), bar = std::min(t, 0.2f * gap);
    for (const RangeMark& m : marks)
    {
        r.push_back(Line(-1.2f, -m.drop, 1.2f, -m.drop, bar));
        r.push_back(Text(Hundreds(m.range), -1.9f - digit, -m.drop - digit / 2, digit, 0.1333f * digit));
    }
    for (Sdf& s : RussianRangeFinder(t, -60, -22))
    {
        r.push_back(std::move(s));
    }
    p.Add(Union(r), lit);
    ScopeField(p, o);
}

// PSO-1 4x (the SVD's): the main chevron, its tip the point of aim at the range
// set on the drum; a mark every mil to 10 either side of it; three more chevrons
// below it, with 1000 m on the drum for 1100, 1200 and 1300 m (o.marks: the 7N1's
// flight); bottom left the range finder: a man 1.7 m tall, his feet on its
// line, fits under its curve at his range, 2 to 10 hundred metres.
void Pso1(Picture& p, const IronSightOptions& o)
{
    const float t = 0.2f;
    std::vector<Sdf> r;
    const auto chevron = [&](float y, float size)
    {
        r.push_back(Line(0, y, -0.8f * size, y - size, t * 1.3f));
        r.push_back(Line(0, y, 0.8f * size, y - size, t * 1.3f));
    };
    chevron(0, 1.5f);
    for (const RangeMark& m : o.marks)
    {
        chevron(-m.drop, 1.2f);
    }
    for (int mil = 2; mil <= 10; mil++)
    {
        const float h = mil == 10 ? 2.4f : mil == 5 ? 1.9f : 1.1f;
        for (const float side : {-1.0f, 1.0f})
        {
            r.push_back(Line(side * mil, 0, side * mil, -h, t));
        }
    }
    r.push_back(Text("10", -11.4f, -4.4f, 1.6f, 0.22f));
    r.push_back(Text("10", 9.8f, -4.4f, 1.6f, 0.22f));
    for (const float side : {-1.0f, 1.0f})
    {
        r.push_back(Line(side * 11.5f, 0, side * 24, 0, t * 1.6f));
    }
    const float below = -(o.marks.empty() ? 8.0f : o.marks.back().drop) - 2.4f;
    r.push_back(Line(0, below, 0, below - 12, t * 1.6f));
    const float baseY = -20, farX = -26, step = 2.6f;
    r.push_back(Line(farX, baseY, farX + 8 * step, baseY, t));
    const auto at = [&](float range) { return farX + (1000 - range) / 100 * step; };
    const auto height = [&](float range) { return baseY + 1700 / range; };
    // (the curve itself, not straight from mark to mark)
    for (float range = 200; range < 999; range += 25)
    {
        r.push_back(Line(at(range), height(range), at(range + 25), height(range + 25), t));
    }
    for (int hundreds = 2; hundreds <= 10; hundreds++)
    {
        const float range = hundreds * 100.0f, x = at(range), y = height(range);
        r.push_back(Line(x, y, x, y + (hundreds % 2 ? 0.8f : 1.3f), t));
        if (hundreds % 2 == 0)
        {
            r.push_back(Text(std::to_string(hundreds), x - (hundreds >= 10 ? 1.2f : 0.5f), y + 1.8f, 1.6f, 0.22f));
        }
    }
    r.push_back(Text("1.7", farX + 3 * step, baseY - 2.4f, 1.6f, 0.22f));
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}

// A laser device's red readout under the aim, its range blank until it fires ("----"), as its
// LEDs show it over the view.
constexpr Color LedRed{Level(15), Level(2), Level(1), 1};
void RangeReadout(Picture& p, float y, float h)
{
    const float w = h * 0.5f * 1.6f * 4;
    p.Add(Text("----", -w / 2, y, h, h * 0.12f), LedRed);
}

// The AN/PAQ-1's 10x sight (the owner's SOFLAM, 12-29): a fine crosshair broken round an open
// box, 2 mrad across, where its beam lands; marks every 5 mrad; the readout below.
void Soflam(Picture& p, const IronSightOptions& o)
{
    const float t = 0.05f;
    std::vector<Sdf> r = {Frame(-1, -1, 1, 1, t), Line(-40, 0, -2, 0, t), Line(2, 0, 40, 0, t), Line(0, 2, 0, 40, t),
                          Line(0, -2, 0, -40, t)};
    for (int s = 5; s <= 30; s += 5)
    {
        const float m = static_cast<float>(s), k = s % 10 ? 0.5f : 0.9f;
        r.push_back(Line(-m, -k, -m, k, t));
        r.push_back(Line(m, -k, m, k, t));
        r.push_back(Line(-k, m, k, m, t));
        r.push_back(Line(-k, -m, k, -m, t));
    }
    p.Add(Union(r), Ink);
    RangeReadout(p, -30, 3);
    ScopeField(p, o);
}

// The AN/PVS-6's 7x (the owner's MELIOS, 12-29): a crosshair broken round a ring 4 mrad across,
// a mil scale along the level line (a mark each 2, longer each 10); the readout below.
void Melios(Picture& p, const IronSightOptions& o)
{
    const float t = 0.07f;
    std::vector<Sdf> r = {Ring(0, 0, 2, t), Line(-55, 0, -3, 0, t), Line(3, 0, 55, 0, t), Line(0, 3, 0, 55, t),
                          Line(0, -3, 0, -55, t)};
    for (int s = 4; s <= 40; s += 2)
    {
        const float m = static_cast<float>(s), k = s % 10 ? 0.6f : 1.4f;
        r.push_back(Line(-m, 0, -m, k, t));
        r.push_back(Line(m, 0, m, k, t));
    }
    p.Add(Union(r), Ink);
    RangeReadout(p, -40, 4);
    ScopeField(p, o);
}

// The US 10x scopes' reticle (Leupold Mark 4 M3A): a fine crosshair with a dot every
// mil (a quarter of one wide) to 4 from the middle, the heavy posts from 5 mils on.
void MilDot(Picture& p, const IronSightOptions& o)
{
    const float t = 0.07f;
    std::vector<Sdf> r = {Line(-6, 0, 6, 0, t), Line(0, -6, 0, 6, t)};
    for (int mil = 1; mil <= 4; mil++)
    {
        const float m = static_cast<float>(mil);
        for (const auto& [x, y] : {std::pair{m, 0.0f}, {-m, 0.0f}, {0.0f, m}, {0.0f, -m}})
        {
            r.push_back(Circle(x, y, 0.11f));
        }
    }
    for (const float side : {-1.0f, 1.0f})
    {
        r.push_back(Line(side * 5.2f, 0, side * 40, 0, 0.4f));
        r.push_back(Line(0, side * 5.2f, 0, side * 40, 0.4f));
    }
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}

// The ART II at 9x, 900 m on its ring: a crosshair, stadia marks 30 inches apart up
// and down it (a man from his belt to the top of his head) and 60 across.
void Art2(Picture& p, const IronSightOptions& o)
{
    const float t = 0.07f, range = 900, half = 15 * 25.4f / range;
    std::vector<Sdf> r = {Line(-40, 0, 40, 0, t), Line(0, -40, 0, 40, t)};
    for (const float side : {-1.0f, 1.0f})
    {
        r.push_back(Line(-0.35f, side * half, 0.35f, side * half, t));
        r.push_back(Line(side * 2 * half, -0.35f, side * 2 * half, 0.35f, t));
        r.push_back(Line(side * 9, 0, side * 40, 0, 0.4f));
    }
    r.push_back(Line(0, -9, 0, -40, 0.4f));
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}

// 1PN58 night sight 2.7x (reticle as the 1PN51's, lit light green over the
// image intensifier's field): the aiming chevron for 100 m, two smaller marks
// below it for 200 and 300 m (5.45 mm, zeroed at 100 m), a fine horizontal
// line broken round them, and stadia for a man's height (1.7 m) at 100 to
// 1000 m.
void Pn58(Picture& p, const IronSightOptions& o)
{
    const float t = 0.3f;
    const Color lit{Level(11), Level(15), Level(11), 1};
    // (each chevron's tip where the round is at its range: nested, apart)
    std::vector<Sdf> r = {Line(-60, 0, -8, 0, t), Line(8, 0, 60, 0, t)};
    for (const float drop : {0.0f, 0.4f, 1.16f})
    {
        const float w = drop == 0 ? 0.4f : 0.25f;
        r.push_back(Line(0, -drop, -2.2f, -drop - 1.8f, w));
        r.push_back(Line(0, -drop, 2.2f, -drop - 1.8f, w));
    }
    for (Sdf& s : RussianRangeFinder(t, -60, -22))
    {
        r.push_back(std::move(s));
    }
    p.Add(Union(r), lit);
    ScopeField(p, o);
}
} // namespace

namespace
{
// How big things look through a telescope (o.tanHalfFov its magnification):
// a soldier (1.8 m tall, 0.5 m across the shoulders) standing at 100 to
// 1000 m in a row on a common ground line, each over his range in hundreds of
// metres; above them a 10 cm and a 1 m bar as seen at 100 m (marked in
// centimetres); with o.moaScale a ruler across the middle, a tick every
// minute of angle (longer every 5, numbered every 10). All in mrad, to scale.
void SizeChart(Picture& p, const IronSightOptions& o)
{
    const float half = std::atan(o.tanHalfFov * 0.75f) * 1000 * 0.84f; // the field's radius
    const float digit = half * 0.045f, t = std::max(0.05f, half * 0.004f);
    std::vector<Sdf> r;
    const float ground = -half * 0.2f, gap = half * 0.05f;
    float width = 0;
    for (int range = 100; range <= 1000; range += 100)
    {
        width += 500.0f / range + gap;
    }
    float x = -width / 2;
    for (int range = 100; range <= 1000; range += 100)
    {
        const float h = 1800.0f / range, w = 500.0f / range;
        const float cx = x + w / 2;
        // a soldier standing: legs, body, head
        r.push_back(Rect(cx - w * 0.35f, ground, cx + w * 0.35f, ground + h * 0.47f));
        r.push_back(Rect(cx - w / 2, ground + h * 0.45f, cx + w / 2, ground + h * 0.85f, w * 0.15f));
        r.push_back(Circle(cx, ground + h * 0.92f, h * 0.075f));
        r.push_back(Text(std::to_string(range / 100), cx - digit * (range >= 1000 ? 0.7f : 0.3f), ground - digit * 1.6f,
                         digit, digit * 0.12f));
        x += w + gap;
    }
    r.push_back(Line(-width / 2 - gap, ground, width / 2, ground, t));
    // 10 cm and 1 m at 100 m: 1 and 10 mrad
    const float barY = half * 0.75f;
    r.push_back(Rect(-12, barY, -11, barY + digit * 0.25f));
    r.push_back(Text("10", -12.5f, barY + digit * 0.6f, digit, digit * 0.12f));
    r.push_back(Rect(-5, barY, 5, barY + digit * 0.25f));
    r.push_back(Text("100", -digit * 0.9f, barY + digit * 0.6f, digit, digit * 0.12f));
    if (o.moaScale)
    {
        constexpr float Moa = 0.290888f; // mrad
        const int n = static_cast<int>(half * 0.8f / Moa);
        const float y = -half * 0.55f;
        r.push_back(Line(-n * Moa, y, n * Moa, y, t));
        for (int i = -n; i <= n; i++)
        {
            const float len = i % 10 == 0 ? digit * 0.9f : i % 5 == 0 ? digit * 0.6f : digit * 0.3f;
            r.push_back(Line(i * Moa, y, i * Moa, y + len, t));
            if (i % 10 == 0 && i != 0)
            {
                r.push_back(Text(std::to_string(std::abs(i)), i * Moa - digit * 0.6f, y + digit * 1.2f, digit, digit * 0.12f));
            }
        }
    }
    p.Add(Union(r), Ink);
    ScopeField(p, o);
}
} // namespace

std::vector<uint8_t> DrawSightPicture(SightKind kind, const IronSightOptions& options)
{
    Picture p;
    // Iron sights drawn 1.6 times their true size, as if the eye were that much
    // nearer to them: at true size (even in the 2x zoomed aiming view) a front
    // post is a few pixels on a screen, where the eye sees it in detail. The
    // world keeps its zoom and the point of aim stays the picture's centre.
    // Reflex sights keep their true size (their housing, 15 cm from the eye,
    // already frames the view), and so do launcher sights, their range and lead
    // marks being angles in the world; telescopes show their reticles at their
    // magnification.
    constexpr float IronSightsCloser = 1.6f;
    switch (kind)
    {
        case SightKind::M16:
        case SightKind::AK:
        case SightKind::MP5:
        case SightKind::M249:
        case SightKind::MG3:
        case SightKind::M60:
        case SightKind::M9:
        case SightKind::M1911: p.BringCloser(IronSightsCloser); break;
        default: break;
    }
    switch (kind)
    {
        case SightKind::M16: M16(p); break;
        case SightKind::AK: AK(p, 0.33f, 0.71f); break;
        case SightKind::MP5: MP5(p); break;
        case SightKind::M249: M249(p); break;
        case SightKind::MG3: MG3(p); break;
        case SightKind::M60: M60(p); break;
        case SightKind::M9: Pistol(p, 0.6f, 0.76f, 3.3f, 3.8f, 22, 30, true); break;
        case SightKind::M1911: Pistol(p, 0.6f, 0.75f, 2.8f, 2.8f, 17, 24, false); break;
        case SightKind::LAW: Law(p, options); break;
        case SightKind::RPG75: Rpg75(p, options); break;
        case SightKind::CarlGustav: CarlGustav(p, options); break;
        case SightKind::Fagot: Fagot(p, options); break;
        case SightKind::AT4: At4(p); break;
        case SightKind::PGO: Pgo(p, options); break;
        case SightKind::ACOG: Acog(p, options); break;
        case SightKind::SUSAT: Susat(p, options); break;
        case SightKind::SUIT: Suit(p, options); break;
        case SightKind::Elcan: Elcan(p, options); break;
        case SightKind::C79: C79(p, options); break;
        case SightKind::AUG: Aug(p, options); break;
        case SightKind::G36: G36(p, options); break;
        case SightKind::PVS4: Pvs4(p, options); break;
        case SightKind::CWS: Cws(p, options); break;
        case SightKind::ZF4: Zf4(p, options); break;
        case SightKind::ZF6: Zf6(p, options); break;
        case SightKind::Z51: Z51(p, options); break;
        case SightKind::NSA80: G36(p, options); break;
        case SightKind::OKP7: Okp7(p); break;
        case SightKind::Kashtan: Kashtan(p, options); break;
        case SightKind::PN58: Pn58(p, options); break;
        case SightKind::PSO1: Pso1(p, options); break;
        case SightKind::MilDot: MilDot(p, options); break;
        case SightKind::ART2: Art2(p, options); break;
        case SightKind::SizeChart: SizeChart(p, options); break;
        case SightKind::Blank: ScopeField(p, options); break;
        case SightKind::SOFLAM: Soflam(p, options); break;
        case SightKind::MELIOS: Melios(p, options); break;
        // the Trijicon's dot amber (the earlier, tritium-lit model), the Aimpoint's red
        case SightKind::Reflex: Reflex(p, Tritium); break;
        case SightKind::Aimpoint: Reflex(p, Color{Level(15), Level(1), Level(1), 1}); break;
    }
    // (sized to the view: a tenth of a milliradian dot at 4x; labels either side in turn)
    const float unit = std::atan(options.tanHalfFov * 0.75f) * 1000 / 60;
    for (size_t i = 0; i < options.impacts.size(); i++)
    {
        const RangeMark& m = options.impacts[i];
        constexpr Color Strike{1, 0, 0, 1};
        const std::string label = std::to_string(static_cast<int>(m.range + 0.5f));
        const float h = 0.9f * unit, w = h * 0.75f * label.size();
        p.Add(Circle(m.lead, -m.drop, 0.18f * unit), Strike);
        p.Add(Line(m.lead + (i % 2 ? 0.25f : -0.25f) * unit, -m.drop, m.lead + (i % 2 ? 1.2f : -1.2f) * unit, -m.drop, 0.06f * unit), Strike);
        p.Add(Text(label, i % 2 ? m.lead + 1.4f * unit : m.lead - 1.4f * unit - w, -m.drop - h / 2, h, 0.12f * unit), Strike);
    }
    return p.Render(options);
}
} // namespace Poseidon::Asset::Formats::GhostRecon
