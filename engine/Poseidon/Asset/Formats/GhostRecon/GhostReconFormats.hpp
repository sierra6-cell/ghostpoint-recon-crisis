#pragma once

// Readers for Tom Clancy's Ghost Recon (2001, Red Storm Entertainment) assets:
// - RSB textures
// - QOB (objects, weapons) and CHR (characters: skinned mesh + skeleton) models
// - BMF skeletal animations
// - the XML-like text files (.gun, .kit, .atr, .vcl)
//
// Layouts follow AlexKimov's RSE-file-formats templates (MIT,
// https://github.com/AlexKimov/RSE-file-formats), checked against the files of
// the Steam release. Everything works on in-memory buffers and throws
// std::runtime_error on malformed input. Ghost Recon game data is not part of
// this repository; these readers only run against a local install.

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Poseidon::Asset::Formats::GhostRecon
{
struct Vec2
{
    float x = 0, y = 0;
};

struct Vec3
{
    float x = 0, y = 0, z = 0;
};

struct Quat
{
    float x = 0, y = 0, z = 0, w = 1;
};

// ---------------------------------------------------------------------------
// RSB texture
// ---------------------------------------------------------------------------

struct RsbImage
{
    uint32_t version = 0;
    int width = 0;
    int height = 0;
    // channel bit counts of the stored pixels (e.g. 5/6/5/0, 4/4/4/4, 8/8/8/8)
    int bitsRed = 0, bitsGreen = 0, bitsBlue = 0, bitsAlpha = 0;
    int dxtType = -1;          // >= 0: block compressed (not decoded)
    std::vector<uint8_t> rgba; // width * height * 4, top row first
};

// Decodes an RSB file. Paletted and uncompressed 16/24/32-bit images are
// converted to RGBA8; DXT images are reported but left undecoded (rgba empty).
RsbImage ReadRsb(const std::vector<uint8_t>& data);

// ---------------------------------------------------------------------------
// QOB / CHR models
// ---------------------------------------------------------------------------

struct Material
{
    std::string name;
    float opacity = 1;
    float ambient[4] = {};
    float diffuse[4] = {};
    float specular[4] = {};
    float specularLevel = 0;
    bool twoSided = false;
};

struct TextureRef
{
    std::string name; // .rsb file name, no path
    uint32_t transparency = 0;
    uint32_t tiling = 0;
    float selfIllumination = 0;
};

// One draw batch: triangles with one material/texture. Face corners index the
// mesh's own vertex arrays (normals, uvs); `positionIndex` maps each of those
// back to the object's shared positions.
struct Mesh
{
    uint32_t materialIndex = 0;
    int textureIndex = -1;
    struct Face
    {
        uint16_t position[3]; // into GeometryObject::positions
        uint16_t corner[3];   // into normals / uvs below
    };
    std::vector<Face> faces;
    std::vector<Vec3> normals; // per mesh vertex
    std::vector<Vec2> uvs;     // per mesh vertex (first texture layer)
};

struct GeometryObject
{
    std::string name;
    std::vector<Vec3> positions;
    std::vector<Mesh> meshes;
};

// Named attachment point (QOB): a 3x3 orientation plus position.
struct AttachPoint
{
    std::string name;
    Vec3 axisX, axisY, axisZ, position;
};

struct Bone
{
    std::string name;
    int parent = -1;
    Vec3 position; // relative to the parent
    Quat rotation; // relative to the parent
};

struct SkinInfluence
{
    int bone = -1;
    float weight = 0;
};

struct Model
{
    std::vector<Material> materials;
    std::vector<TextureRef> textures;
    std::vector<GeometryObject> objects;
    std::vector<AttachPoint> points; // QOB only
    std::vector<Bone> bones;         // CHR only, parents before children
    // CHR only: influences per skinned vertex, keyed by the vertex index the
    // file uses (positions of all objects counted in order).
    std::map<uint32_t, std::vector<SkinInfluence>> skin;
};

// QOB: static object (weapons, props). CHR: character with skeleton and skin.
Model ReadQob(const std::vector<uint8_t>& data);
// A POB (an articulated model, e.g. a vehicle): a QOB model wrapped in
// BeginPOB ... EndPOB with an object list after it; `objectListAt` gets where
// that list starts.
Model ReadPob(const std::vector<uint8_t>& data, size_t* objectListAt = nullptr);
// Where a POB's object list (at `objectListAt`, from ReadPob) puts its geometry
// objects: each by its name, turned and moved into the model's frame, a parent's
// placement applied to its children's.
struct Placement
{
    std::string name;       // the geometry object's
    Vec3 axisX{1, 0, 0}, axisY{0, 1, 0}, axisZ{0, 0, 1}, position;

    Vec3 Turn(const Vec3& v) const
    {
        return {v.x * axisX.x + v.y * axisY.x + v.z * axisZ.x, v.x * axisX.y + v.y * axisY.y + v.z * axisZ.y,
                v.x * axisX.z + v.y * axisY.z + v.z * axisZ.z};
    }
    Vec3 Apply(const Vec3& v) const
    {
        const Vec3 t = Turn(v);
        return {t.x + position.x, t.y + position.y, t.z + position.z};
    }
};
std::vector<Placement> ReadPobPlacements(const std::vector<uint8_t>& data, size_t objectListAt);
Model ReadChr(const std::vector<uint8_t>& data);
// A level (.map): its material and texture lists and every geometry object in
// it (level geometry, foliage types and their distant versions).
Model ReadMap(const std::vector<uint8_t>& data);
// A level's rooms, in its geometry list's order (the numbers they are known by):
// the ground, the buildings and the ships, already in the level's frame. ReadMap
// leaves them out.
Model ReadMapRooms(const std::vector<uint8_t>& data);

// ---------------------------------------------------------------------------
// BMF animation
// ---------------------------------------------------------------------------

struct BoneTrack
{
    std::string bone;
    struct PositionKey
    {
        uint32_t tick;
        Vec3 position;
    };
    struct RotationKey
    {
        uint32_t tick;
        Quat rotation;
    };
    std::vector<PositionKey> positions;
    std::vector<RotationKey> rotations;
};

// Keys are timed in frames (ticks are frame numbers) at this rate.
constexpr float AnimationFps = 30;

struct Animation
{
    float duration = 0; // the file's time field: 2 in every Ghost Recon BMF, not the length
    uint32_t frameCount = 0;
    std::vector<BoneTrack> tracks;

    // Length in seconds, from the last key frame.
    float Seconds() const;
};

Animation ReadBmf(const std::vector<uint8_t>& data);

// ---------------------------------------------------------------------------
// Text files (.gun, .kit, .atr, .vcl): <Tag attr = "v">text</Tag> trees
// ---------------------------------------------------------------------------

struct TextNode
{
    std::string tag;
    std::map<std::string, std::string> attributes;
    std::string text;
    std::vector<TextNode> children;

    // First child with this tag (case-insensitive), or nullptr.
    const TextNode* Child(const char* name) const;
    // Text of the first child with this tag, or `fallback`.
    std::string ChildText(const char* name, const std::string& fallback = "") const;
};

TextNode ReadTextFile(const std::string& text);
} // namespace Poseidon::Asset::Formats::GhostRecon
