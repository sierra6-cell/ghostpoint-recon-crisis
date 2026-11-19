#pragma once

// Crew-served weapons: the rules, with no engine dependencies (plain C++,
// unit tested on its own). CrewServed.hpp applies them to the soldiers.
//
// Two kinds:
//  - a loaded weapon (the Carl Gustav): shoulder-fired, but with his
//    assistant gunner at his side the assistant loads it (faster, from his
//    rounds first) and holds the gunner steadier;
//  - a deployed weapon (the M2): carried in parts by a team, set up on the
//    ground as a crewed gun (a vehicle), the assistant beside it changing
//    belts much faster; packed up again into its parts.
// Both are tables, so more (the TOW, the AT-4 Spigot) are new rows.
//
// Positions are world metres: x east, z north (the engine's Vector3 X and Z).

#include <string>
#include <vector>

namespace Poseidon::CrewServed
{
struct Vec2
{
    float x = 0;
    float z = 0;
};

float Distance(Vec2 a, Vec2 b);
// `dir` made one metre long (north when it has no length)
Vec2 Unit(Vec2 dir);

// --- the loaded weapon --------------------------------------------------------

struct LoadedWeapon
{
    const char* weapon; // CfgWeapons class the gunner carries
    // With the assistant beside him the assistant loads it, the gunner keeping
    // it on his shoulder: its magazineReloadTime divided by this
    float reloadSpeed;
    // Alone: seconds after his reload animation before it fires again (he
    // takes it off his shoulder, loads it and shoulders it again)
    float aloneHold;
    float steady;         // his sway and aim jitter times this, the assistant holding him
    float holdRange;      // metres: the assistant this close holds him (steady)
    float loaderRange;    // metres: the assistant this close is beside him (loads)
    float blastLength;    // metres behind the muzzle nobody may stand (back-blast)
    float blastHalfAngle; // degrees either side of straight back
};
const std::vector<LoadedWeapon>& LoadedWeapons();
// null: not a loaded weapon
const LoadedWeapon* FindLoaded(const std::string& weapon);

// Where the assistant keeps beside a gunner at `gunner` facing `facing`: close
// at his right shoulder (holding him), out of the back-blast.
Vec2 LoaderSpot(Vec2 gunner, Vec2 facing);
// Whether `p` is in the back-blast behind a gunner at `gunner` facing `facing`.
bool InBackBlast(const LoadedWeapon& w, Vec2 gunner, Vec2 facing, Vec2 p);

// A soldier who could be the gunner's assistant.
struct LoaderCandidate
{
    int id = 0; // the caller's own id for him
    Vec2 pos;
    bool alive = true;
    bool onFoot = true;
    bool sameTeam = false;    // in the gunner's fire team
    int rounds = 0;           // rounds he carries for the gunner's weapon
    bool hasLauncher = false; // he carries the weapon himself (a second gunner, not an assistant)
};
// The gunner's assistant among `candidates`: alive, on foot, carrying rounds
// for the weapon and no launcher of his own, his fire team first, then the
// nearest. -1: nobody. (Kept once chosen while he still qualifies, so two
// equally near soldiers don't swap: pass him as `current`.)
int PickLoader(Vec2 gunner, const std::vector<LoaderCandidate>& candidates, int current = -1);

// --- the deployed weapon ------------------------------------------------------

struct DeployedWeapon
{
    const char* name;               // "M2"
    const char* displayName;        // "M2" (actions: "Set up M2", "Pack up M2")
    const char* vehicle;            // CfgVehicles class of the set-up gun
    std::vector<std::string> parts; // CfgWeapons classes, one per man; the first is the gun itself
    int partsNeeded;                // the first this many must be there to set it up (receiver, tripod, barrel)
    const char* ammoPart;           // the part that brings the ammunition ("" none)
    int ammoBoxes;                  // boxes the ammunition part holds when issued
    int readyBoxes;                 // boxes the gun has without the ammunition part (on the receiver)
    float gatherRange;              // metres: the parts' carriers this close can set it up
    float setupTime;                // seconds, the team at the spot
    float packTime;                 // seconds
    float reloadFactor;             // belt change time times this with the assistant beside the gun
    float assistantRange;           // metres: the assistant this close to the gun
    bool ammoAdds = false;          // the ammunition part's boxes come on top of the ready ones (not instead)
    // the ammunition is rounds of several kinds (a mortar's: HE, proximity,
    // smoke, illumination, IR), each its own magazine, in the packs of every part
    // that has packRounds[] (when issued; what was left of them when packed
    // up), not boxes of one belt
    bool mixedRounds = false;
};
const std::vector<DeployedWeapon>& DeployedWeapons();
const DeployedWeapon* FindDeployed(const std::string& name);
// The deployed weapon whose part `weapon` is (null: none); its index in `part`.
const DeployedWeapon* FindByPart(const std::string& weapon, int* part = nullptr);
const DeployedWeapon* FindByVehicle(const std::string& vehicle);

// Who carries which part: one entry per part (-1: nobody near enough).
struct PartCarriers
{
    std::vector<int> carrier;
};
// A soldier carrying parts, as the caller sees him.
struct Carrier
{
    int id = 0;
    Vec2 pos;
    bool alive = true;
    bool onFoot = true;
    std::vector<std::string> weapons;
};
// The carriers of `w`'s parts within its gather range of `at`: the nearest
// carrier of each part, a man counted for one part only. `self`'s parts
// first (he is setting it up).
PartCarriers FindCarriers(const DeployedWeapon& w, Vec2 at, const std::vector<Carrier>& soldiers, int self);
bool CanSetUp(const DeployedWeapon& w, const PartCarriers& carriers);

// Spots round a gun at `gun` facing `facing`: the gunner behind it, the
// assistant at its left (the feed side), the ammunition bearer behind him.
enum class Role
{
    Gunner,
    Assistant,
    AmmoBearer,
};
Vec2 TeamSpot(Role role, Vec2 gun, Vec2 facing);
// Who does what: the man who set it up is the gunner; the first other
// carrier the assistant, the last the ammunition bearer. -1 entries stay -1.
std::vector<int> AssignRoles(const PartCarriers& carriers, int self);

// Setting up: the team walks to its spots (up to `walkLimit` s), then works
// `w.setupTime` s. Progress 0..1 of the work; the walk counts nothing.
struct SetupClock
{
    float walked = 0; // s spent walking to the spots
    float worked = 0; // s spent working
};
constexpr float WalkLimit = 30; // s: then whoever is there sets it up
constexpr float AtSpot = 2.5f;  // m from his spot counts as there
// Advances the clock by `dt`; `allThere` when every living member is at his spot.
void Advance(SetupClock& clock, float dt, bool allThere);
bool Working(const SetupClock& clock);
float Progress(const DeployedWeapon& w, const SetupClock& clock);
} // namespace Poseidon::CrewServed
