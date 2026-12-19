#pragma once

// Tents, camouflage nets and trucks' canvas covers stirring in the wind. Their models
// are coarse, a point at each hoop and corner, so the cloth is cut finer as its vertex
// buffer is made, and each of its points told how far it may move and which way: not at
// all at what holds it up (poles, ropes, hoops, the truck's bed, the crates under a net,
// the ground), the more the further from that (a gun's camouflage cover: a little, all
// over, and only outwards, so the gun never shows through it). One measure for all the cloth of a model,
// by place alone: a net and the tent under it move as one. The vertex shader does the rest.

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace Poseidon::ClothMesh
{
using Foundation::Vector3;

struct Face
{
    std::vector<int> v;
    bool cloth = false;
    bool net = false;  // (hung over poles: its folds hold nothing)
    bool solid = true; // (something a cloth may rest on: not a light, a proxy)
    bool cover = false; // (wrapped round a gun)
};

struct Source
{
    std::vector<Vector3> pos;
    std::vector<Face> faces;
    float rigidBelow = -1e9f; // the cloth is made fast from here down (y)
};

struct Mesh
{
    // points added after the model's own, each halfway between two before it
    std::vector<std::pair<int, int>> middles;
    // each face's triangles (none: the face as it is)
    std::vector<std::vector<std::array<int, 3>>> split;
    // all points' way and how far they go at most (x, y, z: metres; 1: a cover, its
    // ripples short and only that way)
    std::vector<float> moves;
    bool Empty() const { return moves.empty(); }
};

constexpr float CoverReach = 0.007f; // m a gun's cover lifts off it in a gale
constexpr float CoverCut = 0.08f;    // and how long its edges may be

constexpr float FarEnough = 2.2f; // m from what holds it: as free as it gets
// How far (m) cloth goes `away` metres from what holds it.
inline float Reach(float away)
{
    const auto smooth = [](float a, float b, float x)
    {
        const float t = std::clamp((x - a) / (b - a), 0.0f, 1.0f);
        return t * t * (3 - 2 * t);
    };
    return 0.07f * smooth(0, 0.9f, away) + 0.05f * smooth(0.9f, FarEnough, away);
}

// `longest`: the cloth's edges cut until none is longer (m).
Mesh Build(const Source& source, float longest);

// Which of a model's textures are cloth, by all their names (lower case, no folder or
// extension): the truck's bed wears the cover's texture too, some buildings a tent's.
struct Kind
{
    bool cloth = false, net = false, cover = false;
    // (a truck's or a jeep's: the canvas begins this share of the way up what wears this
    // texture; under it the same picture is the bed's or the body's; less than 0: no telling)
    float hem = -1;
};
std::vector<Kind> KindsOf(const std::vector<std::string>& textures);

// How hard the air at `speed` (m/s) works it: 1 in a gale, more in a rotor's wash; and
// how much of that is the quick flapping (0 to 1).
inline float Strength(float speed)
{
    return 1.6f * std::pow(std::clamp((speed - 0.5f) / 23.5f, 0.0f, 1.0f), 0.85f);
}
inline float Quick(float speed)
{
    return std::clamp((speed - 5) / 12, 0.0f, 1.0f);
}
} // namespace Poseidon::ClothMesh
