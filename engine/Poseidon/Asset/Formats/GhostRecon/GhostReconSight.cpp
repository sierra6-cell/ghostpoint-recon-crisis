#include <Poseidon/Asset/Formats/GhostRecon/GhostReconSight.hpp>

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconConvert.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Asset::Formats::GhostRecon
{
namespace
{
// Supersampling per axis, for smooth edges.
constexpr int Supersample = 2;
// Geometry closer to the eye than this (the stock under the cheek) is not drawn.
constexpr float NearPlane = 0.03f;

struct Projected
{
    float x, y;   // pixels
    float invW;   // 1 / depth
    float uw, vw; // texture coordinates over depth
    float shade;
};

struct Canvas
{
    int width, height;
    std::vector<float> rgb;   // 3 per pixel
    std::vector<float> depth; // 1 / depth, 0 = empty
};

float Light(const Vec3& n)
{
    // from above, a little to the right and behind the shooter
    const Vec3 l{0.3f, -0.45f, 0.84f};
    float len = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    float d = len > 0 ? std::fabs((n.x * l.x + n.y * l.y + n.z * l.z) / len) : 1;
    return 0.45f + 0.55f * d;
}

void Sample(const RsbImage& tex, float u, float v, float out[4])
{
    if (tex.rgba.empty())
    {
        out[0] = out[1] = out[2] = 0.35f;
        out[3] = 1;
        return;
    }
    // bilinear, wrapping: the textures are small and seen up close
    float fx = (u - std::floor(u)) * tex.width - 0.5f;
    float fy = (v - std::floor(v)) * tex.height - 0.5f;
    int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
    float tx = fx - x0, ty = fy - y0;
    auto texel = [&](int x, int y, int i)
    {
        x = (x % tex.width + tex.width) % tex.width;
        y = (y % tex.height + tex.height) % tex.height;
        return tex.rgba[(static_cast<size_t>(y) * tex.width + x) * 4 + i] / 255.0f;
    };
    for (int i = 0; i < 4; i++)
    {
        float top = texel(x0, y0, i) * (1 - tx) + texel(x0 + 1, y0, i) * tx;
        float bottom = texel(x0, y0 + 1, i) * (1 - tx) + texel(x0 + 1, y0 + 1, i) * tx;
        out[i] = top * (1 - ty) + bottom * ty;
    }
}

void Triangle(Canvas& c, const Projected& a, const Projected& b, const Projected& d, const RsbImage& tex)
{
    float minX = std::max(0.0f, std::floor(std::min({a.x, b.x, d.x})));
    float maxX = std::min(c.width - 1.0f, std::ceil(std::max({a.x, b.x, d.x})));
    float minY = std::max(0.0f, std::floor(std::min({a.y, b.y, d.y})));
    float maxY = std::min(c.height - 1.0f, std::ceil(std::max({a.y, b.y, d.y})));
    float area = (b.x - a.x) * (d.y - a.y) - (b.y - a.y) * (d.x - a.x);
    if (std::fabs(area) < 1e-6f)
    {
        return;
    }
    for (int y = static_cast<int>(minY); y <= static_cast<int>(maxY); y++)
    {
        for (int x = static_cast<int>(minX); x <= static_cast<int>(maxX); x++)
        {
            float px = x + 0.5f, py = y + 0.5f;
            float w0 = ((b.x - px) * (d.y - py) - (b.y - py) * (d.x - px)) / area;
            float w1 = ((d.x - px) * (a.y - py) - (d.y - py) * (a.x - px)) / area;
            float w2 = 1 - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0)
            {
                continue;
            }
            float invW = w0 * a.invW + w1 * b.invW + w2 * d.invW;
            size_t i = static_cast<size_t>(y) * c.width + x;
            if (invW <= c.depth[i])
            {
                continue;
            }
            float u = (w0 * a.uw + w1 * b.uw + w2 * d.uw) / invW;
            float v = (w0 * a.vw + w1 * b.vw + w2 * d.vw) / invW;
            float texel[4];
            Sample(tex, u, v, texel);
            if (texel[3] < 0.5f)
            {
                continue; // cut-out (alpha-tested) texel
            }
            float shade = w0 * a.shade + w1 * b.shade + w2 * d.shade;
            c.depth[i] = invW;
            for (int k = 0; k < 3; k++)
            {
                c.rgb[i * 3 + k] = texel[k] * shade;
            }
        }
    }
}
} // namespace

std::vector<uint8_t> RenderSightPicture(const Model& weapon, const std::vector<RsbImage>& textures,
                                        const SightPictureOptions& options)
{
    const WeaponPoints points = EstimateWeaponPoints(weapon, options.scale);
    const Vec3 eye = points.eye;

    Canvas c;
    c.width = options.width * Supersample;
    c.height = options.height * Supersample;
    c.rgb.assign(static_cast<size_t>(c.width) * c.height * 3, 0.0f);
    c.depth.assign(static_cast<size_t>(c.width) * c.height, 0.0f);

    // Looking along +Y (the bore) with +Z up; +X is to the right. The picture
    // fills the screen: the vertical field is 3/4 of the 4:3 horizontal one.
    const float tanY = options.tanHalfFov * 0.75f;
    const float tanX = tanY * options.aspect;
    const RsbImage none;
    bool apertureBlocked = false;

    for (const auto& obj : weapon.objects)
    {
        for (const auto& mesh : obj.meshes)
        {
            const RsbImage& tex = mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(textures.size())
                                      ? textures[mesh.textureIndex]
                                      : none;
            for (const auto& f : mesh.faces)
            {
                Projected p[3];
                bool visible = true, nearEye = false;
                for (int k = 0; k < 3; k++)
                {
                    const Vec3& v = obj.positions[f.position[k]];
                    Vec3 rel{(v.x - eye.x) * options.scale, (v.y - eye.y) * options.scale,
                             (v.z - eye.z) * options.scale};
                    if (rel.y < NearPlane)
                    {
                        visible = false;
                        break;
                    }
                    nearEye = nearEye || rel.y < options.clearance;
                    float invW = 1 / rel.y;
                    float sx = rel.x * invW / tanX;
                    float sy = rel.z * invW / tanY;
                    p[k].x = (sx + 1) * 0.5f * c.width;
                    p[k].y = (1 - sy) * 0.5f * c.height;
                    p[k].invW = invW;
                    const Vec2& uv = mesh.uvs[f.corner[k]];
                    p[k].uw = uv.x * invW;
                    p[k].vw = uv.y * invW;
                    p[k].shade = Light(mesh.normals[f.corner[k]]);
                }
                if (visible && nearEye)
                {
                    // left out; note whether it would have blocked the view down the sights
                    float cx = c.width * 0.5f, cy = c.height * 0.5f;
                    float d0 = (p[1].x - p[0].x) * (cy - p[0].y) - (p[1].y - p[0].y) * (cx - p[0].x);
                    float d1 = (p[2].x - p[1].x) * (cy - p[1].y) - (p[2].y - p[1].y) * (cx - p[1].x);
                    float d2 = (p[0].x - p[2].x) * (cy - p[2].y) - (p[0].y - p[2].y) * (cx - p[2].x);
                    if ((d0 >= 0 && d1 >= 0 && d2 >= 0) || (d0 <= 0 && d1 <= 0 && d2 <= 0))
                    {
                        apertureBlocked = true;
                    }
                }
                else if (visible)
                {
                    Triangle(c, p[0], p[1], p[2], tex);
                }
            }
        }
    }

    // Box-filter the supersampled canvas down; coverage becomes alpha.
    std::vector<uint8_t> out(static_cast<size_t>(options.width) * options.height * 4, 0);
    for (int y = 0; y < options.height; y++)
    {
        for (int x = 0; x < options.width; x++)
        {
            float rgb[3] = {0, 0, 0};
            int covered = 0;
            for (int sy = 0; sy < Supersample; sy++)
            {
                for (int sx = 0; sx < Supersample; sx++)
                {
                    size_t i = static_cast<size_t>(y * Supersample + sy) * c.width + (x * Supersample + sx);
                    if (c.depth[i] > 0)
                    {
                        covered++;
                        for (int k = 0; k < 3; k++)
                        {
                            rgb[k] += c.rgb[i * 3 + k];
                        }
                    }
                }
            }
            uint8_t* o = &out[(static_cast<size_t>(y) * options.width + x) * 4];
            if (covered > 0)
            {
                for (int k = 0; k < 3; k++)
                {
                    o[k] = static_cast<uint8_t>(std::clamp(rgb[k] / covered, 0.0f, 1.0f) * 255 + 0.5f);
                }
                o[3] = static_cast<uint8_t>(255 * covered / (Supersample * Supersample));
            }
        }
    }

    // A rear sight close to the eye (a peep sight in a carry handle or drum)
    // is modelled as a solid block; it was left out above, and is shown as the
    // blurred ring a peep sight looks like when the eye focuses on the front sight.
    if (apertureBlocked)
    {
        const float cx = options.width * 0.5f, cy = options.height * 0.5f;
        const float inner = options.height * 0.09f, outer = options.height * 0.2f, soft = options.height * 0.03f;
        for (int y = 0; y < options.height; y++)
        {
            for (int x = 0; x < options.width; x++)
            {
                // round on the screen, which stretches the picture by its aspect
                float dx = (x + 0.5f - cx) * options.aspect, dy = y + 0.5f - cy;
                float r = std::sqrt(dx * dx + dy * dy);
                float in = std::clamp((r - inner) / soft + 0.5f, 0.0f, 1.0f);  // 0 inside the hole
                float rim = std::clamp((outer - r) / soft + 0.5f, 0.0f, 1.0f); // 0 past the rim
                float a = in * rim;
                if (a <= 0)
                {
                    continue;
                }
                uint8_t* o = &out[(static_cast<size_t>(y) * options.width + x) * 4];
                // dark metal over whatever is behind it
                const float ring = 0.09f;
                float below = o[3] / 255.0f;
                float alpha = a + below * (1 - a);
                for (int k = 0; k < 3; k++)
                {
                    float c = (ring * a + (o[k] / 255.0f) * below * (1 - a)) / std::max(alpha, 1e-4f);
                    o[k] = static_cast<uint8_t>(std::clamp(c, 0.0f, 1.0f) * 255 + 0.5f);
                }
                o[3] = static_cast<uint8_t>(alpha * 255 + 0.5f);
            }
        }
    }
    return out;
}
} // namespace Poseidon::Asset::Formats::GhostRecon
