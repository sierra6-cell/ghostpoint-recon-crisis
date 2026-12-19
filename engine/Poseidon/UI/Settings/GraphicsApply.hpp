#pragma once

// GraphicsConfig → live engine bridge.
//
// The Settings/ layer is allowed to know about engine globals
// (GScene + GEngine) here because this module is the boundary
// between "config value" and "running renderer".  Two callers:
//
//   - GameApplication::LoadAndApplyGraphicsConfig at boot.
//   - GraphicsPage's row handlers on every live row change.
//
// Tier→engine-value mappings live in this TU so both callers see the
// same translation table; changing a mapping touches one place.

#include <Poseidon/UI/Settings/GraphicsConfig.hpp>

// Push every cfg field into the live engine state.  Idempotent — safe
// to call repeatedly, e.g. after every row change.  Reads GScene +
// GEngine + writes to gUserFpsCap (the FPS-cap global defined in
// engine/Poseidon/Core/Game/GameLoop.cpp).

namespace Poseidon
{
float TerrainGridForTier(GraphicsConfig::Tier tier);

// Shadow Quality tier -> sun shadow maps (the cascaded depth-map shadows;
// Off falls back to no object shadows at all).  Low trades sharpness and
// reach for speed; High is the full set the shadow pass was tuned for.
struct ShadowTierParams
{
    bool enabled = false;
    int resolution = 2048;    // per-cascade depth-map size
    int cascadeCount = 4;     // tiers (the first two camera-centred)
    float distanceCoef = 1.0f; // reach as a fraction of the shadow distance
    float maxRange = 500.0f;   // and no further than this (m)
};
ShadowTierParams ShadowParamsForTier(GraphicsConfig::Tier tier);
void ApplyGraphicsConfigToEngine(const GraphicsConfig& cfg);

} // namespace Poseidon
