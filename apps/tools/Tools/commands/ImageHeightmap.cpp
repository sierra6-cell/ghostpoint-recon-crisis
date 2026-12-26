// image heightmap — make-ahead relief maps for the GL33 lighting.
//
// For each texture it writes <out>\<texture path without extension>_bump.paa:
// an uncompressed ARGB8888 grey height map (R=G=B, A=255) at the source's
// size, where 0.5 is flat. The engine finds it next to the texture (or under
// the mod root at the same relative path) and reads its red channel as height;
// one texel's full 0..1 step tilts the surface 8:1, so the contrast written
// here IS the relief strength.
//
// The height is guessed from the texture's brightness, band-passed so the
// texture's large-scale shading and colour patches don't become hills:
//   ground / stone   fine and medium detail (bumps, cracks, mortar, grain)
//   hull             medium shape plus only the strong thin lines (panel
//                    edges, welds, rivets); low-contrast paint mottling is
//                    shrunk away so it doesn't read as speckle
// Painted markings on hulls (red stars, white numbers and bands) and glass
// are masked flat.
//
// The generated maps are derived from game textures: they belong in the local
// mod folder only, never in the repository.

#include "ImageHeightmap.hpp"

#include <Poseidon/Graphics/Textures/Image.hpp>
#include <Poseidon/Graphics/Textures/PAADecoder.hpp>
#include <Poseidon/Graphics/Textures/PAAEncoder.hpp>
#include <Poseidon/Graphics/Textures/PixelFormat.hpp>
#include <Poseidon/IO/Streams/QBStream.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>

#include <CLI/App.hpp>
#include <CLI/Error.hpp>
#include <CLI/Option.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace PoseidonTools
{
namespace
{

enum class Group
{
    Ground,
    Stone,
    Hull,
    Weapon
};

const char* GroupName(Group g)
{
    switch (g)
    {
        case Group::Ground:
            return "ground";
        case Group::Hull:
            return "hull";
        case Group::Weapon:
            return "weapon";
        default:
            return "stone";
    }
}

std::string Lower(std::string s)
{
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// Guess the group from the texture path: island ground, Soviet vehicle hulls,
// everything else (walls, rock, brick, plaster) as stone.
Group GuessGroup(const std::string& texName)
{
    const std::string n = Lower(texName);
    const std::string base = n.substr(n.find_last_of("\\/") + 1);
    for (const char* p : {"eden\\", "eden/", "landtext\\", "landtext/", "abel\\", "cain\\", "noe\\", "intro\\"})
        if (n.rfind(p, 0) == 0)
            return Group::Ground;
    for (const char* p : {"t72", "t80", "t55",   "t62",  "bmp",  "brdm", "btr",  "zsu",     "shilka", "ural", "uaz",
                          "gaz", "zil", "kamaz", "mi17", "mi24", "hind", "su25", "tank_04", "pt76",   "2s"})
        if (base.rfind(p, 0) == 0)
            return Group::Hull;
    return Group::Stone;
}

// Default relief strength per group (scales the contrast; 1.0 = full).
float GroupStrength(Group g)
{
    return g == Group::Ground ? 0.6f : 1.0f;
}

// A float image with a separable Gaussian blur. Each axis wraps where the
// texture tiles along it and clamps where it doesn't (a wall texture that is
// clean on top and grimy at the foot must not blend the two into a seam).
struct Plane
{
    int w = 0, h = 0;
    bool tileX = true, tileY = true;
    std::vector<float> v;
    float& at(int x, int y) { return v[static_cast<size_t>(y) * w + x]; }
    float at(int x, int y) const { return v[static_cast<size_t>(y) * w + x]; }
    float wrap(int x, int y) const
    {
        if (tileX)
        {
            x %= w;
            if (x < 0)
                x += w;
        }
        else
            x = std::clamp(x, 0, w - 1);
        if (tileY)
        {
            y %= h;
            if (y < 0)
                y += h;
        }
        else
            y = std::clamp(y, 0, h - 1);
        return at(x, y);
    }
};

// Does the picture continue across its opposite edges? Compare the step
// across the seam with the typical step between neighbouring rows/columns.
bool Tiles(const Plane& p, bool alongX)
{
    const int n = alongX ? p.h : p.w, len = alongX ? p.w : p.h;
    if (len < 4)
        return true;
    double seam = 0.0, inner = 0.0;
    for (int i = 0; i < n; i++)
    {
        const float a = alongX ? p.at(len - 1, i) : p.at(i, len - 1);
        const float b = alongX ? p.at(0, i) : p.at(i, 0);
        const float c = alongX ? p.at(1, i) : p.at(i, 1);
        seam += std::fabs(a - b);
        inner += std::fabs(c - b);
    }
    return seam <= inner * 2.5 + 0.01 * n;
}

Plane Blur(const Plane& src, float sigma)
{
    if (sigma <= 0.0f)
        return src;
    const int r = std::max(1, static_cast<int>(std::ceil(sigma * 3.0f)));
    std::vector<float> k(static_cast<size_t>(2 * r + 1));
    float sum = 0.0f;
    for (int i = -r; i <= r; i++)
    {
        k[static_cast<size_t>(i + r)] = std::exp(-0.5f * (i * i) / (sigma * sigma));
        sum += k[static_cast<size_t>(i + r)];
    }
    for (float& x : k)
        x /= sum;
    Plane tmp = src, out = src;
    for (int y = 0; y < src.h; y++)
        for (int x = 0; x < src.w; x++)
        {
            float a = 0.0f;
            for (int i = -r; i <= r; i++)
                a += k[static_cast<size_t>(i + r)] * src.wrap(x + i, y);
            tmp.at(x, y) = a;
        }
    for (int y = 0; y < src.h; y++)
        for (int x = 0; x < src.w; x++)
        {
            float a = 0.0f;
            for (int i = -r; i <= r; i++)
                a += k[static_cast<size_t>(i + r)] * tmp.wrap(x, y + i);
            out.at(x, y) = a;
        }
    return out;
}

// Blur sizes are given for a 256-texel texture and scale with its size, so a
// 512 or 1024 version of the same picture gets the same relief.
float Sz(float s256, int size)
{
    return s256 * static_cast<float>(size) / 256.0f;
}

struct Params
{
    Group group = Group::Stone;
    float strength = 1.0f;
    float slope = 1.0f;      // target 98th-percentile surface slope at strength 1
    float maskMarkings = -1; // <0: auto (hulls only)
    // areas kept flat whatever is painted there (scope lenses' painted
    // reflections, the owner 12-21): centre u, v and radius, in 0..1 of the texture
    std::vector<std::array<float, 3>> flatDiscs;
};

struct Result
{
    std::vector<uint8_t> rgba;
    float masked = 0.0f; // share of texels masked flat
    float p98 = 0.0f;    // 98th percentile height step before scaling
    bool tileX = true, tileY = true;
};

Result MakeHeight(const Poseidon::DecodedImage& img, const Params& p)
{
    const int w = img.width, h = img.height;
    const int size = std::min(w, h);
    Plane lum;
    lum.w = w;
    lum.h = h;
    lum.v.resize(static_cast<size_t>(w) * h);
    Plane mask = lum;
    Plane sat = lum;
    const bool maskMarks =
        p.maskMarkings < 0 ? (p.group == Group::Hull || p.group == Group::Weapon) : (p.maskMarkings > 0);
    for (int i = 0; i < w * h; i++)
    {
        const float r = img.rgba[static_cast<size_t>(i) * 4 + 0] / 255.0f;
        const float g = img.rgba[static_cast<size_t>(i) * 4 + 1] / 255.0f;
        const float b = img.rgba[static_cast<size_t>(i) * 4 + 2] / 255.0f;
        const float a = img.rgba[static_cast<size_t>(i) * 4 + 3] / 255.0f;
        lum.v[static_cast<size_t>(i)] = 0.299f * r + 0.587f * g + 0.114f * b;
        const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
        sat.v[static_cast<size_t>(i)] = mx > 0.0f ? (mx - mn) / mx : 0.0f;
        float m = a < 0.5f ? 0.0f : 1.0f; // cut-out holes stay flat
        if (maskMarks)
        {
            const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
            const float sat = mx > 0.0f ? (mx - mn) / mx : 0.0f;
            const bool red = r > 0.30f && r > g * 1.45f && r > b * 1.45f;  // stars
            const bool white = mn > 0.62f && sat < 0.18f;                  // numbers, bands
            const bool glass = b > 0.35f && b > r * 1.3f && b > g * 1.15f; // optics, glass
            if (red || white || glass)
                m = 0.0f;
        }
        mask.v[static_cast<size_t>(i)] = m;
    }
    lum.tileX = mask.tileX = Tiles(lum, true);
    lum.tileY = mask.tileY = Tiles(lum, false);
    // painted trim on walls: window frames, sills and cornices painted bright
    // and colourless onto darker plaster are flat paint, not ridges
    bool trimMasked = false;
    if (p.group == Group::Stone)
    {
        const Plane local = Blur(lum, Sz(5.0f, size));
        for (size_t i = 0; i < mask.v.size(); i++)
            if (lum.v[i] > 0.62f && sat.v[i] < 0.16f && lum.v[i] - local.v[i] > 0.10f)
            {
                mask.v[i] = 0.0f;
                trimMasked = true;
            }
    }
    for (const auto& d : p.flatDiscs)
    {
        const float r2 = d[2] * d[2];
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++)
            {
                const float du = (static_cast<float>(x) + 0.5f) / w - d[0];
                const float dv = (static_cast<float>(y) + 0.5f) / h - d[1];
                if (du * du + dv * dv <= r2)
                {
                    mask.v[static_cast<size_t>(y) * w + x] = 0.0f;
                    trimMasked = true;
                }
            }
    }
    // soften and grow the mask a little so a marking's outline doesn't emboss
    if (maskMarks || trimMasked)
    {
        Plane grown = Blur(mask, Sz(1.0f, size));
        for (float& x : grown.v)
            x = std::clamp((x - 0.55f) / 0.45f, 0.0f, 1.0f);
        mask = grown;
    }

    // band-passed height; the widest blur is the "albedo" taken away
    const Plane base = Blur(lum, Sz(16.0f, size));
    Plane height = lum;
    if (p.group == Group::Hull || p.group == Group::Weapon)
    {
        // hulls: medium shape plus strong thin lines (panel edges, welds,
        // rivets); weapons the same at a finer scale (machining, edges, grip
        // chequering, wood grain), with a lower line threshold and less shape
        // so worn paint patches don't become dents
        const bool weapon = p.group == Group::Weapon;
        const Plane fine = Blur(lum, Sz(weapon ? 0.35f : 0.6f, size));
        const Plane mid = Blur(lum, Sz(weapon ? 1.5f : 3.0f, size));
        const Plane wide = weapon ? Blur(lum, Sz(6.0f, size)) : base;
        const float shapeGain = weapon ? 0.15f : 0.35f;
        const float t = weapon ? 0.022f : 0.035f;
        for (size_t i = 0; i < height.v.size(); i++)
        {
            const float shape = (mid.v[i] - wide.v[i]) * shapeGain;
            // only strong thin lines: soft-shrink the fine detail
            const float d = fine.v[i] - mid.v[i];
            const float lines = d > t ? d - t : (d < -t ? d + t : 0.0f);
            height.v[i] = shape + lines * 1.6f;
        }
    }
    else // stone and ground
    {
        // walls, rock and ground: only fine and medium detail against a tight
        // "albedo", so a grime band or damp patch along a wall's foot doesn't
        // turn into a groove, nor a ground texture's colour patches into hills
        const Plane fine = Blur(lum, Sz(0.5f, size));
        const Plane mid = Blur(lum, Sz(2.0f, size));
        const Plane local = Blur(lum, Sz(5.0f, size));
        // no single brightness edge may grow into a tall ridge: compress big
        // differences smoothly (small grain passes through unchanged)
        const auto soft = [](float d)
        {
            constexpr float kEdge = 0.05f;
            return kEdge * std::tanh(d / kEdge);
        };
        for (size_t i = 0; i < height.v.size(); i++)
            height.v[i] = 0.55f * soft(fine.v[i] - local.v[i]) + 0.45f * soft(mid.v[i] - local.v[i]);
    }
    for (size_t i = 0; i < height.v.size(); i++)
        height.v[i] *= mask.v[i];

    // scale: the 98th-percentile texel step should tilt the surface to
    // `slope` at strength 1; the engine tilts 8:1 per full step
    std::vector<float> steps;
    steps.reserve(height.v.size());
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
        {
            const float dx = 0.5f * (height.wrap(x + 1, y) - height.wrap(x - 1, y));
            const float dy = 0.5f * (height.wrap(x, y + 1) - height.wrap(x, y - 1));
            if (mask.at(x, y) > 0.5f)
                steps.push_back(std::sqrt(dx * dx + dy * dy));
        }
    Result res;
    float p98 = 0.0f;
    if (!steps.empty())
    {
        const size_t k = std::min(steps.size() - 1, static_cast<size_t>(steps.size() * 0.98));
        std::nth_element(steps.begin(), steps.begin() + static_cast<long>(k), steps.end());
        p98 = steps[k];
    }
    res.p98 = p98;
    res.tileX = lum.tileX;
    res.tileY = lum.tileY;
    const float target = p.slope * p.strength / 8.0f;
    // a smooth texture (plaster, fine grass ground) is not boosted to full
    // relief: below this much detail the relief shrinks with the detail, so
    // its faint grain doesn't turn into noise
    constexpr float kFullReliefDetail = 0.06f;
    const float scale = target / std::max(p98, kFullReliefDetail);
    res.rgba.resize(static_cast<size_t>(w) * h * 4);
    int maskedCount = 0;
    for (int i = 0; i < w * h; i++)
    {
        const float v = std::clamp(0.5f + height.v[static_cast<size_t>(i)] * scale, 0.0f, 1.0f);
        const uint8_t g = static_cast<uint8_t>(std::lround(v * 255.0f));
        res.rgba[static_cast<size_t>(i) * 4 + 0] = g;
        res.rgba[static_cast<size_t>(i) * 4 + 1] = g;
        res.rgba[static_cast<size_t>(i) * 4 + 2] = g;
        res.rgba[static_cast<size_t>(i) * 4 + 3] = 255;
        if (mask.v[static_cast<size_t>(i)] < 0.5f)
            maskedCount++;
    }
    res.masked = static_cast<float>(maskedCount) / static_cast<float>(w * h);
    return res;
}

// Read a game texture: a file on disk, or "<prefix>\<rest>" from <prefix>.pbo
// in the game's or mod's Dta / AddOns folders.
bool LoadTexture(const std::string& name, const std::vector<std::string>& roots, Poseidon::DecodedImage& out,
                 std::string& from)
{
    if (fs::exists(name))
    {
        out = Poseidon::DecodePAAFile(name);
        from = name;
        return out.valid();
    }
    std::string n = name;
    std::replace(n.begin(), n.end(), '/', '\\');
    const size_t sep = n.find('\\');
    if (sep == std::string::npos)
        return false;
    const std::string prefix = n.substr(0, sep), rest = n.substr(sep + 1);
    const bool isPaa = Lower(n).size() >= 4 && Lower(n).substr(Lower(n).size() - 4) == ".paa";
    for (const std::string& root : roots)
        for (const char* sub : {"Dta", "DTA", "AddOns", "Addons", "addons"})
        {
            fs::path dir = fs::path(root) / sub;
            if (!fs::is_directory(dir))
                continue;
            for (const auto& e : fs::directory_iterator(dir))
            {
                if (Lower(e.path().extension().string()) != ".pbo" || Lower(e.path().stem().string()) != Lower(prefix))
                    continue;
                std::string bankName = e.path().string();
                bankName = bankName.substr(0, bankName.size() - 4);
                QFBank bank;
                if (!bank.open(RString(bankName.c_str())))
                    continue;
                bank.Lock();
                if (!bank.error())
                {
                    for (const std::string& inner : {rest, n})
                    {
                        Ref<IFileBuffer> data = bank.Read(inner.c_str());
                        if (data && data->GetSize() > 0)
                        {
                            out =
                                Poseidon::DecodePAABuffer(data->GetData(), static_cast<size_t>(data->GetSize()), isPaa);
                            from = e.path().string() + " : " + inner;
                            break;
                        }
                    }
                }
                bank.Unlock();
                if (out.valid())
                    return true;
            }
        }
    return false;
}

} // namespace

void SetupImageHeightmap(CLI::App& image)
{
    auto* cmd = image.add_subcommand(
        "heightmap", "Make relief height maps (<texture>_bump.paa, grey 0.5 = flat) from textures' brightness");
    static std::vector<std::string> textures;
    static std::string outDir;
    static std::vector<std::string> roots;
    static std::string groupStr = "auto";
    static float strength = -1.0f;
    static float slope = -1.0f;
    static std::string previewDir;
    static bool skipAlpha = false;
    static std::string flatFile;
    cmd->add_option("textures", textures,
                    "Texture names as the game knows them (data\\t72_back.pac, eden\\st.paa) or file paths")
        ->required();
    cmd->add_option("-o,--out", outDir, "Output root: <out>\\<texture path minus extension>_bump.paa (the mod folder)")
        ->required();
    cmd->add_option("-r,--root", roots, "Game or mod folder to find <prefix>.pbo in (its Dta / AddOns); repeatable");
    cmd->add_option("-g,--group", groupStr, "ground | stone | hull | weapon | auto (by name)");
    cmd->add_flag("--skip-alpha", skipAlpha, "Skip textures with transparency (cut-outs, decals, glass)");
    cmd->add_option("-s,--strength", strength, "Relief strength 0..1 (default: ground 0.6, stone and hull 1.0)");
    cmd->add_option("--slope", slope,
                    "Surface tilt the strong bumps reach at strength 1 (default: ground 0.5, stone and hull 1.0)");
    cmd->add_option("--preview", previewDir, "Also write each height map as a PNG here, to look at");
    cmd->add_option("--flat", flatFile,
                    "Text file of areas kept flat (scope lenses): lines '<texture name part> <u> <v> <radius>', "
                    "u, v, radius in 0..1 of the texture (top left 0,0); '#' starts a comment");

    cmd->callback(
        []()
        {
            int failed = 0;
            for (const std::string& tex : textures)
            {
                Poseidon::DecodedImage img;
                std::string from;
                if (!LoadTexture(tex, roots, img, from))
                {
                    std::cerr << "Error: cannot read " << tex << std::endl;
                    failed++;
                    continue;
                }
                if (skipAlpha)
                {
                    size_t clear = 0;
                    const size_t n = img.rgba.size() / 4;
                    for (size_t i = 0; i < n; i++)
                        if (img.rgba[i * 4 + 3] < 250)
                            clear++;
                    if (clear > n / 100)
                    {
                        std::printf("%-34s skipped (transparent)\n", tex.c_str());
                        continue;
                    }
                }
                Params p;
                p.group = groupStr == "ground"   ? Group::Ground
                          : groupStr == "stone"  ? Group::Stone
                          : groupStr == "hull"   ? Group::Hull
                          : groupStr == "weapon" ? Group::Weapon
                                                 : GuessGroup(tex);
                p.strength = strength >= 0.0f ? strength : GroupStrength(p.group);
                if (!flatFile.empty())
                {
                    std::ifstream in(flatFile);
                    if (!in)
                    {
                        std::cerr << "Error: cannot read " << flatFile << std::endl;
                        failed++;
                        continue;
                    }
                    const std::string texLower = Lower(tex);
                    std::string line;
                    while (std::getline(in, line))
                    {
                        const size_t hash = line.find('#');
                        if (hash != std::string::npos)
                            line.resize(hash);
                        std::istringstream ls(line);
                        std::string part;
                        float u = 0, v = 0, r = 0;
                        if (ls >> part >> u >> v >> r && r > 0 && texLower.find(Lower(part)) != std::string::npos)
                            p.flatDiscs.push_back({u, v, r});
                    }
                }
                p.slope = slope > 0.0f ? slope : (p.group == Group::Ground ? 0.5f : 1.0f);
                // work at the size the map will be written at (see below): a
                // 2048 texture is halved first, which is also 4x faster
                while (static_cast<size_t>(img.width) * img.height * 4 >= (size_t{1} << 24) && img.width > 1 &&
                       img.height > 1)
                {
                    const int nw = img.width / 2, nh = img.height / 2;
                    std::vector<uint8_t> half(static_cast<size_t>(nw) * nh * 4);
                    for (int y = 0; y < nh; y++)
                        for (int x = 0; x < nw; x++)
                            for (int c = 0; c < 4; c++)
                            {
                                int s = 0;
                                for (int dy = 0; dy < 2; dy++)
                                    for (int dx = 0; dx < 2; dx++)
                                        s += img.rgba[(static_cast<size_t>(y * 2 + dy) * img.width + (x * 2 + dx)) * 4 +
                                                      c];
                                half[(static_cast<size_t>(y) * nw + x) * 4 + c] = static_cast<uint8_t>((s + 2) / 4);
                            }
                    img.rgba.swap(half);
                    img.width = nw;
                    img.height = nh;
                }
                const Result r = MakeHeight(img, p);

                std::string rel = tex;
                std::replace(rel.begin(), rel.end(), '\\', '/');
                if (fs::exists(tex))
                    rel = fs::path(tex).filename().string();
                const size_t dot = rel.find_last_of('.');
                const std::string relMap = (dot == std::string::npos ? rel : rel.substr(0, dot)) + "_bump.paa";
                const fs::path outPath = fs::path(outDir) / relMap;
                fs::create_directories(outPath.parent_path());
                // a PAA mip's data size is a 24-bit field: an uncompressed
                // 2048x2048 map (16 MB) overflows it and loads as garbage, so
                // halve big maps (box filter) until they fit
                int ow = img.width, oh = img.height;
                std::vector<uint8_t> px = r.rgba;
                while (static_cast<size_t>(ow) * oh * 4 >= (size_t{1} << 24) && ow > 1 && oh > 1)
                {
                    const int nw = ow / 2, nh = oh / 2;
                    std::vector<uint8_t> half(static_cast<size_t>(nw) * nh * 4);
                    for (int y = 0; y < nh; y++)
                        for (int x = 0; x < nw; x++)
                            for (int c = 0; c < 4; c++)
                            {
                                int s = 0;
                                for (int dy = 0; dy < 2; dy++)
                                    for (int dx = 0; dx < 2; dx++)
                                        s += px[(static_cast<size_t>(y * 2 + dy) * ow + (x * 2 + dx)) * 4 + c];
                                half[(static_cast<size_t>(y) * nw + x) * 4 + c] = static_cast<uint8_t>((s + 2) / 4);
                            }
                    px.swap(half);
                    ow = nw;
                    oh = nh;
                }
                const Poseidon::Image out = Poseidon::Image::FromRGBA(ow, oh, px);
                if (!Poseidon::PAAEncoder::WritePAA(outPath.string(), out, Poseidon::PixelFormat::ARGB8888))
                {
                    std::cerr << "Error: cannot write " << outPath.string() << std::endl;
                    failed++;
                    continue;
                }
                if (!previewDir.empty())
                {
                    const fs::path png = fs::path(previewDir) / (fs::path(relMap).stem().string() + ".png");
                    fs::create_directories(png.parent_path());
                    out.Save(png.string(), Poseidon::ImageContainer::PNG);
                }
                std::printf("%-34s %4dx%-4d %-6s strength %.2f  masked %4.1f%%  detail %.4f  tiles %c%c  -> %s\n",
                            tex.c_str(), img.width, img.height, GroupName(p.group), p.strength, r.masked * 100.0f,
                            r.p98, r.tileX ? 'x' : '-', r.tileY ? 'y' : '-', outPath.string().c_str());
            }
            if (failed)
                throw CLI::RuntimeError(1);
        });
}

} // namespace PoseidonTools
