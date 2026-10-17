#pragma once

// Writes editable (MLOD, SP3X per LOD) P3D models that the engine loads
// directly (LODShape::Load) and that `PoseidonTools model convert` can turn
// into ODOL. Mirrors the layout read in Graphics/Rendering/Shape/ShapeSetup.cpp
// and Asset/Formats/P3D/MLODStructures.hpp.

#include <cstdint>
#include <string>
#include <vector>

namespace Poseidon::Asset::Formats::MLOD
{
// Special LOD resolutions.
constexpr float LodMemory = 1e15f;
constexpr float LodGeometry = 1e13f;
constexpr float LodFireGeometry = 7e15f;
constexpr float LodViewGeometry = 6e15f;
constexpr float LodViewPilot = 1100; // first-person view (VIEW_PILOT)

struct WriterVertex
{
    int point = 0;
    int normal = 0;
    float u = 0, v = 0;
};

struct WriterFace
{
    std::string texture;                // at most 31 characters
    std::vector<WriterVertex> vertices; // 3 or 4
    int flags = 0;
};

struct WriterSelection
{
    std::string name;
    std::vector<float> pointWeights; // per point, 0 = not selected, (0, 1]
    std::vector<bool> faces;         // per face
};

struct WriterLod
{
    float resolution = 1;
    struct Point
    {
        float x = 0, y = 0, z = 0;
        int flags = 0;
    };
    std::vector<Point> points;
    struct Normal
    {
        float x = 0, y = 1, z = 0;
    };
    std::vector<Normal> normals;
    std::vector<WriterFace> faces;
    std::vector<WriterSelection> selections;
    std::vector<std::pair<std::string, std::string>> properties;
    std::vector<float> mass; // per point, geometry LOD only (empty = none)
};

// Serialises the LODs; throws std::runtime_error on invalid input (texture
// names too long, bad indices, mismatched selection sizes).
std::vector<uint8_t> WriteMlod(const std::vector<WriterLod>& lods);

// Selection byte for a weight in (0, 1]: the engine reads weight = (-byte) / 255.
uint8_t EncodeSelectionWeight(float weight);
} // namespace Poseidon::Asset::Formats::MLOD
