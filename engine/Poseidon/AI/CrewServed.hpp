#pragma once

// Crew-served weapons in the game (the rules: CrewServedModel.hpp).
//
// The Carl Gustav: the gunner's assistant (a soldier of his squad carrying
// its rounds, issued as "Carl Gustav rounds" in the launcher slot) keeps at
// his left while he has it in his hands, kneeling or lying with him. Beside
// him the assistant loads it: once it is fired he hands the next round over
// and the reload runs much faster; the gunner holds it steadier. Without him
// the gunner reloads his own rounds at the normal pace.
//
// The M2: three parts in the launcher slot (receiver, tripod, barrel bag and
// ammunition). With all three carriers near, switching
// to a part offers "Set up M2": the team goes to its spots round the gun and
// sets it up (CfgVehicles GR_M2Medium, the medium mount), the one who chose it its gunner, the
// assistant prone at its left changing belts much faster, the ammunition
// bearer behind them. "Pack up M2" takes it down into its parts again.
//
// Only the player's squad plays this (the enemy's crews keep the stock
// behaviour).

#include <Poseidon/Foundation/Strings/RString.hpp>

class UIAction;
class UIActions;

namespace Poseidon
{
class AIUnit;
class EntityAI;
class Man;

namespace CrewServed
{
// Every frame of a mission (from Squad::Update).
void Update();

// How many times faster `man`'s reload animation runs (1: no help).
float ReloadSpeed(const EntityAI* man);
// A magazine's reload time times this for `ai` (a soldier with his
// assistant beside him; a set-up gun with its assistant at it).
float ReloadTimeFactor(const EntityAI* ai);
// His sway and aim jitter times this (the assistant steadying it).
float Steady(const EntityAI* man);
// Moves a round for the weapon in `slot` from the gunner's assistant, when
// he is beside him and has one, into the gunner's magazines; its index
// there, -1 when there was none (he reloads his own).
int TakeLoaderRound(EntityAI* gunner, int slot);

// The actions: a soldier's own (his part in his hands: "Set up M2"), and a
// set-up gun's ("Pack up M2").
void AddOwnActions(Man* man, UIActions& actions, AIUnit* unit);
void AddVehicleActions(EntityAI* vehicle, UIActions& actions, AIUnit* unit);
// Does the action when it is one of these (true); false otherwise.
bool Perform(const UIAction& action, AIUnit* unit);
// The action's text when it is one of these ("" otherwise).
RString ActionName(const UIAction& action);
// Sets up the deployed weapon whose part `man` has in his hands, facing the
// way he faces, as "Set up M2" does (an AI crew of any group: the dynamic
// campaign's M2 team); false when it can't be set up here (his part not in
// his hands, the other carriers not within reach, set up already).
bool SetUp(Man* man);
// `ai` is in a set-up gun (its gunner).
bool OnGun(const EntityAI* ai);
} // namespace CrewServed
} // namespace Poseidon
