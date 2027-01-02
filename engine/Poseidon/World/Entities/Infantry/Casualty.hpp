#pragma once
// A man of ours badly hit but not dead (the medic system, docs/MEDIC-PLAN.md):
// what a hit did to him, how fast his condition falls from 100 to 0, and what
// the men round him can do about it. The rules alone, apart from the running
// game so that unit tests cover them; Man puts them into the game.
//
// The times follow the real order of urgency, not exact physiology.

#include <string>
#include <vector>

namespace Poseidon::Casualty
{
enum class Region
{
    Head,
    Face,
    Neck,
    Chest,
    Abdomen,
    Groin,
    Shoulder, // (the armpit: too high for a tourniquet)
    UpperArm,
    Forearm,
    Hand,
    Thigh,
    Calf,
    Foot,
    Count
};
enum class Side
{
    Middle,
    Left,
    Right
};
enum class Cause
{
    Bullet,
    Fragment,
    Blast
};
enum class Kind
{
    Flesh,      // a limb's, no artery
    Bone,       // a limb's, broken
    Artery,     // a limb's
    Junctional, // groin, armpit, neck: no tourniquet holds it
    Lung,
    Internal, // the abdomen
    Airway,   // face, jaw
    Burns,
    Count
};
enum class Tool
{
    // every soldier's
    Tourniquet,
    Dressing,
    Sling,
    Recovery, // (no kit: turned on his side, the airway open)
    Vent,     // (no kit: the dressing's edge lifted off a sealed chest wound)
    // the medic's bag
    Occlusive,
    Needle,
    ChestTube,
    AirwayTube,
    BagMask,
    Fluids,
    Morphine,
    Adrenaline,
    Splint,
    Count
};
constexpr int SoldierTools = int(Tool::Occlusive); // the first so many need no medic

struct Place
{
    Region region = Region::Chest;
    Side side = Side::Middle;
    bool operator==(const Place& o) const { return region == o.region && side == o.side; }
};

bool IsLimb(Region region); // a tourniquet goes on it
bool IsArm(Region region);

// What struck him.
struct Strike
{
    Cause cause = Cause::Bullet;
    Place place;
    float hit = 8;      // the round's hit (its config's)
    std::string round;  // "5.45 mm", empty when not known
    float nearness = 0; // a blast: 1 at it, 0 at the edge of its range
};

// Bullets from this hit on are 12.7 mm and larger.
constexpr float LargeCalibreHit = 13;
// A blast nearer than this kills at once.
constexpr float BlastKills = 0.5f;

// The part of the body a bone moves (the stock skeleton's names or Ghost
// Recon's, upper or lower case); false: not one of its.
bool RegionOfBone(const char* bone, Place& place);
// The same told finer, by two rolls 0..1: a bullet from the front may have
// struck the face, one low in the belly the groin, one high on the arm the armpit.
Place Refine(Place place, bool fromFront, float roll);
// A round's calibre as it is said, from its class; empty when not known.
std::string CalibreOf(const std::string& ammoClass, float hit);

// A hit that kills him there and then, whatever anyone does.
bool KillsOutright(const Strike& strike);
// (the sample mission's test option: no hit does; off at every campaign mission's start)
void SpareOutright(bool on);

struct Injury
{
    Place place;
    Cause cause = Cause::Bullet;
    Kind kind = Kind::Flesh;
    std::string round;
    float minutes = 30; // untreated, from 100 to 0
    bool tourniquet = false;
    int dressings = 0;
    bool splinted = false;
    bool sealed = false;   // a chest wound's dressing holds the air in too
    bool tube = false;     // a chest tube, or an airway tube
    bool recovery = false; // on his side
    bool found = false;    // (the treatment screen: marked on it)
    float pressure = 0;    // the air gathering in a sealed chest, 0..1 (1: tension)
};

struct State
{
    bool down = false;
    float condition = 100;
    std::vector<Injury> injuries;
    int fluids = 0;
    int morphine = 0;
    int adrenaline = 0;
    bool bagged = false; // the bag and mask in use
    bool stabilised = false; // (told once: he was)
};

// The injuries `strike` does him; `rolls` gives numbers 0..1.
struct Rolls
{
    virtual ~Rolls() = default;
    virtual float Next() = 0;
};
void AddInjuries(State& state, const Strike& strike, Rolls& rolls);

// How fast one injury takes him down now, condition points a minute.
float LossOf(const Injury& injury);
// All of them, with what was given him.
float LossPerMinute(const State& state);
// Minutes until he dies if nothing changes (no more than 999).
float MinutesLeft(const State& state);
// He will keep until he is fetched.
bool IsStable(const State& state);
// `seconds` go by; false: he died.
bool Tick(State& state, float seconds);

// What a tool did.
struct Result
{
    bool helped = false;
    float seconds = 0; // the time it took
    std::string text;
};
// `tool` used at `place` (ignored by those for the whole man).
Result Use(State& state, Tool tool, Place place);
const char* ToolName(Tool tool);
// For the whole man, not one place.
bool IsGeneral(Tool tool);

// What a man carries to do it with, by Tool. The makeshift ones need nothing.
struct Kit
{
    int left[int(Tool::Count)] = {};
};
Kit SoldierKit(); // every soldier's
Kit MedicKit();   // the medic's bag
bool NeedsKit(Tool tool);
int Left(const Kit& kit, Tool tool); // (-1: needs nothing)
// The casualty's own is used first, as soldiers are taught.
bool Has(const Kit& his, const Kit& mine, Tool tool);
void Spend(Kit& his, Kit& mine, Tool tool);

// What a man with these would do next; false: nothing more he can do.
bool NextStep(const State& state, const Kit& his, const Kit& mine, Tool& tool, Place& place);

// Who goes to a casualty: a man of his group on his feet.
struct Helper
{
    float distance = 0;
    bool medic = false;
    bool heavy = false;   // the machine gun, a launcher: kept in the fight
    bool leader = false;
    bool busy = false;    // with another casualty, a gun, in a vehicle
    float suppressed = 0; // 0..1
};
constexpr float AidReach = 250; // m: farther than this nobody goes
// Which of `men` (-1: none goes): the medic, else the nearest rifleman. `asked`
// by the player; on their own (the other teams) they weigh the fight first.
int PickHelper(const std::vector<Helper>& men, bool inContact, bool asked);

// "Gunshot wound, 5.45 mm", "left thigh, artery", "blood loss, pain".
std::string CauseText(const Injury& injury);
std::string PlaceText(const Injury& injury);
std::string EffectsText(const State& state, const Injury& injury);
std::string PlaceName(Place place);

// A MEDEVAC request's precedence.
enum class Precedence
{
    Alpha,   // critical
    Bravo,   // urgent
    Charlie, // delayed
    Delta    // expectant
};
Precedence PrecedenceOf(const State& state);
const char* PrecedenceText(Precedence precedence);

// What becomes of him when he reaches the surgeons after `minutes` more.
struct Recovery
{
    bool lives = false;
    bool returns = false; // (false: alive, but not fit to come back)
    int days = 0;
};
Recovery Hospital(const State& state, float minutes, bool hospitalHeld, float roll);

// For the save.
std::string Save(const State& state);
bool Load(State& state, const std::string& text);
} // namespace Poseidon::Casualty
