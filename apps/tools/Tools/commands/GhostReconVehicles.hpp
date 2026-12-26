#pragma once

// Ghost Recon's own vehicles as the game's: the rubber boat, the T-62 (on the
// stock T-55's running gear, crew and inside), the MH-60K (on the UH-60's
// rotors, seats and crew), and two ships out of its levels, the missile ship
// and the submarine, as things standing in the water. Everything is read from
// the user's own Ghost Recon and Cold War Assault.

#include <array>
#include <Poseidon/Asset/Formats/P3D/MLODWriter.hpp>

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace PoseidonTools::GhostReconVehicles
{
// A face of a user's Blender file: its object's name; each corner's place and
// normal (Blender's axes), u and v (up)
struct UserFace
{
    std::string object;
    std::vector<std::array<float, 8>> corners;
};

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
    // A picture made here (RGBA), or the user's own of that name in its place
    std::function<std::string(const std::string& name, int width, int height, const std::vector<uint8_t>& rgba)> picture;
    // A dark grey copy of a texture made before (its path in the game), as the UH-60s'
    std::function<std::string(const std::string& path)> grey;
    // The faces of the user's own file of that name among the edited models (none: empty)
    std::function<std::vector<UserFace>(const std::string& blend)> blend;
};

// Each true if made: gr_crrc, gr_t62, gr_mh60k with gr_mh60k_grey, gr_missile_ship with gr_jetty
// (10 m of a pier for it), gr_submarine (.p3d).
bool BuildRubberBoat(const Context& context);
bool BuildT62(const Context& context);
// `uh60`: the UH-60 to take the inside from (empty: the stock one)
bool BuildMh60k(const Context& context, const std::vector<Poseidon::Asset::Formats::MLOD::WriterLod>& uh60);
bool BuildMissileShip(const Context& context);
bool BuildSubmarine(const Context& context);

// The UH-60's gauges off its instrument panel, a panel after the UH-60M's in
// their place: four screens (MfdPages.hpp: the flight page on the outer two, the
// systems page on the inner), a small standby attitude between them. False: not
// the stock panel. `picture`: Context's.
bool FitUh60Screens(std::vector<Poseidon::Asset::Formats::MLOD::WriterLod>& lods,
                    const std::function<std::string(const std::string&, int, int, const std::vector<uint8_t>&)>& picture,
                    const std::function<std::string(const std::string&, uint8_t)>& plain);
} // namespace PoseidonTools::GhostReconVehicles
