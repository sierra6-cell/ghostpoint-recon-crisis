#include <Poseidon/Game/Campaign/Campaign.hpp>

#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/AICenter.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/Locale/Stringtable/CodepageTranscode.hpp>
#include <Poseidon/UI/Locale/Stringtable/Stringtable.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>

// (Logging.hpp's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

// Game/Commands/GameStateExtWorld.cpp (the createUnit command's worker; it is
// defined at global scope there, after `using namespace Poseidon`)
void CreateUnit(Poseidon::AIGroup* group, Poseidon::Foundation::RString type,
                const Poseidon::Foundation::Vector3P& position, Poseidon::Foundation::RString init, float skill,
                Poseidon::Rank rank);

namespace Poseidon::Campaign
{
namespace
{
enum class Phase
{
    Idle,
    Choosing, // the campaign screen: pick a mission
    Running,  // the mission is being played
    Debrief,  // the result is shown; ending the mission next
};

// One group spawned for the mission, tied to a campaign unit.
struct Spawned
{
    int unitId = -1; // -1: the friendly support squad
    bool atObjective = false;
    OLink<AIGroup> group;
    std::vector<OLink<EntityAI>> soldiers;
    int maxSeen = 0;
    Vector3 seenAt;
};

Phase s_phase = Phase::Idle;
CampaignState s_state;
std::vector<MissionOffer> s_offers;
int s_selected = 0;
MissionOffer s_mission;
std::vector<Spawned> s_spawned;
std::vector<OLink<EntityAI>> s_team; // the player's team at insertion
OLink<AIGroup> s_playerGroup;
std::vector<std::string> s_debrief;
bool s_debriefWon = false;
bool s_reconSeen = false; // recon: the objective has been looked at
bool s_confirmNew = false;
bool s_savedGrab = false;
float s_nextCheck = 0;
float s_nextWarning = 0;
float s_clock = 0;
float s_missionStartTime = 0; // game time (s) at insertion

float GameSeconds()
{
    return GWorld && GWorld->GetGameState() ? float(GWorld->GetGameState()->Evaluate("time")) : 0.f;
}

constexpr int MaxPhysicalEnemy = 48;
constexpr int MaxGroupSize = 8;
constexpr float OutsideFail = 200; // metres past the boundary that fail the mission

float Now()
{
    using namespace std::chrono;
    return duration<float>(steady_clock::now().time_since_epoch()).count();
}

std::filesystem::path SavePath(const std::string& world)
{
    return std::filesystem::path(GamePaths::Instance().UserContentDir()) / "campaign" / (world + ".gpc");
}

void WriteSave()
{
    const auto path = SavePath(s_state.world);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    out << Save(s_state);
    LOG_INFO(Mission, "Campaign: saved turn {} to {}", s_state.turn, path.string());
}

bool ReadSave(const std::string& world, CampaignState& state)
{
    std::ifstream in(SavePath(world), std::ios::binary);
    if (!in)
    {
        return false;
    }
    std::stringstream text;
    text << in.rdbuf();
    return Load(text.str(), state) && state.world == world;
}

Pos ToPos(Vector3Par v)
{
    return {v.X(), v.Z()};
}

Vector3 ToVector(Pos p)
{
    float dx, dz;
    const float y = GLandscape ? GLandscape->RoadSurfaceYAboveWater(p.x, p.z, &dx, &dz) : 0;
    return Vector3(p.x, y, p.z);
}

std::string Num(float v)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%.1f", v);
    return buf;
}

std::string ScriptPos(Pos p)
{
    return "[" + Num(p.x) + "," + Num(p.z) + ",0]";
}

void Exec(const std::string& script)
{
    if (GWorld && GWorld->GetGameState())
    {
        GWorld->GetGameState()->Execute(script.c_str());
    }
}

void Hint(const std::string& text)
{
    if (GWorld && GWorld->UI())
    {
        GWorld->UI()->ShowHint(RString(text.c_str()));
    }
}

AIGroup* PlayerGroup()
{
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* unit = player ? player->Brain() : nullptr;
    return unit ? unit->GetGroup() : nullptr;
}

bool Alive(const EntityAI* ai)
{
    if (!ai || ai->IsDammageDestroyed())
    {
        return false;
    }
    const AIUnit* unit = ai->CommanderUnit();
    return unit && unit->GetLifeState() == AIUnit::LSAlive;
}

// --- the island's sites -----------------------------------------------------

std::vector<SiteSeed> ReadSites()
{
    std::vector<SiteSeed> seeds;
    const ParamEntry* world = (Pars >> "CfgWorlds").FindEntry(Glob.header.worldname);
    const ParamEntry* names = world ? world->FindEntry("Names") : nullptr;
    for (int i = 0; names && i < names->GetEntryCount(); i++)
    {
        const ParamEntry& item = names->GetEntry(i);
        if (!item.IsClass() || !item.FindEntry("position") || !item.FindEntry("name"))
        {
            continue;
        }
        const ParamEntry* typeEntry = item.FindEntry("type");
        const std::string type = typeEntry ? (const char*)RString(*typeEntry) : "";
        SiteSeed seed;
        if (type == "NameCityCapital")
        {
            seed.kind = SiteKind::Capital;
        }
        else if (type == "NameCity")
        {
            seed.kind = SiteKind::City;
        }
        else if (type == "NameVillage")
        {
            seed.kind = SiteKind::Village;
        }
        else if (type == "NameLocal")
        {
            seed.kind = SiteKind::Local;
        }
        else
        {
            continue; // marine names, view points
        }
        seed.name = (const char*)DecodeLegacyTextToRString(item >> "name", GLanguage);
        seed.pos = {float((item >> "position")[0]), float((item >> "position")[1])};
        if (seed.name.empty())
        {
            continue;
        }
        seeds.push_back(seed);
    }
    // the highest hilltops, at least 1.5 km from each other and from towns
    if (GLandscape)
    {
        std::vector<Vector3> tops;
        const AutoArray<Vector3>& mountains = GLandscape->GetMountains();
        for (int i = 0; i < mountains.Size(); i++)
        {
            tops.push_back(mountains[i]);
        }
        std::sort(tops.begin(), tops.end(), [](const Vector3& a, const Vector3& b) { return a.Y() > b.Y(); });
        int hills = 0;
        for (const Vector3& top : tops)
        {
            if (hills >= 12)
            {
                break;
            }
            const Pos p = ToPos(top);
            bool close = false;
            for (const SiteSeed& s : seeds)
            {
                close = close || Distance(s.pos, p) < 1500;
            }
            if (close)
            {
                continue;
            }
            SiteSeed seed;
            seed.kind = SiteKind::Hill;
            seed.pos = p;
            seed.name = "Hill " + std::to_string(int(std::lround(top.Y())));
            seeds.push_back(seed);
            hills++;
        }
    }
    return seeds;
}

// --- building the mission ---------------------------------------------------

const char* const EastTypes[] = {"SoldierEB",   "SoldierEB", "SoldierEMG", "SoldierEB",
                                 "SoldierELAW", "SoldierEB", "SoldierEG",  "SoldierEB"};
const char* const WestTypes[] = {"SoldierWB",   "SoldierWB", "SoldierWMG", "SoldierWB",
                                 "SoldierWLAW", "SoldierWB", "SoldierWG",  "SoldierWB"};

AIGroup* NewGroup(TargetSide side, Pos at)
{
    AICenter* center = GWorld->GetCenter(side);
    if (!center || center->NGroups() >= MaxGroups)
    {
        return nullptr;
    }
    Ref<AIGroup> group = new AIGroup();
    center->AddGroup(group);
    group->AddFirstWaypoint(ToVector(at));
    Mission mis;
    mis._action = Mission::Arcade;
    center->SendMission(group, mis);
    return group;
}

// Spawns `count` soldiers of a side round `at` (spread `radius`) as one group.
Spawned SpawnGroup(TargetSide side, int unitId, int count, Pos at, float radius, float skill)
{
    Spawned spawned;
    spawned.unitId = unitId;
    AIGroup* group = NewGroup(side, at);
    if (!group)
    {
        return spawned;
    }
    spawned.group = group;
    const char* const* types = side == TWest ? WestTypes : EastTypes;
    for (int i = 0; i < count && i < MaxGroupSize; i++)
    {
        const float a = 2.399963f * i; // golden angle: an even scatter
        const float r = radius * std::sqrt((i + 0.5f) / count);
        const Pos p{at.x + r * std::cos(a), at.z + r * std::sin(a)};
        const char* type = (side == TEast && i == 0 && unitId >= 0 && s_state.FindUnit(unitId) &&
                            s_state.FindUnit(unitId)->kind == UnitKind::Headquarters)
                               ? "OfficerE"
                               : types[i % 8];
        ::CreateUnit(group, type, ToVector(p), "", skill, i == 0 ? RankSergeant : RankPrivate);
    }
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = group->UnitWithID(id))
        {
            spawned.soldiers.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    return spawned;
}

// Script waypoints for a spawned group (the scripting commands do the
// bookkeeping the arcade waypoints need).
void Waypoints(AIGroup* group, const std::string& body)
{
    if (!group)
    {
        return;
    }
    GWorld->GetGameState()->VarSet("gpcampgroup", GameValueExt(group));
    Exec(body);
}

void MoveTeamTo(Pos at, Pos facing)
{
    const float dir = std::atan2(facing.x - at.x, facing.z - at.z) * 57.29578f;
    const float rx = std::cos(dir / 57.29578f), rz = -std::sin(dir / 57.29578f); // right of the facing
    const float fx = std::sin(dir / 57.29578f), fz = std::cos(dir / 57.29578f);
    std::string script;
    for (size_t i = 0; i < s_team.size(); i++)
    {
        if (!s_team[i])
        {
            continue;
        }
        // a wedge behind the leader
        const float side = (i % 2 ? -1.f : 1.f) * 3.f * float((i + 1) / 2);
        const float back = -4.f * float((i + 1) / 2);
        const Pos p{at.x + rx * side + fx * back, at.z + rz * side + fz * back};
        GWorld->GetGameState()->VarSet(("gpcampman" + std::to_string(i)).c_str(), GameValueExt(s_team[i].GetLink()));
        script += "gpcampman" + std::to_string(i) + " setPos " + ScriptPos(p) + "; gpcampman" + std::to_string(i) +
                  " setDir " + Num(dir) + "; ";
    }
    Exec(script);
}

void BuildMission()
{
    s_spawned.clear();
    // the template mission has only West units: the East needs its side
    if (!GWorld->GetCenter(TEast))
    {
        Exec("createCenter east; east setFriend [west, 0]; west setFriend [east, 0]");
    }
    s_reconSeen = false;
    // the mission goes in at its hour on the campaign clock
    const DateTime when = ClockAt(s_state, s_mission.start);
    GWorld->SetDate(when.year, when.month, when.day, when.hour, when.minute);
    s_missionStartTime = GameSeconds();
    MoveTeamTo(s_mission.insertion, s_mission.objective);

    int budget = MaxPhysicalEnemy;
    // the objective's garrison, in groups of up to 8 round the site
    if (const Unit* garrison = s_state.GarrisonOf(s_mission.siteId))
    {
        int left = std::min(garrison->strength, 24);
        budget -= left;
        int g = 0;
        while (left > 0)
        {
            const int n = std::min(left, MaxGroupSize);
            const float a = 2.1f * g;
            const Pos at{s_mission.objective.x + 50.f * g * std::cos(a),
                         s_mission.objective.z + 50.f * g * std::sin(a)};
            Spawned spawned = SpawnGroup(TEast, garrison->id, n, at, 40, 0.5f);
            spawned.atObjective = true;
            s_spawned.push_back(std::move(spawned));
            left -= n;
            g++;
        }
    }
    // other enemy inside the mission area
    for (const Unit& u : s_state.units)
    {
        if (u.side != Side::East || u.strength <= 0 || u.siteId == s_mission.siteId || budget <= 0)
        {
            continue;
        }
        if (Distance(u.pos, s_mission.centre) > s_mission.boundary)
        {
            continue;
        }
        const int n = std::min({u.strength, MaxGroupSize, budget});
        budget -= n;
        Spawned spawned = SpawnGroup(TEast, u.id, n, u.pos, u.kind == UnitKind::Patrol ? 10.f : 40.f, 0.45f);
        if (u.kind == UnitKind::Patrol)
        {
            const Pos a{u.pos.x + 250, u.pos.z + 150};
            Waypoints(spawned.group, "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(a) +
                                         ", 20]; gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(u.pos) +
                                         ", 20]; gpcampwp setWaypointType \"CYCLE\"; gpcampgroup setBehaviour "
                                         "\"SAFE\"; gpcampgroup setSpeedMode \"LIMITED\"");
        }
        s_spawned.push_back(std::move(spawned));
    }
    // a friendly rifle squad attacking alongside
    if (s_mission.friendlySupport > 0)
    {
        const Pos at{s_mission.insertion.x + 40, s_mission.insertion.z};
        Spawned support = SpawnGroup(TWest, -1, s_mission.friendlySupport, at, 10, 0.5f);
        Waypoints(support.group, "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(s_mission.objective) +
                                     ", 30]; gpcampwp setWaypointType \"SAD\"");
        s_spawned.push_back(std::move(support));
    }
    int enemy = 0;
    for (const Spawned& s : s_spawned)
    {
        enemy += s.unitId >= 0 ? int(s.soldiers.size()) : 0;
    }
    LOG_INFO(Mission, "Campaign: '{}' built, {} enemy present", s_mission.title, enemy);
    Hint(s_mission.title + ": " + s_mission.brief);
}

// --- watching the mission ---------------------------------------------------

int CountAlive(const std::vector<OLink<EntityAI>>& list)
{
    int n = 0;
    for (const auto& ai : list)
    {
        n += Alive(ai);
    }
    return n;
}

void UpdateSightings()
{
    AIGroup* player = PlayerGroup();
    for (Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        int seen = 0;
        for (const auto& ai : s.soldiers)
        {
            if (!ai)
            {
                continue;
            }
            bool known = false;
            for (const Spawned& f : s_spawned)
            {
                if (f.unitId < 0 && f.group)
                {
                    const Target* t = f.group->FindTarget(ai);
                    known = known || (t && t->FadingSideAccuracy() >= 1.0f);
                }
            }
            const Target* t = player ? player->FindTarget(ai) : nullptr;
            known = known || (t && t->FadingSideAccuracy() >= 1.0f);
            if (known)
            {
                seen++;
                s.seenAt = ai->Position();
            }
        }
        s.maxSeen = std::max(s.maxSeen, seen);
    }
}

void Finish(bool won)
{
    if (s_phase != Phase::Running)
    {
        return;
    }
    UpdateSightings();
    MissionResult r;
    r.offerId = s_mission.id;
    r.objectiveDone = won;
    r.friendlyStart = int(s_team.size());
    r.minutes = std::max(0, int((GameSeconds() - s_missionStartTime) / 60));
    r.friendlyLost = r.friendlyStart - CountAlive(s_team);
    for (const Spawned& s : s_spawned)
    {
        const int dead = int(s.soldiers.size()) - CountAlive(s.soldiers);
        if (s.unitId < 0)
        {
            r.supportLost += dead;
            continue;
        }
        bool merged = false;
        for (EnemyLoss& l : r.enemyLosses)
        {
            if (l.unitId == s.unitId)
            {
                l.killed += dead;
                merged = true;
            }
        }
        if (!merged)
        {
            r.enemyLosses.push_back({s.unitId, dead});
        }
        if (s.maxSeen > 0)
        {
            r.spotted.push_back({s.unitId, s.maxSeen, ToPos(s.seenAt)});
        }
    }
    s_debrief = Apply(s_state, s_mission, r);
    s_debriefWon = won;
    WriteSave();
    for (const std::string& line : s_debrief)
    {
        LOG_INFO(Mission, "Campaign: {}", line);
    }
    // the engine already ends the mission (the squad is dead): no screen
    if (GWorld->GetEndMode() != EMContinue)
    {
        s_phase = Phase::Idle;
        return;
    }
    s_phase = Phase::Debrief;
    s_savedGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

void UpdateRunning()
{
    if (GWorld->GetEndMode() != EMContinue)
    {
        Finish(false);
        return;
    }
    const float now = s_clock;
    if (now < s_nextCheck)
    {
        return;
    }
    s_nextCheck = now + 1;
    UpdateSightings();
    if (CountAlive(s_team) == 0)
    {
        Finish(false);
        return;
    }
    Person* player = GWorld->PlayerOn();
    if (!player)
    {
        return;
    }
    const Pos at = ToPos(player->Position());

    // the mission area
    const float out = Distance(at, s_mission.centre) - s_mission.boundary;
    if (out > OutsideFail)
    {
        Hint("You left the mission area. Mission failed.");
        Finish(false);
        return;
    }
    if (out > 0 && now >= s_nextWarning)
    {
        Hint("You are leaving the mission area. Turn back within " + std::to_string(int(OutsideFail - out)) +
             " m or the mission fails.");
        s_nextWarning = now + 5;
    }

    if (s_mission.type == MissionType::Assault)
    {
        int defenders = 0;
        for (const Spawned& s : s_spawned)
        {
            if (!s.atObjective)
            {
                continue;
            }
            for (const auto& ai : s.soldiers)
            {
                if (Alive(ai) && Distance(ToPos(ai->Position()), s_mission.objective) < 250)
                {
                    defenders++;
                }
            }
        }
        if (defenders == 0 && Distance(at, s_mission.objective) < 200)
        {
            Hint("Objective clear. " + s_mission.title.substr(s_mission.title.find(' ') + 1) + " is ours.");
            Finish(true);
        }
        return;
    }

    // recon: see the garrison (or that there is none), then get back out
    if (!s_reconSeen)
    {
        bool seen = false, garrison = false;
        for (const Spawned& s : s_spawned)
        {
            if (s.atObjective)
            {
                garrison = true;
                seen = seen || s.maxSeen > 0;
            }
        }
        if (seen || (!garrison && Distance(at, s_mission.objective) < 150))
        {
            s_reconSeen = true;
            Hint(seen ? "Enemy at the objective spotted. Return to the insertion point."
                      : "No enemy at the objective. Return to the insertion point.");
        }
    }
    else if (Distance(at, s_mission.insertion) < 75)
    {
        Finish(true);
    }
}

// --- the campaign screen ----------------------------------------------------

const ImU32 Accent = IM_COL32(214, 178, 51, 255);
const ImU32 Dim = IM_COL32(140, 140, 140, 255);
const ImU32 Text = IM_COL32(230, 230, 230, 255);
const ImU32 Friendly = IM_COL32(128, 224, 255, 255); // NATO friendly: cyan
const ImU32 Hostile = IM_COL32(255, 128, 128, 255);  // NATO hostile: red
const ImU32 Grid = IM_COL32(60, 60, 60, 255);

struct MapView
{
    ImVec2 min;
    float size = 1;
    float world = 12800;
    ImVec2 To(Pos p) const { return ImVec2(min.x + p.x / world * size, min.y + (1 - p.z / world) * size); }
    float Metres(float m) const { return m / world * size; }
};

void DashedRect(ImDrawList* d, ImVec2 a, ImVec2 b, ImU32 c)
{
    const ImVec2 corners[] = {a, ImVec2(b.x, a.y), b, ImVec2(a.x, b.y), a};
    for (int s = 0; s < 4; s++)
    {
        const ImVec2 p = corners[s], q = corners[s + 1];
        for (int k = 0; k < 6; k += 2)
        {
            d->AddLine(ImVec2(p.x + (q.x - p.x) * k / 6, p.y + (q.y - p.y) * k / 6),
                       ImVec2(p.x + (q.x - p.x) * (k + 1) / 6, p.y + (q.y - p.y) * (k + 1) / 6), c, 1.5f);
        }
    }
}

// NATO symbol (APP-6): friendly rectangle, hostile diamond; infantry cross;
// recon diagonal; HQ staff below; echelon above; dashed when only suspected.
void Symbol(ImDrawList* d, ImVec2 c, bool friendly, UnitKind kind, Echelon echelon, bool suspected,
            const std::string& label)
{
    const float w = 13, h = 9;
    const ImU32 col = friendly ? Friendly : Hostile;
    if (friendly)
    {
        d->AddRectFilled(ImVec2(c.x - w, c.y - h), ImVec2(c.x + w, c.y + h), (col & 0x00ffffff) | 0x50000000);
        if (suspected)
        {
            DashedRect(d, ImVec2(c.x - w, c.y - h), ImVec2(c.x + w, c.y + h), col);
        }
        else
        {
            d->AddRect(ImVec2(c.x - w, c.y - h), ImVec2(c.x + w, c.y + h), col, 0, 0, 1.5f);
        }
        if (kind == UnitKind::Recon)
        {
            d->AddLine(ImVec2(c.x - w, c.y + h), ImVec2(c.x + w, c.y - h), col, 1.5f);
        }
        else
        {
            d->AddLine(ImVec2(c.x - w, c.y - h), ImVec2(c.x + w, c.y + h), col, 1.5f);
            d->AddLine(ImVec2(c.x - w, c.y + h), ImVec2(c.x + w, c.y - h), col, 1.5f);
        }
    }
    else
    {
        const float r = 13;
        const ImVec2 q[] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y)};
        d->AddConvexPolyFilled(q, 4, (col & 0x00ffffff) | 0x50000000);
        if (suspected)
        {
            for (int s = 0; s < 4; s++)
            {
                const ImVec2 a = q[s], b = q[(s + 1) % 4];
                d->AddLine(a, ImVec2((a.x + b.x) / 2, (a.y + b.y) / 2), col, 1.5f);
            }
        }
        else
        {
            d->AddPolyline(q, 4, col, ImDrawFlags_Closed, 1.5f);
        }
        d->AddLine(ImVec2(c.x - r / 2, c.y - r / 2), ImVec2(c.x + r / 2, c.y + r / 2), col, 1.5f);
        d->AddLine(ImVec2(c.x - r / 2, c.y + r / 2), ImVec2(c.x + r / 2, c.y - r / 2), col, 1.5f);
    }
    if (kind == UnitKind::Headquarters)
    {
        d->AddLine(ImVec2(c.x - w, c.y + h), ImVec2(c.x - w, c.y + h + 12), col, 1.5f);
    }
    // echelon: team Ø, squad •, platoon •••, company I
    const float top = c.y - (friendly ? h : 13) - 6;
    switch (echelon)
    {
        case Echelon::Team:
            d->AddCircle(ImVec2(c.x, top), 3.5f, col, 0, 1.2f);
            d->AddLine(ImVec2(c.x - 4, top + 4), ImVec2(c.x + 4, top - 4), col, 1.2f);
            break;
        case Echelon::Squad:
            d->AddCircleFilled(ImVec2(c.x, top), 2.5f, col);
            break;
        case Echelon::Platoon:
            for (int i = -1; i <= 1; i++)
            {
                d->AddCircleFilled(ImVec2(c.x + 6.f * i, top), 2.5f, col);
            }
            break;
        case Echelon::Company:
            d->AddLine(ImVec2(c.x, top - 4), ImVec2(c.x, top + 3), col, 2);
            break;
    }
    if (!label.empty())
    {
        const ImVec2 size = ImGui::CalcTextSize(label.c_str());
        d->AddText(ImVec2(c.x - size.x / 2, c.y + 16), col, label.c_str());
    }
}

void DrawMap(const MapView& v, const MissionOffer* offer)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 max(v.min.x + v.size, v.min.y + v.size);
    d->AddRectFilled(v.min, max, IM_COL32(14, 18, 14, 255));
    for (float km = 1000; km < v.world; km += 1000)
    {
        d->AddLine(v.To({km, 0}), v.To({km, v.world}), Grid);
        d->AddLine(v.To({0, km}), v.To({v.world, km}), Grid);
    }
    d->AddRect(v.min, max, Dim);

    // sites
    for (const Site& site : s_state.sites)
    {
        const ImVec2 p = v.To(site.pos);
        const ImU32 col = site.owner == Side::West ? Friendly : Dim;
        if (site.kind == SiteKind::Hill)
        {
            d->AddTriangle(ImVec2(p.x, p.y - 4), ImVec2(p.x - 4, p.y + 3), ImVec2(p.x + 4, p.y + 3), col);
        }
        else
        {
            const float r = site.kind == SiteKind::Capital ? 5.f : site.kind == SiteKind::City ? 4.f : 2.5f;
            d->AddCircleFilled(p, r, col);
        }
        d->AddText(ImVec2(p.x + 6, p.y - 7), col, site.name.c_str());
    }

    // what the West believes about the enemy
    for (const Intel& i : s_state.intel)
    {
        std::string label =
            i.low == i.high ? std::to_string(i.low) : std::to_string(i.low) + "-" + std::to_string(i.high);
        Symbol(d, v.To(i.pos), false, i.kind, EchelonFor(i.high), i.confidence < 0.6f, label);
    }
    // our units
    if (const Unit* team = s_state.FindUnit(s_state.playerUnitId); team && s_state.landed)
    {
        Symbol(d, v.To(team->pos), true, UnitKind::Recon, EchelonFor(team->strength), false, "You");
    }

    if (offer)
    {
        const ImVec2 c = v.To(offer->centre);
        d->AddCircle(c, v.Metres(offer->boundary), Accent, 64, 1.5f);
        const ImVec2 a = v.To(offer->insertion), b = v.To(offer->objective);
        d->AddLine(a, b, Accent, 1.5f);
        d->AddCircleFilled(a, 5, Friendly);
        d->AddText(ImVec2(a.x + 7, a.y + 2), Friendly, "Insertion");
        d->AddCircle(b, 9, Accent, 0, 2);
        d->AddText(ImVec2(b.x + 11, b.y + 2), Accent, "Objective");
    }
}

void OpenScreen()
{
    s_phase = Phase::Choosing;
    s_offers = Offers(s_state);
    s_selected = 0;
    s_confirmNew = false;
    s_savedGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

void CloseScreen()
{
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_savedGrab);
    }
}

void NewCampaign()
{
    const std::string world = (const char*)Glob.header.worldname;
    const uint32_t seed = uint32_t(std::chrono::system_clock::now().time_since_epoch().count());
    s_state = Generate(world, ReadSites(), seed);
    WriteSave();
    LOG_INFO(Mission, "Campaign: new campaign on {}: {} sites, {} units", world, s_state.sites.size(),
             s_state.units.size());
}
} // namespace

void Start()
{
    if (!GWorld || GWorld->GetMode() == GModeNetware)
    {
        return;
    }
    AIGroup* group = PlayerGroup();
    if (!group)
    {
        return;
    }
    const std::string world = (const char*)Glob.header.worldname;
    if (!ReadSave(world, s_state))
    {
        NewCampaign();
    }
    s_playerGroup = group;
    s_team.clear();
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = group->UnitWithID(id))
        {
            s_team.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    s_clock = Now();
    OpenScreen();
}

void Reset()
{
    if (s_phase == Phase::Choosing || s_phase == Phase::Debrief)
    {
        CloseScreen();
    }
    s_phase = Phase::Idle;
    s_spawned.clear();
    s_team.clear();
    s_playerGroup = OLink<AIGroup>();
}

void Update()
{
    if (s_phase == Phase::Idle)
    {
        return;
    }
    // another mission (or none) is running now
    if (!s_playerGroup || !GWorld)
    {
        Reset();
        return;
    }
    s_clock = Now();
    if (s_phase == Phase::Running)
    {
        UpdateRunning();
    }
}

bool IsScreenOpen()
{
    return s_phase == Phase::Choosing || s_phase == Phase::Debrief;
}

void Draw()
{
    if (!IsScreenOpen())
    {
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, IM_COL32(0, 0, 0, 255));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(io.DisplaySize.x * 0.03f, io.DisplaySize.y * 0.04f));
    ImGui::Begin("##campaign", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextColored(ImColor(Accent), "CAMPAIGN: %s", s_state.world.c_str());
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(ImColor(Dim), "%s    Turn %d    Requisition %d    %s",
                       ClockText(s_state, s_state.minutes).c_str(), s_state.turn, s_state.requisition,
                       s_state.landed ? "Base established" : "Choose where to land");
    ImGui::Separator();
    ImGui::Spacing();

    const ImVec2 avail = ImGui::GetContentRegionAvail();
    MapView view;
    view.size = std::min(avail.y, avail.x * 0.62f);
    view.min = ImGui::GetCursorScreenPos();
    if (GLandscape)
    {
        view.world = LandSize;
    }
    const MissionOffer* shown =
        s_phase == Phase::Choosing && s_selected < int(s_offers.size()) ? &s_offers[s_selected] : nullptr;
    if (s_phase == Phase::Debrief)
    {
        shown = &s_mission;
    }
    DrawMap(view, shown);
    ImGui::Dummy(ImVec2(view.size, view.size));
    ImGui::SameLine(0, io.DisplaySize.x * 0.02f);

    ImGui::BeginChild("side", ImVec2(0, view.size), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    if (s_phase == Phase::Debrief)
    {
        ImGui::SetWindowFontScale(1.3f);
        ImGui::TextColored(ImColor(s_debriefWon ? Friendly : Hostile), "%s",
                           s_debriefWon ? "MISSION ACCOMPLISHED" : "MISSION FAILED");
        ImGui::SetWindowFontScale(1.0f);
        ImGui::TextColored(ImColor(Dim), "%s", s_mission.title.c_str());
        ImGui::Spacing();
        for (const std::string& line : s_debrief)
        {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ImColor(Text), "%s", line.c_str());
            ImGui::PopTextWrapPos();
        }
        ImGui::Spacing();
        ImGui::TextColored(ImColor(Dim), "The campaign is saved. Start the campaign mission again for the next turn.");
        ImGui::Spacing();
        if (ImGui::Button("End mission", ImVec2(ImGui::GetContentRegionAvail().x, 0)))
        {
            CloseScreen();
            s_phase = Phase::Idle;
            GWorld->SetEndMode(s_debriefWon ? EMEnd1 : EMLoser);
        }
    }
    else
    {
        ImGui::TextColored(ImColor(Accent), "MISSIONS");
        ImGui::Spacing();
        for (int i = 0; i < int(s_offers.size()); i++)
        {
            const MissionOffer& o = s_offers[i];
            ImGui::PushID(i);
            const bool selected = i == s_selected;
            if (ImGui::Selectable(o.title.c_str(), selected))
            {
                s_selected = i;
            }
            ImGui::PopID();
            if (selected)
            {
                ImGui::Indent();
                ImGui::PushTextWrapPos();
                ImGui::TextColored(ImColor(Dim), "%s", o.brief.c_str());
                ImGui::TextColored(
                    ImColor(Text), "Goes in %s%s", ClockText(s_state, o.start).c_str(),
                    o.start > s_state.minutes + 4 * 60
                        ? (o.type == MissionType::Recon ? " (waiting for dark)" : " (waiting for first light)")
                        : "");
                ImGui::TextColored(ImColor(Dim), "Insertion %d m from the objective; mission area %d m across.",
                                   int(Distance(o.insertion, o.objective)), int(o.boundary * 2));
                ImGui::PopTextWrapPos();
                ImGui::Unindent();
                ImGui::Spacing();
            }
        }
        if (s_offers.empty())
        {
            ImGui::TextColored(ImColor(Dim), "No missions available.");
        }
        ImGui::Spacing();
        ImGui::Separator();
        ImGui::TextColored(ImColor(Accent), "LOG");
        const int from = std::max(0, int(s_state.log.size()) - 8);
        for (int i = int(s_state.log.size()) - 1; i >= from; i--)
        {
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ImColor(Dim), "%s", s_state.log[i].c_str());
            ImGui::PopTextWrapPos();
        }
    }
    ImGui::EndChild();

    if (s_phase == Phase::Choosing)
    {
        ImGui::Spacing();
        const float w = ImGui::GetContentRegionAvail().x;
        if (!s_offers.empty() && ImGui::Button("Start mission", ImVec2(w * 0.3f, 0)))
        {
            s_mission = s_offers[s_selected];
            CloseScreen();
            s_phase = Phase::Running;
            s_nextCheck = s_clock + 2;
            s_nextWarning = 0;
            BuildMission();
        }
        ImGui::SameLine();
        if (!s_confirmNew)
        {
            if (ImGui::Button("New campaign", ImVec2(w * 0.2f, 0)))
            {
                s_confirmNew = true;
            }
        }
        else
        {
            if (ImGui::Button("Really start over? Yes", ImVec2(w * 0.25f, 0)))
            {
                NewCampaign();
                OpenScreen();
            }
            ImGui::SameLine();
            if (ImGui::Button("No", ImVec2(w * 0.1f, 0)))
            {
                s_confirmNew = false;
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}
} // namespace Poseidon::Campaign
