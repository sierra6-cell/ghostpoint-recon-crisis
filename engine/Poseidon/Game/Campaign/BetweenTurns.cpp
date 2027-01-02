#include <Poseidon/Game/Campaign/BetweenTurns.hpp>

#include <Poseidon/Game/Campaign/MissionPlan.hpp>
#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/PositionPlan.hpp>
#include <Poseidon/Game/Campaign/Unattended.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
constexpr float AlarmReach = 3000;
constexpr float SpecialReach = 6000;   // from the nearest site of ours
constexpr float SpecialMargin = 1100;  // the mission area round the way in and the objective
constexpr int SpecialEach = 2;         // missions of each kind on offer
constexpr int OfficerGarrison = 6;     // a garrison this strong has an officer worth the trip
constexpr int SpecialMissions = 4;     // (their experience: old hands)

Pos Toward(Pos from, Pos to, float metres)
{
    const float d = std::max(Distance(from, to), 1.0f);
    return {from.x + (to.x - from.x) / d * metres, from.z + (to.z - from.z) / d * metres};
}

const Site* Nearest(const CampaignState& state, Pos at, Side side)
{
    const Site* best = nullptr;
    for (const Site& s : state.sites)
    {
        if (s.owner == side && (!best || Distance(s.pos, at) < Distance(best->pos, at)))
        {
            best = &s;
        }
    }
    return best;
}

std::string Points(int n)
{
    return std::to_string(n) + (n == 1 ? " operations point" : " operations points");
}

bool Same(const std::string& a, const std::string& b)
{
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y)
                                              { return std::tolower((unsigned char)x) == std::tolower((unsigned char)y); });
}

// The men of a special team by their place in it: what each carries.
struct Place
{
    const char* kit;
    std::vector<std::string> weapons; // weapon, sidearm, launcher
};
const std::vector<Place>& Places(int kind)
{
    static const std::vector<Place> forces = {{"BlackOps", {"GR_M4_c", "GR_Mk23_sl", ""}},
                                              {"BlackOps", {"GR_MP5_s", "GR_Mk23_sl", ""}},
                                              {"BlackOps", {"GR_M4_c", "GR_Mk23_sl", "LAWLauncher"}},
                                              {"BlackOps", {"GR_M4_c", "GR_Mk23_sl", "GR_AT4"}}};
    static const std::vector<Place> snipers = {{"Sniper", {"GR_M24", "GR_M92FSSD", ""}}, {"Rifleman", {"GR_M4_c", "GR_M92FSSD", ""}}};
    return kind == SniperPair ? snipers : forces;
}
constexpr int SpecialIds = 100000; // (their men's ids are never a regular's)

void MakeUp(CampaignState& state, int kind)
{
    std::vector<RosterEntry>& men = state.between.teams[kind].roster;
    const std::vector<Place>& places = Places(kind);
    for (int k = 0; k < int(places.size()); k++)
    {
        if (std::any_of(men.begin(), men.end(), [&](const RosterEntry& r) { return r.id % 10 == k; }))
        {
            continue;
        }
        RosterEntry r;
        r.id = kind * SpecialIds + state.turn * 10 + k;
        r.kit = places[k].kit;
        r.weapons = places[k].weapons;
        r.name = SoldierName(state);
        r.missions = SpecialMissions;
        r.team = 1;
        men.push_back(r);
    }
    std::sort(men.begin(), men.end(), [](const RosterEntry& a, const RosterEntry& b) { return a.id % 10 < b.id % 10; });
    // (all of them out, whatever was changed the last time; the first leads)
    for (size_t k = 0; k < men.size(); k++)
    {
        men[k].leader = k == 0;
        men[k].team = 1;
    }
}

// One of their missions, before the turn's own.
MissionOffer Special(const CampaignState& state, MissionOffer o, int kind)
{
    o.special = kind;
    o.friendlySupport = o.supportWanted = 0;
    o.brief += std::string(" Before your own mission this turn: ") + (kind == SpecialForces ? "4 men" : "2 men") +
               " with gear of their own (" + Points(SpecialCost[kind]) + "). Men lost are not replaced for some turns.";
    if (!o.strikeGranted)
    {
        o.artillery = false;
    }
    (void)state;
    return o;
}

MissionOffer At(MissionType type, const Site& site, const Unit* garrison, const Site& from, float out)
{
    MissionOffer o;
    o.type = type;
    o.siteId = site.id;
    o.targetUnitId = garrison ? garrison->id : -1;
    o.objective = site.pos;
    o.insertion = Toward(site.pos, from.pos, std::min(out, Distance(from.pos, site.pos) * 0.8f));
    o.centre = {(o.insertion.x + o.objective.x) / 2, (o.insertion.z + o.objective.z) / 2};
    o.boundary = Distance(o.insertion, o.objective) / 2 + SpecialMargin;
    return o;
}

std::string RangeOf(const Intel& i)
{
    return i.low == i.high ? std::to_string(i.low) : std::to_string(i.low) + " to " + std::to_string(i.high);
}

void Add(std::vector<std::string>& lines, const std::vector<std::string>& more)
{
    lines.insert(lines.end(), more.begin(), more.end());
}
} // namespace

// --- operations points ------------------------------------------------------------

int OpsForIntel(const MissionOffer& offer, const MissionResult& result)
{
    int points = 0;
    if (offer.type == MissionType::Recon && result.objectiveDone)
    {
        points += OpsForRecon;
        const int right = int(std::count_if(result.report.begin(), result.report.end(), [](const ReportLine& l) { return l.right; }));
        points += right >= 3 ? OpsForReport : 0;
    }
    points += result.documents ? OpsForDocuments : 0;
    points += result.crewCaptured > 0 || result.campPapers ? OpsForCaptives : 0;
    return points;
}

// --- upgrades ---------------------------------------------------------------------

const char* UpgradeName(int level)
{
    static const char* const names[] = {"none", "sandbag positions and more men", "machine gun positions",
                                        "anti-tank weapons and a mortar"};
    return names[std::clamp(level, 0, UpgradeLevels)];
}

int UpgradeCost(int level)
{
    static const int cost[] = {0, 4, 6, 8};
    return cost[std::clamp(level, 0, UpgradeLevels)];
}

int UpgradeMen(int level)
{
    static const int men[] = {0, 4, 6, 10};
    return men[std::clamp(level, 0, UpgradeLevels)];
}

int UpgradeOf(const CampaignState& state, int siteId)
{
    const auto it = state.between.upgrades.find(siteId);
    const Site* site = state.FindSite(siteId);
    return it != state.between.upgrades.end() && site && site->owner == Side::West ? std::clamp(it->second.level, 0, UpgradeLevels) : 0;
}

std::string CannotUpgrade(const CampaignState& state, int siteId)
{
    const Site* site = state.FindSite(siteId);
    if (!site || site->owner != Side::West)
    {
        return "not ours";
    }
    const int level = UpgradeOf(state, siteId);
    if (level >= UpgradeLevels)
    {
        return "as strong as it gets";
    }
    const auto it = state.between.upgrades.find(siteId);
    if (level > 0 && it != state.between.upgrades.end() && it->second.turn == state.turn)
    {
        return "one level a turn";
    }
    if (state.between.points < UpgradeCost(level + 1))
    {
        return "needs " + Points(UpgradeCost(level + 1));
    }
    return "";
}

bool UpgradeSite(CampaignState& state, int siteId)
{
    if (!CannotUpgrade(state, siteId).empty())
    {
        return false;
    }
    const int level = UpgradeOf(state, siteId) + 1;
    state.between.points -= UpgradeCost(level);
    state.between.upgrades[siteId] = {level, state.turn};
    state.log.push_back(ClockText(state, state.minutes) + ": " + state.FindSite(siteId)->name + " strengthened: " + UpgradeName(level) +
                        " (-" + Points(UpgradeCost(level)) + ").");
    return true;
}

void UpgradeDamaged(CampaignState& state, int siteId, std::vector<std::string>& lines)
{
    const int level = UpgradeOf(state, siteId);
    if (level > 0)
    {
        state.between.upgrades[siteId].level = level - 1;
        lines.push_back("The fight cost " + state.FindSite(siteId)->name + " some of its defences: " +
                        (level > 1 ? "it is down to " + std::string(UpgradeName(level - 1)) : std::string("nothing is left of them")) + ".");
    }
}

DefenceMortars MortarsFor(const CampaignState& state, int siteId, Pos at)
{
    DefenceMortars m;
    if (UpgradeOf(state, siteId) >= 3)
    {
        m.there = m.own = true;
        m.at = at;
        return m;
    }
    for (const FieldPosition& p : state.positions)
    {
        if (p.side == Side::West && p.kind == PositionKind::MortarPit && p.ready >= 0.5f && p.strength > 0 &&
            Distance(p.pos, at) <= PitHelps && (!m.there || Distance(p.pos, at) < Distance(m.at, at)))
        {
            m.there = true;
            m.at = p.pos;
            m.pitId = p.id;
        }
    }
    return m;
}

// --- the special teams --------------------------------------------------------------

const char* SpecialName(int kind)
{
    return kind == SniperPair ? "Sniper pair" : "Special Forces";
}

std::string SpecialBlocked(const CampaignState& state, int kind)
{
    const CampaignState::Between& b = state.between;
    if (!state.landed)
    {
        return "no base yet";
    }
    if (state.rank < SpecialRank[kind])
    {
        return std::string("from ") + RankName(SpecialRank[kind]);
    }
    if (b.teams[kind].usedTurn == state.turn)
    {
        return "out already this turn";
    }
    if (const int turns = b.teams[kind].readyTurn - state.turn; turns > 0)
    {
        return "making up its losses, " + std::to_string(turns) + (turns == 1 ? " more turn" : " more turns");
    }
    if (b.points < SpecialCost[kind])
    {
        return "needs " + Points(SpecialCost[kind]);
    }
    return "";
}

void SpecialOffers(const CampaignState& state, std::vector<MissionOffer>& offers)
{
    std::vector<MissionOffer> special;
    const std::optional<Pos> battery = BatteryAt(state);
    // his sites within reach, and what we know of each
    struct Target
    {
        const Site* site;
        const Site* from;
        const Unit* garrison;
        const Intel* known;
        float distance;
    };
    std::vector<Target> targets;
    for (const Site& site : state.sites)
    {
        const Site* from = site.owner == Side::East ? Nearest(state, site.pos, Side::West) : nullptr;
        if (from && Distance(from->pos, site.pos) <= SpecialReach)
        {
            const Unit* g = state.GarrisonOf(site.id);
            targets.push_back({&site, from, g, g ? state.FindIntel(g->id) : nullptr, Distance(from->pos, site.pos)});
        }
    }
    std::stable_sort(targets.begin(), targets.end(), [](const Target& a, const Target& b) { return a.distance < b.distance; });
    auto seen = [&](const Target& t)
    { return (t.site->scoutedTurn >= 0 && state.turn - t.site->scoutedTurn < 3) || (t.known && t.known->confidence >= 0.6f); };
    // guns on a garrison, called by them: the fire missions given
    auto mark = [&](int kind)
    {
        const Target* best = nullptr;
        for (const Target& t : targets)
        {
            if (battery && t.known && t.garrison && t.known->confidence >= 0.2f && Distance(*battery, t.site->pos) <= ArtilleryRange &&
                (!best || t.known->high > best->known->high))
            {
                best = &t;
            }
        }
        if (!best)
        {
            return;
        }
        MissionOffer o = At(MissionType::Recon, *best->site, best->garrison, *best->from, 900);
        o.title = std::string(SpecialName(kind)) + (kind == SniperPair ? ": spot for the artillery at " : ": mark artillery targets at ") +
                  best->site->name;
        o.brief = "Intel puts " + RangeOf(*best->known) + " enemy at " + best->site->name + ". Get to where you can see them and call the "
                  "battery's fire on them from the map's radio: the fire missions are given for this. What they kill is gone "
                  "from the garrison. Report what you saw, and get back to the insertion point.";
        o.strikeGranted = o.artillery = true;
        special.push_back(Special(state, o, kind));
    };
    if (SpecialBlocked(state, SpecialForces).empty())
    {
        for (const MissionOffer& o : offers)
        {
            if (o.type == MissionType::Saboteurs)
            {
                MissionOffer hunt = o;
                hunt.title = "Special Forces: hunt the saboteurs near " + GridText(o.objective);
                special.push_back(Special(state, hunt, SpecialForces));
            }
        }
        for (const MissionOffer& o : offers)
        {
            if (o.type == MissionType::Raid && o.raidAsset >= 0)
            {
                MissionOffer raid = o;
                raid.title = "Special Forces: " + std::string(1, char(std::tolower((unsigned char)o.title[0]))) + o.title.substr(1);
                raid.brief += " They carry satchel charges.";
                special.push_back(Special(state, raid, SpecialForces));
            }
        }
        // deep: what nobody has looked at lately, his strategic points first, past any line of his
        std::vector<const Target*> deep;
        for (const Target& t : targets)
        {
            const bool regular = std::any_of(offers.begin(), offers.end(), [&](const MissionOffer& o)
                                             { return o.type == MissionType::Recon && o.siteId == t.site->id; });
            if (!seen(t) && !regular)
            {
                deep.push_back(&t);
            }
        }
        std::stable_sort(deep.begin(), deep.end(), [](const Target* a, const Target* b) { return (a->site->features != 0) > (b->site->features != 0); });
        for (size_t k = 0; k < deep.size() && k < size_t(SpecialEach); k++)
        {
            const Target& t = *deep[k];
            MissionOffer o = At(MissionType::Recon, *t.site, t.garrison, *t.from, 900);
            o.title = "Special Forces: deep recon of " + t.site->name;
            o.brief = "Behind his lines: find out what holds " + t.site->name +
                      (t.site->features ? " (" + FeatureText(t.site->features) + ")" : std::string()) +
                      ". Avoid contact: see them, stay unseen, and come back to the insertion point.";
            special.push_back(Special(state, o, SpecialForces));
        }
        mark(SpecialForces);
    }
    if (SpecialBlocked(state, SniperPair).empty())
    {
        int n = 0;
        for (const MissionOffer& o : offers)
        {
            if (o.type == MissionType::Recon && o.siteId >= 0 && n < SpecialEach)
            {
                MissionOffer recon = o;
                const Site* site = state.FindSite(o.siteId);
                recon.title = "Sniper pair: recon " + (site ? site->name : std::string("the objective"));
                recon.brief += " From a distance: you have the scope for it.";
                special.push_back(Special(state, recon, SniperPair));
                n++;
            }
        }
        n = 0;
        for (const Target& t : targets)
        {
            if (n >= SpecialEach || !t.garrison || !t.known || t.known->confidence < 0.4f || t.known->high < OfficerGarrison ||
                Shaken(state, t.garrison->id))
            {
                continue;
            }
            MissionOffer o = At(MissionType::Raid, *t.site, t.garrison, *t.from, 900);
            o.officer = true;
            o.title = "Sniper pair: kill the officer at " + t.site->name;
            o.brief = "The garrison at " + t.site->name + " (" + RangeOf(*t.known) + " men) has an officer running it. Find a place to see "
                      "him from, kill him, and get back to the insertion point. Without him they send no one to attack us for " +
                      std::to_string(OfficerShakenTurns) + " turns, and break sooner when they are attacked.";
            special.push_back(Special(state, o, SniperPair));
            n++;
        }
        mark(SniperPair);
    }
    // (his ship is the special forces' now: the regular squad's raids go at the rest)
    const std::vector<Asset> assets = EnemyAssets(state);
    offers.erase(std::remove_if(offers.begin(), offers.end(),
                                [&](const MissionOffer& o)
                                {
                                    return o.type == MissionType::Raid && o.raidAsset >= 0 &&
                                           std::any_of(assets.begin(), assets.end(), [&](const Asset& a)
                                                       { return a.id == o.raidAsset && a.kind == AssetKind::MissileShip; });
                                }),
                 offers.end());
    offers.insert(offers.end(), special.begin(), special.end());
}

void UseRoster(CampaignState& state, int kind)
{
    CampaignState::Between& b = state.between;
    kind = std::clamp(kind, 0, 2);
    if (b.rosterOut == kind)
    {
        return;
    }
    (b.rosterOut == SpecialNone ? b.regulars : b.teams[b.rosterOut].roster) = std::move(state.roster);
    if (kind != SpecialNone)
    {
        MakeUp(state, kind);
    }
    std::vector<RosterEntry>& from = kind == SpecialNone ? b.regulars : b.teams[kind].roster;
    state.roster = std::move(from);
    from.clear();
    b.rosterOut = kind;
}

void SortRosters(CampaignState& state)
{
    CampaignState::Between& b = state.between;
    std::vector<RosterEntry> men[3];
    for (RosterEntry& r : state.roster)
    {
        men[std::clamp(r.id / SpecialIds, 0, 2)].push_back(std::move(r));
    }
    state.roster = std::move(men[b.rosterOut]);
    for (int k = 0; k < 3; k++)
    {
        (k == SpecialNone ? b.regulars : b.teams[k].roster) = k == b.rosterOut ? std::vector<RosterEntry>() : std::move(men[k]);
    }
}

bool SpecialWeapon(int kind, const std::string& weaponClass)
{
    // (no machine guns, no crew-served weapons or their parts)
    static const char* const neither[] = {"GR_M249", "GR_M240", "GR_M240NV", "GR_M60", "CarlGustavLauncher", "GR_CarlGustavRounds", "GR_M2Receiver",
                                          "GR_M2Tripod", "GR_M2Ammo", "GR_M252Tube", "GR_M252Mount", "GR_M252BasePlate", "GR_M252Ammo",
                                          "GR_TOWTraverse", "GR_TOWTripod", "GR_TOWSight", "GR_TOWMissiles", "AALauncher", "GR_OICW",
                                          "GR_OICWGL", "GR_M98", "GR_L96", "GR_PSG1", "GR_SA80", "GR_MM1"};
    static const char* const sniper[] = {"GR_M24", "GR_M14", "GR_SR25", "GR_M82"};
    static const char* const launchers[] = {"LAWLauncher", "GR_AT4"};
    auto is = [&](const char* name) { return Same(name, weaponClass); };
    return std::none_of(std::begin(neither), std::end(neither), is) &&
           !(kind == SpecialForces && std::any_of(std::begin(sniper), std::end(sniper), is)) &&
           !(kind == SniperPair && std::any_of(std::begin(launchers), std::end(launchers), is));
}

void SpecialBack(CampaignState& state, const MissionOffer& offer, const MissionResult& result, std::vector<std::string>& lines)
{
    const int kind = offer.special;
    if (kind == SpecialNone)
    {
        return;
    }
    CampaignState::Between& b = state.between;
    b.points = std::max(0, b.points - SpecialCost[kind]);
    b.teams[kind].usedTurn = state.turn;
    if (const int out = result.friendlyLost + int(result.wounded.size()); out > 0)
    {
        b.teams[kind].readyTurn = state.turn + 1 + SpecialRebuild + out;
        lines.push_back(std::string(SpecialName(kind)) + ": " + std::to_string(out) + (out == 1 ? " man" : " men") +
                        (result.wounded.empty() ? " lost" : " lost or wounded") + ". The team is out of it for " +
                        std::to_string(SpecialRebuild + out) + " turns.");
    }
    if (result.alerted)
    {
        Alarm(state, offer.objective, 1);
        lines.push_back("They were seen: his garrisons near there are on alert for your own mission this turn.");
    }
    UseRoster(state, SpecialNone);
}

// --- shaken garrisons and alarms ------------------------------------------------------

bool Shaken(const CampaignState& state, int unitId)
{
    const auto it = state.between.shaken.find(unitId);
    return it != state.between.shaken.end() && state.turn < it->second;
}

void Shake(CampaignState& state, int unitId, int turns)
{
    int& until = state.between.shaken[unitId];
    until = std::max(until, state.turn + turns);
}

void Alarm(CampaignState& state, Pos at, int turns)
{
    std::vector<CampaignState::Between::Alarm>& alarms = state.between.alarms;
    alarms.erase(std::remove_if(alarms.begin(), alarms.end(), [&](const CampaignState::Between::Alarm& a) { return a.until <= state.turn; }),
                 alarms.end());
    alarms.push_back({at, state.turn + turns});
}

bool Alarmed(const CampaignState& state, Pos at)
{
    return std::any_of(state.between.alarms.begin(), state.between.alarms.end(), [&](const CampaignState::Between::Alarm& a)
                       { return state.turn < a.until && Distance(a.at, at) <= AlarmReach; });
}

// --- artillery on an area ---------------------------------------------------------------

const Site* TownShelled(const CampaignState& state, Pos at)
{
    for (const Site& s : state.sites)
    {
        if (CiviliansPresent(s) && !(s.features & (FeatureAirfield | FeatureMilitaryBase)) && Distance(s.pos, at) <= TownReach)
        {
            return &s;
        }
    }
    return nullptr;
}

std::string TownWarning(const CampaignState& state, Pos at)
{
    const Site* town = TownShelled(state, at);
    return town ? "Nobody has made sure that the people of " + town->name + " are out of it: -" + std::to_string(ShelledRank) +
                      " rank points, -" + std::to_string(ShelledRequisition) + " requisition."
                : std::string();
}

void PayForTown(CampaignState& state, Pos at, std::vector<std::string>& lines)
{
    if (const Site* town = TownShelled(state, at))
    {
        state.rankPoints = std::max(0, state.rankPoints - ShelledRank);
        state.requisition = std::max(0, state.requisition - ShelledRequisition);
        lines.push_back("Papa Bear: there were people in " + town->name + " when it was shelled (-" + std::to_string(ShelledRank) +
                        " rank points, -" + std::to_string(ShelledRequisition) + " requisition).");
    }
}

bool AreaFireAvailable(const CampaignState& state, Pos at, std::string* why)
{
    const std::optional<Pos> battery = BatteryAt(state);
    const Site* base = state.FindSite(state.baseSiteId);
    std::string no;
    if (!state.landed || !base || base->owner != Side::West)
    {
        no = "no base for the battery";
    }
    else if (!battery)
    {
        no = "the battery was destroyed, and is not replaced yet";
    }
    else if (Distance(*battery, at) > ArtilleryRange)
    {
        no = "out of the battery's range";
    }
    else if (std::any_of(state.sites.begin(), state.sites.end(),
                         [&](const Site& s) { return s.owner == Side::West && Distance(s.pos, at) < AreaFireSafety; }) ||
             std::any_of(state.positions.begin(), state.positions.end(),
                         [&](const FieldPosition& p) { return p.side == Side::West && Distance(p.pos, at) < AreaFireSafety; }))
    {
        no = "too near our own men";
    }
    else if (const int wait = FireCooldown(state, at, HqFireCooldown) - (state.turn - state.lastHqFireTurn); wait > 0)
    {
        no = "the battery fired lately: " + std::to_string(wait) + (wait == 1 ? " more turn" : " more turns");
    }
    else if (state.requisition < AreaFireCost)
    {
        no = "needs " + std::to_string(AreaFireCost) + " requisition";
    }
    if (why)
    {
        *why = no;
    }
    return no.empty();
}

std::vector<std::string> AreaFireTargets(const CampaignState& state, Pos at)
{
    std::vector<std::string> targets;
    for (const Intel& i : state.intel)
    {
        const Unit* u = state.FindUnit(i.unitId);
        if (!u || u->side != Side::East || u->strength <= 0 || Distance(i.pos, at) > AreaFireReach)
        {
            continue;
        }
        const Site* site = u->siteId >= 0 ? state.FindSite(u->siteId) : nullptr;
        targets.push_back((site ? "the garrison of " + site->name : std::string("infantry")) + ", " + RangeOf(i) +
                          (i.confidence >= 0.7f   ? " men, well located"
                           : i.confidence >= 0.4f ? " men, roughly located"
                                                  : " men, by old reports"));
    }
    for (const FieldPosition& p : state.positions)
    {
        if (p.side == Side::East && p.known && Distance(p.pos, at) <= AreaFireReach)
        {
            targets.push_back("his " + std::string(PositionName(p.kind)));
        }
    }
    for (const Asset& a : EnemyAssets(state))
    {
        if (a.kind != AssetKind::Commander && a.kind != AssetKind::Submarine && EnemyAssetKnown(state, a) && Distance(a.pos, at) <= AreaFireReach)
        {
            targets.push_back(EnemyAssetName(a.kind));
        }
    }
    for (const Radar& r : state.radars)
    {
        if (r.reported && RadarActive(state, r) && Distance(r.pos, at) <= AreaFireReach)
        {
            targets.push_back("the radar BRM-1K reported there");
        }
    }
    return targets;
}

std::vector<std::string> ShellShip(CampaignState& state)
{
    const float roll = WarRoll(state);
    const float sinks = FireChance(state, ShipFireSinks, state.shipBerth.pos);
    if (roll < sinks)
    {
        return EnemyAssetDestroyed(state, AssetKind::MissileShip, "sunk by our battery");
    }
    if (roll < sinks + ShipFireHurts && ShipLaunchersOut(state) < ShipLaunchers)
    {
        const int before = ShipLaunchersOut(state);
        state.shipLaunchersOut = before + 1;
        state.shipRepairedTurn = std::max(before > 0 ? state.shipRepairedTurn : 0, state.turn + 1 + ShipLauncherRepair);
        return {"Papa Bear: the battery hit his missile ship: one of its launchers is out for " + std::to_string(ShipLauncherRepair) +
                " turns, but it is still afloat."};
    }
    return {"Papa Bear: the battery fired on his missile ship: the rounds fell in the water round it."};
}

std::vector<std::string> AreaFireMission(CampaignState& state, Pos at)
{
    if (!AreaFireAvailable(state, at, nullptr))
    {
        return {};
    }
    state.requisition -= AreaFireCost;
    state.lastHqFireTurn = state.turn;
    std::vector<std::string> lines = {"Papa Bear: the battery fired on grid " + GridText(at) + " (-" + std::to_string(AreaFireCost) +
                                      " requisition)."};
    PayForTown(state, at, lines);
    bool seen = false; // (something we know of was hit, or we would not know)
    // his men there: the better we know where they are, the more of them
    for (Unit& u : state.units)
    {
        if (u.side != Side::East || u.strength <= 0 || Distance(u.pos, at) > AreaFireReach)
        {
            continue;
        }
        Intel* known = nullptr;
        for (Intel& i : state.intel)
        {
            known = i.unitId == u.id ? &i : known;
        }
        const float aim = known ? std::clamp(known->confidence, 0.0f, 1.0f) : 0.0f;
        const float part = (0.08f + 0.32f * aim) * (0.7f + 0.6f * WarRoll(state)) * FireChance(state, 1, at);
        // (never the whole of a garrison: a site has to be assaulted)
        const Site* site = u.siteId >= 0 ? state.FindSite(u.siteId) : nullptr;
        const int down = std::clamp(int(std::lround(part * float(u.strength))), 0, std::max(0, u.strength - (site ? 2 : 1)));
        u.strength -= down;
        Shake(state, u.id, ShakenTurns);
        if (!known)
        {
            continue;
        }
        seen = true;
        known->low = std::max(1, known->low - down);
        known->high = std::max(known->low, known->high - down);
        lines.push_back("About " + std::to_string(down) + " of " + (site ? "the garrison of " + site->name : std::string("the infantry there")) +
                        " down. " + (site ? "It holds, shaken and on alert." : "The rest are shaken."));
    }
    Alarm(state, at, ShakenTurns);
    // his positions there
    std::vector<int> hit;
    for (const FieldPosition& p : state.positions)
    {
        if (p.side == Side::East && Distance(p.pos, at) <= AreaFireReach)
        {
            hit.push_back(p.id);
        }
    }
    for (const int id : hit)
    {
        const FieldPosition* p = FindFieldPosition(state, id);
        const std::string what = "his " + std::string(PositionName(p->kind)) + " at grid " + GridText(p->pos);
        if (WarRoll(state) >= FireChance(state, p->known ? PositionFireHit : PositionFireHit / 2, p->pos))
        {
            continue;
        }
        seen = true;
        if (WarRoll(state) < PositionFireKill)
        {
            lines.push_back("It destroyed " + what + ": he will not be back there.");
            Add(lines, PositionLost(state, id, Side::None));
        }
        else
        {
            lines.push_back("It hit " + what + ": men down there, and he will likely move what is left.");
            PositionHeld(state, id, p->strength * 2 / 3);
        }
    }
    // his HQ assets, his ship, his radars
    for (const Asset& a : EnemyAssets(state))
    {
        if (a.kind == AssetKind::Commander || a.kind == AssetKind::Submarine || Distance(a.pos, at) > AreaFireReach)
        {
            continue;
        }
        if (a.kind == AssetKind::MissileShip)
        {
            seen = true;
            Add(lines, ShellShip(state));
        }
        else if (WarRoll(state) < FireChance(state, EnemyAssetKnown(state, a) ? HqFireStale : HqFireStale / 2, a.pos))
        {
            seen = true;
            Add(lines, EnemyAssetDestroyed(state, a.kind, "destroyed by our battery"));
        }
    }
    std::vector<int> radars;
    for (const Radar& r : state.radars)
    {
        if (RadarActive(state, r) && Distance(r.pos, at) <= AreaFireReach)
        {
            radars.push_back(r.id);
        }
    }
    for (const int id : radars)
    {
        seen = true;
        Add(lines, RadarShelled(state, id));
    }
    if (!seen)
    {
        lines.push_back("No one saw what it hit: recon the place to find out.");
    }
    const std::string stamp = ClockText(state, state.minutes);
    for (const std::string& line : lines)
    {
        state.log.push_back(stamp + ": " + line);
    }
    return lines;
}

// --- a fire team after the saboteurs ------------------------------------------------------

bool TeamAway(const CampaignState& state)
{
    return state.between.huntTurn == state.turn;
}

float HuntChance(const CampaignState& state, int unitId, std::string* why)
{
    auto no = [&](const char* text)
    {
        if (why)
        {
            *why = text;
        }
        return -1.f;
    };
    const Unit* u = state.FindUnit(unitId);
    const Intel* i = state.FindIntel(unitId);
    if (!u || u->kind != UnitKind::Spetsnaz || u->strength <= 0 || !i || i->turn < state.turn)
    {
        return no("they are gone");
    }
    if (TeamAway(state))
    {
        return no("out already this turn");
    }
    if (state.manpower < SupportTeamCost)
    {
        return no("needs 10 manpower");
    }
    // (as Unattended: theirs count double, hard to catch; the guards of what
    // they came for, the team, and a helicopter looking for them)
    const float ours = float(CutGarrisonHolders + FireTeam) * 0.8f * (state.westAir > 0 ? UnattendedSpotter : 1.f);
    const float theirs = float(u->strength) * 2;
    return std::clamp(ours / (ours + theirs), 0.05f, 0.95f);
}

std::vector<std::string> SendHunters(CampaignState& state, int unitId)
{
    const float chance = HuntChance(state, unitId);
    if (chance < 0)
    {
        return {};
    }
    Unit* u = state.FindUnit(unitId);
    const std::string team = FireTeamCallsign(HuntTeam);
    const bool stopped = WarRoll(state) < chance;
    const int lost = int(WarRoll(state) * 2.99f) + (stopped ? 0 : 1);
    const int lossCost = HeldFeature(state, FeatureHospital) ? HospitalLossCost : SupportLossCost;
    const int cost = SupportTeamCost + std::min(lost, FireTeam) * OtherSquadLossCost(lossCost);
    state.manpower = std::max(0, state.manpower - cost);
    state.between.huntTurn = state.turn;
    state.between.hunted = unitId;
    std::vector<std::string> lines;
    const std::string losses = " (" + std::to_string(std::min(lost, FireTeam)) + " of ours lost; -" + std::to_string(cost) + " manpower).";
    if (stopped)
    {
        lines.push_back(team + " found the saboteurs and stopped them" + losses);
        if (++state.saboteursStopped[u->guards] == SaboteurGiveUp)
        {
            lines.push_back("Papa Bear: that is " + std::to_string(SaboteurGiveUp) + " of his saboteur teams stopped going for the same thing: he has given up on it.");
        }
        u->strength = 0;
    }
    else
    {
        lines.push_back(team + " lost the saboteurs: they are still out there" + losses);
    }
    lines.push_back(team + " is not back in time for your mission this turn.");
    const std::string stamp = ClockText(state, state.minutes);
    for (const std::string& line : lines)
    {
        state.log.push_back(stamp + ": " + line);
    }
    return lines;
}

} // namespace Poseidon::Campaign
