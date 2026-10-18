#pragma once

// Re-camouflages Ghost Recon characters: the fabric of a character's uniform
// in its body texture (the atlas its parts share) is repainted with another
// camouflage pattern, keeping the original's folds and shading; web gear,
// vests, boots, gloves, skin and headgear keep their colours.
//
// Which texels are uniform comes from the character's parts (its meshes are
// named by material: TORSO, ARM_L, ARM_R, LEG_L, LEG_R, GLOVES, BOOTS, HEAD,
// HEAD GEAR / HELMET): the arms' texels are the jacket's sleeves, the legs'
// the trousers, and of the torso's texture pieces (UV islands) those that look
// like the sleeves are the jacket (the others are vests and gear).

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>

#include <cstdint>
#include <vector>

namespace Poseidon::Asset::Formats::GhostRecon
{
enum class CamoPattern
{
    None,       // keep the original
    Alpenflage, // Swiss TAZ 83: red-brown, greens and black on a pale ground
    Flecktarn,  // German five-colour dots
};

// One texel of a pattern, as RGB; deterministic (same texel, same colour).
// `seed` varies the layout between characters.
void CamoColor(CamoPattern pattern, int x, int y, uint32_t seed, uint8_t rgb[3]);

// What each texel of a body texture (`rgba`, width x height) is, from the
// character's parts that use `textureIndex` and, for the torso, the colours.
enum class UniformPart : uint8_t
{
    Other = 0,
    Jacket,
    Trousers,
};
std::vector<UniformPart> UniformMask(const Model& character, int textureIndex, const std::vector<uint8_t>& rgba,
                                     int width, int height);

// Repaints `rgba` (width x height, RGBA8) where `mask` is jacket or trousers.
void Recamouflage(std::vector<uint8_t>& rgba, int width, int height, const std::vector<UniformPart>& mask,
                  CamoPattern jacket, CamoPattern trousers, uint32_t seed);
} // namespace Poseidon::Asset::Formats::GhostRecon
