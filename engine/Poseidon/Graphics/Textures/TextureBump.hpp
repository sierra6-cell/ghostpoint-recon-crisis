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

} // namespace Poseidon::TextureBump
