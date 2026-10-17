#pragma once

#include <CLI/CLI.hpp>

namespace PoseidonTools
{

// Ghost Recon (2001) asset import: inspect and convert textures, models and
// animations from a local Ghost Recon install.
class GhostReconCommand
{
  public:
    static void Setup(CLI::App& app);
};

} // namespace PoseidonTools
