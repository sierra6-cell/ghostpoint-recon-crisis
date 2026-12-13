#pragma once

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// The campaign's field positions (Yev's "Positions Examples", 2026-12-13;
// docs/POSITIONS-PLAN.md): what each is made of, where on an island it may
// stand, and it set there. No engine in here: the ground comes through
// `Ground`, so the tools and the tests place them as the game does.
namespace Poseidon::Campaign
{

enum class PositionKind
{
    MainCamp,
    VehiclePool,
    Artillery,
    CommandPost,
    OverlookForest, // over a town, at the edge of the woods
    OverlookHill,   // over a town, on a slope before it falls away
    HillOutpost,    // on a hill between the towns
    WoodedHill,     // a small wood on such a hill, machine guns all round
    PatrolCamp,
};
constexpr int PositionKindCount = 9;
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
};
const char* PieceClass(Piece piece, Side side);

// The island as the placing sees it, in squares of `Grid` metres.
class Ground
{
  public:
    static constexpr float Grid = 50;
    virtual ~Ground() = default;
    virtual float Height(Pos p) const = 0;
    virtual bool Dry(Pos p) const = 0;
    virtual bool Woods(Pos p) const = 0; // (the square)
    virtual bool Road(Pos p) const = 0;  // (the square)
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

struct PositionRequest
{
    PositionKind kind = PositionKind::MainCamp;
    Pos near;                // overlooks: the town; else where it is wanted
    float reach = 1500;      // no further from there than this
    std::vector<Pos> towns;  // (every town: to look over, or to keep away from)
    std::optional<Pos> front; // the enemy: the artillery lays on it
    uint32_t seed = 0;       // (another place among the good ones each time it moves)
};
// The best place for one, clear of those in `taken`.
std::optional<Position> FindPosition(const Ground& ground, const PositionRequest& request,
                                     const std::vector<Position>& taken);

// What is seen from eye height at `from`: the line to `to` clear of the ground
// and of woods.
bool Sees(const Ground& ground, Pos from, Pos to, float eye = 1.7f, float target = 1.5f);

} // namespace Poseidon::Campaign
