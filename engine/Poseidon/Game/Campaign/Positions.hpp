#pragma once

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// The campaign's field positions (the owner's "Positions Examples", 2026-12-13;
// docs/POSITIONS-PLAN.md): what each is made of, where on an island it may
// stand, and it set there. No engine in here: the ground comes through
// `Ground`, so the tools and the tests place them as the game does.
namespace Poseidon::Campaign
{

constexpr int PositionKindCount = 13;
const char* PositionName(PositionKind kind);

// What a piece is; each side has its own class for it.
enum class Piece
{
    MachineGun,   // on its mount, manned
    GunPosition,  // the camouflaged sandbags round it
    Sandbags,
    Bunker,
    Tent,
    Hospital,
    Ambulance,
    Net,
    MapTable,
    Screens,
    Radio,
    Ammo,
    CommandTrack,
    CommandTruck,
    Truck,
    OpenTruck,
    AmmoTruck,
    FuelTruck,
    RepairTruck,
    Car,
    Helipad,
    AirDefenceGun,
    AirDefenceMissiles,
    Howitzer,
    Launcher, // an anti-tank missile launcher on its tripod, manned
    Mortar,   // ... a mortar
    Bush, // (no class: a model of the game's, BushModel)
};
const char* PieceClass(Piece piece, Side side);
// It comes with its gunner: a machine gun, a launcher, a mortar, air defence.
bool CrewServed(Piece piece);
// The game's bushes, by `which` (any number).
const char* BushModel(int which);

// The island as the placing sees it, in squares of `Grid` metres.
class Ground
{
  public:
    static constexpr float Grid = 50;
    virtual ~Ground() = default;
    virtual float Height(Pos p) const = 0;
    virtual bool Dry(Pos p) const = 0;
    virtual bool Woods(Pos p) const = 0; // (the square)
    virtual bool Road(Pos p) const = 0;  // (the square: a road or a track)
    virtual bool MainRoad(Pos p) const { return Road(p); } // (... a road, with traffic on it)
    // no building, wall or single tree within `radius`
    virtual bool Clear(Pos p, float radius) const = 0;
    virtual float Size() const = 0; // metres across
};

struct PlacedPiece
{
    Piece piece = Piece::Sandbags;
    Pos at;
    float facing = 0; // degrees
};

struct Position
{
    PositionKind kind = PositionKind::MainCamp;
    Pos at;
    float turn = 0;   // degrees, from how the example stands
    float facing = 0; // which way it looks out (the town, the open ground)
    std::vector<PlacedPiece> pieces;
};

// `kind` set at `at`, turned by `turn` as a whole. Pieces that belong together
// (a machine gun and its sandbags, a net and what is under it, a row of
// trucks) keep their places to each other; such a group alone may stand up to
// `Nudge` metres off its place for a tree or a wall. Nothing where one it
// cannot do without has no room.
constexpr float Nudge = 8;
std::optional<Position> PlacePosition(const Ground& ground, PositionKind kind, Pos at, float turn);

// Bushes round the machine guns and the sandbags of a position near the front
// (the owner 2026-12-13): to the sides and a little ahead of each, turned with it; none
// in front of a gun or of the men behind a wall (BushArc either side of where
// they look, out to BushView), nor on another piece.
constexpr float BushArc = 35, BushView = 25;
std::vector<PlacedPiece> Concealment(const Ground& ground, const Position& position);
// Where its heavy weapons stand (the owner 2026-12-13): a launcher beside a machine
// gun, that looking the way the position does first; a mortar some way behind
// the middle. Those with no room are left out.
std::vector<PlacedPiece> HeavyWeapons(const Ground& ground, const Position& position, int launchers, int mortars);
// Which way the men behind a wall look: out from the position.
float WallFacing(const Position& position, const PlacedPiece& wall);

// Our HQ in the field: the main camp within HqShift of `at`, whichever way it
// fits, and the vehicle pool beside it where there is room for one.
constexpr float HqShift = 60;
struct HqLayout
{
    Position camp;
    std::optional<Position> pool;
};
std::optional<HqLayout> PlaceHq(const Ground& ground, Pos at);

struct PositionRequest
{
    PositionKind kind = PositionKind::MainCamp;
    Pos near;                // overlooks: the town; else where it is wanted
    float reach = 1500;      // no further from there than this
    std::vector<Pos> towns;  // (every town: to look over, or to keep away from)
    std::optional<Pos> front; // the enemy: the artillery lays on it
    uint32_t seed = 0;       // (another place among the good ones each time it moves)
    // what the place is worth as the war stands, added to how good the ground
    // is; nothing where it may not be (none: anywhere)
    std::function<std::optional<float>(Pos)> worth;
};
// The best place for one, clear of those in `taken`.
std::optional<Position> FindPosition(const Ground& ground, const PositionRequest& request,
                                     const std::vector<Position>& taken);

// What is seen from eye height at `from`: the line to `to` clear of the ground
// and of woods.
constexpr float PatrolCampFromRoads = 200; // a patrol camp: no main road nearer
bool Sees(const Ground& ground, Pos from, Pos to, float eye = 1.7f, float target = 1.5f);

// Where a fire team waits to go in (the owner 12-14: they waited so close that they were
// seen): StepOffNear m from the objective at least, StepOffClear from every one of
// `enemy` (the garrison where it stands, where its sentries walk, his others near
// by), out of sight of all of them if there is such a place, in woods rather than
// in the open, round on the flank from `approach` (45 to 160 degrees off it), on
// `side` when that is given (+1 or -1), and 150 m or more from those `taken`.
constexpr float StepOffNear = 300, StepOffFar = 700, StepOffClear = 250;
constexpr float StepOffSeen = 450; // in the open and in sight: this far from him at least
struct StepOff
{
    Pos at;
    bool woods = false;
    int side = 1;
    int seenBy = 0; // of `enemy`, with a line of sight to it
};
std::optional<StepOff> FindStepOff(const Ground& ground, Pos objective, Pos approach, int side,
                                   const std::vector<Pos>& taken, const std::vector<Pos>& enemy);

} // namespace Poseidon::Campaign
