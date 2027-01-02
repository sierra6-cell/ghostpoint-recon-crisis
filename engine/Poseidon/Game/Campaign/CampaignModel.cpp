#include <Poseidon/Game/Campaign/CampaignModel.hpp>
#include <Poseidon/Game/Campaign/BetweenTurns.hpp>
#include <Poseidon/Game/Campaign/MissionPlan.hpp>
#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/Unattended.hpp>
#include <Poseidon/Game/Campaign/PositionMissions.hpp>
#include <Poseidon/World/Terrain/Precipitation.hpp>

#include <algorithm>
#include <map>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>
#include <sstream>

namespace Poseidon::Campaign
{
namespace
{
// xorshift32 on the state's running value: the same seed gives the same war
uint32_t Next(CampaignState& s)
{
    uint32_t x = s.rng ? s.rng : 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s.rng = x;
    return x;
}

float Rand01(CampaignState& s)
{
    return (Next(s) >> 8) / float(1 << 24);
}

// lo..hi inclusive
int RandInt(CampaignState& s, int lo, int hi)
{
    return hi <= lo ? lo : lo + int(Next(s) % uint32_t(hi - lo + 1));
}

Unit& AddUnit(CampaignState& s, Side side, UnitKind kind, int strength, Pos pos, int siteId)
{
    Unit u;
    u.id = s.nextId++;
    u.side = side;
    u.kind = kind;
    u.strength = u.startStrength = strength;
    u.pos = u.route = pos;
    u.siteId = siteId;
    s.units.push_back(u);
    return s.units.back();
}

Pos Towards(Pos from, Pos to, float metres)
{
    const float d = Distance(from, to);
    if (d < 1)
    {
        return {from.x + metres, from.z};
    }
    return {from.x + (to.x - from.x) / d * metres, from.z + (to.z - from.z) / d * metres};
}

Pos Mid(Pos a, Pos b)
{
    return {(a.x + b.x) / 2, (a.z + b.z) / 2};
}

std::string Capitalised(std::string text)
{
    if (!text.empty())
    {
        text[0] = char(std::toupper(static_cast<unsigned char>(text[0])));
    }
    return text;
}

std::string RangeText(int low, int high)
{
    if (low == high)
    {
        return std::to_string(low);
    }
    return std::to_string(low) + "-" + std::to_string(high);
}

// the friendly site nearest to `p`, or null
const Site* NearestOwned(const CampaignState& s, Pos p, Side side)
{
    const Site* best = nullptr;
    float bestD = 0;
    for (const Site& site : s.sites)
    {
        if (site.owner != side)
        {
            continue;
        }
        const float d = Distance(site.pos, p);
        if (!best || d < bestD)
        {
            best = &site;
            bestD = d;
        }
    }
    return best;
}

const Site* Capital(const CampaignState& s)
{
    for (const Site& site : s.sites)
    {
        if (site.kind == SiteKind::Capital)
        {
            return &site;
        }
    }
    for (const Site& site : s.sites)
    {
        if (site.kind == SiteKind::City)
        {
            return &site;
        }
    }
    return s.sites.empty() ? nullptr : &s.sites.front();
}

void Finish(MissionOffer& o, float margin)
{
    o.centre = Mid(o.insertion, o.objective);
    o.boundary = Distance(o.insertion, o.objective) / 2 + margin;
    if (o.secondaryUnitId >= 0)
    {
        o.boundary = std::max(o.boundary, Distance(o.centre, o.secondary) + 300); // the secondary inside
    }
}

// (the owner 12-10: "really expand the patrol area": 350, 700 and 500 before)
constexpr float AssaultMargin = 600;
constexpr float ReconMargin = 1100;
constexpr float DefendMargin = 700;
constexpr int MaxAssaultEstimate = 12; // the player's team plus one AI squad
constexpr int PlayerTeam = 4;
constexpr float MaxReach = 3000;             // missions go at most this far from a base
constexpr int64_t PlanningMinutes = 120;     // orders, kit and moving up after the last mission
constexpr int64_t RestAfterRecon = 2 * 60;   // debriefing the team
constexpr float HourlyIntelDecay = 0.985f;   // about a sixth less sure every 12 hours
constexpr size_t MaxLandings = 5;
constexpr float MaxLandingCoast = 2000;       // a landing zone this close to the sea at most
constexpr float MinLandingFromCapital = 2500; // and this far from the capital at least
constexpr float MinLandingSpacing = 2000;     // landing zones this far apart at least
constexpr float Vicinity = 3000;              // "near" a landing zone, for its assessment
constexpr float MaxPatrolRoad = 3500;         // towns this close have a patrol on the road between
constexpr size_t MaxRoadPatrols = 10;
constexpr size_t MaxCheckpoints = 10;
constexpr int AlertPenalty = 25;              // requisition lost when a patrol warned the objective
constexpr int MaxPatrolStrength = 8;          // what commotion can build a patrol up to

// The point on the road from `a` to `b` nearest `p`.
Pos ClosestOnRoad(Pos a, Pos b, Pos p)
{
    const float dx = b.x - a.x, dz = b.z - a.z;
    const float length2 = dx * dx + dz * dz;
    const float t = length2 < 1 ? 0 : std::clamp(((p.x - a.x) * dx + (p.z - a.z) * dz) / length2, 0.f, 1.f);
    return {a.x + dx * t, a.z + dz * t};
}

constexpr float SecondaryReach = 500;   // a checkpoint this near the way in is on it
constexpr int SecondaryReward = 40;     // requisition for clearing it

// An assault's secondary objective: the checkpoint intel knows of nearest
// the way from the insertion to the objective (within 500 m of it, and
// 250 m or more short of the objective), the mission area grown to take
// it in.
void AddSecondary(const CampaignState& s, MissionOffer& o)
{
    float best = SecondaryReach;
    for (const Intel& i : s.intel)
    {
        const Unit* u = s.FindUnit(i.unitId);
        if (!u || (u->kind != UnitKind::Checkpoint && u->kind != UnitKind::DefenceLine) || u->strength <= 0 ||
            Distance(i.pos, o.objective) < 250)
        {
            continue;
        }
        const float d = Distance(ClosestOnRoad(o.insertion, o.objective, i.pos), i.pos);
        if (d < best)
        {
            best = d;
            o.secondaryUnitId = u->id;
            o.secondary = i.pos;
        }
    }
    if (o.secondaryUnitId >= 0)
    {
        Finish(o, AssaultMargin);
    }
}

std::string Km(float metres)
{
    char buf[16];
    snprintf(buf, sizeof buf, "%.1f km", metres / 1000);
    return buf;
}

// What speaks for and against each landing zone, from what the West knows:
// the way to the capital, the enemy round it (and so the fight for the base
// and the counterattack), and the small objectives to build up on.
void AssessLandings(const CampaignState& s, std::vector<MissionOffer>& offers, const Site* capital)
{
    const Pos capitalPos = capital ? capital->pos : Pos{};
    float nearest = 1e9f, farthest = 0;
    for (const MissionOffer& o : offers)
    {
        nearest = std::min(nearest, Distance(o.objective, capitalPos));
        farthest = std::max(farthest, Distance(o.objective, capitalPos));
    }
    for (MissionOffer& o : offers)
    {
        o.notes.clear();
        if (const Intel* own = s.FindIntel(o.targetUnitId))
        {
            o.notes.push_back(" The outpost at the LZ: about " + RangeText(own->low, own->high) + " (overflights).");
        }
        if (capital)
        {
            const float d = Distance(o.objective, capitalPos);
            if (offers.size() > 1 && d <= nearest + 1)
            {
                o.notes.push_back("+ The shortest way to " + capital->name + " (" + Km(d) +
                                  "): the quickest road to winning the war.");
            }
            else if (offers.size() > 1 && d >= farthest - 1)
            {
                o.notes.push_back("- The farthest from " + capital->name + " (" + Km(d) + "): a long way to go.");
            }
            else
            {
                o.notes.push_back("  " + Km(d) + " from " + capital->name + ".");
            }
        }
        int low = 0, high = 0;
        for (const Intel& i : s.intel)
        {
            if (i.unitId != o.targetUnitId && Distance(i.pos, o.objective) <= Vicinity)
            {
                low += i.low;
                high += i.high;
            }
        }
        if (high == 0)
        {
            o.notes.push_back("+ No enemy garrisons known within 3 km: room to build up before the fight comes to you.");
        }
        else if (low >= 15)
        {
            o.notes.push_back("- About " + RangeText(low, high) +
                              " enemy known within 3 km: a hard fight to hold the base, and a counterattack likely.");
        }
        else
        {
            o.notes.push_back("  About " + RangeText(low, high) + " enemy known within 3 km.");
        }
        int small = 0;
        for (const Site& site : s.sites)
        {
            if (site.id == o.siteId || site.owner == Side::West || Distance(site.pos, o.objective) > Vicinity)
            {
                continue;
            }
            const Unit* garrison = s.GarrisonOf(site.id);
            const Intel* known = garrison ? s.FindIntel(garrison->id) : nullptr;
            small += !known || known->high <= MaxAssaultEstimate;
        }
        if (small >= 3)
        {
            o.notes.push_back("+ " + std::to_string(small) +
                              " small objectives within 3 km to take or scout and build up requisition.");
        }
        else if (small == 0)
        {
            o.notes.push_back("- Nothing small within 3 km: the next fights are big ones.");
        }
        else
        {
            o.notes.push_back("  " + std::to_string(small) + " small objective" + (small > 1 ? "s" : "") +
                              " within 3 km.");
        }
    }
}

bool Leap(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

int DaysIn(int year, int month)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && Leap(year) ? 29 : days[month - 1];
}
} // namespace

void SetStartDate(CampaignState& state, int year, int month, int day)
{
    state.startYear = std::clamp(year, FirstStartYear, LastStartYear);
    state.startMonth = std::clamp(month, 1, 12);
    state.startDay = std::clamp(day, 1, DaysIn(state.startYear, state.startMonth));
}

DateTime ClockAt(const CampaignState& state, int64_t minutes)
{
    DateTime t;
    t.year = state.startYear;
    t.month = state.startMonth;
    t.day = state.startDay;
    int64_t days = minutes >= 0 ? minutes / 1440 : 0;
    const int64_t inDay = minutes >= 0 ? minutes % 1440 : 0;
    t.hour = int(inDay / 60);
    t.minute = int(inDay % 60);
    while (days > 0)
    {
        if (t.day < DaysIn(t.year, t.month))
        {
            t.day++;
        }
        else
        {
            t.day = 1;
            if (++t.month > 12)
            {
                t.month = 1;
                t.year++;
            }
        }
        days--;
    }
    return t;
}

std::string ClockText(const CampaignState& state, int64_t minutes)
{
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    const DateTime t = ClockAt(state, minutes);
    char buf[48];
    snprintf(buf, sizeof buf, "%d %s %d %02d:%02d", t.day, months[t.month - 1], t.year, t.hour, t.minute);
    return buf;
}

Weather WeatherAt(const CampaignState& state, int64_t minutes)
{
    constexpr float Tau = 6.2831853f;
    const double hours = double(minutes) / 60.0;
    // the campaign's own fronts: where in their cycle it starts
    const float p1 = float(state.seed % 1000) / 1000.f * Tau;
    const float p2 = float((state.seed / 1000) % 1000) / 1000.f * Tau;
    // a front every 60 hours or so, and smaller changes on top of it
    const float front = 0.5f + 0.5f * float(std::sin(Tau * hours / 60.0 + p1));
    const float ripple = float(std::sin(Tau * hours / 17.0 + p2));
    Weather w;
    w.overcast = std::clamp(0.1f + 0.82f * std::pow(front, 1.35f) + 0.12f * ripple, 0.f, 1.f);
    // rain under the thick of it, in bands some hours apart: now a shower, now a
    // downpour
    const float band = 0.5f + 0.5f * float(std::sin(Tau * hours / 7.3 + 3.0f * p1 + p2));
    w.rain = Poseidon::Precipitation::Most(w.overcast) * (0.45f + 0.55f * band);
    // mist at dawn after a clear night, and some under the rain
    const double hourOfDay = std::fmod(hours, 24.0);
    const float dawn = float(std::max(0.0, 1.0 - std::abs(hourOfDay - 5.5) / 2.5));
    w.fog = std::clamp(std::max(0.f, 0.45f - w.overcast) * 1.2f * dawn + 0.25f * w.rain, 0.f, 0.6f);
    return w;
}

std::string WeatherText(const Weather& weather)
{
    std::string text = weather.overcast < 0.3f   ? "clear"
                       : weather.overcast < 0.6f ? "partly cloudy"
                       : weather.rain >= 0.65f   ? "heavy rain"
                       : weather.rain > 0.35f    ? "rain"
                       : weather.rain > 0        ? "overcast, showers"
                                                 : "overcast";
    if (weather.fog >= 0.25f)
    {
        text += ", mist";
    }
    return text;
}

int FirstLight(const CampaignState& state, int64_t minutes)
{
    const DateTime t = ClockAt(state, minutes);
    int day = t.day;
    for (int m = 1; m < t.month; m++)
    {
        day += DaysIn(t.year, m);
    }
    // (04:30 all summer, towards 06:40 by the shortest day)
    const float winter = 0.5f - 0.5f * std::cos(6.2831853f * float(day - 172) / 365.0f);
    return 4 * 60 + 30 + std::max(0, int(140 * winter) - 10);
}

int64_t StartTime(MissionType type, int64_t ready, int firstLight)
{
    const int64_t day = ready / 1440 * 1440;
    const int64_t m = ready - day;
    if (type == MissionType::Defend || type == MissionType::Rescue || type == MissionType::Hunt ||
        type == MissionType::Intercept || type == MissionType::Saboteurs)
    {
        return ready; // the enemy does not wait (nor does a crew on the ground)
    }
    if (type == MissionType::Assault)
    {
        if (m >= 22 * 60)
        {
            return day + 1440 + firstLight;
        }
        if (m < firstLight)
        {
            return day + firstLight;
        }
        return ready;
    }
    if (m >= 6 * 60 && m < 19 * 60)
    {
        return day + 20 * 60 + 30;
    }
    return ready;
}

float WarRoll(CampaignState& state)
{
    return Rand01(state);
}

float Distance(Pos a, Pos b)
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

Echelon EchelonFor(int strength)
{
    if (strength <= 5)
    {
        return Echelon::Team;
    }
    if (strength <= 13)
    {
        return Echelon::Squad;
    }
    if (strength <= 45)
    {
        return Echelon::Platoon;
    }
    return Echelon::Company;
}

const Site* CampaignState::FindSite(int id) const
{
    for (const Site& s : sites)
    {
        if (s.id == id)
        {
            return &s;
        }
    }
    return nullptr;
}

Site* CampaignState::FindSite(int id)
{
    return const_cast<Site*>(static_cast<const CampaignState*>(this)->FindSite(id));
}

const Unit* CampaignState::FindUnit(int id) const
{
    for (const Unit& u : units)
    {
        if (u.id == id)
        {
            return &u;
        }
    }
    return nullptr;
}

Unit* CampaignState::FindUnit(int id)
{
    return const_cast<Unit*>(static_cast<const CampaignState*>(this)->FindUnit(id));
}

const Intel* CampaignState::FindIntel(int unitId) const
{
    for (const Intel& i : intel)
    {
        if (i.unitId == unitId)
        {
            return &i;
        }
    }
    return nullptr;
}

const Unit* CampaignState::GarrisonOf(int siteId) const
{
    for (const Unit& u : units)
    {
        if (u.siteId == siteId && u.strength > 0)
        {
            return &u;
        }
    }
    return nullptr;
}

CampaignState Generate(const std::string& world, const std::vector<SiteSeed>& seeds, uint32_t seed,
                       const std::vector<Pos>& crossroads)
{
    CampaignState s;
    s.world = world;
    s.seed = seed;
    s.rng = seed ? seed : 1;
    for (const SiteSeed& seedSite : seeds)
    {
        Site site;
        site.id = s.nextId++;
        site.name = seedSite.name;
        site.kind = seedSite.kind;
        site.pos = seedSite.pos;
        site.features = seedSite.features;
        s.sites.push_back(site);
    }
    const Site* capital = Capital(s);
    const Pos capitalPos = capital ? capital->pos : Pos{};

    // landing zones: up to five sites on the main island's coast (never an
    // islet: the war is on the main island), not the capital, spread round
    // the shore so the landing can be anywhere
    std::vector<const Site*> candidates;
    for (size_t k = 0; k < seeds.size() && k < s.sites.size(); k++)
    {
        const SiteSeed& seedSite = seeds[k];
        // (never at a strategic point: those are held in strength)
        if (seedSite.mainland && seedSite.coast <= MaxLandingCoast && seedSite.kind != SiteKind::Capital &&
            !seedSite.features && Distance(seedSite.pos, capitalPos) >= MinLandingFromCapital)
        {
            candidates.push_back(&s.sites[k]);
        }
    }
    std::vector<int> landing;
    // the first far from the capital, then each the farthest from those chosen
    while (landing.size() < MaxLandings && !candidates.empty())
    {
        const Site* best = nullptr;
        float bestScore = -1;
        for (const Site* site : candidates)
        {
            float score = Distance(site->pos, capitalPos);
            for (int id : landing)
            {
                score = std::min(score, Distance(s.FindSite(id)->pos, site->pos));
            }
            if (score > bestScore)
            {
                best = site;
                bestScore = score;
            }
        }
        if (!best || (!landing.empty() && bestScore < MinLandingSpacing))
        {
            break;
        }
        landing.push_back(best->id);
        candidates.erase(std::find(candidates.begin(), candidates.end(), best));
    }
    s.landingSites = landing;

    // the East's garrisons
    for (Site& site : s.sites)
    {
        const bool isLanding = std::find(landing.begin(), landing.end(), site.id) != landing.end();
        int strength = 0;
        switch (site.kind)
        {
            case SiteKind::Capital:
                strength = RandInt(s, 70, 90);
                break;
            case SiteKind::City:
                strength = RandInt(s, 25, 35);
                break;
            case SiteKind::Village:
            case SiteKind::Local:
                strength = Rand01(s) < (site.kind == SiteKind::Village ? 0.6f : 0.5f) ? RandInt(s, 6, 10) : 0;
                break;
            case SiteKind::Hill:
                strength = Rand01(s) < 0.35f ? RandInt(s, 3, 5) : 0;
                break;
        }
        if (isLanding)
        {
            strength = RandInt(s, 5, 8); // an outpost (about a squad) to clear on landing
        }
        // a strategic point is always held, and in strength
        if (site.features && !isLanding)
        {
            strength = std::max(strength, RandInt(s, 4, 6)) + GarrisonFor(site.features);
        }
        if (strength > 0)
        {
            site.owner = Side::East;
            const int siteId = site.id;
            const Pos pos = site.pos;
            AddUnit(s, Side::East, site.kind == SiteKind::Capital ? UnitKind::Headquarters : UnitKind::Infantry,
                    strength, pos, siteId);
        }
    }
    // patrols on the roads between the towns: from each town to each of its
    // two nearest neighbours within 3.5 km, every road once, at most 10
    std::vector<Pos> towns;
    for (const Site& site : s.sites)
    {
        if (site.kind != SiteKind::Hill)
        {
            towns.push_back(site.pos);
        }
    }
    std::vector<std::pair<size_t, size_t>> roads;
    for (size_t a = 0; a < towns.size(); a++)
    {
        std::vector<size_t> near;
        for (size_t b = 0; b < towns.size(); b++)
        {
            if (b != a && Distance(towns[a], towns[b]) <= MaxPatrolRoad)
            {
                near.push_back(b);
            }
        }
        std::sort(near.begin(), near.end(),
                  [&](size_t x, size_t y) { return Distance(towns[a], towns[x]) < Distance(towns[a], towns[y]); });
        for (size_t k = 0; k < near.size() && k < 2; k++)
        {
            const std::pair<size_t, size_t> road{std::min(a, near[k]), std::max(a, near[k])};
            if (std::find(roads.begin(), roads.end(), road) == roads.end())
            {
                roads.push_back(road);
            }
        }
    }
    // a random 10 of them
    for (size_t i = roads.size(); i > 1; i--)
    {
        std::swap(roads[i - 1], roads[Next(s) % i]);
    }
    for (size_t i = 0; i < roads.size() && i < MaxRoadPatrols; i++)
    {
        const Pos from = towns[roads[i].first], to = towns[roads[i].second];
        // its ends just out of each town
        Unit& patrol = AddUnit(s, Side::East, UnitKind::Patrol, RandInt(s, 3, 5), Towards(from, to, 200), -1);
        patrol.route = Towards(to, from, 200);
    }
    // checkpoints at crossroads out of the towns
    std::vector<Pos> checkpoints;
    for (const Pos& c : crossroads)
    {
        if (checkpoints.size() >= MaxCheckpoints)
        {
            break;
        }
        const bool inTown = std::any_of(s.sites.begin(), s.sites.end(),
                                        [&](const Site& site) { return Distance(site.pos, c) < 400; });
        const bool crowded =
            std::any_of(checkpoints.begin(), checkpoints.end(), [&](Pos other) { return Distance(other, c) < 800; });
        if (!inTown && !crowded)
        {
            checkpoints.push_back(c);
            AddUnit(s, Side::East, UnitKind::Checkpoint, RandInt(s, 3, 4), c, -1);
        }
    }

    // the player's team, not yet on the island
    s.playerUnitId = AddUnit(s, Side::West, UnitKind::Recon, PlayerTeam, {}, -1).id;

    // what the West knows before the invasion: the landing zones from
    // helicopter overflights, the capital and towns from earlier reporting
    // (fair estimates), and the village garrisons of a squad or more roughly
    for (const Unit& u : s.units)
    {
        if (u.side != Side::East || u.siteId < 0)
        {
            continue;
        }
        const Site* site = s.FindSite(u.siteId);
        const bool isLanding = std::find(landing.begin(), landing.end(), u.siteId) != landing.end();
        const bool major = site->kind == SiteKind::Capital || site->kind == SiteKind::City;
        if (!major && !isLanding && u.strength < 6)
        {
            continue;
        }
        Intel i;
        i.unitId = u.id;
        i.kind = u.kind;
        i.turn = 0;
        if (isLanding)
        {
            i.pos = u.pos;
            i.low = std::max(2, u.strength - 3);
            i.high = u.strength + 3;
            i.confidence = 0.5f;
        }
        else if (major)
        {
            i.pos = {u.pos.x + RandInt(s, -150, 150), u.pos.z + RandInt(s, -150, 150)};
            i.low = std::max(1, int(u.strength * 0.7f));
            i.high = int(std::ceil(u.strength * 1.3f));
            i.confidence = 0.45f;
        }
        else
        {
            i.pos = {u.pos.x + RandInt(s, -250, 250), u.pos.z + RandInt(s, -250, 250)};
            i.low = std::max(1, int(u.strength * 0.5f));
            i.high = int(std::ceil(u.strength * 1.5f));
            i.confidence = 0.3f;
        }
        s.intel.push_back(i);
    }
    for (Intel& i : s.intel)
    {
        i.seenAt = s.minutes;
    }
    s.log.push_back(ClockText(s, s.minutes) + ": the task force is ready to land on " + world + ".");
    EnsureRoster(s);
    return s;
}

namespace
{
std::string Bearing(Pos from, Pos to); // (below)
bool EastAirDefence(const CampaignState& state, Pos p); // (below)
} // namespace

std::vector<MissionOffer> Offers(const CampaignState& state)
{
    std::vector<MissionOffer> offers;
    int index = 0;
    const Site* capital = Capital(state);
    const Pos capitalPos = capital ? capital->pos : Pos{};

    if (!state.landed)
    {
        for (int id : state.landingSites)
        {
            const Site* site = state.FindSite(id);
            if (!site)
            {
                continue;
            }
            MissionOffer o;
            o.id = state.turn * 100 + index++;
            o.type = MissionType::Assault;
            o.landing = true;
            o.siteId = id;
            const Unit* garrison = state.GarrisonOf(id);
            o.targetUnitId = garrison ? garrison->id : -1;
            o.objective = site->pos;
            // dropped off on the side away from the capital
            // (out of the enemy's hearing of the Black Hawks: LandingClear)
            o.insertion = Towards(site->pos, capitalPos, -LandingStandoff);
            Finish(o, AssaultMargin);
            o.start = state.minutes;
            const Intel* known = garrison ? state.FindIntel(garrison->id) : nullptr;
            o.friendlySupport = std::max(4, SupportFor(known ? known->high : 6));
            o.title = "Land at " + site->name;
            o.brief = "Two Black Hawks put your team and " + SupportText(o.friendlySupport) + " down short of " +
                      site->name +
                      ". Clear the outpost there and hold it: it becomes the task force's base.";
            offers.push_back(o);
        }
        AssessLandings(state, offers, capital);
        return offers;
    }

    // The front: a mission goes out from our nearest base, and never past an
    // enemy-held site intel knows of on the way (that one comes first, so the
    // team does not leave the enemy at its back). Only when that leaves
    // nothing to do does it go further: the two nearest recons, past anything.
    struct Scored
    {
        MissionOffer offer;
        float distance;
    };
    std::vector<Scored> assaults, recons;
    for (int pass = 0; pass < 2 && assaults.empty() && recons.empty(); pass++)
    {
        const bool front = pass == 0;
        // assaults on known garrisons small enough for the team and one AI squad
        for (const Intel& i : state.intel)
        {
            const Unit* u = state.FindUnit(i.unitId);
            // (a garrison cut off from its supplies: a bigger one will do)
            // (on offer before a special team of ours went out this turn: still is)
            const bool kept = u && state.between.assaultsTurn == state.turn &&
                              std::find(state.between.assaults.begin(), state.between.assaults.end(), u->siteId) != state.between.assaults.end();
            if (!u || u->strength <= 0 || u->siteId < 0 || i.confidence < 0.2f ||
                (!kept && i.high > MaxAssaultEstimate + (u->morale < 1 ? 4 : 0)))
            {
                continue;
            }
            const Site* site = state.FindSite(u->siteId);
            const Site* from = site ? NearestOwned(state, site->pos, Side::West) : nullptr;
            if (!from)
            {
                continue;
            }
            MissionOffer o;
            o.type = MissionType::Assault;
            o.siteId = site->id;
            o.targetUnitId = u->id;
            o.objective = site->pos;
            const float d = Distance(from->pos, site->pos);
            // never past the enemy's line but through a gap wide enough
            const float gap = front ? FrontGap(state, from->pos, *site) : -1;
            if (!kept && (d > MaxReach || (front && gap >= 0 && gap < AttackGap)))
            {
                continue;
            }
            // (offered already, the gap since closed or never there: a plain assault)
            o.gap = kept && gap < AttackGap ? -1 : gap;
            o.roadIn = state.roads.empty() || RoadLinked(state, site->id, Side::West);
            o.insertion = Towards(site->pos, from->pos, std::min(600.f, d * 0.8f));
            // what intel calls for, as far as manpower allows
            // (with the defence lines intel knows of round it)
            int lines = 0;
            for (const Intel& known : state.intel)
            {
                const Unit* line = state.FindUnit(known.unitId);
                lines += line && line->kind == UnitKind::DefenceLine && line->guards == site->id && line->strength > 0
                             ? known.high
                             : 0;
            }
            o.supportWanted = SupportFor(i.high + lines);
            o.friendlySupport =
                std::min(o.supportWanted, std::max(0, state.manpower) / SupportTeamCost * FireTeam);
            // no road in, nor armour or helicopters to carry them: one fire team on foot
            if (!o.roadIn && SitesHeld(state) < ArmourSitesHeld && state.westAir <= 0)
            {
                o.friendlySupport = std::min(o.friendlySupport, FireTeam);
            }
            Finish(o, AssaultMargin);
            AddSecondary(state, o);
            o.title = "Assault " + site->name;
            o.brief = "Intel puts " + RangeText(i.low, i.high) + " enemy at " + site->name + ". Clear it and hold it." +
                      (o.friendlySupport ? " " + Capitalised(SupportText(o.friendlySupport)) + (o.friendlySupport > FireTeam ? " attack with you (" : " attacks with you (") +
                                               std::to_string(o.friendlySupport / FireTeam * SupportTeamCost) +
                                               " manpower)."
                                         : std::string()) +
                      (o.supportWanted > o.friendlySupport
                           ? " Intel calls for " + SupportText(o.supportWanted) + ": manpower allows " +
                                 (o.friendlySupport ? "only one." : "none.")
                                         : std::string()) +
                      (o.secondaryUnitId >= 0 ? " Secondary: the " + SecondaryName(state, o) + " on the way in." : std::string());
            if (o.gap >= 0)
            {
                o.title = "Attack through the gap: " + site->name;
                o.brief += " Through a gap of " + Km(o.gap) + " in their line: taking it cuts the roads behind their "
                           "forward garrisons, short of supplies and morale after.";
            }
            if (u->morale < 1)
            {
                o.brief += " Cut off from its supply roads: short of ammunition and morale.";
            }
            if (!o.roadIn)
            {
                o.brief += " No road in from our lines: tracked vehicles or a Black Hawk (more manpower), or on foot.";
            }
            assaults.push_back({o, d});
        }
        // recon of sites near our bases we know little about
        for (const Site& site : state.sites)
        {
            if (site.owner == Side::West)
            {
                continue;
            }
            const Site* from = NearestOwned(state, site.pos, Side::West);
            if (!from)
            {
                continue;
            }
            const float d = Distance(from->pos, site.pos);
            const Unit* garrison = state.GarrisonOf(site.id);
            const Intel* known = garrison ? state.FindIntel(garrison->id) : nullptr;
            const bool fresh = site.scoutedTurn >= 0 && state.turn - site.scoutedTurn < 3;
            const float gap = front ? FrontGap(state, from->pos, site) : -1;
            // (a patrol camp of ours near: further, and through a narrower gap)
            const float camp = PositionReady(state, Side::West, PositionKind::PatrolCamp, site.pos, CampReach);
            if (fresh || (known && known->confidence >= 0.6f) ||
                (front && (d > MaxReach * (1 + 0.3f * camp) || (gap >= 0 && gap < ReconGap * (1 - 0.4f * camp)))))
            {
                continue;
            }
            MissionOffer o;
            o.type = MissionType::Recon;
            o.siteId = site.id;
            o.targetUnitId = garrison ? garrison->id : -1;
            o.objective = site.pos;
            o.insertion = Towards(site.pos, from->pos, std::min(900.f, d * 0.8f));
            Finish(o, ReconMargin);
            o.title = "Recon " + site.name;
            o.gap = gap;
            o.brief = "Find out what holds " + site.name +
                      ". Avoid contact: see them, stay unseen, and come back to "
                      "the insertion point." +
                      (gap >= 0 ? " Through a gap of " + Km(gap) + " in their line." : std::string());
            recons.push_back({o, d});
        }
    }
    auto byDistance = [](const Scored& a, const Scored& b) { return a.distance < b.distance; };
    std::sort(assaults.begin(), assaults.end(), byDistance);
    std::sort(recons.begin(), recons.end(), byDistance);
    // a counterattack forming up: defending the site comes first
    // (a site of ours cut off out of reach: none; its own men hold it or not)
    // (several at once: his multi-prong attack, the resources shared between them)
    std::vector<int> hisProng;
    for (const Unit& u : state.units)
    {
        if (u.kind == UnitKind::Counterattack && u.strength > 0 && HisProngAttack(state, u.id))
        {
            hisProng.push_back(u.guards);
        }
    }
    const std::vector<std::pair<int, float>> hisShares = ProngShares(state, hisProng);
    for (const Unit& attackUnit : state.units)
    {
        const Unit* attack = &attackUnit;
        if (attack->kind != UnitKind::Counterattack || attack->strength <= 0 || OutOfReach(state, attack->guards))
        {
            continue;
        }
        if (const Site* site = state.FindSite(attack->guards))
        {
            MissionOffer o;
            o.type = MissionType::Defend;
            o.siteId = site->id;
            o.targetUnitId = attack->id;
            o.objective = site->pos;
            o.insertion = Towards(site->pos, attack->pos, -150); // the side away from them: time to take up positions
            for (const auto& [id, share] : hisShares)
            {
                if (id == site->id && hisShares.size() > 1)
                {
                    o.prong = 0;
                    o.allotManpower = int(float(std::max(0, state.manpower)) * share);
                    o.allotRequisition = int(float(std::max(0, state.requisition)) * share);
                }
            }
            const int manpower = o.allotManpower >= 0 ? o.allotManpower : state.manpower;
            const Intel* known = state.FindIntel(attack->id);
            const int high = known ? known->high : attack->strength;
            o.supportWanted = SupportFor(high);
            o.friendlySupport = std::min(o.supportWanted, std::max(0, manpower) / SupportTeamCost * FireTeam);
            Finish(o, DefendMargin);
            o.title = "Defend " + site->name;
            o.brief = "The enemy is forming up to retake " + site->name + ": intel puts " +
                      RangeText(known ? known->low : attack->strength, high) + " men " +
                      Km(Distance(site->pos, attack->pos)) + " " + Bearing(site->pos, attack->pos) +
                      " of it. Hold it." +
                      (o.friendlySupport ? " " + Capitalised(SupportText(o.friendlySupport)) + " holds with you (" +
                                               std::to_string(o.friendlySupport / FireTeam * SupportTeamCost) +
                                               " manpower)."
                                         : std::string()) +
                      (site->features ? " Strategic: " + FeatureText(site->features) + "." : std::string());
            if (o.prong == 0)
            {
                std::string others;
                for (const auto& [id, share] : hisShares)
                {
                    others += id != site->id && state.FindSite(id) ? (others.empty() ? "" : " and ") + state.FindSite(id)->name : "";
                }
                o.title += " (and " + others + ")";
                o.brief += " He is going at " + others + " at the same time: its men hold it as best they can. "
                           "Your share: " + std::to_string(o.allotManpower) + " manpower and " +
                           std::to_string(o.allotRequisition) + " requisition, by what each is worth; what you leave "
                           "unused goes to " + others + ".";
            }
            // what comes with them
            {
                int count[EnemyVehicleKinds] = {0, 0, 0, 0};
                for (EnemyVehicle v : CounterattackVehicles(state))
                {
                    count[int(v)]++;
                }
                std::string with;
                for (int k = EnemyVehicleKinds - 1; k >= 0; k--)
                {
                    if (count[k])
                    {
                        with += (with.empty() ? "" : " and ") + std::string(count[k] == 1 ? "a " : "two ") +
                                EnemyVehicleName(EnemyVehicle(k)) + (count[k] == 1 ? "" : "s");
                    }
                }
                const bool armour = count[1] + count[2] + count[3] > 0;
                o.brief += " Expect " + with + ".";
                if (armour && ArmourCautious(state))
                {
                    o.brief += " He has lost armour lately: it will hang back in sight of " + site->name +
                               ", out of our infantry's reach. Flank it with AT, or call in fire.";
                }
            }
            offers.push_back(o);
        }
    }
    // a crew down: ours to be rescued, theirs to be hunted, before anything else
    for (const Downed& d : state.downed)
    {
        if (d.crew <= 0)
        {
            continue;
        }
        MissionOffer o;
        o.type = d.side == Side::West ? MissionType::Rescue : MissionType::Hunt;
        o.downedId = d.id;
        o.objective = d.pos;
        const Site* from = NearestOwned(state, d.pos, Side::West);
        o.insertion = from ? Towards(d.pos, from->pos, std::min(800.f, Distance(d.pos, from->pos) * 0.8f))
                           : Towards(d.pos, {d.pos.x - 1, d.pos.z}, 800);
        Finish(o, o.type == MissionType::Rescue ? DefendMargin : ReconMargin);
        const std::string crew = std::to_string(d.crew) + (d.crew == 1 ? " man" : " men");
        if (o.type == MissionType::Rescue)
        {
            o.title = "CSAR: the " + d.aircraft + " crew";
            o.brief = "Our " + d.aircraft + " went down at " + GridText(d.pos) + " with " + crew +
                      " alive, and the enemy will be out looking for them. Get to them before it does, then bring "
                      "them back to the insertion point.";
        }
        else
        {
            o.title = "Hunt the " + d.aircraft + " crew";
            o.brief = "An enemy " + d.aircraft + " went down near " + GridText(d.pos) + ", " + crew +
                      " alive and making for their lines. Find them: take them alive if you can (they give up when "
                      "pinned down with none of theirs near), or kill them. One of ours overhead calls in where it "
                      "sees them.";
        }
        offers.push_back(o);
    }
    // our multi-prong attack, massed: one of its prongs for the player
    if (const CampaignState::ProngPlan& p = state.westProng; p.staging >= 0 && state.turn >= p.readyTurn)
    {
        const Site* staging = state.FindSite(p.staging);
        const std::vector<std::pair<int, float>> shares = ProngShares(state, p.targets);
        for (const auto& [id, share] : shares)
        {
            const Site* site = state.FindSite(id);
            const Unit* garrison = site ? state.GarrisonOf(id) : nullptr;
            if (!staging || !site || site->owner != Side::East)
            {
                continue;
            }
            MissionOffer o;
            o.type = MissionType::Assault;
            o.prong = 1;
            o.siteId = id;
            o.targetUnitId = garrison ? garrison->id : -1;
            o.objective = site->pos;
            o.insertion = Towards(site->pos, staging->pos, std::min(600.f, Distance(site->pos, staging->pos) * 0.8f));
            o.allotManpower = int(float(std::max(0, state.manpower)) * share);
            o.allotRequisition = int(float(std::max(0, state.requisition)) * share);
            const Intel* known = garrison ? state.FindIntel(garrison->id) : nullptr;
            o.supportWanted = SupportFor(known ? known->high : 8);
            o.friendlySupport = std::min(o.supportWanted, std::max(0, o.allotManpower) / SupportTeamCost * FireTeam);
            Finish(o, AssaultMargin);
            std::string others;
            for (const auto& [other, s2] : shares)
            {
                others += other != id && state.FindSite(other) ? (others.empty() ? "" : " and ") + state.FindSite(other)->name : "";
            }
            o.title = "Two-pronged attack: " + site->name + " (and " + others + ")";
            o.brief = "From " + staging->name + ", we go at " + site->name + " and " + others +
                      " at once. Lead this one; our force at " + others + " goes in with its share. Intel puts " +
                      (known ? RangeText(known->low, known->high) : std::string("an unknown number of")) + " enemy at " +
                      site->name + ". Your share: " + std::to_string(o.allotManpower) + " manpower and " +
                      std::to_string(o.allotRequisition) + " requisition, by what each is worth; what you leave unused "
                      "goes to " + others + ".";
            offers.push_back(o);
        }
    }
    // his HQ assets we know of: raid them
    for (const Asset& a : EnemyAssets(state))
    {
        const Site* site = state.FindSite(a.siteId);
        const Site* from = site ? NearestOwned(state, a.pos, Side::West) : nullptr;
        if (!site || !from || !EnemyAssetKnown(state, a))
        {
            continue;
        }
        const Unit* garrison = state.GarrisonOf(site->id);
        const Intel* known = garrison ? state.FindIntel(garrison->id) : nullptr;
        // (a moored one: the land beside it is where the team goes)
        const Pos at = a.kind == AssetKind::MissileShip ? state.shipBerth.shore
                       : a.kind == AssetKind::Submarine ? state.subBerth.shore
                                                        : a.pos;
        MissionOffer o;
        o.type = MissionType::Raid;
        o.siteId = site->id;
        o.raidAsset = a.id;
        o.targetUnitId = garrison ? garrison->id : -1;
        o.objective = at;
        const float d = Distance(from->pos, at);
        o.insertion = Towards(at, from->pos, std::min(900.f, d * 0.8f));
        Finish(o, ReconMargin);
        o.title = "Raid: " + std::string(EnemyAssetName(a.kind)) + " at " + site->name;
        o.brief = "Intel puts " + std::string(EnemyAssetName(a.kind)) + " at " + site->name + ", with " +
                  (known ? RangeText(known->low, known->high) : std::string("an unknown number of")) +
                  " enemy round it. Get in, destroy it, and get back to the insertion point: " +
                  (a.kind == AssetKind::CommandPost ? "his radio net goes down with it"
                   : a.kind == AssetKind::Scud      ? "no more Scuds on our base for a while"
                                                    : "his reinforcements come up slowly without it") +
                  ". The garrison stays: this is a raid, not an assault.";
        if (a.kind == AssetKind::Commander)
        {
            o.title = "Capture or kill General Guba at " + site->name;
            o.brief = "Our recon has General Guba, the enemy commander, at his HQ at " + site->name + ", with his "
                      "bodyguards and " +
                      (known ? RangeText(known->low, known->high) : std::string("an unknown number of")) +
                      " enemy round it. He will not stay long. Get in, take him alive if you can (once his guards are "
                      "down and you are on him, he gives up) or kill him, and get back to the insertion point. With "
                      "him gone the East's command is thrown into disarray for a while: a heavy blow.";
        }
        const std::string round = known ? RangeText(known->low, known->high) : std::string("an unknown number of");
        if (a.kind == AssetKind::MissileShip)
        {
            o.brief = "His missile ship is tied up by " + site->name + ", with " + round + " enemy ashore and sentries on "
                      "its deck. " +
                      (ShipLaunchersOut(state) >= ShipLaunchers
                           ? std::string("Its missile launchers are out of action for now, but he is repairing them. ")
                           : "While it is there our helicopters stay " + std::to_string(int(ShipAaReach(state) / 1000)) +
                                 " km away: no Black Hawk brings a team in and only the A-10 can support one. ") +
                      "Go aboard by the jetty and the gangway. One C4 charge on board cripples it and a second sinks "
                      "it, as an accurate artillery strike does. An anti-tank rocket or C4 on one of the missile "
                      "launchers along its sides knocks that one out for several missions. Or take the papers from its "
                      "deckhouse, which give away his garrisons near it but leave it afloat. Then get back to the "
                      "insertion point.";
        }
        if (a.kind == AssetKind::Submarine)
        {
            o.title = "Strike the submarine at " + site->name;
            o.brief = "Our recon found a submarine moored off " + site->name + ", with " + round + " enemy ashore. "
                      "C4 is no use on that hull: get to where you can see it, and call the battery's fire on it "
                      "from the map's radio (its grid is on your map). The fire missions are given for this, you do not "
                      "pay for them. An A-10 will do as well. Once it is sunk, get back to the insertion point.";
            o.strikeGranted = true;
            o.artillery = true;
        }
        offers.push_back(o);
    }
    // the field positions: ours he is coming for, his to raid or to find
    for (MissionOffer& o : PositionOffers(state))
    {
        offers.push_back(std::move(o));
    }
    // his saboteurs put down this turn: stop them
    for (const Intel& i : state.intel)
    {
        const Unit* u = state.FindUnit(i.unitId);
        const Site* from = u ? NearestOwned(state, i.pos, Side::West) : nullptr;
        if (!u || u->kind != UnitKind::Spetsnaz || u->strength <= 0 || i.turn < state.turn || !from)
        {
            continue;
        }
        MissionOffer o;
        o.type = MissionType::Saboteurs;
        o.targetUnitId = u->id;
        o.objective = i.pos;
        // from the site of ours nearest the drop, in a HMMWV; free to roam
        // round it and ours near it
        o.insertion = Towards(from->pos, i.pos, 60);
        o.centre = {(from->pos.x + i.pos.x) / 2, (from->pos.z + i.pos.z) / 2};
        o.boundary = std::max(1800.f, Distance(from->pos, i.pos) / 2 + 1200);
        o.title = "Saboteurs: enemy drop near " + GridText(i.pos);
        o.brief = "An enemy helicopter put men down near " + GridText(i.pos) + ", inside our lines: saboteurs, " +
                  RangeText(i.low, i.high) + " of them, Spetsnaz. What they are after is not known: it may be "
                  "anything of ours within reach. Find them and stop them: your team of 4 in a HMMWV" +
                  ", one of our helicopters patrolling the area and reporting where they may be" +
                  ". If they destroy what they came for, the mission fails and cannot be tried again.";
        // (in our rear: always a helicopter of ours up, the owner 12-10)
        o.airSupport = true;
        offers.push_back(o);
    }
    // his recon patrols seen this turn: intercept them
    for (const Intel& i : state.intel)
    {
        const Unit* u = state.FindUnit(i.unitId);
        if (!u || u->kind != UnitKind::Scout || u->strength <= 0 || i.turn < state.turn)
        {
            continue;
        }
        MissionOffer o;
        o.type = MissionType::Intercept;
        o.targetUnitId = u->id;
        o.objective = i.pos;
        const Site* from = NearestOwned(state, i.pos, Side::West);
        o.insertion = from ? Towards(i.pos, from->pos, std::min(800.f, Distance(i.pos, from->pos) * 0.8f))
                           : Towards(i.pos, {i.pos.x - 1, i.pos.z}, 800);
        Finish(o, ReconMargin + 300);
        const Site* target = u->guards >= 0 ? state.FindSite(u->guards) : nullptr;
        o.title = IsSpetsnazScout(*u) ? "Intercept: Spetsnaz recon team" : "Intercept: enemy recon patrol";
        o.brief = "An enemy recon patrol of " + RangeText(i.low, i.high) + " was seen near " + GridText(i.pos) +
                  (target ? ", making for " + target->name : std::string(", on its way back to its lines")) +
                  ". Catch it before it gets back across its lines with what it has seen: a Black Hawk overhead "
                  "calls in where it is. Taken alive, its men talk; if it gets away, the mission fails and cannot "
                  "be tried again.";
        offers.push_back(o);
    }
    // the commander's offensive: a recon of each of its objectives first,
    // then the offensive itself
    if (state.offensive.target >= 0)
    {
        const std::vector<int> needed = OffensiveReconsNeeded(state);
        const Site* target = state.FindSite(state.offensive.target);
        for (int id : needed)
        {
            const Site* site = state.FindSite(id);
            const Site* from = site ? NearestOwned(state, site->pos, Side::West) : nullptr;
            if (!site || !from)
            {
                continue;
            }
            const Unit* garrison = state.GarrisonOf(id);
            MissionOffer o;
            o.type = MissionType::Recon;
            o.siteId = id;
            o.targetUnitId = garrison ? garrison->id : -1;
            o.objective = site->pos;
            o.insertion = Towards(site->pos, from->pos, std::min(900.f, Distance(from->pos, site->pos) * 0.8f));
            Finish(o, ReconMargin);
            o.title = "Recon " + site->name + " (offensive)";
            o.brief = "Papa Bear's offensive on " + (target ? target->name : std::string("the enemy")) +
                      " goes through " + site->name + ": find out what holds it. Avoid contact: see them, stay "
                      "unseen, and come back to the insertion point.";
            offers.push_back(o);
            recons.erase(std::remove_if(recons.begin(), recons.end(),
                                        [&](const Scored& s) { return s.offer.siteId == id; }),
                         recons.end());
        }
        const Site* first = state.offensive.stages.empty() ? nullptr : state.FindSite(state.offensive.stages.front());
        const Site* from = first ? NearestOwned(state, first->pos, Side::West) : nullptr;
        if (needed.empty() && target && first && from)
        {
            MissionOffer o;
            o.type = MissionType::Assault;
            o.siteId = first->id;
            const Unit* garrison = state.GarrisonOf(first->id);
            o.targetUnitId = garrison ? garrison->id : -1;
            o.objective = first->pos;
            o.insertion = Towards(first->pos, from->pos, std::min(600.f, Distance(from->pos, first->pos) * 0.8f));
            std::string names;
            int high = 0;
            for (size_t k = 0; k < state.offensive.stages.size(); k++)
            {
                const int id = state.offensive.stages[k];
                const Site* s = state.FindSite(id);
                const Unit* g = state.GarrisonOf(id);
                const Intel* known = g ? state.FindIntel(g->id) : nullptr;
                o.stages.push_back(id);
                o.stageFeatures.push_back(s ? s->features : 0);
                o.stageUnits.push_back(g ? g->id : -1);
                names += (k == 0 ? "" : ", then ") + (s ? s->name : std::string("?"));
                high = std::max(high, known ? known->high : 8);
            }
            o.reserveUnitId = state.offensive.reserveId;
            o.roadIn = state.roads.empty() || RoadLinked(state, first->id, Side::West);
            // the area round the way in and every objective
            o.centre = {(o.insertion.x + target->pos.x) / 2, (o.insertion.z + target->pos.z) / 2};
            o.boundary = Distance(o.centre, o.insertion) + AssaultMargin;
            for (int id : o.stages)
            {
                o.boundary = std::max(o.boundary, Distance(o.centre, state.FindSite(id)->pos) + AssaultMargin);
            }
            o.supportWanted = OffensiveSupport;
            o.friendlySupport = std::min(OffensiveSupport, std::max(0, state.manpower) / SupportTeamCost * FireTeam);
            o.title = "Offensive: " + target->name;
            o.brief = "Papa Bear's offensive: take " + names + ", in that order. " +
                      Capitalised(SupportText(o.friendlySupport)) + (o.friendlySupport > FireTeam ? " attack with you (" : " attacks with you (") +
                      std::to_string(o.friendlySupport / FireTeam * SupportTeamCost) +
                      " manpower), flanking each objective in turn. The enemy holds a reserve behind " + target->name +
                      ": the slower we are, the more of it we meet. With half the force down, hold what is taken. "
                      "Each objective not taken costs rank, requisition and manpower.";
            offers.push_back(o);
        }
    }
    for (size_t i = 0, n = 0; i < assaults.size() && n < 3; i++)
    {
        // (one of our multi-prong attack's: on offer as that)
        const int id = assaults[i].offer.siteId;
        if (std::any_of(offers.begin(), offers.end(), [&](const MissionOffer& o) { return o.prong == 1 && o.siteId == id; }))
        {
            continue;
        }
        offers.push_back(assaults[i].offer);
        n++;
    }
    // recon within reach (past the front: the two nearest, so the war never
    // stalls)
    for (size_t i = 0; i < recons.size() && i < 3 && (i < 2 || recons[i].distance <= MaxReach); i++)
    {
        offers.push_back(recons[i].offer);
    }
    // what the special teams can do first, and a fire team of ours out after the saboteurs
    SpecialOffers(state, offers);
    for (MissionOffer& o : offers)
    {
        if (TeamAway(state) && o.friendlySupport > FireTeam)
        {
            o.friendlySupport = FireTeam;
            o.brief += " " + FireTeamCallsign(HuntTeam) + " is out after the saboteurs: only " + FireTeamCallsign(0) + " is there to go.";
        }
        if (o.siteFeatures == 0 && o.targetUnitId >= 0 && o.type == MissionType::Assault && Shaken(state, o.targetUnitId))
        {
            o.brief += " The garrison is shaken: it will break sooner.";
        }
        o.id = state.turn * 100 + index++;
        o.start = StartTime(o.type, state.minutes + PlanningMinutes, FirstLight(state, state.minutes));
        // what the objective is worth, and what a man lost costs
        const Site* site = state.FindSite(o.siteId);
        o.siteFeatures = site ? site->features : 0;
        o.lossCost = HeldFeature(state, FeatureHospital) ? HospitalLossCost : SupportLossCost;
        // the M2 team: once 2 sites are held, for an assault, when manpower
        // allows it on top of the fire teams
        // (a multi-prong attack's location: its share only)
        const int manpower = o.allotManpower >= 0 ? o.allotManpower : state.manpower;
        const int requisition = o.allotRequisition >= 0 ? o.allotRequisition : state.requisition;
        o.m2Available = (o.type == MissionType::Assault || o.type == MissionType::Defend) && !o.landing && SitesHeld(state) >= M2TeamSites &&
                        state.rank >= DeltaRank &&
                        manpower >= std::max(0, o.friendlySupport / FireTeam - 1) * SupportTeamCost + M2TeamCost;
        // (all the manpower allotted to the fire teams, a multi-prong attack's or
        // an offensive's: Delta goes in place of one of them, the owner 12-07)
        o.m2DropsTeam = o.m2Available && manpower < o.friendlySupport / FireTeam * SupportTeamCost + M2TeamCost;
        // the air war: a Cobra of ours to go with it (the player's choice); a
        // Hind of theirs to a strategic site (always once they are on guard,
        // else half the time), or out hunting our downed crew (half the time)
        o.airAvailable = (o.type == MissionType::Assault || o.type == MissionType::Defend ||
                          o.type == MissionType::Rescue) &&
                         !o.landing && state.westAir > 0 && !ShipKeepsHelicoptersOut(state, o) &&
                         manpower >= o.friendlySupport / FireTeam * SupportTeamCost + AirSupportCost;
        o.airSupport = o.type == MissionType::Saboteurs ? o.airSupport
                       : (o.type == MissionType::Hunt || o.type == MissionType::Intercept) && state.westAir > 0 && // (the spotter)
                             !ShipKeepsHelicoptersOut(state, o);
        o.casAvailable = CasAvailableFor(state, o);
        // the battery: a Sergeant's, the objective in its range, requisition for it
        {
            const std::optional<Pos> battery = BatteryAt(state);
            o.artilleryAvailable = !o.landing && !o.strikeGranted && state.rank >= ArtilleryRank && battery &&
                                   Distance(*battery, o.objective) <= ArtilleryRange &&
                                   requisition >= ArtilleryCost;
        }
        const uint32_t roll = (state.seed ^ uint32_t(o.siteId + 7) * 2654435761u ^ uint32_t(state.turn) * 40503u) >> 9;
        o.enemyAir = state.eastAir > 0 &&
                     ((o.type == MissionType::Assault && !o.landing && o.siteFeatures &&
                       (EnemyPosture(state) >= 2 || roll % 2 == 0)) ||
                      (o.type == MissionType::Rescue && roll % 2 == 0));
        if (o.enemyAir)
        {
            o.brief += " Expect an enemy helicopter.";
        }
        // his radar BRM-1K in the area, up (the owner 12-08): there with its guards;
        // reported, an assault takes it as a secondary objective
        if (o.type == MissionType::Recon || o.type == MissionType::Assault || o.type == MissionType::Raid)
        {
            for (const Radar& r : state.radars)
            {
                // (or within 2 km of the objective: the area stretched to take
                // it in, so the team can run into it; the owner 12-10)
                if (o.radarId < 0 && RadarActive(state, r) &&
                    (Distance(o.centre, r.pos) < o.boundary - 100 || Distance(o.objective, r.pos) < RadarNearObjective))
                {
                    o.boundary = std::max(o.boundary, Distance(o.centre, r.pos) + 400);
                    o.radarId = r.id;
                    o.radarReported = r.reported;
                    if (r.reported)
                    {
                        o.brief += o.type == MissionType::Assault
                                       ? " Secondary: capture the radar BRM-1K reported at grid " + GridText8(r.pos) +
                                             " once its guards are down (or destroy it)."
                                       : " The radar BRM-1K reported at grid " + GridText8(r.pos) + " is in the area.";
                    }
                }
            }
        }
        if (o.siteFeatures && o.type == MissionType::Assault)
        {
            o.brief += " Strategic: " + FeatureText(o.siteFeatures) + " (" + std::to_string(SiteValue(o.siteFeatures)) +
                       " requisition, " + std::to_string(SiteManpower(o.siteFeatures)) + " manpower).";
        }
    }
    // the urgent ones: what becomes of them without the player
    for (const Unattended& u : PlanUnattended(state, nullptr))
    {
        for (MissionOffer& o : offers)
        {
            const bool crew = o.type == MissionType::Rescue || o.type == MissionType::Hunt;
            if (!o.special && o.type == u.type && (crew ? o.downedId : o.targetUnitId) == u.id)
            {
                o.withoutYou = u.chance;
                o.brief += UnattendedText(u);
            }
        }
    }
    return offers;
}

int AddFeatures(CampaignState& state, const std::vector<SiteSeed>& seeds)
{
    int changed = 0;
    for (const SiteSeed& seed : seeds)
    {
        if (!seed.features)
        {
            continue;
        }
        Site* site = nullptr;
        for (Site& s : state.sites)
        {
            site = s.name == seed.name ? &s : site;
        }
        if (site)
        {
            const uint32_t added = seed.features & ~site->features;
            if (!added)
            {
                continue;
            }
            site->features |= added;
            // an East-held one is held more strongly now
            for (Unit& u : state.units)
            {
                if (u.side == Side::East && u.siteId == site->id && u.strength > 0)
                {
                    u.strength += GarrisonFor(added);
                    break;
                }
            }
            changed++;
            continue;
        }
        Site s;
        s.id = state.nextId++;
        s.name = seed.name;
        s.kind = seed.kind;
        s.pos = seed.pos;
        s.features = seed.features;
        s.owner = Side::East;
        state.sites.push_back(s);
        AddUnit(state, Side::East, UnitKind::Infantry, RandInt(state, 4, 6) + GarrisonFor(seed.features), s.pos, s.id);
        changed++;
    }
    return changed;
}

std::string SecondaryName(const CampaignState& state, const MissionOffer& offer)
{
    const Unit* u = state.FindUnit(offer.secondaryUnitId);
    return u && u->kind == UnitKind::DefenceLine ? "defence line" : "checkpoint";
}

int SitesTaken(const CampaignState& state)
{
    // the sites held now that were taken since the landing (the base is the first)
    return std::max(0, SitesHeld(state) - (state.landed ? 1 : 0));
}

int EnemyPosture(const CampaignState& state)
{
    const int taken = std::max(SitesTaken(state), state.mostTaken);
    return taken >= 4 ? 2 : taken >= 2 ? 1 : 0;
}

bool DefenceAlert(const CampaignState& state, Pos at, int64_t now)
{
    // (what a crew of theirs saw, or one of ours told them, puts all of them on alert)
    return (state.lastFightAt >= 0 && now - state.lastFightAt < 24 * 60 && Distance(state.lastFight, at) <= Vicinity) ||
           state.turn < state.eastAlertUntil ||
           // (shelled, or a special team of ours seen near it)
           Alarmed(state, at) ||
           // (an overlook of his by the town saw it coming)
           OverlookWarns(state, Side::East, at);
}

namespace
{
const char* const Surnames[] = {
    "Miller", "Garcia", "Johnson", "Walker", "Hayes", "Ortiz", "Brooks", "Turner", "Reyes", "Coleman",
    "Price", "Sanders", "Kowalski", "Murphy", "Bennett", "Russo", "Ward", "Foster", "Nguyen", "Barnes",
    "Fischer", "Diaz", "Holt", "Grady", "Lawson", "Pierce", "Doyle", "Sullivan", "Morales", "Webb",
    "Carver", "Duncan", "Ellis", "Flynn", "Gibbs", "Hughes", "Jensen", "Keller", "Lucero", "Mason",
    "Novak", "Owens", "Patel", "Quinn", "Romero", "Shaw", "Tate", "Vargas", "Wolfe", "Young",
};
const char Initials[] = "ABCDEFGHJKLMNPRSTW";

// A name no soldier of the roster has ("J. Miller").
std::string NewSoldierName(CampaignState& s)
{
    for (int tries = 0; tries < 200; tries++)
    {
        const std::string name = std::string(1, Initials[RandInt(s, 0, int(sizeof(Initials)) - 2)]) + ". " +
                                 Surnames[RandInt(s, 0, int(std::size(Surnames)) - 1)];
        bool taken = false;
        for (const RosterEntry& r : s.roster)
        {
            taken = taken || r.name == name;
        }
        if (!taken)
        {
            return name;
        }
    }
    return "J. Doe";
}

int NewSoldierId(const CampaignState& s)
{
    int id = 1;
    for (const RosterEntry& r : s.roster)
    {
        id = std::max(id, r.id + 1);
    }
    return id;
}
} // namespace

int SoldierId(const CampaignState& state)
{
    return NewSoldierId(state);
}

std::string SoldierName(CampaignState& state)
{
    return NewSoldierName(state);
}

float SoldierSkill(int missions)
{
    return std::min(0.85f, 0.55f + 0.05f * std::max(0, missions));
}

float SoldierExperience(int missions)
{
    return std::clamp(missions / 6.0f, 0.0f, 1.0f);
}

int RecruitCost(const std::string& kit)
{
    return kit == "Sniper" ? 120 : kit == "Rifleman" ? 60 : 80;
}

std::string CannotRecruit(const CampaignState& state, const std::string& kit)
{
    if (!KitAllowed(state, kit))
    {
        return "the class is not unlocked";
    }
    if (state.requisition < RecruitCost(kit))
    {
        return "needs " + std::to_string(RecruitCost(kit)) + " requisition";
    }
    return "";
}

bool Recruit(CampaignState& state, const std::string& kit)
{
    if (!CannotRecruit(state, kit).empty())
    {
        return false;
    }
    state.requisition -= RecruitCost(kit);
    RosterEntry r;
    r.id = NewSoldierId(state);
    r.kit = kit;
    r.name = NewSoldierName(state);
    state.roster.push_back(r);
    state.log.push_back(ClockText(state, state.minutes) + ": recruited " + r.name + " (" + kit + ", -" +
                        std::to_string(RecruitCost(kit)) + ").");
    return true;
}

int TeamCount(const CampaignState& state)
{
    int n = 0;
    for (const RosterEntry& r : state.roster)
    {
        n += r.team > 0 ? 1 : 0;
    }
    return n;
}

bool AssignTeam(CampaignState& state, int id, int team)
{
    for (RosterEntry& r : state.roster)
    {
        if (r.id != id)
        {
            continue;
        }
        team = std::clamp(team, 0, MaxFireTeams);
        if ((r.leader && team == 0) || (team > 0 && InHospital(state, id)))
        {
            return false;
        }
        if (r.team == 0 && team > 0 && TeamCount(state) >= MaxTeam(state.rank))
        {
            return false;
        }
        r.team = team;
        return true;
    }
    return false;
}

void EnsureRoster(CampaignState& state)
{
    bool named = false;
    for (const RosterEntry& r : state.roster)
    {
        named = named || !r.name.empty();
    }
    if (named)
    {
        return;
    }
    // the stock team's classes: two riflemen, a gunner, demolitions
    static const char* const kits[] = {"Rifleman", "Rifleman", "Support", "Specialist"};
    for (size_t i = state.roster.size(); i < std::size(kits); i++)
    {
        RosterEntry r;
        r.id = NewSoldierId(state);
        r.kit = kits[i];
        state.roster.push_back(r);
    }
    for (size_t i = 0; i < state.roster.size(); i++)
    {
        RosterEntry& r = state.roster[i];
        r.name = NewSoldierName(state);
        r.team = 1;
        r.leader = i == 0;
        if (r.kit.empty())
        {
            r.kit = "Rifleman";
        }
    }
    static const char* const reserves[] = {"Rifleman", "Support", "Medic", "Engineer"};
    for (int i = 0; i < StartReserves; i++)
    {
        RosterEntry r;
        r.id = NewSoldierId(state);
        r.kit = reserves[i % int(std::size(reserves))];
        r.name = NewSoldierName(state);
        state.roster.push_back(r);
    }
}

const char* RankName(int rank)
{
    static const char* names[] = {"Private First Class", "Specialist", "Corporal", "Sergeant",
                                  "Sergeant First Class", "Master Sergeant"};
    return names[std::clamp(rank, 0, RankCount - 1)];
}

const char* RankAbbrev(int rank)
{
    static const char* names[] = {"PFC", "SPC", "Cpl.", "Sgt.", "SFC", "MSG"};
    return names[std::clamp(rank, 0, RankCount - 1)];
}

int RankThreshold(int rank)
{
    static const int points[] = {60, 100, 150, 200, 260, 0};
    return points[std::clamp(rank, 0, RankCount - 1)];
}

int MaxTeam(int rank)
{
    return rank <= 0 ? 4 : rank == 1 ? 6 : 8;
}

std::string RankPerks(int rank)
{
    switch (rank)
    {
        case 1:
            return "You may lead a team of up to 6 men, and call in Delta, the support team (the M2 now; a mortar, "
                   "a TOW and Stingers to come).";
        case 2:
            return "You may lead a team of up to 8 men.";
        case 3:
            return "You may call in off-map support: artillery, close air support and point strikes (to come).";
        case 4:
            return "You may give orders to the other squads with you, Bravo and Charlie, and choose their teams' "
                   "kit (to come).";
        case 5:
            return "You may attach a vehicle to Bravo or Charlie: an armed jeep, an M113, an M2A2 or an M1A1 (to "
                   "come).";
        default:
            return "";
    }
}

void RankPointsFor(const MissionOffer& offer, const MissionResult& result, int& earned, int& lost)
{
    earned = 0;
    lost = 0;
    if (IsOffensive(offer))
    {
        const int n = int(offer.stages.size()), taken = std::clamp(result.stagesTaken, 0, n);
        earned += RankAssault * taken + (taken == n ? OffensiveBonus : 0);
        lost += OffensiveFailRank * (n - taken);
    }
    else if (result.objectiveDone)
    {
        earned += offer.type == MissionType::Assault  ? RankAssault
                  : offer.type == MissionType::Defend ? RankDefend
                  : offer.type == MissionType::Rescue ? RankRescue
                  : offer.type == MissionType::Hunt || offer.type == MissionType::Intercept ||
                            offer.type == MissionType::Saboteurs
                        ? RankHunt
                                                      : RankRecon;
    }
    if (offer.type == MissionType::Recon)
    {
        int right = 0;
        for (const ReportLine& line : result.report)
        {
            right += line.right ? 1 : 0;
        }
        earned += RankPerReportLine * std::min(right, ReportPaidLines);
        lost += result.alerted ? RankSeenOnRecon : 0;
    }
    lost += RankPerManLost * std::max(0, result.friendlyLost);
    lost += RankPerOtherLost * (std::max(0, result.supportLost) + std::max(0, result.m2Lost));
}

int AirCap(const CampaignState& state, Side side)
{
    bool airfield = false;
    for (const Site& site : state.sites)
    {
        airfield = airfield || (site.owner == side && (site.features & FeatureAirfield));
    }
    return (side == Side::West ? WestAirStart : EastAirStart) + (airfield ? AirfieldAircraft : 0);
}

const Downed* FindDowned(const CampaignState& state, int id)
{
    for (const Downed& d : state.downed)
    {
        if (d.id == id)
        {
            return &d;
        }
    }
    return nullptr;
}

bool HeldFeature(const CampaignState& state, uint32_t feature)
{
    return std::any_of(state.sites.begin(), state.sites.end(),
                       [&](const Site& s) { return s.owner == Side::West && (s.features & feature); });
}

std::string FeatureText(uint32_t features)
{
    static const std::pair<uint32_t, const char*> names[] = {
        {FeatureAirfield, "airfield"}, {FeatureMilitaryBase, "military base"}, {FeaturePort, "port"},
        {FeatureFuel, "fuel station"}, {FeatureHospital, "hospital"},           {FeatureHighGround, "high ground"},
    };
    std::string text;
    for (const auto& [flag, name] : names)
    {
        if (features & flag)
        {
            text += (text.empty() ? "" : ", ") + std::string(name);
        }
    }
    return text;
}

int SiteValue(uint32_t features)
{
    int value = 100;
    value += features & FeatureAirfield ? 100 : 0;
    value += features & FeatureMilitaryBase ? 75 : 0;
    value += features & FeaturePort ? 50 : 0;
    value += features & FeatureHighGround ? 25 : 0;
    value += features & FeatureFuel ? 15 : 0;
    value += features & FeatureHospital ? 15 : 0;
    return value;
}

int SiteManpower(uint32_t features)
{
    return ManpowerForSite + (features & (FeatureAirfield | FeatureMilitaryBase | FeaturePort) ? 30 : 0);
}

int SiteManpowerPerTurn(uint32_t features)
{
    int value = 1;
    value += features & FeatureAirfield ? 3 : 0;
    value += features & FeatureHighGround ? 1 : 0;
    value += features & FeatureFuel ? 1 : 0;
    value += features & FeatureHospital ? 1 : 0;
    return value;
}

int GarrisonFor(uint32_t features)
{
    int extra = 0;
    extra += features & FeatureAirfield ? 20 : 0;
    extra += features & FeatureMilitaryBase ? 18 : 0;
    extra += features & FeaturePort ? 12 : 0;
    extra += features & FeatureHighGround ? 8 : 0;
    extra += features & FeatureHospital ? 6 : 0;
    extra += features & FeatureFuel ? 4 : 0;
    return extra;
}

int ReportLineManpower(const ReportLine& line)
{
    if (line.kind == ReportKind::Armour || line.kind == ReportKind::Aircraft || line.kind == ReportKind::PatrolCamp)
    {
        return 3;
    }
    if (line.kind != ReportKind::Infantry && line.kind != ReportKind::Roving)
    {
        return 2;
    }
    return line.count >= 10 ? 3 : line.count >= 4 ? 2 : 1;
}

int ReportManpower(const MissionResult& result)
{
    int total = 0;
    for (const ReportLine& line : result.report)
    {
        total += line.right ? ReportLineManpower(line) : 0;
    }
    return std::min(total, ReportManpowerMax);
}

int OtherSquadLossCost(int lossCost)
{
    return lossCost - lossCost * 2 / 5; // 5: 3, with a hospital 3: 2
}

int LossManpower(const MissionOffer& offer, const MissionResult& result)
{
    const int others = std::max(0, result.supportLost) + std::max(0, result.garrisonLost) + std::max(0, result.m2Lost);
    return (offer.special ? 0 : std::max(0, result.friendlyLost)) * offer.lossCost + others * OtherSquadLossCost(offer.lossCost) +
           WoundedManpower(offer, result);
}

int ManpowerFor(const MissionOffer& offer, const MissionResult& result)
{
    int delta = 0;
    if (!offer.landing)
    {
        delta -= offer.friendlySupport / FireTeam * SupportTeamCost;
        delta -= offer.m2Team ? M2TeamCost : 0;
        delta -= offer.airSupport && offer.type != MissionType::Hunt && offer.type != MissionType::Intercept &&
                         offer.type != MissionType::Saboteurs
                     ? AirSupportCost
                     : 0;
        delta -= offer.rideCost; // (tracked or flown in, with no road)
    }
    if (offer.type == MissionType::Rescue && result.crewRescued > 0)
    {
        delta += RescueManpower;
    }
    delta -= LossManpower(offer, result);
    delta -= CasLossManpower * int(result.casLost.size()); // close air support lost
    delta -= (int(result.squadVehicleLost) + int(result.teamVehiclesLost.size())) * SquadVehicleLossManpower;
    if (IsOffensive(offer))
    {
        const int n = int(offer.stages.size()), taken = std::clamp(result.stagesTaken, 0, n);
        for (int k = 0; k < taken && k < int(offer.stageFeatures.size()); k++)
        {
            delta += SiteManpower(offer.stageFeatures[k]);
        }
        delta -= OffensiveFailManpower * (n - taken);
    }
    else if (result.objectiveDone && offer.type == MissionType::Assault)
    {
        delta += SiteManpower(offer.siteFeatures);
    }
    if (offer.type == MissionType::Recon)
    {
        delta += (result.objectiveDone ? ReconManpower : 0) + ReportManpower(result);
    }
    return delta;
}

int SupportFor(int enemy)
{
    return enemy <= PlayerTeam + 1 ? 0 : enemy <= 9 ? FireTeam : 2 * FireTeam;
}

std::string FireTeamCallsign(int index)
{
    return index == 0 ? "Bravo" : index == 1 ? "Charlie" : "Delta";
}

std::string SupportText(int soldiers)
{
    return soldiers > FireTeam ? "two fire teams of 4 (Bravo and Charlie)" : "a fire team of 4 (Bravo)";
}

void PlaceInsertions(std::vector<MissionOffer>& offers, const std::function<bool(Pos)>& usable)
{
    PlaceInsertions(offers, [&](const MissionOffer&, Pos p) { return usable(p) ? 0.f : InsertionUnusable; });
}

void PlaceInsertions(std::vector<MissionOffer>& offers, const std::function<float(const MissionOffer&, Pos)>& cost)
{
    for (MissionOffer& o : offers)
    {
        if (o.type == MissionType::Saboteurs)
        {
            continue; // (from a site of ours, in a HMMWV)
        }
        const float d = Distance(o.objective, o.insertion);
        const float heading = std::atan2(o.insertion.x - o.objective.x, o.insertion.z - o.objective.z);
        // from the base the insertion is on the way in: turned at most 60
        // degrees off it (anywhere round for the landing, with no base yet)
        const int steps = o.landing ? 12 : 4;
        Pos best = o.insertion;
        float bestCost = InsertionUnusable;
        // the same distance, turned a little more each way, closer in, a
        // little further out; a little extra cost for each turn and change of
        // distance, so a spot as good nearer the first one wins
        for (const float scale : {1.0f, 0.8f, 0.6f, 1.3f})
        {
            for (int step = 0; step <= steps; step++)
            {
                for (const float sign : {1.0f, -1.0f})
                {
                    if (step == 0 && sign < 0)
                    {
                        continue;
                    }
                    const float a = heading + sign * step * 0.2618f; // 15 degrees
                    const Pos p{o.objective.x + std::sin(a) * d * scale, o.objective.z + std::cos(a) * d * scale};
                    const float c = cost(o, p);
                    if (c >= InsertionUnusable)
                    {
                        continue;
                    }
                    const float total = c + step * 2.f + std::fabs(1 - scale) * 20.f;
                    if (total < bestCost)
                    {
                        best = p;
                        bestCost = total;
                    }
                }
            }
        }
        if (bestCost < InsertionUnusable && Distance(best, o.insertion) > 1)
        {
            o.insertion = best;
            if (IsOffensive(o))
            {
                // (an offensive's area takes in all its objectives: only grown)
                o.boundary = std::max(o.boundary, Distance(o.centre, o.insertion) + AssaultMargin);
                continue;
            }
            Finish(o, o.type == MissionType::Assault  ? AssaultMargin
                      : o.type == MissionType::Defend ? DefendMargin
                                                      : ReconMargin);
        }
    }
}

namespace
{
// "north-east" etc. of the way from `from` to `to`
std::string Bearing(Pos from, Pos to)
{
    static const char* names[] = {"north", "north-east", "east", "south-east",
                                  "south", "south-west", "west", "north-west"};
    const float a = std::atan2(to.x - from.x, to.z - from.z) * 57.29578f;
    return names[int(std::lround((a < 0 ? a + 360 : a) / 45)) % 8];
}

std::string Hours(int64_t minutes)
{
    if (minutes < 90)
    {
        return "fresh";
    }
    return std::to_string(int(minutes / 60)) + " h old";
}
} // namespace

Orders OrdersFor(const CampaignState& state, const MissionOffer& offer)
{
    Orders orders;
    const Site* site = state.FindSite(offer.siteId);
    const std::string name = site ? site->name : !offer.place.empty() ? offer.place : "the objective";
    const Site* capital = Capital(state);
    const Site* base = state.landed ? NearestOwned(state, offer.objective, Side::West) : nullptr;
    const bool assault = offer.type == MissionType::Assault;
    const bool defend = offer.type == MissionType::Defend;
    const bool rescue = offer.type == MissionType::Rescue, hunt = offer.type == MissionType::Hunt;
    const Downed* downed = FindDowned(state, offer.downedId);
    const std::string aircraft = downed ? downed->aircraft : std::string("aircraft");
    const int crew = downed ? downed->crew : 2;
    const std::string start = ClockText(state, offer.start);

    // situation: enemy
    const Intel* own = state.FindIntel(offer.targetUnitId);
    if (defend && own)
    {
        orders.enemy = "Intel puts " + RangeText(own->low, own->high) + " enemy forming up " +
                       Km(Distance(offer.objective, own->pos)) + " " + Bearing(offer.objective, own->pos) + " of " +
                       name + (offer.positionId >= 0 ? " to take it" : " to retake it") + ". Expect them from that way, in more than one group, within minutes.";
    }
    else if (own)
    {
        orders.enemy = "Intel puts " + RangeText(own->low, own->high) + " enemy at " + name + " (" +
                       (own->confidence >= 0.6f ? "a good report" : own->confidence >= 0.3f ? "a fair report" : "a vague report") +
                       ", " + Hours(state.minutes - own->seenAt) + ").";
        if (site && site->kind != SiteKind::City && site->kind != SiteKind::Capital)
        {
            orders.enemy += " They hold it as an outpost: expect tents, sandbagged positions and sentries, and a "
                            "command post (a map table and radio by the tents): its documents tell us what holds "
                            "the ground round it.";
        }
    }
    else if (rescue)
    {
        orders.enemy = "The enemy saw the " + aircraft + " come down and will send men to the wreck: expect them "
                       "within minutes, from the nearest garrisons.";
    }
    else if (hunt)
    {
        orders.enemy = "The " + aircraft + " crew: " + std::to_string(crew) + (crew == 1 ? " man" : " men") +
                       " with pistols and rifles, moving away from the wreck towards their nearest garrison. They "
                       "fight when cornered.";
    }
    else
    {
        orders.enemy = "We have no reliable intel on " + name + ".";
    }
    int others = 0;
    for (const Intel& i : state.intel)
    {
        if (i.unitId == offer.targetUnitId || Distance(i.pos, offer.centre) > offer.boundary + 600)
        {
            continue;
        }
        others++;
        orders.enemy += " Also in the area: " + RangeText(i.low, i.high) + " enemy " +
                        Km(Distance(offer.objective, i.pos)) + " " + Bearing(offer.objective, i.pos) + " of " + name +
                        (i.kind == UnitKind::Patrol       ? " (a patrol, moving)."
                         : i.kind == UnitKind::Checkpoint  ? " (a checkpoint)."
                         : i.kind == UnitKind::DefenceLine ? " (dug in at the treeline)."
                         : i.kind == UnitKind::Counterattack ? " (forming up to counterattack)."
                                                          : ".");
    }
    if (others == 0)
    {
        orders.enemy += " Nothing else is known in the mission area.";
    }
    orders.enemy += " Patrols walk the roads between the towns (and round the objective, more at night), and "
                    "checkpoints hold crossroads: if one of them sees you, the garrison is warned, and may be "
                    "reinforced.";

    // situation: friendly
    orders.friendly = "Your team: " + std::to_string(std::max(1, TeamCount(state))) + " men, in " +
                      std::to_string(MaxFireTeams) + " fire teams at most (Alpha-1 to Alpha-3).";
    if (offer.friendlySupport > 0)
    {
        orders.friendly += " " + Capitalised(SupportText(offer.friendlySupport)) + " (rifleman leading, a gunner, a "
                           "grenadier and a fourth man each) " +
                           (defend ? (offer.friendlySupport > FireTeam ? "hold" : "holds")
                                   : (offer.friendlySupport > FireTeam ? "attack" : "attacks")) +
                           " with you" +
                           (offer.landing ? ", in the second Black Hawk." : ".");
    }
    // (the teams that are vehicles)
    for (int t = 0; TeamsPlannable(offer) && t < 3; t++)
    {
        const int v = offer.teamPlan[t].vehicle;
        if (v >= 0 && (t == DeltaTeam ? offer.m2Team : offer.friendlySupport >= (t + 1) * FireTeam))
        {
            orders.friendly += std::string(" ") + (t == 0 ? "Bravo" : t == 1 ? "Charlie" : "Delta") + " is " +
                               SquadVehicleName(SquadVehicle(v)) + " and its crew.";
        }
    }
    if (offer.landing)
    {
        orders.friendly += " Two UH-60 Black Hawks fly you in and leave once you are out; the task force waits "
                           "off shore for a base.";
    }
    else if (base)
    {
        orders.friendly += " Our nearest base is " + base->name + ", " + Km(Distance(base->pos, offer.objective)) +
                           " " + Bearing(offer.objective, base->pos) + " of the objective.";
    }

    // mission and intent
    if (rescue)
    {
        orders.mission = "Reach the " + aircraft + " crew at " + GridText(offer.objective) + " from " + start +
                         " and bring them back.";
        orders.intent = "A crew we leave is a crew the enemy takes, and what they know goes with them. Speed "
                        "matters more than anything else.";
    }
    else if (hunt)
    {
        orders.mission = "Find the enemy " + aircraft + " crew, last seen near " + GridText(offer.objective) +
                         ", and take them alive if you can.";
        orders.intent = "A captured crew tells us what holds the ground round here; a crew that gets back tells "
                        "the enemy where we are.";
    }
    else if (defend)
    {
        orders.mission = "Hold " + name + " against the counterattack, from " + start + ".";
        orders.intent = offer.positionId >= 0
                            ? "What it does for us round here stops if it is lost. Break the attack."
                            : "The enemy wants " + name + " back. Break the attack and keep the ground: it is worth more "
                              "held than retaken.";
    }
    else if (assault)
    {
        orders.mission = (offer.landing ? "Land and seize " : "Seize ") + name + " at " + start + " and hold it.";
        orders.intent = offer.landing
                            ? "The task force needs a foothold. Take " + name +
                                  " quickly and with few losses: it becomes our base, and every mission after this "
                                  "goes out from it."
                            : "Take " + name + " and hold it as our next base, so the advance on " +
                                  (capital ? capital->name : std::string("the capital")) +
                                  " goes on with nothing of the enemy's behind us. Losses we cannot replace count "
                                  "for more than speed.";
    }
    else
    {
        orders.mission = "Reconnoitre " + name + " at " + start + " and report what holds it.";
        orders.intent = "We do not commit to " + name + " until we know what is there. The report is the mission: "
                        "see them, stay unseen, and bring it back. A fight means we learn less.";
    }

    // execution
    const std::string insertion = offer.landing ? "the LZ" : "the insertion point";
    orders.execution = "Insert at " + insertion + ", " + std::to_string(int(Distance(offer.insertion, offer.objective))) +
                       " m " + Bearing(offer.objective, offer.insertion) + " of " + name + ". ";
    orders.execution += rescue ? "Move to the wreck; the crew are hiding near it. Once you are with them they "
                                 "follow you: bring them back to " + insertion + "."
                        : hunt   ? "The crew moves on all the time. Sightings come in on your map; close in, pin "
                                 "them down (they give up when none of theirs is within 150 m), then go to them. "
                                 "They get away if they reach their lines or leave the mission area."
                        : defend ? "Take up your positions round " + name + " before they arrive. The attack is broken "
                                 "when two-thirds of them are down; the site is lost if they are on it with none of "
                                 "ours within 150 m."
                        : assault ? "Move up, clear " + name + " until no enemy is left within 250 m, and be within "
                                    "200 m of it to hold it."
                                  : "Move up unseen until you have eyes on the garrison (or find the site empty), then "
                                    "come back to " + insertion + ".";
    if (defend)
    {
        orders.execution += " Its own squad is behind sandbags on the way they will come" +
                            std::string(offer.friendlySupport > 0
                                            ? ", with the fire teams on its flanks, already in position."
                                            : ".");
    }
    else if (offer.friendlySupport > 0)
    {
        // (each as planned: MissionPlan; radio Alpha is there once one is in position)
        for (int t = 0; t < std::min(2, std::max(1, offer.friendlySupport / FireTeam)); t++)
        {
            orders.execution += " " + FireTeamCallsign(t) + " waits off your line of approach, holding its fire. " +
                                TeamPlanText(TeamsPlannable(offer) ? offer.teamPlan[t] : TeamPlan());
        }
        orders.execution += " Radio Alpha gives the call.";
    }
    orders.execution += " The mission area is " + std::to_string(int(offer.boundary * 2)) +
                        " m across (marked on the map); leaving it fails the mission.";

    orders.support = "No resupply during the mission: what you carry is what you have. Casualties are replaced "
                     "after it. Requisition: " + std::to_string(state.requisition) + ".";
    orders.command = std::string("You lead the team, callsign ") + PlayerCallsign + " (you are " + PlayerCallsign +
                     " One); HQ is Papa Bear. " +
                     (offer.friendlySupport > 0 && !defend
                          ? std::string(offer.friendlySupport > FireTeam ? "Bravo and Charlie answer" : "Bravo answers") +
                                " to you by radio (the radio on your map, or 0-0): its first call sends them in. "
                          : std::string()) +
                     "Objective, " + insertion + ", intel reports and enemy seen are on your map.";

    // objectives
    if (rescue)
    {
        orders.objectives.push_back("Reach the " + aircraft + " crew.");
        orders.objectives.push_back("Bring them back to " + insertion + ".");
    }
    else if (hunt)
    {
        orders.objectives.push_back("Capture (or kill) the " + aircraft + " crew.");
    }
    else if (defend)
    {
        orders.objectives.push_back("Keep men of ours within 150 m of " + name + ".");
        orders.objectives.push_back("Break the counterattack.");
    }
    else if (assault)
    {
        orders.objectives.push_back((offer.landing ? "Land and clear " : "Clear ") + name +
                                    ": no enemy left within 250 m.");
        orders.objectives.push_back("Hold " + name + ": be within 200 m of it.");
        if (offer.secondaryUnitId >= 0)
        {
            orders.objectives.push_back("Secondary: clear the " + SecondaryName(state, offer) + " " +
                                        Km(Distance(offer.objective, offer.secondary)) + " " +
                                        Bearing(offer.objective, offer.secondary) + " of " + name + " (+" +
                                        std::to_string(SecondaryReward) + " requisition).");
            orders.execution += " On the way in, a " + SecondaryName(state, offer) + " intel knows of holds the way " +
                                Km(Distance(offer.objective, offer.secondary)) + " " +
                                Bearing(offer.objective, offer.secondary) + " of " + name +
                                ": take it out if you can, before it sees you.";
        }
    }
    else if (offer.type == MissionType::Raid)
    {
        orders.objectives.push_back(
            offer.officer ? "Kill the officer at " + name + " (he walks about the middle of it with two of his men)."
            : offer.strikeGranted ? "Sink the submarine by " + name + " with the battery's fire (marked on your map)."
            : offer.raidAsset >= 300000 && (offer.raidAsset - 300000) % 16 == int(AssetKind::MissileShip)
                ? "Sink the missile ship by " + name + " with C4 charges, or take its papers (marked on your map)."
                : "Destroy the enemy HQ vehicle at " + name + " (marked on your map).");
        orders.objectives.push_back("Return to " + insertion + ".");
    }
    else
    {
        orders.objectives.push_back("Observe the garrison at " + name + " (or find it empty).");
        orders.objectives.push_back("Return to " + insertion + ".");
    }
    if (offer.positionId >= 0 && !defend)
    {
        const bool raid = offer.type == MissionType::Raid;
        orders.enemy = offer.brief;
        orders.mission = (raid ? "Break up " : "Find ") + name + (raid ? " at " : ", from ") + start + ".";
        orders.intent = raid ? "What it does for the enemy round here stops with it, until he has another."
                             : "We cannot shell or raid what we have not found. See it, stay unseen, and bring it back.";
        orders.objectives = {raid ? "Break up " + name + ": at most a quarter of its men left."
                                  : "Find the enemy position and see its men.",
                             "Return to " + insertion + " (a hill outpost: hold it instead)."};
        if (!raid)
        {
            orders.objectives[1] = "Return to " + insertion + ".";
        }
    }
    if (offer.type == MissionType::Saboteurs)
    {
        const Intel* seen = state.FindIntel(offer.targetUnitId);
        orders.enemy = "Spetsnaz, " + (seen ? RangeText(seen->low, seen->high) : std::string("4 to 8")) +
                       ", put down by helicopter near " + GridText(offer.objective) +
                       " (a rough grid). Picked men, well trained and hard to see: they keep out of a fight, crawl up "
                       "to what they are after and blow it, or shoot the officer, then get away.";
        orders.friendly = "Your team: 4 men in a HMMWV, whatever your rank. Our sites in the area hold their own ground.";
        orders.mission = "Find the saboteurs from " + start + " and kill or capture them before they destroy what "
                         "they came for.";
        orders.intent = "We do not know what they are after: the command post, its officer, the helicopters, the "
                        "trucks and the ammunition are all within reach. Find them before they find it.";
        orders.execution = "Start at our site nearest the drop, in the HMMWV. Search the woods round the drop and the "
                           "ways from it to what we have near it" +
                           std::string(offer.airSupport ? "; our helicopter calls in what it sees" : "") +
                           ". They hardly ever give up. The mission area is " + std::to_string(int(offer.boundary * 2)) +
                           " m across.";
        orders.objectives = {"Kill or capture the saboteurs.", "Keep what we have in the area from being destroyed."};
    }
    if (offer.type == MissionType::Intercept)
    {
        const Unit* scout = state.FindUnit(offer.targetUnitId);
        const Intel* seen = state.FindIntel(offer.targetUnitId);
        const Site* target = scout && scout->guards >= 0 ? state.FindSite(scout->guards) : nullptr;
        orders.enemy = "An enemy recon patrol of " + (seen ? RangeText(seen->low, seen->high) : std::string("3 or 4")) +
                       ", seen near " + GridText(offer.objective) +
                       (target ? ", making for " + target->name : std::string(", on its way back to its lines")) +
                       ". Picked men, light and quick: they avoid a fight and break contact when they can.";
        orders.mission = "Find the enemy recon patrol from " + start + " and capture or kill it before it gets back "
                         "across its lines.";
        orders.intent = "What it has seen of us goes to the enemy commander if it gets back. Its men taken alive tell "
                        "us more than its dead.";
        orders.execution = "Insert at the insertion point, " + std::to_string(int(Distance(offer.insertion, offer.objective))) +
                           " m " + Bearing(offer.objective, offer.insertion) + " of where it was seen. The Black Hawk "
                           "overhead calls in where it sees them; cut them off from their lines, pin them down (they "
                           "give up when none of theirs is within 150 m), then go to them. The mission area is " +
                           std::to_string(int(offer.boundary * 2)) + " m across; if they leave it or reach their "
                           "lines, they are away.";
        orders.objectives = {"Capture (or kill) the enemy recon patrol.", "Do not let it get back across its lines."};
    }
    if (IsOffensive(offer))
    {
        const Site* target = state.FindSite(offer.stages.back());
        const std::string targetName = target ? target->name : "the strategic objective";
        orders.mission = "Take " + targetName + " from " + start + ", by way of the objectives before it, in order.";
        orders.intent = targetName + " is what the offensive is for: the rest is the way there. Keep moving: the "
                        "enemy's reserve behind it comes to whichever objective we are slow at, and at night it comes "
                        "later. With half the force down, stop and hold the last objective taken.";
        orders.execution += " Once an objective is clear, the fire teams flank the next.";
        orders.objectives.clear();
        for (size_t k = 0; k < offer.stages.size(); k++)
        {
            const Site* s = state.FindSite(offer.stages[k]);
            orders.objectives.push_back("Objective " + std::to_string(k + 1) + ": clear " + (s ? s->name : std::string("it")) +
                                        " (no enemy left within 250 m, you within 200 m).");
        }
        orders.objectives.push_back("Keep more than half the force: hold what is taken.");
    }
    return orders;
}

const char* ReportKindName(ReportKind kind)
{
    switch (kind)
    {
        case ReportKind::Infantry:
            return "Infantry Garrison";
        case ReportKind::Armour:
            return "Armour";
        case ReportKind::Vehicles:
            return "Trucks and cars";
        case ReportKind::Support:
            return "Supply trucks and ammo";
        case ReportKind::Aircraft:
            return "Aircraft";
        case ReportKind::StaticWeapon:
            return "Static weapons (MG, AGS)";
        case ReportKind::Roving:
            return "Infantry Roving Patrol";
        case ReportKind::PatrolCamp:
            return "Patrol camp";
    }
    return "?";
}

bool ParseGrid(const std::string& text, Pos& middle)
{
    std::string digits;
    for (char c : text)
    {
        if (std::isdigit(static_cast<unsigned char>(c)))
        {
            digits += c;
        }
        else if (!std::isspace(static_cast<unsigned char>(c)))
        {
            return false;
        }
    }
    if (digits.size() != 6)
    {
        return false;
    }
    middle.x = std::stoi(digits.substr(0, 3)) * 100.f + 50;
    middle.z = std::stoi(digits.substr(3, 3)) * 100.f + 50;
    return true;
}

bool ParseGrid8(const std::string& text, Pos& middle)
{
    std::string digits;
    for (char c : text)
    {
        if (std::isdigit(static_cast<unsigned char>(c)))
        {
            digits += c;
        }
        else if (!std::isspace(static_cast<unsigned char>(c)))
        {
            return false;
        }
    }
    if (digits.size() != 8)
    {
        return false;
    }
    middle.x = std::stoi(digits.substr(0, 4)) * 10.f + 5;
    middle.z = std::stoi(digits.substr(4, 4)) * 10.f + 5;
    return true;
}

std::string GridText8(Pos pos)
{
    char buf[16];
    const int e = std::clamp(int(std::floor(pos.x / 10)), 0, 9999);
    const int n = std::clamp(int(std::floor(pos.z / 10)), 0, 9999);
    snprintf(buf, sizeof buf, "%04d%04d", e, n);
    return buf;
}

const char* CasName(CasAircraft a)
{
    switch (a)
    {
        case CasAircraft::UH60:
            return "UH-60";
        case CasAircraft::AH1:
            return "AH-1";
        case CasAircraft::AH64:
            return "AH-64";
        default:
            return "A-10";
    }
}

const char* CasClass(CasAircraft a)
{
    switch (a)
    {
        case CasAircraft::UH60:
            return "UH60MG";
        case CasAircraft::AH1:
            return "Cobra";
        case CasAircraft::AH64:
            return "AH64";
        default:
            return "A10";
    }
}

int CasCost(CasAircraft a)
{
    switch (a)
    {
        case CasAircraft::UH60:
            return 80;
        case CasAircraft::AH1:
            return 120;
        case CasAircraft::AH64:
            return 180;
        default:
            return 150;
    }
}

bool CasThreatened(CasAircraft a, const std::vector<AirThreat>& threats)
{
    const auto count = [&](AirThreat t) { return int(std::count(threats.begin(), threats.end(), t)); };
    switch (a)
    {
        case CasAircraft::UH60:
            return count(AirThreat::Strela) + count(AirThreat::Shilka) + count(AirThreat::BMP2) > 0 ||
                   count(AirThreat::T72) > 1;
        case CasAircraft::AH1:
            return count(AirThreat::Strela) + count(AirThreat::Shilka) > 0;
        case CasAircraft::AH64:
            return count(AirThreat::Strela) > 0;
        default:
            return false;
    }
}

uint32_t CasAvailableFor(const CampaignState& state, const MissionOffer& offer)
{
    if (offer.landing || state.rank < ArtilleryRank ||
        (offer.type != MissionType::Assault && offer.type != MissionType::Defend && !offer.strikeGranted))
    {
        return 0;
    }
    const bool airfield = HeldFeature(state, FeatureAirfield);
    // (his missile ship keeps the helicopters out; and only the A-10 can sink a submarine)
    const bool planesOnly = offer.strikeGranted || ShipKeepsHelicoptersOut(state, offer);
    uint32_t bits = 0;
    for (int a = 0; a < CasAircraftCount; a++)
    {
        const CasAircraft air = CasAircraft(a);
        if (planesOnly && air != CasAircraft::A10)
        {
            continue;
        }
        const bool needsAirfield = air == CasAircraft::AH64 || air == CasAircraft::A10;
        const int requisition = offer.allotRequisition >= 0 ? offer.allotRequisition : state.requisition;
        if ((!needsAirfield || airfield) && state.casGrounded[a] <= 0 && requisition >= CasCost(air))
        {
            bits |= 1u << a;
        }
    }
    return bits;
}

const char* TeamTypeName(TeamType type)
{
    static const char* const names[TeamTypeCount] = {"Rifle", "Grenadier", "Support", "AT", "AA", "Heavy support",
                                                     "Sniper"};
    return names[std::clamp(int(type), 0, TeamTypeCount - 1)];
}

const std::vector<const char*>& TeamOptions(TeamType type)
{
    static const std::vector<const char*> options[TeamTypeCount] = {
        {"M16s"},
        {"4 M203", "2 M203, 2 MM-1"},
        {"2 M249", "M249 and M240", "2 M240"},
        {"4 LAW", "2 Carl Gustav, 2 assistants"},
        {"2 Stingers", "4 Stingers"},
        {"M2"},
        {"2 M24", "2 SR-25", "2 M82"},
    };
    return options[std::clamp(int(type), 0, TeamTypeCount - 1)];
}

namespace
{
std::string TeamUnlockId(TeamType type, int option)
{
    return "team_" + std::to_string(int(type)) + "_" + std::to_string(option);
}
bool TeamTypeBought(TeamType type)
{
    return type == TeamType::Heavy || type == TeamType::Sniper;
}
} // namespace

int TeamOptionPrice(const CampaignState& state, TeamType type, int option)
{
    if (TeamOptionOwned(state, type, option))
    {
        return 0;
    }
    return option == 0 ? TeamTypeCost : TeamOptionCost;
}

bool TeamOptionOwned(const CampaignState& state, TeamType type, int option)
{
    if (option < 0 || option >= int(TeamOptions(type).size()))
    {
        return false;
    }
    if (option == 0 && !TeamTypeBought(type))
    {
        return true;
    }
    return Unlocked(state, TeamUnlockId(type, option));
}

std::string BuyTeamOption(CampaignState& state, TeamType type, int option)
{
    if (TeamOptionOwned(state, type, option))
    {
        return "";
    }
    if (option > 0 && !TeamOptionOwned(state, type, 0))
    {
        return std::string("buy the ") + TeamTypeName(type) + " team first";
    }
    const int price = TeamOptionPrice(state, type, option);
    if (state.requisition < price)
    {
        return "needs " + std::to_string(price) + " requisition";
    }
    state.requisition -= price;
    state.unlocked.push_back(TeamUnlockId(type, option));
    return "";
}

std::vector<KitMan> TeamKitMen(TeamType type, int option)
{
    const KitMan rifle{"SoldierWB", "", false};
    switch (type)
    {
        case TeamType::Grenadier:
            return option == 1 ? std::vector<KitMan>{{"SoldierWG", "", false},
                                                     {"SoldierWG", "", false},
                                                     {"SoldierWB", "GR_MM1", false},
                                                     {"SoldierWB", "GR_MM1", false}}
                               : std::vector<KitMan>(4, {"SoldierWG", "", false});
        case TeamType::Support:
            return {{"SoldierWMG", option == 2 ? "GR_M240" : "GR_M249", false},
                    {"SoldierWMG", option >= 1 ? "GR_M240" : "GR_M249", false},
                    rifle,
                    rifle};
        case TeamType::AT:
            return option == 1 ? std::vector<KitMan>{{"SoldierWB", "CarlGustavLauncher", true},
                                                     {"SoldierWB", "GR_CarlGustavRounds", true},
                                                     {"SoldierWB", "CarlGustavLauncher", true},
                                                     {"SoldierWB", "GR_CarlGustavRounds", true}}
                               : std::vector<KitMan>(4, {"SoldierWLAW", "", false});
        case TeamType::AA:
            return option == 1 ? std::vector<KitMan>(4, {"SoldierWAA", "", false})
                               : std::vector<KitMan>{{"SoldierWAA", "", false}, {"SoldierWAA", "", false}, rifle, rifle};
        case TeamType::Heavy:
            return {{"SoldierWB", "GR_M2Receiver", true},
                    {"SoldierWB", "GR_M2Tripod", true},
                    {"SoldierWB", "GR_M2Ammo", true},
                    rifle};
        case TeamType::Sniper:
        {
            const char* rifleClass = option == 1 ? "GR_SR25" : option == 2 ? "GR_M82" : "GR_M24";
            return {{"SoldierWSniper", rifleClass, false}, {"SoldierWSniper", rifleClass, false}, rifle, rifle};
        }
        default:
            return {rifle, rifle, rifle, {"SoldierWMedic", "", false}};
    }
}

const char* SquadVehicleName(SquadVehicle v)
{
    static const char* const names[SquadVehicleCount] = {"an armed jeep", "an M113", "an M2A2", "an M1A1",
                                                           "an M60A3",       "an M1A2",  "an M6 Linebacker"};
    return names[std::clamp(int(v), 0, SquadVehicleCount - 1)];
}

const char* SquadVehicleClass(SquadVehicle v)
{
    static const char* const classes[SquadVehicleCount] = {"JeepMG", "M113",      "Bradley", "M1Abrams",
                                                             "M60",    "GR_M1A2", "GR_M6"};
    return classes[std::clamp(int(v), 0, SquadVehicleCount - 1)];
}

int SquadVehicleCost(SquadVehicle v)
{
    static const int costs[SquadVehicleCount] = {60, 100, 150, 250, 180, 300, 200};
    return costs[std::clamp(int(v), 0, SquadVehicleCount - 1)];
}

EnemyAdaptation AdaptationOf(const CampaignState& state)
{
    const CampaignState::Lessons& l = state.lessons;
    EnemyAdaptation a;
    a.nightOptics = l.reconSpotted >= 2 || l.nightAssaults >= 3;
    a.heavyGuns = l.heavyGuns >= 2;
    a.rpgsOnGuns = l.heavyGuns >= 1 || EnemyPosture(state) >= 1;
    a.nightPickets = l.nightAssaults >= 2;
    // trucks once he is on guard; then one step for every counterattack beaten
    // off, as far as the player's rank (PFC trucks, SPC BMP-1s, Cpl. BMP-2s,
    // Sgt. and up tanks)
    const int byRank = std::min(4, 1 + state.rank);
    a.armour = std::min(byRank, (EnemyPosture(state) >= 1 ? 1 : 0) + l.counterattacksFailed);
    // helicopters once two towns are lost (and he has any)
    if (state.eastAir > 0 && state.mostTaken >= 2)
    {
        const int pressure = std::max(l.aircraftLost, l.armourSeen);
        a.airlift = pressure >= 4 ? 3 : pressure >= 2 ? 2 : 1;
    }
    // the Mi-24P after the V: once he has lost aircraft or met our armour
    a.hindP = std::max(l.aircraftLost, l.armourSeen) >= 3;
    return a;
}

const char* ArmourClassFor(int armour)
{
    static const char* const classes[] = {"", "Ural", "BMP", "BMP2", "T72"};
    return classes[std::clamp(armour, 0, 4)];
}

const char* AirliftClassFor(int airlift)
{
    // (the Mi-8: the Mi-17 with the user's door NSV, GR_Mi8)
    static const char* const classes[] = {"", "GR_Mi8", "Mi17", "Mi24"};
    return classes[std::clamp(airlift, 0, 3)];
}

const char* DeltaName(DeltaKind kind)
{
    return kind == DeltaKind::Mortar    ? "a mortar"
           : kind == DeltaKind::Stinger ? "Stingers"
           : kind == DeltaKind::TOW     ? "a TOW"
                                        : "the M2";
}

const char* RoundName(Round round)
{
    return round == Round::Smoke ? "smoke" : round == Round::Illumination ? "illumination" : "HE";
}

bool PlanFireMission(const std::string& grid, Round round, const std::vector<Pos>& friends, FireMission& out,
                     std::string& why)
{
    FireMission m;
    m.round = round;
    if (ParseGrid8(grid, m.target))
    {
        m.precision = true;
    }
    else if (!ParseGrid(grid, m.target))
    {
        why = "the grid takes 6 figures (area fire) or 8 (precision)";
        return false;
    }
    for (const Pos& p : friends)
    {
        m.dangerClose = m.dangerClose || Distance(p, m.target) < DangerClose;
    }
    switch (round)
    {
        case Round::HE:
            m.rounds = m.precision ? 4 : 8;
            m.spread = m.precision ? 12 : 50;
            break;
        case Round::Smoke:
            m.rounds = m.precision ? 3 : 6;
            m.spread = m.precision ? 10 : 40;
            break;
        case Round::Illumination:
            m.rounds = 2;
            m.spread = m.precision ? 30 : 80;
            break;
    }
    out = m;
    why.clear();
    return true;
}

std::string GridText(Pos pos)
{
    char buf[16];
    const int e = std::clamp(int(std::floor(pos.x / 100)), 0, 999);
    const int n = std::clamp(int(std::floor(pos.z / 100)), 0, 999);
    snprintf(buf, sizeof buf, "%03d%03d", e, n);
    return buf;
}

bool ReportRight(int reported, int actual)
{
    if (actual <= 0 || reported <= 0)
    {
        return false;
    }
    const int slack = std::max(1, int(std::lround(actual / 3.0)));
    return std::abs(reported - actual) <= slack;
}

int ReportCount(const ReportSnapshot& snapshot, ReportKind kind, Pos middle)
{
    const float reach = 50 + ReportSlack; // half a square, and one more
    return int(std::count_if(snapshot.begin(), snapshot.end(),
                             [&](const ReportSighting& s)
                             {
                                 return s.kind == kind && std::abs(s.pos.x - middle.x) <= reach &&
                                        std::abs(s.pos.z - middle.z) <= reach;
                             }));
}

bool ReportLineRight(const ReportLine& line, const std::vector<ReportSnapshot>& history, int& actual)
{
    actual = 0;
    int bestMiss = -1;
    for (const ReportSnapshot& snapshot : history)
    {
        const int n = ReportCount(snapshot, line.kind, line.pos);
        if (ReportRight(line.count, n))
        {
            actual = n;
            return true;
        }
        // (for the log: the nearest count it was off by)
        if (bestMiss < 0 || std::abs(n - line.count) < bestMiss)
        {
            bestMiss = std::abs(n - line.count);
            actual = n;
        }
    }
    return false;
}

void ScoreReport(std::vector<ReportLine>& lines, const std::vector<ReportSnapshot>& history, std::vector<int>& actual)
{
    actual.assign(lines.size(), 0);
    std::set<int> paid; // (groups)
    for (size_t k = 0; k < lines.size(); k++)
    {
        ReportLine& line = lines[k];
        line.unitId = -1;
        if (line.kind != ReportKind::Infantry && line.kind != ReportKind::Roving)
        {
            line.right = ReportLineRight(line, history, actual[k]);
            continue;
        }
        line.right = false;
        const bool roving = line.kind == ReportKind::Roving;
        const auto near = [&](Pos p)
        {
            const float box = 50 + ReportSlack;
            return roving ? Distance(p, line.pos) <= ReportRovingReach
                          : std::abs(p.x - line.pos.x) <= box && std::abs(p.z - line.pos.z) <= box;
        };
        int bestMiss = -1, group = -1;
        std::vector<int> together; // (a count of all of them there: which groups)
        // one group at a time, the count nearest first; then all of them there
        for (const ReportSnapshot& snapshot : history)
        {
            struct Group
            {
                int men = 0, unitId = -1;
                bool near = false;
            };
            std::map<int, Group> groups;
            int all = 0;
            bool fresh = false; // (some of them not reported yet)
            for (const ReportSighting& s : snapshot)
            {
                if (s.kind != line.kind)
                {
                    continue;
                }
                Group& g = groups[s.group];
                g.men++;
                g.unitId = s.unitId;
                const bool here = near(s.pos);
                g.near = g.near || here || (s.hasHome && near(s.home));
                all += here ? 1 : 0;
                fresh = fresh || (here && !paid.count(s.group));
            }
            const auto take = [&](int n)
            {
                const int miss = std::abs(n - line.count);
                if (n > 0 && (bestMiss < 0 || miss < bestMiss))
                {
                    bestMiss = miss;
                    actual[k] = n;
                    return true;
                }
                return false;
            };
            for (const auto& [id, g] : groups)
            {
                // (men of no group: only all together)
                if (id >= 0 && g.near && !paid.count(id) && take(g.men) && ReportRight(line.count, g.men))
                {
                    line.right = true;
                    line.unitId = g.unitId;
                    group = id;
                    together.clear();
                }
            }
            if (fresh && take(all) && ReportRight(line.count, all))
            {
                line.right = true;
                group = -1;
                line.unitId = -1;
                together.clear();
                for (const ReportSighting& s : snapshot)
                {
                    if (s.kind == line.kind && near(s.pos))
                    {
                        together.push_back(s.group);
                    }
                }
            }
        }
        if (line.right)
        {
            together.push_back(group);
            paid.insert(together.begin(), together.end());
            paid.erase(-1);
        }
    }
}

namespace
{
int ReportRightLines(const MissionResult& result)
{
    return int(std::count_if(result.report.begin(), result.report.end(), [](const ReportLine& l) { return l.right; }));
}
} // namespace

int RequisitionFor(const MissionOffer& offer, const MissionResult& result)
{
    int points = 0;
    if (IsOffensive(offer))
    {
        const int n = int(offer.stages.size()), taken = std::clamp(result.stagesTaken, 0, n);
        for (int k = 0; k < taken && k < int(offer.stageFeatures.size()); k++)
        {
            points += SiteValue(offer.stageFeatures[k]);
        }
        points -= OffensiveFailRequisition * (n - taken);
    }
    else if (result.objectiveDone)
    {
        points += offer.type == MissionType::Assault  ? SiteValue(offer.siteFeatures)
                  : offer.type == MissionType::Defend ? DefendReward
                  : offer.type == MissionType::Rescue ? RescueReward
                  : offer.type == MissionType::Hunt || offer.type == MissionType::Intercept ||
                            offer.type == MissionType::Saboteurs
                        ? 0
                                                      : 60;
    }
    if (offer.type == MissionType::Hunt)
    {
        points += (result.crewCaptured > 0 ? CaptureReward : 0) + HuntKillReward * result.crewKilled;
    }
    if (offer.type == MissionType::Intercept)
    {
        points += (result.crewCaptured > 0 ? ScoutCaptureReward : 0) + ScoutKillReward * result.crewKilled;
    }
    if (offer.type == MissionType::Saboteurs)
    {
        points += (result.crewCaptured > 0 ? SaboteurCaptureReward : 0) + SaboteurKillReward * result.crewKilled;
    }
    for (const EnemyLoss& loss : result.enemyLosses)
    {
        points += RequisitionPerKill * loss.killed;
    }
    if (result.friendlyStart > 0)
    {
        const int alive = std::max(0, result.friendlyStart - result.friendlyLost);
        points += RequisitionTeamBack * alive / result.friendlyStart;
    }
    if (result.documents)
    {
        points += 25;
    }
    points += result.campPapers ? 15 : 0;
    if (result.secondaryDone && offer.secondaryUnitId >= 0)
    {
        points += SecondaryReward;
    }
    if (offer.type == MissionType::Recon)
    {
        points += ReportReward * std::min(ReportRightLines(result), ReportPaidLines);
    }
    if (result.alerted)
    {
        points = std::max(0, points - AlertPenalty);
    }
    if (offer.artillery && !offer.landing && !offer.strikeGranted)
    {
        points -= ArtilleryCost; // the battery bought
    }
    for (int a = 0; a < CasAircraftCount; a++)
    {
        points -= (offer.casBought >> a) & 1 ? CasCost(CasAircraft(a)) : 0; // the aircraft bought
    }
    points -= CasLossRequisition * int(result.casLost.size()); // and those lost
    // our vehicles: bought, and twice that again when lost
    for (const SquadVehicle v : VehiclesGoing(offer))
    {
        points -= SquadVehicleCost(v);
    }
    points -= result.squadVehicleLost && offer.squadVehicle >= 0 ? 2 * SquadVehicleCost(SquadVehicle(offer.squadVehicle)) : 0;
    for (const int v : result.teamVehiclesLost)
    {
        points -= 2 * SquadVehicleCost(SquadVehicle(v));
    }
    return points;
}

const Unit* RefugeFrom(const CampaignState& state, Pos pos, int siteId)
{
    const Unit* refuge = nullptr;
    for (const Unit& u : state.units)
    {
        if (u.side == Side::East && u.strength > 0 && u.siteId >= 0 && u.siteId != siteId &&
            (!refuge || Distance(u.pos, pos) < Distance(refuge->pos, pos)))
        {
            refuge = &u;
        }
    }
    return refuge;
}

std::string CannotHaveVehicle(const CampaignState& state, SquadVehicle v)
{
    struct Needs
    {
        int sites;
        uint32_t features;
    };
    static const Needs needs[SquadVehicleCount] = {
        {1, 0},                             // jeep
        {2, 0},                             // M113
        {ArmourSitesHeld, FeatureFuel},     // M2A2
        {5, FeatureFuel | FeaturePort},     // M1A1
        {3, FeatureFuel},                   // M60
        {7, FeatureFuel | FeaturePort},     // M1A2
        {ArmourSitesHeld, FeatureFuel},     // Linebacker
    };
    const Needs& n = needs[std::clamp(int(v), 0, SquadVehicleCount - 1)];
    std::string why;
    if (SitesHeld(state) < n.sites)
    {
        why = std::to_string(n.sites) + (n.sites == 1 ? " site" : " sites") + " held";
    }
    for (const auto& [feature, name] : {std::pair<uint32_t, const char*>{FeatureFuel, "a fuel station"}, {FeaturePort, "a port"}})
    {
        bool any = false, ours = false;
        for (const Site& s : state.sites)
        {
            any = any || (s.features & feature);
            ours = ours || ((s.features & feature) && s.owner == Side::West);
        }
        if ((n.features & feature) && any && !ours)
        {
            why += (why.empty() ? "" : " and ") + std::string(name);
        }
    }
    return why.empty() ? "" : "needs " + why;
}

std::vector<SquadVehicle> VehiclesGoing(const MissionOffer& o)
{
    std::vector<SquadVehicle> going;
    if (o.landing)
    {
        return going;
    }
    if (o.squadVehicle >= 0)
    {
        going.push_back(SquadVehicle(o.squadVehicle));
    }
    if (TeamsPlannable(o))
    {
        for (int t = 0; t < 3; t++)
        {
            if (o.teamPlan[t].vehicle >= 0 && (t == DeltaTeam ? o.m2Team : PlannedSupport(o) >= (t + 1) * FireTeam))
            {
                going.push_back(SquadVehicle(o.teamPlan[t].vehicle));
            }
        }
    }
    return going;
}

void EstimateFromSeen(int seen, UnitKind kind, int& low, int& high)
{
    if (seen <= 0)
    {
        low = high = 0;
        return;
    }
    low = seen;
    // a patrol on the move is seen whole more often than a garrison in houses
    high = int(std::ceil(seen * (kind == UnitKind::Patrol ? 1.25f : 1.6f))) + 1;
}

namespace
{
Intel& IntelOn(CampaignState& state, const Unit& u)
{
    for (Intel& i : state.intel)
    {
        if (i.unitId == u.id)
        {
            return i;
        }
    }
    state.intel.push_back({});
    state.intel.back().unitId = u.id;
    return state.intel.back();
}

// What intel now knows of a unit (reported this hour).
void Report(CampaignState& state, const Unit& u, int low, int high, float confidence)
{
    Intel& i = IntelOn(state, u);
    i.kind = u.kind;
    i.pos = u.pos;
    i.low = low;
    i.high = high;
    i.turn = state.turn;
    i.confidence = confidence;
    i.seenAt = state.minutes;
}

Unit* NearestGarrison(CampaignState& state, Pos at, int exceptSite)
{
    Unit* best = nullptr;
    for (Unit& g : state.units)
    {
        const Site* site = g.side == Side::East && g.strength > 0 && g.siteId >= 0 && g.siteId != exceptSite
                               ? state.FindSite(g.siteId)
                               : nullptr;
        if (site && site->owner == Side::East && (!best || Distance(g.pos, at) < Distance(best->pos, at)))
        {
            best = &g;
        }
    }
    return best;
}

// A site taken by us: its garrison's survivors fall back to the nearest
// East-held site.
void TakeSite(CampaignState& state, Site& site, std::vector<std::string>& lines)
{
    bool had[SquadVehicleCount];
    for (int v = 0; v < SquadVehicleCount; v++)
    {
        had[v] = CannotHaveVehicle(state, SquadVehicle(v)).empty();
    }
    if (Unit* garrison = const_cast<Unit*>(state.GarrisonOf(site.id)))
    {
        const int survivors = garrison->strength;
        garrison->strength = 0;
        site.owner = Side::West;
        Unit* refuge = const_cast<Unit*>(RefugeFrom(state, site.pos, site.id));
        if (refuge && survivors > 0)
        {
            refuge->strength += survivors;
            lines.push_back(std::to_string(survivors) + " enemy fell back towards " +
                            (state.FindSite(refuge->siteId) ? state.FindSite(refuge->siteId)->name : "the east") + ".");
        }
    }
    site.owner = Side::West;
    lines.push_back(site.name + " is in our hands.");
    // (a strategic point or the capital: the flag going up, our men in the square)
    if (state.landed && (site.features != 0 || site.kind == SiteKind::Capital))
    {
        state.cutscenes.push_back({CutsceneKind::SiteFalls, Side::West, site.pos, site.kind == SiteKind::Capital ? 1 : 0, site.name});
    }
    if (site.features & FeatureAirfield)
    {
        state.cutscenes.push_back({CutsceneKind::Vehicles, Side::West, site.pos, 1, site.name}); // (our helicopters come in)
    }
    // the vehicles this brings the teams: them brought in
    std::string vehicles;
    for (int v = 0; v < SquadVehicleCount; v++)
    {
        if (!had[v] && CannotHaveVehicle(state, SquadVehicle(v)).empty())
        {
            vehicles += (vehicles.empty() ? "" : ", ") + std::string(SquadVehicleName(SquadVehicle(v)));
        }
    }
    if (state.landed && !vehicles.empty())
    {
        lines.push_back("Now to be had for the teams: " + vehicles + ".");
        const Site* base = state.FindSite(state.baseSiteId);
        state.cutscenes.push_back({CutsceneKind::Vehicles, Side::West, base ? base->pos : site.pos, 0, base ? base->name : site.name});
    }
}

// An offensive's end: the objectives taken ours; each one not taken costs
// (RankPointsFor, RequisitionFor, ManpowerFor) and reinforces the strategic
// objective, which wants a new recon; the enemy's reserve, sent in, goes back
// to it, and unused counterattacks the last objective taken (EnemyTurn).
void OffensiveOutcome(CampaignState& state, const MissionOffer& offer, const MissionResult& result,
                      std::vector<std::string>& lines)
{
    CampaignState::Offensive& off = state.offensive;
    const int n = int(offer.stages.size());
    const int taken = std::clamp(result.stagesTaken, 0, n);
    for (int k = 0; k < taken; k++)
    {
        if (Site* s = state.FindSite(offer.stages[k]); s && s->owner == Side::East)
        {
            TakeSite(state, *s, lines);
        }
    }
    Site* target = state.FindSite(offer.stages.back());
    const std::string targetName = target ? target->name : "the strategic objective";
    if (taken == n)
    {
        lines.push_back("The offensive has taken " + targetName + " (+" + std::to_string(OffensiveBonus) +
                        " rank points).");
    }
    else
    {
        const Site* last = taken > 0 ? state.FindSite(offer.stages[taken - 1]) : nullptr;
        const int failed = n - taken;
        lines.push_back("The offensive stopped short of " + targetName + ": " + std::to_string(taken) + " of " +
                        std::to_string(n) + " objectives taken" + (last ? ", " + last->name + " held" : "") + " (-" +
                        std::to_string(OffensiveFailRank * failed) + " rank points, -" +
                        std::to_string(OffensiveFailRequisition * failed) + " requisition, -" +
                        std::to_string(OffensiveFailManpower * failed) + " manpower).");
        if (target && target->owner == Side::East)
        {
            if (Unit* g = const_cast<Unit*>(state.GarrisonOf(target->id)))
            {
                g->strength = std::min(CounterattackMax, g->strength + OffensiveFailReinforce * failed);
                if (Intel* i = const_cast<Intel*>(state.FindIntel(g->id)))
                {
                    i->confidence = std::min(i->confidence, 0.25f);
                }
            }
            target->scoutedTurn = -1;
            lines.push_back("The enemy reinforces " + targetName + ": it wants a new recon before we try again.");
        }
        off.nextTurn = state.turn + 1 + OffensiveCooldown;
    }
    Unit* reserve = state.FindUnit(offer.reserveUnitId);
    if (reserve && reserve->strength > 0 && !result.reserveCommitted && taken > 0 && taken < n + 1)
    {
        off.counterFrom = offer.stages[taken - 1]; // (EnemyTurn: it counterattacks)
    }
    else if (reserve && reserve->strength > 0)
    {
        Unit* home = target && target->owner == Side::East ? const_cast<Unit*>(state.GarrisonOf(target->id)) : nullptr;
        home = home ? home : NearestGarrison(state, reserve->pos, -1);
        if (home)
        {
            home->strength += reserve->strength;
        }
        if (result.reserveCommitted)
        {
            lines.push_back("The enemy's reserve was sent in: " + std::to_string(reserve->strength) + " of it fell back.");
        }
        reserve->strength = 0;
    }
    off.target = -1;
    off.stages.clear();
    off.reserveId = off.counterFrom >= 0 ? offer.reserveUnitId : -1;
}

// A counterattack that has taken its site: it is the garrison now.
void Occupy(CampaignState& state, Unit& attack, Site& site)
{
    attack.strength = std::max(Rearguard, attack.strength);
    attack.kind = UnitKind::Infantry;
    attack.siteId = site.id;
    attack.guards = -1;
    attack.pos = attack.route = site.pos;
    site.owner = Side::East;
    state.between.upgrades.erase(site.id); // (what we built there is his, or gone)
    Report(state, attack, std::max(1, attack.strength - 2), attack.strength + 2, 0.7f);
    if (site.features != 0 || site.kind == SiteKind::Capital)
    {
        state.cutscenes.push_back({CutsceneKind::SiteFalls, Side::East, site.pos, site.kind == SiteKind::Capital ? 1 : 0, site.name});
    }
    if (site.features & FeatureAirfield)
    {
        state.cutscenes.push_back({CutsceneKind::Vehicles, Side::East, site.pos, 1, site.name}); // (his helicopters come back)
    }
}
} // namespace

void RadarResult(CampaignState& state, const MissionOffer& offer, const MissionResult& result, std::vector<std::string>& lines);

namespace
{
// A crew down the player did not go for: whether those sent got to it.
bool UnattendedCrew(CampaignState& state, const Downed& d, std::vector<std::string>& lines)
{
    const auto u = std::find_if(state.unattended.begin(), state.unattended.end(), [&](const Unattended& x)
                                { return x.id == d.id && (x.type == MissionType::Rescue || x.type == MissionType::Hunt); });
    if (u == state.unattended.end() || u->chance <= 0)
    {
        return false;
    }
    const bool ours = d.side == Side::West, done = Rand01(state) < u->chance;
    const int lossCost = HeldFeature(state, FeatureHospital) ? HospitalLossCost : SupportLossCost;
    const int men = ours ? RandInt(state, done ? 0 : 1, 2) : 0;
    const int cost = men * OtherSquadLossCost(lossCost);
    state.manpower = std::max(0, state.manpower - cost);
    const std::string how = " (" + UnattendedForces(*u) + (cost ? "; -" + std::to_string(cost) + " manpower" : std::string()) + ").";
    if (ours)
    {
        state.manpower += done ? RescueManpower : 0;
        lines.push_back(done ? "Our men brought the " + d.aircraft + " crew out without you: +" + std::to_string(RescueManpower) +
                                   " manpower" + how
                             : "Our men could not get to the " + d.aircraft + " crew" + how);
    }
    else
    {
        lines.push_back(done ? "Our men caught the enemy " + d.aircraft + " crew without you" + how
                             : "Our men did not find the enemy " + d.aircraft + " crew" + how);
    }
    return done;
}
} // namespace

std::vector<std::string> Apply(CampaignState& state, const MissionOffer& offer, const MissionResult& result)
{
    std::vector<std::string> lines;
    UseRoster(state, offer.special); // (the team that went)
    std::vector<int> owned;          // ours before it
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::West)
        {
            owned.push_back(s.id);
        }
    }
    Site* site = state.FindSite(offer.siteId);
    const std::string siteName = site ? site->name : !offer.place.empty() ? offer.place : "the objective";
    const bool offensive = IsOffensive(offer);
    // the urgent missions left to the others: what goes to each
    // (a special team's: the turn is not over yet)
    if (offer.special)
    {
        state.unattended.clear();
        state.between.assaults.clear();
        state.between.assaultsTurn = state.turn;
        for (const MissionOffer& o : Offers(state))
        {
            if (o.type == MissionType::Assault && o.stages.empty() && o.prong < 0)
            {
                state.between.assaults.push_back(o.siteId);
            }
        }
    }
    else
    {
        state.unattended = PlanUnattended(state, &offer);
    }

    int killed = 0;
    for (const EnemyLoss& loss : result.enemyLosses)
    {
        if (Unit* u = state.FindUnit(loss.unitId))
        {
            u->strength = std::max(0, u->strength - loss.killed);
            killed += loss.killed;
        }
    }
    for (const Spotted& seen : result.spotted)
    {
        const Unit* u = state.FindUnit(seen.unitId);
        if (!u || seen.seen <= 0)
        {
            continue;
        }
        Intel* i = nullptr;
        for (Intel& item : state.intel)
        {
            if (item.unitId == seen.unitId)
            {
                i = &item;
            }
        }
        if (!i)
        {
            state.intel.push_back({});
            i = &state.intel.back();
            i->unitId = seen.unitId;
        }
        i->kind = u->kind;
        i->pos = seen.pos;
        i->seen = seen.seen;
        EstimateFromSeen(seen.seen, u->kind, i->low, i->high);
        // what was killed is no longer there
        i->low = std::max(0, i->low);
        i->turn = state.turn + 1;
        i->confidence = 0.85f;
        i->seenAt = offer.start + result.minutes;
    }
    // the recon report: what it says of the infantry is what intel takes
    // (over what the team's eyes alone made of it), for the enemy unit
    // nearest each line within ReportReach, right or wrong
    if (offer.type == MissionType::Recon)
    {
        std::vector<std::pair<int, int>> reported; // unit, soldiers
        std::vector<Pos> where;
        for (const ReportLine& line : result.report)
        {
            // (a patrol camp: one of his positions, known from now on)
            if (line.kind == ReportKind::PatrolCamp && line.right)
            {
                for (FieldPosition& p : state.positions)
                {
                    if (p.side == Side::East && p.kind == PositionKind::PatrolCamp && Distance(p.pos, line.pos) < ReportReach &&
                        !p.known)
                    {
                        p.known = true;
                        lines.push_back("Your report of his patrol camp at grid " + GridText(p.pos) + " puts it on the map.");
                    }
                }
            }
            if ((line.kind != ReportKind::Infantry && line.kind != ReportKind::Roving) || line.count <= 0)
            {
                continue;
            }
            // (right for one of his groups: of the unit it is from, however far out its square)
            const Unit* of = line.unitId >= 0 ? state.FindUnit(line.unitId) : nullptr;
            const Unit* nearest = of && of->strength > 0 ? of : nullptr;
            float best = ReportReach;
            for (const Unit& u : state.units)
            {
                // a road patrol from anywhere on its road
                const float d = u.kind == UnitKind::Patrol ? Distance(ClosestOnRoad(u.pos, u.route, line.pos), line.pos)
                                                           : Distance(u.pos, line.pos);
                if (!of && u.side == Side::East && u.strength > 0 && d <= best)
                {
                    nearest = &u;
                    best = d;
                }
            }
            if (!nearest)
            {
                continue;
            }
            bool added = false;
            for (auto& r : reported)
            {
                if (r.first == nearest->id)
                {
                    r.second += line.count;
                    added = true;
                }
            }
            if (!added)
            {
                reported.push_back({nearest->id, line.count});
                where.push_back(line.pos);
            }
        }
        for (size_t r = 0; r < reported.size(); r++)
        {
            const Unit* u = state.FindUnit(reported[r].first);
            Intel* i = nullptr;
            for (Intel& item : state.intel)
            {
                i = item.unitId == u->id ? &item : i;
            }
            if (!i)
            {
                state.intel.push_back({});
                i = &state.intel.back();
                i->unitId = u->id;
            }
            const int n = reported[r].second;
            const int spread = std::max(1, n / 4);
            i->kind = u->kind;
            i->pos = where[r];
            i->low = std::max(1, n - spread);
            i->high = n + spread;
            i->turn = state.turn + 1;
            i->confidence = 0.95f;
            i->seenAt = offer.start + result.minutes;
        }
    }
    if (offer.type == MissionType::Recon && site)
    {
        site->scoutedTurn = state.turn + 1;
    }

    if (offer.positionId >= 0)
    {
        const std::vector<std::string> did = PositionMission(state, offer, result);
        lines.insert(lines.end(), did.begin(), did.end());
    }
    else if (offer.type == MissionType::Defend)
    {
        // its vehicles: lost, damaged, abandoned
        {
            const std::vector<std::string> armour = ArmourBack(state, result.enemyVehicles);
            lines.insert(lines.end(), armour.begin(), armour.end());
        }
        // the counterattack is over either way
        Unit* attack = state.FindUnit(offer.targetUnitId);
        if (result.objectiveDone)
        {
            lines.push_back(siteName + " held: the counterattack is broken.");
            if (site && result.friendlyLost + result.supportLost + result.garrisonLost + result.m2Lost + int(result.wounded.size()) >= HardFoughtLosses)
            {
                UpgradeDamaged(state, site->id, lines);
            }
            if (attack)
            {
                RetakeFailed(state, attack->guards, attack->startStrength, lines);
            }
            if (attack && attack->strength > 0)
            {
                Unit* refuge = NearestGarrison(state, attack->pos, -1);
                if (refuge)
                {
                    refuge->strength += attack->strength;
                    lines.push_back(std::to_string(attack->strength) + " of them fell back towards " +
                                    (state.FindSite(refuge->siteId) ? state.FindSite(refuge->siteId)->name : "the east") +
                                    ".");
                }
                attack->strength = 0;
            }
        }
        else
        {
            lines.push_back("The defence of " + siteName + " failed: it is in enemy hands.");
            if (site && attack)
            {
                Occupy(state, *attack, *site);
            }
        }
    }
    else if (offensive)
    {
        OffensiveOutcome(state, offer, result, lines);
    }
    else if (offer.type == MissionType::Saboteurs)
    {
        Unit* team = state.FindUnit(offer.targetUnitId);
        if (team)
        {
            team->strength = std::max(0, team->strength - result.crewCaptured - result.crewKilled);
        }
        if (result.assetLost && team)
        {
            for (const Asset& a : OurAssets(state))
            {
                if (a.id == team->guards)
                {
                    const std::vector<std::string> cost = AssetDestroyed(state, a);
                    lines.insert(lines.end(), cost.begin(), cost.end());
                }
            }
        }
        else if (team && result.objectiveDone)
        {
            // stopped: after SaboteurGiveUp teams lost going for it he
            // leaves that asset of ours alone
            for (const Asset& a : OurAssets(state))
            {
                if (a.id == team->guards && ++state.saboteursStopped[a.id] == SaboteurGiveUp)
                {
                    lines.push_back("Papa Bear: that is " + std::to_string(SaboteurGiveUp) + " of his saboteur teams stopped going for " +
                                    AssetName(a.kind) + ": he has given up on it.");
                }
            }
        }
        if (result.crewCaptured > 0)
        {
            lines.push_back(std::to_string(result.crewCaptured) + " of the saboteurs taken prisoner.");
        }
        if (result.crewKilled > 0)
        {
            lines.push_back(std::to_string(result.crewKilled) + " of the saboteurs killed.");
        }
        if ((result.crewCaptured > 0 || result.crewKilled > 0) && team)
        {
            // where they came from, and (by chance, the better taken alive)
            // a strategic point's garrison
            if (Unit* home = NearestGarrison(state, team->pos, -1))
            {
                Report(state, *home, std::max(1, home->strength - 2), home->strength + 2, 0.8f);
                lines.push_back("They came from " +
                                (state.FindSite(home->siteId) ? state.FindSite(home->siteId)->name : std::string("a garrison")) +
                                ": its garrison is pinned down.");
            }
            const float chance = result.crewCaptured > 0 ? 0.6f : 0.25f;
            if (Rand01(state) < chance)
            {
                for (const Unit& g : state.units)
                {
                    const Site* s = g.side == Side::East && g.strength > 0 && g.siteId >= 0 ? state.FindSite(g.siteId) : nullptr;
                    const Intel* i = s && s->features && s->owner == Side::East ? state.FindIntel(g.id) : nullptr;
                    if (s && s->features && s->owner == Side::East && (!i || i->confidence < 0.6f))
                    {
                        Report(state, g, std::max(1, g.strength - 2), g.strength + 2, 0.8f);
                        lines.push_back("They give away the garrison at " + s->name + " (" + FeatureText(s->features) + ").");
                        break;
                    }
                }
            }
        }
        if (team && team->strength > 0 && (result.assetLost || result.objectiveDone))
        {
            if (Unit* refuge = NearestGarrison(state, team->pos, -1))
            {
                refuge->strength += team->strength;
            }
            lines.push_back(std::to_string(team->strength) + " of the saboteurs got away.");
            team->strength = 0;
        }
    }
    else if (offer.type == MissionType::Intercept)
    {
        Unit* scout = state.FindUnit(offer.targetUnitId);
        if (scout)
        {
            scout->strength = std::max(0, scout->strength - result.crewCaptured - result.crewKilled);
            // stopped: one more of his patrols to that site of ours lost;
            // after ScoutGiveUp he sends no more there
            const int to = scout->guards >= 0 ? scout->guards : scout->guards <= -2 ? -2 - scout->guards : -1;
            const Site* toSite = to >= 0 ? state.FindSite(to) : nullptr;
            if (scout->strength == 0 && toSite && toSite->owner == Side::West && ++state.scoutsStopped[to] == ScoutGiveUp)
            {
                lines.push_back("Papa Bear: that is " + std::to_string(ScoutGiveUp) + " of his recon patrols stopped on their way to " +
                                toSite->name + ": he has given up scouting it.");
            }
        }
        const Unit* home = scout ? NearestGarrison(state, scout->pos, -1) : nullptr;
        if (result.crewCaptured > 0)
        {
            // they talk: every garrison within 3 km of their home, and the
            // other patrols out
            int pinned = 0;
            for (const Unit& u : state.units)
            {
                const bool near = home && u.side == Side::East && u.strength > 0 && u.siteId >= 0 &&
                                  Distance(u.pos, home->pos) <= Vicinity;
                const bool patrol = u.kind == UnitKind::Scout && u.strength > 0 && &u != scout;
                if (near || patrol)
                {
                    Report(state, u, std::max(1, u.strength - 1), u.strength + 1, 0.8f);
                    pinned++;
                }
            }
            lines.push_back(std::to_string(result.crewCaptured) + " of the enemy recon patrol taken prisoner. They talk: " +
                            std::to_string(pinned) + " enemy unit" + (pinned == 1 ? "" : "s") + " pinned down.");
        }
        if (result.crewKilled > 0)
        {
            lines.push_back(std::to_string(result.crewKilled) + " of the enemy recon patrol killed.");
            if (home)
            {
                Report(state, *home, std::max(1, home->strength - 3), home->strength + 3, 0.5f);
                lines.push_back("Their papers say where they came from: " +
                                (state.FindSite(home->siteId) ? state.FindSite(home->siteId)->name : std::string("a garrison")) +
                                ".");
            }
        }
        if (scout && scout->strength > 0)
        {
            const int saw = scout->guards >= 0 ? scout->guards : scout->guards <= -2 ? -2 - scout->guards : -1;
            if (saw >= 0 && std::find(state.eastKnows.begin(), state.eastKnows.end(), saw) == state.eastKnows.end())
            {
                state.eastKnows.push_back(saw);
            }
            if (Unit* refuge = NearestGarrison(state, scout->pos, -1))
            {
                refuge->strength += scout->strength;
            }
            scout->strength = 0;
            lines.push_back("The enemy recon patrol got back across its lines: what it saw is known to the enemy.");
        }
    }
    else if (result.objectiveDone)
    {
        if (offer.type == MissionType::Assault && site)
        {
            TakeSite(state, *site, lines);
            if (offer.landing && !state.landed)
            {
                state.landed = true;
                state.baseSiteId = site->id;
                lines.push_back("The task force has a base of operations at " + siteName + ".");
                state.cutscenes.push_back({CutsceneKind::Beachhead, Side::West, site->pos, 0, siteName});
            }
        }
        else if (offer.type == MissionType::Recon)
        {
            lines.push_back("Recon of " + siteName + " complete.");
        }
        else if (offer.type == MissionType::Raid)
        {
            lines.push_back("The raid on " + siteName + " is done: the team is back.");
        }
    }
    else if (offer.type == MissionType::Raid)
    {
        lines.push_back("The raid on " + siteName + " failed.");
    }
    else if (offer.type == MissionType::Assault || offer.type == MissionType::Recon)
    {
        lines.push_back((offer.type == MissionType::Assault ? "The assault on " : "The recon of ") + siteName +
                        " failed.");
    }
    if (killed > 0)
    {
        lines.push_back(std::to_string(killed) + " enemy killed.");
    }
    int newIntel = 0;
    for (const Spotted& seen : result.spotted)
    {
        newIntel += seen.seen > 0;
    }
    if (newIntel > 0)
    {
        lines.push_back(std::to_string(newIntel) + " enemy unit" + (newIntel > 1 ? "s" : "") + " added to intel.");
    }
    else if (offer.type == MissionType::Recon && result.objectiveDone)
    {
        lines.push_back("No enemy seen at " + siteName + ".");
    }

    // the player's team: replacements fill it up again (the roster comes later)
    if (result.friendlyLost > 0 && !offer.special)
    {
        lines.push_back(std::to_string(result.friendlyLost) + " of the team lost; replacements arrive.");
    }
    // the callsigns' records: the team, and each fire team sent
    {
        auto record = [&](const std::string& callsign, int lost)
        {
            auto t = std::find_if(state.teams.begin(), state.teams.end(),
                                  [&](const TeamRecord& r) { return r.callsign == callsign; });
            if (t == state.teams.end())
            {
                state.teams.push_back({callsign});
                t = state.teams.end() - 1;
            }
            t->missions++;
            t->lost += std::max(0, lost);
            lines.push_back(callsign + ": " + (lost > 0 ? std::to_string(lost) + " killed" : std::string("no losses")) +
                            " (" + std::to_string(t->lost) + " in " + std::to_string(t->missions) +
                            (t->missions == 1 ? " mission" : " missions") + ").");
        };
        record(offer.special ? SpecialName(offer.special) : PlayerCallsign, result.friendlyLost);
        if (offer.m2Team)
        {
            record(M2Callsign, result.m2Lost);
        }
        const int teams = offer.friendlySupport / FireTeam;
        int unassigned = result.supportLost;
        for (int i = 0; i < int(result.fireTeamLost.size()) && i < teams; i++)
        {
            unassigned -= result.fireTeamLost[i];
        }
        for (int i = 0; i < teams; i++)
        {
            // (losses the game did not put to a team: the first)
            const int lost = (i < int(result.fireTeamLost.size()) ? result.fireTeamLost[i] : 0) +
                             (i == 0 ? std::max(0, unassigned) : 0);
            record(FireTeamCallsign(i), lost);
        }
    }
    // manpower: the fire teams sent, every man lost, the site taken
    {
        const int delta = ManpowerFor(offer, result);
        state.manpower = std::max(0, state.manpower + delta);
        std::string why;
        if (offer.friendlySupport > 0 && !offer.landing)
        {
            why += std::to_string(offer.friendlySupport / FireTeam * SupportTeamCost) + " to send the fire teams";
        }
        if (offer.m2Team && !offer.landing)
        {
            why += (why.empty() ? "" : ", ") + std::to_string(M2TeamCost) + " to send " + M2Callsign + " (the M2 team)";
        }
        if (const int lost = result.supportLost + result.friendlyLost + result.garrisonLost + result.m2Lost + int(result.wounded.size()); lost > 0 && LossManpower(offer, result) > 0)
        {
            why += (why.empty() ? "" : ", ") + std::to_string(LossManpower(offer, result)) + " for " + std::to_string(lost) +
                   (lost == 1 ? " man" : " men") + (result.wounded.empty() ? " lost" : " lost or wounded");
        }
        if (result.objectiveDone && offer.type == MissionType::Assault && !offensive)
        {
            why += (why.empty() ? "" : ", ") + std::string("+") + std::to_string(SiteManpower(offer.siteFeatures)) + " for " +
                   siteName;
        }
        if (offensive)
        {
            const int n = int(offer.stages.size()), taken = std::clamp(result.stagesTaken, 0, n);
            int gained = 0;
            for (int k = 0; k < taken && k < int(offer.stageFeatures.size()); k++)
            {
                gained += SiteManpower(offer.stageFeatures[k]);
            }
            why += (why.empty() ? "" : ", ") + std::string("+") + std::to_string(gained) + " for the objectives taken";
            if (n > taken)
            {
                why += ", " + std::to_string(OffensiveFailManpower * (n - taken)) + " for those not taken";
            }
        }
        if (offer.type == MissionType::Recon)
        {
            if (result.objectiveDone)
            {
                why += (why.empty() ? "" : ", ") + std::string("+") + std::to_string(ReconManpower) + " for the recon";
            }
            if (const int fromReport = ReportManpower(result); fromReport > 0)
            {
                why += (why.empty() ? "" : ", ") + std::string("+") + std::to_string(fromReport) + " for the report";
            }
        }
        if (!why.empty())
        {
            lines.push_back("Manpower " + std::string(delta >= 0 ? "+" : "") + std::to_string(delta) + " (" + why +
                            "; total " + std::to_string(state.manpower) + ").");
        }
    }
    // the roster: the dead struck off (a leader killed: the next of Alpha-1,
    // or of any team, leads), those who came back one mission the better
    if (!result.soldiersLost.empty())
    {
        std::string names;
        bool leaderLost = false;
        for (int id : result.soldiersLost)
        {
            for (const RosterEntry& r : state.roster)
            {
                if (r.id == id)
                {
                    names += (names.empty() ? "" : ", ") + r.name;
                    leaderLost = leaderLost || r.leader;
                }
            }
        }
        state.roster.erase(std::remove_if(state.roster.begin(), state.roster.end(),
                                          [&](const RosterEntry& r)
                                          {
                                              return std::find(result.soldiersLost.begin(), result.soldiersLost.end(),
                                                               r.id) != result.soldiersLost.end();
                                          }),
                           state.roster.end());
        if (!names.empty())
        {
            lines.push_back("Killed in action: " + names + ".");
        }
        if (leaderLost)
        {
            ReplaceLeader(state, lines);
        }
    }
    TakeWounded(state, offer, result, lines);
    for (RosterEntry& r : state.roster)
    {
        r.missions += r.team > 0 ? 1 : 0;
    }
    if (Unit* team = state.FindUnit(state.playerUnitId); team && !offer.special)
    {
        team->strength = std::max(1, TeamCount(state));
        if (state.landed)
        {
            const Site* base = NearestOwned(state, offer.objective, Side::West);
            team->pos = base ? base->pos : offer.insertion;
        }
    }

    if (offer.secondaryUnitId >= 0)
    {
        lines.push_back(result.secondaryDone ? "The " + SecondaryName(state, offer) + " on the way in is cleared (+" +
                                                   std::to_string(SecondaryReward) + " requisition)."
                                             : "The " + SecondaryName(state, offer) + " on the way in still holds.");
    }

    if (result.officerKilled && offer.targetUnitId >= 0)
    {
        Shake(state, offer.targetUnitId, 1 + OfficerShakenTurns);
        lines.push_back("The officer at " + siteName + " is dead: its garrison sends no one against us for " +
                        std::to_string(OfficerShakenTurns) + " turns, and will break sooner.");
    }
    // his HQ assets destroyed in the mission
    if (result.enemyHqHit)
    {
        const std::vector<std::string> l = EnemyAssetDestroyed(state, AssetKind::CommandPost, "destroyed by the team");
        lines.insert(lines.end(), l.begin(), l.end());
    }
    if (result.enemyReconHit)
    {
        const std::vector<std::string> l = EnemyAssetDestroyed(state, AssetKind::CommandTrack, "destroyed by the team");
        lines.insert(lines.end(), l.begin(), l.end());
    }
    // his radar BRM-1K in the area: reported, its logs, destroyed, taken
    RadarResult(state, offer, result, lines);
    if (result.enemyScudHit)
    {
        const std::vector<std::string> l = EnemyAssetDestroyed(state, AssetKind::Scud, "destroyed by the team");
        lines.insert(lines.end(), l.begin(), l.end());
    }
    for (const AssetKind k : {AssetKind::MissileShip, AssetKind::Submarine})
    {
        const bool ship = k == AssetKind::MissileShip;
        if ((ship ? result.enemyShipHit && !state.shipBerth.sunk : result.enemySubHit && !state.subBerth.sunk))
        {
            const std::vector<std::string> l = EnemyAssetDestroyed(state, k, ship ? "sunk by the team" : "sunk at its moorings");
            lines.insert(lines.end(), l.begin(), l.end());
        }
    }
    // his ship still afloat, but hurt: its missiles out for a while
    if (!result.enemyShipHit && MissileShipIn(state) && (result.enemyShipCrippled || result.enemyShipLaunchers > 0))
    {
        const int before = ShipLaunchersOut(state);
        state.shipLaunchersOut = result.enemyShipCrippled ? ShipLaunchers
                                                          : std::min(ShipLaunchers, before + result.enemyShipLaunchers);
        const int repaired = state.turn + 1 + (result.enemyShipCrippled ? ShipCrippledRepair : ShipLauncherRepair);
        state.shipRepairedTurn = before > 0 ? std::max(state.shipRepairedTurn, repaired) : repaired;
        const std::string turns = std::to_string(state.shipRepairedTurn - state.turn - 1);
        lines.push_back(result.enemyShipCrippled ? "Papa Bear: his missile ship is crippled. None of its missiles will fly for " +
                                                       turns + " turns: our helicopters are free to go near it."
                        : state.shipLaunchersOut >= ShipLaunchers
                            ? "Papa Bear: both of his missile ship's launchers are out. Our helicopters are free to go near "
                              "it for " + turns + " turns."
                            : "Papa Bear: one of his missile ship's launchers is out. For " + turns +
                                  " turns it keeps our helicopters only " + std::to_string(int(ShipAaRange / 2000)) + " km away.");
    }
    // General Guba taken or killed: a heavy blow to the East (the owner 11-28)
    if (result.commander != 0 && state.gubaFate == 0)
    {
        state.gubaFate = result.commander == 1 ? 1 : 2;
        state.cutscenes.push_back({CutsceneKind::Guba, Side::West, offer.objective, state.gubaFate, siteName});
        const int reward = state.gubaFate == 1 ? GubaCaptureReward : GubaKillReward;
        state.requisition += reward;
        lines.push_back(std::string("Papa Bear: General Guba ") +
                        (state.gubaFate == 1 ? "is in our hands, alive. Outstanding work." : "is dead.") + " (+" +
                        std::to_string(reward) + " requisition)");
        // his command in disarray: no counterattacks, no attacks of his
        // for a while (those forming up go home), his reserves cut, his
        // reinforcements half-size for longer
        state.eastLeaderlessUntil = state.turn + 1 + GubaLeaderlessTurns;
        state.eastReinforceSlowUntil = std::max(state.eastReinforceSlowUntil, state.turn + 1 + GubaReinforceSlowTurns);
        int sentHome = 0, reserveCut = 0;
        for (Unit& u : state.units)
        {
            if (u.side != Side::East || u.strength <= 0)
            {
                continue;
            }
            if (u.kind == UnitKind::Counterattack)
            {
                if (Unit* refuge = NearestGarrison(state, u.pos, -1))
                {
                    refuge->strength += u.strength;
                }
                sentHome += u.strength;
                u.strength = 0;
            }
            else if (u.kind == UnitKind::Reserve)
            {
                const int cut = int(float(u.strength) * GubaReserveCut);
                u.strength -= cut;
                reserveCut += cut;
            }
        }
        state.eastProng.staging = -1;
        state.eastProng.targets.clear();
        state.eastProng.readyTurn = -1;
        state.offensive.counterFrom = -1;
        lines.push_back("Without their commander the East's forces are in disarray: no counterattacks or attacks of theirs "
                        "for " + std::to_string(GubaLeaderlessTurns) + " turns" +
                        (sentHome > 0 ? " (" + std::to_string(sentHome) + " men forming up to counterattack go home)" : "") +
                        ", their reserves cut by " + std::to_string(reserveCut) + " men, and their reinforcements "
                        "half-size for " + std::to_string(GubaReinforceSlowTurns) + " turns.");
    }

    // the command post's documents and radio logs: every garrison within 3 km
    // of the objective pinned down (its strength known to a couple of men)
    if (result.documents)
    {
        int pinned = 0;
        for (const Unit& u : state.units)
        {
            if (u.side != Side::East || u.strength <= 0 || u.siteId < 0 || u.siteId == offer.siteId ||
                Distance(u.pos, offer.objective) > Vicinity)
            {
                continue;
            }
            Intel* i = nullptr;
            for (Intel& existing : state.intel)
            {
                i = existing.unitId == u.id ? &existing : i;
            }
            if (!i)
            {
                state.intel.push_back(Intel{});
                i = &state.intel.back();
                i->unitId = u.id;
                i->kind = u.kind;
            }
            i->pos = u.pos;
            i->low = std::max(1, u.strength - 1);
            i->high = u.strength + 1;
            i->confidence = std::max(i->confidence, 0.75f);
            i->turn = state.turn + 1;
            i->seenAt = state.minutes;
            pinned++;
        }
        lines.push_back("Documents from the command post: " + std::to_string(pinned) + " garrison" +
                        (pinned == 1 ? "" : "s") + " within 3 km pinned down.");
    }
    if (result.campPapers)
    {
        int found = 0;
        for (FieldPosition& p : state.positions)
        {
            if (p.side == Side::East && !p.known && Distance(p.pos, offer.objective) <= Vicinity)
            {
                p.known = true;
                found++;
            }
        }
        lines.push_back("Papers from his patrol camp: " +
                        (found == 0 ? std::string("patrol routes, and no position of his near there we did not know of")
                                    : std::to_string(found) + (found == 1 ? " position" : " positions") + " of his within 3 km given away") +
                        ".");
    }
    if (offer.type == MissionType::Recon)
    {
        if (result.report.empty())
        {
            lines.push_back("No recon report was sent: intel goes on what the team saw.");
        }
        else
        {
            const int right = ReportRightLines(result);
            lines.push_back("Recon report: " + std::to_string(right) + " of " +
                            std::to_string(result.report.size()) + " lines roughly right (+" +
                            std::to_string(ReportReward * std::min(right, ReportPaidLines)) + " requisition).");
        }
    }
    if (result.alerted)
    {
        lines.push_back("The team was seen and the garrison warned (-" + std::to_string(AlertPenalty) +
                        " requisition).");
    }

    // the commotion: the patrols on the roads round the objective are
    // reinforced (by 2 after an assault, by 1 when the team was seen, up to
    // 8), and with fewer than 2 of them a new one comes out on the road
    // between the two enemy-held towns nearest the objective
    const int stepUp = offer.type == MissionType::Assault ? 2 : result.alerted ? 1 : 0;
    if (stepUp > 0)
    {
        int nearby = 0;
        bool stepped = false;
        for (Unit& u : state.units)
        {
            if (u.side != Side::East || u.kind != UnitKind::Patrol || u.strength <= 0 ||
                Distance(ClosestOnRoad(u.pos, u.route, offer.objective), offer.objective) > Vicinity)
            {
                continue;
            }
            nearby++;
            const int before = u.strength;
            u.strength = std::min(MaxPatrolStrength, u.strength + stepUp);
            stepped = stepped || u.strength > before;
        }
        if (nearby < 2)
        {
            std::vector<const Site*> held;
            for (const Site& site : state.sites)
            {
                if (site.owner == Side::East && site.kind != SiteKind::Hill && site.id != offer.siteId &&
                    Distance(site.pos, offer.objective) <= Vicinity)
                {
                    held.push_back(&site);
                }
            }
            std::sort(held.begin(), held.end(), [&](const Site* a, const Site* b)
                      { return Distance(a->pos, offer.objective) < Distance(b->pos, offer.objective); });
            if (held.size() >= 2 && Distance(held[0]->pos, held[1]->pos) <= MaxPatrolRoad)
            {
                const Pos from = held[0]->pos, to = held[1]->pos;
                Unit& patrol = AddUnit(state, Side::East, UnitKind::Patrol, RandInt(state, 4, 6), Towards(from, to, 200), -1);
                patrol.route = Towards(to, from, 200);
                stepped = true;
            }
        }
        if (stepped)
        {
            lines.push_back("The enemy has stepped up its patrols round " + siteName + ".");
        }
    }

    // the East's defences: the lines round a town taken fall back with its
    // garrison; commotion strengthens those near the fight; and with the
    // war going against it (posture 2) every town held in strength digs in
    // in its treelines, towards our nearest base
    if (offer.special ? result.alerted : offer.type != MissionType::Recon || result.alerted)
    {
        state.lastFight = offer.objective;
        state.lastFightAt = offer.start + result.minutes;
    }
    {
        Unit* refuge = nullptr;
        for (Unit& u : state.units)
        {
            const Site* guarded = u.kind == UnitKind::DefenceLine ? state.FindSite(u.guards) : nullptr;
            if (u.kind != UnitKind::DefenceLine || u.strength <= 0)
            {
                continue;
            }
            if (!guarded || guarded->owner != Side::East)
            {
                // to the nearest East garrison
                float best = 1e9f;
                refuge = nullptr;
                for (Unit& g : state.units)
                {
                    if (g.side == Side::East && g.strength > 0 && g.siteId >= 0 && Distance(g.pos, u.pos) < best)
                    {
                        best = Distance(g.pos, u.pos);
                        refuge = &g;
                    }
                }
                if (refuge)
                {
                    refuge->strength += u.strength;
                }
                u.strength = 0;
                continue;
            }
            if (stepUp > 0 && Distance(u.pos, offer.objective) <= Vicinity)
            {
                u.strength = std::min(MaxDefenceLine, u.strength + stepUp / 2 + 1);
            }
        }
    }
    state.mostTaken = std::max(state.mostTaken, SitesTaken(state));
    if (EnemyPosture(state) >= 2)
    {
        int dug = 0;
        const size_t count = state.units.size();
        for (size_t k = 0; k < count; k++)
        {
            const Unit garrison = state.units[k];
            const Site* site = garrison.siteId >= 0 ? state.FindSite(garrison.siteId) : nullptr;
            if (garrison.side != Side::East || garrison.strength < 8 || !site || site->kind == SiteKind::Hill)
            {
                continue;
            }
            const bool has = std::any_of(state.units.begin(), state.units.end(), [&](const Unit& u)
                                         { return u.kind == UnitKind::DefenceLine && u.guards == site->id && u.strength > 0; });
            if (has)
            {
                continue;
            }
            // towards the nearest of our sites; a city, the capital or a
            // strategic point holds two lines, either side of that
            const Site* ours = NearestOwned(state, site->pos, Side::West);
            const float toward = ours ? std::atan2(ours->pos.x - site->pos.x, ours->pos.z - site->pos.z) : 0.f;
            const bool big = site->kind == SiteKind::City || site->kind == SiteKind::Capital || site->features;
            const int lines2 = big ? 2 : 1;
            for (int l = 0; l < lines2; l++)
            {
                const int n = RandInt(state, 3, 4);
                if (state.units[k].strength - n < 4)
                {
                    break;
                }
                const float a = toward + (lines2 == 1 ? 0.f : (l == 0 ? -0.6f : 0.6f));
                const Pos at{site->pos.x + DefenceLineOut * std::sin(a), site->pos.z + DefenceLineOut * std::cos(a)};
                state.units[k].strength -= n;
                Unit& line = AddUnit(state, Side::East, UnitKind::DefenceLine, n, at, -1);
                line.guards = site->id;
                dug++;
            }
        }
        if (dug > 0)
        {
            lines.push_back("Word is the enemy is digging in: defence lines in the treelines round its towns.");
        }
    }

    if (!offer.special) // (what comes in every turn)
    {
        int fromSites = 0;
        for (const Site& held : state.sites)
        {
            fromSites += held.owner == Side::West ? SiteManpowerPerTurn(held.features) : 0;
        }
        // (our command track lost: replacements halved for a while)
        // (and our HQ camp hit by a Scud: fewer till it is set up again)
        const float camp = HqReplacements(state);
        const int replacements = int(camp * float((ManpowerPerTurn + fromSites) / (WestReinforceSlow(state) ? 2 : 1)) + 0.5f);
        state.manpower += replacements;
        lines.push_back("Replacements have come in: +" + std::to_string(replacements) + " manpower (" +
                        std::to_string(fromSites) + " from the sites held" +
                        (WestReinforceSlow(state) ? ", halved: our command track lost" : "") +
                        (camp < 1 ? ", fewer while the HQ camp recovers from the Scud" : "") + ").");
    }

    // the strategic points held: the port's and the base's trickle, and what
    // is seen from the high ground (every garrison within 3 km observed)
    // the enemy seen from high ground we hold: its units, as of now
    auto observe = [&](Pos from, float view, const std::string& name)
    {
        int observed = 0;
        for (const Unit& u : state.units)
        {
            if (u.side != Side::East || u.strength <= 0 || Distance(u.pos, from) > view)
            {
                continue;
            }
            Intel* i = nullptr;
            for (Intel& existing : state.intel)
            {
                i = existing.unitId == u.id ? &existing : i;
            }
            if (!i)
            {
                state.intel.push_back(Intel{});
                i = &state.intel.back();
                i->unitId = u.id;
            }
            i->kind = u.kind;
            i->pos = u.pos;
            i->low = std::max(1, u.strength - 1 - u.strength / 6);
            i->high = u.strength + 1 + u.strength / 6;
            i->turn = state.turn + 1;
            i->confidence = std::max(i->confidence, 0.8f);
            i->seenAt = offer.start + result.minutes;
            observed++;
        }
        if (observed > 0)
        {
            lines.push_back("Observed from " + name + ": " + std::to_string(observed) + " enemy unit" + (observed == 1 ? "" : "s") +
                            (view < HighGroundView ? "." : " within 3 km."));
        }
    };
    for (const Site& held : state.sites)
    {
        if (held.owner != Side::West || !held.features || offer.special)
        {
            continue;
        }
        if (held.features & FeaturePort)
        {
            state.requisition += PortRequisition;
            state.manpower += PortManpower;
            lines.push_back("The port at " + held.name + ": +" + std::to_string(PortRequisition) + " requisition, +" +
                            std::to_string(PortManpower) + " manpower.");
        }
        if (held.features & FeatureMilitaryBase)
        {
            state.manpower += BaseManpower;
            lines.push_back("The military base at " + held.name + ": +" + std::to_string(BaseManpower) +
                            " manpower.");
        }
        if (held.features & FeatureHighGround)
        {
            observe(held.pos, HighGroundView, held.name);
        }
    }
    for (const FieldPosition& p : state.positions)
    {
        if (!offer.special && p.side == Side::West && (p.kind == PositionKind::HillOutpost || p.kind == PositionKind::WoodedHill))
        {
            observe(p.pos, HighGroundView * p.ready, "our hilltop outpost at grid " + GridText(p.pos));
        }
    }

    // the air war: the crews down before this mission (the one it was for
    // as it went; ours left behind taken prisoner, theirs back to their
    // lines), then the aircraft it lost
    // (a special team's mission: they are still there to go for)
    for (const Downed& d : offer.special ? std::vector<Downed>() : state.downed)
    {
        int left = d.crew;
        if (d.id == offer.downedId && offer.type == MissionType::Rescue)
        {
            left -= result.crewRescued + result.crewKilled;
            if (result.crewRescued > 0)
            {
                lines.push_back(std::to_string(result.crewRescued) + " of the " + d.aircraft + " crew brought out (+" +
                                std::to_string(RescueManpower) + " manpower).");
            }
            if (result.crewKilled > 0)
            {
                lines.push_back(std::to_string(result.crewKilled) + " of the " + d.aircraft + " crew killed.");
            }
        }
        else if (d.id == offer.downedId && offer.type == MissionType::Hunt)
        {
            left -= result.crewCaptured + result.crewKilled;
            if (result.crewCaptured > 0)
            {
                lines.push_back(std::to_string(result.crewCaptured) + " of the enemy " + d.aircraft +
                                " crew taken prisoner.");
                // what they tell us: every garrison within 3 km of where they came down
                int pinned = 0;
                for (const Unit& u : state.units)
                {
                    if (u.side != Side::East || u.strength <= 0 || u.siteId < 0 || Distance(u.pos, d.pos) > Vicinity)
                    {
                        continue;
                    }
                    Intel& i = IntelOn(state, u);
                    i.low = std::max(1, u.strength - 1);
                    i.high = u.strength + 1;
                    i.confidence = std::max(i.confidence, 0.75f);
                    i.turn = state.turn + 1;
                    i.seenAt = state.minutes;
                    pinned++;
                }
                if (pinned > 0)
                {
                    lines.push_back("They talk: " + std::to_string(pinned) + " garrison" + (pinned == 1 ? "" : "s") +
                                    " within 3 km pinned down.");
                }
            }
            if (result.crewKilled > 0)
            {
                lines.push_back(std::to_string(result.crewKilled) + " of the enemy " + d.aircraft + " crew killed.");
            }
        }
        else if (UnattendedCrew(state, d, lines))
        {
            left = 0; // (others went, and got to them)
        }
        if (left <= 0)
        {
            continue;
        }
        if (d.side == Side::West)
        {
            if (Unit* holder = NearestGarrison(state, d.pos, -1); holder && holder->siteId >= 0)
            {
                bool added = false;
                for (Prisoners& p : state.prisoners)
                {
                    if (p.siteId == holder->siteId)
                    {
                        p.count += left;
                        added = true;
                    }
                }
                if (!added)
                {
                    state.prisoners.push_back({holder->siteId, left});
                }
                const Site* held = state.FindSite(holder->siteId);
                lines.push_back(std::to_string(left) + " of the " + d.aircraft + " crew taken prisoner: held at " +
                                (held ? held->name : std::string("an enemy garrison")) + ".");
            }
            else
            {
                lines.push_back("The " + d.aircraft + " crew is missing.");
            }
        }
        else
        {
            lines.push_back("The enemy " + d.aircraft + " crew got back to their lines.");
        }
        state.eastAlertUntil = state.turn + 1 + EastAlertTurns;
        lines.push_back("What they saw is known to the enemy: its garrisons are on alert.");
    }
    if (!offer.special)
    {
        state.downed.clear();
    }
    for (const MissionResult::AircraftDown& a : result.aircraftDown)
    {
        int& fleet = a.side == Side::West ? state.westAir : state.eastAir;
        fleet = a.cas ? fleet : std::max(0, fleet - 1);
        lines.push_back(a.side == Side::West ? "Our " + a.aircraft + " was lost" + (a.crew > 0 ? ": " + std::to_string(a.crew) +
                                                                                               " of its crew alive on the ground."
                                                                                         : ", with its crew.")
                                             : "An enemy " + a.aircraft + " was brought down" +
                                                   (a.crew > 0 ? ": " + std::to_string(a.crew) + " of its crew alive on the ground."
                                                               : "."));
        if (a.crew > 0)
        {
            state.downed.push_back({state.nextId++, a.side, a.pos, a.crew, offer.start + result.minutes, a.aircraft});
            state.cutscenes.push_back({CutsceneKind::CrashSite, a.side, a.pos, a.crew, a.aircraft});
        }
    }
    // prisoners freed with the site they were held at
    if (offer.type == MissionType::Assault && result.objectiveDone)
    {
        for (Prisoners& p : state.prisoners)
        {
            const auto stage = std::find(offer.stages.begin(), offer.stages.end(), p.siteId);
            const bool taken = offensive ? stage != offer.stages.end() && stage - offer.stages.begin() < result.stagesTaken
                                         : p.siteId == offer.siteId;
            if (taken && p.count > 0)
            {
                lines.push_back(std::to_string(p.count) + " of our aircrew freed at " + siteName + " (+" +
                                std::to_string(p.count * FreedManpower) + " manpower).");
                state.manpower += p.count * FreedManpower;
                p.count = 0;
            }
        }
        state.prisoners.erase(std::remove_if(state.prisoners.begin(), state.prisoners.end(),
                                             [](const Prisoners& p) { return p.count <= 0; }),
                              state.prisoners.end());
    }
    // replacements, one every few turns, up to what each side can keep
    if (!offer.special && (state.turn + 1) % AirReplaceTurns == 0)
    {
        if (state.westAir < AirCap(state, Side::West))
        {
            state.westAir++;
            lines.push_back("A replacement Cobra joins the task force (" + std::to_string(state.westAir) + " in all).");
        }
        if (state.eastAir < AirCap(state, Side::East))
        {
            state.eastAir++;
        }
    }

    // rank: what the mission earned less what it cost; a promotion at the
    // threshold (told of before the next mission), no demotion
    {
        int earned = 0, lost = 0;
        RankPointsFor(offer, result, earned, lost);
        const int before = state.rank;
        state.rankPoints = std::max(0, state.rankPoints + earned - lost);
        while (state.rank < RankCount - 1 && state.rankPoints >= RankThreshold(state.rank))
        {
            state.rankPoints -= RankThreshold(state.rank);
            state.rank++;
        }
        if (state.rank == RankCount - 1)
        {
            state.rankPoints = 0;
        }
        if (earned > 0 || lost > 0)
        {
            lines.push_back("Rank points " + std::string(earned - lost >= 0 ? "+" : "") + std::to_string(earned - lost) +
                            (state.rank < RankCount - 1 ? " (" + std::to_string(state.rankPoints) + " of " +
                                                              std::to_string(RankThreshold(state.rank)) + " toward " +
                                                              RankName(state.rank + 1) + ")."
                                                        : "."));
        }
        if (state.rank > before)
        {
            state.promotedTo = state.rank;
            lines.push_back(std::string("Promoted to ") + RankName(state.rank) + ".");
        }
    }

    // what the enemy commander learns of how we fight (AdaptationOf)
    {
        CampaignState::Lessons& l = state.lessons;
        const int hour = ClockAt(state, offer.start).hour;
        const bool night = hour >= 20 || hour < 6;
        l.reconSpotted += offer.type == MissionType::Recon && result.alerted ? 1 : 0;
        l.nightAssaults += offer.type == MissionType::Assault && night && !offer.landing ? 1 : 0;
        l.heavyGuns += offer.m2Team && offer.deltaKind == int(DeltaKind::M2) && offer.teamPlan[DeltaTeam].vehicle < 0 ? 1 : 0;
        l.counterattacksFailed += offer.type == MissionType::Defend && result.objectiveDone ? 1 : 0;
        for (const MissionResult::AircraftDown& a : result.aircraftDown)
        {
            l.aircraftLost += a.side == Side::East ? 1 : 0;
        }
        state.offensive.recentLosses = state.offensive.recentLosses * 2 / 3 + std::max(0, result.friendlyLost) +
                                       std::max(0, result.supportLost) + int(result.wounded.size());
        l.armourSeen += offer.squadVehicle >= 0 ||
                                (offer.type == MissionType::Assault && !offer.landing && SitesHeld(state) >= ArmourSitesHeld)
                            ? 1
                            : 0;
    }

    // close air support: the aircraft lost sit out the next assaults
    if (offer.type == MissionType::Assault)
    {
        for (int& n : state.casGrounded)
        {
            n = std::max(0, n - 1);
        }
    }
    for (int lost : result.casLost)
    {
        if (lost >= 0 && lost < CasAircraftCount)
        {
            state.casGrounded[lost] = CasGroundedAssaults;
            lines.push_back(std::string("Our ") + CasName(CasAircraft(lost)) + " was lost: -" +
                            std::to_string(CasLossRequisition) + " requisition, -" + std::to_string(CasLossManpower) +
                            " manpower; it sits out the next " + std::to_string(CasGroundedAssaults) + " assaults.");
        }
    }

    const int points = RequisitionFor(offer, result);
    state.requisition += points;
    state.requisition = std::max(0, state.requisition);
    lines.push_back("Requisition " + std::string(points >= 0 ? "+" : "") + std::to_string(points) + " (total " +
                    std::to_string(state.requisition) + ").");

    // destroyed units leave the war and the intel
    state.intel.erase(std::remove_if(state.intel.begin(), state.intel.end(),
                                     [&](const Intel& i)
                                     {
                                         const Unit* u = state.FindUnit(i.unitId);
                                         return !u || u->strength <= 0;
                                     }),
                      state.intel.end());
    state.units.erase(std::remove_if(state.units.begin(), state.units.end(),
                                     [&](const Unit& u) { return u.strength <= 0 && u.id != state.playerUnitId; }),
                      state.units.end());

    {
        const std::vector<std::string> supply = UpdateSupply(state);
        lines.insert(lines.end(), supply.begin(), supply.end());
    }
    if (!offer.special)
    {
        ProngAfterMission(state, offer, result, lines);
        OffensivePlan(state, lines);
        WestProngPlan(state, lines);
    }
    // operations points: each turn's, the sites taken, what the team learned
    {
        int points = (offer.special ? 0 : OpsPerTurn) + OpsForIntel(offer, result);
        for (const Site& s : state.sites)
        {
            if (s.owner == Side::West && std::find(owned.begin(), owned.end(), s.id) == owned.end())
            {
                points += OpsForSite + (s.features ? OpsForStrategic : 0);
            }
        }
        SpecialBack(state, offer, result, lines); // (paid for, its losses, its men back on their roster)
        state.between.points += points;
        if (points > 0)
        {
            lines.push_back("Operations points +" + std::to_string(points) + " (total " + std::to_string(state.between.points) + ").");
        }
    }
    // enemy taken prisoner (an aircrew, his recon, saboteurs, General Guba):
    // brought into our camp (a cutscene, the owner 11-28)
    {
        const bool caught = result.crewCaptured > 0 &&
                            (offer.type == MissionType::Hunt || offer.type == MissionType::Intercept ||
                             offer.type == MissionType::Saboteurs);
        const Site* base = state.FindSite(state.baseSiteId);
        if (caught && base) // (General Guba: his own cutscene)
        {
            const std::string who = result.commander == 1                 ? "General Guba"
                                    : offer.type == MissionType::Hunt      ? "an enemy aircrew"
                                    : offer.type == MissionType::Saboteurs ? "Spetsnaz saboteurs"
                                                                           : "an enemy recon patrol";
            state.cutscenes.push_back({CutsceneKind::Prisoners, Side::East, base->pos,
                                       std::max(1, result.crewCaptured + (result.commander == 1 ? 1 : 0)), who});
        }
    }
    // (a special team's is extra: the turn goes on)
    state.turn += offer.special ? 0 : 1;
    // (an operation: what the hard mode counts; a recon is not one, the owner 11-28)
    state.operations += offer.type == MissionType::Recon || offer.special ? 0 : 1;
    // the clock: the mission itself, then rest before the next one is planned
    const int64_t before = state.minutes;
    const int64_t end = std::max(state.minutes, offer.start) + std::max(0, result.minutes);
    state.minutes = end + (offer.special ? 0 : offer.type != MissionType::Recon ? RestAfterAssault : RestAfterRecon);
    // reports grow stale by the hour; the ones this mission refreshed count from when they were seen
    for (Intel& i : state.intel)
    {
        const int64_t since = i.turn >= state.turn ? state.minutes - std::max(i.seenAt, before) : state.minutes - before;
        i.confidence = std::max(0.05f, i.confidence * std::pow(HourlyIntelDecay, float(since) / 60.f));
    }
    ReturnWounded(state, lines);
    const std::string stamp = ClockText(state, end);
    for (const std::string& line : lines)
    {
        state.log.push_back(stamp + ": " + line);
    }
    return lines;
}

// --- his armour -------------------------------------------------------------------

const char* EnemyVehicleClass(EnemyVehicle v)
{
    static const char* const classes[] = {"Ural", "BMP", "BMP2", "T72"};
    return classes[std::clamp(int(v), 0, EnemyVehicleKinds - 1)];
}

const char* EnemyVehicleName(EnemyVehicle v)
{
    static const char* const names[] = {"truck", "BMP-1", "BMP-2", "T-72"};
    return names[std::clamp(int(v), 0, EnemyVehicleKinds - 1)];
}

std::vector<EnemyVehicle> CounterattackVehicles(const CampaignState& state)
{
    using V = EnemyVehicle;
    static const std::vector<V> ladder[] = {{V::Truck},          {V::Truck},        {V::Truck, V::BMP1},
                                            {V::BMP1, V::BMP1},  {V::BMP1, V::BMP2}, {V::BMP2, V::BMP2},
                                            {V::BMP2, V::T72},   {V::T72, V::T72}};
    const int step = std::clamp(state.armour.counterattacks - 1, 0, int(std::size(ladder)) - 1);
    // (the player's rank: PFC trucks, SPC BMP-1s, Cpl. BMP-2s, Sgt. tanks)
    const int heaviest = std::clamp(state.rank, 0, 3);
    int stock[EnemyVehicleKinds];
    std::copy(std::begin(state.armour.stock), std::end(state.armour.stock), stock);
    std::vector<V> vehicles;
    for (V v : ladder[step])
    {
        int k = std::min(int(v), heaviest);
        while (k > 0 && stock[k] <= 0)
        {
            k--; // (none left: the next lighter)
        }
        stock[k]--;
        vehicles.push_back(V(k));
    }
    return vehicles;
}

bool ArmourCautious(const CampaignState& state)
{
    return state.armour.recentLosses >= ArmourCautiousLosses;
}

std::vector<std::string> ArmourBack(CampaignState& state, const std::vector<std::pair<int, int>>& vehicles)
{
    CampaignState::ArmourPool& pool = state.armour;
    std::vector<std::string> lines;
    int losses = 0;
    std::string destroyed, damaged, abandoned;
    auto add = [](std::string& list, const char* name) { list += (list.empty() ? "" : ", ") + std::string(name); };
    for (const auto& [kind, fate] : vehicles)
    {
        if (kind <= int(EnemyVehicle::Truck) || kind >= EnemyVehicleKinds)
        {
            continue; // (trucks: he has plenty)
        }
        const char* name = EnemyVehicleName(EnemyVehicle(kind));
        if (fate == int(VehicleFate::Destroyed))
        {
            pool.stock[kind] = std::max(0, pool.stock[kind] - 1);
            pool.lost[kind]++;
            losses++;
            add(destroyed, name);
        }
        else if (fate == int(VehicleFate::Abandoned))
        {
            pool.stock[kind] = std::max(0, pool.stock[kind] - 1);
            pool.abandoned[kind]++;
            losses++;
            add(abandoned, name);
        }
        else if (fate == int(VehicleFate::Damaged))
        {
            pool.stock[kind] = std::max(0, pool.stock[kind] - 1);
            pool.repairs.push_back({kind, state.turn + 1 + ArmourRepairTurns});
            losses++;
            add(damaged, name);
        }
    }
    pool.recentLosses = pool.recentLosses * 2 / 3 + losses;
    if (!destroyed.empty())
    {
        lines.push_back("Enemy armour destroyed: " + destroyed + ".");
    }
    if (!damaged.empty())
    {
        lines.push_back("Enemy armour damaged and gone back for repair: " + damaged + ".");
    }
    if (!abandoned.empty())
    {
        lines.push_back("Enemy armour abandoned by its crew, now ours: " + abandoned + ".");
    }
    if (losses > 0 && ArmourCautious(state))
    {
        lines.push_back("He has lost armour lately: expect it to hang back next time, in sight but out of reach.");
    }
    return lines;
}

namespace
{
// Each enemy turn: vehicles repaired back in his stock, and new ones while
// he holds a military base.
void ArmourTurn(CampaignState& state)
{
    CampaignState::ArmourPool& pool = state.armour;
    // (his vehicle pool: gone, neither; being set up, less of both, and the
    // repairs from half up)
    const float ready = SingleReady(state, Side::East, PositionKind::VehiclePool);
    if (ready == 0)
    {
        return;
    }
    const bool repairs = ready < 0 || ready >= 0.5f;
    for (auto it = pool.repairs.begin(); it != pool.repairs.end();)
    {
        if (repairs && state.turn >= it->second)
        {
            pool.stock[it->first] = std::min(ArmourStockMax[it->first], pool.stock[it->first] + 1);
            it = pool.repairs.erase(it);
        }
        else
        {
            ++it;
        }
    }
    const bool base = std::any_of(state.sites.begin(), state.sites.end(), [](const Site& s)
                                  { return s.owner == Side::East && (s.features & FeatureMilitaryBase); });
    if (base)
    {
        static const int every[] = {0, 2, 5, 8};
        for (int k = 1; k < EnemyVehicleKinds; k++)
        {
            if (state.turn % every[k] == 0 && (ready < 0 || ready >= 1 || Rand01(state) < ready))
            {
                pool.stock[k] = std::min(ArmourStockMax[k], pool.stock[k] + 1);
            }
        }
    }
}
} // namespace

namespace
{
float Prize(const CampaignState& state, const Site& s);
} // namespace

// --- the enemy's turn ---------------------------------------------------------

const Unit* PendingCounterattack(const CampaignState& state)
{
    for (const Unit& u : state.units)
    {
        if (u.kind == UnitKind::Counterattack && u.strength > 0)
        {
            return &u;
        }
    }
    return nullptr;
}

namespace
{
// Men a garrison can send away and still hold its ground.
int Spare(const CampaignState& state, const Unit& g)
{
    if (g.morale < 1)
    {
        return 0; // (cut off: it holds what it has)
    }
    if (Shaken(state, g.id))
    {
        return 0; // (shelled, or its officer dead)
    }
    return std::max(0, g.strength - std::max(4, g.startStrength / 2));
}

bool EastGarrison(const CampaignState& state, const Unit& u)
{
    const Site* site = u.side == Side::East && u.strength > 0 && u.siteId >= 0 ? state.FindSite(u.siteId) : nullptr;
    return site && site->owner == Side::East;
}

int OursWithin(const CampaignState& state, Pos at, float metres)
{
    int n = 0;
    for (const Site& site : state.sites)
    {
        n += site.owner == Side::West && Distance(site.pos, at) <= metres;
    }
    return n;
}

// A site of ours close enough to see men moving at `at`: within 1.5 km, or
// the high ground's 3 km.
bool Watched(const CampaignState& state, Pos at)
{
    for (const Site& site : state.sites)
    {
        if (site.owner == Side::West &&
            Distance(site.pos, at) <= (site.features & FeatureHighGround ? HighGroundView : 1500.f))
        {
            return true;
        }
    }
    return PositionWatches(state, Side::West, at);
}

struct EnemyMove
{
    enum Kind
    {
        Counterattack,
        Reinforce,
        GiveUp,
    } kind = Reinforce;
    float score = 0;
    int site = -1;   // the ground it is about
    int source = -1; // a reinforcement's garrison (unit id)
    int men = 0;
};

// The garrisons that would send men to a counterattack on `site`, nearest
// first, as many as it takes; the men found.
int CounterattackForce(const CampaignState& state, const Site& site, int cap, std::vector<std::pair<int, int>>* taken)
{
    // (his command post near it: men from further off)
    const float reach =
        CounterattackReach * (1 + 0.25f * PositionReady(state, Side::East, PositionKind::CommandPost, site.pos, CommandReach));
    std::vector<const Unit*> near;
    for (const Unit& g : state.units)
    {
        if (EastGarrison(state, g) && Spare(state, g) > 0 && Distance(g.pos, site.pos) <= reach)
        {
            near.push_back(&g);
        }
    }
    std::sort(near.begin(), near.end(), [&](const Unit* a, const Unit* b)
              { return Distance(a->pos, site.pos) < Distance(b->pos, site.pos); });
    int men = 0;
    for (const Unit* g : near)
    {
        const int n = std::min(Spare(state, *g), cap - men);
        if (n <= 0)
        {
            break;
        }
        men += n;
        if (taken)
        {
            taken->push_back({g->id, n});
        }
    }
    return men;
}

// His going at a position of ours he knows of (PositionMissions.hpp): not with a
// counterattack pending, nor leaderless; at least as many men as hold it.
void PositionMuster(CampaignState& state, std::vector<std::string>& lines)
{
    if (PendingCounterattack(state) || EastLeaderless(state))
    {
        return;
    }
    for (const FieldPosition& p : state.positions)
    {
        if (p.side != Side::West || !p.known || p.leaving)
        {
            continue;
        }
        Site at; // (the position as a site, for who can get there)
        at.id = -1;
        at.pos = p.pos;
        const int cap = std::clamp(p.strength * 3 / 2, PositionAttackMin, PositionAttackMax);
        std::vector<std::pair<int, int>> taken;
        const int men = CounterattackForce(state, at, cap, &taken);
        if (men < std::max(PositionAttackMin, std::min(p.strength, PositionAttackMax)) ||
            Rand01(state) >= PositionAttackChance + 0.1f * EnemyPosture(state))
        {
            continue;
        }
        Pos from{};
        for (const auto& [id, n] : taken)
        {
            Unit* g = state.FindUnit(id);
            g->strength -= n;
            from.x += g->pos.x * n / men;
            from.z += g->pos.z * n / men;
        }
        Unit& attack = AddUnit(state, Side::East, UnitKind::Counterattack, men, Towards(p.pos, from, CounterattackFormUp), -1);
        attack.guards = PositionTarget(p.id);
        const int low = std::max(1, int(men * 0.75f)), high = int(std::ceil(men * 1.25f));
        Report(state, attack, low, high, 0.7f);
        lines.push_back("Papa Bear: the enemy is forming up to attack " + PositionPlace(p) + ": " + RangeText(low, high) +
                        " men.");
        return; // (one at a time)
    }
}

// A helicopter sent without the player, now and then lost.
void UnattendedAirLoss(CampaignState& state, const Unattended& u, bool won, std::vector<std::string>& lines)
{
    if (u.aircraft && state.westAir > 0 && Rand01(state) < (won ? 0.04f : 0.12f))
    {
        state.westAir--;
        lines.push_back("Papa Bear: the helicopter sent to help was shot down.");
    }
}

// His saboteurs and recon patrols the player did not go after: caught by what
// was sent, or not.
void UnattendedHunts(CampaignState& state, std::vector<std::string>& lines)
{
    const int lossCost = HeldFeature(state, FeatureHospital) ? HospitalLossCost : SupportLossCost;
    for (const Unattended& u : state.unattended)
    {
        if (u.type != MissionType::Saboteurs && u.type != MissionType::Intercept)
        {
            continue;
        }
        Unit* team = state.FindUnit(u.id);
        if (!team || team->strength <= 0 || u.chance <= 0)
        {
            continue;
        }
        const bool saboteurs = u.type == MissionType::Saboteurs;
        const bool caught = Rand01(state) < u.chance;
        // (a patrol not caught costs nothing; saboteurs fight)
        const int men = saboteurs ? RandInt(state, caught ? 1 : 2, 3) : caught ? RandInt(state, 0, 1) : 0;
        const int cost = men * OtherSquadLossCost(lossCost);
        state.manpower = std::max(0, state.manpower - cost);
        const std::string how = " (" + UnattendedForces(u) + (cost ? "; -" + std::to_string(cost) + " manpower" : std::string()) + ").";
        UnattendedAirLoss(state, u, caught, lines);
        if (!caught)
        {
            lines.push_back(saboteurs ? "The saboteurs got past our men without you" + how
                                      : "The enemy recon patrol slipped away from our men" + how);
            continue;
        }
        lines.push_back(saboteurs ? "Our men stopped the saboteurs without you" + how
                                  : "Our men caught the enemy recon patrol without you" + how);
        // (stopped: counts towards his giving up, as when the player does it)
        if (saboteurs)
        {
            state.saboteursStopped[team->guards]++;
        }
        else if (const int to = team->guards >= 0 ? team->guards : -2 - team->guards; to >= 0)
        {
            state.scoutsStopped[to]++;
        }
        team->strength = 0;
    }
}

// ... and nobody went to help: its own men, and what was sent, against them.
void PositionAttacked(CampaignState& state, Unit& attack, int id, int lossCost, std::vector<std::string>& lines)
{
    const int came = attack.strength;
    int back = came;
    if (const FieldPosition* p = FindFieldPosition(state, id); p && p->side == Side::West && p->known)
    {
        const std::string place = PositionPlace(*p);
        const int men = p->strength;
        // (dug in, behind its guns, and what we send: Unattended)
        const Unattended u = UnattendedFor(state, attack.id);
        const bool held = Rand01(state) < u.chance;
        UnattendedAirLoss(state, u, held, lines);
        const int lost = held ? std::min(men - 1, 1 + int(Rand01(state) * men * 0.4f)) : men - men / 3;
        const int cost = lost * lossCost;
        state.manpower = std::max(0, state.manpower - cost);
        back = held ? came / 2 : came - std::min(came - 1, men / 3);
        lines.push_back("Papa Bear: " + place + (held ? " held against " : " fell to ") + std::to_string(came) + " enemy (" +
                        UnattendedForces(u) + "; -" + std::to_string(cost) + " manpower).");
        if (held)
        {
            PositionHeld(state, id, men - lost);
        }
        else
        {
            const std::vector<std::string> more = PositionLost(state, id, Side::East);
            lines.insert(lines.end(), more.begin(), more.end());
        }
    }
    if (Unit* refuge = NearestGarrison(state, attack.pos, -1))
    {
        refuge->strength += back;
    }
    attack.strength = 0;
}

std::vector<EnemyMove> EnemyMoves(CampaignState& state, const std::vector<int>& actedOn)
{
    std::vector<EnemyMove> moves;
    auto acted = [&](int site) { return std::find(actedOn.begin(), actedOn.end(), site) != actedOn.end(); };
    auto noise = [&] { return 0.75f + 0.5f * Rand01(state); };

    // counterattack: the sites of ours it can muster enough against
    // (and the reserves at his main camp)
    const float reserves = SingleReady(state, Side::East, PositionKind::MainCamp);
    const int cap = std::min(CounterattackMax, 12 + 2 * std::max(SitesTaken(state), state.mostTaken) +
                                                   int(4 * std::max(reserves, 0.f)));
    if (!PendingCounterattack(state) && state.turn - state.lastCounterattackTurn >= CounterattackCooldown)
    {
        for (const Site& site : state.sites)
        {
            if (site.owner != Side::West || site.id == state.baseSiteId)
            {
                continue;
            }
            const int men = CounterattackForce(state, site, cap, nullptr);
            // (beaten off there before: not again with no more men, nor
            // once his men there have lost heart)
            if (men >= CounterattackMin && !GaveUpRetaking(state, site.id, men))
            {
                const float ratio = float(men) / CounterattackMin;
                const bool known = std::find(state.eastKnows.begin(), state.eastKnows.end(), site.id) != state.eastKnows.end();
                moves.push_back({EnemyMove::Counterattack,
                                 (known ? 1.4f : 1.f) * 1.5f * SiteValue(site.features) / 100.f * std::min(ratio, 3.f) * noise(),
                                 site.id, -1, men});
            }
        }
    }
    for (const Unit& g : state.units)
    {
        if (!EastGarrison(state, g) || acted(g.siteId))
        {
            continue;
        }
        const Site& site = *state.FindSite(g.siteId);
        const int close = OursWithin(state, g.pos, 2500);
        // give up what cannot be held: weak, ours close round it (or itself
        // half gone), and somewhere to go
        const bool depleted = g.strength * 2 <= g.startStrength;
        const bool cut = g.morale < 1;
        if (!site.features && site.kind != SiteKind::Capital && g.strength > Rearguard &&
            g.strength <= GiveUpMax + (cut ? 4 : 0) && close >= 1 && (close >= 2 || depleted || cut) &&
            NearestGarrison(state, g.pos, site.id))
        {
            moves.push_back({EnemyMove::GiveUp, (1.f + 0.3f * (close - 1) + (depleted ? 0.5f : 0.f)) * noise(), site.id, -1, 0});
            continue;
        }
        // reinforce the front: from the nearest garrison in the rear with men
        // to spare
        const int ceiling = std::max(ReinforceCap, g.startStrength);
        if (g.strength >= ceiling || OursWithin(state, g.pos, MaxReach) == 0 || cut)
        {
            continue;
        }
        const Unit* from = nullptr;
        for (const Unit& r : state.units)
        {
            if (&r != &g && EastGarrison(state, r) && Spare(state, r) >= 3 && OursWithin(state, r.pos, RearDistance) == 0 &&
                (!from || Distance(r.pos, g.pos) < Distance(from->pos, g.pos)))
            {
                from = &r;
            }
        }
        // (his command track lost: half-size reinforcements for a while)
        const int men = from ? std::min({Spare(state, *from), ceiling - g.strength, EastReinforceSlow(state) || reserves == 0 ? 3 : 6}) : 0;
        if (men >= 2)
        {
            const float gap = float(ceiling - g.strength) / ceiling;
            moves.push_back({EnemyMove::Reinforce,
                             SiteValue(site.features) / 100.f * (1.f + 0.5f * OursWithin(state, g.pos, MaxReach)) * (1.f + gap) * noise(),
                             site.id, from->id, men});
        }
    }
    std::sort(moves.begin(), moves.end(), [](const EnemyMove& a, const EnemyMove& b) { return a.score > b.score; });
    return moves;
}
} // namespace

std::vector<std::string> EnemyTurn(CampaignState& state)
{
    std::vector<std::string> lines;
    const int countersBefore = state.armour.counterattacks; // (his first: a cutscene)
    if (!state.landed)
    {
        return lines;
    }
    const int lossCost = HeldFeature(state, FeatureHospital) ? HospitalLossCost : SupportLossCost;
    ArmourTurn(state); // (his vehicles repaired, made good)
    ForgetGivenUp(state); // (a site of ours he holds again: a fresh start there)

    // what the player's mission left to the others (Apply's plan; none: as of now)
    if (state.unattended.empty())
    {
        state.unattended = PlanUnattended(state, nullptr);
    }
    // the counterattack nobody came to stop goes in
    for (size_t k = 0; k < state.units.size(); k++)
    {
        Unit& attack = state.units[k];
        if (attack.kind != UnitKind::Counterattack || attack.strength <= 0)
        {
            continue;
        }
        if (const int target = TargetPosition(attack); target >= 0)
        {
            PositionAttacked(state, attack, target, lossCost, lines);
            continue;
        }
        Site* site = state.FindSite(attack.guards);
        if (site && site->owner == Side::West)
        {
            // decided by strength (the owner 12-29: what we have there and can
            // send, Unattended), one of his multi-prong attacks or not
            const Unattended u = UnattendedFor(state, attack.id);
            const int came = attack.strength;
            const std::string name = site->name;
            const bool held = Rand01(state) < u.chance;
            const int men = held ? RandInt(state, 1, 3) : CounterattackHolders + u.teams;
            const int cost = men * OtherSquadLossCost(lossCost);
            state.manpower = std::max(0, state.manpower - cost);
            const std::string how = " (" + UnattendedForces(u) + " against " + std::to_string(came) + " men; -" +
                                    std::to_string(cost) + " manpower).";
            UnattendedAirLoss(state, u, held, lines);
            if (held)
            {
                if (Unit* refuge = NearestGarrison(state, attack.pos, -1))
                {
                    refuge->strength += came / 2;
                }
                lines.push_back(name + " held against his attack without you" + how);
                RetakeFailed(state, site->id, attack.startStrength, lines);
                // (a near thing: some of what was built there is gone)
                if (u.chance < 0.6f && Rand01(state) < 0.5f)
                {
                    UpgradeDamaged(state, site->id, lines);
                }
                attack.strength = 0;
                continue;
            }
            lines.push_back(name + " fell to his attack" + how);
            attack.strength = std::max(Rearguard, came - u.holders / 2);
            Occupy(state, attack, *site);
            // what he finds there: the supply routes by it, and by chance
            // where one of our assets is
            for (const Asset& a : OurAssets(state))
            {
                const bool by = a.kind == AssetKind::Convoy &&
                                std::any_of(state.roads.begin(), state.roads.end(), [&](const RoadLink& r)
                                            { return (r.a == site->id && (r.b == a.from || r.b == a.siteId)) ||
                                                     (r.b == site->id && (r.a == a.from || r.a == a.siteId)); });
                if (by && !AssetKnown(state, a))
                {
                    state.eastAssets.push_back(a.id);
                }
            }
            if (Rand01(state) < 0.4f)
            {
                for (const Asset& a : OurAssets(state))
                {
                    if (!AssetKnown(state, a))
                    {
                        state.eastAssets.push_back(a.id);
                        break;
                    }
                }
            }
        }
        else
        {
            // nothing left to attack: back to the nearest garrison
            if (Unit* refuge = NearestGarrison(state, attack.pos, -1))
            {
                refuge->strength += attack.strength;
            }
            attack.strength = 0;
        }
    }

    // the offensive's reserve, never sent in: it counterattacks the last
    // objective taken
    if (CampaignState::Offensive& off = state.offensive; off.counterFrom >= 0)
    {
        Unit* reserve = state.FindUnit(off.reserveId);
        Site* site = state.FindSite(off.counterFrom);
        if (reserve && reserve->strength > 0 && site && site->owner == Side::West && !EastLeaderless(state))
        {
            reserve->kind = UnitKind::Counterattack;
            state.armour.counterattacks++;
            reserve->guards = site->id;
            reserve->pos = reserve->route = Towards(site->pos, reserve->pos, CounterattackFormUp);
            state.lastCounterattackTurn = state.turn;
            const int men = reserve->strength;
            const int low = std::max(1, int(men * 0.75f)), high = int(std::ceil(men * 1.25f));
            Report(state, *reserve, low, high, 0.7f);
            lines.push_back("Papa Bear: the enemy's reserve is forming up to retake " + site->name + ": " +
                            RangeText(low, high) + " men, " + Km(Distance(site->pos, reserve->pos)) + " " +
                            Bearing(site->pos, reserve->pos) + " of it.");
        }
        else if (reserve && reserve->strength > 0)
        {
            if (Unit* refuge = NearestGarrison(state, reserve->pos, -1))
            {
                refuge->strength += reserve->strength;
            }
            reserve->strength = 0;
        }
        off.counterFrom = -1;
        off.reserveId = -1;
    }
    // his multi-prong attack: planned, massed, launched
    {
        const std::vector<std::string> prong = EastLeaderless(state) ? std::vector<std::string>() : EastProngTurn(state);
        lines.insert(lines.end(), prong.begin(), prong.end());
    }
    const int count = EnemyPosture(state) >= 1 ? 2 : 1;
    std::vector<int> actedOn;
    for (int m = 0; m < count; m++)
    {
        const std::vector<EnemyMove> moves = EnemyMoves(state, actedOn);
        if (moves.empty())
        {
            break;
        }
        const EnemyMove& move = moves.front();
        actedOn.push_back(move.site);
        Site* site = state.FindSite(move.site);
        // (his command leaderless, General Guba gone: no counterattack)
        if (move.kind == EnemyMove::Counterattack && EastLeaderless(state))
        {
            continue;
        }
        if (move.kind == EnemyMove::Counterattack)
        {
            const int cap = std::min(CounterattackMax, 12 + 2 * std::max(SitesTaken(state), state.mostTaken));
            std::vector<std::pair<int, int>> taken;
            const int men = CounterattackForce(state, *site, cap, &taken);
            // it forms up on the side its men come from
            Pos from{};
            for (const auto& [id, n] : taken)
            {
                Unit* g = state.FindUnit(id);
                g->strength -= n;
                from.x += g->pos.x * n;
                from.z += g->pos.z * n;
            }
            from = {from.x / men, from.z / men};
            const Pos at = Towards(site->pos, from, CounterattackFormUp);
            const std::string name = site->name;
            const Pos sitePos = site->pos;
            Unit& attack = AddUnit(state, Side::East, UnitKind::Counterattack, men, at, -1);
            state.armour.counterattacks++;
            attack.guards = move.site;
            state.lastCounterattackTurn = state.turn;
            const int low = std::max(1, int(men * 0.75f)), high = int(std::ceil(men * 1.25f));
            Report(state, attack, low, high, 0.7f);
            lines.push_back("Papa Bear: the enemy is forming up to retake " + name + ": " + RangeText(low, high) + " men, " +
                            Km(Distance(sitePos, at)) + " " + Bearing(sitePos, at) + " of it.");
        }
        else if (move.kind == EnemyMove::Reinforce)
        {
            Unit* from = state.FindUnit(move.source);
            Unit* to = const_cast<Unit*>(state.GarrisonOf(move.site));
            from->strength -= move.men;
            to->strength += move.men;
            if (Watched(state, to->pos))
            {
                Report(state, *to, std::max(1, to->strength - 2), to->strength + 2, 0.7f);
                lines.push_back("Our outposts saw about " + std::to_string(move.men) + " men move into " + site->name + ".");
            }
        }
        else
        {
            Unit* garrison = const_cast<Unit*>(state.GarrisonOf(move.site));
            Unit* refuge = NearestGarrison(state, garrison->pos, move.site);
            const int men = garrison->strength - Rearguard;
            garrison->strength = Rearguard;
            refuge->strength += men;
            // its treeline lines go with them
            for (Unit& line : state.units)
            {
                if (line.kind == UnitKind::DefenceLine && line.guards == move.site && line.strength > 0)
                {
                    refuge->strength += line.strength;
                    line.strength = 0;
                }
            }
            if (Watched(state, garrison->pos))
            {
                Report(state, *garrison, 1, Rearguard + 2, 0.7f);
                lines.push_back("Our outposts report the enemy pulling out of " + site->name + ", leaving a rearguard.");
            }
        }
    }

    // his teams nobody went after: what we sent instead
    UnattendedHunts(state, lines);
    state.unattended.clear();
    // his saboteurs: a team not stopped strikes; a new one put down (first: one team
    // of his a turn, and the saboteurs the rarer)
    {
        const std::vector<std::string> ops = EastLeaderless(state) ? std::vector<std::string>() : SpetsnazOps(state);
        lines.insert(lines.end(), ops.begin(), ops.end());
    }
    // his recon patrols: on their way, seen or not; a new one out
    {
        const std::vector<std::string> scouts = ScoutPatrols(state);
        lines.insert(lines.end(), scouts.begin(), scouts.end());
    }
    // his radar BRM-1Ks: what they tell him, and their signals
    {
        const std::vector<std::string> radars = RadarTurn(state);
        lines.insert(lines.end(), radars.begin(), radars.end());
    }
    // his guns on our positions he knows of
    {
        const std::vector<std::string> shelled = PositionShelling(state);
        lines.insert(lines.end(), shelled.begin(), shelled.end());
    }
    // ... or his men
    PositionMuster(state, lines);
    // (our HQ camp set up further: again a turn after it moved, longer after a hit)
    state.hqReady = state.hqReady + state.hqGain > 0.99f ? 1 : state.hqReady + state.hqGain;
    // his missile ship in: told once
    if (MissileShipIn(state) && !state.shipReported)
    {
        state.shipReported = true;
        lines.push_back("Papa Bear: a missile ship has tied up by " + state.FindSite(state.shipBerth.siteId)->name +
                        ". Its missiles keep our helicopters " + std::to_string(int(ShipAaRange / 1000)) +
                        " km away until it is dealt with.");
    }
    // his Scud on our base
    {
        const std::vector<std::string> scuds = EastLeaderless(state) ? std::vector<std::string>() : ScudStrikes(state);
        lines.insert(lines.end(), scuds.begin(), scuds.end());
    }
    // our HQ moved once he knows where it is (after a strike, MoveHq already)
    {
        const std::vector<std::string> moved = MoveHq(state, false);
        lines.insert(lines.end(), moved.begin(), moved.end());
    }
    // our multi-prong attack broken up: we have his to answer, a
    // counterattack on our staging site, or his saboteurs hit it
    if (CampaignState::ProngPlan& ours = state.westProng; ours.staging >= 0)
    {
        const bool attacked = std::any_of(state.units.begin(), state.units.end(), [&](const Unit& u)
                                          { return u.kind == UnitKind::Counterattack && u.strength > 0 && u.guards == ours.staging; });
        if (attacked || !state.eastProng.attacks.empty() || ours.hit)
        {
            const Site* staging = state.FindSite(ours.staging);
            lines.push_back("Papa Bear: with " +
                            std::string(ours.hit ? "his saboteurs' work" : attacked ? "his counterattack" : "his attacks") +
                            " to answer at " + (staging ? staging->name : std::string("our staging area")) +
                            ", our attack on two fronts is off.");
            ours.staging = -1;
            ours.targets.clear();
            ours.hit = false;
            ours.lastTurn = state.turn;
        }
    }
    // (a line pulled in, a force gone in: off the books, as Apply does)
    state.intel.erase(std::remove_if(state.intel.begin(), state.intel.end(),
                                     [&](const Intel& i)
                                     {
                                         const Unit* u = state.FindUnit(i.unitId);
                                         return !u || u->strength <= 0;
                                     }),
                      state.intel.end());
    state.units.erase(std::remove_if(state.units.begin(), state.units.end(),
                                     [&](const Unit& u) { return u.strength <= 0 && u.id != state.playerUnitId; }),
                      state.units.end());
    const std::string stamp = ClockText(state, state.minutes);
    for (const std::string& line : lines)
    {
        state.log.push_back(stamp + ": " + line);
    }
    // his first counterattack: it massing, seen from the site of ours it is after (a cutscene)
    if (countersBefore == 0 && state.armour.counterattacks > 0)
    {
        for (const Unit& u : state.units)
        {
            const Site* target = u.kind == UnitKind::Counterattack && u.strength > 0 ? state.FindSite(u.guards) : nullptr;
            if (target)
            {
                Cutscene c{CutsceneKind::Counterattack, Side::East, u.pos, u.strength, target->name};
                c.at = target->pos;
                state.cutscenes.push_back(c);
                break;
            }
        }
    }
    return lines;
}

// --- the front and the roads ---------------------------------------------------

float FrontGap(const CampaignState& state, Pos from, const Site& to)
{
    const float dx = to.pos.x - from.x, dz = to.pos.z - from.z;
    const float length = std::sqrt(dx * dx + dz * dz);
    if (length < 1)
    {
        return -1;
    }
    // the garrisons intel knows of nearest the way on each side
    float left = -1, right = -1;
    for (const Site& s : state.sites)
    {
        const Unit* g = s.id != to.id && s.owner == Side::East ? state.GarrisonOf(s.id) : nullptr;
        if (!g || !state.FindIntel(g->id))
        {
            continue;
        }
        const float t = ((s.pos.x - from.x) * dx + (s.pos.z - from.z) * dz) / (length * length);
        const float cross = (dx * (s.pos.z - from.z) - dz * (s.pos.x - from.x)) / length;
        const float off = std::fabs(cross);
        if (t <= 0.05f || t >= 0.95f || off > FrontReach)
        {
            continue;
        }
        float& side = cross > 0 ? left : right;
        side = side < 0 ? off : std::min(side, off);
    }
    // (and his hilltop outposts we know of)
    for (const FieldPosition& p : state.positions)
    {
        if (p.side != Side::East || !p.known || (p.kind != PositionKind::HillOutpost && p.kind != PositionKind::WoodedHill))
        {
            continue;
        }
        const float t = ((p.pos.x - from.x) * dx + (p.pos.z - from.z) * dz) / (length * length);
        const float cross = (dx * (p.pos.z - from.z) - dz * (p.pos.x - from.x)) / length;
        const float off = std::fabs(cross) + FrontHold * (1 - p.ready);
        if (t > 0.05f && t < 0.95f && off <= FrontReach)
        {
            float& side = cross > 0 ? left : right;
            side = side < 0 ? off : std::min(side, off);
        }
    }
    if (left < 0 && right < 0)
    {
        return -1;
    }
    if (left < 0 || right < 0)
    {
        // one of them only: the front where it is near the way (an open
        // flank: as much again past it)
        const float off = std::max(left, right);
        return off > FrontHold + AttackGap / 2 ? -1.f : std::max(0.f, 2 * (off - FrontHold));
    }
    return std::max(0.f, left + right - 2 * FrontHold);
}

bool RoadLinked(const CampaignState& state, int siteId, Side side)
{
    for (const RoadLink& r : state.roads)
    {
        const int other = r.a == siteId ? r.b : r.b == siteId ? r.a : -1;
        const Site* s = other >= 0 ? state.FindSite(other) : nullptr;
        if (s && s->owner == side)
        {
            return true;
        }
    }
    return false;
}

namespace
{
// A side's rear, where its supplies come from (Supplied).
bool Rear(const CampaignState& state, const Site& site)
{
    if (site.owner == Side::West)
    {
        return site.id == state.baseSiteId || (site.features & FeaturePort);
    }
    if (site.kind == SiteKind::Capital || (site.features & (FeatureMilitaryBase | FeatureAirfield | FeaturePort)))
    {
        return true;
    }
    for (const Site& ours : state.sites)
    {
        if (ours.owner == Side::West && Distance(ours.pos, site.pos) < RearDistance)
        {
            return false;
        }
    }
    return true;
}
} // namespace

float AreaStoppageFactor(const CampaignState& state, Pos at, Side side)
{
    const Site* nearest = nullptr;
    for (const Site& site : state.sites)
    {
        if (site.owner == side && Distance(site.pos, at) <= StoppageReach &&
            (!nearest || Distance(site.pos, at) < Distance(nearest->pos, at)))
        {
            nearest = &site;
        }
    }
    float factor = nearest && !Supplied(state, nearest->id) ? CutStoppage : 1.0f;
    float morale = 0;
    int units = 0;
    for (const Unit& unit : state.units)
    {
        if (unit.side == side && unit.strength > 0 && Distance(unit.pos, at) <= StoppageReach)
        {
            morale += std::clamp(unit.morale, 0.0f, 1.0f);
            units++;
        }
    }
    if (units > 0)
    {
        factor *= 1 + (1 - morale / units);
    }
    return factor;
}

bool Supplied(const CampaignState& state, int siteId)
{
    const Site* start = state.FindSite(siteId);
    if (!start || state.roads.empty() || (start->owner != Side::West && start->owner != Side::East))
    {
        return true;
    }
    const Side side = start->owner;
    std::vector<int> open{siteId}, seen{siteId};
    while (!open.empty())
    {
        const Site* at = state.FindSite(open.back());
        open.pop_back();
        if (!at)
        {
            continue;
        }
        if (Rear(state, *at))
        {
            return true;
        }
        auto visit = [&](int id)
        {
            const Site* next = state.FindSite(id);
            if (next && next->owner == side && std::find(seen.begin(), seen.end(), id) == seen.end())
            {
                seen.push_back(id);
                open.push_back(id);
            }
        };
        for (const RoadLink& r : state.roads)
        {
            if (r.a == at->id || r.b == at->id)
            {
                visit(r.a == at->id ? r.b : r.a);
            }
        }
        for (const Site& near : state.sites)
        {
            if (Distance(near.pos, at->pos) <= TrackLink)
            {
                visit(near.id);
            }
        }
    }
    return false;
}

bool OutOfReach(const CampaignState& state, int siteId)
{
    const Site* site = state.FindSite(siteId);
    if (!site || site->owner != Side::West || Supplied(state, siteId))
    {
        return false;
    }
    for (const Site& ours : state.sites)
    {
        if (ours.owner == Side::West && ours.id != siteId && Distance(ours.pos, site->pos) <= CutOffReach &&
            Supplied(state, ours.id))
        {
            return false;
        }
    }
    return true;
}

std::vector<std::string> UpdateSupply(CampaignState& state)
{
    std::vector<std::string> lines;
    if (state.roads.empty())
    {
        return lines;
    }
    std::string cut, opened, ours;
    auto add = [](std::string& list, const std::string& name) { list += (list.empty() ? "" : ", ") + name; };
    for (Unit& u : state.units)
    {
        const Site* site = u.side == Side::East && u.strength > 0 && u.siteId >= 0 ? state.FindSite(u.siteId) : nullptr;
        if (!site || site->owner != Side::East)
        {
            continue;
        }
        const bool supplied = Supplied(state, site->id);
        if (!supplied && u.morale >= 1)
        {
            u.morale = CutMorale;
            add(cut, site->name);
        }
        else if (supplied && u.morale < 1)
        {
            u.morale = 1;
            add(opened, site->name);
        }
    }
    for (const Site& site : state.sites)
    {
        if (OutOfReach(state, site.id))
        {
            add(ours, site.name);
        }
    }
    if (!cut.empty())
    {
        lines.push_back("Cut off from their supply roads, short of supplies and morale: " + cut + ".");
    }
    if (!opened.empty())
    {
        lines.push_back("The enemy has his supply roads open again to " + opened + ".");
    }
    if (!ours.empty())
    {
        lines.push_back("Cut off from the base, beyond the team's reach if counterattacked: " + ours + ".");
    }
    return lines;
}

// --- his recon patrols (ScoutPatrols) --------------------------------------------

namespace
{
std::function<bool(Pos)> s_woods;

// Enemy AA within 2 km of `p`: an airfield or a military base he holds.
bool EastAirDefence(const CampaignState& state, Pos p)
{
    if (ShipKeepsHelicoptersOut(state, p))
    {
        return true;
    }
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::East && (s.features & (FeatureAirfield | FeatureMilitaryBase)) && Distance(s.pos, p) < 2000)
        {
            return true;
        }
    }
    return false;
}

// How likely a recon patrol's step at `p` is seen: by each site of ours near
// it, and by our helicopters over our lines (clear of his AA); far less in
// the woods.
float SeenAt(const CampaignState& state, Pos p)
{
    // (our radio net down: nothing our outposts see is reported)
    if (WestRadioDown(state))
    {
        return 0;
    }
    const bool woods = s_woods && s_woods(p);
    float miss = 1;
    bool overOurs = false;
    for (const Site& s : state.sites)
    {
        if (s.owner != Side::West)
        {
            continue;
        }
        const float d = Distance(s.pos, p);
        overOurs = overOurs || d < 3000;
        if (d <= ((s.features & FeatureHighGround) ? HighGroundView : ScoutWatch))
        {
            miss *= 1 - ScoutSiteSees * (woods ? ScoutWoods : 1.f);
        }
    }
    if (overOurs && state.westAir > 0 && !EastAirDefence(state, p))
    {
        miss *= std::pow(1 - ScoutAirSees * (woods ? ScoutWoods : 1.f), float(std::min(state.westAir, 3)));
    }
    miss *= PositionMisses(state, Side::West, p, woods ? ScoutWoods : 1.f);
    return 1 - miss;
}

// The site of ours a recon patrol was sent to look at: guards while it is
// on its way, -2 - it once it has seen it and turned for home.
int ScoutTarget(const Unit& u)
{
    return u.guards >= 0 ? u.guards : u.guards <= -2 ? -2 - u.guards : -1;
}

// A patrol's men back: to the nearest garrisons with room for them (up to
// what each may hold), the rest to the nearest.
void ReturnMen(CampaignState& state, Pos at, int men)
{
    std::vector<Unit*> near;
    for (Unit& g : state.units)
    {
        if (EastGarrison(state, g))
        {
            near.push_back(&g);
        }
    }
    std::sort(near.begin(), near.end(), [&](const Unit* a, const Unit* b) { return Distance(a->pos, at) < Distance(b->pos, at); });
    for (Unit* g : near)
    {
        const int room = std::max(0, std::max(ReinforceCap, g->startStrength) - g->strength);
        const int n = std::min(room, men);
        g->strength += n;
        men -= n;
    }
    if (men > 0 && !near.empty())
    {
        near.front()->strength += men;
    }
}

// Where a patrol of his to `to` sets out from: his patrol camp by it, else the
// garrison.
Pos CampNear(const CampaignState& state, Pos to, Pos garrison)
{
    Pos best = garrison;
    float d = CampReach;
    for (const FieldPosition& p : state.positions)
    {
        if (p.side == Side::East && p.kind == PositionKind::PatrolCamp && p.ready >= 0.5f && Distance(p.pos, to) <= d)
        {
            best = p.pos;
            d = Distance(p.pos, to);
        }
    }
    return best;
}

void Learned(CampaignState& state, int siteId)
{
    // (his radio net down: what his patrols saw never gets back)
    if (EastRadioDown(state))
    {
        return;
    }
    if (siteId >= 0 && std::find(state.eastKnows.begin(), state.eastKnows.end(), siteId) == state.eastKnows.end())
    {
        state.eastKnows.push_back(siteId);
    }
}
} // namespace

bool IsSpetsnazScout(const Unit& u)
{
    return u.kind == UnitKind::Scout && u.morale >= SpetsnazScout;
}

void SetWoodsProbe(std::function<bool(Pos)> woods)
{
    s_woods = std::move(woods);
}

// His teams come in one at a time (the owner 12-31): a recon patrol, a Spetsnaz
// recon team or saboteurs, never two in one turn, and turns with none after.
bool EnemyTeamDue(const CampaignState& state)
{
    return state.turn - state.lastTeamTurn >= EnemyTeamGap;
}

// Our HQ camp found (the owner 12-31): where, and how exactly (`error`, metres
// either way). Found again where he has it already: the better of the two.
void HqSighted(CampaignState& state, float error)
{
    const Pos at = HqPos(state);
    const bool same = state.scudAimSet && state.scudAimMove == state.hqMoves;
    state.scudAimError = same ? std::min(error, ScudError(state)) : error;
    state.scudAimSet = true;
    state.scudAimPos = at;
    state.scudAimMove = state.hqMoves;
    state.scudAimTurn = state.turn;
}

float ScudError(const CampaignState& state)
{
    return state.scudAimError + ScudErrorPerTurn * std::max(0, state.turn - state.scudAimTurn);
}

std::vector<std::string> ScoutPatrols(CampaignState& state)
{
    std::vector<std::string> lines;
    // those out: on along their way, perhaps seen
    int out = 0;
    for (size_t k = 0; k < state.units.size(); k++)
    {
        Unit& u = state.units[k];
        if (u.kind != UnitKind::Scout || u.strength <= 0)
        {
            continue;
        }
        const Pos from = u.pos;
        u.pos = Distance(from, u.route) <= ScoutLeg ? u.route : Towards(from, u.route, ScoutLeg);
        const int steps = std::max(1, int(Distance(from, u.pos) / ScoutStep));
        for (int s = 1; s <= steps; s++)
        {
            const Pos p{from.x + (u.pos.x - from.x) * s / steps, from.z + (u.pos.z - from.z) * s / steps};
            for (FieldPosition& ours : state.positions)
            {
                // (it comes on a position of ours)
                if (ours.side == Side::West && !ours.known && !EastRadioDown(state) && Distance(ours.pos, p) <= 600 &&
                    Rand01(state) < 0.3f)
                {
                    ours.known = true;
                }
            }
            // (on our HQ camp; or on the empty field it has left: his Scuds are
            // not wasted on it again)
            if (!EastRadioDown(state) && state.hqField && Distance(state.hqPos, p) <= HqSeenFrom && Rand01(state) < 0.3f)
            {
                const int track = 200000 + state.hqMoves * 16 + int(AssetKind::CommandTrack);
                if (std::find(state.eastAssets.begin(), state.eastAssets.end(), track) == state.eastAssets.end())
                {
                    state.eastAssets.push_back(track);
                }
                HqSighted(state, ScudErrorSeen);
            }
            else if (!EastRadioDown(state) && state.scudAimSet && Distance(state.scudAimPos, p) <= HqSeenFrom &&
                     Distance(state.scudAimPos, HqPos(state)) > ScudNear)
            {
                state.scudAimSet = false;
            }
            if (Rand01(state) < SeenAt(state, p) * (IsSpetsnazScout(u) ? SpetsnazScoutSeen : 1.f))
            {
                Report(state, u, std::max(1, u.strength - 1), u.strength + 1, 0.7f);
                IntelOn(state, u).pos = p;
                const Site* target = u.guards >= 0 ? state.FindSite(u.guards) : nullptr;
                lines.push_back("Papa Bear: " + std::string(IsSpetsnazScout(u) ? "a Spetsnaz recon team of " : "an enemy recon patrol of ") +
                                RangeText(std::max(1, u.strength - 1), u.strength + 1) +
                                " seen near " + GridText(p) +
                                (target ? ", making for " + target->name : std::string(", on its way back")) + ".");
                break;
            }
        }
        const Site* target = state.FindSite(ScoutTarget(u));
        if (u.guards >= 0 && target && Distance(u.pos, target->pos) < 300)
        {
            // it has seen what it came for: home
            const Unit* home = NearestGarrison(state, u.pos, -1);
            u.route = home ? home->pos : from;
            u.guards = -2 - target->id;
        }
        else if (u.guards < 0 && Distance(u.pos, u.route) < 300)
        {
            // home: what it saw reported
            Learned(state, ScoutTarget(u));
            if (!EastRadioDown(state) && !state.hqField && ScoutTarget(u) == state.baseSiteId)
            {
                HqSighted(state, ScudErrorSeen);
            }
            ReturnMen(state, u.pos, u.strength);
            if (state.FindIntel(u.id))
            {
                lines.push_back("The enemy recon patrol got back to its lines: what it saw is known to the enemy.");
            }
            u.strength = 0;
            continue;
        }
        out++;
    }
    // a new one: from a garrison near our front, through a gap in it, to a
    // site of ours he has not seen (the most worth seeing first)
    // (his patrol camps: another one out, sooner)
    const float camps = PositionReady(state, Side::East, PositionKind::PatrolCamp, {}, 1e9f);
    const int most = (EnemyPosture(state) >= 1 ? 2 : 1) + (camps >= 0.5f ? 1 : 0);
    if (!state.landed || !EnemyTeamDue(state) || out >= most || Rand01(state) >= 0.6f + 0.2f * camps)
    {
        return lines;
    }
    int bestFrom = -1, bestTo = -1;
    float bestScore = -1e9f;
    std::map<int, bool> wideGap; // (our site: the gap to it wide enough for a Spetsnaz team)
    for (const Site& ours : state.sites)
    {
        // (nor where too many of his patrols were stopped: he has given up on it)
        if (ours.owner != Side::West ||
            std::find(state.eastKnows.begin(), state.eastKnows.end(), ours.id) != state.eastKnows.end() ||
            GaveUpScouting(state, ours.id))
        {
            continue;
        }
        const Unit* from = nullptr;
        const float camp = PositionReady(state, Side::East, PositionKind::PatrolCamp, ours.pos, CampReach);
        for (const Unit& g : state.units)
        {
            if (EastGarrison(state, g) && Spare(state, g) >= 3 && Distance(g.pos, ours.pos) <= ScoutReach * (1 + 0.3f * camp) &&
                (!from || Distance(g.pos, ours.pos) < Distance(from->pos, ours.pos)))
            {
                from = &g;
            }
        }
        if (!from)
        {
            continue;
        }
        // (our front as he sees it: every site of ours)
        float left = -1, right = -1;
        const float dx = ours.pos.x - from->pos.x, dz = ours.pos.z - from->pos.z;
        const float length = std::max(1.f, std::sqrt(dx * dx + dz * dz));
        for (const Site& s : state.sites)
        {
            if (s.owner != Side::West || s.id == ours.id)
            {
                continue;
            }
            const float t = ((s.pos.x - from->pos.x) * dx + (s.pos.z - from->pos.z) * dz) / (length * length);
            const float cross = (dx * (s.pos.z - from->pos.z) - dz * (s.pos.x - from->pos.x)) / length;
            if (t > 0.05f && t < 0.95f && std::fabs(cross) <= FrontReach)
            {
                float& side = cross > 0 ? left : right;
                side = side < 0 ? std::fabs(cross) : std::min(side, std::fabs(cross));
            }
        }
        // (an outpost of ours in the gap shuts it, as a site does)
        for (const FieldPosition& p : state.positions)
        {
            if (p.side != Side::West || (p.kind != PositionKind::HillOutpost && p.kind != PositionKind::WoodedHill))
            {
                continue;
            }
            const float t = ((p.pos.x - from->pos.x) * dx + (p.pos.z - from->pos.z) * dz) / (length * length);
            const float cross = (dx * (p.pos.z - from->pos.z) - dz * (p.pos.x - from->pos.x)) / length;
            const float off = std::fabs(cross) + FrontHold * (1 - p.ready);
            if (t > 0.05f && t < 0.95f && off <= FrontReach)
            {
                float& side = cross > 0 ? left : right;
                side = side < 0 ? off : std::min(side, off);
            }
        }
        const float gap = left < 0 && right < 0 ? 1e9f
                          : left < 0 || right < 0 ? 2 * (std::max(left, right) - FrontHold)
                                                 : left + right - 2 * FrontHold;
        if (gap < ReconGap * (1 - 0.4f * camp))
        {
            continue;
        }
        wideGap[ours.id] = gap >= AttackGap;
        const float score = float(SiteValue(ours.features)) + (ours.id == state.baseSiteId ? 50.f : 0.f) +
                            100.f * Rand01(state) - Distance(from->pos, ours.pos) / 100.f;
        if (score > bestScore)
        {
            bestScore = score;
            bestFrom = from->id;
            bestTo = ours.id;
        }
    }
    if (bestFrom < 0)
    {
        return lines;
    }
    Unit* from = state.FindUnit(bestFrom);
    const Site* to = state.FindSite(bestTo);
    const int men = std::min(ScoutMen, Spare(state, *from));
    from->strength -= men;
    // (through a wide gap, with helicopters: half the time a Spetsnaz team,
    // flown in 1 km short of it)
    const bool spetsnaz = wideGap[bestTo] && state.eastAir > 0 && EnemyPosture(state) >= 1 && Rand01(state) < 0.5f;
    const Pos start = spetsnaz ? Towards(to->pos, from->pos, 1000) : Towards(CampNear(state, to->pos, from->pos), to->pos, 300);
    const std::string toName = to->name;
    Unit& scout = AddUnit(state, Side::East, UnitKind::Scout, men, start, -1);
    scout.route = to->pos;
    scout.guards = bestTo;
    state.lastTeamTurn = state.turn;
    if (spetsnaz)
    {
        scout.morale = SpetsnazScout;
        if (Rand01(state) < 0.7f)
        {
            const Pos rough{start.x + (Rand01(state) - 0.5f) * 800, start.z + (Rand01(state) - 0.5f) * 800};
            Report(state, scout, std::max(1, men - 1), men + 1, 0.5f);
            IntelOn(state, scout).pos = rough;
            lines.push_back("Papa Bear: an enemy helicopter was seen near " + GridText(rough) +
                            ", inside our lines: a Spetsnaz recon team put down, we think.");
        }
    }
    return lines;
}

// --- our strategic assets and his saboteurs --------------------------------------

const char* AssetName(AssetKind kind)
{
    static const char* const names[] = {"the ammunition truck", "the fuel truck", "the repair truck",
                                        "the ammunition crates", "the command post", "the M577 command track",
                                        "a helicopter on the ground", "the task force's officer", "a supply convoy",
                                        "a Scud launcher", "General Guba", "a missile ship", "a submarine"};
    return names[std::clamp(int(kind), 0, AssetKindCount - 1)];
}

const char* AssetClass(AssetKind kind)
{
    static const char* const classes[] = {"Truck5tReammo", "Truck5tRefuel", "Truck5tRepair", "ReammoBoxWest",
                                          "GR_Truck5tCommand", "GR_M577",       "UH60",          "OfficerW", "Truck5tOpen",
                                          "Scud",              "GeneralE",      "GR_MissileShip", "GR_Submarine"};
    return classes[std::clamp(int(kind), 0, AssetKindCount - 1)];
}

std::vector<RoadLink> ConvoyRoutes(const CampaignState& state)
{
    std::vector<RoadLink> routes;
    std::vector<int> reached{state.baseSiteId}, open{state.baseSiteId};
    while (!open.empty())
    {
        const int at = open.front();
        open.erase(open.begin());
        for (const RoadLink& r : state.roads)
        {
            const int other = r.a == at ? r.b : r.b == at ? r.a : -1;
            const Site* s = other >= 0 ? state.FindSite(other) : nullptr;
            if (s && s->owner == Side::West && std::find(reached.begin(), reached.end(), other) == reached.end())
            {
                reached.push_back(other);
                open.push_back(other);
                routes.push_back({at, other, r.length});
            }
        }
    }
    return routes;
}

std::string AssetLabel(const CampaignState& state, const Asset& asset)
{
    if (asset.kind == AssetKind::Convoy)
    {
        const Site* a = state.FindSite(asset.from);
        const Site* b = state.FindSite(asset.siteId);
        return "the supply convoy from " + (a ? a->name : std::string("?")) + " to " + (b ? b->name : std::string("?"));
    }
    return AssetName(asset.kind);
}

std::vector<Asset> OurAssets(const CampaignState& state)
{
    std::vector<Asset> assets;
    const Site* base = state.FindSite(state.baseSiteId);
    if (!base || base->owner != Side::West)
    {
        return assets;
    }
    const Site* military = nullptr;
    const Site* fuel = nullptr;
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::West)
        {
            military = !military && (s.features & FeatureMilitaryBase) ? &s : military;
            fuel = !fuel && (s.features & FeatureFuel) ? &s : fuel;
        }
    }
    auto add = [&](AssetKind kind, const Site& at)
    {
        // round the site, each in its own place (the officer at the command post)
        const int k = kind == AssetKind::Officer ? int(AssetKind::CommandPost) : int(kind);
        const float a = 0.8f * k + 0.3f, r = 70.f + 12.f * k + (kind == AssetKind::Officer ? 6.f : 0.f);
        assets.push_back({at.id * 16 + int(kind), kind, at.id, {at.pos.x + r * std::sin(a), at.pos.z + r * std::cos(a)}});
    };
    // the HQ camp: at the base (before it first moves out), else out in the
    // field (HqPos), all of it together: the command post with the officer
    // by it, the M577 beside it, the crates, the helicopter on the open
    // ground past them
    const Site* near = state.hqField ? NearestOwned(state, state.hqPos, Side::West) : nullptr;
    if (state.hqField && near)
    {
        auto camp = [&](AssetKind kind, float right, float ahead)
        {
            Asset a;
            a.id = 200000 + state.hqMoves * 16 + int(kind);
            a.kind = kind;
            a.siteId = near->id;
            a.pos = {state.hqPos.x + right, state.hqPos.z + ahead};
            a.field = true;
            assets.push_back(a);
        };
        camp(AssetKind::CommandPost, 0, 0);
        camp(AssetKind::Officer, 5, -4);
        camp(AssetKind::CommandTrack, -14, 2);
        camp(AssetKind::AmmoCrates, 10, 12);
        if (state.westAir > 0)
        {
            camp(AssetKind::Helicopter, 0, -60);
        }
    }
    else
    {
        add(AssetKind::CommandPost, *base);
        add(AssetKind::Officer, *base);
        add(AssetKind::CommandTrack, *base);
        add(AssetKind::AmmoCrates, *base);
        if (state.westAir > 0)
        {
            add(AssetKind::Helicopter, *base);
        }
    }
    add(AssetKind::AmmoTruck, military ? *military : *base);
    add(AssetKind::RepairTruck, military ? *military : *base);
    add(AssetKind::FuelTruck, fuel ? *fuel : *base);
    // the supply convoys, each on its road (by the middle of it)
    for (const RoadLink& r : ConvoyRoutes(state))
    {
        const Site* a = state.FindSite(r.a);
        const Site* b = state.FindSite(r.b);
        Asset convoy;
        convoy.id = 100000 + r.a * 1000 + r.b;
        convoy.kind = AssetKind::Convoy;
        convoy.siteId = r.b;
        convoy.from = r.a;
        convoy.pos = {(a->pos.x + b->pos.x) / 2, (a->pos.z + b->pos.z) / 2};
        assets.push_back(convoy);
    }
    return assets;
}

bool AssetKnown(const CampaignState& state, const Asset& asset)
{
    // (the HQ camp in the field: only by finding it, eastAssets)
    return (!asset.field && std::find(state.eastKnows.begin(), state.eastKnows.end(), asset.siteId) != state.eastKnows.end()) ||
           (asset.from >= 0 && std::find(state.eastKnows.begin(), state.eastKnows.end(), asset.from) != state.eastKnows.end()) ||
           std::find(state.eastAssets.begin(), state.eastAssets.end(), asset.id) != state.eastAssets.end();
}

std::vector<std::string> AssetDestroyed(CampaignState& state, const Asset& asset)
{
    // (seen afterwards: the devastation; the owner 11-28)
    state.cutscenes.push_back({CutsceneKind::Sabotage, Side::East, asset.pos, 0, AssetLabel(state, asset)});
    std::string cost;
    switch (asset.kind)
    {
        case AssetKind::AmmoTruck:
            state.requisition -= 60;
            cost = "-60 requisition";
            break;
        case AssetKind::FuelTruck:
        case AssetKind::RepairTruck:
            state.requisition -= 40;
            cost = "-40 requisition";
            break;
        case AssetKind::AmmoCrates:
            state.requisition -= 50;
            cost = "-50 requisition";
            break;
        case AssetKind::CommandPost:
            state.manpower -= 10;
            state.requisition -= 30;
            cost = "-10 manpower, -30 requisition";
            // (our radio net with it: no reports from our outposts for a while)
            state.westRadioDownUntil = state.turn + 1 + RadioDownTurns;
            cost += ", our radio reports cut for " + std::to_string(RadioDownTurns) + " turns";
            break;
        case AssetKind::CommandTrack:
            state.manpower -= 5;
            state.requisition -= 50;
            cost = "-5 manpower, -50 requisition";
            // (our replacements' coming up with it: halved for a while)
            state.westReinforceSlowUntil = state.turn + 1 + ReinforceSlowTurns;
            cost += ", replacements halved for " + std::to_string(ReinforceSlowTurns) + " turns";
            break;
        case AssetKind::Helicopter:
            state.westAir = std::max(0, state.westAir - 1);
            cost = "a helicopter fewer";
            break;
        case AssetKind::Officer:
            state.manpower -= 15;
            cost = "-15 manpower";
            break;
        case AssetKind::Scud:
        case AssetKind::MissileShip:
        case AssetKind::Submarine:
            break; // (his alone)
        case AssetKind::Convoy:
            state.manpower -= 8;
            state.requisition -= 60;
            cost = "-8 manpower, -60 requisition";
            break;
    }
    state.requisition = std::max(0, state.requisition);
    state.manpower = std::max(0, state.manpower);
    state.westProng.hit = state.westProng.hit || asset.siteId == state.westProng.staging;
    const Site* site = state.FindSite(asset.siteId);
    if (asset.kind == AssetKind::Convoy)
    {
        return {Capitalised(AssetLabel(state, asset)) + " was blown up on the road by saboteurs (" + cost + ")."};
    }
    return {Capitalised(AssetName(asset.kind)) + " at " +
            (asset.field ? "the HQ camp" : site ? site->name : std::string("the base")) + " destroyed by saboteurs (" +
            cost + ")."};
}

bool WestRadioDown(const CampaignState& state)
{
    return state.turn < state.westRadioDownUntil;
}

bool EastRadioDown(const CampaignState& state)
{
    return state.turn < state.eastRadioDownUntil;
}

bool WestReinforceSlow(const CampaignState& state)
{
    return state.turn < state.westReinforceSlowUntil;
}

bool EastReinforceSlow(const CampaignState& state)
{
    return state.turn < state.eastReinforceSlowUntil;
}

const char* EnemyAssetName(AssetKind kind)
{
    return kind == AssetKind::CommandPost ? "the command post Ural"
           : kind == AssetKind::Scud      ? "the Scud launcher"
           : kind == AssetKind::Commander ? "General Guba"
           : kind == AssetKind::MissileShip ? "the missile ship"
           : kind == AssetKind::Submarine ? "the submarine"
                                          : "the command BRM-1K";
}

const char* EnemyAssetClass(AssetKind kind)
{
    return kind == AssetKind::CommandPost ? "GR_UralCommand"
           : kind == AssetKind::Scud      ? "Scud"
           : kind == AssetKind::Commander ? "GeneralE"
           : kind == AssetKind::MissileShip ? "GR_MissileShip"
           : kind == AssetKind::Submarine ? "GR_Submarine"
                                          : "GR_BRM1";
}

namespace
{
bool BerthIn(const CampaignState& state, const CampaignState::Berth& berth, int from)
{
    const Site* site = state.FindSite(berth.siteId);
    return site && site->owner == Side::East && !berth.sunk && state.landed && state.turn >= from;
}
} // namespace

bool MissileShipIn(const CampaignState& state)
{
    return BerthIn(state, state.shipBerth, ShipArriveTurn);
}

bool SubmarineIn(const CampaignState& state)
{
    return BerthIn(state, state.subBerth, SubArriveTurn);
}

Pos ShoreWay(const CampaignState::Berth& berth)
{
    // (its left side is to the shore)
    return {-std::cos(berth.facing), std::sin(berth.facing)};
}

Pos BrowFoot(const CampaignState::Berth& berth)
{
    const Pos way = ShoreWay(berth);
    return {berth.pos.x + way.x * ShipBrowOut - std::sin(berth.facing) * ShipBrowAft,
            berth.pos.z + way.z * ShipBrowOut - std::cos(berth.facing) * ShipBrowAft};
}

namespace
{
// Every place within reach of `site` to lie `side`-on to the shore: `out`
// metres from the water's edge to the hull's middle, tried in steps.
std::optional<CampaignState::Berth> FindBerth(const Site& site, const std::function<float(Pos)>& height,
                                              const std::function<bool(Pos)>& clear, float halfLength, float halfBeam,
                                              float deep, float outFrom, float outTo, bool jetty,
                                              const CampaignState::Berth* off)
{
    constexpr float Reach = 900, Step = 25;
    float best = 1e9f;
    std::optional<CampaignState::Berth> found;
    for (float dz = -Reach; dz <= Reach; dz += Step)
    {
        for (float dx = -Reach; dx <= Reach; dx += Step)
        {
            const Pos land{site.pos.x + dx, site.pos.z + dz};
            const float fromSite = Distance(land, site.pos);
            const float h = height(land);
            if (fromSite > Reach || h < JettyTop || h > 9)
            {
                continue;
            }
            for (int k = 0; k < 16; k++)
            {
                const float b = k * 0.39269908f;
                const Pos sea{std::sin(b), std::cos(b)};
                auto at = [&](float m) { return Pos{land.x + sea.x * m, land.z + sea.z * m}; };
                for (float out = outFrom; out <= outTo; out += 15)
                {
                    // (the site first, then a short jetty)
                    const float cost = fromSite * 0.2f + out;
                    if (cost >= best)
                    {
                        break;
                    }
                    CampaignState::Berth berth;
                    berth.siteId = site.id;
                    berth.pos = at(out);
                    berth.facing = b - 1.5707963f; // (the shore, behind `sea`, on its left)
                    berth.shore = land;
                    if (jetty)
                    {
                        // (the jetty runs from the gangway's foot, aft of the middle)
                        const Pos foot = BrowFoot(berth), way = ShoreWay(berth);
                        const float length = out - ShipBrowOut;
                        berth.shore = {foot.x + way.x * length, foot.z + way.z * length};
                        bool ends = false;
                        for (float m = 0; m <= JettyLongest && !ends; m += 5)
                        {
                            const float g = height({foot.x + way.x * m, foot.z + way.z * m});
                            ends = g >= JettyTop;
                            if (ends)
                            {
                                berth.shore = {foot.x + way.x * m, foot.z + way.z * m};
                            }
                            // (a bank higher than a man can step up from the jetty)
                            ends = ends && g < JettyTop + 1.5f;
                            if (g >= JettyTop && !ends)
                            {
                                break;
                            }
                        }
                        if (!ends || !clear(berth.shore))
                        {
                            continue;
                        }
                    }
                    if (off && off->siteId >= 0 && Distance(off->pos, berth.pos) < 250)
                    {
                        continue;
                    }
                    const Pos fore{std::sin(berth.facing), std::cos(berth.facing)};
                    bool afloat = true;
                    for (float l = -halfLength - 6; afloat && l <= halfLength + 6; l += (halfLength + 6) / 5)
                    {
                        for (float w = -halfBeam; afloat && w <= halfBeam; w += halfBeam)
                        {
                            const Pos p{berth.pos.x + fore.x * l + sea.x * w, berth.pos.z + fore.z * l + sea.z * w};
                            afloat = height(p) < -deep && clear(p);
                        }
                    }
                    if (afloat)
                    {
                        best = cost;
                        found = berth;
                        break;
                    }
                }
            }
        }
    }
    return found;
}
} // namespace

std::optional<CampaignState::Berth> FindShipBerth(const Site& site, const std::function<float(Pos)>& height,
                                                  const std::function<bool(Pos)>& clear)
{
    return FindBerth(site, height, clear, ShipHalfLength, 9, 1.5f, 30, 110, true, nullptr);
}

std::optional<CampaignState::Berth> FindSubBerth(const Site& site, const std::function<float(Pos)>& height,
                                                 const std::function<bool(Pos)>& clear,
                                                 const CampaignState::Berth& off)
{
    return FindBerth(site, height, clear, SubHalfLength, 7, 2.5f, 75, 300, false, &off);
}

int ShipLaunchersOut(const CampaignState& state)
{
    return state.turn < state.shipRepairedTurn ? std::clamp(state.shipLaunchersOut, 0, ShipLaunchers) : 0;
}

float ShipAaReach(const CampaignState& state)
{
    return ShipAaRange * float(ShipLaunchers - ShipLaunchersOut(state)) / float(ShipLaunchers);
}

bool ShipKeepsHelicoptersOut(const CampaignState& state, Pos p)
{
    return MissileShipIn(state) && Distance(state.shipBerth.pos, p) < ShipAaReach(state);
}

bool ShipKeepsHelicoptersOut(const CampaignState& state, const MissionOffer& offer)
{
    return ShipKeepsHelicoptersOut(state, offer.objective) || ShipKeepsHelicoptersOut(state, offer.insertion);
}

std::vector<Asset> EnemyAssets(const CampaignState& state)
{
    std::vector<Asset> assets;
    const Unit* hq = nullptr;
    for (const Unit& u : state.units)
    {
        hq = u.side == Side::East && u.kind == UnitKind::Headquarters && u.strength > 0 && u.siteId >= 0 ? &u : hq;
    }
    const Site* hqSite = hq ? state.FindSite(hq->siteId) : nullptr;
    if (hqSite && hqSite->owner != Side::East)
    {
        hqSite = nullptr;
    }
    // (his military base nearest our base, else his HQ)
    const Site* ours = state.FindSite(state.baseSiteId);
    const Site* base = nullptr;
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::East && (s.features & FeatureMilitaryBase) && state.GarrisonOf(s.id) &&
            (!base || !ours || Distance(s.pos, ours->pos) < Distance(base->pos, ours->pos)))
        {
            base = &s;
        }
    }
    base = base ? base : hqSite;
    auto add = [&](AssetKind kind, const Site* at, float a)
    {
        if (at)
        {
            assets.push_back({300000 + at->id * 16 + int(kind), kind, at->id,
                              {at->pos.x + 60.f * std::sin(a), at->pos.z + 60.f * std::cos(a)}});
        }
    };
    if (!EastRadioDown(state))
    {
        add(AssetKind::CommandPost, hqSite, 2.4f);
    }
    // General Guba, with his HQ, while he is at large
    if (state.gubaFate == 0)
    {
        add(AssetKind::Commander, hqSite, 0.6f);
    }
    if (!EastReinforceSlow(state))
    {
        add(AssetKind::CommandTrack, base, 3.6f);
    }
    // his Scud: at his rearmost garrison (the farthest from our base), while
    // we can hunt it
    if (state.turn >= state.eastScudDownUntil && ours && ScudInPlay(state))
    {
        const Site* rear = nullptr;
        for (const Site& s : state.sites)
        {
            if (s.owner == Side::East && state.GarrisonOf(s.id) &&
                (!rear || Distance(s.pos, ours->pos) > Distance(rear->pos, ours->pos)))
            {
                rear = &s;
            }
        }
        add(AssetKind::Scud, rear, 1.2f);
    }
    // his missile ship and submarine, at their moorings
    auto moored = [&](AssetKind kind, const CampaignState::Berth& berth)
    { assets.push_back({300000 + berth.siteId * 16 + int(kind), kind, berth.siteId, berth.pos}); };
    if (MissileShipIn(state))
    {
        moored(AssetKind::MissileShip, state.shipBerth);
    }
    if (SubmarineIn(state))
    {
        moored(AssetKind::Submarine, state.subBerth);
    }
    return assets;
}

std::vector<Asset> EnemyAssetsAt(const CampaignState& state, int siteId)
{
    std::vector<Asset> at;
    for (const Asset& a : EnemyAssets(state))
    {
        if (a.siteId == siteId)
        {
            at.push_back(a);
        }
    }
    return at;
}

bool EnemyAssetKnown(const CampaignState& state, const Asset& asset)
{
    const Site* site = state.FindSite(asset.siteId);
    // (General Guba moves about: only a recent recon of his HQ puts him there)
    if (asset.kind == AssetKind::Commander)
    {
        return site && site->scoutedTurn >= 0 && state.turn - site->scoutedTurn <= GubaFreshTurns;
    }
    // (his missile ship's radar and missiles give it away as it comes in)
    if (asset.kind == AssetKind::MissileShip)
    {
        return site != nullptr;
    }
    // (a recon of its site finds it: the garrison's strength alone tells nothing of it)
    return site && site->scoutedTurn >= 0;
}

std::vector<std::string> EnemyAssetDestroyed(CampaignState& state, AssetKind kind, const std::string& how)
{
    if (kind == AssetKind::Scud)
    {
        state.eastScudDownUntil = state.turn + 1 + ScudReplaceTurns;
        state.eastScudLost++;
        state.requisition += EnemyScudReward;
        return {"Papa Bear: " + std::string(EnemyAssetName(kind)) + " " + how +
                ". No more Scuds on our base for a while (+" + std::to_string(EnemyScudReward) + " requisition)."};
    }
    if (kind == AssetKind::MissileShip || kind == AssetKind::Submarine)
    {
        const bool ship = kind == AssetKind::MissileShip;
        (ship ? state.shipBerth : state.subBerth).sunk = true;
        const int reward = ship ? EnemyShipReward : EnemySubReward;
        state.requisition += reward;
        return {"Papa Bear: " + std::string(EnemyAssetName(kind)) + " " + how + ". " +
                (ship ? "Our helicopters can fly along that coast again" : "He has nothing left under the sea here") +
                " (+" + std::to_string(reward) + " requisition)."};
    }
    const bool post = kind == AssetKind::CommandPost;
    if (post)
    {
        state.eastRadioDownUntil = state.turn + 1 + RadioDownTurns;
        state.eastHqLost++;
        state.requisition += EnemyHqReward;
    }
    else
    {
        state.eastReinforceSlowUntil = state.turn + 1 + ReinforceSlowTurns;
        state.eastReconLost++;
        state.requisition += EnemyReconReward;
    }
    return {"Papa Bear: " + std::string(EnemyAssetName(kind)) + " " + how + ". " +
            (post ? "His radio net is down: what his patrols see will not get back for " + std::to_string(RadioDownTurns) +
                        " turns"
                  : "His reinforcements will come up slowly for " + std::to_string(ReinforceSlowTurns) + " turns") +
            " (+" + std::to_string(post ? EnemyHqReward : EnemyReconReward) + " requisition)."};
}

bool HqFireAvailable(const CampaignState& state, const Asset& asset, std::string* why)
{
    const Site* base = state.FindSite(state.baseSiteId);
    auto no = [&](const char* text)
    {
        if (why)
        {
            *why = text;
        }
        return false;
    };
    if (!base || base->owner != Side::West)
    {
        return no("no base for the battery");
    }
    const std::optional<Pos> battery = BatteryAt(state);
    if (!battery)
    {
        return no("the battery was destroyed, and is not replaced yet");
    }
    if (asset.kind == AssetKind::Commander)
    {
        return no("a raid's job: take him alive or kill him");
    }
    if (asset.kind == AssetKind::Submarine)
    {
        return no("the team has to see it and call the fire");
    }
    if (!EnemyAssetKnown(state, asset))
    {
        return no("not located: recon it first");
    }
    if (Distance(*battery, asset.pos) > ArtilleryRange)
    {
        return no("out of the battery's range");
    }
    if (state.turn - state.lastHqFireTurn < FireCooldown(state, asset.pos, HqFireCooldown))
    {
        return no("the battery fired lately");
    }
    if (state.requisition < HqFireCost)
    {
        return no("not enough requisition");
    }
    return true;
}

std::vector<std::string> HqFireMission(CampaignState& state, int assetId)
{
    for (const Asset& a : EnemyAssets(state))
    {
        if (a.id != assetId || !HqFireAvailable(state, a, nullptr))
        {
            continue;
        }
        state.requisition -= HqFireCost;
        state.lastHqFireTurn = state.turn;
        // (people in the town it is in: the same as shelling the town)
        std::vector<std::string> town;
        PayForTown(state, a.pos, town);
        state.log.insert(state.log.end(), town.begin(), town.end());
        if (a.kind == AssetKind::MissileShip)
        {
            const std::vector<std::string> lines = ShellShip(state);
            state.log.insert(state.log.end(), lines.begin(), lines.end());
            return lines;
        }
        const Site* site = state.FindSite(a.siteId);
        const bool fresh = site && site->scoutedTurn >= 0 && state.turn - site->scoutedTurn <= 2;
        const std::string where = site ? site->name : std::string("his lines");
        if (Rand01(state) < FireChance(state, fresh ? HqFireFresh : HqFireStale, a.pos))
        {
            std::vector<std::string> lines = EnemyAssetDestroyed(state, a.kind, "at " + where + " destroyed by our battery");
            state.log.insert(state.log.end(), lines.begin(), lines.end());
            return lines;
        }
        const std::string miss = "Papa Bear: the battery fired on " + std::string(EnemyAssetName(a.kind)) + " at " + where +
                                 ": no secondary explosions, it was not there or it survived (-" +
                                 std::to_string(HqFireCost) + " requisition)." +
                                 (fresh ? "" : " Fresher intel (a recon in the last 2 turns) would help.");
        state.log.push_back(miss);
        return {miss};
    }
    return {};
}


// --- his radar BRM-1Ks (the owner 12-08) ------------------------------------------------

bool RadarActive(const CampaignState& state, const Radar& radar)
{
    return state.turn >= radar.quietUntil;
}

const Radar* FindRadar(const CampaignState& state, int id)
{
    for (const Radar& r : state.radars)
    {
        if (r.id == id)
        {
            return &r;
        }
    }
    return nullptr;
}

namespace
{
Radar* FindRadar(CampaignState& state, int id)
{
    return const_cast<Radar*>(FindRadar(static_cast<const CampaignState&>(state), id));
}

int RandRange(CampaignState& state, int low, int high)
{
    return low + std::min(high - low, int(Rand01(state) * (high - low + 1)));
}

// Off to somewhere new: its radar off for a while, what we knew of it stale.
void MoveRadar(CampaignState& state, Radar& radar)
{
    Pos to;
    if (RadarSpot(state, radar.pos, to))
    {
        radar.pos = to;
    }
    radar.quietUntil = state.turn + RandRange(state, RadarQuietMin, RadarQuietMax);
    radar.moveTurn = radar.quietUntil + RandRange(state, RadarStayMin, RadarStayMax);
    radar.reported = false;
    // (a new emitter to us when it comes up again somewhere else: its own
    // designation, so its bearings are never mixed with the old spot's; the owner
    // 12-10, two bearings that never crossed)
    radar.id = ++state.radarSerial;
}

void RemoveRadar(CampaignState& state, int id)
{
    state.radars.erase(std::remove_if(state.radars.begin(), state.radars.end(), [&](const Radar& r) { return r.id == id; }),
                       state.radars.end());
    state.radarNextTurn = std::max(state.radarNextTurn, state.turn + RadarReplaceTurns);
}

std::string Bearing3(Pos from, Pos to)
{
    float a = std::atan2(to.x - from.x, to.z - from.z) * 57.29578f;
    a = a < 0 ? a + 360 : a;
    char buf[8];
    snprintf(buf, sizeof buf, "%03d", int(std::lround(a)) % 360);
    return buf;
}
} // namespace

// An emitter's designation in the reports: R-<n>, its own for as long as it
// stays where it is.
std::string RadarName(const Radar& radar)
{
    return "R-" + std::to_string(radar.id);
}

bool RadarSpot(CampaignState& state, Pos avoid, Pos& spot)
{
    float bestScore = -1;
    for (const Site& s : state.sites)
    {
        if (s.owner != Side::East)
        {
            continue;
        }
        for (const float r : {600.f, 900.f, 1300.f, 1800.f})
        {
            for (int k = 0; k < 12; k++)
            {
                const float a = k * 0.5236f + 0.4f * Rand01(state);
                const Pos p{s.pos.x + r * std::sin(a), s.pos.z + r * std::cos(a)};
                float ours = 1e9f, his = 1e9f, any = 1e9f;
                for (const Site& t : state.sites)
                {
                    const float d = Distance(t.pos, p);
                    any = std::min(any, d);
                    (t.owner == Side::West ? ours : his) = std::min(t.owner == Side::West ? ours : his, d);
                }
                bool clear = p.x >= 200 && p.z >= 200 && any >= 500 && his < ours && ours >= 1500 &&
                             ours <= RadarRange - 500 && Distance(p, avoid) >= 1000 && (!s_woods || s_woods(p));
                for (const Radar& other : state.radars)
                {
                    clear = clear && Distance(other.pos, p) >= 1500;
                }
                const float score = Rand01(state);
                if (clear && score > bestScore)
                {
                    bestScore = score;
                    spot = p;
                }
            }
        }
    }
    return bestScore >= 0;
}

std::vector<std::string> RadarTurn(CampaignState& state)
{
    std::vector<std::string> lines;
    if (!state.landed || state.turn < RadarFirstTurn)
    {
        return lines;
    }
    // new ones out (one a turn)
    if (int(state.radars.size()) < RadarCount && state.turn >= state.radarNextTurn)
    {
        Radar radar;
        if (RadarSpot(state, Pos{-1e6f, -1e6f}, radar.pos))
        {
            radar.id = ++state.radarSerial;
            radar.quietUntil = state.turn;
            radar.moveTurn = state.turn + RandRange(state, RadarStayMin, RadarStayMax);
            state.radars.push_back(radar);
        }
    }
    bool quiet = false;
    for (Radar& radar : state.radars)
    {
        if (RadarActive(state, radar) && state.turn >= radar.moveTurn)
        {
            lines.push_back("Papa Bear: emitter " + RadarName(radar) +
                            " has gone off the air. It may be moving: its old bearings no longer hold.");
            MoveRadar(state, radar);
        }
        if (!RadarActive(state, radar))
        {
            quiet = true;
            continue;
        }
        // what it tells him: our sites in range, our HQ camp
        for (const Site& s : state.sites)
        {
            if (s.owner == Side::West && Distance(s.pos, radar.pos) <= RadarRange &&
                std::find(state.eastKnows.begin(), state.eastKnows.end(), s.id) == state.eastKnows.end() &&
                Rand01(state) < 0.3f)
            {
                state.eastKnows.push_back(s.id);
            }
        }
        if (state.hqField && Distance(state.hqPos, radar.pos) <= RadarRange && !HqKnown(state) && Rand01(state) < 0.25f)
        {
            state.eastAssets.push_back(200000 + state.hqMoves * 16 + int(AssetKind::CommandTrack));
            // (a fix from far off: rougher the further)
            HqSighted(state, ScudErrorSeen + ScudErrorRadar * Distance(state.hqPos, radar.pos));
        }
        // the signal, picked up from somewhere in our area
        const Site* from = nullptr;
        int seen = 0;
        for (const Site& s : state.sites)
        {
            if (s.owner == Side::West && Rand01(state) * float(++seen) < 1)
            {
                from = &s;
            }
        }
        if (!from)
        {
            continue;
        }
        const float a = Rand01(state) * 6.2832f, r = 1200 + 1800 * Rand01(state);
        Pos at{std::max(100.f, from->pos.x + r * std::sin(a)), std::max(100.f, from->pos.z + r * std::cos(a))};
        // (a 6-figure grid, the middle of its 100 m square, and the bearing from
        // there: every bearing of one emitter crosses at it, within a degree or
        // two of the square's slack and the direction finder's own; the owner 12-10)
        at = Pos{std::floor(at.x / 100) * 100 + 50, std::floor(at.z / 100) * 100 + 50};
        const bool aircraft = state.westAir > 0 && Rand01(state) < 0.5f;
        lines.push_back("Papa Bear: emitter " + RadarName(radar) + ", a faint radar signal, picked up by a friendly " +
                        (aircraft ? "aircraft" : "reconnaissance vehicle") + " at grid " + GridText(at) +
                        " on bearing " + Bearing3(at, radar.pos) + " (true north, degrees).");
    }
    if (quiet)
    {
        lines.push_back("Papa Bear: no radar signal detected.");
    }
    return lines;
}

std::vector<std::string> RadarLogs(const CampaignState& state)
{
    std::string sites;
    for (int id : state.eastKnows)
    {
        const Site* s = state.FindSite(id);
        if (s && s->owner == Side::West)
        {
            sites += (sites.empty() ? "" : ", ") + s->name;
        }
    }
    std::string assets;
    for (const Asset& a : OurAssets(state))
    {
        if (AssetKnown(state, a) && !a.field)
        {
            assets += (assets.empty() ? "" : ", ") + AssetLabel(state, a);
        }
    }
    std::vector<std::string> lines;
    lines.push_back("The radar's logs: he has watched " + (sites.empty() ? std::string("none of our sites") : sites) + ".");
    lines.push_back("He knows of " + (assets.empty() ? std::string("none of our assets") : assets) + ".");
    lines.push_back(HqKnown(state) ? "He knows where our HQ is (" + HqWhere(state) + ")."
                                   : std::string("He does not know where our HQ is."));
    return lines;
}

bool RadarFireAvailable(const CampaignState& state, const Radar& radar, std::string* why)
{
    const Site* base = state.FindSite(state.baseSiteId);
    auto no = [&](const char* text)
    {
        if (why)
        {
            *why = text;
        }
        return false;
    };
    if (!base || base->owner != Side::West)
    {
        return no("no base for the battery");
    }
    const std::optional<Pos> battery = BatteryAt(state);
    if (!battery)
    {
        return no("the battery was destroyed, and is not replaced yet");
    }
    if (!radar.reported || !RadarActive(state, radar))
    {
        return no("not located: report it first");
    }
    if (Distance(*battery, radar.pos) > ArtilleryRange)
    {
        return no("out of the battery's range");
    }
    if (state.turn - state.lastHqFireTurn < FireCooldown(state, radar.pos, HqFireCooldown))
    {
        return no("the battery fired lately");
    }
    if (state.requisition < HqFireCost)
    {
        return no("not enough requisition");
    }
    return true;
}

std::vector<std::string> RadarFireMission(CampaignState& state, int radarId)
{
    Radar* radar = FindRadar(state, radarId);
    if (!radar || !RadarFireAvailable(state, *radar, nullptr))
    {
        return {};
    }
    state.requisition -= HqFireCost;
    state.lastHqFireTurn = state.turn;
    const std::string grid = GridText8(radar->pos);
    std::string line;
    if (Rand01(state) < FireChance(state, RadarFireChance, radar->pos))
    {
        state.requisition += RadarDestroyReward;
        RemoveRadar(state, radarId);
        line = "Papa Bear: the battery's fire mission on grid " + grid +
               ": secondary explosions, the BRM-1K is destroyed (-" + std::to_string(HqFireCost) + " +" +
               std::to_string(RadarDestroyReward) + " requisition).";
    }
    else
    {
        MoveRadar(state, *radar);
        line = "Papa Bear: the battery fired on grid " + grid + ": the BRM-1K got away (-" + std::to_string(HqFireCost) +
               " requisition).";
    }
    state.log.push_back(line);
    return {line};
}

std::vector<std::string> RadarShelled(CampaignState& state, int radarId)
{
    Radar* radar = FindRadar(state, radarId);
    if (!radar)
    {
        return {};
    }
    const std::string grid = GridText8(radar->pos);
    if (Rand01(state) < FireChance(state, radar->reported ? RadarFireChance : RadarFireChance / 2, radar->pos))
    {
        state.requisition += RadarDestroyReward;
        RemoveRadar(state, radarId);
        return {"Secondary explosions at grid " + grid + ": a radar BRM-1K of his destroyed (+" + std::to_string(RadarDestroyReward) +
                " requisition)."};
    }
    const bool reported = radar->reported;
    MoveRadar(state, *radar);
    return reported ? std::vector<std::string>{"The radar BRM-1K at grid " + grid + " got away."} : std::vector<std::string>();
}

// What the mission did to its radar (Apply).
void RadarResult(CampaignState& state, const MissionOffer& offer, const MissionResult& result, std::vector<std::string>& lines)
{
    Radar* radar = FindRadar(state, offer.radarId);
    if (!radar)
    {
        return;
    }
    const std::string grid = GridText8(radar->pos);
    // reported: an armour line in its square
    if (!radar->reported)
    {
        for (const ReportLine& line : result.report)
        {
            if (line.kind == ReportKind::Armour && line.right && Distance(line.pos, radar->pos) <= RadarReportFind)
            {
                radar->reported = true;
                state.requisition += RadarReportReward;
                lines.push_back("Papa Bear: the armour you reported at grid " + GridText(line.pos) +
                                " is the radar BRM-1K we have been hunting. Outstanding (+" +
                                std::to_string(RadarReportReward) + " requisition).");
                break;
            }
        }
    }
    if (result.radarIntel)
    {
        state.requisition += RadarIntelReward;
        lines.push_back("The BRM-1K's radar logs are in our hands (+" + std::to_string(RadarIntelReward) + " requisition).");
        const std::vector<std::string> logs = RadarLogs(state);
        lines.insert(lines.end(), logs.begin(), logs.end());
    }
    if (result.radarCaptured)
    {
        state.requisition += RadarCaptureReward;
        lines.push_back("Papa Bear: the radar BRM-1K is ours, intact (+" + std::to_string(RadarCaptureReward) +
                        " requisition).");
        if (Rand01(state) < 0.5f)
        {
            // what its crew's maps give away: his Scud, else his HQ
            const Asset* found = nullptr;
            const std::vector<Asset> his = EnemyAssets(state);
            for (const Asset& a : his)
            {
                if (!EnemyAssetKnown(state, a) && (a.kind == AssetKind::Scud || (!found && a.kind == AssetKind::CommandPost)))
                {
                    found = &a;
                }
            }
            if (found)
            {
                if (Site* s = state.FindSite(found->siteId))
                {
                    s->scoutedTurn = state.turn;
                    lines.push_back("Its crew's maps give away " + std::string(EnemyAssetName(found->kind)) + " at " +
                                    s->name + ".");
                }
            }
        }
        RemoveRadar(state, offer.radarId);
        return;
    }
    if (result.radarDestroyed)
    {
        int reward = RadarDestroyReward;
        std::string alert;
        if (offer.type == MissionType::Recon && (result.alerted || Rand01(state) < 0.5f))
        {
            reward -= RadarAlertDeduction;
            if (Site* site = state.FindSite(offer.siteId))
            {
                if (const Unit* g = state.GarrisonOf(site->id))
                {
                    state.FindUnit(g->id)->strength += RadarAlertMen;
                    alert = " The blast put " + site->name + " on alert: its garrison is reinforced (-" +
                            std::to_string(RadarAlertDeduction) + ").";
                }
            }
        }
        state.requisition += reward;
        lines.push_back("Papa Bear: the radar BRM-1K at grid " + grid + " is destroyed (+" + std::to_string(reward) +
                        " requisition)." + alert);
        RemoveRadar(state, offer.radarId);
        return;
    }
    if (result.radarSpotted || (offer.type == MissionType::Recon && result.alerted))
    {
        MoveRadar(state, *radar);
    }
}
bool ScudInPlay(const CampaignState& state)
{
    return state.westAir > 0 || state.rank >= DeltaRank;
}

std::vector<std::string> ScudStrikes(CampaignState& state)
{
    std::vector<std::string> lines;
    bool scud = false;
    for (const Asset& a : EnemyAssets(state))
    {
        scud = scud || a.kind == AssetKind::Scud;
    }
    if (!scud || !state.landed || EnemyPosture(state) < 1 || state.turn - state.lastScudTurn < ScudCooldown)
    {
        return lines;
    }
    // aimed at our HQ where he last had word of it (the owner 12-07, 12-31): as
    // exact as what he knows, wider the older it is. He never learns what it
    // did, so goes on at the same place until a recon of his finds the HQ
    // somewhere else, or nothing there.
    const Pos hq = HqPos(state);
    if (HqKnown(state) && !(state.scudAimSet && state.scudAimMove == state.hqMoves))
    {
        HqSighted(state, ScudErrorTold); // (told of it some other way)
    }
    if (!state.scudAimSet)
    {
        return lines;
    }
    state.lastScudTurn = state.turn;
    const float bearing = Rand01(state) * 6.2831853f, off = ScudError(state) * std::sqrt(Rand01(state));
    const Pos impact{state.scudAimPos.x + off * std::sin(bearing), state.scudAimPos.z + off * std::cos(bearing)};
    const float miss = Distance(impact, hq);
    if (miss > ScudNear)
    {
        lines.push_back("Papa Bear: a Scud came down at grid " + GridText8(impact) + ", " +
                        (Distance(state.scudAimPos, hq) > ScudNear
                             ? "near where our HQ was. It has moved since: no harm done."
                             : Km(miss) + " " + Bearing(hq, impact) + " of our HQ: no harm done, but he knows roughly where it is."));
        return lines;
    }
    const bool direct = miss <= ScudDirect;
    const int men = direct ? ScudStrikeManpower : ScudStrikeManpower / 2;
    const int stores = direct ? ScudStrikeRequisition : ScudStrikeRequisition / 2;
    const int turns = direct ? HqStruckTurns : std::max(1, HqStruckTurns / 2);
    state.manpower = std::max(0, state.manpower - men);
    state.requisition = std::max(0, state.requisition - stores);
    lines.push_back(std::string("Papa Bear: a Scud ") + (direct ? "hit our HQ (" : "came down just short of our HQ (") +
                    HqWhere(state) + "; -" + std::to_string(men) + " manpower, -" + std::to_string(stores) +
                    " requisition). Find the launcher: recon his rear, then raid it or call a fire mission.");
    state.cutscenes.push_back({CutsceneKind::Sabotage, Side::East, hq, 1, "a Scud strike on our HQ"});
    state.hqReady = direct ? HqStruckReady : (1 + HqStruckReady) / 2;
    state.hqGain = (1 - state.hqReady) / turns;
    const std::vector<std::string> moved = MoveHq(state, true);
    lines.insert(lines.end(), moved.begin(), moved.end());
    lines.push_back("Papa Bear: it will take the HQ and the vehicle pool " + std::to_string(turns) +
                    (turns == 1 ? " turn" : " turns") +
                    " to be back to full strength.");
    return lines;
}

namespace
{
std::function<bool(Pos)> s_campGround;
std::function<bool(Pos)> s_campFits;
}

void SetCampFitsProbe(std::function<bool(Pos)> fits)
{
    s_campFits = std::move(fits);
}

void SetCampGroundProbe(std::function<bool(Pos)> ground)
{
    s_campGround = std::move(ground);
}

Pos HqPos(const CampaignState& state)
{
    if (state.hqField)
    {
        return state.hqPos;
    }
    const Site* base = state.FindSite(state.baseSiteId);
    return base ? base->pos : Pos{};
}

float HqReplacements(const CampaignState& state)
{
    return state.hqReady < 1 && state.hqGain < 0.5f ? 0.5f + 0.5f * state.hqReady : 1.0f;
}

std::string HqWhere(const CampaignState& state)
{
    const Pos p = HqPos(state);
    const Site* near = NearestOwned(state, p, Side::West);
    if (!state.hqField)
    {
        const Site* base = state.FindSite(state.baseSiteId);
        return "at " + (base ? base->name : std::string("the base"));
    }
    return "grid " + GridText8(p) +
           (near ? ", " + Km(Distance(near->pos, p)) + " " + Bearing(near->pos, p) + " of " + near->name : std::string());
}

bool HqKnown(const CampaignState& state)
{
    static const AssetKind camp[] = {AssetKind::CommandPost, AssetKind::Officer, AssetKind::CommandTrack,
                                     AssetKind::AmmoCrates};
    auto known = [&](int id) { return std::find(state.eastAssets.begin(), state.eastAssets.end(), id) != state.eastAssets.end(); };
    if (state.hqField)
    {
        return std::any_of(std::begin(camp), std::end(camp),
                           [&](AssetKind k) { return known(200000 + state.hqMoves * 16 + int(k)); });
    }
    const int base = state.baseSiteId;
    return std::find(state.eastKnows.begin(), state.eastKnows.end(), base) != state.eastKnows.end() ||
           std::any_of(std::begin(camp), std::end(camp), [&](AssetKind k) { return known(base * 16 + int(k)); });
}

std::vector<std::string> MoveHq(CampaignState& state, bool afterStrike)
{
    std::vector<std::string> lines;
    const Site* base = state.FindSite(state.baseSiteId);
    if (!state.landed || !base)
    {
        return lines;
    }
    // (out of the base into the field as soon as there is somewhere to go)
    const bool first = !state.hqField;
    if (!first && !afterStrike && !HqKnown(state))
    {
        return lines;
    }
    const Pos from = HqPos(state);
    auto nearest = [&](Pos p, int side) // (side: 0 ours, 1 his, 2 any)
    {
        float d = 1e9f;
        for (const Site& s : state.sites)
        {
            if (side == 2 || (side == 0) == (s.owner == Side::West))
            {
                d = std::min(d, Distance(s.pos, p));
            }
        }
        return d;
    };
    // round each site of ours, on open, level ground with woods by it, in
    // our area, clear of every site, as far from the front as can be (and
    // well away from where he found it)
    bool found = false;
    Pos best;
    float bestScore = -1e9f;
    for (const Site& s : state.sites)
    {
        if (s.owner != Side::West)
        {
            continue;
        }
        for (const float r : {800.f, 1100.f, 1400.f, 1700.f, 2000.f, 2400.f})
        {
            for (int k = 0; k < 16; k++)
            {
                const float a = k * 0.3927f + 0.2f * Rand01(state);
                const Pos p{s.pos.x + r * std::sin(a), s.pos.z + r * std::cos(a)};
                const float ours = nearest(p, 0), his = nearest(p, 1);
                if (p.x < 200 || p.z < 200 || nearest(p, 2) < HqClearOfSites || ours >= his || ours > HqWithinOurs || his < HqFromFront ||
                    (!first && Distance(p, from) < 1500) || (s_campGround && !s_campGround(p)))
                {
                    continue;
                }
                if (s_woods)
                {
                    bool woods = false;
                    for (int w = 0; w < 8 && !woods; w++)
                    {
                        woods = s_woods({p.x + 120 * std::sin(w * 0.785f), p.z + 120 * std::cos(w * 0.785f)});
                    }
                    if (!woods || s_woods(p))
                    {
                        continue;
                    }
                }
                float score = std::min(his, 6000.f) + 500 * Rand01(state);
                score += score + HqFullCamp > bestScore && (!s_campFits || s_campFits(p)) ? HqFullCamp : 0;
                if (score > bestScore)
                {
                    bestScore = score;
                    best = p;
                    found = true;
                }
            }
        }
    }
    if (!found)
    {
        if (afterStrike)
        {
            lines.push_back("Papa Bear: there is nowhere for the HQ to go that the enemy does not know of; it stays " +
                            HqWhere(state) + ".");
        }
        return lines;
    }
    const bool wasField = state.hqField;
    state.hqField = true;
    state.hqPos = best;
    state.hqMoves++;
    lines.push_back(std::string("Papa Bear: ") +
                    (!wasField ? "the HQ camp moves out of " + base->name + " into the field"
                     : afterStrike ? "after the Scud, the whole HQ camp moves"
                                   : "the enemy knows where our HQ is: the whole camp moves") +
                    ", to " + HqWhere(state) + ", away from the front.");
    if (wasField)
    {
        // (one still recovering from a hit goes on as slowly)
        if (!afterStrike)
        {
            state.hqGain = state.hqReady < 1 ? state.hqGain : 0.5f;
            state.hqReady = std::min(state.hqReady, 0.5f);
        }
        const std::vector<std::string> waits = PositionDisrupts(state, Side::West, PositionKind::MainCamp, afterStrike);
        lines.insert(lines.end(), waits.begin(), waits.end());
    }
    return lines;
}

bool GaveUpScouting(const CampaignState& state, int siteId)
{
    auto it = state.scoutsStopped.find(siteId);
    return it != state.scoutsStopped.end() && it->second >= ScoutGiveUp;
}

bool GaveUpSabotage(const CampaignState& state, int assetId)
{
    auto it = state.saboteursStopped.find(assetId);
    return it != state.saboteursStopped.end() && it->second >= SaboteurGiveUp;
}

bool GaveUpRetaking(const CampaignState& state, int siteId, int men)
{
    auto it = state.retakes.find(siteId);
    return it != state.retakes.end() && it->second.failed > 0 &&
           (it->second.failed >= RetakeGiveUp || men <= it->second.men);
}

void RetakeFailed(CampaignState& state, int siteId, int men, std::vector<std::string>& lines)
{
    const Site* site = state.FindSite(siteId);
    if (!site)
    {
        return;
    }
    CampaignState::Retake& r = state.retakes[siteId];
    r.failed++;
    r.men = std::max(r.men, men);
    if (r.failed >= RetakeGiveUp)
    {
        lines.push_back("Papa Bear: " + std::to_string(r.failed) + " counterattacks on " + site->name +
                        " beaten off: his men there have no stomach for another. He has given up retaking it.");
    }
}

// Forgets what he gave up on at a site of ours he holds again.
void ForgetGivenUp(CampaignState& state)
{
    for (const Site& s : state.sites)
    {
        if (s.owner != Side::West)
        {
            state.scoutsStopped.erase(s.id);
            state.retakes.erase(s.id);
        }
    }
}

std::vector<std::string> SpetsnazOps(CampaignState& state)
{
    std::vector<std::string> lines;
    // a team put down last turn and not stopped: it strikes, and goes home
    for (size_t k = 0; k < state.units.size(); k++)
    {
        Unit& u = state.units[k];
        if (u.kind != UnitKind::Spetsnaz || u.strength <= 0)
        {
            continue;
        }
        for (const Asset& a : OurAssets(state))
        {
            if (a.id == u.guards)
            {
                const std::vector<std::string> cost = AssetDestroyed(state, a);
                lines.insert(lines.end(), cost.begin(), cost.end());
            }
        }
        const Pos at = u.pos;
        const int men = u.strength;
        u.strength = 0;
        ReturnMen(state, at, men);
    }
    // a new team: once he is on guard, with helicopters, and one of our
    // assets known (the helicopters, the command post and the officer the
    // likeliest, then the trucks and the M113)
    // (by night only: put down in the dark, the job done before first light;
    // the hunt for them starts PlanningMinutes on)
    const int64_t minuteOfDay = (state.minutes + PlanningMinutes) % 1440;
    const bool dark = minuteOfDay >= 20 * 60 || minuteOfDay < 4 * 60;
    if (!state.landed || EnemyPosture(state) < 1 || state.eastAir <= 0 || !dark ||
        state.turn < SpetsnazFirstTurn || !EnemyTeamDue(state) || state.turn - state.lastSpetsnazTurn < SpetsnazCooldown || Rand01(state) >= 0.6f)
    {
        return lines;
    }
    std::vector<Asset> known;
    float total = 0;
    auto weight = [](AssetKind k)
    {
        return k == AssetKind::CommandPost ? 5.f
               : k == AssetKind::Helicopter || k == AssetKind::Officer ? 3.f
               : k == AssetKind::CommandTrack ? 4.f
               : k == AssetKind::AmmoTruck || k == AssetKind::Convoy ? 2.f
                                                                                                    : 1.f;
    };
    for (const Asset& a : OurAssets(state))
    {
        if (AssetKnown(state, a) && !GaveUpSabotage(state, a.id)) // (not what he has given up on)
        {
            known.push_back(a);
            total += weight(a.kind);
        }
    }
    if (known.empty())
    {
        return lines;
    }
    float pick = Rand01(state) * total;
    Asset target = known.back();
    for (const Asset& a : known)
    {
        if ((pick -= weight(a.kind)) <= 0)
        {
            target = a;
            break;
        }
    }
    // put down on the side his lines are, well short of it
    const Unit* from = NearestGarrison(state, target.pos, -1);
    // (a different spot each time: up to 60 degrees either side of the line
    // to his lines, 1100 to 1900 m out)
    const Pos away = from ? from->pos : Pos{0, 0};
    const float bearing = std::atan2(away.x - target.pos.x, away.z - target.pos.z) + (Rand01(state) - 0.5f) * 2.1f;
    const float out = SpetsnazInsert + (Rand01(state) - 0.5f) * 800;
    const Pos lz{target.pos.x + std::sin(bearing) * out, target.pos.z + std::cos(bearing) * out};
    const Pos rough{lz.x + (Rand01(state) - 0.5f) * 400, lz.z + (Rand01(state) - 0.5f) * 400};
    Unit& team = AddUnit(state, Side::East, UnitKind::Spetsnaz, SpetsnazMen, lz, -1);
    team.route = target.pos;
    team.guards = target.id;
    state.lastSpetsnazTurn = state.lastTeamTurn = state.turn;
    Report(state, team, SpetsnazMen - 2, SpetsnazMen + 3, 0.6f);
    IntelOn(state, team).pos = rough;
    lines.push_back("Papa Bear: an enemy helicopter put men down near " + GridText(rough) +
                    ", inside our lines: saboteurs, we think. What they are after is not known.");
    return lines;
}

// --- the friendly commander's offensive (OffensivePlan) ----------------------

bool IsOffensive(const MissionOffer& offer)
{
    return offer.type == MissionType::Assault && !offer.stages.empty();
}

std::string OffensiveBlocked(const CampaignState& state)
{
    if (!state.landed)
    {
        return "no foothold yet";
    }
    if (SitesTaken(state) < OffensiveSites)
    {
        return "too few towns taken";
    }
    const EnemyAdaptation a = AdaptationOf(state);
    if (a.armour < 2 && a.airlift < 1 && EnemyPosture(state) < 2)
    {
        return "the enemy is not yet bringing up heavier units";
    }
    if (state.rank < OffensiveRank)
    {
        return std::string("a ") + RankName(OffensiveRank) + "'s at least";
    }
    if (state.manpower < OffensiveManpower)
    {
        return "too little manpower";
    }
    // (a player doing well, his points well on to the next rank: the
    // commander takes more losses lately in his stride)
    const bool doingWell = RankThreshold(state.rank) > 0 && state.rankPoints * 2 >= RankThreshold(state.rank);
    if (state.offensive.recentLosses > OffensiveLossesMax + state.rank + (doingWell ? 2 : 0))
    {
        return "too many men lost lately";
    }
    if (state.turn < state.offensive.nextTurn)
    {
        return "regrouping after the last offensive";
    }
    if (PendingCounterattack(state) || state.offensive.counterFrom >= 0)
    {
        return "a counterattack to deal with first";
    }
    return "";
}

namespace
{
// The offensive called off: its reserve back to the nearest garrison.
void DropOffensive(CampaignState& state)
{
    CampaignState::Offensive& off = state.offensive;
    if (Unit* reserve = state.FindUnit(off.reserveId); reserve && reserve->strength > 0)
    {
        if (Unit* refuge = NearestGarrison(state, reserve->pos, -1))
        {
            refuge->strength += reserve->strength;
        }
        reserve->strength = 0;
    }
    off.target = -1;
    off.stages.clear();
    off.reserveId = -1;
}

// The stages to `target` from `from`: the enemy-held sites with a garrison
// within OffensiveCorridor of the way, in order (at most OffensiveStages - 1
// of them, the nearest the line), then the target.
std::vector<int> StagesTo(const CampaignState& state, Pos from, const Site& target)
{
    struct On
    {
        int id;
        float t;
        float off;
    };
    std::vector<On> on;
    const float dx = target.pos.x - from.x, dz = target.pos.z - from.z;
    const float length2 = dx * dx + dz * dz;
    for (const Site& s : state.sites)
    {
        if (s.id == target.id || s.owner != Side::East || !state.GarrisonOf(s.id) || length2 < 1)
        {
            continue;
        }
        const float t = ((s.pos.x - from.x) * dx + (s.pos.z - from.z) * dz) / length2;
        const Pos closest{from.x + dx * t, from.z + dz * t};
        const float off = Distance(closest, s.pos);
        if (t > 0.02f && t < 0.95f && off <= OffensiveCorridor)
        {
            on.push_back({s.id, t, off});
        }
    }
    std::sort(on.begin(), on.end(), [](const On& a, const On& b) { return a.off < b.off; });
    on.resize(std::min(on.size(), size_t(OffensiveStages - 1)));
    std::sort(on.begin(), on.end(), [](const On& a, const On& b) { return a.t < b.t; });
    std::vector<int> stages;
    for (const On& o : on)
    {
        stages.push_back(o.id);
    }
    stages.push_back(target.id);
    return stages;
}

// What taking a site is worth to the offensive: its strategic features, the
// size of the place (the capital, a city, a village), and the garrison it
// is held with (the bigger, the more it matters to him).
float Prize(const CampaignState& state, const Site& s)
{
    const Unit* g = state.GarrisonOf(s.id);
    return float(SiteValue(s.features)) +
           (s.kind == SiteKind::Capital ? 80.f : s.kind == SiteKind::City ? 40.f : s.kind == SiteKind::Village ? 15.f : 0.f) +
           3.f * float(g ? std::max(g->strength, g->startStrength) : 0);
}

int KnownHigh(const CampaignState& state, int siteId)
{
    const Unit* g = state.GarrisonOf(siteId);
    const Intel* i = g ? state.FindIntel(g->id) : nullptr;
    return i ? i->high : -1;
}
} // namespace

void OffensivePlan(CampaignState& state, std::vector<std::string>& lines)
{
    CampaignState::Offensive& off = state.offensive;
    // a plan under way: what has been taken (or lost) meanwhile comes off it
    if (off.target >= 0)
    {
        const Site* target = state.FindSite(off.target);
        if (!target || target->owner != Side::East)
        {
            DropOffensive(state);
            return;
        }
        off.stages.erase(std::remove_if(off.stages.begin(), off.stages.end(),
                                        [&](int id)
                                        {
                                            const Site* s = state.FindSite(id);
                                            return !s || s->owner != Side::East;
                                        }),
                         off.stages.end());
        if (off.stages.empty() || off.stages.back() != off.target)
        {
            off.stages.push_back(off.target);
        }
        return;
    }
    if (!OffensiveBlocked(state).empty())
    {
        return;
    }
    // the strategic objective: a high-value site (a strategic point, a
    // city, the capital) in reach, the biggest prize first; the furthest
    // objective of the offensive, with only lesser ones on the way to it
    // (one high-value objective at a time: another on the way is a plan of
    // its own), and some on the way (with a straight way in from our
    // lines, an assault on it is all it takes)
    auto highValue = [](const Site& s) { return s.features || s.kind == SiteKind::City || s.kind == SiteKind::Capital; };
    struct Candidate
    {
        const Site* site;
        const Site* from;
        float score;
    };
    std::vector<Candidate> candidates;
    for (const Site& s : state.sites)
    {
        const Site* from =
            highValue(s) && s.owner == Side::East && state.GarrisonOf(s.id) ? NearestOwned(state, s.pos, Side::West) : nullptr;
        const float d = from ? Distance(from->pos, s.pos) : 0;
        if (!from || d > OffensiveReach || d < 800 || KnownHigh(state, s.id) > OffensiveStageMax)
        {
            continue;
        }
        candidates.push_back({&s, from, Prize(state, s) - d / 50.f});
    }
    std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) { return a.score > b.score; });
    const Site* best = nullptr;
    const Site* bestFrom = nullptr;
    std::vector<int> stages;
    for (const Candidate& c : candidates)
    {
        std::vector<int> way = StagesTo(state, c.from->pos, *c.site);
        const bool fit = way.size() >= 2 && std::none_of(way.begin(), way.end() - 1, [&](int id)
                                                         {
                                                             const Site* on = state.FindSite(id);
                                                             return !on || highValue(*on) || KnownHigh(state, id) > OffensiveStageMax;
                                                         });
        if (fit)
        {
            best = c.site;
            bestFrom = c.from;
            stages = std::move(way);
            break;
        }
    }
    if (!best)
    {
        return;
    }
    off.target = best->id;
    off.stages = stages;
    off.plannedTurn = state.turn;
    // his reserve behind it: men spared by the garrisons round it (made up
    // from his depth to OffensiveReserveMin), 900 m beyond it from us
    std::vector<std::pair<int, int>> taken;
    int men = CounterattackForce(state, *best, OffensiveReserveMax, &taken);
    for (const auto& [id, n] : taken)
    {
        state.FindUnit(id)->strength -= n;
    }
    men = std::max(men, OffensiveReserveMin);
    if (EastLeaderless(state))
    {
        men = std::max(1, int(float(men) * (1 - GubaReserveCut))); // (General Guba gone: smaller)
    }
    const std::string targetName = best->name;
    const Pos at = Towards(best->pos, bestFrom->pos, -900);
    Unit& reserve = AddUnit(state, Side::East, UnitKind::Reserve, men, at, -1);
    off.reserveId = reserve.id;
    std::string way;
    for (size_t k = 0; k + 1 < stages.size(); k++)
    {
        way += (k == 0 ? "" : k + 2 == stages.size() ? " and " : ", ") + state.FindSite(stages[k])->name;
    }
    lines.push_back("Papa Bear plans an offensive on " + targetName + (way.empty() ? "" : " by way of " + way) +
                    ". Each objective is reconned first.");
}

std::vector<int> OffensiveReconsNeeded(const CampaignState& state)
{
    std::vector<int> needed;
    for (int id : state.offensive.stages)
    {
        const Site* s = state.FindSite(id);
        if (!s || s->owner != Side::East)
        {
            continue;
        }
        const Unit* g = state.GarrisonOf(id);
        const Intel* known = g ? state.FindIntel(g->id) : nullptr;
        const bool fresh = s->scoutedTurn >= state.offensive.plannedTurn && state.turn - s->scoutedTurn < 4;
        if (!fresh && !(known && known->confidence >= 0.75f))
        {
            needed.push_back(id);
        }
    }
    return needed;
}

// --- the initiative: multi-prong attacks ----------------------------------------------

namespace
{
// What a location is worth to the side going at it (its share of the
// resources, and what the attacker looks for).
float LocationWorth(const CampaignState& state, const Site& s)
{
    float worth = 40.f + float(SiteValue(s.features)) +
                  (s.kind == SiteKind::Capital ? 80.f : s.kind == SiteKind::City ? 40.f : s.kind == SiteKind::Village ? 15.f : 0.f);
    if (s.owner == Side::West)
    {
        for (const Asset& a : OurAssets(state))
        {
            worth += a.siteId == s.id ? 10.f : 0.f;
        }
        worth += std::find(state.eastKnows.begin(), state.eastKnows.end(), s.id) != state.eastKnows.end() ? 20.f : 0.f;
    }
    return worth;
}

// A fight decided by strength: does the side with `ours` prevail over
// `theirs`, `defending` or not (the defender has the better of it)?
bool Prevails(CampaignState& state, float ours, float theirs, bool defending)
{
    const float a = defending ? ours : ours * 0.8f, b = defending ? theirs * 0.8f : theirs;
    return a + b > 0 && Rand01(state) < a / (a + b);
}

} // namespace

float SiteWorth(const CampaignState& state, const Site& site)
{
    return LocationWorth(state, site);
}

// Our men holding a site of ours (as CutGarrisonHolders): more with our
// sites near it.
int Holders(const CampaignState& state, const Site& site)
{
    int holders = CutGarrisonHolders;
    for (const Site& other : state.sites)
    {
        holders += other.owner == Side::West && other.id != site.id && Distance(other.pos, site.pos) <= 1500 ? 2 : 0;
    }
    return holders + PositionHolders(state, Side::West, site) + UpgradeMen(UpgradeOf(state, site.id));
}

namespace
{
// Men a share of manpower buys (fire teams at SupportTeamCost each).
int MenFor(int manpower)
{
    return std::max(0, manpower) / SupportTeamCost * FireTeam;
}

void BreakUp(CampaignState::ProngPlan& plan, int turn)
{
    plan.staging = -1;
    plan.targets.clear();
    plan.readyTurn = -1;
    plan.known = false;
    plan.hit = false;
    plan.lastTurn = turn;
}
} // namespace

std::vector<std::pair<int, float>> ProngShares(const CampaignState& state, const std::vector<int>& targets)
{
    std::vector<std::pair<int, float>> shares;
    float total = 0;
    for (int id : targets)
    {
        const Site* s = state.FindSite(id);
        const float w = s ? LocationWorth(state, *s) : 0.f;
        shares.push_back({id, w});
        total += w;
    }
    for (auto& [id, w] : shares)
    {
        w = total > 0 ? w / total : 1.f / float(shares.size());
    }
    return shares;
}

bool HisProngAttack(const CampaignState& state, int unitId)
{
    return std::find(state.eastProng.attacks.begin(), state.eastProng.attacks.end(), unitId) != state.eastProng.attacks.end();
}

std::vector<std::string> EastProngTurn(CampaignState& state)
{
    std::vector<std::string> lines;
    CampaignState::ProngPlan& p = state.eastProng;
    p.attacks.clear();
    p.bonusMen = 0;
    if (!state.landed)
    {
        return lines;
    }
    if (p.staging >= 0)
    {
        const Site* staging = state.FindSite(p.staging);
        const bool targetsOurs = std::all_of(p.targets.begin(), p.targets.end(), [&](int id)
                                             { const Site* t = state.FindSite(id); return t && t->owner == Side::West; });
        if (!staging || staging->owner != Side::East || !targetsOurs)
        {
            BreakUp(p, state.turn);
            return lines;
        }
        if (state.turn < p.readyTurn)
        {
            if (!p.known && Watched(state, staging->pos))
            {
                p.known = true;
                lines.push_back("Papa Bear: our outposts see the enemy massing at " + staging->name +
                                ": an attack on more than one of our sites is coming. Strike " + staging->name +
                                " first and he will not be ready.");
            }
            return lines;
        }
        // in, at all of them at once
        const int cap = std::min(CounterattackMax, 10 + 2 * EnemyPosture(state));
        std::string names;
        for (int id : p.targets)
        {
            Site* site = state.FindSite(id);
            std::vector<std::pair<int, int>> taken;
            const int men = CounterattackForce(state, *site, cap, &taken);
            if (men < CounterattackMin || GaveUpRetaking(state, id, men))
            {
                continue;
            }
            for (const auto& [gid, n] : taken)
            {
                state.FindUnit(gid)->strength -= n;
            }
            const Pos at = Towards(site->pos, staging->pos, CounterattackFormUp);
            const std::string name = site->name;
            Unit& attack = AddUnit(state, Side::East, UnitKind::Counterattack, men, at, -1);
            attack.guards = id;
            state.armour.counterattacks++;
            Report(state, attack, std::max(1, int(men * 0.75f)), int(std::ceil(men * 1.25f)), 0.7f);
            p.attacks.push_back(attack.id);
            names += (names.empty() ? "" : " and ") + name;
        }
        const std::string from = staging->name;
        BreakUp(p, state.turn);
        if (!p.attacks.empty())
        {
            state.lastCounterattackTurn = state.turn;
            state.eastPressure = state.turn;
            lines.push_back("Papa Bear: the enemy is going at " + names + " at once, from " + from +
                            "! We can hold only one ourselves: the other is up to the men there, with what we leave them.");
        }
        return lines;
    }
    // a new plan: he has the initiative, a staging site with men to spare,
    // and two sites of ours worth going at near enough it
    // (none while his command post or his main camp is gone)
    const float command = SingleReady(state, Side::East, PositionKind::CommandPost);
    const float camp = SingleReady(state, Side::East, PositionKind::MainCamp);
    if (EnemyPosture(state) < 1 || PendingCounterattack(state) ||
        state.turn - state.lastCounterattackTurn < CounterattackCooldown || state.turn - p.lastTurn < ProngCooldown ||
        state.turn - state.westPressure < ProngInitiative || command == 0 || camp == 0 ||
        Rand01(state) >= (command < 0 ? 0.5f : 0.4f + 0.3f * command))
    {
        return lines;
    }
    std::vector<const Site*> ours;
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::West && s.id != state.baseSiteId && !OutOfReach(state, s.id) &&
            !GaveUpRetaking(state, s.id, 1 << 20)) // (not where his men have lost heart)
        {
            ours.push_back(&s);
        }
    }
    float best = -1e9f;
    int bestStaging = -1, bestA = -1, bestB = -1;
    for (size_t i = 0; i < ours.size(); i++)
    {
        for (size_t j = i + 1; j < ours.size(); j++)
        {
            const Site& a = *ours[i];
            const Site& b = *ours[j];
            if (Distance(a.pos, b.pos) > 4000)
            {
                continue;
            }
            for (const Unit& g : state.units)
            {
                if (!EastGarrison(state, g) || Spare(state, g) < 4 || Distance(g.pos, a.pos) > CounterattackReach ||
                    Distance(g.pos, b.pos) > CounterattackReach)
                {
                    continue;
                }
                const float score = LocationWorth(state, a) + LocationWorth(state, b) -
                                    (Distance(g.pos, a.pos) + Distance(g.pos, b.pos)) / 200.f;
                if (score > best)
                {
                    best = score;
                    bestStaging = g.siteId;
                    bestA = a.id;
                    bestB = b.id;
                }
            }
        }
    }
    if (bestStaging >= 0)
    {
        p.staging = bestStaging;
        p.targets = {bestA, bestB};
        p.readyTurn = state.turn + ProngMassTurns + (camp >= 0 && camp < 1 ? 1 : 0);
        p.known = false;
    }
    return lines;
}

void WestProngPlan(CampaignState& state, std::vector<std::string>& lines)
{
    CampaignState::ProngPlan& p = state.westProng;
    // (none while the command post is gone or the HQ camp is on the move)
    const float command = SingleReady(state, Side::West, PositionKind::CommandPost);
    if (p.staging >= 0 || command == 0 || state.hqReady < 1 || !state.landed || state.rank < OffensiveRank || state.manpower < 50 ||
        state.turn - state.eastPressure < ProngInitiative || state.turn - p.lastTurn < ProngCooldown ||
        state.offensive.target >= 0 || PendingCounterattack(state) ||
        Rand01(state) >= (command < 0 ? 0.4f : 0.35f + 0.25f * command))
    {
        return;
    }
    // two garrisons intel knows of, small enough, near one site of ours
    std::vector<const Unit*> theirs;
    for (const Unit& g : state.units)
    {
        const Intel* i = EastGarrison(state, g) ? state.FindIntel(g.id) : nullptr;
        if (i && i->confidence >= 0.4f && i->high <= MaxAssaultEstimate)
        {
            theirs.push_back(&g);
        }
    }
    float best = -1e9f;
    int bestStaging = -1, bestA = -1, bestB = -1;
    for (const Site& s : state.sites)
    {
        if (s.owner != Side::West || !Supplied(state, s.id))
        {
            continue;
        }
        for (size_t i = 0; i < theirs.size(); i++)
        {
            for (size_t j = i + 1; j < theirs.size(); j++)
            {
                const Unit& a = *theirs[i];
                const Unit& b = *theirs[j];
                const float reach =
                    MaxReach * (1 + 0.25f * PositionReady(state, Side::West, PositionKind::CommandPost, s.pos, CommandReach));
                if (Distance(a.pos, s.pos) > reach || Distance(b.pos, s.pos) > reach)
                {
                    continue;
                }
                const Site* sa = state.FindSite(a.siteId);
                const Site* sb = state.FindSite(b.siteId);
                const float score = Prize(state, *sa) + Prize(state, *sb) - 3.f * float(a.strength + b.strength) -
                                    (Distance(a.pos, s.pos) + Distance(b.pos, s.pos)) / 200.f;
                if (score > best)
                {
                    best = score;
                    bestStaging = s.id;
                    bestA = sa->id;
                    bestB = sb->id;
                }
            }
        }
    }
    if (bestStaging < 0)
    {
        return;
    }
    p.staging = bestStaging;
    p.targets = {bestA, bestB};
    p.readyTurn = state.turn + 1 + ProngMassTurns;
    lines.push_back("Papa Bear: we are massing at " + state.FindSite(bestStaging)->name + " for an attack on " +
                    state.FindSite(bestA)->name + " and " + state.FindSite(bestB)->name +
                    " at once, in two turns. Keep the enemy off " + state.FindSite(bestStaging)->name + " till then.");
}

void ProngAfterMission(CampaignState& state, const MissionOffer& offer, const MissionResult& result,
                       std::vector<std::string>& lines)
{
    // his massing broken up: our attack at his staging area, or an assault of
    // ours that took a site he has to answer
    CampaignState::ProngPlan& his = state.eastProng;
    if (const Site* staging = his.staging >= 0 ? state.FindSite(his.staging) : nullptr)
    {
        const bool fought = offer.type == MissionType::Assault || offer.type == MissionType::Defend || result.alerted;
        const bool atStaging = fought && Distance(offer.objective, staging->pos) <= ProngStagingHit;
        const bool answer = offer.type == MissionType::Assault && result.objectiveDone && Rand01(state) < 0.5f;
        if (atStaging || answer)
        {
            lines.push_back(atStaging ? "Our attack at " + staging->name + " broke up the enemy's massing there."
                                      : "He has our attack to answer: his massing at " + staging->name + " breaks up.");
            BreakUp(his, state.turn);
        }
    }
    if ((offer.type == MissionType::Assault && result.objectiveDone) || IsOffensive(offer))
    {
        state.westPressure = state.turn;
    }
    // defending against his multi-prong attack: what the player did not use
    // goes to the others' defence
    if (offer.prong == 0 && offer.allotManpower >= 0)
    {
        const int spent = offer.friendlySupport / FireTeam * SupportTeamCost + (offer.m2Team ? M2TeamCost : 0) +
                          (offer.airSupport ? AirSupportCost : 0);
        his.bonusMen += MenFor(offer.allotManpower - spent);
    }
    // our multi-prong attack: the prongs the player did not lead go in
    CampaignState::ProngPlan& ours = state.westProng;
    if (ours.staging >= 0 && state.turn >= ours.readyTurn)
    {
        int bonus = 0;
        if (offer.prong == 1 && offer.allotManpower >= 0)
        {
            const int spent = offer.friendlySupport / FireTeam * SupportTeamCost + (offer.m2Team ? M2TeamCost : 0) +
                              (offer.airSupport ? AirSupportCost : 0);
            bonus = MenFor(offer.allotManpower - spent);
        }
        for (const auto& [id, share] : ProngShares(state, ours.targets))
        {
            Site* site = state.FindSite(id);
            if (!site || (offer.prong == 1 && id == offer.siteId) || site->owner != Side::East)
            {
                continue;
            }
            Unit* garrison = const_cast<Unit*>(state.GarrisonOf(id));
            const int force = MenFor(int(float(state.manpower) * share)) + bonus;
            bonus = 0;
            const int held = garrison ? garrison->strength : 0;
            if (Prevails(state, float(force) * GunsWeigh(state, Side::West, site->pos),
                         float(held ? held + PositionHolders(state, Side::East, *site) : 0) * GunsWeigh(state, Side::East, site->pos), false))
            {
                const int lost = std::min(force, std::max(1, held / 3));
                if (garrison)
                {
                    garrison->strength = std::max(0, held - std::max(1, held / 2)); // (the rest fall back)
                }
                TakeSite(state, *site, lines);
                state.manpower = std::max(0, state.manpower - lost * SupportLossCost);
                lines.push_back("Our other prong took " + site->name + " (" + std::to_string(force) + " men against " +
                                std::to_string(held) + "; " + std::to_string(lost) + " lost).");
            }
            else
            {
                const int lost = std::max(1, force / 2);
                if (garrison)
                {
                    garrison->strength = std::max(1, held - force / 3);
                }
                state.manpower = std::max(0, state.manpower - lost * SupportLossCost);
                lines.push_back("Our other prong was beaten off at " + site->name + " (" + std::to_string(force) +
                                " men against " + std::to_string(held) + "; " + std::to_string(lost) + " lost).");
            }
        }
        BreakUp(ours, state.turn);
        state.westPressure = state.turn;
    }
}

// --- how the war ends -------------------------------------------------------
bool EastLeaderless(const CampaignState& state)
{
    return state.turn < state.eastLeaderlessUntil;
}


const char* CampaignResultTitle(int outcome)
{
    switch (outcome)
    {
        case CampaignWon:
            return "CAMPAIGN WON";
        case CampaignPartialWin:
            return "PARTIAL VICTORY";
        case CampaignLost:
            return "RELIEVED OF COMMAND";
        default:
            return "";
    }
}

int CampaignOutcome(CampaignState& state, std::vector<std::string>& lines)
{
    if (state.outcome != CampaignGoesOn || !state.landed)
    {
        return state.outcome;
    }
    int ours = 0, theirs = 0;
    for (const Site& site : state.sites)
    {
        ours += site.owner == Side::West ? 1 : 0;
        theirs += site.owner == Side::East ? 1 : 0;
    }
    const Site* capital = Capital(state);
    const Site* base = state.FindSite(state.baseSiteId);
    // (a rifleman: the cheapest recruit, what a team could be started again with)
    const int cheapest = RecruitCost("Rifleman");
    const bool noTeam = state.roster.empty() && (state.manpower <= 0 || state.requisition < cheapest);
    auto decide = [&](int outcome, const std::string& why)
    {
        state.outcome = outcome;
        state.outcomeWhy = why;
        // (its epilogue: won, at the capital, else the base)
        const Site* where = outcome != CampaignLost && capital ? capital : base ? base : capital;
        if (where)
        {
            state.cutscenes.push_back({CutsceneKind::Ending, Side::West, where->pos, outcome, where->name});
        }
        lines.push_back(std::string(CampaignResultTitle(outcome)) + ": " + why);
        state.log.push_back(why);
    };
    if (capital && capital->owner == Side::West)
    {
        decide(CampaignWon, capital->name + " is ours. The East's hold on the island is broken: the campaign is won.");
    }
    else if (theirs == 0 && !state.sites.empty())
    {
        decide(CampaignWon, "Not a site on the island is left to the East: the campaign is won.");
    }
    else if (base && base->owner == Side::East)
    {
        decide(CampaignLost, "The East has retaken " + base->name +
                                 ", our landing's base. The task force is withdrawn and you are relieved of command.");
    }
    else if (noTeam)
    {
        decide(CampaignLost, "No team is left to field, and nothing to raise another with. The task force is withdrawn "
                             "and you are relieved of command.");
    }
    else if (state.hardMode && state.operations >= HardModeOperations)
    {
        const float share = state.sites.empty() ? 0.0f : float(ours) / float(state.sites.size());
        const std::string held = std::to_string(ours) + " of " + std::to_string(state.sites.size()) + " sites held (" +
                                 std::to_string(int(share * 100 + 0.5f)) + "%) after " +
                                 std::to_string(HardModeOperations) + " operations";
        if (share >= HardModeDecisive)
        {
            decide(CampaignWon, held + ": a decisive victory.");
        }
        else if (share >= HardModePartial)
        {
            decide(CampaignPartialWin, held + ": the island is divided; a partial victory.");
        }
        else
        {
            decide(CampaignLost, held + ": too little. You are relieved of command.");
        }
    }
    else if (state.hardMode)
    {
        lines.push_back(std::to_string(HardModeOperations - state.operations) + " operations left (hard mode, recons not counted); " +
                        std::to_string(ours) + " of " + std::to_string(state.sites.size()) + " sites held.");
    }
    return state.outcome;
}

// --- save format ------------------------------------------------------------

std::string Save(const CampaignState& s)
{
    std::ostringstream o;
    o << "gpcampaign " << s.version << "\n";
    o << "world " << s.world << "\n";
    o << "seed " << s.seed << " " << s.rng << "\n";
    o << "turn " << s.turn << "\n";
    o << "clock " << s.startYear << " " << s.startMonth << " " << s.startDay << " " << s.minutes << "\n";
    if (s.lastFightAt >= 0)
    {
        o << "fight " << s.lastFight.x << " " << s.lastFight.z << " " << s.lastFightAt << "\n";
    }
    o << "requisition " << s.requisition << "\n";
    o << "manpower " << s.manpower << "\n";
    o << "nextid " << s.nextId << "\n";
    o << "player " << s.playerUnitId << "\n";
    o << "landed " << (s.landed ? 1 : 0) << "\n";
    o << "mosttaken " << s.mostTaken << "\n";
    o << "base " << s.baseSiteId << "\n";
    for (const auto& [id, n] : s.scoutsStopped)
    {
        o << "scoutsstopped " << id << " " << n << "\n";
    }
    for (const auto& [id, n] : s.saboteursStopped)
    {
        o << "saboteursstopped " << id << " " << n << "\n";
    }
    for (const auto& [id, r] : s.retakes)
    {
        o << "retake " << id << " " << r.failed << " " << r.men << "\n";
    }
    o << "hq " << s.hqSiteId << " " << s.scudAim << "\n";
    o << "hqfield " << s.hqField << " " << s.hqPos.x << " " << s.hqPos.z << " " << s.hqMoves << " " << s.scudAimSet << " "
      << s.scudAimPos.x << " " << s.scudAimPos.z << "\n";
    o << "radarnext " << s.radarSerial << " " << s.radarNextTurn << "\n";
    for (const Radar& r : s.radars)
    {
        o << "radar " << r.id << " " << r.pos.x << " " << r.pos.z << " " << r.moveTurn << " " << r.quietUntil << " "
          << r.reported << "\n";
    }
    o << "positionsturn " << s.positionsTurn << " " << s.hqReady << " " << s.hqGain << "\n";
    for (const FieldPosition& p : s.positions)
    {
        o << "position " << p.id << " " << int(p.side) << " " << int(p.kind) << " " << p.pos.x << " " << p.pos.z << " "
          << p.turn << " " << p.facing << " " << p.siteId << " " << p.strength << " " << p.sinceTurn << " " << p.hitTurn
          << " " << p.leaving << " " << p.known << " " << p.watch << " " << p.ready << " " << p.gain << " " << p.launchers << " " << p.mortars << "\n";
    }
    for (const PositionGap& g : s.positionGaps)
    {
        o << "positiongap " << int(g.side) << " " << int(g.kind) << " " << g.siteId << " " << g.until << "\n";
    }
    o << "lastcounter " << s.lastCounterattackTurn << "\n";
    o << "hqassets " << s.eastRadioDownUntil << " " << s.eastReinforceSlowUntil << " " << s.westRadioDownUntil << " "
      << s.westReinforceSlowUntil << " " << s.eastHqLost << " " << s.eastReconLost << " " << s.lastHqFireTurn << "\n";
    {
        const CampaignState::Between& b = s.between;
        o << "between " << b.points << " " << b.huntTurn << " " << b.hunted << " " << b.rosterOut << " " << b.assaultsTurn << "\n";
        for (const auto& [id, u] : b.upgrades)
        {
            o << "upgrade " << id << " " << u.level << " " << u.turn << "\n";
        }
        for (const auto& [id, until] : b.shaken)
        {
            if (until > s.turn)
            {
                o << "shaken " << id << " " << until << "\n";
            }
        }
        for (const CampaignState::Between::Alarm& a : b.alarms)
        {
            if (a.until > s.turn)
            {
                o << "alarm " << a.at.x << " " << a.at.z << " " << a.until << "\n";
            }
        }
        for (const Pos& p : b.spoiled)
        {
            o << "spoiled " << p.x << " " << p.z << "\n";
        }
        for (int id : b.assaults)
        {
            o << "keptassault " << id << "\n";
        }
        for (int k = 1; k <= 2; k++)
        {
            o << "special " << k << " " << b.teams[k].usedTurn << " " << b.teams[k].readyTurn << "\n";
        }
    }
    o << "scudword " << s.scudAimMove << " " << s.scudAimTurn << " " << s.scudAimError << "\n";
    if (s.plan.turn >= 0)
    {
        const CampaignState::Plan& p = s.plan;
        o << "plan " << p.turn << " " << p.type << " " << p.siteId << " " << p.unitId << " " << p.objective.x << " "
          << p.objective.z << " " << p.insertBy << " " << int(p.moved) << " " << p.insertion.x << " " << p.insertion.z << " "
          << p.support << " " << p.delta << " " << p.vehicle << " " << p.vehicleFor << " " << int(p.artillery) << " "
          << int(p.air) << " " << p.cas << " " << p.special << "\n";
        for (int t = 0; t < 3; t++)
        {
            const TeamPlan& team = p.teams[t];
            o << "planteam " << t << " " << int(team.placed) << " " << team.at.x << " " << team.at.z << " " << team.watch << " "
              << int(team.go) << " " << int(team.role) << " " << int(team.task) << " " << int(team.started) << " "
              << team.start.x << " " << team.start.z << " " << int(team.fire) << " " << int(team.reposition) << " "
              << team.vehicle << " " << team.route.size();
            for (const PlanPoint& w : team.route)
            {
                o << " " << w.at.x << " " << w.at.z << " " << w.pace << " " << w.rules << " " << w.stance;
            }
            o << "\n";
        }
    }
    o << "enemyteam " << s.lastTeamTurn << "\n";
    o << "scud " << s.eastScudDownUntil << " " << s.eastScudLost << " " << s.lastScudTurn << "\n";
    for (const auto& [key, b] : {std::pair<const char*, const CampaignState::Berth&>{"shipberth", s.shipBerth},
                                 std::pair<const char*, const CampaignState::Berth&>{"subberth", s.subBerth}})
    {
        if (b.siteId >= 0)
        {
            o << key << " " << b.siteId << " " << b.pos.x << " " << b.pos.z << " " << b.facing << " " << b.shore.x << " "
              << b.shore.z << " " << (b.sunk ? 1 : 0) << " " << (s.shipReported ? 1 : 0) << "\n";
        }
    }
    if (s.shipLaunchersOut > 0)
    {
        o << "shiplaunchers " << s.shipLaunchersOut << " " << s.shipRepairedTurn << "\n";
    }
    o << "air " << s.westAir << " " << s.eastAir << " " << s.eastAlertUntil << "\n";
    o << "rank " << s.rank << " " << s.rankPoints << " " << s.promotedTo << "\n";
    // (how the war ends: hard mode, and the outcome once decided; older saves have neither)
    o << "hardmode " << (s.hardMode ? 1 : 0) << "\n";
    o << "operations " << s.operations << "\n";
    o << "guba " << s.gubaFate << " " << s.eastLeaderlessUntil << "\n";
    for (const Cutscene& c : s.cutscenes)
    {
        o << "cutscene " << int(c.kind) << " " << int(c.side) << " " << c.pos.x << " " << c.pos.z << " " << c.detail << " "
          << c.at.x << " " << c.at.z << " " << c.text << "\n";
    }
    if (s.outcome != CampaignGoesOn)
    {
        o << "outcome " << s.outcome << " " << s.outcomeWhy << "\n";
    }
    o << "offensive " << s.offensive.target << " " << s.offensive.plannedTurn << " " << s.offensive.reserveId << " "
      << s.offensive.nextTurn << " " << s.offensive.recentLosses << " " << s.offensive.counterFrom << " "
      << s.offensive.stages.size();
    for (int id : s.offensive.stages)
    {
        o << " " << id;
    }
    o << "\n";
    for (const RoadLink& r : s.roads)
    {
        o << "road " << r.a << " " << r.b << " " << r.length << "\n";
    }
    o << "spetsnaz " << s.lastSpetsnazTurn << " " << s.eastAssets.size();
    for (int id : s.eastAssets)
    {
        o << " " << id;
    }
    o << "\n";
    o << "eastknows " << s.eastKnows.size();
    for (int id : s.eastKnows)
    {
        o << " " << id;
    }
    o << "\n";
    {
        const CampaignState::ArmourPool& a = s.armour;
        o << "armourpool";
        for (int k = 0; k < EnemyVehicleKinds; k++)
        {
            o << " " << a.stock[k] << " " << a.lost[k] << " " << a.abandoned[k];
        }
        o << " " << a.recentLosses << " " << a.counterattacks << " " << a.repairs.size();
        for (const auto& [kind, turn] : a.repairs)
        {
            o << " " << kind << " " << turn;
        }
        o << "\n";
    }
    for (const auto* p : {&s.eastProng, &s.westProng})
    {
        o << (p == &s.eastProng ? "eastprong " : "westprong ") << p->staging << " " << p->readyTurn << " " << int(p->known)
          << " " << p->bonusMen << " " << p->lastTurn << " " << int(p->hit) << " " << p->targets.size();
        for (int id : p->targets)
        {
            o << " " << id;
        }
        o << " " << p->attacks.size();
        for (int id : p->attacks)
        {
            o << " " << id;
        }
        o << "\n";
    }
    o << "pressure " << s.westPressure << " " << s.eastPressure << "\n";
    o << "lessons " << s.lessons.reconSpotted << " " << s.lessons.nightAssaults << " " << s.lessons.heavyGuns << " "
      << s.lessons.counterattacksFailed << " " << s.lessons.aircraftLost << " " << s.lessons.armourSeen << "\n";
    o << "casgrounded " << s.casGrounded[0] << " " << s.casGrounded[1] << " " << s.casGrounded[2] << " "
      << s.casGrounded[3] << "\n";
    o << "supportkits " << s.supportKit[0][0] << " " << s.supportKit[0][1] << " " << s.supportKit[1][0] << " "
      << s.supportKit[1][1] << "\n";
    for (const Downed& d : s.downed)
    {
        o << "downed " << d.id << " " << int(d.side) << " " << d.pos.x << " " << d.pos.z << " " << d.crew << " " << d.at
          << " " << d.aircraft << "\n";
    }
    for (const Prisoners& p : s.prisoners)
    {
        o << "prisoners " << p.siteId << " " << p.count << "\n";
    }
    o << "landing";
    for (int id : s.landingSites)
    {
        o << " " << id;
    }
    o << "\n";
    for (const Site& site : s.sites)
    {
        o << "site " << site.id << " " << int(site.kind) << " " << int(site.owner) << " " << site.pos.x << " "
          << site.pos.z << " " << site.scoutedTurn << " " << site.name << "\n";
        if (site.features)
        {
            o << "feature " << site.id << " " << site.features << "\n";
        }
    }
    for (const Unit& u : s.units)
    {
        o << "unit " << u.id << " " << int(u.side) << " " << int(u.kind) << " " << u.strength << " " << u.startStrength
          << " " << u.pos.x << " " << u.pos.z << " " << u.siteId << " " << u.morale << " " << u.route.x << " "
          << u.route.z << " " << u.guards << "\n";
    }
    for (const Intel& i : s.intel)
    {
        o << "intel " << i.unitId << " " << i.pos.x << " " << i.pos.z << " " << int(i.kind) << " " << i.seen << " "
          << i.low << " " << i.high << " " << i.turn << " " << i.confidence << " " << i.seenAt << "\n";
    }
    for (const std::string& id : s.unlocked)
    {
        o << "unlocked " << id << "\n";
    }
    for (const Patient& p : s.hospital)
    {
        o << "hospital " << p.back << " " << p.manpower << " " << p.soldier << "\n";
    }
    // roster <id> <kit> <slots>, then each slot's <weapon or -> <n> <magazines...>
    for (const TeamRecord& t : s.teams)
    {
        o << "team " << t.missions << " " << t.lost << " " << t.callsign << "\n";
    }
    // (the regulars and the special teams' men: told apart by their ids on loading)
    std::vector<RosterEntry> everyone = s.roster;
    for (const std::vector<RosterEntry>* men : {&s.between.regulars, &s.between.teams[1].roster, &s.between.teams[2].roster})
    {
        everyone.insert(everyone.end(), men->begin(), men->end());
    }
    for (const RosterEntry& r : everyone)
    {
        o << "soldier " << r.id << " " << (r.kit.empty() ? "-" : r.kit) << " " << r.missions << " " << r.team << " "
          << (r.leader ? 1 : 0) << " " << r.name << "\n";
    }
    for (const RosterEntry& r : everyone)
    {
        o << "roster " << r.id << " " << (r.kit.empty() ? "-" : r.kit) << " " << r.weapons.size();
        for (size_t k = 0; k < r.weapons.size(); k++)
        {
            const std::vector<int> none;
            const std::vector<int>& counts = k < r.counts.size() ? r.counts[k] : none;
            o << " " << (r.weapons[k].empty() ? "-" : r.weapons[k]) << " " << counts.size();
            for (int c : counts)
            {
                o << " " << c;
            }
        }
        o << "\n";
    }
    for (const std::string& line : s.log)
    {
        o << "log " << line << "\n";
    }
    return o.str();
}

bool Load(const std::string& text, CampaignState& out)
{
    CampaignState s;
    std::istringstream in(text);
    std::string line;
    bool header = false;
    bool operationsSaved = false; // (an older save: its turns count as the operations)
    auto rest = [](std::istringstream& ls)
    {
        std::string r;
        std::getline(ls, r);
        if (!r.empty() && r.front() == ' ')
        {
            r.erase(0, 1);
        }
        return r;
    };
    while (std::getline(in, line))
    {
        if (!line.empty() && line.back() == '\r')
        {
            line.pop_back();
        }
        std::istringstream ls(line);
        std::string key;
        ls >> key;
        int a = 0, b = 0;
        if (key == "gpcampaign")
        {
            ls >> s.version;
            header = true;
        }
        else if (key == "world")
        {
            s.world = rest(ls);
        }
        else if (key == "seed")
        {
            ls >> s.seed >> s.rng;
        }
        else if (key == "turn")
        {
            ls >> s.turn;
        }
        else if (key == "clock")
        {
            ls >> s.startYear >> s.startMonth >> s.startDay >> s.minutes;
            if (!ls || s.startMonth < 1 || s.startMonth > 12 || s.startDay < 1 || s.startDay > 31)
            {
                return false;
            }
        }
        else if (key == "fight")
        {
            ls >> s.lastFight.x >> s.lastFight.z >> s.lastFightAt;
        }
        else if (key == "manpower")
        {
            ls >> s.manpower;
        }
        else if (key == "requisition")
        {
            ls >> s.requisition;
        }
        else if (key == "nextid")
        {
            ls >> s.nextId;
        }
        else if (key == "player")
        {
            ls >> s.playerUnitId;
        }
        else if (key == "landed")
        {
            ls >> a;
            s.landed = a != 0;
        }
        else if (key == "mosttaken")
        {
            ls >> s.mostTaken;
        }
        else if (key == "hq")
        {
            ls >> s.hqSiteId >> s.scudAim;
        }
        else if (key == "radarnext")
        {
            ls >> s.radarSerial >> s.radarNextTurn;
        }
        else if (key == "radar")
        {
            Radar r;
            ls >> r.id >> r.pos.x >> r.pos.z >> r.moveTurn >> r.quietUntil >> r.reported;
            s.radars.push_back(r);
        }
        else if (key == "positionsturn")
        {
            ls >> s.positionsTurn >> s.hqReady;
            if (float gain = 0; ls >> gain && gain > 0)
            {
                s.hqGain = gain;
            }
        }
        else if (key == "position")
        {
            FieldPosition p;
            ls >> p.id >> a >> b >> p.pos.x >> p.pos.z >> p.turn >> p.facing >> p.siteId >> p.strength >> p.sinceTurn >>
                p.hitTurn >> p.leaving >> p.known >> p.watch >> p.ready >> p.gain >> p.launchers >> p.mortars;
            if (ls && a >= 0 && a <= int(Side::East) && b >= 0 && b < PositionKindCount)
            {
                p.side = Side(a);
                p.kind = PositionKind(b);
                s.positions.push_back(p);
            }
        }
        else if (key == "positiongap")
        {
            PositionGap g;
            ls >> a >> b >> g.siteId >> g.until;
            g.side = Side(a);
            g.kind = PositionKind(b);
            s.positionGaps.push_back(g);
        }
        else if (key == "hqfield")
        {
            ls >> s.hqField >> s.hqPos.x >> s.hqPos.z >> s.hqMoves >> s.scudAimSet >> s.scudAimPos.x >> s.scudAimPos.z;
        }
        else if (key == "base")
        {
            ls >> s.baseSiteId;
        }
        else if (key == "lastcounter")
        {
            ls >> s.lastCounterattackTurn;
        }
        else if (key == "hqassets")
        {
            ls >> s.eastRadioDownUntil >> s.eastReinforceSlowUntil >> s.westRadioDownUntil >> s.westReinforceSlowUntil >>
                s.eastHqLost >> s.eastReconLost >> s.lastHqFireTurn;
        }
        else if (key == "between")
        {
            ls >> s.between.points >> s.between.huntTurn >> s.between.hunted >> s.between.rosterOut >> s.between.assaultsTurn;
            s.between.rosterOut = std::clamp(s.between.rosterOut, 0, 2);
        }
        else if (key == "upgrade")
        {
            CampaignState::Between::Upgrade u;
            ls >> a >> u.level >> u.turn;
            s.between.upgrades[a] = u;
        }
        else if (key == "shaken")
        {
            ls >> a >> b;
            s.between.shaken[a] = b;
        }
        else if (key == "alarm")
        {
            CampaignState::Between::Alarm alarm;
            ls >> alarm.at.x >> alarm.at.z >> alarm.until;
            s.between.alarms.push_back(alarm);
        }
        else if (key == "spoiled")
        {
            Pos p;
            ls >> p.x >> p.z;
            s.between.spoiled.push_back(p);
        }
        else if (key == "keptassault")
        {
            ls >> a;
            s.between.assaults.push_back(a);
        }
        else if (key == "special")
        {
            int used = -1, ready = 0;
            ls >> a >> used >> ready;
            if (a >= 1 && a <= 2)
            {
                s.between.teams[a].usedTurn = used;
                s.between.teams[a].readyTurn = ready;
            }
        }
        else if (key == "scudword")
        {
            ls >> s.scudAimMove >> s.scudAimTurn >> s.scudAimError;
        }
        else if (key == "plan")
        {
            CampaignState::Plan& p = s.plan;
            ls >> p.turn >> p.type >> p.siteId >> p.unitId >> p.objective.x >> p.objective.z >> p.insertBy >> p.moved >>
                p.insertion.x >> p.insertion.z >> p.support >> p.delta >> p.vehicle >> p.vehicleFor >> p.artillery >>
                p.air >> p.cas;
            if (!(ls >> p.special))
            {
                p.special = 0;
            }
        }
        else if (key == "planteam")
        {
            int t = -1, go = 0, role = 0, task = 0, fire = 0, points = 0;
            TeamPlan team;
            ls >> t >> team.placed >> team.at.x >> team.at.z >> team.watch >> go >> role >> task >> team.started >>
                team.start.x >> team.start.z >> fire >> team.reposition >> team.vehicle >> points;
            if (ls && t >= 0 && t < 3)
            {
                team.go = TeamGo(std::clamp(go, 0, 3));
                team.role = TeamRole(std::clamp(role, 0, 2));
                team.task = TeamTask(std::clamp(task, 0, 2));
                team.fire = FireRule(std::clamp(fire, 0, 2));
                team.vehicle = std::clamp(team.vehicle, -1, SquadVehicleCount - 1);
                PlanPoint w;
                while (int(team.route.size()) < std::min(points, PlanRouteMost) &&
                       ls >> w.at.x >> w.at.z >> w.pace >> w.rules >> w.stance)
                {
                    w.pace = std::clamp(w.pace, 0, 2);
                    w.rules = w.rules == 4 ? 4 : std::clamp(w.rules, 0, 2);
                    w.stance = std::clamp(w.stance, 0, 2);
                    team.route.push_back(w);
                }
                s.plan.teams[t] = team;
            }
        }
        else if (key == "enemyteam")
        {
            ls >> s.lastTeamTurn;
        }
        else if (key == "scud")
        {
            ls >> s.eastScudDownUntil >> s.eastScudLost >> s.lastScudTurn;
        }
        else if (key == "shipberth" || key == "subberth")
        {
            CampaignState::Berth& b = key == "shipberth" ? s.shipBerth : s.subBerth;
            int sunk = 0, told = 0;
            ls >> b.siteId >> b.pos.x >> b.pos.z >> b.facing >> b.shore.x >> b.shore.z >> sunk >> told;
            b.sunk = sunk != 0;
            s.shipReported = told != 0;
        }
        else if (key == "shiplaunchers")
        {
            ls >> s.shipLaunchersOut >> s.shipRepairedTurn;
        }
        else if (key == "supportkits")
        {
            ls >> s.supportKit[0][0] >> s.supportKit[0][1] >> s.supportKit[1][0] >> s.supportKit[1][1];
        }
        else if (key == "spetsnaz")
        {
            size_t n = 0;
            ls >> s.lastSpetsnazTurn >> n;
            s.eastAssets.clear();
            for (size_t k = 0; k < n && k < 256; k++)
            {
                int id = -1;
                ls >> id;
                s.eastAssets.push_back(id);
            }
        }
        else if (key == "scoutsstopped" || key == "saboteursstopped")
        {
            int id = -1, n = 0;
            ls >> id >> n;
            (key == "scoutsstopped" ? s.scoutsStopped : s.saboteursStopped)[id] = n;
        }
        else if (key == "retake")
        {
            int id = -1;
            CampaignState::Retake r;
            ls >> id >> r.failed >> r.men;
            s.retakes[id] = r;
        }
        else if (key == "eastknows")
        {
            size_t n = 0;
            ls >> n;
            s.eastKnows.clear();
            for (size_t k = 0; k < n && k < 256; k++)
            {
                int id = -1;
                ls >> id;
                s.eastKnows.push_back(id);
            }
        }
        else if (key == "armourpool")
        {
            CampaignState::ArmourPool& a = s.armour;
            for (int k = 0; k < EnemyVehicleKinds; k++)
            {
                ls >> a.stock[k] >> a.lost[k] >> a.abandoned[k];
            }
            size_t n = 0;
            ls >> a.recentLosses >> a.counterattacks >> n;
            a.repairs.clear();
            for (size_t k = 0; k < n && k < 64; k++)
            {
                int kind = 0, turn = 0;
                ls >> kind >> turn;
                a.repairs.push_back({std::clamp(kind, 0, EnemyVehicleKinds - 1), turn});
            }
        }
        else if (key == "eastprong" || key == "westprong")
        {
            CampaignState::ProngPlan& p = key == "eastprong" ? s.eastProng : s.westProng;
            int known = 0, hit = 0;
            size_t n = 0;
            ls >> p.staging >> p.readyTurn >> known >> p.bonusMen >> p.lastTurn >> hit >> n;
            p.known = known != 0;
            p.hit = hit != 0;
            p.targets.clear();
            for (size_t k = 0; k < n && k < 8; k++)
            {
                int id = -1;
                ls >> id;
                p.targets.push_back(id);
            }
            n = 0;
            ls >> n;
            p.attacks.clear();
            for (size_t k = 0; k < n && k < 8; k++)
            {
                int id = -1;
                ls >> id;
                p.attacks.push_back(id);
            }
        }
        else if (key == "pressure")
        {
            ls >> s.westPressure >> s.eastPressure;
        }
        else if (key == "road")
        {
            RoadLink r;
            ls >> r.a >> r.b >> r.length;
            s.roads.push_back(r);
        }
        else if (key == "offensive")
        {
            size_t n = 0;
            ls >> s.offensive.target >> s.offensive.plannedTurn >> s.offensive.reserveId >> s.offensive.nextTurn >>
                s.offensive.recentLosses >> s.offensive.counterFrom >> n;
            s.offensive.stages.clear();
            for (size_t k = 0; k < n && k < 8; k++)
            {
                int id = -1;
                ls >> id;
                s.offensive.stages.push_back(id);
            }
        }
        else if (key == "lessons")
        {
            ls >> s.lessons.reconSpotted >> s.lessons.nightAssaults >> s.lessons.heavyGuns >>
                s.lessons.counterattacksFailed >> s.lessons.aircraftLost >> s.lessons.armourSeen;
        }
        else if (key == "casgrounded")
        {
            ls >> s.casGrounded[0] >> s.casGrounded[1] >> s.casGrounded[2] >> s.casGrounded[3];
        }
        else if (key == "hardmode")
        {
            ls >> a;
            s.hardMode = a != 0;
        }
        else if (key == "operations")
        {
            ls >> s.operations;
            operationsSaved = true;
        }
        else if (key == "guba")
        {
            ls >> s.gubaFate >> s.eastLeaderlessUntil;
        }
        else if (key == "cutscene")
        {
            Cutscene c;
            int side = 0;
            ls >> a >> side >> c.pos.x >> c.pos.z >> c.detail >> c.at.x >> c.at.z;
            c.kind = CutsceneKind(std::clamp(a, 0, int(CutsceneKind::Ending)));
            c.side = Side(std::clamp(side, 0, int(Side::None)));
            c.text = rest(ls);
            s.cutscenes.push_back(c);
        }
        else if (key == "outcome")
        {
            ls >> s.outcome;
            s.outcomeWhy = rest(ls);
        }
        else if (key == "rank")
        {
            ls >> s.rank >> s.rankPoints >> s.promotedTo;
            s.rank = std::clamp(s.rank, 0, RankCount - 1);
        }
        else if (key == "air")
        {
            ls >> s.westAir >> s.eastAir >> s.eastAlertUntil;
        }
        else if (key == "downed")
        {
            Downed d;
            int side = 0;
            ls >> d.id >> side >> d.pos.x >> d.pos.z >> d.crew >> d.at;
            d.side = Side(side);
            d.aircraft = rest(ls);
            s.downed.push_back(d);
        }
        else if (key == "prisoners")
        {
            Prisoners p;
            ls >> p.siteId >> p.count;
            s.prisoners.push_back(p);
        }
        else if (key == "landing")
        {
            while (ls >> a)
            {
                s.landingSites.push_back(a);
            }
        }
        else if (key == "site")
        {
            Site site;
            ls >> site.id >> a >> b >> site.pos.x >> site.pos.z >> site.scoutedTurn;
            site.kind = SiteKind(a);
            site.owner = Side(b);
            site.name = rest(ls);
            if (!ls && !ls.eof())
            {
                return false;
            }
            s.sites.push_back(site);
        }
        else if (key == "feature")
        {
            int id = 0;
            uint32_t flags = 0;
            if (ls >> id >> flags)
            {
                for (Site& site : s.sites)
                {
                    site.features = site.id == id ? flags : site.features;
                }
            }
        }
        else if (key == "unit")
        {
            Unit u;
            ls >> u.id >> a >> b >> u.strength >> u.startStrength >> u.pos.x >> u.pos.z >> u.siteId >> u.morale;
            if (!ls)
            {
                return false;
            }
            u.side = Side(a);
            u.kind = UnitKind(b);
            // a patrol's route (a save from before it: none, so here)
            if (!(ls >> u.route.x >> u.route.z))
            {
                u.route = u.pos;
            }
            // a defence line's town (a save from before them: none)
            if (!(ls >> u.guards))
            {
                u.guards = -1;
            }
            s.units.push_back(u);
        }
        else if (key == "intel")
        {
            Intel i;
            ls >> i.unitId >> i.pos.x >> i.pos.z >> a >> i.seen >> i.low >> i.high >> i.turn >> i.confidence;
            if (!ls)
            {
                return false;
            }
            i.kind = UnitKind(a);
            if (!(ls >> i.seenAt))
            {
                i.seenAt = 0;
            }
            s.intel.push_back(i);
        }
        else if (key == "log")
        {
            s.log.push_back(rest(ls));
        }
        else if (key == "unlocked")
        {
            s.unlocked.push_back(rest(ls));
        }
        else if (key == "team")
        {
            TeamRecord t;
            if (ls >> t.missions >> t.lost)
            {
                t.callsign = rest(ls);
                // the callsigns of earlier saves: the team's first two, the
                // fire teams' first
                if (t.callsign == "Ghost" || t.callsign == "Rapier")
                {
                    t.callsign = PlayerCallsign;
                }
                else if (t.callsign == "Hammer 1" || t.callsign == "Hammer 2")
                {
                    t.callsign = FireTeamCallsign(t.callsign.back() - '1');
                }
                if (!t.callsign.empty())
                {
                    s.teams.push_back(t);
                }
            }
        }
        else if (key == "soldier")
        {
            RosterEntry r;
            int leader = 0;
            if (ls >> r.id >> r.kit >> r.missions >> r.team >> leader)
            {
                r.kit = r.kit == "-" ? "" : r.kit;
                r.leader = leader != 0;
                r.name = rest(ls);
                s.roster.push_back(r);
            }
        }
        else if (key == "hospital")
        {
            Patient p;
            if (ls >> p.back >> p.manpower >> p.soldier)
            {
                s.hospital.push_back(p);
            }
        }
        else if (key == "roster")
        {
            RosterEntry r;
            size_t slots = 0;
            if (!(ls >> r.id >> r.kit >> slots) || slots > 8)
            {
                continue;
            }
            r.kit = r.kit == "-" ? "" : r.kit;
            bool ok = true;
            for (size_t k = 0; k < slots && ok; k++)
            {
                std::string weapon;
                size_t n = 0;
                ok = bool(ls >> weapon >> n) && n <= 8;
                std::vector<int> counts(ok ? n : 0);
                for (int& c : counts)
                {
                    ok = ok && bool(ls >> c);
                }
                r.weapons.push_back(weapon == "-" ? "" : CurrentWeaponClass(weapon));
                r.counts.push_back(counts);
            }
            if (ok)
            {
                // (the soldier's line came first: his loadout added to it)
                auto known = std::find_if(s.roster.begin(), s.roster.end(), [&](const RosterEntry& e) { return e.id == r.id; });
                if (known != s.roster.end())
                {
                    known->kit = r.kit.empty() ? known->kit : r.kit;
                    known->weapons = std::move(r.weapons);
                    known->counts = std::move(r.counts);
                }
                else
                {
                    s.roster.push_back(std::move(r));
                }
            }
        }
    }
    if (!header || s.world.empty())
    {
        return false;
    }
    // (a campaign saved before the enemy's turn: the landing's site)
    for (int id : s.landingSites)
    {
        const Site* site = s.FindSite(id);
        s.baseSiteId = s.landed && s.baseSiteId < 0 && site && site->owner == Side::West ? id : s.baseSiteId;
    }
    SortRosters(s);
    if (!s.roster.empty())
    {
        EnsureRoster(s); // (a campaign from before the roster)
    }
    if (!operationsSaved)
    {
        s.operations = s.turn;
    }
    out = std::move(s);
    return true;
}

const char* SideName(Side side)
{
    switch (side)
    {
        case Side::West:
            return "NATO";
        case Side::East:
            return "Russian";
        case Side::Resistance:
            return "Resistance";
        default:
            return "none";
    }
}

const char* SiteKindName(SiteKind kind)
{
    switch (kind)
    {
        case SiteKind::Capital:
            return "capital";
        case SiteKind::City:
            return "town";
        case SiteKind::Village:
            return "village";
        case SiteKind::Local:
            return "site";
        case SiteKind::Hill:
            return "hill";
    }
    return "site";
}

const char* EchelonName(Echelon echelon)
{
    switch (echelon)
    {
        case Echelon::Team:
            return "team";
        case Echelon::Squad:
            return "squad";
        case Echelon::Platoon:
            return "platoon";
        case Echelon::Company:
            return "company";
    }
    return "unit";
}

// --- the armory -------------------------------------------------------------

const std::vector<ArmoryItem>& Armory()
{
    // {id, name, description, cost, sites held, needs (another item first),
    //  weapons, attachment options (label or part of one), kit classes}
    static const std::vector<ArmoryItem> items = {
        {"doublemags", "Double magazines", "Two magazines taped together: every other reload is faster. Heavier, with more sway standing.", 100, 0, "",
         {}, {"Double"}, {}},
        {"aimpoint", "CCO", "The CCO red dot sight for the rifles, and the M4 that comes with it.", 150, 1, "",
         {"GR_M4CCO", "GR_M4_c"}, {"CCO"}, {}},
        // the magnifying and night optics: class by class
        {"acog_rifleman", "ACOG (riflemen)", "The 4x ACOG on the riflemen's rifles.", 250, 2, "", {}, {"ACOG"}, {},
         "Rifleman"},
        // (theirs the ELCAN M145, its id from when it was the ACOG: the saves')
        {"acog_support", "ELCAN (gunners)", "The 3.4x ELCAN on the gunners' machine guns.", 250, 2, "", {}, {"ACOG", "ELCAN"}, {},
         "Support"},
        {"acog_specialist", "ACOG (demolitions)", "The 4x ACOG on the demolitions men's rifles.", 250, 2, "", {},
         {"ACOG"}, {}, "Specialist"},
        {"acog_sniper", "ACOG (snipers)", "The 4x ACOG on the snipers' rifles.", 250, 2, "sniper", {}, {"ACOG"}, {},
         "Sniper"},
        // (the pistols' are free: OptionAllowed's `pistol`)
        {"suppressors", "Rifle suppressors", "Suppressors for the rifles and submachine guns, and the suppressed MP5s.", 300, 1, "",
         {"GR_MP5SD", "GR_UziSD"}, {"Suppress"}, {}},
        {"m240", "M240 for the gunners", "The M240G in the gunner's kit: 7.62 mm belts, 100 a box.",
         150, 1, "", {"GR_M240"}, {}, {}},
        {"sniper", "Snipers", "The sniper class on the gear screen: the M24 and the M21.", 300, 1, "",
         {}, {}, {"Sniper"}},
        {"sr25", "SR-25", "The semi-automatic SR-25 for the snipers.", 250, 1, "sniper", {"GR_SR25"}, {}, {}},
        {"m82", "M82 heavy sniper rifle", "The .50 calibre M82 for the snipers.", 300, 2, "sniper", {"GR_M82"}, {},
         {}},
        {"nvscope_rifleman", "AN/PVS-4 (riflemen)", "The AN/PVS-4 night scope on the riflemen's rifles.", 300, 2, "",
         {}, {"AN/PVS-4"}, {}, "Rifleman"},
        {"nvscope_support", "AN/PVS-4 (gunners)", "The AN/PVS-4 on the gunners' machine guns (and the M240's own).",
         300, 2, "", {"GR_M240NV"}, {"AN/PVS-4"}, {}, "Support"},
        {"nvscope_specialist", "AN/PVS-4 (demolitions)", "The AN/PVS-4 on the demolitions men's rifles.", 300, 2, "",
         {}, {"AN/PVS-4"}, {}, "Specialist"},
        {"nvscope_sniper", "AN/PVS-4 (snipers)", "The AN/PVS-4 on the snipers' rifles.", 300, 2, "sniper", {},
         {"AN/PVS-4"}, {}, "Sniper"},
        {"carlgustaf", "Carl Gustaf", "The 84 mm recoilless rifle for the demolitions man.", 200, 2, "",
         {"CarlGustavLauncher"}, {}, {}},
        {"stinger", "Stinger", "Shoulder-fired anti-aircraft missiles.", 200, 3, "", {"AALauncher"}, {}, {}},
        // crew-served weapons for the player's own team to carry in parts and
        // set up (Delta has its own from the start; the owner 12-07)
        {"m252", "M252 mortar", "The 81 mm M252 for your team, carried in parts: tube, mount with sight, base "
         "plate, and the ammunition packs.", 300, 2, "", {"GR_M252Tube", "GR_M252Mount", "GR_M252BasePlate", "GR_M252Ammo"},
         {}, {}},
        {"melios", "MELIOS rangefinder", "The AN/PVS-6 MELIOS in place of the team leader's binoculars: the distance to "
         "what it looks at, by laser.", 150, 1, "", {"GR_MELIOS"}, {}, {}},
        {"tow", "TOW", "The M220 TOW for your team, carried in parts: traverse with the launch tube, tripod, "
         "sight and battery, and the missiles.", 400, 3, "", {"GR_TOWTraverse", "GR_TOWTripod", "GR_TOWSight", "GR_TOWMissiles"},
         {}, {}},
    };
    return items;
}

namespace
{
const ArmoryItem* FindItem(const std::string& id)
{
    for (const ArmoryItem& item : Armory())
    {
        if (item.id == id)
        {
            return &item;
        }
    }
    return nullptr;
}

bool SameText(const std::string& a, const std::string& b)
{
    return a.size() == b.size() &&
           std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) { return std::tolower(x) == std::tolower(y); });
}
} // namespace

int SitesHeld(const CampaignState& state)
{
    return int(std::count_if(state.sites.begin(), state.sites.end(),
                             [](const Site& s) { return s.owner == Side::West; }));
}

bool Unlocked(const CampaignState& state, const std::string& id)
{
    return std::find(state.unlocked.begin(), state.unlocked.end(), id) != state.unlocked.end();
}

std::string CannotUnlock(const CampaignState& state, const std::string& id)
{
    const ArmoryItem* item = FindItem(id);
    if (!item)
    {
        return "unknown";
    }
    if (Unlocked(state, id))
    {
        return "unlocked";
    }
    if (!item->needs.empty() && !Unlocked(state, item->needs))
    {
        const ArmoryItem* first = FindItem(item->needs);
        return "needs " + (first ? first->name : item->needs) + " first";
    }
    if (SitesHeld(state) < item->sitesHeld)
    {
        return "needs " + std::to_string(item->sitesHeld) + (item->sitesHeld == 1 ? " site" : " sites") + " held";
    }
    if (state.requisition < item->cost)
    {
        return "needs " + std::to_string(item->cost) + " requisition";
    }
    return "";
}

bool Unlock(CampaignState& state, const std::string& id)
{
    if (!CannotUnlock(state, id).empty())
    {
        return false;
    }
    const ArmoryItem* item = FindItem(id);
    state.requisition -= item->cost;
    state.unlocked.push_back(id);
    state.log.push_back(ClockText(state, state.minutes) + ": requisitioned " + item->name + " (-" +
                        std::to_string(item->cost) + ").");
    return true;
}

std::string CurrentWeaponClass(const std::string& weaponClass)
{
    // (the gr mod's RemovedWeapons: what took each one's place)
    static const std::pair<const char*, const char*> replaced[] = {
        {"GR_M9", "GR_M92FS"},      {"GR_M9SD", "GR_M92FSSD"},  {"GR_M1911", "GR_M92FS"},  {"GR_HK4", "GR_Makarov"},
        {"GR_OICW", "GR_M4"},       {"GR_OICWGL", "GR_M16_ig"},  {"GR_AN94", "GR_AK74"},    {"GR_AN94GL", "GR_AK74_ig"},
        {"GR_Groza", "GR_9A91"},    {"GR_FAL", "GR_M14"},      {"GR_SA25", "GR_Uzi"},
        {"GR_Z84", "GR_Uzi"},       {"GR_VZ58", "GR_AK47"},     {"GR_DP", "GR_PKM"},       {"GR_RP46", "GR_PKM"},
        {"GR_MG3", "GR_M240"},      {"GR_PSG1", "GR_SR25"},     {"GR_L96", "GR_M24"},      {"GR_M98", "GR_M24"},
        {"GR_MM1", "GR_M4"},        {"GR_SVDS", "GR_SVD"},
        // (Ghost Recon's own models: the user's with the same fitted, the owner 12-15)
        {"GR_M16GL", "GR_M16_ig"},  {"GR_M4CCO", "GR_M4_c"},    {"GR_AK74GL", "GR_AK74_ig"}};
    const size_t bar = weaponClass.find('_', 3);
    const std::string base = weaponClass.substr(0, bar);
    for (const auto& [old, now] : replaced)
    {
        if (SameText(base, old))
        {
            return now;
        }
    }
    // the one VSS with options for both: with the OKP-7 it is the AS Val now,
    // and its 10-round magazine is no option any more (the VSS's own)
    if (SameText(base, "GR_VSS") && bar != std::string::npos)
    {
        std::string codes = weaponClass.substr(bar + 1);
        if (codes.find('r') != std::string::npos)
        {
            return "GR_ASVal_r";
        }
        // (nor is the AS Val's metal stock, "x")
        codes.erase(std::remove_if(codes.begin(), codes.end(), [](char c) { return c == 't' || c == 'x'; }), codes.end());
        return codes.empty() || codes == "q" ? "GR_VSS" : "GR_VSS_" + codes; // (the PSO-1 alone: as it comes)
    }
    // the AS Val with the VSS's wooden stock ("y"): its own only, now
    if (SameText(base, "GR_ASVal") && bar != std::string::npos)
    {
        std::string codes = weaponClass.substr(bar + 1);
        codes.erase(std::remove(codes.begin(), codes.end(), 'y'), codes.end());
        return codes.empty() || codes == "i" ? "GR_ASVal" : "GR_ASVal_" + codes;
    }
    return weaponClass;
}

bool WeaponAllowed(const CampaignState& state, const std::string& weaponClass)
{
    // out of the campaign for now
    for (const char* withdrawn : {"GR_OICW", "GR_OICWGL", "GR_M98", "GR_L96", "GR_PSG1", "GR_SA80", "GR_MM1"})
    {
        if (SameText(withdrawn, weaponClass))
        {
            return false;
        }
    }
    for (const ArmoryItem& item : Armory())
    {
        for (const std::string& w : item.weapons)
        {
            if (SameText(w, weaponClass) && !Unlocked(state, item.id) &&
                !(item.id.find('_') != std::string::npos && Unlocked(state, item.id.substr(0, item.id.find('_')))))
            {
                return false;
            }
        }
    }
    return true;
}

bool OptionAllowed(const CampaignState& state, const std::string& label, const std::string& kitClass, bool pistol)
{
    const std::string kit = SameText(kitClass, "Medic")      ? "Rifleman" // (he carries a rifleman's rifle)
                            : SameText(kitClass, "Engineer") ? "Specialist"
                                                             : kitClass;
    // a pistol's suppressor: from the start
    if (pistol && label.find("Suppress") != std::string::npos)
    {
        return true;
    }
    // special forces only (the team is not; the mod also keeps it to Black Ops)
    if (label.find("MasterKey") != std::string::npos)
    {
        return false;
    }
    for (const ArmoryItem& item : Armory())
    {
        // (another class's item: not his)
        if (!item.kit.empty() && !kit.empty() && !SameText(item.kit, kit))
        {
            continue;
        }
        // (a campaign that bought an optic before it was class by class: all of them)
        const std::string legacy = item.id.substr(0, item.id.find('_'));
        for (const std::string& o : item.options)
        {
            if (label.find(o) != std::string::npos && !Unlocked(state, item.id) &&
                !(legacy != item.id && Unlocked(state, legacy)))
            {
                return false;
            }
        }
    }
    return true;
}

bool KitAllowed(const CampaignState& state, const std::string& kit)
{
    // the special forces: not a class the team picks (theirs are missions of
    // their own, later)
    if (SameText(kit, "BlackOps"))
    {
        return false;
    }
    for (const ArmoryItem& item : Armory())
    {
        for (const std::string& k : item.kits)
        {
            if (SameText(k, kit) && !Unlocked(state, item.id))
            {
                return false;
            }
        }
    }
    return true;
}
// --- insertion -------------------------------------------------------------------

const char* RideName(Ride ride)
{
    switch (ride)
    {
        case Ride::Humvees:
            return "HMMWVs";
        case Ride::Truck:
            return "a truck";
        case Ride::M113:
            return "an M113";
        case Ride::M2A2:
            return "an M2A2";
        case Ride::Blackhawk:
        case Ride::BlackhawkJump:
            return "an MH-60K";
        case Ride::PlaneJump:
            return "a plane";
        case Ride::Boats:
            return "rubber boats";
        default:
            return "foot";
    }
}

const char* RideClass(Ride ride)
{
    switch (ride)
    {
        case Ride::Humvees:
            return "HMMWV";
        case Ride::Truck:
            return "Truck5tOpen";
        case Ride::M113:
            return "M113";
        case Ride::M2A2:
            return "Bradley";
        case Ride::Blackhawk:
        case Ride::BlackhawkJump:
            return "GR_MH60K_Grey";
        case Ride::Boats:
            return "GR_CRRC";
        default:
            return "";
    }
}

int RideSeats(Ride ride)
{
    switch (ride)
    {
        case Ride::Humvees:
            return 3;
        case Ride::Truck:
            return 12;
        case Ride::M113:
            return 8;
        case Ride::M2A2:
            return 6;
        case Ride::Blackhawk:
        case Ride::BlackhawkJump:
        case Ride::PlaneJump:
            return 12;
        case Ride::Boats:
            return 6;
        default:
            return 0;
    }
}

bool RideStays(Ride ride)
{
    return ride == Ride::M113 || ride == Ride::M2A2;
}

bool RideJumps(Ride ride)
{
    return ride == Ride::BlackhawkJump || ride == Ride::PlaneJump;
}

InsertionPlan PlanInsertion(const CampaignState& state, const MissionOffer& offer, int men,
                            const InsertionGround& ground)
{
    InsertionPlan plan;
    auto ride = [&](Ride r)
    {
        plan.ride = r;
        plan.vehicles = std::max(1, (std::max(1, men) + RideSeats(r) - 1) / RideSeats(r));
        plan.why.clear();
        return plan;
    };
    auto foot = [&](const char* why)
    {
        plan.ride = Ride::Foot;
        plan.vehicles = 0;
        plan.why = why;
        return plan;
    };
    // the landing: flown in, or put ashore by boats on a coast; a raid on a
    // moored ship too, from a beach near it
    if (offer.boat)
    {
        return ride(Ride::Boats);
    }
    if (offer.landing)
    {
        return ride(Ride::Blackhawk);
    }
    const bool helicopter = state.westAir > 0 && !ground.airDefence && !ShipKeepsHelicoptersOut(state, offer);
    // the player's own choice (MissionPlan), as long as it can be had
    if (offer.insertBy == InsertBy::Foot)
    {
        return foot("as you planned");
    }
    if (offer.insertBy == InsertBy::Helicopter)
    {
        return helicopter && ground.open ? ride(Ride::Blackhawk) : foot("the Black Hawk cannot land there");
    }
    if (offer.insertBy == InsertBy::HelicopterJump)
    {
        return helicopter ? ride(Ride::BlackhawkJump) : foot("no helicopter can get there");
    }
    if (offer.insertBy == InsertBy::PlaneJump)
    {
        return HeldFeature(state, FeatureAirfield) ? ride(Ride::PlaneJump) : foot("no airfield held for the plane");
    }
    if (offer.insertBy == InsertBy::Vehicle)
    {
        if (!ground.open)
        {
            return foot("the insertion point is in the woods");
        }
        const bool tracked = SitesHeld(state) >= ArmourSitesHeld && (offer.type == MissionType::Assault || !offer.roadIn);
        if (!offer.roadIn && !tracked)
        {
            return foot("no road in from our lines");
        }
        if (tracked)
        {
            return ride(men <= RideSeats(Ride::M2A2)                    ? Ride::M2A2
                        : men <= RideSeats(Ride::M113) || !offer.roadIn ? Ride::M113
                                                                        : Ride::Truck);
        }
        return ride(offer.type != MissionType::Assault || offer.id % 2 == 0 ? Ride::Humvees : Ride::Truck);
    }
    // a downed crew: a Black Hawk if no AA is near, else driven or walked
    if (offer.type == MissionType::Rescue && helicopter && ground.open)
    {
        return ride(Ride::Blackhawk);
    }
    // a strategic site: a heliborne assault
    if (offer.type == MissionType::Assault && offer.siteFeatures != 0 && helicopter && ground.open)
    {
        return ride(Ride::Blackhawk);
    }
    // no road in from our lines: tracked vehicles, or a Black Hawk, or on foot
    if (offer.type == MissionType::Assault && !offer.roadIn)
    {
        if (SitesHeld(state) >= ArmourSitesHeld && ground.open && ground.outOfSight)
        {
            return ride(men <= RideSeats(Ride::M2A2) ? Ride::M2A2 : Ride::M113);
        }
        if (helicopter && ground.open)
        {
            return ride(Ride::Blackhawk);
        }
        return foot("no road in from our lines");
    }
    if (offer.type == MissionType::Defend)
    {
        return foot("already there");
    }
    if (offer.type == MissionType::Saboteurs)
    {
        return foot("a HMMWV waits at the site");
    }
    if (!ground.open)
    {
        return foot("the insertion point is in the woods");
    }
    if (!ground.outOfSight)
    {
        return foot("vehicles would be heard there");
    }
    // a recon, a hunt, a rescue: quietly, in HMMWVs, where they can drive
    if (offer.type != MissionType::Assault)
    {
        return ground.flat ? ride(Ride::Humvees) : foot("no way in for vehicles");
    }
    // an assault: the armour once a few sites are held (an M2A2 carries 6,
    // an M113 8, more than that a truck); before that a truck or HMMWVs
    if (SitesHeld(state) >= ArmourSitesHeld)
    {
        return ride(men <= RideSeats(Ride::M2A2) ? Ride::M2A2 : men <= RideSeats(Ride::M113) ? Ride::M113 : Ride::Truck);
    }
    return ride(offer.id % 2 ? Ride::Truck : Ride::Humvees);
}

std::string InsertionText(const InsertionPlan& plan, int men)
{
    std::string text = std::to_string(men) + (men == 1 ? " man" : " men") + ", inserted ";
    if (plan.ride == Ride::Foot)
    {
        return text + "on foot" + (plan.why.empty() ? "" : " (" + plan.why + ")");
    }
    if (RideJumps(plan.ride))
    {
        return text + "by parachute from " + RideName(plan.ride);
    }
    if (plan.ride == Ride::Humvees)
    {
        return text + "by " + std::to_string(plan.vehicles) + (plan.vehicles == 1 ? " HMMWV" : " HMMWVs");
    }
    if (plan.ride == Ride::Boats)
    {
        return text + "by " + std::to_string(plan.vehicles) + (plan.vehicles == 1 ? " rubber boat" : " rubber boats");
    }
    if (plan.vehicles > 1)
    {
        return text + "by " + std::to_string(plan.vehicles) + " " + RideClass(plan.ride) + "s";
    }
    return text + "by " + RideName(plan.ride) + (RideStays(plan.ride) ? " (it stays to support the assault)" : "");
}
} // namespace Poseidon::Campaign
