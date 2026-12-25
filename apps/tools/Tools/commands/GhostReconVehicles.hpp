#pragma once

// Ghost Recon's own vehicles as the game's: the rubber boat, the T-62 (on the
// stock T-55's running gear, crew and inside), the MH-60K (on the UH-60's
// rotors, seats and crew), and two ships out of its levels, the missile ship
// and the submarine, as things standing in the water. Everything is read from
// the user's own Ghost Recon and Cold War Assault.

#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace PoseidonTools::GhostReconVehicles
{
struct Context
{
    std::filesystem::path grDir;  // the Ghost Recon folder
    std::filesystem::path data3d; // the unpacked data3d the models go to (the stock ones in it)
    // A texture of the model or level at `model`, converted: its path in the
    // game. `cutout`: see-through parts cut out (rails), else kept (glass).
    std::function<std::string(const std::filesystem::path& model, const std::string& name, bool cutout)> texture;
    // One with windows in it, their glass clearer: for looking out through them
    std::function<std::string(const std::filesystem::path& model, const std::string& name)> clearGlass;
    // A plain grey one (0 to 255), such as a cockpit screen's: the game draws its
    // picture there
    std::function<std::string(const std::string& name, uint8_t grey)> plain;
};

// Each true if made: gr_crrc, gr_t62, gr_mh60k, gr_missile_ship with gr_jetty
// (10 m of a pier for it), gr_submarine (.p3d).
bool BuildRubberBoat(const Context& context);
bool BuildT62(const Context& context);
// `uh60`: the UH-60 to take the inside from (empty: the stock one)
bool BuildMh60k(const Context& context, const std::vector<Poseidon::Asset::Formats::MLOD::WriterLod>& uh60);
bool BuildMissileShip(const Context& context);
bool BuildSubmarine(const Context& context);
} // namespace PoseidonTools::GhostReconVehicles
