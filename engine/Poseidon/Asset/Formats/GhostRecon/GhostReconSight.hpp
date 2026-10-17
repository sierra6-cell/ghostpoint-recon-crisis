#pragma once

// Sight pictures for aiming down sights. The engine draws a weapon's optics
// ("modelOptics") as a flat overlay over the zoomed view; Ghost Recon has no
// iron-sight views of its own (it draws a 2D reticle), so the picture is
// rendered from the weapon's own model, seen from the aiming eye along the
// bore: rear and front sight lined up in the middle, the rest of the weapon
// framing the bottom of the view, transparent everywhere else.

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>

#include <cstdint>
#include <vector>

namespace Poseidon::Asset::Formats::GhostRecon
{
struct SightPictureOptions
{
    int width = 1024;         // pixels; the engine stretches the picture over the
    int height = 1024;        // whole screen, so it is drawn for the screen's shape:
    float aspect = 16.0f / 9; // width over height of the screen
    // Tangent of half the 4:3 horizontal field of view (vertical = 3/4 of it); match
    // the weapon's opticsZoom so the sights keep their size against the world.
    float tanHalfFov = 0.35f;
    float scale = 1; // model units to metres
    // Geometry nearer the eye than this (metres) is left out: the stock under
    // the cheek and a peep sight's solid block; a peep sight is drawn as a ring.
    float clearance = 0.45f;
};

// RGBA8 picture, top row first. `textures` holds the decoded image for each of
// the model's textures (by index; empty images are drawn untextured).
std::vector<uint8_t> RenderSightPicture(const Model& weapon, const std::vector<RsbImage>& textures,
                                        const SightPictureOptions& options);
} // namespace Poseidon::Asset::Formats::GhostRecon
