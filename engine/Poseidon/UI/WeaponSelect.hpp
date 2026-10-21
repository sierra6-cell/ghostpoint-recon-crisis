#pragma once

// Ghost Recon's weapon select screen: at the start of a single-player mission
// the player picks each of his squad's soldiers' primary weapon from the pool
// of the soldier's kit class (rifleman, support, specialist, sniper: the
// soldier class's grKitClass) for his faction (CfgGRWeaponPools >> West / East
// / Resistance >> kit class >> weapons[]). The mission waits while it is open.
// It is not shown when the player has no primary weapon, or none of the squad
// has a kit class.

namespace Poseidon
{
class AIGroup;

namespace WeaponSelect
{
// Opens the screen for the player's squad at the start of a mission.
void Begin(AIGroup* group);
bool IsOpen();
// Draws the screen (ImGui, between NewFrame and Render) while it is open.
void Draw();

// Makes and frees the icons' textures (the game's renderer sets them: GL)
using TextureMaker = unsigned int (*)(const unsigned char* rgba, int width, int height);
using TextureFreer = void (*)(unsigned int texture);
void SetTextureFunctions(TextureMaker make, TextureFreer free);
} // namespace WeaponSelect
} // namespace Poseidon
