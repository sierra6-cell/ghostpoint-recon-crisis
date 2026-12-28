#pragma once

// Requisition in the stock campaigns (the owner 12-04): the dynamic campaign's
// armory (CampaignModel's Armory(): optics, suppressors, the M240, snipers,
// the Carl Gustaf ...) bought with points the player earns in each stock
// campaign mission:
//   - a mission won: +60;
//   - each enemy his squad kills: a man +5, a car or truck +15, a static
//     weapon +10, armour +40, an aircraft +50;
//   - each man of his squad lost (or a friendly his squad kills): -25.
// A mission's points are what its last play earned (played again, its
// result replaces the last one's, so replaying earns nothing twice). Items
// wait on missions won as the campaign's wait on sites held. Kept per
// campaign in its save folder (gr_requisition.cfg). The gear screen at a
// mission's start shows the points and the armory, and offers only what is
// bought (what a soldier carries is always his).

namespace Poseidon
{
class EntityAI;

namespace StockRequisition
{
// A stock campaign's mission is running (the rules are on).
bool Active();
// Every frame of a mission (from Squad::Update): a new mission's tally begun.
void Update();
// A vehicle or man destroyed (AIStats::OnVehicleDestroyed).
void OnDestroyed(EntityAI* killed, EntityAI* killer);
// The mission ended (`won`: an ending, not lost or killed): its points kept.
void MissionEnded(bool won);

// The gear screen's filters while Active (as the dynamic campaign's).
bool WeaponAllowed(const char* weaponClass);
bool OptionAllowed(const char* kit, const char* label, bool pistol);
bool KitAllowed(const char* kit);
// The gear screen's panel: points, the last mission's, the armory. True when
// something was bought this frame (the screen opens again with it).
bool DrawArmory();
} // namespace StockRequisition
} // namespace Poseidon
