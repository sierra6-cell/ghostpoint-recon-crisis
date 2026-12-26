#include <Poseidon/Game/Campaign/Positions.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
constexpr float Degrees = 57.29578f;

// One piece as it stands in the owner's example: metres east and north of the
// position's marker, and its azimuth.
struct Spot
{
    Piece piece;
    float east, north, azimuth;
};

struct Group
{
    std::vector<Spot> spots;
    float room = 3;       // metres round each piece kept clear
    float slope = 0.25f;  // steepest ground it stands on
    bool needed = true;   // none of the position without it
};

struct Template
{
    const char* name;
    float facing;   // the way it looks out, as the example stands
    float woods;    // where the woods are from it there (-1: no matter)
    float apart;    // metres to any other position
    std::vector<Group> groups;
};

// A machine gun in its camouflaged position: the example's sandbags stand 2 m
// to the right of the gun, the other way round.
Group Gun(float east, float north, float azimuth)
{
    const float a = azimuth / Degrees;
    Group g;
    g.spots = {{Piece::MachineGun, east, north, azimuth},
               {Piece::GunPosition, east + 2.0f * std::cos(a), north - 2.0f * std::sin(a), azimuth + 180}};
    g.room = 3;
    g.slope = 0.35f;
    return g;
}

Group Wall(float east, float north, float azimuth)
{
    return {{{Piece::Sandbags, east, north, azimuth}}, 2, 0.4f, false};
}

// The command net and what is under it, its pieces from the net's middle.
Group CommandNet(float east, float north, float azimuth)
{
    const float a = (azimuth - 260) / Degrees, c = std::cos(a), s = std::sin(a);
    auto at = [&](Piece piece, float e, float n, float az)
    { return Spot{piece, east + e * c + n * s, north - e * s + n * c, az + azimuth - 260}; };
    return {{at(Piece::Net, 0, 0, 260), at(Piece::MapTable, -2.96f, 0.06f, 350), at(Piece::Screens, -2.61f, -1.11f, 265),
             at(Piece::Radio, -3.29f, 1.58f, 265), at(Piece::Ammo, 0.79f, 1.18f, 80)},
            5,
            0.15f,
            true};
}

Group One(Piece piece, float east, float north, float azimuth, float room, float slope, bool needed)
{
    return {{{piece, east, north, azimuth}}, room, slope, needed};
}

const Template& TemplateOf(PositionKind kind)
{
    static const Template templates[PositionKindCount] = {
        {"main camp", 150, 300, 150,
         {CommandNet(-8.0f, -17.1f, 260),
          One(Piece::CommandTrack, -27.3f, 5.8f, 40, 6, 0.10f, true),
          One(Piece::CommandTruck, 18.5f, 5.7f, 40, 6, 0.10f, true),
          One(Piece::Hospital, -12.1f, 19.5f, 140, 6, 0.15f, true),
          {{{Piece::Net, 1.4f, 29.0f, 40}, {Piece::Ambulance, 2.8f, 30.5f, 135}}, 4, 0.15f, true},
          // (a row of tents)
          {{{Piece::Tent, 0.6f, 13.2f, 135}, {Piece::Tent, -6.2f, 6.7f, 135}, {Piece::Tent, 7.0f, 19.0f, 135}}, 3, 0.18f, true},
          One(Piece::Bunker, 8.5f, -10.9f, 140, 5, 0.15f, false),
          Gun(43.6f, 13.2f, 60), Gun(-49.8f, -10.2f, 265), Gun(-3.3f, -43.5f, 135), Gun(-0.6f, 43.2f, 315),
          Wall(14.6f, 33.2f, 45), Wall(-28.1f, 19.3f, 320), Wall(-14.0f, 32.0f, 320), Wall(25.3f, 25.4f, 45),
          Wall(15.2f, -24.9f, 320), Wall(29.3f, -12.3f, 320), Wall(-34.0f, -23.7f, 45), Wall(-23.3f, -31.5f, 45)}},
        {"vehicle pool", 60, -1, 120,
         {{{{Piece::Truck, 25.5f, 5.4f, 315}, {Piece::Truck, 28.5f, 8.1f, 315}, {Piece::OpenTruck, 22.8f, 2.7f, 315}}, 2, 0.15f, true},
          {{{Piece::AmmoTruck, 8.2f, 18.1f, 135}, {Piece::RepairTruck, 12.2f, 21.3f, 145}, {Piece::FuelTruck, 16.1f, 24.6f, 145}}, 2, 0.15f, true},
          One(Piece::Car, 4.9f, 6.4f, 40, 3, 0.2f, false),
          One(Piece::Helipad, -12.9f, 31.8f, 135, 9, 0.12f, true),
          Gun(26.1f, 44.9f, 60), Gun(45.0f, 9.2f, 60), Gun(-52.0f, -10.2f, 265), Gun(-17.3f, -37.1f, 195),
          One(Piece::AirDefenceMissiles, -12.1f, 79.5f, 150, 4, 0.2f, false),
          One(Piece::AirDefenceGun, 87.3f, 20.0f, 315, 4, 0.2f, false)}},
        {"artillery position", 45, -1, 200,
         {{{{Piece::Howitzer, 19.4f, -12.6f, 45}, {Piece::Howitzer, -19.3f, 19.9f, 45}, {Piece::Howitzer, 12.0f, 31.7f, 45},
            {Piece::Howitzer, 32.3f, 14.4f, 45}}, 5, 0.12f, true},
          CommandNet(7.2f, 4.7f, 260),
          {{{Piece::Truck, -9.4f, 0.9f, 315}, {Piece::OpenTruck, -12.0f, -1.5f, 315}}, 2, 0.15f, true},
          One(Piece::AmmoTruck, -3.9f, -7.0f, 135, 3, 0.15f, true),
          One(Piece::AirDefenceMissiles, -33.0f, -3.0f, 150, 4, 0.2f, false),
          One(Piece::AirDefenceGun, -2.7f, -23.8f, 315, 4, 0.2f, false)}},
        {"command post", 315, 135, 300,
         {CommandNet(-1.2f, -19.1f, 260),
          One(Piece::CommandTrack, 11.8f, 6.8f, 40, 6, 0.10f, true),
          One(Piece::Hospital, 10.4f, -9.1f, 140, 6, 0.15f, true),
          One(Piece::Tent, 2.6f, 16.3f, 315, 3, 0.18f, true), One(Piece::Tent, -8.6f, 5.8f, 315, 3, 0.18f, true),
          Gun(28.6f, 10.4f, 60), Gun(-29.5f, -11.2f, 265), Gun(-6.2f, -35.2f, 135), Gun(3.6f, 28.6f, 315),
          Wall(19.3f, 21.2f, 45), Wall(-18.0f, -23.4f, 45), Wall(-23.4f, 7.3f, 320), Wall(-9.3f, 20.0f, 320)}},
        {"overlook at the edge of the woods", 180, 0, 300,
         {Gun(3.2f, -8.4f, 180), Wall(26.0f, -7.0f, 180), Wall(-24.0f, -7.5f, 180)}},
        {"overlook on a hill", 315, -1, 300,
         {Gun(-7.0f, 4.8f, 315), Wall(2.4f, 9.3f, 35), Wall(-9.8f, -1.8f, 230)}},
        {"hill outpost", 0, -1, 300,
         {One(Piece::Bunker, 5.0f, 6.1f, 140, 5, 0.15f, true),
          Gun(31.8f, 17.6f, 60), Gun(-26.3f, -4.0f, 265), Gun(-3.0f, -28.0f, 135), Gun(6.9f, 35.8f, 315),
          Wall(22.6f, 28.4f, 45), Wall(-14.7f, -16.2f, 45), Wall(-20.2f, 14.5f, 320), Wall(-6.0f, 27.2f, 320),
          Wall(8.3f, -13.4f, 320), Wall(22.5f, -0.8f, 320)}},
        // (its machine guns are set at the edges of its own wood)
        {"wooded hill", 0, -1, 300,
         {One(Piece::Tent, 6, 4, 225, 3, 0.2f, false), One(Piece::Tent, -6, 4, 135, 3, 0.2f, false),
          One(Piece::Ammo, 0, -5, 0, 1.5f, 0.25f, false)}},
        {"patrol camp", 265, 90, 300,
         {Gun(2.9f, -8.2f, 265), Gun(-0.5f, 7.5f, 265), CommandNet(6.8f, 1.8f, 75),
          One(Piece::Tent, 8.6f, 10.9f, 260, 3, 0.2f, true)}},
        {"ambush", 180, 0, 200, {Gun(0, -6, 180), Wall(13, -5, 170), Wall(-13, -5, 190)}},
        {"mortar pit", 0, 180, 200,
         {One(Piece::Mortar, -5, 0, 0, 2.5f, 0.12f, true), One(Piece::Mortar, 6, 1, 0, 2.5f, 0.12f, false),
          One(Piece::Ammo, 0, -6, 0, 1.5f, 0.2f, true), Gun(-14, 14, 335), Wall(12, 14, 20)}},
        {"supply point", 0, 180, 200,
         {{{{Piece::AmmoTruck, -9, 0, 0}, {Piece::FuelTruck, -3.5f, 0, 0}, {Piece::Truck, 2, 0, 0}}, 2, 0.15f, true},
          {{{Piece::Net, 13, -2, 0}, {Piece::Ammo, 12, -3, 0}, {Piece::Ammo, 14, -1, 90}}, 3, 0.15f, true},
          One(Piece::Tent, 2, -14, 0, 3, 0.2f, false), Gun(-18, 16, 335), Wall(16, 16, 25)}},
        {"air defence site", 0, -1, 250,
         {One(Piece::AirDefenceGun, -16, 4, 0, 4, 0.15f, true), One(Piece::AirDefenceMissiles, 17, -3, 0, 4, 0.15f, true),
          One(Piece::Tent, 1, -12, 180, 3, 0.2f, false), One(Piece::Ammo, -4, -5, 0, 1.5f, 0.2f, false),
          Gun(2, 22, 0), Wall(-20, -18, 225), Wall(22, -20, 135)}},
    };
    return templates[static_cast<int>(kind)];
}

Pos Turned(Pos p, float degrees)
{
    const float a = degrees / Degrees, c = std::cos(a), s = std::sin(a);
    return {p.x * c + p.z * s, p.z * c - p.x * s}; // (clockwise, as azimuths go)
}

float Wrap(float degrees)
{
    degrees = std::fmod(degrees, 360.0f);
    return degrees < 0 ? degrees + 360 : degrees;
}

float Azimuth(Pos from, Pos to)
{
    return Wrap(std::atan2(to.x - from.x, to.z - from.z) * Degrees);
}

float Between(float a, float b)
{
    const float d = Wrap(a - b);
    return d > 180 ? 360 - d : d;
}

Pos Along(Pos p, float azimuth, float metres)
{
    return {p.x + std::sin(azimuth / Degrees) * metres, p.z + std::cos(azimuth / Degrees) * metres};
}

// The steepest rise per metre over `reach` metres either side of `p`.
float SlopeAt(const Ground& ground, Pos p, float reach)
{
    const float dx = ground.Height({p.x + reach, p.z}) - ground.Height({p.x - reach, p.z});
    const float dz = ground.Height({p.x, p.z + reach}) - ground.Height({p.x, p.z - reach});
    return std::sqrt(dx * dx + dz * dz) / (2 * reach);
}

bool Fits(const Ground& ground, const Group& group, Pos at, float turn, Pos shift, const std::vector<PlacedPiece>& others)
{
    for (const Spot& spot : group.spots)
    {
        const Pos off = Turned({spot.east, spot.north}, turn);
        const Pos p{at.x + off.x + shift.x, at.z + off.z + shift.z};
        if (!ground.Dry(p) || SlopeAt(ground, p, 4) > group.slope || !ground.Clear(p, group.room))
        {
            return false;
        }
        // (a nudge never into another group)
        if (shift.x != 0 || shift.z != 0)
        {
            for (const PlacedPiece& other : others)
            {
                if (Distance(p, other.at) < group.room + 3)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

int WoodsRound(const Ground& ground, Pos p)
{
    int count = 0;
    for (int dz = -1; dz <= 1; dz++)
    {
        for (int dx = -1; dx <= 1; dx++)
        {
            count += (dx || dz) && ground.Woods({p.x + dx * Ground::Grid, p.z + dz * Ground::Grid});
        }
    }
    return count;
}

// The way the woods lie from `p` (its eight neighbours), or -1.
float WoodsDirection(const Ground& ground, Pos p)
{
    Pos sum;
    for (int dz = -1; dz <= 1; dz++)
    {
        for (int dx = -1; dx <= 1; dx++)
        {
            if ((dx || dz) && ground.Woods({p.x + dx * Ground::Grid, p.z + dz * Ground::Grid}))
            {
                const float length = std::sqrt(float(dx * dx + dz * dz));
                sum.x += dx / length;
                sum.z += dz / length;
            }
        }
    }
    return std::fabs(sum.x) + std::fabs(sum.z) < 0.3f ? -1 : Azimuth({0, 0}, sum);
}

float NearestTown(const PositionRequest& request, Pos p, Pos* which = nullptr)
{
    float best = 1e9f;
    for (const Pos& town : request.towns)
    {
        const float d = Distance(p, town);
        if (d < best)
        {
            best = d;
            if (which)
            {
                *which = town;
            }
        }
    }
    return best;
}

float RoadDistance(const Ground& ground, Pos p, float cap)
{
    const int r = int(std::ceil(cap / Ground::Grid));
    float best = cap;
    for (int dz = -r; dz <= r; dz++)
    {
        for (int dx = -r; dx <= r; dx++)
        {
            const Pos q{p.x + dx * Ground::Grid, p.z + dz * Ground::Grid};
            if (ground.Road(q))
            {
                best = std::min(best, Distance(p, q));
            }
        }
    }
    return best;
}

// How much of the town (9 points) and of the roads round it (squares within
// 500 m) is seen from `p`.
float ViewOf(const Ground& ground, Pos p, Pos town)
{
    int houses = 0, roads = 0;
    for (int k = 0; k < 9; k++)
    {
        const Pos q = k == 8 ? town : Along(town, k * 45.0f, 80);
        houses += Sees(ground, p, q, 1.7f, 4);
    }
    for (int dz = -10; dz <= 10; dz++)
    {
        for (int dx = -10; dx <= 10; dx++)
        {
            const Pos q{town.x + dx * Ground::Grid, town.z + dz * Ground::Grid};
            roads += dx * dx + dz * dz <= 100 && ground.Road(q) && Sees(ground, p, q);
        }
    }
    return houses / 9.0f + std::min(roads, 24) / 24.0f;
}

struct Candidate
{
    Pos at;
    float turn;
    float score; // the more the better
};

// The place's worth, and how the position would stand there; nothing where it
// may not.
std::optional<Candidate> Judge(const Ground& ground, const PositionRequest& request, Pos cell)
{
    const Template& t = TemplateOf(request.kind);
    const float wantedAt = Distance(cell, request.near);
    const bool woods = ground.Woods(cell);
    if (!ground.Dry(cell))
    {
        return std::nullopt;
    }
    switch (request.kind)
    {
        case PositionKind::OverlookForest:
        case PositionKind::PatrolCamp:
        {
            if (!woods)
            {
                return std::nullopt;
            }
            const bool overlook = request.kind == PositionKind::OverlookForest;
            if (overlook ? wantedAt < 200 || wantedAt > 700 : NearestTown(request, cell) < 600)
            {
                return std::nullopt;
            }
            // (a patrol camp: out of the way of the traffic)
            for (int dz = -4; !overlook && dz <= 4; dz++)
            {
                for (int dx = -4; dx <= 4; dx++)
                {
                    const Pos q{cell.x + dx * Ground::Grid, cell.z + dz * Ground::Grid};
                    if (Distance(q, cell) <= PatrolCampFromRoads && ground.MainRoad(q))
                    {
                        return std::nullopt;
                    }
                }
            }
            Pos town = request.near;
            NearestTown(request, cell, overlook ? nullptr : &town);
            const float toTown = Azimuth(cell, town);
            std::optional<Candidate> best;
            for (float out = 0; out < 360; out += 90)
            {
                // out of the woods that way: towards the town to look over
                // it, away from it to lie hidden
                if (ground.Woods(Along(cell, out, Ground::Grid)) || !ground.Dry(Along(cell, out, Ground::Grid)) ||
                    (overlook ? Between(out, toTown) > 60 : Between(out, toTown) < 100))
                {
                    continue;
                }
                const Pos edge = Along(cell, out, overlook ? 21.f : 14.f);
                if (SlopeAt(ground, edge, 15) > 0.3f)
                {
                    continue;
                }
                float score;
                if (overlook)
                {
                    const float view = ViewOf(ground, Along(edge, out, 12), town);
                    if (view < 0.4f)
                    {
                        continue;
                    }
                    score = view - std::fabs(wantedAt - 350) / 1500;
                }
                else
                {
                    // (the more the woods close round the open ground before it)
                    score = 0.25f * WoodsRound(ground, Along(cell, out, Ground::Grid)) + std::min(NearestTown(request, cell), 1500.f) / 3000 -
                            wantedAt / 3000;
                }
                if (!best || score > best->score)
                {
                    best = {edge, Wrap(out - t.facing), score};
                }
            }
            return best;
        }
        case PositionKind::Ambush:
        {
            if (!woods || NearestTown(request, cell) < 500)
            {
                return std::nullopt;
            }
            // out of the woods towards a road 50 to 150 m off, in sight
            std::optional<Candidate> best;
            for (float out = 0; out < 360; out += 90)
            {
                const Pos edge = Along(cell, out, 21);
                if (ground.Woods(Along(cell, out, Ground::Grid)) || !ground.Dry(Along(cell, out, Ground::Grid)) ||
                    SlopeAt(ground, edge, 15) > 0.3f)
                {
                    continue;
                }
                int road = 0;
                for (float off = -40; off <= 40; off += 20)
                {
                    for (float far = 60; far <= 150; far += 30)
                    {
                        const Pos q = Along(edge, out + off, far);
                        road += ground.Road(q) && Sees(ground, edge, q);
                    }
                }
                const float score = 0.08f * std::min(road, 10) + 0.05f * WoodsRound(ground, cell) - wantedAt / 4000;
                if (road >= 3 && !ground.Road(edge) && (!best || score > best->score))
                {
                    best = {edge, Wrap(out - t.facing), score};
                }
            }
            return best;
        }
        case PositionKind::MortarPit:
        {
            const int round = WoodsRound(ground, cell);
            if (woods || round < 2 || SlopeAt(ground, cell, 20) > 0.1f || NearestTown(request, cell) < 600)
            {
                return std::nullopt;
            }
            return Candidate{cell, request.front ? Wrap(Azimuth(cell, *request.front) - t.facing) : 0,
                             0.12f * round - 2 * SlopeAt(ground, cell, 20) - wantedAt / 4000};
        }
        case PositionKind::SupplyPoint:
        {
            const int round = WoodsRound(ground, cell);
            const float road = RoadDistance(ground, cell, 150);
            if (woods || ground.Road(cell) || round < 2 || road >= 130 || SlopeAt(ground, cell, 30) > 0.12f ||
                NearestTown(request, cell) < 350)
            {
                return std::nullopt;
            }
            const float trees = WoodsDirection(ground, cell);
            return Candidate{cell, trees < 0 ? 0 : Wrap(trees - t.woods), 0.1f * round - road / 500 - wantedAt / 4000};
        }
        case PositionKind::AirDefence:
        {
            const float here = ground.Height(cell);
            float round = 0;
            for (int k = 0; k < 8; k++)
            {
                round += ground.Height(Along(cell, k * 45.0f, 400)) / 8;
            }
            if (woods || WoodsRound(ground, cell) > 2 || here - round < 5 || SlopeAt(ground, cell, 30) > 0.14f ||
                NearestTown(request, cell) < 300)
            {
                return std::nullopt;
            }
            return Candidate{cell, request.front ? Wrap(Azimuth(cell, *request.front) - t.facing) : 0,
                             std::min(here - round, 40.0f) / 60 - wantedAt / 5000};
        }
        case PositionKind::OverlookHill:
        {
            const float toTown = Azimuth(cell, request.near);
            if (woods || wantedAt < 200 || wantedAt > 900 || ground.Height(cell) - ground.Height(request.near) < 12)
            {
                return std::nullopt;
            }
            // just before the slope to the town falls away
            std::optional<Candidate> best;
            for (float back = -20; back <= 20; back += 10)
            {
                const Pos p = Along(cell, toTown, back);
                const float here = SlopeAt(ground, p, 8);
                const float ahead = (ground.Height(Along(p, toTown, 10)) - ground.Height(Along(p, toTown, 40))) / 30;
                if (here > 0.22f || ahead < 0.12f || ahead < here)
                {
                    continue;
                }
                const float view = ViewOf(ground, p, request.near);
                if (view < 0.7f)
                {
                    continue;
                }
                const float score = view + std::min(ahead - here, 0.2f) - std::fabs(wantedAt - 450) / 2500;
                if (!best || score > best->score)
                {
                    best = {p, Wrap(toTown - t.facing), score};
                }
            }
            return best;
        }
        case PositionKind::HillOutpost:
        case PositionKind::WoodedHill:
        {
            const bool wooded = request.kind == PositionKind::WoodedHill;
            if (woods != wooded || NearestTown(request, cell) < 300)
            {
                return std::nullopt;
            }
            const float here = ground.Height(cell);
            float round = 0;
            // (a summit, or a shoulder or spur: higher ground behind it on
            // one side only, the rest falling away; the owner 12-13)
            int higher = 0;
            for (int k = 0; k < 8; k++)
            {
                const float at150 = ground.Height(Along(cell, k * 45.0f, 150));
                higher += at150 > here + (wooded ? 6 : 2);
                if (at150 > here + 25 || higher > 3)
                {
                    return std::nullopt;
                }
                round += ground.Height(Along(cell, k * 45.0f, 400)) / 8;
            }
            if (here - round < (wooded ? 7 : 10))
            {
                return std::nullopt;
            }
            if (wooded)
            {
                // a small wood: open ground within 150 m every way but one
                int deep = 0;
                for (int k = 0; k < 4; k++)
                {
                    deep += ground.Woods(Along(cell, k * 90.0f, 50)) && ground.Woods(Along(cell, k * 90.0f, 100)) &&
                            ground.Woods(Along(cell, k * 90.0f, 150));
                }
                if (deep > 1)
                {
                    return std::nullopt;
                }
            }
            int seen = 0;
            for (int dz = -24; dz <= 24; dz += 2)
            {
                for (int dx = -24; dx <= 24; dx += 2)
                {
                    const Pos q{cell.x + dx * Ground::Grid, cell.z + dz * Ground::Grid};
                    seen += dx * dx + dz * dz <= 576 && ground.Dry(q) && Sees(ground, cell, q, wooded ? 15.f : 2.f);
                }
            }
            return Candidate{cell, 0, seen / 450.0f + (here - round) / 200 - 0.06f * higher - wantedAt / 4000};
        }
        case PositionKind::MainCamp:
        case PositionKind::CommandPost:
        {
            const bool main = request.kind == PositionKind::MainCamp;
            const int round = WoodsRound(ground, cell);
            // (a command post: any edge of the woods, or the open within 125 m
            // of them, the more they close round it the better; the owner 12-13)
            bool by = round > 0;
            for (int k = 0; k < 8 && !by; k++)
            {
                by = ground.Woods(Along(cell, k * 45.0f, 125));
            }
            if (woods || (main ? round < 2 || round > 6 : !by) || SlopeAt(ground, cell, 45) > (main ? 0.12f : 0.15f) ||
                NearestTown(request, cell) < (main ? 400 : 350))
            {
                return std::nullopt;
            }
            const float road = RoadDistance(ground, cell, 400);
            if (main && (road >= 350 || road < 60))
            {
                return std::nullopt;
            }
            const float trees = WoodsDirection(ground, cell);
            return Candidate{cell, trees < 0 ? 0 : Wrap(trees - t.woods),
                             0.15f * round - 4 * SlopeAt(ground, cell, 45) - wantedAt / 1500};
        }
        case PositionKind::VehiclePool:
        {
            const float road = RoadDistance(ground, cell, 200);
            if (woods || ground.Road(cell) || road > 110 || SlopeAt(ground, cell, 45) > 0.14f || NearestTown(request, cell) < 250)
            {
                return std::nullopt;
            }
            return Candidate{cell, 0, 1 - 4 * SlopeAt(ground, cell, 45) - wantedAt / 500};
        }
        case PositionKind::Artillery:
        {
            if (woods || WoodsRound(ground, cell) > 1 || SlopeAt(ground, cell, 45) > 0.09f ||
                NearestTown(request, cell) < 400)
            {
                return std::nullopt;
            }
            const float road = RoadDistance(ground, cell, 400);
            return Candidate{cell, request.front ? Wrap(Azimuth(cell, *request.front) - t.facing) : 0,
                             1 - 6 * SlopeAt(ground, cell, 45) - road / 1000 - wantedAt / 2500};
        }
    }
    return std::nullopt;
}
} // namespace

const char* PositionName(PositionKind kind)
{
    return TemplateOf(kind).name;
}

const char* PieceClass(Piece piece, Side side)
{
    const bool west = side == Side::West;
    switch (piece)
    {
        case Piece::MachineGun: return west ? "GR_M2Medium" : "GR_NSV";
        case Piece::GunPosition: return "GR_CamoMGPosition";
        case Piece::Sandbags: return "GR_Sandbags";
        case Piece::Bunker: return "Fortress1";
        case Piece::Tent: return west ? "CampEmpty" : "CampEast";
        case Piece::Hospital: return "MASH";
        case Piece::Ambulance: return west ? "M113Ambul" : "BMPAmbul";
        case Piece::Net: return "Shed";
        case Piece::MapTable: return "Tablemap";
        case Piece::Screens: return "VideoTable";
        case Piece::Radio: return "Vysilacka";
        case Piece::Ammo: return west ? "ReammoBoxWest" : "ReammoBoxEast";
        case Piece::CommandTrack: return west ? "GR_M577" : "GR_UralCommand";
        case Piece::CommandTruck: return west ? "GR_Truck5tCommand" : "GR_UralCommand";
        case Piece::Truck: return west ? "Truck5t" : "Ural";
        case Piece::OpenTruck: return west ? "Truck5tOpen" : "Ural";
        case Piece::AmmoTruck: return west ? "Truck5tReammo" : "UralReammo";
        case Piece::FuelTruck: return west ? "Truck5tRefuel" : "UralRefuel";
        case Piece::RepairTruck: return west ? "Truck5tRepair" : "UralRepair";
        case Piece::Car: return west ? "HMMWV" : "UAZ";
        case Piece::Helipad: return "HeliH";
        case Piece::AirDefenceGun: return west ? "Vulcan" : "ZSU";
        case Piece::AirDefenceMissiles: return west ? "GR_M6" : "GR_BRDM_Strela";
        case Piece::Howitzer: return west ? "GR_M198" : "GR_D30";
        case Piece::Launcher: return west ? "GR_TOW" : "GR_Fagot";
        case Piece::Mortar: return west ? "GR_M252" : "GR_Podnos";
        case Piece::Bush: return "";
    }
    return "";
}

bool CrewServed(Piece piece)
{
    return piece == Piece::MachineGun || piece == Piece::Launcher || piece == Piece::Mortar ||
           piece == Piece::AirDefenceGun || piece == Piece::AirDefenceMissiles;
}

const char* BushModel(int which)
{
    static const char* const models[] = {"data3d\\ker buxus.p3d", "data3d\\ker s bobulema.p3d", "data3d\\ker deravej.p3d",
                                         "data3d\\ker listnac.p3d"};
    return models[unsigned(which) % 4];
}

float WallFacing(const Position& position, const PlacedPiece& wall)
{
    const bool aimed = position.kind == PositionKind::OverlookForest || position.kind == PositionKind::OverlookHill ||
                       position.kind == PositionKind::PatrolCamp || position.kind == PositionKind::Ambush;
    const float out = aimed ? position.facing : Azimuth(position.at, wall.at);
    return Between(wall.facing, out) <= 90 ? Wrap(wall.facing) : Wrap(wall.facing + 180);
}

namespace
{
std::optional<Position> AnyTurn(const Ground& ground, PositionKind kind, Pos at)
{
    for (int k = 0; k < 8; k++)
    {
        if (auto p = PlacePosition(ground, kind, at, k * 45.0f))
        {
            return p;
        }
    }
    return std::nullopt;
}
} // namespace

std::optional<HqLayout> PlaceHq(const Ground& ground, Pos at)
{
    std::optional<Position> camp = AnyTurn(ground, PositionKind::MainCamp, at);
    for (float out = 20; out <= HqShift && !camp; out += 20)
    {
        for (int k = 0; k < 8 && !camp; k++)
        {
            camp = AnyTurn(ground, PositionKind::MainCamp, Along(at, k * 45.0f, out));
        }
    }
    if (!camp)
    {
        return std::nullopt;
    }
    HqLayout hq{*camp, std::nullopt};
    for (float out = 110; out <= 190 && !hq.pool; out += 20)
    {
        for (int k = 0; k < 12 && !hq.pool; k++)
        {
            const Pos p = Along(camp->at, k * 30.0f, out);
            if (ground.Woods(p))
            {
                continue;
            }
            auto pool = AnyTurn(ground, PositionKind::VehiclePool, p);
            const bool apart = pool && std::none_of(pool->pieces.begin(), pool->pieces.end(), [&](const PlacedPiece& a)
                                                    { return std::any_of(camp->pieces.begin(), camp->pieces.end(), [&](const PlacedPiece& b)
                                                                         { return Distance(a.at, b.at) < 12; }); });
            if (apart)
            {
                hq.pool = pool;
            }
        }
    }
    return hq;
}

std::vector<PlacedPiece> HeavyWeapons(const Ground& ground, const Position& position, int launchers, int mortars)
{
    std::vector<PlacedPiece> placed;
    auto set = [&](Piece piece, Pos p, float facing, float slope, float room)
    {
        if (!ground.Dry(p) || SlopeAt(ground, p, 3) > slope || !ground.Clear(p, room))
        {
            return false;
        }
        for (const std::vector<PlacedPiece>* list : {&position.pieces, &static_cast<const std::vector<PlacedPiece>&>(placed)})
        {
            for (const PlacedPiece& other : *list)
            {
                if (Distance(other.at, p) < (other.piece == Piece::MachineGun || other.piece == Piece::Sandbags ? 3.5f : 5.0f))
                {
                    return false;
                }
            }
        }
        placed.push_back({piece, p, Wrap(facing)});
        return true;
    };
    std::vector<PlacedPiece> guns;
    for (const PlacedPiece& p : position.pieces)
    {
        if (p.piece == Piece::MachineGun)
        {
            guns.push_back(p);
        }
    }
    std::stable_sort(guns.begin(), guns.end(), [&](const PlacedPiece& a, const PlacedPiece& b)
                     { return Between(a.facing, position.facing) < Between(b.facing, position.facing); });
    for (const PlacedPiece& gun : guns)
    {
        for (const float side : {90.0f, -90.0f, 115.0f, -115.0f})
        {
            if (launchers <= 0)
            {
                break;
            }
            if (set(Piece::Launcher, Along(gun.at, gun.facing + side, 7), gun.facing, 0.25f, 1.5f))
            {
                launchers--;
                break; // (the next one by another gun)
            }
        }
    }
    for (const float out : {14.0f, 10.0f, 19.0f, 24.0f})
    {
        for (const float turn : {180.0f, 150.0f, 210.0f, 120.0f, 240.0f})
        {
            if (mortars > 0 && set(Piece::Mortar, Along(position.at, position.facing + turn, out), position.facing, 0.15f, 2.5f))
            {
                mortars--;
            }
        }
    }
    return placed;
}

std::vector<PlacedPiece> Concealment(const Ground& ground, const Position& position)
{
    struct Look
    {
        Pos from;
        float facing;
    };
    std::vector<Look> looks;
    for (const PlacedPiece& p : position.pieces)
    {
        if (p.piece == Piece::MachineGun || p.piece == Piece::Sandbags)
        {
            looks.push_back({p.at, p.piece == Piece::MachineGun ? p.facing : WallFacing(position, p)});
        }
    }
    struct Spot
    {
        float turn, out; // degrees from where it looks, metres
    };
    static const Spot gun[] = {{-62, 5.0f}, {66, 5.4f}, {-98, 4.6f}, {108, 5.0f}, {-70, 7.5f}, {80, 8.0f}};
    static const Spot wall[] = {{-64, 3.6f}, {68, 3.8f}, {-88, 4.4f}, {95, 4.2f}};
    std::vector<PlacedPiece> bushes;
    int n = 0;
    auto set = [&](const Look& look, float turn, float out)
    {
        const Pos p = Along(look.from, look.facing + turn, out);
        n++;
        if (!ground.Dry(p) || !ground.Clear(p, 1))
        {
            return;
        }
        for (const PlacedPiece& other : position.pieces)
        {
            if (Distance(other.at, p) < (other.piece == Piece::Sandbags || other.piece == Piece::MachineGun ? 2.8f : 3.5f))
            {
                return;
            }
        }
        for (const PlacedPiece& bush : bushes)
        {
            if (Distance(bush.at, p) < 2)
            {
                return;
            }
        }
        for (const Look& l : looks)
        {
            if (Distance(l.from, p) < BushView && Between(l.facing, Azimuth(l.from, p)) < BushArc)
            {
                return;
            }
        }
        bushes.push_back({Piece::Bush, p, Wrap(look.facing + 67.0f * n)});
    };
    for (const PlacedPiece& p : position.pieces)
    {
        if (p.piece == Piece::MachineGun)
        {
            for (const Spot& spot : gun)
            {
                set({p.at, p.facing}, spot.turn, spot.out);
            }
        }
        else if (p.piece == Piece::Sandbags)
        {
            for (const Spot& spot : wall)
            {
                set({p.at, WallFacing(position, p)}, spot.turn, spot.out);
            }
        }
    }
    return bushes;
}

bool Sees(const Ground& ground, Pos from, Pos to, float eye, float target)
{
    const float length = Distance(from, to);
    const float start = ground.Height(from) + eye, end = ground.Height(to) + target;
    for (float d = 15; d < length - 15; d += 15)
    {
        const float f = d / length;
        const Pos p{from.x + (to.x - from.x) * f, from.z + (to.z - from.z) * f};
        // (trees 12 m high, but not those he stands among)
        const float top = ground.Height(p) + (d > 40 && length - d > 40 && ground.Woods(p) ? 12.f : 0.f);
        if (top > start + (end - start) * f)
        {
            return false;
        }
    }
    return true;
}

std::optional<StepOff> FindStepOff(const Ground& ground, Pos objective, Pos approach, int side,
                                   const std::vector<Pos>& taken, const std::vector<Pos>& enemy)
{
    const float bearing = std::atan2(approach.x - objective.x, approach.z - objective.z);
    auto level = [&](Pos p)
    {
        const float h = ground.Height(p);
        return std::fabs(ground.Height({p.x + 10, p.z}) - h) < 5 && std::fabs(ground.Height({p.x - 10, p.z}) - h) < 5 &&
               std::fabs(ground.Height({p.x, p.z + 10}) - h) < 5 && std::fabs(ground.Height({p.x, p.z - 10}) - h) < 5;
    };
    struct Spot
    {
        Pos at;
        float cost = 0;
        bool woods = false;
        int side = 1;
    };
    // (then either side, then any way round but the team's own)
    for (int pass = side == 0 ? 1 : 0; pass < 3; pass++)
    {
        std::vector<Spot> spots;
        for (float dz = -StepOffFar; dz <= StepOffFar; dz += 25)
        {
            for (float dx = -StepOffFar; dx <= StepOffFar; dx += 25)
            {
                const Pos p{objective.x + dx, objective.z + dz};
                const float d = std::sqrt(dx * dx + dz * dz);
                if (d < StepOffNear || d > StepOffFar || p.x < 50 || p.z < 50 || p.x > ground.Size() - 50 || p.z > ground.Size() - 50)
                {
                    continue;
                }
                const float off = std::remainder(std::atan2(dx, dz) - bearing, 6.2831853f), deg = std::fabs(off) * 57.29578f;
                const int at = off > 0 ? 1 : -1;
                if ((pass < 2 ? deg < 45 || deg > 160 : deg < 30) || (pass == 0 && at != side))
                {
                    continue;
                }
                auto within = [&](const std::vector<Pos>& of, float m)
                { return std::any_of(of.begin(), of.end(), [&](Pos q) { return Distance(p, q) < m; }); };
                if (within(taken, 150) || within(enemy, StepOffClear) || !ground.Dry(p) || !level(p))
                {
                    continue;
                }
                // near rather than far, square to the approach rather than not; in
                // the woods, off the roads
                const bool woods = ground.Woods(p);
                spots.push_back({p, (d - StepOffNear) * 0.35f + std::fabs(deg - 90) * 0.4f + (woods ? 0.f : 70.f) +
                                        (ground.Road(p) ? 60.f : 0.f),
                                 woods, at});
            }
        }
        std::stable_sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.cost < b.cost; });
        std::optional<StepOff> best;
        float bestCost = 1e9f;
        for (const Spot& spot : spots)
        {
            if (spot.cost >= bestCost)
            {
                break;
            }
            float cost = spot.cost, nearest = 1e9f;
            int seen = 0;
            for (const Pos& e : enemy)
            {
                // (a man standing, as they come; the woods' trees by him do not hide him)
                if (cost < bestCost && Sees(ground, e, spot.at, 1.7f, 1.7f))
                {
                    cost += (seen++ == 0 ? 120.f : 15.f);
                    nearest = std::min(nearest, Distance(e, spot.at));
                }
            }
            if (seen > 0 && !spot.woods && nearest < StepOffSeen)
            {
                cost += 400; // (nothing better: there all the same)
            }
            if (cost < bestCost && ground.Clear(spot.at, 2))
            {
                best = StepOff{spot.at, spot.woods, spot.side, seen};
                bestCost = cost;
            }
        }
        // (in sight and in the open: the next pass may do better, but is the last)
        if (best && (bestCost < 400 || pass == 2))
        {
            return best;
        }
    }
    return std::nullopt;
}

std::optional<Position> PlacePosition(const Ground& ground, PositionKind kind, Pos at, float turn)
{
    const Template& t = TemplateOf(kind);
    Position position{kind, at, Wrap(turn), Wrap(t.facing + turn), {}};
    std::vector<Group> groups = t.groups;
    if (kind == PositionKind::WoodedHill)
    {
        // a machine gun at the edge of the wood each way, looking out
        for (int k = 0; k < 4; k++)
        {
            const float out = turn + k * 90;
            float edge = 10;
            while (edge < 150 && ground.Woods(Along(at, out, edge + 4)))
            {
                edge += 4;
            }
            const Pos spot = Turned({Along({0, 0}, out, edge).x, Along({0, 0}, out, edge).z}, -turn);
            groups.push_back(Gun(spot.x, spot.z, k * 90.0f));
            groups.back().needed = k < 3; // (three of the four at least)
        }
    }
    for (const Group& group : groups)
    {
        std::optional<Pos> shift;
        for (const float off : {0.f, 3.f, 5.5f, Nudge})
        {
            for (int k = 0; k < (off > 0 ? 8 : 1) && !shift; k++)
            {
                const Pos s = Along({0, 0}, k * 45.0f, off);
                if (Fits(ground, group, at, turn, s, position.pieces))
                {
                    shift = s;
                }
            }
        }
        if (!shift)
        {
            if (group.needed)
            {
                return std::nullopt;
            }
            continue;
        }
        for (const Spot& spot : group.spots)
        {
            const Pos off = Turned({spot.east, spot.north}, turn);
            position.pieces.push_back({spot.piece, {at.x + off.x + shift->x, at.z + off.z + shift->z}, Wrap(spot.azimuth + turn)});
        }
    }
    return position;
}

std::optional<Position> FindPosition(const Ground& ground, const PositionRequest& request, const std::vector<Position>& taken)
{
    const Template& t = TemplateOf(request.kind);
    std::vector<Candidate> found;
    const int r = int(std::ceil(request.reach / Ground::Grid));
    const Pos origin{(std::floor(request.near.x / Ground::Grid) + 0.5f) * Ground::Grid,
                     (std::floor(request.near.z / Ground::Grid) + 0.5f) * Ground::Grid};
    for (int dz = -r; dz <= r; dz++)
    {
        for (int dx = -r; dx <= r; dx++)
        {
            const Pos cell{origin.x + dx * Ground::Grid, origin.z + dz * Ground::Grid};
            if (cell.x < 200 || cell.z < 200 || cell.x > ground.Size() - 200 || cell.z > ground.Size() - 200 ||
                Distance(cell, request.near) > request.reach ||
                std::any_of(taken.begin(), taken.end(), [&](const Position& other)
                            { return Distance(cell, other.at) < std::max(t.apart, TemplateOf(other.kind).apart) * 0.75f; }))
            {
                continue;
            }
            const std::optional<float> worth = request.worth ? request.worth(cell) : 0.0f;
            if (!worth)
            {
                continue;
            }
            if (auto candidate = Judge(ground, request, cell))
            {
                candidate->score += *worth;
                // (moved: another of the good places)
                if (request.seed)
                {
                    uint32_t h = request.seed * 2654435761u ^ uint32_t(cell.x) * 73856093u ^ uint32_t(cell.z) * 19349663u;
                    h ^= h >> 15;
                    candidate->score += 0.35f * ((h & 1023) / 1023.0f);
                }
                found.push_back(*candidate);
            }
        }
    }
    std::stable_sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    // those that look one way keep to it (within what the edge allows); the
    // all-round ones may stand any way round
    const bool aimed = request.kind == PositionKind::OverlookForest || request.kind == PositionKind::OverlookHill ||
                       request.kind == PositionKind::PatrolCamp || request.kind == PositionKind::Artillery ||
                       request.kind == PositionKind::Ambush || request.kind == PositionKind::SupplyPoint;
    for (const Candidate& c : found)
    {
        for (int k = 0; k < (aimed ? 3 : 24); k++)
        {
            const float off = 15.0f * ((k + 1) / 2) * (k % 2 ? 1 : -1);
            if (auto position = PlacePosition(ground, request.kind, c.at, c.turn + off))
            {
                return position;
            }
        }
    }
    return std::nullopt;
}

} // namespace Poseidon::Campaign
