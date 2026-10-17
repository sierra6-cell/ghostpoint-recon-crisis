#pragma once

// Converts parsed Ghost Recon models to engine (MLOD) LODs.
//
// Ghost Recon is authored in 3ds Max: right-handed, Z up, Y forward; weapons
// and props in metres, characters in centimetres. The engine is left-handed,
// Y up, Z forward, in metres. Swapping Y and Z converts between the two (and
// flips handedness, so triangle winding is reversed too).

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <functional>
#include <string>

namespace Poseidon::Asset::Formats::GhostRecon
{
// Centimetre-scale Ghost Recon characters.
constexpr float CharacterScale = 0.01f;

struct ConvertOptions
{
    float scale = 1;
    // Engine texture path for a Ghost Recon texture file name (e.g. "m60.rsb"
    // -> "gr\\m60.paa"). Must fit 31 characters.
    std::function<std::string(const std::string&)> texturePath;
};

Vec3 ToEngine(const Vec3& v, float scale);

// The visual LOD: all objects merged, one face per triangle, textured. For a
// CHR model each bone becomes a named selection carrying its skin weights.
MLOD::WriterLod ToVisualLod(const Model& model, const ConvertOptions& options);

// The memory LOD: one named point per QOB attachment point (empty when none).
MLOD::WriterLod ToMemoryLod(const Model& model, const ConvertOptions& options);

// 3x4 affine transform: columns aside (x), up (y), dir (z), then position.
struct Affine
{
    float m[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
};

// World-space (model) transform of every bone of `model` in its bind pose,
// in Ghost Recon space.
std::vector<Affine> BindPose(const Model& model);

// One RTM phase: normalised time (0..1) and per-bone skin matrices in engine
// space (bind-pose engine vertex -> animated engine vertex), in `bones` order.
struct RtmPhase
{
    float time = 0;
    std::vector<Affine> matrices;
};

struct RtmAnimation
{
    std::vector<std::string> bones;
    std::vector<RtmPhase> phases;
    float stepZ = 0; // forward movement per cycle, metres (0 = in place)
};

// Converts a BMF animation for a character skeleton. Bones the animation does
// not key keep their bind pose. When `inPlace` is set, the root's horizontal
// movement over the cycle is taken out and reported as stepZ instead.
RtmAnimation ToRtm(const Model& skeleton, const Animation& anim, float scale, bool inPlace);

// Serialises an RTM_0101 file.
std::vector<uint8_t> WriteRtm(const RtmAnimation& rtm);
} // namespace Poseidon::Asset::Formats::GhostRecon
