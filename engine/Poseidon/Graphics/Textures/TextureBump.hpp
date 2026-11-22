#pragma once

#include <string_view>

namespace Poseidon::TextureBump
{

// How strongly a texture's own brightness is read as relief (dark = dents,
// light = bumps) when the sun lights it per pixel. 0 = flat. Plain
// surfaces (ground, rock, wood, concrete, plain-painted vehicles) get
// relief; textures whose dark parts are paint, not shape (camouflage,
// markings, text, faces, uniforms), sky, water, glass, lights, effects,
// sights and anything with alpha (leaves, decals) stay flat.
float StrengthForTexture(std::string_view textureName, bool hasAlpha);

// A texture with a made-ahead height map next to it (<name>_bump.paa,
// grey 0.5 = flat, its contrast already scaled): this strength, whatever
// its name says. One texel's full 0..1 step tilts the surface 8:1.
inline constexpr float kHeightMapStrength = 8.0f;

} // namespace Poseidon::TextureBump
