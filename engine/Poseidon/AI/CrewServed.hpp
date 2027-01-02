#pragma once

// Crew-served weapons in the game (the rules: CrewServedModel.hpp).
//
// The Carl Gustav: the gunner's assistant (a soldier of his squad carrying
// its rounds, issued as "Carl Gustav rounds" in the launcher slot) keeps
// close at his right while he has it in his hands, in his stance. Beside him
// the assistant loads it: once it is fired he hands the next round over and
// loads it while the gunner keeps it shouldered (faster); holding the gunner
// he steadies him. Without him the gunner takes it down and loads his own.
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

#include <Poseidon/AI/AIGroup.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>

class UIAction;
class UIActions;

namespace Poseidon
{
class AIUnit;
class EntityAI;
class Man;
class WeaponType;

namespace CrewServed
{
// Every frame of a mission (from Squad::Update).
void Update();

// How many times faster `man`'s reload is (1: no help).
float ReloadSpeed(const EntityAI* man);
// Whether `man`'s assistant beside him loads his weapon in hands: no reload
// animation of his own, the weapon kept on his shoulder, its reload timed.
bool Assisted(const EntityAI* man);
// Seconds after `man`'s reload animation of `weapon` before it fires again,
// alone (a loaded weapon he loads himself); 0 for any other.
float AloneHold(const EntityAI* man, const WeaponType* weapon);
// A magazine's reload time times this for `ai` (a soldier with his
// assistant beside him; a set-up gun with its assistant at it).
float ReloadTimeFactor(const EntityAI* ai);
// His sway and aim jitter times this (the assistant steadying it).
float Steady(const EntityAI* man);
// Moves a round for the weapon in `slot` from the gunner's assistant, when
// he is beside him and has one, into the gunner's magazines; its index
// there, -1 when there was none (he reloads his own).
int TakeLoaderRound(EntityAI* gunner, int slot);

// A fire team's gun, ordered from the map's squad panel: carried in parts
// (Parts: it can be deployed), set up (Deployed: it can be packed up), being
// set up or packed up or waiting to be (Busy), or none.
enum class TeamGunState
{
    None,
    Parts,
    Deployed,
    Busy,
};
TeamGunState TeamGun(Team team);
// Deploy: the team sets its gun up once it has reached the end of its route
// and stopped (at once with none), facing the way its last waypoint was
// ordered to face (else the way its gunner faces). False when it can't.
bool OrderDeploy(Team team);
// Pack up: the team takes its set-up gun down into its parts again.
bool OrderPackUp(Team team);
// A deploy not yet begun called off (true when there was one).
bool CancelDeploy(Team team);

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
// Its crew (of any group) takes the gun `gunner` is in down into its parts;
// false when there is none, or it is being packed already.
bool PackUp(const EntityAI* gunner);
} // namespace CrewServed
} // namespace Poseidon
