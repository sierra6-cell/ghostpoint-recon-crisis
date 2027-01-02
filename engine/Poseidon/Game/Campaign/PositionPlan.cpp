#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/PositionPlan.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
constexpr float Far = 1e6f;

template <class T, class F>
void EraseIf(std::vector<T>& list, F gone)
{
    list.erase(std::remove_if(list.begin(), list.end(), gone), list.end());
}

Side Foe(Side side)
{
    return side == Side::West ? Side::East : Side::West;
}

// Its own numbers, not the state's generator: the same turn played again
// goes the same way, and nothing else in the war changes for it.
float Roll(const CampaignState& state, int turn, Side side, int what, int where)
{
    uint32_t h = state.seed ^ 0x51ed270bu;
    for (const int v : {turn, int(side), what, where})
    {
        h = (h ^ uint32_t(v)) * 2654435761u;
        h ^= h >> 15;
    }
    return (h >> 8) / float(1 << 24);
}

float NearestSite(const CampaignState& state, Pos p, Side owner)
{
    float d = Far;
    for (const Site& s : state.sites)
    {
        if (s.owner == owner)
        {
            d = std::min(d, Distance(s.pos, p));
        }
    }
    return d;
}

const Site* NearestSiteTo(const CampaignState& state, Pos p, Side owner)
{
    const Site* best = nullptr;
    for (const Site& s : state.sites)
    {
        if (s.owner == owner && (!best || Distance(s.pos, p) < Distance(best->pos, p)))
        {
            best = &s;
        }
    }
    return best;
}

bool IsTown(const Site& s)
{
    return s.kind != SiteKind::Hill;
}

bool OnHill(PositionKind k)
{
    return k == PositionKind::HillOutpost || k == PositionKind::WoodedHill;
}

// (the two of a kind stand in for each other: edge of the woods or slope,
// bare hill or wooded)
PositionKind Other(PositionKind k)
{
    switch (k)
    {
        case PositionKind::OverlookForest: return PositionKind::OverlookHill;
        case PositionKind::OverlookHill: return PositionKind::OverlookForest;
        case PositionKind::HillOutpost: return PositionKind::WoodedHill;
        case PositionKind::WoodedHill: return PositionKind::HillOutpost;
        default: return k;
    }
}

PositionKind Family(PositionKind k)
{
    return k == PositionKind::OverlookHill ? PositionKind::OverlookForest
           : k == PositionKind::WoodedHill ? PositionKind::HillOutpost
                                           : k;
}

constexpr float HillFront = 1200, HillRear = 2200; // metres behind the front

// What a hill is worth to `side` as things stand: the sites it looks over, those
// of the two sides together most (where they meet); none where the other
// side is nearer, or nobody's ground is in reach of it.
std::optional<float> HillWorth(const CampaignState& state, Side side, Pos p)
{
    const float ours = NearestSite(state, p, side), his = NearestSite(state, p, Foe(side));
    const float behind = (his - ours) / 2; // (how far behind the line halfway between the two)
    if (ours > 2500 || his < ours || (his < Far && behind > HillRear))
    {
        return std::nullopt;
    }
    int near = 0;
    for (const Site& s : state.sites)
    {
        near += Distance(s.pos, p) <= HighGroundView;
    }
    // (the best 600 m to HillFront behind it, less right on it or further back)
    const float close = his >= Far ? 0.0f
                                   : std::min(std::clamp(1 - (behind - HillFront) / (HillRear - HillFront), 0.0f, 1.0f),
                                              std::clamp(0.5f + behind / 1200, 0.5f, 1.0f));
    return 0.05f * float(std::min(near, 6)) + close;
}

// How far it may be from the other side's nearest site: (behind the front)
struct Band
{
    float from, to;
};

std::optional<float> InBand(const CampaignState& state, Side side, Pos p, Band band)
{
    const float ours = NearestSite(state, p, side), his = NearestSite(state, p, Foe(side));
    if (his >= Far) // (nobody to keep off yet)
    {
        return ours < 3000 ? std::optional<float>(0.0f) : std::nullopt;
    }
    if (ours > his * 1.2f || his < band.from || his > band.to)
    {
        return std::nullopt;
    }
    return -std::fabs(his - (band.from + band.to) / 2) / 4000;
}

constexpr Band CommandBand{1200, 4000}, GunBand{2000, 5500}, AmbushBand{700, 3000}, MortarBand{1200, 4000},
    SupplyBand{2500, 8000}, AirDefenceBand{1800, 7000};

float ToSegment(Pos p, Pos a, Pos b)
{
    const float dx = b.x - a.x, dz = b.z - a.z, l = dx * dx + dz * dz;
    const float t = l < 1 ? 0 : std::clamp(((p.x - a.x) * dx + (p.z - a.z) * dz) / l, 0.0f, 1.0f);
    return Distance(p, {a.x + t * dx, a.z + t * dz});
}

// A patrol camp's place: how deep in its own ground it is (0: on the line,
// as far from the one side's nearest site as from the other's; below: in
// front of it), the best on the line; none in the rear, far out in front, or
// right by a site of his.
constexpr float PatrolDeep = 900, PatrolForward = -700, PatrolFromHis = 800, PatrolReach = 3500;

std::optional<float> PatrolWorth(const CampaignState& state, Side side, Pos p, float slack = 0)
{
    const float ours = NearestSite(state, p, side), his = NearestSite(state, p, Foe(side));
    const float deep = his - ours;
    if (his >= Far || ours >= Far || ours > PatrolReach + slack || his < PatrolFromHis - slack || deep > PatrolDeep + slack ||
        deep < PatrolForward - slack)
    {
        return std::nullopt;
    }
    // (in the gaps: the further from every site and supply route the better)
    float traffic = 1000;
    for (const RoadLink& r : state.roads)
    {
        const Site* a = state.FindSite(r.a);
        const Site* b = state.FindSite(r.b);
        if (a && b)
        {
            traffic = std::min(traffic, ToSegment(p, a->pos, b->pos));
        }
    }
    return std::min(std::min(ours, his), 1500.f) / 3000 + traffic / 4000 - std::fabs(deep) / 2500;
}

// Whether one still belongs where it is.
bool StillWanted(const CampaignState& state, const FieldPosition& p)
{
    const float ours = NearestSite(state, p.pos, p.side), his = NearestSite(state, p.pos, Foe(p.side));
    if (ours >= Far)
    {
        return false;
    }
    const Site* site = state.FindSite(p.siteId);
    // (some slack: not here today and gone tomorrow)
    switch (p.kind)
    {
        case PositionKind::OverlookForest:
        case PositionKind::OverlookHill:
            // (its town lost, it is gone with it)
            return site && (p.watch ? ours < 3000 : site->owner == p.side);
        case PositionKind::HillOutpost:
        case PositionKind::WoodedHill:
            // (in the rear now, or in front of it: on to another)
            return ours <= 3000 && his >= ours * 0.7f && (his >= Far || (his - ours) / 2 <= HillRear + 300);
        case PositionKind::CommandPost:
            return his > CommandBand.from * 0.6f && (his >= Far || his < CommandBand.to * 1.5f) && ours < his * 1.5f;
        case PositionKind::PatrolCamp:
            return PatrolWorth(state, p.side, p.pos, 500).has_value();
        case PositionKind::Artillery:
            return his > GunBand.from * 0.75f && (his >= Far || his < GunBand.to * 1.3f);
        case PositionKind::MainCamp:
        case PositionKind::VehiclePool:
            return his > 2000 && ours < 3000;
        case PositionKind::Ambush:
        case PositionKind::MortarPit:
        case PositionKind::SupplyPoint:
        case PositionKind::AirDefence:
        {
            const Band band = p.kind == PositionKind::Ambush        ? AmbushBand
                              : p.kind == PositionKind::MortarPit   ? MortarBand
                              : p.kind == PositionKind::SupplyPoint ? SupplyBand
                                                                    : AirDefenceBand;
            return his > band.from * 0.7f && (his >= Far || his < band.to * 1.3f) && ours < his * 1.4f;
        }
    }
    return false;
}

struct Wanted
{
    PositionRequest request;
    Side side = Side::East;
    int siteId = -1;
    float chance = 0; // of its being there at all
    int most = 1;     // how many of them
};

std::vector<Wanted> WhatTheWarWants(const CampaignState& state, Side side)
{
    std::vector<Wanted> wanted;
    if (side == Side::West && !state.landed)
    {
        return wanted;
    }
    std::vector<Pos> towns;
    for (const Site& s : state.sites)
    {
        if (IsTown(s))
        {
            towns.push_back(s.pos);
        }
    }
    auto add = [&](PositionKind kind, const Site& site, float reach, float chance, std::function<std::optional<float>(Pos)> worth)
    {
        Wanted w;
        w.side = side;
        w.siteId = site.id;
        w.chance = chance;
        w.request.kind = kind;
        w.request.near = site.pos;
        w.request.reach = reach;
        w.request.towns = towns;
        if (const Site* foe = NearestSiteTo(state, site.pos, Foe(side)))
        {
            w.request.front = foe->pos;
        }
        w.request.worth = std::move(worth);
        wanted.push_back(std::move(w));
    };
    const float threat = side == Side::East ? EastThreat(state) : 0;
    const float likely = side == Side::East ? 0.75f + 0.7f * threat : 1;
    const Site* rear = nullptr;
    float rearFront = -1;
    std::vector<std::pair<float, const Site*>> front;
    for (const Site& s : state.sites)
    {
        const float his = NearestSite(state, s.pos, Foe(side));
        if (s.owner != side)
        {
            // one of his towns watched from the woods: only close to our own
            const float ours = NearestSite(state, s.pos, side);
            if (IsTown(s) && s.owner == Foe(side) && ours < 2500)
            {
                add(PositionKind::OverlookForest, s, 700, 0.2f, nullptr);
            }
            continue;
        }
        front.push_back({his, &s});
        if (his > rearFront)
        {
            rearFront = his;
            rear = &s;
        }
        const bool facing = his < 3500;
        if (IsTown(s))
        {
            add(PositionKind::OverlookForest, s, 800, likely * ((facing ? 0.65f : 0.15f) + (s.features ? 0.15f : 0)), nullptr);
            wanted.back().most = facing && threat >= 0.5f ? 2 : 1;
        }
        add(PositionKind::HillOutpost, s, 2500, likely * (facing ? 0.55f : 0.1f),
            [&state, side](Pos p) { return HillWorth(state, side, p); });
    }
    std::stable_sort(front.begin(), front.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (front.empty())
    {
        return wanted;
    }
    // what belongs to the front as a whole: by its nearest sites
    add(PositionKind::CommandPost, *front[0].second, 3500, 0.8f,
        [&state, side](Pos p) { return InBand(state, side, p, CommandBand); });
    for (size_t i = 0; i < std::min<size_t>(front.size(), side == Side::East ? 4 : 3); i++)
    {
        add(PositionKind::PatrolCamp, *front[i].second, 3500, side == Side::East ? likely * 0.6f : 0.45f,
            [&state, side](Pos p) { return PatrolWorth(state, side, p); });
    }
    if (front[0].first < Far)
    {
        add(PositionKind::Artillery, *front[0].second, 4500, 0.6f,
            [&state, side](Pos p) { return InBand(state, side, p, GunBand); });
    }
    auto band = [&state, side](Band b) { return [&state, side, b](Pos p) { return InBand(state, side, p, b); }; };
    if (front[0].first < Far)
    {
        for (size_t i = 0; i < std::min<size_t>(front.size(), 2); i++)
        {
            add(PositionKind::Ambush, *front[i].second, 3000, side == Side::East ? likely * 0.35f : 0.2f, band(AmbushBand));
        }
        add(PositionKind::MortarPit, *front[0].second, 3000, likely * 0.35f, band(MortarBand));
        add(PositionKind::SupplyPoint, *front[0].second, 5000, likely * 0.4f, band(SupplyBand));
        // (against what the other side has flying)
        if ((side == Side::East ? state.westAir : state.eastAir) > 0)
        {
            add(PositionKind::AirDefence, *front[0].second, 4500, likely * 0.4f, band(AirDefenceBand));
        }
    }
    if (side == Side::East && rear && rearFront > 3500)
    {
        add(PositionKind::MainCamp, *rear, 2500, 0.7f,
            [&state, side](Pos p) -> std::optional<float>
            {
                return NearestSite(state, p, side) < NearestSite(state, p, Foe(side)) ? std::optional<float>(0.0f) : std::nullopt;
            });
        // (where his armour is kept and repaired: ours is with our HQ camp)
        add(PositionKind::VehiclePool, *rear, 3000, 0.7f,
            [&state, side](Pos p) -> std::optional<float>
            {
                return NearestSite(state, p, side) < NearestSite(state, p, Foe(side)) && NearestSite(state, p, Foe(side)) > 2500
                           ? std::optional<float>(0.0f) : std::nullopt;
            });
    }
    return wanted;
}

std::vector<Position> Standing(const CampaignState& state, int except)
{
    std::vector<Position> taken;
    for (const FieldPosition& p : state.positions)
    {
        if (p.id != except)
        {
            taken.push_back({p.kind, p.pos, p.turn, p.facing, {}});
        }
    }
    return taken;
}

std::string At(const CampaignState& state, const FieldPosition& p)
{
    const Site* near = NearestSiteTo(state, p.pos, p.side);
    return "grid " + GridText(p.pos) + (near ? ", by " + near->name : std::string());
}

std::optional<Position> Find(const CampaignState& state, const Ground& ground, PositionRequest request, int salt, int except, Side side)
{
    // (his destroyed somewhere: he does not come back to that spot, the owner 12-29)
    if (side == Side::East && !state.between.spoiled.empty())
    {
        const auto worth = request.worth;
        request.worth = [&state, worth](Pos q) -> std::optional<float>
        {
            const std::vector<Pos>& spots = state.between.spoiled;
            const bool spoiled = std::any_of(spots.begin(), spots.end(), [&](Pos s) { return Distance(s, q) < SpoiledReach; });
            return spoiled ? std::nullopt : worth ? worth(q) : std::optional<float>(0.0f);
        };
    }
    request.seed = uint32_t(1 + Roll(state, salt, Side::None, int(request.kind), except) * 1e6f);
    std::vector<Position> taken = Standing(state, except);
    auto found = FindPosition(ground, request, taken);
    if (!found && Other(request.kind) != request.kind)
    {
        request.kind = Other(request.kind);
        found = FindPosition(ground, request, taken);
    }
    return found;
}

// (the big ones: one a side, and longer to replace)
bool Single(PositionKind k)
{
    return k == PositionKind::CommandPost || k == PositionKind::MainCamp || k == PositionKind::Artillery ||
           k == PositionKind::VehiclePool;
}

// Men for a new one of the East's, from the garrisons nearest it that can
// spare them; (below 0) back to the nearest.
void EastMen(CampaignState& state, Pos at, int men)
{
    std::vector<Unit*> near;
    for (Unit& u : state.units)
    {
        if (u.side == Side::East && u.kind == UnitKind::Infantry && u.siteId >= 0 && u.strength > 0)
        {
            near.push_back(&u);
        }
    }
    std::sort(near.begin(), near.end(), [&](const Unit* a, const Unit* b) { return Distance(a->pos, at) < Distance(b->pos, at); });
    for (Unit* u : near)
    {
        const int n = men < 0 ? men : std::min(men, std::max(0, u->strength - std::max(4, u->startStrength / 2)));
        u->strength -= n;
        men -= n;
        if (!men)
        {
            break;
        }
    }
}

void Set(FieldPosition& p, const Position& at, int turn)
{
    p.kind = at.kind;
    p.pos = at.at;
    p.turn = at.turn;
    p.facing = at.facing;
    p.sinceTurn = turn;
    p.leaving = false;
    p.known = false;
}
} // namespace

int PositionMen(PositionKind kind)
{
    switch (kind)
    {
        case PositionKind::OverlookForest:
        case PositionKind::OverlookHill: return 5;
        case PositionKind::PatrolCamp: return 8;
        case PositionKind::HillOutpost:
        case PositionKind::WoodedHill: return 10;
        case PositionKind::CommandPost: return 16;
        case PositionKind::Artillery: return 14;
        case PositionKind::VehiclePool: return 8;
        case PositionKind::MainCamp: return 24;
        case PositionKind::Ambush:
        case PositionKind::MortarPit: return 6;
        case PositionKind::SupplyPoint:
        case PositionKind::AirDefence: return 8;
    }
    return 6;
}

int PositionCost(PositionKind kind)
{
    return (PositionMen(kind) + 3) / 4;
}

int PositionRequisition(PositionKind kind)
{
    return Single(kind) ? 25 : 10;
}

int PositionMen(const CampaignState& state, Side side, PositionKind kind)
{
    return int(PositionMen(kind) * (side == Side::East ? 1 + 0.5f * EastThreat(state) : 1) + 0.5f);
}

float EastThreat(const CampaignState& state)
{
    float threat = 0.175f * float(std::clamp(EnemyPosture(state), 0, 2));
    // his men lost and not made good
    int had = 0, has = 0;
    for (const Unit& u : state.units)
    {
        if (u.side == Side::East && u.kind == UnitKind::Infantry)
        {
            had += std::max(u.startStrength, u.strength);
            has += u.strength;
        }
    }
    threat += had ? 0.4f * float(had - has) / float(had) : 0;
    // our sites by his strategic ones: all of it within 1.5 km, none from 5 km
    float near = Far;
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::East && (s.features || s.kind == SiteKind::Capital))
        {
            near = std::min(near, NearestSite(state, s.pos, Side::West));
        }
    }
    threat += 0.2f * std::clamp((5000 - near) / 3500, 0.0f, 1.0f);
    // our attacks lately, and one being made ready
    threat += state.turn - state.westPressure <= 2 || state.turn - state.westProng.lastTurn <= 2 ? 0.15f : 0;
    threat += state.westProng.staging >= 0 || state.offensive.target >= 0 ? 0.1f : 0;
    // our patrols seen: on alert now, and by how often it was
    threat += state.eastAlertUntil >= state.turn ? 0.1f : 0;
    threat += 0.02f * float(std::min(state.lessons.reconSpotted, 5));
    return std::clamp(threat, 0.0f, 1.0f);
}

int PositionLimit(const CampaignState& state, Side side)
{
    int sites = 0, men = 0;
    for (const Site& s : state.sites)
    {
        sites += s.owner == side;
    }
    if (!sites || (side == Side::West && !state.landed))
    {
        return 0;
    }
    for (const Unit& u : state.units)
    {
        men += u.side == side ? u.strength : 0;
    }
    return side == Side::West ? std::clamp(1 + sites / 2 + state.manpower / 40 + state.requisition / 400, 1, 8)
                              : std::clamp(int((2 + sites / 2 + men / 40) * (0.5f + 0.9f * EastThreat(state))), 1, 16);
}

int LaunchersWanted(const CampaignState& state, const FieldPosition& p)
{
    const bool armour = p.side == Side::West ? state.armour.counterattacks > 0 || EnemyPosture(state) >= 1
                                             : state.lessons.armourSeen > 0 || EastThreat(state) >= 0.5f;
    if (!armour)
    {
        return 0;
    }
    switch (p.kind)
    {
        case PositionKind::MainCamp:
        case PositionKind::CommandPost: return 2;
        case PositionKind::PatrolCamp:
        case PositionKind::VehiclePool:
        case PositionKind::Artillery: // (no machine gun of its own to stand by)
        case PositionKind::MortarPit:
        case PositionKind::SupplyPoint:
        case PositionKind::AirDefence: return 0;
        default: return 1;
    }
}

int MortarsWanted(const CampaignState& state, const FieldPosition& p)
{
    const bool pressed = p.side == Side::West ? EnemyPosture(state) >= 1 : EastThreat(state) >= 0.35f;
    const bool has = OnHill(p.kind) || p.kind == PositionKind::CommandPost || p.kind == PositionKind::MainCamp;
    return pressed && has && NearestSite(state, p.pos, Foe(p.side)) <= MortarReach ? 1 : 0;
}

bool PositionAtFront(const CampaignState& state, const FieldPosition& p)
{
    return p.kind == PositionKind::PatrolCamp || p.kind == PositionKind::Ambush || NearestSite(state, p.pos, Foe(p.side)) < 3000;
}

std::vector<GarrisonMan> PositionGarrison(Side side, int men, int guns, int walls, bool armour)
{
    const bool west = side == Side::West;
    const KitMan rifle{west ? "SoldierWB" : "SoldierEB", "", false};
    const KitMan light{west ? "SoldierWMG" : "SoldierEMG", "", false};
    const KitMan medium{west ? "SoldierWMG" : "SoldierEMG", west ? "GR_M240" : "GR_PKM", false};
    const KitMan grenadier{west ? "SoldierWG" : "SoldierEG", "", false};
    const KitMan tank{west ? "SoldierWLAW" : "SoldierELAW", "", false};
    // (the Russian team: the RPG-29, beside the RPG-75 of the single man; the owner 12-13)
    const KitMan tankTeam{west ? "SoldierWAT" : "SoldierEAT", west ? "" : "GR_RPG29", !west};
    const KitMan medic{west ? "SoldierWMedic" : "SoldierEMedic", "", false};
    // those not on the guns, what matters most first
    std::vector<KitMan> mix{light, grenadier, tank};
    if (armour && men >= 5)
    {
        mix.insert(mix.begin() + 1, {tankTeam, tankTeam});
    }
    if (men >= 8)
    {
        mix.insert(mix.end(), {medium, medic, grenadier});
    }
    if (men >= 14)
    {
        mix.insert(mix.end(), {light, tank, grenadier});
    }
    std::vector<GarrisonMan> list;
    // (a small one keeps men for the sentries: not every gun manned)
    const int onGuns = std::min(guns, std::max(1, men / 2));
    const int left = men - onGuns;
    const int rounds = left >= 2 ? std::min(left / 2, men >= 14 ? 4 : 2) : 0;
    const int posts = std::min(walls, left - rounds);
    for (int i = 0; i < men; i++)
    {
        const int k = i - onGuns;
        GarrisonMan man;
        man.duty = k < 0 ? Duty::Gun : k < posts ? Duty::Post : k < posts + rounds ? Duty::Round : Duty::Inside;
        man.kit = k >= 0 && k < int(mix.size()) ? mix[k] : rifle;
        list.push_back(man);
    }
    return list;
}

Stance PositionStance(const CampaignState& state, const FieldPosition& p)
{
    const float his = NearestSite(state, p.pos, Foe(p.side));
    if (p.kind == PositionKind::PatrolCamp || p.kind == PositionKind::Ambush || his < 1500)
    {
        return Stance::Stealth;
    }
    if (his < 3000)
    {
        return Stance::Front;
    }
    const bool camp = p.kind == PositionKind::MainCamp || p.kind == PositionKind::VehiclePool;
    const bool quiet = state.turn - p.hitTurn > RestAfterAttack;
    return quiet && (p.side == Side::East || camp) ? Stance::Rest : Stance::Guard;
}

int OffDuty(Stance stance, Side side, int men, bool night)
{
    float part = 0;
    switch (stance)
    {
        case Stance::Rest: part = night ? 0.65f : 0.5f; break;
        case Stance::Guard: part = side == Side::East ? (night ? 0.4f : 0.2f) : (night ? 0.25f : 0.0f); break;
        case Stance::Front: part = night ? 0.25f : 0.0f; break;
        case Stance::Stealth: break;
    }
    // (nobody sits alone)
    const int off = int(float(men) * part);
    return off >= 2 ? off : 0;
}

void StandDown(std::vector<GarrisonMan>& list, int men)
{
    // (a pair on its round goes as a pair)
    const int rounds = int(std::count_if(list.begin(), list.end(), [](const GarrisonMan& m) { return m.duty == Duty::Round; }));
    int spare = std::max(0, rounds - 2) / 2 * 2;
    for (const Duty from : {Duty::Inside, Duty::Post, Duty::Round})
    {
        for (auto it = list.rbegin(); it != list.rend() && men > 0; ++it)
        {
            if (it->duty != from || (from == Duty::Round && spare <= 0))
            {
                continue;
            }
            it->duty = Duty::Rest;
            men--;
            spare -= from == Duty::Round ? 1 : 0;
        }
        men = from == Duty::Post ? men / 2 * 2 : men;
    }
}

FieldPosition* FindFieldPosition(CampaignState& state, int id)
{
    auto it = std::find_if(state.positions.begin(), state.positions.end(), [&](const FieldPosition& p) { return p.id == id; });
    return it == state.positions.end() ? nullptr : &*it;
}

void PositionHeld(CampaignState& state, int id, int men)
{
    if (FieldPosition* p = FindFieldPosition(state, id))
    {
        p->strength = std::max(1, men);
        p->hitTurn = state.turn;
        p->leaving = true;
        p->known = true;
    }
}

std::vector<std::string> PositionLost(CampaignState& state, int id, Side taker)
{
    FieldPosition* p = FindFieldPosition(state, id);
    if (!p)
    {
        return {};
    }
    const Side side = p->side;
    const PositionKind kind = p->kind;
    state.positionGaps.push_back({side, Family(kind), p->siteId, state.turn + PositionGapTurns});
    if (OnHill(kind) && taker == Foe(side))
    {
        p->side = taker;
        p->strength = PositionMen(kind) / 2;
        p->hitTurn = state.turn;
        p->sinceTurn = state.turn;
        p->leaving = false;
        p->known = true; // (he knows where his own was)
        p->ready = MovedReady;
        p->gain = 1 - MovedReady;
        return {};
    }
    if (side == Side::East)
    {
        state.between.spoiled.push_back(p->pos);
    }
    state.positions.erase(state.positions.begin() + (p - state.positions.data()));
    return PositionDisrupts(state, side, kind, true);
}

std::vector<std::string> PositionFought(CampaignState& state, int id, int lost, Side by)
{
    const FieldPosition* p = FindFieldPosition(state, id);
    if (!p || lost <= 0)
    {
        return {};
    }
    const int left = p->strength - lost;
    if (left <= p->strength / 4)
    {
        return PositionLost(state, id, by);
    }
    PositionHeld(state, id, left);
    return {};
}

std::vector<std::string> PositionTurn(CampaignState& state, const Ground& ground)
{
    std::vector<std::string> lines;
    if (state.positionsTurn == state.turn)
    {
        return lines;
    }
    const bool first = state.positionsTurn < 0;
    state.positionsTurn = state.turn;
    EraseIf(state.positionGaps, [&](const PositionGap& g) { return g.until + PositionGapKept <= state.turn; });
    auto tell = [&](const FieldPosition& p, const std::string& what)
    {
        if (p.side == Side::West)
        {
            lines.push_back("Papa Bear: our " + std::string(PositionName(p.kind)) + " " + what);
        }
    };
    // a turn more on setting up
    for (FieldPosition& p : state.positions)
    {
        if (p.ready < 1)
        {
            // (a supply point near: half as fast again)
            const bool supplied = p.kind != PositionKind::SupplyPoint &&
                                  PositionReady(state, p.side, PositionKind::SupplyPoint, p.pos, SupplyReach) >= 0.5f;
            const float more = p.gain * (supplied ? 1.5f : 1);
            p.ready = p.ready + more > 0.99f ? 1 : p.ready + more;
            if (p.ready >= 1)
            {
                tell(p, "at " + At(state, p) + " is fully set up.");
            }
        }
    }
    // the outposts follow the front: one it has left behind, or with a hill that
    // matters a good deal more near it, goes there
    for (FieldPosition& p : state.positions)
    {
        const bool stale = !StillWanted(state, p);
        // (a better one: not every turn, and only of one that is set up)
        if (!OnHill(p.kind) || p.leaving || (!stale && (p.ready < 1 || state.turn - p.sinceTurn < 2)))
        {
            continue;
        }
        const float now = HillWorth(state, p.side, p.pos).value_or(0.0f);
        const Pos from = p.pos;
        const Site* near = nullptr;
        for (const Site& s : state.sites) // (our site nearest the enemy, of those it could go to)
        {
            if (s.owner == p.side && Distance(s.pos, from) < OutpostFollows &&
                (!near || NearestSite(state, s.pos, Foe(p.side)) < NearestSite(state, near->pos, Foe(p.side))))
            {
                near = &s;
            }
        }
        if (!near)
        {
            continue;
        }
        PositionRequest r;
        r.kind = p.kind;
        r.near = stale ? near->pos : from;
        r.reach = OutpostMoveReach;
        for (const Site& s : state.sites)
        {
            if (IsTown(s))
            {
                r.towns.push_back(s.pos);
            }
        }
        r.worth = [&state, side = p.side, from, now, stale](Pos q) -> std::optional<float>
        {
            const auto worth = HillWorth(state, side, q);
            return Distance(q, from) > 600 && worth && *worth >= (stale ? 0.5f : now + 0.4f) ? worth : std::nullopt;
        };
        if (auto to = Find(state, ground, r, state.turn, p.id, p.side))
        {
            Set(p, *to, state.turn);
            p.siteId = near->id;
            p.ready = std::min(p.ready, MovedReady);
            p.gain = std::min(p.gain > 0 ? p.gain : 1.0f, 1 - MovedReady);
            tell(p, "has moved with the front: it is now at " + At(state, p) + " (" + ReadyText(p) + ").");
        }
    }
    // given up: the war has moved on
    EraseIf(state.positions,
                  [&](const FieldPosition& p)
                  {
                      const bool gone = !StillWanted(state, p);
                      if (gone)
                      {
                          tell(p, "at " + At(state, p) + " is given up: the front has moved.");
                          if (p.side == Side::East)
                          {
                              EastMen(state, p.pos, -PositionCost(p.kind));
                          }
                      }
                      return gone;
                  });
    std::vector<Wanted> wanted = WhatTheWarWants(state, Side::West);
    for (Wanted& w : WhatTheWarWants(state, Side::East))
    {
        wanted.push_back(std::move(w));
    }
    // those that held move on; patrol camps now and then without it
    std::vector<int> none;
    for (FieldPosition& p : state.positions)
    {
        if (p.kind == PositionKind::PatrolCamp && state.turn - p.sinceTurn >= PatrolCampTurns &&
            Roll(state, state.turn, p.side, 100, p.id) < 0.5f)
        {
            p.leaving = true;
        }
        if (!p.leaving)
        {
            p.strength = std::max(p.strength, std::min(PositionMen(state, p.side, p.kind), p.strength + 2));
            continue;
        }
        auto w = std::find_if(wanted.begin(), wanted.end(), [&](const Wanted& o)
                              { return o.side == p.side && o.siteId == p.siteId && Family(o.request.kind) == Family(p.kind); });
        const Pos from = p.pos;
        std::optional<Position> to;
        if (OnHill(p.kind))
        {
            PositionRequest r;
            r.kind = p.kind;
            r.near = from;
            r.reach = OutpostMoveReach;
            for (const Site& s : state.sites)
            {
                if (IsTown(s))
                {
                    r.towns.push_back(s.pos);
                }
            }
            r.worth = [&](Pos q) -> std::optional<float>
            {
                const auto worth = HillWorth(state, p.side, q);
                // (another hill, not the next square; and one that matters now)
                return Distance(q, from) > 600 && worth && *worth >= 0.5f ? worth : std::nullopt;
            };
            to = Find(state, ground, r, state.turn, p.id, p.side);
        }
        else if (w != wanted.end())
        {
            PositionRequest r = w->request;
            r.kind = p.kind;
            const auto worth = r.worth;
            const float away = Family(p.kind) == PositionKind::OverlookForest ? 200.f : 500.f;
            r.worth = [worth, from, away](Pos q) -> std::optional<float>
            { return Distance(q, from) < away ? std::nullopt : worth ? worth(q) : std::optional<float>(0.0f); };
            to = Find(state, ground, r, state.turn, p.id, p.side);
        }
        if (to)
        {
            const bool hit = p.hitTurn >= p.sinceTurn;
            Set(p, *to, state.turn);
            // (a turn at half; one not set up yet goes a turn back)
            p.gain = p.ready < 1 ? p.gain : 1 - MovedReady;
            p.ready = p.ready < 1 ? std::max(0.1f, p.ready - p.gain) : MovedReady;
            tell(p, std::string(hit ? "held, and has moved: it is now at " : "has moved on to ") + At(state, p) + " (" +
                        ReadyText(p) + ").");
            for (const std::string& line : PositionDisrupts(state, p.side, p.kind, false))
            {
                lines.push_back(line);
            }
        }
        else if (OnHill(p.kind)) // (it holds its hill)
        {
            p.leaving = false;
        }
        else
        {
            none.push_back(p.id);
        }
    }
    for (int id : none)
    {
        if (const FieldPosition* p = FindFieldPosition(state, id))
        {
            tell(*p, "at " + At(state, *p) + " is given up: the enemy knows it, and there is nowhere near for another.");
        }
        EraseIf(state.positions, [&](const FieldPosition& p) { return p.id == id; });
    }
    // new ones: at the start as likely as the war wants them, later a few at a
    // time
    struct Try
    {
        const Wanted* w;
        float order;
    };
    std::vector<Try> tries;
    for (const Wanted& w : wanted)
    {
        const PositionKind kind = Family(w.request.kind);
        const int there = int(std::count_if(state.positions.begin(), state.positions.end(), [&](const FieldPosition& p)
                                            { return p.side == w.side && p.siteId == w.siteId && Family(p.kind) == kind; }));
        const bool lately = std::any_of(state.positionGaps.begin(), state.positionGaps.end(), [&](const PositionGap& g)
                                        {
                                            return g.side == w.side && g.kind == kind && g.until > state.turn &&
                                                   (g.siteId == w.siteId || Single(kind));
                                        });
        // (one command post, one main camp, one battery a side)
        const bool single = Single(kind);
        const bool another = single && std::any_of(state.positions.begin(), state.positions.end(), [&](const FieldPosition& p)
                                                   { return p.side == w.side && p.kind == kind; });
        const float roll = Roll(state, state.turn, w.side, int(kind), w.siteId);
        const float pace = 0.4f + (w.side == Side::East ? 0.3f * EastThreat(state) : 0);
        const float chance = first ? w.chance : w.chance * pace;
        if (there < w.most && !lately && !another && roll < chance)
        {
            // (what the front cannot do without goes first)
            tries.push_back({&w, roll / chance * (kind == PositionKind::CommandPost ? 0.4f : kind == PositionKind::PatrolCamp ? 0.7f : kind > PositionKind::PatrolCamp ? 1.5f : 1)});
        }
    }
    std::stable_sort(tries.begin(), tries.end(), [](const Try& a, const Try& b) { return a.order < b.order; });
    for (const Try& t : tries)
    {
        const int have = int(std::count_if(state.positions.begin(), state.positions.end(),
                                           [&](const FieldPosition& p) { return p.side == t.w->side; }));
        if (have >= PositionLimit(state, t.w->side))
        {
            continue;
        }
        PositionRequest r = t.w->request;
        const bool west = t.w->side == Side::West;
        const int men = PositionCost(r.kind), requisition = PositionRequisition(r.kind);
        // (those there from the start cost nothing; not the last of our men)
        if (!first && west && (state.manpower < men + 20 || state.requisition < requisition))
        {
            continue;
        }
        if (Roll(state, state.turn, t.w->side, 50 + int(r.kind), t.w->siteId) < 0.4f)
        {
            r.kind = Other(r.kind);
        }
        if (auto at = Find(state, ground, r, state.turn * 64 + t.w->siteId, -1, t.w->side))
        {
            FieldPosition p;
            p.id = state.nextId++;
            p.side = t.w->side;
            p.siteId = t.w->siteId;
            const Site* site = state.FindSite(p.siteId);
            p.watch = site && site->owner != p.side;
            Set(p, *at, state.turn);
            p.strength = PositionMen(state, p.side, p.kind);
            // in the place of one destroyed: from a quarter up over some turns
            auto gap = std::find_if(state.positionGaps.begin(), state.positionGaps.end(), [&](const PositionGap& g)
                                    {
                                        return g.side == p.side && g.kind == Family(p.kind) &&
                                               (g.siteId == p.siteId || Single(p.kind));
                                    });
            if (gap != state.positionGaps.end())
            {
                p.ready = ReplacedReady;
                p.gain = (1 - ReplacedReady) / float(Single(p.kind) ? ReplacedTurnsBig : ReplacedTurns);
                state.positionGaps.erase(gap);
            }
            else if (!first)
            {
                p.ready = MovedReady;
                p.gain = 1 - MovedReady;
            }
            std::string cost;
            if (!first && west)
            {
                state.manpower -= men;
                state.requisition -= requisition;
                cost = " (" + ReadyText(p) + "; -" + std::to_string(men) + " manpower, -" + std::to_string(requisition) +
                       " requisition)";
            }
            else if (!first)
            {
                EastMen(state, p.pos, men);
            }
            state.positions.push_back(p);
            tell(p, "is set up at " + At(state, p) + cost + ".");
        }
    }
    // heavy weapons, one a position a turn
    int hisMen = 0, hisHeavy = 0;
    for (const Unit& u : state.units)
    {
        hisMen += u.side == Side::East ? u.strength : 0;
    }
    for (const FieldPosition& p : state.positions)
    {
        hisHeavy += p.side == Side::East ? p.launchers + p.mortars : 0;
    }
    for (FieldPosition& p : state.positions)
    {
        const bool west = p.side == Side::West;
        const bool launcher = p.launchers < LaunchersWanted(state, p), mortar = p.mortars < MortarsWanted(state, p);
        if (first || p.ready < 1 || (!launcher && !mortar) || Roll(state, state.turn, p.side, 200, p.id) >= 0.6f ||
            (west ? state.requisition < HeavyKeeps + HeavyCost : hisHeavy >= 1 + hisMen / 30))
        {
            continue;
        }
        (launcher ? p.launchers : p.mortars)++;
        if (west)
        {
            state.requisition -= HeavyCost;
            tell(p, "at " + At(state, p) + " has been given " + (launcher ? "a TOW" : "a mortar") + " (-" +
                        std::to_string(HeavyCost) + " requisition).");
        }
        else
        {
            hisHeavy++;
        }
    }
    return lines;
}

} // namespace Poseidon::Campaign
