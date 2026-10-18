#include <Poseidon/Asset/Formats/GhostRecon/GhostReconCamo.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <functional>
#include <numeric>
#include <string>

namespace Poseidon::Asset::Formats::GhostRecon
{
namespace
{
uint32_t Hash(int x, int y, uint32_t seed)
{
    uint32_t h = static_cast<uint32_t>(x) * 0x8da6b343u ^ static_cast<uint32_t>(y) * 0xd8163841u ^ seed * 0xcb1ab31fu;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

float Lattice(int x, int y, uint32_t seed)
{
    return (Hash(x, y, seed) & 0xffffff) / float(0xffffff);
}

// Smooth value noise in 0..1 with features about `scale` texels across.
float Noise(float x, float y, float scale, uint32_t seed)
{
    x /= scale;
    y /= scale;
    const int ix = static_cast<int>(std::floor(x)), iy = static_cast<int>(std::floor(y));
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    const float a = Lattice(ix, iy, seed), b = Lattice(ix + 1, iy, seed);
    const float c = Lattice(ix, iy + 1, seed), d = Lattice(ix + 1, iy + 1, seed);
    return (a + (b - a) * fx) + ((c + (d - c) * fx) - (a + (b - a) * fx)) * fy;
}

// Blotches: two octaves, so edges are ragged rather than round.
float Blotch(float x, float y, float scale, uint32_t seed)
{
    return 0.65f * Noise(x, y, scale, seed) + 0.35f * Noise(x, y, scale * 0.4f, seed ^ 0x9e3779b9u);
}

// Round dots on a jittered grid of `cell` texels, radius between `rMin` and
// `rMax`; a cell has a dot where `clusters` (noise about 3 cells across) is
// above `presence`, so dots gather in drifts as Flecktarn's do.
bool Dot(float x, float y, float cell, float rMin, float rMax, float presence, uint32_t seed)
{
    const int cx = static_cast<int>(std::floor(x / cell)), cy = static_cast<int>(std::floor(y / cell));
    for (int dy = -1; dy <= 1; dy++)
    {
        for (int dx = -1; dx <= 1; dx++)
        {
            const int gx = cx + dx, gy = cy + dy;
            const float px = (gx + 0.15f + 0.7f * Lattice(gx, gy, seed)) * cell;
            const float py = (gy + 0.15f + 0.7f * Lattice(gx, gy, seed + 1)) * cell;
            if (Noise(px, py, cell * 3, seed + 2) <= presence)
            {
                continue;
            }
            const float r = rMin + (rMax - rMin) * Lattice(gx, gy, seed + 3);
            if ((x - px) * (x - px) + (y - py) * (y - py) <= r * r)
            {
                return true;
            }
        }
    }
    return false;
}

void Set(uint8_t rgb[3], uint32_t color)
{
    rgb[0] = static_cast<uint8_t>(color >> 16);
    rgb[1] = static_cast<uint8_t>(color >> 8);
    rgb[2] = static_cast<uint8_t>(color);
}

bool Is(const std::string& name, const char* what)
{
    std::string upper;
    for (char c : name)
    {
        upper += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return upper.find(what) != std::string::npos;
}

bool SameName(const std::string& a, const std::string& b)
{
    return a.size() == b.size() &&
           std::equal(
               a.begin(), a.end(), b.begin(), [](char x, char y)
               { return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y)); });
}

struct Point
{
    float x, y;
};

template <typename Fn>
void Raster(Point a, Point b, Point c, int width, int height, Fn&& texel)
{
    const int x0 = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
    const int x1 = std::min(width - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
    const int y0 = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
    const int y1 = std::min(height - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
    const float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    if (std::fabs(area) < 1e-6f)
    {
        return;
    }
    // a texel belongs to the triangle when its centre does, with half a texel
    // of slack so neighbouring pieces leave no gaps
    const float slack = 0.5f * std::sqrt(2.0f);
    auto edge = [&](Point p, Point q, float px, float py)
    {
        const float ex = q.x - p.x, ey = q.y - p.y;
        const float len = std::sqrt(ex * ex + ey * ey);
        return ((px - p.x) * ey - (py - p.y) * ex) / (len > 0 ? len : 1);
    };
    const float sign = area > 0 ? -1.f : 1.f;
    for (int y = y0; y <= y1; y++)
    {
        for (int x = x0; x <= x1; x++)
        {
            const float px = x + 0.5f, py = y + 0.5f;
            if (sign * edge(a, b, px, py) >= -slack && sign * edge(b, c, px, py) >= -slack &&
                sign * edge(c, a, px, py) >= -slack)
            {
                texel(x, y);
            }
        }
    }
}

// A torso piece whose colours overlap the sleeves' this much is jacket fabric.
constexpr float JacketLikeSleeves = 0.5f;
// Sleeves with this much of their texels in one colour bin are plain cloth.
constexpr float PlainSleeves = 0.6f;

int Bin(const uint8_t* rgba)
{
    return (rgba[0] >> 6) * 16 + (rgba[1] >> 6) * 4 + (rgba[2] >> 6);
}

// Bare skin (rolled-up sleeves show forearms): light, warm and moderately
// saturated; the browns of camouflage and gear are darker.
bool Skin(const uint8_t* rgba)
{
    // hue from red towards yellow, as (g - b) / (r - b): skin about 0.2-0.6,
    // khaki and sand nearer yellow
    const int r = rgba[0], g = rgba[1], b = rgba[2];
    if (r < 150 || g < 100 || r < g || g < b || r - b < 35)
    {
        return false;
    }
    const float hue = static_cast<float>(g - b) / static_cast<float>(r - b);
    return hue >= 0.15f && hue <= 0.62f;
}
} // namespace

void CamoColor(CamoPattern pattern, int x, int y, uint32_t seed, uint8_t rgb[3])
{
    const float fx = static_cast<float>(x), fy = static_cast<float>(y);
    switch (pattern)
    {
        case CamoPattern::Alpenflage:
            // TAZ 83: a pale ground under light green, red-brown and dark green
            // blotches and smaller black ones
            // (blotches large enough to keep the pale ground and the red at a
            // distance, where smaller ones blur into a dark woodland brown)
            Set(rgb, 0xb2ad90);
            if (Blotch(fx, fy, 32, seed + 1) > 0.53f)
            {
                Set(rgb, 0x7f8c55);
            }
            if (Blotch(fx, fy, 24, seed + 2) > 0.60f)
            {
                Set(rgb, 0xa04f35);
            }
            if (Blotch(fx, fy, 26, seed + 3) > 0.61f)
            {
                Set(rgb, 0x3d4a2e);
            }
            if (Blotch(fx, fy, 13, seed + 4) > 0.72f)
            {
                Set(rgb, 0x23231d);
            }
            break;
        case CamoPattern::Flecktarn:
            // drifts of round dots, light green, dark green, red-brown and
            // black, over a light olive ground
            Set(rgb, 0x939675);
            if (Dot(fx, fy, 9, 3.0f, 5.0f, 0.30f, seed + 10))
            {
                Set(rgb, 0x6c7a45);
            }
            if (Dot(fx, fy, 8, 2.5f, 4.5f, 0.42f, seed + 20))
            {
                Set(rgb, 0x3c4a2c);
            }
            if (Dot(fx, fy, 7, 2.0f, 3.5f, 0.55f, seed + 30))
            {
                Set(rgb, 0x62402c);
            }
            if (Dot(fx, fy, 6, 1.5f, 2.5f, 0.60f, seed + 40))
            {
                Set(rgb, 0x1d1e19);
            }
            break;
        case CamoPattern::None:
            Set(rgb, 0);
            break;
    }
}

std::vector<UniformPart> UniformMask(const Model& character, int textureIndex, const std::vector<uint8_t>& rgba,
                                     int width, int height)
{
    std::vector<UniformPart> mask(static_cast<size_t>(width) * height, UniformPart::Other);
    std::vector<uint8_t> sleeves(mask.size(), 0);
    struct Piece
    {
        const Mesh* mesh;
        std::vector<int> faces;
    };
    std::vector<Piece> torsoPieces;

    auto texel = [&](const Mesh& mesh, int corner)
    {
        const Vec2 uv = mesh.uvs[corner];
        return Point{uv.x * width, uv.y * height};
    };
    for (const auto& object : character.objects)
    {
        for (const auto& mesh : object.meshes)
        {
            // the parts drawn with the same texture file (each part has its own
            // texture slot, naming the same atlas)
            if (mesh.textureIndex < 0 || mesh.textureIndex >= static_cast<int>(character.textures.size()) ||
                textureIndex < 0 || textureIndex >= static_cast<int>(character.textures.size()) ||
                !SameName(character.textures[mesh.textureIndex].name, character.textures[textureIndex].name) ||
                mesh.materialIndex >= character.materials.size())
            {
                continue;
            }
            const std::string& part = character.materials[mesh.materialIndex].name;
            const bool arm = Is(part, "ARM"), leg = Is(part, "LEG"), torso = Is(part, "TORSO");
            if (!arm && !leg && !torso)
            {
                continue;
            }
            if (torso)
            {
                // the torso's texture pieces: faces joined through shared corners
                std::vector<int> parent(mesh.faces.size());
                std::iota(parent.begin(), parent.end(), 0);
                std::function<int(int)> find = [&](int i) { return parent[i] == i ? i : parent[i] = find(parent[i]); };
                std::vector<int> owner(mesh.uvs.size(), -1);
                for (size_t f = 0; f < mesh.faces.size(); f++)
                {
                    for (auto corner : mesh.faces[f].corner)
                    {
                        if (owner[corner] < 0)
                        {
                            owner[corner] = static_cast<int>(f);
                        }
                        else
                        {
                            parent[find(static_cast<int>(f))] = find(owner[corner]);
                        }
                    }
                }
                std::vector<int> pieceOf(mesh.faces.size(), -1);
                for (size_t f = 0; f < mesh.faces.size(); f++)
                {
                    int root = find(static_cast<int>(f));
                    if (pieceOf[root] < 0)
                    {
                        pieceOf[root] = static_cast<int>(torsoPieces.size());
                        torsoPieces.push_back({&mesh, {}});
                    }
                    torsoPieces[pieceOf[root]].faces.push_back(static_cast<int>(f));
                }
                continue;
            }
            for (const auto& f : mesh.faces)
            {
                Raster(texel(mesh, f.corner[0]), texel(mesh, f.corner[1]), texel(mesh, f.corner[2]), width, height,
                       [&](int x, int y)
                       {
                           const size_t i = static_cast<size_t>(y) * width + x;
                           if (Skin(&rgba[i * 4]))
                           {
                               return;
                           }
                           mask[i] = arm ? UniformPart::Jacket : UniformPart::Trousers;
                           sleeves[i] = arm ? 1 : 0;
                       });
            }
        }
    }
    // The sleeves' colours (a coarse 4x4x4 histogram) tell the jacket's fabric
    // on the torso from vests and gear, which are painted onto it: a torso
    // texel is fabric when the colours around it (an 11x11 window over the
    // torso) overlap the sleeves' enough. A majority filter then cleans the
    // edges.
    std::array<float, 64> sleeveColors{};
    float sleeveTexels = 0;
    for (size_t i = 0; i < sleeves.size(); i++)
    {
        if (sleeves[i])
        {
            sleeveColors[Bin(&rgba[i * 4])]++;
            sleeveTexels++;
        }
    }
    if (sleeveTexels == 0)
    {
        return mask;
    }
    for (auto& c : sleeveColors)
    {
        c /= sleeveTexels;
    }
    if (*std::max_element(sleeveColors.begin(), sleeveColors.end()) >= PlainSleeves)
    {
        return mask; // a plain shirt: its colour cannot tell it from the gear
    }
    std::vector<uint8_t> torso(mask.size(), 0);
    for (const auto& piece : torsoPieces)
    {
        for (int f : piece.faces)
        {
            const auto& face = piece.mesh->faces[f];
            Raster(texel(*piece.mesh, face.corner[0]), texel(*piece.mesh, face.corner[1]),
                   texel(*piece.mesh, face.corner[2]), width, height,
                   [&](int x, int y) { torso[static_cast<size_t>(y) * width + x] = 1; });
        }
    }
    // per-bin integral images over the torso's texels
    const size_t stride = static_cast<size_t>(width) + 1;
    std::vector<uint32_t> integral(64 * stride * (height + 1), 0);
    auto at = [&](int bin, int x, int y) -> uint32_t& { return integral[(bin * (height + 1) + y) * stride + x]; };
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            const size_t i = static_cast<size_t>(y) * width + x;
            const int own = torso[i] ? Bin(&rgba[i * 4]) : -1;
            for (int b = 0; b < 64; b++)
            {
                at(b, x + 1, y + 1) = (b == own ? 1 : 0) + at(b, x, y + 1) + at(b, x + 1, y) - at(b, x, y);
            }
        }
    }
    const int r = 5;
    std::vector<uint8_t> fabric(mask.size(), 0);
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            const size_t i = static_cast<size_t>(y) * width + x;
            if (!torso[i] || mask[i] != UniformPart::Other)
            {
                continue;
            }
            const int xa = std::max(0, x - r), xb = std::min(width, x + r + 1);
            const int ya = std::max(0, y - r), yb = std::min(height, y + r + 1);
            float counts[64], total = 0;
            for (int b = 0; b < 64; b++)
            {
                counts[b] = static_cast<float>(at(b, xb, yb) - at(b, xa, yb) - at(b, xb, ya) + at(b, xa, ya));
                total += counts[b];
            }
            float overlap = 0;
            for (int b = 0; b < 64 && total > 0; b++)
            {
                overlap += std::min(counts[b] / total, sleeveColors[b]);
            }
            fabric[i] = overlap >= JacketLikeSleeves ? 1 : 0;
        }
    }
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            const size_t i = static_cast<size_t>(y) * width + x;
            if (!torso[i] || mask[i] != UniformPart::Other)
            {
                continue;
            }
            int votes = 0, cells = 0;
            for (int dy = -2; dy <= 2; dy++)
            {
                for (int dx = -2; dx <= 2; dx++)
                {
                    const int xx = x + dx, yy = y + dy;
                    if (xx >= 0 && yy >= 0 && xx < width && yy < height && torso[static_cast<size_t>(yy) * width + xx])
                    {
                        votes += fabric[static_cast<size_t>(yy) * width + xx];
                        cells++;
                    }
                }
            }
            if (cells && votes * 2 > cells)
            {
                mask[i] = UniformPart::Jacket;
            }
        }
    }
    return mask;
}

void Recamouflage(std::vector<uint8_t>& rgba, int width, int height, const std::vector<UniformPart>& mask,
                  CamoPattern jacket, CamoPattern trousers, uint32_t seed)
{
    const size_t n = static_cast<size_t>(width) * height;
    // the original's shading: each texel's brightness against its surroundings
    // (over uniform texels only), kept as folds and shadows in the new pattern
    std::vector<float> lum(n, 0), sum((width + 1) * (height + 1), 0), count((width + 1) * (height + 1), 0);
    for (size_t i = 0; i < n; i++)
    {
        lum[i] = 0.299f * rgba[i * 4] + 0.587f * rgba[i * 4 + 1] + 0.114f * rgba[i * 4 + 2];
    }
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            const size_t i = static_cast<size_t>(y) * width + x;
            const bool in = mask[i] != UniformPart::Other;
            const size_t at = static_cast<size_t>(y + 1) * (width + 1) + x + 1;
            sum[at] = (in ? lum[i] : 0) + sum[at - 1] + sum[at - (width + 1)] - sum[at - (width + 1) - 1];
            count[at] = (in ? 1 : 0) + count[at - 1] + count[at - (width + 1)] - count[at - (width + 1) - 1];
        }
    }
    const int r = 6;
    for (int y = 0; y < height; y++)
    {
        for (int x = 0; x < width; x++)
        {
            const size_t i = static_cast<size_t>(y) * width + x;
            if (mask[i] == UniformPart::Other)
            {
                continue;
            }
            const CamoPattern pattern = mask[i] == UniformPart::Trousers ? trousers : jacket;
            if (pattern == CamoPattern::None)
            {
                continue;
            }
            const int xa = std::max(0, x - r), xb = std::min(width, x + r + 1);
            const int ya = std::max(0, y - r), yb = std::min(height, y + r + 1);
            auto box = [&](const std::vector<float>& s)
            {
                return s[static_cast<size_t>(yb) * (width + 1) + xb] - s[static_cast<size_t>(ya) * (width + 1) + xb] -
                       s[static_cast<size_t>(yb) * (width + 1) + xa] + s[static_cast<size_t>(ya) * (width + 1) + xa];
            };
            const float c = box(count);
            const float mean = c > 0 ? box(sum) / c : lum[i];
            const float shade = std::clamp(mean > 1 ? lum[i] / mean : 1.0f, 0.55f, 1.25f);
            uint8_t rgb[3];
            CamoColor(pattern, x, y, seed, rgb);
            for (int k = 0; k < 3; k++)
            {
                rgba[i * 4 + k] = static_cast<uint8_t>(std::clamp(rgb[k] * shade, 0.f, 255.f));
            }
        }
    }
}

} // namespace Poseidon::Asset::Formats::GhostRecon
