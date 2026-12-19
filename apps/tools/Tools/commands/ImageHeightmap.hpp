#pragma once

#include <CLI/CLI.hpp>

namespace PoseidonTools
{

// `image heightmap`: make-ahead relief height maps (<texture>_bump.paa) for
// the GL33 lighting, written into a local mod folder (never committed).
void SetupImageHeightmap(CLI::App& image);

} // namespace PoseidonTools
