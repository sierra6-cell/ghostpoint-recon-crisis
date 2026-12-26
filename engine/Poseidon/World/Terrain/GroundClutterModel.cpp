#include <Poseidon/World/Terrain/GroundClutterModel.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace Poseidon::GroundClutter
{

namespace
{
std::string Lower(std::string_view s)
{
    std::string out(s);
    for (char& c : out)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

bool HasAny(const std::string& s, std::initializer_list<const char*> words)
{
    for (const char* w : words)
    {
        if (s.find(w) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

Clutter Make(Kind kind)
{
    switch (kind)
    {
        case Kind::Grass:
            return {Kind::Grass, 0.95f, 0.42f, 0.15f};
        case Kind::Field:
            return {Kind::Field, 0.95f, 0.60f, 0.75f};
        case Kind::Forest:
            return {Kind::Forest, 0.35f, 0.28f, 0.30f};
        case Kind::Dirt:
            return {Kind::Dirt, 0.25f, 0.22f, 0.45f};
        case Kind::None:
        default:
            return {};
    }
}

// The same integer hash as the grass vertex shader (EngineGL33_Grass.cpp).
std::uint32_t Hash2(std::uint32_t x, std::uint32_t y)
{
    std::uint32_t h = x * 0x8da6b343u ^ y * 0xd8163841u;
    h ^= h >> 13;
    h *= 0x5bd1e995u;
    h ^= h >> 15;
    return h;
}

float Hash01(std::int32_t x, std::int32_t y)
{
    return static_cast<float>(Hash2(static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y)) & 0xffffffu) /
           16777216.0f;
}

constexpr float kPatchCell = 6.0f; // metres between the noise's lattice points

// The stock islands' ground textures are named by their corners: 2-letter
// codes, one ("tn") or four ("tnsztnsz", a blend). Each corner's ground:
//   tn — grass (sound normalExt), sz — bare rock/scree (sound rock),
//   pi/ps — sand, pp — fields, pl/ls/le — forest floor (pl: Everon XL's
//   pine woods, sound forest), st/ss/sp — rock and scree, tv — grass,
//   as — asphalt.
// Unknown codes: -1 (let the sound environment decide).
int CornerKind(const std::string& code)
{
    if (code == "tn" || code == "tr" || code == "lo" || code == "tv")
        return static_cast<int>(Kind::Grass);
    if (code == "pp" || code == "po")
        return static_cast<int>(Kind::Field);
    if (code == "ls" || code == "le" || code == "lj" || code == "pl")
        return static_cast<int>(Kind::Forest);
    if (code == "hl" || code == "hn")
        return static_cast<int>(Kind::Dirt);
    if (code == "sz" || code == "pi" || code == "ps" || code == "st" || code == "ss" || code == "sp" || code == "sk" ||
        code == "as" || code == "mo")
        return static_cast<int>(Kind::None);
    return -1;
}

// A corner-coded name's clutter: the corners' mean (half-grass blends half as
// thick). False when the name is not corner-coded or holds an unknown code.
bool CornerCoded(const std::string& name, Clutter& out)
{
    if (name.empty() || name.size() > 8 || name.size() % 2 != 0)
        return false;
    for (char c : name)
    {
        if (c < 'a' || c > 'z')
            return false;
    }
    const int n = static_cast<int>(name.size() / 2);
    float density = 0, height = 0, tint = 0;
    int growing = 0;
    int counts[5] = {};
    for (int i = 0; i < n; i++)
    {
        const int k = CornerKind(name.substr(i * 2, 2));
        if (k < 0)
            return false;
        const Clutter c = Make(static_cast<Kind>(k));
        density += c.density / n;
        if (c.kind != Kind::None)
        {
            height += c.height;
            tint += c.tint;
            growing++;
            counts[k]++;
        }
    }
    if (growing == 0)
    {
        out = Make(Kind::None);
        return true;
    }
    int best = 0;
    for (int k = 1; k < 5; k++)
    {
        if (counts[k] > counts[best])
            best = k;
    }
    out = {static_cast<Kind>(best), density, height / growing, tint / growing};
    return true;
}
} // namespace

Clutter ClassifySurface(std::string_view textureName, std::string_view soundEnv)
{
    // the file's own name, without its folder and extension
    std::string name = Lower(textureName);
    const size_t slash = name.find_last_of("\\/");
    if (slash != std::string::npos)
    {
        name = name.substr(slash + 1);
    }
    const size_t dot = name.find_last_of('.');
    if (dot != std::string::npos)
    {
        name = name.substr(0, dot);
    }

    // the stock islands' corner-coded grounds (Everon's tn/sz)
    Clutter coded;
    if (CornerCoded(name, coded))
    {
        return coded;
    }
    // Everon's bare named grounds that sound like grass: the military
    // compounds' pale gravel floor
    if (name == "bpl")
    {
        return Make(Kind::None);
    }
    // Everon XL's airfield ground: dry, a few tufts
    if (name == "hlp")
    {
        return Make(Kind::Dirt);
    }
    // (Czech names first: the stock islands' ground is named in Czech)
    if (HasAny(name, {"asfalt", "beton", "silnic", "cesta", "more", "pisek", "skal", "kamen", "sterk", "plaz",
                      "sand", "rock", "road", "asphalt", "concrete", "gravel", "beach", "water"}))
    {
        return Make(Kind::None);
    }
    if (HasAny(name, {"pole", "obili", "psenic", "field", "wheat", "crop"}))
    {
        return Make(Kind::Field);
    }
    if (HasAny(name, {"les", "jehl", "listi", "forest", "needle"}))
    {
        return Make(Kind::Forest);
    }
    if (HasAny(name, {"trava", "louk", "travn", "grass", "meadow"}))
    {
        return Make(Kind::Grass);
    }
    if (HasAny(name, {"hlina", "bahno", "dirt", "mud", "soil"}))
    {
        return Make(Kind::Dirt);
    }

    const std::string env = Lower(soundEnv);
    if (env == "grass" || env == "normalext" || env == "normal")
    {
        return Make(Kind::Grass);
    }
    if (env == "forest")
    {
        return Make(Kind::Forest);
    }
    if (env.empty() || env == "dirt" || env == "default")
    {
        return Make(Kind::Dirt);
    }
    return Make(Kind::None);
}

const char* KindName(Kind kind)
{
    switch (kind)
    {
        case Kind::Grass:
            return "grass";
        case Kind::Field:
            return "field";
        case Kind::Forest:
            return "forest floor";
        case Kind::Dirt:
            return "dirt";
        case Kind::None:
        default:
            return "none";
    }
}

float ClutterNoise(float x, float z)
{
    const float fx = x / kPatchCell, fz = z / kPatchCell;
    const float flx = std::floor(fx), flz = std::floor(fz);
    const auto ix = static_cast<std::int32_t>(flx), iz = static_cast<std::int32_t>(flz);
    float tx = fx - flx, tz = fz - flz;
    tx = tx * tx * (3 - 2 * tx);
    tz = tz * tz * (3 - 2 * tz);
    const float a = Hash01(ix, iz), b = Hash01(ix + 1, iz);
    const float c = Hash01(ix, iz + 1), d = Hash01(ix + 1, iz + 1);
    const float top = a + (b - a) * tx, bottom = c + (d - c) * tx;
    return top + (bottom - top) * tz;
}

Patch ClutterPatch(float x, float z)
{
    const float n = ClutterNoise(x, z);
    return {0.65f + 0.55f * n, 0.75f + 0.5f * n};
}

Clutter ClutterWithPatch(const Clutter& surface, float x, float z)
{
    if (surface.kind == Kind::None || surface.density <= 0)
    {
        return surface;
    }
    const Patch p = ClutterPatch(x, z);
    Clutter c = surface;
    c.density = std::clamp(surface.density * p.density, 0.0f, 1.0f);
    c.height = surface.height * p.height;
    return c;
}

float BodyHeightForStance(float stanceSize)
{
    const float t = std::clamp((stanceSize - 0.3f) / 0.7f, 0.0f, 1.0f);
    return 0.35f + t * 1.4f;
}

float GrassConcealment(float density, float grassHeight, float bodyHeight, float distance, float viewerAbove)
{
    if (density <= 0 || grassHeight <= 0 || bodyHeight <= 0)
    {
        return 0;
    }
    // the part of him below the grass's top (blades lean, so a little less
    // than their length; tall tufts stand over the rest)
    const float cover = std::clamp((grassHeight * 1.15f - 0.05f) / bodyHeight, 0.0f, 1.0f);
    // seen low across it, it hides; from above, he shows between the blades
    const float elevation = std::atan2(std::max(viewerAbove, 0.0f), std::max(distance, 0.1f));
    const float across = std::clamp(1.0f - (elevation - 0.08f) / 0.5f, 0.0f, 1.0f);
    // a few metres away you see into it
    const float notNear = std::clamp((distance - 4.0f) / 16.0f, 0.0f, 1.0f);
    return std::clamp(density, 0.0f, 1.0f) * cover * cover * across * notNear;
}

float DrawRangeForTerrainTier(int tier)
{
    switch (tier)
    {
        case 1: // Low
            return 0;
        case 2: // Medium
            return 35;
        case 3: // High
            return 55;
        case 4: // Ultra
            return 75;
        case 5: // Extreme
            return 95;
        default:
            return 45;
    }
}

} // namespace Poseidon::GroundClutter
