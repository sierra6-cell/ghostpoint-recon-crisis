#pragma once

// The spent case of a pistol's or submachine gun's round (Yev 12-14): straight,
// with no neck, just under half the stock rifle case's length and as thick, in the
// stock case's own brass. Its middle the origin, its open end its +Z, as a model
// file has it.

#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Poseidon::PistolCase
{
constexpr float StockLength = 0.0516f, Radius = 0.00595f; // the stock nabojnice.p3d's
constexpr float Length = 0.45f * StockLength;
constexpr float Wall = 0.0007f;

inline Asset::Formats::MLOD::WriterLod Build(int sides, float resolution, bool hollow)
{
    using namespace Asset::Formats::MLOD;
    WriterLod lod;
    lod.resolution = resolution;
    const float half = Length / 2, step = 6.2831853f / sides;
    // (the corners go round as the game's models have them: clockwise, seen)
    auto turned = [&]()
    {
        for (auto& face : lod.faces)
        {
            std::reverse(face.vertices.begin(), face.vertices.end());
        }
        return lod;
    };
    auto point = [&](float a, float r, float z)
    {
        lod.points.push_back({r * std::sin(a), r * std::cos(a), z, 0});
        return static_cast<int>(lod.points.size()) - 1;
    };
    // (stored pointing into the metal, as the game's models have them)
    auto normal = [&](float x, float y, float z)
    {
        lod.normals.push_back({-x, -y, -z});
        return static_cast<int>(lod.normals.size()) - 1;
    };
    const char* body = "data\\nabojnicetop.pac";
    const char* base = "data\\nabojnicebck.pac";
    // a wall: `sign` 1 seen from outside, -1 from inside
    auto tube = [&](float r, float from, float to, float sign)
    {
        for (int k = 0; k < sides; k++)
        {
            const float a = k * step, b = (k + 1) * step;
            const int na = normal(sign * std::sin(a), sign * std::cos(a), 0), nb = normal(sign * std::sin(b), sign * std::cos(b), 0);
            // (the neck's part of the picture, its first quarter, left out)
            auto v = [&](float z) { return 0.25f + 0.75f * (half - z) / Length; };
            WriterFace face;
            face.texture = body;
            face.vertices = {{point(a, r, to), na, float(k) / sides, v(to)},
                             {point(b, r, to), nb, float(k + 1) / sides, v(to)},
                             {point(b, r, from), nb, float(k + 1) / sides, v(from)},
                             {point(a, r, from), na, float(k) / sides, v(from)}};
            if (sign < 0)
            {
                std::reverse(face.vertices.begin(), face.vertices.end());
            }
            lod.faces.push_back(std::move(face));
        }
    };
    // a flat end at `z` facing `way` (+1 the open end's)
    auto disc = [&](float r, float z, float way)
    {
        const int n = normal(0, 0, way);
        std::vector<WriterVertex> ring;
        for (int k = 0; k < sides; k++)
        {
            const float a = k * step;
            ring.push_back({point(a, r, z), n, 0.5f + 0.5f * std::sin(a) * r / Radius, 0.5f - 0.5f * std::cos(a) * r / Radius});
        }
        for (int k = 1; k + 1 < sides; k += 2)
        {
            WriterFace face;
            face.texture = base;
            face.vertices = {ring[0], ring[k], ring[k + 1]};
            if (k + 2 < sides)
            {
                face.vertices.push_back(ring[k + 2]);
            }
            if (way > 0)
            {
                std::reverse(face.vertices.begin(), face.vertices.end());
            }
            lod.faces.push_back(std::move(face));
        }
    };
    tube(Radius, -half, half, 1);
    disc(Radius, -half, -1);
    if (!hollow)
    {
        disc(Radius, half, 1);
        return turned();
    }
    const float inside = Radius - Wall, floor = -half + 0.003f;
    const int n = normal(0, 0, 1);
    for (int k = 0; k < sides; k++) // the mouth's edge
    {
        const float a = k * step, b = (k + 1) * step;
        WriterFace face;
        face.texture = body;
        face.vertices = {{point(a, inside, half), n, float(k) / sides, 0.28f},
                         {point(b, inside, half), n, float(k + 1) / sides, 0.28f},
                         {point(b, Radius, half), n, float(k + 1) / sides, 0.25f},
                         {point(a, Radius, half), n, float(k) / sides, 0.25f}};
        lod.faces.push_back(std::move(face));
    }
    tube(inside, floor, half, -1);
    disc(inside, floor, 1);
    return turned();
}

inline std::vector<uint8_t> Model()
{
    using namespace Asset::Formats::MLOD;
    WriterLod geometry = Build(6, LodGeometry, false);
    for (auto& face : geometry.faces)
    {
        face.texture.clear();
    }
    geometry.mass.assign(geometry.points.size(), 0.5f / geometry.points.size());
    return WriteMlod({Build(12, 1.0f, true), Build(6, 2.0f, false), geometry});
}
} // namespace Poseidon::PistolCase
