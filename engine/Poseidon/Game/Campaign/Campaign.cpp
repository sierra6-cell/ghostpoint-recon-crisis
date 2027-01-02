#include <Poseidon/Game/Campaign/Campaign.hpp>

#include <Poseidon/Game/Campaign/BetweenTurns.hpp>
#include <Poseidon/Game/Campaign/CampaignModel.hpp>
#include <Poseidon/Game/Campaign/Sample.hpp>
#include <Poseidon/Game/Campaign/PositionEffects.hpp>
#include <Poseidon/Game/Campaign/PositionMissions.hpp>
#include <Poseidon/Game/Campaign/PositionPlan.hpp>
#include <Poseidon/Game/Campaign/MissionPlan.hpp>
#include <Poseidon/Game/Campaign/PatrolPlan.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/AICenter.hpp>
#include <Poseidon/AI/CrewServed.hpp>
#include <Poseidon/AI/GhostReconVoice.hpp>
#include <Poseidon/AI/FirstAid.hpp>
#include <Poseidon/AI/UnderFire.hpp>
#include <Poseidon/Audio/SoundScene.hpp>
#include <Poseidon/AI/Path/AITypes.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/Map/GridReference.hpp>
#include <Poseidon/Game/Campaign/ContactReport.hpp>
#include <Poseidon/AI/AIRadio.hpp>
#include <Poseidon/UI/Map/UIMap.hpp>
#include <Poseidon/UI/WeaponSelect.hpp>
#include <Poseidon/UI/Locale/Stringtable/CodepageTranscode.hpp>
#include <Poseidon/UI/Locale/Stringtable/Stringtable.hpp>
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Entities/Weapons/Shots.hpp>
#include <Poseidon/World/MapTypes.hpp>
#include <Poseidon/World/Scene/Object.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Terrain/LandscapeShared.hpp>
#include <Poseidon/World/World.hpp>

// (Logging.hpp's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <Random/randomGen.hpp>
#include <imgui.h>
#include <Poseidon/UI/GreenTheme.hpp>
#include <Poseidon/UI/MedevacForm.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <queue>
#include <unordered_map>
#include <vector>

// Game/Commands/GameStateExtWorld.cpp (the createUnit command's worker; it is
// defined at global scope there, after `using namespace Poseidon`)
void CreateUnit(Poseidon::AIGroup* group, Poseidon::Foundation::RString type,
                const Poseidon::Foundation::Vector3P& position, Poseidon::Foundation::RString init, float skill,
                Poseidon::Rank rank);

namespace Poseidon
{
// (the fire teams' colours of the player's squad: InGameUIActions)
void SetTeam(int i, Team team);
void ClearTeams();
} // namespace Poseidon

namespace Poseidon::Campaign
{
namespace
{
enum class Phase
{
    Idle,
    Pending,  // started by the mission's init, during its briefing: the screen
              // opens once the briefing has closed (it would put its own
              // loadouts back over the gear picked after it otherwise)
    Choosing, // the campaign screen: pick a mission
    Gear,     // the gear screen for the picked mission; built once it closes
    Running,  // the mission is being played
    Outro,    // done: a few seconds of the camera round the objective
    Cutscene, // between missions, before the campaign screen: what happened (CampaignState::cutscenes)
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
    int marker = -1; // its "enemy seen" map marker (gpc_seen<n>), -1: none yet
    std::vector<char> down; // each soldier seen dead already (UpdateEnemyAlert)
    bool onAlert = false;   // put on alert by a man of theirs killed near it
    PatrolRole role = PatrolRole::None; // what it is out doing (PatrolPlan)
    Pos home;                           // ... round where (role None: nowhere)
    bool hasHome = false;
    float nextChase = 0; // sent after the team (UpdateChase): not again before
};

Phase s_phase = Phase::Idle;
CampaignState s_state;
std::vector<MissionOffer> s_offers;
int s_selected = 0;
MissionOffer s_mission;
std::vector<Spawned> s_spawned;
std::map<size_t, std::pair<float, Pos>> s_ourGroupGone; // groups of ours gone (UpdateContactLost): when (-1: told), where
// a Spawned group of our own garrison (the base, a town of ours): not the
// fire teams (-1), not the enemy (its unit's id)
constexpr int OurGarrison = -2;
constexpr int M2Group = -3; // the M2 team (Delta)
std::vector<OLink<EntityAI>> s_team; // the player's team at insertion
// each roster soldier out with the team: his man in the squad (SyncSquad)
std::map<int, OLink<EntityAI>> s_soldierUnit;
OLink<AIGroup> s_playerGroup;
std::vector<std::string> s_debrief;
bool s_debriefWon = false;
bool s_reconSeen = false; // recon: the objective has been looked at
// the recon report: its form open (from the map's radio, Bravo), the lines
// being written, and the last report sent (scored when it was sent)
struct ReportRow
{
    int kind = 0;
    int count = 1;
    char grid[8] = {};
};
bool s_reportOpen = false;
bool s_reportGrab = false;
// a Sergeant's artillery: the fire missions called and those left, the call
// for fire's form
struct FireRun
{
    FireMission mission;
    float shotAt = 0, impactAt = 0, nextRound = 0;
    int fired = 0;
    bool shotSaid = false, splashSaid = false, done = false;
    bool mortar = false; // Delta's mortar, not the battery
    bool site = false;   // ... or the defended site's (SiteMortar)
    float doneAt = 0;
};
std::vector<FireRun> s_fires;
bool InBarrage(Pos p, float margin);
bool BarrageOn();
int s_fireLeft = 0;
// The mortars of the site defended, or of a pit of ours near it: free to call
// while their crew lives, whatever the player's rank (the owner 12-29: MortarsFor).
struct SiteMortar
{
    bool there = false, own = false;
    bool crewed = false; // its gunner is in the mission (a pit far off: not)
    Pos at;
    OLink<EntityAI> gunner;
    int left = 0;
};
SiteMortar s_siteMortar;
bool s_mortarCall = false; // the radio's mortar call is up
bool s_fireOpen = false, s_fireGrab = false;
char s_fireGrid[12] = {};
int s_fireRound = 0;
std::string s_fireError;
// (the form for Delta's mortar rather than the battery; its fire missions left)
bool s_fireMortar = false;
int s_mortarLeft = 0;
void OpenFire(bool mortar = false);
void UpdateFire();
void FireRound(Pos at, Round round, bool mortar, bool howitzer = false);
void ResetContactReports();
void DrawFire();
// close air support: the CAS request's form, the aircraft sent this mission
struct CasRow
{
    int kind = 0;
    char grid[8] = {};
};
std::vector<CasRow> s_casRows;
int s_casFrom = 0; // the attack's direction (CasFrom: 0 any)
bool s_casOpen = false, s_casGrab = false;
int s_casPick = 0;
uint32_t s_casUsed = 0;
std::string s_casError;
void OpenCas();
void UpdateCas();
void SpawnCas(CasAircraft a, const std::vector<Pos>& targets, const std::vector<int>& kinds, float attackFrom,
              const Pos* escortOf = nullptr);
void SpawnEscort(Pos liftFrom);
void GunsOnly(EntityAI* heli, const std::string& var);
void DrawCas();
// the MEDEVAC request (the medic system): its form, and the men it took out
bool s_medOpen = false;
void DrawMedevac();
void ResetMedevac();
void CountWounded(MissionResult& r, bool won);
std::vector<ReportRow> s_reportRows;
std::string s_reportError;
std::vector<ReportLine> s_report;
std::vector<ReportSnapshot> s_history; // where everything was, every 15 s
float s_nextSnapshot = 0;
bool s_confirmNew = false;
bool s_confirmExit = false;
bool s_savedGrab = false;
float s_nextCheck = 0;
float s_nextWarning = 0;
float s_clock = 0;
float s_missionStartTime = 0; // game time (s) at insertion

// A helicopter flying soldiers in: it lands at `lz`, puts them out, and
// leaves for `exit`, where it is removed.
struct Lift
{
    int index = 0; // script name gpcampheli<index>
    OLink<EntityAI> heli;
    OLink<AIGroup> crew;
    std::vector<OLink<EntityAI>> cargo;
    OLink<AIGroup> cargoGroup; // an AI squad carried (null: the player's team)
    std::string afterUnload;   // run for the cargo group (gpcampgroup) once out
    Pos lz, exit;
    bool landing = false, unloaded = false, ordered = false, leaving = false;
    bool jump = false; // it does not land: they jump over `lz`, one by one (UpdateJumps)
    float nextJump = 0;
    bool hold = false; // (a MEDEVAC) it waits on the ground until it is let go
    std::string LandOrder() const { return hold ? "LAND" : "GET OUT"; } // (getting out: its pilot is off again once they are)
    bool boat = false; // a Mark II boat putting its men ashore at `lz` (the water off a beach)
    float madeAt = 0;
    float landingAt = 0, unloadedAt = 0, nextGetOut = 0, leftAt = 0;
    float nextNudge = 0;     // a stalled pilot is ordered on directly, at most this often
    float nextLandOrder = 0; // and one that has not landed is told to again
};
std::vector<Lift> s_lifts;
std::vector<OLink<EntityAI>> s_jumpers; // the team, dropped from the plane: in the air till they are out of their parachutes
// A helicopter down on or by the objective (LandsHot): its defenders near it
// are shaken for a while.
constexpr float ShockReach = 300, ShockFor = 30, ShockLevel = 0.75f;
Pos s_shockAt;
float s_shockUntil = -1;
// what the enemy commander answers with this mission (AdaptationOf)
EnemyAdaptation s_adapt;

// The air war in a mission: the helicopters sent (our Cobra with an assault,
// a defence, a rescue or as a hunt's spotter; their Hind to a strategic site
// or after our downed crew), whether each was lost and where, and its crew
// (alive on the ground at the end: a crew down, CampaignModel's Downed).
struct Aircraft
{
    OLink<EntityAI> heli;
    OLink<AIGroup> crew;
    std::vector<OLink<EntityAI>> men;
    bool ours = true;
    std::string name; // "Cobra", "Hind"
    bool spotter = false;
    bool lost = false;
    Pos wreck;
    // close air support (CasAircraft; -1: not): where it came from, when it
    // goes back, its targets in order and the one it is on, its script name
    int cas = -1;
    bool escort = false; // the Cobra in with the team's helicopter, not one called for
    Pos from;
    float leaveAt = 0;
    std::vector<OLink<EntityAI>> targets;
    std::vector<Pos> askedAt; // (the request's grids and kinds: looked over again when it runs out)
    std::vector<int> askedKinds;
    float nextScan = 0;
    bool onMarked = false; // (the escort: on what our smoke or strobe marks)
    size_t next = 0;
    float nextLog = 0;
    float engagedAt = 0;
    float nextNudge = 0;
    Pos over; // (close air support: the first grid)
    bool engaged = false, leaving = false, gone = false;
    std::string var;
    // a helicopter's attack runs (UpdateCas): 0 running in to its initial
    // point, 1 in on the target, 2 breaking away; where to, since when, how
    // many runs on this target
    int run = 0;
    Pos runTo;
    float runSince = 0;
    int runs = 0;
    float attackFrom = -1; // the bearing (radians) from the target it is to come in from (-1: its own way)
};
std::vector<Aircraft> s_aircraft;

// A CAS aircraft's point `d` out from its target, on the side it is to come
// in from (the one asked for, else the side it is on), turned by `turn`.
Pos RunInPoint(const Aircraft& air, Pos tgt, Pos at, float d, float turn = 0)
{
    const float a = (air.attackFrom >= 0 ? air.attackFrom : std::atan2(at.x - tgt.x, at.z - tgt.z)) + turn;
    return {tgt.x + d * std::sin(a), tgt.z + d * std::cos(a)};
}
float s_ourAirAt = -1, s_enemyAirAt = -1; // when each comes in (-1: not yet due, or come)
bool s_ourAirSent = false, s_enemyAirSent = false;
// a rescue's or a hunt's crew on the ground, each man's state
enum class CrewState
{
    Free,      // hiding (ours) or making for their lines (theirs)
    WithUs,    // ours: following the team
    GaveUp,    // theirs: hands up, waiting to be taken
    Taken,     // theirs: prisoner
    Escaped,   // theirs: back with their own
};
std::vector<OLink<EntityAI>> s_crew;
std::vector<CrewState> s_crewState;
Pos s_crewGoal;          // a hunt's: the garrison they make for
float s_nextSighting = 0; // a hunt's spotter: its next call
bool s_sabAssetLost = false; // saboteurs: they destroyed what they came for
void BuildRescue();
void BuildHunt();
void BuildIntercept();
void BuildSaboteurs();
void DefenceMortarsUp();
int CrewCount(CrewState state, bool alive = true);
int CrewDead();
float s_missionStartClock = 0; // (s_clock when it was built)
bool s_onGround = true; // the team is on the island: the mission area counts
int s_sightingMarkers = 0;
bool s_night = false; // the running mission is at night (NVGs)
void Equip(AIGroup* group, bool night);

// The rifle squad: flown or walked in, out to its flanking position (the
// woods nearest the objective), holding its fire there, and in on the radio
// call, when the assault begins, or when it is seen.
enum class SquadPhase
{
    Aboard,     // in its helicopter
    Flanking,   // on its way to its position
    InPosition, // waiting there, the radio call on offer
    Assault,
    Task, // sent in to do its part from its position (TeamTask)
};
struct Squad
{
    int index = 0;    // its markers: gpc_support<index>
    std::string name; // its callsign: "Bravo"
    OLink<AIGroup> group;
    std::vector<OLink<EntityAI>> soldiers;
    SquadPhase phase = SquadPhase::Aboard;
    Pos position;        // where it waits
    bool woods = false;  // ... in woods (or only out on the flank)
    float nextOrder = 0; // its move order is given again when it stalls
    Pos lastAt;          // its leader when the order was last given
    Pos leg;             // where its current move order goes
    bool clearing = false; // at the objective, seeking and destroying
    bool lostCalled = false; // all down: the player has called it on the radio
    int smokes = 0;          // smoke grenades thrown in the assault (SquadSmoke)
    int aliveAtSmoke = 0;    // its men alive at the last one
    bool holding = false;    // in the assault, holding to win the firefight first (FirefightWon)
    float holdSince = 0;
    float noHoldUntil = 0;   // pressing on regardless till then
    bool wasRetreating = false; // fell back (UnderFire), to come again from another side
    int reengaged = 0;
    bool flanking = false; // ... by way of `via` first
    Pos via;
    bool pastGate = false; // on the last leg in to its step-off point (PlanFlank)
    Pos flankTarget;       // the next point of its way there
    // a Sergeant First Class's orders (OrderSquadWaypoint...): then its own
    bool ordered = false;
    bool ordersChanged = false;
    bool barrageHold = false; // holding clear of a barrage

    int orderRules = 1; // Assault
    float nextContactCall = 0; // (it says it is under fire no sooner)
    int orderPace = 1;  // normal
    std::vector<SquadWaypoint> route;
    // came down by parachute: together again first, since (0: not begun)
    bool regroups = false;
    float regroupSince = 0;
    // the team is a vehicle and its crew (TeamPlan::vehicle; -1: on foot)
    int vehicleKind = -1;
    OLink<EntityAI> vehicle;
    bool vehicleLost = false;
    // its part in the plan (MissionPlan), and whether it has been sent in
    TeamPlan plan;
    bool go = false;
    size_t routeNext = 0;      // the plan's next waypoint
    bool hasFirePoint = false; // closing up to fire (TeamRole::SupportByFire): to firePoint
    Pos firePoint;
    float hunting = -1; // going for a vehicle of his since then (TeamRole::AntiTank)
    bool suppressing = false; // firing at the area round suppressAt (UpdateSquadFire)
    Pos suppressAt;
    float suppressRadius = 25, burstPause = 1.5f; // (s, and up to as much again)
    float burstUntil[MAX_UNITS_PER_GROUP] = {};
    float nextBurst[MAX_UNITS_PER_GROUP] = {};
    Pos aim[MAX_UNITS_PER_GROUP] = {};
};
std::vector<Squad> s_squads; // the fire teams with the team, 0 to 2
// the M2 team (Delta): see SpawnM2Team
enum class M2Phase
{
    None,
    Moving,
    SettingUp,
    Up,
};
Squad s_m2;
M2Phase s_m2Phase = M2Phase::None;
float s_m2Facing = 0;     // degrees, towards the objective
float s_m2SetupSince = 0; // when it got there (it gives up trying after a minute)
float s_m2MoveSince = 0;  // when it set out (it sets up where it is, after a while)
float s_m2HoldSince = 0;  // when it went to ground for an enemy close by
bool s_m2Wanted = false;  // told to fire, or the assault has opened (fires once up)
bool s_m2Told = false;    // the player has been told it is on its way
bool s_m2Firing = false;
// its fire on the objective: ordered over the radio (Charlie: the player's
// call over its own), in bursts at points round it, buildings and all
bool s_m2Ordered = false;
bool s_m2RadioOffered = false;
float s_m2BurstUntil = 0;
float s_m2NextBurst = 0;
// its way there (round the objective and every enemy known, 300 m off them),
// the point it is making for, and holding still while enemy is close
std::vector<Pos> s_m2Route;
size_t s_m2Next = 0;
bool s_m2Holding = false;
float s_m2ClearSince = 0;
std::vector<Pos> s_m2Threats; // enemy it has seen close on the way
void SpawnM2Team();
void SpawnDeltaMortar();
void SpawnDeltaStinger();
void SpawnDeltaTow();
bool s_radioOffered = false; // the call to send them in is on the radio
// the player's call to fall back (an assault): a rally point in the woods
// back from the objective; the team reaching it ends the mission, failed
bool s_fallBackOffered = false;
bool s_fallingBack = false;
// a recon withdrawing to our lines instead of the insertion point (the owner 12-08:
// the enemy may overrun it): offered, under way, to which site of ours
bool s_withdrawOffered = false, s_withdrawing = false;
int s_withdrawSite = -1;
constexpr float WithdrawReach = 400; // metres from the site of ours: home
Pos s_rallyPoint;
bool s_assaulting = false;   // the fire teams have been sent in
bool s_assaultMusic = false; // the assault's track has played
// the defence of a site (UpdateDefend)
int s_defendStart = 0;        // attackers put on the map
float s_defendSince = 0;      // the mission's start (s_clock)
int s_defendPushes = 0;       // the attackers sent on again after a quiet while (UpdateDefend)
float s_lastAttackerNear = 0; // an attacker last within 400 m
float s_objectiveLostSince = -1; // they on it, none of ours round it
constexpr float DefendPatience = 480; // s, before a quiet defence can end
constexpr float DefendQuiet = 180;    // s, with no attacker near
// the radio (stock lines): the opening calls due (-1: none), HQ's "hold your
// position" sent, the player's word to himself leaving the area said, the
// enemy's next chatter close by not before
float s_radioStartAt = -1;
bool s_radioHoldSent = false, s_warnedOut = false, s_radioAloneSent = false;
float s_nextChatter = 0;
// Ghost Recon's mission opening after HQ's radio (the owner 12-07): two men of the
// team, one saying a Ghost Recon mission's start line and another its answer
// (<voice>_start<N>-1, -2); when the next is due (-1: none), which pair, the
// next part, and who said the first (the answer from another voice)
float s_grStartAt = -1;
int s_grStartMission = 0, s_grStartPart = 0;
OLink<EntityAI> s_grStartFirst;
// the objective's command post (an outpost's map table): its documents
Pos s_documentsAt;
bool s_hasDocuments = false, s_documentsTaken = false;
// the papers in the tent of his patrol camps in the area (the owner 12-29)
std::vector<Pos> s_campPapers;
bool s_campPapersTaken = false;
// where his patrols last saw the team, and when; when they next go after it
Pos s_teamSeenAt;
float s_teamSeenTime = -1000, s_nextChase = 0, s_nextLook = 0;
// his HQ's strategic assets in the objective (an assault on his headquarters):
// the command post Ural set up, the BRM-1K with its radar up
OLink<EntityAI> s_hqPost, s_hqRecon, s_hqScud;
// his missile ship and submarine, moored (SpawnMoorings): where they float,
// since when each is going down, the heavy rounds that have hit the submarine
OLink<EntityAI> s_ship, s_sub;
Matrix4 s_shipAt, s_subAt;
float s_shipSinking = -1, s_subSinking = -1;
bool s_shipLauncherOut[ShipLaunchers] = {}; // its launchers knocked out this mission: its left side's, its right's
int s_shipCharges = 0, s_shipShells = 0;     // C4 charges set off aboard, heavy shells that struck it
// Heavy shells that sink it; C4 charges (the first cripples it).
constexpr int ShipShellsToSink = 2, ShipChargesToSink = 2;
int s_subHits = 0;
constexpr int SubHitsToSink = 3;
// his radar BRM-1K in the area (the owner 12-08): the vehicle, its crew, where;
// its guards are Spawned groups with unitId RadarGuards (no unit of the
// model's: their dead are paid for, nothing else); what the team did to it;
// a long fight there (nearby groups close in, he calls in a helicopter and a
// BMP to search)
constexpr int RadarGuards = 1000000;
OLink<EntityAI> s_radar;
OLink<AIGroup> s_radarCrew;
Pos s_radarAt, s_radarLastKnown;
bool s_radarSpotted = false, s_radarIntel = false, s_radarCaptured = false, s_radarCalled = false;
float s_radarFightSince = -1, s_radarLastSeen = -1000, s_radarNextConverge = 0;
// General Guba (AssetKind::Commander) at his HQ, his bodyguards, and whether he gave himself up
OLink<EntityAI> s_guba;
OLink<EntityAI> s_officer; // the garrison's, a sniper's target (MissionOffer::officer)
bool s_officerSpawned = false;
std::vector<OLink<EntityAI>> s_gubaGuards;
bool s_gubaTaken = false, s_gubaSpawned = false;
float s_raidStarted = -1;
// the last defenders shown on the map once the team has been round the
// objective a while without finding them
float s_nearObjectiveSince = -1;
bool s_lastDefendersShown = false;

// A fighting position (or a seat): where a man is, and which way he faces
// (degrees).
struct Post
{
    Pos at;
    float dir = 0;
};

// A patrol walked by the director round its points, leg by leg, each man
// ordered (the groups the campaign makes do not act on their waypoints or
// their group's move order), until it is in contact.
struct Walker
{
    OLink<AIGroup> group;
    std::vector<OLink<EntityAI>> soldiers;
    std::vector<Pos> points; // walked in order, round and round
    size_t next = 0;
    Pos leg;
    float nextOrder = 0;
    bool stopped = false;     // in contact: it fights rather than walks
    bool easy = false;        // a patrol at its ease: a halt now and then at a point
    float haltTill = 0;
    bool reinforcing = false; // sent to the objective by the alarm
    bool wasRetreating = false; // reinforcing: fell back (UnderFire), to come again from another side
    int reengaged = 0;
    bool holding = false;     // reinforcing: holding to win the firefight first (FirefightWon)
    float holdSince = 0;
    float noHoldUntil = 0;    // pressing on regardless till then
};
std::vector<Walker> s_walkers;
// a patrol or checkpoint has seen the team before the assault: the
// garrison warned, a group sent to reinforce it, fewer points
bool s_alerted = false;
bool s_playerEngaged = false;        // the player has fired on the objective's defenders
float s_flareSpotted = -1;            // when the enemy first made out one of ours at night (UpdateFlares)
float s_flareSuspected = -1;          // ... when a grenadier first had something to light
float s_nextFlare = 0;
int s_flaresCalled = 0;
std::vector<OLink<EntityAI>> s_flaresFired; // the grenadiers who have fired theirs
float s_nextShare = 0;               // the sides' sightings passed round next (UpdateKnowledge)
float s_playerFireHandled = -1e9f;   // the player's last round looked at
bool s_collapsed = false; // the patrols near have fallen back on the objective
bool s_routed = false;    // the garrison beaten, running for s_routTo (UpdateRout)
Pos s_routTo;
float s_routOrder = 0;
bool s_secondaryDone = false; // the checkpoint on the way in cleared
// an offensive (IsOffensive): the objective being fought for (in
// s_mission.stages) and since when, those taken; our force at the start;
// the enemy's reserve: men of it not yet sent, groups sent, the objective
// it is ordered to (-1: none) and when it goes
int s_stage = 0, s_stagesTaken = 0;
float s_stageSince = 0;
int s_forceStart = 0;
int s_reserveLeft = 0, s_reserveSent = 0, s_reserveOrder = -1;
float s_reserveDue = 0;
float s_outroStart = 0;        // the outro began (s_clock)
void ShowDebrief();
// the field positions in this mission: which (FieldPosition::id) and their men
struct MannedPosition
{
    int id = 0;
    Side side = Side::East;
    std::vector<OLink<EntityAI>> men;
};
std::vector<MannedPosition> s_positions;
// The men of a position at their posts and off duty (the owner 2026-12-13): they
// change over every ShiftMin to ShiftMax s; at the first sign of the enemy
// those sitting get up and take posts.
struct CampMan
{
    OLink<EntityAI> man;
    Post place;
    int rest = 0;          // 0 at a post, 1 sitting, 2 standing talking
    float walkingTill = 0; // on his way to it (0: there)
};
struct CampLife
{
    std::vector<OLink<AIGroup>> groups;
    std::vector<CampMan> men;
    bool west = false;
    float nextShift = 0;
    bool shifts = false;
    bool alarm = false;
};
std::vector<CampLife> s_camps;
// His men off duty a little way from the objective (PatrolRole::OffDuty):
// sitting; on alert they lie down where they are, watching their arcs; the
// team seen, back to the objective.
struct OffDutyMen
{
    OLink<AIGroup> group;
    std::vector<OLink<EntityAI>> men;
    Pos at;
    bool watching = false, back = false;
};
std::vector<OffDutyMen> s_offDuty;
constexpr float ShiftMin = 600, ShiftMax = 900;
// The IR strobe at the safe way into a position of ours, at night: a flash a
// second, seen only through NVGs and thermal sights.
struct SafeEntrance
{
    Ref<LightPoint> light;
    Pos at;
};
std::vector<SafeEntrance> s_entrances;
// A position's mortar with its gunner on it: it fires on what its side sees
// within its reach, a few rounds at a time, closer each time.
struct MortarPit
{
    Pos at;
    bool west = false;
    OLink<EntityAI> gunner;
    Pos target;
    int rounds = 0;    // of this fire mission, still to come
    int missions = 0;  // fired
    float next = 0;    // the next round, or the next look for a target
};
std::vector<MortarPit> s_mortarPits;
constexpr float PitNear = 150, PitFar = 2500; // m, its reach
constexpr int PitRounds = 5, PitMissions = 4;
constexpr float PitLaying = 40, PitInterval = 7; // s from the sighting to the first round, between rounds
constexpr float PitSpread = 70;    // m, the first time; a third less each time
constexpr float PitSafety = 120;   // m, none of its own this near the target
constexpr float StrobeGivesAway = 0.1f; // ... and by chance seen by one of his who has them
constexpr int PositionMenId = 4000000; // (an enemy one's men: Spawned::unitId, + its id)
// an outpost's chairs by its TV table, for men off duty
std::vector<Post> s_seats;
// a town's observation post: on a hill this far from it, this much higher
constexpr int LandingOutlyers = 4; // men at his other post near the landing
constexpr float ObservationPostNear = 300;
constexpr float ObservationPostFar = 1500;
constexpr float ObservationPostAbove = 25;

unsigned int (*s_makeTexture)(const unsigned char*, int, int) = nullptr;
void (*s_freeTexture)(unsigned int) = nullptr;
unsigned int s_mapTexture = 0; // the island map, for s_mapWorld
std::string s_mapWorld;

float GameSeconds()
{
    return GWorld && GWorld->GetGameState() ? float(GWorld->GetGameState()->Evaluate("time")) : 0.f;
}

constexpr int MaxPhysicalEnemy = 64; // (48 before the area's towns and patrols, the owner 12-10)
constexpr int MaxGroupSize = 8;
constexpr float OutsideFail = 200; // metres past the boundary that fail the mission

float Now()
{
    using namespace std::chrono;
    return duration<float>(steady_clock::now().time_since_epoch()).count();
}

// The sample mission runs (Sample.hpp), in a save of its own.
bool s_sample = false;
bool s_sampleAgain = false; // played again: as it was planned (Retry)
int s_sampleTown = 0;       // which of SampleTowns
int s_sampleGarrison = 1;   // which of SampleGarrisons
// What it tries out, picked on its plan's Test tab; kept while the game runs.
struct SampleTests
{
    int wounded = 0;      // of the squad, soon after they are on the ground (WoundedCounts)
    int medic = 0;        // who has the medic's bag: nobody, the player, a squad mate
    bool spare = false;   // no hit of ours kills at once
    int vehicle = 0;      // a damaged M113 near them: none, a track, the engine too (a repair truck by it)
};
SampleTests s_tests;
bool s_testWounded = false; // (done in this mission)
bool s_testVehicle = false;
float s_testGroundAt = -1;
constexpr int WoundedCounts[] = {0, 1, 2, 3};
constexpr float TestWoundedAfter = 20; // s on the ground

std::filesystem::path SavePath(const std::string& world)
{
    return std::filesystem::path(GamePaths::Instance().UserContentDir()) / "campaign" /
           (world + (s_sample ? "_sample" : "") + ".gpc");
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

// The campaign as it stood when the running mission began (its save copied
// aside, <world>.gpc.start): a restart of the mission puts it back, so nothing
// that happened in it counts (men lost, the alarm, the turn). s_canRestart:
// that copy is the running (or just ended) mission's.
bool s_canRestart = false;
int s_restartOffer = -1; // the mission restarted: picked again on the screen

std::filesystem::path StartPath(const std::string& world)
{
    auto path = SavePath(world);
    path += ".start";
    return path;
}

void KeepStart()
{
    std::error_code ec;
    std::filesystem::copy_file(SavePath(s_state.world), StartPath(s_state.world),
                               std::filesystem::copy_options::overwrite_existing, ec);
    s_canRestart = !ec;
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
    // the world's name comes as "eden" one start and "Eden" the next: the
    // same campaign (a case-sensitive match started a new one, landing again)
    return Load(text.str(), state) && stricmp(state.world.c_str(), world.c_str()) == 0;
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

// --- the radio: stock Cold War Assault lines --------------------------------
// The GP_* classes gr mod writes into its config (CfgRadio, CfgSounds), the
// stock campaigns' own recordings. The radio queues its messages: lines sent
// together play one after another.

// Besides them there are calls written for this campaign (gp_* in lower case:
// "Enemy helicopter heading your way"), which exist only once somebody has
// recorded them (the mod's voices_* folders): HqSays and Says send one if it can
// be heard, or the stock line named with it, if any. Words that would not fit
// the moment are left out: the hint shown tells of it as well.

// HQ (Papa Bear)
void RadioHq(const char* line)
{
    if (!*line)
    {
        return;
    }
    Exec(std::string("[west, \"HQ\"] sideRadio \"") + line + "\"");
}

// `who` on the side's radio, or (group) on his own group's
void RadioFrom(EntityAI* who, const char* line, bool group = false)
{
    if (!who || !*line || !GWorld || !GWorld->GetGameState())
    {
        return;
    }
    GWorld->GetGameState()->VarSet("gpcampradio", GameValueExt(who));
    Exec(std::string("gpcampradio ") + (group ? "groupRadio" : "sideRadio") + " \"" + line + "\"");
}

// HQ's campaign call `own`, or else the stock line. True when either was sent.
bool HqSays(const char* own, const char* stock = "")
{
    const ParamEntry* radio = Pars.FindEntry("CfgRadio");
    const char* line = radio && radio->FindEntry(own) ? own : stock;
    RadioHq(line);
    return *line != 0;
}

// The same from `who`: his voice has to have recorded `own`.
bool Says(EntityAI* who, const char* own, const char* stock = "", bool group = false)
{
    RString words;
    const bool has = who && GhostReconVoice::CampaignLineFor(own, who->CommanderUnit(), words).GetLength() > 0;
    const char* line = has ? own : stock;
    RadioFrom(who, line, group);
    return who && *line != 0;
}

// `who` says it aloud (CfgSounds)
void SayAloud(EntityAI* who, const char* line)
{
    if (!who || !GWorld || !GWorld->GetGameState())
    {
        return;
    }
    GWorld->GetGameState()->VarSet("gpcampradio", GameValueExt(who));
    Exec(std::string("gpcampradio say \"") + line + "\"");
}

// One of several lines for the same moment, in turn (each set goes round from
// a random start, kept over the session's missions): never the same twice in
// a row, all of them heard before any again, and not the line another set
// just gave. "" is a turn with nothing said (for a moment that comes every
// mission and has only one line).
const char* PickLine(std::initializer_list<const char*> lines)
{
    static std::map<std::string, size_t> next;
    static std::string last;
    std::string key;
    for (const char* line : lines)
    {
        key += line;
        key += '|';
    }
    auto it = next.find(key);
    if (it == next.end())
    {
        it = next.emplace(key, size_t(std::rand())).first;
    }
    const char* line = lines.begin()[it->second++ % lines.size()];
    if (lines.size() > 1 && *line && last == line)
    {
        line = lines.begin()[it->second++ % lines.size()];
    }
    if (*line)
    {
        last = line;
    }
    return line;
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

// A man of the player's team other than the player (the player himself if he
// is alone): the one who calls a contact.
EntityAI* TeamVoice()
{
    const Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    EntityAI* alone = nullptr;
    for (const auto& man : s_team)
    {
        if (!Alive(man))
        {
            continue;
        }
        if (man.GetLink() == player)
        {
            alone = man.GetLink();
            continue;
        }
        return man.GetLink();
    }
    return alone;
}

// A fire team's leader (who answers on the radio for it), or null.
EntityAI* SquadVoice(const Squad& squad)
{
    AIGroup* group = squad.group;
    AIUnit* leader = group ? group->Leader() : nullptr;
    EntityAI* man = leader ? leader->GetPerson() : nullptr;
    return Alive(man) ? man : nullptr;
}

// --- the ground ---------------------------------------------------------------

// The height the sea can reach this mission: the tide as the game works it
// out (the sun and the moon, up to several metres at midday), with room for
// the waves and for the tide coming in while the mission lasts.
float HighWater()
{
    const LightSun* sun = GScene ? GScene->MainLight() : nullptr;
    if (!sun)
    {
        return maxTide + maxWave;
    }
    Vector3Val sunDir = sun->SunDirection();
    Vector3Val moonDir = sun->MoonDirection();
    return maxTide * (sunDir[1] * sunDir[1] + moonDir[1] * moonDir[1]) * 0.5f + maxWave + 1.25f;
}

// Ground a team and a helicopter can be put down on: dry, open (no forest or
// buildings in the 50 m square or next to it) and gently sloped.
bool LandingGround(Pos p)
{
    if (!GLandscape)
    {
        return true;
    }
    const float size = LandSize;
    if (p.x < 300 || p.z < 300 || p.x > size - 300 || p.z > size - 300)
    {
        return false;
    }
    const int cx = int(p.x / LandGrid), cz = int(p.z / LandGrid);
    for (int dz = -1; dz <= 1; dz++)
    {
        for (int dx = -1; dx <= 1; dx++)
        {
            const GeographyInfo g = GLandscape->GetGeography(cx + dx, cz + dz);
            if (g.u.waterDepth > 0 || g.u.forestInner || g.u.forestOuter)
            {
                return false;
            }
            if (dx == 0 && dz == 0 && (g.u.howManyObjects > 0 || g.u.gradient > 2))
            {
                return false;
            }
        }
    }
    return GLandscape->SurfaceY(p.x, p.z) > HighWater();
}

// Land, not sea, for as long as a mission lasts.
bool DryLand(Pos p)
{
    if (!GLandscape)
    {
        return true;
    }
    const GeographyInfo g = GLandscape->GetGeography(int(p.x / LandGrid), int(p.z / LandGrid));
    return g.u.waterDepth == 0 && GLandscape->SurfaceY(p.x, p.z) > HighWater();
}

// The roads between the sites: the road net's pieces as a graph (piece ends
// within 6 m one node), each site on the nodes within 200 m of it; from each
// site, the shortest ways along the roads (up to 6 km) to the sites they
// come to first (not on through them).
std::vector<RoadLink> ReadRoadLinks(const std::vector<Site>& sites)
{
    std::vector<RoadLink> links;
    if (!GLandscape)
    {
        return links;
    }
    std::vector<Pos> nodes;
    std::vector<std::vector<std::pair<int, float>>> edges;
    std::unordered_map<int64_t, std::vector<int>> cells; // nodes by 6 m cell
    auto key = [](int x, int z) { return (int64_t(x) << 32) ^ int64_t(uint32_t(z)); };
    auto node = [&](Pos p)
    {
        const int x = int(std::floor(p.x / 6)), z = int(std::floor(p.z / 6));
        for (int dz = -1; dz <= 1; dz++)
        {
            for (int dx = -1; dx <= 1; dx++)
            {
                const auto found = cells.find(key(x + dx, z + dz));
                if (found == cells.end())
                {
                    continue;
                }
                for (const int n : found->second)
                {
                    if (Distance(nodes[n], p) < 6)
                    {
                        return n;
                    }
                }
            }
        }
        cells[key(x, z)].push_back(int(nodes.size()));
        nodes.push_back(p);
        edges.emplace_back();
        return int(nodes.size()) - 1;
    };
    for (int cz = 0; cz < LandRange; cz++)
    {
        for (int cx = 0; cx < LandRange; cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                Object* obj = list[o];
                if (!obj || !obj->GetShape() || obj->GetType() != Network)
                {
                    continue;
                }
                auto* shape = obj->GetShape();
                const Pos pa = ToPos(obj->PositionModelToWorld((shape->MemoryPoint("LB") + shape->MemoryPoint("PB")) * 0.5f));
                const Pos pb = ToPos(obj->PositionModelToWorld((shape->MemoryPoint("LE") + shape->MemoryPoint("PE")) * 0.5f));
                const int a = node(pa), b = node(pb);
                const float length = std::max(1.f, Distance(pa, pb));
                if (a != b)
                {
                    edges[a].push_back({b, length});
                    edges[b].push_back({a, length});
                }
            }
        }
    }
    // junctions (their pieces' ends are not at the ends of the roads into
    // them) and small breaks: ends within 30 m joined
    {
        std::unordered_map<int64_t, std::vector<int>> coarse;
        for (size_t n = 0; n < nodes.size(); n++)
        {
            coarse[key(int(std::floor(nodes[n].x / 30)), int(std::floor(nodes[n].z / 30)))].push_back(int(n));
        }
        for (size_t n = 0; n < nodes.size(); n++)
        {
            const int x = int(std::floor(nodes[n].x / 30)), z = int(std::floor(nodes[n].z / 30));
            for (int dz = -1; dz <= 1; dz++)
            {
                for (int dx = -1; dx <= 1; dx++)
                {
                    const auto found = coarse.find(key(x + dx, z + dz));
                    for (size_t k = 0; found != coarse.end() && k < found->second.size(); k++)
                    {
                        const int m = found->second[k];
                        const float d = Distance(nodes[n], nodes[m]);
                        if (m > int(n) && d < 30)
                        {
                            edges[n].push_back({m, std::max(1.f, d)});
                            edges[m].push_back({int(n), std::max(1.f, d)});
                        }
                    }
                }
            }
        }
    }
    // each node's site: the nearest within 200 m
    std::vector<int> siteOf(nodes.size(), -1);
    for (size_t n = 0; n < nodes.size(); n++)
    {
        float best = 200;
        for (const Site& s : sites)
        {
            if (const float d = Distance(nodes[n], s.pos); d < best)
            {
                best = d;
                siteOf[n] = s.id;
            }
        }
    }
    // a site with no road within 200 m (a hilltop): a track to the nearest
    // within 1.2 km
    for (const Site& s : sites)
    {
        if (std::find(siteOf.begin(), siteOf.end(), s.id) != siteOf.end())
        {
            continue;
        }
        int nearest = -1;
        float best = 1200;
        for (size_t n = 0; n < nodes.size(); n++)
        {
            if (const float d = Distance(nodes[n], s.pos); d < best && siteOf[n] < 0)
            {
                best = d;
                nearest = int(n);
            }
        }
        if (nearest >= 0)
        {
            siteOf[nearest] = s.id;
        }
    }
    using Item = std::pair<float, int>;
    for (const Site& s : sites)
    {
        std::vector<float> dist(nodes.size(), 1e9f);
        std::priority_queue<Item, std::vector<Item>, std::greater<Item>> queue;
        for (size_t n = 0; n < nodes.size(); n++)
        {
            if (siteOf[n] == s.id)
            {
                dist[n] = 0;
                queue.push({0.f, int(n)});
            }
        }
        while (!queue.empty())
        {
            const auto [d, n] = queue.top();
            queue.pop();
            if (d > dist[n] || d > 6000)
            {
                continue;
            }
            if (siteOf[n] >= 0 && siteOf[n] != s.id)
            {
                // another site: linked (the shorter way kept), and not on through it
                const int a = std::min(s.id, siteOf[n]), b = std::max(s.id, siteOf[n]);
                auto same = std::find_if(links.begin(), links.end(), [&](const RoadLink& r) { return r.a == a && r.b == b; });
                if (same == links.end())
                {
                    links.push_back({a, b, d});
                }
                else
                {
                    same->length = std::min(same->length, d);
                }
                continue;
            }
            for (const auto& [next, length] : edges[n])
            {
                if (d + length < dist[next])
                {
                    dist[next] = d + length;
                    queue.push({d + length, next});
                }
            }
        }
    }
    LOG_INFO(Mission, "Campaign: {} road nodes, {} road links between the sites", nodes.size(), links.size());
    return links;
}

// Ground a soldier or a tent can stand on: dry, not a cliff.
bool StandingGround(Pos p)
{
    return DryLand(p) &&
           (!GLandscape || GLandscape->GetGeography(int(p.x / LandGrid), int(p.z / LandGrid)).u.gradient <= 4);
}

// A road or track in the 50 m squares within `radius` of `p`.
bool NearRoad(Pos p, float radius)
{
    if (!GLandscape)
    {
        return false;
    }
    const float grid = LandGrid;
    const int r = int(std::ceil(radius / grid));
    const int cx = int(p.x / grid), cz = int(p.z / grid);
    for (int dz = -r; dz <= r; dz++)
    {
        for (int dx = -r; dx <= r; dx++)
        {
            const GeographyInfo g = GLandscape->GetGeography(cx + dx, cz + dz);
            if ((g.u.road || g.u.track) &&
                Distance(p, {(cx + dx + 0.5f) * grid, (cz + dz + 0.5f) * grid}) <= radius + grid * 0.5f)
            {
                return true;
            }
        }
    }
    return false;
}

// Metres from `p` to the nearest woods (a forest square), `cap` if none
// within it.
float WoodsDistance(Pos p, float cap)
{
    if (!GLandscape)
    {
        return cap;
    }
    const float grid = LandGrid;
    const int r = int(std::ceil(cap / grid));
    const int cx = int(p.x / grid), cz = int(p.z / grid);
    float best = cap;
    for (int dz = -r; dz <= r; dz++)
    {
        for (int dx = -r; dx <= r; dx++)
        {
            const GeographyInfo g = GLandscape->GetGeography(cx + dx, cz + dz);
            if (g.u.forestInner || g.u.forestOuter)
            {
                best = std::min(best, Distance(p, {(cx + dx + 0.5f) * grid, (cz + dz + 0.5f) * grid}));
            }
        }
    }
    return best;
}

// `p`, or the nearest spot round it within `radius` that `ok` accepts
// (`p` itself when there is none).
template <class Ok>
Pos Nearest(Pos p, float radius, Ok ok)
{
    if (ok(p))
    {
        return p;
    }
    for (float r = 10; r <= radius; r += 10)
    {
        for (int k = 0; k < 12; k++)
        {
            const float a = k * 0.5236f + r * 0.01f;
            const Pos q{p.x + r * std::cos(a), p.z + r * std::sin(a)};
            if (ok(q))
            {
                return q;
            }
        }
    }
    return p;
}

// What a spot costs as a mission's insertion point (PlaceInsertions takes
// the cheapest): for the landing and an assault, open, dry, gently sloped
// ground or nothing; for a recon, dry ground 100 m or more off the roads
// and tracks, the nearer woods the better (metres to them).
float InsertionCost(const MissionOffer& o, Pos p)
{
    if (o.landing)
    {
        // the Black Hawks unheard: no enemy within LandingClear of the LZ
        for (const Unit& u : s_state.units)
        {
            if (u.side == Side::East && u.strength > 0 && Distance(u.pos, p) < LandingClear)
            {
                return InsertionUnusable;
            }
        }
    }
    if (o.type != MissionType::Recon)
    {
        return LandingGround(p) ? 0.f : InsertionUnusable;
    }
    if (!StandingGround(p) || NearRoad(p, 100))
    {
        return InsertionUnusable;
    }
    return WoodsDistance(p, 400);
}

// The sea at `p`, deep enough for a boat.
bool OpenWater(Pos p)
{
    if (!GLandscape)
    {
        return false;
    }
    const float size = LandSize;
    if (p.x < 50 || p.z < 50 || p.x > size - 50 || p.z > size - 50)
    {
        return false;
    }
    return GLandscape->GetGeography(int(p.x / LandGrid), int(p.z / LandGrid)).u.waterDepth >= 2 &&
           GLandscape->SurfaceY(p.x, p.z) < -1.5f;
}

// The landing whose LZ found no open, dry ground out of the enemy's hearing
// (an objective on the coast: PlaceInsertions left it in the sea, and the
// Black Hawks hung over the water): the team is put ashore by boats on a
// beach, as far from the enemy as there is one 0.7-2.1 km from the
// objective, coming in from the open sea off it. With no beach: a Black Hawk
// LZ on open ground as far from the enemy as one can be found.
void PlaceBoatLandings(std::vector<MissionOffer>& offers)
{
    for (MissionOffer& o : offers)
    {
        o.boat = false;
        // (a raid on a moored ship or submarine: from the sea, if there is a beach)
        const int kind = o.type == MissionType::Raid && o.raidAsset >= 300000 ? (o.raidAsset - 300000) % 16 : -1;
        const bool moored = kind == int(AssetKind::MissileShip) || kind == int(AssetKind::Submarine);
        if (!moored && (!o.landing || InsertionCost(o, o.insertion) < InsertionUnusable))
        {
            continue;
        }
        auto enemyDistance = [](Pos p)
        {
            float d = 1e9f;
            for (const Unit& u : s_state.units)
            {
                if (u.side == Side::East && u.strength > 0)
                {
                    d = std::min(d, Distance(u.pos, p));
                }
            }
            return d;
        };
        float bestBeach = 1e9f, bestLz = 1e9f;
        Pos beach, seaward, lz;
        for (const float r : {1500.f, 1200.f, 1800.f, 900.f, 2100.f, 700.f})
        {
            for (int k = 0; k < 36; k++)
            {
                const float a = k * 0.17453f; // 10 degrees
                const Pos p{o.objective.x + r * std::sin(a), o.objective.z + r * std::cos(a)};
                if (!StandingGround(p))
                {
                    continue;
                }
                const float enemy = enemyDistance(p);
                const float cost = std::fabs(r - LandingStandoff) / 10 + std::max(0.f, LandingClear - enemy) / 4;
                if (LandingGround(p) && cost < bestLz)
                {
                    bestLz = cost;
                    lz = p;
                }
                // a beach: the sea within 200 m, open sea on out to 800 m
                if (enemy < 500 || cost >= bestBeach)
                {
                    continue;
                }
                for (int j = 0; j < 12; j++)
                {
                    const float b = j * 0.5236f; // 30 degrees
                    const Pos dir{std::sin(b), std::cos(b)};
                    auto out = [&](float m) { return Pos{p.x + dir.x * m, p.z + dir.z * m}; };
                    if ((OpenWater(out(100)) || OpenWater(out(200))) && OpenWater(out(400)) && OpenWater(out(800)))
                    {
                        bestBeach = cost;
                        beach = p;
                        seaward = OpenWater(out(1500)) ? out(1500) : out(800);
                        break;
                    }
                }
            }
        }
        if (bestBeach < 1e9f)
        {
            o.boat = true;
            o.insertion = beach;
            o.seaward = seaward;
            if (moored)
            {
                o.brief += " Rubber boats put you ashore on a beach " + std::to_string(int(Distance(beach, o.objective))) +
                           " m from it.";
            }
            const std::string heli = "Two Black Hawks put", down = " down short of ";
            if (o.brief.rfind(heli, 0) == 0)
            {
                o.brief.replace(0, heli.size(), "Boats put");
            }
            if (const size_t at = o.brief.find(down); at != std::string::npos)
            {
                o.brief.replace(at, down.size(), " ashore on a beach short of ");
            }
        }
        else if (!moored && bestLz < 1e9f)
        {
            o.insertion = lz;
        }
        else
        {
            continue;
        }
        // (the mission area as an assault's: CampaignModel's Finish)
        o.centre = {(o.insertion.x + o.objective.x) / 2, (o.insertion.z + o.objective.z) / 2};
        o.boundary = Distance(o.insertion, o.objective) / 2 + 350;
        LOG_INFO(Mission, "Campaign: '{}': no LZ out of the enemy's hearing; {} at {:.0f}, {:.0f}, {:.0f} m from "
                 "the objective", o.title, o.boat ? "boats put the team ashore" : "the Black Hawks land", o.insertion.x,
                 o.insertion.z, Distance(o.insertion, o.objective));
    }
}

// --- the island's sites -----------------------------------------------------

// Houses and other buildings within `radius` of `p`.
int BuildingsNear(Pos p, float radius)
{
    if (!GLandscape)
    {
        return 0;
    }
    const float grid = LandGrid;
    const int range = LandRange;
    int n = 0;
    for (int cz = std::max(0, int((p.z - radius) / grid)); cz <= std::min(range - 1, int((p.z + radius) / grid)); cz++)
    {
        for (int cx = std::max(0, int((p.x - radius) / grid)); cx <= std::min(range - 1, int((p.x + radius) / grid));
             cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                const Object* obj = list[o];
                if (!obj || !obj->GetShape() || Distance(ToPos(obj->Position()), p) > radius)
                {
                    continue;
                }
                const MapType type = obj->GetShape()->GetMapType();
                n += type == MapHouse || type == MapBuilding || type == MapChurch || type == MapChapel;
            }
        }
    }
    return n;
}

// The land in 50 m squares: which squares belong to the biggest land mass,
// and how far each is from the sea.
struct Shore
{
    int range = 0;
    float grid = 50;
    std::vector<int> mass; // land mass of each square, -1: sea
    std::vector<int> toSea; // squares to the nearest sea square
    int mainland = -1;

    void Describe(SiteSeed& seed) const
    {
        if (range == 0)
        {
            return;
        }
        const int cx = std::clamp(int(seed.pos.x / grid), 0, range - 1);
        const int cz = std::clamp(int(seed.pos.z / grid), 0, range - 1);
        const size_t k = size_t(cz) * range + cx;
        seed.mainland = mass[k] == mainland;
        seed.coast = toSea[k] * grid;
    }
};

// The road net's crossroads: where three or more road pieces' ends meet
// (ends within 6 m count as one; crossroads within 40 m as one).
std::vector<Pos> ReadCrossroads()
{
    std::vector<Pos> crossroads;
    if (!GLandscape)
    {
        return crossroads;
    }
    struct End
    {
        Pos at;
        int pieces = 0;
    };
    std::vector<End> ends;
    std::unordered_map<int64_t, std::vector<size_t>> cells; // ends by 6 m cell
    auto key = [](int x, int z) { return (int64_t(x) << 32) ^ int64_t(uint32_t(z)); };
    auto addEnd = [&](Pos p)
    {
        const int x = int(std::floor(p.x / 6)), z = int(std::floor(p.z / 6));
        for (int dz = -1; dz <= 1; dz++)
        {
            for (int dx = -1; dx <= 1; dx++)
            {
                const auto found = cells.find(key(x + dx, z + dz));
                if (found == cells.end())
                {
                    continue;
                }
                for (const size_t e : found->second)
                {
                    if (Distance(ends[e].at, p) < 6)
                    {
                        ends[e].pieces++;
                        return;
                    }
                }
            }
        }
        cells[key(x, z)].push_back(ends.size());
        ends.push_back({p, 1});
    };
    const int range = LandRange;
    for (int cz = 0; cz < range; cz++)
    {
        for (int cx = 0; cx < range; cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                Object* obj = list[o];
                if (!obj || !obj->GetShape() || obj->GetType() != Network)
                {
                    continue;
                }
                auto* shape = obj->GetShape();
                addEnd(ToPos(obj->PositionModelToWorld((shape->MemoryPoint("LB") + shape->MemoryPoint("PB")) * 0.5f)));
                addEnd(ToPos(obj->PositionModelToWorld((shape->MemoryPoint("LE") + shape->MemoryPoint("PE")) * 0.5f)));
            }
        }
    }
    for (const End& e : ends)
    {
        if (e.pieces >= 3 && std::none_of(crossroads.begin(), crossroads.end(),
                                          [&](Pos c) { return Distance(c, e.at) < 40; }))
        {
            crossroads.push_back(e.at);
        }
    }
    LOG_INFO(Mission, "Campaign: {} road ends, {} crossroads", ends.size(), crossroads.size());
    return crossroads;
}

Shore ReadShore()
{
    Shore s;
    if (!GLandscape)
    {
        return s;
    }
    s.range = LandRange;
    s.grid = LandGrid;
    const int n = s.range;
    s.mass.assign(size_t(n) * n, -1);
    s.toSea.assign(size_t(n) * n, 0);
    std::vector<bool> land(size_t(n) * n);
    for (int z = 0; z < n; z++)
    {
        for (int x = 0; x < n; x++)
        {
            land[size_t(z) * n + x] = GLandscape->SurfaceY((x + 0.5f) * s.grid, (z + 0.5f) * s.grid) > 0;
        }
    }
    const int dx[] = {1, -1, 0, 0}, dz[] = {0, 0, 1, -1};
    // land masses, the biggest the mainland
    std::vector<int> sizes;
    std::vector<size_t> queue;
    for (size_t start = 0; start < land.size(); start++)
    {
        if (!land[start] || s.mass[start] >= 0)
        {
            continue;
        }
        const int id = int(sizes.size());
        int count = 0;
        queue.assign(1, start);
        s.mass[start] = id;
        while (!queue.empty())
        {
            const size_t k = queue.back();
            queue.pop_back();
            count++;
            const int x = int(k % n), z = int(k / n);
            for (int d = 0; d < 4; d++)
            {
                const int nx = x + dx[d], nz = z + dz[d];
                if (nx < 0 || nz < 0 || nx >= n || nz >= n)
                {
                    continue;
                }
                const size_t j = size_t(nz) * n + nx;
                if (land[j] && s.mass[j] < 0)
                {
                    s.mass[j] = id;
                    queue.push_back(j);
                }
            }
        }
        sizes.push_back(count);
    }
    s.mainland = sizes.empty() ? -1 : int(std::max_element(sizes.begin(), sizes.end()) - sizes.begin());
    // distance to the sea, spreading from every sea square
    std::vector<size_t> front;
    std::vector<bool> done(land.size());
    for (size_t k = 0; k < land.size(); k++)
    {
        if (!land[k])
        {
            front.push_back(k);
            done[k] = true;
        }
    }
    for (int step = 1; !front.empty(); step++)
    {
        std::vector<size_t> next;
        for (const size_t k : front)
        {
            const int x = int(k % n), z = int(k / n);
            for (int d = 0; d < 4; d++)
            {
                const int nx = x + dx[d], nz = z + dz[d];
                if (nx < 0 || nz < 0 || nx >= n || nz >= n)
                {
                    continue;
                }
                const size_t j = size_t(nz) * n + nx;
                if (!done[j])
                {
                    done[j] = true;
                    s.toSea[j] = step;
                    next.push_back(j);
                }
            }
        }
        front.swap(next);
    }
    return s;
}

// --- strategic points --------------------------------------------------------

// The island's strategic points, found by their buildings: the airfield (its
// watchtowers, two or more together, not at the military base), the military
// base (its repair shop), the port (its concrete pier), the castle, the
// hospitals and the fuel stations. Each goes to the site within 300 m of it
// (a town, or one already made for another point), or becomes a site of its
// own; and a town standing 35 m or more above the land round it (Montignac)
// is high ground.
void AddStrategicPoints(std::vector<SiteSeed>& seeds)
{
    if (!GLandscape)
    {
        return;
    }
    std::vector<Pos> towers, repair, piers, castles, hospitals, fuel;
    for (int cz = 0; cz < LandRange; cz++)
    {
        for (int cx = 0; cx < LandRange; cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                const Object* obj = list[o];
                if (!obj || !obj->GetShape())
                {
                    continue;
                }
                std::string name = (const char*)obj->GetShape()->GetName();
                std::transform(name.begin(), name.end(), name.begin(), [](char c) { return char(std::tolower(c)); });
                const size_t slash = name.find_last_of("\\/");
                name = slash == std::string::npos ? name : name.substr(slash + 1);
                const Pos p = ToPos(obj->Position());
                if (name == "hlaska.p3d")
                {
                    towers.push_back(p);
                }
                else if (name == "repair_center.p3d")
                {
                    repair.push_back(p);
                }
                else if (name == "molo_beton.p3d")
                {
                    piers.push_back(p);
                }
                else if (name == "helfenburk.p3d")
                {
                    castles.push_back(p);
                }
                else if (name == "hospital.p3d")
                {
                    hospitals.push_back(p);
                }
                else if (name.rfind("fuelstation", 0) == 0)
                {
                    fuel.push_back(p);
                }
            }
        }
    }
    auto nearestTown = [&](Pos p)
    {
        std::string best;
        float d = 1e9f;
        for (const SiteSeed& s : seeds)
        {
            if (s.kind != SiteKind::Hill && !s.features && Distance(s.pos, p) < d)
            {
                d = Distance(s.pos, p);
                best = s.name;
            }
        }
        return best;
    };
    auto add = [&](Pos p, uint32_t feature, const std::string& name, SiteKind kind = SiteKind::Local)
    {
        SiteSeed* at = nullptr;
        for (SiteSeed& s : seeds)
        {
            if (s.kind != SiteKind::Hill && Distance(s.pos, p) <= 300 && (!at || Distance(s.pos, p) < Distance(at->pos, p)))
            {
                at = &s;
            }
        }
        if (at)
        {
            at->features |= feature;
            LOG_INFO(Mission, "Campaign: {} has a {}", at->name, FeatureText(feature));
            return;
        }
        SiteSeed seed;
        seed.kind = kind;
        seed.pos = p;
        seed.features = feature;
        seed.name = name;
        for (const SiteSeed& s : seeds)
        {
            if (s.name == seed.name)
            {
                seed.name = name + " (" + nearestTown(p) + ")";
            }
        }
        LOG_INFO(Mission, "Campaign: {} ({}) at {:.0f},{:.0f}", seed.name, FeatureText(feature), p.x, p.z);
        seeds.push_back(seed);
    };
    // the airfield: watchtowers in twos, not at the base
    std::vector<Pos> airfield;
    for (const Pos& t : towers)
    {
        const bool atBase =
            std::any_of(repair.begin(), repair.end(), [&](const Pos& r) { return Distance(r, t) < 400; });
        const int pair = int(std::count_if(towers.begin(), towers.end(), [&](const Pos& o) { return Distance(o, t) < 250; }));
        if (!atBase && pair >= 2)
        {
            airfield.push_back(t);
        }
    }
    if (!airfield.empty())
    {
        Pos mid{};
        for (const Pos& t : airfield)
        {
            mid.x += t.x / airfield.size();
            mid.z += t.z / airfield.size();
        }
        add(mid, FeatureAirfield, "Airfield");
    }
    for (const Pos& r : repair)
    {
        add(r, FeatureMilitaryBase, "Military base");
    }
    for (const Pos& p : piers)
    {
        add(p, FeaturePort, "Port");
    }
    for (const Pos& c : castles)
    {
        add(c, FeatureHighGround, "Castle", SiteKind::Hill);
    }
    for (const Pos& h : hospitals)
    {
        add(h, FeatureHospital, "Hospital");
    }
    for (const Pos& p : fuel)
    {
        add(p, FeatureFuel, "Fuel station");
    }
    // towns on high ground: 35 m or more above the land 1.2 km round them
    for (SiteSeed& s : seeds)
    {
        if (s.kind == SiteKind::Hill || (s.features & FeatureHighGround))
        {
            continue;
        }
        float ring = 0;
        int samples = 0;
        for (int k = 0; k < 16; k++)
        {
            const float a = k * 6.2831853f / 16;
            const float x = s.pos.x + 1200 * std::sin(a), z = s.pos.z + 1200 * std::cos(a);
            const float y = GLandscape->SurfaceY(x, z);
            if (y > 0)
            {
                ring += y;
                samples++;
            }
        }
        const float above = samples ? GLandscape->SurfaceY(s.pos.x, s.pos.z) - ring / samples : 0;
        if (samples >= 8 && above >= 35)
        {
            s.features |= FeatureHighGround;
            LOG_INFO(Mission, "Campaign: {} is high ground ({:.0f} m above the land round it)", s.name, above);
        }
    }
}

std::vector<SiteSeed> ReadSites()
{
    std::vector<SiteSeed> seeds;
    std::vector<bool> untyped; // a name without a type: sized by its buildings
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
        if (type.empty())
        {
            seed.kind = SiteKind::Local; // sized by its buildings below
        }
        else if (type == "NameCityCapital")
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
        untyped.push_back(type.empty());
    }
    // names without a type (Cold War Assault's Everon): the biggest town is
    // the capital, the next four with 40 buildings or more cities, then
    // villages (12 or more) and localities
    {
        std::vector<std::pair<int, size_t>> bySize;
        for (size_t k = 0; k < seeds.size(); k++)
        {
            if (untyped[k])
            {
                bySize.push_back({BuildingsNear(seeds[k].pos, 300), k});
            }
        }
        std::sort(bySize.rbegin(), bySize.rend());
        const bool haveCapital = std::any_of(seeds.begin(), seeds.end(),
                                             [](const SiteSeed& s) { return s.kind == SiteKind::Capital; });
        for (size_t r = 0; r < bySize.size(); r++)
        {
            const auto [buildings, k] = bySize[r];
            seeds[k].kind = r == 0 && !haveCapital    ? SiteKind::Capital
                            : r <= 4 && buildings >= 40 ? SiteKind::City
                            : buildings >= 12           ? SiteKind::Village
                                                        : SiteKind::Local;
            LOG_INFO(Mission, "Campaign: {} ({} buildings) is a {}", seeds[k].name, buildings,
                     SiteKindName(seeds[k].kind));
        }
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
    // the strategic points (before the shore: one on an islet is left out)
    AddStrategicPoints(seeds);
    // on the main island or an islet, and how far from the sea; the war is
    // on the main island only (an islet's hill put a recon's insertion in
    // the sea)
    const Shore shore = ReadShore();
    for (SiteSeed& seed : seeds)
    {
        shore.Describe(seed);
    }
    const size_t before = seeds.size();
    seeds.erase(std::remove_if(seeds.begin(), seeds.end(), [](const SiteSeed& s) { return !s.mainland; }),
                seeds.end());
    LOG_INFO(Mission, "Campaign: {} sites on the main island ({} on islets left out)", seeds.size(),
             before - seeds.size());
    return seeds;
}

// --- building the mission ---------------------------------------------------

const char* const EastTypes[] = {"SoldierEB",   "SoldierEB", "SoldierEMG", "SoldierEB",
                                 "SoldierELAW", "SoldierEB", "SoldierEG",  "SoldierEB"};
// two fire teams: leader, gunner, grenadier, AT; leader, gunner, grenadier,
// rifleman
const char* const WestTypes[] = {"SoldierWB", "SoldierWMG", "SoldierWG", "SoldierWLAW",
                                 "SoldierWB", "SoldierWMG", "SoldierWG", "SoldierWMedic"};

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

// Spawns `count` soldiers of a side round `at` (spread `radius`) as one
// group, their kinds from `firstType` on in the side's list.
Spawned SpawnGroup(TargetSide side, int unitId, int count, Pos at, float radius, float skill, int firstType = 0,
                   const char* only = nullptr, // (every man of this type)
                   const std::vector<const char*>* classes = nullptr) // (each man's)
{
    Spawned spawned;
    spawned.unitId = unitId;
    AIGroup* group = NewGroup(side, at);
    if (!group)
    {
        return spawned;
    }
    spawned.group = group;
    at = Nearest(at, 500, StandingGround); // (never in the sea, whatever asked for it)
    const char* const* types = side == TWest ? WestTypes : EastTypes;
    for (int i = 0; i < count && i < MaxGroupSize; i++)
    {
        const float a = 2.399963f * i; // golden angle: an even scatter
        const float r = radius * std::sqrt((i + 0.5f) / count);
        // never in the water or on a cliff
        Pos p = Nearest({at.x + r * std::cos(a), at.z + r * std::sin(a)}, 60, StandingGround);
        if (!StandingGround(p))
        {
            p = at;
        }
        const char* type = (side == TEast && i == 0 && unitId >= 0 && s_state.FindUnit(unitId) &&
                            s_state.FindUnit(unitId)->kind == UnitKind::Headquarters)
                               ? "OfficerE"
                               : classes && !classes->empty() ? (*classes)[i % classes->size()]
                               : only                         ? only
                                                              : types[(i + firstType) % 8];
        ::CreateUnit(group, type, ToVector(p), "", skill, i == 0 ? RankSergeant : RankPrivate);
    }
    ApplySquadWeaponLooks(group); // (the Russians' AK-74s, as in a placed mission)
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = group->UnitWithID(id))
        {
            spawned.soldiers.push_back(OLink<EntityAI>(unit->GetPerson()));
            // the enemy's answer to our M2: PKMs, not RPKs, with his gunners
            if (side == TEast && s_adapt.heavyGuns &&
                std::string((const char*)unit->GetPerson()->GetType()->GetName()) == "SoldierEMG")
            {
                WeaponSelect::ReplaceWeapon(unit->GetPerson(), false, "GR_PKM", 4);
            }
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
        const Pos p = Nearest({at.x + rx * side + fx * back, at.z + rz * side + fz * back}, 60, StandingGround);
        GWorld->GetGameState()->VarSet(("gpcampman" + std::to_string(i)).c_str(), GameValueExt(s_team[i].GetLink()));
        script += "gpcampman" + std::to_string(i) + " setPos " + ScriptPos(p) + "; gpcampman" + std::to_string(i) +
                  " setDir " + Num(dir) + "; ";
    }
    Exec(script);
}

float EvalFloat(const std::string& expression)
{
    return GWorld && GWorld->GetGameState() ? float(GWorld->GetGameState()->Evaluate(expression.c_str())) : 0.f;
}

bool EvalBool(const std::string& expression)
{
    return GWorld && GWorld->GetGameState() && bool(GWorld->GetGameState()->Evaluate(expression.c_str()));
}

// `from` moved `metres` away from `to`
Pos Away(Pos from, Pos to, float metres)
{
    const float d = std::max(1.f, Distance(from, to));
    const float size = GLandscape ? float(LandSize) : 12800.f;
    return {std::clamp(from.x + (from.x - to.x) / d * metres, 100.f, size - 100),
            std::clamp(from.z + (from.z - to.z) / d * metres, 100.f, size - 100)};
}

// --- an outpost ---------------------------------------------------------------

// Tents, sandbagged positions, an ammo crate, barrels and a car round a
// garrison holding open ground (not a town), its fighting positions facing
// `threat`.
// No building, wall, fence or tree within `radius` of `p`.
bool ClearOfObjects(Pos p, float radius)
{
    if (!GLandscape)
    {
        return true;
    }
    const float grid = LandGrid;
    const int range = LandRange;
    for (int cz = std::max(0, int((p.z - radius) / grid)); cz <= std::min(range - 1, int((p.z + radius) / grid)); cz++)
    {
        for (int cx = std::max(0, int((p.x - radius) / grid)); cx <= std::min(range - 1, int((p.x + radius) / grid));
             cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                const Object* obj = list[o];
                if (obj && obj->GetType() == Primary && Distance(ToPos(obj->Position()), p) < radius)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// No building, wall or tree of the map reaching within `radius` of `p`
// (by its size, not only where it stands: a camo net beside a house in a
// town went into its walls, the owner 12-07).
bool ClearOfBuildings(Pos p, float radius)
{
    if (!GLandscape)
    {
        return true;
    }
    const float grid = LandGrid;
    const int range = LandRange;
    const float reach = radius + 25; // (the biggest houses' half size)
    for (int cz = std::max(0, int((p.z - reach) / grid)); cz <= std::min(range - 1, int((p.z + reach) / grid)); cz++)
    {
        for (int cx = std::max(0, int((p.x - reach) / grid)); cx <= std::min(range - 1, int((p.x + reach) / grid));
             cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                const Object* obj = list[o];
                if (obj && obj->GetType() == Primary &&
                    Distance(ToPos(obj->Position()), p) < radius + 0.7f * obj->GetRadius())
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// A static object (tent, sandbags, crate) or an empty vehicle exactly at
// `p`, facing `degrees` (createVehicle would slide it wherever it found
// room, which scattered an outpost's layout).
bool SpawnProp(const char* type, Pos p, float degrees)
{
    if (!DryLand(p))
    {
        return false;
    }
    Ref<Entity> veh = GLandscape ? NewNonAIVehicle(type, nullptr) : nullptr;
    if (!veh)
    {
        return false;
    }
    float dx, dz;
    const float y = GLandscape->SurfaceYAboveWater(p.x, p.z, &dx, &dz);
    const float a = degrees / 57.29578f;
    Matrix3 orient;
    orient.SetUpAndDirection(Vector3(-dx, 1, -dz), Vector3(std::sin(a), 0, std::cos(a)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(p.x, y, p.z));
    EntityAI* ai = dyn_cast<EntityAI>(veh.GetRef());
    if (ai)
    {
        veh->PlaceOnSurface(transform);
    }
    veh->SetTransform(transform);
    veh->Init(transform);
    if (!ai)
    {
        GWorld->AddAnimal(veh);
    }
    else if (veh->GetNonAIType()->IsKindOf(GWorld->Preloaded(VTypeStatic)))
    {
        GWorld->AddBuilding(veh);
    }
    else
    {
        GWorld->AddVehicle(veh);
    }
    return true;
}

// An outpost on open ground, laid out as a field position facing `threat`:
// three sandbagged positions in an arc across the front, two tents side by
// side behind them, the command tent at the back with the ammo crate and
// barrels by it, the car parked behind. A piece whose spot is not clear
// (a house, a wall, a tree, the sea, a cliff) is left out. Returns the
// sandbagged positions, for the garrison to man.
std::vector<Post> BuildOutpost(Pos at, Pos threat)
{
    const float dir = std::atan2(threat.x - at.x, threat.z - at.z);
    const float facing = dir * 57.29578f;
    const float fx = std::sin(dir), fz = std::cos(dir);  // towards the threat
    const float rx = std::cos(dir), rz = -std::sin(dir); // to its right
    auto spot = [&](float right, float ahead) { return Pos{at.x + rx * right + fx * ahead, at.z + rz * right + fz * ahead}; };
    enum Role
    {
        Plain,
        Manned,   // a sandbagged position, a man behind it
        Intel,    // the command post's map table: documents to take
        Covering, // a camo net over what was placed just before it
        Seat,     // a spot on the ground a man off duty sits on (no prop), facing the way it does
    };
    struct Prop
    {
        const char* type;
        float right, ahead; // metres from the centre
        float turn;         // degrees from facing the threat
        float room;         // metres it needs clear round it
        Role role;
    };
    static const Prop props[] = {
        {"Fortress2", 0, 20, 0, 4, Manned},        {"Fence", -4, 21, 0, 1.5f, Plain},
        {"Fence", 4, 21, 90, 1.5f, Plain},         {"Fortress2", -12, 16, -35, 4, Manned},
        {"Fortress2", 12, 16, 35, 4, Manned},      {"CampEast", -7, -12, 0, 5, Plain},
        {"CampEast", 7, -12, 0, 5, Plain},         {"CampEastC", 0, -24, 0, 5, Plain},
        {"Tablemap", -4, -18, 0, 2, Intel},        {"Radio", -5.5f, -18, 0, 0, Plain},
        {"ReammoBoxEast", 5, -19, 0, 1.5f, Plain}, {"ShedSmall", 5, -19, 0, 3, Covering},
        {"Barrels", 7, -21, 0, 1.5f, Plain},       {"UAZ", 15, -27, 180, 4, Plain},
        {"Shed", 15, -27, 180, 6, Covering},       {"VideoTable", 12, -14, 0, 1.5f, Plain},
        // (the TV's screen is on the side its model faces away from: turned
        // to the threat, it faces the two sitting on the ground behind it)
        {nullptr, 11, -16.5f, 0, 0, Seat},         {nullptr, 13, -16.5f, 0, 0, Seat},
        // the chairs by the command tent, out of the way
        {"ChairSmall", -9, -27, 160, 1, Plain},    {"ChairSmall", -10.5f, -26, 200, 1, Plain},
    };
    std::vector<Post> posts;
    bool placed = false; // the last piece went in (a net only goes over it then)
    for (const Prop& prop : props)
    {
        const Pos p = spot(prop.right, prop.ahead);
        // (a net only over the piece before it; a seat only by the TV, the
        // piece before the seats)
        if (prop.role == Covering ? !placed || !ClearOfBuildings(p, prop.room)
                                  : ((prop.role == Seat && !placed) || !StandingGround(p) ||
                                     (prop.room > 0 && !ClearOfObjects(p, prop.room))))
        {
            placed = false;
            continue;
        }
        placed = !prop.type || SpawnProp(prop.type, p, facing + prop.turn);
        if (!placed)
        {
            continue;
        }
        if (prop.role == Manned)
        {
            // the man stands just behind the sandbags, looking out over them
            const float a = (facing + prop.turn) / 57.29578f;
            posts.push_back({{p.x - std::sin(a) * 1.5f, p.z - std::cos(a) * 1.5f}, facing + prop.turn});
        }
        if (prop.role == Intel)
        {
            s_documentsAt = p;
            s_hasDocuments = true;
        }
        if (prop.role == Seat)
        {
            s_seats.push_back({p, facing + prop.turn});
        }
    }
    return posts;
}

// Our HQ camp in the field (the owner 12-08): tents round the command post, the
// aid tent, sandbags at the ends, barrels; the M577, officer and crates are
// the assets themselves. A piece whose spot is not clear is left out.
// (the simple one, where the main camp has no room)
void BuildSimpleHqCamp(Pos at)
{
    struct Piece
    {
        const char* type;
        float right, ahead, turn, room;
    };
    static const Piece pieces[] = {
        {"Camp", -9, -6, 90, 5},     {"Camp", 9, -6, -90, 5},     {"Camp", -9, 6, 90, 5},
        {"MASH", 16, 20, 0, 7},      {"Fortress2", 0, 26, 0, 4},  {"Fortress2", -22, -8, -90, 4},
        {"Fortress2", 22, -8, 90, 4}, {"Barrels", -12, 14, 0, 1.5f}, {"Fence", 3, 26, 0, 1.5f},
    };
    for (const Piece& piece : pieces)
    {
        const Pos p{at.x + piece.right, at.z + piece.ahead};
        if (StandingGround(p) && ClearOfObjects(p, piece.room))
        {
            SpawnProp(piece.type, p, piece.turn);
        }
    }
}

// --- the mission's map markers ------------------------------------------------

std::string MarkerText(std::string text)
{
    std::replace(text.begin(), text.end(), '"', '\'');
    return text;
}

void Marker(const std::string& name, Pos p, const char* type, const char* color, const std::string& text,
            float size = 1)
{
    const std::string n = "\"" + name + "\"";
    Exec("deleteMarker " + n + "; createMarker [" + n + ", " + ScriptPos(p) + "]; " + n + " setMarkerShape \"ICON\"; " +
         n + " setMarkerType \"" + type + "\"; " + n + " setMarkerColor \"" + color + "\"; " + n + " setMarkerText \"" +
         MarkerText(text) + "\"; " + n + " setMarkerSize [" + Num(size) + ", " + Num(size) + "]");
}

// Where the fixed markers are, so the next one is not drawn on top of them.
std::vector<Pos> s_markerSpots;
constexpr float MarkerSpacing = 200; // metres between markers (the text runs east of the icon)

// `want`, or the nearest spot clear of the fixed markers: north and south
// first (the text runs east), then further out.
Pos ClearSpot(Pos want)
{
    auto clear = [](Pos p)
    {
        for (const Pos& q : s_markerSpots)
        {
            if (std::fabs(p.x - q.x) < MarkerSpacing * 2.5f && std::fabs(p.z - q.z) < MarkerSpacing)
            {
                return false;
            }
        }
        return true;
    };
    if (clear(want))
    {
        return want;
    }
    for (int ring = 1; ring <= 4; ring++)
    {
        const float d = MarkerSpacing * ring;
        const Pos tries[] = {{want.x, want.z + d},     {want.x, want.z - d},         {want.x + 2.5f * d, want.z},
                             {want.x - 2.5f * d, want.z}, {want.x + 2.5f * d, want.z + d}, {want.x - 2.5f * d, want.z - d}};
        for (const Pos& p : tries)
        {
            if (clear(p))
            {
                return p;
            }
        }
    }
    return want;
}

// A fixed marker, placed clear of the others.
void FixedMarker(const std::string& name, Pos p, const char* type, const char* color, const std::string& text)
{
    const Pos at = ClearSpot(p);
    s_markerSpots.push_back(at);
    Marker(name, at, type, color, text);
}

void MoveMarker(const std::string& name, Pos p, const std::string& text)
{
    const std::string n = "\"" + name + "\"";
    Exec(n + " setMarkerPos " + ScriptPos(p) + "; " + n + " setMarkerText \"" + MarkerText(text) + "\"");
}

// The insertion point, the objective, the mission area's edge, our base, the
// support squad and what intel says about the enemy round the mission, on
// the in-mission map.
void MarkMission()
{
    const bool assault = s_mission.type == MissionType::Assault;
    const Site* site = s_state.FindSite(s_mission.siteId);
    const std::string name = site ? site->name : !s_mission.place.empty() ? s_mission.place : "the objective";
    s_markerSpots.clear();
    // the objective first, where it is; what intel says about its garrison
    // goes in its text rather than in a marker of its own on top of it
    const bool defend = s_mission.type == MissionType::Defend;
    std::string objective = s_mission.type == MissionType::Rescue ? std::string("Objective: the crash site, the crew near it")
                            : s_mission.type == MissionType::Hunt ? std::string("The crash site (the crew left it)")
                            : s_mission.type == MissionType::Intercept ? std::string("Enemy recon patrol: last seen")
                            : s_mission.type == MissionType::Saboteurs ? std::string("Saboteurs: dropped near here")
                            : s_mission.type == MissionType::Raid ? (s_mission.officer ? "Objective: the officer at " + name : "Objective: raid " + std::string(site ? "at " : "") + name)
                            : (defend ? "Objective: hold " : assault ? "Objective: take " : "Objective: recon ") + name;
    if (const Intel* own = s_state.FindIntel(s_mission.targetUnitId))
    {
        objective += own->low == own->high ? " (intel: " + std::to_string(own->low) + ")"
                                           : " (intel: " + std::to_string(own->low) + "-" + std::to_string(own->high) + ")";
    }
    if (IsOffensive(s_mission))
    {
        objective = "Objective 1: take " + name + (s_mission.stages.size() == 1 ? " (strategic)" : "");
        for (size_t k = 1; k < s_mission.stages.size(); k++)
        {
            const Site* s = s_state.FindSite(s_mission.stages[k]);
            const Unit* g = s ? s_state.GarrisonOf(s->id) : nullptr;
            const Intel* known = g ? s_state.FindIntel(g->id) : nullptr;
            FixedMarker("gpc_stage" + std::to_string(k), s ? s->pos : s_mission.objective, "Destroy", "ColorRed",
                        "Objective " + std::to_string(k + 1) + ": " + (s ? s->name : std::string("?")) +
                            (k + 1 == s_mission.stages.size() ? " (strategic)" : "") +
                            (known ? " (intel: " + std::to_string(known->low) + "-" + std::to_string(known->high) + ")"
                                   : std::string()));
        }
    }
    FixedMarker("gpc_objective", s_mission.objective, assault ? "Destroy" : defend ? "Flag1" : "Unknown",
                defend ? "ColorBlue" : "ColorRed", objective);
    FixedMarker("gpc_insertion", s_mission.insertion, "Start", "ColorGreen",
                s_mission.landing ? (s_mission.boat ? "Beach" : "LZ") : defend ? "Start" : assault ? "Insertion" : "Insertion and return point");
    if (const Intel* attack = defend ? s_state.FindIntel(s_mission.targetUnitId) : nullptr)
    {
        FixedMarker("gpc_formingup", attack->pos, "Destroy", "ColorRed",
                    "Enemy forming up (intel: " + std::to_string(attack->low) + "-" + std::to_string(attack->high) + ")");
    }
    if (s_mission.secondaryUnitId >= 0)
    {
        FixedMarker("gpc_secondary", s_mission.secondary, "Destroy", "ColorYellow",
                    "Secondary: " + SecondaryName(s_state, s_mission));
    }
    for (int k = 0; k < 40; k++)
    {
        const float a = k * 6.2831853f / 40;
        Marker("gpc_area" + std::to_string(k),
               {s_mission.centre.x + s_mission.boundary * std::sin(a),
                s_mission.centre.z + s_mission.boundary * std::cos(a)},
               "Dot", "ColorYellow", k == 0 ? "Mission area" : "", 0.35f);
    }
    // the nearest base
    const Site* base = nullptr;
    for (const Site& s : s_state.sites)
    {
        if (s.owner == Side::West && s.id != s_mission.siteId &&
            (!base || Distance(s.pos, s_mission.objective) < Distance(base->pos, s_mission.objective)))
        {
            base = &s;
        }
    }
    if (base)
    {
        FixedMarker("gpc_base", base->pos, "Flag1", "ColorBlue", "Base: " + base->name);
    }
    // each fire team where it starts (it follows its leader from then on),
    // and where it is to wait
    for (const Squad& squad : s_squads)
    {
        Marker("gpc_support" + std::to_string(squad.index), ClearSpot(s_mission.insertion), "Dot", "ColorBlue",
               squad.name);
        FixedMarker("gpc_post" + std::to_string(squad.index), squad.position, "Flag", "ColorBlue",
                    squad.name + ": position");
    }
    int k = 0;
    for (const Intel& i : s_state.intel)
    {
        if (i.unitId == s_mission.targetUnitId || i.unitId == s_mission.secondaryUnitId ||
            std::find(s_mission.stageUnits.begin(), s_mission.stageUnits.end(), i.unitId) != s_mission.stageUnits.end() ||
            Distance(i.pos, s_mission.centre) > s_mission.boundary + 600)
        {
            continue;
        }
        const std::string range =
            i.low == i.high ? std::to_string(i.low) : std::to_string(i.low) + "-" + std::to_string(i.high);
        FixedMarker("gpc_intel" + std::to_string(k++), i.pos, "Warning", "ColorRed",
                    "Enemy " + range + (i.confidence < 0.6f ? " (intel, vague)" : " (intel)"));
    }
}

// --- helicopters ----------------------------------------------------------------

// The classes our team rides in on: Ghost Recon's MH-60K (dark grey) and rubber boat, or
// (a mod made before them) the UH-60 and the Mark II.
bool HaveVehicle(const char* cls)
{
    return (Pars >> "CfgVehicles").FindEntry(cls) != nullptr;
}
const char* LiftClass()
{
    return HaveVehicle("GR_MH60K_Grey") ? "GR_MH60K_Grey" : HaveVehicle("GR_MH60K") ? "GR_MH60K" : "UH60";
}
const char* BoatClass()
{
    return HaveVehicle("GR_CRRC") ? "GR_CRRC" : "BoatW";
}

// m over the ground they jump at from a helicopter, and leave the plane's
// parachutes appear at; s between two men.
constexpr float JumpHeight = 180, PlaneJumpHeight = 320, JumpGap = 0.6f;

// A Black Hawk with its pilot in the air at `from`, flying to land at `lz`
// with `cargo` aboard; it leaves for `exit` once they are out. False when
// it could not be made.
bool SpawnLift(Pos from, Pos lz, Pos exit, const std::vector<OLink<EntityAI>>& cargo, AIGroup* cargoGroup,
               const std::string& afterUnload, const char* heliClass = nullptr, TargetSide side = TWest, bool jump = false)
{
    heliClass = heliClass ? heliClass : LiftClass();
    Ref<Entity> veh = NewNonAIVehicle(heliClass, nullptr);
    EntityAI* heli = dyn_cast<EntityAI>(veh.GetRef());
    AIGroup* crew = heli && GLandscape ? NewGroup(side, lz) : nullptr;
    if (!heli || !crew)
    {
        return false;
    }
    // a boat on the water (its crew a boat's: SoldierWB), else as a
    // mission's "flying" vehicle: level, rotors turning, at its height
    const bool boat = std::string(heliClass) == BoatClass();
    const float dir = std::atan2(lz.x - from.x, lz.z - from.z);
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(dir), 0, std::cos(dir)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(from.x, 0, from.z));
    heli->SetTransform(transform);
    const float y = GLandscape->SurfaceYAboveWater(from.x, from.z) + (boat ? 0.f : heli->MakeAirborne()) + (jump ? JumpHeight - 30 : 0.f);
    transform.SetPosition(Vector3(from.x, y, from.z));
    heli->SetTransform(transform);
    heli->Init(transform);
    GWorld->AddVehicle(heli);

    Lift lift;
    lift.jump = jump;
    lift.index = int(s_lifts.size());
    lift.heli = heli;
    lift.crew = crew;
    lift.cargo = cargo;
    lift.cargoGroup = cargoGroup;
    lift.afterUnload = afterUnload;
    lift.lz = lz;
    lift.exit = exit;
    lift.boat = boat;
    lift.madeAt = s_clock;
    const std::string h = "gpcampheli" + std::to_string(lift.index);
    GWorld->GetGameState()->VarSet(h.c_str(), GameValueExt(static_cast<Object*>(heli)));
    // the pilot is made on the LZ (dry ground; a boat's on the beach behind
    // the water it comes in to) and moved in at once
    ::CreateUnit(crew, boat ? "SoldierWB" : side == TWest ? "SoldierWPilot" : "SoldierEPilot",
                 ToVector(boat ? Away(lz, from, 60) : lz), "", 0.7f, RankLieutnant);
    // a door gunner (the Mi-8's NSV): his own group, firing as it comes in
    if (std::string(heliClass) == "GR_Mi8")
    {
        if (AIGroup* gunner = NewGroup(side, lz))
        {
            ::CreateUnit(gunner, "SoldierEB", ToVector(lz), "", 0.6f, RankSergeant);
            Waypoints(gunner, "(leader gpcampgroup) moveInGunner " + h +
                                  "; gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"");
        }
    }
    Waypoints(crew, "(leader gpcampgroup) moveInDriver " + h + "; (leader gpcampgroup) setCaptive true; "
                    "gpcampgroup setBehaviour \"CARELESS\"; gpcampgroup setCombatMode \"BLUE\"; " +
                        (boat ? std::string() : h + " flyInHeight " + (jump ? Num(JumpHeight) : std::string("45")) + "; ") + "gpcampwp = gpcampgroup addWaypoint [" +
                        ScriptPos(jump ? Away(lz, from, 1500) : lz) + // (a jump: straight on over it)
                        ", 0]; gpcampwp setWaypointType \"MOVE\"");
    // (setting the type is what gets a group with no waypoints left going
    // again: addWaypoint alone leaves it hanging where it is)
    for (const auto& man : cargo)
    {
        if (man)
        {
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
            Exec("gpcampman moveInCargo " + h);
        }
    }
    if (!boat && !jump)
    {
        Exec("gpcamppad" + std::to_string(lift.index) + " = \"HeliHEmpty\" createVehicle " + ScriptPos(lz));
    }
    s_lifts.push_back(std::move(lift));
    return true;
}

bool Aboard(const OLink<EntityAI>& man)
{
    const Person* person = man ? dyn_cast<const Person>(man.GetLink()) : nullptr;
    const AIUnit* unit = person ? person->Brain() : nullptr;
    return unit && Alive(man) && !unit->IsFreeSoldier();
}

// The men of `cargo` who are out of the helicopter, freed of its cargo state
// (put out by an action, they keep it, and with it no order reaches them).
// Returns how many were stuck so.
int ReleaseFromCargo(const std::vector<OLink<EntityAI>>& cargo)
{
    int released = 0;
    for (const auto& man : cargo)
    {
        Person* person = man ? dyn_cast<Person>(man.GetLink()) : nullptr;
        AIUnit* unit = person ? person->Brain() : nullptr;
        if (unit && Alive(man) && unit->IsFreeSoldier())
        {
            released += unit->LeftCargo();
        }
    }
    return released;
}

bool TeamInConvoy();

// Each helicopter they jump from, every frame: over the landing point they
// go, one after the other along its way, the middle one over it; then it goes
// home. (A man out is under a parachute of his own: AIUnit::DoGetOut.)
void UpdateJumps()
{
    for (Lift& lift : s_lifts)
    {
        if (!lift.jump || lift.leaving || !lift.heli || lift.heli->IsDammageDestroyed())
        {
            continue;
        }
        std::vector<AIUnit*> in;
        for (const auto& man : lift.cargo)
        {
            Person* person = man ? dyn_cast<Person>(man.GetLink()) : nullptr;
            AIUnit* unit = person ? person->Brain() : nullptr;
            if (unit && Alive(man) && unit->GetVehicleIn() == dyn_cast<Transport>(lift.heli.GetLink()))
            {
                in.push_back(unit);
            }
        }
        const Pos at = ToPos(lift.heli->Position());
        const float speed = lift.heli->Speed().Size();
        const float d = std::max(1.f, Distance(lift.exit, lift.lz));
        const float ahead = ((lift.lz.x - at.x) * (lift.lz.x - lift.exit.x) + (lift.lz.z - at.z) * (lift.lz.z - lift.exit.z)) / d;
        if (!lift.landing && ahead < in.size() * JumpGap * speed / 2)
        {
            lift.landing = true;
            LOG_INFO(Mission, "Campaign: helicopter {}: {} men jump, {:.0f} m from the landing point, {:.0f} m/s", lift.index,
                     in.size(), Distance(at, lift.lz), speed);
        }
        if (!lift.landing || s_clock < lift.nextJump)
        {
            continue;
        }
        if (!in.empty())
        {
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(in.front()->GetPerson())));
            Exec("unassignVehicle gpcampman; [gpcampman] allowGetIn false");
            in.front()->ProcessGetOut(true);
            lift.nextJump = s_clock + JumpGap;
            continue;
        }
        lift.unloaded = lift.ordered = lift.leaving = true;
        lift.unloadedAt = lift.leftAt = s_clock;
        Waypoints(lift.crew, "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(lift.exit) +
                                 ", 0]; gpcampwp setWaypointType \"MOVE\"");
    }
}

// Out of the plane: each man under his parachute high over `at`, strung out
// along the plane's way (`dir`, radians) and off it.
void DropFromPlane(const std::vector<OLink<EntityAI>>& men, Pos at, float dir)
{
    const float n = float(men.size());
    for (size_t k = 0; k < men.size(); k++)
    {
        Ref<Entity> made = NewNonAIVehicle("ParachuteWest", nullptr);
        EntityAI* chute = dyn_cast<EntityAI>(made.GetRef());
        if (!men[k] || !chute || !GLandscape)
        {
            continue;
        }
        const float along = (k - (n - 1) / 2) * 25 + 50 * (GRandGen.RandomValue() - 0.5f), off = 80 * (GRandGen.RandomValue() - 0.5f);
        const Pos p{at.x + along * std::sin(dir) + off * std::cos(dir), at.z + along * std::cos(dir) - off * std::sin(dir)};
        Matrix4 transform(MIdentity);
        transform.SetPosition(Vector3(p.x, GLandscape->SurfaceYAboveWater(p.x, p.z) + PlaneJumpHeight + 60 * GRandGen.RandomValue(), p.z));
        chute->SetTransform(transform);
        chute->Init(transform);
        GWorld->AddVehicle(chute);
        GWorld->GetGameState()->VarSet("gpcampchute", GameValueExt(static_cast<Object*>(chute)));
        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(men[k].GetLink())));
        Exec("gpcampman moveInDriver gpcampchute; unassignVehicle gpcampman");
    }
    LOG_INFO(Mission, "Campaign: {} men under parachutes over {:.0f}, {:.0f}", men.size(), at.x, at.z);
}

// The defenders by a helicopter that has just set down on them: shaken, their
// aim and their reactions the worse for it, till it wears off.
void UpdateShock()
{
    if (s_clock > s_shockUntil)
    {
        return;
    }
    for (const Spawned& s : s_spawned)
    {
        for (const auto& man : s.soldiers)
        {
            Person* person = s.unitId >= 0 && Alive(man) ? dyn_cast<Person>(man.GetLink()) : nullptr;
            if (person && person->Brain() && Distance(ToPos(person->Brain()->Position()), s_shockAt) < ShockReach)
            {
                UnderFire::Shake(person->Brain(), ShockLevel);
            }
        }
    }
}

// A helicopter's (or boat's) pilot free to go: its landing over and no one
// listed as getting in or out (the script's land "NONE" puts the pilot back
// into Stopping, and a man still listed held him there: the Black Hawks that
// sat on their LZ until they were removed, the owner 12-07).
void ReleasePilot(EntityAI* veh)
{
    Transport* t = dyn_cast<Transport>(veh);
    if (!t)
    {
        return;
    }
    t->HoldLanded(false);
    t->LandFinished();
    t->WhoIsGettingIn().Clear();
    t->WhoIsGettingOut().Clear();
    AIUnit* pilot = t->PilotUnit();
    if (pilot && (pilot->GetState() == AIUnit::Stopping || pilot->GetState() == AIUnit::Stopped))
    {
        pilot->SetState(AIUnit::Wait);
    }
}

// Brings each helicopter in, lands it, puts its soldiers out and sends it
// away. The team is on the ground (s_onGround) once its helicopter (or
// vehicles, UpdateConvoys) is empty.
void UpdateLifts()
{
    bool teamAboard = false;
    for (Lift& lift : s_lifts)
    {
        if (!lift.heli)
        {
            continue;
        }
        const std::string h = "gpcampheli" + std::to_string(lift.index);
        bool aboard = false;
        for (const auto& man : lift.cargo)
        {
            aboard = aboard || Aboard(man);
        }
        if (!lift.cargoGroup)
        {
            teamAboard = teamAboard || aboard;
        }
        if (lift.heli->IsDammageDestroyed())
        {
            continue;
        }
        const Pos at = ToPos(lift.heli->Position());
        // (the men out, freed of its cargo: below; a jump's: UpdateJumps)
        // hanging in the air on the way: order the pilot on directly
        if ((!lift.landing || lift.leaving) && std::fabs(EvalFloat("speed " + h)) < 10 && s_clock >= lift.nextNudge)
        {
            if (lift.leaving)
            {
                ReleasePilot(lift.heli.GetLink());
            }
            Exec("(driver " + h + ") doMove " + ScriptPos(lift.leaving ? lift.exit : lift.jump ? Away(lift.lz, lift.exit, 1500) : lift.lz));
            lift.nextNudge = s_clock + 8;
        }
        if (lift.jump && !lift.leaving)
        {
            continue;
        }
        if (!lift.landing && Distance(at, lift.lz) < 400)
        {
            if (!lift.boat)
            {
                Exec(h + " land \"" + lift.LandOrder() + "\"");
            }
            lift.landing = true;
            lift.landingAt = s_clock;
            lift.nextLandOrder = s_clock + 15;
        }
        if (lift.boat && lift.landing && !lift.unloaded)
        {
            // a boat: in to the beach, its men out once it is there or has
            // stopped short of it (grounded in the shallows), or after 90 s
            const float speed = std::fabs(EvalFloat("speed " + h));
            const float to = Distance(at, lift.lz);
            if (to < 40 || (to < 250 && speed < 3 && s_clock - lift.landingAt > 8) || s_clock - lift.landingAt > 90)
            {
                lift.unloaded = true;
                lift.unloadedAt = s_clock;
                lift.nextGetOut = s_clock;
                LOG_INFO(Mission, "Campaign: boat {} in, {:.0f} m from the beach", h, to);
            }
            else if (s_clock >= lift.nextLandOrder)
            {
                Exec("(driver " + h + ") doMove " + ScriptPos(lift.lz));
                lift.nextLandOrder = s_clock + 10;
            }
        }
        if (!lift.boat && lift.landing && !lift.unloaded)
        {
            const float height = EvalFloat("(getPos " + h + ") select 2");
            const float speed = std::fabs(EvalFloat("speed " + h));
            // (one that waits: down and its pilot done with the landing)
            const Transport* transport = dyn_cast<Transport>(lift.heli.GetLink());
            const AIUnit* pilot = transport ? transport->PilotUnit() : nullptr;
            if (height < 3 && speed < 8 && (!lift.hold || (pilot && pilot->GetState() == AIUnit::Stopped)))
            {
                lift.unloaded = true;
                lift.unloadedAt = s_clock;
                lift.nextGetOut = s_clock;
                LOG_INFO(Mission, "Campaign: {} down {:.0f} m from its LZ", h, Distance(at, lift.lz));
            }
            else if (s_clock - lift.landingAt > (lift.hold ? 90 : 60) && Distance(at, lift.lz) < 350)
            {
                // a minute hovering near its LZ without getting down (the
                // pilot found nowhere to land): set it on the ground there
                // (over the sea or no clearing near: the nearest dry ground to its LZ)
                Pos p = lift.hold ? lift.lz : Nearest(at, 80, LandingGround);
                p = LandingGround(p) ? p : Nearest(lift.lz, 300, StandingGround);
                Exec(h + " setPos " + ScriptPos(p));
                LOG_INFO(Mission, "Campaign: {} could not land; set down at {:.0f}, {:.0f}", h, p.x, p.z);
                lift.unloaded = true;
                lift.unloadedAt = s_clock;
                lift.nextGetOut = s_clock + 1;
            }
            else if (s_clock >= lift.nextLandOrder)
            {
                // the landing order again (another helicopter, or the ground,
                // may have put the pilot off)
                Exec(h + " land \"" + lift.LandOrder() + "\"");
                lift.nextLandOrder = s_clock + 15;
            }
        }
        if (lift.unloaded && !lift.hold && !lift.boat && !lift.jump && s_shockUntil < 0 && LandsHot(s_mission))
        {
            s_shockAt = at;
            s_shockUntil = s_clock + ShockFor;
            LOG_INFO(Mission, "Campaign: down {:.0f} m from the objective, its defenders shaken", Distance(at, s_mission.objective));
        }
        if (lift.unloaded)
        {
            if (const int released = ReleaseFromCargo(lift.cargo))
            {
                LOG_INFO(Mission, "Campaign: {}: {} out of the cargo state", h, released);
            }
        }
        if (lift.unloaded && !lift.leaving)
        {
            // once down: no one gets back in (an AI squad leader otherwise
            // orders his men back aboard the helicopter they were put in, and
            // it never gets to leave), and the squad gets its orders now
            if (!lift.ordered)
            {
                for (const auto& man : lift.cargo)
                {
                    if (man)
                    {
                        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                        Exec("unassignVehicle gpcampman; [gpcampman] allowGetIn false");
                    }
                }
                if (lift.cargoGroup && !lift.afterUnload.empty())
                {
                    Waypoints(lift.cargoGroup, lift.afterUnload);
                }
                lift.ordered = true;
            }
            // out, every few seconds until all are
            if (aboard && s_clock >= lift.nextGetOut)
            {
                for (const auto& man : lift.cargo)
                {
                    if (Aboard(man))
                    {
                        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                        // still in after 20 s on the ground: ejected
                        const char* action = s_clock - lift.unloadedAt > 20 ? "EJECT" : "GETOUT";
                        Exec("unassignVehicle gpcampman; gpcampman action [\"" + std::string(action) + "\", " + h +
                             "]");
                    }
                }
                lift.nextGetOut = s_clock + 4;
            }
            // gone once all are out (an AI squad: after 40 s at most)
            if (!lift.hold && (!aboard || (lift.cargoGroup && s_clock - lift.unloadedAt > 40)))
            {
                if (!lift.cargoGroup)
                {
                    // the team may use vehicles again
                    for (const auto& man : lift.cargo)
                    {
                        if (man)
                        {
                            GWorld->GetGameState()->VarSet("gpcampman",
                                                           GameValueExt(static_cast<Object*>(man.GetLink())));
                            Exec("[gpcampman] allowGetIn true");
                        }
                    }
                }
                ReleasePilot(lift.heli.GetLink());
                if (!lift.boat)
                {
                    Exec(h + " flyInHeight 60");
                }
                Waypoints(lift.crew, "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(lift.exit) +
                                         ", 0]; gpcampwp setWaypointType \"MOVE\"");
                if (!lift.boat && !lift.jump)
                {
                    // (its pad gone with it: the next helicopter would take it for its own)
                    Exec("deleteVehicle gpcamppad" + std::to_string(lift.index));
                }
                lift.leaving = true;
                lift.leftAt = s_clock;
                LOG_INFO(Mission, "Campaign: {} leaving{}", h, aboard ? " (someone still aboard)" : "");
            }
        }
        // gone: at its exit, after three minutes, or still sitting by its LZ
        // 75 s after it was sent off (a pilot that will not take off again)
        const bool stuck = lift.leaving && s_clock - lift.leftAt > 75 && Distance(at, lift.lz) < 300;
        if (lift.leaving && (Distance(at, lift.exit) < 400 || s_clock - lift.leftAt > 180 || stuck) &&
            (!aboard || lift.cargoGroup))
        {
            LOG_INFO(Mission, "Campaign: {} removed ({})", h, stuck ? "would not leave its LZ" : "gone");
            Exec("deleteVehicle (gunner " + h + "); deleteVehicle (driver " + h + "); deleteVehicle " + h);
            lift.heli = OLink<EntityAI>();
        }
    }
    if (!s_onGround && !teamAboard && !TeamInConvoy())
    {
        s_onGround = true;
        Equip(s_playerGroup, s_night);
        const bool jumped = !s_jumpers.empty() ||
                            std::any_of(s_lifts.begin(), s_lifts.end(), [](const Lift& l) { return l.jump && !l.cargoGroup; });
        if (jumped)
        {
            // (scattered: the others make for him)
            for (const auto& man : s_team)
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                Exec("unassignVehicle gpcampman; [gpcampman] allowGetIn true");
            }
            Waypoints(s_playerGroup, "{if (_x != leader gpcampgroup) then {_x doFollow (leader gpcampgroup)}} forEach units gpcampgroup");
        }
        Hint(s_mission.title + ": on the ground" + (jumped ? ", scattered: your men are making for you. " : ". ") + s_mission.brief);
        s_radioStartAt = s_clock + 3;
    }
}

// --- a vehicle with Bravo or Charlie -------------------------------------------

// The vehicle and its crew (driver, gunner, and the tanks' commander), going
// with its squad: kept a little behind the squad's leader, engaging what it
// sees.
struct SquadArmour
{
    OLink<EntityAI> vehicle;
    OLink<AIGroup> crew;
    std::string squad; // its squad's callsign
    std::string var;
    float nextOrder = 0;
    bool lost = false;
};
SquadArmour s_squadArmour;
void ReturnsFire(AIGroup* group, bool hold = false); // with the fire teams

// One of ours with its crew at `p`, the script's variable `var`, holding its fire.
bool CrewedVehicle(SquadVehicle v, Pos p, const std::string& var, EntityAI*& veh, AIGroup*& crew)
{
    Ref<Entity> made = NewNonAIVehicle(SquadVehicleClass(v), nullptr);
    veh = dyn_cast<EntityAI>(made.GetRef());
    crew = veh ? NewGroup(TWest, p) : nullptr;
    if (!veh || !crew || !GLandscape)
    {
        LOG_WARN(Mission, "Campaign: no {} to be made", SquadVehicleName(v));
        return false;
    }
    Matrix4 transform(MIdentity);
    transform.SetPosition(Vector3(p.x, GLandscape->SurfaceYAboveWater(p.x, p.z), p.z));
    veh->PlaceOnSurface(transform); // (on a slope: level with it, not half into it)
    veh->SetTransform(transform);
    veh->Init(transform);
    GWorld->AddVehicle(veh);
    GWorld->GetGameState()->VarSet(var.c_str(), GameValueExt(static_cast<Object*>(veh)));
    Exec(var + " setPos " + ScriptPos(p));
    const int crewmen = v == SquadVehicle::Jeep || v == SquadVehicle::M113 ? 2 : 3;
    const char* seats[] = {"moveInDriver", "moveInGunner", "moveInCommander"};
    for (int k = 0; k < crewmen; k++)
    {
        ::CreateUnit(crew, "SoldierWCrew", ToVector(p), "", 0.7f, k == 0 ? RankSergeant : RankPrivate);
    }
    std::string orders;
    for (int k = 0; k < crewmen; k++)
    {
        orders += "((units gpcampgroup) select " + std::to_string(k) + ") " + seats[k] + " " + var + "; ";
    }
    // (holding its fire, as its squad does, till they go in; it returns fire)
    orders += "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"GREEN\"";
    Waypoints(crew, orders);
    ReturnsFire(crew);
    return true;
}

void SpawnSquadVehicle(SquadVehicle v, Pos at, const std::string& squad)
{
    s_squadArmour = SquadArmour();
    s_squadArmour.var = "gpcampsqveh";
    EntityAI* veh = nullptr;
    AIGroup* crew = nullptr;
    if (!CrewedVehicle(v, Nearest({at.x - 20, at.z - 20}, 80, StandingGround), s_squadArmour.var, veh, crew))
    {
        return;
    }
    s_squadArmour.vehicle = veh;
    s_squadArmour.crew = crew;
    s_squadArmour.squad = squad;
    LOG_INFO(Mission, "Campaign: {} goes with {}", SquadVehicleName(v), squad);
}

// The vehicle along with its squad (40 m behind its leader, every 15 s); lost
// once destroyed or knocked out.
void UpdateSquadArmour()
{
    EntityAI* veh = s_squadArmour.vehicle;
    if (!veh || s_squadArmour.lost)
    {
        return;
    }
    if (veh->IsDammageDestroyed() || !veh->IsAbleToMove())
    {
        s_squadArmour.lost = true;
        Hint(s_squadArmour.squad + "'s vehicle is out of action.");
        LOG_INFO(Mission, "Campaign: the vehicle with {} lost", s_squadArmour.squad);
        return;
    }
    if (s_clock < s_squadArmour.nextOrder)
    {
        return;
    }
    s_squadArmour.nextOrder = s_clock + 15;
    for (const Squad& squad : s_squads)
    {
        AIGroup* g = squad.group;
        AIUnit* leader = g ? g->Leader() : nullptr;
        if (squad.name != s_squadArmour.squad || !leader || !leader->GetPerson())
        {
            continue;
        }
        const Pos at = ToPos(leader->Position());
        const Pos behind = Away(at, s_mission.objective, 40);
        if (Distance(ToPos(veh->Position()), behind) > 30)
        {
            Exec("(driver " + s_squadArmour.var + ") doMove " + ScriptPos(behind));
        }
    }
}

// --- teams that are vehicles (TeamPlan::vehicle) --------------------------------

bool Woods(Pos p);
Pos DeltaPosition(const MissionOffer& o, Pos suggested);

// Ground a tank can wait on: open, and not among the trees.
bool VehicleGround(Pos p)
{
    return StandingGround(p) && !Woods(p);
}

// The vehicle `team` is on this mission (SquadVehicle), -1: a team on foot.
int TeamVehicle(const MissionOffer& o, int team)
{
    const int v = TeamsPlannable(o) ? o.teamPlan[team].vehicle : -1;
    return v >= 0 && NoVehicleTeams(s_state, o).empty() && HaveVehicle(SquadVehicleClass(SquadVehicle(v))) ? v : -1;
}

// The team as its vehicle, from our side behind the insertion point to
// `position`; false: it could not be made.
bool SpawnVehicleTeam(int team, int kind, Pos position)
{
    const Pos at = Nearest(Away(GroundWayIn(s_mission), s_mission.objective, 120.f + 25 * team), 150, VehicleGround);
    EntityAI* veh = nullptr;
    AIGroup* crew = nullptr;
    const std::string name = team == DeltaTeam ? std::string(M2Callsign) : FireTeamCallsign(team);
    if (!CrewedVehicle(SquadVehicle(kind), at, "gpcampteamveh" + std::to_string(team), veh, crew))
    {
        return false;
    }
    Spawned men;
    men.unitId = team == DeltaTeam ? M2Group : -1;
    men.group = crew;
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = crew->UnitWithID(id); unit && unit->GetPerson())
        {
            men.soldiers.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    Squad squad;
    squad.index = team;
    squad.name = name;
    squad.group = crew;
    squad.soldiers = men.soldiers;
    squad.phase = SquadPhase::Flanking;
    squad.plan = s_mission.teamPlan[team];
    squad.vehicleKind = kind;
    squad.vehicle = veh;
    squad.position = Nearest(position, 150, VehicleGround);
    Waypoints(crew, "gpcampgroup setGroupId [\"" + name + "\", \"GroupColor0\"]");
    LOG_INFO(Mission, "Campaign: {} is {}, to {:.0f}, {:.0f} ({:.0f} m from the objective)", name,
             SquadVehicleName(SquadVehicle(kind)), squad.position.x, squad.position.z,
             Distance(squad.position, s_mission.objective));
    s_squads.push_back(std::move(squad));
    s_spawned.push_back(std::move(men));
    return true;
}

// Its machine gun on the area round suppressAt, in bursts (buildings and all);
// its gunner fires the rest at what he sees.
void UpdateVehicleFire(Squad& squad)
{
    EntityAI* veh = squad.vehicle;
    const float now = Glob.time.toFloat();
    if (!veh || squad.vehicleLost || squad.nextBurst[0] > now)
    {
        if (!veh || squad.vehicleLost || now >= squad.burstUntil[0])
        {
            return;
        }
    }
    else
    {
        squad.burstUntil[0] = now + 2.5f;
        squad.nextBurst[0] = now + 2.5f + squad.burstPause;
        const float a = 6.2831853f * GRandGen.RandomValue(), r = squad.suppressRadius * std::sqrt(GRandGen.RandomValue());
        squad.aim[0] = {squad.suppressAt.x + r * std::cos(a), squad.suppressAt.z + r * std::sin(a)};
        GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(veh)));
        Exec("gpcampveh doWatch [" + Num(squad.aim[0].x) + "," + Num(squad.aim[0].z) + "," +
             Num(1 + 3 * GRandGen.RandomValue()) + "]");
    }
    for (int i = 0; i < veh->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = veh->GetMagazineSlot(i);
        const WeaponModeType* mode = veh->GetWeaponMode(i);
        if (slot._weapon && slot._magazine && slot._magazine->_ammo > 0 && mode && mode->_ammo &&
            mode->_ammo->_simulation == AmmoShotBullet)
        {
            GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(veh)));
            Exec("gpcampveh fire \"" + std::string((const char*)slot._weapon->GetName()) + "\"");
            return;
        }
    }
}

// --- vehicles driving the team in ------------------------------------------------

const Site* NearestOwnedSite(Pos p, Side side, int except);
int CountAlive(const std::vector<OLink<EntityAI>>& list);
Pos SupportByFirePosition(Pos objective, Pos approach, int* viewOut);

constexpr float VehicleHearing = 500; // m: the enemy hears and sees vehicles closer than this
constexpr float ConvoyBack = 400;     // m back from the insertion point they set out from
constexpr float ConvoyFromSite = 1000; // m: a town of ours closer than this is where they set out

// The vehicles taking the team to its insertion point: driven by their own
// crews (the team does not command them), the team put out there; then gone
// back where they came from, or (the armour) on to support the assault.
struct Convoy
{
    Ride ride = Ride::Foot;
    std::vector<OLink<EntityAI>> vehicles;
    OLink<AIGroup> crew;
    std::vector<OLink<EntityAI>> cargo;
    Pos start, insertion;
    bool arrived = false, unloaded = false, leaving = false;
    float setOutAt = 0, arrivedAt = 0, nextGetOut = 0, leftAt = 0, nextNudge = 0, slowSince = -1;
    Pos support;            // the armour: where it supports the assault from
    bool supporting = false; // ... and it is on its way there
};
std::vector<Convoy> s_convoys;

std::string ConvoyName(size_t i)
{
    return "gpcampveh" + std::to_string(i);
}

// The team's size for its insertion: the roster's men out with the team.
int TeamMen()
{
    const int n = TeamCount(s_state);
    return n > 0 ? n : std::max(1, CountAlive(s_team));
}

// Where vehicles can drop the team: the insertion point, or up to 400 m
// further back from the objective, out of the enemy's hearing (the team walks
// the rest); false when there is no such place.
bool DismountPoint(const MissionOffer& offer, Pos& out)
{
    for (float back = 0; back <= 400; back += 50)
    {
        const Pos p = back > 0 ? Away(offer.insertion, offer.objective, back) : offer.insertion;
        bool heard = false;
        for (const Unit& u : s_state.units)
        {
            heard = heard || (u.side == Side::East && u.strength > 0 && Distance(u.pos, p) < VehicleHearing);
        }
        if (!heard && WoodsDistance(p, 80) >= 60 && DryLand(p))
        {
            out = p;
            return true;
        }
    }
    return false;
}

// What the insertion point is like for vehicles.
InsertionGround GroundFor(const MissionOffer& offer)
{
    InsertionGround g;
    Pos p = offer.insertion;
    g.open = WoodsDistance(p, 80) >= 60 && DryLand(p);
    g.outOfSight = DismountPoint(offer, p);
    // the way in from a few hundred metres back: no steep ground
    const Pos back = Away(p, offer.objective, ConvoyBack);
    for (int k = 0; k <= 6 && GLandscape; k++)
    {
        const Pos q{back.x + (p.x - back.x) * k / 6, back.z + (p.z - back.z) * k / 6};
        const GeographyInfo geo = GLandscape->GetGeography(int(q.x / LandGrid), int(q.z / LandGrid));
        g.flat = g.flat && geo.u.gradient <= 3 && geo.u.waterDepth == 0;
    }
    // enemy AA round the airfields and military bases he holds
    g.airDefence = false;
    for (const Site& s : s_state.sites)
    {
        if (s.owner == Side::East && (s.features & (FeatureAirfield | FeatureMilitaryBase)) &&
            (Distance(s.pos, offer.insertion) < 2000 || Distance(s.pos, offer.objective) < 2000))
        {
            g.airDefence = true;
        }
    }
    // ... and his anti-aircraft positions, reconned or not (the owner 12-29)
    for (const FieldPosition& f : s_state.positions)
    {
        g.airDefence = g.airDefence || (f.side == Side::East && f.kind == PositionKind::AirDefence &&
                                        (Distance(f.pos, offer.insertion) < 2000 || Distance(f.pos, offer.objective) < 2000));
    }
    return g;
}

InsertionPlan MissionInsertion(const MissionOffer& offer)
{
    return PlanInsertion(s_state, offer, TeamMen(), GroundFor(offer));
}

// A boat landing's men put aboard rubber boats (6 each) out on the open
// sea off the beach (s_mission.seaward), run in to the water's edge in front
// of the insertion point, `sideways` metres along the beach. False when no
// boat could be made.
bool SpawnBoats(const std::vector<OLink<EntityAI>>& men, AIGroup* group, float sideways)
{
    const Pos beach = s_mission.insertion;
    const float d = std::max(1.f, Distance(beach, s_mission.seaward));
    const Pos out{(s_mission.seaward.x - beach.x) / d, (s_mission.seaward.z - beach.z) / d};
    const Pos along{out.z, -out.x};
    bool made = false;
    for (size_t first = 0, boat = 0; first < men.size(); first += 6, boat++)
    {
        const float side = sideways + 25.f * boat;
        const Pos shore{beach.x + along.x * side, beach.z + along.z * side};
        // the water's edge off this stretch of beach, a few metres out
        Pos lz = shore;
        for (int m = 0; m <= 400 && DryLand(lz); m += 10)
        {
            lz = {shore.x + out.x * m, shore.z + out.z * m};
        }
        lz = {lz.x + out.x * 10, lz.z + out.z * 10};
        const Pos from{s_mission.seaward.x + along.x * side, s_mission.seaward.z + along.z * side};
        const std::vector<OLink<EntityAI>> aboard(men.begin() + first, men.begin() + std::min(men.size(), first + 6));
        // (an AI squad's orders once the first boat's men are out)
        made = SpawnLift(from, lz, from, aboard, group, "", BoatClass()) || made;
    }
    return made;
}

// The team put aboard the plan's vehicles where they set out (a town of ours
// within a kilometre, else a few hundred metres back from the insertion
// point, away from the objective), driven to the insertion point. False when
// they could not be made.
bool SpawnConvoy(const InsertionPlan& plan)
{
    const char* cls = RideClass(plan.ride);
    Pos drop = s_mission.insertion;
    // (where he said, if he chose the way in: heard or not)
    if (s_mission.insertBy != InsertBy::Vehicle)
    {
        DismountPoint(s_mission, drop);
    }
    Pos start = Away(drop, s_mission.objective, ConvoyBack);
    if (const Site* site = NearestOwnedSite(drop, Side::West, -1);
        site && Distance(site->pos, drop) < ConvoyFromSite &&
        Distance(site->pos, s_mission.objective) > Distance(drop, s_mission.objective))
    {
        start = site->pos;
    }
    // (on a road if there is one, clear of trees: set down in the woods by a hill it never got out of them)
    std::vector<Pos> taken; // (by the vehicles before it)
    const auto room = [&](Pos p)
    { return ClearOfObjects(p, 6) && std::all_of(taken.begin(), taken.end(), [&](Pos q) { return Distance(p, q) >= 12; }); };
    const auto road = [&](Pos p) { return StandingGround(p) && NearRoad(p, 0) && room(p); };
    const auto open = [&](Pos p) { return VehicleGround(p) && room(p); };
    const auto place = [&](Pos want, float reach)
    {
        for (const Pos p : {Nearest(want, reach, road), Nearest(want, reach, open)})
        {
            if (road(p) || open(p))
            {
                return p;
            }
        }
        return Nearest(want, reach, StandingGround);
    };
    start = place(start, 250);
    AIGroup* crew = NewGroup(TWest, start);
    if (!crew || !*cls)
    {
        return false;
    }
    Convoy convoy;
    convoy.ride = plan.ride;
    convoy.crew = crew;
    convoy.start = start;
    convoy.insertion = drop;
    convoy.setOutAt = s_clock;
    const size_t first = s_convoys.empty() ? 0 : 100 * s_convoys.size();
    // in a column, facing the insertion point, 15 m apart
    const float d = std::max(1.f, Distance(start, drop));
    const float dx = (drop.x - start.x) / d, dz = (drop.z - start.z) / d;
    const bool armour = RideStays(plan.ride);
    for (int k = 0; k < plan.vehicles; k++)
    {
        const Pos at = place({start.x - dx * 15 * k, start.z - dz * 15 * k}, 40);
        taken.push_back(at);
        const std::string v = ConvoyName(first + k);
        Ref<Entity> made = NewNonAIVehicle(cls, nullptr);
        EntityAI* veh = dyn_cast<EntityAI>(made.GetRef());
        if (!veh)
        {
            continue;
        }
        Matrix3 orient;
        orient.SetUpAndDirection(VUp, Vector3(dx, 0, dz));
        Matrix4 transform;
        transform.SetOrientation(orient);
        transform.SetPosition(Vector3(at.x, GLandscape ? GLandscape->SurfaceYAboveWater(at.x, at.z) : 0, at.z));
        veh->PlaceOnSurface(transform);
        veh->SetTransform(transform);
        veh->Init(transform);
        GWorld->AddVehicle(veh);
        GWorld->GetGameState()->VarSet(v.c_str(), GameValueExt(static_cast<Object*>(veh)));
        Exec(v + " setPos " + ScriptPos(at)); // (on the ground)
        convoy.vehicles.push_back(OLink<EntityAI>(veh));
        if (Transport* transport = dyn_cast<Transport>(veh))
        {
            transport->SetLightsOut(FlankRoute(s_mission)); // (round his flank in the dark)
        }
        // its crew: a driver, and the armour's gunner and commander
        const int crewmen = armour ? (plan.ride == Ride::M2A2 ? 3 : 2) : 1;
        const char* seats[] = {"moveInDriver", "moveInGunner", "moveInCommander"};
        for (int c = 0; c < crewmen; c++)
        {
            std::set<AIUnit*> before;
            for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
            {
                if (AIUnit* unit = crew->UnitWithID(id))
                {
                    before.insert(unit);
                }
            }
            ::CreateUnit(crew, "SoldierWCrew", ToVector(at), "", 0.6f, RankPrivate);
            for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
            {
                AIUnit* unit = crew->UnitWithID(id);
                if (unit && !before.count(unit) && unit->GetPerson())
                {
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(unit->GetPerson())));
                    Exec(std::string("gpcampman ") + seats[c] + " " + v);
                }
            }
        }
    }
    if (convoy.vehicles.empty())
    {
        return false;
    }
    // the team aboard, a vehicle filled before the next
    const int seats = RideSeats(plan.ride);
    int n = 0;
    for (const auto& man : s_team)
    {
        if (!Alive(man))
        {
            continue;
        }
        const size_t k = std::min(convoy.vehicles.size() - 1, size_t(n++ / seats));
        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
        Exec("gpcampman moveInCargo " + ConvoyName(first + k));
        convoy.cargo.push_back(man);
    }
    // the drivers: careful of nothing, holding fire (but the armour), on to
    // the insertion point in a column
    Waypoints(crew, std::string("gpcampgroup setBehaviour \"") + (armour ? "AWARE" : "CARELESS") +
                        "\"; gpcampgroup setCombatMode \"" + (armour ? "YELLOW" : "BLUE") +
                        "\"; gpcampgroup setFormation \"COLUMN\"; gpcampgroup setSpeedMode \"NORMAL\"; gpcampwp = "
                        "gpcampgroup addWaypoint [" +
                        ScriptPos(drop) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
    LOG_INFO(Mission, "Campaign: {} x{} from [{:.0f}, {:.0f}], {:.0f} m to the drop-off ({:.0f} m short of the "
                      "insertion point), {} men aboard",
             cls, convoy.vehicles.size(), start.x, start.z, Distance(start, drop), Distance(drop, s_mission.insertion),
             convoy.cargo.size());
    s_convoys.push_back(std::move(convoy));
    return true;
}

bool TeamInConvoy()
{
    if (std::any_of(s_jumpers.begin(), s_jumpers.end(), [](const OLink<EntityAI>& man) { return Aboard(man); }))
    {
        return true; // (under their parachutes)
    }
    for (const Convoy& c : s_convoys)
    {
        for (const auto& man : c.cargo)
        {
            if (Aboard(man))
            {
                return true;
            }
        }
    }
    return false;
}

// Drives each convoy in, puts the team out at the insertion point, and sends
// the vehicles away (the armour on to a support-by-fire position).
void UpdateConvoys()
{
    for (size_t ci = 0; ci < s_convoys.size(); ci++)
    {
        Convoy& c = s_convoys[ci];
        const size_t first = ci == 0 ? 0 : 100 * ci;
        EntityAI* lead = nullptr;
        for (const auto& v : c.vehicles)
        {
            if (v && !v->IsDammageDestroyed())
            {
                lead = v.GetLink();
                break;
            }
        }
        bool aboard = false;
        for (const auto& man : c.cargo)
        {
            aboard = aboard || Aboard(man);
        }
        if (!lead)
        {
            continue;
        }
        const Pos at = ToPos(lead->Position());
        const float speed = lead->Speed().Size();
        if (!c.arrived)
        {
            // there: close to the insertion point, or stopped near it a while
            // (the road ends; the column held up)
            const float to = Distance(at, c.insertion);
            c.slowSince = speed < 1.0f ? (c.slowSince < 0 ? s_clock : c.slowSince) : -1;
            const bool stalled = c.slowSince >= 0 && s_clock - c.slowSince > 12;
            if (to < 40 || (stalled && to < 250) || (stalled && s_clock - c.setOutAt > 240))
            {
                c.arrived = true;
                c.arrivedAt = s_clock;
                c.nextGetOut = s_clock + 1;
                for (const auto& v : c.vehicles)
                {
                    if (v && !v->IsDammageDestroyed())
                    {
                        GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(v.GetLink())));
                        Exec("doStop (driver gpcampveh)");
                    }
                }
                LOG_INFO(Mission, "Campaign: convoy {} at the insertion point ({:.0f} m off)", ci, to);
            }
            else if (stalled && s_clock >= c.nextNudge)
            {
                // a driver who will not go on: ordered there directly
                for (const auto& v : c.vehicles)
                {
                    if (v && !v->IsDammageDestroyed())
                    {
                        GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(v.GetLink())));
                        Exec("(driver gpcampveh) doMove " + ScriptPos(c.insertion));
                    }
                }
                c.nextNudge = s_clock + 10;
            }
            continue;
        }
        if (!c.unloaded)
        {
            // out, once stopped, every few seconds until all are
            if (speed < 1.5f && aboard && s_clock >= c.nextGetOut)
            {
                for (const auto& man : c.cargo)
                {
                    if (Aboard(man))
                    {
                        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                        Exec("unassignVehicle gpcampman; [gpcampman] allowGetIn false; gpcampman action [\"GETOUT\", "
                             "vehicle gpcampman]");
                    }
                }
                c.nextGetOut = s_clock + 4;
            }
            ReleaseFromCargo(c.cargo);
            if (!aboard)
            {
                c.unloaded = true;
                for (const auto& man : c.cargo)
                {
                    if (man)
                    {
                        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                        Exec("[gpcampman] allowGetIn true");
                    }
                }
                for (const auto& v : c.vehicles)
                {
                    if (v)
                    {
                        ReleasePilot(v.GetLink()); // (stopped to put them out: free to drive on)
                    }
                }
                // the armour on to support the assault; the rest back
                if (RideStays(c.ride))
                {
                    const Pos sbf = SupportByFirePosition(s_mission.objective, c.insertion, nullptr);
                    Waypoints(c.crew, "gpcampgroup setCombatMode \"YELLOW\"; gpcampwp = gpcampgroup addWaypoint [" +
                                          ScriptPos(sbf) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
                    LOG_INFO(Mission, "Campaign: convoy {} unloaded; on to support the assault from [{:.0f}, {:.0f}]",
                             ci, sbf.x, sbf.z);
                    c.support = sbf;
                    c.supporting = true;
                    c.nextNudge = s_clock + 5;
                }
                else
                {
                    Waypoints(c.crew, "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(c.start) +
                                          ", 0]; gpcampwp setWaypointType \"MOVE\"");
                    c.leaving = true;
                    c.leftAt = s_clock;
                    LOG_INFO(Mission, "Campaign: convoy {} unloaded; going back", ci);
                }
            }
            continue;
        }
        // a driver still standing where he put them out: ordered on directly
        if ((c.supporting || c.leaving) && s_clock >= c.nextNudge)
        {
            const Pos to = c.supporting ? c.support : c.start;
            c.nextNudge = s_clock + 10;
            bool there = true;
            for (const auto& v : c.vehicles)
            {
                if (!v || v->IsDammageDestroyed() || Distance(ToPos(v->Position()), to) < 40)
                {
                    continue;
                }
                there = false;
                if (v->Speed().Size() < 1)
                {
                    GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(v.GetLink())));
                    Exec("(driver gpcampveh) doMove " + ScriptPos(to));
                }
            }
            if (c.supporting && there)
            {
                c.supporting = false;
                LOG_INFO(Mission, "Campaign: convoy {} in place to support the assault", ci);
            }
        }
        // gone: back where it set out, after three minutes, or still by the
        // insertion point a minute after it was sent off
        if (c.leaving && (Distance(at, c.start) < 60 || s_clock - c.leftAt > 180 ||
                          (s_clock - c.leftAt > 60 && Distance(at, c.insertion) < 60)))
        {
            for (size_t k = 0; k < c.vehicles.size(); k++)
            {
                const std::string v = ConvoyName(first + k);
                if (c.vehicles[k])
                {
                    Exec("deleteVehicle driver " + v + "; deleteVehicle gunner " + v + "; deleteVehicle commander " +
                         v + "; deleteVehicle " + v);
                }
            }
            c.vehicles.clear();
            LOG_INFO(Mission, "Campaign: convoy {} removed", ci);
        }
    }
}

// --- the in-game map and the briefing --------------------------------------

// The in-game map shown round `p` (it opens where the template mission put
// the team otherwise, far from the mission).
void CenterMap(Pos p)
{
    auto* display = GWorld ? dynamic_cast<DisplayMap*>(GWorld->Map()) : nullptr;
    if (CStaticMapMain* map = display ? display->GetMap() : nullptr)
    {
        map->CStaticMap::Center(ToVector(p));
    }
}

std::string Html(const std::string& text)
{
    std::string out;
    for (const char c : text)
    {
        out += c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '&' ? "&amp;" : std::string(1, c);
    }
    return out;
}

// The mission's orders as its briefing (the map's notes, and its plan with
// the objectives), written into the template mission and read again.
void WriteBriefing()
{
    const Orders orders = OrdersFor(s_state, s_mission);
    std::ostringstream h;
    h << "<html>\n<head>\n<title>" << Html(s_mission.title) << "</title>\n</head>\n<body>\n";
    h << "<h2><a name=\"Main\"></a>" << Html(s_mission.title) << "</h2>\n<p>\n";
    const std::pair<const char*, const std::string*> paragraphs[] = {
        {"1. SITUATION. Enemy forces", &orders.enemy},     {"Friendly forces", &orders.friendly},
        {"2. MISSION", &orders.mission},                    {"3. EXECUTION. Commander's intent", &orders.intent},
        {"Concept of operations", &orders.execution},      {"4. SERVICE SUPPORT", &orders.support},
        {"5. COMMAND AND SIGNAL", &orders.command},
    };
    for (const auto& [head, body] : paragraphs)
    {
        h << head << "<br>\n" << Html(*body) << "<br><br>\n";
    }
    h << "</p>\n<hr>\n<h2><a name=\"plan\"></a></h2>\n<p>\n" << Html(s_mission.brief) << "\n</p>\n<hr>\n";
    for (size_t k = 0; k < orders.objectives.size(); k++)
    {
        h << "<p><a name=\"OBJ_" << k << "\"></a>" << Html(orders.objectives[k]) << "\n</p>\n<hr>\n";
    }
    h << "</body>\n</html>\n";

    const std::filesystem::path folder = std::filesystem::path((const char*)GetMissionDirectory());
    const std::filesystem::path file = folder / "briefing.html";
    {
        std::ofstream out(file, std::ios::binary);
        out << h.str();
    }
    // the rifle squad's call from the action menu (UpdateSquad offers it)
    std::ofstream(folder / "gpcampgo.sqs", std::ios::binary) << "gpcampgo = true\n";
    // the M2 team's call (open fire, cease fire) from the action menu
    std::ofstream(folder / "gpcampm2.sqs", std::ios::binary) << "gpcampm2call = true\n";
    // the recon report's form from the action menu
    std::ofstream(folder / "gpcampreport.sqs", std::ios::binary) << "gpcampreport = true\n";
    // the call for fire's form from the action menu
    std::ofstream(folder / "gpcampfire.sqs", std::ios::binary) << "gpcampfire = true\n";
    // Delta's mortar fire mission from the action menu
    std::ofstream(folder / "gpcampmortar.sqs", std::ios::binary) << "gpcampmortar = true\n";
    // the CAS request's form from the action menu
    std::ofstream(folder / "gpcampcas.sqs", std::ios::binary) << "gpcampcas = true\n";
    // a recon's call to withdraw to our lines, from the action menu
    std::ofstream(folder / "gpcampmedevac.sqs", std::ios::binary) << "gpcampmedevac = true\n";
    std::ofstream(folder / "gpcampwithdraw.sqs", std::ios::binary) << "gpcampwithdraw = true\n";
    // the call to fall back, from the action menu
    std::ofstream(folder / "gpcampfallback.sqs", std::ios::binary) << "gpcampfallback = true\n";
    // the end of a mission, done: the camera once round the objective at
    // 70 m and 25 m up, 16 s (long enough for the last radio calls) (gpcampox, gpcampoz), a fade to black and back in,
    // as the stock missions' outros do it (a script: the campaign's own
    // update does not run while a camera effect is on)
    std::ofstream(folder / "gpcampoutro.sqs", std::ios::binary)
        << "showCinemaBorder false\n"
           "_c = \"camera\" camCreate [gpcampox, gpcampoz - 70, 25]\n"
           "_c cameraEffect [\"internal\", \"back\"]\n"
           "_c camSetTarget [gpcampox, gpcampoz, 2]\n"
           "_c camSetFOV 0.7\n"
           "_c camCommit 0\n"
           "@camCommitted _c\n"
           "_a = 180\n"
           "#orbit\n"
           "_a = _a + 45\n"
           "?_a == 540: titleCut [\"\", \"BLACK OUT\", 2]\n"
           "_c camSetPos [gpcampox + 70 * (sin _a), gpcampoz + 70 * (cos _a), 25]\n"
           "_c camCommit 2\n"
           "@camCommitted _c\n"
           "?_a < 540: goto \"orbit\"\n"
           "player cameraEffect [\"terminate\", \"back\"]\n"
           "camDestroy _c\n"
           "titleCut [\"\", \"BLACK IN\", 1]\n"
           "gpcampoutrodone = true\n";
    if (auto* display = GWorld ? dynamic_cast<DisplayMap*>(GWorld->Map()) : nullptr)
    {
        display->ReloadBriefing();
    }
    LOG_INFO(Mission, "Campaign: briefing written to {}", file.string());
    // the map has it now; left on disk, the next start (a mission quit
    // halfway never gets to remove it) opens on the pre-mission screen
    std::error_code ec;
    std::filesystem::remove(file, ec);
}

// The mission's orders gone again: with a briefing.html in it, the template
// mission opens on the pre-mission screen, before a mission is even picked
// (and showed the last one's orders).
void RemoveBriefing()
{
    std::error_code ec;
    std::filesystem::remove(std::filesystem::path((const char*)GetMissionDirectory()) / "briefing.html", ec);
}

// An objective of the briefing's plan done or failed ("0" objStatus "DONE").
void ObjectiveStatus(int index, const char* status)
{
    Exec("\"" + std::to_string(index) + "\" objStatus \"" + status + "\"");
}

// A fire team's waiting position, and the flank it is on (+1 or -1).
struct Flank
{
    Pos at;
    bool woods = false;
    int side = 1;
};

// Intel puts an enemy unit (a living one, not the objective's garrison:
// further than 200 m from `objective`) within `radius` of `p`.
bool KnownEnemyNear(Pos p, Pos objective, float radius)
{
    for (const Intel& i : s_state.intel)
    {
        const Unit* u = s_state.FindUnit(i.unitId);
        if (u && u->side == Side::East && u->strength > 0 && Distance(i.pos, objective) > 200 &&
            Distance(i.pos, p) <= radius)
        {
            return true;
        }
    }
    return false;
}

// Binoculars for a group's leader; at night NVGs for every man in it.
// The point on the road from `a` to `b` nearest `p`.
Pos ClosestOnSegment(Pos a, Pos b, Pos p)
{
    const float dx = b.x - a.x, dz = b.z - a.z;
    const float length2 = dx * dx + dz * dz;
    const float t = length2 < 1 ? 0 : std::clamp(((p.x - a.x) * dx + (p.z - a.z) * dz) / length2, 0.f, 1.f);
    return {a.x + dx * t, a.z + dz * t};
}

// `spawned` walks `points` round and round at a walk (UpdateWalkers), on
// foot.
void Walk(const Spawned& spawned, std::vector<Pos> points)
{
    if (!spawned.group || points.empty())
    {
        return;
    }
    Walker w;
    w.group = spawned.group;
    w.soldiers = spawned.soldiers;
    w.points = std::move(points);
    // at a walk; where there has been fighting lately (the lines on alert
    // there), weapons up and watchful
    const bool wary = DefenceAlert(s_state, w.points.front(), s_mission.start);
    Waypoints(spawned.group, std::string("gpcampgroup setBehaviour \"") + (wary ? "AWARE" : "SAFE") +
                                 "\"; gpcampgroup setSpeedMode \"LIMITED\"; {[_x] allowGetIn false} forEach units "
                                 "gpcampgroup");
    s_walkers.push_back(std::move(w));
}

// Each man's own pace: a man sent with doMove leads a subgroup of his own,
// which keeps the default speed (a run, a sprint) whatever the group's.
void PaceOf(const std::vector<OLink<EntityAI>>& soldiers, SpeedMode speed)
{
    for (const auto& man : soldiers)
    {
        Person* person = man ? dyn_cast<Person>(man.GetLink()) : nullptr;
        AIUnit* unit = person ? person->Brain() : nullptr;
        if (AISubgroup* subgroup = unit ? unit->GetSubgroup() : nullptr)
        {
            subgroup->SetSpeedMode(speed);
        }
    }
}

// `count` points round `centre`, `radius` out.
std::vector<Pos> Circle(Pos centre, float radius, int count)
{
    std::vector<Pos> points;
    for (int k = 0; k < count; k++)
    {
        const float a = k * 6.2831853f / count;
        points.push_back(Nearest({centre.x + radius * std::sin(a), centre.z + radius * std::cos(a)}, 40, StandingGround));
    }
    return points;
}

bool HasWeapon(const EntityAI* ai, const char* name)
{
    for (int i = 0; i < ai->NWeaponSystems(); i++)
    {
        if (ai->GetWeaponSystem(i) && stricmp(ai->GetWeaponSystem(i)->GetName(), name) == 0)
        {
            return true;
        }
    }
    return false;
}

// Gives `name` to `ai` if he has none; false when it would not go on him.
bool GiveWeapon(EntityAI* ai, const char* name)
{
    if (HasWeapon(ai, name))
    {
        return true;
    }
    // into its own slot; when that is taken (a mod's kit), past the slots
    return ai->AddWeapon(name) >= 0 || ai->AddWeapon(name, true) >= 0;
}

// His men with goggles of their own besides the leaders (the owner 12-30): the
// Spetsnaz; vehicle crews and pilots have theirs from their class.
bool HasGoggles(const EntityAI* man)
{
    std::string name = (const char*)man->GetType()->GetName();
    std::transform(name.begin(), name.end(), name.begin(), [](char c) { return char(std::tolower(c)); });
    return name.find("saboteur") != std::string::npos || name.find("spets") != std::string::npos ||
           name.find("crew") != std::string::npos || name.find("pilot") != std::string::npos;
}

// What a leader of ours looks through (the owner 12-30): the special forces' SOFLAM,
// the MELIOS once it is bought, else binoculars. (A mod made before them: binoculars.)
const char* LeaderGlass(bool player)
{
    auto have = [](const char* name) { return (Pars >> "CfgWeapons").FindEntry(name) != nullptr; };
    if (player && s_mission.special == SpecialForces && have("GR_SOFLAM"))
    {
        return "GR_SOFLAM";
    }
    return s_mission.special == SpecialNone && Unlocked(s_state, "melios") && have("GR_MELIOS") ? "GR_MELIOS" : "Binocular";
}

// Binoculars for a group's leader; at night NVGs for every man in it (the
// Russians: only its leader, and those of HasGoggles). Done on the soldiers directly (the script version never took), and again once
// the team is on the ground in case anything (the gear screen) reset them.
void Equip(AIGroup* group, bool night)
{
    AIUnit* leader = group ? group->Leader() : nullptr;
    if (!leader)
    {
        return;
    }
    int binoculars = 0, nvgs = 0, failed = 0;
    const bool his = group->GetCenter() && group->GetCenter()->GetSide() == TEast;
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        AIUnit* unit = group->UnitWithID(id);
        EntityAI* ai = unit ? unit->GetPerson() : nullptr;
        if (!ai)
        {
            continue;
        }
        if (unit == leader)
        {
            const char* glass = his ? "Binocular" : LeaderGlass(group == s_playerGroup);
            for (const char* other : {"Binocular", "GR_MELIOS", "GR_SOFLAM"})
            {
                // (one of them only)
                if (stricmp(other, glass) != 0 && HasWeapon(ai, other))
                {
                    ai->RemoveWeapon(other);
                }
            }
            GiveWeapon(ai, glass) ? binoculars++ : failed++;
        }
        if (night && (!his || unit == leader || HasGoggles(ai)))
        {
            GiveWeapon(ai, "NVGoggles") ? nvgs++ : failed++;
        }
    }
    LOG_INFO(Mission, "Campaign: equipped {} ({} binoculars, {} NVGs{})", (const char*)group->GetName(), binoculars,
             nvgs, failed ? ", " + std::to_string(failed) + " would not fit" : std::string());
    // the briefing (it closes after the campaign has built the mission)
    // must not put its own loadouts back over these
    WeaponSelect::LoadoutsChanged();
}

// --- the East's defences -----------------------------------------------------

bool Woods(Pos p)
{
    if (!GLandscape)
    {
        return false;
    }
    const GeographyInfo g = GLandscape->GetGeography(int(p.x / LandGrid), int(p.z / LandGrid));
    return g.u.forestInner || g.u.forestOuter;
}

// The edge of the woods nearest `want` (within 250 m): a woods square next to
// open ground, and the way out of the woods there (degrees). None found: `want`
// itself, facing away from `town`.
struct Treeline
{
    Pos edge;
    float facing = 0;
    bool woods = false;
};
Treeline TreelineNear(Pos want, Pos town)
{
    Treeline best{want, std::atan2(want.x - town.x, want.z - town.z) * 57.29578f, false};
    float bestD = 1e9f;
    const float grid = LandGrid;
    for (float dz = -250; dz <= 250; dz += grid)
    {
        for (float dx = -250; dx <= 250; dx += grid)
        {
            const Pos p{(std::floor((want.x + dx) / grid) + 0.5f) * grid, (std::floor((want.z + dz) / grid) + 0.5f) * grid};
            const float d = Distance(p, want);
            if (d > 250 || d >= bestD || !Woods(p))
            {
                continue;
            }
            // open ground next to it: the way out (towards the town's side
            // first, where the line looks out)
            const Pos out[] = {{p.x + grid, p.z}, {p.x - grid, p.z}, {p.x, p.z + grid}, {p.x, p.z - grid}};
            const Pos* open = nullptr;
            for (const Pos& o : out)
            {
                if (!Woods(o) && (!open || Distance(o, town) < Distance(*open, town)))
                {
                    open = &o;
                }
            }
            if (!open)
            {
                continue;
            }
            // the line itself just inside the trees, on standing ground
            const Pos edge{p.x + (open->x - p.x) * 0.35f, p.z + (open->z - p.z) * 0.35f};
            if (!StandingGround(edge))
            {
                continue;
            }
            best = {edge, std::atan2(open->x - p.x, open->z - p.z) * 57.29578f, true};
            bestD = d;
        }
    }
    return best;
}

// Where the task force's base of operations stands by the landing's site
// (the owner 12-07: hidden at the edge of the woods near it, on level ground, not
// on the hill: the beachhead's Chinooks set down on a slope and blew up):
// a level, open 50 m square beside woods, the nearest to the site within
// 800 m, its treeline `edge` (the camp's tents and sandbags) looking out
// over `open` (where the helicopters set down, the vehicles park). With no
// such square: the site's own treeline, open ground as it is.
struct BaseCamp
{
    Treeline line;
    Pos open;
};
BaseCamp BaseCampAt(Pos site)
{
    BaseCamp best{TreelineNear(site, site), site};
    if (!GLandscape)
    {
        return best;
    }
    const float grid = LandGrid;
    auto level = [&](Pos p)
    {
        if (!DryLand(p) || Woods(p))
        {
            return false;
        }
        const GeographyInfo g = GLandscape->GetGeography(int(p.x / grid), int(p.z / grid));
        return g.u.gradient <= 2 && g.u.howManyObjects == 0;
    };
    float bestD = 1e9f;
    for (float dz = -800; dz <= 800; dz += grid)
    {
        for (float dx = -800; dx <= 800; dx += grid)
        {
            const Pos p{(std::floor((site.x + dx) / grid) + 0.5f) * grid, (std::floor((site.z + dz) / grid) + 0.5f) * grid};
            const float d = Distance(p, site);
            if (d > 800 || d >= bestD || !level(p))
            {
                continue;
            }
            // the square and its neighbours round it level and open (room
            // for the camp and two Chinooks), woods on one side
            int open = 0;
            const Pos* trees = nullptr;
            const Pos around[] = {{p.x + grid, p.z}, {p.x - grid, p.z}, {p.x, p.z + grid}, {p.x, p.z - grid}};
            for (const Pos& o : around)
            {
                open += level(o);
                trees = !trees && Woods(o) ? &o : trees;
            }
            if (!trees || open < 2)
            {
                continue;
            }
            const Pos edge{trees->x + (p.x - trees->x) * 0.35f, trees->z + (p.z - trees->z) * 0.35f};
            if (!StandingGround(edge))
            {
                continue;
            }
            best = {{edge, std::atan2(p.x - trees->x, p.z - trees->z) * 57.29578f, true}, p};
            bestD = d;
        }
    }
    return best;
}

// A defence line in the treeline: sandbags at the edge of the woods, its men
// prone behind them looking out, a tent (an A-tent) and a fire deeper in
// (lit when it is not on alert), and a pair walking the edge.
void SpawnDefenceLine(const Unit& u, int& budget)
{
    const Site* town = s_state.FindSite(u.guards);
    const Pos townPos = town ? town->pos : s_mission.objective;
    const Treeline line = TreelineNear(u.pos, townPos);
    const float a = line.facing / 57.29578f;
    const Pos ahead{std::sin(a), std::cos(a)}, right{std::cos(a), -std::sin(a)};
    auto at = [&](float r, float f) { return Pos{line.edge.x + right.x * r + ahead.x * f, line.edge.z + right.z * r + ahead.z * f}; };
    SpawnProp("Fortress2", at(0, 1.5f), line.facing);
    SpawnProp("Fence", at(-5, 1), line.facing);
    SpawnProp("Fence", at(5, 1), line.facing + 90);
    // deeper in: the tent and the fire
    const Pos tent = at(4, -30), fire = at(-2, -25);
    if (StandingGround(tent))
    {
        SpawnProp("ACamp", tent, line.facing + 180);
    }
    const bool lit = !DefenceAlert(s_state, u.pos, s_mission.start);
    if (DryLand(fire))
    {
        Exec("gpcampfire = \"Fire\" createVehicle " + ScriptPos(fire) + "; gpcampfire setPos " + ScriptPos(fire) +
             "; gpcampfire inflame " + (lit ? "true" : "false"));
    }

    int n = std::min({u.strength, MaxGroupSize, budget});
    budget -= n;
    const int walkers = n >= 4 ? 2 : 0;
    Spawned post = SpawnGroup(TEast, u.id, n - walkers, line.edge, 4, 0.5f);
    Waypoints(post.group, std::string("gpcampgroup setBehaviour \"") + (lit ? "SAFE" : "AWARE") +
                              "\"; gpcampgroup setFormDir " + Num(line.facing) +
                              "; {_x setUnitPos \"DOWN\"; _x stop true} forEach units gpcampgroup");
    if (!post.soldiers.empty() && post.soldiers[0])
    {
        GiveWeapon(post.soldiers[0].GetLink(), "Binocular");
    }
    s_spawned.push_back(std::move(post));
    if (walkers > 0)
    {
        Spawned pair = SpawnGroup(TEast, u.id, walkers, at(30, -3), 3, 0.5f);
        Walk(pair, {at(-60, -3), at(60, -3)});
        s_spawned.push_back(std::move(pair));
    }
    LOG_INFO(Mission, "Campaign: a defence line of {} {} m from {} ({}, fire {})", n,
             int(Distance(line.edge, townPos)), town ? town->name : "the objective",
             line.woods ? "in the treeline" : "no woods: in the open", lit ? "lit" : "out");
}

// A town on guard (posture 1 and up): sandbagged strongpoints at its edge
// facing the way in, two men in each, the first with an emplaced machine gun.
// Returns the men they took.
int BuildStrongpoints(const Unit& garrison, int count, int men)
{
    const float toward = std::atan2(s_mission.insertion.x - s_mission.objective.x,
                                    s_mission.insertion.z - s_mission.objective.z);
    int used = 0;
    for (int k = 0; k < count && used + 2 <= men; k++)
    {
        const float a = toward + (k - (count - 1) * 0.5f) * 0.55f;
        const Pos want{s_mission.objective.x + 100 * std::sin(a), s_mission.objective.z + 100 * std::cos(a)};
        const Pos p = Nearest(want, 40, StandingGround);
        if (!StandingGround(p) || !ClearOfObjects(p, 3))
        {
            continue;
        }
        const float facing = a * 57.29578f;
        SpawnProp("Fortress2", {p.x + std::sin(a) * 1.5f, p.z + std::cos(a) * 1.5f}, facing);
        Spawned pair = SpawnGroup(TEast, garrison.id, 2, {p.x - std::sin(a) * 1.5f, p.z - std::cos(a) * 1.5f}, 2, 0.5f);
        pair.atObjective = true; // (defenders of the town)
        Waypoints(pair.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setFormDir " + Num(facing) +
                                  "; {_x stop true} forEach units gpcampgroup");
        if ((k == 0 || s_adapt.heavyGuns) && !pair.soldiers.empty() && pair.soldiers[0])
        {
            // the gun beside the sandbags, the first man on it: the NSV (the mod's
            // GR_NSV), and as the war goes on more and more often the AGS-17
            // grenade launcher (GR_AGS17: from the third turn, at most three
            // nests in four), the same for the same garrison and turn
            const float agsChance = std::clamp((s_state.turn - 2) * 0.15f, 0.0f, 0.75f);
            const uint32_t roll = (static_cast<uint32_t>(garrison.id) * 2654435761u) ^
                                  (static_cast<uint32_t>(s_state.turn) * 40503u);
            const char* gunClass = (roll % 1000) / 1000.0f < agsChance ? "GR_AGS17" : "GR_NSV";
            const Pos mg{p.x + std::cos(a) * 3, p.z - std::sin(a) * 3};
            if (DryLand(mg))
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(pair.soldiers[0].GetLink())));
                Exec(std::string("gpcampmg = \"") + gunClass + "\" createVehicle " + ScriptPos(mg) + "; gpcampmg setPos " +
                     ScriptPos(mg) + "; gpcampmg setDir " + Num(facing) + "; gpcampman moveInGunner gpcampmg");
            }
        }
        s_spawned.push_back(std::move(pair));
        used += 2;
    }
    return used;
}

// --- our own presence ----------------------------------------------------------

// What the task force has round the mission, where it falls in the mission
// area (or near it): the main base as a camp in the treeline (sandbags, tents,
// a fire, its guard and a pair walking round it), a sniper pair on the hill
// nearest it watching towards the enemy, and a patrol in each town of ours.
// Their losses cost manpower like any other.
void SpawnOurPresence()
{
    const float reach = s_mission.boundary + 300;
    auto inArea = [&](Pos p) { return Distance(p, s_mission.centre) <= reach; };
    const Site* base = nullptr;
    for (const Site& site : s_state.sites)
    {
        // the main base: the landing's site
        if (site.owner == Side::West &&
            std::find(s_state.landingSites.begin(), s_state.landingSites.end(), site.id) != s_state.landingSites.end())
        {
            base = &site;
            break;
        }
    }
    const Site* enemy = nullptr; // the enemy-held site nearest the base
    for (const Site& site : s_state.sites)
    {
        if (base && site.owner == Side::East &&
            (!enemy || Distance(site.pos, base->pos) < Distance(enemy->pos, base->pos)))
        {
            enemy = &site;
        }
    }
    if (base && inArea(base->pos) && base->id != s_mission.siteId)
    {
        // (hidden at the edge of the woods near the site, on level ground)
        const Treeline camp = BaseCampAt(base->pos).line;
        // looking out of the woods towards the enemy
        const float a = camp.facing / 57.29578f;
        const Pos ahead{std::sin(a), std::cos(a)}, right{std::cos(a), -std::sin(a)};
        auto at = [&](float r, float f) { return Pos{camp.edge.x + right.x * r + ahead.x * f, camp.edge.z + right.z * r + ahead.z * f}; };
        SpawnProp("Fortress2", at(-8, 1.5f), camp.facing);
        SpawnProp("Fortress2", at(8, 1.5f), camp.facing);
        for (const Pos& t : {at(-10, -25), at(10, -25)})
        {
            if (StandingGround(t))
            {
                SpawnProp("Camp", t, camp.facing + 180);
            }
        }
        if (StandingGround(at(0, -35)))
        {
            SpawnProp("ACamp", at(0, -35), camp.facing + 180);
        }
        const Pos fire = at(0, -22);
        if (DryLand(fire))
        {
            Exec("gpcampfire = \"Fire\" createVehicle " + ScriptPos(fire) + "; gpcampfire setPos " + ScriptPos(fire) +
                 "; gpcampfire inflame " + (s_night ? "false" : "true"));
        }
        Spawned guard = SpawnGroup(TWest, OurGarrison, 4, at(0, -1), 6, 0.5f);
        Waypoints(guard.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setFormDir " + Num(camp.facing) +
                                   "; {_x setUnitPos \"DOWN\"; _x stop true} forEach units gpcampgroup");
        s_spawned.push_back(std::move(guard));
        Spawned round = SpawnGroup(TWest, OurGarrison, 2, at(30, -10), 3, 0.5f, 1);
        Walk(round, Circle(at(0, -15), 90, 6));
        ReturnsFire(round.group, true);
        s_spawned.push_back(std::move(round));
        LOG_INFO(Mission, "Campaign: our base camp at {} in the treeline{}", base->name, camp.woods ? "" : " (no woods: open)");

        // the sniper pair: the nearest hill within 2 km
        const Site* hill = nullptr;
        for (const Site& h : s_state.sites)
        {
            if (h.kind == SiteKind::Hill && h.owner != Side::East && Distance(h.pos, base->pos) <= 2000 &&
                (!hill || Distance(h.pos, base->pos) < Distance(hill->pos, base->pos)))
            {
                hill = &h;
            }
        }
        if (hill && inArea(hill->pos))
        {
            const Pos spot = Nearest(hill->pos, 60, StandingGround);
            const Pos watch = enemy ? enemy->pos : s_mission.objective;
            const float facing = std::atan2(watch.x - spot.x, watch.z - spot.z) * 57.29578f;
            Spawned snipers = SpawnGroup(TWest, OurGarrison, 2, spot, 3, 0.7f, 0, "SoldierWSniper");
            Waypoints(snipers.group, "gpcampgroup setBehaviour \"STEALTH\"; gpcampgroup setCombatMode \"GREEN\"; "
                                     "gpcampgroup setFormDir " +
                                         Num(facing) + "; {_x setUnitPos \"DOWN\"; _x stop true} forEach units gpcampgroup");
            if (!snipers.soldiers.empty() && snipers.soldiers.back())
            {
                GiveWeapon(snipers.soldiers.back().GetLink(), "Binocular");
            }
            ReturnsFire(snipers.group, true);
            s_spawned.push_back(std::move(snipers));
            LOG_INFO(Mission, "Campaign: our sniper pair on {}", hill->name);
        }
    }
    // a patrol in each town of ours in the area
    int patrols = 0;
    for (const Site& site : s_state.sites)
    {
        if (site.owner != Side::West || site.kind == SiteKind::Hill || (base && site.id == base->id) ||
            site.id == s_mission.siteId || !inArea(site.pos) || patrols >= 3)
        {
            continue;
        }
        Spawned patrol = SpawnGroup(TWest, OurGarrison, 4, Away(site.pos, s_mission.objective, 60), 5, 0.5f);
        Walk(patrol, Circle(site.pos, 120, 6));
        ReturnsFire(patrol.group, true);
        s_spawned.push_back(std::move(patrol));
        patrols++;
        // a town of ours on its supply road: an ammo crate in it, with
        // launchers (the owner 12-07), on open ground clear of the houses
        if (Supplied(s_state, site.id))
        {
            Pos box = Nearest(Away(site.pos, s_mission.objective, 25), 60, StandingGround);
            for (int tries = 0; tries < 8 && !(StandingGround(box) && ClearOfObjects(box, 3)); tries++)
            {
                box = Nearest(Away(site.pos, s_mission.objective, 25.f + 10.f * tries), 60, StandingGround);
            }
            if (StandingGround(box) && ClearOfObjects(box, 3))
            {
                Exec("gpcampbox = \"ReammoBoxWest\" createVehicle " + ScriptPos(box) + "; gpcampbox setPos " + ScriptPos(box) +
                     "; gpcampbox addWeaponCargo [\"GR_AT4\", 3]; gpcampbox addWeaponCargo [\"LAWLauncher\", 4]; "
                     "gpcampbox addMagazineCargo [\"LAWLauncher\", 8]");
                LOG_INFO(Mission, "Campaign: an ammo crate with launchers in {} (supplied)", site.name);
            }
        }
    }
}

// --- the field positions (PositionPlan.hpp) ------------------------------------

int CountAlive(const std::vector<OLink<EntityAI>>& list);

// The island as the placing sees it.
class IslandGround : public Ground
{
  public:
    float Height(Pos p) const override { return GLandscape ? GLandscape->SurfaceYAboveWater(p.x, p.z) : 0; }
    bool Dry(Pos p) const override { return DryLand(p); }
    bool Woods(Pos p) const override
    {
        const GeographyInfo g = At(p);
        return g.u.forestInner || g.u.forestOuter;
    }
    bool Road(Pos p) const override
    {
        const GeographyInfo g = At(p);
        return g.u.road || g.u.track;
    }
    bool MainRoad(Pos p) const override { return At(p).u.road; }
    // (a forest's blocks are one object a square: their trees do not count,
    // the example positions stand among them too)
    bool Clear(Pos p, float radius) const override
    {
        const float grid = LandGrid, reach = radius + 25;
        const int range = LandRange;
        for (int cz = std::max(0, int((p.z - reach) / grid)); cz <= std::min(range - 1, int((p.z + reach) / grid)); cz++)
        {
            for (int cx = std::max(0, int((p.x - reach) / grid)); cx <= std::min(range - 1, int((p.x + reach) / grid)); cx++)
            {
                const ObjectList& list = GLandscape->GetObjects(cz, cx);
                for (int o = 0; o < list.Size(); o++)
                {
                    const Object* obj = list[o];
                    if (!obj || obj->GetType() != Primary || !obj->GetShape() ||
                        stricmp((const char*)obj->GetShape()->GetPropertyClass(), "forest") == 0)
                    {
                        continue;
                    }
                    const float size = obj->GetDestructType() == DestructTree ? 0.7f : 0.7f * obj->GetRadius();
                    if (Distance(ToPos(obj->Position()), p) < radius + size)
                    {
                        return false;
                    }
                }
            }
        }
        return true;
    }
    float Size() const override { return float(LandSize); }

  private:
    static GeographyInfo At(Pos p)
    {
        const int range = LandRange;
        return GLandscape->GetGeography(std::clamp(int(p.x / LandGrid), 0, range - 1), std::clamp(int(p.z / LandGrid), 0, range - 1));
    }
};

// How far out the pair walking round an objective goes: on the landing, close in
// (further out it walked through the woods the fire teams came by; the owner 12-14).
float SentryRound()
{
    return s_mission.landing ? 90.f : 150.f;
}

// The enemy a fire team waiting near `objective` must be out of sight of: every man
// of his within 1.5 km of it as he stands, and the rounds the objective's sentries
// walk (SpawnObjectiveGarrison).
std::vector<Pos> EnemyRound(Pos objective)
{
    std::vector<Pos> enemy = Circle(objective, SentryRound(), 8);
    for (const Spawned& s : s_spawned)
    {
        AIGroup* group = s.group;
        if (!group || !group->GetCenter() || group->GetCenter()->GetSide() != TEast)
        {
            continue;
        }
        for (const auto& man : s.soldiers)
        {
            const Pos at = Alive(man) ? ToPos(man->Position()) : objective;
            if (Distance(at, objective) < 1500 &&
                std::none_of(enemy.begin(), enemy.end(), [&](Pos q) { return Distance(q, at) < 15; }))
            {
                enemy.push_back(at);
            }
        }
    }
    return enemy;
}

// Where a fire team waits to go in (FindStepOff), and nowhere intel puts one of his
// within StepOffClear of; none at all: out on the flank StepOffSeen off.
Flank FlankPosition(Pos objective, Pos approach, int side = 0, const std::vector<Pos>& taken = {})
{
    std::vector<Pos> enemy = EnemyRound(objective);
    for (const Intel& i : s_state.intel)
    {
        const Unit* u = s_state.FindUnit(i.unitId);
        if (u && u->side == Side::East && u->strength > 0 && Distance(i.pos, objective) > 200 && Distance(i.pos, objective) < 1200)
        {
            enemy.push_back(i.pos);
        }
    }
    if (const auto spot = FindStepOff(IslandGround(), objective, approach, side, taken, enemy))
    {
        LOG_INFO(Mission, "Campaign: a step-off point in sight of {} of {} of theirs", spot->seenBy, enemy.size());
        return {spot->at, spot->woods, spot->side};
    }
    const int s = side == 0 ? 1 : side;
    const float a = std::atan2(approach.x - objective.x, approach.z - objective.z) + s * 1.5707963f;
    return {Nearest({objective.x + StepOffSeen * std::sin(a), objective.z + StepOffSeen * std::cos(a)}, 150, StandingGround), false, s};
}

// Where a fire team waits to go in: where the player has it wait, if that
// still does, else the game's choice.
Flank TeamFlank(const MissionOffer& o, int team, int side, const std::vector<Pos>& taken)
{
    if (team < 2 && TeamsPlannable(o) && o.teamPlan[team].placed &&
        TeamPlaceProblem(s_state, o, team, o.teamPlan[team].at).empty())
    {
        const Pos at = o.teamPlan[team].at;
        const float cross = (o.insertion.z - o.objective.z) * (at.x - o.objective.x) -
                            (o.insertion.x - o.objective.x) * (at.z - o.objective.z);
        return {at, Woods(at), cross >= 0 ? 1 : -1};
    }
    return FlankPosition(o.objective, o.insertion, side, taken);
}

// The turn's positions, once a turn; the lines for the log.
std::vector<std::string> TurnPositions()
{
    if (!GLandscape)
    {
        return {};
    }
    const std::vector<std::string> lines = PositionTurn(s_state, IslandGround());
    const std::string stamp = ClockText(s_state, s_state.minutes);
    for (const std::string& line : lines)
    {
        s_state.log.push_back(stamp + ": " + line);
    }
    for (const FieldPosition& p : s_state.positions)
    {
        LOG_INFO(Mission, "Campaign: position {}: {} {} at {:.0f}, {:.0f}, {} men, since turn {}{}", p.id,
                 p.side == Side::West ? "our" : "the enemy's", PositionName(p.kind), p.pos.x, p.pos.z, p.strength, p.sinceTurn,
                 p.known ? ", known" : "");
    }
    return lines;
}

// One of the game's bushes. It is there for the mission only (the landscape
// drops what is not its own when the next one starts), and it hides what is
// behind it from the AI, as the map's own do.
void SpawnBush(Pos p, float degrees, int which)
{
    Ref<LODShapeWithShadow> shape = Shapes.New(BushModel(which), false, true);
    if (!shape || shape->NLevels() <= 0 || !DryLand(p))
    {
        return;
    }
    Ref<Object> bush = new ObjectPlain(shape, -1);
    bush->SetType(TypeVehicle);
    const float a = degrees / 57.29578f;
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(a), 0, std::cos(a)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(p.x, GLandscape->SurfaceY(p.x, p.z), p.z) + orient * shape->BoundingCenter());
    bush->SetTransform(transform);
    GLandscape->AddObject(bush);
}

bool IdentifiedBy(AIGroup* group, EntityAI* ai);

// A man of a position where he is to be: sitting, talking, or at his post
// looking out.
void SettleCampMan(CampMan& m)
{
    m.walkingTill = 0;
    if (!Alive(m.man))
    {
        return;
    }
    const float a = m.place.dir / 57.29578f;
    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(m.man.GetLink())));
    Exec("gpcampman setDir " + Num(m.place.dir) + "; gpcampman stop true; " +
         (m.rest == 1   ? std::string("gpcampman switchMove \"EffectStandSitDown\"")
          : m.rest == 2 ? std::string("gpcampman switchMove \"EffectStandTalk\"")
                        : "gpcampman doWatch " +
                              ScriptPos({m.place.at.x + 200 * std::sin(a), m.place.at.z + 200 * std::cos(a)})));
}

// ... on his feet, and off to it.
void SendCampMan(CampMan& m, bool up, SpeedMode speed)
{
    if (!Alive(m.man))
    {
        return;
    }
    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(m.man.GetLink())));
    Exec(std::string(up ? "gpcampman switchMove \"\"; " : "") + "gpcampman stop false; gpcampman doMove " +
         ScriptPos(m.place.at));
    PaceOf({m.man}, speed);
    m.walkingTill = s_clock + 90;
}

// Lying where they are, each man watching his part of an arc of `spread`
// degrees either side of `facing`.
void WatchArcs(AIGroup* group, const std::vector<OLink<EntityAI>>& men, float facing, float spread)
{
    Waypoints(group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setFormDir " + Num(facing));
    for (size_t i = 0; i < men.size(); i++)
    {
        if (!Alive(men[i]))
        {
            continue;
        }
        const float a = (facing + (men.size() < 2 ? 0.f : spread * (2.f * i / (men.size() - 1) - 1))) / 57.29578f;
        const Pos at = ToPos(men[i]->Position());
        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(men[i].GetLink())));
        Exec("gpcampman switchMove \"\"; gpcampman setDir " + Num(a * 57.29578f) +
             "; gpcampman setUnitPos \"DOWN\"; gpcampman stop true; gpcampman doWatch " +
             ScriptPos({at.x + 200 * std::sin(a), at.z + 200 * std::cos(a)}));
    }
}

// Those off duty away from the objective: what they do at the alarm.
void UpdateOffDuty()
{
    for (OffDutyMen& off : s_offDuty)
    {
        AIGroup* group = off.group;
        AIUnit* leader = group ? group->Leader() : nullptr;
        if (off.back || !leader || !leader->GetPerson())
        {
            continue;
        }
        // the team seen by any of them: back to the objective, on their feet
        if (s_clock - s_teamSeenTime < 30)
        {
            off.back = true;
            Spawned men;
            men.group = off.group;
            men.soldiers = off.men;
            Waypoints(group, "{_x switchMove \"\"; _x stop false; _x setUnitPos \"AUTO\"} forEach units gpcampgroup");
            Walk(men, {Nearest(s_mission.objective, 40, StandingGround)});
            s_walkers.back().reinforcing = true;
            Waypoints(group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"");
            LOG_INFO(Mission, "Campaign: men off duty go back to the objective");
            continue;
        }
        const bool alarm = s_alerted || s_playerEngaged || leader->GetCombatMode() >= CMCombat ||
                           CountAlive(off.men) < int(off.men.size());
        if (alarm && !off.watching)
        {
            off.watching = true;
            const float out = std::atan2(off.at.x - s_mission.objective.x, off.at.z - s_mission.objective.z) * 57.29578f;
            WatchArcs(group, off.men, out, 120);
        }
    }
}

// The life of the positions in the area: the alarm, and the shifts.
void UpdateCamps()
{
    for (CampLife& c : s_camps)
    {
        if (c.alarm)
        {
            continue;
        }
        bool contact = s_alerted && !c.west;
        for (const auto& g : c.groups)
        {
            AIGroup* group = g;
            AIUnit* leader = group ? group->Leader() : nullptr;
            // (shots heard, an enemy made out: the engine's own alert)
            contact = contact || (leader && leader->GetCombatMode() >= CMCombat);
            for (const auto& man : s_team)
            {
                contact = contact || (group && group->GetCenter() && group->GetCenter()->GetSide() != TWest && Alive(man) &&
                                      IdentifiedBy(group, man));
            }
        }
        int alive = 0;
        for (const CampMan& m : c.men)
        {
            alive += Alive(m.man) ? 1 : 0;
        }
        contact = contact || alive < int(c.men.size());
        if (contact)
        {
            // up, and to the posts: beside the men at the walls, or out from
            // where he sat
            c.alarm = true;
            std::vector<Post> posts;
            for (const CampMan& m : c.men)
            {
                if (m.rest == 0)
                {
                    posts.push_back(m.place);
                }
            }
            size_t next = 0;
            for (CampMan& m : c.men)
            {
                if (m.rest == 0)
                {
                    continue;
                }
                const Post beside = posts.empty() ? Post{m.place.at, m.place.dir + 180} : posts[next % posts.size()];
                const float a = beside.dir / 57.29578f, off = posts.empty() ? 0.0f : next / posts.size() % 2 ? -2.5f : 2.5f;
                const float ahead = posts.empty() ? 15.0f : 0.0f;
                m.place = {{beside.at.x + off * std::cos(a) + ahead * std::sin(a), beside.at.z - off * std::sin(a) + ahead * std::cos(a)},
                           beside.dir};
                m.rest = 0;
                next++;
                SendCampMan(m, true, SpeedFull);
            }
            for (const auto& g : c.groups)
            {
                if (g)
                {
                    Waypoints(g, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"");
                }
            }
            LOG_INFO(Mission, "Campaign: alarm at a position: {} men off duty to their posts", next);
            continue;
        }
        // on their way to change over: there (or long enough about it)
        for (CampMan& m : c.men)
        {
            if (m.walkingTill > 0 && Alive(m.man) &&
                (Distance(ToPos(m.man->Position()), m.place.at) < 1.5f || s_clock >= m.walkingTill))
            {
                SettleCampMan(m);
            }
        }
        if (!c.shifts || s_clock < c.nextShift)
        {
            continue;
        }
        c.nextShift = s_clock + ShiftMin + (ShiftMax - ShiftMin) * GRandGen.RandomValue();
        // each man at a post with one off duty, two at most at a time
        int changed = 0;
        for (size_t i = 0, k = 0; i < c.men.size() && changed < 2; i++)
        {
            if (c.men[i].rest != 0 || c.men[i].walkingTill > 0)
            {
                continue;
            }
            while (k < c.men.size() && (c.men[k].rest == 0 || c.men[k].walkingTill > 0))
            {
                k++;
            }
            if (k >= c.men.size())
            {
                break;
            }
            std::swap(c.men[i].place, c.men[k].place);
            std::swap(c.men[i].rest, c.men[k].rest);
            SendCampMan(c.men[i], false, SpeedLimited);
            SendCampMan(c.men[k], true, SpeedLimited);
            changed++;
        }
        // (the next time others: those changed go to the back)
        std::rotate(c.men.begin(), c.men.begin() + std::min<size_t>(changed, c.men.size()), c.men.end());
    }
    // the strobes
    const bool seen = GEngine && (GEngine->GetNightVision() || GEngine->GetThermal() != 0);
    for (const SafeEntrance& in : s_entrances)
    {
        in.light->SetBrightness(seen && std::fmod(s_clock, 1.0f) < 0.1f ? 3.0f : 0.0f);
    }
}

void ManPosition(const FieldPosition& field, const Position& position, const std::vector<PlacedPiece>& heavy, int& budget, bool night)
{
    const bool west = field.side == Side::West;
    std::vector<PlacedPiece> guns, walls;
    Pos inside = position.at;
    for (const PlacedPiece& p : position.pieces)
    {
        if (CrewServed(p.piece))
        {
            // (the machine guns first, then the air defence)
            const bool last = p.piece == Piece::AirDefenceGun || p.piece == Piece::AirDefenceMissiles;
            guns.insert(last && field.kind != PositionKind::AirDefence
                            ? guns.end()
                            : std::find_if(guns.begin(), guns.end(), [&](const PlacedPiece& g)
                                           { return g.piece != p.piece && g.piece != Piece::MachineGun; }),
                        p);
        }
        else if (p.piece == Piece::Sandbags || p.piece == Piece::Howitzer)
        {
            // behind the sandbags; beside the howitzer
            const bool bags = p.piece == Piece::Sandbags;
            PlacedPiece post = p;
            post.facing = bags ? WallFacing(position, p) : p.facing;
            const float a = (post.facing + (bags ? 180 : 250)) / 57.29578f;
            const float off = bags ? 1.5f : 3.5f;
            post.at = {p.at.x + std::sin(a) * off, p.at.z + std::cos(a) * off};
            walls.push_back(post);
        }
        else if (p.piece == Piece::Net)
        {
            inside = {p.at.x + 5, p.at.z};
        }
    }
    // (after the first machine gun the launchers and the mortar, then the others)
    for (const PlacedPiece& h : heavy)
    {
        guns.insert(guns.begin() + std::min<size_t>(guns.size(), 1), h);
    }
    const int men = west ? field.strength : std::min(field.strength, budget);
    if (men <= 0)
    {
        return;
    }
    budget -= west ? 0 : men;
    const bool armour = (west ? s_state.armour.counterattacks > 0 : s_state.lessons.armourSeen > 0) ||
                        field.kind == PositionKind::Ambush; // (for what comes down the road)
    std::vector<GarrisonMan> list = PositionGarrison(field.side, men, int(guns.size()), int(walls.size()), armour);
    MannedPosition manned;
    manned.id = field.id;
    manned.side = field.side;
    const int unitId = west ? OurGarrison : PositionMenId + field.id;
    // (fighting lately about here: everybody at his post; else by how near the front)
    const bool wary = field.id == s_mission.positionId && west ? true : DefenceAlert(s_state, field.pos, s_mission.start);
    const Stance stance = PositionStance(s_state, field);
    if (!wary)
    {
        StandDown(list, OffDuty(stance, field.side, men, night));
    }
    const char* const mode = stance == Stance::Stealth ? "STEALTH" : wary ? "AWARE" : "SAFE";
    const std::string behaviour = std::string("gpcampgroup setBehaviour \"") + mode + "\"; ";
    CampLife life;
    // the men of `duties` as a group, from the `from`th on, `count` at most
    auto group = [&](std::initializer_list<Duty> duties, size_t from, size_t count, Pos at, float spread, std::vector<Duty>& out)
    {
        std::vector<const char*> classes;
        std::vector<KitMan> kit;
        size_t k = 0;
        for (const GarrisonMan& man : list)
        {
            if (std::find(duties.begin(), duties.end(), man.duty) == duties.end() || k++ < from || classes.size() >= count)
            {
                continue;
            }
            classes.push_back(man.kit.soldierClass);
            kit.push_back(man.kit);
            out.push_back(man.duty);
        }
        Spawned spawned;
        if (classes.empty())
        {
            return spawned;
        }
        spawned = SpawnGroup(west ? TWest : TEast, unitId, int(classes.size()), at, spread, 0.5f, 0, nullptr, &classes);
        for (size_t i = 0; i < kit.size() && i < spawned.soldiers.size(); i++)
        {
            if (*kit[i].weapon)
            {
                WeaponSelect::ReplaceWeapon(spawned.soldiers[i].GetLink(), kit[i].launcher, kit[i].weapon,
                                            kit[i].launcher ? 2 : 6);
            }
        }
        if (night && spawned.group)
        {
            Equip(spawned.group, true);
        }
        spawned.atObjective = !west && field.id == s_mission.positionId;
        manned.men.insert(manned.men.end(), spawned.soldiers.begin(), spawned.soldiers.end());
        return spawned;
    };
    auto setGun = [&](const PlacedPiece& g, const char* then)
    {
        Exec(std::string("gpcampmg = \"") + PieceClass(g.piece, field.side) + "\" createVehicle " + ScriptPos(g.at) +
             "; gpcampmg setPos " + ScriptPos(g.at) + "; gpcampmg setDir " + Num(g.facing) + then);
    };
    // at their posts: the gunners on the guns, the others behind the walls
    size_t gun = 0, wall = 0;
    for (size_t from = 0;; from += MaxGroupSize)
    {
        std::vector<Duty> duties;
        Spawned posts = group({Duty::Gun, Duty::Post}, from, MaxGroupSize, position.at, 6, duties);
        if (!posts.group)
        {
            break;
        }
        Waypoints(posts.group, behaviour + "gpcampgroup setFormDir " + Num(position.facing) +
                                   "; {_x stop true} forEach units gpcampgroup");
        for (size_t i = 0; i < posts.soldiers.size() && i < duties.size(); i++)
        {
            if (!posts.soldiers[i])
            {
                continue;
            }
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(posts.soldiers[i].GetLink())));
            if (duties[i] == Duty::Gun && gun < guns.size())
            {
                const bool mortar = guns[gun].piece == Piece::Mortar;
                // (a mortar's rounds are the director's, UpdateMortarPits: its
                // gunner has none to fire flat)
                setGun(guns[gun], mortar ? "; removeAllWeapons gpcampmg; gpcampman moveInGunner gpcampmg"
                                         : "; gpcampman moveInGunner gpcampmg");
                if (mortar)
                {
                    MortarPit pit;
                    pit.at = guns[gun].at;
                    pit.west = west;
                    pit.gunner = posts.soldiers[i];
                    s_mortarPits.push_back(pit);
                }
                gun++;
            }
            else if (wall < walls.size())
            {
                const PlacedPiece& w = walls[wall++];
                const float a = w.facing / 57.29578f;
                Exec("gpcampman setPos " + ScriptPos(w.at) + "; gpcampman setDir " + Num(w.facing) + "; gpcampman doWatch " +
                     ScriptPos({w.at.x + 200 * std::sin(a), w.at.z + 200 * std::cos(a)}));
                CampMan post;
                post.man = posts.soldiers[i];
                post.place = {w.at, w.facing};
                life.men.push_back(post);
            }
        }
        life.groups.push_back(posts.group);
        s_spawned.push_back(std::move(posts));
    }
    // the guns nobody is on stand there all the same
    for (; gun < guns.size(); gun++)
    {
        setGun(guns[gun], "");
    }
    // a pair (or two) walking round it
    for (size_t from = 0;; from += 2)
    {
        std::vector<Duty> duties;
        const float out = guns.size() <= 2 ? 80.f : 70.f + 12.f * from;
        const float a = position.facing / 57.29578f;
        const Pos start{position.at.x + out * std::sin(a), position.at.z + out * std::cos(a)};
        Spawned round = group({Duty::Round}, from, 2, Nearest(start, 60, StandingGround), 3, duties);
        if (!round.group)
        {
            break;
        }
        std::vector<Pos> loop = Circle(position.at, out, 6);
        if (from)
        {
            std::reverse(loop.begin(), loop.end());
        }
        Walk(round, loop);
        if (stance == Stance::Stealth)
        {
            // (low and slow)
            Waypoints(round.group, "gpcampgroup setBehaviour \"STEALTH\"; gpcampgroup setSpeedMode \"LIMITED\"");
        }
        s_spawned.push_back(std::move(round));
    }
    // off duty: in threes, sitting facing each other (the East's round a fire,
    // far from the front), every third lot standing and talking
    for (size_t from = 0;; from += MaxGroupSize)
    {
        std::vector<Duty> duties;
        Spawned idle = group({Duty::Rest}, from, MaxGroupSize, inside, 5, duties);
        if (!idle.group)
        {
            break;
        }
        Waypoints(idle.group, behaviour + "gpcampgroup setFormDir " + Num(position.facing) +
                                  "; {_x stop true} forEach units gpcampgroup");
        const size_t n = idle.soldiers.size();
        for (size_t first = 0; first < n;)
        {
            // (nobody left over to sit alone)
            const size_t lot = n - first == 4 ? 2 : std::min<size_t>(3, n - first);
            const size_t which = (from + first) / 3;
            const float out = 5.0f + 3.0f * which, turn = 2.4f * which + position.facing / 57.29578f;
            const Pos middle = Nearest({inside.x + out * std::sin(turn), inside.z + out * std::cos(turn)}, 30, StandingGround);
            const bool talk = which % 3 == 2;
            if (!talk && !west && stance == Stance::Rest)
            {
                Exec("gpcampfire = \"Fire\" createVehicle " + ScriptPos(middle) + "; gpcampfire setPos " + ScriptPos(middle) +
                     "; gpcampfire inflame true");
            }
            for (size_t i = 0; i < lot; i++)
            {
                const float a = 6.2831853f * i / lot + turn, r = talk ? 1.0f : 1.7f;
                CampMan man;
                man.man = idle.soldiers[first + i];
                man.place = {{middle.x + r * std::sin(a), middle.z + r * std::cos(a)}, a * 57.29578f + 180};
                man.rest = talk ? 2 : 1;
                if (man.man)
                {
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.man.GetLink())));
                    Exec("gpcampman setPos " + ScriptPos(man.place.at));
                    SettleCampMan(man);
                    life.men.push_back(man);
                }
            }
            first += lot;
        }
        life.groups.push_back(idle.group);
        s_spawned.push_back(std::move(idle));
    }
    std::vector<Duty> duties;
    Spawned rest = group({Duty::Inside}, 0, MaxGroupSize, inside, 4, duties);
    if (rest.group)
    {
        Waypoints(rest.group, behaviour + "gpcampgroup setFormDir " + Num(position.facing) +
                                  "; {_x stop true} forEach units gpcampgroup");
        life.groups.push_back(rest.group);
        s_spawned.push_back(std::move(rest));
    }
    if (std::any_of(life.men.begin(), life.men.end(), [](const CampMan& m) { return m.rest != 0; }))
    {
        life.west = west;
        life.shifts = std::any_of(life.men.begin(), life.men.end(), [](const CampMan& m) { return m.rest == 0; });
        life.nextShift = s_clock + ShiftMin + (ShiftMax - ShiftMin) * GRandGen.RandomValue();
        s_camps.push_back(std::move(life));
    }
    // the strobe at the safe way in, behind it
    if (west && night && GScene)
    {
        const float a = (position.facing + 180) / 57.29578f;
        SafeEntrance in;
        in.at = Nearest({position.at.x + 20 * std::sin(a), position.at.z + 20 * std::cos(a)}, 40, StandingGround);
        in.light = new LightPoint(Color(0.9f, 0.95f, 1), Color(0, 0, 0));
        in.light->SetPosition(Vector3(in.at.x, GLandscape->SurfaceYAboveWater(in.at.x, in.at.z) + 0.4f, in.at.z));
        in.light->SetInfrared(true);
        in.light->SetBrightness(0);
        GScene->AddLight(in.light);
        s_entrances.push_back(std::move(in));
    }
    s_positions.push_back(std::move(manned));
}

// Our HQ camp in the field (the owner 2026-12-13): the main camp and the vehicle pool
// by it, each with its men. `slots`: where our assets stand in it, left for the
// caller to put there (a saboteurs' mission); none: all of it is put there.
using HqSlots = std::map<AssetKind, PlacedPiece>;
constexpr int HqCampId = -2, HqPoolId = -3; // (no field position's)
constexpr int HqCampMen = 16, HqPoolMen = 5, HqCampMenFew = 6; // (few: for the saboteurs to have a chance)
constexpr float HqRoom = 260; // m round it, no field position
void BuildHqCamp(Pos at, bool night, HqSlots* slots)
{
    const IslandGround ground;
    const std::optional<HqLayout> hq = PlaceHq(ground, at);
    if (!hq)
    {
        LOG_INFO(Mission, "Campaign: no room for the main camp at {:.0f}, {:.0f}: the simple one", at.x, at.z);
        BuildSimpleHqCamp(at);
        return;
    }
    auto raise = [&](const Position& position, int id, int men)
    {
        for (const PlacedPiece& piece : position.pieces)
        {
            if (CrewServed(piece.piece)) // (those come with their gunners)
            {
                continue;
            }
            if (slots)
            {
                const AssetKind kind = piece.piece == Piece::CommandTruck   ? AssetKind::CommandPost
                                       : piece.piece == Piece::CommandTrack ? AssetKind::CommandTrack
                                       : piece.piece == Piece::Ammo         ? AssetKind::AmmoCrates
                                                                            : AssetKind::Officer;
                if (kind != AssetKind::Officer)
                {
                    (*slots)[kind] = piece;
                    continue;
                }
                if (piece.piece == Piece::MapTable)
                {
                    PlacedPiece officer = piece;
                    officer.at = Nearest({piece.at.x + 2, piece.at.z - 2}, 10, StandingGround);
                    (*slots)[AssetKind::Officer] = officer;
                }
                else if (piece.piece == Piece::Helipad)
                {
                    (*slots)[AssetKind::Helicopter] = piece;
                }
            }
            else if (piece.piece == Piece::Helipad && s_state.westAir > (s_mission.airSupport ? 1 : 0))
            {
                // (the team's own Black Hawk, the grey MH-60K, 12-27)
                SpawnProp(LiftClass(), piece.at, piece.facing);
            }
            SpawnProp(PieceClass(piece.piece, Side::West), piece.at, piece.facing);
        }
        FieldPosition field;
        field.id = id;
        field.side = Side::West;
        field.kind = position.kind;
        field.pos = position.at;
        field.turn = position.turn;
        field.facing = position.facing;
        field.strength = men;
        int none = 0; // (ours take nothing from the enemy's budget)
        ManPosition(field, position, {}, none, night);
    };
    raise(hq->camp, HqCampId, slots ? HqCampMenFew : HqCampMen);
    if (hq->pool)
    {
        raise(*hq->pool, HqPoolId, slots ? 2 : HqPoolMen);
    }
    LOG_INFO(Mission, "Campaign: our HQ camp at {:.0f}, {:.0f}, {}", hq->camp.at.x, hq->camp.at.z,
             hq->pool ? "its vehicle pool by it" : "no room for a vehicle pool");
}

void SpawnPatrolGroup(int unitId, const PatrolGroup& g, float skill, bool alert, bool night);

// The positions in the mission area, the nearest to its middle first: every
// piece, the bushes near the front, and the men.
void SpawnPositions(int& budget, bool night)
{
    std::vector<const FieldPosition*> near;
    for (const FieldPosition& p : s_state.positions)
    {
        const bool west = p.side == Side::West;
        const bool line = std::any_of(s_state.units.begin(), s_state.units.end(), [&](const Unit& u)
                                      { return u.kind == UnitKind::DefenceLine && u.strength > 0 && Distance(u.pos, p.pos) < 200; });
        // (not where the team comes in, nor on top of a defence line or the HQ camp;
        // the one the mission is about always)
        if (p.id != s_mission.positionId && (Distance(p.pos, s_mission.centre) > s_mission.boundary + (west ? 150 : 300) || line ||
            Distance(p.pos, s_mission.insertion) < (west ? 120 : 500) || Distance(p.pos, HqPos(s_state)) < (s_state.hqField ? HqRoom : 150)))
        {
            continue;
        }
        near.push_back(&p);
    }
    std::sort(near.begin(), near.end(), [](const FieldPosition* a, const FieldPosition* b)
              {
                  const bool first = a->id == s_mission.positionId, second = b->id == s_mission.positionId;
                  return first != second ? first : Distance(a->pos, s_mission.centre) < Distance(b->pos, s_mission.centre);
              });
    const IslandGround ground;
    int ours = 0, his = 0;
    for (const FieldPosition* p : near)
    {
        const bool west = p->side == Side::West;
        int& count = west ? ours : his;
        if (count >= (west ? 2 : 3) || (!west && budget < 4))
        {
            continue;
        }
        auto position = PlacePosition(ground, p->kind, p->pos, p->turn);
        std::vector<PlacedPiece> heavy;
        if (position)
        {
            heavy = HeavyWeapons(ground, *position, p->launchers, p->mortars);
        }
        if (!position)
        {
            LOG_WARN(Mission, "Campaign: position {} ({}) has no room at {:.0f}, {:.0f}", p->id, PositionName(p->kind), p->pos.x,
                     p->pos.z);
            continue;
        }
        // (our patrol camps: the M577's tent, its table, radio and chairs in it, in
        // place of the net and what is under it; the owner 2026-12-13)
        const bool tent = west && p->kind == PositionKind::PatrolCamp && (Pars >> "CfgVehicles").FindEntry("GR_CommandTent");
        for (const PlacedPiece& piece : position->pieces)
        {
            if (tent && piece.piece == Piece::Net)
            {
                SpawnProp("GR_CommandTent", piece.at, position->facing); // (open at both ends)
            }
            else if (tent && (piece.piece == Piece::MapTable || piece.piece == Piece::Screens ||
                              piece.piece == Piece::Radio || piece.piece == Piece::Ammo))
            {
                continue;
            }
            else if (!CrewServed(piece.piece)) // (those come with their gunners)
            {
                SpawnProp(PieceClass(piece.piece, p->side), piece.at, piece.facing);
            }
        }
        int bushes = 0;
        if (PositionAtFront(s_state, *p))
        {
            for (const PlacedPiece& b : Concealment(ground, *position))
            {
                SpawnBush(b.at, b.facing, bushes++);
            }
        }
        // a patrol camp of his: a patrol of three out roving round it, the camp
        // never left without a guard; papers in its tent half the time
        FieldPosition field = *p;
        std::vector<OLink<EntityAI>> roving;
        if (!west && p->kind == PositionKind::PatrolCamp)
        {
            uint32_t seed = (s_state.seed ^ uint32_t(p->id) * 2654435761u ^ uint32_t(s_state.turn + 1) * 40503u) | 1;
            if (seed >> 30 < 2)
            {
                for (const PlacedPiece& piece : position->pieces)
                {
                    if (piece.piece == Piece::MapTable || piece.piece == Piece::Net)
                    {
                        s_campPapers.push_back(piece.at);
                        break;
                    }
                }
            }
            if (p->strength >= CampPatrolMen + CampGuard && budget >= CampPatrolMen + CampGuard)
            {
                PatrolGroup g;
                g.role = PatrolRole::Roving;
                g.men = CampPatrolMen;
                g.home = p->pos;
                g.loop = RovingLoop(ground, p->pos, s_mission.insertion, seed);
                if (g.loop.size() >= 3)
                {
                    SpawnPatrolGroup(PositionMenId + p->id, g, 0.5f, false, night);
                    roving = s_spawned.back().soldiers;
                    field.strength -= CampPatrolMen;
                    budget -= CampPatrolMen;
                }
            }
        }
        ManPosition(field, *position, heavy, budget, night);
        if (!roving.empty() && !s_positions.empty() && s_positions.back().id == p->id)
        {
            s_positions.back().men.insert(s_positions.back().men.end(), roving.begin(), roving.end());
        }
        count++;
        LOG_INFO(Mission, "Campaign: {} {} in the area at {:.0f}, {:.0f} ({} men, {} heavy weapons, {} bushes)",
                 west ? "our" : "the enemy's", PositionName(p->kind), p->pos.x, p->pos.z, p->strength, heavy.size(), bushes);
    }
    // our HQ, out in the field and in the area (the saboteurs' mission puts it
    // there itself, with what they are after)
    if (const Pos hq = HqPos(s_state); s_state.hqField && s_mission.type != MissionType::Saboteurs &&
                                       Distance(hq, s_mission.centre) <= s_mission.boundary + 150 &&
                                       Distance(hq, s_mission.insertion) >= 150)
    {
        BuildHqCamp(hq, night, nullptr);
    }
}

// How the mission left them: those attacked move or are gone by the next turn,
// those of his that we saw are known.
std::vector<std::string> PositionsAfterMission()
{
    std::vector<std::string> lines;
    for (const MannedPosition& m : s_positions)
    {
        for (const Spawned& s : s_spawned)
        {
            if (s.unitId == PositionMenId + m.id && s.maxSeen > 0)
            {
                if (FieldPosition* p = FindFieldPosition(s_state, m.id))
                {
                    p->known = true;
                }
            }
        }
        // (the mission was about it: PositionMission did the rest)
        if (m.id == s_mission.positionId)
        {
            continue;
        }
        // (the strobe at its entrance: seen by one of his with NVGs, by chance)
        if (FieldPosition* ours = FindFieldPosition(s_state, m.id);
            ours && m.side == Side::West && s_night && GRandGen.RandomValue() < StrobeGivesAway)
        {
            ours->known = true;
        }
        // (lost or hit: what that does)
        const FieldPosition* p = FindFieldPosition(s_state, m.id);
        if (!p)
        {
            continue;
        }
        const std::string what = (m.side == Side::West ? "Our " : "His ") + std::string(PositionName(p->kind)) + " at grid " +
                                 GridText(p->pos);
        const int lost = int(m.men.size()) - CountAlive(m.men);
        const std::vector<std::string> more =
            PositionFought(s_state, m.id, lost, m.side == Side::West ? Side::East : Side::West);
        const FieldPosition* now = FindFieldPosition(s_state, m.id);
        if (!now || now->side != m.side)
        {
            lines.push_back(what + (now ? " was taken." : " was destroyed: a new one takes turns to set up."));
        }
        else if (lost > 0)
        {
            lines.push_back(what + " was attacked and held.");
        }
        lines.insert(lines.end(), more.begin(), more.end());
    }
    s_positions.clear();
    return lines;
}

// --- the enemy commander's answers (AdaptationOf) --------------------------------

std::vector<AIGroup*> SideGroups(bool ours);
Target* TargetIn(AIGroup* group, const EntityAI* ai);
Pos Towards(Pos from, Pos to, float metres);
OLink<EntityAI> s_picket; // (the night picket, its lights kept on)

// Night scopes: once alerted at night, two riflemen of each group of his take
// up the AK-74 with its 1PN58.
void TakeUpNightScopes()
{
    if (!s_night || !s_adapt.nightOptics)
    {
        return;
    }
    int given = 0;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        int n = 0;
        for (const auto& man : s.soldiers)
        {
            if (n < 2 && Alive(man) && std::string((const char*)man->GetType()->GetName()) == "SoldierEB")
            {
                WeaponSelect::ReplaceWeapon(man.GetLink(), false, "GR_AK74_n", 6);
                n++;
                given++;
            }
        }
    }
    LOG_INFO(Mission, "Campaign: alerted at night, {} of theirs take up their 1PN58s", given);
}

// RPG-75s on our emplaced guns and machine gunners: every few seconds each of
// his launchers within reach of one he knows of fires on it.
float s_nextRpgOrder = 0;
std::map<const EntityAI*, float> s_rpgBusy; // a launcher's last order

bool HeavyGunTarget(const EntityAI* e)
{
    if (!e || !Alive(e))
    {
        return false;
    }
    if (e->GetType()->GetMaxSpeed() < 2 && !dyn_cast<const Person>(e))
    {
        return true; // an emplaced gun (the M2, the TOW)
    }
    // (with any attachments: GR_M60_m...)
    for (int i = 0; i < e->NWeaponSystems(); i++)
    {
        const char* name = e->GetWeaponSystem(i) ? (const char*)e->GetWeaponSystem(i)->GetName() : "";
        if (!strnicmp(name, "GR_M249", 7) || !strnicmp(name, "GR_M240", 7) || !strnicmp(name, "GR_M60", 6))
        {
            return true;
        }
    }
    return HasWeapon(e, "M60");
}

void UpdateRpgsOnGuns()
{
    if (!s_adapt.rpgsOnGuns || s_clock < s_nextRpgOrder)
    {
        return;
    }
    s_nextRpgOrder = s_clock + 4;
    std::vector<EntityAI*> guns;
    for (AIGroup* g : SideGroups(true))
    {
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            AIUnit* unit = g->UnitWithID(id);
            if (!unit || !unit->GetPerson())
            {
                continue;
            }
            EntityAI* veh = unit->GetVehicle();
            EntityAI* e = veh && veh != unit->GetPerson() ? veh : unit->GetPerson();
            if (HeavyGunTarget(e) && std::find(guns.begin(), guns.end(), e) == guns.end())
            {
                guns.push_back(e);
            }
        }
    }
    if (guns.empty())
    {
        return;
    }
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0 || !s.group)
        {
            continue;
        }
        for (const auto& man : s.soldiers)
        {
            if (!Alive(man) || !HasWeapon(man.GetLink(), "RPGLauncher"))
            {
                continue;
            }
            float& busy = s_rpgBusy[man.GetLink()];
            if (s_clock < busy)
            {
                continue;
            }
            for (EntityAI* gun : guns)
            {
                if (Distance(ToPos(man->Position()), ToPos(gun->Position())) < 350 && TargetIn(s.group, gun))
                {
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                    GWorld->GetGameState()->VarSet("gpcamptgt", GameValueExt(static_cast<Object*>(gun)));
                    Exec("gpcampman selectWeapon \"RPGLauncher\"; gpcampman doTarget gpcamptgt; "
                         "gpcampman doFire gpcamptgt");
                    busy = s_clock + 20;
                    LOG_INFO(Mission, "Campaign: an RPG-75 turned on our {} {:.0f} m off",
                             (const char*)gun->GetType()->GetName(), Distance(ToPos(man->Position()), ToPos(gun->Position())));
                    break;
                }
            }
        }
    }
}

// A night picket: a UAZ (a BRDM once he is on guard) with its lights on, on
// the road nearest the way we come in, watching.
void SpawnNightPicket()
{
    if (!s_night || !s_adapt.nightPickets ||
        (s_mission.type != MissionType::Assault && s_mission.type != MissionType::Recon))
    {
        return;
    }
    Pos at = Towards(s_mission.objective, s_mission.insertion, 400);
    const Pos road = Nearest(at, 250, [](Pos p) { return NearRoad(p, 8); });
    at = NearRoad(road, 8) ? road : at;
    const char* cls = EnemyPosture(s_state) >= 2 ? "BRDM" : "UAZ";
    Ref<Entity> made = NewNonAIVehicle(cls, nullptr);
    EntityAI* veh = dyn_cast<EntityAI>(made.GetRef());
    AIGroup* crew = veh && GLandscape ? NewGroup(TEast, at) : nullptr;
    if (!veh || !crew)
    {
        return;
    }
    const float facing = std::atan2(s_mission.insertion.x - at.x, s_mission.insertion.z - at.z);
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(facing), 0, std::cos(facing)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(at.x, GLandscape->SurfaceYAboveWater(at.x, at.z), at.z));
    veh->PlaceOnSurface(transform); // (on a slope: level with it, not half into it)
    veh->SetTransform(transform);
    veh->Init(transform);
    GWorld->AddVehicle(veh);
    GWorld->GetGameState()->VarSet("gpcamppicket", GameValueExt(static_cast<Object*>(veh)));
    ::CreateUnit(crew, "SoldierECrew", ToVector(at), "", 0.5f, RankSergeant);
    ::CreateUnit(crew, "SoldierECrew", ToVector(at), "", 0.5f, RankPrivate);
    Waypoints(crew, std::string("((units gpcampgroup) select 0) moveInDriver gpcamppicket; ((units gpcampgroup) select 1) ") +
                        (std::string(cls) == "BRDM" ? "moveInGunner" : "moveInCargo") +
                        " gpcamppicket; gpcampgroup setBehaviour \"SAFE\"; gpcampgroup setCombatMode \"YELLOW\"");
    veh->SetPilotLight(true);
    s_picket = veh;
    LOG_INFO(Mission, "Campaign: a night picket, a {} with its lights on, {:.0f} m out on the road", cls,
             Distance(at, s_mission.objective));
}

// (its lights kept on: its crew would put them out)
void UpdateNightPicket()
{
    if (EntityAI* veh = s_picket; veh && !veh->IsDammageDestroyed() && !s_alerted)
    {
        veh->SetPilotLight(true);
    }
}

// A counterattack's ride in: a truck carrying a group to 350 m out, where it
// gets out and goes on on foot; or armour (a BMP-1, BMP-2, T-72) going in
// with its crew.
struct EnemyRide
{
    OLink<EntityAI> vehicle;
    OLink<AIGroup> crew;
    std::vector<OLink<EntityAI>> cargo;
    Pos drop;
    bool unloaded = false;
    float slowSince = -1, nextGetOut = 0, nextNudge = 0;
};
std::vector<EnemyRide> s_enemyRides;

EntityAI* SpawnEnemyVehicle(const char* cls, Pos at, Pos facingTo, AIGroup*& crew, int crewmen)
{
    Ref<Entity> made = NewNonAIVehicle(cls, nullptr);
    EntityAI* veh = dyn_cast<EntityAI>(made.GetRef());
    crew = veh && GLandscape ? NewGroup(TEast, at) : nullptr;
    if (!veh || !crew)
    {
        return nullptr;
    }
    const float a = std::atan2(facingTo.x - at.x, facingTo.z - at.z);
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(a), 0, std::cos(a)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(at.x, GLandscape->SurfaceYAboveWater(at.x, at.z), at.z));
    veh->PlaceOnSurface(transform); // (on a slope: level with it, not half into it)
    veh->SetTransform(transform);
    veh->Init(transform);
    GWorld->AddVehicle(veh);
    GWorld->GetGameState()->VarSet("gpcampeveh", GameValueExt(static_cast<Object*>(veh)));
    const char* seats[] = {"moveInDriver", "moveInGunner", "moveInCommander"};
    std::string orders;
    for (int k = 0; k < crewmen; k++)
    {
        ::CreateUnit(crew, "SoldierECrew", ToVector(at), "", 0.5f, k == 0 ? RankSergeant : RankPrivate);
        orders += "((units gpcampgroup) select " + std::to_string(k) + ") " + seats[k] + " gpcampeveh; ";
    }
    Waypoints(crew, orders);
    return veh;
}

void UpdateEnemyRides()
{
    for (EnemyRide& r : s_enemyRides)
    {
        EntityAI* veh = r.vehicle;
        if (r.unloaded || !veh || veh->IsDammageDestroyed())
        {
            continue;
        }
        const Pos at = ToPos(veh->Position());
        const float speed = veh->Speed().Size();
        r.slowSince = speed < 1 ? (r.slowSince < 0 ? s_clock : r.slowSince) : -1;
        const bool stalled = r.slowSince >= 0 && s_clock - r.slowSince > 15;
        // (a driver who will not go on: ordered there directly)
        if (stalled && s_clock >= r.nextNudge)
        {
            GWorld->GetGameState()->VarSet("gpcampeveh", GameValueExt(static_cast<Object*>(veh)));
            Exec("(driver gpcampeveh) doMove " + ScriptPos(r.drop));
            r.nextNudge = s_clock + 20;
        }
        const bool stuck = r.slowSince >= 0 && s_clock - r.slowSince > 60;
        if (Distance(at, r.drop) < 50 || (stalled && Distance(at, r.drop) < 500) || stuck || veh->GetTotalDammage() > 0.5f)
        {
            if (s_clock >= r.nextGetOut)
            {
                bool aboard = false;
                for (const auto& man : r.cargo)
                {
                    if (Aboard(man))
                    {
                        aboard = true;
                        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                        Exec("unassignVehicle gpcampman; gpcampman action [\"GETOUT\", vehicle gpcampman]");
                    }
                }
                ReleaseFromCargo(r.cargo);
                r.nextGetOut = s_clock + 4;
                if (!aboard)
                {
                    r.unloaded = true;
                    LOG_INFO(Mission, "Campaign: a counterattack's truck put its men out {:.0f} m from the objective",
                             Distance(at, s_mission.objective));
                }
            }
        }
    }
}

// The defence of a site of ours: its own squad behind sandbags 90 m out on the
// way the enemy will come, the fire teams on its flanks, already there; and
// the counterattack, in groups of up to 8, formed up on its axis, each a
// little further back and off to a side, coming on at speed with fire free
// (UpdateWalkers: they win the firefight before closing in).
int ViewOfObjective(Pos from, Pos objective); // (below)

// A counterattack's armour (CounterattackVehicles): in with the infantry
// (some 40 m behind the lead), or held back in overwatch: in sight of the
// objective, out of our infantry's reach but them in its own; making off
// when damaged (or a crewman is down); abandoned when its crew bail out.
enum class ArmourMode
{
    Advance,
    Overwatch,
    Flee,
    Done,
};
struct EnemyArmour
{
    OLink<EntityAI> vehicle;
    OLink<AIGroup> crew;
    int kind = 0; // EnemyVehicle
    ArmourMode mode = ArmourMode::Advance;
    int fate = int(VehicleFate::Intact);
    Pos home, watch;
    int crewStart = 3;
    float nextOrder = 0;
    int moves = 0; // overwatch spots given up (our infantry too near)
    bool settled = false;
};
std::vector<EnemyArmour> s_enemyArmour;
int s_attackReinforced = 0;         // squads called up by his armour
float s_attackInfantryGoneSince = -1; // his infantry all down, his armour still there

// A truck's drop: 450 to 650 m out, where the objective cannot be seen from.
Pos OutOfSightDrop(Pos objective, Pos from)
{
    const float axis = std::atan2(from.x - objective.x, from.z - objective.z);
    Pos best = Nearest(Towards(objective, from, 500), 80, StandingGround);
    int bestView = ViewOfObjective(best, objective);
    for (const float d : {450.f, 550.f, 650.f})
    {
        for (const float turn : {0.f, 0.35f, -0.35f, 0.7f, -0.7f})
        {
            const Pos p{objective.x + d * std::sin(axis + turn), objective.z + d * std::cos(axis + turn)};
            if (!StandingGround(p))
            {
                continue;
            }
            const int view = ViewOfObjective(p, objective);
            if (view < bestView)
            {
                best = p;
                bestView = view;
            }
        }
    }
    return best;
}

// Armour's overwatch: about `d` out, on the side it came from, where it sees
// the objective best (open ground, not in the woods).
Pos OverwatchSpot(Pos objective, Pos from, float d)
{
    const float axis = std::atan2(from.x - objective.x, from.z - objective.z);
    Pos best = Nearest(Towards(objective, from, d), 100, StandingGround);
    int bestView = -1;
    for (const float r : {d, d + 150})
    {
        for (const float turn : {0.f, 0.3f, -0.3f, 0.6f, -0.6f, 0.9f, -0.9f})
        {
            const Pos p{objective.x + r * std::sin(axis + turn), objective.z + r * std::cos(axis + turn)};
            if (!StandingGround(p) || Woods(p))
            {
                continue;
            }
            const int view = ViewOfObjective(p, objective);
            if (view > bestView)
            {
                best = p;
                bestView = view;
            }
        }
    }
    return best;
}

int CrewAboard(EntityAI* veh)
{
    GWorld->GetGameState()->VarSet("gpcampcrewof", GameValueExt(static_cast<Object*>(veh)));
    return int(EvalFloat("{alive _x} count crew gpcampcrewof"));
}

void ArmourMove(EnemyArmour& a, Pos to)
{
    Waypoints(a.crew, "gpcampgroup move " + ScriptPos(to) + "; {_x doMove " + ScriptPos(to) + "} forEach units gpcampgroup");
}

// His armour each second: its fate, its mode, its orders; another squad
// called up when his infantry is down and his armour is still there.
void UpdateEnemyArmour(float now)
{
    const Unit* attack = s_state.FindUnit(s_mission.targetUnitId);
    const Pos objective = s_mission.objective;
    // his infantry: how many left, and the one nearest the objective
    int infantry = 0;
    const EntityAI* lead = nullptr;
    for (const Spawned& s : s_spawned)
    {
        for (const auto& man : s.soldiers)
        {
            if (s.unitId >= 0 && s.atObjective && Alive(man) && dyn_cast<Person>(man.GetLink()))
            {
                infantry++;
                if (!lead || Distance(ToPos(man->Position()), objective) < Distance(ToPos(lead->Position()), objective))
                {
                    lead = man;
                }
            }
        }
    }
    bool active = false;
    for (EnemyArmour& a : s_enemyArmour)
    {
        if (a.mode == ArmourMode::Done)
        {
            continue;
        }
        EntityAI* veh = a.vehicle;
        const char* name = EnemyVehicleName(EnemyVehicle(a.kind));
        if (!veh || veh->IsDammageDestroyed())
        {
            a.fate = int(VehicleFate::Destroyed);
            a.mode = ArmourMode::Done;
            Hint(std::string("Enemy ") + name + " destroyed.");
            LOG_INFO(Mission, "Campaign: enemy {} destroyed", name);
            continue;
        }
        const Pos at = ToPos(veh->Position());
        const int aboard = CrewAboard(veh);
        if (aboard == 0)
        {
            a.fate = int(VehicleFate::Abandoned);
            a.mode = ArmourMode::Done;
            Hint(std::string("The enemy ") + name + "'s crew have bailed out.");
            LOG_INFO(Mission, "Campaign: enemy {} abandoned", name);
            continue;
        }
        // hurt: off it goes
        if (a.mode != ArmourMode::Flee && (veh->GetTotalDammage() > 0.5f || aboard < a.crewStart))
        {
            a.mode = ArmourMode::Flee;
            a.nextOrder = 0;
            Waypoints(a.crew, "gpcampgroup setCombatMode \"YELLOW\"; gpcampgroup setBehaviour \"AWARE\"");
            Hint(std::string("The enemy ") + name + " is falling back damaged.");
            LOG_INFO(Mission, "Campaign: enemy {} falls back (damage {:.2f}, crew {} of {})", name, veh->GetTotalDammage(),
                     aboard, a.crewStart);
        }
        if (a.mode == ArmourMode::Flee)
        {
            if (Distance(at, objective) > 1300)
            {
                a.fate = int(VehicleFate::Damaged);
                a.mode = ArmourMode::Done;
                GWorld->GetGameState()->VarSet("gpcampcrewof", GameValueExt(static_cast<Object*>(veh)));
                Exec("{deleteVehicle _x} forEach crew gpcampcrewof; deleteVehicle gpcampcrewof");
                LOG_INFO(Mission, "Campaign: enemy {} got away for repair", name);
            }
            else if (now >= a.nextOrder)
            {
                a.nextOrder = now + 15;
                ArmourMove(a, Away(objective, a.home, -1500));
            }
            continue;
        }
        active = true;
        // with its infantry gone (to a third), back to overwatch
        if (a.mode == ArmourMode::Advance && infantry * 10 < s_defendStart * 3)
        {
            a.mode = ArmourMode::Overwatch;
            a.nextOrder = 0;
            a.settled = false;
            LOG_INFO(Mission, "Campaign: enemy {} back to overwatch, its infantry down", name);
        }
        if (a.mode == ArmourMode::Advance && now >= a.nextOrder && lead)
        {
            a.nextOrder = now + 10;
            ArmourMove(a, Towards(ToPos(lead->Position()), a.home, 40));
        }
        if (a.mode == ArmourMode::Overwatch)
        {
            // our infantry come within reach (the team, the fire teams, Delta;
            // not our garrisons about their own towns): further back, three
            // times at most
            bool near = false;
            auto close = [&](const OLink<EntityAI>& man) { near = near || (Alive(man) && Distance(ToPos(man->Position()), at) < 400); };
            std::for_each(s_team.begin(), s_team.end(), close);
            for (const Spawned& s : s_spawned)
            {
                if (s.unitId == -1 || s.unitId == M2Group)
                {
                    std::for_each(s.soldiers.begin(), s.soldiers.end(), close);
                }
            }
            if (near && a.settled && a.moves < 3)
            {
                a.moves++;
                a.watch = OverwatchSpot(objective, at, Distance(a.watch, objective) + 200);
                a.settled = false;
                a.nextOrder = 0;
                LOG_INFO(Mission, "Campaign: enemy {} pulls back out of our infantry's reach", name);
            }
            if (!a.settled && Distance(at, a.watch) < 30)
            {
                a.settled = true;
                Waypoints(a.crew, "{doStop _x} forEach units gpcampgroup; gpcampgroup setCombatMode \"RED\"; "
                                  "gpcampgroup setBehaviour \"COMBAT\"");
                LOG_INFO(Mission, "Campaign: enemy {} in overwatch {:.0f} m from the objective", name, Distance(at, objective));
            }
            else if (!a.settled && now >= a.nextOrder)
            {
                a.nextOrder = now + 15;
                ArmourMove(a, a.watch);
            }
        }
    }
    // his armour still there, his infantry gone: another squad comes up
    if (active && infantry == 0 && attack)
    {
        if (s_attackInfantryGoneSince < 0)
        {
            s_attackInfantryGoneSince = now;
        }
        if (now - s_attackInfantryGoneSince > 90 && s_attackReinforced < 2)
        {
            s_attackReinforced++;
            s_attackInfantryGoneSince = -1;
            const Pos from = Nearest(Towards(objective, attack->pos, 1000), 150, StandingGround);
            Spawned group = SpawnGroup(TEast, attack->id, 6, from, 15, 0.5f);
            group.atObjective = true;
            Waypoints(group.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"; gpcampgroup "
                                   "setCombatMode \"RED\"");
            Walk(group, {Nearest(Away(objective, from, -80), 40, StandingGround)});
            s_walkers.back().reinforcing = true;
            s_defendStart += int(group.soldiers.size());
            s_spawned.push_back(std::move(group));
            Hint("Papa Bear: more enemy infantry coming up behind their armour.");
            LOG_INFO(Mission, "Campaign: his armour calls up another squad ({})", s_attackReinforced);
        }
    }
    else
    {
        s_attackInfantryGoneSince = -1;
    }
}

bool EnemyArmourActive()
{
    return std::any_of(s_enemyArmour.begin(), s_enemyArmour.end(), [](const EnemyArmour& a)
                       { return a.mode == ArmourMode::Advance || a.mode == ArmourMode::Overwatch; });
}

void SpawnDefence(int& budget, bool night)
{
    s_enemyArmour.clear();
    s_attackReinforced = 0;
    s_attackInfantryGoneSince = -1;
    const Unit* attack = s_state.FindUnit(s_mission.targetUnitId);
    if (!attack)
    {
        return;
    }
    // its vehicles: trucks for the first groups, armour with them (on a field
    // position: on foot, and its own men are at their posts)
    const bool field = s_mission.positionId >= 0;
    const std::vector<EnemyVehicle> vehicles = field ? std::vector<EnemyVehicle>() : CounterattackVehicles(s_state);
    const int trucks = int(std::count(vehicles.begin(), vehicles.end(), EnemyVehicle::Truck));
    const bool cautious = ArmourCautious(s_state);
    const Pos objective = s_mission.objective;
    const float axis = std::atan2(attack->pos.x - objective.x, attack->pos.z - objective.z);
    auto position = [&](float a, int unitId, const std::string& callsign, int firstType, float skill)
    {
        const Pos want{objective.x + 90 * std::sin(a), objective.z + 90 * std::cos(a)};
        const Pos p = Nearest(want, 50, StandingGround);
        const float facing = a * 57.29578f;
        if (StandingGround(p) && ClearOfObjects(p, 3))
        {
            SpawnProp("Fortress2", {p.x + std::sin(a) * 1.5f, p.z + std::cos(a) * 1.5f}, facing);
        }
        Spawned men = SpawnGroup(TWest, unitId, FireTeam, {p.x - std::sin(a) * 2.f, p.z - std::cos(a) * 2.f}, 4, skill, firstType);
        Equip(men.group, night);
        Waypoints(men.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"; gpcampgroup "
                             "setFormDir " +
                                 Num(facing) + "; {_x stop true} forEach units gpcampgroup" +
                                 (callsign.empty() ? std::string()
                                                   : "; gpcampgroup setGroupId [\"" + callsign + "\", \"GroupColor0\"]"));
        s_spawned.push_back(std::move(men));
    };
    if (!field)
    {
        position(axis, OurGarrison, "", 1, 0.5f);
    }
    const int teams = s_mission.friendlySupport / FireTeam;
    for (int t = 0; t < teams; t++)
    {
        position(axis + (t == 0 ? -0.8f : 0.8f), -1, FireTeamCallsign(t), t * FireTeam, 0.7f);
    }

    // what the site has been strengthened with (the owner 12-29: UpgradeSite): sandbags
    // and more men; two machine guns; anti-tank men and a mortar behind it
    const int level = field ? 0 : UpgradeOf(s_state, s_mission.siteId);
    auto manned = [&](const Spawned& men, size_t i, Piece piece, Pos p, float facing)
    {
        if (i >= men.soldiers.size() || !men.soldiers[i])
        {
            return;
        }
        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(men.soldiers[i].GetLink())));
        // (a mortar's rounds are those called for: none to fire flat)
        Exec(std::string("gpcampmg = \"") + PieceClass(piece, Side::West) + "\" createVehicle " + ScriptPos(p) + "; gpcampmg setPos " +
             ScriptPos(p) + "; gpcampmg setDir " + Num(facing) + (piece == Piece::Mortar ? "; removeAllWeapons gpcampmg" : "") +
             "; gpcampman moveInGunner gpcampmg");
    };
    if (level >= 1)
    {
        position(axis + 0.45f, OurGarrison, "", 1, 0.55f);
    }
    for (int k = 0; level >= 2 && k < 2; k++)
    {
        const float a = axis + (k ? 0.25f : -0.3f);
        const float facing = a * 57.29578f;
        const Pos at = Nearest({objective.x + 65 * std::sin(a), objective.z + 65 * std::cos(a)}, 50,
                               [](Pos p) { return StandingGround(p) && ClearOfObjects(p, 3); });
        if (!StandingGround(at))
        {
            continue;
        }
        SpawnProp("GR_Sandbags", {at.x + std::sin(a) * 1.8f, at.z + std::cos(a) * 1.8f}, facing);
        Spawned gun = SpawnGroup(TWest, OurGarrison, 1, {at.x - std::sin(a) * 2, at.z - std::cos(a) * 2}, 1, 0.6f);
        Waypoints(gun.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"; gpcampgroup setFormDir " + Num(facing));
        manned(gun, 0, Piece::MachineGun, at, facing);
        s_spawned.push_back(std::move(gun));
    }
    s_siteMortar = SiteMortar();
    if (level >= 3)
    {
        const Pos front{objective.x + 50 * std::sin(axis - 0.1f), objective.z + 50 * std::cos(axis - 0.1f)};
        Spawned at4 = SpawnGroup(TWest, OurGarrison, 2, Nearest(front, 50, StandingGround), 4, 0.6f, 0, "SoldierWLAW");
        Waypoints(at4.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"; gpcampgroup setFormDir " +
                                 Num(axis * 57.29578f) + "; {_x stop true} forEach units gpcampgroup");
        s_spawned.push_back(std::move(at4));
        // (behind the site, in the open)
        const Pos tube = Nearest({objective.x - 70 * std::sin(axis), objective.z - 70 * std::cos(axis)}, 60,
                                 [](Pos p) { return StandingGround(p) && ClearOfObjects(p, 6); });
        Spawned crew = SpawnGroup(TWest, OurGarrison, 2, {tube.x - std::sin(axis) * 2, tube.z - std::cos(axis) * 2}, 2, 0.6f);
        Waypoints(crew.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setFormDir " + Num(axis * 57.29578f) +
                                  "; {_x stop true} forEach units gpcampgroup");
        manned(crew, 0, Piece::Mortar, tube, axis * 57.29578f);
        s_siteMortar.at = tube;
        s_siteMortar.crewed = !crew.soldiers.empty();
        s_siteMortar.gunner = crew.soldiers.empty() ? OLink<EntityAI>() : crew.soldiers[0];
        s_spawned.push_back(std::move(crew));
    }
    if (level > 0)
    {
        LOG_INFO(Mission, "Campaign: the site strengthened to level {} ({})", level, UpgradeName(level));
    }

    int left = std::min(attack->strength, budget);
    budget -= left;
    int g = 0;
    while (left > 0)
    {
        const int n = std::min(left, MaxGroupSize);
        const float a = axis + (g % 3 == 1 ? -0.4f : g % 3 == 2 ? 0.4f : 0.f);
        const float d = std::max(1000.f, Distance(attack->pos, objective)) + 150.f * g;
        const Pos at = Nearest({objective.x + d * std::sin(a), objective.z + d * std::cos(a)}, 150, StandingGround);
        // (the second group, once he has helicopters: flown in from another
        // side, dropped 400 m out)
        const bool flown = g == 1 && s_adapt.airlift >= 1;
        Spawned group = SpawnGroup(TEast, attack->id, n, at, 15, 0.5f);
        group.atObjective = true;
        if (flown)
        {
            const float side = axis + 1.3f;
            const Pos lzWant{objective.x + 400 * std::sin(side), objective.z + 400 * std::cos(side)};
            const Pos lz = Nearest(lzWant, 150, LandingGround);
            const Pos from{objective.x + 2500 * std::sin(side), objective.z + 2500 * std::cos(side)};
            if (SpawnLift(from, lz, from, group.soldiers, group.group,
                          "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"; gpcampwp = "
                          "gpcampgroup addWaypoint [" +
                              ScriptPos(objective) + ", 40]; gpcampwp setWaypointType \"SAD\"",
                          AirliftClassFor(s_adapt.airlift), TEast))
            {
                LOG_INFO(Mission, "Campaign: a counterattack group of {} flown in by {}", n,
                         AirliftClassFor(s_adapt.airlift));
            }
        }
        else
        {
            Walk(group, {Nearest(Away(objective, at, -80), 40, StandingGround)});
            s_walkers.back().reinforcing = true;
        }
        Waypoints(group.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"; gpcampgroup "
                               "setCombatMode \"RED\"");
        // (the first groups, in his trucks: dropped out of sight of the objective)
        if (g < trucks)
        {
            AIGroup* crew = nullptr;
            if (EntityAI* truck = SpawnEnemyVehicle("Ural", Nearest(Away(at, objective, 45), 40, StandingGround), objective, crew, 1))
            {
                for (const auto& man : group.soldiers)
                {
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                    Exec("gpcampman moveInCargo gpcampeveh");
                }
                const Pos drop = OutOfSightDrop(objective, at);
                Waypoints(crew, "gpcampgroup setBehaviour \"CARELESS\"; gpcampgroup setCombatMode \"BLUE\"; gpcampwp = "
                                "gpcampgroup addWaypoint [" +
                                    ScriptPos(drop) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
                s_enemyRides.push_back({OLink<EntityAI>(truck), OLink<AIGroup>(crew), group.soldiers, drop});
                LOG_INFO(Mission, "Campaign: a counterattack group of {} comes by truck", n);
            }
        }
        s_defendStart += n;
        LOG_INFO(Mission, "Campaign: a counterattack group of {} at {:.0f}, {:.0f} ({:.0f} m out)", n, at.x, at.z, d);
        s_spawned.push_back(std::move(group));
        left -= n;
        g++;
    }
    // its armour: in with the infantry, or (he has lost armour lately)
    // held back in overwatch, out of our infantry's reach
    int k = 0;
    for (const EnemyVehicle v : vehicles)
    {
        if (v == EnemyVehicle::Truck)
        {
            continue;
        }
        const float a = axis + (k % 2 ? -0.3f : 0.3f);
        const Pos at = Nearest({objective.x + 1200 * std::sin(a), objective.z + 1200 * std::cos(a)}, 150, StandingGround);
        AIGroup* crew = nullptr;
        if (EntityAI* veh = SpawnEnemyVehicle(EnemyVehicleClass(v), at, objective, crew, 3))
        {
            EnemyArmour armour;
            armour.vehicle = veh;
            armour.crew = crew;
            armour.kind = int(v);
            armour.home = at;
            armour.crewStart = 3;
            armour.mode = cautious ? ArmourMode::Overwatch : ArmourMode::Advance;
            armour.watch = OverwatchSpot(objective, at, v == EnemyVehicle::BMP1 ? 650.f : 900.f);
            Waypoints(crew, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"");
            LOG_INFO(Mission, "Campaign: a {} with the counterattack ({}), overwatch {:.0f} m out", EnemyVehicleName(v),
                     cautious ? "held back in overwatch" : "in with the infantry", Distance(armour.watch, objective));
            s_enemyArmour.push_back(armour);
            k++;
        }
    }
}

Entity* SpawnAsset(const char* cls, Pos p, float degrees); // (below)

// A moored object with its model's middle at `p`, the height of its origin
// `y`: exactly there (not set on the sea bed), its place given back.
EntityAI* Moor(const char* cls, Pos p, float y, float facing, Matrix4* placed = nullptr)
{
    Ref<Entity> veh = GLandscape && HaveVehicle(cls) ? NewNonAIVehicle(cls, nullptr) : nullptr;
    EntityAI* ai = dyn_cast<EntityAI>(veh.GetRef());
    if (!ai || !ai->GetShape())
    {
        LOG_WARN(Mission, "Campaign: no {} to moor", cls);
        return nullptr;
    }
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(facing), 0, std::cos(facing)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(p.x, y, p.z) + orient * ai->GetShape()->BoundingCenter());
    veh->SetTransform(transform);
    veh->Init(transform);
    GWorld->AddBuilding(veh);
    if (placed)
    {
        *placed = transform;
    }
    return ai;
}

// His missile ship and submarine where they lie, if they are in and by the
// mission area: the ship with its jetty to the shore, sentries on its deck and
// a missile man over them, its papers in the deckhouse. All at the sea's
// height now (the tide's few decimetres in a mission left out).
void SpawnMoorings()
{
    if (!GLandscape)
    {
        return;
    }
    const float sea = GLandscape->GetSeaLevel();
    const auto near = [](const CampaignState::Berth& b)
    { return Distance(b.pos, s_mission.centre) < s_mission.boundary + 1500; };
    if (MissileShipIn(s_state) && near(s_state.shipBerth))
    {
        const CampaignState::Berth& berth = s_state.shipBerth;
        s_ship = Moor(EnemyAssetClass(AssetKind::MissileShip), berth.pos, sea, berth.facing, &s_shipAt);
        // the jetty: sections from the gangway's foot till the ground is as high as it is
        const Pos foot = BrowFoot(berth), way = ShoreWay(berth);
        int sections = 0;
        for (float m = 0; s_ship && m < JettyLongest; m += 10)
        {
            Moor("GR_Jetty", {foot.x + way.x * (m + 4), foot.z + way.z * (m + 4)}, sea, std::atan2(way.x, way.z));
            sections++;
            if (GLandscape->SurfaceY(foot.x + way.x * (m + 9), foot.z + way.z * (m + 9)) >= sea + JettyTop)
            {
                break;
            }
        }
        const Shape* memory = s_ship ? s_ship->GetShape()->MemoryLevel() : nullptr;
        if (memory && memory->FindNamedSel("gp_papers") >= 0 && memory->FindNamedSel("gp_sam") >= 0)
        {
            const Vector3 papers = s_ship->GetShape()->MemoryPoint("gp_papers");
            const Vector3 sam = s_ship->GetShape()->MemoryPoint("gp_sam");
            if (s_mission.type == MissionType::Raid && Distance(berth.shore, s_mission.objective) < 200)
            {
                s_documentsAt = ToPos(s_ship->PositionModelToWorld(papers));
                s_hasDocuments = true;
            }
            const struct
            {
                const char* type;
                Vector3 at;
            } watch[] = {{"SoldierEB", papers + Vector3(0, 0, -6)},
                         {"SoldierEB", papers + Vector3(0, 0, -14)},
                         {"SoldierEAA", sam}};
            if (AIGroup* crew = NewGroup(TEast, berth.shore))
            {
                const Pos ashore = Nearest(berth.shore, 200, StandingGround);
                std::string orders;
                for (const auto& w : watch)
                {
                    ::CreateUnit(crew, w.type, ToVector(ashore), "", 0.6f, RankPrivate);
                    const Vector3 p = s_ship->PositionModelToWorld(w.at);
                    const std::string man = "((units gpcampgroup) select " + std::to_string(&w - watch) + ")";
                    orders += man + " setPosASL [" + Num(p.X()) + ", " + Num(p.Z()) + ", " + Num(p.Y() + 0.1f) + "]; " + man +
                              " disableAI \"MOVE\"; " + man + " setUnitPos \"UP\"; ";
                }
                Waypoints(crew, orders + "gpcampgroup setBehaviour \"SAFE\"; gpcampgroup setCombatMode \"RED\"");
            }
        }
        LOG_INFO(Mission, "Campaign: his missile ship {} at {:.0f}, {:.0f}, sea {:.1f}, {} jetty sections",
                 s_ship ? "moored" : "not made", berth.pos.x, berth.pos.z, sea, sections);
    }
    if (SubmarineIn(s_state) && near(s_state.subBerth))
    {
        const CampaignState::Berth& berth = s_state.subBerth;
        s_sub = Moor(EnemyAssetClass(AssetKind::Submarine), berth.pos, sea, berth.facing, &s_subAt);
        LOG_INFO(Mission, "Campaign: his submarine {} at {:.0f}, {:.0f} (grid {})", s_sub ? "moored" : "not made",
                 berth.pos.x, berth.pos.z, GridText8(berth.pos));
    }
}

// A heavy round (the battery's, or an A-10's bomb) landing at `p`: on the
// submarine or close by its hull, it tells.
void HeavyRoundAt(Pos p)
{
    if (!s_sub || s_subSinking >= 0)
    {
        return;
    }
    const CampaignState::Berth& b = s_state.subBerth;
    const float dx = p.x - b.pos.x, dz = p.z - b.pos.z;
    const float along = dx * std::sin(b.facing) + dz * std::cos(b.facing);
    const float across = dx * std::cos(b.facing) - dz * std::sin(b.facing);
    if (std::fabs(along) < SubHalfLength + 5 && std::fabs(across) < 14)
    {
        s_subHits++;
        LOG_INFO(Mission, "Campaign: a heavy round on the submarine ({} of {})", s_subHits, SubHitsToSink);
        if (s_subHits == SubHitsToSink)
        {
            GWorld->GetGameState()->VarSet("gpcampsub", GameValueExt(static_cast<Object*>(s_sub.GetLink())));
            Exec("gpcampsub setDammage 1");
        }
    }
}

// The wrecks going down: a minute and a half, listing, the stern first.
void UpdateMoorings()
{
    // an A-10 asked onto the submarine's grid: its bombs, as it comes over
    for (Aircraft& air : s_aircraft)
    {
        if (!s_sub || s_subSinking >= 0 || s_subHits >= SubHitsToSink || air.cas != int(CasAircraft::A10) || air.lost ||
            !air.heli || Distance(ToPos(air.heli->Position()), s_state.subBerth.pos) > 350 ||
            std::none_of(air.askedAt.begin(), air.askedAt.end(),
                         [](Pos p) { return Distance(p, s_state.subBerth.pos) < 200; }))
        {
            continue;
        }
        const CampaignState::Berth& b = s_state.subBerth;
        for (const float along : {-20.f, 0.f, 20.f})
        {
            const Pos p{b.pos.x + std::sin(b.facing) * along, b.pos.z + std::cos(b.facing) * along};
            FireRound(p, Round::HE, false, true);
            HeavyRoundAt(p);
        }
        LOG_INFO(Mission, "Campaign: the A-10's bombs on the submarine");
    }
    const auto sink = [](const OLink<EntityAI>& ship, const Matrix4& at, float& since, float deep)
    {
        if (!ship || !ship->IsDammageDestroyed())
        {
            return;
        }
        if (since < 0)
        {
            since = s_clock;
        }
        const float t = std::min((s_clock - since) / 90, 1.f);
        const float list = 0.35f * t, trim = 0.10f * t;
        Matrix3 turn;
        turn.SetUpAndDirection(at.DirectionUp() * std::cos(list) + at.DirectionAside() * std::sin(list),
                               at.Direction() * std::cos(trim) + VUp * std::sin(trim));
        Matrix4 now;
        now.SetOrientation(turn);
        now.SetPosition(at.Position() - VUp * (deep * t * t));
        if (t < 1)
        {
            ship->Move(now);
        }
    };
    sink(s_ship, s_shipAt, s_shipSinking, 7);
    sink(s_sub, s_subAt, s_subSinking, 9);
}
// One group of a garrison's out on its own (PatrolPlan): walking its rounds, or
// lying up with the ways in in view; `alert`: expecting us, all of them lie
// where they are and watch their arcs.
void SpawnPatrolGroup(int unitId, const PatrolGroup& g, float skill, bool alert, bool night)
{
    const Pos at = g.loop.empty() || alert ? g.home : g.loop.front();
    Spawned spawned = SpawnGroup(TEast, unitId, g.men, at, g.role == PatrolRole::OffDuty ? 2.f : 3.f, skill);
    if (!spawned.group)
    {
        return;
    }
    spawned.role = g.role;
    spawned.home = g.home;
    spawned.hasHome = true;
    spawned.atObjective = g.role == PatrolRole::OffDuty;
    Equip(spawned.group, night);
    if (g.role == PatrolRole::OffDuty && !alert)
    {
        // sitting, facing each other
        OffDutyMen off;
        off.group = spawned.group;
        off.men = spawned.soldiers;
        off.at = g.home;
        Waypoints(spawned.group, "gpcampgroup setBehaviour \"SAFE\"; {_x stop true} forEach units gpcampgroup");
        for (size_t i = 0; i < off.men.size(); i++)
        {
            const float a = 6.2831853f * i / std::max<size_t>(1, off.men.size());
            CampMan man;
            man.man = off.men[i];
            man.place = {{g.home.x + 1.7f * std::sin(a), g.home.z + 1.7f * std::cos(a)}, a * 57.29578f + 180};
            man.rest = 1;
            if (man.man)
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.man.GetLink())));
                Exec("gpcampman setPos " + ScriptPos(man.place.at));
                SettleCampMan(man);
            }
        }
        s_offDuty.push_back(std::move(off));
    }
    else if (g.role == PatrolRole::Post || alert)
    {
        WatchArcs(spawned.group, spawned.soldiers, g.facing, g.role == PatrolRole::Post ? 50.f : 120.f);
        if (g.role == PatrolRole::OffDuty)
        {
            OffDutyMen off;
            off.group = spawned.group;
            off.men = spawned.soldiers;
            off.at = g.home;
            off.watching = true;
            s_offDuty.push_back(std::move(off));
        }
    }
    else
    {
        std::vector<Pos> loop = g.loop;
        std::rotate(loop.begin(), loop.begin() + 1, loop.end());
        Walk(spawned, loop);
        s_walkers.back().easy = true;
    }
    s_spawned.push_back(std::move(spawned));
}

// The garrison's men not at the objective itself: how many of `men` went.
int SpawnPatrols(int unitId, int men, float skill, bool night)
{
    std::vector<Pos> ways;
    for (const RoadLink& road : s_state.roads)
    {
        const int other = road.a == s_mission.siteId ? road.b : road.b == s_mission.siteId ? road.a : -1;
        if (const Site* to = other >= 0 ? s_state.FindSite(other) : nullptr)
        {
            ways.push_back(to->pos);
        }
    }
    // (the one from our side first)
    const Site* ours = NearestOwnedSite(s_mission.objective, Side::West, -1);
    if (ours)
    {
        std::sort(ways.begin(), ways.end(), [&](Pos a, Pos b) { return Distance(a, ours->pos) < Distance(b, ours->pos); });
        if (ways.empty())
        {
            ways.push_back(ours->pos);
        }
    }
    std::vector<Pos> taken;
    for (const FieldPosition& p : s_state.positions)
    {
        taken.push_back(p.pos);
    }
    const bool alert = DefenceAlert(s_state, s_mission.objective, s_mission.start);
    const uint32_t seed = (s_state.seed ^ uint32_t(unitId) * 2654435761u ^ uint32_t(s_state.turn + 1) * 40503u) | 1;
    const IslandGround ground;
    int out = 0, groups = 0;
    for (const PatrolGroup& g : PlanPatrols(ground, SplitGarrison(men, s_mission.landing), s_mission.objective,
                                            s_mission.insertion, ways, taken, seed))
    {
        SpawnPatrolGroup(unitId, g, skill, alert, night);
        out += g.men;
        groups++;
        LOG_INFO(Mission, "Campaign: {} of {} at grid {} ({:.0f} m from the objective{})",
                 g.role == PatrolRole::Square   ? "a garrison patrol"
                 : g.role == PatrolRole::Post   ? "a makeshift post"
                 : g.role == PatrolRole::Roving ? "a roving patrol"
                                                : "men off duty",
                 g.men, GridText(g.home), Distance(g.home, s_mission.objective), alert ? ", on alert" : "");
    }
    return out;
}

// The objective's garrison (s_mission.siteId at s_mission.objective, the way
// in from s_mission.insertion).
void SpawnObjectiveGarrison(int& budget, bool night)
{
    if (s_mission.positionId >= 0)
    {
        return; // (a field position: SpawnPositions)
    }
    // his HQ assets at the site (EnemyAssets): the command post Ural set up,
    // the BRM-1K with its radar up and its crew aboard, each where intel puts
    // it (on clear, level ground near there); destroyed, his radio net or his
    // reinforcements suffer for a while
    for (const Asset& a : EnemyAssetsAt(s_state, s_mission.siteId))
    {
        if (a.kind == AssetKind::MissileShip || a.kind == AssetKind::Submarine)
        {
            // (moored: SpawnMoorings)
            if (s_mission.type == MissionType::Raid && a.id == s_mission.raidAsset)
            {
                Marker("gpc_raid", a.pos, "Destroy", "ColorRed",
                       a.kind == AssetKind::Submarine ? "Submarine: grid " + GridText8(a.pos) : std::string("Missile ship"));
            }
            continue;
        }
        const Pos at = Nearest(a.pos, 150, [](Pos q) { return StandingGround(q) && ClearOfObjects(q, 7); });
        const Pos p = StandingGround(at) ? at : a.pos;
        const float facing = std::atan2(s_mission.insertion.x - p.x, s_mission.insertion.z - p.z) * 57.29578f;
        if (a.kind == AssetKind::CommandPost)
        {
            if (Entity* post = SpawnAsset(EnemyAssetClass(a.kind), p, facing))
            {
                s_hqPost = dyn_cast<EntityAI>(post);
            }
        }
        else if (a.kind == AssetKind::Scud)
        {
            if (Entity* scud = SpawnAsset(EnemyAssetClass(a.kind), p, facing))
            {
                s_hqScud = dyn_cast<EntityAI>(scud);
            }
        }
        else if (a.kind == AssetKind::Commander)
        {
            // General Guba and his bodyguards, holding by his HQ
            const Unit* garrison = s_state.GarrisonOf(s_mission.siteId);
            static const std::vector<const char*> party = {"GeneralE", "SoldierEB", "SoldierEB", "SoldierEMG"};
            Spawned guards = SpawnGroup(TEast, garrison ? garrison->id : 0, int(party.size()), p, 6, 0.8f, 0, nullptr,
                                        &party);
            guards.atObjective = true;
            if (!guards.soldiers.empty())
            {
                s_guba = guards.soldiers.front();
                s_gubaSpawned = true;
                s_gubaGuards.assign(guards.soldiers.begin() + 1, guards.soldiers.end());
            }
            if (AIGroup* g = guards.group)
            {
                Waypoints(g, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"");
            }
            s_spawned.push_back(std::move(guards));
        }
        else
        {
            AIGroup* crew = nullptr;
            if (EntityAI* recon = SpawnEnemyVehicle(EnemyAssetClass(a.kind), p, s_mission.insertion, crew, 3))
            {
                if (Transport* t = dyn_cast<Transport>(recon); t && t->CanDeploy())
                {
                    t->SetDeployed(true);
                }
                s_hqRecon = recon;
            }
        }
        if (s_mission.type == MissionType::Raid && a.id == s_mission.raidAsset)
        {
            Marker("gpc_raid", p, a.kind == AssetKind::Commander ? "Destroy" : "Destroy", "ColorRed",
                   a.kind == AssetKind::Commander ? std::string("General Guba: take him alive or kill him")
                                                  : std::string("Raid target: ") + EnemyAssetName(a.kind));
        }
        LOG_INFO(Mission, "Campaign: his {} placed ({})", EnemyAssetName(a.kind), (s_hqPost || s_hqRecon) ? "ok" : "failed");
    }
    // the objective's garrison: in a town in groups of up to 8 round it; on
    // open ground an outpost with tents and sandbags, sentries walking round it
    if (const Unit* garrison = s_state.GarrisonOf(s_mission.siteId))
    {
        const Site* site = s_state.FindSite(s_mission.siteId);
        const bool outpost = site && site->kind != SiteKind::City && site->kind != SiteKind::Capital;
        int left = std::min(garrison->strength, 24);
        budget -= left;
        // a sniper's: the officer walking about the middle of it with two men
        if (s_mission.officer && left >= 3)
        {
            static const std::vector<const char*> party = {"OfficerE", "SoldierEB", "SoldierEB"};
            Spawned staff = SpawnGroup(TEast, garrison->id, int(party.size()), s_mission.objective, 5, 0.5f, 0, nullptr, &party);
            staff.atObjective = true;
            if (!staff.soldiers.empty())
            {
                s_officer = staff.soldiers.front();
                s_officerSpawned = true;
            }
            Walk(staff, Circle(s_mission.objective, 30, 4));
            s_spawned.push_back(std::move(staff));
            left -= 3;
        }
        std::vector<Post> posts;
        if (outpost)
        {
            posts = BuildOutpost(s_mission.objective, s_mission.insertion);
            if (left >= 4)
            {
                Spawned sentries = SpawnGroup(TEast, garrison->id, 2, Away(s_mission.objective, s_mission.insertion, -45),
                                              4, 0.5f);
                sentries.atObjective = true;
                Walk(sentries, Circle(s_mission.objective, 45, 4));
                s_spawned.push_back(std::move(sentries));
                left -= 2;
            }
        }
        // a town's observation post, on a hill overlooking it: by chance
        // (half the time, the same for a town on the same turn) when there is
        // one, 3 of the garrison prone behind sandbags watching the way in;
        // if they make the team out, the garrison is warned
        // (not on the landing: fewer of his out in the woods and hills; the owner 12-14)
        if (site && site->kind != SiteKind::Hill && !s_mission.landing)
        {
            const Pos* hill = nullptr;
            const float townY = GLandscape->SurfaceY(s_mission.objective.x, s_mission.objective.z);
            float best = 0;
            for (const Site& h : s_state.sites)
            {
                const float d = Distance(h.pos, s_mission.objective);
                if (h.kind != SiteKind::Hill || h.id == s_mission.siteId || d < ObservationPostNear ||
                    d > ObservationPostFar || h.owner == Side::West || s_state.GarrisonOf(h.id))
                {
                    continue;
                }
                const float above = GLandscape->SurfaceY(h.pos.x, h.pos.z) - townY;
                if (above >= ObservationPostAbove && (!hill || d < best))
                {
                    hill = &h.pos;
                    best = d;
                }
            }
            const uint32_t roll =
                (s_state.seed ^ uint32_t(s_mission.siteId) * 2654435761u ^ uint32_t(s_state.turn) * 40503u) >> 7;
            if (hill && left >= 6 && roll % 2 == 0)
            {
                const Pos at = Nearest(*hill, 60, StandingGround);
                const float facing = std::atan2(s_mission.insertion.x - at.x, s_mission.insertion.z - at.z) * 57.29578f;
                const float a = facing / 57.29578f;
                SpawnProp("Fortress2", {at.x + std::sin(a) * 1.5f, at.z + std::cos(a) * 1.5f}, facing);
                Spawned post = SpawnGroup(TEast, garrison->id, 3, at, 3, 0.5f);
                Waypoints(post.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setFormDir " + Num(facing) +
                                          "; {_x setUnitPos \"DOWN\"; _x stop true} forEach units gpcampgroup");
                if (!post.soldiers.empty() && post.soldiers[0])
                {
                    GiveWeapon(post.soldiers[0].GetLink(), "Binocular");
                }
                LOG_INFO(Mission, "Campaign: an observation post on the hill {:.0f} m from the objective",
                         Distance(at, s_mission.objective));
                s_spawned.push_back(std::move(post));
                left -= 3;
            }
        }
        // a town on guard (2 towns or more taken): strongpoints at its edge
        if (site && site->kind != SiteKind::Hill && EnemyPosture(s_state) >= 1 && left >= 6)
        {
            const bool big = site->kind == SiteKind::City || site->kind == SiteKind::Capital || site->features;
            left -= BuildStrongpoints(*garrison, big ? 3 : 2, std::min(left - 4, big ? 6 : 4));
        }
        // patrols on squares of their own, posts watching the ways in, men off
        // duty a little way off (the owner 12-29: PatrolPlan); the rest here
        left -= SpawnPatrols(garrison->id, left, garrison->morale < 1 ? 0.38f : 0.5f, night);
        int g = 0;
        while (left > 0)
        {
            // (the first manning an outpost's sandbags; the others small)
            const int n = std::min(left, g == 0 && !posts.empty() ? MaxGroupSize : left == 5 ? 3 : 4);
            const float a = 2.1f * g;
            const Pos at{s_mission.objective.x + 50.f * g * std::cos(a),
                         s_mission.objective.z + 50.f * g * std::sin(a)};
            // (cut off from its supplies: worse)
            Spawned spawned = SpawnGroup(TEast, garrison->id, n, at, outpost ? 18.f : 40.f, garrison->morale < 1 ? 0.38f : 0.5f);
            spawned.atObjective = true;
            Waypoints(spawned.group, "gpcampgroup setBehaviour \"SAFE\"; gpcampgroup setFormDir " +
                                         Num(std::atan2(s_mission.insertion.x - at.x, s_mission.insertion.z - at.z) *
                                             57.29578f));
            // the first group mans the sandbagged positions (its leader stays
            // in the middle, the rest round him)
            for (size_t k = 0; g == 0 && k < posts.size() && k + 1 < spawned.soldiers.size(); k++)
            {
                GWorld->GetGameState()->VarSet("gpcampman",
                                               GameValueExt(static_cast<Object*>(spawned.soldiers[k + 1].GetLink())));
                Exec("gpcampman setPos " + ScriptPos(posts[k].at) + "; gpcampman setDir " + Num(posts[k].dir) +
                     "; gpcampman stop true");
            }
            // and the next ones sit at the TV table, off duty
            for (size_t k = 0; g == 0 && k < s_seats.size() && k + 1 + posts.size() < spawned.soldiers.size(); k++)
            {
                GWorld->GetGameState()->VarSet(
                    "gpcampman", GameValueExt(static_cast<Object*>(spawned.soldiers[k + 1 + posts.size()].GetLink())));
                Exec("gpcampman setPos " + ScriptPos(s_seats[k].at) + "; gpcampman setDir " + Num(s_seats[k].dir) +
                     "; gpcampman stop true; gpcampman switchMove \"EffectStandSitDown\"");
            }
            s_spawned.push_back(std::move(spawned));
            left -= n;
            g++;
        }
    }
}

// His radar BRM-1K in the mission area (MissionOffer::radarId; the owner 12-08):
// deployed in a clearing in the woods where it is, its radar up, its lights
// out; a close guard of six of his better men walking in and out round it,
// a second patrol of four further out, and now and then an NSV dug in
// facing the way we come. At night they have NVGs and two night scopes a
// group. Reported, it is marked on the map.
void SpawnRadar(bool night)
{
    const Radar* radar = FindRadar(s_state, s_mission.radarId);
    if (!radar)
    {
        return;
    }
    const Pos at = Nearest(radar->pos, 150, [](Pos q) { return StandingGround(q) && ClearOfObjects(q, 6); });
    const Pos p = StandingGround(at) ? at : radar->pos;
    s_radarAt = p;
    AIGroup* crew = nullptr;
    if (EntityAI* brm = SpawnEnemyVehicle(EnemyAssetClass(AssetKind::CommandTrack), p, s_mission.insertion, crew, 3))
    {
        if (Transport* t = dyn_cast<Transport>(brm); t && t->CanDeploy())
        {
            t->SetDeployed(true);
        }
        brm->SetPilotLight(false);
        s_radar = brm;
        s_radarCrew = crew;
        Waypoints(crew, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"YELLOW\"");
    }
    static const std::vector<const char*> close = {"SoldierESaboteurPipe", "SoldierESaboteurPipe", "SoldierESaboteurPipe",
                                                   "SoldierESaboteurPipe", "SoldierESniper", "SoldierESaboteurPipe"};
    static const std::vector<const char*> outer = {"SoldierESaboteurPipe", "SoldierESaboteurPipe", "SoldierESaboteurPipe",
                                                   "SoldierESniper"};
    const float facing = std::atan2(s_mission.insertion.x - p.x, s_mission.insertion.z - p.z);
    // in and out: a star round it
    std::vector<Pos> star;
    for (int k = 0; k < 6; k++)
    {
        const float a = facing + k * 1.0472f, r = k % 2 ? 160.f : 35.f;
        star.push_back(Nearest({p.x + r * std::sin(a), p.z + r * std::cos(a)}, 30, StandingGround));
    }
    const int id = RadarGuards + radar->id;
    Spawned inner = SpawnGroup(TEast, id, int(close.size()), {p.x + 12, p.z}, 5, 0.85f, 0, nullptr, &close);
    Spawned patrol = SpawnGroup(TEast, id, int(outer.size()), Nearest(star[1], 40, StandingGround), 5, 0.85f, 0, nullptr,
                                &outer);
    for (Spawned* g : {&inner, &patrol})
    {
        if (!g->group)
        {
            continue;
        }
        Walk(*g, g == &inner ? star : Circle(p, 280, 7));
        Waypoints(g->group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"YELLOW\"");
        if (night)
        {
            Equip(g->group, true);
            int scopes = 0;
            for (const auto& man : g->soldiers)
            {
                if (scopes < 2 && Alive(man) && std::string((const char*)man->GetType()->GetName()) != "SoldierESniper")
                {
                    WeaponSelect::ReplaceWeapon(man.GetLink(), false, "GR_AK74_n", 6);
                    scopes++;
                }
            }
        }
    }
    // the NSV, half the time
    if (radar->id % 2 == 1)
    {
        const Pos mg = Nearest({p.x + 30 * std::sin(facing), p.z + 30 * std::cos(facing)}, 20, StandingGround);
        Spawned gunner = SpawnGroup(TEast, id, 1, mg, 1, 0.85f, 0, "SoldierESaboteurPipe");
        if (!gunner.soldiers.empty() && gunner.soldiers[0] && DryLand(mg))
        {
            SpawnProp("Fortress2", {mg.x + 1.5f * std::sin(facing), mg.z + 1.5f * std::cos(facing)}, facing * 57.29578f);
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(gunner.soldiers[0].GetLink())));
            Exec("gpcampmg = \"GR_NSV\" createVehicle " + ScriptPos(mg) + "; gpcampmg setPos " + ScriptPos(mg) +
                 "; gpcampmg setDir " + Num(facing * 57.29578f) + "; gpcampman moveInGunner gpcampmg");
            if (night)
            {
                Equip(gunner.group, true);
            }
        }
        s_spawned.push_back(std::move(gunner));
    }
    s_spawned.push_back(std::move(inner));
    s_spawned.push_back(std::move(patrol));
    if (s_mission.radarReported)
    {
        Marker("gpc_radar", radar->pos, "Destroy", "ColorRed",
               s_mission.type == MissionType::Assault ? "Radar BRM-1K: capture it (secondary)" : "Radar BRM-1K (reported)");
    }
    LOG_INFO(Mission, "Campaign: his radar BRM-1K {} at {:.0f}, {:.0f} ({:.0f} m from its grid), guarded{}",
             s_radar ? "placed" : "failed", p.x, p.z, Distance(p, radar->pos), radar->id % 2 == 1 ? ", an NSV" : "");
}

// The rest of the mission area lived in (the owner 12-10: "populate the enemy units
// in nearby towns, add patrols"): each town of his in it without a garrison
// of the campaign's held by a few men, a patrol walking round it. (The
// patrols in the woods and fields are the objective's and his patrol camps'
// own now: SpawnPatrols, SpawnPositions; the owner 12-29.) Their ids are past the
// campaign's units' (TownGuards): their losses count for nothing in them.
constexpr int TownGuards = 2000000;
constexpr float TownReach = 300;        // towns this far past the area's edge too
void SpawnAreaPopulation(int& budget, bool night)
{
    int towns = 0;
    for (const Site& site : s_state.sites)
    {
        if (budget <= 3 || site.owner != Side::East || site.kind == SiteKind::Hill || site.id == s_mission.siteId ||
            std::find(s_mission.stages.begin(), s_mission.stages.end(), site.id) != s_mission.stages.end() ||
            Distance(site.pos, s_mission.centre) > s_mission.boundary + TownReach ||
            Distance(site.pos, s_mission.insertion) < 500 || s_state.GarrisonOf(site.id))
        {
            continue;
        }
        const int held = site.kind == SiteKind::Capital || site.kind == SiteKind::City ? 6
                         : site.kind == SiteKind::Village                              ? 4
                                                                                       : 3;
        const int n = std::min(held, budget);
        budget -= n;
        Spawned guard = SpawnGroup(TEast, TownGuards + site.id, n, site.pos, 35, 0.45f);
        if (guard.group)
        {
            Waypoints(guard.group, "gpcampgroup setBehaviour \"SAFE\"");
            if (night)
            {
                Equip(guard.group, true);
            }
        }
        s_spawned.push_back(std::move(guard));
        const int m = std::min(3, budget);
        if (m >= 2)
        {
            budget -= m;
            Spawned round = SpawnGroup(TEast, TownGuards + site.id, m, Nearest({site.pos.x + 150, site.pos.z}, 40, StandingGround),
                                       8, 0.45f);
            if (round.group)
            {
                Walk(round, Circle(site.pos, 180, 5));
                s_walkers.back().easy = true;
                round.role = PatrolRole::Square;
                round.home = site.pos;
                round.hasHome = true;
                if (night)
                {
                    Equip(round.group, true);
                }
            }
            s_spawned.push_back(std::move(round));
        }
        towns++;
    }
    LOG_INFO(Mission, "Campaign: the area lived in: {} towns held ({} m across)", towns, int(s_mission.boundary * 2));
}

float s_stoppageWest = 1, s_stoppageEast = 1;

void BuildMission()
{
    s_stoppageWest = AreaStoppageFactor(s_state, s_mission.objective, Side::West);
    s_stoppageEast = AreaStoppageFactor(s_state, s_mission.objective, Side::East);
    LOG_INFO(Mission, "Campaign: weapons stop {:.2f}x as often for us, {:.2f}x for the enemy (supply, morale)",
             s_stoppageWest, s_stoppageEast);
    s_spawned.clear();
    s_ourGroupGone.clear();
    s_defendStart = 0;
    s_defendSince = s_lastAttackerNear = s_clock;
    s_defendPushes = 0;
    s_objectiveLostSince = -1;
    s_lifts.clear();
    s_aircraft.clear();
    s_ourAirAt = s_enemyAirAt = -1;
    s_ourAirSent = s_enemyAirSent = false;
    s_crew.clear();
    s_crewState.clear();
    s_missionStartClock = s_clock;
    s_onGround = true;
    s_convoys.clear();
    s_squadArmour = SquadArmour();
    s_squads.clear();
    s_jumpers.clear();
    s_shockUntil = -1;
    s_m2Phase = M2Phase::None;
    s_m2 = Squad();
    ResetContactReports();
    s_radioOffered = false;
    s_fallBackOffered = false;
    s_withdrawOffered = s_withdrawing = false;
    s_withdrawSite = -1;
    s_fallingBack = false;
    s_assaulting = false;
    s_assaultMusic = false;
    s_hasDocuments = s_documentsTaken = false;
    s_hqPost = nullptr;
    s_hqRecon = nullptr;
    s_radar = nullptr;
    s_radarCrew = nullptr;
    s_radarSpotted = s_radarIntel = s_radarCaptured = s_radarCalled = false;
    s_radarFightSince = -1;
    s_radarLastSeen = -1000;
    s_radarNextConverge = 0;
    s_hqScud = nullptr;
    s_ship = nullptr;
    s_sub = nullptr;
    s_shipSinking = s_subSinking = -1;
    s_shipLauncherOut[0] = s_shipLauncherOut[1] = false;
    s_shipCharges = s_shipShells = 0;
    s_subHits = 0;
    s_guba = nullptr;
    s_officer = nullptr;
    s_officerSpawned = false;
    s_siteMortar = SiteMortar();
    s_mortarCall = false;
    s_gubaGuards.clear();
    s_gubaTaken = s_gubaSpawned = false;
    s_nearObjectiveSince = -1;
    s_lastDefendersShown = false;
    s_walkers.clear();
    s_camps.clear();
    s_offDuty.clear();
    s_campPapers.clear();
    s_campPapersTaken = false;
    s_teamSeenTime = -1000;
    s_nextChase = s_nextLook = 0;
    s_entrances.clear();
    s_mortarPits.clear();
    s_alerted = false;
    s_playerEngaged = false;
    s_flareSpotted = -1;
    s_flareSuspected = -1;
    s_nextFlare = 0;
    s_flaresCalled = 0;
    s_flaresFired.clear();
    s_nextShare = 0;
    s_playerFireHandled = Glob.time.toFloat();
    s_collapsed = false;
    s_routed = false;
    s_secondaryDone = false;
    s_stage = s_stagesTaken = 0;
    s_stageSince = s_clock;
    s_forceStart = 0;
    s_reserveSent = 0;
    s_reserveOrder = -1;
    s_reserveDue = 0;
    {
        const Unit* reserve = IsOffensive(s_mission) ? s_state.FindUnit(s_mission.reserveUnitId) : nullptr;
        s_reserveLeft = reserve ? reserve->strength : 0;
    }
    s_seats.clear();
    s_sightingMarkers = 0;
    s_radioStartAt = -1;
    s_radioHoldSent = s_warnedOut = s_radioAloneSent = false;
    s_grStartAt = -1;
    s_grStartPart = 0;
    s_grStartFirst = nullptr;
    s_nextChatter = 0;
    Exec("showRadio true"); // the radio on the map: the fire teams' call is on it
    // the stock callsigns, which the radio lines name: the team Alpha (the
    // player Alpha One), the fire teams Bravo and Charlie
    Exec(std::string("group player setGroupId [\"") + PlayerCallsign + "\", \"GroupColor0\"]");
    // the template mission has only West units: the East needs its side,
    // friends with itself (its soldiers shot each other without this)
    if (!GWorld->GetCenter(TEast))
    {
        Exec("createCenter east");
    }
    Exec("east setFriend [east, 1]; east setFriend [civilian, 1]; east setFriend [west, 0]; "
         "west setFriend [east, 0]; west setFriend [west, 1]");
    s_reconSeen = false;
    s_reportOpen = false;
    s_reportRows.clear();
    s_reportError.clear();
    s_report.clear();
    s_history.clear();
    s_nextSnapshot = 0;
    // the recon report: radio Bravo (on the map's radio), and the action menu
    if (s_mission.type == MissionType::Recon)
    {
        Exec("gpcampreport = false; gpcamprtrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.insertion) +
             "]; gpcamprtrig setTriggerActivation [\"BRAVO\", \"PRESENT\", true]; gpcamprtrig setTriggerText "
             "\"Recon report\"; gpcamprtrig setTriggerStatements [\"this\", \"gpcampreport = true\", \"\"]; "
             "2 setRadioMsg \"Recon report\"; player addAction [\"Recon report\", \"gpcampreport.sqs\"]");
    }
    else
    {
        Exec("gpcampreport = false; 2 setRadioMsg \"NULL\"");
    }
    // the battery bought: the call for fire on the map's radio (Charlie), and
    // the action menu
    s_fires.clear();
    s_fireOpen = false;
    s_fireLeft = s_mission.artillery ? ArtilleryMissions : 0;
    if (s_mission.artillery)
    {
        Exec("gpcampfire = false; gpcampftrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.insertion) +
             "]; gpcampftrig setTriggerActivation [\"CHARLIE\", \"PRESENT\", true]; gpcampftrig setTriggerText "
             "\"Call for fire\"; gpcampftrig setTriggerStatements [\"this\", \"gpcampfire = true\", \"\"]; "
             "3 setRadioMsg \"Call for fire\"; player addAction [\"Call for fire\", \"gpcampfire.sqs\"]");
    }
    else
    {
        Exec("gpcampfire = false; 3 setRadioMsg \"NULL\"");
    }
    Exec("gpcampmortar = false; 5 setRadioMsg \"NULL\"");
    s_casUsed = 0;
    s_casOpen = false;
    s_casRows.clear();
    ResetMedevac();
    if (s_mission.casBought)
    {
        Exec("gpcampcas = false; gpcampctrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.insertion) +
             "]; gpcampctrig setTriggerActivation [\"DELTA\", \"PRESENT\", true]; gpcampctrig setTriggerText "
             "\"CAS request\"; gpcampctrig setTriggerStatements [\"this\", \"gpcampcas = true\", \"\"]; "
             "4 setRadioMsg \"CAS request\"; player addAction [\"CAS request\", \"gpcampcas.sqs\"]");
    }
    else
    {
        Exec("gpcampcas = false; 4 setRadioMsg \"NULL\"");
    }
    // the mission goes in at its hour on the campaign clock
    const DateTime when = ClockAt(s_state, s_mission.start);
    GWorld->SetDate(when.year, when.month, when.day, when.hour, when.minute);
    // the weather on the campaign clock, and how it turns over the next hour
    const Weather sky = WeatherAt(s_state, s_mission.start);
    const Weather later = WeatherAt(s_state, s_mission.start + 60);
    Exec("0 setOvercast " + Num(sky.overcast) + "; 0 setFog " + Num(sky.fog) + "; 0 setRain " + Num(sky.rain) +
         "; 3600 setOvercast " + Num(later.overcast) + "; 3600 setFog " + Num(later.fog));
    LOG_INFO(Mission, "Campaign: weather {} (overcast {:.2f}, fog {:.2f}, rain {:.2f})", WeatherText(sky), sky.overcast,
             sky.fog, sky.rain);
    s_missionStartTime = GameSeconds();
    const bool night = when.hour >= 20 || when.hour < 6;
    s_night = night;
    Equip(s_playerGroup, night);
    // the rifle squad's call: not on offer until it is in position
    Exec("gpcampgo = false; gpcampact = -1; 1 setRadioMsg \"NULL\"");

    // the team goes in as planned: flown in (the Black Hawks come from 2.5 km
    // out, on the side away from the objective, and leave the same way),
    // driven in, or on foot from the insertion point; the mission's radio
    // calls once it is on the ground
    // (put down on the objective itself: in from our side all the same)
    const Pos goesIn = s_mission.insertion, ourSide = GroundWayIn(s_mission);
    const Pos from = LandsHot(s_mission) ? Away(goesIn, {2 * goesIn.x - ourSide.x, 2 * goesIn.z - ourSide.z}, 2500)
                                         : Away(goesIn, s_mission.objective, 2500);
    const InsertionPlan insertion = MissionInsertion(s_mission);
    // with no road in, a ride in costs more
    s_mission.rideCost = s_mission.roadIn || s_mission.landing ? 0
                         : RideStays(insertion.ride)            ? TrackedRideCost
                         : insertion.ride == Ride::Blackhawk || RideJumps(insertion.ride) ? AirliftRideCost
                                                                : 0;
    LOG_INFO(Mission, "Campaign: {}", InsertionText(insertion, TeamMen()));
    const bool jump = insertion.ride == Ride::BlackhawkJump;
    if ((insertion.ride == Ride::Blackhawk || jump) && SpawnLift(from, goesIn, from, s_team, nullptr, "", nullptr, TWest, jump))
    {
        s_onGround = false;
        if (EscortGoes(s_mission, insertion.ride))
        {
            SpawnEscort(from);
        }
    }
    else if (insertion.ride == Ride::PlaneJump)
    {
        s_onGround = false;
        s_jumpers = s_team;
        DropFromPlane(s_team, goesIn, std::atan2(goesIn.x - from.x, goesIn.z - from.z));
    }
    else if (insertion.ride == Ride::Boats && SpawnBoats(s_team, nullptr, 0))
    {
        s_onGround = false;
    }
    else if (insertion.ride != Ride::Foot && insertion.ride != Ride::Blackhawk && !RideJumps(insertion.ride) && SpawnConvoy(insertion))
    {
        s_onGround = false;
    }
    else
    {
        MoveTeamTo(s_mission.insertion, s_mission.objective);
    }

    // (by air to where he chose: the rest laid out as if from our side; the
    // enemy does not know where he comes, and Delta comes on foot)
    s_mission.insertion = ourSide;
    int budget = MaxPhysicalEnemy;
    s_adapt = AdaptationOf(s_state);
    s_enemyRides.clear();
    s_nextRpgOrder = 0;
    LOG_INFO(Mission, "Campaign: the enemy adapts: night scopes {}, heavy guns {}, RPGs on guns {}, pickets {}, "
                      "armour {}, airlift {}",
             s_adapt.nightOptics, s_adapt.heavyGuns, s_adapt.rpgsOnGuns, s_adapt.nightPickets, s_adapt.armour,
             s_adapt.airlift);
    SpawnObjectiveGarrison(budget, night);
    SpawnMoorings(); // (after it: a raid's papers are the ship's, not an outpost's)
    SpawnRadar(night);
    if (s_mission.type == MissionType::Defend)
    {
        SpawnDefence(budget, night);
    }
    s_picket = OLink<EntityAI>();
    SpawnNightPicket();
    // other enemy in the mission area: checkpoints behind sandbags at their
    // crossroads; road patrols from where their road comes nearest the
    // area, walking it between their towns
    int joined = 0; // patrols with the garrison
    // (the position the mission is about: its men kept back)
    int kept = 0;
    int outlying = 0; // his other garrisons and posts in the area
    if (const FieldPosition* p = FindFieldPosition(s_state, s_mission.positionId); p && p->side == Side::East)
    {
        kept = std::min(budget, p->strength);
        budget -= kept;
    }
    for (const Unit& u : s_state.units)
    {
        if (u.side != Side::East || u.strength <= 0 || (u.siteId == s_mission.siteId && s_mission.positionId < 0) || budget <= 0 ||
            u.kind == UnitKind::Counterattack || u.kind == UnitKind::Reserve ||
            std::find(s_mission.stages.begin(), s_mission.stages.end(), u.siteId) != s_mission.stages.end())
        {
            continue;
        }
        const bool road = u.kind == UnitKind::Patrol && Distance(u.pos, u.route) > 1;
        Pos at = road ? ClosestOnSegment(u.pos, u.route, s_mission.centre) : u.pos;
        // on an assault, the (at most two) patrols whose road comes within
        // 1.5 km of the objective are with its garrison when the team comes
        if (road && s_mission.type == MissionType::Assault && joined < 2 &&
            Distance(ClosestOnSegment(u.pos, u.route, s_mission.objective), s_mission.objective) < 1500)
        {
            const int n = std::min({u.strength, MaxGroupSize, budget});
            budget -= n;
            Spawned spawned = SpawnGroup(TEast, u.id, n, Away(s_mission.objective, s_mission.insertion, 60.f * joined - 30),
                                         15, 0.5f);
            spawned.atObjective = true;
            Waypoints(spawned.group, "gpcampgroup setBehaviour \"SAFE\"; {[_x] allowGetIn false} forEach units "
                                     "gpcampgroup");
            LOG_INFO(Mission, "Campaign: a patrol of {} is with the garrison", n);
            s_spawned.push_back(std::move(spawned));
            joined++;
            continue;
        }
        // a road patrol out to 2 km past the area too (it walks its road, and
        // comes in to reinforce the objective when the assault begins)
        if (Distance(at, s_mission.centre) > s_mission.boundary + (road ? 2000.f : 0.f))
        {
            continue;
        }
        // the landing (the owner 12-14): one other post of his at most, of LandingOutlyers
        // men, and none dug in at a treeline; any in the woods stands in the open
        // ground by them, where it can be seen
        if (s_mission.landing && !road)
        {
            if (u.kind == UnitKind::DefenceLine || outlying > 0)
            {
                continue;
            }
            outlying++;
            at = Nearest(at, 200, [](Pos q) { return StandingGround(q) && !Woods(q); });
        }
        if (u.kind == UnitKind::DefenceLine)
        {
            SpawnDefenceLine(u, budget);
            continue;
        }
        const int n = std::min({u.strength, s_mission.landing && !road ? LandingOutlyers : MaxGroupSize, budget});
        budget -= n;
        const float spread = u.kind == UnitKind::Patrol ? 10.f : u.kind == UnitKind::Checkpoint ? 5.f : 40.f;
        Spawned spawned = SpawnGroup(TEast, u.id, n, at, spread, 0.45f);
        if (u.kind == UnitKind::Checkpoint)
        {
            const float facing = std::atan2(s_mission.insertion.x - at.x, s_mission.insertion.z - at.z) * 57.29578f;
            SpawnProp("Fence", {at.x + 5, at.z + 5}, facing);
            SpawnProp("Fence", {at.x - 5, at.z - 5}, facing + 180);
            Waypoints(spawned.group, "gpcampgroup setBehaviour \"SAFE\"; gpcampgroup setFormDir " + Num(facing));
            // (a road block: one of them on a machine gun by the road)
            const float side = (facing + 90) / 57.29578f;
            const Pos gun{at.x + 7 * std::sin(side), at.z + 7 * std::cos(side)};
            if (n >= 3 && spawned.soldiers.size() >= 3 && spawned.soldiers.back() && StandingGround(gun) && ClearOfObjects(gun, 2))
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(spawned.soldiers.back().GetLink())));
                Exec(std::string("gpcampmg = \"") + PieceClass(Piece::MachineGun, Side::East) + "\" createVehicle " + ScriptPos(gun) +
                     "; gpcampmg setPos " + ScriptPos(gun) + "; gpcampmg setDir " + Num(facing) + "; gpcampman moveInGunner gpcampmg");
            }
        }
        else if (u.kind == UnitKind::Patrol)
        {
            Walk(spawned, road ? std::vector<Pos>{u.route, u.pos}
                               : std::vector<Pos>{{u.pos.x + 250, u.pos.z + 150}, u.pos});
        }
        s_spawned.push_back(std::move(spawned));
    }
    // the field positions of both sides in the area
    s_positions.clear();
    budget += kept;
    if (!s_mission.landing)
    {
        SpawnPositions(budget, night);
    }
    // his towns and patrols in the rest of the area (the owner 12-10)
    if (s_mission.type != MissionType::Defend && !s_mission.landing)
    {
        SpawnAreaPopulation(budget, night);
    }
    // ours round the mission: the base camp, its snipers, our towns' patrols
    if (!s_mission.landing)
    {
        SpawnOurPresence();
    }
    // a friendly rifle squad attacking alongside (on the landing, in the
    // second Black Hawk, to its own LZ beside the team's)
    s_mission.insertion = goesIn;
    if (s_mission.friendlySupport > 0 && s_mission.type != MissionType::Defend)
    {
        const bool hot = LandsHot(s_mission) && !s_onGround;
        const float dir = hot ? std::atan2(goesIn.x - ourSide.x, goesIn.z - ourSide.z)
                              : std::atan2(s_mission.objective.x - s_mission.insertion.x, s_mission.objective.z - s_mission.insertion.z);
        // its LZ well clear of the team's (two helicopters landing side by
        // side collide): to the right, the left or behind, 180 m off
        const float right = std::atan2(1.f, 0.f); // 90 degrees
        Pos lz{s_mission.insertion.x + 180 * std::cos(dir), s_mission.insertion.z - 180 * std::sin(dir)};
        for (const float turn : {0.f, 2 * right, -right})
        {
            const float a = dir + right + turn; // right of the objective's bearing, then left, then behind
            const Pos want{s_mission.insertion.x + 180 * std::sin(a), s_mission.insertion.z + 180 * std::cos(a)};
            const Pos p = Nearest(want, 60, LandingGround);
            if (LandingGround(p) && Distance(p, s_mission.insertion) >= 140)
            {
                lz = p;
                break;
            }
        }
        // in fire teams of 4, each its own group with its own position: the
        // first on the flank nearest woods, the second on the other flank
        std::vector<OLink<EntityAI>> aboard;
        std::vector<Pos> taken;
        int side = 0;
        const int teams = std::max(1, s_mission.friendlySupport / FireTeam);
        for (int t = 0; t < teams; t++)
        {
            const Pos at{lz.x + 12.f * t, lz.z};
            if (const int vehicle = t < 2 ? TeamVehicle(s_mission, t) : -1; vehicle >= 0)
            {
                const Flank flank = TeamFlank(s_mission, t, -side, taken);
                if (SpawnVehicleTeam(t, vehicle, flank.at))
                {
                    side = side == 0 ? flank.side : side;
                    taken.push_back(s_squads.back().position);
                    continue;
                }
            }
            // (sharper than the enemy's 0.5: they see and react sooner)
            // (an SFC's: the kit he picked for the squad)
            std::vector<KitMan> kit;
            std::vector<const char*> classes;
            if (s_state.rank >= TeamKitRank && t < 2)
            {
                // (an option not bought: the type's own; a type not bought: riflemen)
                TeamType type = TeamType(std::clamp(s_state.supportKit[t][0], 0, TeamTypeCount - 1));
                int option = s_state.supportKit[t][1];
                if (!TeamOptionOwned(s_state, type, option))
                {
                    option = 0;
                    type = TeamOptionOwned(s_state, type, 0) ? type : TeamType::Rifle;
                }
                s_state.supportKit[t][0] = int(type);
                s_state.supportKit[t][1] = option;
                kit = TeamKitMen(type, option);
                for (const KitMan& k : kit)
                {
                    classes.push_back(k.soldierClass);
                }
            }
            Spawned support = SpawnGroup(TWest, -1, FireTeam, at, 6, 0.7f, t * FireTeam, nullptr,
                                         classes.empty() ? nullptr : &classes);
            for (size_t k = 0; k < kit.size() && k < support.soldiers.size(); k++)
            {
                if (*kit[k].weapon)
                {
                    WeaponSelect::ReplaceWeapon(support.soldiers[k].GetLink(), kit[k].launcher, kit[k].weapon,
                                                kit[k].launcher ? 2 : 6);
                }
            }
            // a vehicle with this squad
            if (s_mission.squadVehicle >= 0 && s_mission.squadVehicleFor == t)
            {
                SpawnSquadVehicle(SquadVehicle(s_mission.squadVehicle), at, FireTeamCallsign(t));
            }
            if (!kit.empty())
            {
                LOG_INFO(Mission, "Campaign: {} as {} ({})", FireTeamCallsign(t),
                         TeamTypeName(TeamType(s_state.supportKit[t][0])),
                         TeamOptions(TeamType(s_state.supportKit[t][0]))[s_state.supportKit[t][1]]);
            }
            Equip(support.group, night);
            Squad squad;
            squad.index = t;
            squad.name = FireTeamCallsign(t);
            squad.group = support.group;
            squad.soldiers = support.soldiers;
            squad.plan = TeamsPlannable(s_mission) && t < 2 ? s_mission.teamPlan[t] : TeamPlan();
            const Flank flank = TeamFlank(s_mission, t, -side, taken);
            squad.position = flank.at;
            squad.woods = flank.woods;
            squad.regroups = !s_onGround && RideJumps(insertion.ride);
            if (hot && !squad.plan.placed && squad.plan.route.empty())
            {
                squad.position = at; // (down with him by the objective: straight in)
                squad.plan.go = TeamGo::AtOnce;
            }
            side = side == 0 ? flank.side : side;
            taken.push_back(flank.at);
            Waypoints(support.group, "gpcampgroup setCombatMode \"GREEN\"; gpcampgroup setGroupId [\"" + squad.name +
                                         "\", \"GroupColor0\"]");
            LOG_INFO(Mission, "Campaign: {} to {:.0f}, {:.0f} ({}, {:.0f} m from the objective)", squad.name,
                     flank.at.x, flank.at.z, flank.woods ? "woods" : "open flank",
                     Distance(flank.at, s_mission.objective));
            aboard.insert(aboard.end(), support.soldiers.begin(), support.soldiers.end());
            s_squads.push_back(std::move(squad));
            s_spawned.push_back(std::move(support));
        }
        // all in one Black Hawk, coming in behind the first on its own line,
        // so the two never meet on the approach
        const Pos from2 = hot ? Away(from, goesIn, 800) : Away(lz, s_mission.objective, 3300);
        // (a boat landing: their boats beside the team's, along the beach)
        const auto onFoot = std::find_if(s_squads.begin(), s_squads.end(), [](const Squad& q) { return q.vehicleKind < 0; });
        if (!s_onGround && s_mission.boat && onFoot != s_squads.end())
        {
            SpawnBoats(aboard, onFoot->group, 60);
        }
        else if (!s_onGround && onFoot != s_squads.end() && insertion.ride == Ride::PlaneJump)
        {
            DropFromPlane(aboard, lz, dir);
        }
        else if (!s_onGround && onFoot != s_squads.end())
        {
            SpawnLift(from2, lz, from2, aboard, onFoot->group, "", nullptr, TWest, jump);
        }
    }
    s_mission.insertion = ourSide;
    // the M2 team, when the player chose to send it (after the fire teams:
    // its position clear of theirs)
    s_mortarLeft = 0;
    if (const int vehicle = s_mission.m2Team ? TeamVehicle(s_mission, DeltaTeam) : -1;
        vehicle >= 0 &&
        SpawnVehicleTeam(DeltaTeam, vehicle,
                         DeltaPosition(s_mission, SupportByFirePosition(s_mission.objective, s_mission.insertion, nullptr))))
    {
        // (Delta is a vehicle)
    }
    else if (s_mission.m2Team)
    {
        switch (DeltaKind(s_mission.deltaKind))
        {
            case DeltaKind::Mortar:
                SpawnDeltaMortar();
                break;
            case DeltaKind::Stinger:
                SpawnDeltaStinger();
                break;
            case DeltaKind::TOW:
                SpawnDeltaTow();
                break;
            default:
                SpawnM2Team();
                break;
        }
    }
    DefenceMortarsUp();
    // the special forces' raids: C4 charges for the player as well (his men have theirs)
    if (s_mission.special == SpecialForces && s_mission.type == MissionType::Raid)
    {
        Exec("player addMagazine \"PipeBomb\"; player addMagazine \"PipeBomb\"");
    }
    // a rescue's crew and the search for them; a hunt's crew on the run
    if (s_mission.type == MissionType::Rescue)
    {
        BuildRescue();
    }
    else if (s_mission.type == MissionType::Hunt)
    {
        BuildHunt();
    }
    else if (s_mission.type == MissionType::Intercept)
    {
        BuildIntercept();
    }
    else if (s_mission.type == MissionType::Saboteurs)
    {
        BuildSaboteurs();
    }
    s_mission.insertion = goesIn;
    int enemy = 0;
    for (const Spawned& s : s_spawned)
    {
        enemy += s.unitId >= 0 ? int(s.soldiers.size()) : 0;
    }
    s_forceStart = int(s_team.size());
    for (const Squad& squad : s_squads)
    {
        s_forceStart += int(squad.soldiers.size());
    }
    LOG_INFO(Mission, "Campaign: '{}' built, {} enemy present, {} helicopters", s_mission.title, enemy,
             s_lifts.size());
    if (IsOffensive(s_mission))
    {
        LOG_INFO(Mission, "Campaign: an offensive of {} objectives, our force {}, the enemy's reserve {}",
                 s_mission.stages.size(), s_forceStart, s_reserveLeft);
    }
    MarkMission();
    WriteBriefing();
    CenterMap(s_mission.centre);
    Hint(s_onGround ? s_mission.title + ": " + s_mission.brief
                    : s_mission.title + (s_mission.boat ? ": the boats are running in to the beach. The objective and the mission "
                                                        : TeamInConvoy()     ? ": you are being driven to your drop-off. The objective and the mission "
                                                        : ": the Black Hawks are inbound to the LZ. The objective and the mission ") +
                                        "area are on your map.");
    // on the ground already: the opening calls in a few seconds (a landing's
    // at its touchdown)
    s_radioStartAt = s_onGround ? s_clock + 4 : -1;
}

// The opening calls: Alpha checks in with Papa Bear (or Papa Bear asks), then
// the player's orders to the fire teams and their answers.
// The calls it sends (they play one after another).
int RadioStartCalls()
{
    EntityAI* player = GWorld->PlayerOn();
    int calls = 0;
    // (a recon team is not there to engage)
    if (s_mission.type == MissionType::Recon || PickLine({"hq", "player"})[0] == 'h')
    {
        RadioHq(PickLine({"GP_HqReport", "GP_HqRadioCheck", "GP_HqPositions"}));
        RadioFrom(player, PickLine({"GP_InPosition", "GP_AlphaAwaiting"}));
        calls += 2;
    }
    else
    {
        RadioFrom(player, "GP_CallHq");
        RadioHq("GP_HqStatus");
        RadioFrom(player, "GP_ReadyToEngage");
        calls += 3;
    }
    RadioHq(s_mission.type == MissionType::Recon ? PickLine({"GP_HqBeCareful", "GP_HqUnderstood"})
                                                 : PickLine({"GP_HqGoodLuck", "GP_HqBeCareful", "GP_HqUnderstood"}));
    calls++;
    // (every other mission: the orders to the fire teams are the same words)
    const char* order = s_squads.empty() ? "" : PickLine({"GP_PlanA", ""});
    if (!*order)
    {
        return calls;
    }
    RadioFrom(player, order);
    calls++;
    for (size_t i = 0; i < s_squads.size(); i++)
    {
        RadioFrom(SquadVoice(s_squads[i]), i == 0 ? PickLine({"GP_WilcoOnWay", "GP_Wilco", "GP_Roger", "GP_Acknowledged"})
                                                  : PickLine({"GP_Wilco", "GP_Roger2", "GP_YesSir"}));
        calls++;
    }
    return calls;
}

// Ghost Recon's mission openings (<voice>_start<N>-1 and -2, the owner 12-07), by
// what they say (transcribed: "Radio and voice lines.txt", part 2) matched to
// the mission's moment:
//  1 "Seems quiet enough." / "Too quiet."                       any
//  2 "No moon, that's good." / "Going to night vision."         night, no moon
//  3 "Recon reports Russian armor just past the ridge." /
//    "This could get ugly."                                     a defence with his armour coming
//  5 "The sooner that chopper gets here, the better." /
//    "Couldn't agree more."                                     one of our helicopters coming
//  7 "We're short on time, let's move out." / "I hear you."     a hunt, an intercept, saboteurs
//  8 "Now I know how a nail feels." / "Waiting for the hammer?" a defence
//  9 "Can't see squat, this fog." /
//    "We can't see them, they can't see us."                    fog
// 11 "Think they're expecting us?" / "Probably baked a cake."   an assault or raid, him on guard
// 12 "Mmm, fresh seafood." / "Keep it quiet."                   put ashore by the boats
// 13 "The gate's unguarded." / "Maybe they all went home."      a raid
// 15 "We're close, just a couple of blocks." / "Watch your backs." an assault on a town
// Left out: 4 (the UN's blue helmets), 6 ("Welcome to Russia"), 10 (a
// trashed city), 14 (the cold). A pair that fits the moment is picked over
// the any-mission one two to one.
int GrStartPair()
{
    std::vector<int> pairs;
    const MissionType type = s_mission.type;
    const bool defend = type == MissionType::Defend;
    if (s_night)
    {
        const LightSun* sun = GScene ? GScene->MainLight() : nullptr;
        const float phase = sun ? sun->MoonPhase() : 0.5f; // (0.5 full, 0 and 1 new)
        if (phase < 0.2f || phase > 0.8f)
        {
            pairs.push_back(2);
        }
    }
    if (defend)
    {
        pairs.push_back(8);
        const std::vector<EnemyVehicle> vehicles = CounterattackVehicles(s_state);
        if (std::any_of(vehicles.begin(), vehicles.end(), [](EnemyVehicle v) { return v != EnemyVehicle::Truck; }))
        {
            pairs.push_back(3);
        }
    }
    if (s_mission.airSupport)
    {
        pairs.push_back(5);
    }
    if (type == MissionType::Hunt || type == MissionType::Intercept || type == MissionType::Saboteurs)
    {
        pairs.push_back(7);
    }
    if (EvalFloat("fog") >= 0.4f)
    {
        pairs.push_back(9);
    }
    if ((type == MissionType::Assault || type == MissionType::Raid) && EnemyPosture(s_state) >= 1)
    {
        pairs.push_back(11);
    }
    if (s_mission.boat)
    {
        pairs.push_back(12);
    }
    if (type == MissionType::Raid)
    {
        pairs.push_back(13);
    }
    const Site* site = type == MissionType::Assault ? s_state.FindSite(s_mission.siteId) : nullptr;
    if (site && (site->kind == SiteKind::Capital || site->kind == SiteKind::City || site->kind == SiteKind::Village))
    {
        pairs.push_back(15);
    }
    pairs.insert(pairs.end(), pairs.begin(), pairs.end()); // (two to one)
    pairs.push_back(1);
    return pairs[size_t(GRandGen.RandomValue() * pairs.size()) % pairs.size()];
}

void RadioStart()
{
    const int calls = RadioStartCalls();
    // the team's own opening once the radio has had its say (about 3 s a call)
    s_grStartMission = GrStartPair();
    s_grStartPart = 1;
    s_grStartAt = s_clock + 3.0f * calls + 2.0f;
}

// Two men of the team with Ghost Recon voices, near the player: the first
// says the line, another (of another voice when there is one) answers.
void UpdateGrStart()
{
    if (s_grStartAt < 0 || s_clock < s_grStartAt)
    {
        return;
    }
    s_grStartAt = -1;
    EntityAI* player = GWorld->PlayerOn();
    if (!player)
    {
        return;
    }
    const RString firstVoice =
        s_grStartFirst ? GhostReconVoice::VoiceName(s_grStartFirst->CommanderUnit()) : RString();
    // those who can say it: the answer's of another voice first (not every
    // voice has the lines: tmp has none)
    std::vector<EntityAI*> other, same;
    for (const auto& ai : s_team)
    {
        EntityAI* man = ai.GetLink();
        const AIUnit* unit = man && Alive(man) && man != player ? man->CommanderUnit() : nullptr;
        if (!unit || man == s_grStartFirst.GetLink() || Distance(ToPos(man->Position()), ToPos(player->Position())) > 60)
        {
            continue;
        }
        const RString voice = GhostReconVoice::VoiceName(unit);
        if (voice.GetLength() > 0)
        {
            (s_grStartPart == 2 && voice == firstVoice ? same : other).push_back(man);
        }
    }
    other.insert(other.end(), same.begin(), same.end());
    EntityAI* speaker = nullptr;
    float length = -1;
    for (EntityAI* man : other)
    {
        length = GhostReconVoice::SayStart(man->CommanderUnit(), man->Position(), s_grStartMission, s_grStartPart);
        if (length >= 0)
        {
            speaker = man;
            break;
        }
    }
    LOG_INFO(Mission, "Campaign: Ghost Recon opening start{}-{} ({:.1f} s)", s_grStartMission, s_grStartPart, length);
    if (length >= 0 && s_grStartPart == 1)
    {
        s_grStartFirst = speaker;
        s_grStartPart = 2;
        s_grStartAt = s_clock + length + 0.4f;
    }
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

// Seen just now by the group: in sight in the last 10 s, identified or not
// (a man too far off to tell his side shows as "unknown"; on a recon,
// where the team keeps its distance, that is all it ever gets).
bool SeenBy(AIGroup* group, EntityAI* ai)
{
    const Target* t = group ? group->FindTarget(ai) : nullptr;
    return t && t->IsKnown() && !t->destroyed && Glob.time - t->lastSeen < 10;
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
                    known = known || SeenBy(f.group, ai);
                }
            }
            known = known || SeenBy(player, ai);
            if (known)
            {
                seen++;
                s.seenAt = ai->Position();
            }
        }
        s.maxSeen = std::max(s.maxSeen, seen);
        // where they were last seen, on the map
        if (seen > 0)
        {
            const std::string text = "Enemy seen: " + std::to_string(s.maxSeen);
            if (s.marker < 0)
            {
                s.marker = s_sightingMarkers++;
                // the first enemy the team sees, unseen itself yet
                if (s.marker == 0 && !s_alerted && s_onGround)
                {
                    RadioFrom(TeamVoice(), PickLine({"GP_GuardAhead", ""}), true);
                }
                Marker("gpc_seen" + std::to_string(s.marker), ClearSpot(ToPos(s.seenAt)), "Dot", "ColorRed", text);
            }
            else
            {
                MoveMarker("gpc_seen" + std::to_string(s.marker), ClearSpot(ToPos(s.seenAt)), text);
            }
        }
    }
}

// --- what each side knows, passed on -------------------------------------------
// Our teams tell each other over the radio what any of them sees (the fire
// teams, the M2 team, a garrison of ours and the player's own soldiers); the
// enemy's groups within reach of each other do the same. A sighting is passed
// on as it was (where, and a little older than it is), so passing it round
// never keeps a target known longer than its sighting.
constexpr float OurShareRange = 3000;  // m: the operation's net
constexpr float TheirShareRange = 700; // m: their patrols and posts in reach of each other
constexpr float ShareFresh = 20;       // s: a sighting this recent is passed on
constexpr float SharedOlder = 4;       // s: what is passed on is this much older
constexpr float AlertRadius = 200;     // m: a man of theirs killed puts every group this near on alert
constexpr float FiredOnArea = 30;      // m round where the player's rounds land: enemy there are known
constexpr float SmokeContact = 150;    // m: a team in the assault smokes at contact this close
constexpr float FirefightHoldMax = 180; // s a team holds to win a firefight before pressing on anyway

std::vector<AIGroup*> SideGroups(bool ours)
{
    std::vector<AIGroup*> groups;
    auto add = [&](AIGroup* g)
    {
        if (g && g->Leader() && std::find(groups.begin(), groups.end(), g) == groups.end())
        {
            groups.push_back(g);
        }
    };
    if (ours)
    {
        add(PlayerGroup());
    }
    for (const Spawned& s : s_spawned)
    {
        if ((s.unitId < 0) == ours)
        {
            add(s.group);
        }
    }
    return groups;
}

Target* TargetIn(AIGroup* group, const EntityAI* ai)
{
    const TargetList& list = group->GetTargetList();
    for (int i = 0; i < list.Size(); i++)
    {
        Target* t = list[i];
        if (t && t->idExact == ai)
        {
            return t;
        }
    }
    return nullptr;
}

// `to` learns of `ai` at `pos`, seen at `seen` (unless it knows better).
void PassOn(AIGroup* to, EntityAI* ai, Vector3Par pos, Foundation::Time seen)
{
    Target* t = TargetIn(to, ai);
    if (t && t->IsKnown() && !t->destroyed && t->lastSeen >= seen)
    {
        return;
    }
    if (!t || !t->IsKnown())
    {
        t = to->AddTarget(ai, 1, 1, 0, &pos);
    }
    if (!t)
    {
        return;
    }
    t->position = pos;
    t->lastSeen = seen;
}

void ShareSightings(bool ours)
{
    const std::vector<AIGroup*> groups = SideGroups(ours);
    const float range = ours ? OurShareRange : TheirShareRange;
    for (AIGroup* from : groups)
    {
        AICenter* center = from->GetCenter();
        const Vector3 at = from->Leader()->Position();
        const TargetList& list = from->GetTargetList();
        for (int i = 0; center && i < list.Size(); i++)
        {
            Target* t = list[i];
            EntityAI* ai = t ? t->idExact.GetLink() : nullptr;
            if (!ai || !t->IsKnown() || t->destroyed || Glob.time - t->lastSeen > ShareFresh ||
                !center->IsEnemy(t->side))
            {
                continue;
            }
            for (AIGroup* to : groups)
            {
                if (to != from && to->Leader()->Position().Distance(at) <= range)
                {
                    PassOn(to, ai, t->position, t->lastSeen - SharedOlder);
                }
            }
        }
    }
}

// The player firing: enemy where his rounds land are known to every team of
// ours (roughly where they are), and fire on the objective's defenders sends
// the fire teams in.
void UpdatePlayerFire()
{
    Vector3 at;
    float when = 0;
    if (!LastPlayerImpact(at, when) || when <= s_playerFireHandled || Glob.time.toFloat() - when > 3)
    {
        return;
    }
    s_playerFireHandled = when;
    if (InBarrage(ToPos(at), 60))
    {
        return; // (a shell of the barrage he called, not his own fire)
    }
    const std::vector<AIGroup*> ours = SideGroups(true);
    int found = 0;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        for (const auto& man : s.soldiers)
        {
            if (!Alive(man) || man->Position().DistanceXZ(at) > FiredOnArea)
            {
                continue;
            }
            found++;
            const Vector3 guess = man->Position() + Vector3(GRandGen.RandomValue() * 12 - 6, 0,
                                                            GRandGen.RandomValue() * 12 - 6);
            for (AIGroup* g : ours)
            {
                PassOn(g, man.GetLink(), guess, Glob.time);
            }
            if (s.atObjective && !s_playerEngaged)
            {
                s_playerEngaged = true;
                LOG_INFO(Mission, "Campaign: the player is firing on the objective's defenders");
            }
        }
    }
    if (found > 0)
    {
        LOG_DEBUG(Mission, "Campaign: the player's fire marks {} enemy for the teams", found);
    }
}

// A man of theirs killed: every group of theirs within AlertRadius goes on
// alert (combat, weapons free); a patrol stops walking to fight.
void AlertNear(Vector3Par where)
{
    int alerted = 0;
    for (Spawned& g : s_spawned)
    {
        AIUnit* leader = g.group ? g.group->Leader() : nullptr;
        if (g.unitId < 0 || g.onAlert || !leader || leader->Position().DistanceXZ(where) > AlertRadius)
        {
            continue;
        }
        g.onAlert = true;
        alerted++;
        Waypoints(g.group, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"");
        for (Walker& w : s_walkers)
        {
            w.stopped = w.stopped || (w.group == g.group && !w.reinforcing);
        }
    }
    if (alerted > 0)
    {
        LOG_INFO(Mission, "Campaign: a man of theirs down: {} groups near him on alert", alerted);
    }
}

void UpdateEnemyAlert()
{
    for (Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        s.down.resize(s.soldiers.size(), 0);
        for (size_t i = 0; i < s.soldiers.size(); i++)
        {
            if (!s.down[i] && s.soldiers[i] && !Alive(s.soldiers[i]))
            {
                s.down[i] = 1;
                AlertNear(s.soldiers[i]->Position());
            }
        }
    }
}

void UpdateKnowledge()
{
    UpdatePlayerFire();
    UpdateEnemyAlert();
    if (s_clock < s_nextShare)
    {
        return;
    }
    s_nextShare = s_clock + 2;
    ShareSightings(true);
    ShareSightings(false);
}

// A team in the assault throws smoke towards the enemy: at its first contact
// (an enemy known within SmokeContact) and again when a man of it goes down,
// one grenade each time, from the man nearest the enemy who carries one.
void SquadSmoke(Squad& squad)
{
    AIGroup* group = squad.group;
    AIUnit* leader = group ? group->Leader() : nullptr;
    AICenter* center = group ? group->GetCenter() : nullptr;
    if (squad.smokes >= 2 || !leader || !center)
    {
        return;
    }
    const int alive = CountAlive(squad.soldiers);
    if (squad.smokes > 0 && alive >= squad.aliveAtSmoke)
    {
        return;
    }
    const Vector3 at = leader->Position();
    Vector3 enemy;
    float best = SmokeContact;
    const TargetList& list = group->GetTargetList();
    for (int i = 0; i < list.Size(); i++)
    {
        const Target* t = list[i];
        if (!t || !t->idExact || !t->IsKnown() || t->destroyed || Glob.time - t->lastSeen > 15 ||
            !center->IsEnemy(t->side))
        {
            continue;
        }
        const float d = t->position.DistanceXZ(at);
        if (d < best)
        {
            best = d;
            enemy = t->position;
        }
    }
    if (best >= SmokeContact)
    {
        return;
    }
    std::vector<AIUnit*> men;
    for (const auto& man : squad.soldiers)
    {
        Person* person = Alive(man) ? dyn_cast<Person>(man.GetLink()) : nullptr;
        if (AIUnit* unit = person ? person->Brain() : nullptr)
        {
            men.push_back(unit);
        }
    }
    const std::vector<AIUnit*> throwers = UnderFire::SmokeThrowers(men, enemy);
    if (!throwers.empty() && UnderFire::ThrowSmoke(throwers.front()))
    {
        squad.smokes++;
        squad.aliveAtSmoke = alive;
        LOG_INFO(Mission, "Campaign: {} throws smoke ({:.0f} m from the enemy{})", squad.name, best,
                 squad.smokes > 1 ? ", a man down" : "");
    }
}

// Section attack: a group (a fire team of ours, a counterattack of theirs)
// closes in only once the firefight is won, the enemy
// it knows of near it (seen in the last 20 s, within 400 m) suppressed enough
// (their mean suppression at UnderFire::WonFirefight or above) to give little
// fire back. True: won, or no enemy known near; `mean`: their suppression.
bool FirefightWon(AIGroup* group, float& mean)
{
    AIUnit* leader = group ? group->Leader() : nullptr;
    AICenter* center = group ? group->GetCenter() : nullptr;
    mean = 0;
    if (!leader || !center)
    {
        return true;
    }
    const Vector3 at = leader->Position();
    int known = 0;
    float sum = 0;
    const TargetList& list = group->GetTargetList();
    for (int i = 0; i < list.Size(); i++)
    {
        const Target* t = list[i];
        EntityAI* ai = t ? t->idExact.GetLink() : nullptr;
        if (!ai || !t->IsKnown() || t->destroyed || !Alive(ai) || Glob.time - t->lastSeen > 20 ||
            !center->IsEnemy(t->side) || t->position.DistanceXZ(at) > 400)
        {
            continue;
        }
        known++;
        sum += UnderFire::SuppressionOf(ai);
    }
    if (known == 0)
    {
        return true;
    }
    mean = sum / float(known);
    return mean >= UnderFire::WonFirefight;
}

// A group beaten back comes at the objective again from another side: a point
// about 70 degrees round it from where the group is, at least 200 m out, on
// whichever side is further from the enemy it knows of.
Pos FlankRound(AIGroup* group, Pos at, Pos objective)
{
    const float radius = std::max(Distance(at, objective), 200.f);
    const float bearing = std::atan2(at.x - objective.x, at.z - objective.z);
    AICenter* center = group ? group->GetCenter() : nullptr;
    Pos best = at;
    float bestClear = -1;
    for (float side : {-1.f, 1.f})
    {
        const float a = bearing + side * 1.22f;
        const Pos p = Nearest({objective.x + radius * std::sin(a), objective.z + radius * std::cos(a)}, 60, StandingGround);
        float clear = 1e9f;
        const TargetList* list = group ? &group->GetTargetList() : nullptr;
        for (int i = 0; center && list && i < list->Size(); i++)
        {
            const Target* t = (*list)[i];
            if (t && t->idExact && t->IsKnown() && !t->destroyed && center->IsEnemy(t->side))
            {
                clear = std::min(clear, Distance(p, ToPos(t->position)));
            }
        }
        if (clear > bestClear)
        {
            bestClear = clear;
            best = p;
        }
    }
    return best;
}

// A man of the team pinned down or near missed hard: the team is under fire.
bool SquadUnderFire(const Squad& squad)
{
    const float now = Glob.time.toFloat();
    for (const auto& man : squad.soldiers)
    {
        Person* person = Alive(man) ? dyn_cast<Person>(man.GetLink()) : nullptr;
        AIUnit* unit = person ? person->Brain() : nullptr;
        if (unit && UnderFire::Suppression(unit->UnderFireState().stress, now) >= UnderFire::ReactAt)
        {
            return true;
        }
    }
    return false;
}

// --- the fire teams ---------------------------------------------------------

void SquadOrder(const Squad& squad, const std::string& script)
{
    if (squad.vehicleKind < 0)
    {
        Waypoints(squad.group, script);
        return;
    }
    // a vehicle's crew: the one in command of it takes the orders for all, and
    // it never creeps
    AIUnit* unit = squad.vehicle ? squad.vehicle->CommanderUnit() : nullptr;
    if (!unit || !unit->GetPerson())
    {
        return;
    }
    std::string orders = script;
    for (const auto& [from, to] : {std::pair<std::string, std::string>{"forEach units gpcampgroup", "forEach [gpcampvehman]"},
                                   {"\"STEALTH\"", "\"AWARE\""}})
    {
        for (size_t k = orders.find(from); k != std::string::npos; k = orders.find(from, k + to.size()))
        {
            orders.replace(k, from.size(), to);
        }
    }
    GWorld->GetGameState()->VarSet("gpcampvehman", GameValueExt(static_cast<Object*>(unit->GetPerson())));
    Waypoints(squad.group, orders);
}

// An AI team of ours holding its fire (combat mode GREEN) returns it: it fires
// back at those who fire at it, and holds again once they are quiet; seen
// alone, it holds (the owner 12-29). With `hold`, it holds its fire from now.
void ReturnsFire(AIGroup* group, bool hold)
{
    for (int id = 1; group && id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = group->UnitWithID(id))
        {
            unit->SetReturnFire(true);
            if (hold)
            {
                unit->SetSemaphore(AI::SemaphoreGreen);
            }
        }
    }
}

// A team goes on foot: never into a vehicle. (A group's move over 200 m
// orders its men into vehicles; the nearest is the Black Hawk that brought
// them, and they stood waiting to board it while it waited for them.)
void SquadOnFoot(const Squad& squad)
{
    if (squad.vehicleKind >= 0)
    {
        return; // (a vehicle's crew)
    }
    for (const auto& man : squad.soldiers)
    {
        Person* person = man ? dyn_cast<Person>(man.GetLink()) : nullptr;
        if (AIUnit* unit = person ? person->Brain() : nullptr)
        {
            unit->AllowGetIn(false);
            unit->OrderGetIn(false);
        }
    }
}

// How far the fire teams keep from the objective and every enemy they know of
// on their way to the step-off point.
constexpr float FlankStandoff = 500;

// From `from` to `to`, `standoff` clear of every threat (but those that close
// to `to` itself): a leg passing too near one is bent out through a point
// beyond the standoff, on the side the leg passes it, on land. A threat with
// no land to go round it on (the sea beyond) is passed as it comes.
std::vector<Pos> RouteRound(Pos from, Pos to, float standoff, const std::vector<Pos>& threats)
{
    std::vector<Pos> route = {from, to};
    std::vector<char> noWayRound(threats.size(), 0);
    for (int tries = 0; tries < 12; tries++)
    {
        bool bent = false;
        for (size_t k = 0; k + 1 < route.size() && !bent; k++)
        {
            for (size_t i = 0; i < threats.size(); i++)
            {
                const Pos& t = threats[i];
                const Pos c = ClosestOnSegment(route[k], route[k + 1], t);
                const float d = Distance(c, t);
                if (noWayRound[i] || d >= standoff || Distance(t, to) < standoff)
                {
                    continue;
                }
                // out from the threat through the leg's nearest point (or
                // square to the leg when it runs right over it)
                Pos out{c.x - t.x, c.z - t.z};
                if (d < 1)
                {
                    const float lx = route[k + 1].x - route[k].x, lz = route[k + 1].z - route[k].z;
                    out = {-lz, lx};
                }
                const float len = std::sqrt(out.x * out.x + out.z * out.z);
                if (len < 1)
                {
                    continue;
                }
                const float reach = standoff * 1.17f;
                const Pos bend = Nearest({t.x + out.x / len * reach, t.z + out.z / len * reach}, 150, StandingGround);
                if (!StandingGround(bend))
                {
                    noWayRound[i] = 1;
                    continue;
                }
                route.insert(route.begin() + k + 1, bend);
                bent = true;
                break;
            }
        }
        if (!bent)
        {
            break;
        }
    }
    route.erase(route.begin()); // (where it is)
    return route;
}

// What a fire team keeps away from: the objective, the enemy intel knows of,
// and every enemy it knows of itself (seen, or passed on to it, lately).
std::vector<Pos> FlankThreats(const Squad& squad)
{
    std::vector<Pos> threats = {s_mission.objective};
    for (const Intel& i : s_state.intel)
    {
        const Unit* u = s_state.FindUnit(i.unitId);
        if (u && u->side == Side::East && u->strength > 0)
        {
            threats.push_back(i.pos);
        }
    }
    AIGroup* group = squad.group;
    AICenter* center = group ? group->GetCenter() : nullptr;
    if (center)
    {
        const TargetList& list = group->GetTargetList();
        for (int i = 0; i < list.Size(); i++)
        {
            const Target* t = list[i];
            EntityAI* contact = t ? t->idExact.GetLink() : nullptr;
            if (contact && t->IsKnown() && !t->destroyed && Glob.time - t->lastSeen < 120 &&
                center->IsEnemy(contact->GetTargetSide()))
            {
                threats.push_back(ToPos(t->position));
            }
        }
    }
    return threats;
}

// The next point of a fire team's way to its step-off point: round the
// objective and the enemy at FlankStandoff, to the point straight out from the
// objective behind the step-off point (the gate), and only from there in.
void PlanFlank(Squad& squad, Pos at)
{
    const Pos objective = s_mission.objective;
    const Pos to = squad.position;
    const std::vector<Pos> threats = FlankThreats(squad);
    const float out = std::max(1.f, Distance(to, objective));
    // (the last stretch straight in: going round one it knows of further on, it
    // wandered to and fro short of it)
    if (Distance(at, to) < 250)
    {
        squad.flankTarget = to;
        return;
    }
    if (!squad.pastGate && out < FlankStandoff && Distance(at, objective) >= FlankStandoff)
    {
        const float k = FlankStandoff * 1.1f / out;
        const Pos gate = Nearest({objective.x + (to.x - objective.x) * k, objective.z + (to.z - objective.z) * k}, 100,
                                 StandingGround);
        if (Distance(at, gate) < 40)
        {
            squad.pastGate = true;
        }
        else if (StandingGround(gate))
        {
            squad.flankTarget = RouteRound(at, gate, FlankStandoff, threats).front();
            return;
        }
    }
    squad.flankTarget = RouteRound(at, to, FlankStandoff, threats).front();
}

// A team's next leg towards `to`: at most 150 m (under the 200 m at which
// a group's move sends its men looking for vehicles).
constexpr float SquadLeg = 150;
void SquadMoveTowards(Squad& squad, Pos at, Pos to)
{
    const float d = Distance(at, to), most = squad.vehicleKind >= 0 ? 400 : SquadLeg;
    squad.leg = d <= most ? to : Pos{at.x + (to.x - at.x) / d * most, at.z + (to.z - at.z) / d * most};
    SquadOnFoot(squad);
    // every man ordered himself: the group's own move order the leader
    // never acted on (in Wait, a move command up, AI on), while doMove got
    // the team going at once
    SquadOrder(squad, "gpcampgroup move " + ScriptPos(squad.leg) + "; {_x doMove " + ScriptPos(squad.leg) +
                          "} forEach units gpcampgroup");
}

// Seen and made out by the enemy: in sight in the last 10 s, its side known
// (a garrison that only glimpses something does not send the teams in).
bool IdentifiedBy(AIGroup* group, EntityAI* ai)
{
    const Target* t = group ? group->FindTarget(ai) : nullptr;
    return t && t->IsKnown() && !t->destroyed && Glob.time - t->lastSeen < 10 && t->FadingSideAccuracy() >= 1.0f;
}

// What sends the fire teams in, or nothing: the radio call, your fire, or the
// assault opened (a defender down). A team seen, or fired at, goes on holding
// and returns fire by itself (the owner 12-29).
std::string AssaultSignal()
{
    if (EvalBool("gpcampgo"))
    {
        return "on your order";
    }
    if (s_playerEngaged)
    {
        return "you opened fire";
    }
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId >= 0 && s.atObjective && CountAlive(s.soldiers) < int(s.soldiers.size()))
        {
            return "the assault has opened";
        }
    }
    return {};
}

// --- music by situation -----------------------------------------------------
// The game's tracks (CfgMusic) sorted by feel: one of a set played at the
// moments that fit, the pick varying from mission to mission.
const std::vector<const char*> MusicLanding = {"Track1"};                      // Main Theme
const std::vector<const char*> MusicNightRecon = {"Track3", "Track7", "Track5"}; // Slow Blades, Heroes, Secret
const std::vector<const char*> MusicDayRecon = {"Track5", "Track11"};            // Secret, Hunt
const std::vector<const char*> MusicAssaultStart = {"Track9", "Track2"};          // Decisions, Walk
const std::vector<const char*> MusicBigAssault = {"Track1", "Track10", "Track13"}; // Main Theme, March Hell, Suppression
const std::vector<const char*> MusicSmallAssault = {"Track13"}; // Suppression (Hunt is for stealth: the recons)
const std::vector<const char*> MusicReconDone = {"Track7", "Track3"};             // Heroes, Slow Blades
const std::vector<const char*> MusicVictory = {"Track7", "Track16"};              // Heroes, Amen
const std::vector<const char*> MusicDefeat = {"Track4", "Track12"};               // The Fallen, Casualties Of War

void PlayMusic(const std::vector<const char*>& tracks, int salt)
{
    if (tracks.empty())
    {
        return;
    }
    const size_t pick = size_t(std::abs(s_mission.id * 7 + s_state.turn * 3 + salt)) % tracks.size();
    Exec(std::string("playMusic \"") + tracks[pick] + "\"");
    LOG_INFO(Mission, "Campaign: music {}", tracks[pick]);
}

void SquadAssault(Squad& squad)
{
    squad.phase = SquadPhase::Assault;
    squad.nextOrder = 0;
    // up and moving fast, firing at will; COMBAT (which bounds and crawls)
    // only once it is on the objective
    SquadOrder(squad, "{_x setUnitPos \"AUTO\"} forEach units gpcampgroup; gpcampgroup setCombatMode \"RED\"; "
                      "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"");
}

// How a team goes to its plan's waypoint `next` (on from the last: as to it):
// at its pace, rules and stance; with no waypoints, alert and holding its fire.
void TravelOrder(const Squad& squad, size_t next)
{
    PlanPoint how;
    if (!squad.plan.route.empty())
    {
        how = squad.plan.route[std::min(next, squad.plan.route.size() - 1)];
    }
    static const char* const behaviour[] = {"STEALTH", "AWARE", "COMBAT"};
    static const char* const combat[] = {"GREEN", "YELLOW", "RED"};
    static const char* const speed[] = {"LIMITED", "NORMAL", "FULL"};
    static const char* const stance[] = {"AUTO", "MIDDLE", "DOWN"};
    const bool back = how.rules == SquadRulesReturnFire;
    const int rules = back ? 1 : std::clamp(how.rules, 0, 2);
    SquadOrder(squad, std::string("gpcampgroup setBehaviour \"") + behaviour[rules] + "\"; gpcampgroup setCombatMode \"" +
                          combat[back ? 0 : rules] + "\"; gpcampgroup setSpeedMode \"" + speed[std::clamp(how.pace, 0, 2)] +
                          "\"; {_x setUnitPos \"" + stance[std::clamp(how.stance, 0, 2)] + "\"} forEach units gpcampgroup");
}

// Its men watching that way (a bearing, degrees; each a little to one side).
void SquadWatch(const Squad& squad, Pos at, float bearing)
{
    int k = 0;
    for (const auto& man : squad.soldiers)
    {
        Person* person = Alive(man) ? dyn_cast<Person>(man.GetLink()) : nullptr;
        if (AIUnit* unit = person ? person->Brain() : nullptr)
        {
            const float a = (bearing + (k % 2 ? 1 : -1) * (k + 1) / 2 * 15.f) / 57.29578f;
            k++;
            Vector3 to = ToVector(Pos{at.x + 200 * std::sin(a), at.z + 200 * std::cos(a)});
            to[1] += 1.5f;
            unit->SetWatchPosition(to);
        }
    }
    SquadOrder(squad, "gpcampgroup setFormDir " + Num(bearing));
}

// At its position and sent in, with a part to do from there: firing on the
// objective, or stopping whoever leaves it or comes to it.
void StartTask(Squad& squad)
{
    squad.phase = SquadPhase::Task;
    if (const AIUnit* leader = squad.group ? squad.group->Leader() : nullptr; leader && leader->GetPerson())
    {
        squad.position = ToPos(leader->Position()); // (to come back to, beaten off it)
    }
    squad.suppressing = false;
    const bool fires = squad.plan.task == TeamTask::Suppress;
    squad.suppressAt = s_mission.objective;
    squad.suppressRadius = 30;
    squad.burstPause = 4; // (it has to last)
    SquadOrder(squad, std::string("{_x setUnitPos \"") + (fires ? "AUTO" : "DOWN") +
                          "\"; doStop _x} forEach units gpcampgroup; gpcampgroup setBehaviour \"COMBAT\"; "
                          "gpcampgroup setCombatMode \"YELLOW\"");
    Hint(squad.name + (fires ? ": suppressing the objective." : ": in place, nobody gets past us."));
    if (fires)
    {
        Says(SquadVoice(squad), "gp_suppressing");
    }
    LOG_INFO(Mission, "Campaign: {} {} from its position", squad.name, fires ? "suppresses the objective" : "cuts the objective off");
}

// Ours close to the objective: no more firing into it at large.
bool OursAtObjective(const Squad& but)
{
    constexpr float Close = 70;
    for (const auto& man : s_team)
    {
        if (Alive(man) && Distance(ToPos(man->Position()), s_mission.objective) < Close)
        {
            return true;
        }
    }
    for (const Squad& squad : s_squads)
    {
        for (const auto& man : squad.soldiers)
        {
            const EntityAI* where = squad.vehicle ? squad.vehicle.GetLink() : man.GetLink();
            if (&squad != &but && Alive(man) && Distance(ToPos(where->Position()), s_mission.objective) < Close)
            {
                return true;
            }
        }
    }
    return false;
}

void UpdateTask(Squad& squad, Pos at)
{
    if (squad.group->UnderFireState().retreating)
    {
        squad.suppressing = false;
        return;
    }
    if (Distance(at, squad.position) > 60)
    {
        squad.suppressing = false;
        squad.phase = SquadPhase::Flanking; // (back to it, and on with its part)
        squad.nextOrder = 0;
        LOG_INFO(Mission, "Campaign: {} goes back to its position", squad.name);
        return;
    }
    if (squad.plan.task == TeamTask::CutOff)
    {
        if (s_clock >= squad.nextOrder)
        {
            squad.nextOrder = s_clock + 30;
            SquadWatch(squad, at,
                       squad.plan.watch >= 0
                           ? squad.plan.watch
                           : std::atan2(s_mission.objective.x - at.x, s_mission.objective.z - at.z) * 57.29578f);
        }
        return;
    }
    const bool lift = OursAtObjective(squad);
    if (lift == squad.suppressing)
    {
        squad.suppressing = !lift;
        LOG_INFO(Mission, "Campaign: {} {}", squad.name, lift ? "lifts its fire, ours are at the objective" : "fires on the objective");
        if (lift)
        {
            Hint(squad.name + ": lifting fire, firing only at what we see.");
        }
    }
}

int ViewOfObjective(Pos from, Pos objective);

// Where a team closing up to fire goes: 150 to 300 m out on its side, with the
// most of the objective in view, clear of the enemy we know of; where it is,
// when that sees enough.
// (a vehicle: 250 to 600 m, out of the woods)
Pos FirePoint(Pos at, Pos objective, bool vehicle = false)
{
    Pos best = at;
    const float d0 = Distance(at, objective), nearest = vehicle ? 250 : 150, farthest = vehicle ? 600 : 300;
    const int now = ViewOfObjective(at, objective);
    if (d0 <= farthest + 50 && now >= 3)
    {
        return at;
    }
    const float bearing = std::atan2(at.x - objective.x, at.z - objective.z);
    float bestScore = d0 <= farthest + 100 ? now * 40.f - d0 * 0.1f : -1e9f;
    for (float r = nearest; r <= std::min(farthest, d0 + 50); r += 50)
    {
        for (int k = -4; k <= 4; k++)
        {
            const float a = bearing + k * 10 / 57.29578f;
            const Pos p{objective.x + r * std::sin(a), objective.z + r * std::cos(a)};
            if (!(vehicle ? VehicleGround(p) : StandingGround(p)) || KnownEnemyNear(p, objective, 100))
            {
                continue;
            }
            const float score = ViewOfObjective(p, objective) * 40.f - r * 0.1f - std::abs(k) * 2.f;
            if (score > bestScore)
            {
                bestScore = score;
                best = p;
            }
        }
    }
    return best;
}

// His nearest vehicle the team knows of, crewed and whole, within 700 m; null: none.
EntityAI* KnownEnemyVehicle(const Squad& squad, Pos at)
{
    AIGroup* group = squad.group;
    AICenter* center = group ? group->GetCenter() : nullptr;
    EntityAI* best = nullptr;
    float nearest = squad.vehicleKind >= 0 ? 1500 : 700;
    for (int i = 0; center && i < group->GetTargetList().Size(); i++)
    {
        const Target* t = group->GetTargetList()[i];
        EntityAI* ai = t ? t->idExact.GetLink() : nullptr;
        Transport* vehicle = ai && t->IsKnown() && !t->destroyed ? dyn_cast<Transport>(ai) : nullptr;
        if (vehicle && vehicle->CommanderUnit() && !vehicle->IsDammageDestroyed() &&
            center->IsEnemy(vehicle->GetTargetSide()) && Distance(ToPos(vehicle->Position()), at) < nearest)
        {
            nearest = Distance(ToPos(vehicle->Position()), at);
            best = vehicle;
        }
    }
    return best;
}

// He has an anti-tank weapon with something in it.
bool HasAntiTank(const EntityAI* ai)
{
    for (int i = 0; ai && i < ai->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = ai->GetMagazineSlot(i);
        const WeaponModeType* mode = ai->GetWeaponMode(i);
        if (slot._magazine && slot._magazine->_ammo > 0 && mode && mode->_ammo &&
            (mode->_ammo->_simulation == AmmoShotRocket || mode->_ammo->_simulation == AmmoShotMissile))
        {
            return true;
        }
    }
    return false;
}

// An anti-tank team sent in: his vehicles first, one at a time from within
// 200 m, till it has nothing left for them or has tried this one 2 minutes.
// True while it is at it.
bool HuntVehicles(Squad& squad, Pos at)
{
    EntityAI* vehicle = KnownEnemyVehicle(squad, at);
    const bool mounted = squad.vehicleKind >= 0;
    const bool armed = mounted || std::any_of(squad.soldiers.begin(), squad.soldiers.end(), [](const OLink<EntityAI>& man)
                                              { return Alive(man) && HasAntiTank(man); });
    if (!vehicle || !armed)
    {
        if (squad.hunting >= 0)
        {
            squad.hunting = -1;
            squad.nextOrder = 0; // (on with the attack)
        }
        return false;
    }
    if (squad.hunting < 0)
    {
        squad.hunting = s_clock;
        squad.nextOrder = 0;
        Hint(squad.name + ": going for the vehicle.");
        LOG_INFO(Mission, "Campaign: {} goes for a vehicle {:.0f} m off", squad.name, Distance(ToPos(vehicle->Position()), at));
    }
    if (s_clock - squad.hunting > 120)
    {
        return false;
    }
    if (s_clock >= squad.nextOrder || Distance(at, squad.leg) < 20)
    {
        squad.nextOrder = s_clock + 15;
        const Pos to = ToPos(vehicle->Position());
        GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(vehicle)));
        if (Distance(at, to) > (mounted ? 700 : 200))
        {
            SquadMoveTowards(squad, at, to);
        }
        else
        {
            SquadOrder(squad, "{doStop _x} forEach units gpcampgroup");
        }
        for (const auto& man : squad.soldiers)
        {
            if (Alive(man) && (mounted || HasAntiTank(man)))
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                Exec("gpcampman doTarget gpcampveh; gpcampman doFire gpcampveh");
            }
        }
    }
    return true;
}

// The teams sent in, each to its part (TeamPlan), or to begin it once it is in
// position. `why`: what sent them.
void SendTeams(const std::vector<Squad*>& teams, const std::string& why)
{
    std::string names;
    for (Squad* squad : teams)
    {
        squad->go = true;
        names += (names.empty() ? "" : " and ") + squad->name;
        if (squad->plan.task == TeamTask::Attack)
        {
            SquadAssault(*squad);
        }
        else if (squad->phase == SquadPhase::InPosition)
        {
            StartTask(*squad);
        }
        if (s_squadArmour.crew && !s_squadArmour.lost && s_squadArmour.squad == squad->name)
        {
            Waypoints(s_squadArmour.crew, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"");
        }
    }
    if (std::all_of(s_squads.begin(), s_squads.end(),
                    [](const Squad& squad) { return squad.go || squad.ordered || CountAlive(squad.soldiers) == 0; }))
    {
        // the radio call and the action are spent
        Exec("1 setRadioMsg \"NULL\"; if (gpcampact >= 0) then {player removeAction gpcampact}; gpcampact = -1");
    }
    Hint(names + ": going in (" + why + ").");
    if (EvalBool("gpcampgo"))
    {
        // the player's call, and the teams' answers
        RadioFrom(GWorld->PlayerOn(), teams.size() > 1 ? PickLine({"GP_WeaponsFree", "GP_MoveOut"})
                                                      : PickLine({"GP_EngageWhenReady", "GP_MoveOut"}));
        for (const Squad* squad : teams)
        {
            RadioFrom(SquadVoice(*squad), squad->index == 0 ? PickLine({"GP_BravoAttacking", "GP_Wilco"})
                                                            : PickLine({"GP_Wilco", "GP_YesSir", "GP_Acknowledged"}));
        }
    }
    else
    {
        // (the first of them calls it)
        const Squad& caller = *teams.front();
        RadioFrom(SquadVoice(caller), caller.index == 0
                                          ? PickLine({"GP_BravoContacts", "GP_BravoCampAhead", "GP_Ruskies"})
                                          : PickLine({"GP_Ruskies", "GP_MoreRussians"}));
    }
    LOG_INFO(Mission, "Campaign: {} sent in ({})", names, why);
}

// --- a Sergeant First Class's orders to the other squads -------------------------

constexpr int SquadOrdersRank = 4; // SFC
constexpr float SquadWaypointArrive = 25;

// Every frame: a team told to suppress, each man in bursts at a point of the
// area, a new one each time (none with a friend in the way: Man::AimWeaponForceFire).
void UpdateSquadFire(Squad& squad)
{
    if (!squad.suppressing || s_fallingBack || squad.barrageHold || squad.phase == SquadPhase::Aboard)
    {
        return;
    }
    if (squad.vehicleKind >= 0)
    {
        UpdateVehicleFire(squad);
        return;
    }
    const float now = Glob.time.toFloat();
    for (size_t k = 0; k < squad.soldiers.size() && k < MAX_UNITS_PER_GROUP; k++)
    {
        Man* man = dyn_cast<Man>(squad.soldiers[k].GetLink());
        AIUnit* unit = man ? man->Brain() : nullptr;
        if (!unit || !Alive(squad.soldiers[k]))
        {
            continue;
        }
        if (now >= squad.nextBurst[k])
        {
            squad.burstUntil[k] = now + 1.5f + 1.5f * GRandGen.RandomValue();
            squad.nextBurst[k] = squad.burstUntil[k] + squad.burstPause * (1 + GRandGen.RandomValue());
            const float a = 6.2831853f * GRandGen.RandomValue();
            const float r = squad.suppressRadius * std::sqrt(GRandGen.RandomValue());
            squad.aim[k] = {squad.suppressAt.x + r * std::cos(a), squad.suppressAt.z + r * std::sin(a)};
        }
        Vector3 aim = ToVector(squad.aim[k]);
        aim[1] = GLandscape ? GLandscape->SurfaceYAboveWater(aim.X(), aim.Z()) + 1 : 1;
        man->SetAreaFire(aim, now + 0.5f);
        unit->SetWatchPosition(aim);
        if (const int slot = man->PrimaryFireSlot(); now < squad.burstUntil[k] && slot >= 0)
        {
            man->ForceFire(slot);
        }
    }
}

// The squad ordered from the map: its rules and pace taken up, on along its
// route, firing at its Suppress waypoint (each man bursts at a point of the
// area round it, as the fire teams do).
void UpdateOrderedSquad(Squad& squad, Pos at)
{
    if (squad.ordersChanged)
    {
        squad.ordersChanged = false;
        static const char* const behaviour[] = {"STEALTH", "AWARE", "COMBAT"};
        static const char* const combat[] = {"GREEN", "YELLOW", "RED"};
        static const char* const speed[] = {"LIMITED", "NORMAL", "FULL"};
        // (Return Fire: as Assault, but holding: every AI team returns fire)
        const bool back = squad.orderRules == SquadRulesReturnFire;
        const int r = back ? 1 : std::clamp(squad.orderRules, 0, 2), p = std::clamp(squad.orderPace, 0, 2);
        SquadOrder(squad, std::string("gpcampgroup setBehaviour \"") + behaviour[r] + "\"; gpcampgroup setCombatMode \"" +
                              combat[back ? 0 : r] + "\"; gpcampgroup setSpeedMode \"" + speed[p] + "\"; {_x setUnitPos \"" +
                              (p == 2 ? "UP" : "AUTO") + "\"} forEach units gpcampgroup");
    }
    if (squad.route.empty())
    {
        return;
    }
    const SquadWaypoint& w = squad.route.front();
    const Pos to{w.x, w.z};
    if (w.suppress)
    {
        // where it stands, firing at the area (UpdateSquadFire)
        squad.suppressAt = to;
        squad.suppressRadius = std::clamp(25.0f * Distance(at, to) / 300.0f, 4.0f, 60.0f);
        if (!squad.suppressing)
        {
            squad.suppressing = true;
            SquadOrder(squad, "{doStop _x} forEach units gpcampgroup");
            Hint(squad.name + ": suppressing.");
            Says(SquadVoice(squad), "gp_suppressing");
        }
        return;
    }
    squad.suppressing = false;
    if (Distance(at, to) < SquadWaypointArrive)
    {
        squad.route.erase(squad.route.begin());
        squad.nextOrder = 0;
        if (squad.route.empty())
        {
            SquadOrder(squad, "{doStop _x} forEach units gpcampgroup");
            Hint(squad.name + ": in position.");
            Says(SquadVoice(squad), "gp_arrived");
        }
        return;
    }
    // on, leg by leg (given again when it stalls)
    if (squad.nextOrder == 0 || s_clock >= squad.nextOrder || Distance(at, squad.leg) < 20)
    {
        SquadMoveTowards(squad, at, to);
        squad.nextOrder = s_clock + 20;
    }
}

Squad* OrderableSquad(int i)
{
    return i >= 0 && i < int(s_squads.size()) ? &s_squads[i] : nullptr;
}

// One team's moves, once a second: out of its helicopter, to its position
// holding its fire (leg by leg), down in cover there, and in once sent.
void UpdateSquad(Squad& squad)
{
    AIGroup* group = squad.group;
    AIUnit* leader = group ? group->Leader() : nullptr;
    if (!leader || !leader->GetPerson())
    {
        return;
    }
    // falling back with the team: to the rally point, leg by leg
    if (s_fallingBack)
    {
        const Pos at = ToPos(leader->Position());
        if (squad.nextOrder == 0 || s_clock >= squad.nextOrder || Distance(at, squad.leg) < 30)
        {
            SquadOrder(squad, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"");
            SquadMoveTowards(squad, at, s_rallyPoint);
            squad.nextOrder = s_clock + 25;
        }
        return;
    }
    // a vehicle out of action: the team is done (its crew, if any, out of it)
    if (squad.vehicleKind >= 0)
    {
        const EntityAI* veh = squad.vehicle;
        if (!squad.vehicleLost && (!veh || veh->IsDammageDestroyed() || !veh->IsAbleToMove()))
        {
            squad.vehicleLost = true;
            squad.suppressing = false;
            squad.go = true;
            Hint(squad.name + ": our vehicle is out of action.");
            LOG_INFO(Mission, "Campaign: {}'s {} lost", squad.name, SquadVehicleClass(SquadVehicle(squad.vehicleKind)));
        }
        if (squad.vehicleLost)
        {
            return;
        }
    }
    ReturnsFire(group);
    // fired at while it holds: it says so (it returns fire by itself)
    if (squad.phase != SquadPhase::Aboard && leader->IsReturningFireOnly() && s_clock >= squad.nextContactCall &&
        SquadUnderFire(squad))
    {
        squad.nextContactCall = s_clock + 90;
        Hint(squad.name + ": under fire, returning fire.");
        RadioFrom(SquadVoice(squad), squad.index == 0 ? PickLine({"GP_BravoContacts", "GP_Ruskies"})
                                                      : PickLine({"GP_Ruskies", "GP_MoreRussians"}));
        LOG_INFO(Mission, "Campaign: {} under fire, returning it", squad.name);
    }
    const Pos at = ToPos(leader->Position());
    MoveMarker("gpc_support" + std::to_string(squad.index), at, squad.name);
    // a barrage falling where it is or is going: it holds clear till it lifts
    if (squad.phase != SquadPhase::Aboard && (InBarrage(at, 200) || InBarrage(squad.leg, 150) ||
                                              (!squad.route.empty() && InBarrage({squad.route.front().x, squad.route.front().z}, 150))))
    {
        if (!squad.barrageHold)
        {
            squad.barrageHold = true;
            SquadOrder(squad, "{doStop _x} forEach units gpcampgroup");
            Hint(squad.name + ": holding clear of the barrage.");
            Says(SquadVoice(squad), "gp_barragehold");
            LOG_INFO(Mission, "Campaign: {} holds clear of the barrage", squad.name);
        }
        return;
    }
    if (squad.barrageHold)
    {
        squad.barrageHold = false;
        squad.nextOrder = 0; // (on again)
    }
    // under the player's orders (an SFC's): those, not its own plans
    if (squad.ordered && squad.phase != SquadPhase::Aboard)
    {
        UpdateOrderedSquad(squad, at);
        return;
    }
    if (squad.phase == SquadPhase::Aboard)
    {
        if (std::any_of(squad.soldiers.begin(), squad.soldiers.end(), Aboard))
        {
            return;
        }
        // free of its helicopter: the group no longer counts it as its own,
        // and any order to board it again is gone
        ReleaseFromCargo(squad.soldiers);
        const int vehicles = group->NVehicles();
        for (int i = vehicles - 1; i >= 0; i--)
        {
            group->UnassignVehicle(group->GetVehicle(i));
        }
        if (AISubgroup* subgroup = group->MainSubgroup())
        {
            subgroup->ClearAllCommands();
        }
        SquadOnFoot(squad);
        // (a jump: on their leader, before they go anywhere)
        if (squad.regroups)
        {
            if (squad.regroupSince == 0)
            {
                squad.regroupSince = s_clock;
                squad.leg = at;
                SquadOrder(squad, "{_x doMove " + ScriptPos(at) + "} forEach units gpcampgroup; gpcampgroup setSpeedMode \"FULL\"");
                LOG_INFO(Mission, "Campaign: {} down, regrouping", squad.name);
            }
            const bool together = std::all_of(squad.soldiers.begin(), squad.soldiers.end(), [&](const OLink<EntityAI>& man)
                                              { return !Alive(man) || Distance(ToPos(man->Position()), squad.leg) < 35; });
            if (!together && s_clock - squad.regroupSince < 75)
            {
                return;
            }
            SquadOrder(squad, "gpcampgroup setSpeedMode \"NORMAL\"");
        }
        squad.phase = SquadPhase::Flanking;
        squad.nextOrder = 0;
        LOG_INFO(Mission, "Campaign: {} out, flanking", squad.name);
    }
    if (squad.phase == SquadPhase::Task)
    {
        UpdateTask(squad, at);
        return;
    }
    // closing up to fire: to its firing position, and firing from there
    if (squad.phase == SquadPhase::Assault && squad.plan.role == TeamRole::SupportByFire)
    {
        if (!squad.hasFirePoint)
        {
            squad.hasFirePoint = true;
            squad.firePoint = FirePoint(at, s_mission.objective, squad.vehicleKind >= 0);
            LOG_INFO(Mission, "Campaign: {} closes up to fire, {:.0f} m from the objective", squad.name,
                     Distance(squad.firePoint, s_mission.objective));
        }
        if (Distance(at, squad.firePoint) < (squad.vehicleKind >= 0 ? 50 : 25))
        {
            squad.plan.task = TeamTask::Suppress;
            StartTask(squad);
        }
        else if (squad.nextOrder == 0 || s_clock >= squad.nextOrder || Distance(at, squad.leg) < 20)
        {
            SquadMoveTowards(squad, at, squad.firePoint);
            squad.nextOrder = s_clock + 25;
        }
        return;
    }
    // a vehicle sent in: his armour first if that is its role, and up to where
    // its guns cover the objective, no nearer (the ground is the infantry's)
    if (squad.phase == SquadPhase::Assault && squad.vehicleKind >= 0)
    {
        constexpr float Up = 130;
        if (squad.clearing || (squad.plan.role == TeamRole::AntiTank && HuntVehicles(squad, at)))
        {
            return;
        }
        if (Distance(at, s_mission.objective) <= Up)
        {
            squad.clearing = true;
            SquadOrder(squad, "{doStop _x} forEach units gpcampgroup; gpcampgroup setBehaviour \"COMBAT\"; "
                              "gpcampgroup setCombatMode \"RED\"");
            LOG_INFO(Mission, "Campaign: {} up at the objective", squad.name);
        }
        else if (squad.nextOrder == 0 || s_clock >= squad.nextOrder || Distance(at, squad.leg) < 50)
        {
            SquadMoveTowards(squad, at, Away(s_mission.objective, at, -Up + 20));
            squad.nextOrder = s_clock + 25;
        }
        return;
    }
    if (squad.phase == SquadPhase::Assault)
    {
        // beaten back: once it has fallen back, it comes on again round the side
        if (group->UnderFireState().retreating)
        {
            squad.wasRetreating = true;
            squad.holding = false;
            return;
        }
        if (squad.wasRetreating)
        {
            squad.wasRetreating = false;
            if (squad.reengaged < 2)
            {
                squad.reengaged++;
                squad.via = FlankRound(group, at, s_mission.objective);
                squad.flanking = true;
                squad.clearing = false;
                squad.nextOrder = 0;
                squad.noHoldUntil = s_clock + 30;
                SquadOrder(squad, "gpcampgroup setBehaviour \"AWARE\"");
                LOG_INFO(Mission, "Campaign: {}, beaten back, comes again by [{:.0f}, {:.0f}]", squad.name, squad.via.x, squad.via.z);
            }
        }
        if (squad.flanking && Distance(at, squad.via) < 40)
        {
            squad.flanking = false;
            squad.nextOrder = 0;
        }
        SquadSmoke(squad);
        if (squad.plan.role == TeamRole::AntiTank && !squad.clearing && HuntVehicles(squad, at))
        {
            return;
        }
        // win the firefight before closing in (a section attack): while the
        // enemy it knows of near it is not suppressed enough, it holds where it
        // is and fights them (COMBAT: in cover, keeping up its fire); then on.
        // Held FirefightHoldMax without winning, it presses on a while anyway.
        if (!squad.clearing)
        {
            float mean = 0;
            const bool won = FirefightWon(squad.group, mean);
            if (!won && s_clock >= squad.noHoldUntil)
            {
                if (!squad.holding)
                {
                    squad.holding = true;
                    squad.holdSince = s_clock;
                    SquadOrder(squad, "gpcampgroup setBehaviour \"COMBAT\"; {doStop _x} forEach units gpcampgroup");
                    LOG_INFO(Mission, "Campaign: {} holds to win the firefight (enemy suppression {:.2f})", squad.name,
                             mean);
                }
                if (s_clock - squad.holdSince < FirefightHoldMax)
                {
                    return;
                }
                squad.noHoldUntil = s_clock + 60;
                LOG_INFO(Mission, "Campaign: {} has held {:.0f} s, pressing on", squad.name, FirefightHoldMax);
            }
            if (squad.holding)
            {
                squad.holding = false;
                squad.nextOrder = 0;
                squad.noHoldUntil = std::max(squad.noHoldUntil, s_clock + 10);
                SquadOrder(squad, "gpcampgroup setBehaviour \"AWARE\"");
                if (won)
                {
                    LOG_INFO(Mission, "Campaign: {} won the firefight (enemy suppression {:.2f}), closing in",
                             squad.name, mean);
                }
            }
        }
        // leg by leg onto the objective, then seek and destroy there
        const float left = Distance(at, s_mission.objective);
        if (!squad.clearing && !squad.flanking && left <= SquadLeg)
        {
            squad.clearing = true;
            SquadOnFoot(squad);
            SquadOrder(squad, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup move " + ScriptPos(s_mission.objective) +
                                  "; {_x doMove " + ScriptPos(s_mission.objective) +
                                  "} forEach units gpcampgroup; gpcampwp = gpcampgroup addWaypoint [" +
                                  ScriptPos(s_mission.objective) + ", 30]; gpcampwp setWaypointType \"SAD\"");
            LOG_INFO(Mission, "Campaign: {} at the objective, clearing", squad.name);
        }
        else if (!squad.clearing && (s_clock >= squad.nextOrder || Distance(at, squad.leg) < 30))
        {
            SquadMoveTowards(squad, at, squad.flanking ? squad.via : s_mission.objective);
            squad.nextOrder = s_clock + 25;
        }
        return;
    }
    if (squad.phase == SquadPhase::Flanking)
    {
        const float near = squad.vehicleKind >= 0 ? 50 : 30;
        // (past the plan's waypoints, one by one)
        if (squad.routeNext < squad.plan.route.size() && Distance(at, squad.plan.route[squad.routeNext].at) < near)
        {
            squad.routeNext++;
            squad.nextOrder = 0;
            LOG_INFO(Mission, "Campaign: {} at waypoint {} of {}", squad.name, squad.routeNext, squad.plan.route.size());
        }
        if (squad.routeNext >= squad.plan.route.size() && Distance(at, squad.position) < near + 10)
        {
            squad.phase = SquadPhase::InPosition;
            SquadOrder(squad, "{_x setUnitPos \"DOWN\"} forEach units gpcampgroup; gpcampgroup setBehaviour \"STEALTH\"; "
                              "gpcampgroup setCombatMode \"GREEN\"");
            if (squad.plan.watch >= 0)
            {
                SquadWatch(squad, at, squad.plan.watch);
            }
            if (squad.go)
            {
                StartTask(squad); // (sent in on its way here)
                return;
            }
            if (!s_radioOffered)
            {
                // the call: radio Alpha (on the map's radio too), and the
                // same in the action menu
                s_radioOffered = true;
                Exec("gpcamptrig = createTrigger [\"EmptyDetector\", " + ScriptPos(squad.position) +
                     "]; gpcamptrig setTriggerActivation [\"ALPHA\", \"PRESENT\", false]; gpcamptrig setTriggerText "
                     "\"Fire teams: assault\"; gpcamptrig setTriggerStatements [\"this\", \"gpcampgo = true\", \"\"]; "
                     "1 setRadioMsg \"Fire teams: assault\"; gpcampact = player addAction [\"Fire teams: assault\", "
                     "\"gpcampgo.sqs\"]");
            }
            RadioFrom(SquadVoice(squad), squad.index == 0   ? PickLine({"GP_BravoInPosition", "GP_BravoAwaiting", "GP_BravoReady"})
                                         : squad.index == 1 ? PickLine({"GP_CharlieReady", "GP_CharlieInPlace"})
                                                            : "");
            Hint(squad.name + ": in position in the " + (squad.woods && squad.vehicleKind < 0 ? "woods" : "open") + ", " +
                 std::to_string(int(Distance(squad.position, s_mission.objective))) +
                 " m from the objective. " +
                 (squad.plan.go == TeamGo::AtOnce ? "Going in now."
                                                  : "Radio Alpha (or the action menu) sends the fire teams in."));
            LOG_INFO(Mission, "Campaign: {} in position", squad.name);
        }
        else if (squad.nextOrder == 0 || s_clock >= squad.nextOrder || Distance(at, squad.leg) < 30)
        {
            // leg by leg, the next one when it gets there (or every 25 s)
            const bool stalled = squad.nextOrder > 0 && Distance(at, squad.lastAt) < 5;
            LOG_INFO(Mission, "Campaign: {} {:.0f} m from its position{}", squad.name, Distance(at, squad.position),
                     stalled ? " (has not moved)" : "");
            if (squad.nextOrder == 0)
            {
                TravelOrder(squad, squad.routeNext);
            }
            squad.lastAt = at;
            if (squad.routeNext < squad.plan.route.size())
            {
                squad.flankTarget = squad.plan.route[squad.routeNext].at; // (the way he drew)
            }
            else if (!squad.plan.route.empty())
            {
                squad.flankTarget = squad.position;
            }
            else
            {
                PlanFlank(squad, at);
            }
            SquadMoveTowards(squad, at, squad.flankTarget);
            squad.nextOrder = s_clock + 25;
        }
    }
}

// --- flares at night -------------------------------------------------------
// At night, when the enemy knows of something of ours near it, made out or only
// suspected: its grenadiers put up a white flare each, one at a time, above
// where they think it is. With no grenadier left with one, and one of ours made
// out for certain, from FlareCallIn s after flares are called in (put up from
// behind them, one at a time), FlareCallsMax at most.
constexpr float FlareBurn = 20;     // s between flares (each burns 15: one at a time)
constexpr float FlareFirst = 4;     // s after we are seen
constexpr float FlareCallIn = 30;   // s after we are seen
constexpr int FlareCallsMax = 6;
constexpr float FlareRange = 350;   // m a grenadier fires one at
constexpr float FlareHeight = 200;  // m it bursts at (the M583A1's: lit at the top of its arc)

bool HasGrenadeLauncher(const EntityAI* ai)
{
    for (int i = 0; ai && i < ai->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = ai->GetMagazineSlot(i);
        const WeaponModeType* mode = ai->GetWeaponMode(i);
        if (slot._magazine && mode && mode->_ammo && mode->_ammo->_simulation == AmmoShotShell &&
            slot._magazine->_type->_initSpeed >= 30)
        {
            return true;
        }
    }
    return false;
}

// A white flare from `from`, to burst over `over`.
void LaunchFlare(EntityAI* owner, Vector3Par from, Pos over)
{
    Ref<MagazineType> flare = MagazineTypes.New("Flare");
    const AmmoType* ammo = flare && flare->_modes.Size() > 0 ? flare->_modes[0]->_ammo.GetRef() : nullptr;
    if (!ammo)
    {
        LOG_WARN(Mission, "Campaign: no flare ammunition");
        return;
    }
    // over them, FlareHeight up at the top of its arc (where it lights)
    const float up = std::sqrt(2 * 9.8f * FlareHeight), rise = up / 9.8f;
    const Vector3 speed((over.x - from.X()) / rise, up, (over.z - from.Z()) / rise);
    const Vector3 dir = speed.Normalized();
    Entity* shot = NewShot(owner, ammo, nullptr);
    shot->SetOrient(dir, std::fabs(dir.Y()) > 0.95f ? VForward : VUp);
    shot->SetSpeed(speed);
    shot->SetPosition(from);
    GLOB_WORLD->AddFastVehicle(shot);
    if (GSoundScene)
    {
        GSoundScene->OpenAndPlayOnce("weapons\\M16GrenadeLaunch", from, VZero, 0.1f, 1.0f);
    }
}

void UpdateFlares()
{
    if (!s_night)
    {
        return;
    }
    // a grenadier with his flare still, and something near him his group knows
    // of (made out, or only suspected): it bursts over where they think it is
    EntityAI* grenadier = nullptr;
    Pos over;
    bool flareLeft = false;
    for (const Spawned& s : s_spawned)
    {
        AICenter* center = s.group ? s.group->GetCenter() : nullptr;
        if (s.unitId < 0 || !center)
        {
            continue;
        }
        for (const auto& man : s.soldiers)
        {
            if (!Alive(man) || !HasGrenadeLauncher(man) ||
                std::find(s_flaresFired.begin(), s_flaresFired.end(), man) != s_flaresFired.end())
            {
                continue;
            }
            flareLeft = true;
            const TargetList& list = s.group->GetTargetList();
            for (int i = 0; !grenadier && i < list.Size(); i++)
            {
                const Target* t = list[i];
                EntityAI* contact = t ? t->idExact.GetLink() : nullptr;
                if (contact && t->IsKnown() && !t->destroyed && Glob.time - t->lastSeen < 15 &&
                    center->IsEnemy(contact->GetTargetSide()) && man->Position().Distance(t->position) < FlareRange)
                {
                    grenadier = man.GetLink();
                    over = ToPos(t->position);
                }
            }
        }
    }
    if (grenadier && s_flareSuspected < 0)
    {
        s_flareSuspected = s_clock;
        s_nextFlare = std::max(s_nextFlare, s_clock + FlareFirst);
    }

    // one of ours made out for certain, and where they think he is
    const Spawned* spotter = nullptr;
    Pos seenAt;
    std::vector<OLink<EntityAI>> ours = s_team;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            ours.insert(ours.end(), s.soldiers.begin(), s.soldiers.end());
        }
    }
    for (const Spawned& s : s_spawned)
    {
        for (const auto& man : ours)
        {
            if (s.unitId >= 0 && !spotter && Alive(man) && IdentifiedBy(s.group, man))
            {
                const Target* t = TargetIn(s.group, man.GetLink());
                spotter = &s;
                seenAt = ToPos(t ? t->position : man->Position());
            }
        }
    }
    if (spotter && s_flareSpotted < 0)
    {
        s_flareSpotted = s_clock;
    }

    if (s_clock < s_nextFlare)
    {
        return;
    }
    if (grenadier)
    {
        s_flaresFired.push_back(OLink<EntityAI>(grenadier));
        LaunchFlare(grenadier, grenadier->Position() + VUp * 1.6f, over);
        s_nextFlare = s_clock + FlareBurn;
        LOG_INFO(Mission, "Campaign: a grenadier puts up a flare ({} so far)", s_flaresFired.size());
        return;
    }
    // no grenadier with one left: called in, but only for what they have made
    // out, and a little after
    if (!flareLeft && spotter && s_clock - s_flareSpotted >= FlareCallIn && s_flaresCalled < FlareCallsMax)
    {
        AIUnit* leader = spotter->group ? spotter->group->Leader() : nullptr;
        if (leader && leader->GetPerson())
        {
            const Pos from = Away(ToPos(leader->Position()), seenAt, 150);
            s_flaresCalled++;
            s_nextFlare = s_clock + FlareBurn;
            LaunchFlare(leader->GetPerson(), ToVector(from) + VUp * 1.5f, seenAt);
            LOG_INFO(Mission, "Campaign: a flare called in ({} of {})", s_flaresCalled, FlareCallsMax);
        }
    }
}

// --- patrols and the alarm --------------------------------------------------

// Each patrol on to its next point, leg by leg at a walk, until it is in
// contact (a man down, the team made out, or the alarm raised: it fights
// rather than walks). A group sent to reinforce keeps going until it is
// hit or makes the team out.
void UpdateWalkers()
{
    for (Walker& w : s_walkers)
    {
        AIGroup* group = w.group;
        AIUnit* leader = group ? group->Leader() : nullptr;
        if (w.stopped || !leader || !leader->GetPerson())
        {
            continue;
        }
        // (still riding in: a counterattack's truck, a helicopter. Ordered on
        // foot and out of the get-in, its men jumped out of the moving
        // truck, and died of it: the owner 12-07's counterattack that never came)
        if (std::any_of(w.soldiers.begin(), w.soldiers.end(), [](const OLink<EntityAI>& man) { return Aboard(man); }))
        {
            continue;
        }
        const Pos at = ToPos(leader->Position());
        if (w.reinforcing)
        {
            // beaten back: once it has fallen back, it comes on again round the side
            if (group->UnderFireState().retreating)
            {
                w.wasRetreating = true;
                w.holding = false;
                continue;
            }
            if (w.wasRetreating)
            {
                w.wasRetreating = false;
                if (w.reengaged < 2)
                {
                    w.reengaged++;
                    const Pos target = w.points.back();
                    const Pos round = FlankRound(group, at, target);
                    w.points = {round, target};
                    w.next = 0;
                    w.nextOrder = 0;
                    w.noHoldUntil = s_clock + 30;
                    Waypoints(group, "gpcampgroup setBehaviour \"AWARE\"");
                    LOG_INFO(Mission, "Campaign: a counterattack, beaten back, comes again by [{:.0f}, {:.0f}]", round.x, round.z);
                }
            }
            // a counterattack: there, it defends; on the way, in contact, it
            // holds and fights until it has won the firefight (FirefightWon),
            // then comes on (pressing on after FirefightHoldMax regardless)
            if (Distance(at, w.points.back()) < 30)
            {
                w.stopped = true;
                // (defending the site, it is ours to clear: they go through it)
                if (s_mission.type == MissionType::Defend)
                {
                    Waypoints(group, "gpcampgroup setBehaviour \"COMBAT\"; gpcampwp = gpcampgroup addWaypoint [" +
                                         ScriptPos(s_mission.objective) + ", 60]; gpcampwp setWaypointType \"SAD\"");
                }
                continue;
            }
            float mean = 0;
            const bool won = FirefightWon(group, mean);
            if (!won && s_clock >= w.noHoldUntil)
            {
                if (!w.holding)
                {
                    w.holding = true;
                    w.holdSince = s_clock;
                    Waypoints(group, "gpcampgroup setBehaviour \"COMBAT\"; {doStop _x} forEach units gpcampgroup");
                    LOG_INFO(Mission, "Campaign: a counterattack holds to win the firefight (our suppression {:.2f})",
                             mean);
                }
                if (s_clock - w.holdSince < FirefightHoldMax)
                {
                    continue;
                }
                w.noHoldUntil = s_clock + 60;
                LOG_INFO(Mission, "Campaign: a counterattack has held {:.0f} s, pressing on", FirefightHoldMax);
            }
            if (w.holding)
            {
                w.holding = false;
                w.nextOrder = 0;
                w.noHoldUntil = std::max(w.noHoldUntil, s_clock + 10);
                Waypoints(group, "gpcampgroup setBehaviour \"AWARE\"");
                if (won)
                {
                    LOG_INFO(Mission, "Campaign: a counterattack won the firefight (our suppression {:.2f}), coming on",
                             mean);
                }
            }
        }
        else
        {
            bool contact = CountAlive(w.soldiers) < int(w.soldiers.size()) || s_alerted;
            for (const auto& man : s_team)
            {
                contact = contact || (Alive(man) && IdentifiedBy(group, man));
            }
            if (contact)
            {
                w.stopped = true;
                continue;
            }
        }
        if (w.haltTill > 0)
        {
            if (s_clock < w.haltTill)
            {
                continue;
            }
            w.haltTill = 0;
            w.nextOrder = 0;
        }
        if (Distance(at, w.points[w.next]) < (w.easy ? 12 : 25) && w.points.size() > 1)
        {
            w.next = (w.next + 1) % w.points.size();
            w.nextOrder = 0;
            // (at his ease: stands about there a while, two times in three)
            if (w.easy && GRandGen.RandomValue() < 0.67f)
            {
                w.haltTill = s_clock + 20 + 50 * GRandGen.RandomValue();
                Waypoints(group, "{doStop _x} forEach units gpcampgroup");
                continue;
            }
        }
        // (each man at a walk: one doMove sent leads a subgroup of his own, at a run)
        PaceOf(w.soldiers, w.reinforcing ? SpeedFull : SpeedLimited);
        if (w.nextOrder == 0 || s_clock >= w.nextOrder || Distance(at, w.leg) < 20)
        {
            const Pos to = w.points[w.next];
            const float d = Distance(at, to);
            w.leg = d <= 150 ? to : Pos{at.x + (to.x - at.x) / d * 150, at.z + (to.z - at.z) / d * 150};
            for (const auto& man : w.soldiers)
            {
                Person* person = man ? dyn_cast<Person>(man.GetLink()) : nullptr;
                if (AIUnit* unit = person ? person->Brain() : nullptr)
                {
                    unit->AllowGetIn(false);
                    unit->OrderGetIn(false);
                }
            }
            Waypoints(group, "gpcampgroup move " + ScriptPos(w.leg) + "; {_x doMove " + ScriptPos(w.leg) +
                                 "} forEach units gpcampgroup");
            w.nextOrder = s_clock + 30;
        }
    }
}

// The team seen (the owner 12-29): the nearest two of his patrols go to where,
// and on to where it was last seen for as long as it keeps being seen.
int SendPatrols(Pos to)
{
    std::vector<std::pair<float, Spawned*>> near;
    for (Spawned& s : s_spawned)
    {
        AIUnit* leader = s.group ? s.group->Leader() : nullptr;
        if (s.unitId < 0 || (s.role != PatrolRole::Square && s.role != PatrolRole::Roving) || s_clock < s.nextChase ||
            !leader || !leader->GetPerson() || CountAlive(s.soldiers) == 0)
        {
            continue;
        }
        const float d = Distance(ToPos(leader->Position()), to);
        if (d < 1200)
        {
            near.push_back({d, &s});
        }
    }
    std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    near.resize(std::min<size_t>(near.size(), 2));
    for (const auto& [d, s] : near)
    {
        for (Walker& w : s_walkers)
        {
            w.stopped = w.stopped || w.group == s->group;
        }
        s->nextChase = s_clock + 45;
        // (up from where it lay)
        Waypoints(s->group, "{_x stop false; _x setUnitPos \"AUTO\"} forEach units gpcampgroup");
        Walk(*s, {Nearest(to, 40, StandingGround)});
        s_walkers.back().reinforcing = true;
        Waypoints(s->group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"; "
                            "gpcampgroup setSpeedMode \"FULL\"");
        LOG_INFO(Mission, "Campaign: a patrol {:.0f} m off goes to where the team was seen", d);
    }
    return int(near.size());
}

void UpdateChase()
{
    if (s_mission.type == MissionType::Defend || s_clock < s_nextLook)
    {
        return;
    }
    s_nextLook = s_clock + 2;
    bool seen = false;
    for (const Spawned& s : s_spawned)
    {
        for (const auto& man : s_team)
        {
            if (!seen && s.unitId >= 0 && s.group && Alive(man) && IdentifiedBy(s.group, man))
            {
                seen = true;
                s_teamSeenAt = ToPos(man->Position());
                s_teamSeenTime = s_clock;
            }
        }
    }
    // (the radar's guards have their own: UpdateRadar)
    if (seen && s_clock >= s_nextChase)
    {
        s_nextChase = s_clock + 45;
        SendPatrols(s_teamSeenAt);
    }
}

// A patrol or checkpoint making out the team before the assault has begun
// raises the alarm: the garrison stands to, the nearest patrols go to where
// it was seen (SendPatrols), and the mission pays less.
void UpdateAlarm()
{
    if (s_alerted || s_mission.type == MissionType::Defend)
    {
        return;
    }
    const Spawned* spotter = nullptr;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        if (s.atObjective && CountAlive(s.soldiers) < int(s.soldiers.size()))
        {
            return; // the assault has begun: no alarm to raise
        }
        // a patrol or checkpoint; on a recon the garrison too (the team
        // compromised)
        const bool watching = !s.atObjective || s_mission.type == MissionType::Recon;
        for (const auto& man : s_team)
        {
            if (watching && !spotter && Alive(man) && IdentifiedBy(s.group, man))
            {
                spotter = &s;
            }
        }
    }
    if (!spotter)
    {
        return;
    }
    s_alerted = true;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId >= 0 && s.atObjective)
        {
            Waypoints(s.group, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"");
        }
    }
    TakeUpNightScopes();
    // the nearest patrols go to where it was seen
    Pos where = s_mission.objective;
    for (const auto& man : s_team)
    {
        if (Alive(man) && IdentifiedBy(spotter->group, man))
        {
            where = ToPos(man->Position());
        }
    }
    s_teamSeenAt = where;
    s_teamSeenTime = s_clock;
    s_nextChase = s_clock + 45;
    const int coming = SendPatrols(where);
    Hint(std::string("A patrol has seen you and radioed the garrison: it is on alert") +
         (coming ? ", and more are coming for you." : "."));
    // (his call to them, within earshot, when the Russian voices have it)
    if (const AIUnit* leader = spotter->group ? spotter->group->Leader() : nullptr; leader && leader->GetPerson())
    {
        GhostReconVoice::SayCampaignLine(leader, leader->Position() + VUp * 1.6f, "gp_rualarm");
    }
    // (not GP_PatrolContact, "three, no, four": nobody has counted them)
    RadioFrom(TeamVoice(), "GP_Ruskies", true);
    RadioFrom(GWorld->PlayerOn(), "GP_HostilesSpotted");
    HqSays("gp_hqalarm", PickLine({"GP_HqBeCareful", "GP_HqUnderstood"}));
    LOG_INFO(Mission, "Campaign: the alarm is raised ({} patrols sent after the team)", coming);
}

// Once the assault has begun (a defender down), up to two of the patrols
// still on their roads within 3 km of the objective come in to reinforce it
// (those within 1.5 km are with the garrison from the start): they walk in
// at speed and count as defenders from then on.
// The garrison beaten (GarrisonBreaks): what is left of it runs for the nearest
// of his garrisons, the way the plan's map has it (EscapeRoute). Away, they are
// its survivors, who turn up there (TakeSite). Not from the capital, nor in an
// offensive's stages.
void UpdateRout()
{
    if (s_mission.type != MissionType::Assault || IsOffensive(s_mission) || (s_routed && s_clock < s_routOrder))
    {
        return;
    }
    if (!s_routed)
    {
        int start = 0, alive = 0;
        for (const Spawned& s : s_spawned)
        {
            if (s.unitId >= 0 && s.atObjective)
            {
                start += int(s.soldiers.size());
                alive += CountAlive(s.soldiers);
            }
        }
        const Site* site = s_state.FindSite(s_mission.siteId);
        if (!GarrisonBreaks(start, alive, Shaken(s_state, s_mission.targetUnitId)) || (site && site->kind == SiteKind::Capital) ||
            !EscapeRoute(s_state, s_mission, s_routTo))
        {
            return;
        }
        s_routed = true;
        Hint("The enemy is breaking: what is left of them is running.");
        LOG_INFO(Mission, "Campaign: {} of {} left, they run for {:.0f}, {:.0f}", alive, start, s_routTo.x, s_routTo.z);
        for (const Spawned& s : s_spawned)
        {
            if (s.unitId < 0 || !s.atObjective || !s.group)
            {
                continue;
            }
            for (Walker& w : s_walkers)
            {
                w.stopped = w.stopped || w.group == s.group;
            }
            Waypoints(s.group, "{_x stop false; unassignVehicle _x; [_x] allowGetIn false; _x setUnitPos \"UP\"} forEach units "
                               "gpcampgroup; gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"GREEN\"; "
                               "gpcampgroup setSpeedMode \"FULL\"");
        }
    }
    s_routOrder = s_clock + 15;
    for (const Spawned& s : s_spawned)
    {
        AIUnit* leader = s.unitId >= 0 && s.atObjective && s.group ? s.group->Leader() : nullptr;
        if (!leader || !leader->GetPerson() || CountAlive(s.soldiers) == 0)
        {
            continue;
        }
        // (leg by leg, under the 200 m that sends men looking for vehicles)
        const Pos at = ToPos(leader->Position());
        const float d = Distance(at, s_routTo);
        const Pos leg = d <= SquadLeg ? s_routTo
                                      : Pos{at.x + (s_routTo.x - at.x) / d * SquadLeg, at.z + (s_routTo.z - at.z) / d * SquadLeg};
        Waypoints(s.group, "gpcampgroup move " + ScriptPos(leg) + "; {_x doMove " + ScriptPos(leg) + "} forEach units gpcampgroup");
        PaceOf(s.soldiers, SpeedFull);
    }
}

void UpdateCollapse()
{
    if (s_collapsed || s_mission.type != MissionType::Assault)
    {
        return;
    }
    const bool begun = std::any_of(s_spawned.begin(), s_spawned.end(), [](const Spawned& s)
                                   { return s.atObjective && CountAlive(s.soldiers) < int(s.soldiers.size()); });
    if (!begun)
    {
        return;
    }
    s_collapsed = true;
    std::vector<std::pair<float, Spawned*>> near;
    for (Spawned& s : s_spawned)
    {
        AIUnit* leader = s.group ? s.group->Leader() : nullptr;
        const Unit* unit = s.unitId >= 0 ? s_state.FindUnit(s.unitId) : nullptr;
        if (s.atObjective || !unit || unit->kind != UnitKind::Patrol || !leader || !leader->GetPerson() ||
            CountAlive(s.soldiers) == 0)
        {
            continue;
        }
        const float d = Distance(ToPos(leader->Position()), s_mission.objective);
        if (d < ReinforceReach)
        {
            near.push_back({d, &s});
        }
    }
    std::sort(near.begin(), near.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    int falling = 0;
    bool fromNorth = false; // the first of them north of the objective (HQ says so)
    for (const auto& [d, s] : near)
    {
        if (falling == ReinforceMost)
        {
            break;
        }
        for (Walker& w : s_walkers)
        {
            w.stopped = w.stopped || w.group == s->group;
        }
        AIUnit* leader = s->group->Leader();
        const Pos at = ToPos(leader->Position());
        Walk(*s, {Nearest(Away(s_mission.objective, at, -80), 40, StandingGround)});
        s_walkers.back().reinforcing = true;
        Waypoints(s->group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"; gpcampgroup "
                            "setCombatMode \"RED\"");
        s->atObjective = true;
        fromNorth = fromNorth || (falling == 0 && at.z - s_mission.objective.z > std::fabs(at.x - s_mission.objective.x));
        falling++;
        LOG_INFO(Mission, "Campaign: a patrol {:.0f} m out comes in to reinforce the objective", d);
    }
    if (falling > 0)
    {
        Hint(std::string(falling == 1 ? "An enemy patrol is" : "Enemy patrols are") +
             " coming in to reinforce the objective.");
        HqSays("gp_hqreinforce", fromNorth ? "GP_HqContactsNorth" : "");
        RadioFrom(TeamVoice(), PickLine({"GP_MoreRussians", "GP_Ruskies"}), true);
    }
}

// --- the M2 team (Delta) -------------------------------------------------------

// The M2 team sent with an assault: three men with the gun in its parts
// (receiver, tripod, barrel bag and ammunition), on foot leg by leg to its
// support-by-fire position, where it sets the gun up (CrewServed::SetUp, as
// the "Set up M2" action does); it holds its fire until the assault opens,
// then fires on the objective.

// How much of the objective the gun at `from` sees: the objective's middle
// and six points 40 m round it (where its defenders are), each a man's
// height up, seen from the gun's height (sitting behind the medium mount)
// over the ground, the trees and the buildings between, as the AI's own
// sight is (Landscape::Visible). The count of those seen.
constexpr int ObjectiveViewPoints = 7;
int ViewOfObjective(Pos from, Pos objective)
{
    if (!GLandscape)
    {
        return ObjectiveViewPoints;
    }
    const Vector3 eye = ToVector(from) + Vector3(0, 1.1f, 0);
    int seen = 0;
    for (int k = 0; k < ObjectiveViewPoints; k++)
    {
        const float a = k * 6.2831853f / (ObjectiveViewPoints - 1);
        const Pos p = k == 0 ? objective : Pos{objective.x + 40 * std::sin(a), objective.z + 40 * std::cos(a)};
        const Vector3 target = ToVector(p) + Vector3(0, 1.5f, 0);
        seen += GLandscape->Visible(eye, target, 0.3f, nullptr, nullptr, ObjIntersectView) >= 0.5f;
    }
    return seen;
}

// Degrees between two bearings (radians), 0 to 180.
float AngleBetween(float a, float b)
{
    float d = std::fabs(a - b) * 57.29578f;
    while (d > 360)
    {
        d -= 360;
    }
    return d > 180 ? 360 - d : d;
}

// The support-by-fire position: 300 to 600 m from the objective, on its own
// angle: 45 to 135 degrees off the team's line of approach (square to it
// best), and 40 degrees or more off each fire team's (its fire crosses the
// objective, not over the heads of the men going in, and it fires longer
// before they mask it); out of the woods but by them when it can, never
// within 300 m of an enemy intel knows of nor on a fire team's position; and
// above all with a view of the objective (at least 3 of its 7 points seen;
// the most seen first, then the widest angle off every assault, higher
// ground, the woods by it, 450 m out). None with that view: the one that
// sees the most.
Pos SupportByFirePosition(Pos objective, Pos approach, int* viewOut = nullptr)
{
    const float bearing = std::atan2(approach.x - objective.x, approach.z - objective.z);
    const float objectiveY = GLandscape ? GLandscape->SurfaceY(objective.x, objective.z) : 0;
    // the ways the assault goes in: the team's, and each fire team's
    std::vector<float> assaults = {bearing};
    for (const Squad& squad : s_squads)
    {
        assaults.push_back(std::atan2(squad.position.x - objective.x, squad.position.z - objective.z));
    }
    Pos best = Away(objective, approach, -400); // (none at all: towards the approach, 400 m out)
    float bestScore = -1e9f;
    int bestView = 0;
    // (a second pass, any angle, when the fire teams leave none 40 degrees
    // off them all)
    for (int pass = 0; pass < 2 && bestScore == -1e9f; pass++)
    for (float r = 300; r <= 600; r += 50)
    {
        for (int k = -18; k <= 18; k++)
        {
            const float off = k * 7.5f / 57.29578f;
            const float deg = std::fabs(off) * 57.29578f;
            if (deg < 45 || deg > 135)
            {
                continue;
            }
            const float a = bearing + off;
            float separation = 180;
            for (float b : assaults)
            {
                separation = std::min(separation, AngleBetween(a, b));
            }
            if (pass == 0 && separation < 40)
            {
                continue;
            }
            const Pos p{objective.x + r * std::sin(a), objective.z + r * std::cos(a)};
            if (!StandingGround(p) || Woods(p) || KnownEnemyNear(p, objective, 300))
            {
                continue;
            }
            bool taken = false;
            for (const Squad& squad : s_squads)
            {
                taken = taken || Distance(squad.position, p) < 150;
            }
            if (taken)
            {
                continue;
            }
            const int view = ViewOfObjective(p, objective);
            const float height = GLandscape ? GLandscape->SurfaceY(p.x, p.z) - objectiveY : 0;
            const float score = (view >= 3 ? 1000.f : 0.f) + view * 40.f + separation * 0.6f -
                                std::fabs(deg - 90) * 0.3f + height +
                                (WoodsDistance(p, 60) < 60 ? 15.f : 0.f) - std::fabs(r - 450) * 0.02f;
            if (score > bestScore)
            {
                best = p;
                bestScore = score;
                bestView = view;
            }
        }
    }
    if (viewOut)
    {
        *viewOut = bestView;
    }
    return best;
}

// The M2 team keeps this far from the enemy on its way (slow, laden, three
// men: no fight it can win), and the enemy it holds still for.
constexpr float M2Standoff = 300;
constexpr float M2HoldRange = 150;  // it goes to ground only for enemy this close
constexpr float M2SetUpWithin = 900; // no further from the objective than this to set up where it is

// Where the M2 team must not pass within M2Standoff of: the objective, every
// enemy intel knows of, and what it has seen on the way.
std::vector<Pos> M2Threats()
{
    std::vector<Pos> threats = {s_mission.objective};
    for (const Intel& i : s_state.intel)
    {
        const Unit* u = s_state.FindUnit(i.unitId);
        if (u && u->side == Side::East && u->strength > 0)
        {
            threats.push_back(i.pos);
        }
    }
    threats.insert(threats.end(), s_m2Threats.begin(), s_m2Threats.end());
    return threats;
}

// From `from` to `to`, round every threat at the standoff.
std::vector<Pos> M2Route(Pos from, Pos to)
{
    return RouteRound(from, to, M2Standoff, M2Threats());
}

// Enemy close to the M2 team that it knows of (seen by it, within
// M2HoldRange), or null.
const EntityAI* M2Contact(Pos at)
{
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        for (const auto& man : s.soldiers)
        {
            if (Alive(man) && Distance(ToPos(man->Position()), at) < M2HoldRange &&
                SeenBy(s_m2.group, man.GetLink()))
            {
                return man.GetLink();
            }
        }
    }
    return nullptr;
}

// --- Delta as planned (TeamPlan, MissionPlan.hpp) ---

// Walking in to its position before it sets its weapon up there (the mortar,
// the Stingers and the TOW; the M2 team has its own way in, UpdateM2Team).
bool s_deltaWalking = false;
float s_deltaMoveFor = 150; // s it may take to get there before it sets up short of it
// It can't see the objective nor anyone else, since then (-1: it can); the
// moves it has made for that; packing its gun up for one.
float s_deltaBlindSince = -1;
int s_deltaMoves = 0;
bool s_deltaPacking = false;

const TeamPlan& DeltaPlan()
{
    static const TeamPlan none;
    return TeamsPlannable(s_mission) ? s_mission.teamPlan[DeltaTeam] : none;
}

// Where Delta goes: where the player has it, if that still does, else `suggested`.
Pos DeltaPosition(const MissionOffer& o, Pos suggested)
{
    const TeamPlan& p = o.teamPlan[DeltaTeam];
    return TeamsPlannable(o) && p.placed && TeamPlaceProblem(s_state, o, DeltaTeam, p.at).empty() ? p.at : suggested;
}

// Where it goes in, if it walks: the start he gave it, else (with waypoints
// of its own) by the insertion point; false: where the game puts it.
bool DeltaStart(const MissionOffer& o, Pos& at)
{
    const TeamPlan& p = o.teamPlan[DeltaTeam];
    if (!TeamsPlannable(o) || p.vehicle >= 0 || (!p.started && p.route.empty()))
    {
        return false;
    }
    at = p.started && DeltaStartProblem(s_state, o, p.start).empty()
             ? p.start
             : Nearest(Away(GroundWayIn(o), o.objective, 60), 100, StandingGround);
    return true;
}

// How long it may take on its way: 150 s, and its walk at 1.5 m/s beyond the
// short one the game gives it.
float DeltaMoveFor(Pos from, const std::vector<Pos>& way)
{
    float metres = 0;
    for (const Pos& p : way)
    {
        metres += Distance(from, p);
        from = p;
    }
    return 150 + std::max(0.f, metres - 200) / 1.5f;
}

void ResetDelta()
{
    s_m2 = Squad();
    s_m2Phase = M2Phase::None;
    s_deltaWalking = false;
    s_deltaBlindSince = -1;
    s_deltaMoves = 0;
    s_deltaPacking = false;
    s_m2.plan = DeltaPlan();
}

// On foot from `from` to its position by its waypoints; then UpdateDeltaWalk
// has it set up there.
void DeltaWalks(Pos from)
{
    s_deltaWalking = true;
    std::vector<Pos> way;
    for (size_t k = s_m2.routeNext; k < s_m2.plan.route.size(); k++)
    {
        way.push_back(s_m2.plan.route[k].at);
    }
    way.push_back(s_m2.position);
    s_m2MoveSince = s_clock;
    s_deltaMoveFor = DeltaMoveFor(from, way);
    s_m2.nextOrder = 0;
    LOG_INFO(Mission, "Campaign: {} walks in, {} waypoints", M2Callsign, way.size() - 1);
}

void SpawnM2Team()
{
    ResetDelta();
    s_m2Firing = false;
    s_m2Holding = false;
    s_m2Ordered = false;
    s_m2RadioOffered = false;
    s_m2BurstUntil = 0;
    s_m2NextBurst = 0;
    s_m2Threats.clear();
    s_m2Wanted = false;
    s_m2Told = false;
    s_m2MoveSince = s_clock;
    int view = 0;
    const Pos position = DeltaPosition(s_mission, SupportByFirePosition(s_mission.objective, s_mission.insertion, &view));
    view = ViewOfObjective(position, s_mission.objective);
    // it starts a short walk behind its position, not with the team: laden
    // and slow, it would be caught on the way and never get the gun up
    Pos at = Nearest(Away(position, s_mission.objective, 150), 100, StandingGround);
    if (!StandingGround(at) || KnownEnemyNear(at, s_mission.objective, M2Standoff))
    {
        at = Away(s_mission.insertion, s_mission.objective, -30);
    }
    DeltaStart(s_mission, at);
    Spawned team = SpawnGroup(TWest, M2Group, 3, at, 4, 0.7f, 0, "SoldierWB");
    if (team.soldiers.size() < 3)
    {
        LOG_WARN(Mission, "Campaign: the M2 team could not be made");
        return;
    }
    // the gun in its parts: the receiver (the gunner's), the tripod, the
    // barrel bag and the ammunition
    const char* parts[] = {"GR_M2Receiver", "GR_M2Tripod", "GR_M2Ammo"};
    for (int k = 0; k < 3; k++)
    {
        GiveWeapon(team.soldiers[k].GetLink(), parts[k]);
    }
    s_m2.index = 9;
    s_m2.name = M2Callsign;
    s_m2.group = team.group;
    s_m2.soldiers = team.soldiers;
    s_m2.position = position;
    s_m2Facing = std::atan2(s_mission.objective.x - s_m2.position.x, s_mission.objective.z - s_m2.position.z) * 57.29578f;
    // its way there: by the waypoints he gave it, and on 300 m clear of the
    // objective and every enemy known
    s_m2Route.clear();
    Pos from = at;
    for (const PlanPoint& w : s_m2.plan.route)
    {
        s_m2Route.push_back(w.at);
        from = w.at;
    }
    const std::vector<Pos> last = M2Route(from, s_m2.position);
    s_m2Route.insert(s_m2Route.end(), last.begin(), last.end());
    s_deltaMoveFor = DeltaMoveFor(at, s_m2Route);
    s_m2Next = 0;
    s_m2Phase = M2Phase::Moving;
    s_spawned.push_back(std::move(team));
    FixedMarker("gpc_m2", s_m2.position, "Dot", "ColorBlue", std::string(M2Callsign) + " (M2): support by fire");
    LOG_INFO(Mission, "Campaign: {} (the M2 team) to its support-by-fire position {:.0f} m from the objective (sees {} of {} points of it)",
             M2Callsign, Distance(s_m2.position, s_mission.objective), view, ObjectiveViewPoints);
}

// Delta with a mortar: three men a few hundred metres back from the
// insertion point (away from the objective), its fire missions called on
// the map's radio (Echo) or the action menu.
// The mortar's call on the radio (Echo) and the action menu, once.
void MortarCall()
{
    if (s_mortarCall)
    {
        return;
    }
    s_mortarCall = true;
    Exec("gpcampmortar = false; gpcampmtrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.insertion) +
         "]; gpcampmtrig setTriggerActivation [\"ECHO\", \"PRESENT\", true]; gpcampmtrig setTriggerText "
         "\"Mortar fire mission\"; gpcampmtrig setTriggerStatements [\"this\", \"gpcampmortar = true\", \"\"]; "
         "5 setRadioMsg \"Mortar fire mission\"; player addAction [\"Mortar fire mission\", \"gpcampmortar.sqs\"]");
}

void DeltaMortarUp()
{
    SquadOrder(s_m2, "gpcampgroup setBehaviour \"AWARE\"; {_x stop true} forEach units gpcampgroup");
    s_mortarLeft = MortarMissions;
    MortarCall();
    LOG_INFO(Mission, "Campaign: {} (a mortar) set up {:.0f} m from the objective, {} fire missions", M2Callsign,
             Distance(s_m2.position, s_mission.objective), MortarMissions);
}

// A defence's mortars, if there are any: the site's own, or a pit's near it
// (its gunner at his post, when the pit is in the mission).
void DefenceMortarsUp()
{
    if (s_mission.type != MissionType::Defend)
    {
        return;
    }
    const DefenceMortars mortars = MortarsFor(s_state, s_mission.positionId >= 0 ? -1 : s_mission.siteId, s_mission.objective);
    if (!mortars.there)
    {
        return;
    }
    if (!mortars.own)
    {
        s_siteMortar.at = mortars.at;
        for (const MortarPit& pit : s_mortarPits)
        {
            if (pit.west && !s_siteMortar.crewed && Distance(pit.at, mortars.at) < 80)
            {
                s_siteMortar.gunner = pit.gunner;
                s_siteMortar.crewed = true;
            }
        }
    }
    s_siteMortar.there = true;
    s_siteMortar.own = mortars.own;
    s_siteMortar.left = MortarMissions;
    MortarCall();
    FixedMarker("gpc_mortar", s_siteMortar.at, "Dot", "ColorBlue", mortars.own ? "Our mortar" : "Our mortar pit");
    LOG_INFO(Mission, "Campaign: {} on call for the defence, {:.0f} m off, {} fire missions", mortars.own ? "the site's mortar" : "a mortar pit",
             Distance(s_siteMortar.at, s_mission.objective), MortarMissions);
}

void SpawnDeltaMortar()
{
    ResetDelta();
    const Pos at = DeltaPosition(
        s_mission, Nearest(Away(s_mission.insertion, s_mission.objective, 300), 150, StandingGround));
    Pos start = at;
    const bool walks = DeltaStart(s_mission, start);
    Spawned team = SpawnGroup(TWest, M2Group, 3, start, 4, 0.7f, 0, "SoldierWB");
    if (team.soldiers.empty())
    {
        LOG_WARN(Mission, "Campaign: the mortar team could not be made");
        return;
    }
    s_m2.index = 9;
    s_m2.name = M2Callsign;
    s_m2.group = team.group;
    s_m2.soldiers = team.soldiers;
    s_m2.position = at;
    s_spawned.push_back(std::move(team));
    FixedMarker("gpc_m2", at, "Dot", "ColorBlue", std::string(M2Callsign) + " (mortar)");
    if (walks)
    {
        DeltaWalks(start);
        return;
    }
    DeltaMortarUp();
}

// Delta with Stingers: three Stinger men by the insertion point,
// holding there, firing on any enemy aircraft that comes.
void DeltaStingerUp()
{
    SquadOrder(s_m2, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"; "
                     "{_x stop true} forEach units gpcampgroup");
    LOG_INFO(Mission, "Campaign: {} (Stingers) in place {:.0f} m from the objective", M2Callsign,
             Distance(s_m2.position, s_mission.objective));
}

void SpawnDeltaStinger()
{
    ResetDelta();
    const Pos at = DeltaPosition(
        s_mission, Nearest(Away(s_mission.insertion, s_mission.objective, 120), 100, StandingGround));
    Pos start = at;
    const bool walks = DeltaStart(s_mission, start);
    Spawned team = SpawnGroup(TWest, M2Group, 3, start, 4, 0.75f, 0, "SoldierWAA");
    if (team.soldiers.empty())
    {
        LOG_WARN(Mission, "Campaign: the Stinger team could not be made");
        return;
    }
    s_m2.index = 9;
    s_m2.name = M2Callsign;
    s_m2.group = team.group;
    s_m2.soldiers = team.soldiers;
    s_m2.position = at;
    s_spawned.push_back(std::move(team));
    FixedMarker("gpc_m2", at, "Dot", "ColorBlue", std::string(M2Callsign) + " (Stingers)");
    if (walks)
    {
        DeltaWalks(start);
        return;
    }
    DeltaStingerUp();
}

// Delta with a TOW: its team of four, a few metres back from a position
// overlooking the objective (the M2's support-by-fire position), carrying
// the launcher in its parts (the gunner the traverse with the tube, then the
// tripod, the sights and fire control, two missiles; the first two a spare
// missile each), setting it up there; it fires on the armour it sees.
bool s_towSettingUp = false;
float s_towSince = 0;
float s_towFacing = 0;

// At its position: the launcher in its parts set up, facing the objective.
void DeltaTowSetUp()
{
    EntityAI* gunner = s_m2.soldiers.empty() ? nullptr : s_m2.soldiers[0].GetLink();
    if (!Alive(gunner))
    {
        return;
    }
    const Pos at = ToPos(gunner->Position());
    s_towFacing = std::atan2(s_mission.objective.x - at.x, s_mission.objective.z - at.z) * 57.29578f;
    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(gunner)));
    Exec("gpcampman setDir " + Num(s_towFacing) + "; gpcampman selectWeapon \"GR_TOWTraverse\"");
    SquadOrder(s_m2, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"GREEN\"; "
                     "{doStop _x} forEach units gpcampgroup");
    s_towSettingUp = true;
    s_towSince = s_clock;
    LOG_INFO(Mission, "Campaign: {} (a TOW) setting up {:.0f} m from the objective", M2Callsign,
             Distance(at, s_mission.objective));
}

void SpawnDeltaTow()
{
    ResetDelta();
    s_towSettingUp = false;
    const Pos at = DeltaPosition(s_mission, SupportByFirePosition(s_mission.objective, s_mission.insertion, nullptr));
    Pos start = Away(at, s_mission.objective, 3);
    const bool walks = DeltaStart(s_mission, start);
    Spawned team = SpawnGroup(TWest, M2Group, 4, start, 3, 0.75f, 0, "SoldierWB");
    if (team.soldiers.empty())
    {
        LOG_WARN(Mission, "Campaign: the TOW team could not be made");
        return;
    }
    const char* parts[] = {"GR_TOWTraverse", "GR_TOWTripod", "GR_TOWSight", "GR_TOWMissiles"};
    for (size_t k = 0; k < team.soldiers.size() && k < 4; k++)
    {
        GiveWeapon(team.soldiers[k].GetLink(), parts[k]);
    }
    s_m2.index = 9;
    s_m2.name = M2Callsign;
    s_m2.group = team.group;
    s_m2.soldiers = team.soldiers;
    s_m2.position = at;
    s_spawned.push_back(std::move(team));
    FixedMarker("gpc_m2", at, "Dot", "ColorBlue", std::string(M2Callsign) + " (TOW)");
    if (walks)
    {
        DeltaWalks(start);
        return;
    }
    DeltaTowSetUp();
}

// Delta on its way in on foot (DeltaWalks), by its waypoints; then set up. Held
// up too long: set up where it is, if it reaches the objective from there.
void UpdateDeltaWalk()
{
    AIUnit* leader = s_deltaWalking && s_m2.group ? s_m2.group->Leader() : nullptr;
    if (!leader || !leader->GetPerson())
    {
        return;
    }
    ReturnsFire(s_m2.group);
    const Pos at = ToPos(leader->Position());
    if (s_m2.routeNext < s_m2.plan.route.size() && Distance(at, s_m2.plan.route[s_m2.routeNext].at) < 30)
    {
        s_m2.routeNext++;
        s_m2.nextOrder = 0;
    }
    const bool onRoute = s_m2.routeNext < s_m2.plan.route.size();
    const bool late = s_clock - s_m2MoveSince > s_deltaMoveFor;
    if ((!onRoute && Distance(at, s_m2.position) < 15) ||
        (late && TeamPlaceProblem(s_state, s_mission, DeltaTeam, at).empty()))
    {
        s_deltaWalking = false;
        s_m2.position = at;
        MoveMarker("gpc_m2", at, std::string(M2Callsign) + ": in position");
        Hint(std::string(M2Callsign) + (late ? ": can't get to the position, setting up here." : ": in position, setting up."));
        Says(SquadVoice(s_m2), "gp_deltasetup");
        switch (DeltaKind(s_mission.deltaKind))
        {
            case DeltaKind::Mortar:
                DeltaMortarUp();
                break;
            case DeltaKind::TOW:
                DeltaTowSetUp();
                break;
            default:
                DeltaStingerUp();
                break;
        }
        return;
    }
    if (s_m2.nextOrder == 0 || s_clock >= s_m2.nextOrder || Distance(at, s_m2.leg) < 30)
    {
        if (s_m2.nextOrder == 0)
        {
            TravelOrder(s_m2, s_m2.routeNext);
        }
        SquadMoveTowards(s_m2, at, onRoute ? s_m2.plan.route[s_m2.routeNext].at : s_m2.position);
        s_m2.nextOrder = s_clock + 25;
    }
}

// The best place for its gun within 250 m of `at` that sees the objective, in
// reach and clear of the enemy we know of; false: none.
bool BetterDeltaPosition(Pos at, Pos& out)
{
    float bestScore = -1e9f;
    for (float r = 40; r <= 250; r += 35)
    {
        for (int k = 0; k < 16; k++)
        {
            const float a = k * 6.2831853f / 16;
            const Pos p{at.x + r * std::sin(a), at.z + r * std::cos(a)};
            if (!StandingGround(p) || Woods(p) || !TeamPlaceProblem(s_state, s_mission, DeltaTeam, p).empty())
            {
                continue;
            }
            const int view = ViewOfObjective(p, s_mission.objective);
            const float score = view * 40.f - r * 0.3f;
            if (view >= 3 && score > bestScore)
            {
                bestScore = score;
                out = p;
            }
        }
    }
    return bestScore > -1e9f;
}

// The M2 or the TOW up and blind for 45 s (none of the objective in view, no
// enemy its team knows of lately): with the plan's leave, packed up and moved
// to where it sees, three times at most.
void UpdateDeltaReposition()
{
    const DeltaKind kind = DeltaKind(s_mission.deltaKind);
    if (!s_mission.m2Team || !s_m2.plan.reposition || (kind != DeltaKind::M2 && kind != DeltaKind::TOW) || s_m2.soldiers.empty())
    {
        return;
    }
    EntityAI* gunner = s_m2.soldiers[0].GetLink();
    if (!Alive(gunner))
    {
        return;
    }
    if (s_deltaPacking)
    {
        // (packed: on foot with its parts again)
        if (!CrewServed::OnGun(gunner) && !Aboard(s_m2.soldiers[0]))
        {
            s_deltaPacking = false;
            s_m2.plan.route.clear();
            s_m2.routeNext = 0;
            if (kind == DeltaKind::TOW)
            {
                DeltaWalks(ToPos(gunner->Position()));
                return;
            }
            const Pos from = ToPos(gunner->Position());
            s_m2Route = {s_m2.position};
            s_m2Next = 0;
            s_m2MoveSince = s_clock;
            s_deltaMoveFor = DeltaMoveFor(from, s_m2Route);
            s_m2Firing = false;
            s_m2.nextOrder = 0;
            s_m2Phase = M2Phase::Moving;
        }
        return;
    }
    static float next = 0;
    if (!CrewServed::OnGun(gunner) || s_deltaMoves >= 3)
    {
        s_deltaBlindSince = -1;
        return;
    }
    if (s_clock < next && next - s_clock < 10)
    {
        return;
    }
    next = s_clock + 5;
    bool sees = ViewOfObjective(s_m2.position, s_mission.objective) > 0;
    AICenter* center = s_m2.group ? s_m2.group->GetCenter() : nullptr;
    for (int i = 0; !sees && center && i < s_m2.group->GetTargetList().Size(); i++)
    {
        const Target* t = s_m2.group->GetTargetList()[i];
        sees = t && t->IsKnown() && !t->destroyed && Glob.time - t->lastSeen < 30 && center->IsEnemy(t->side);
    }
    if (sees)
    {
        s_deltaBlindSince = -1;
        return;
    }
    s_deltaBlindSince = s_deltaBlindSince < 0 ? s_clock : s_deltaBlindSince;
    Pos to;
    if (s_clock - s_deltaBlindSince < 45)
    {
        return;
    }
    s_deltaBlindSince = -1;
    s_deltaMoves++;
    if (!BetterDeltaPosition(s_m2.position, to) || !CrewServed::PackUp(gunner))
    {
        LOG_INFO(Mission, "Campaign: {} sees nothing, and there is no better place near", M2Callsign);
        return;
    }
    s_deltaPacking = true;
    s_m2.position = to;
    MoveMarker("gpc_m2", to, std::string(M2Callsign) + ": moving here");
    Hint(std::string(M2Callsign) + ": can't see the objective from here, moving.");
    Says(SquadVoice(s_m2), "gp_deltamoving");
    LOG_INFO(Mission, "Campaign: {} sees nothing, moves {:.0f} m", M2Callsign, Distance(ToPos(gunner->Position()), to));
}

// The TOW team setting its launcher up (CrewServed, from the parts they
// carry); if it can't (a part lost on the way, the team broken up), the
// launcher put down for it after a while, its gunner in it.
void UpdateDeltaTow()
{
    if (!s_towSettingUp || s_m2.soldiers.empty())
    {
        return;
    }
    EntityAI* gunner = s_m2.soldiers[0].GetLink();
    if (!gunner || !Alive(gunner))
    {
        s_towSettingUp = false;
        return;
    }
    if (CrewServed::OnGun(gunner))
    {
        s_towSettingUp = false;
        SquadOrder(s_m2, "gpcampgroup setCombatMode \"RED\"");
        Hint(std::string(M2Callsign) + ": TOW up, " + std::to_string(int(Distance(s_m2.position, s_mission.objective))) +
             " m from the objective, engaging armour.");
        Says(SquadVoice(s_m2), "gp_towup");
        LOG_INFO(Mission, "Campaign: {} TOW up", M2Callsign);
        return;
    }
    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(gunner)));
    if (s_clock - s_towSince < 120)
    {
        if (Man* man = dyn_cast<Man>(gunner))
        {
            CrewServed::SetUp(man);
        }
        if (s_clock - s_towSince > 4 && static_cast<int>(s_clock - s_towSince) % 5 == 0)
        {
            Exec("gpcampman setDir " + Num(s_towFacing) + "; gpcampman selectWeapon \"GR_TOWTraverse\"");
        }
        return;
    }
    s_towSettingUp = false;
    const Pos at = ToPos(gunner->Position());
    const Pos gun = Away(at, s_mission.objective, -1);
    LOG_WARN(Mission, "Campaign: {} could not set the TOW up from its parts; putting it down", M2Callsign);
    Exec("gpcampman removeWeapon \"GR_TOWTraverse\"; gpcamptow = \"GR_TOW\" createVehicle " + ScriptPos(gun) +
         "; gpcamptow setPos " + ScriptPos(gun) + "; gpcamptow setDir " + Num(s_towFacing) +
         "; gpcampman moveInGunner gpcamptow");
    SquadOrder(s_m2, "gpcampgroup setCombatMode \"RED\"");
}

void UpdateM2Team()
{
    if (s_m2Phase == M2Phase::None)
    {
        return;
    }
    ReturnsFire(s_m2.group);
    EntityAI* gunner = s_m2.soldiers.empty() ? nullptr : s_m2.soldiers[0].GetLink();
    Person* person = gunner ? dyn_cast<Person>(gunner) : nullptr;
    if (CountAlive(s_m2.soldiers) == 0)
    {
        s_m2Phase = M2Phase::None;
        if (s_m2RadioOffered)
        {
            Exec("3 setRadioMsg \"NULL\"; player removeAction gpcampm2act");
        }
        return;
    }
    const Pos at = person && Alive(person) ? ToPos(person->Position()) : s_m2.position;
    // the radio call to open or cease fire (Charlie, on the map's radio too,
    // and the action menu), from the start: it holds till the gun is up
    const auto callLabel = [] { return s_m2Wanted ? "Delta: cease fire" : "Delta: open fire"; };
    if (!s_m2RadioOffered)
    {
        s_m2RadioOffered = true;
        const std::string label = callLabel();
        Exec("gpcampm2call = false; gpcampm2trig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_m2.position) +
             "]; gpcampm2trig setTriggerActivation [\"CHARLIE\", \"PRESENT\", true]; gpcampm2trig setTriggerText \"" + label +
             "\"; gpcampm2trig setTriggerStatements [\"this\", \"gpcampm2call = true\", \"\"]; 3 setRadioMsg \"" + label +
             "\"; gpcampm2act = player addAction [\"" + label + "\", \"gpcampm2.sqs\"]");
    }
    if (!s_m2Told)
    {
        s_m2Told = true;
        Hint(std::string(M2Callsign) + ": moving to the support-by-fire position, " +
             std::to_string(int(Distance(at, s_m2.position))) + " m to go. Radio Charlie (or the action menu) to open fire.");
        Says(SquadVoice(s_m2), "gp_deltamoving");
    }
    const bool wasWanted = s_m2Wanted;
    if (EvalBool("gpcampm2call"))
    {
        Exec("gpcampm2call = false");
        s_m2Ordered = true;
        s_m2Wanted = !s_m2Wanted;
        // (the stock orders to fire name Bravo and Charlie)
        Says(GWorld->PlayerOn(), s_m2Wanted ? "gp_deltaopenfire" : "gp_deltaceasefire");
        RadioFrom(SquadVoice(s_m2), PickLine({"GP_Wilco", "GP_YesSir", "GP_Acknowledged"}));
        if (s_m2Phase != M2Phase::Up)
        {
            Hint(std::string(M2Callsign) + (s_m2Wanted ? ": will open fire as soon as the gun is up."
                                                        : ": will hold fire when the gun is up."));
        }
    }
    // ... and by itself once the assault opens (unless told otherwise)
    else if (!s_m2Ordered && !s_m2Wanted && (s_assaulting || s_assaultMusic || !AssaultSignal().empty()))
    {
        s_m2Wanted = true;
    }
    if (s_m2Wanted != wasWanted)
    {
        const std::string label = callLabel();
        Exec("3 setRadioMsg \"" + label + "\"; gpcampm2trig setTriggerText \"" + label +
             "\"; player removeAction gpcampm2act; gpcampm2act = player addAction [\"" + label + "\", \"gpcampm2.sqs\"]");
    }
    if (s_m2Phase == M2Phase::Moving)
    {
        // the gun down facing the objective, here
        const auto setUp = [&](const std::string& news)
        {
            s_m2.position = at;
            s_m2Facing = std::atan2(s_mission.objective.x - at.x, s_mission.objective.z - at.z) * 57.29578f;
            s_m2Phase = M2Phase::SettingUp;
            s_m2SetupSince = s_clock;
            s_m2Holding = false;
            SquadOrder(s_m2, "{doStop _x; _x setUnitPos \"AUTO\"} forEach units gpcampgroup; gpcampgroup setCombatMode \"GREEN\"");
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(gunner)));
            Exec("gpcampman setDir " + Num(s_m2Facing) + "; gpcampman selectWeapon \"GR_M2Receiver\"");
            Hint(std::string(M2Callsign) + news);
            Says(SquadVoice(s_m2), "gp_deltasetup");
            LOG_INFO(Mission, "Campaign: {} setting up, {:.0f} m from the objective", M2Callsign,
                     Distance(at, s_mission.objective));
        };
        if (Distance(at, s_m2.position) < 15)
        {
            setUp(": in position, setting up the M2.");
            return;
        }
        // kept from its position too long (it took a long way round, or
        // keeps going to ground): the gun up where it is, if the objective is
        // in reach from there
        const bool nearEnough = Distance(at, s_mission.objective) < M2SetUpWithin;
        if (nearEnough && s_clock - s_m2MoveSince > s_deltaMoveFor)
        {
            setUp(": can't get to the position, setting up the M2 here.");
            return;
        }
        // enemy close that it has seen: down and still, holding its fire,
        // until it has been clear for 20 s; then on round it
        if (const EntityAI* contact = M2Contact(at))
        {
            s_m2ClearSince = s_clock;
            if (!s_m2Holding)
            {
                s_m2Holding = true;
                s_m2HoldSince = s_clock;
                s_m2Threats.push_back(ToPos(contact->Position()));
                SquadOrder(s_m2, "{doStop _x; _x setUnitPos \"DOWN\"} forEach units gpcampgroup; "
                                 "gpcampgroup setBehaviour \"STEALTH\"; gpcampgroup setCombatMode \"GREEN\"");
                Hint(std::string(M2Callsign) + ": enemy " + std::to_string(int(Distance(ToPos(contact->Position()), at))) +
                     " m from us, holding still.");
                Says(SquadVoice(s_m2), "gp_deltaholding");
                LOG_INFO(Mission, "Campaign: {} holds: enemy {:.0f} m off", M2Callsign,
                         Distance(ToPos(contact->Position()), at));
            }
            else if (nearEnough && s_clock - s_m2HoldSince > 40)
            {
                setUp(": pinned short of the position, setting up the M2 here.");
            }
            return;
        }
        if (s_m2Holding)
        {
            if (s_clock - s_m2ClearSince < 20)
            {
                return;
            }
            // clear: a new way round what it saw
            s_m2Holding = false;
            s_m2Route = M2Route(at, s_m2.position);
            s_m2Next = 0;
            s_m2.nextOrder = 0;
            SquadOrder(s_m2, "{_x setUnitPos \"AUTO\"} forEach units gpcampgroup");
            Hint(std::string(M2Callsign) + ": clear, moving on round them.");
            Says(SquadVoice(s_m2), "gp_deltaclear");
        }
        // on along its route, point by point
        while (s_m2Next + 1 < s_m2Route.size() && Distance(at, s_m2Route[s_m2Next]) < 25)
        {
            s_m2Next++;
            s_m2.nextOrder = 0;
        }
        const Pos target = s_m2Next < s_m2Route.size() ? s_m2Route[s_m2Next] : s_m2.position;
        if (s_m2.nextOrder == 0 || s_clock >= s_m2.nextOrder || Distance(at, s_m2.leg) < 30)
        {
            TravelOrder(s_m2, s_m2Next);
            SquadMoveTowards(s_m2, at, target);
            s_m2.nextOrder = s_clock + 25;
        }
        return;
    }
    if (s_m2Phase == M2Phase::SettingUp)
    {
        // the part in his hands (selectWeapon takes a moment), the others by
        // him: set up; or it is up already (CrewServed put him in the gun)
        if (CrewServed::OnGun(gunner))
        {
            s_m2Phase = M2Phase::Up;
            SquadOrder(s_m2, "gpcampgroup setCombatMode \"GREEN\"");
            Hint(std::string(M2Callsign) + ": M2 up, " + std::to_string(int(Distance(s_m2.position, s_mission.objective))) +
                 " m from the objective. Holding fire until the assault opens (radio Charlie: open fire).");
            Says(SquadVoice(s_m2), "gp_gunup");
            LOG_INFO(Mission, "Campaign: {} M2 up", M2Callsign);
            return;
        }
        Man* man = gunner ? dyn_cast<Man>(gunner) : nullptr;
        if (man && Alive(gunner) && s_clock - s_m2SetupSince < 60)
        {
            CrewServed::SetUp(man);
            if (s_clock - s_m2SetupSince > 4)
            {
                Exec("gpcampman setDir " + Num(s_m2Facing) + "; gpcampman selectWeapon \"GR_M2Receiver\"");
            }
        }
        return;
    }
    // up: firing or not, as called (the call itself is above)
    if (s_m2Wanted != s_m2Firing)
    {
        s_m2Firing = s_m2Wanted;
        s_m2NextBurst = s_clock;
        // (area fire only: none of its own at what it sees)
        SquadOrder(s_m2, s_m2Firing ? std::string("gpcampgroup setCombatMode \"") +
                                          (s_m2.plan.fire == FireRule::Area ? "GREEN" : "RED") +
                                          "\"; gpcampgroup setBehaviour \"COMBAT\""
                                    : "gpcampgroup setCombatMode \"GREEN\"");
        Hint(std::string(M2Callsign) + (s_m2Firing ? ": firing on the objective." : ": ceasing fire."));
        Says(SquadVoice(s_m2), s_m2Firing ? "gp_deltafiring" : "gp_deltaceasing");
        LOG_INFO(Mission, "Campaign: {} {}", M2Callsign, s_m2Firing ? "opens fire on the objective" : "ceases fire");
    }
}

// Every frame: the M2 firing on the objective in bursts, at points round it
// (buildings and all, the defenders inside them), whatever its gunner sees:
// a burst of BurstLength s every BurstEvery s, at a new point each time.
void UpdateM2AreaFire()
{
    constexpr float BurstLength = 2.5f, BurstEvery = 5.0f, AreaRadius = 25.0f;
    if (s_m2Phase != M2Phase::Up || !s_m2Firing || s_deltaPacking || s_m2.plan.fire == FireRule::Aimed || s_m2.soldiers.empty())
    {
        return;
    }
    EntityAI* gunner = s_m2.soldiers[0].GetLink();
    Person* person = gunner && Alive(gunner) ? dyn_cast<Person>(gunner) : nullptr;
    AIUnit* unit = person ? person->Brain() : nullptr;
    EntityAI* gun = unit ? unit->GetVehicle() : nullptr;
    if (!gun || gun == gunner || !CrewServed::OnGun(gunner))
    {
        return;
    }
    if (s_clock >= s_m2NextBurst)
    {
        s_m2NextBurst = s_clock + BurstEvery;
        s_m2BurstUntil = s_clock + BurstLength;
        const float a = GRandGen.RandomValue() * 6.2831853f;
        const float r = std::sqrt(GRandGen.RandomValue()) * AreaRadius;
        const float h = 1.0f + GRandGen.RandomValue() * 3.0f; // windows, walls, the ground floor and the one above
        const Pos p{s_mission.objective.x + r * std::sin(a), s_mission.objective.z + r * std::cos(a)};
        GWorld->GetGameState()->VarSet("gpcampm2gun", GameValueExt(static_cast<Object*>(gun)));
        Exec("gpcampm2gun doWatch [" + Num(p.x) + "," + Num(p.z) + "," + Num(h) + "]");
    }
    if (s_clock < s_m2BurstUntil)
    {
        GWorld->GetGameState()->VarSet("gpcampm2gun", GameValueExt(static_cast<Object*>(gun)));
        Exec("gpcampm2gun fire (weapons gpcampm2gun select 0)");
    }
}

// --- contact reports between the teams --------------------------------------
// A fire team (Bravo, Charlie) or the M2 team that sees the enemy tells Alpha
// on the radio: "Alpha, this is Bravo, contact, enemy, four men, BMP, 032047".
// One report a 100 m grid square, naming all there is in it, also what the
// team has not seen yet; the square again only when something
// new is there (and not within 45 s), or after five minutes.

struct ContactSquare
{
    float at = -1e9f;
    std::set<const EntityAI*> told; // what the last report named
};
std::map<std::string, ContactSquare> s_contactSquares;
std::map<std::string, float> s_teamToldAt; // each team's last report
float s_contactCheck = 0;
float s_contactToldAt = -1e9f; // the last report from any team

void ResetContactReports()
{
    s_contactSquares.clear();
    s_teamToldAt.clear();
    s_contactCheck = 0;
    s_contactToldAt = -1e9f;
}

std::string GridOf(Vector3Par p)
{
    char grid[8] = {};
    GridReference::Format6(p.X(), p.Z(), grid);
    return grid;
}

// What a vehicle is called on the radio: its own word when the voice has one
bool VoiceHasWord(const RString& word)
{
    return word.GetLength() > 0 && (Pars >> "CfgVoice" >> "Words").FindEntry(word);
}

// All the enemy alive in the square: men on foot, and vehicles by type
std::vector<ContactReport::Item> ContactsIn(const std::string& grid, AICenter* ours, std::set<const EntityAI*>& all)
{
    int men = 0;
    std::vector<std::pair<const EntityAIType*, int>> vehicles;
    for (TargetSide side : {TEast, TWest, TGuerrila})
    {
        AICenter* center = GWorld ? GWorld->GetCenter(side) : nullptr;
        if (!center || !ours->IsEnemy(side))
        {
            continue;
        }
        for (int g = 0; g < center->NGroups(); g++)
        {
            AIGroup* group = center->GetGroup(g);
            for (int id = 1; group && id <= MAX_UNITS_PER_GROUP; id++)
            {
                AIUnit* unit = group->UnitWithID(id);
                if (!unit || unit->GetLifeState() != AIUnit::LSAlive)
                {
                    continue;
                }
                EntityAI* ai = unit->GetVehicleIn() ? (EntityAI*)unit->GetVehicleIn() : (EntityAI*)unit->GetPerson();
                if (!ai || all.count(ai) || GridOf(ai->Position()) != grid)
                {
                    continue;
                }
                all.insert(ai);
                if (!unit->GetVehicleIn())
                {
                    men++;
                    continue;
                }
                const EntityAIType* type = ai->GetType();
                auto it = std::find_if(vehicles.begin(), vehicles.end(), [&](const auto& v) { return v.first == type; });
                if (it == vehicles.end())
                {
                    vehicles.push_back({type, 1});
                }
                else
                {
                    it->second++;
                }
            }
        }
    }
    std::vector<ContactReport::Item> items;
    if (men > 0)
    {
        // (the voice has "man" and no "men")
        items.push_back({"man", "man", "men", men});
    }
    for (const auto& [type, n] : vehicles)
    {
        const RString sound = type->GetNameSound();
        items.push_back({VoiceHasWord(sound) ? std::string((const char*)sound) : std::string("vehicle"),
                         std::string((const char*)type->GetDisplayName()), "", n});
    }
    return items;
}

// One team's look round: the squares where it sees the enemy now, and whether
// it can tell they are the enemy (else "unknown")
void TeamContacts(AIGroup* group, AICenter* ours, std::map<std::string, bool>& squares)
{
    const TargetList& list = group->GetTargetList();
    for (int i = 0; i < list.Size(); i++)
    {
        const Target* t = list[i];
        EntityAI* ai = t ? t->idExact.GetLink() : nullptr;
        if (!ai || !t->IsKnown() || t->destroyed || !Alive(ai) || Glob.time - t->lastSeen > 5)
        {
            continue;
        }
        const bool identified = t->side != TSideUnknown;
        if (identified ? !ours->IsEnemy(t->side) : !ours->IsEnemy(ai->GetTargetSide()))
        {
            continue;
        }
        bool& enemy = squares[GridOf(t->position)];
        enemy = enemy || identified;
    }
}

bool ReportContact(const Squad& team, const std::string& grid, bool enemy, AICenter* ours, float now)
{
    std::set<const EntityAI*> all;
    std::vector<ContactReport::Item> items = ContactsIn(grid, ours, all);
    if (items.empty())
    {
        return false;
    }
    ContactSquare& square = s_contactSquares[grid];
    bool news = false;
    for (const EntityAI* ai : all)
    {
        news = news || !square.told.count(ai);
    }
    if (!(now - square.at > 300 || (news && now - square.at > 45)))
    {
        return false;
    }
    EntityAI* voice = SquadVoice(team);
    AIUnit* sender = voice ? voice->CommanderUnit() : nullptr;
    if (!sender)
    {
        return false;
    }
    static int turn = 0;
    const ContactReport::Line line = ContactReport::Compose("Alpha", team.name, (turn++ % 2) == 0, enemy, items, grid);
    ours->GetRadio().Transmit(new RadioMessageSpoken(sender, ContactReport::Joined(line.words).c_str(), line.text.c_str()),
                              ours->GetLanguage());
    square.at = now;
    square.told = all;
    LOG_INFO(Mission, "Campaign: contact report: {}", line.text);
    return true;
}

void UpdateContactReports()
{
    const float now = s_clock;
    if (now < s_contactCheck)
    {
        return;
    }
    s_contactCheck = now + 1;
    if (now - s_contactToldAt < 8)
    {
        return;
    }
    std::vector<const Squad*> teams;
    for (const Squad& squad : s_squads)
    {
        teams.push_back(&squad);
    }
    if (s_m2Phase != M2Phase::None)
    {
        teams.push_back(&s_m2);
    }
    for (const Squad* team : teams)
    {
        AIGroup* group = team->group;
        AICenter* ours = group ? group->GetCenter() : nullptr;
        if (!ours || team->name.empty() || (team != &s_m2 && team->phase == SquadPhase::Aboard))
        {
            continue;
        }
        auto told = s_teamToldAt.find(team->name);
        if (told != s_teamToldAt.end() && now - told->second < 20)
        {
            continue;
        }
        std::map<std::string, bool> squares;
        TeamContacts(group, ours, squares);
        for (const auto& [grid, enemy] : squares)
        {
            if (ReportContact(*team, grid, enemy, ours, now))
            {
                s_teamToldAt[team->name] = now;
                s_contactToldAt = now;
                return; // one report at a time on the radio
            }
        }
    }
}

void UpdateSquads()
{
    if (s_squads.empty())
    {
        // the team alone: the assault's track once it opens all the same
        if (s_mission.type == MissionType::Assault && !s_assaultMusic && !AssaultSignal().empty())
        {
            s_assaultMusic = true;
            PlayMusic(s_mission.landing ? MusicBigAssault : MusicSmallAssault, 1);
        }
        return;
    }
    const std::string why = AssaultSignal();
    if (!why.empty() && BarrageOn())
    {
        static float told = -1e9f;
        if (s_clock - told > 30)
        {
            told = s_clock;
            LOG_INFO(Mission, "Campaign: the assault waits for the barrage to lift ({})", why);
        }
    }
    else
    {
        if (!why.empty() && !s_assaulting)
        {
            s_assaulting = true;
            if (!s_assaultMusic)
            {
                s_assaultMusic = true;
                PlayMusic(s_mission.landing || s_mission.friendlySupport > FireTeam ? MusicBigAssault : MusicSmallAssault, 1);
            }
        }
        // each team as its plan has it (TeamGoes); one under the player's orders as he says
        const bool radio = EvalBool("gpcampgo");
        std::vector<Squad*> going;
        std::string reason = why;
        for (Squad& squad : s_squads)
        {
            if (squad.go || squad.ordered || squad.phase == SquadPhase::Aboard || CountAlive(squad.soldiers) == 0)
            {
                continue;
            }
            const bool hit = squad.plan.go == TeamGo::Contact &&
                             (SquadUnderFire(squad) ||
                              (squad.group && UnderFire::InContact(squad.group->UnderFireState(), Glob.time.toFloat())));
            const bool there = squad.phase == SquadPhase::InPosition;
            if (TeamGoes(squad.plan.go, radio, s_assaulting, hit, there))
            {
                going.push_back(&squad);
                reason = !reason.empty() ? reason : hit ? "under fire" : there ? "in position" : "the assault has opened";
            }
        }
        if (!going.empty())
        {
            SendTeams(going, reason);
        }
    }
    for (Squad& squad : s_squads)
    {
        UpdateSquad(squad);
    }
}

void CloseReport();

int ForceAlive(); // (the offensive's, below)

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
    r.documents = s_documentsTaken;
    r.campPapers = s_campPapersTaken;
    r.enemyHqHit = s_hqPost && s_hqPost->IsDammageDestroyed();
    r.enemyReconHit = s_hqRecon && s_hqRecon->IsDammageDestroyed();
    r.radarSpotted = s_radarSpotted;
    r.radarIntel = s_radarIntel;
    r.radarCaptured = s_radarCaptured;
    r.radarDestroyed = !s_radarCaptured && s_radar && s_radar->IsDammageDestroyed();
    r.enemyScudHit = s_hqScud && s_hqScud->IsDammageDestroyed();
    r.enemyShipHit = s_ship && s_ship->IsDammageDestroyed();
    r.enemyShipLaunchers = int(s_shipLauncherOut[0]) + int(s_shipLauncherOut[1]);
    r.enemyShipCrippled = s_shipCharges > 0;
    r.enemySubHit = s_sub && s_sub->IsDammageDestroyed();
    r.officerKilled = s_officerSpawned && !Alive(s_officer);
    r.commander = s_gubaTaken ? 1 : s_gubaSpawned && !Alive(s_guba) ? 2 : 0; // (General Guba)
    r.alerted = s_alerted;
    r.secondaryDone = s_secondaryDone;
    r.report = s_report;
    if (s_reportOpen)
    {
        CloseReport();
    }
    r.friendlyLost = r.friendlyStart - CountAlive(s_team);
    for (const MannedPosition& m : s_positions)
    {
        r.positionLost += m.id == s_mission.positionId ? int(m.men.size()) - CountAlive(m.men) : 0;
    }
    for (const auto& [id, unit] : s_soldierUnit)
    {
        if (!Alive(unit))
        {
            r.soldiersLost.push_back(id);
        }
    }
    for (const Spawned& s : s_spawned)
    {
        const int dead = int(s.soldiers.size()) - CountAlive(s.soldiers);
        if (s.unitId == M2Group)
        {
            r.m2Lost += dead;
            continue;
        }
        if (s.unitId == OurGarrison)
        {
            r.garrisonLost += dead;
            continue;
        }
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
        if (s.maxSeen > 0 && s.unitId < RadarGuards)
        {
            // one unit in several groups (a garrison, its sentries, its
            // observation post): what was seen of each, added up, where the
            // most of it was
            auto same = std::find_if(r.spotted.begin(), r.spotted.end(),
                                     [&](const Spotted& sp) { return sp.unitId == s.unitId; });
            if (same == r.spotted.end())
            {
                r.spotted.push_back({s.unitId, s.maxSeen, ToPos(s.seenAt)});
            }
            else
            {
                if (s.maxSeen > same->seen)
                {
                    same->pos = ToPos(s.seenAt);
                }
                same->seen += s.maxSeen;
            }
        }
    }
    // each fire team's own losses, by its callsign's order
    for (const Squad& squad : s_squads)
    {
        if (squad.index != DeltaTeam) // (Delta's are counted apart)
        {
            r.fireTeamLost.push_back(int(squad.soldiers.size()) - CountAlive(squad.soldiers));
        }
    }
    // the air war: each aircraft lost and its crew alive at the end; a
    // rescue's crew brought out, a hunt's taken
    for (const Aircraft& air : s_aircraft)
    {
        if (!air.lost)
        {
            continue;
        }
        int alive = 0;
        for (const auto& man : air.men)
        {
            alive += Alive(man) ? 1 : 0;
        }
        r.aircraftDown.push_back({air.ours ? Side::West : Side::East, air.wreck, alive, air.name, air.cas >= 0 && !air.escort});
        if (air.cas >= 0 && !air.escort)
        {
            r.casLost.push_back(air.cas);
        }
    }
    CountWounded(r, won);
    r.squadVehicleLost = s_squadArmour.lost;
    for (const Squad& squad : s_squads)
    {
        if (squad.vehicleLost)
        {
            r.teamVehiclesLost.push_back(squad.vehicleKind);
        }
    }
    r.stagesTaken = s_stagesTaken;
    for (const EnemyArmour& a : s_enemyArmour)
    {
        r.enemyVehicles.push_back({a.kind, a.fate});
    }
    r.reserveCommitted = s_reserveSent > 0;
    if (s_mission.type == MissionType::Rescue)
    {
        r.crewRescued = CrewCount(CrewState::WithUs);
        r.crewKilled = CrewDead();
    }
    else if (s_mission.type == MissionType::Hunt || s_mission.type == MissionType::Intercept ||
             s_mission.type == MissionType::Saboteurs)
    {
        r.crewCaptured = CrewCount(CrewState::Taken) + CrewCount(CrewState::GaveUp);
        r.crewKilled = CrewDead();
    }
    r.assetLost = s_mission.type == MissionType::Saboteurs && s_sabAssetLost;
    PlayMusic(!won ? MusicDefeat : s_mission.type == MissionType::Recon ? MusicReconDone : MusicVictory, 2);
    s_debrief = Apply(s_state, s_mission, r);
    {
        const std::vector<std::string> fought = PositionsAfterMission();
        s_debrief.insert(s_debrief.end(), fought.begin(), fought.end());
        const std::string stamp = ClockText(s_state, s_state.minutes);
        for (const std::string& line : fought)
        {
            s_state.log.push_back(stamp + ": " + line);
        }
    }
    // the enemy's turn: what it did that we could see
    // (a special team's mission: he has not had his yet, the turn goes on)
    if (s_mission.special == SpecialNone)
    {
        const std::vector<std::string> moves = EnemyTurn(s_state);
        s_debrief.insert(s_debrief.end(), moves.begin(), moves.end());
    }
    // the field positions as the front now stands
    if (s_mission.special == SpecialNone)
    {
        const std::vector<std::string> moves = TurnPositions();
        s_debrief.insert(s_debrief.end(), moves.begin(), moves.end());
    }
    // and whether the war is over (the capital taken, the base lost, no team
    // left; hard mode's last operation)
    {
        std::vector<std::string> end;
        if (CampaignOutcome(s_state, end) != CampaignGoesOn)
        {
            LOG_INFO(Mission, "Campaign: over, {}: {}", CampaignResultTitle(s_state.outcome), s_state.outcomeWhy);
        }
        s_debrief.insert(s_debrief.end(), end.begin(), end.end());
    }
    s_debriefWon = won;
    RemoveBriefing(); // the next start opens on the campaign screen
    ObjectiveStatus(0, won || s_reconSeen ? "DONE" : "FAILED");
    ObjectiveStatus(1, won ? "DONE" : "FAILED");
    if (s_mission.secondaryUnitId >= 0 && !s_secondaryDone)
    {
        ObjectiveStatus(2, "FAILED");
    }
    if (IsOffensive(s_mission))
    {
        const int n = int(s_mission.stages.size());
        for (int k = 0; k < n; k++)
        {
            ObjectiveStatus(k, k < s_stagesTaken ? "DONE" : "FAILED");
        }
        ObjectiveStatus(n, won && ForceAlive() >= s_forceStart * (1 - OffensiveCasualties) ? "DONE" : "FAILED");
    }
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
    if (won)
    {
        // a few seconds with the camera circling the objective first (the
        // mission's gpcampoutro.sqs, written with its briefing)
        s_phase = Phase::Outro;
        s_outroStart = s_clock;
        Exec("gpcampoutrodone = false; gpcampox = " + Num(s_mission.objective.x) + "; gpcampoz = " +
             Num(s_mission.objective.z) + "; [] exec \"gpcampoutro.sqs\"");
        return;
    }
    ShowDebrief();
}

// The debriefing's screen up (the mouse free for it).
void ShowDebrief()
{
    s_phase = Phase::Debrief;
    s_savedGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

// The outro's script done (or, should it never end, after 30 s): the
// debriefing.
void UpdateOutro()
{
    if (EvalBool("gpcampoutrodone"))
    {
        ShowDebrief();
    }
    else if (s_clock - s_outroStart > 30)
    {
        Exec("player cameraEffect [\"terminate\", \"back\"]; titleCut [\"\", \"BLACK IN\", 1]");
        ShowDebrief();
    }
}

// --- the recon report -------------------------------------------------------

// Where everything the report could name is now: the enemy's soldiers (the
// campaign's), and any vehicle not ours (an empty one too: the outpost's
// car, its ammo).
ReportSnapshot TakeSnapshot()
{
    ReportSnapshot now;
    for (size_t g = 0; g < s_spawned.size(); g++)
    {
        const Spawned& s = s_spawned[g];
        // (a road patrol of his roves too)
        const Unit* unit = s.unitId >= 0 ? s_state.FindUnit(s.unitId) : nullptr;
        const bool roving = s.role == PatrolRole::Roving || (unit && unit->kind == UnitKind::Patrol && !s.atObjective);
        for (const auto& ai : s.soldiers)
        {
            if (s.unitId >= 0 && Alive(ai))
            {
                ReportSighting man;
                man.kind = roving ? ReportKind::Roving : ReportKind::Infantry;
                man.pos = ToPos(ai->Position());
                man.group = int(g);
                man.unitId = unit ? s.unitId : -1;
                man.hasHome = s.hasHome;
                man.home = s.home;
                now.push_back(man);
            }
        }
    }
    for (const FieldPosition& p : s_state.positions)
    {
        if (p.side == Side::East && p.kind == PositionKind::PatrolCamp &&
            std::any_of(s_positions.begin(), s_positions.end(), [&](const MannedPosition& m) { return m.id == p.id; }))
        {
            now.push_back({ReportKind::PatrolCamp, p.pos});
        }
    }
    for (int i = 0; i < GWorld->NVehicles(); i++)
    {
        EntityAI* ai = dyn_cast<EntityAI>(GWorld->GetVehicle(i));
        if (!ai || ai->IsDammageDestroyed() || ai->GetTargetSide() == TWest ||
            Distance(ToPos(ai->Position()), s_mission.centre) > s_mission.boundary + 1000)
        {
            continue;
        }
        const EntityAIType* type = ai->GetType();
        if (type->IsKindOf(GWorld->Preloaded(VTypeMan)))
        {
            continue;
        }
        std::string name = (const char*)type->GetName();
        std::transform(name.begin(), name.end(), name.begin(), [](char c) { return char(std::tolower(c)); });
        const bool supply = name.find("ammo") != std::string::npos || name.find("fuel") != std::string::npos ||
                            name.find("repair") != std::string::npos;
        ReportKind is;
        if (supply)
        {
            is = ReportKind::Support;
        }
        else if (type->IsKindOf(VehicleTypes.New("M2StaticMG")))
        {
            // (the M2, the NSV, the AGS: tanks to the engine, derived from the M113)
            is = ReportKind::StaticWeapon;
        }
        else if (type->IsKindOf(GWorld->Preloaded(VTypeAir)))
        {
            is = ReportKind::Aircraft;
        }
        else if (type->IsKindOf(GWorld->Preloaded(VTypeTank)))
        {
            is = ReportKind::Armour;
        }
        else if (type->IsKindOf(GWorld->Preloaded(VTypeCar)))
        {
            is = ReportKind::Vehicles;
        }
        else
        {
            continue; // tents, sandbags, tables
        }
        now.push_back({is, ToPos(ai->Position())});
    }
    return now;
}

// Every ReportEvery seconds of the mission, where everything was (the last
// ReportHistory of them kept): a line is checked against each, so a patrol
// counts in the square it was in when the team saw it, not only the one it
// has walked on to.
constexpr float ReportEvery = 15;
constexpr size_t ReportHistory = 80; // 20 minutes
void UpdateReportHistory()
{
    if (s_clock < s_nextSnapshot)
    {
        return;
    }
    s_nextSnapshot = s_clock + ReportEvery;
    s_history.push_back(TakeSnapshot());
    if (s_history.size() > ReportHistory)
    {
        s_history.erase(s_history.begin());
    }
}

void OpenReport()
{
    s_reportOpen = true;
    s_reportError.clear();
    if (s_reportRows.empty())
    {
        s_reportRows.push_back({});
    }
    s_reportGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
    LOG_INFO(Mission, "Campaign: recon report form open");
}

void CloseReport()
{
    s_reportOpen = false;
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_reportGrab);
    }
}

// --- artillery -------------------------------------------------------------------

// Our men's positions (the team's, the other squads', the M2 team's): Danger
// Close is called for them.
std::vector<Pos> FriendPositions()
{
    std::vector<Pos> friends;
    for (AIGroup* g : SideGroups(true))
    {
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = g->UnitWithID(id); unit && unit->GetPerson())
            {
                friends.push_back(ToPos(unit->Position()));
            }
        }
    }
    return friends;
}

bool SiteMortarUp()
{
    return s_siteMortar.there && s_siteMortar.left > 0 && (!s_siteMortar.crewed || Alive(s_siteMortar.gunner));
}
int MortarLeft()
{
    return s_mortarLeft + (SiteMortarUp() ? s_siteMortar.left : 0);
}
// (Delta's first, when it has one)
bool SiteFires()
{
    return s_mortarLeft <= 0 && s_siteMortar.there;
}

const char* FireCallsign(bool mortar, bool site)
{
    return site ? "Mortar" : mortar ? "Delta" : "Steel Rain";
}

// What they say on the radio: Delta's leader himself, or the battery (which has
// no man in the game: on HQ's radio).
void FireSays(bool mortar, bool site, const char* delta, const char* battery)
{
    if (site)
    {
        // (a pit out of the mission: on the radio, in words only)
        if (Alive(s_siteMortar.gunner))
        {
            Says(s_siteMortar.gunner.GetLink(), delta);
        }
        return;
    }
    mortar ? Says(SquadVoice(s_m2), delta) : HqSays(battery);
}

void OpenFire(bool mortar)
{
    if ((mortar ? MortarLeft() : s_fireLeft) <= 0)
    {
        const bool site = mortar && SiteFires();
        Hint(site && s_siteMortar.left > 0 ? std::string("The mortar does not answer: its crew is dead.")
                                           : std::string(FireCallsign(mortar, site)) + ": no more fire missions for this operation.");
        FireSays(mortar, site, "gp_noammo", "gp_hqfirenone");
        return;
    }
    s_fireMortar = mortar;
    s_fireOpen = true;
    s_fireError.clear();
    s_fireGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

void CloseFire()
{
    s_fireOpen = false;
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_fireGrab);
    }
}

// One round in: HE a shell from high above, smoke a canister, illumination a
// flare high over the target.
void FireRound(Pos at, Round round, bool mortar, bool howitzer)
{
    Person* owner = GWorld ? GWorld->PlayerOn() : nullptr;
    // (the battery's HE: the M198's own 155 mm shell, where the mod has it; a
    // tank's round has next to no blast)
    static const bool has155 = (Pars >> "CfgMagazines").FindEntry("GR_M198_HE") || (Pars >> "CfgWeapons").FindEntry("GR_M198_HE");
    const bool big = howitzer && round == Round::HE && has155;
    const char* magazine = round == Round::HE ? (mortar ? "Mortar" : big ? "GR_M198_HE" : "Shell125")
                           : round == Round::Smoke ? "SmokeShell"
                                                   : "Flare";
    Ref<MagazineType> type = MagazineTypes.New(magazine);
    const AmmoType* ammo = type && type->_modes.Size() > 0 ? type->_modes[0]->_ammo.GetRef() : nullptr;
    if (!ammo || !owner || !GLandscape)
    {
        LOG_WARN(Mission, "Campaign: no {} round to fire", magazine);
        return;
    }
    const float ground = GLandscape->SurfaceYAboveWater(at.x, at.z);
    const float height = round == Round::Illumination ? 650.f : round == Round::Smoke ? 40.f : 300.f;
    const Vector3 speed = round == Round::Illumination ? Vector3(0, 2, 0)
                          : round == Round::Smoke      ? Vector3(0, -40, 0)
                                                       : Vector3(4, -260, 0);
    const Vector3 dir = speed.Normalized();
    Entity* shot = NewShot(owner, ammo, nullptr);
    shot->SetOrient(dir, std::fabs(dir.Y()) > 0.95f ? VForward : VUp);
    shot->SetSpeed(speed);
    shot->SetPosition(Vector3(at.x, ground + height, at.z));
    // (an illumination round's candle: a 155 mm's, burning nearly two minutes,
    // bright)
    if (IlluminatingShell* candle = dynamic_cast<IlluminatingShell*>(shot); candle && round == Round::Illumination)
    {
        candle->SetCandle(110.0f, 3.5f);
    }
    // (the artillery's and the mortars' HE: a heavy shell's burst, fire and smoke)
    if (Shot* fired = dynamic_cast<Shot*>(shot); fired && round == Round::HE && !big)
    {
        fired->SetBigBlast(true);
    }
    GLOB_WORLD->AddFastVehicle(shot);
}

// The fire missions called: shot, splash, the rounds in, rounds complete.
void UpdateFire()
{
    for (FireRun& f : s_fires)
    {
        if (f.done)
        {
            continue;
        }
        if (!f.shotSaid && s_clock >= f.shotAt)
        {
            f.shotSaid = true;
            Hint(std::string(FireCallsign(f.mortar, f.site)) + ": shot, over.");
            FireSays(f.mortar, f.site, "gp_shot", "gp_hqshot");
        }
        if (!f.splashSaid && s_clock >= f.impactAt - 5)
        {
            f.splashSaid = true;
            Hint(std::string(FireCallsign(f.mortar, f.site)) + ": splash, over.");
            FireSays(f.mortar, f.site, "gp_splash", "gp_hqsplash");
        }
        if (s_clock >= f.impactAt && f.fired < f.mission.rounds && s_clock >= f.nextRound)
        {
            // each round somewhere in the area, evenly
            const float a = 6.2831853f * GRandGen.RandomValue();
            const float r = f.mission.spread * std::sqrt(GRandGen.RandomValue());
            const Pos at{f.mission.target.x + r * std::cos(a), f.mission.target.z + r * std::sin(a)};
            FireRound(at, f.mission.round, f.mortar, !f.mortar);
            if (f.mission.round == Round::HE && !f.mortar)
            {
                HeavyRoundAt(at);
            }
            f.fired++;
            f.nextRound = s_clock + (f.mission.round == Round::Illumination ? 15.f : 2.5f);
        }
        if (f.fired >= f.mission.rounds && s_clock >= f.nextRound)
        {
            f.done = true;
            f.doneAt = s_clock;
            Hint(std::string(FireCallsign(f.mortar, f.site)) + ": rounds complete, over.");
            FireSays(f.mortar, f.site, "gp_roundscomplete", "gp_hqroundscomplete");
            LOG_INFO(Mission, "Campaign: fire mission done ({} {} rounds)", f.mission.rounds, RoundName(f.mission.round));
        }
    }
}

// The positions' mortars.
void UpdateMortarPits()
{
    for (MortarPit& pit : s_mortarPits)
    {
        if (s_clock < pit.next || pit.missions >= PitMissions || !Alive(pit.gunner))
        {
            continue;
        }
        if (pit.rounds > 0)
        {
            const float spread = PitSpread * std::pow(0.67f, float(pit.missions));
            const float a = 6.2831853f * GRandGen.RandomValue(), r = spread * std::sqrt(GRandGen.RandomValue());
            FireRound({pit.target.x + r * std::cos(a), pit.target.z + r * std::sin(a)}, Round::HE, true);
            pit.next = s_clock + PitInterval;
            if (--pit.rounds == 0)
            {
                pit.missions++;
                pit.next = s_clock + 60;
            }
            continue;
        }
        pit.next = s_clock + 3;
        // its side's groups about here, and who they see just now
        std::vector<EntityAI*> ours, theirs;
        std::vector<AIGroup*> eyes;
        auto side = [&](const std::vector<OLink<EntityAI>>& men, AIGroup* group, bool west)
        {
            bool near = false;
            for (const auto& man : men)
            {
                if (Alive(man))
                {
                    (west == pit.west ? ours : theirs).push_back(man.GetLink());
                    near = near || Distance(ToPos(man->Position()), pit.at) < PitFar;
                }
            }
            if (west == pit.west && near && group)
            {
                eyes.push_back(group);
            }
        };
        side(s_team, s_playerGroup, true);
        for (const Spawned& s : s_spawned)
        {
            side(s.soldiers, s.group, s.unitId < 0);
        }
        for (EntityAI* man : theirs)
        {
            const Pos at = ToPos(man->Position());
            const float d = Distance(at, pit.at);
            if (d < PitNear || d > PitFar ||
                std::none_of(eyes.begin(), eyes.end(), [&](AIGroup* g) { return SeenBy(g, man); }) ||
                std::any_of(ours.begin(), ours.end(), [&](EntityAI* o) { return Distance(ToPos(o->Position()), at) < PitSafety; }))
            {
                continue;
            }
            pit.target = at;
            pit.rounds = PitRounds;
            pit.next = s_clock + PitLaying;
            LOG_INFO(Mission, "Campaign: {} mortar fires on [{:.0f}, {:.0f}], {:.0f} m off", pit.west ? "our" : "the enemy's", at.x,
                     at.z, d);
            break;
        }
    }
}

// --- close air support -----------------------------------------------------------

Pos Towards(Pos from, Pos to, float metres);

constexpr float CasThreatReach = 1500; // m round the targets: known AA this close keeps an aircraft away
constexpr float CasTargetReach = 300;  // m round a line's grid: what is there is its target
constexpr float CasKindReach = 600;    // ... and the kind it asked for (vehicles move a lot), this far
constexpr float CasOnStation = 180;    // s over the targets before it goes back
constexpr float CasRunIn = 1500;      // a helicopter's initial point, out from the target
constexpr float CasRelease = 450;     // ... and where it breaks away, short of it
constexpr int CasRunsPerTarget = 2;   // runs on a target before the next

// A CAS target done with: destroyed, dead, or a gun or vehicle with none of
// its crew left alive.
bool CasTargetDone(const OLink<EntityAI>& t)
{
    if (!t || t->IsDammageDestroyed())
    {
        return true;
    }
    if (dyn_cast<Person>(t.GetLink()))
    {
        return !Alive(t);
    }
    GWorld->GetGameState()->VarSet("gpcampcrewof", GameValueExt(static_cast<Object*>(t.GetLink())));
    return EvalBool("({alive _x} count crew gpcampcrewof) == 0");
}

const char* const CasKinds[] = {"Infantry", "Vehicles", "Armour", "AA", "Emplaced MG"};
constexpr int CasKindCount = 5;
const char* const CasFrom[] = {"any direction", "the north", "the north-east", "the east", "the south-east",
                               "the south",     "the south-west", "the west",    "the north-west"};
constexpr int CasFromCount = 9;

bool IsKind(const EntityAI* e, const char* cls); // (below)
bool ThreatOf(const EntityAI* e, AirThreat& t);

bool CasKindIs(const EntityAI* e, int kind)
{
    const bool man = dyn_cast<const Person>(e) != nullptr;
    const bool armour = IsKind(e, "Tank");
    AirThreat threat;
    switch (kind)
    {
        case 0:
            return man;
        case 1:
            return !man && !armour && e->GetType()->GetMaxSpeed() >= 2;
        case 2:
            return armour;
        case 3:
            return ThreatOf(e, threat);
        case 4:
            return !man && e->GetType()->GetMaxSpeed() < 2;
        default:
            return false;
    }
}

void OpenCas()
{
    uint32_t left = s_mission.casBought & ~s_casUsed;
    if (!left)
    {
        Hint("No close air support left for this operation.");
        HqSays("gp_hqcasnone");
        return;
    }
    s_casOpen = true;
    s_casError.clear();
    if (s_casRows.empty())
    {
        s_casRows.push_back({});
    }
    for (int a = 0; a < CasAircraftCount; a++)
    {
        if ((left >> a) & 1)
        {
            s_casPick = a;
            break;
        }
    }
    s_casGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

void CloseCas()
{
    s_casOpen = false;
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_casGrab);
    }
}

// The enemy's men and vehicles of the mission (alive), each with the
// vehicle it is in or mans (none: on foot).
std::vector<EntityAI*> EnemyEntities()
{
    std::vector<EntityAI*> out;
    for (AIGroup* g : SideGroups(false))
    {
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            AIUnit* unit = g->UnitWithID(id);
            if (!unit || !unit->GetPerson() || unit->GetLifeState() != AIUnit::LSAlive)
            {
                continue;
            }
            EntityAI* veh = unit->GetVehicle();
            EntityAI* e = veh ? veh : unit->GetPerson();
            if (std::find(out.begin(), out.end(), e) == out.end())
            {
                out.push_back(e);
            }
        }
    }
    return out;
}

bool IsKind(const EntityAI* e, const char* cls)
{
    const EntityAIType* type = e ? e->GetType() : nullptr;
    return type && type->IsKindOf(VehicleTypes.New(cls));
}

// What an enemy is to our aircraft (false: no AA).
bool ThreatOf(const EntityAI* e, AirThreat& t)
{
    if (IsKind(e, "ZSU"))
    {
        t = AirThreat::Shilka;
    }
    else if (IsKind(e, "BMP2"))
    {
        t = AirThreat::BMP2;
    }
    else if (IsKind(e, "T72"))
    {
        t = AirThreat::T72;
    }
    else if (IsKind(e, "SoldierEAA"))
    {
        t = AirThreat::Strela;
    }
    else
    {
        return false;
    }
    return true;
}

// The enemy AA we know of within reach of the targets.
std::vector<AirThreat> KnownThreats(const std::vector<Pos>& targets)
{
    std::vector<AirThreat> threats;
    AIGroup* ours = PlayerGroup();
    for (EntityAI* e : EnemyEntities())
    {
        AirThreat t;
        if (!ThreatOf(e, t) || !ours || !TargetIn(ours, e))
        {
            continue;
        }
        const Pos p = ToPos(e->Position());
        for (const Pos& target : targets)
        {
            if (Distance(p, target) < CasThreatReach)
            {
                threats.push_back(t);
                break;
            }
        }
    }
    return threats;
}

// The order an aircraft takes its targets in: its priority targets near the
// grids (the UH-60 the emplaced guns, the AH-1 BMP-2s, the AH-64 Shilkas then
// BMP-2s), then what is at the lines' grids.
// Is `e` what a CAS request's line asked for (CasKinds)?
bool CasKindIs(const EntityAI* e, int kind);

std::vector<OLink<EntityAI>> CasTargets(CasAircraft a, const std::vector<Pos>& targets, const std::vector<int>& kinds)
{
    std::vector<std::vector<const char*>> priority;
    switch (a)
    {
        case CasAircraft::UH60:
            priority = {{"GR_NSV", "GR_AGS17"}};
            break;
        case CasAircraft::AH1:
            priority = {{"BMP2"}};
            break;
        case CasAircraft::AH64:
            priority = {{"ZSU"}, {"BMP2"}};
            break;
        default:
            break;
    }
    const std::vector<EntityAI*> enemies = EnemyEntities();
    std::vector<OLink<EntityAI>> order;
    auto near = [&](const EntityAI* e, float reach)
    {
        const Pos p = ToPos(e->Position());
        return std::any_of(targets.begin(), targets.end(), [&](Pos t) { return Distance(p, t) < reach; });
    };
    auto add = [&](EntityAI* e)
    {
        if (std::none_of(order.begin(), order.end(), [&](const OLink<EntityAI>& o) { return o.GetLink() == e; }))
        {
            order.push_back(OLink<EntityAI>(e));
        }
    };
    // what each line asked for, at its grid, first
    for (size_t r = 0; r < targets.size() && r < kinds.size(); r++)
    {
        for (EntityAI* e : enemies)
        {
            if (Distance(ToPos(e->Position()), targets[r]) < CasKindReach && CasKindIs(e, kinds[r]))
            {
                add(e);
            }
        }
    }
    for (const auto& classes : priority)
    {
        for (EntityAI* e : enemies)
        {
            if (near(e, 600) && std::any_of(classes.begin(), classes.end(), [&](const char* c) { return IsKind(e, c); }))
            {
                add(e);
            }
        }
    }
    // the lines' targets: vehicles first, then men
    for (int pass = 0; pass < 2; pass++)
    {
        for (EntityAI* e : enemies)
        {
            if (near(e, CasTargetReach) && (pass == 0) == !dyn_cast<Person>(e))
            {
                add(e);
            }
        }
    }
    return order;
}

// People in the place the mission is about (CiviliansPresent): a helicopter of
// ours there takes its guns only.
bool CiviliansAt(const MissionOffer& o)
{
    const Site* site = s_state.FindSite(o.siteId);
    return site && CiviliansPresent(*site);
}
void GunsOnly(EntityAI* heli, const std::string& var)
{
    if (!CiviliansAt(s_mission))
    {
        return;
    }
    std::set<std::string> off;
    for (int i = 0; i < heli->NMagazineSlots(); i++)
    {
        const MagazineSlot& slot = heli->GetMagazineSlot(i);
        const WeaponModeType* mode = heli->GetWeaponMode(i);
        if (slot._weapon && mode && mode->_ammo &&
            (mode->_ammo->_simulation == AmmoShotRocket || mode->_ammo->_simulation == AmmoShotMissile))
        {
            off.insert((const char*)slot._weapon->GetName());
        }
    }
    for (const std::string& weapon : off)
    {
        Exec(var + " removeWeapon \"" + weapon + "\"");
    }
    LOG_INFO(Mission, "Campaign: civilians there: {} rocket and missile launcher(s) left behind", off.size());
}

// The aircraft in from our nearest site (3-5 km out), its crew told of its
// targets, the first of them engaged.
// `escortOf`: where the helicopter it escorts sets out (the escort: ahead of it, SpawnEscort).
void SpawnCas(CasAircraft a, const std::vector<Pos>& targets, const std::vector<int>& kinds, float attackFrom, const Pos* escortOf)
{
    const Pos over = targets.front();
    const Site* base = NearestOwnedSite(over, Side::West, -1);
    const bool plane = a == CasAircraft::A10;
    // (in from the side asked for, else from our nearest site)
    const float out = plane ? 5000.f : 3000.f;
    const Pos from = escortOf ? Towards(s_mission.insertion, *escortOf, 1700)
                     : attackFrom >= 0 ? Pos{over.x + out * std::sin(attackFrom), over.z + out * std::cos(attackFrom)}
                     : base         ? Towards(over, base->pos, out)
                                    : Away(over, s_mission.insertion, -3000);
    Ref<Entity> veh = NewNonAIVehicle(CasClass(a), nullptr);
    EntityAI* air = dyn_cast<EntityAI>(veh.GetRef());
    AIGroup* crew = air && GLandscape ? NewGroup(TWest, from) : nullptr;
    if (!air || !crew)
    {
        LOG_WARN(Mission, "Campaign: no {} to send", CasName(a));
        return;
    }
    const float dir = std::atan2(over.x - from.x, over.z - from.z);
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(dir), 0, std::cos(dir)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(from.x, 0, from.z));
    air->SetTransform(transform);
    const float y = GLandscape->SurfaceYAboveWater(from.x, from.z) + air->MakeAirborne() + (plane ? 250 : 60);
    transform.SetPosition(Vector3(from.x, y, from.z));
    air->SetTransform(transform);
    air->Init(transform);
    GWorld->AddVehicle(air);

    Aircraft entry;
    entry.heli = air;
    entry.crew = crew;
    entry.ours = true;
    entry.name = CasName(a);
    entry.cas = int(a);
    entry.from = from;
    entry.over = over;
    // (a helicopter longer: its attack runs take a minute each)
    entry.leaveAt = s_clock + CasOnStation * (plane ? 1.f : 5.f / 3.f) + Distance(from, over) / (plane ? 120.f : 50.f);
    if (escortOf)
    {
        entry.escort = true;
        entry.name = "Cobra";
        entry.from = *escortOf;
        entry.leaveAt = s_clock + 60 + EscortOnStation;
    }
    else
    {
        entry.targets = CasTargets(a, targets, kinds);
    }
    entry.askedAt = targets;
    entry.askedKinds = kinds;
    entry.nextScan = escortOf ? 0 : s_clock + 15;
    entry.attackFrom = attackFrom;
    const std::string h = "gpcampair" + std::to_string(s_aircraft.size());
    entry.var = h;
    GWorld->GetGameState()->VarSet(h.c_str(), GameValueExt(static_cast<Object*>(air)));
    const Pos ground = Nearest(over, 1500, StandingGround);
    ::CreateUnit(crew, "SoldierWPilot", ToVector(ground), "", 0.8f, RankLieutnant);
    if (!plane)
    {
        ::CreateUnit(crew, "SoldierWPilot", ToVector(ground), "", 0.8f, RankSergeant);
    }
    std::string orders = "((units gpcampgroup) select 0) moveInDriver " + h + "; ";
    if (!plane)
    {
        orders += "((units gpcampgroup) select 1) moveInGunner " + h + "; " + h + " flyInHeight 50; ";
    }
    else
    {
        orders += h + " setVelocity [" + Num(std::sin(dir) * 110) + ", 0, " + Num(std::cos(dir) * 110) + "]; " + h +
                  " flyInHeight 200; ";
    }
    orders += "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"";
    for (const Pos& t : targets)
    {
        orders += "; gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(t) + ", 50]; gpcampwp setWaypointType \"SAD\"";
    }
    Waypoints(crew, orders);
    // the crew told of every target; the first engaged
    for (const auto& t : entry.targets)
    {
        GWorld->GetGameState()->VarSet("gpcamptgt", GameValueExt(static_cast<Object*>(t.GetLink())));
        Waypoints(crew, "gpcampgroup reveal gpcamptgt");
    }
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = crew->UnitWithID(id))
        {
            entry.men.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    if (escortOf)
    {
        GunsOnly(air, h);
    }
    LOG_INFO(Mission, "Campaign: CAS {} in from {:.0f} m ({} of its first target), {} targets ({} lines)", CasName(a), Distance(from, over), GridText(from),
             entry.targets.size(), targets.size());
    s_aircraft.push_back(std::move(entry));
}

// What the escort goes for: whatever of his is by red smoke or an IR strobe of
// ours; then the guns, AA and armour the team or intel knows of (the ones
// that would fire on the landing); once the team is down, the men it knows of too.
std::vector<OLink<EntityAI>> EscortTargets(bool& marked)
{
    constexpr float AtMarker = 80, Round = 900, NearOurs = 60;
    std::vector<OLink<EntityAI>> order;
    std::vector<const SmokeShell*> markers;
    ActiveMarkers(markers);
    const std::vector<EntityAI*> enemies = EnemyEntities();
    auto add = [&](EntityAI* e)
    {
        if (std::none_of(order.begin(), order.end(), [&](const OLink<EntityAI>& o) { return o.GetLink() == e; }))
        {
            order.push_back(OLink<EntityAI>(e));
        }
    };
    for (int pass = 0; pass < 2; pass++)
    {
        for (EntityAI* e : enemies)
        {
            if ((pass == 0) != !dyn_cast<Person>(e))
            {
                continue;
            }
            if (std::any_of(markers.begin(), markers.end(), [&](const SmokeShell* m)
                            { return m->MarkerSide() == TWest && Distance(ToPos(m->Position()), ToPos(e->Position())) < AtMarker; }))
            {
                add(e);
            }
        }
    }
    marked = !order.empty();
    auto known = [&](EntityAI* e)
    {
        const Pos p = ToPos(e->Position());
        if ((PlayerGroup() && TargetIn(PlayerGroup(), e)) ||
            std::any_of(s_squads.begin(), s_squads.end(), [&](const Squad& q) { return q.group && TargetIn(q.group, e); }))
        {
            return true;
        }
        return std::any_of(s_state.positions.begin(), s_state.positions.end(), [&](const FieldPosition& f)
                           { return f.side == Side::East && f.known && Distance(f.pos, p) < 80; }) ||
               std::any_of(s_state.intel.begin(), s_state.intel.end(), [&](const Intel& i) { return Distance(i.pos, p) < 80; });
    };
    auto byOurs = [&](Pos p)
    {
        return std::any_of(s_team.begin(), s_team.end(), [&](const OLink<EntityAI>& man)
                           { return Alive(man) && Distance(ToPos(man->Position()), p) < NearOurs; }) ||
               std::any_of(s_squads.begin(), s_squads.end(), [&](const Squad& q)
                           { return std::any_of(q.soldiers.begin(), q.soldiers.end(), [&](const OLink<EntityAI>& man)
                                                { return Alive(man) && Distance(ToPos(man->Position()), p) < NearOurs; }); });
    };
    for (int pass = 0; pass < (s_onGround ? 2 : 1); pass++)
    {
        for (EntityAI* e : enemies)
        {
            const Pos p = ToPos(e->Position());
            AirThreat threat;
            const bool gun = CasKindIs(e, 4) || CasKindIs(e, 2) || ThreatOf(e, threat);
            if (pass == 0 ? gun : !gun)
            {
                if ((Distance(p, s_mission.objective) < Round || Distance(p, s_mission.insertion) < Round) && known(e) && !byOurs(p))
                {
                    add(e);
                }
            }
        }
    }
    return order;
}

// The Cobra in ahead of the team's helicopter, from its side.
void SpawnEscort(Pos liftFrom)
{
    s_ourAirSent = true;
    SpawnCas(CasAircraft::AH1, {s_mission.objective}, {}, -1, &liftFrom);
    Hint("A Cobra goes in with you: the guns we know of first, then fire support for " + std::to_string(int(EscortOnStation / 60)) +
         " minutes. Red smoke or an IR strobe on them shows it where.");
}

// The escort's own part of UpdateCas: what it goes for looked over every few
// seconds (something marked: that at once), a circle round the objective
// while there is nothing.
void UpdateEscort(Aircraft& air)
{
    if (s_clock >= air.nextScan)
    {
        air.nextScan = s_clock + 4;
        bool marked = false;
        std::vector<OLink<EntityAI>> found = EscortTargets(marked);
        found.erase(std::remove_if(found.begin(), found.end(), [](const OLink<EntityAI>& t) { return CasTargetDone(t); }), found.end());
        const EntityAI* on = air.next < air.targets.size() ? air.targets[air.next].GetLink() : nullptr;
        const bool already = on && std::any_of(found.begin(), found.end(), [&](const OLink<EntityAI>& t) { return t.GetLink() == on; });
        if (!found.empty() && (!on || (marked && !air.onMarked)))
        {
            air.onMarked = marked;
            air.targets = found;
            air.next = 0;
            air.engaged = false;
            air.run = 0;
            air.runSince = 0;
            air.runs = 0;
            for (const auto& t : air.targets)
            {
                GWorld->GetGameState()->VarSet("gpcamptgt", GameValueExt(static_cast<Object*>(t.GetLink())));
                Waypoints(air.crew, "gpcampgroup reveal gpcamptgt");
            }
            LOG_INFO(Mission, "Campaign: the escort on {} target(s){}", found.size(), marked ? ", marked" : "");
            if (marked)
            {
                Hint("Cobra: your mark in sight, coming in on it.");
            }
        }
        air.onMarked = air.onMarked && (marked || already);
    }
    if (air.next >= air.targets.size() && s_clock >= air.nextNudge)
    {
        air.nextNudge = s_clock + 10;
        const Pos at = ToPos(air.heli->Position());
        const float a = std::atan2(at.x - s_mission.objective.x, at.z - s_mission.objective.z) + 0.9f;
        Exec("(driver " + air.var + ") doMove " +
             ScriptPos({s_mission.objective.x + 700 * std::sin(a), s_mission.objective.z + 700 * std::cos(a)}) + "; " + air.var +
             " flyInHeight 60");
    }
}

// Each CAS aircraft on its targets in order, then back.
void UpdateCas()
{
    for (Aircraft& air : s_aircraft)
    {
        if (air.cas < 0 || air.lost || !air.heli || air.leaving)
        {
            continue;
        }
        // the target it is on gone: the next
        while (air.next < air.targets.size() && CasTargetDone(air.targets[air.next]))
        {
            air.next++;
            air.engaged = false;
            air.run = 0;
            air.runSince = 0;
            air.runs = 0;
        }
        if (air.escort)
        {
            UpdateEscort(air);
        }
        // none left (or none found when it set out): the grids looked over
        // again for what has moved into reach since
        else if (air.next >= air.targets.size() && s_clock >= air.nextScan)
        {
            air.nextScan = s_clock + 15;
            std::vector<OLink<EntityAI>> found = CasTargets(CasAircraft(air.cas), air.askedAt, air.askedKinds);
            found.erase(std::remove_if(found.begin(), found.end(), [](const OLink<EntityAI>& t) { return CasTargetDone(t); }),
                        found.end());
            if (!found.empty())
            {
                LOG_INFO(Mission, "Campaign: CAS {}: {} new targets by the grids", air.name, found.size());
                air.targets = found;
                air.next = 0;
                air.engaged = false;
                air.run = 0;
                air.runSince = 0;
                air.runs = 0;
                for (const auto& t : air.targets)
                {
                    GWorld->GetGameState()->VarSet("gpcamptgt", GameValueExt(static_cast<Object*>(t.GetLink())));
                    Waypoints(air.crew, "gpcampgroup reveal gpcamptgt");
                }
            }
        }
        if (s_clock >= air.nextLog)
        {
            air.nextLog = s_clock + 20;
            LOG_INFO(Mission, "Campaign: CAS {} {:.0f} m from its targets, on {} of {} (speed {:.0f}, driver {}, gunner {}, height {:.0f})", air.name,
                     Distance(ToPos(air.heli->Position()), air.targets.empty() ? air.from : ToPos(air.targets.front()->Position())),
                     air.next, air.targets.size(), EvalFloat("speed " + air.var),
                     EvalBool("isNull driver " + air.var) ? "none" : "in", EvalBool("isNull gunner " + air.var) ? "none" : "in",
                     EvalFloat("(getPos " + air.var + ") select 2"));
            if (air.next < air.targets.size() && air.targets[air.next])
            {
                const EntityAI* t = air.targets[air.next];
                LOG_INFO(Mission, "Campaign: CAS {} target {} ({}), known to the crew {}, engaged {}, damage {:.2f}, aircraft ammo {}", air.name,
                         (const char*)t->GetType()->GetName(), GridText(ToPos(t->Position())),
                         TargetIn(air.crew, t) ? "yes" : "no", air.engaged ? "yes" : "no", t->GetTotalDammage(),
                         EvalBool("someAmmo " + air.var) ? "yes" : "no");
            }
        }
        // a helicopter's attack runs: from an initial point 1.5 km out (each
        // run from another side), in slowly along the line to the target (its
        // nose on it: the rockets and missiles bear) firing, breaking away to
        // the side at 450 m, and round again
        const bool plane = air.cas == int(CasAircraft::A10);
        if (!plane && air.next < air.targets.size() && air.targets[air.next])
        {
            const Pos at = ToPos(air.heli->Position());
            const Pos tgt = ToPos(air.targets[air.next]->Position());
            auto order = [&](Pos p, const char* speed, int height)
            {
                Exec("(driver " + air.var + ") doMove " + ScriptPos(p) + "; (group driver " + air.var +
                     ") setSpeedMode \"" + speed + "\"; " + air.var + " flyInHeight " + std::to_string(height));
                // (in on the target at 70 km/h, whatever combat would have it)
                if (auto* gunship = dynamic_cast<HelicopterAuto*>(air.heli.GetLink()))
                {
                    gunship->SetStrikeSpeed(std::string(speed) == "LIMITED" ? 20.f : 0.f);
                }
            };
            if (air.run == 0 && air.runSince == 0)
            {
                air.runTo = RunInPoint(air, tgt, at, CasRunIn);
                air.runSince = s_clock;
                order(air.runTo, "FULL", 60);
            }
            else if (air.run == 0 && (Distance(at, air.runTo) < 250 || s_clock - air.runSince > 45))
            {
                air.run = 1;
                air.runSince = s_clock;
                air.runTo = Towards(tgt, at, CasRelease);
                order(air.runTo, "LIMITED", 40);
                LOG_INFO(Mission, "Campaign: CAS {} in on its target from {:.0f} m (run {})", air.name, Distance(at, tgt),
                         air.runs + 1);
            }
            else if (air.run == 1 && (Distance(at, tgt) < CasRelease + 100 || s_clock - air.runSince > 45))
            {
                air.run = 2;
                air.runSince = s_clock;
                air.runs++;
                const float a = std::atan2(tgt.x - at.x, tgt.z - at.z) + (air.runs % 2 ? 1.6f : -1.6f);
                air.runTo = {at.x + 1000 * std::sin(a), at.z + 1000 * std::cos(a)};
                order(air.runTo, "FULL", 60);
            }
            else if (air.run == 2 && (Distance(at, air.runTo) < 250 || s_clock - air.runSince > 30))
            {
                air.run = 0;
                air.runSince = s_clock;
                // (round again: from another side, or either side of the one asked for)
                air.runTo = RunInPoint(air, tgt, at, CasRunIn,
                                       air.attackFrom >= 0 ? (air.runs % 2 ? 0.35f : -0.35f) : (air.runs % 2 ? 0.5f : -0.5f));
                order(air.runTo, "FULL", 60);
            }
        }
        // the A-10's runs: from 4 km out at 250 m, down to 80 m over the
        // target (the pilot firing on it), on 3 km past it, round and in again
        if (plane && air.next < air.targets.size() && air.targets[air.next])
        {
            const Pos at = ToPos(air.heli->Position());
            const Pos tgt = ToPos(air.targets[air.next]->Position());
            auto order = [&](Pos p, int height)
            {
                Exec("(driver " + air.var + ") doMove " + ScriptPos(p) + "; " + air.var + " flyInHeight " +
                     std::to_string(height));
            };
            if (air.run == 0 && air.runSince == 0)
            {
                air.runTo = RunInPoint(air, tgt, at, 4000);
                air.runSince = s_clock;
                order(air.runTo, 250);
            }
            else if (air.run == 0 && (Distance(at, air.runTo) < 700 || s_clock - air.runSince > 40))
            {
                air.run = 1;
                air.runSince = s_clock;
                air.runTo = tgt;
                order(tgt, 80);
                LOG_INFO(Mission, "Campaign: CAS {} in on its target from {:.0f} m (run {})", air.name, Distance(at, tgt),
                         air.runs + 1);
            }
            else if (air.run == 1 && (Distance(at, tgt) < 600 || s_clock - air.runSince > 30))
            {
                air.run = 2;
                air.runSince = s_clock;
                air.runs++;
                air.runTo = Towards(tgt, at, -3000);
                order(air.runTo, 250);
            }
            else if (air.run == 2 && (Distance(at, air.runTo) < 700 || s_clock - air.runSince > 25))
            {
                air.run = 0;
                air.runSince = s_clock;
                air.runTo = RunInPoint(air, tgt, at, 4000);
                order(air.runTo, 250);
            }
        }
        // hanging in the air (its waypoints ignored, as the Black Hawks'): ordered on
        // directly, to its next target or the first grid
        if (plane && air.next >= air.targets.size() && s_clock >= air.nextNudge && std::fabs(EvalFloat("speed " + air.var)) < 15)
        {
            const Pos to = air.next < air.targets.size() ? ToPos(air.targets[air.next]->Position()) : air.over;
            if (Distance(ToPos(air.heli->Position()), to) > 600) // (closer in: slowed for its attack runs)
            {
                Exec("(driver " + air.var + ") doMove " + ScriptPos(to));
            }
            air.nextNudge = s_clock + 8;
        }
        // (within reach: the crew told to fire on it; told so from afar, the pilot
        // would hang back aiming)
        // (a target it has not got in 45 s, or in its runs: the next)
        if (air.engaged && air.next < air.targets.size() &&
            air.runs >= CasRunsPerTarget)
        {
            air.next++;
            air.engaged = false;
            air.run = 0;
            air.runSince = 0;
            air.runs = 0;
        }
        if (air.next < air.targets.size() && !air.engaged &&
            Distance(ToPos(air.heli->Position()), ToPos(air.targets[air.next]->Position())) < (plane ? 1200.f : 2500.f))
        {
            air.engaged = true;
            air.engagedAt = s_clock;
            GWorld->GetGameState()->VarSet("gpcamptgt",
                                           GameValueExt(static_cast<Object*>(air.targets[air.next].GetLink())));
            // (the pilot, who flies the attack runs, and the gunner)
            Waypoints(air.crew, "{_x doTarget gpcamptgt; _x doFire gpcamptgt} forEach units gpcampgroup");
            // (and the gunner on it, whatever the crew would rather shoot at)
            if (auto* gunship = dynamic_cast<HelicopterAuto*>(air.heli.GetLink()))
            {
                gunship->SetStrikeTarget(air.targets[air.next]);
            }
        }
        if (s_clock >= air.leaveAt || !air.escort && air.next >= air.targets.size() && s_clock >= air.leaveAt - CasOnStation + 60)
        {
            air.leaving = true;
            if (auto* gunship = dynamic_cast<HelicopterAuto*>(air.heli.GetLink()))
            {
                gunship->SetStrikeTarget(nullptr);
            }
            Waypoints(air.crew, "gpcampgroup setCombatMode \"BLUE\"; gpcampwp = gpcampgroup addWaypoint [" +
                                    ScriptPos(air.from) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
            Hint(std::string("Our ") + air.name + " is going back.");
            HqSays("gp_hqcasleaving");
            LOG_INFO(Mission, "Campaign: CAS {} going back ({} of {} targets)", air.name, air.next, air.targets.size());
        }
    }
    // back: gone
    for (Aircraft& air : s_aircraft)
    {
        if (air.cas >= 0 && air.leaving && !air.lost && air.heli &&
            Distance(ToPos(air.heli->Position()), air.from) < 600)
        {
            Exec("deleteVehicle driver " + air.var + "; deleteVehicle gunner " + air.var + "; deleteVehicle " + air.var);
            air.heli = OLink<EntityAI>();
            air.gone = true;
        }
    }
}

void SendCas()
{
    std::vector<Pos> targets;
    for (const CasRow& row : s_casRows)
    {
        Pos p;
        if (!ParseGrid(row.grid, p))
        {
            s_casError = "Each line needs a 6-figure grid.";
            return;
        }
        targets.push_back(p);
    }
    const CasAircraft a = CasAircraft(s_casPick);
    if (!((s_mission.casBought >> s_casPick) & 1) || ((s_casUsed >> s_casPick) & 1))
    {
        s_casError = std::string("No ") + CasName(a) + " for this operation.";
        return;
    }
    if (CasThreatened(a, KnownThreats(targets)))
    {
        s_casError = std::string("The ") + CasName(a) + " will not go in: AA it cannot face is known near the targets.";
        return;
    }
    s_casUsed |= 1u << s_casPick;
    std::string lines;
    std::vector<int> kinds;
    for (const CasRow& row : s_casRows)
    {
        std::string kind = CasKinds[row.kind];
        kind[0] = char(std::tolower(kind[0]));
        lines += std::string(lines.empty() ? "" : "; ") + kind + " at " + row.grid;
        kinds.push_back(row.kind);
    }
    // the direction asked for: a bearing from the target (north 0, clockwise)
    const float attackFrom = s_casFrom > 0 ? (s_casFrom - 1) * 0.7853982f : -1.f;
    Hint(std::string(CasName(a)) + ", this is " + PlayerCallsign + ": " + lines +
         (s_casFrom > 0 ? std::string("; attack from ") + CasFrom[s_casFrom] : std::string("")) + ", over.");
    Says(GWorld->PlayerOn(), "gp_aircall");
    HqSays("gp_hqcasinbound");
    SpawnCas(a, targets, kinds, attackFrom);
    CloseCas();
}

// An HE barrage called (from the call till 10 s after its last round): our
// squads keep `margin` beyond the area it falls in, and the assault waits.
bool InBarrage(Pos p, float margin)
{
    for (const FireRun& f : s_fires)
    {
        if (f.mission.round == Round::HE && (!f.done || s_clock - f.doneAt < 10) &&
            Distance(p, f.mission.target) < f.mission.spread + margin)
        {
            return true;
        }
    }
    return false;
}
bool BarrageOn()
{
    for (const FireRun& f : s_fires)
    {
        if (f.mission.round == Round::HE && (!f.done || s_clock - f.doneAt < 10))
        {
            return true;
        }
    }
    return false;
}

void SendFire()
{
    FireMission m;
    std::string why;
    if (!PlanFireMission(s_fireGrid, Round(s_fireRound), FriendPositions(), m, why))
    {
        s_fireError = why;
        return;
    }
    FireRun run;
    run.mortar = s_fireMortar;
    run.site = run.mortar && SiteFires();
    if (run.mortar)
    {
        if (run.site && !SiteMortarUp())
        {
            s_fireError = "The mortar does not answer: its crew is dead.";
            return;
        }
        // Delta's mortar: it needs two men to work it, and the target in its reach
        if (!run.site && CountAlive(s_m2.soldiers) < 2)
        {
            s_fireError = "Delta cannot fire: too few men left on the mortar.";
            return;
        }
        if (Distance(run.site ? s_siteMortar.at : s_m2.position, m.target) > MortarRange)
        {
            s_fireError = "Out of the mortar's reach (" + std::to_string(int(MortarRange)) + " m).";
            return;
        }
        m.rounds = m.round == Round::Illumination ? 2 : m.precision ? 3 : 6;
        m.spread = m.precision ? 8 : 35;
    }
    run.mission = m;
    run.shotAt = s_clock + (run.mortar ? 4 : 6);
    run.impactAt = run.shotAt + (run.mortar ? 14 : 22); // time of flight
    run.nextRound = run.impactAt;
    s_fires.push_back(run);
    (run.site ? s_siteMortar.left : run.mortar ? s_mortarLeft : s_fireLeft)--;
    const std::string grid = m.precision ? GridText8(m.target) : GridText(m.target);
    Hint(std::string(FireCallsign(run.mortar, run.site)) + ", this is " + PlayerCallsign + ": fire mission, grid " + grid + ", " +
         (m.precision ? "precision, " : "area fire, ") + RoundName(m.round) + (m.dangerClose ? ", danger close" : "") +
         ", over.");
    if (!run.site) // (his recorded calls name Delta or the battery)
    {
        Says(GWorld->PlayerOn(), run.mortar ? "gp_firemissiondelta" : "gp_firemission");
    }
    LOG_INFO(Mission, "Campaign: fire mission at {} ({} {}, {} rounds{}), {} left", grid,
             m.precision ? "precision" : "area", RoundName(m.round), m.rounds, m.dangerClose ? ", danger close" : "",
             run.mortar ? MortarLeft() : s_fireLeft);
    CloseFire();
}


// The form's lines sent: each scored against what was there, the report
// kept for the mission's result (a later one replaces it).
void SendReport()
{
    std::vector<ReportLine> lines;
    s_history.push_back(TakeSnapshot()); // and where it all is now
    for (size_t r = 0; r < s_reportRows.size(); r++)
    {
        const ReportRow& row = s_reportRows[r];
        ReportLine line;
        line.kind = ReportKind(row.kind);
        line.count = row.count;
        if (line.count <= 0 || !ParseGrid(row.grid, line.pos))
        {
            s_reportError = "Line " + std::to_string(r + 1) + ": " +
                            (line.count <= 0 ? "how many?" : "the grid is 6 figures, as on the map (034071)");
            return;
        }
        lines.push_back(line);
    }
    std::vector<int> actual;
    ScoreReport(lines, s_history, actual);
    for (size_t r = 0; r < lines.size(); r++)
    {
        LOG_INFO(Mission, "Campaign: report: {} x{} at {}: {} there{}", ReportKindName(lines[r].kind), lines[r].count,
                 GridText(lines[r].pos), actual[r], lines[r].right ? " (right)" : "");
    }
    s_report = std::move(lines);
    CloseReport();
    Hint("Recon report sent: " + std::to_string(s_report.size()) + (s_report.size() == 1 ? " line." : " lines.") +
         (s_reconSeen ? " Get back to the insertion point." : ""));
    Says(GWorld->PlayerOn(), "gp_reconreport");
    s_reconSeen ? HqSays("gp_hqreportin", "GP_HqComeBack") : HqSays("gp_hqreportearly", "GP_HqUnderstood");
}

// The radio, once a second: the opening calls when due, a fire team lost, the
// player left alone of his team, HQ's word when half the men (the team and
// its fire teams) are down, and the enemy's chatter close by while they are
// at ease.
// The rally point to fall back to: woods 400 to 900 m from the objective,
// back the way the team is from it, clear of the enemy it knows of; the
// nearest such to the team. None: 600 m straight back.
Pos RallyPoint(Pos team)
{
    const Pos objective = s_mission.objective;
    const float back = std::atan2(team.x - objective.x, team.z - objective.z);
    Pos best = Nearest(Away(objective, team, -600), 200, StandingGround);
    float bestD = 1e10f;
    for (float r = 400; r <= 900; r += 50)
    {
        for (int k = -8; k <= 8; k++)
        {
            const float a = back + k * 0.13f; // within about 60 degrees of straight back
            const Pos p{objective.x + r * std::sin(a), objective.z + r * std::cos(a)};
            if (!Woods(p) || !StandingGround(p) || KnownEnemyNear(p, objective, 250))
            {
                continue;
            }
            const float d = Distance(p, team);
            if (d < bestD)
            {
                best = p;
                bestD = d;
            }
        }
    }
    return best;
}

// A recon's way home on foot (the owner 12-08): rather than the insertion point
// (the enemy may be all over it), the team withdraws to the nearest site of
// ours, on the map's radio (Foxtrot) or the action menu. The mission area no
// longer holds it; within WithdrawReach of that site it is home (done if the
// objective was looked at).
const Site* NearestOwnedSite(Pos p, Side side, int except); // (below)
void UpdateWithdraw()
{
    if (s_mission.type != MissionType::Recon || !s_onGround)
    {
        return;
    }
    Person* player = GWorld->PlayerOn();
    if (!player)
    {
        return;
    }
    if (!s_withdrawOffered)
    {
        s_withdrawOffered = true;
        Exec("gpcampwithdraw = false; gpcampwdtrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.insertion) +
             "]; gpcampwdtrig setTriggerActivation [\"FOXTROT\", \"PRESENT\", false]; gpcampwdtrig setTriggerText "
             "\"Withdraw to our lines\"; gpcampwdtrig setTriggerStatements [\"this\", \"gpcampwithdraw = true\", \"\"]; "
             "6 setRadioMsg \"Withdraw to our lines\"; gpcampwdact = player addAction [\"Withdraw to our lines\", "
             "\"gpcampwithdraw.sqs\"]");
    }
    if (!s_withdrawing && EvalBool("gpcampwithdraw"))
    {
        Exec("gpcampwithdraw = false; 6 setRadioMsg \"NULL\"; player removeAction gpcampwdact");
        const Site* home = NearestOwnedSite(ToPos(player->Position()), Side::West, -1);
        if (!home)
        {
            Hint("There are no lines of ours to withdraw to: make for the insertion point.");
            return;
        }
        s_withdrawing = true;
        s_withdrawSite = home->id;
        FixedMarker("gpc_withdraw", home->pos, "Flag", "ColorGreen", "Our lines: " + home->name);
        Exec("deleteMarker \"gpc_insertion\"");
        static const char* compass[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
        const Pos me = ToPos(player->Position());
        const float deg = std::atan2(home->pos.x - me.x, home->pos.z - me.z) * 57.29578f;
        char km[16];
        snprintf(km, sizeof km, "%.1f km", Distance(me, home->pos) / 1000);
        Hint("Withdrawing to our lines at " + home->name + ", " + km + " " +
             compass[int(std::lround((deg < 0 ? deg + 360 : deg) / 45)) % 8] + ": get within " + std::to_string(int(WithdrawReach)) +
             " m of it. The insertion point is no longer used.");
        Says(player, "gp_withdraw");
        HqSays("gp_hqwithdraw", "GP_HqComeBack");
        LOG_INFO(Mission, "Campaign: the recon withdraws to {} ({:.0f} m)", home->name,
                 Distance(ToPos(player->Position()), home->pos));
    }
}

// An assault's call to fall back (radio Delta's slot 4, and the action menu):
// the fire teams and the team back to the rally point; there, the mission ends,
// failed.
void UpdateFallBack()
{
    if (s_mission.type != MissionType::Assault || !s_onGround)
    {
        return;
    }
    Person* player = GWorld->PlayerOn();
    if (!player)
    {
        return;
    }
    if (!s_fallBackOffered)
    {
        s_fallBackOffered = true;
        Exec("gpcampfallback = false; gpcampfbtrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.objective) +
             "]; gpcampfbtrig setTriggerActivation [\"DELTA\", \"PRESENT\", false]; gpcampfbtrig setTriggerText "
             "\"Fall back\"; gpcampfbtrig setTriggerStatements [\"this\", \"gpcampfallback = true\", \"\"]; "
             "4 setRadioMsg \"Fall back\"; gpcampfbact = player addAction [\"Fall back\", \"gpcampfallback.sqs\"]");
    }
    if (!s_fallingBack && EvalBool("gpcampfallback"))
    {
        Exec("gpcampfallback = false; 4 setRadioMsg \"NULL\"; player removeAction gpcampfbact");
        s_fallingBack = true;
        s_rallyPoint = RallyPoint(ToPos(player->Position()));
        FixedMarker("gpc_rally", s_rallyPoint, "Flag", "ColorGreen", "Rally point");
        // (not GP_MoveOut, "move, move, move": that sends them in)
        Says(player, "gp_fallback");
        for (Squad& squad : s_squads)
        {
            squad.nextOrder = 0;
            RadioFrom(SquadVoice(squad), PickLine({"GP_Wilco", "GP_Roger2", "GP_YesSir"}));
        }
        Hint("Falling back: make for the rally point in the woods (" + GridText(s_rallyPoint) + "). The mission ends there.");
        LOG_INFO(Mission, "Campaign: falling back to {:.0f}, {:.0f} ({:.0f} m from the objective)", s_rallyPoint.x,
                 s_rallyPoint.z, Distance(s_rallyPoint, s_mission.objective));
    }
    if (s_fallingBack && Distance(ToPos(player->Position()), s_rallyPoint) < 40)
    {
        LOG_INFO(Mission, "Campaign: the team reached the rally point");
        Finish(false);
    }
}

void UpdateRadio()
{
    if (s_radioStartAt >= 0 && s_clock >= s_radioStartAt)
    {
        s_radioStartAt = -1;
        RadioStart();
    }
    UpdateGrStart();
    EntityAI* me = GWorld->PlayerOn();
    for (Squad& squad : s_squads)
    {
        if (!squad.lostCalled && !squad.soldiers.empty() && CountAlive(squad.soldiers) == 0)
        {
            squad.lostCalled = true;
            RadioFrom(me, squad.index == 0 ? "GP_BravoDown" : squad.index == 1 ? "GP_CharlieDown" : "");
            LOG_INFO(Mission, "Campaign: {} lost", squad.name);
        }
    }
    if (!s_radioAloneSent && s_team.size() >= 3 && CountAlive(s_team) == 1 && Alive(me))
    {
        s_radioAloneSent = s_radioHoldSent = true;
        RadioFrom(me, "GP_Bloodbath");
        RadioHq("GP_HqHold");
    }
    if (!s_radioHoldSent)
    {
        int men = int(s_team.size()), alive = CountAlive(s_team);
        for (const Squad& squad : s_squads)
        {
            men += int(squad.soldiers.size());
            alive += CountAlive(squad.soldiers);
        }
        if (men >= 4 && alive > 0 && alive * 2 <= men)
        {
            s_radioHoldSent = true;
            RadioHq("GP_HqHold");
        }
    }
    Person* player = GWorld->PlayerOn();
    if (s_alerted || !player || s_clock < s_nextChatter)
    {
        return;
    }
    const Pos at = ToPos(player->Position());
    // the nearest within 35 m with a comrade of his within 8 m to talk to
    EntityAI* talker = nullptr;
    float best = 35;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            continue;
        }
        for (const auto& ai : s.soldiers)
        {
            const float d = Alive(ai) ? Distance(ToPos(ai->Position()), at) : best;
            if (d >= best)
            {
                continue;
            }
            const bool company = std::any_of(s.soldiers.begin(), s.soldiers.end(), [&](const OLink<EntityAI>& other)
                                             { return other.GetLink() != ai.GetLink() && Alive(other) &&
                                                      Distance(ToPos(other->Position()), ToPos(ai->Position())) < 8; });
            if (company)
            {
                best = d;
                talker = ai.GetLink();
            }
        }
    }
    if (!talker)
    {
        return;
    }
    GWorld->GetGameState()->VarSet("gpcampradio", GameValueExt(talker));
    if (EvalBool("(behaviour gpcampradio) == \"COMBAT\" || (behaviour gpcampradio) == \"STEALTH\""))
    {
        return;
    }
    SayAloud(talker, PickLine({"GP_Rus1", "GP_Rus2", "GP_Rus3", "GP_Rus4", "GP_Rus5", "GP_Rus6", "GP_Rus7",
                               "GP_Rus8", "GP_Rus9", "GP_Rus10", "GP_Rus11", "GP_Rus12", "GP_Rus13"}));
    s_nextChatter = s_clock + 40 + float(int(s_clock * 13) % 40);
    LOG_INFO(Mission, "Campaign: an enemy soldier {:.0f} m away talks", best);
}

// The defence: broken when two-thirds of the attackers are down, or when
// none has been near for three minutes (once they have had time to come); the
// site lost when they are on it with none of ours within 150 m for 30 s.
void UpdateDefend(float now)
{
    UpdateEnemyArmour(now);
    int alive = 0, near = 0, onSite = 0;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0 || !s.atObjective)
        {
            continue;
        }
        for (const auto& ai : s.soldiers)
        {
            if (Alive(ai))
            {
                const float d = Distance(ToPos(ai->Position()), s_mission.objective);
                alive++;
                near += d < 400;
                onSite += d < 120;
            }
        }
    }
    const Site* site = s_state.FindSite(s_mission.siteId);
    const std::string name = site ? site->name : !s_mission.place.empty() ? s_mission.place : "the site";
    if (near > 0)
    {
        s_lastAttackerNear = now;
        if (!s_assaultMusic)
        {
            s_assaultMusic = true;
            PlayMusic(MusicBigAssault, 1);
            // (not GP_MoreRussians: these are the first)
            RadioFrom(TeamVoice(), "GP_Ruskies", true);
            LOG_INFO(Mission, "Campaign: the counterattack is here ({} of {} left)", alive, s_defendStart);
        }
    }
    // none of them ever near, a long while, with many still up (the owner 12-07: once
    // they never came, and the defence was won): those left sent on again, each
    // group straight at the site, twice before it counts as broken. (An attack
    // that came and was beaten off ends as before.)
    const bool quiet = now - s_defendSince > DefendPatience && now - s_lastAttackerNear > DefendQuiet;
    if (quiet && !s_assaultMusic && alive * 2 > s_defendStart && s_defendPushes < 2)
    {
        s_defendPushes++;
        s_lastAttackerNear = now;
        for (Walker& w : s_walkers)
        {
            AIUnit* leader = w.group ? w.group->Leader() : nullptr;
            if (!w.reinforcing || !leader || !leader->GetPerson() || CountAlive(w.soldiers) == 0)
            {
                continue;
            }
            const Pos from = ToPos(leader->Position());
            w.stopped = false;
            w.holding = false;
            w.wasRetreating = false;
            w.points = {Nearest(Towards(s_mission.objective, from, 80), 40, StandingGround)};
            w.next = 0;
            w.nextOrder = 0;
            w.noHoldUntil = s_clock + 90;
            Waypoints(w.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"RED\"");
        }
        LOG_INFO(Mission, "Campaign: the counterattack sent on again ({} of {} left, none near)", alive, s_defendStart);
        return;
    }
    // (broken: two-thirds of his men down and his armour gone, or nothing
    // near a long while)
    if ((alive * 3 <= s_defendStart && !EnemyArmourActive()) || quiet)
    {
        Hint("The counterattack is broken. " + name + " holds.");
        LOG_INFO(Mission, "Campaign: the counterattack is broken ({} of {} left)", alive, s_defendStart);
        HqSays("gp_hqheld", "GP_HqGreatWork");
        Finish(true);
        return;
    }
    bool ours = false;
    auto here = [&](const OLink<EntityAI>& man)
    { ours = ours || (Alive(man) && Distance(ToPos(man->Position()), s_mission.objective) < 150); };
    std::for_each(s_team.begin(), s_team.end(), here);
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            std::for_each(s.soldiers.begin(), s.soldiers.end(), here);
        }
    }
    if (ours || onSite < 3)
    {
        s_objectiveLostSince = -1;
    }
    else if (s_objectiveLostSince < 0)
    {
        s_objectiveLostSince = now;
    }
    else if (now - s_objectiveLostSince > 30)
    {
        Hint(name + " has fallen. Mission failed.");
        HqSays("gp_hqsitefallen");
        LOG_INFO(Mission, "Campaign: {} lost to the counterattack", name);
        Finish(false);
    }
}

// --- the air war --------------------------------------------------------------

// `metres` from `from` towards `to`.
Pos Towards(Pos from, Pos to, float metres)
{
    return Away(from, to, -metres);
}

// The nearest site `side` holds (but `except`).
const Site* NearestOwnedSite(Pos p, Side side, int except = -1)
{
    const Site* best = nullptr;
    for (const Site& site : s_state.sites)
    {
        if (site.owner == side && site.id != except && (!best || Distance(site.pos, p) < Distance(best->pos, p)))
        {
            best = &site;
        }
    }
    return best;
}

// The game's class for an aircraft's name.
const char* AircraftClass(const std::string& name)
{
    // (a Black Hawk the team's own, the grey MH-60K, 12-27)
    return name == "Hind" ? "Mi24" : name == "Hind-F" ? "GR_Mi24P" : name == "Black Hawk" ? LiftClass() : "Cobra";
}

// A helicopter flying in from `from` to `over`: its crew of two (pilot and
// gunner) made on dry ground near and moved in, to search and destroy there
// (a spotter: circling it, holding its fire).
void SpawnAircraft(bool ours, Pos from, Pos over, bool spotter, const char* type = nullptr)
{
    const std::string name = type ? type : ours ? "Cobra" : (s_adapt.hindP && GRandGen.RandomValue() < 0.5f && (Pars >> "CfgVehicles").FindEntry("GR_Mi24P")) ? "Hind-F" : "Hind";
    Ref<Entity> veh = NewNonAIVehicle(AircraftClass(name), nullptr);
    EntityAI* heli = dyn_cast<EntityAI>(veh.GetRef());
    AIGroup* crew = heli && GLandscape ? NewGroup(ours ? TWest : TEast, from) : nullptr;
    if (!heli || !crew)
    {
        return;
    }
    const float dir = std::atan2(over.x - from.x, over.z - from.z);
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(dir), 0, std::cos(dir)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(from.x, 0, from.z));
    heli->SetTransform(transform);
    const float y = GLandscape->SurfaceYAboveWater(from.x, from.z) + heli->MakeAirborne() + 40;
    transform.SetPosition(Vector3(from.x, y, from.z));
    heli->SetTransform(transform);
    heli->Init(transform);
    GWorld->AddVehicle(heli);

    Aircraft air;
    air.heli = heli;
    air.crew = crew;
    air.ours = ours;
    air.name = name;
    air.spotter = spotter;
    const std::string h = "gpcampair" + std::to_string(s_aircraft.size());
    GWorld->GetGameState()->VarSet(h.c_str(), GameValueExt(static_cast<Object*>(heli)));
    const Pos ground = Nearest(over, 1500, StandingGround);
    const char* pilot = ours ? "SoldierWPilot" : "SoldierEPilot";
    ::CreateUnit(crew, pilot, ToVector(ground), "", ours ? 0.7f : 0.6f, RankLieutnant);
    ::CreateUnit(crew, pilot, ToVector(ground), "", ours ? 0.7f : 0.6f, RankSergeant);
    std::string orders = "((units gpcampgroup) select 0) moveInDriver " + h + "; ((units gpcampgroup) select 1) moveInGunner " +
                         h + "; ";
    if (spotter)
    {
        // round the area at 250 m, holding its fire
        orders += "gpcampgroup setBehaviour \"CARELESS\"; gpcampgroup setCombatMode \"BLUE\"; " + h + " flyInHeight 250";
        const std::vector<Pos> round = Circle(over, 700, 6);
        for (const Pos& p : round)
        {
            orders += "; gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(p) + ", 0]; gpcampwp setWaypointType \"MOVE\"";
        }
        orders += "; gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(round.front()) +
                  ", 0]; gpcampwp setWaypointType \"CYCLE\"";
    }
    else
    {
        orders += "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"; " + h +
                  " flyInHeight 60; gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(over) +
                  ", 100]; gpcampwp setWaypointType \"SAD\"";
    }
    Waypoints(crew, orders);
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = crew->UnitWithID(id))
        {
            air.men.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    if (ours && !spotter)
    {
        GunsOnly(heli, h);
    }
    LOG_INFO(Mission, "Campaign: {} {} comes in from {:.0f} m{}", ours ? "our" : "an enemy", name,
             Distance(from, over), spotter ? " (spotting)" : "");
    s_aircraft.push_back(std::move(air));
}

// --- the wounded out (the medic system) ------------------------------------------

constexpr float MedReach = 150;      // m round the grid: who goes along
constexpr float MedOffer = 300;      // m: a casualty this near puts the request on the radio
constexpr float MedGroup = 30;       // m: carried in one go
constexpr float MedClose = 60;       // m: the player this near, the screen goes black for it
constexpr float MedEarly = 45, MedLater = 90; // s till it sets out (somebody critical or urgent: the first)
constexpr float MedGroundFrom = 900; // m it sets out from, by road

// Who a man of ours was, for the count at the end: kept when he is flown out.
struct Evacuated
{
    MissionResult::WoundedOf of = MissionResult::WoundedOf::Team;
    int squad = -1;      // the fire team's place in MissionResult::fireTeamLost
    int soldier = -1;    // the roster's id
    bool position = false; // of the field position the mission is about
    Casualty::State state;
    float minutes = 0; // to the surgeons
};
std::vector<Evacuated> s_evacuated;

struct Medevac
{
    enum class Phase
    {
        None,
        Called,
        Coming,
        Pickup,
        Leaving
    };
    Phase phase = Phase::None;
    int vehicle = MedevacForm::BlackHawk, marking = MedevacForm::Smoke;
    Pos grid, from, stop;
    float at = 0;        // when it sets out; then the phase's beginning
    int lift = -1;       // the helicopter's, in s_lifts
    OLink<EntityAI> veh; // or the vehicle
    OLink<AIGroup> crew;
    std::vector<OLink<EntityAI>> medics;
    std::vector<OLink<EntityAI>> patients;
    OLink<EntityAI> target; // the one they go to
    float targetAt = 0, kneelAt = -1, blackAt = -1;
    float slowSince = -1, nextOrder = 0;
    bool marked = false, out = false;
    int taken = 0;
};
Medevac s_med;
MedevacForm::Form s_medForm;
bool s_medGrab = false, s_medTrigger = false;
OLink<Person> s_medActor; // who has the action
float s_medNext = 0, s_medAgain = 0;

void ResetMedevac()
{
    s_med = Medevac();
    s_evacuated.clear();
    s_medOpen = s_medTrigger = false;
    s_medActor = nullptr;
    s_medNext = s_medAgain = 0;
    s_medForm = MedevacForm::Form();
    Exec("gpcampmedevac = false; 7 setRadioMsg \"NULL\"");
}

// Every man of ours the count at the end knows of.
template <class Do>
void EachOfOurs(Do what)
{
    std::set<const EntityAI*> done;
    auto each = [&](const std::vector<OLink<EntityAI>>& men)
    {
        for (const auto& man : men)
        {
            if (man && done.insert(man.GetLink()).second)
            {
                what(man.GetLink());
            }
        }
    };
    each(s_team);
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < 0)
        {
            each(s.soldiers);
        }
    }
}

Man* CasualtyOf(EntityAI* man)
{
    Man* m = dyn_cast<Man>(man);
    return m && m->IsCasualty() ? m : nullptr;
}

std::vector<Man*> CasualtiesNear(Pos p, float reach)
{
    std::vector<Man*> out;
    EachOfOurs(
        [&](EntityAI* man)
        {
            if (Man* m = CasualtyOf(man); m && Distance(ToPos(m->Position()), p) < reach)
            {
                out.push_back(m);
            }
        });
    std::sort(out.begin(), out.end(),
              [&](const Man* a, const Man* b) { return Distance(ToPos(a->Position()), p) < Distance(ToPos(b->Position()), p); });
    return out;
}

// Which count he is in, before he is gone from the lists.
Evacuated Record(const EntityAI* man)
{
    auto in = [&](const std::vector<OLink<EntityAI>>& men)
    { return std::any_of(men.begin(), men.end(), [&](const OLink<EntityAI>& m) { return m.GetLink() == man; }); };
    Evacuated e;
    if (!in(s_team))
    {
        for (const Spawned& s : s_spawned)
        {
            if (s.unitId < 0 && in(s.soldiers))
            {
                e.of = s.unitId == M2Group       ? MissionResult::WoundedOf::Delta
                       : s.unitId == OurGarrison ? MissionResult::WoundedOf::Garrison
                                                 : MissionResult::WoundedOf::Support;
            }
        }
        int k = 0;
        for (const Squad& squad : s_squads)
        {
            if (squad.index != DeltaTeam)
            {
                e.squad = in(squad.soldiers) ? k : e.squad;
                k++;
            }
        }
    }
    for (const auto& [id, unit] : s_soldierUnit)
    {
        e.soldier = unit.GetLink() == man ? id : e.soldier;
    }
    for (const MannedPosition& m : s_positions)
    {
        e.position = e.position || (m.id == s_mission.positionId && in(m.men));
    }
    return e;
}

// What the men with him can do for him, one thing after the other (not seen
// on the screen: on the way out, or once the fighting is over).
void TreatedBy(Casualty::State& state, Casualty::Kit his, Casualty::Kit kit, bool timeGoesOn)
{
    Casualty::Tool tool;
    Casualty::Place place;
    for (int n = 0; n < 20 && state.condition > 0 && Casualty::NextStep(state, his, kit, tool, place); n++)
    {
        Casualty::Spend(his, kit, tool);
        const Casualty::Result done = Casualty::Use(state, tool, place);
        if (timeGoesOn && !Casualty::Tick(state, done.seconds))
        {
            return;
        }
    }
}

// Those brought out, and those the men with them carry back at the end: off the
// lost, and on to the hospital if they live to reach it.
void CountWounded(MissionResult& r, bool won)
{
    std::vector<Evacuated> men = s_evacuated;
    EachOfOurs(
        [&](EntityAI* man)
        {
            Man* m = CasualtyOf(man);
            if (!m)
            {
                return;
            }
            bool helped = won;
            EachOfOurs([&](EntityAI* o)
                       { helped = helped || (Alive(o) && Distance(ToPos(o->Position()), ToPos(m->Position())) < 200); });
            if (!helped)
            {
                LOG_INFO(Mission, "Campaign: {} left behind wounded", (const char*)m->GetDebugName());
                return; // (nobody of ours near him: lost)
            }
            Evacuated e = Record(m);
            e.state = m->GetCasualty();
            e.minutes = won ? 30.0f : 50.0f;
            TreatedBy(e.state, m->GetAidKit(), Casualty::SoldierKit(), true);
            men.push_back(std::move(e));
        });
    auto off = [](int& n) { n = std::max(0, n - 1); };
    for (const Evacuated& e : men)
    {
        const Casualty::Recovery after =
            Casualty::Hospital(e.state, e.minutes, HeldFeature(s_state, FeatureHospital), std::min(GRandGen.RandomValue(), 0.9999f));
        LOG_INFO(Mission, "Campaign: a casualty at {:.0f}, {:.0f} min out: {}, {} days", e.state.condition, e.minutes,
                 !after.lives ? "dies" : after.returns ? "returns" : "lives, goes home", after.days);
        if (!after.lives)
        {
            continue;
        }
        switch (e.of)
        {
            case MissionResult::WoundedOf::Team:
                off(r.friendlyLost);
                break;
            case MissionResult::WoundedOf::Support:
                off(r.supportLost);
                break;
            case MissionResult::WoundedOf::Garrison:
                off(r.garrisonLost);
                break;
            case MissionResult::WoundedOf::Delta:
                off(r.m2Lost);
                break;
        }
        if (e.squad >= 0 && e.squad < int(r.fireTeamLost.size()))
        {
            off(r.fireTeamLost[e.squad]);
        }
        if (e.position)
        {
            off(r.positionLost);
        }
        r.soldiersLost.erase(std::remove(r.soldiersLost.begin(), r.soldiersLost.end(), e.soldier), r.soldiersLost.end());
        r.wounded.push_back({e.of, e.soldier, after.returns, after.days});
    }
}

// Who is round the form's grid, and what could come there.
void FillMedevac()
{
    MedevacForm::Form& f = s_medForm;
    f.patients.clear();
    f.error.clear();
    Pos p;
    if (!ParseGrid8(f.grid, p))
    {
        f.error = "An eight-figure grid, please.";
        return;
    }
    for (Man* m : CasualtiesNear(p, MedReach))
    {
        const Casualty::State& state = m->GetCasualty();
        f.patients.push_back({FirstAid::NameOf(m), int(Casualty::PrecedenceOf(state)), Casualty::IsStable(state),
                              int(Distance(ToPos(m->Position()), p))});
    }
    for (std::string& why : f.cannot)
    {
        why.clear();
    }
    bool guns = !KnownThreats({p}).empty();
    for (const FieldPosition& e : s_state.positions)
    {
        guns = guns || (e.side == Side::East && e.kind == PositionKind::AirDefence && Distance(e.pos, p) < 2000);
    }
    f.cannot[MedevacForm::BlackHawk] = guns                                          ? "enemy air defence near there"
                                       : !LandingGround(Nearest(p, 200, LandingGround)) ? "nowhere to land within 200 m"
                                                                                     : "";
    f.cannot[MedevacForm::Ambulance] = HaveVehicle("M113Ambul") ? "" : "none to be had";
    if (!StandingGround(Nearest(p, 200, VehicleGround)))
    {
        f.cannot[MedevacForm::Ambulance] = f.cannot[MedevacForm::Humvee] = "no way in for it";
    }
    for (int v = 0; v < MedevacForm::VehicleCount && !f.cannot[f.vehicle].empty(); v++)
    {
        f.vehicle = f.cannot[v].empty() ? v : f.vehicle;
    }
}

void OpenMedevac()
{
    const Person* player = GWorld->PlayerOn();
    const std::vector<Man*> near = player ? CasualtiesNear(ToPos(player->Position()), MedOffer) : std::vector<Man*>();
    if (near.empty())
    {
        Hint("There is no casualty of ours near here.");
        return;
    }
    s_medForm = MedevacForm::Form();
    const Pos at = ToPos(near.front()->Position());
    snprintf(s_medForm.grid, sizeof s_medForm.grid, "%s", GridText8(at).c_str());
    s_medForm.marking = s_night ? MedevacForm::Strobe : MedevacForm::Smoke;
    // (who he has seen there lately)
    AIGroup* group = PlayerGroup();
    for (EntityAI* e : EnemyEntities())
    {
        const float d = Distance(ToPos(e->Position()), at);
        if (group && d < 600 && TargetIn(group, e))
        {
            s_medForm.security = std::max(s_medForm.security, int(d < 300 ? MedevacForm::EnemyInArea : MedevacForm::PossibleEnemy));
        }
    }
    FillMedevac();
    s_medOpen = true;
    s_medGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

void CloseMedevac()
{
    s_medOpen = false;
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_medGrab);
    }
}

void SendMedevac()
{
    FillMedevac();
    Pos p;
    if (s_medForm.patients.empty() || !ParseGrid8(s_medForm.grid, p) || !s_medForm.cannot[s_medForm.vehicle].empty())
    {
        return;
    }
    s_med = Medevac();
    s_med.phase = Medevac::Phase::Called;
    s_med.vehicle = s_medForm.vehicle;
    s_med.marking = s_medForm.marking;
    s_med.grid = p;
    bool urgent = false;
    for (const MedevacForm::Patient& m : s_medForm.patients)
    {
        urgent = urgent || m.precedence <= int(Casualty::Precedence::Bravo);
    }
    s_med.at = s_clock + (urgent ? MedEarly : MedLater);
    CloseMedevac();
    HqSays("gp_hqmedevac", "GP_HqUnderstood");
    Hint("Papa Bear: " + std::string(MedevacForm::VehicleName(s_med.vehicle)) + " on its way to grid " + s_medForm.grid +
         (urgent ? "." : ", when the urgent ones are in."));
    LOG_INFO(Mission, "Campaign: MEDEVAC called to {} for {}", s_medForm.grid, s_medForm.patients.size());
}

void DrawMedevac()
{
    switch (MedevacForm::Draw(s_medForm))
    {
        case MedevacForm::Answer::Moved:
            FillMedevac();
            break;
        case MedevacForm::Answer::Send:
            SendMedevac();
            break;
        case MedevacForm::Answer::Cancel:
            CloseMedevac();
            break;
        default:
            break;
    }
}

void ScriptMan(const EntityAI* man, const std::string& script)
{
    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(const_cast<EntityAI*>(man))));
    Exec(script);
}

// It sets out; false: nothing could be made.
bool StartMedevac()
{
    Medevac& m = s_med;
    const Site* home = NearestOwnedSite(m.grid, Side::West, -1);
    const bool air = m.vehicle == MedevacForm::BlackHawk;
    // (the helicopter down clear of the wounded and the men round them)
    std::vector<Pos> men;
    EachOfOurs([&](EntityAI* man) { men.push_back(ToPos(man->Position())); });
    const auto clear = [&](Pos p)
    { return LandingGround(p) && std::none_of(men.begin(), men.end(), [&](Pos q) { return Distance(p, q) < 25; }); };
    m.stop = Nearest(m.grid, 200, clear);
    m.stop = !air ? Nearest(m.grid, 200, VehicleGround) : clear(m.stop) ? m.stop : Nearest(m.grid, 300, LandingGround);
    const float out = air ? 2500.0f : MedGroundFrom;
    m.from = home && Distance(home->pos, m.grid) > 200 ? Towards(m.grid, home->pos, std::min(out, Distance(m.grid, home->pos)))
                                                        : Away(m.grid, s_mission.objective, out);
    if (!air)
    {
        // (not out of the middle of them: from another side, if need be)
        const Pos straight = m.from;
        const float r = Distance(straight, m.grid), b = std::atan2(straight.x - m.grid.x, straight.z - m.grid.z);
        for (const float turn : {0.0f, 0.6f, -0.6f, 1.2f, -1.2f, 1.8f, -1.8f})
        {
            const Pos p = Nearest({m.grid.x + r * std::sin(b + turn), m.grid.z + r * std::cos(b + turn)}, 150, VehicleGround);
            if (StandingGround(p) && !KnownEnemyNear(p, {-10000, -10000}, 300))
            {
                m.from = p;
                break;
            }
        }
        m.from = Nearest(m.from, 300, StandingGround);
        if (!StandingGround(m.from))
        {
            return false;
        }
    }
    AIGroup* medics = NewGroup(TWest, m.from);
    if (!medics)
    {
        return false;
    }
    for (int k = 0; k < 2; k++)
    {
        ::CreateUnit(medics, "SoldierWMedic", ToVector({m.from.x + 3.0f * k, m.from.z}), "", 0.7f, k == 0 ? RankSergeant : RankPrivate);
    }
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = medics->UnitWithID(id); unit && unit->GetPerson())
        {
            m.medics.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    // (there for the wounded, not the fight)
    Waypoints(medics, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"GREEN\"");
    if (air)
    {
        if (!SpawnLift(m.from, m.stop, m.from, m.medics, medics, ""))
        {
            return false;
        }
        m.lift = int(s_lifts.size()) - 1;
        s_lifts.back().hold = true;
        if (Transport* heli = dyn_cast<Transport>(s_lifts.back().heli.GetLink()))
        {
            heli->HoldLanded(true);
        }
        const std::string h = "gpcampheli" + std::to_string(s_lifts.back().index);
        if (AIGroup* gunner = NewGroup(TWest, m.stop)) // (its machine gun)
        {
            ::CreateUnit(gunner, "SoldierWCrew", ToVector(m.from), "", 0.6f, RankSergeant);
            Waypoints(gunner, "(leader gpcampgroup) moveInGunner " + h + "; if (vehicle (leader gpcampgroup) == leader gpcampgroup) then "
                              "{deleteVehicle (leader gpcampgroup)} else {gpcampgroup setCombatMode \"RED\"}");
        }
        return true;
    }
    const float facing = std::atan2(m.stop.x - m.from.x, m.stop.z - m.from.z) * 57.29578f;
    EntityAI* veh = dyn_cast<EntityAI>(SpawnAsset(m.vehicle == MedevacForm::Ambulance ? "M113Ambul" : "HMMWV", m.from, facing));
    AIGroup* crew = veh ? NewGroup(TWest, m.from) : nullptr;
    if (!crew)
    {
        return false;
    }
    m.veh = veh;
    m.crew = crew;
    GWorld->GetGameState()->VarSet("gpcampmedveh", GameValueExt(static_cast<Object*>(veh)));
    ::CreateUnit(crew, "SoldierWCrew", ToVector(m.from), "", 0.6f, RankPrivate);
    Waypoints(crew, "(leader gpcampgroup) moveInDriver gpcampmedveh; gpcampgroup setBehaviour \"CARELESS\"; "
                    "gpcampgroup setCombatMode \"BLUE\"; gpcampwp = gpcampgroup addWaypoint [" +
                        ScriptPos(m.stop) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
    for (const auto& man : m.medics)
    {
        ScriptMan(man, "gpcampman moveInCargo gpcampmedveh");
    }
    return true;
}

EntityAI* MedevacVehicle()
{
    return s_med.lift >= 0 && s_med.lift < int(s_lifts.size()) ? s_lifts[s_med.lift].heli.GetLink() : s_med.veh.GetLink();
}

// He is aboard: out of the mission, for the count at the end.
void TakeAboard(Man* man)
{
    Evacuated e = Record(man);
    e.state = man->GetCasualty();
    e.minutes = s_med.vehicle == MedevacForm::BlackHawk ? 10.0f : 25.0f;
    TreatedBy(e.state, Casualty::MedicKit(), Casualty::MedicKit(), false); // (the medics at work on him from now on)
    LOG_INFO(Mission, "Campaign: {} taken out, {:.0f} min left", (const char*)man->GetDebugName(), Casualty::MinutesLeft(e.state));
    s_evacuated.push_back(std::move(e));
    s_med.taken++;
    ScriptMan(man, "deleteVehicle gpcampman");
}

void MedevacLeaves()
{
    Medevac& m = s_med;
    for (const auto& man : m.medics)
    {
        if (man)
        {
            ScriptMan(man, "deleteVehicle gpcampman"); // (aboard; one killed stays out of it)
        }
    }
    m.medics.clear();
    if (m.lift >= 0)
    {
        s_lifts[m.lift].hold = false;
    }
    else
    {
        Waypoints(m.crew, "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(m.from) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
        m.nextOrder = s_clock + 10;
    }
    m.phase = Medevac::Phase::Leaving;
    m.at = s_clock;
    if (m.taken > 0)
    {
        Hint(m.taken == 1 ? std::string("The casualty is on his way to the surgeons.")
                          : std::to_string(m.taken) + " casualties are on their way to the surgeons.");
    }
    LOG_INFO(Mission, "Campaign: MEDEVAC leaves with {}", m.taken);
}

void MedevacLost(const std::string& why)
{
    Hint(why);
    LOG_INFO(Mission, "Campaign: MEDEVAC off: {}", why);
    if (s_med.lift >= 0 && s_med.lift < int(s_lifts.size()))
    {
        s_lifts[s_med.lift].hold = false;
    }
    if (s_med.blackAt >= 0)
    {
        Exec("titleCut [\"\", \"BLACK IN\", 1]");
    }
    s_med = Medevac();
    s_medAgain = s_clock + 60;
}

// The two medics from one casualty to the next, and back with those near each other.
void UpdatePickup()
{
    Medevac& m = s_med;
    EntityAI* veh = MedevacVehicle();
    const Pos at = ToPos(veh->Position());
    EntityAI* medic = nullptr;
    for (const auto& man : m.medics)
    {
        medic = medic ? medic : Alive(man) ? man.GetLink() : nullptr;
    }
    if (!medic)
    {
        Hint("The MEDEVAC's medics are down.");
        if (m.blackAt >= 0)
        {
            Exec("titleCut [\"\", \"BLACK IN\", 1]");
        }
        m.medics.clear(); // (where they fell)
        MedevacLeaves();
        return;
    }
    if (!m.target || !CasualtyOf(m.target))
    {
        // the next, the worst off first
        Man* next = nullptr;
        for (Man* c : CasualtiesNear(m.grid, MedReach))
        {
            if (!next || Casualty::MinutesLeft(c->GetCasualty()) < Casualty::MinutesLeft(next->GetCasualty()))
            {
                next = c;
            }
        }
        if (m.blackAt >= 0)
        {
            m.blackAt = -1; // (he died as the screen went)
            Exec("titleCut [\"\", \"BLACK IN\", 1]");
        }
        if (!next)
        {
            MedevacLeaves();
            return;
        }
        m.target = next;
        m.targetAt = s_clock;
        m.kneelAt = -1;
        m.nextOrder = 0;
    }
    Man* man = CasualtyOf(m.target);
    const Pos him = ToPos(man->Position());
    if (m.blackAt >= 0)
    {
        if (s_clock < m.blackAt)
        {
            return;
        }
        // black (or nobody near to see): those round him aboard
        std::vector<Man*> with;
        for (Man* c : CasualtiesNear(him, MedGroup))
        {
            if (c != GWorld->PlayerOn())
            {
                with.push_back(c);
            }
        }
        for (Man* c : with)
        {
            TakeAboard(c);
        }
        m.target = nullptr;
        m.blackAt = -1;
        if (CasualtiesNear(m.grid, MedReach).empty())
        {
            MedevacLeaves();
        }
        else
        {
            for (const auto& other : m.medics)
            {
                if (Alive(other))
                {
                    ScriptMan(other, "gpcampman setPos " + ScriptPos({at.x + 6, at.z}) + "; gpcampman playMove \"MedicToCombat\"");
                }
            }
        }
        Exec("titleCut [\"\", \"BLACK IN\", 1.5]");
        return;
    }
    const float away = Distance(ToPos(medic->Position()), him);
    // (somewhere they can't walk to: after a while they are taken to have got there)
    const bool late = s_clock - m.targetAt > 40 + Distance(at, him) / 1.5f;
    if (m.kneelAt < 0)
    {
        if (away > 3.5f && !late)
        {
            if (s_clock >= m.nextOrder)
            {
                m.nextOrder = s_clock + 5;
                for (const auto& other : m.medics)
                {
                    if (Alive(other))
                    {
                        ScriptMan(other, "gpcampman doMove " + ScriptPos(him));
                    }
                }
            }
            return;
        }
        m.kneelAt = s_clock;
        ScriptMan(medic, "doStop gpcampman; gpcampman playMove \"CombatToMedic\"");
        return;
    }
    if (s_clock - m.kneelAt < 5)
    {
        return;
    }
    const Person* player = GWorld->PlayerOn();
    const bool near = player && (Distance(ToPos(player->Position()), him) < MedClose || Distance(ToPos(player->Position()), at) < MedClose);
    if (near)
    {
        Exec("titleCut [\"\", \"BLACK OUT\", 1]");
    }
    m.blackAt = s_clock + (near ? 1.5f : 0.0f);
}

void UpdateMedevac()
{
    Medevac& m = s_med;
    Person* player = GWorld->PlayerOn();
    if (s_clock >= s_medNext && s_onGround && player)
    {
        s_medNext = s_clock + 1;
        // on the radio while there is one of ours down near him, and none is on its way
        const bool offer = m.phase == Medevac::Phase::None && s_clock >= s_medAgain &&
                           !CasualtiesNear(ToPos(player->Position()), MedOffer).empty();
        if (s_medActor && (!offer || s_medActor != player))
        {
            ScriptMan(s_medActor, "7 setRadioMsg \"NULL\"; gpcampman removeAction gpcampmedact");
            s_medActor = nullptr;
        }
        if (offer && !s_medActor)
        {
            if (!s_medTrigger)
            {
                s_medTrigger = true;
                Exec("gpcampmedtrig = createTrigger [\"EmptyDetector\", " + ScriptPos(s_mission.insertion) +
                     "]; gpcampmedtrig setTriggerActivation [\"GOLF\", \"PRESENT\", true]; gpcampmedtrig setTriggerText "
                     "\"Request MEDEVAC\"; gpcampmedtrig setTriggerStatements [\"this\", \"gpcampmedevac = true\", \"\"]");
            }
            Exec("gpcampmedevac = false; 7 setRadioMsg \"Request MEDEVAC\"; gpcampmedact = player addAction [\"Request MEDEVAC\", "
                 "\"gpcampmedevac.sqs\"]");
            s_medActor = player;
        }
    }
    if (s_medActor && EvalBool("gpcampmedevac"))
    {
        Exec("gpcampmedevac = false");
        OpenMedevac();
        return;
    }
    // (automated tests: GP_TEST_MEDEVAC=<MedevacForm::Vehicle> sends it at once)
    if (const char* test = getenv("GP_TEST_MEDEVAC"); test && s_medActor && m.phase == Medevac::Phase::None)
    {
        OpenMedevac();
        s_medForm.vehicle = std::clamp(atoi(test), 0, MedevacForm::VehicleCount - 1);
        SendMedevac();
        return;
    }
    if (m.phase == Medevac::Phase::None)
    {
        return;
    }
    if (m.phase == Medevac::Phase::Called)
    {
        if (s_clock < m.at)
        {
            return;
        }
        if (CasualtiesNear(m.grid, MedReach).empty())
        {
            MedevacLost("MEDEVAC called off: nobody left to fetch.");
            return;
        }
        if (!StartMedevac())
        {
            for (const auto& man : m.medics)
            {
                ScriptMan(man, "deleteVehicle gpcampman");
            }
            MedevacLost("Papa Bear: no MEDEVAC can get to you now.");
            return;
        }
        m.phase = Medevac::Phase::Coming;
        m.at = s_clock;
        LOG_INFO(Mission, "Campaign: MEDEVAC ({}) set out, {:.0f} m from the grid, stops {:.0f} m from it",
                 MedevacForm::VehicleName(m.vehicle), Distance(m.from, m.grid), Distance(m.stop, m.grid));
        return;
    }
    EntityAI* veh = MedevacVehicle();
    if (m.phase == Medevac::Phase::Leaving)
    {
        if (m.lift >= 0 || !veh || veh->IsDammageDestroyed())
        {
            // (the helicopter: UpdateLifts sees to the rest)
            m = Medevac();
            return;
        }
        const Pos at = ToPos(veh->Position());
        if (s_clock >= m.nextOrder && veh->Speed().Size() < 1)
        {
            Exec("(driver gpcampmedveh) doMove " + ScriptPos(m.from));
            m.nextOrder = s_clock + 10;
        }
        const bool unseen = !player || Distance(ToPos(player->Position()), at) > 400;
        if (Distance(at, m.from) < 50 || (s_clock - m.at > 180 && unseen) || s_clock - m.at > 400)
        {
            Exec("deleteVehicle (driver gpcampmedveh); deleteVehicle gpcampmedveh");
            m = Medevac();
        }
        return;
    }
    if (!veh || veh->IsDammageDestroyed())
    {
        MedevacLost("The MEDEVAC is lost. Another can be asked for in a minute.");
        return;
    }
    const Pos at = ToPos(veh->Position());
    if (m.phase == Medevac::Phase::Pickup)
    {
        UpdatePickup();
        return;
    }
    // coming: the place marked when it is near
    if (!m.marked && Distance(at, m.stop) < 700)
    {
        m.marked = true;
        const char* mark = m.marking == MedevacForm::Smoke    ? "SmokeShellGreen"
                           : m.marking == MedevacForm::Strobe ? "GR_IRStrobeAmmo"
                                                              : "";
        if (*mark && (Pars >> "CfgAmmo").FindEntry(mark))
        {
            Exec(std::string("gpcampobj = \"") + mark + "\" createVehicle " + ScriptPos(Towards(m.stop, m.grid, std::min(15.0f, Distance(m.stop, m.grid)))));
        }
    }
    bool aboard = false;
    for (const auto& man : m.medics)
    {
        aboard = aboard || Aboard(man);
    }
    if (m.lift >= 0)
    {
        // (landed, and the medics put out: UpdateLifts)
        if (s_lifts[m.lift].unloaded && !aboard)
        {
            m.out = true;
        }
        else if (s_clock - m.at > 300)
        {
            MedevacLost("The MEDEVAC can't get in to you.");
            return;
        }
    }
    else
    {
        const float speed = veh->Speed().Size(), to = Distance(at, m.stop);
        m.slowSince = speed < 1.0f ? (m.slowSince < 0 ? s_clock : m.slowSince) : -1;
        const bool stalled = m.slowSince >= 0 && s_clock - m.slowSince > 12;
        const bool there = to < 20 || (stalled && to < 150) || (stalled && s_clock - m.at > 180 && to < 400);
        if (!there)
        {
            if (stalled && s_clock >= m.nextOrder)
            {
                Exec("(driver gpcampmedveh) doMove " + ScriptPos(m.stop));
                m.nextOrder = s_clock + 10;
            }
            if (s_clock - m.at > 360)
            {
                Hint("The MEDEVAC can't get through to you.");
                MedevacLeaves();
            }
            return;
        }
        if (s_clock >= m.nextOrder)
        {
            m.nextOrder = s_clock + 4;
            Exec("doStop (driver gpcampmedveh)");
            for (const auto& man : m.medics)
            {
                if (Aboard(man) && speed < 1.5f)
                {
                    ScriptMan(man, "unassignVehicle gpcampman; [gpcampman] allowGetIn false; gpcampman action [\"GETOUT\", gpcampmedveh]");
                }
            }
        }
        ReleaseFromCargo(m.medics);
        m.out = !aboard;
    }
    if (m.out)
    {
        m.phase = Medevac::Phase::Pickup;
        m.at = s_clock;
        LOG_INFO(Mission, "Campaign: MEDEVAC down {:.0f} m from the grid, its medics out", Distance(at, m.grid));
    }
}


// The air war each second: the helicopters due come in (ours when the
// assault opens, or a minute in; theirs a few minutes after), and each one
// lost is noted where it came down.
void UpdateAir()
{
    Person* player = GWorld->PlayerOn();
    const Pos at = player ? ToPos(player->Position()) : s_mission.objective;
    const bool assault = s_mission.type == MissionType::Assault;
    if (s_mission.airSupport && !s_ourAirSent && s_ourAirAt < 0 && s_onGround && (!assault || s_assaulting))
    {
        // (the saboteurs': our rear's helicopter already up, the owner 12-10)
        s_ourAirAt = s_clock + (assault ? 45 : s_mission.type == MissionType::Saboteurs ? 10 : 60);
    }
    if (s_ourAirAt >= 0 && s_clock >= s_ourAirAt && !s_ourAirSent)
    {
        s_ourAirSent = true;
        const Site* base = NearestOwnedSite(s_mission.objective, Side::West);
        const Pos from = base ? Towards(s_mission.objective, base->pos, 3000) : Away(s_mission.objective, s_mission.insertion, -3000);
        const bool intercept = s_mission.type == MissionType::Intercept || s_mission.type == MissionType::Saboteurs;
        SpawnAircraft(true, from, s_mission.objective, s_mission.type == MissionType::Hunt || intercept,
                      intercept ? "Black Hawk" : nullptr);
        if (s_mission.type != MissionType::Hunt && !intercept)
        {
            Hint("Our Cobra is inbound to the objective.");
            HqSays("gp_hqcasinbound");
        }
    }
    if (s_mission.enemyAir && !s_enemyAirSent && s_enemyAirAt < 0 && s_onGround &&
        (assault ? s_assaulting : s_clock - s_missionStartClock > 240))
    {
        s_enemyAirAt = s_clock + 120 + 120 * float(GRandGen.RandomValue());
    }
    if (s_enemyAirAt >= 0 && s_clock >= s_enemyAirAt && !s_enemyAirSent)
    {
        s_enemyAirSent = true;
        const Site* theirs = NearestOwnedSite(s_mission.objective, Side::East, s_mission.siteId);
        const Pos from = theirs ? Towards(s_mission.objective, theirs->pos, 3500) : Away(s_mission.objective, s_mission.insertion, 3500);
        SpawnAircraft(false, from, at, false);
        // (not "Received, Alpha One": nobody has called)
        HqSays("gp_hqenemyheli");
        Says(TeamVoice(), "gp_heli", "", true);
        Hint("Enemy helicopter inbound.");
    }
    for (Aircraft& air : s_aircraft)
    {
        EntityAI* heli = air.heli;
        if (air.lost || air.gone)
        {
            continue;
        }
        bool down = !heli || heli->IsDammageDestroyed();
        if (!down)
        {
            const Vector3 p = heli->Position();
            const bool landed = p.Y() - GLandscape->SurfaceYAboveWater(p.X(), p.Z()) < 4;
            down = landed && (!heli->IsAbleToMove() || heli->GetTotalDammage() > 0.6f);
        }
        if (!down)
        {
            continue;
        }
        air.lost = true;
        air.wreck = heli ? ToPos(heli->Position()) : s_mission.objective;
        int alive = 0;
        for (const auto& man : air.men)
        {
            alive += Alive(man) ? 1 : 0;
        }
        LOG_INFO(Mission, "Campaign: {} {} down at {} ({} of its crew alive)", air.ours ? "our" : "the enemy", air.name,
                 GridText(air.wreck), alive);
        Hint(air.ours ? "Our " + air.name + " is down at " + GridText(air.wreck) + "."
                      : "The enemy " + air.name + " is down at " + GridText(air.wreck) + ".");
        if (air.ours)
        {
            HqSays("gp_hqaircraftdown");
        }
    }
}

// A rescue: the wreck, its crew hiding near it, and the enemy out looking
// for them (from the nearest garrisons, the far side of the wreck).
void BuildRescue()
{
    const Downed* downed = FindDowned(s_state, s_mission.downedId);
    const int crew = downed ? std::max(1, downed->crew) : 2;
    const std::string name = downed ? downed->aircraft : "Cobra";
    const Pos wreck = s_mission.objective;
    Exec("gpcampobj = \"" + std::string(AircraftClass(name)) + "\" createVehicle " + ScriptPos(wreck) +
         "; gpcampobj setDamage 1");
    // the crew in the nearest cover, 40-80 m from the wreck
    Pos hide = Nearest(Away(wreck, s_mission.insertion, 60), 120, StandingGround);
    for (float r = 40; r <= 120; r += 20)
    {
        const Pos p = Nearest(Away(wreck, s_mission.insertion, r), 60, StandingGround);
        if (Woods(p))
        {
            hide = p;
            break;
        }
    }
    AIGroup* group = NewGroup(TWest, hide);
    s_crew.clear();
    s_crewState.clear();
    if (group)
    {
        for (int i = 0; i < crew; i++)
        {
            ::CreateUnit(group, "SoldierWPilot", ToVector({hide.x + 2.f * i, hide.z}), "", 0.6f,
                         i == 0 ? RankLieutnant : RankSergeant);
        }
        Waypoints(group, "gpcampgroup setBehaviour \"STEALTH\"; gpcampgroup setCombatMode \"GREEN\"; "
                         "{_x setUnitPos \"DOWN\"; _x stop true} forEach units gpcampgroup");
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = group->UnitWithID(id))
            {
                s_crew.push_back(OLink<EntityAI>(unit->GetPerson()));
                s_crewState.push_back(CrewState::Free);
            }
        }
    }
    // the search: a squad from the nearest garrison, from the far side, and
    // a second once the enemy is on guard
    const Unit* garrison = nullptr;
    float best = 1e10f;
    for (const Unit& u : s_state.units)
    {
        if (u.side == Side::East && u.strength > 0 && u.siteId >= 0 && Distance(u.pos, wreck) < best)
        {
            garrison = &u;
            best = Distance(u.pos, wreck);
        }
    }
    const int parties = EnemyPosture(s_state) >= 1 ? 2 : 1;
    for (int k = 0; k < parties; k++)
    {
        const Pos from = k == 0 ? Away(wreck, s_mission.insertion, 900)
                                : Nearest(Away(wreck, {wreck.x + (wreck.z - s_mission.insertion.z), wreck.z - (wreck.x - s_mission.insertion.x)}, 800),
                                          200, StandingGround);
        if (!garrison)
        {
            break; // (no garrison left to send anyone)
        }
        Spawned search = SpawnGroup(TEast, garrison->id, k == 0 ? 6 : 4, from, 12, 0.5f);
        Waypoints(search.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"; "
                                "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(wreck) +
                                    ", 30]; gpcampwp setWaypointType \"SAD\"");
        s_spawned.push_back(std::move(search));
    }
    LOG_INFO(Mission, "Campaign: rescue: {} crew hiding {:.0f} m from the {} wreck, {} search part{}", s_crew.size(),
             Distance(hide, wreck), name, parties, parties == 1 ? "y" : "ies");
}

// A hunt: the crew, moved on from the wreck towards the nearest garrison as
// far as the time since allows (at most 500 m), making for it.
void BuildHunt()
{
    const Downed* downed = FindDowned(s_state, s_mission.downedId);
    const int crew = downed ? std::max(1, downed->crew) : 2;
    const Pos wreck = s_mission.objective;
    const Site* home = NearestOwnedSite(wreck, Side::East);
    s_crewGoal = home ? home->pos : Away(wreck, s_mission.insertion, 3000);
    const float walked = std::min(500.f, float(std::max<int64_t>(0, s_mission.start - (downed ? downed->at : s_mission.start))) * 40);
    const Pos start = Nearest(Towards(wreck, s_crewGoal, std::min(walked, Distance(wreck, s_crewGoal) * 0.5f)), 100,
                              StandingGround);
    AIGroup* group = NewGroup(TEast, start);
    s_crew.clear();
    s_crewState.clear();
    if (group)
    {
        for (int i = 0; i < crew; i++)
        {
            ::CreateUnit(group, "SoldierEPilot", ToVector({start.x + 2.f * i, start.z}), "", 0.5f,
                         i == 0 ? RankLieutnant : RankSergeant);
        }
        Waypoints(group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"NORMAL\"; "
                         "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(s_crewGoal) +
                             ", 0]; gpcampwp setWaypointType \"MOVE\"");
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = group->UnitWithID(id))
            {
                s_crew.push_back(OLink<EntityAI>(unit->GetPerson()));
                s_crewState.push_back(CrewState::Free);
            }
        }
    }
    s_nextSighting = s_clock + 60;
    LOG_INFO(Mission, "Campaign: hunt: {} crew {:.0f} m from the wreck, making for {:.0f} m off", s_crew.size(),
             Distance(start, wreck), Distance(start, s_crewGoal));
}

// An intercept: the enemy recon patrol where it has got to, making for its
// lines (it has seen the helicopter), carefully.
void BuildIntercept()
{
    const Unit* scout = s_state.FindUnit(s_mission.targetUnitId);
    const int men = scout ? std::max(1, scout->strength) : 3;
    // (the owner 12-07: seen by the helicopter, it goes slowly, by the woods: not
    // far on from where it was seen, 400 m at most, on its way to its lines.
    // It was put where the campaign had it, up to 1.5 km on, outside the
    // mission area: it "got away" the moment the mission began)
    const Pos seen = s_mission.objective;
    const Site* home = NearestOwnedSite(scout ? scout->pos : seen, Side::East);
    s_crewGoal = home ? home->pos : Away(seen, s_mission.insertion, 3000);
    const Pos at = Nearest(Towards(seen, s_crewGoal, std::min(400.f, Distance(seen, s_crewGoal) * 0.3f)), 150,
                           StandingGround);
    // the mission area: the insertion, the patrol, and its way home as far as
    // 1.5 km on (or 300 m short of its lines); out of it, it has got away
    const Pos far = Towards(at, s_crewGoal, std::max(0.f, std::min(1500.f, Distance(at, s_crewGoal) - 300)));
    s_mission.centre = {(s_mission.insertion.x + far.x) / 2, (s_mission.insertion.z + far.z) / 2};
    s_mission.boundary = std::max({Distance(s_mission.centre, s_mission.insertion), Distance(s_mission.centre, at),
                                   Distance(s_mission.centre, far), Distance(s_mission.centre, seen)}) +
                         400;
    // its way home: by the woods, a leg every 300 m (the nearest trees within
    // 200 m of the straight line)
    std::string route;
    for (float d = 300; d < Distance(at, s_crewGoal) - 150; d += 300)
    {
        const Pos on = Towards(at, s_crewGoal, d);
        Pos leg = on;
        float best = 1e9f;
        for (float dz = -200; dz <= 200; dz += 50)
        {
            for (float dx = -200; dx <= 200; dx += 50)
            {
                const Pos q{on.x + dx, on.z + dz};
                if (Woods(q) && StandingGround(q) && Distance(q, on) < best)
                {
                    best = Distance(q, on);
                    leg = q;
                }
            }
        }
        route += "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(leg) + ", 0]; gpcampwp setWaypointType \"MOVE\"; ";
    }
    route += "gpcampwp = gpcampgroup addWaypoint [" + ScriptPos(s_crewGoal) + ", 0]; gpcampwp setWaypointType \"MOVE\"";
    // a HMMWV left for the team at the insertion point (the patrol is well
    // out from it)
    const Pos car = Nearest({s_mission.insertion.x + 8, s_mission.insertion.z + 8}, 60, StandingGround);
    if (StandingGround(car) && ClearOfObjects(car, 4))
    {
        SpawnProp("HMMWV", car, std::atan2(at.x - car.x, at.z - car.z) * 57.29578f);
    }
    AIGroup* group = NewGroup(TEast, at);
    s_crew.clear();
    s_crewState.clear();
    if (group)
    {
        // (a Spetsnaz team: picked men, sharper)
        const bool spetsnaz = scout && IsSpetsnazScout(*scout);
        static const char* const types[] = {"SoldierEB", "SoldierEMG", "SoldierEB", "SoldierEB"};
        for (int i = 0; i < men; i++)
        {
            ::CreateUnit(group, spetsnaz ? (i == men - 1 ? "SoldierESniper" : "SoldierESaboteurPipe") : types[i % 4],
                         ToVector({at.x + 2.f * i, at.z}), "", spetsnaz ? 0.85f : 0.65f, i == 0 ? RankSergeant : RankCorporal);
        }
        ApplySquadWeaponLooks(group);
        Waypoints(group, "gpcampgroup setBehaviour \"STEALTH\"; gpcampgroup setSpeedMode \"LIMITED\"; "
                         "gpcampgroup setCombatMode \"GREEN\"; " + route);
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = group->UnitWithID(id))
            {
                s_crew.push_back(OLink<EntityAI>(unit->GetPerson()));
                s_crewState.push_back(CrewState::Free);
            }
        }
        if (!s_crew.empty())
        {
            GiveWeapon(s_crew[0].GetLink(), "Binocular");
        }
    }
    s_nextSighting = s_clock + 30;
    LOG_INFO(Mission, "Campaign: intercept: a patrol of {} {:.0f} m from where it was seen, making for its lines {:.0f} m "
             "off, by the woods; the area {:.0f} m across",
             s_crew.size(), Distance(at, s_mission.objective), Distance(at, s_crewGoal), s_mission.boundary * 2);
}

int CrewCount(CrewState state, bool alive)
{
    int n = 0;
    for (size_t i = 0; i < s_crew.size(); i++)
    {
        n += s_crewState[i] == state && (!alive || Alive(s_crew[i])) ? 1 : 0;
    }
    return n;
}

int CrewDead()
{
    int n = 0;
    for (const auto& man : s_crew)
    {
        n += Alive(man) ? 0 : 1;
    }
    return n;
}

// A rescue each second: the crew joins the team when it reaches them, and
// the mission is done when they are back at the insertion point with it.
void UpdateRescue(Pos at)
{
    for (size_t i = 0; i < s_crew.size(); i++)
    {
        EntityAI* man = s_crew[i];
        if (!Alive(man) || s_crewState[i] != CrewState::Free || Distance(ToPos(man->Position()), at) > 25)
        {
            continue;
        }
        s_crewState[i] = CrewState::WithUs;
        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man)));
        Exec("gpcampman stop false; gpcampman setUnitPos \"AUTO\"; [gpcampman] join player");
        if (CrewCount(CrewState::WithUs) == 1)
        {
            ObjectiveStatus(0, "DONE");
            Hint("You have the crew: bring them back to the insertion point.");
            const bool told = Says(GWorld->PlayerOn(), "gp_crewfound");
            HqSays("gp_hqcrewfound", told ? "GP_HqUnderstood" : "GP_HqGreatWork");
        }
    }
    const int alive = int(s_crew.size()) - CrewDead();
    if (alive == 0)
    {
        Hint("The crew is dead. Mission failed.");
        HqSays("gp_hqcrewdead");
        Finish(false);
        return;
    }
    if (CrewCount(CrewState::WithUs) == alive && Distance(at, s_mission.insertion) < 75)
    {
        bool all = true;
        for (size_t i = 0; i < s_crew.size(); i++)
        {
            all = all && (!Alive(s_crew[i]) || Distance(ToPos(s_crew[i]->Position()), s_mission.insertion) < 100);
        }
        if (all)
        {
            RadioHq("GP_HqGreatWork");
            Finish(true);
        }
    }
}

// A hunt each second: the spotter's calls (a grid, no marker), a man
// pinned down with none of his own within 150 m giving up, taken when the
// team reaches him, and those who reach their lines (or leave the area)
// getting away. Done when none is left to find.
void UpdateHunt(Pos at)
{
    const Aircraft* spotter = nullptr;
    for (const Aircraft& air : s_aircraft)
    {
        spotter = air.spotter && !air.lost && air.heli ? &air : spotter;
    }
    if (spotter && s_clock >= s_nextSighting)
    {
        s_nextSighting = s_clock + 90;
        for (size_t i = 0; i < s_crew.size(); i++)
        {
            if (Alive(s_crew[i]) && s_crewState[i] == CrewState::Free)
            {
                const Pos p = ToPos(s_crew[i]->Position());
                const Pos seen{p.x + float(GRandGen.RandomValue() - 0.5f) * 200, p.z + float(GRandGen.RandomValue() - 0.5f) * 200};
                Hint(std::string("Overhead: ") + (s_mission.type == MissionType::Intercept ? "the patrol" : "the crew") +
                     " sighted near " + GridText(seen) + ".");
                HqSays("gp_hqsighting");
                LOG_INFO(Mission, "Campaign: hunt: sighting at {} ({:.0f} m off)", GridText(seen), Distance(seen, p));
                break;
            }
        }
    }
    AICenter* east = GWorld->GetCenter(TEast);
    for (size_t i = 0; i < s_crew.size(); i++)
    {
        EntityAI* man = s_crew[i];
        if (!Alive(man))
        {
            continue;
        }
        const Pos p = ToPos(man->Position());
        if (s_crewState[i] == CrewState::Free)
        {
            if (Distance(p, s_crewGoal) < 150 || Distance(p, s_mission.centre) > s_mission.boundary + 300)
            {
                s_crewState[i] = CrewState::Escaped;
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man)));
                Exec("deleteVehicle gpcampman");
                if (s_mission.type == MissionType::Intercept)
                {
                    // back across their lines with what they saw: failed,
                    // and not to be tried again
                    Hint("The enemy recon patrol got back across its lines. Mission failed.");
                    HqSays("gp_hqescaped");
                    LOG_INFO(Mission, "Campaign: intercept: the patrol got away");
                    s_canRestart = false;
                    Finish(false);
                    return;
                }
                Hint("One of the crew got away.");
                HqSays("gp_hqoneaway");
                LOG_INFO(Mission, "Campaign: hunt: one of the crew got away");
                continue;
            }
            // (a Spetsnaz team's men give up only hurt as well)
            const Unit* scout = s_mission.type == MissionType::Intercept ? s_state.FindUnit(s_mission.targetUnitId) : nullptr;
            const bool hard = scout && IsSpetsnazScout(*scout);
            if (UnderFire::SuppressionOf(man) >= UnderFire::PinnedSuppression && (!hard || man->GetTotalDammage() > 0.3f))
            {
                bool help = false;
                for (const Spawned& s : s_spawned)
                {
                    for (const auto& ai : s.soldiers)
                    {
                        help = help || (s.unitId >= 0 && Alive(ai) && Distance(ToPos(ai->Position()), p) < 150);
                    }
                }
                if (!help)
                {
                    s_crewState[i] = CrewState::GaveUp;
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man)));
                    // (hands up, held: FXStandSur, looped in CfgMovesGR, the owner 12-08)
                    Exec("gpcampman setCaptive true; removeAllWeapons gpcampman; gpcampman stop true; "
                         "gpcampman setUnitPos \"UP\"; gpcampman switchMove \"FXStandSur\"");
                    Hint(s_mission.type == MissionType::Intercept ? "One of the patrol gives up." : "One of the crew gives up.");
                    Says(TeamVoice(), "gp_surrender", "", true);
                    LOG_INFO(Mission, "Campaign: hunt: one of the crew gives up");
                }
            }
        }
        if (s_crewState[i] == CrewState::GaveUp && Distance(p, at) < 10)
        {
            s_crewState[i] = CrewState::Taken;
            Hint("Prisoner taken.");
            const bool told = Says(GWorld->PlayerOn(), "gp_prisoner");
            HqSays("gp_hqprisoner", told ? "GP_HqUnderstood" : "");
        }
    }
    (void)east;
    const int pending = CrewCount(CrewState::Free) + CrewCount(CrewState::GaveUp);
    if (pending == 0)
    {
        const int taken = CrewCount(CrewState::Taken), dead = CrewDead();
        if (taken + dead > 0)
        {
            RadioHq("GP_HqGreatWork");
        }
        Finish(taken + dead > 0);
    }
}

// --- saboteurs: our assets in the area, his Spetsnaz after one of them -------

struct AssetObject
{
    int id = 0;
    AssetKind kind = AssetKind::AmmoCrates;
    OLink<Entity> object; // (not held: the world owns it)
    Pos at;
};
std::vector<AssetObject> s_assets;
enum class SabPhase
{
    Approach, // through the woods to 150 m from it
    Crawl,    // prone, in to it
    Plant,    // the charges going on
    Withdraw, // off to the woods at the edge of the area, to blow it from there
    Done,
};
SabPhase s_sabPhase = SabPhase::Done;
// a supply convoy of ours on the saboteurs' road: when it sets out, its
// vehicles, the charges on the road (planted, found, cleared), what became of it
struct SupplyConvoy
{
    bool on = false;
    Pos from, to, charge;
    std::string fromName, toName;
    float startAt = 0;
    bool started = false, planted = false, stopped = false, cleared = false, through = false;
    OLink<AIGroup> group;
    std::vector<OLink<EntityAI>> vehicles;
};
SupplyConvoy s_supply;
int s_sabTarget = -1; // in s_assets
Pos s_sabStaging, s_sabHide, s_sabLz;
float s_sabSince = 0, s_sabLastSeen = -1000, s_nextSabCall = 0;
float s_sabNextUpdate = 0; // the helicopter's next report on them (the owner 12-10)
constexpr float SabUpdateEvery = 150; // seconds between its reports
constexpr float SabUpdateSlack = 450; // m: how far off its "suspected" grid may be, not seen
constexpr float SabUpdateSeenSlack = 150; // ... and seen in the open lately
bool s_sabFighting = false;
float s_sabNextOrder = 0; // their move given again (the AI stalls)
bool s_sabProne = false;  // the last 40 m in

// An asset of ours, empty, where it stands (a vehicle, a tent, crates).
Entity* SpawnAsset(const char* cls, Pos p, float degrees)
{
    Ref<Entity> veh = GLandscape ? NewNonAIVehicle(cls, nullptr) : nullptr;
    if (!veh)
    {
        return nullptr;
    }
    const float y = GLandscape->SurfaceYAboveWater(p.x, p.z);
    const float a = degrees / 57.29578f;
    Matrix3 orient;
    orient.SetUpAndDirection(VUp, Vector3(std::sin(a), 0, std::cos(a)));
    Matrix4 transform;
    transform.SetOrientation(orient);
    transform.SetPosition(Vector3(p.x, y, p.z));
    EntityAI* ai = dyn_cast<EntityAI>(veh.GetRef());
    if (ai)
    {
        veh->PlaceOnSurface(transform);
    }
    veh->SetTransform(transform);
    veh->Init(transform);
    if (!ai)
    {
        GWorld->AddAnimal(veh);
    }
    else if (veh->GetNonAIType()->IsKindOf(GWorld->Preloaded(VTypeStatic)))
    {
        GWorld->AddBuilding(veh);
    }
    else
    {
        GWorld->AddVehicle(veh);
        // (a command vehicle: set up)
        if (Transport* tr = dyn_cast<Transport>(veh.GetRef()); tr && tr->CanDeploy())
        {
            tr->SetDeployed(true);
        }
    }
    return veh.GetRef();
}

// A woods spot near `want` (within `radius`), or `want`.
Pos WoodsNear(Pos want, float radius)
{
    for (float r = 0; r <= radius; r += 50)
    {
        for (int k = 0; k < 12; k++)
        {
            const float a = k * 0.5236f;
            const Pos p{want.x + r * std::sin(a), want.z + r * std::cos(a)};
            if (Woods(p) && StandingGround(p))
            {
                return p;
            }
        }
    }
    return want;
}

void SabOrder(const std::string& script)
{
    for (size_t i = 0; i < s_crew.size(); i++)
    {
        if (Alive(s_crew[i]) && s_crewState[i] == CrewState::Free)
        {
            const Person* man = dyn_cast<Person>(s_crew[i].GetLink());
            if (AIUnit* unit = man ? man->Brain() : nullptr)
            {
                if (AIGroup* group = unit->GetGroup())
                {
                    Waypoints(group, script);
                    return;
                }
            }
        }
    }
}

void SabMoveTo(Pos p)
{
    SabOrder("gpcampgroup move " + ScriptPos(p) + "; {_x doMove " + ScriptPos(p) + "} forEach units gpcampgroup");
}

// The mission: the team cut to 4 in a HMMWV at our site; our assets in the
// area where they stand; the saboteurs on the ground in the woods by their
// drop, after the asset they came for.
void BuildSaboteurs()
{
    // the team: 4 men, whatever the rank (the others stay behind)
    Person* player = GWorld->PlayerOn();
    std::vector<OLink<EntityAI>> four;
    for (const auto& man : s_team)
    {
        if (man && man.GetLink() == player)
        {
            four.push_back(man);
        }
    }
    for (const auto& man : s_team)
    {
        if (man && man.GetLink() != player && Alive(man) && four.size() < 4)
        {
            four.push_back(man);
        }
    }
    for (const auto& man : s_team)
    {
        if (!man || std::find(four.begin(), four.end(), man) != four.end())
        {
            continue;
        }
        for (auto it = s_soldierUnit.begin(); it != s_soldierUnit.end();)
        {
            it = it->second.GetLink() == man.GetLink() ? s_soldierUnit.erase(it) : std::next(it);
        }
        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
        Exec("deleteVehicle gpcampman");
    }
    s_team = four;
    // in a HMMWV, the player driving
    const Pos parked = Nearest(Towards(s_mission.insertion, s_mission.objective, 15), 40, StandingGround);
    if (Entity* hmmwv = SpawnAsset("HMMWV", parked, std::atan2(s_mission.objective.x - parked.x, s_mission.objective.z - parked.z) * 57.29578f))
    {
        GWorld->GetGameState()->VarSet("gpcamphmmwv", GameValueExt(static_cast<Object*>(hmmwv)));
        std::string orders = "player moveInDriver gpcamphmmwv";
        for (const auto& man : s_team)
        {
            if (man.GetLink() != player)
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                Exec("gpcampman moveInCargo gpcamphmmwv");
            }
        }
        Exec(orders);
    }
    // our assets in the area
    s_assets.clear();
    s_supply = SupplyConvoy();
    const Unit* team = s_state.FindUnit(s_mission.targetUnitId);
    HqSlots slots;
    for (const Asset& a : OurAssets(s_state))
    {
        if (Distance(a.pos, s_mission.centre) > s_mission.boundary)
        {
            continue;
        }
        if (a.field && a.kind == AssetKind::CommandPost)
        {
            BuildHqCamp(a.pos, s_night, &slots);
        }
        // (in its place in the camp; the helicopter with no pad, clear of it)
        const auto slot = a.field ? slots.find(a.kind) : slots.end();
        const Pos p = slot != slots.end() ? slot->second.at
                      : a.field && a.kind == AssetKind::Helicopter
                          ? Nearest(a.pos, 120, [](Pos q) { return StandingGround(q) && ClearOfObjects(q, 9); })
                          : Nearest(a.pos, 40, StandingGround);
        AssetObject o;
        o.id = a.id;
        o.kind = a.kind;
        o.at = p;
        if (a.kind == AssetKind::Convoy)
        {
            // (only theirs: the road where they would lay their charges)
            if (!team || team->guards != a.id)
            {
                continue;
            }
            const Site* from = s_state.FindSite(a.from);
            const Site* to = s_state.FindSite(a.siteId);
            if (!from || !to)
            {
                continue;
            }
            const Pos road = Nearest(a.pos, 300, [](Pos q) { return NearRoad(q, 8); });
            o.at = NearRoad(road, 8) ? road : a.pos;
            s_supply = SupplyConvoy();
            s_supply.on = true;
            s_supply.from = Nearest(from->pos, 100, [](Pos q) { return NearRoad(q, 8); });
            s_supply.to = to->pos;
            s_supply.charge = o.at;
            s_supply.fromName = from->name;
            s_supply.toName = to->name;
            s_supply.startAt = s_clock + (getenv("GP_TEST_CONVOYSOON") ? 20 : 300); // (automated tests: soon)
            s_assets.push_back(o);
            continue;
        }
        if (a.kind == AssetKind::Officer)
        {
            if (AIGroup* group = NewGroup(TWest, p))
            {
                ::CreateUnit(group, "OfficerW", ToVector(p), "", 0.6f, RankMajor);
                if (AIUnit* unit = group->Leader())
                {
                    o.object = unit->GetPerson();
                }
                Waypoints(group, "gpcampgroup setBehaviour \"SAFE\"; {_x stop true} forEach units gpcampgroup");
            }
        }
        else
        {
            o.object = SpawnAsset(AssetClass(a.kind), p, slot != slots.end() ? slot->second.facing : 37.f * int(a.kind));
        }
        if (o.object)
        {
            s_assets.push_back(o);
        }
    }
    // the saboteurs, by their drop in the woods
    // (on dry land, in the woods if there are any near)
    s_sabLz = WoodsNear(Nearest(team ? team->pos : s_mission.objective, 800, StandingGround), 400);
    s_sabTarget = -1;
    for (size_t k = 0; k < s_assets.size(); k++)
    {
        if (team && s_assets[k].id == team->guards)
        {
            s_sabTarget = int(k);
        }
    }
    for (size_t k = 0; k < s_assets.size() && s_sabTarget < 0; k++)
    {
        s_sabTarget = int(k); // (theirs out of the area: the nearest of ours instead)
    }
    s_crew.clear();
    s_crewState.clear();
    AIGroup* group = NewGroup(TEast, s_sabLz);
    const int men = team ? std::max(1, team->strength) : SpetsnazMen;
    if (group)
    {
        for (int i = 0; i < men; i++)
        {
            const Pos p = Nearest({s_sabLz.x + 2.5f * i, s_sabLz.z}, 20, StandingGround);
            ::CreateUnit(group, i == men - 1 ? "SoldierESniper" : "SoldierESaboteurPipe", ToVector(p), "", 0.85f,
                         i == 0 ? RankLieutnant : RankSergeant);
        }
        ApplySquadWeaponLooks(group); // (the Spetsnaz' own AKMs and AKS-74Us, not the stock kit)
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = group->UnitWithID(id))
            {
                s_crew.push_back(OLink<EntityAI>(unit->GetPerson()));
                s_crewState.push_back(CrewState::Free);
            }
        }
        // (their own plan: no going off to look into what they half see, nor
        // the contact drill; when we are on to them, they fight: UpdateSaboteurs)
        group->UnderFireState().noDrill = true;
        // (quick while far off, by the woods; stealthy once near)
        Waypoints(group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setCombatMode \"GREEN\"; "
                         "gpcampgroup setSpeedMode \"NORMAL\"");
    }
    const Pos target = s_sabTarget >= 0 ? s_assets[s_sabTarget].at : s_mission.objective;
    s_sabStaging = WoodsNear(Towards(target, s_sabLz, 150), 80);
    // (a convoy's road: they lie up 180 m off it, to blow it as it comes)
    s_sabHide = s_supply.on ? WoodsNear(Towards(target, s_sabLz, 180), 100)
                            : WoodsNear(Towards(target, s_sabLz, std::min(600.f, Distance(target, s_sabLz))), 200);
    if (s_supply.on)
    {
        const DateTime when = ClockAt(s_state, s_mission.start + 5);
        char at[8];
        snprintf(at, sizeof at, "%02d:%02d", when.hour, when.minute);
        Hint("Papa Bear: a supply convoy leaves " + s_supply.fromName + " for " + s_supply.toName + " at " + at + ".");
        HqSays("gp_hqconvoysoon");
    }
    s_sabPhase = SabPhase::Approach;
    s_sabSince = s_clock;
    s_sabLastSeen = -1000;
    s_nextSabCall = 0;
    s_sabNextUpdate = s_clock + 120;
    s_sabFighting = false;
    s_sabAssetLost = false;
    s_sabNextOrder = s_clock + 20;
    s_sabProne = false;
    s_nextSighting = s_clock + 90;
    SabMoveTo(s_sabStaging);
    LOG_INFO(Mission, "Campaign: saboteurs: {} of them {:.0f} m from {} ({} of our assets in the area)", s_crew.size(),
             Distance(s_sabLz, target), s_sabTarget >= 0 ? AssetName(s_assets[s_sabTarget].kind) : "nothing",
             s_assets.size());
}

// The supply convoy each second: out at its hour; stopped when the charges
// on its road are found (one of ours near them, or the saboteurs seen by the
// road); the charges cleared by a man of ours on them; blown up if it comes
// on them first (the mission failed); through if it gets to its site.
// True when the mission is over.
bool UpdateSupplyConvoy(Pos at, const std::vector<EntityAI*>& saboteurs)
{
    SupplyConvoy& c = s_supply;
    if (!c.started && s_clock >= c.startAt)
    {
        c.started = true;
        AIGroup* group = NewGroup(TWest, c.from);
        c.group = group;
        const float dir = std::atan2(c.to.x - c.from.x, c.to.z - c.from.z) * 57.29578f;
        const char* const classes[] = {"HMMWV", "Truck5tOpen", "Truck5tOpen"};
        for (int k = 0; k < 3 && group; k++)
        {
            const Pos p = Nearest(Towards(c.from, c.to, -25.f * k), 40, StandingGround);
            Entity* veh = SpawnAsset(classes[k], p, dir);
            EntityAI* ai = dyn_cast<EntityAI>(veh);
            if (!ai)
            {
                continue;
            }
            c.vehicles.push_back(OLink<EntityAI>(ai));
            ::CreateUnit(group, "SoldierWB", ToVector(p), "", 0.5f, k == 0 ? RankSergeant : RankPrivate);
            GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(veh)));
            Waypoints(group, "((units gpcampgroup) select " + std::to_string(k) + ") moveInDriver gpcampveh");
        }
        Waypoints(group, "gpcampgroup setBehaviour \"SAFE\"; gpcampgroup setSpeedMode \"NORMAL\"; gpcampwp = "
                         "gpcampgroup addWaypoint [" + ScriptPos(c.to) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
        Hint("Papa Bear: the supply convoy is leaving " + c.fromName + " for " + c.toName + ".");
        HqSays("gp_hqconvoyleaving");
        LOG_INFO(Mission, "Campaign: the supply convoy sets out, {} vehicles, {:.0f} m to go", c.vehicles.size(),
                 Distance(c.from, c.to));
    }
    if (!c.started || c.through)
    {
        return false;
    }
    // driven on, each driver his own order (the group's are ignored): the
    // lead to its site, the others after the one ahead
    static float nextDrive = 0;
    if (!c.stopped && s_clock >= nextDrive)
    {
        nextDrive = s_clock + 8;
        for (size_t k = 0; k < c.vehicles.size(); k++)
        {
            const EntityAI* ahead = k > 0 ? c.vehicles[k - 1].GetLink() : nullptr;
            if (!c.vehicles[k] || (k > 0 && !ahead))
            {
                continue;
            }
            const Pos to = k == 0 ? c.to : ToPos(ahead->Position());
            GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(c.vehicles[k].GetLink())));
            Exec("(driver gpcampveh) doMove " + ScriptPos(to));
        }
    }
    static float nextLog = 0;
    if (s_clock >= nextLog && !c.vehicles.empty() && c.vehicles.front())
    {
        nextLog = s_clock + 30;
        const EntityAI* lead = c.vehicles.front();
        GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(c.vehicles.front().GetLink())));
        LOG_INFO(Mission, "Campaign: the convoy {:.0f} m from the charges, {:.0f} m from {} (speed {:.0f}, driver {})",
                 Distance(ToPos(lead->Position()), c.charge), Distance(ToPos(lead->Position()), c.to), c.toName,
                 EvalFloat("speed gpcampveh"), EvalBool("isNull driver gpcampveh") ? "none" : "in");
    }
    // found: one of ours near the charges, or the saboteurs seen by the road
    // (automated tests: GP_TEST_FINDCHARGES puts the player by them once planted)
    static bool brought = false;
    if (getenv("GP_TEST_FINDCHARGES") && c.planted && !brought)
    {
        brought = true;
        Exec("player setPos " + ScriptPos(Towards(c.charge, s_sabLz, -25)));
    }
    if (c.planted && !c.stopped && !c.cleared)
    {
        bool found = false;
        auto near = [&](const OLink<EntityAI>& man) { found = found || (Alive(man) && Distance(ToPos(man->Position()), c.charge) < 40); };
        std::for_each(s_team.begin(), s_team.end(), near);
        found = found || (s_sabFighting && std::any_of(saboteurs.begin(), saboteurs.end(), [&](const EntityAI* s)
                                                        { return Distance(ToPos(s->Position()), c.charge) < 250; }));
        if (found)
        {
            c.stopped = true;
            Waypoints(c.group, "{doStop _x} forEach units gpcampgroup");
            // (the stock "stop" is Guardian One's, who the player never is)
            Says(GWorld->PlayerOn(), "gp_convoyhalt");
            Hint("Charges on the road at " + GridText(c.charge) + ": the convoy is stopped. Clear them (go to them) "
                 "and deal with the saboteurs.");
            LOG_INFO(Mission, "Campaign: the charges are found, the convoy stops");
        }
    }
    if (c.planted && !c.cleared && Distance(at, c.charge) < 4)
    {
        c.cleared = true;
        Hint("Charges cleared from the road.");
        Says(GWorld->PlayerOn(), "gp_roadclear");
        if (c.stopped)
        {
            c.stopped = false;
            // (driven on again: UpdateSupplyConvoy's orders)
        }
        LOG_INFO(Mission, "Campaign: the charges are cleared");
    }
    // on the charges: blown
    for (const auto& v : c.vehicles)
    {
        // (command-detonated from where they lie up as it passes)
        if (c.planted && !c.cleared && !c.stopped && v && Distance(ToPos(v->Position()), c.charge) < 60)
        {
            FireRound(ToPos(v->Position()), Round::HE, false);
            for (const auto& w : c.vehicles)
            {
                if (w && Distance(ToPos(w->Position()), ToPos(v->Position())) < 40)
                {
                    GWorld->GetGameState()->VarSet("gpcampveh", GameValueExt(static_cast<Object*>(w.GetLink())));
                    Exec("gpcampveh setDammage 1");
                }
            }
            s_sabAssetLost = true;
            Hint("The convoy has been blown up on the road. Mission failed.");
            HqSays("gp_hqconvoylost");
            LOG_INFO(Mission, "Campaign: the saboteurs blew up the convoy");
            s_canRestart = false;
            Finish(false);
            return true;
        }
    }
    // through
    if (!c.vehicles.empty() && c.vehicles.front() && Distance(ToPos(c.vehicles.front()->Position()), c.to) < 80)
    {
        c.through = true;
        Hint("The supply convoy got through to " + c.toName + ".");
        HqSays("gp_hqconvoythrough");
        LOG_INFO(Mission, "Campaign: the convoy got through");
    }
    return false;
}

// The saboteurs each second: on through their phases unless we are on to
// them (then they fight, and once unseen a minute break contact and go on);
// the asset blown once they are clear; our side's sightings on the radio;
// a man pinned, alone and wounded giving up. Done when none is left free.
void UpdateSaboteurs(Pos at)
{
    std::vector<EntityAI*> free;
    for (size_t i = 0; i < s_crew.size(); i++)
    {
        if (Alive(s_crew[i]) && s_crewState[i] == CrewState::Free)
        {
            free.push_back(s_crew[i]);
        }
    }
    AssetObject* target = s_sabTarget >= 0 && s_sabTarget < int(s_assets.size()) ? &s_assets[s_sabTarget] : nullptr;
    if (s_supply.on && UpdateSupplyConvoy(at, free))
    {
        return;
    }
    // the asset gone (blown, or shot up): the mission is failed
    if (target && target->object && target->object->GetTotalDammage() >= 1)
    {
        s_sabAssetLost = true;
        std::string what = AssetName(target->kind);
        what[0] = char(std::toupper(what[0]));
        Hint(what + " has been destroyed. Mission failed.");
        HqSays("gp_hqassetlost");
        LOG_INFO(Mission, "Campaign: saboteurs: {} destroyed", AssetName(target->kind));
        s_canRestart = false;
        Finish(false);
        return;
    }
    // seen by any of ours: on the radio (a rough grid), and they fight
    const EntityAI* seen = nullptr;
    for (AIGroup* g : SideGroups(true))
    {
        for (EntityAI* man : free)
        {
            seen = !seen && IdentifiedBy(g, man) ? man : seen;
        }
    }
    if (seen)
    {
        s_sabLastSeen = s_clock;
        if (s_clock >= s_nextSabCall)
        {
            s_nextSabCall = s_clock + 60;
            const Pos p = ToPos(seen->Position());
            const Pos rough{p.x + float(GRandGen.RandomValue() - 0.5f) * 300, p.z + float(GRandGen.RandomValue() - 0.5f) * 300};
            Hint("Papa Bear: saboteurs seen near " + GridText(rough) + ".");
            HqSays("gp_hqsaboteurs");
            LOG_INFO(Mission, "Campaign: saboteurs seen at {} ({:.0f} m off)", GridText(rough), Distance(rough, p));
        }
        if (!s_sabFighting)
        {
            s_sabFighting = true;
            SabOrder("gpcampgroup setCombatMode \"RED\"; gpcampgroup setBehaviour \"COMBAT\"");
        }
    }
    else if (s_sabFighting && s_clock - s_sabLastSeen > 60)
    {
        // unseen a minute: contact broken, on with it
        s_sabFighting = false;
        SabOrder("gpcampgroup setCombatMode \"GREEN\"; gpcampgroup setBehaviour \"AWARE\"");
        SabMoveTo(s_sabPhase == SabPhase::Withdraw ? s_sabHide : s_sabPhase == SabPhase::Approach ? s_sabStaging
                                                                                                   : target ? target->at : s_sabStaging);
        LOG_INFO(Mission, "Campaign: saboteurs broke contact");
    }
    // our helicopter's reports, every few minutes while it is up: where they
    // may be (a 6-figure grid, a few hundred metres off unless it saw them in
    // the open lately) and what of ours they could be going for (the owner 12-10)
    if (s_clock >= s_sabNextUpdate && !free.empty())
    {
        s_sabNextUpdate = s_clock + SabUpdateEvery;
        bool up = false;
        for (const Aircraft& air : s_aircraft)
        {
            up = up || (air.spotter && !air.lost && air.heli);
        }
        if (up)
        {
            Pos p{0, 0};
            for (EntityAI* man : free)
            {
                const Pos q = ToPos(man->Position());
                p = Pos{p.x + q.x / free.size(), p.z + q.z / free.size()};
            }
            const float slack = s_clock - s_sabLastSeen < 180 ? SabUpdateSeenSlack : SabUpdateSlack;
            const float a = float(GRandGen.RandomValue()) * 6.2831853f, r = slack * float(GRandGen.RandomValue());
            const Pos rough{p.x + r * std::sin(a), p.z + r * std::cos(a)};
            // the two of ours nearest that grid
            std::vector<std::pair<float, const AssetObject*>> near;
            for (const AssetObject& o : s_assets)
            {
                if (!o.object || o.object->GetTotalDammage() < 1)
                {
                    near.push_back({Distance(o.at, rough), &o});
                }
            }
            std::sort(near.begin(), near.end(), [](const auto& x, const auto& y) { return x.first < y.first; });
            std::string targets;
            for (size_t k = 0; k < near.size() && k < 2; k++)
            {
                targets += (k ? " or " : "") + std::string(AssetName(near[k].second->kind)) + " at " + GridText(near[k].second->at);
            }
            if (s_supply.on && !s_supply.started)
            {
                targets += (targets.empty() ? "" : ", or ") + std::string("the supply convoy's road");
            }
            Hint("Papa Bear (helicopter): saboteurs suspected near grid " + GridText(rough) + "." +
                 (targets.empty() ? std::string() : " They may be going for " + targets + "."));
            HqSays("gp_hqsuspected");
            LOG_INFO(Mission, "Campaign: saboteurs: the helicopter's report {} ({:.0f} m off)", GridText(rough), Distance(rough, p));
        }
    }
    // our helicopter's search: one in the open within 600 m of it
    if (s_clock >= s_nextSighting)
    {
        s_nextSighting = s_clock + 90;
        for (const Aircraft& air : s_aircraft)
        {
            for (EntityAI* man : free)
            {
                const Pos p = ToPos(man->Position());
                if (air.spotter && !air.lost && air.heli && Distance(ToPos(air.heli->Position()), p) < 600 && !Woods(p))
                {
                    const Pos rough{p.x + float(GRandGen.RandomValue() - 0.5f) * 200, p.z + float(GRandGen.RandomValue() - 0.5f) * 200};
                    Hint("Overhead: movement near " + GridText(rough) + ".");
                    LOG_INFO(Mission, "Campaign: saboteurs: sighting at {}", GridText(rough));
                    break;
                }
            }
        }
    }
    // the plan, while unseen
    const Pos lead = free.empty() ? s_sabLz : ToPos(free.front()->Position());
    if (target && !free.empty() && !s_sabFighting && s_clock >= s_sabNextOrder)
    {
        // their move given again every 20 s (the AI stalls), and where they are
        const Pos to = s_sabPhase == SabPhase::Approach ? s_sabStaging
                       : s_sabPhase == SabPhase::Crawl    ? target->at
                       : s_sabPhase == SabPhase::Withdraw ? s_sabHide
                                                          : lead;
        if (s_sabPhase == SabPhase::Approach || s_sabPhase == SabPhase::Withdraw ||
            (s_sabPhase == SabPhase::Crawl && target->kind != AssetKind::Officer))
        {
            SabMoveTo(to);
        }
        LOG_INFO(Mission, "Campaign: saboteurs: phase {}, {:.0f} m to go, {:.0f} m from {}", int(s_sabPhase),
                 Distance(lead, to), Distance(lead, target->at), AssetName(target->kind));
        s_sabNextOrder = s_clock + 20;
    }
    if (target && !free.empty() && !s_sabFighting)
    {
        const bool officer = target->kind == AssetKind::Officer;
        switch (s_sabPhase)
        {
            case SabPhase::Approach:
                if (s_clock >= s_sabSince && Distance(lead, s_sabStaging) < 400)
                {
                    s_sabSince = 1e9f; // (once)
                    // (slow and crouched: in STEALTH they would stop)
                    SabOrder("gpcampgroup setSpeedMode \"LIMITED\"; {_x setUnitPos \"MIDDLE\"} forEach units gpcampgroup");
                }
                // (there, or as close to it anyway)
                if (Distance(lead, s_sabStaging) < 40 || Distance(lead, target->at) < 120)
                {
                    s_sabPhase = SabPhase::Crawl;
                    s_sabSince = s_clock;
                    if (officer)
                    {
                        // the sniper's shot from the woods
                        GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(free.back())));
                        GWorld->GetGameState()->VarSet("gpcamptgt", GameValueExt(static_cast<Object*>(target->object.GetLink())));
                        Exec("gpcampman setUnitPos \"DOWN\"; gpcampman doTarget gpcamptgt; gpcampman doFire gpcamptgt");
                    }
                    else
                    {
                        // crouched in, prone the last 40 m
                        SabOrder("{_x setUnitPos \"MIDDLE\"} forEach units gpcampgroup");
                        SabMoveTo(target->at);
                    }
                    LOG_INFO(Mission, "Campaign: saboteurs at their staging point, {}", officer ? "the sniper on the officer" : "crawling in");
                }
                break;
            case SabPhase::Crawl:
            {
                float nearest = 1e9f;
                for (EntityAI* man : free)
                {
                    nearest = std::min(nearest, Distance(ToPos(man->Position()), target->at));
                }
                if (officer && s_clock - s_sabSince > 30)
                {
                    // (the shot again, every half minute)
                    s_sabSince = s_clock;
                    Exec("gpcampman doFire gpcamptgt");
                }
                else if (!officer && nearest < 40 && !s_sabProne)
                {
                    s_sabProne = true;
                    SabOrder("{_x setUnitPos \"DOWN\"} forEach units gpcampgroup");
                }
                if (!officer && nearest < 12)
                {
                    s_sabPhase = SabPhase::Plant;
                    s_sabSince = s_clock;
                    SabOrder("{doStop _x} forEach units gpcampgroup");
                    LOG_INFO(Mission, "Campaign: saboteurs planting their charges");
                }
                break;
            }
            case SabPhase::Plant:
                if (s_clock - s_sabSince > 20)
                {
                    s_supply.planted = s_supply.planted || target->kind == AssetKind::Convoy;
                    s_sabPhase = SabPhase::Withdraw;
                    s_sabSince = s_clock;
                    SabOrder("{_x setUnitPos \"AUTO\"} forEach units gpcampgroup; gpcampgroup setSpeedMode \"FULL\"");
                    SabMoveTo(s_sabHide);
                    LOG_INFO(Mission, "Campaign: saboteurs' charges planted, withdrawing");
                }
                break;
            case SabPhase::Withdraw:
                if (target->kind == AssetKind::Convoy)
                {
                    break; // (lying up: the convoy sets them off, UpdateSupplyConvoy)
                }
                if (Distance(lead, target->at) > 300 || s_clock - s_sabSince > 150)
                {
                    // blown from the woods
                    s_sabPhase = SabPhase::Done;
                    FireRound(target->at, Round::HE, false);
                    GWorld->GetGameState()->VarSet("gpcamptgt", GameValueExt(static_cast<Object*>(target->object.GetLink())));
                    Exec("gpcamptgt setDammage 1");
                    LOG_INFO(Mission, "Campaign: saboteurs blew {}", AssetName(target->kind));
                }
                break;
            default:
                break;
        }
    }
    // giving up: pinned, none of theirs near, and hurt
    for (size_t i = 0; i < s_crew.size(); i++)
    {
        EntityAI* man = s_crew[i];
        if (!Alive(man))
        {
            continue;
        }
        const Pos p = ToPos(man->Position());
        if (s_crewState[i] == CrewState::Free && UnderFire::SuppressionOf(man) >= UnderFire::PinnedSuppression &&
            man->GetTotalDammage() > 0.3f)
        {
            bool help = false;
            for (EntityAI* other : free)
            {
                help = help || (other != man && Distance(ToPos(other->Position()), p) < 150);
            }
            if (!help)
            {
                s_crewState[i] = CrewState::GaveUp;
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man)));
                // (hands up, held: FXStandSur, looped in CfgMovesGR, the owner 12-08)
                Exec("gpcampman setCaptive true; removeAllWeapons gpcampman; gpcampman stop true; gpcampman setUnitPos \"UP\"; "
                     "gpcampman switchMove \"FXStandSur\"");
                Hint("One of the saboteurs gives up.");
                Says(TeamVoice(), "gp_surrender", "", true);
                LOG_INFO(Mission, "Campaign: saboteurs: one gives up");
            }
        }
        if (s_crewState[i] == CrewState::GaveUp && Distance(p, at) < 10)
        {
            s_crewState[i] = CrewState::Taken;
            Hint("Prisoner taken.");
            const bool told = Says(GWorld->PlayerOn(), "gp_prisoner");
            HqSays("gp_hqprisoner", told ? "GP_HqUnderstood" : "");
        }
    }
    if (CrewCount(CrewState::Free) + CrewCount(CrewState::GaveUp) == 0)
    {
        RadioHq("GP_HqGreatWork");
        Finish(true);
    }
}

// --- the offensive: its objectives in turn, the enemy's reserve --------------

int EnemyAlive()
{
    int n = 0;
    for (const Spawned& s : s_spawned)
    {
        n += s.unitId >= 0 ? CountAlive(s.soldiers) : 0;
    }
    return n;
}

// Our force on the ground: the team and the fire teams.
int ForceAlive()
{
    int n = CountAlive(s_team);
    for (const Squad& squad : s_squads)
    {
        n += CountAlive(squad.soldiers);
    }
    return n;
}

// An objective of the offensive cleared, and another after it: its garrison
// out, the fire teams flanking it from the one just taken.
void AdvanceStage()
{
    const Site* taken = s_state.FindSite(s_mission.siteId);
    const Pos from = s_mission.objective;
    ObjectiveStatus(s_stage, "DONE");
    s_stagesTaken++;
    s_stage++;
    const int id = s_mission.stages[s_stage];
    const Site* next = s_state.FindSite(id);
    s_mission.siteId = id;
    s_mission.targetUnitId = s_stage < int(s_mission.stageUnits.size()) ? s_mission.stageUnits[s_stage] : -1;
    s_mission.objective = next ? next->pos : from;
    s_stageSince = s_clock;
    s_nearObjectiveSince = -1;
    s_lastDefendersShown = false;
    s_assaulting = false;
    s_radioOffered = false;
    Exec("gpcampgo = false; 1 setRadioMsg \"NULL\"; if (gpcampact >= 0) then {player removeAction gpcampact}; "
         "gpcampact = -1");
    // its garrison, facing the way we come (from the one taken)
    {
        const Pos insertion = s_mission.insertion;
        s_mission.insertion = from;
        s_seats.clear();
        int budget = std::max(8, MaxPhysicalEnemy - EnemyAlive());
        SpawnObjectiveGarrison(budget, s_night);
        s_mission.insertion = insertion;
    }
    // the fire teams flank it (an SFC's ordered ones go on under his orders)
    std::vector<Pos> spots;
    int side = 0;
    for (Squad& squad : s_squads)
    {
        if (squad.phase == SquadPhase::Aboard || CountAlive(squad.soldiers) == 0)
        {
            continue;
        }
        const Flank flank = FlankPosition(s_mission.objective, from, -side, spots);
        side = side == 0 ? flank.side : side;
        spots.push_back(flank.at);
        squad.position = squad.vehicleKind >= 0 ? Nearest(flank.at, 150, VehicleGround) : flank.at;
        squad.woods = flank.woods;
        squad.clearing = squad.holding = squad.flanking = squad.wasRetreating = squad.pastGate = false;
        squad.reengaged = 0;
        squad.smokes = 0;
        squad.nextOrder = 0;
        // (its route and the place he gave it were for the first objective; its part goes on)
        squad.go = squad.hasFirePoint = squad.suppressing = false;
        squad.hunting = -1;
        squad.plan.route.clear();
        squad.plan.watch = -1;
        squad.routeNext = 0;
        MoveMarker("gpc_post" + std::to_string(squad.index), squad.position, squad.name + ": position");
        if (!squad.ordered)
        {
            squad.phase = SquadPhase::Flanking;
            SquadOrder(squad, "{_x setUnitPos \"AUTO\"} forEach units gpcampgroup; gpcampgroup setBehaviour \"AWARE\"");
        }
    }
    const std::string name = next ? next->name : "the next objective";
    const bool last = s_stage + 1 == int(s_mission.stages.size());
    Exec("deleteMarker \"gpc_stage" + std::to_string(s_stage) + "\"");
    MoveMarker("gpc_objective", s_mission.objective,
               "Objective " + std::to_string(s_stage + 1) + ": take " + name + (last ? " (strategic)" : ""));
    Hint((taken ? taken->name : std::string("The objective")) + " is ours. Objective " + std::to_string(s_stage + 1) +
         ": " + name + ", " + std::to_string(int(Distance(from, s_mission.objective))) + " m on" +
         (last ? " (the strategic objective)" : "") + ". The fire teams flank it.");
    const bool told = Says(GWorld->PlayerOn(), "gp_objectivetaken", "GP_FirstObjective");
    HqSays("gp_hqnextobjective", told ? PickLine({"GP_HqGreatWork", "GP_HqUnderstood"}) : "GP_HqGreatWork");
    LOG_INFO(Mission, "Campaign: offensive objective {} taken, on to {} ({} of {})", taken ? taken->name : "?", name,
             s_stage + 1, s_mission.stages.size());
}

// The enemy's reserve on its way to objective `stage`: half of it (the
// rest later), by truck when he has trucks (dropped 350 m out), else on foot
// from 800 m out.
void SendReserve(int stage)
{
    const Unit* reserve = s_state.FindUnit(s_mission.reserveUnitId);
    const Site* site = stage < int(s_mission.stages.size()) ? s_state.FindSite(s_mission.stages[stage]) : nullptr;
    if (!reserve || !site || s_reserveLeft <= 0)
    {
        return;
    }
    const int n = std::min({s_reserveSent == 0 ? (s_reserveLeft + 1) / 2 : s_reserveLeft, MaxGroupSize,
                            std::max(0, MaxPhysicalEnemy + 8 - EnemyAlive())});
    if (n <= 0)
    {
        return;
    }
    s_reserveLeft -= n;
    s_reserveSent++;
    const Pos to = site->pos;
    const bool truck = s_adapt.armour >= 1;
    const Pos at = Nearest(truck ? Towards(to, reserve->pos, std::min(2500.f, Distance(to, reserve->pos)))
                                 : Towards(to, reserve->pos, 800),
                           150, StandingGround);
    Spawned group = SpawnGroup(TEast, reserve->id, n, at, 10, 0.5f);
    group.atObjective = true;
    Waypoints(group.group, "gpcampgroup setBehaviour \"AWARE\"; gpcampgroup setSpeedMode \"FULL\"; gpcampgroup "
                           "setCombatMode \"RED\"");
    Walk(group, {Nearest(Away(to, at, -60), 40, StandingGround)});
    s_walkers.back().reinforcing = true;
    if (truck)
    {
        AIGroup* crew = nullptr;
        if (EntityAI* veh = SpawnEnemyVehicle("Ural", Away(at, to, 20), to, crew, 1))
        {
            for (const auto& man : group.soldiers)
            {
                GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                Exec("gpcampman moveInCargo gpcampeveh");
            }
            const Pos drop = Nearest(Towards(to, at, 350), 80, StandingGround);
            Waypoints(crew, "gpcampgroup setBehaviour \"CARELESS\"; gpcampgroup setCombatMode \"BLUE\"; gpcampwp = "
                            "gpcampgroup addWaypoint [" +
                                ScriptPos(drop) + ", 0]; gpcampwp setWaypointType \"MOVE\"");
            s_enemyRides.push_back({OLink<EntityAI>(veh), OLink<AIGroup>(crew), group.soldiers, drop});
        }
    }
    LOG_INFO(Mission, "Campaign: the enemy's reserve sends {} to {} ({}, {:.0f} m out)", n, site->name,
             truck ? "by truck" : "on foot", Distance(at, to));
    s_spawned.push_back(std::move(group));
    if (s_reserveSent == 1)
    {
        Hint("Papa Bear: enemy reinforcements moving up towards " + site->name + ".");
        HqSays("gp_hqreserve", "GP_HqHurry");
    }
}

// Each second of an offensive: half the force down, it stops and holds what
// it has; and the enemy's reserve, held till we are slow at an objective
// (then half of it to the next, or to this one if it is the last), very slow
// (the rest to this one), coming after OffensiveReserveDay (Night).
void UpdateOffensive()
{
    if (!IsOffensive(s_mission) || !s_onGround)
    {
        return;
    }
    if (s_forceStart > 0 && ForceAlive() < s_forceStart * (1 - OffensiveCasualties))
    {
        const Site* held = s_stagesTaken > 0 ? s_state.FindSite(s_mission.stages[s_stagesTaken - 1]) : nullptr;
        Hint(held ? "Too many casualties: the offensive stops. Hold " + held->name + "."
                  : std::string("Too many casualties: the offensive is called off."));
        held ? HqSays("gp_hqholdhere", "GP_HqHold") : HqSays("gp_hqcalledoff");
        LOG_INFO(Mission, "Campaign: offensive stopped, {} of {} men left, {} objectives taken", ForceAlive(),
                 s_forceStart, s_stagesTaken);
        if (held)
        {
            s_mission.objective = held->pos; // (the outro over what is held)
        }
        Finish(held != nullptr);
        return;
    }
    // (automated tests: GP_TEST_CLEAR clears the objective 30 s in, the
    // player put on it; GP_TEST_RESERVE has us slow at once)
    if (getenv("GP_TEST_CLEAR") && s_clock - s_stageSince > 30)
    {
        for (const Spawned& s : s_spawned)
        {
            for (const auto& man : s.soldiers)
            {
                if (s.atObjective && Alive(man) && Distance(ToPos(man->Position()), s_mission.objective) < 300)
                {
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                    Exec("gpcampman setDammage 1");
                }
            }
        }
        Exec("player setPos " + ScriptPos(Nearest(s_mission.objective, 80, StandingGround)));
    }
    if (getenv("GP_TEST_RESERVE") && s_reserveSent == 0 && s_reserveOrder < 0)
    {
        s_stageSince = s_clock - OffensiveSlow - 1;
    }
    const float at = s_clock - s_stageSince;
    const int n = int(s_mission.stages.size());
    if (s_reserveOrder < 0 && s_reserveSent == 0 && at > OffensiveSlow)
    {
        s_reserveOrder = std::min(s_stage + 1, n - 1);
        s_reserveDue = s_clock + (s_night ? OffensiveReserveNight : OffensiveReserveDay);
        LOG_INFO(Mission, "Campaign: slow at objective {}: the enemy's reserve to objective {}", s_stage + 1,
                 s_reserveOrder + 1);
    }
    else if (s_reserveOrder < 0 && s_reserveSent == 1 && s_reserveLeft > 0 && at > OffensiveVerySlow)
    {
        s_reserveOrder = s_stage;
        s_reserveDue = s_clock + (s_night ? OffensiveReserveNight : OffensiveReserveDay);
        LOG_INFO(Mission, "Campaign: very slow at objective {}: the rest of the reserve to it", s_stage + 1);
    }
    if (s_reserveOrder >= 0 && s_clock >= s_reserveDue)
    {
        SendReserve(std::max(s_reserveOrder, s_stage)); // (an objective taken meanwhile: the one we are at)
        s_reserveOrder = -1;
    }
}

// His radar BRM-1K each second (the owner 12-08): its lights kept out; its guards
// (or crew) seeing the team (on a recon it moves once we are gone); a long
// fight there (90 s of it): his groups within 1.5 km close in on where the
// team was last seen, and once he calls in a helicopter (if he has one) and
// a BMP to search; its logs taken by a man of ours at it (a recon); taken
// intact once its guards and crew are gone (an assault, a raid).
void UpdateRadar()
{
    EntityAI* brm = s_radar;
    if (s_mission.radarId < 0 || !brm)
    {
        return;
    }
    const bool destroyed = brm->IsDammageDestroyed();
    if (!destroyed)
    {
        brm->SetPilotLight(false);
    }
    std::vector<AIGroup*> watchers;
    int guards = 0;
    for (const Spawned& s : s_spawned)
    {
        if (s.unitId < RadarGuards)
        {
            continue;
        }
        watchers.push_back(s.group);
        for (const auto& man : s.soldiers)
        {
            guards += Alive(man) && Distance(ToPos(man->Position()), s_radarAt) < 400;
        }
    }
    int crew = 0;
    if (AIGroup* g = s_radarCrew)
    {
        watchers.push_back(g);
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            AIUnit* unit = g->UnitWithID(id);
            crew += unit && unit->GetPerson() && Alive(unit->GetPerson());
        }
    }
    bool seen = false;
    for (AIGroup* g : watchers)
    {
        for (const auto& man : s_team)
        {
            if (!seen && g && Alive(man) && IdentifiedBy(g, man))
            {
                seen = true;
                s_radarLastKnown = ToPos(man->Position());
            }
        }
    }
    if (seen)
    {
        if (!s_radarSpotted && s_mission.type == MissionType::Recon)
        {
            Hint("The radar's guards have seen you: the BRM-1K will move once you are gone.");
            HqSays("gp_hqradarseen");
        }
        s_radarSpotted = true;
        s_radarLastSeen = s_clock;
        s_radarFightSince = s_radarFightSince < 0 ? s_clock : s_radarFightSince;
    }
    else if (s_clock - s_radarLastSeen > 60)
    {
        s_radarFightSince = -1;
    }
    // a long fight: they close in, and he calls for help
    if (s_radarFightSince >= 0 && s_clock - s_radarFightSince > 90 && s_clock >= s_radarNextConverge)
    {
        s_radarNextConverge = s_clock + 45;
        int closing = 0;
        for (Spawned& s : s_spawned)
        {
            AIUnit* leader = s.group ? s.group->Leader() : nullptr;
            if (s.unitId < 0 || s.atObjective || !leader || !leader->GetPerson() || CountAlive(s.soldiers) == 0 ||
                Distance(ToPos(leader->Position()), s_radarLastKnown) > 1500)
            {
                continue;
            }
            for (Walker& w : s_walkers)
            {
                w.stopped = w.stopped || w.group == s.group;
            }
            Walk(s, {s_radarLastKnown});
            s_walkers.back().reinforcing = true;
            Waypoints(s.group, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"; "
                               "gpcampgroup setSpeedMode \"FULL\"");
            closing++;
        }
        if (!s_radarCalled)
        {
            s_radarCalled = true;
            const Site* his = NearestOwnedSite(s_radarLastKnown, Side::East);
            const Pos from = his ? his->pos : s_radarAt;
            if (s_state.eastAir > 0)
            {
                SpawnAircraft(false, Towards(s_radarLastKnown, from, 3000), s_radarLastKnown, false);
            }
            AIGroup* bmpCrew = nullptr;
            const Pos start = Nearest(Towards(s_radarLastKnown, from, 1500), 200, [](Pos q) { return NearRoad(q, 10); });
            if (SpawnEnemyVehicle("BMP", start, s_radarLastKnown, bmpCrew, 3) && bmpCrew)
            {
                Waypoints(bmpCrew, "gpcampgroup setBehaviour \"COMBAT\"; gpcampgroup setCombatMode \"RED\"; gpcampwp = "
                                   "gpcampgroup addWaypoint [" +
                                       ScriptPos(s_radarLastKnown) + ", 100]; gpcampwp setWaypointType \"SAD\"");
            }
            Hint(std::string("The radar's guards have called for help: ") +
                 (s_state.eastAir > 0 ? "a helicopter and a BMP are" : "a BMP is") + " coming to search for you.");
            HqSays("gp_hqradarhelp");
        }
        LOG_INFO(Mission, "Campaign: a long fight at the radar: {} groups close in on {:.0f}, {:.0f}", closing,
                 s_radarLastKnown.x, s_radarLastKnown.z);
    }
    if (destroyed)
    {
        return;
    }
    // its logs (a recon): a man of ours at it
    if (!s_radarIntel && s_mission.type == MissionType::Recon)
    {
        for (const auto& man : s_team)
        {
            if (Alive(man) && Distance(ToPos(man->Position()), ToPos(brm->Position())) < 6)
            {
                s_radarIntel = true;
                Hint("Radar logs taken from the BRM-1K: what he knows of our movements.");
                Says(GWorld->PlayerOn(), "gp_radarlogs") && HqSays("gp_hqdocuments", "GP_HqGreatWork");
                LOG_INFO(Mission, "Campaign: the radar's logs taken");
                break;
            }
        }
    }
    // taken intact: its guards and crew gone, a man of ours at it
    if (!s_radarCaptured && s_mission.type != MissionType::Recon && guards == 0 && crew == 0)
    {
        for (const auto& man : s_team)
        {
            if (Alive(man) && Distance(ToPos(man->Position()), ToPos(brm->Position())) < 8)
            {
                s_radarCaptured = true;
                Hint("Secondary objective: the radar BRM-1K is ours, intact.");
                Says(GWorld->PlayerOn(), "gp_radartaken") && HqSays("gp_hqdocuments", "GP_HqGreatWork");
                LOG_INFO(Mission, "Campaign: the radar BRM-1K taken");
                break;
            }
        }
    }
}

// A group of ours (a garrison's patrol, a post, the snipers) gone with none
// left to call it in: Papa Bear has lost contact with it, a few minutes
// later, and says where it was last.
// (s_ourGroupGone: above)

void UpdateContactLost()
{
    // (automated tests: GP_TEST_KILLOURS kills a group of ours 30 s in)
    static bool killed = false;
    if (getenv("GP_TEST_KILLOURS") && !killed && s_clock - s_missionStartClock > 30)
    {
        for (const Spawned& s : s_spawned)
        {
            if (s.unitId == OurGarrison && !killed)
            {
                killed = true;
                for (const auto& man : s.soldiers)
                {
                    GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man.GetLink())));
                    Exec("gpcampman setDammage 1");
                }
            }
        }
    }
    for (size_t i = 0; i < s_spawned.size(); i++)
    {
        const Spawned& s = s_spawned[i];
        if (s.unitId != OurGarrison || s.soldiers.empty() || CountAlive(s.soldiers) > 0)
        {
            continue;
        }
        auto it = s_ourGroupGone.find(i);
        if (it == s_ourGroupGone.end())
        {
            Pos at = s_mission.objective;
            for (const auto& man : s.soldiers)
            {
                at = man ? ToPos(man->Position()) : at;
            }
            s_ourGroupGone[i] = {s_clock, at};
            LOG_INFO(Mission, "Campaign: a group of ours at {} is gone", GridText(at));
        }
        else if (it->second.first >= 0 && s_clock - it->second.first > 150)
        {
            const Pos p = it->second.second;
            const Pos rough{p.x + float(GRandGen.RandomValue() - 0.5f) * 200, p.z + float(GRandGen.RandomValue() - 0.5f) * 200};
            Hint("Papa Bear: we have lost contact with one of our " + std::string(s.soldiers.size() <= 2 ? "posts" : "patrols") +
                 ", last near " + GridText(rough) + ".");
            HqSays("gp_hqlostcontact");
            LOG_INFO(Mission, "Campaign: contact lost with a group of ours near {}", GridText(rough));
            it->second.first = -1;
        }
    }
}

void UpdateTests(); // (below)

void UpdateRunning()
{
    if (GWorld->GetEndMode() != EMContinue)
    {
        Finish(false);
        return;
    }
    UpdateM2AreaFire(); // (every frame: its bursts)
    for (Squad& squad : s_squads)
    {
        UpdateSquadFire(squad);
    }
    UpdateFire();       // (the battery's rounds)
    UpdateCas();        // (close air support on its targets)
    UpdateJumps();      // (men out of a helicopter, by parachute)
    UpdateMoorings();   // (his ship and submarine, going down once hit)
    UpdateEnemyRides(); // (a counterattack's truck)
    UpdateRpgsOnGuns(); // (RPG-75s on our guns)
    UpdateNightPicket();
    const float now = s_clock;
    if (now >= s_nextCheck)
    {
        UpdateContactLost();
    }
    if (now >= s_nextCheck && s_phase == Phase::Running)
    {
        UpdateOffensive();
        if (s_phase != Phase::Running)
        {
            return;
        }
    }
    if (now < s_nextCheck)
    {
        return;
    }
    s_nextCheck = now + 1;
    UpdateTests();
    // (automated tests: GP_TEST_FIRE=form opens the call for fire on the
    // ground, GP_TEST_FIRE=he fires HE at the objective)
    if (const char* test = getenv("GP_TEST_FIRE"); test && std::string(test) != "buy" && s_onGround && s_mission.artillery && s_fires.empty() &&
                                                   !s_fireOpen && s_fireLeft == ArtilleryMissions)
    {
        snprintf(s_fireGrid, sizeof s_fireGrid, "%s", GridText(s_mission.objective).c_str());
        s_fireRound = int(Round::HE);
        if (std::string(test) == "form")
        {
            OpenFire();
            s_fireLeft--; // (once)
        }
        else
        {
            SendFire();
        }
    }
    // (automated tests: GP_TEST_CAS=<aircraft index> sends that aircraft on the objective)
    if (const char* test = getenv("GP_TEST_CAS"); test && s_onGround && !s_casUsed && s_mission.casBought)
    {
        s_casRows = {{0, {}}};
        snprintf(s_casRows[0].grid, sizeof s_casRows[0].grid, "%s", GridText(s_mission.objective).c_str());
        s_casPick = atoi(test);
        // (GP_TEST_CASFROM=<1-8>: from that side; GP_TEST_CASKIND=<n>: that kind of target)
        s_casFrom = getenv("GP_TEST_CASFROM") ? atoi(getenv("GP_TEST_CASFROM")) : 0;
        s_casRows[0].kind = getenv("GP_TEST_CASKIND") ? atoi(getenv("GP_TEST_CASKIND")) : 0;
        SendCas();
        s_casUsed |= 1u << s_casPick; // (once)
    }
    if (s_mission.casBought && EvalBool("gpcampcas"))
    {
        Exec("gpcampcas = false");
        OpenCas();
        return;
    }
    // (automated tests: GP_TEST_DELTA=mortar fires the mortar on the objective once on the ground)
    if (const char* delta = getenv("GP_TEST_DELTA"); delta && std::string(delta) == "mortar" && s_onGround &&
                                                     s_mortarLeft == MortarMissions)
    {
        snprintf(s_fireGrid, sizeof s_fireGrid, "%s", GridText(s_mission.objective).c_str());
        s_fireRound = int(Round::HE);
        s_fireMortar = true;
        SendFire();
        s_mortarLeft = std::min(s_mortarLeft, MortarMissions - 1); // (once)
    }
    // (automated tests: GP_TEST_SQUADS gives Bravo a waypoint and a Suppress one at the objective)
    if (getenv("GP_TEST_SQUADS") && s_onGround && !s_squads.empty() && !s_squads[0].ordered &&
        s_clock - s_missionStartClock > 20 && SquadOrdersAllowed())
    {
        float cx = 0, cz = 0;
        if (OrderableSquadCentre(0, cx, cz))
        {
            const Pos mid{cx + (s_mission.objective.x - cx) * 0.4f, cz + (s_mission.objective.z - cz) * 0.4f};
            OrderSquadWaypoint(0, mid.x, mid.z, false, false);
            OrderSquadWaypoint(0, s_mission.objective.x, s_mission.objective.z, true, true);
            OrderSquadPace(0, 2);
        }
    }
    if ((s_mortarLeft > 0 || s_siteMortar.there) && EvalBool("gpcampmortar"))
    {
        Exec("gpcampmortar = false");
        OpenFire(true);
        return;
    }
    if (s_mission.artillery && EvalBool("gpcampfire"))
    {
        Exec("gpcampfire = false");
        OpenFire();
        return;
    }
    if (s_mission.type == MissionType::Recon && EvalBool("gpcampreport"))
    {
        Exec("gpcampreport = false");
        OpenReport();
        return;
    }
    if (s_mission.type == MissionType::Recon)
    {
        UpdateReportHistory();
    }
    UpdateSightings();
    UpdateKnowledge(); // sightings shared, the player's fire, their alerts
    UpdateFlares();
    if (CountAlive(s_team) == 0)
    {
        Finish(false);
        return;
    }
    UpdateLifts();
    UpdateShock();
    UpdateConvoys();
    UpdateSquadArmour();
    UpdateSquads();
    UpdateM2Team();
    UpdateContactReports();
    UpdateDeltaTow();
    UpdateDeltaWalk();
    UpdateDeltaReposition();
    UpdateWalkers();
    UpdateCamps();
    UpdateOffDuty();
    UpdateMortarPits();
    UpdateAlarm();
    UpdateChase();
    UpdateCollapse();
    UpdateRout();
    UpdateRadio();
    UpdateFallBack();
    UpdateWithdraw();
    UpdateMedevac();
    UpdateAir();
    if (s_phase != Phase::Running)
    {
        return;
    }
    // still in the air: the mission area counts from the ground
    if (!s_onGround)
    {
        return;
    }
    Person* player = GWorld->PlayerOn();
    if (!player)
    {
        return;
    }
    const Pos at = ToPos(player->Position());

    // the mission area
    // (a recon withdrawing to our lines: the mission area no longer holds it)
    const float out = s_withdrawing ? 0.f : Distance(at, s_mission.centre) - s_mission.boundary;
    if (out > OutsideFail)
    {
        Hint("You left the mission area. Mission failed.");
        Finish(false);
        return;
    }
    if (out > 0 && now >= s_nextWarning)
    {
        if (!s_warnedOut)
        {
            s_warnedOut = true;
            // Papa Bear sees it, or he does himself
            const char* line = PickLine({"hq", "GP_CheckPlan", "GP_CheckMap"});
            line[0] == 'h' ? RadioHq("GP_HqOffCourse") : SayAloud(player, line);
        }
        Hint("You are leaving the mission area. Turn back within " + std::to_string(int(OutsideFail - out)) +
             " m or the mission fails.");
        s_nextWarning = now + 5;
    }

    // the secondary objective: no one of its checkpoint left alive within
    // 150 m of it
    if (s_mission.secondaryUnitId >= 0 && !s_secondaryDone)
    {
        bool here = false, holding = false; // (not spawned: never done)
        for (const Spawned& s : s_spawned)
        {
            if (s.unitId != s_mission.secondaryUnitId)
            {
                continue;
            }
            here = true;
            for (const auto& ai : s.soldiers)
            {
                holding = holding || (Alive(ai) && Distance(ToPos(ai->Position()), s_mission.secondary) < 150);
            }
        }
        if (here && !holding)
        {
            s_secondaryDone = true;
            ObjectiveStatus(2, "DONE");
            Hint("Secondary objective: the " + SecondaryName(s_state, s_mission) + " is cleared.");
            // (not GP_FirstObjective, which asks for the next one's orders)
            const bool told = Says(player, "gp_secondarydone");
            RadioHq(told ? PickLine({"GP_HqUnderstood", "GP_HqBeCareful"}) : "GP_HqGreatWork");
            LOG_INFO(Mission, "Campaign: secondary objective done");
        }
    }

    // his radar BRM-1K in the area
    UpdateRadar();

    // the command post's documents: anyone of the team at its map table
    if (s_hasDocuments && !s_documentsTaken)
    {
        for (const auto& man : s_team)
        {
            if (Alive(man) && Distance(ToPos(man->Position()), s_documentsAt) < 4)
            {
                s_documentsTaken = true;
                const bool aboard = s_ship && Distance(ToPos(s_ship->Position()), s_documentsAt) < ShipHalfLength;
                Hint(std::string("Documents, maps and radio logs taken from the ") + (aboard ? "ship." : "command post."));
                Says(player, "gp_documents") && HqSays("gp_hqdocuments", "GP_HqGreatWork");
                LOG_INFO(Mission, "Campaign: {} documents taken", aboard ? "the ship's" : "command post");
                break;
            }
        }
    }

    for (const auto& man : s_team)
    {
        for (const Pos& papers : s_campPapers)
        {
            if (!s_campPapersTaken && Alive(man) && Distance(ToPos(man->Position()), papers) < 4)
            {
                s_campPapersTaken = true;
                Hint("Papers and patrol routes taken from the patrol camp.");
                Says(player, "gp_documents") && HqSays("gp_hqdocuments", "GP_HqGreatWork");
                LOG_INFO(Mission, "Campaign: a patrol camp's papers taken");
            }
        }
    }

    if (s_mission.type == MissionType::Defend)
    {
        UpdateDefend(now);
        return;
    }
    if (s_mission.type == MissionType::Assault)
    {
        std::vector<const EntityAI*> left;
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
                    left.push_back(ai);
                }
            }
        }
        if (left.empty() && Distance(at, s_mission.objective) < 200)
        {
            if (IsOffensive(s_mission) && s_stage + 1 < int(s_mission.stages.size()))
            {
                AdvanceStage();
                return;
            }
            if (IsOffensive(s_mission))
            {
                s_stagesTaken++;
            }
            Hint("Objective clear. " + s_mission.title.substr(s_mission.title.find(' ') + 1) + " is ours.");
            // a word from the team, Bravo's (or the player's, on a hill),
            // then Papa Bear's
            RadioFrom(TeamVoice(), PickLine({"GP_BitesTheDust", "", ""}), true);
            const Site* site = s_state.FindSite(s_mission.siteId);
            EntityAI* bravo = s_squads.empty() ? nullptr : SquadVoice(s_squads[0]);
            if (site && site->kind == SiteKind::Hill && bravo)
            {
                RadioFrom(player, "GP_HoldTheHill");
            }
            else if (bravo)
            {
                // (not GP_BravoAreaSecure: it thanks a lieutenant, and the
                // player's ranks end at master sergeant)
                Says(bravo, "gp_areasecure");
            }
            const bool town = site && (site->kind == SiteKind::Capital || site->kind == SiteKind::City ||
                                       site->kind == SiteKind::Village);
            RadioHq(town ? PickLine({"GP_HqTownSeized", "GP_HqGreatWork"}) : "GP_HqGreatWork");
            Finish(true);
            return;
        }
        // the last one or two holding out somewhere the team has not found
        // them: after two minutes round the objective they are on the map
        if (left.size() <= 2 && Distance(at, s_mission.objective) < 250)
        {
            if (s_nearObjectiveSince < 0)
            {
                s_nearObjectiveSince = now;
            }
            if (now - s_nearObjectiveSince > 120)
            {
                for (size_t k = 0; k < left.size(); k++)
                {
                    const std::string name = "gpc_last" + std::to_string(k);
                    s_lastDefendersShown ? MoveMarker(name, ToPos(left[k]->Position()), "Last defender")
                                         : Marker(name, ToPos(left[k]->Position()), "Destroy", "ColorRed",
                                                  "Last defender");
                }
                if (!s_lastDefendersShown)
                {
                    s_lastDefendersShown = true;
                    Says(TeamVoice(), "gp_lastones", "", true);
                    HqSays("gp_hqlastones", "GP_HqHurry");
                    Hint(std::to_string(left.size()) + (left.size() == 1 ? " defender holds" : " defenders hold") +
                         " out: marked on your map.");
                    LOG_INFO(Mission, "Campaign: {} last defenders shown", left.size());
                }
            }
        }
        else
        {
            s_nearObjectiveSince = -1;
        }
        return;
    }

    if (s_mission.type == MissionType::Rescue)
    {
        UpdateRescue(at);
        return;
    }
    if (s_mission.type == MissionType::Hunt || s_mission.type == MissionType::Intercept)
    {
        UpdateHunt(at);
        return;
    }
    if (s_mission.type == MissionType::Saboteurs)
    {
        UpdateSaboteurs(at);
        return;
    }
    // a raid on a field position: at most a quarter of its men left there and the
    // team in it; a hill outpost is ours then, from the others it is back out
    if (s_mission.type == MissionType::Raid && s_mission.positionId >= 0)
    {
        static bool broken = false;
        if (s_raidStarted != s_missionStartTime)
        {
            s_raidStarted = s_missionStartTime;
            broken = false;
        }
        int men = 0, left = 0;
        for (const MannedPosition& m : s_positions)
        {
            if (m.id == s_mission.positionId)
            {
                men += int(m.men.size());
                for (const auto& man : m.men)
                {
                    left += Alive(man) && Distance(ToPos(man->Position()), s_mission.objective) < 200;
                }
            }
        }
        if (!broken && PositionBroken(men, left) && Distance(at, s_mission.objective) < 120)
        {
            broken = true;
            ObjectiveStatus(0, "DONE");
            Says(player, "gp_positiontaken");
            RadioHq("GP_HqGreatWork");
            LOG_INFO(Mission, "Campaign: the position is broken up ({} of {} left)", left, men);
            const FieldPosition* p = FindFieldPosition(s_state, s_mission.positionId);
            if (p && (p->kind == PositionKind::HillOutpost || p->kind == PositionKind::WoodedHill))
            {
                Hint("The outpost is taken: the hill is ours.");
                Finish(true);
                return;
            }
            Hint("The position is broken up. Get back to the insertion point.");
        }
        else if (broken && Distance(at, s_mission.insertion) < 75)
        {
            Finish(true);
        }
        return;
    }
    // a raid: its target destroyed, then back out
    if (s_mission.type == MissionType::Raid)
    {
        static bool hit = false;
        if (s_raidStarted != s_missionStartTime)
        {
            s_raidStarted = s_missionStartTime;
            hit = false;
        }
        // (a sniper's: the garrison's officer)
        if (s_mission.officer)
        {
            if (!hit && (!s_officerSpawned || !Alive(s_officer)))
            {
                hit = true;
                ObjectiveStatus(0, "DONE");
                Hint(s_officerSpawned ? "The officer is dead. Get back to the insertion point."
                                      : "There is no officer here. Get back to the insertion point.");
                Says(player, "gp_targetdestroyed");
                RadioHq("GP_HqGreatWork");
            }
            else if (hit && Distance(at, s_mission.insertion) < 75)
            {
                Finish(true);
            }
            return;
        }
        EntityAI* target = nullptr;
        bool commander = false, ship = false;
        for (const Asset& a : EnemyAssets(s_state))
        {
            if (a.id == s_mission.raidAsset)
            {
                ship = a.kind == AssetKind::MissileShip;
                commander = a.kind == AssetKind::Commander;
                target = a.kind == AssetKind::CommandPost ? s_hqPost.GetLink()
                         : a.kind == AssetKind::Scud      ? s_hqScud.GetLink()
                         : commander                      ? s_guba.GetLink()
                         : ship                           ? s_ship.GetLink()
                         : a.kind == AssetKind::Submarine ? s_sub.GetLink()
                                                          : s_hqRecon.GetLink();
            }
        }
        // General Guba: he gives himself up once his guards near him are down
        // and one of the team is on him (then stays put, a prisoner); or dead
        if (commander && s_gubaSpawned)
        {
            if (!hit && !s_gubaTaken && Alive(s_guba))
            {
                const Pos g = ToPos(s_guba->Position());
                bool guarded = false;
                for (const auto& guard : s_gubaGuards)
                {
                    guarded = guarded || (Alive(guard) && Distance(ToPos(guard->Position()), g) < 40);
                }
                bool onHim = false;
                for (const auto& man : s_team)
                {
                    onHim = onHim || (Alive(man) && Distance(ToPos(man->Position()), g) < 8);
                }
                if (!guarded && onHim)
                {
                    s_gubaTaken = true;
                    GWorld->GetGameState()->VarSet("gpcampguba", GameValueExt(s_guba.GetLink()));
                    Exec("[gpcampguba] join grpNull; gpcampguba setCaptive true; removeAllWeapons gpcampguba; "
                         "gpcampguba disableAI \"MOVE\"; gpcampguba setUnitPos \"UP\"");
                    hit = true;
                    ObjectiveStatus(0, "DONE");
                    Hint("General Guba has given himself up. Get back to the insertion point.");
                    Says(player, "gp_gubataken");
                    HqSays("gp_hqguba", "GP_HqGreatWork");
                }
            }
            else if (!hit && !s_gubaTaken && !Alive(s_guba))
            {
                hit = true;
                ObjectiveStatus(0, "DONE");
                Hint("General Guba is dead. Get back to the insertion point.");
                Says(player, "gp_gubadead");
                RadioHq("GP_HqGreatWork");
            }
            else if (hit && Distance(at, s_mission.insertion) < 75)
            {
                Finish(true);
            }
            return;
        }
        if (!hit && (!target || target->IsDammageDestroyed()))
        {
            hit = true;
            ObjectiveStatus(0, "DONE");
            Hint("Raid target destroyed. Get back to the insertion point.");
            Says(player, "gp_targetdestroyed");
            RadioHq("GP_HqGreatWork");
        }
        // (the ship's papers do as well as sinking it)
        else if (!hit && ship && s_documentsTaken)
        {
            hit = true;
            ObjectiveStatus(0, "DONE");
            Hint("You have the ship's papers. Sink it with C4 charges if you can, then get back to the insertion point.");
            RadioHq("GP_HqGreatWork");
        }
        // (one charge aboard cripples it, which will do)
        else if (!hit && ship && s_shipCharges > 0)
        {
            hit = true;
            ObjectiveStatus(0, "DONE");
            RadioHq("GP_HqGreatWork");
        }
        else if (hit && Distance(at, s_mission.insertion) < 75)
        {
            Finish(true);
        }
        return;
    }
    // a recon withdrawn to our lines: home (done if it looked at the objective)
    if (s_withdrawing)
    {
        const Site* home = s_state.FindSite(s_withdrawSite);
        if (home && Distance(at, home->pos) < WithdrawReach)
        {
            Hint(std::string("You are back in our lines at ") + home->name + "." +
                 (s_reconSeen ? "" : " The objective was never looked at."));
            RadioHq(s_reconSeen ? (s_night ? "GP_HqIntoTheTrees" : "GP_HqGreatWork") : "GP_HqUnderstood");
            Finish(s_reconSeen);
            return;
        }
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
            ObjectiveStatus(0, "DONE");
            Hint(std::string(seen ? "Enemy at the objective spotted." : "No enemy at the objective.") +
                 " Send your recon report (radio Bravo, on the map's radio, or the action menu) and return to the "
                 "insertion point" +
                 std::string(s_withdrawing ? "" : " (or withdraw to our lines: radio Foxtrot, or the action menu)") + ".");
            Says(player, seen ? "gp_reconseen" : "gp_reconempty");
        }
    }
    else if (Distance(at, s_mission.insertion) < 75)
    {
        RadioHq(s_night ? "GP_HqIntoTheTrees" : "GP_HqGreatWork");
        Finish(true);
    }
}

// --- the campaign screen ----------------------------------------------------

const ImU32 Accent = GreenTheme::Accent;
const ImU32 Dim = GreenTheme::Dim;
const ImU32 Text = GreenTheme::Ink;
const ImU32 Friendly = IM_COL32(128, 224, 255, 255); // NATO friendly: cyan
const ImU32 Hostile = IM_COL32(255, 128, 128, 255);  // NATO hostile: red

struct MapView
{
    ImVec2 min;
    float size = 1;
    float world = 12800; // metres across
    Pos origin;          // the south-west corner (0, 0: the whole island)
    ImVec2 To(Pos p) const
    {
        return ImVec2(min.x + (p.x - origin.x) / world * size, min.y + (1 - (p.z - origin.z) / world) * size);
    }
    Pos From(ImVec2 p) const
    {
        return {origin.x + (p.x - min.x) / size * world, origin.z + (1 - (p.y - min.y) / size) * world};
    }
    float Metres(float m) const { return m / world * size; }
};

void MapText(ImDrawList* d, ImVec2 at, ImU32 col, const char* text);

// A dashed outline through `corners` (closed): each side in five parts, the
// first, middle and last drawn, so every corner is drawn and the dashes are
// the same on every side (APP-6's "suspected" frame).
void DashedFrame(ImDrawList* d, const ImVec2* corners, int count, ImU32 c)
{
    for (int s = 0; s < count; s++)
    {
        const ImVec2 p = corners[s], q = corners[(s + 1) % count];
        for (int k = 0; k < 5; k += 2)
        {
            d->AddLine(ImVec2(p.x + (q.x - p.x) * k / 5, p.y + (q.y - p.y) * k / 5),
                       ImVec2(p.x + (q.x - p.x) * (k + 1) / 5, p.y + (q.y - p.y) * (k + 1) / 5), c, 2);
        }
    }
}

// NATO symbol (APP-6): friendly rectangle, hostile diamond; infantry cross;
// recon diagonal; HQ staff below; echelon above; dashed when only suspected.
// `armour`: one of ours that is a vehicle, the oval of its tracks.
void Symbol(ImDrawList* d, ImVec2 c, bool friendly, UnitKind kind, Echelon echelon, bool suspected,
            const std::string& label, bool armour = false)
{
    // as printed: the frame filled with the affiliation's colour, frame and
    // icon in black
    const ImU32 fill = friendly ? Friendly : Hostile;
    const ImU32 ink = IM_COL32(0, 0, 0, 255);
    const ImU32 faded = (fill & 0x00ffffff) | (suspected ? 0x90000000 : 0xe0000000);
    float frameTop, frameBottom, staffX, staffY;
    if (friendly)
    {
        const float w = 14, h = 10;
        const ImVec2 q[] = {ImVec2(c.x - w, c.y - h), ImVec2(c.x + w, c.y - h), ImVec2(c.x + w, c.y + h),
                            ImVec2(c.x - w, c.y + h)};
        d->AddRectFilled(q[0], q[2], faded);
        if (suspected)
        {
            DashedFrame(d, q, 4, ink);
        }
        else
        {
            d->AddRect(q[0], q[2], ink, 0.f, 0, 2.f);
        }
        // infantry: corner to corner; recon (cavalry): one diagonal
        if (armour)
        {
            d->AddRect(ImVec2(c.x - 9, c.y - 5), ImVec2(c.x + 9, c.y + 5), ink, 5.f, 0, 1.5f);
        }
        else
        {
            d->AddLine(q[3], q[1], ink, 1.5f);
        }
        if (kind != UnitKind::Recon && !armour)
        {
            d->AddLine(q[0], q[2], ink, 1.5f);
        }
        frameTop = c.y - h;
        frameBottom = c.y + h;
        staffX = c.x - w;
        staffY = c.y + h;
    }
    else
    {
        const float r = 15;
        const ImVec2 q[] = {ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y), ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y)};
        d->AddConvexPolyFilled(q, 4, faded);
        if (suspected)
        {
            DashedFrame(d, q, 4, ink);
        }
        else
        {
            d->AddPolyline(q, 4, ink, ImDrawFlags_Closed, 2.f);
        }
        // infantry: the cross of the square inside the diamond
        const float s = r * 0.5f;
        d->AddLine(ImVec2(c.x - s, c.y - s), ImVec2(c.x + s, c.y + s), ink, 1.5f);
        d->AddLine(ImVec2(c.x - s, c.y + s), ImVec2(c.x + s, c.y - s), ink, 1.5f);
        frameTop = c.y - r;
        frameBottom = c.y + r;
        staffX = c.x - r;
        staffY = c.y;
    }
    // headquarters: a staff down from the frame's left
    if (kind == UnitKind::Headquarters)
    {
        d->AddLine(ImVec2(staffX, staffY), ImVec2(staffX, frameBottom + 12), ink, 2);
    }
    // echelon above the frame: team Ø, squad •, platoon •••, company I
    const float top = frameTop - 6;
    switch (echelon)
    {
        case Echelon::Team:
            d->AddCircle(ImVec2(c.x, top), 3.5f, ink, 0, 1.5f);
            d->AddLine(ImVec2(c.x - 4, top + 4), ImVec2(c.x + 4, top - 4), ink, 1.5f);
            break;
        case Echelon::Squad:
            d->AddCircleFilled(ImVec2(c.x, top), 2.8f, ink);
            break;
        case Echelon::Platoon:
            for (int i = -1; i <= 1; i++)
            {
                d->AddCircleFilled(ImVec2(c.x + 6.f * i, top), 2.8f, ink);
            }
            break;
        case Echelon::Company:
            d->AddLine(ImVec2(c.x, top - 4), ImVec2(c.x, top + 3), ink, 2.5f);
            break;
    }
    if (!label.empty())
    {
        const ImVec2 size = ImGui::CalcTextSize(label.c_str());
        MapText(d, ImVec2(c.x - size.x / 2, frameBottom + 2), fill, label.c_str());
    }
}

// --- the island map -----------------------------------------------------------

// The island as a picture, north up: the sea by depth, the land shaded by
// height and lit from the north-west with 20 m contours, forests, roads and
// buildings. Made once per island and kept as a texture.
constexpr int MapPixels = 1024;

struct Rgb
{
    float r, g, b;
};

void Blend(std::vector<uint8_t>& img, int x, int y, Rgb c, float alpha)
{
    if (x < 0 || y < 0 || x >= MapPixels || y >= MapPixels)
    {
        return;
    }
    uint8_t* p = &img[(size_t(y) * MapPixels + x) * 4];
    p[0] = uint8_t(p[0] + (c.r - p[0]) * alpha);
    p[1] = uint8_t(p[1] + (c.g - p[1]) * alpha);
    p[2] = uint8_t(p[2] + (c.b - p[2]) * alpha);
}

// The ground `size` metres square from `origin` (its south-west corner) as a
// picture, contours every `contour` metres (heavier every fifth).
std::vector<uint8_t> MapPicture(Pos origin, float size, float contour)
{
    const int n = MapPixels;
    const float m = size / n; // metres per pixel
    // pixel (x, y): origin + (x, size - y), row 0 the north edge
    std::vector<float> h(size_t(n) * n);
    for (int y = 0; y < n; y++)
    {
        for (int x = 0; x < n; x++)
        {
            h[size_t(y) * n + x] = GLandscape->SurfaceY(origin.x + (x + 0.5f) * m, origin.z + size - (y + 0.5f) * m);
        }
    }
    auto H = [&](int x, int y) { return h[size_t(std::clamp(y, 0, n - 1)) * n + std::clamp(x, 0, n - 1)]; };

    std::vector<uint8_t> img(size_t(n) * n * 4, 255);
    for (int y = 0; y < n; y++)
    {
        for (int x = 0; x < n; x++)
        {
            const float height = H(x, y);
            uint8_t* p = &img[(size_t(y) * n + x) * 4];
            Rgb c;
            if (height < 0)
            {
                const float t = std::min(1.f, -height / 40);
                c = {34 - 14 * t, 62 - 26 * t, 88 - 30 * t};
                // the coast
                if (H(x - 1, y) >= 0 || H(x + 1, y) >= 0 || H(x, y - 1) >= 0 || H(x, y + 1) >= 0)
                {
                    c = {150, 156, 130};
                }
            }
            else
            {
                const float t = std::min(1.f, height / 300);
                c = {84 + 34 * t, 92 + 18 * t, 64 + 18 * t};
                // lit from the north-west
                const float east = (H(x + 1, y) - H(x - 1, y)) / (2 * m);
                const float north = (H(x, y - 1) - H(x, y + 1)) / (2 * m);
                const float shade = std::clamp(1 - (east - north) * 1.6f, 0.6f, 1.35f);
                c = {c.r * shade, c.g * shade, c.b * shade};
                auto crosses = [&](float step)
                {
                    const int band = int(std::floor(height / step));
                    return band != int(std::floor(H(x + 1, y) / step)) || band != int(std::floor(H(x, y + 1) / step));
                };
                if (crosses(contour))
                {
                    const float k = crosses(5 * contour) ? 0.62f : 0.8f;
                    c = {c.r * k, c.g * k, c.b * k};
                }
            }
            p[0] = uint8_t(std::clamp(c.r, 0.f, 255.f));
            p[1] = uint8_t(std::clamp(c.g, 0.f, 255.f));
            p[2] = uint8_t(std::clamp(c.b, 0.f, 255.f));
        }
    }

    // forests, roads and buildings from the landscape's 50 m squares
    const int range = LandRange;
    const float grid = LandGrid;
    const float cell = grid / m; // pixels per square
    const Rgb forest{40, 70, 38}, road{176, 146, 100}, building{196, 186, 168};
    // (a building's and a tree's half width; a road's strokes side by side)
    const int house = std::max(1, int(6 / m)), tree = m < 5 ? 1 : 0, lanes = std::max(1, int(6 / m));
    const int firstX = std::max(0, int(origin.x / grid)), lastX = std::min(range - 1, int((origin.x + size) / grid));
    const int firstZ = std::max(0, int(origin.z / grid)), lastZ = std::min(range - 1, int((origin.z + size) / grid));
    for (int cz = firstZ; cz <= lastZ; cz++)
    {
        for (int cx = firstX; cx <= lastX; cx++)
        {
            const GeographyInfo g = GLandscape->GetGeography(cx, cz);
            if (g.u.forestInner || g.u.forestOuter)
            {
                const int x0 = int((cx * grid - origin.x) / m), y0 = int(n - ((cz + 1) * grid - origin.z) / m);
                for (int y = y0; y < int(y0 + cell + 0.5f); y++)
                {
                    for (int x = x0; x < int(x0 + cell + 0.5f); x++)
                    {
                        Blend(img, x, y, forest, g.u.forestInner ? 0.7f : 0.5f);
                    }
                }
            }
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                Object* obj = list[o];
                if (!obj || !obj->GetShape())
                {
                    continue;
                }
                if (obj->GetType() == Network)
                {
                    // a road piece: its centre line, from end to end
                    auto* shape = obj->GetShape();
                    const Vector3 b = obj->PositionModelToWorld((shape->MemoryPoint("LB") + shape->MemoryPoint("PB")) * 0.5f);
                    const Vector3 e = obj->PositionModelToWorld((shape->MemoryPoint("LE") + shape->MemoryPoint("PE")) * 0.5f);
                    const int steps = std::max(1, int(Distance(ToPos(b), ToPos(e)) / (m * 0.5f)));
                    for (int s = 0; s <= steps; s++)
                    {
                        const float t = float(s) / steps;
                        const float wx = b.X() + (e.X() - b.X()) * t, wz = b.Z() + (e.Z() - b.Z()) * t;
                        const int px = int((wx - origin.x) / m), py = int((origin.z + size - wz) / m);
                        for (int dy = 0; dy < lanes; dy++)
                        {
                            for (int dx = 0; dx < lanes; dx++)
                            {
                                Blend(img, px + dx, py + dy, road, 0.9f);
                            }
                        }
                        Blend(img, px + lanes, py, road, 0.5f);
                        Blend(img, px, py + lanes, road, 0.5f);
                    }
                    continue;
                }
                switch (obj->GetShape()->GetMapType())
                {
                    case MapBuilding:
                    case MapHouse:
                    case MapChurch:
                    case MapChapel:
                    case MapFuelstation:
                    case MapHospital:
                    case MapLighthouse:
                    case MapViewTower:
                    case MapBunker:
                    case MapFortress:
                    {
                        const Vector3 at = obj->Position();
                        const int px = int((at.X() - origin.x) / m), py = int((origin.z + size - at.Z()) / m);
                        for (int dy = -house; dy <= house; dy++)
                        {
                            for (int dx = -house; dx <= house; dx++)
                            {
                                const bool edge = std::max(std::abs(dx), std::abs(dy)) == house;
                                Blend(img, px + dx, py + dy, building, edge ? 0.6f : 1.f);
                            }
                        }
                        break;
                    }
                    case MapTree:
                    case MapSmallTree:
                    {
                        // (single trees: only on the close map)
                        const Vector3 at = obj->Position();
                        const int px = int((at.X() - origin.x) / m), py = int((origin.z + size - at.Z()) / m);
                        for (int dy = 0; dy <= tree; dy++)
                        {
                            for (int dx = 0; dx <= tree; dx++)
                            {
                                Blend(img, px + dx, py + dy, forest, tree ? 0.6f : 0.f);
                            }
                        }
                        break;
                    }
                    default:
                        break;
                }
            }
        }
    }
    return img;
}

// The whole island's, once per island.
void BuildIslandMap()
{
    const std::string world = (const char*)Glob.header.worldname;
    if (!GLandscape || !s_makeTexture || (s_mapTexture && s_mapWorld == world))
    {
        return;
    }
    if (s_mapTexture && s_freeTexture)
    {
        s_freeTexture(s_mapTexture);
    }
    const float size = LandSize;
    s_mapTexture = s_makeTexture(MapPicture({0, 0}, size, 20).data(), MapPixels, MapPixels);
    s_mapWorld = world;
    LOG_INFO(Mission, "Campaign: island map of {} made ({} px, {:.1f} m per px)", world, MapPixels, size / MapPixels);
}

// Text with a dark outline, readable on the map.
void MapText(ImDrawList* d, ImVec2 at, ImU32 col, const char* text)
{
    const ImU32 shadow = IM_COL32(0, 0, 0, 200);
    d->AddText(ImVec2(at.x + 1, at.y + 1), shadow, text);
    d->AddText(ImVec2(at.x - 1, at.y), shadow, text);
    d->AddText(at, col, text);
}

// Keeps the map's symbols readable: one that would cover a town's name or
// another symbol goes a little higher, with a line down to where it is.
struct SymbolPlacer
{
    struct Box
    {
        ImVec2 a, b;
        bool Overlaps(const Box& o) const { return a.x < o.b.x && o.a.x < b.x && a.y < o.b.y && o.a.y < b.y; }
    };
    ImDrawList* d;
    std::vector<Box> taken; // town names and symbols already drawn

    void Name(ImVec2 p, const std::string& name)
    {
        const ImVec2 size = ImGui::CalcTextSize(name.c_str());
        taken.push_back({ImVec2(p.x - 6, p.y - 9), ImVec2(p.x + 8 + size.x, p.y - 7 + size.y)});
    }
    ImVec2 Clear(ImVec2 want)
    {
        ImVec2 at = want;
        for (int tries = 0; tries < 8; tries++)
        {
            const Box box{ImVec2(at.x - 20, at.y - 28), ImVec2(at.x + 20, at.y + 30)};
            if (std::none_of(taken.begin(), taken.end(), [&](const Box& r) { return r.Overlaps(box); }))
            {
                break;
            }
            at.y -= 30;
        }
        if (at.y != want.y)
        {
            d->AddLine(want, ImVec2(at.x, at.y + 15), IM_COL32(0, 0, 0, 220), 1.5f);
            d->AddCircleFilled(want, 3, IM_COL32(0, 0, 0, 220));
        }
        taken.push_back({ImVec2(at.x - 20, at.y - 28), ImVec2(at.x + 20, at.y + 30)});
        return at;
    }
};

void DrawMap(const MapView& v, const MissionOffer* offer)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 max(v.min.x + v.size, v.min.y + v.size);
    if (s_mapTexture)
    {
        d->AddImage(static_cast<ImTextureID>(s_mapTexture), v.min, max);
    }
    else
    {
        d->AddRectFilled(v.min, max, IM_COL32(14, 18, 14, 255));
    }
    // the grid: a line every kilometre, numbered along the top and the left
    // edge as the reports' grids count them (easting, then northing: 6-figure
    // 053 128 is 300 m into square 05, 800 m into 12); the owner 12-10
    for (float km = 1000; km < v.world; km += 1000)
    {
        d->AddLine(v.To({km, 0}), v.To({km, v.world}), IM_COL32(0, 0, 0, 110));
        d->AddLine(v.To({0, km}), v.To({v.world, km}), IM_COL32(0, 0, 0, 110));
    }
    if (v.Metres(1000) >= 18)
    {
        char label[8];
        for (int k = 0; k * 1000 < v.world; k++)
        {
            snprintf(label, sizeof label, "%02d", k);
            const ImVec2 top = v.To({k * 1000.0f + 500, v.world});
            MapText(d, ImVec2(top.x - 6, top.y + 2), IM_COL32(230, 230, 210, 220), label);
            const ImVec2 left = v.To({0, k * 1000.0f + 500});
            MapText(d, ImVec2(left.x + 3, left.y - 7), IM_COL32(230, 230, 210, 220), label);
        }
    }
    d->AddRect(v.min, max, Dim);

    // sites: towns by size, hilltops as triangles; ours in blue
    const ImU32 place = IM_COL32(240, 236, 220, 255);
    for (const Site& site : s_state.sites)
    {
        const ImVec2 p = v.To(site.pos);
        const ImU32 col = site.owner == Side::West ? Friendly : place;
        if (site.kind == SiteKind::Hill)
        {
            d->AddTriangleFilled(ImVec2(p.x, p.y - 5), ImVec2(p.x - 5, p.y + 4), ImVec2(p.x + 5, p.y + 4),
                                 IM_COL32(0, 0, 0, 160));
            d->AddTriangle(ImVec2(p.x, p.y - 5), ImVec2(p.x - 5, p.y + 4), ImVec2(p.x + 5, p.y + 4), col, 1.5f);
        }
        else
        {
            const float r = site.kind == SiteKind::Capital ? 6.f : site.kind == SiteKind::City ? 5.f : 3.5f;
            d->AddCircleFilled(p, r + 1.5f, IM_COL32(0, 0, 0, 180));
            d->AddCircleFilled(p, r, col);
        }
        // a strategic point: a gold ring round it
        if (site.features)
        {
            d->AddCircle(p, 9, IM_COL32(0, 0, 0, 200), 0, 3.5f);
            d->AddCircle(p, 9, Accent, 0, 2);
        }
        MapText(d, ImVec2(p.x + 7, p.y - 8), col, site.name.c_str());
    }

    // the roads between the sites, and the enemy's front as far as intel
    // knows it: between neighbouring sites of his near ours, the gap (red:
    // closed, amber: a recon gets through, green: an attack does)
    for (const RoadLink& r : s_state.roads)
    {
        const Site* a = s_state.FindSite(r.a);
        const Site* b = s_state.FindSite(r.b);
        if (a && b)
        {
            d->AddLine(v.To(a->pos), v.To(b->pos), IM_COL32(170, 140, 90, 110), 1.f);
        }
    }
    {
        std::vector<const Site*> front;
        for (const Site& s : s_state.sites)
        {
            const Unit* g = s.owner == Side::East ? s_state.GarrisonOf(s.id) : nullptr;
            if (!g || !s_state.FindIntel(g->id))
            {
                continue;
            }
            const bool near = std::any_of(s_state.sites.begin(), s_state.sites.end(), [&](const Site& o)
                                          { return o.owner == Side::West && Distance(o.pos, s.pos) <= 2 * FrontReach; });
            if (near)
            {
                front.push_back(&s);
            }
        }
        for (size_t i = 0; i < front.size(); i++)
        {
            for (size_t j = i + 1; j < front.size(); j++)
            {
                const float dist = Distance(front[i]->pos, front[j]->pos);
                const Pos mid{(front[i]->pos.x + front[j]->pos.x) / 2, (front[i]->pos.z + front[j]->pos.z) / 2};
                // (neighbours only: no other of them nearer the middle)
                const bool between = std::any_of(front.begin(), front.end(), [&](const Site* k)
                                                 { return k != front[i] && k != front[j] && Distance(k->pos, mid) < dist / 2; });
                if (dist > 2 * FrontReach + 500 || between)
                {
                    continue;
                }
                const float gap = dist - 2 * FrontHold;
                const ImU32 col = gap < ReconGap   ? IM_COL32(230, 80, 70, 200)
                                  : gap < AttackGap ? IM_COL32(255, 176, 64, 220)
                                                    : IM_COL32(120, 230, 120, 220);
                const ImVec2 a = v.To(front[i]->pos), b = v.To(front[j]->pos);
                const float len = std::hypot(b.x - a.x, b.y - a.y);
                for (float t = 0; t < len; t += 8)
                {
                    const float t2 = std::min(len, t + (gap < ReconGap ? 8.f : 4.f));
                    d->AddLine(ImVec2(a.x + (b.x - a.x) * t / len, a.y + (b.y - a.y) * t / len),
                               ImVec2(a.x + (b.x - a.x) * t2 / len, a.y + (b.y - a.y) * t2 / len), col, 2);
                }
                if (gap >= ReconGap)
                {
                    char text[32];
                    snprintf(text, sizeof text, "gap %.1f km", gap / 1000);
                    const ImVec2 m = v.To(mid);
                    MapText(d, ImVec2(m.x + 4, m.y + 2), col, text);
                }
            }
        }
        // our supply convoys' routes (red where he knows of them)
        for (const Asset& a : OurAssets(s_state))
        {
            const Site* from = a.kind == AssetKind::Convoy ? s_state.FindSite(a.from) : nullptr;
            const Site* to = from ? s_state.FindSite(a.siteId) : nullptr;
            if (!to)
            {
                continue;
            }
            const ImU32 col = AssetKnown(s_state, a) ? IM_COL32(255, 128, 128, 200) : IM_COL32(128, 224, 255, 170);
            const ImVec2 p = v.To(from->pos), q = v.To(to->pos);
            const float len = std::hypot(q.x - p.x, q.y - p.y);
            for (float t = 10; t + 4 < len - 10; t += 9)
            {
                d->AddLine(ImVec2(p.x + (q.x - p.x) * t / len, p.y + (q.y - p.y) * t / len),
                           ImVec2(p.x + (q.x - p.x) * (t + 4) / len, p.y + (q.y - p.y) * (t + 4) / len), col, 1.5f);
            }
        }
        // his radar BRM-1Ks our recons reported
        for (const Radar& r : s_state.radars)
        {
            if (r.reported && RadarActive(s_state, r))
            {
                const ImVec2 p = v.To(r.pos);
                const ImU32 col = IM_COL32(255, 96, 96, 255);
                d->AddQuad(ImVec2(p.x, p.y - 6), ImVec2(p.x + 6, p.y), ImVec2(p.x, p.y + 6), ImVec2(p.x - 6, p.y), col, 2);
                MapText(d, ImVec2(p.x + 8, p.y - 6), col, "radar BRM-1K");
            }
        }
        // the field positions: ours (red where he knows of them), and his we know of
        for (const FieldPosition& f : s_state.positions)
        {
            const bool ours = f.side == Side::West;
            if (!ours && !f.known)
            {
                continue;
            }
            const ImVec2 p = v.To(f.pos);
            const ImU32 col = ours && !f.known ? Friendly : IM_COL32(255, 128, 128, 255);
            // (sandbags: a half ring, its round side to where it looks)
            const float a = f.facing / 57.29578f - 1.5707963f;
            d->PathArcTo(p, 6, a - 1.4f, a + 1.4f);
            d->PathStroke(IM_COL32(0, 0, 0, 200), 0, 4.f);
            d->PathArcTo(p, 6, a - 1.4f, a + 1.4f);
            d->PathStroke(col, 0, 2.f);
            if (v.Metres(1000) >= 40)
            {
                // (ours not set up fully yet: how far)
                const std::string label =
                    std::string(PositionName(f.kind)) +
                    (ours && f.ready < 1 ? " " + std::to_string(int(f.ready * 100 + 0.5f)) + "%" : std::string());
                MapText(d, ImVec2(p.x + 8, p.y - 6), col, label.c_str());
            }
        }
        // our assets at each site: how many, and how many of them he knows of
        {
            std::map<int, std::pair<int, int>> at; // site: assets, known
            std::pair<int, int> camp{0, 0};       // the HQ camp in the field
            for (const Asset& a : OurAssets(s_state))
            {
                if (a.field)
                {
                    camp.first++;
                    camp.second += AssetKnown(s_state, a) ? 1 : 0;
                    continue;
                }
                at[a.siteId].first++;
                at[a.siteId].second += AssetKnown(s_state, a) ? 1 : 0;
            }
            for (const auto& [id, n] : at)
            {
                if (const Site* s = s_state.FindSite(id))
                {
                    const ImVec2 p = v.To(s->pos);
                    char text[48];
                    snprintf(text, sizeof text, n.second ? "assets %d (%d known)" : "assets %d", n.first, n.second);
                    MapText(d, ImVec2(p.x + 7, p.y + 15), n.second ? IM_COL32(255, 128, 128, 255) : Friendly, text);
                }
            }
            if (camp.first)
            {
                const ImVec2 p = v.To(HqPos(s_state));
                const ImU32 col = camp.second ? IM_COL32(255, 128, 128, 255) : Friendly;
                d->AddRect(ImVec2(p.x - 5, p.y - 4), ImVec2(p.x + 5, p.y + 4), col, 0.f, 0, 2.f);
                d->AddLine(ImVec2(p.x - 5, p.y - 4), ImVec2(p.x - 5, p.y + 12), col, 2);
                MapText(d, ImVec2(p.x + 7, p.y - 6), col, camp.second ? "HQ camp (known)" : "HQ camp");
            }
        }
        // cut off: his garrisons (as intel knows them), our sites out of reach
        for (const Site& s : s_state.sites)
        {
            const Unit* g = s.owner == Side::East ? s_state.GarrisonOf(s.id) : nullptr;
            const bool theirs = g && g->morale < 1 && s_state.FindIntel(g->id);
            if (theirs || OutOfReach(s_state, s.id))
            {
                const ImVec2 p = v.To(s.pos);
                MapText(d, ImVec2(p.x + 7, p.y + 5), theirs ? IM_COL32(255, 176, 64, 255) : Friendly, "cut off");
            }
            // what it has been strengthened to: a bar for each level
            for (int k = 0; k < UpgradeOf(s_state, s.id); k++)
            {
                const ImVec2 p = v.To(s.pos);
                d->AddRectFilled(ImVec2(p.x - 7, p.y + 8 + 4 * k), ImVec2(p.x + 7, p.y + 10.5f + 4 * k), Friendly);
            }
        }
    }

    // what the West believes about the enemy, and our units
    SymbolPlacer placer{d, {}};
    for (const Site& site : s_state.sites)
    {
        placer.Name(v.To(site.pos), site.name);
    }
    auto clearOf = [&](ImVec2 want) { return placer.Clear(want); };
    for (const Intel& i : s_state.intel)
    {
        std::string label =
            i.low == i.high ? std::to_string(i.low) : std::to_string(i.low) + "-" + std::to_string(i.high);
        Symbol(d, clearOf(v.To(i.pos)), false, i.kind, EchelonFor(i.high), i.confidence < 0.6f, label);
    }
    if (const Unit* team = s_state.FindUnit(s_state.playerUnitId); team && s_state.landed)
    {
        Symbol(d, clearOf(v.To(team->pos)), true, UnitKind::Recon, EchelonFor(team->strength), false, "You");
    }

    // the commander's offensive: its way from our nearest site through its
    // objectives, numbered, to the strategic one
    if (s_state.offensive.target >= 0 && !s_state.offensive.stages.empty())
    {
        const ImU32 route = IM_COL32(255, 176, 64, 230);
        const Site* first = s_state.FindSite(s_state.offensive.stages.front());
        const Site* from = nullptr;
        for (const Site& s : s_state.sites)
        {
            if (first && s.owner == Side::West && (!from || Distance(s.pos, first->pos) < Distance(from->pos, first->pos)))
            {
                from = &s;
            }
        }
        ImVec2 last = from ? v.To(from->pos) : ImVec2();
        for (size_t k = 0; k < s_state.offensive.stages.size(); k++)
        {
            const Site* s = s_state.FindSite(s_state.offensive.stages[k]);
            if (!s)
            {
                continue;
            }
            const ImVec2 p = v.To(s->pos);
            if (from || k > 0)
            {
                d->AddLine(last, p, IM_COL32(0, 0, 0, 200), 4);
                d->AddLine(last, p, route, 2);
            }
            d->AddCircle(p, k + 1 == s_state.offensive.stages.size() ? 13.f : 11.f, route, 0, 2.5f);
            const std::string n = std::to_string(k + 1);
            MapText(d, ImVec2(p.x - 14, p.y + 8), route, n.c_str());
            last = p;
        }
    }

    // multi-prong attacks: ours (staging site and prongs), his once our
    // outposts have seen him massing
    auto prongs = [&](const CampaignState::ProngPlan& p, ImU32 col, const char* label)
    {
        const Site* staging = s_state.FindSite(p.staging);
        if (!staging)
        {
            return;
        }
        const ImVec2 a = v.To(staging->pos);
        d->AddCircle(a, 15, col, 0, 2.5f);
        MapText(d, ImVec2(a.x - 20, a.y + 16), col, label);
        for (int id : p.targets)
        {
            if (const Site* t = s_state.FindSite(id))
            {
                const ImVec2 b = v.To(t->pos);
                const float len = std::hypot(b.x - a.x, b.y - a.y);
                for (float k = 0; k + 6 < len; k += 12)
                {
                    d->AddLine(ImVec2(a.x + (b.x - a.x) * k / len, a.y + (b.y - a.y) * k / len),
                               ImVec2(a.x + (b.x - a.x) * (k + 6) / len, a.y + (b.y - a.y) * (k + 6) / len), col, 2);
                }
                d->AddCircle(b, 12, col, 0, 2);
            }
        }
    };
    prongs(s_state.westProng, Friendly, "our staging");
    if (s_state.eastProng.known)
    {
        prongs(s_state.eastProng, Hostile, "enemy massing");
    }

    if (offer)
    {
        const ImVec2 c = v.To(offer->centre);
        d->AddCircle(c, v.Metres(offer->boundary), Accent, 64, 1.5f);
        const ImVec2 a = v.To(offer->insertion), b = v.To(offer->objective);
        d->AddLine(a, b, Accent, 1.5f);
        d->AddCircleFilled(a, 5, Friendly);
        MapText(d, ImVec2(a.x + 7, a.y + 2), Friendly, offer->landing ? "LZ" : "Insertion");
        d->AddCircle(b, 9, Accent, 0, 2);
        MapText(d, ImVec2(b.x + 11, b.y + 2), Accent, "Objective");
    }
}

// The gear screen's filters for the campaign: what the armory has unlocked.
bool ArmoryWeapon(const char* weaponClass)
{
    return WeaponAllowed(s_state, weaponClass);
}

bool ArmoryKit(const char* kit)
{
    return KitAllowed(s_state, kit);
}

// A rank's insignia (the US Army's enlisted chevrons, gold on dark green)
// in the box at `at`, `size` high (0.8 of it wide).
void DrawInsignia(ImDrawList* d, ImVec2 at, float size, int rank)
{
    const ImU32 gold = IM_COL32(240, 205, 40, 255), green = IM_COL32(30, 70, 35, 255);
    const float w = size * 0.8f, cx = at.x + w / 2, x0 = at.x, x1 = at.x + w;
    const float bar = size * 0.09f;
    auto chevron = [&](float y)
    {
        const ImVec2 pts[] = {ImVec2(x0, y + size * 0.36f), ImVec2(cx, y), ImVec2(x1, y + size * 0.36f)};
        d->AddPolyline(pts, 3, green, ImDrawFlags_None, bar + size * 0.04f);
        d->AddPolyline(pts, 3, gold, ImDrawFlags_None, bar);
    };
    auto rocker = [&](float y)
    {
        ImVec2 pts[13];
        for (int i = 0; i <= 12; i++)
        {
            const float t = i / 12.0f;
            pts[i] = ImVec2(x0 + w * t, y + size * 0.16f * std::sin(t * 3.14159f));
        }
        d->AddPolyline(pts, 13, green, ImDrawFlags_None, bar + size * 0.04f);
        d->AddPolyline(pts, 13, gold, ImDrawFlags_None, bar);
    };
    const float top = at.y + bar;
    if (rank == 1)
    {
        // the Specialist's: a dark green shield, the eagle in gold
        ImVec2 shield[24];
        for (int i = 0; i < 12; i++)
        {
            const float a = 3.14159f * (1 - i / 11.0f);
            shield[i] = ImVec2(cx + std::cos(a) * w / 2, at.y + size * 0.3f - std::sin(a) * size * 0.25f);
        }
        for (int i = 0; i < 12; i++)
        {
            const float t = i / 11.0f;
            shield[12 + i] = ImVec2(x1 - w * t, at.y + size * 0.3f + size * 0.6f * std::sin(t * 3.14159f) * 0.5f +
                                                    size * 0.6f * (0.5f - std::fabs(t - 0.5f)));
        }
        d->AddConvexPolyFilled(shield, 24, green);
        d->AddCircleFilled(ImVec2(cx, at.y + size * 0.42f), size * 0.12f, gold);
        d->AddLine(ImVec2(cx - size * 0.28f, at.y + size * 0.3f), ImVec2(cx - size * 0.08f, at.y + size * 0.42f), gold,
                   size * 0.06f);
        d->AddLine(ImVec2(cx + size * 0.28f, at.y + size * 0.3f), ImVec2(cx + size * 0.08f, at.y + size * 0.42f), gold,
                   size * 0.06f);
        return;
    }
    const int chevrons = rank == 0 ? 1 : rank == 2 ? 2 : 3;
    const int rockers = rank == 0 ? 1 : rank == 4 ? 1 : rank == 5 ? 2 : 0;
    const float step = size * 0.17f;
    for (int c = 0; c < chevrons; c++)
    {
        chevron(top + c * step);
    }
    for (int r = 0; r < rockers; r++)
    {
        rocker(top + (chevrons - 1) * step + size * 0.4f + r * step);
    }
}

// The squad screen's header: the insignia, the rank and the player's name
// ("PFC Pityk"), his points toward the next rank.
void DrawRankHeader()
{
    const float size = ImGui::GetTextLineHeight() * 2.6f;
    const ImVec2 at = ImGui::GetCursorScreenPos();
    DrawInsignia(ImGui::GetWindowDrawList(), at, size, s_state.rank);
    ImGui::SetCursorScreenPos(ImVec2(at.x + size, at.y + size * 0.1f));
    std::string name = (const char*)Glob.header.playerName;
    if (!name.empty())
    {
        name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    }
    ImGui::SetWindowFontScale(1.3f);
    ImGui::TextColored(ImColor(IM_COL32(214, 178, 51, 255)), "%s %s", RankAbbrev(s_state.rank), name.c_str());
    ImGui::SetWindowFontScale(1.0f);
    ImGui::SetCursorScreenPos(ImVec2(at.x + size, ImGui::GetCursorScreenPos().y));
    if (s_state.rank < RankCount - 1)
    {
        ImGui::TextColored(ImColor(IM_COL32(140, 140, 140, 255)), "%d / %d toward %s", s_state.rankPoints,
                           RankThreshold(s_state.rank), RankAbbrev(s_state.rank + 1));
    }
    ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + size * 1.15f));
    ImGui::Separator();
    ImGui::Spacing();
}

bool ArmoryOption(const char* kit, const char* label, bool pistol)
{
    return OptionAllowed(s_state, label, kit ? kit : "", pistol);
}

// The roster: the gear screen starts each man on what he had last mission,
// and what he ends with there is kept (saved at once).
// --- the roster's squad -------------------------------------------------------


int SquadIdOf(int soldierId)
{
    auto it = s_soldierUnit.find(soldierId);
    const Person* man = it != s_soldierUnit.end() ? dyn_cast<Person>(it->second.GetLink()) : nullptr;
    return man && man->Brain() ? man->Brain()->ID() : 0;
}

int SoldierOfSquadId(int squadId)
{
    for (const auto& [id, unit] : s_soldierUnit)
    {
        const Person* man = dyn_cast<Person>(unit.GetLink());
        if (man && man->Brain() && man->Brain()->ID() == squadId)
        {
            return id;
        }
    }
    return -1;
}

// The soldier class a roster class goes out as.
const char* SoldierClass(const std::string& kit)
{
    return kit == "BlackOps" ? "SoldierWSaboteurDay" : kit == "Support" ? "SoldierWMG" : kit == "Specialist" ? "SoldierWLAW" : kit == "Sniper" ? "SoldierWSniper"
           : kit == "Medic" ? "SoldierWMedic"
           : kit == "Engineer" ? "SoldierWMiner"
                                                                                                    : "SoldierWB";
}

// The player's squad made the roster's fire teams: the leader the player's
// man; the others each a soldier of his class made beside him (those of the
// mission left out, or no longer on a team, gone), named, as good as his
// experience, in his fire team's colour.
void SyncSquad()
{
    AIGroup* group = s_playerGroup;
    Person* player = GWorld->PlayerOn();
    if (!group || !player)
    {
        return;
    }
    // the leader: the player
    const RosterEntry* leader = nullptr;
    for (const RosterEntry& r : s_state.roster)
    {
        leader = r.leader ? &r : leader;
    }
    // the others: gone unless out with a team
    std::set<const EntityAI*> keep;
    keep.insert(player);
    for (auto it = s_soldierUnit.begin(); it != s_soldierUnit.end();)
    {
        const RosterEntry* r = nullptr;
        for (const RosterEntry& e : s_state.roster)
        {
            r = e.id == it->first ? &e : r;
        }
        if (r && r->team > 0 && !r->leader && it->second && Alive(it->second))
        {
            keep.insert(it->second.GetLink());
            ++it;
        }
        else
        {
            it = s_soldierUnit.erase(it);
        }
    }
    // numbered by fire team (the owner 12-07): after the leader Alpha-1's men, then
    // Alpha-2's, then Alpha-3's; the squad made again when its numbers are not so
    std::vector<const RosterEntry*> order;
    for (int team = 1; team <= 3; team++)
    {
        for (const RosterEntry& r : s_state.roster)
        {
            if (r.team == team && !r.leader)
            {
                order.push_back(&r);
            }
        }
    }
    {
        const int playerId = player->Brain() ? player->Brain()->ID() : 1;
        int expect = 1;
        bool numbered = true;
        for (const RosterEntry* r : order)
        {
            expect += expect == playerId ? 1 : 0;
            auto it = s_soldierUnit.find(r->id);
            Person* man = it != s_soldierUnit.end() && keep.count(it->second.GetLink()) ? dyn_cast<Person>(it->second.GetLink())
                                                                                       : nullptr;
            AIUnit* unit = man ? man->Brain() : nullptr;
            numbered = numbered && unit && unit->ID() == expect;
            expect++;
        }
        if (!numbered)
        {
            for (const RosterEntry* r : order)
            {
                auto it = s_soldierUnit.find(r->id);
                if (it != s_soldierUnit.end())
                {
                    keep.erase(it->second.GetLink());
                    s_soldierUnit.erase(it);
                }
            }
        }
    }
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        AIUnit* unit = group->UnitWithID(id);
        if (unit && unit->GetPerson() && !keep.count(unit->GetPerson()))
        {
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(unit->GetPerson())));
            Exec("deleteVehicle gpcampman");
        }
    }
    if (leader)
    {
        s_soldierUnit[leader->id] = OLink<EntityAI>(player);
        player->GetInfo()._name = leader->name.c_str();
    }
    // the others out with a team: made where they are not yet, in team order
    const Vector3 at = player->Position();
    int n = 0;
    for (const RosterEntry* rp : order)
    {
        const RosterEntry& r = *rp;
        if (s_soldierUnit.count(r.id))
        {
            continue;
        }
        std::set<AIUnit*> before;
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            if (AIUnit* unit = group->UnitWithID(id))
            {
                before.insert(unit);
            }
        }
        const float a = 2.399963f * ++n;
        const Pos p = Nearest({at.X() + 3 * std::cos(a), at.Z() + 3 * std::sin(a)}, 30, StandingGround);
        ::CreateUnit(group, SoldierClass(r.kit), ToVector(p), "", SoldierSkill(r.missions), RankPrivate);
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            AIUnit* unit = group->UnitWithID(id);
            if (unit && !before.count(unit) && unit->GetPerson())
            {
                s_soldierUnit[r.id] = OLink<EntityAI>(unit->GetPerson());
                unit->GetPerson()->GetInfo()._name = r.name.c_str();
            }
        }
    }
    // names, skill, fire teams
    ClearTeams();
    for (const RosterEntry& r : s_state.roster)
    {
        auto it = s_soldierUnit.find(r.id);
        Person* man = it != s_soldierUnit.end() ? dyn_cast<Person>(it->second.GetLink()) : nullptr;
        AIUnit* unit = man ? man->Brain() : nullptr;
        if (!unit)
        {
            continue;
        }
        man->GetInfo()._name = r.name.c_str();
        // (his own face, where one has been made for him: CfgGRCharacters >>
        // faces[], pairs of a soldier's name and his CfgFaces class; the owner 12-02)
        if (const ParamEntry* chars = Pars.FindEntry("CfgGRCharacters"))
        {
            if (const ParamEntry* faces = chars->FindEntry("faces"); faces && faces->IsArray())
            {
                for (int f = 0; f + 1 < faces->GetSize(); f += 2)
                {
                    const RStringB who = (*faces)[f];
                    if (stricmp(who, r.name.c_str()) == 0)
                    {
                        const RStringB face = (*faces)[f + 1];
                        man->GetInfo()._face = face;
                        man->SetFace(face);
                        break;
                    }
                }
            }
        }
        if (!r.leader)
        {
            GWorld->GetGameState()->VarSet("gpcampman", GameValueExt(static_cast<Object*>(man)));
            Exec("gpcampman setSkill " + Num(SoldierSkill(r.missions)));
        }
        SetTeam(unit->ID() - 1, r.team == 2 ? TeamGreen : r.team == 3 ? TeamBlue : TeamRed);
    }
    ApplySquadWeaponLooks(group);
    s_team.clear();
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = group->UnitWithID(id))
        {
            s_team.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    LOG_INFO(Mission, "Campaign: the squad is the roster's {} men", s_team.size());
}

// Each roster soldier out's loadout, by his ID in the squad.
std::vector<WeaponSelect::Loadout> RosterLoadouts()
{
    std::vector<WeaponSelect::Loadout> loadouts;
    for (const RosterEntry& r : s_state.roster)
    {
        if (const int squadId = SquadIdOf(r.id); squadId > 0 && !r.weapons.empty())
        {
            loadouts.push_back({squadId, r.kit, r.weapons, r.counts});
        }
    }
    return loadouts;
}

// The gear screen's picks kept with the roster's soldiers.
void KeepRoster()
{
    const auto& picks = WeaponSelect::LastLoadouts();
    for (const WeaponSelect::Loadout& l : picks)
    {
        const int id = SoldierOfSquadId(l.id);
        for (RosterEntry& r : s_state.roster)
        {
            if (r.id == id)
            {
                r.weapons = l.weapons;
                r.counts = l.counts;
            }
        }
    }
    if (!picks.empty())
    {
        WriteSave();
        LOG_INFO(Mission, "Campaign: roster loadouts kept ({} men)", picks.size());
    }
}

bool ArmoryWeapon(const char* weaponClass);
bool ArmoryOption(const char* kit, const char* label);
bool ArmoryKit(const char* kit);
void DrawRankHeader();

// The roster as the gear screen shows it.
std::vector<WeaponSelect::RosterMan> RosterView()
{
    std::vector<WeaponSelect::RosterMan> men;
    for (const RosterEntry& r : s_state.roster)
    {
        men.push_back({r.id, r.name, r.kit, SoldierExperience(r.missions), r.team, r.leader, SquadIdOf(r.id)});
    }
    return men;
}

void OpenGear(int selectSquadId);

// A soldier added to a fire team or taken back on the gear screen: the picks
// kept, the squad changed, the screen open again on him.
void RosterAssign(int id, int team)
{
    if (!AssignTeam(s_state, id, team))
    {
        WeaponSelect::SetRosterNote("Your rank allows " + std::to_string(MaxTeam(s_state.rank)) +
                                    " men out: take one back first.");
        return;
    }
    WeaponSelect::ApplyAndClose();
    KeepRoster();
    SyncSquad();
    WriteSave();
    OpenGear(SquadIdOf(id));
}

// The gear screen's other squads (an SFC's): each fire team's type and
// option, the options not yet bought with their price and a Buy button.
void DrawSupportKits(int count)
{
    ImGui::Spacing();
    ImGui::TextColored(ImColor(GreenTheme::Accent), "BRAVO / CHARLIE");
    const int teams = std::clamp(count, 1, 2);
    for (int t = 0; t < teams; t++)
    {
        ImGui::PushID(2000 + t);
        int& type = s_state.supportKit[t][0];
        int& option = s_state.supportKit[t][1];
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImColor(GreenTheme::Ink), "%s", FireTeamCallsign(t).c_str());
        ImGui::SameLine(80);
        ImGui::SetNextItemWidth(110);
        const char* types[TeamTypeCount];
        for (int k = 0; k < TeamTypeCount; k++)
        {
            types[k] = TeamTypeName(TeamType(k));
        }
        static int pickType[2] = {-1, -1}, pickOption[2] = {-1, -1};
        int shownType = pickType[t] >= 0 ? pickType[t] : type;
        if (ImGui::Combo("##type", &shownType, types, TeamTypeCount))
        {
            pickType[t] = shownType;
            pickOption[t] = 0;
        }
        const std::vector<const char*>& options = TeamOptions(TeamType(shownType));
        int shownOption = std::clamp(pickOption[t] >= 0 ? pickOption[t] : option, 0, int(options.size()) - 1);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(170);
        std::vector<std::string> labels;
        for (int o = 0; o < int(options.size()); o++)
        {
            const int price = TeamOptionPrice(s_state, TeamType(shownType), o);
            labels.push_back(std::string(options[o]) + (price > 0 ? " (" + std::to_string(price) + ")" : ""));
        }
        if (ImGui::BeginCombo("##option", labels[shownOption].c_str()))
        {
            for (int o = 0; o < int(labels.size()); o++)
            {
                if (ImGui::Selectable(labels[o].c_str(), o == shownOption))
                {
                    pickType[t] = shownType;
                    pickOption[t] = o;
                    shownOption = o;
                }
            }
            ImGui::EndCombo();
        }
        // owned: the squad's kit; not yet: bought first
        if (TeamOptionOwned(s_state, TeamType(shownType), shownOption))
        {
            if (type != shownType || option != shownOption)
            {
                type = shownType;
                option = shownOption;
                WriteSave();
            }
            pickType[t] = pickOption[t] = -1;
        }
        else
        {
            ImGui::SameLine();
            const std::string why = s_state.requisition < TeamOptionPrice(s_state, TeamType(shownType), shownOption)
                                        ? "not enough requisition"
                                        : "";
            ImGui::BeginDisabled(!why.empty());
            if (ImGui::SmallButton("Buy"))
            {
                const std::string err = BuyTeamOption(s_state, TeamType(shownType), shownOption);
                if (err.empty())
                {
                    type = shownType;
                    option = shownOption;
                    pickType[t] = pickOption[t] = -1;
                    WriteSave();
                }
            }
            ImGui::EndDisabled();
            if (!why.empty())
            {
                ImGui::SameLine();
                ImGui::TextColored(ImColor(GreenTheme::Dim), "%s", why.c_str());
            }
        }
        ImGui::PopID();
    }
}

// (a special team's: its own weapons, all of them issued; its classes)
template <int Kind>
bool SpecialArmory(const char* weaponClass)
{
    return SpecialWeapon(Kind, weaponClass);
}
template <int Kind>
bool SpecialKit(const char* kit)
{
    return stricmp(kit, Kind == SniperPair ? "Sniper" : "BlackOps") == 0;
}

// The gear screen for the squad: the roster's teams, each man's loadout.
void OpenGear(int selectSquadId)
{
    if (const int special = s_state.between.rosterOut)
    {
        WeaponSelect::StartWith(RosterLoadouts());
        WeaponSelect::SetSquadHeader(DrawRankHeader);
        WeaponSelect::SetRoster(RosterView, RosterAssign, SpecialMen[special]);
        WeaponSelect::SetSquadNote([]() { return InsertionText(MissionInsertion(s_mission), TeamMen()); });
        WeaponSelect::SetSupportPanel(nullptr);
        WeaponSelect::SelectUnit(selectSquadId);
        WeaponSelect::OpenFor(s_playerGroup, special == SniperPair ? SpecialArmory<SniperPair> : SpecialArmory<SpecialForces>, nullptr,
                              special == SniperPair ? SpecialKit<SniperPair> : SpecialKit<SpecialForces>, true);
        WeaponSelect::SetDoneLabel("Back to the plan");
        return;
    }
    WeaponSelect::StartWith(RosterLoadouts());
    WeaponSelect::SetSquadHeader(DrawRankHeader);
    WeaponSelect::SetRoster(RosterView, RosterAssign, MaxTeam(s_state.rank));
    WeaponSelect::SetSquadNote([]() { return InsertionText(MissionInsertion(s_mission), TeamMen()); });
    WeaponSelect::SetSupportPanel(s_state.rank >= TeamKitRank && s_mission.friendlySupport > 0
                                     ? +[]() { DrawSupportKits(s_mission.friendlySupport / FireTeam); }
                                     : nullptr);
    WeaponSelect::SelectUnit(selectSquadId);
    WeaponSelect::OpenFor(s_playerGroup, ArmoryWeapon, ArmoryOption, nullptr);
    WeaponSelect::SetDoneLabel("Back to the plan");
}

// --- between turns, on the island's map (the owner 12-29: BetweenTurns.hpp) ---

bool s_offersStale = false;              // something done has changed what is on offer
std::vector<std::string> s_betweenLines; // what the last thing done came to
bool s_areaPick = false, s_areaPlaced = false; // picking an area for the battery; one is picked
Pos s_areaAt;

// Something done between turns: what it came to, kept, the offers worked out again.
void BetweenDone(std::vector<std::string> lines)
{
    for (const std::string& line : lines)
    {
        LOG_INFO(Mission, "Campaign: {}", line);
    }
    s_betweenLines = std::move(lines);
    s_offersStale = true;
    WriteSave();
}

// A button that has the battery fire on `at`: a town there, with its people, is
// asked about first, with what it will cost.
bool FireButton(const std::string& label, Pos at)
{
    bool go = false;
    const std::string warning = TownWarning(s_state, at);
    if (ImGui::SmallButton(label.c_str()))
    {
        go = warning.empty();
        if (!go)
        {
            ImGui::OpenPopup("##townfire");
        }
    }
    if (ImGui::BeginPopup("##townfire"))
    {
        ImGui::PushTextWrapPos(ImGui::GetFontSize() * 26);
        ImGui::TextColored(ImColor(Hostile), "%s", warning.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Fire all the same"))
        {
            go = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    return go;
}

// The area picked: what is known of there, what it costs, and the order.
void DrawAreaFire()
{
    ImGui::TextColored(ImColor(Accent), "ARTILLERY ON AN AREA");
    ImGui::PushTextWrapPos();
    if (!s_areaPlaced)
    {
        ImGui::TextColored(ImColor(Text), "Click the area on the map. The battery's range is the large circle.");
    }
    else
    {
        ImGui::TextColored(ImColor(Text), "Grid %s, everything within %d m.", GridText(s_areaAt).c_str(), int(AreaFireReach));
        const std::vector<std::string> targets = AreaFireTargets(s_state, s_areaAt);
        for (const std::string& t : targets)
        {
            ImGui::TextColored(ImColor(Hostile), "    %s", t.c_str());
        }
        if (targets.empty())
        {
            ImGui::TextColored(ImColor(Dim), "    We know of nothing there.");
        }
        ImGui::TextColored(ImColor(Dim), "The better we know where they are, the more it does. It weakens and shakes a garrison and never "
                                         "takes the place; whoever is left is on alert.");
        std::string why;
        if (AreaFireAvailable(s_state, s_areaAt, &why))
        {
            if (const std::string warning = TownWarning(s_state, s_areaAt); !warning.empty())
            {
                ImGui::TextColored(ImColor(Hostile), "%s", warning.c_str());
            }
            if (ImGui::Button(("Fire (" + std::to_string(AreaFireCost) + " requisition)").c_str()))
            {
                BetweenDone(AreaFireMission(s_state, s_areaAt));
                s_areaPick = s_areaPlaced = false;
            }
            ImGui::SameLine();
        }
        else
        {
            ImGui::TextColored(ImColor(Hostile), "Not now: %s.", why.c_str());
        }
    }
    ImGui::PopTextWrapPos();
    if (ImGui::Button("Close"))
    {
        s_areaPick = s_areaPlaced = false;
    }
    ImGui::Separator();
}

// The special teams, the battery, the saboteurs and our sites' defences.
void DrawBetween()
{
    if (!s_state.landed || s_state.outcome != CampaignGoesOn ||
        !ImGui::CollapsingHeader("BETWEEN TURNS", ImGuiTreeNodeFlags_DefaultOpen))
    {
        return;
    }
    ImGui::PushTextWrapPos();
    ImGui::TextColored(ImColor(Text), "Operations points %d", s_state.between.points);
    ImGui::SameLine();
    ImGui::TextColored(ImColor(Dim), "(+%d a turn, more for sites taken and for intel). The enemy moves once your own mission is over.",
                       OpsPerTurn);
    for (const int kind : {int(SpecialForces), int(SniperPair)})
    {
        const std::string why = SpecialBlocked(s_state, kind);
        ImGui::TextColored(ImColor(why.empty() ? Friendly : Dim), "%s: %s", SpecialName(kind),
                           why.empty() ? ("ready, their missions are on the list (" + std::to_string(SpecialCost[kind]) + " points)").c_str()
                                       : why.c_str());
    }
    for (const std::string& line : s_betweenLines)
    {
        ImGui::TextColored(ImColor(Text), "%s", line.c_str());
    }
    ImGui::PopTextWrapPos();
    if (!s_areaPick && ImGui::Button("Artillery: pick an area"))
    {
        s_areaPick = true;
        s_areaPlaced = false;
        s_betweenLines.clear();
    }
    // one of the fire teams after the saboteurs, without him
    for (const Intel& i : std::vector<Intel>(s_state.intel))
    {
        const Unit* u = s_state.FindUnit(i.unitId);
        if (!u || u->kind != UnitKind::Spetsnaz || u->side != Side::East || u->strength <= 0)
        {
            continue;
        }
        ImGui::PushID(300000 + i.unitId);
        ImGui::TextColored(ImColor(Hostile), "Saboteurs near %s", GridText(i.pos).c_str());
        ImGui::SameLine();
        std::string why;
        const float chance = HuntChance(s_state, i.unitId, &why);
        if (chance >= 0)
        {
            const int id = i.unitId;
            if (ImGui::SmallButton(("Send " + FireTeamCallsign(HuntTeam) + " (" + std::to_string(int(std::lround(chance * 20)) * 5) +
                                    "%, " + std::to_string(SupportTeamCost) + " manpower)")
                                       .c_str()))
            {
                BetweenDone(SendHunters(s_state, id));
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("%s is then not there for your own mission this turn.", FireTeamCallsign(HuntTeam).c_str());
            }
        }
        else
        {
            ImGui::TextColored(ImColor(Dim), "%s", why.c_str());
        }
        ImGui::PopID();
    }
    // our sites' defences
    ImGui::TextColored(ImColor(Accent), "Defences of our sites (operations points)");
    for (const Site& site : s_state.sites)
    {
        if (site.owner != Side::West)
        {
            continue;
        }
        const int level = UpgradeOf(s_state, site.id);
        ImGui::PushID(400000 + site.id);
        ImGui::TextColored(ImColor(Friendly), "  %s", site.name.c_str());
        ImGui::SameLine(170);
        ImGui::TextColored(ImColor(level ? Text : Dim), "level %d", level);
        ImGui::SameLine(235);
        const std::string why = CannotUpgrade(s_state, site.id);
        if (level >= UpgradeLevels)
        {
            ImGui::TextColored(ImColor(Dim), "%s", why.c_str());
        }
        else
        {
            ImGui::BeginDisabled(!why.empty());
            const int id = site.id;
            static const char* const next[] = {"sandbags, 4 more men", "machine guns", "AT weapons, a mortar"};
            if (ImGui::SmallButton((std::string(next[level]) + " (" + std::to_string(UpgradeCost(level + 1)) + ")").c_str()))
            {
                UpgradeSite(s_state, id);
                BetweenDone({});
            }
            ImGui::EndDisabled();
            if (!why.empty())
            {
                ImGui::SameLine();
                ImGui::TextColored(ImColor(Dim), "%s", why.c_str());
            }
        }
        ImGui::PopID();
    }
}

// The armory on the campaign screen: each item with what it costs, bought
// with a click (saved at once), or why it cannot be yet.
// The island's strategic points: who holds each, what it gives.
void DrawStrategic()
{
    if (!ImGui::CollapsingHeader("STRATEGIC POINTS"))
    {
        return;
    }
    // the initiative: our multi-prong attack massing, his once seen
    auto prongText = [&](const CampaignState::ProngPlan& p, bool ours)
    {
        const Site* staging = s_state.FindSite(p.staging);
        if (!staging || (!ours && !p.known))
        {
            return;
        }
        std::string targets;
        for (int id : p.targets)
        {
            targets += (targets.empty() ? "" : " and ") + (s_state.FindSite(id) ? s_state.FindSite(id)->name : std::string("?"));
        }
        const int turns = std::max(0, p.readyTurn - s_state.turn);
        ImGui::TextColored(ImColor(ours ? Friendly : Hostile), "%s",
                           (ours ? "Our attack on " + targets + " massing at " + staging->name
                                 : "The enemy massing at " + staging->name + " to go at " + targets)
                               .c_str());
        ImGui::TextColored(ImColor(Dim), "    %s",
                           turns ? ("goes in " + std::string(turns == 1 ? "next turn" : "in " + std::to_string(turns) + " turns") +
                                    (ours ? ": keep him off " + staging->name : ": strike " + staging->name + " first to break it up"))
                                       .c_str()
                                 : "goes in now");
    };
    prongText(s_state.westProng, true);
    prongText(s_state.eastProng, false);
    // the HQ assets lost: what it does, and for how long
    auto effect = [&](bool on, int until, const char* text, bool ours)
    {
        if (on)
        {
            ImGui::TextColored(ImColor(ours ? Hostile : Friendly), "%s (%d more turn%s)", text, until - s_state.turn,
                               until - s_state.turn == 1 ? "" : "s");
        }
    };
    effect(WestRadioDown(s_state), s_state.westRadioDownUntil, "Our command post lost: no radio reports from our outposts", true);
    effect(WestReinforceSlow(s_state), s_state.westReinforceSlowUntil, "Our command track lost: replacements halved", true);
    if (s_state.hqReady < 1)
    {
        ImGui::TextColored(ImColor(Hostile), "Our HQ camp %s: %d%% set up%s", HqReplacements(s_state) < 1 ? "hit by a Scud" : "has moved",
                           int(s_state.hqReady * 100 + 0.5f),
                           HqReplacements(s_state) < 1 ? ", fewer replacements, no attack on two fronts" : ", no attack on two fronts yet");
    }
    effect(EastRadioDown(s_state), s_state.eastRadioDownUntil, "His command post lost: his radio net down", false);
    effect(EastReinforceSlow(s_state), s_state.eastReinforceSlowUntil, "His command track lost: his reinforcements slowed",
           false);
    effect(s_state.turn < s_state.eastScudDownUntil, s_state.eastScudDownUntil, "His Scud destroyed: no Scud strikes",
           false);
    // his HQ assets: where we know them to be, and the battery's fire mission
    {
        ImGui::TextColored(ImColor(Accent), "Enemy HQ assets");
        int shown = 0;
        for (const Asset& a : EnemyAssets(s_state))
        {
            if (!EnemyAssetKnown(s_state, a))
            {
                continue;
            }
            shown++;
            const Site* s = s_state.FindSite(a.siteId);
            std::string name = EnemyAssetName(a.kind);
            name[0] = char(std::toupper(name[0]));
            ImGui::TextColored(ImColor(Hostile), "    %s", name.c_str());
            ImGui::SameLine(260);
            ImGui::TextColored(ImColor(Dim), "%s", s ? s->name.c_str() : "");
            ImGui::SameLine(400);
            std::string why;
            ImGui::PushID(a.id);
            if (HqFireAvailable(s_state, a, &why))
            {
                if (FireButton("Fire mission (" + std::to_string(HqFireCost) + " requisition)", a.pos))
                {
                    BetweenDone(HqFireMission(s_state, a.id));
                }
            }
            else
            {
                ImGui::TextColored(ImColor(Dim), "fire mission: %s", why.c_str());
            }
            ImGui::PopID();
        }
        if (!shown)
        {
            ImGui::TextColored(ImColor(Dim), "    none located: recon his HQ and his bases");
        }
    }
    // the field positions: ours, what they do and how far they are set up; his we
    // know of, and the battery on them
    for (const Side side : {Side::West, Side::East})
    {
        int shown = 0;
        const bool ours = side == Side::West;
        int fire = -1;
        for (const FieldPosition& p : s_state.positions)
        {
            if (p.side != side || (!ours && !p.known))
            {
                continue;
            }
            if (!shown++)
            {
                ImGui::TextColored(ImColor(Accent), "%s", ours ? "Our field positions" : "Enemy field positions located");
            }
            std::string name = PositionName(p.kind);
            name[0] = char(std::toupper(name[0]));
            ImGui::TextColored(ImColor(ours ? Text : Hostile), "    %s", name.c_str());
            ImGui::SameLine(260);
            ImGui::TextColored(ImColor(Dim), "grid %s", GridText(p.pos).c_str());
            ImGui::SameLine(400);
            if (ours)
            {
                const std::string ready = ReadyText(p);
                ImGui::TextColored(ImColor(Dim), "%s%s%s%s", ready.c_str(), ready.empty() ? "" : "; ", PositionDoes(p.kind),
                                   p.known ? " (the enemy knows of it)" : "");
                continue;
            }
            std::string why;
            ImGui::PushID(200000 + p.id);
            if (PositionFireAvailable(s_state, p, &why))
            {
                if (FireButton("Fire mission (" + std::to_string(PositionFireCost) + " requisition)", p.pos))
                {
                    fire = p.id;
                }
            }
            else
            {
                ImGui::TextColored(ImColor(Dim), "fire mission: %s", why.c_str());
            }
            ImGui::PopID();
        }
        if (fire >= 0) // (it changes the list)
        {
            BetweenDone(PositionFireMission(s_state, fire));
        }
    }
    // his radar BRM-1Ks: those our recons reported, and the battery on them
    {
        int shown = 0;
        for (const Radar& r : s_state.radars)
        {
            if (!r.reported || !RadarActive(s_state, r))
            {
                continue;
            }
            if (!shown++)
            {
                ImGui::TextColored(ImColor(Accent), "Radar BRM-1Ks reported");
            }
            ImGui::TextColored(ImColor(Hostile), "    Radar BRM-1K");
            ImGui::SameLine(260);
            ImGui::TextColored(ImColor(Dim), "grid %s", GridText8(r.pos).c_str());
            ImGui::SameLine(400);
            std::string why;
            ImGui::PushID(100000 + r.id);
            if (RadarFireAvailable(s_state, r, &why))
            {
                if (ImGui::SmallButton(("Fire mission (" + std::to_string(HqFireCost) + " requisition)").c_str()))
                {
                    BetweenDone(RadarFireMission(s_state, r.id));
                    ImGui::PopID();
                    break; // (the list may have changed)
                }
            }
            else
            {
                ImGui::TextColored(ImColor(Dim), "fire mission: %s", why.c_str());
            }
            ImGui::PopID();
        }
    }
    // our assets, and which of them the enemy knows of (his saboteurs' targets)
    if (const std::vector<Asset> assets = OurAssets(s_state); !assets.empty())
    {
        ImGui::TextColored(ImColor(Accent), "Our assets");
        for (const Asset& a : assets)
        {
            const Site* s = a.field ? nullptr : s_state.FindSite(a.siteId);
            std::string name = AssetLabel(s_state, a);
            name[0] = char(std::toupper(name[0]));
            ImGui::TextColored(ImColor(Text), "    %s", name.c_str());
            ImGui::SameLine(260);
            ImGui::TextColored(ImColor(Dim), "%s", s ? s->name.c_str() : "");
            ImGui::SameLine(400);
            ImGui::TextColored(ImColor(AssetKnown(s_state, a) ? Hostile : Dim), "%s",
                               AssetKnown(s_state, a) ? "known to the enemy" : "not known");
        }
    }
    // the commander's offensive: planned (its objectives, the recons still
    // wanted), or why not yet
    if (const Site* target = s_state.FindSite(s_state.offensive.target))
    {
        std::string way;
        for (size_t k = 0; k < s_state.offensive.stages.size(); k++)
        {
            const Site* s = s_state.FindSite(s_state.offensive.stages[k]);
            way += (k ? ", " : "") + std::to_string(k + 1) + ". " + (s ? s->name : std::string("?"));
        }
        const size_t recons = OffensiveReconsNeeded(s_state).size();
        ImGui::TextColored(ImColor(IM_COL32(255, 176, 64, 255)), "Offensive on %s", target->name.c_str());
        ImGui::TextColored(ImColor(Text), "    %s", way.c_str());
        ImGui::TextColored(ImColor(Dim), "    %s", recons ? (std::to_string(recons) + (recons == 1 ? " objective wants" : " objectives want") +
                                                             " a recon first").c_str()
                                                          : "ready: on offer");
    }
    else if (s_state.landed)
    {
        const std::string why = OffensiveBlocked(s_state);
        ImGui::TextColored(ImColor(Dim), "No offensive yet: %s.",
                           why.empty() ? "no strategic objective within reach" : why.c_str());
    }
    static const std::pair<uint32_t, const char*> gives[] = {
        {FeatureAirfield, "two more helicopters for the side holding it"},
        {FeatureMilitaryBase, "+10 manpower a turn; heavier armour (to come)"},
        {FeaturePort, "+15 requisition, +5 manpower a turn"},
        {FeatureFuel, "heavier armour (to come)"},
        {FeatureHospital, "men lost cost 3 manpower, not 5"},
        {FeatureHighGround, "every garrison within 3 km observed each turn; artillery range (to come)"},
    };
    for (const Site& site : s_state.sites)
    {
        if (!site.features)
        {
            continue;
        }
        ImGui::TextColored(ImColor(site.owner == Side::West ? Friendly : Hostile), "%s", site.name.c_str());
        ImGui::SameLine(190);
        ImGui::TextColored(ImColor(Text), "%s", FeatureText(site.features).c_str());
        ImGui::SameLine(400);
        ImGui::TextColored(ImColor(Dim), "%s", site.owner == Side::West ? "ours" : "enemy");
        for (const auto& [flag, text] : gives)
        {
            if (site.features & flag)
            {
                ImGui::TextColored(ImColor(Dim), "    %s", text);
            }
        }
    }
}

// The roster: the task force's soldiers (out with the team or not), their
// experience, and recruits bought with requisition.
// (under its heading on the island's screen; in a tab of its own on the plan)
void DrawRoster(bool heading = true)
{
    if (heading && !ImGui::CollapsingHeader("ROSTER"))
    {
        return;
    }
    ImGui::TextColored(ImColor(Dim), "%d of %d men out with the team (your rank allows %d). Fire teams are set on "
                                     "the gear screen.",
                       TeamCount(s_state), MaxTeam(s_state.rank), MaxTeam(s_state.rank));
    for (const RosterEntry& r : s_state.roster)
    {
        ImGui::TextColored(ImColor(r.team > 0 ? Text : Dim), "%s", r.name.c_str());
        ImGui::SameLine(150);
        ImGui::TextColored(ImColor(Dim), "%s", r.kit.c_str());
        ImGui::SameLine(260);
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const float h = ImGui::GetTextLineHeight() * 0.5f;
        ImDrawList* d = ImGui::GetWindowDrawList();
        d->AddRectFilled(ImVec2(at.x, at.y + h * 0.5f), ImVec2(at.x + 80, at.y + h * 1.5f), IM_COL32(50, 50, 50, 255));
        d->AddRectFilled(ImVec2(at.x, at.y + h * 0.5f), ImVec2(at.x + 80 * SoldierExperience(r.missions), at.y + h * 1.5f),
                         Accent);
        ImGui::Dummy(ImVec2(84, h * 2));
        ImGui::SameLine();
        ImGui::TextColored(ImColor(Dim), "%d mission%s%s", r.missions, r.missions == 1 ? "" : "s",
                           r.leader ? ", leader" : r.team > 0 ? (", Alpha-" + std::to_string(r.team)).c_str() : "");
        if (const Patient* p = InHospital(s_state, r.id))
        {
            ImGui::SameLine();
            ImGui::TextColored(ImColor(Hostile), "wounded, %s", HospitalText(s_state, *p).c_str());
        }
    }
    ImGui::Spacing();
    if (s_state.between.rosterOut != SpecialNone)
    {
        return; // (a special team's: made up to strength on its own)
    }
    for (const char* kit : {"Rifleman", "Support", "Specialist", "Sniper", "Medic", "Engineer"})
    {
        const std::string why = CannotRecruit(s_state, kit);
        const std::string label = std::string("Recruit: ") + kit + " (" + std::to_string(RecruitCost(kit)) + ")";
        ImGui::BeginDisabled(!why.empty());
        if (ImGui::Button(label.c_str()))
        {
            Recruit(s_state, kit);
            WriteSave();
        }
        ImGui::EndDisabled();
        if (!why.empty())
        {
            ImGui::SameLine();
            ImGui::TextColored(ImColor(Dim), "%s", why.c_str());
        }
    }
}

// The air war: our helicopters, theirs as far as we know, our aircrew held.
void DrawAir()
{
    if (!ImGui::CollapsingHeader("AIR"))
    {
        return;
    }
    ImGui::TextColored(ImColor(Friendly), "Cobras with the task force: %d of %d", s_state.westAir,
                       AirCap(s_state, Side::West));
    ImGui::TextColored(ImColor(Hostile), "Enemy Hinds: about %d", s_state.eastAir);
    for (const Prisoners& p : s_state.prisoners)
    {
        const Site* site = s_state.FindSite(p.siteId);
        ImGui::TextColored(ImColor(Text), "%d of our aircrew held prisoner at %s (freed when it is taken)", p.count,
                           site ? site->name.c_str() : "an enemy site");
    }
    if (s_state.turn < s_state.eastAlertUntil)
    {
        ImGui::TextColored(ImColor(Dim), "The enemy is on alert from what its crews saw.");
    }
}

// The task force's teams by callsign: missions gone out on, men lost.
void DrawCasualties()
{
    if (!ImGui::CollapsingHeader("CASUALTIES"))
    {
        return;
    }
    if (s_state.teams.empty())
    {
        ImGui::TextColored(ImColor(Dim), "No missions yet.");
        return;
    }
    int total = 0;
    for (const TeamRecord& t : s_state.teams)
    {
        ImGui::TextColored(ImColor(Friendly), "%-10s", t.callsign.c_str());
        ImGui::SameLine(110);
        ImGui::TextColored(ImColor(t.lost > 0 ? Hostile : Text), "%d killed", t.lost);
        ImGui::SameLine(200);
        ImGui::TextColored(ImColor(Dim), "%d %s", t.missions, t.missions == 1 ? "mission" : "missions");
        total += t.lost;
    }
    ImGui::TextColored(ImColor(Dim), "%d killed in all; each replaced.", total);
    if (!s_state.hospital.empty())
    {
        const auto first = std::min_element(s_state.hospital.begin(), s_state.hospital.end(),
                                            [](const Patient& a, const Patient& b) { return a.back < b.back; });
        ImGui::TextColored(ImColor(Dim), "%d in hospital, the first %s.", int(s_state.hospital.size()),
                           HospitalText(s_state, *first).c_str());
    }
}

void DrawArmory(bool heading = true)
{
    if (!heading)
    {
        ImGui::TextColored(ImColor(Text), "Requisition %d", s_state.requisition);
    }
    else if (!ImGui::CollapsingHeader(("ARMORY (requisition " + std::to_string(s_state.requisition) + ")").c_str()))
    {
        return;
    }
    for (const ArmoryItem& item : Armory())
    {
        ImGui::PushID(item.id.c_str());
        const std::string why = CannotUnlock(s_state, item.id);
        const bool owned = Unlocked(s_state, item.id);
        ImGui::TextColored(ImColor(owned ? Friendly : Text), "%s", item.name.c_str());
        ImGui::SameLine();
        if (owned)
        {
            ImGui::TextColored(ImColor(Friendly), "(in the kit)");
        }
        else if (why.empty())
        {
            if (ImGui::SmallButton(("Requisition: " + std::to_string(item.cost)).c_str()) && Unlock(s_state, item.id))
            {
                WriteSave();
                LOG_INFO(Mission, "Campaign: armory: {} unlocked", item.id);
            }
        }
        else
        {
            ImGui::TextColored(ImColor(Dim), "%d (%s)", item.cost, why.c_str());
        }
        ImGui::PushTextWrapPos();
        ImGui::TextColored(ImColor(Dim), "%s", item.description.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopID();
    }
}

// The CAS request's form, over the map: target lines and their grids, the aircraft.
void DrawCas()
{
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x - 40, 680.f), 0), ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, GreenTheme::Panel);
    ImGui::Begin("##casrequest", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::SetWindowFontScale(1.3f);
    ImGui::TextColored(ImColor(Accent), "CAS REQUEST");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(ImColor(Dim), "Targets and their 6-figure grids; the aircraft takes its own priority targets "
                                     "near them first.");
    const Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    ImGui::Separator();
    int remove = -1;
    for (size_t r = 0; r < s_casRows.size(); r++)
    {
        CasRow& row = s_casRows[r];
        ImGui::PushID(int(r));
        ImGui::SetNextItemWidth(180);
        ImGui::Combo("##kind", &row.kind, CasKinds, CasKindCount);
        ImGui::SameLine();
        ImGui::TextColored(ImColor(Dim), "at");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        ImGui::InputTextWithHint("##grid", "grid", row.grid, 7, ImGuiInputTextFlags_CharsDecimal);
        ImGui::SameLine();
        if (player && ImGui::SmallButton("here"))
        {
            snprintf(row.grid, sizeof row.grid, "%s", GridText(ToPos(player->Position())).c_str());
        }
        ImGui::SameLine();
        if (s_casRows.size() > 1 && ImGui::SmallButton("remove"))
        {
            remove = int(r);
        }
        ImGui::PopID();
    }
    if (remove >= 0)
    {
        s_casRows.erase(s_casRows.begin() + remove);
    }
    if (s_casRows.size() < 5 && ImGui::SmallButton("Add a target"))
    {
        s_casRows.push_back({});
    }
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(Text), "Attack from");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(180);
    ImGui::Combo("##casfrom", &s_casFrom, CasFrom, CasFromCount);
    ImGui::SameLine();
    ImGui::TextColored(ImColor(Dim), "(keep it clear of us and of their AA)");
    ImGui::Separator();
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(Text), "Aircraft");
    for (int a = 0; a < CasAircraftCount; a++)
    {
        if (!((s_mission.casBought >> a) & 1))
        {
            continue;
        }
        const bool used = (s_casUsed >> a) & 1;
        ImGui::SameLine();
        ImGui::BeginDisabled(used);
        ImGui::RadioButton(CasName(CasAircraft(a)), &s_casPick, a);
        ImGui::EndDisabled();
    }
    if (!s_casError.empty())
    {
        ImGui::TextColored(ImColor(Hostile), "%s", s_casError.c_str());
    }
    ImGui::Separator();
    if (ImGui::Button("Send", ImVec2(120, 0)))
    {
        SendCas();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        CloseCas();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    GreenTheme::Pop();
}

// The call for fire's form, over the map.
void DrawFire()
{
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x - 40, 620.f), 0), ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, GreenTheme::Panel);
    ImGui::Begin("##callforfire", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::SetWindowFontScale(1.3f);
    ImGui::TextColored(ImColor(Accent), s_fireMortar ? "MORTAR FIRE MISSION" : "CALL FOR FIRE");
    ImGui::SetWindowFontScale(1.0f);
    const int left = s_fireMortar ? MortarLeft() : s_fireLeft;
    ImGui::TextColored(ImColor(Dim), "%s: %d fire mission%s left.",
                       s_fireMortar ? (!SiteFires() ? "Delta, the mortar team" : s_siteMortar.own ? "The site's mortar" : "The mortar pit") : "Steel Rain, the battery at the base", left,
                       left == 1 ? "" : "s");
    ImGui::Separator();
    const Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(Text), "Target grid");
    ImGui::SameLine(140);
    ImGui::SetNextItemWidth(140);
    ImGui::InputTextWithHint("##firegrid", "6 or 8 figures", s_fireGrid, sizeof s_fireGrid,
                             ImGuiInputTextFlags_CharsDecimal);
    if (player)
    {
        ImGui::SameLine();
        ImGui::TextColored(ImColor(Dim), "you are at %s", GridText8(ToPos(player->Position())).c_str());
    }
    ImGui::TextColored(ImColor(Dim), "6 figures: area fire on the 100 m square. 8 figures: precision on the 10 m one.");
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(Text), "Round");
    ImGui::SameLine(140);
    ImGui::RadioButton("HE", &s_fireRound, int(Round::HE));
    ImGui::SameLine();
    ImGui::RadioButton("Smoke", &s_fireRound, int(Round::Smoke));
    ImGui::SameLine();
    ImGui::RadioButton("Illumination", &s_fireRound, int(Round::Illumination));
    // Danger Close: said for them, when our men are near
    FireMission preview;
    std::string why;
    if (PlanFireMission(s_fireGrid, Round(s_fireRound), FriendPositions(), preview, why))
    {
        ImGui::TextColored(ImColor(preview.dangerClose ? Hostile : Dim), "%s: %d rounds%s",
                           preview.precision ? "Precision" : "Area fire", preview.rounds,
                           preview.dangerClose ? ". DANGER CLOSE: our men are within 600 m." : ".");
    }
    if (!s_fireError.empty())
    {
        ImGui::TextColored(ImColor(Hostile), "%s", s_fireError.c_str());
    }
    ImGui::Separator();
    if (ImGui::Button("Send", ImVec2(120, 0)))
    {
        SendFire();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", ImVec2(120, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        CloseFire();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    GreenTheme::Pop();
}

// The recon report's form, over the map: a line for each thing seen (what,
// how many, the grid square), sent or put away.
void DrawReport()
{
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x / 2, io.DisplaySize.y / 2), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(std::min(io.DisplaySize.x - 40, 720.f), 0), ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, GreenTheme::Panel);
    ImGui::Begin("##reconreport", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::SetWindowFontScale(1.3f);
    ImGui::TextColored(ImColor(Accent), "RECON REPORT");
    ImGui::SetWindowFontScale(1.0f);
    const Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    ImGui::TextColored(ImColor(Dim), "What you saw, how many, and where: a 6-figure grid, as on the map (034071).");
    if (player)
    {
        ImGui::TextColored(ImColor(Dim), "You are at %s. The objective is at %s.",
                           GridText(ToPos(player->Position())).c_str(), GridText(s_mission.objective).c_str());
    }
    if (!s_report.empty())
    {
        ImGui::TextColored(ImColor(Friendly), "A report of %d lines is in: sending again replaces it.",
                           int(s_report.size()));
    }
    ImGui::Separator();
    const char* kinds[ReportKindCount];
    for (int k = 0; k < ReportKindCount; k++)
    {
        kinds[k] = ReportKindName(ReportKind(k));
    }
    int remove = -1;
    for (size_t r = 0; r < s_reportRows.size(); r++)
    {
        ReportRow& row = s_reportRows[r];
        ImGui::PushID(int(r));
        ImGui::SetNextItemWidth(230);
        ImGui::Combo("##kind", &row.kind, kinds, ReportKindCount);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        if (ImGui::InputInt("##count", &row.count))
        {
            row.count = std::clamp(row.count, 1, 99);
        }
        ImGui::SameLine();
        ImGui::TextColored(ImColor(Dim), "at");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        ImGui::InputTextWithHint("##grid", "grid", row.grid, 7, ImGuiInputTextFlags_CharsDecimal);
        ImGui::SameLine();
        if (player && ImGui::SmallButton("here"))
        {
            snprintf(row.grid, sizeof row.grid, "%s", GridText(ToPos(player->Position())).c_str());
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("remove"))
        {
            remove = int(r);
        }
        ImGui::PopID();
    }
    if (remove >= 0)
    {
        s_reportRows.erase(s_reportRows.begin() + remove);
    }
    if (s_reportRows.size() < 10 && ImGui::Button("Add a line"))
    {
        s_reportRows.push_back({});
    }
    if (!s_reportError.empty())
    {
        ImGui::TextColored(ImColor(Hostile), "%s", s_reportError.c_str());
    }
    ImGui::Separator();
    ImGui::TextColored(ImColor(Dim), "A line for each group. A garrison patrol: its own square, or where you saw it. A "
                                     "roving patrol: within 500 m of its ground. A patrol camp pays too.");
    ImGui::TextColored(ImColor(Dim), "Infantry counts set the intel on what is there; each line roughly right (count "
                                     "and square) pays %d requisition.",
                       ReportReward);
    if (ImGui::Button("Send report") && !s_reportRows.empty())
    {
        SendReport();
    }
    ImGui::SameLine();
    if (ImGui::Button("Close"))
    {
        CloseReport();
    }
    ImGui::End();
    ImGui::PopStyleColor();
    GreenTheme::Pop();
}

// --- the campaign's cutscenes -------------------------------------------------
//
// What happened between missions, worth seeing (CampaignState::cutscenes,
// queued by the model as it happens: CutsceneKind), played one after another
// before the campaign screen opens. Each a script (gpcut_<kind>.sqs, written
// to the mission's folder when played): it builds what it shows, moves its
// camera, captions it, takes it all away again and sets gpcutdone; its music
// and an HQ radio call from here. (Scripts: the campaign's own update does
// not run while a camera effect is on; Draw watches for gpcutdone.)
float s_cutStart = 0;
void OpenScreen(); // (below)
void MakeOffers();
void BackToPlan();
constexpr float CutsceneTimeout = 75; // s: a script that never ends is given up on

// Shared by every cutscene: the black fade in and out, the camera made and
// taken away, what was made deleted (_o), gpcutdone set.
const char* const CutsceneOpen = R"(titleCut ["", "BLACK FADED", 0]
showCinemaBorder true
_o = []
_bx = gpcutx
_bz = gpcutz
_c = "camera" camCreate [gpcutc1x, gpcutc1z, gpcutc1h]
_c cameraEffect ["internal", "back"]
_c camSetFOV 0.7
gpcutcam = _c
gpcuttrack = objNull
)";
const char* const CutsceneClose = R"(titleCut ["", "BLACK OUT", 1.5]
~1.6
gpcuttrack = objNull
{deleteVehicle _x} forEach _o
player cameraEffect ["terminate", "back"]
camDestroy _c
showCinemaBorder false
titleCut ["", "BLACK IN", 1]
gpcutdone = true
)";

void WriteCutsceneScripts()
{
    const std::filesystem::path folder = std::filesystem::path((const char*)GetMissionDirectory());
    // The beachhead: Chinooks come in from the sea, set down; troops and stores
    // come off them; then the camp stands (a time-lapse: three shots, captions
    // for the hours gone by).
    std::ofstream(folder / "gpcut_beachhead.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_g = createGroup west
_h1 = "Ch47D" createVehicleFlying [gpcutfx, gpcutfz, 90]
_h2 = "Ch47D" createVehicleFlying [gpcutfx + 60, gpcutfz + 40, 100]
_o = _o + [_h1, _h2]
"SoldierWPilot" createUnit [[gpcutfx, gpcutfz, 0], _g, "gpcutp1 = this", 0.7, "LIEUTENANT"]
"SoldierWPilot" createUnit [[gpcutfx, gpcutfz, 0], _g, "gpcutp2 = this", 0.7, "SERGEANT"]
gpcutp1 moveInDriver _h1
gpcutp2 moveInDriver _h2
_o = _o + [gpcutp1, gpcutp2]
_h1 engineOn true
_h2 engineOn true
_h1 flyInHeight 60
_h2 flyInHeight 60
_h1 setVelocity [gpcutvx * 50, gpcutvz * 50, 0]
_h2 setVelocity [gpcutvx * 50, gpcutvz * 50, 0]
_h1 doMove [_bx, _bz, 0]
_h2 doMove [gpcutl2x, gpcutl2z, 0]
_c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h]
_c camSetTarget _h1
gpcuttrack = _h1
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [format ["%2 - Task Force Cobalt arrives at LZ %1.", gpcuttext, gpcutclock1], "PLAIN DOWN"]
~12
?gpcutg12: _c camSetPos [gpcutc2x, gpcutc2z, gpcutc2h]
_c camCommit 8
~8
titleCut ["", "BLACK OUT", 1]
~1.1
_h1 setPos [_bx, _bz, 0]
_h2 setPos [gpcutl2x, gpcutl2z, 0]
_h1 setVelocity [0, 0, 0]
_h2 setVelocity [0, 0, 0]
_h1 land "LAND"
_h2 land "LAND"
_t = createGroup west
_i = 0
#troops
"SoldierWB" createUnit [[_bx - 30 + _i * 3, _bz - 10, 0], _t, "gpcutm = this", 0.5, "PRIVATE"]
_o = _o + [gpcutm]
_i = _i + 1
?_i < 8: goto "troops"
{_x doMove [gpcutx - 20 + random 40, gpcutz - 50 + random 20, 0]} forEach units _t
_b1 = "ReammoBoxWest" createVehicle [_bx - 40, _bz - 15, 0]
_b2 = "ReammoBoxWest" createVehicle [_bx - 36, _bz - 16, 0]
_b3 = "Truck5tReammo" createVehicle [_bx + 30, _bz - 15, 0]
_o = _o + [_b1, _b2, _b3]
_c camSetPos [gpcutc3x, gpcutc3z, gpcutc3h]
_c camSetTarget [_bx - 10, _bz - 5, 2]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 1]
titleText [format ["%1 - Stores unloaded.", gpcutclock2], "PLAIN DOWN"]
~9
titleCut ["", "BLACK OUT", 1]
~1.1
{deleteVehicle _x} forEach [gpcutp1, gpcutp2, _h1, _h2]
_k = 0
#camp
_a = _k * 72
_tent = "Camp" createVehicle [_bx + 35 * (sin _a), _bz + 35 * (cos _a), 0]
_tent setDir _a
_o = _o + [_tent]
_k = _k + 1
?_k < 5: goto "camp"
_m = "MASH" createVehicle [_bx - 15, _bz + 20, 0]
_f1 = "Fortress1" createVehicle [_bx + 55, _bz - 40, 0]
_f2 = "Fortress2" createVehicle [_bx - 55, _bz - 40, 0]
_v1 = "M113" createVehicle [_bx + 10, _bz - 30, 0]
_v2 = "Truck5t" createVehicle [_bx - 25, _bz - 30, 0]
_o = _o + [_m, _f1, _f2, _v1, _v2]
_c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h]
_c camSetTarget [_bx, _bz, 0]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 1]
titleText [format ["%1 - Task Force Cobalt HQ operational.", gpcutclock3], "PLAIN DOWN"]
?gpcutg12: _c camSetPos [gpcutc2x, gpcutc2z, gpcutc2h]
_c camCommit 14
~14
)" << CutsceneClose;
    // Sabotage: what his saboteurs (or a Scud) left of an asset of ours, the
    // wreck burning, the camera going slowly round it.
    std::ofstream(folder / "gpcut_sabotage.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_w = gpcutcls createVehicle [_bx, _bz, 0]
_w setDammage 1
_j = "JeepWreck1" createVehicle [_bx + 12, _bz - 8, 0]
_f = "Fire" createVehicle [_bx - 6, _bz + 5, 0]
_o = _o + [_w, _j, _f]
?gpcutn != 1: goto "noscud"
_w2 = "Truck5t" createVehicle [_bx - 15, _bz + 12, 0]
_w2 setDammage 1
_o = _o + [_w2]
#noscud
_c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h]
_c camSetTarget [_bx, _bz, 1]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [gpcuttext, "PLAIN DOWN"]
?gpcutg12: _c camSetPos [gpcutc2x, gpcutc2z, gpcutc2h]
_c camCommit 14
~14
)" << CutsceneClose;
    // Vehicles brought in: armour driving up to the base in a column, or
    // helicopters flying in and setting down (gpcutn 0 armour, 1 aircraft;
    // gpcutcls/gpcutcls2 the vehicles, gpcutcrew their crews' class,
    // gpcutwest whose).
    std::ofstream(folder / "gpcut_vehicles.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(?gpcutwest: _g = createGroup west
?!gpcutwest: _g = createGroup east
_i = 0
#vehicle
_cls = gpcutcls
?_i == 1: _cls = gpcutcls2
_px = gpcutfx + _i * 25 * gpcutvz
_pz = gpcutfz - _i * 25 * gpcutvx
?gpcutn == 1: _v = _cls createVehicleFlying [_px, _pz, 70]
?gpcutn != 1: _v = _cls createVehicle [_px, _pz, 0]
gpcutcrew createUnit [[_px, _pz, 0], _g, "gpcutm = this", 0.7, "SERGEANT"]
gpcutm moveInDriver _v
_v engineOn true
?gpcutn == 1: _v flyInHeight 50
?gpcutn == 1: _v setVelocity [gpcutvx * 40, gpcutvz * 40, 0]
_v doMove [_bx + (_i - 1) * 20, _bz, 0]
_o = _o + [_v, gpcutm]
?_i == 0: _lead = _v
_i = _i + 1
?_i < 3: goto "vehicle"
_c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h]
_c camSetTarget _lead
gpcuttrack = _lead
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [gpcuttext, "PLAIN DOWN"]
~10
?gpcutg13: _c camSetPos [gpcutc3x, gpcutc3z, gpcutc3h]
_c camCommit 10
~10
?gpcutn == 1: _lead land "LAND"
~4
)" << CutsceneClose;
    // An aircraft down: the wreck burning in the crash site, its crew running
    // from it (gpcutcls the aircraft, gpcutcrew its crew, gpcutn how many,
    // gpcutwest whose).
    std::ofstream(folder / "gpcut_crash.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_w = gpcutcls createVehicle [_bx, _bz, 0]
_w setDammage 1
_f = "Fire" createVehicle [_bx + 4, _bz + 3, 0]
_o = _o + [_w, _f]
?gpcutwest: _g = createGroup west
?!gpcutwest: _g = createGroup east
_i = 0
#crew
gpcutcrew createUnit [[_bx + 10 + _i * 2, _bz + 8, 0], _g, "gpcutm = this", 0.6, "LIEUTENANT"]
gpcutm setBehaviour "CARELESS"
gpcutm setSpeedMode "FULL"
gpcutm setCaptive true
gpcutm doMove [_bx + 160 * gpcutvz + random 30, _bz - 160 * gpcutvx + random 30, 0]
_o = _o + [gpcutm]
?_i == 0: _lead = gpcutm
_i = _i + 1
?_i < gpcutn: goto "crew"
_c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h]
_c camSetTarget [_bx, _bz, 0]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [gpcuttext, "PLAIN DOWN"]
~6
_c camSetTarget _lead
gpcuttrack = _lead
?gpcutg13: _c camSetPos [gpcutc3x, gpcutc3z, gpcutc3h]
_c camCommit 10
~11
)" << CutsceneClose;
    // Prisoners brought into our camp: under guard, walking in to the MASH
    // tent (gpcutcls their class, gpcutn how many, gpcuttext who).
    std::ofstream(folder / "gpcut_prisoners.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_t = "Camp" createVehicle [_bx, _bz + 25, 0]
_o = _o + [_t]
_p = createGroup east
_e = createGroup west
_i = 0
#pow
gpcutcls createUnit [[_bx - 40 + _i * 2, _bz - 30, 0], _p, "gpcutm = this", 0.5, "PRIVATE"]
removeAllWeapons gpcutm
gpcutm setCaptive true
gpcutm setBehaviour "CARELESS"
gpcutm doMove [_bx + _i * 2, _bz + 18, 0]
_o = _o + [gpcutm]
?_i == 0: _lead = gpcutm
_i = _i + 1
?(_i < gpcutn) and (_i < 4): goto "pow"
"SoldierWB" createUnit [[_bx - 44, _bz - 32, 0], _e, "gpcuta = this", 0.6, "SERGEANT"]
"SoldierWB" createUnit [[_bx - 38, _bz - 34, 0], _e, "gpcutb = this", 0.6, "PRIVATE"]
gpcuta doMove [_bx - 3, _bz + 14, 0]
gpcutb doMove [_bx + 5, _bz + 14, 0]
_o = _o + [gpcuta, gpcutb]
_c camSetPos [gpcutc3x, gpcutc3z, gpcutc3h]
_c camSetTarget _lead
gpcuttrack = _lead
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [gpcuttext, "PLAIN DOWN"]
~16
)" << CutsceneClose;
    // His first counterattack massing, as our men at the site it is after see
    // it: through binoculars from our side (gpcutc1, by gpcutax/gpcutaz), its
    // men (gpcutn, up to 12) gathering where it forms up (gpcutx/gpcutz).
    std::ofstream(folder / "gpcut_counter.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_g = createGroup east
_i = 0
#man
_cls = "SoldierEB"
?_i == 2: _cls = "SoldierEMG"
?_i == 5: _cls = "SoldierELAW"
?_i == 8: _cls = "SoldierEMG"
_cls createUnit [[_bx - 15 + random 30, _bz - 15 + random 30, 0], _g, "gpcutm = this", 0.6, "PRIVATE"]
gpcutm setUnitPos "MIDDLE"
gpcutm setDir gpcutfacing
_o = _o + [gpcutm]
_i = _i + 1
?(_i < gpcutn) and (_i < 12): goto "man"
_c camSetTarget [_bx, _bz, 1]
gpcuttrack = objNull
_c camSetFOV 0.12
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [gpcuttext, "PLAIN DOWN"]
~10
_c camSetFOV 0.3
_c camCommit 6
~7
)" << CutsceneClose;
    // A strategic point or the capital taken: the taker's flag going up in it,
    // his men round it (gpcutwest the taker, gpcutcrew his soldiers' class,
    // gpcutn 1: the capital, more of them).
    std::ofstream(folder / "gpcut_site.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_f = "FlagCarrier" createVehicle [_bx, _bz, 0]
?gpcutwest: _f setFlagTexture "usa_vlajka.pac"
?!gpcutwest: _f setFlagTexture "rus_vlajka.pac"
_o = _o + [_f]
?gpcutwest: _g = createGroup west
?!gpcutwest: _g = createGroup east
_n = 6
?gpcutn == 1: _n = 12
_i = 0
#man
_a = _i * 360 / _n
gpcutcrew createUnit [[_bx + 9 * (sin _a), _bz + 9 * (cos _a), 0], _g, "gpcutm = this", 0.6, "PRIVATE"]
gpcutm setDir _a
_o = _o + [gpcutm]
_i = _i + 1
?_i < _n: goto "man"
_c camSetTarget [_bx, _bz, 5]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText [gpcuttext, "PLAIN DOWN"]
?gpcutg12: _c camSetPos [gpcutc2x, gpcutc2z, gpcutc2h]
_c camCommit 14
~14
)" << CutsceneClose;
    // General Guba: taken (gpcutn 1), led under guard to the helicopter that
    // takes him out; or dead (2), our men standing over him.
    std::ofstream(folder / "gpcut_guba.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_e = createGroup west
_p = createGroup east
"GeneralE" createUnit [[_bx, _bz, 0], _p, "gpcutg = this", 0.5, "COLONEL"]
removeAllWeapons gpcutg
gpcutg setCaptive true
_o = _o + [gpcutg]
"SoldierWB" createUnit [[_bx - 2, _bz - 2, 0], _e, "gpcuta = this", 0.6, "SERGEANT"]
"SoldierWB" createUnit [[_bx + 2, _bz - 2, 0], _e, "gpcutb = this", 0.6, "PRIVATE"]
_o = _o + [gpcuta, gpcutb]
?gpcutn == 2: goto "dead"
_h = "UH60" createVehicle [_bx + 25 * gpcutvz, _bz - 25 * gpcutvx, 0]
_o = _o + [_h]
gpcutg setBehaviour "CARELESS"
gpcutg doMove [_bx + 22 * gpcutvz, _bz - 22 * gpcutvx, 0]
gpcuta doMove [_bx + 20 * gpcutvz, _bz - 20 * gpcutvx, 0]
gpcutb doMove [_bx + 24 * gpcutvz, _bz - 24 * gpcutvx, 0]
_c camSetTarget gpcutg
gpcuttrack = gpcutg
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText ["General Guba, taken alive, is flown out under guard.", "PLAIN DOWN"]
?gpcutg12: _c camSetPos [gpcutc2x, gpcutc2z, gpcutc2h]
_c camCommit 14
~14
goto "end"
#dead
gpcutg setDammage 1
gpcuta setUnitPos "MIDDLE"
_c camSetPos [gpcutc3x, gpcutc3z, gpcutc3h]
_c camSetTarget [_bx, _bz, 0]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 2]
titleText ["General Guba is dead. The East has lost its commander.", "PLAIN DOWN"]
?gpcutg32: _c camSetPos [gpcutc2x, gpcutc2z, gpcutc2h]
_c camCommit 14
~14
#end
)" << CutsceneClose;
    // The war over (gpcutn: the outcome): won, our men and flag at the
    // capital (or the base), the camera rising over it; lost, the last of the
    // task force lifted out from the base by Chinook. An epilogue's lines.
    std::ofstream(folder / "gpcut_ending.sqs", std::ios::binary)
        << CutsceneOpen
        << R"(_g = createGroup west
?gpcutn == -1: goto "lost"
_f = "FlagCarrier" createVehicle [_bx, _bz, 0]
_f setFlagTexture "usa_vlajka.pac"
_o = _o + [_f]
_i = 0
#man
"SoldierWB" createUnit [[_bx + 12 * (sin (_i * 30)), _bz + 12 * (cos (_i * 30)), 0], _g, "gpcutm = this", 0.6, "PRIVATE"]
gpcutm setDir (_i * 30)
_o = _o + [gpcutm]
_i = _i + 1
?_i < 12: goto "man"
_v = "M2A2" createVehicle [_bx - 25, _bz - 20, 0]
_o = _o + [_v]
_c camSetPos [gpcutc3x, gpcutc3z, gpcutc3h]
_c camSetTarget [_bx, _bz, 4]
gpcuttrack = objNull
_c camCommit 0
titleCut ["", "BLACK IN", 3]
titleText [gpcuttext, "PLAIN DOWN"]
~8
?gpcutg31: _c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h + 60]
_c camCommit 16
~8
titleText [gpcutepilogue, "PLAIN DOWN"]
~9
goto "end"
#lost
_h = "Ch47D" createVehicle [_bx, _bz, 0]
_o = _o + [_h]
"SoldierWPilot" createUnit [[_bx, _bz, 0], _g, "gpcutp1 = this", 0.7, "LIEUTENANT"]
gpcutp1 moveInDriver _h
_o = _o + [gpcutp1]
_h engineOn true
_c camSetPos [gpcutc1x, gpcutc1z, gpcutc1h]
_c camSetTarget _h
gpcuttrack = _h
_c camCommit 0
titleCut ["", "BLACK IN", 3]
titleText [gpcuttext, "PLAIN DOWN"]
~6
_h flyInHeight 80
_h doMove [gpcutfx, gpcutfz, 0]
~8
titleText [gpcutepilogue, "PLAIN DOWN"]
~9
#end
)" << CutsceneClose;
}

// The cutscene cameras (the owner 11-28: the camera never clipping, what it films
// never blocked).
//
// Whether a camera at `p`, `camY` (above sea level), is clear: no object
// within 10 m of it whose top reaches its height (a building, a tree: it
// would be inside it), and it sees `target` (2 m up) over the ground and
// over every object between (but those right by the target, part of what is
// filmed).
bool CameraClear(Pos p, float camY, Pos target, float targetUp = 2)
{
    if (!GLandscape)
    {
        return true;
    }
    if (camY < GLandscape->SurfaceY(p.x, p.z) + 1.5f)
    {
        return false; // (in the ground)
    }
    const float targetY = GLandscape->SurfaceY(target.x, target.z) + targetUp;
    for (int i = 1; i < 16; i++)
    {
        const float t = i / 16.f;
        const float x = p.x + (target.x - p.x) * t, z = p.z + (target.z - p.z) * t;
        if (GLandscape->SurfaceY(x, z) + 1.5f >= camY + (targetY - camY) * t)
        {
            return false; // (a hill in the way)
        }
    }
    const float lineLen = std::max(1.f, Distance(p, target));
    const float grid = LandGrid;
    const float x0 = std::min(p.x, target.x) - 15, x1 = std::max(p.x, target.x) + 15;
    const float z0 = std::min(p.z, target.z) - 15, z1 = std::max(p.z, target.z) + 15;
    for (int cz = std::max(0, int(z0 / grid)); cz <= std::min(LandRange - 1, int(z1 / grid)); cz++)
    {
        for (int cx = std::max(0, int(x0 / grid)); cx <= std::min(LandRange - 1, int(x1 / grid)); cx++)
        {
            const ObjectList& list = GLandscape->GetObjects(cz, cx);
            for (int o = 0; o < list.Size(); o++)
            {
                const Object* obj = list[o];
                if (!obj || obj->GetType() != Primary || !obj->GetShape())
                {
                    continue;
                }
                const Pos q = ToPos(obj->Position());
                const float radius = obj->GetShape()->BoundingSphere();
                const float top = obj->Position().Y() + obj->GetShape()->Max().Y();
                // (round the camera: inside it)
                if (Distance(q, p) < 10 + radius * 0.5f && top > camY - 2)
                {
                    return false;
                }
                // (on the line of sight)
                const float t = ((q.x - p.x) * (target.x - p.x) + (q.z - p.z) * (target.z - p.z)) / (lineLen * lineLen);
                if (t <= 0 || t >= 1 || Distance(q, target) < 12)
                {
                    continue;
                }
                const Pos on{p.x + (target.x - p.x) * t, p.z + (target.z - p.z) * t};
                if (Distance(q, on) < radius && top > camY + (targetY - camY) * t)
                {
                    return false;
                }
            }
        }
    }
    return true;
}

// A camera's place looking at `target`: from `bearing` (degrees), `dist` m
// out and `height` m up, clear (CameraClear); else the next bearings round,
// 20 degrees at a time, either way; else from well above.
Pos CameraSpot(Pos target, float bearing, float dist, float height, float& outHeight, float targetUp = 2)
{
    outHeight = height;
    if (!GLandscape)
    {
        return {target.x - dist, target.z - dist};
    }
    for (float up : {height, height + 15, height + 40})
    {
        for (int k = 0; k < 18; k++)
        {
            const float b = (bearing + (k % 2 ? 1.f : -1.f) * 20.f * float((k + 1) / 2)) / 57.29578f;
            const Pos p{target.x + dist * std::sin(b), target.z + dist * std::cos(b)};
            if (CameraClear(p, GLandscape->SurfaceY(p.x, p.z) + up, target, targetUp))
            {
                outHeight = up;
                return p;
            }
        }
    }
    outHeight = height + 80; // (nothing clear: from high above)
    return {target.x + dist * std::sin(bearing / 57.29578f), target.z + dist * std::cos(bearing / 57.29578f)};
}

// Whether the camera can glide from `a` (`ha` m up) to `b` (`hb` m up)
// looking at `target`: every point of the way (every 4 m, 6 at least) clear
// (CameraClear). Not: the script holds the first shot still instead.
bool CameraGlideClear(Pos a, float ha, Pos b, float hb, Pos target)
{
    if (!GLandscape)
    {
        return true;
    }
    const float ya = GLandscape->SurfaceY(a.x, a.z) + ha, yb = GLandscape->SurfaceY(b.x, b.z) + hb;
    const int steps = std::max(6, int(Distance(a, b) / 4));
    for (int i = 1; i < steps; i++)
    {
        const float t = float(i) / steps;
        const Pos p{a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t};
        if (!CameraClear(p, ya + (yb - ya) * t, target))
        {
            return false;
        }
    }
    return true;
}

// One cutscene begun: its script's values, its music and radio call.
void StartCutscene(const Cutscene& given)
{
    // the beachhead where the base of operations stands: the level, open
    // ground by the woods near the landing's site (BaseCampAt), the second
    // Chinook on the open square beside the first's
    Cutscene c = given;
    Pos land2{c.pos.x + 50, c.pos.z + 30};
    if (c.kind == CutsceneKind::Beachhead)
    {
        const BaseCamp camp = BaseCampAt(given.pos);
        c.pos = camp.open;
        land2 = Away(camp.open, camp.line.edge, 45);
        for (const Pos& o : {Pos{c.pos.x + 50, c.pos.z}, Pos{c.pos.x - 50, c.pos.z}, Pos{c.pos.x, c.pos.z + 50},
                             Pos{c.pos.x, c.pos.z - 50}})
        {
            if (LandingGround(o))
            {
                land2 = o;
                break;
            }
        }
    }
    WriteCutsceneScripts();
    s_phase = Phase::Cutscene;
    s_cutStart = s_clock;
    // (from where: out from the middle of the island past the place, the
    // way in from the sea; and that way, as a direction)
    const float half = GLandscape ? float(LandSize) * 0.5f : 6400.f;
    float vx = c.pos.x - half, vz = c.pos.z - half;
    const float len = std::max(1.f, std::sqrt(vx * vx + vz * vz));
    vx /= len, vz /= len;
    const Pos from = {c.pos.x + vx * 1500, c.pos.z + vz * 1500};
    const bool west = c.side == Side::West;
    std::string script, cls = "Truck5t", cls2 = "Truck5t", crew = west ? "SoldierWB" : "SoldierEB", text = c.text;
    // Papa Bear's word over it: the call written for it (HqSays), or the stock
    // one. None of those that answer Alpha One: nobody has called.
    const char *radio = "", *own = "";
    switch (c.kind)
    {
        case CutsceneKind::Beachhead:
            script = "gpcut_beachhead.sqs";
            PlayMusic(MusicLanding, 7);
            own = "gp_hqcutlanding";
            radio = "GP_HqGreatWork";
            break;
        case CutsceneKind::Sabotage:
            script = "gpcut_sabotage.sqs";
            cls = c.detail == 1 ? "Truck5t" : "Truck5tReammo";
            if (c.detail != 1)
            {
                // (what was destroyed: its class, by its name)
                for (int k = 0; k < AssetKindCount; k++)
                {
                    if (c.text.find(AssetName(AssetKind(k))) != std::string::npos ||
                        c.text.find(std::string(AssetName(AssetKind(k))).substr(4)) != std::string::npos)
                    {
                        cls = AssetClass(AssetKind(k));
                    }
                }
                if (cls == "OfficerW" || cls == "ReammoBoxWest")
                {
                    cls = "Truck5tReammo"; // (a wreck to show)
                }
            }
            text = c.detail == 1 ? "Papa Bear: " + c.text + ". The damage is heavy."
                                 : "Papa Bear: enemy saboteurs destroyed " + c.text + ".";
            PlayMusic(MusicDefeat, 3);
            own = "gp_hqcutsabotage";
            break;
        case CutsceneKind::Vehicles:
            script = "gpcut_vehicles.sqs";
            if (c.detail == 1)
            {
                cls = west ? LiftClass() : "Mi17";
                cls2 = west ? "Cobra" : "Mi17";
                crew = west ? "SoldierWPilot" : "SoldierEPilot";
                text = west ? "Papa Bear: with " + c.text + "'s airfield ours, our helicopters move up to it."
                            : "The East has retaken " + c.text + "'s airfield: its helicopters are back.";
            }
            else
            {
                cls = west ? "M2A2" : "BMP";
                cls2 = west ? "M1Abrams" : "T72";
                crew = west ? "SoldierWCrew" : "SoldierECrew";
                text = west ? "Papa Bear: armour has come ashore for the squads, and is moving up to " + c.text + "."
                            : "His armour is moving up.";
            }
            PlayMusic(west ? MusicVictory : MusicDefeat, 5);
            own = !west ? "gp_hqcutenemyarmour" : c.detail == 1 ? "gp_hqcuthelis" : "gp_hqcutarmour";
            radio = west ? "GP_HqGreatWork" : "";
            break;
        case CutsceneKind::CrashSite:
            script = "gpcut_crash.sqs";
            cls = west ? (c.text.find("Black Hawk") != std::string::npos ? LiftClass() : "Cobra")
                       : (c.text.find("Hip") != std::string::npos ? "Mi17" : "Mi24");
            crew = west ? "SoldierWPilot" : "SoldierEPilot";
            text = west ? "Papa Bear: our " + c.text + " is down near " + GridText(c.pos) + ". The crew is alive and on the run."
                        : "An enemy " + c.text + " is down near " + GridText(c.pos) + ". Its crew is making for their lines.";
            PlayMusic(MusicAssaultStart, 11);
            own = west ? "gp_hqcutourcrash" : "gp_hqcuttheircrash";
            break;
        case CutsceneKind::Prisoners:
            script = "gpcut_prisoners.sqs";
            cls = c.text == "General Guba"                ? "GeneralE"
                  : c.text.find("aircrew") != std::string::npos ? "SoldierEPilot"
                  : c.text.find("Spetsnaz") != std::string::npos ? "SoldierESaboteur"
                                                                 : "SoldierEB";
            text = c.text == "General Guba" ? "General Guba is brought into our camp."
                                            : "Prisoners brought in: " + c.text + ".";
            PlayMusic(MusicReconDone, 13);
            own = "gp_hqcutprisoners";
            radio = "GP_HqGreatWork";
            break;
        case CutsceneKind::Counterattack:
            script = "gpcut_counter.sqs";
            text = "From " + c.text + ": enemy massing " + std::to_string(int(std::lround(Distance(c.at, c.pos) / 100.f) * 100)) + " m" + " out, " +
                   std::to_string(c.detail) + " men or so. A counterattack is coming.";
            PlayMusic(MusicAssaultStart, 17);
            own = "gp_hqcutcounter";
            break;
        case CutsceneKind::SiteFalls:
            script = "gpcut_site.sqs";
            crew = west ? "SoldierWB" : "SoldierEB";
            text = west ? (c.detail == 1 ? c.text + ", the capital, is ours." : c.text + " is ours.")
                        : (c.detail == 1 ? "The East has retaken " + c.text + ", the capital."
                                         : "The East has retaken " + c.text + ".");
            PlayMusic(west ? MusicVictory : MusicDefeat, 19);
            own = west ? "gp_hqcuttaken" : "gp_hqcutlost";
            radio = west ? "GP_HqGreatWork" : "";
            break;
        case CutsceneKind::Guba:
            script = "gpcut_guba.sqs";
            text = c.text;
            PlayMusic(MusicVictory, 23);
            radio = "GP_HqGreatWork";
            break;
        case CutsceneKind::Ending:
            script = "gpcut_ending.sqs";
            text = c.detail == CampaignLost ? "The task force is withdrawn from " + c.text + "."
                                            : std::string(CampaignResultTitle(c.detail)) + ". " + c.text + ".";
            PlayMusic(c.detail == CampaignLost ? MusicDefeat : MusicVictory, 29);
            own = c.detail == CampaignLost         ? "gp_hqenddefeat"
                  : c.detail == CampaignPartialWin ? "gp_hqendceasefire"
                                                   : "gp_hqendvictory";
            radio = c.detail == CampaignLost ? "" : "GP_HqGreatWork";
            break;
    }
    // the cameras (CameraSpot: never clipping, never blocked): two wide, from
    // either side, and one close; for his counterattack, from our site
    // looking at where it masses (through binoculars: the script's long lens)
    float h1 = 0, h2 = 0, h3 = 0;
    const bool wide = c.kind == CutsceneKind::Beachhead || c.kind == CutsceneKind::Ending ||
                      c.kind == CutsceneKind::Vehicles || c.kind == CutsceneKind::CrashSite;
    Pos c1 = CameraSpot(c.pos, 225, wide ? 110.f : 45.f, wide ? 30.f : 12.f, h1);
    const Pos c2 = CameraSpot(c.pos, 135, wide ? 110.f : 45.f, wide ? 30.f : 12.f, h2);
    const Pos c3 = CameraSpot(c.pos, 200, wide ? 45.f : 18.f, wide ? 8.f : 3.f, h3);
    if (c.kind == CutsceneKind::Counterattack)
    {
        const float toward = std::atan2(c.pos.x - c.at.x, c.pos.z - c.at.z) * 57.29578f;
        c1 = CameraSpot(c.at, toward + 180, 12, 3, h1); // (just behind our men, looking out)
    }
    const float facing = std::atan2(c.at.x - c.pos.x, c.at.z - c.pos.z) * 57.29578f;
    // (and whether each glide the scripts make between them stays clear all the
    // way: else that shot is held still)
    const bool g12 = CameraGlideClear(c1, h1, c2, h2, c.pos), g13 = CameraGlideClear(c1, h1, c3, h3, c.pos),
               g32 = CameraGlideClear(c3, h3, c2, h2, c.pos), g31 = CameraGlideClear(c3, h3, c1, h1 + 60, c.pos);
    // an epilogue's line (the ending)
    std::string epilogue;
    if (c.kind == CutsceneKind::Ending)
    {
        epilogue = c.detail == CampaignLost
                       ? "Command passes to another officer. The island stays in the East's hands, for now."
                   : c.detail == CampaignPartialWin
                       ? "A ceasefire is signed. The island is divided, the line where the fighting stopped."
                       : "The East's forces lay down their arms. The island is free, and the Ghosts go home.";
    }
    auto quoted = [](const std::string& s)
    {
        std::string q = "\"";
        for (char ch : s)
        {
            q += ch == '"' ? std::string("\"\"") : std::string(1, ch);
        }
        return q + "\"";
    };
    Exec("gpcutdone = false; gpcuttrack = objNull; gpcutcam = objNull; gpcutx = " + Num(c.pos.x) + "; gpcutz = " + Num(c.pos.z) + "; gpcutfx = " + Num(from.x) +
         "; gpcutfz = " + Num(from.z) + "; gpcutvx = " + Num(-vx) + "; gpcutvz = " + Num(-vz) +
         "; gpcutn = " +
         std::to_string(c.kind == CutsceneKind::Ending || c.kind == CutsceneKind::Guba ? c.detail : std::max(1, c.detail)) +
         "; gpcutwest = " + (west ? "true" : "false") + "; gpcutcls = " + quoted(cls) + "; gpcutcls2 = " + quoted(cls2) +
         "; gpcutcrew = " + quoted(crew) + "; gpcuttext = " + quoted(text) + "; gpcutepilogue = " + quoted(epilogue) +
         "; gpcutax = " + Num(c.at.x) + "; gpcutaz = " + Num(c.at.z) + "; gpcutfacing = " + Num(facing) +
         "; gpcutl2x = " + Num(land2.x) + "; gpcutl2z = " + Num(land2.z) +
         "; gpcutc1x = " + Num(c1.x) + "; gpcutc1z = " + Num(c1.z) + "; gpcutc1h = " + Num(h1) +
         "; gpcutc2x = " + Num(c2.x) + "; gpcutc2z = " + Num(c2.z) + "; gpcutc2h = " + Num(h2) +
         "; gpcutc3x = " + Num(c3.x) + "; gpcutc3z = " + Num(c3.z) + "; gpcutc3h = " + Num(h3) +
         "; gpcutg12 = " + (g12 ? "true" : "false") + "; gpcutg13 = " + (g13 ? "true" : "false") +
         // (the campaign's clock at each step of the beachhead: from an hour
         // after the assault ended to now)
         "; gpcutclock1 = " + quoted(ClockText(s_state, s_state.minutes - RestAfterAssault + 60)) +
         "; gpcutclock2 = " + quoted(ClockText(s_state, s_state.minutes - RestAfterAssault + 180)) +
         "; gpcutclock3 = " + quoted(ClockText(s_state, s_state.minutes)) +
         "; gpcutg32 = " + (g32 ? "true" : "false") + "; gpcutg31 = " + (g31 ? "true" : "false") +
         "; [] exec \"" + script + "\"");
    HqSays(own, radio);
    LOG_INFO(Mission, "Campaign: cutscene {} ({})", script, text);
}

// The queued cutscenes, one after another, then the campaign screen.
void NextCutsceneOrScreen()
{
    if (!s_state.cutscenes.empty())
    {
        const Cutscene c = s_state.cutscenes.front();
        s_state.cutscenes.erase(s_state.cutscenes.begin());
        WriteSave(); // (each seen once, whatever happens next)
        StartCutscene(c);
        return;
    }
    OpenScreen();
}

void UpdateCutscene()
{
    if (EvalBool("gpcutdone") || s_clock - s_cutStart > CutsceneTimeout)
    {
        if (!EvalBool("gpcutdone"))
        {
            Exec("player cameraEffect [\"terminate\", \"back\"]; showCinemaBorder false; titleCut [\"\", \"BLACK IN\", 1]");
            LOG_WARN(Mission, "Campaign: a cutscene ran too long; given up on");
        }
        NextCutsceneOrScreen();
        return;
    }
    // a shot following something moving (gpcuttrack: the Chinook flying in,
    // Guba walked out): four times a second, the line from the camera to it
    // as it is now checked (CameraClear); blocked, the camera cuts to a clear
    // place round it, or higher (the owner 11-28: what is filmed never blocked)
    static float nextLook = 0;
    if (s_clock < nextLook || !GLandscape || !EvalBool("!isNull gpcuttrack && !isNull gpcutcam"))
    {
        return;
    }
    nextLook = s_clock + 0.25f;
    const Pos cam{EvalFloat("getPos gpcutcam select 0"), EvalFloat("getPos gpcutcam select 1")};
    const float camH = EvalFloat("getPos gpcutcam select 2");
    const Pos subject{EvalFloat("getPos gpcuttrack select 0"), EvalFloat("getPos gpcuttrack select 1")};
    const float subjectUp = std::max(1.5f, EvalFloat("getPos gpcuttrack select 2") + 1.5f);
    if (CameraClear(cam, GLandscape->SurfaceY(cam.x, cam.z) + camH, subject, subjectUp))
    {
        return;
    }
    const float bearing = std::atan2(cam.x - subject.x, cam.z - subject.z) * 57.29578f;
    const float dist = std::clamp(Distance(cam, subject), 25.f, 150.f);
    float h = 0;
    const Pos spot = CameraSpot(subject, bearing + 20, dist, std::max(camH, 8.f), h, subjectUp);
    Exec("gpcutcam camSetPos [" + Num(spot.x) + ", " + Num(spot.z) + ", " + Num(h) + "]; gpcutcam camCommit 0");
    LOG_INFO(Mission, "Campaign: cutscene view of its subject blocked: cut to {:.0f} {:.0f}, {:.0f} m up", spot.x, spot.z, h);
}

// The training of whoever goes as a medic or an engineer without being one by his soldier class:
// the player, or a man whose class was picked on the gear screen.
void IssueKits()
{
    for (const auto& man : s_team)
    {
        Man* m = dyn_cast<Man>(man.GetLink());
        if (!m || !m->Brain())
        {
            continue;
        }
        const int id = m->Brain()->ID(), soldier = SoldierOfSquadId(id);
        std::string kit;
        for (const RosterEntry& r : s_state.roster)
        {
            kit = r.id == soldier ? r.kit : kit;
        }
        for (const WeaponSelect::Loadout& l : WeaponSelect::LastLoadouts())
        {
            kit = l.id == id && !l.kit.empty() ? l.kit : kit;
        }
        if (stricmp(kit.c_str(), "Medic") == 0 && !m->IsMedic())
        {
            m->MakeMedic();
        }
        if (stricmp(kit.c_str(), "Engineer") == 0)
        {
            m->MakeEngineer();
        }
    }
}

// The sample mission's tests (SampleTests), as it goes in.
void StartTests()
{
    s_testWounded = s_testVehicle = false;
    s_testGroundAt = -1;
    Casualty::SpareOutright(s_sample && s_tests.spare);
    if (!s_sample || s_tests.medic == 0)
    {
        return;
    }
    Man* medic = nullptr;
    for (const auto& man : s_team)
    {
        Man* m = dyn_cast<Man>(man.GetLink());
        const bool player = m && m == GWorld->PlayerOn();
        // (a squad mate: the first after him, who the wounded are not taken from)
        medic = m && !medic && player == (s_tests.medic == 1) ? m : medic;
    }
    if (medic)
    {
        medic->MakeMedic();
        LOG_INFO(Mission, "Campaign: sample: {} has the medic's bag", s_tests.medic == 1 ? "the player" : "a squad mate");
    }
}

// An M113 by the squad with a part or two broken, for an engineer.
void TestVehicle()
{
    const auto place = [](const char* cls, float turn, float out) -> Transport*
    {
        const Person* player = GWorld->PlayerOn();
        Ref<Entity> made = player && GLandscape ? NewNonAIVehicle(cls, nullptr) : nullptr;
        Transport* veh = dyn_cast<Transport>(made.GetRef());
        if (!veh)
        {
            return nullptr;
        }
        const Pos me{player->Position().X(), player->Position().Z()};
        const Pos at = Nearest({me.x + out * std::sin(turn), me.z + out * std::cos(turn)}, 60,
                               [](Pos p) { return StandingGround(p) && ClearOfObjects(p, 5); });
        Matrix4 transform;
        transform.SetIdentity();
        transform.SetPosition(Vector3(at.x, GLandscape->SurfaceYAboveWater(at.x, at.z), at.z));
        veh->PlaceOnSurface(transform);
        veh->SetTransform(transform);
        veh->Init(transform);
        GWorld->AddVehicle(veh);
        return veh;
    };
    Transport* broken = place("M113", 0.8f, 18);
    if (!broken)
    {
        LOG_WARN(Mission, "Campaign: sample: no damaged vehicle");
        return;
    }
    using FieldRepair::Part;
    broken->SetPartHit(Part::TrackL, 1);
    broken->SetPartHit(Part::GunnerSight, 1);
    if (s_tests.vehicle == 2)
    {
        broken->SetPartHit(Part::Engine, 1);
        place("Truck5tRepair", 1.6f, 30);
    }
    std::string list;
    for (const FieldRepair::Fault& f : broken->Faults())
    {
        list += std::string(list.empty() ? "" : ", ") + FieldRepair::PartName(f.part);
    }
    LOG_INFO(Mission, "Campaign: sample: a damaged M113 by the squad: {}", list);
    Hint("Test: a damaged M113 stands near you: " + list + ".");
}

// ... and while it runs: so many of the squad wounded once on the ground.
void UpdateTests()
{
    if (s_sample && !s_testVehicle && s_onGround && s_tests.vehicle > 0)
    {
        s_testVehicle = true;
        TestVehicle();
    }
    if (!s_sample || s_testWounded || !s_onGround)
    {
        return;
    }
    s_testGroundAt = s_testGroundAt < 0 ? s_clock : s_testGroundAt;
    if (s_clock < s_testGroundAt + TestWoundedAfter)
    {
        return;
    }
    s_testWounded = true;
    using namespace Casualty;
    const auto hit = [](Cause cause, Region region, Casualty::Side side, float power, const char* round)
    {
        Strike s;
        s.cause = cause;
        s.place = {region, side};
        s.hit = power;
        s.round = round;
        s.nearness = cause == Cause::Blast ? 0.3f : 0;
        return s;
    };
    // (the first the one most in need of a soldier's own tourniquet)
    const std::vector<Strike> wounds[] = {
        {hit(Cause::Bullet, Region::Thigh, Casualty::Side::Left, LargeCalibreHit, "7.62 mm"),
         hit(Cause::Bullet, Region::Forearm, Casualty::Side::Right, 8, "5.45 mm")},
        {hit(Cause::Bullet, Region::Chest, Casualty::Side::Right, 8, "5.45 mm")},
        {hit(Cause::Blast, Region::Abdomen, Casualty::Side::Middle, 10, "")},
    };
    const int want = WoundedCounts[s_tests.wounded];
    int down = 0;
    for (size_t i = s_team.size(); i > 0 && down < want; i--)
    {
        Man* man = dyn_cast<Man>(s_team[i - 1].GetLink());
        if (man && man != GWorld->PlayerOn() && !man->IsMedic() && Alive(man) && man->Wound(wounds[down]))
        {
            down++;
        }
    }
    if (want > 0)
    {
        LOG_INFO(Mission, "Campaign: sample: {} of the squad wounded, {} asked for", down, want);
        Hint(down == 0 ? std::string("Test: nobody could be wounded.")
                       : "Test: " + std::to_string(down) + (down == 1 ? " man" : " men") + " of your squad wounded near you.");
    }
}

// The Test tab of the sample mission's plan.
void DrawTests()
{
    ImGui::Spacing();
    ImGui::TextColored(ImColor(Accent), "THE TOWN");
    static const char* const garrisons[] = {"6 men", "12 men (a squad)", "24 men (a platoon)"};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (ImGui::Combo("Garrison", &s_sampleGarrison, garrisons, 3))
    {
        SetSampleGarrison(s_state, SampleGarrisons[s_sampleGarrison]);
        KeepPlan(s_state, s_offers[s_selected]); // (planned on as it was)
        WriteSave();
        s_offersStale = true;
    }
    ImGui::Spacing();
    ImGui::TextColored(ImColor(Accent), "THE MEDIC SYSTEM");
    static const char* const wounded[] = {"Nobody", "One: leg and arm", "Two: and a chest", "Three: and a blast"};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    ImGui::Combo("Wounded at the start", &s_tests.wounded, wounded, 4);
    static const char* const medics[] = {"The roster's medics", "You too", "A squad mate too"};
    static const char* const damaged[] = {"None", "A thrown track and a sight", "The engine too, with a repair truck"};
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    ImGui::Combo("Has the medic's bag", &s_tests.medic, medics, 3);
    ImGui::Checkbox("No hit kills our men at once", &s_tests.spare);
    ImGui::Spacing();
    ImGui::TextColored(ImColor(Accent), "THE ENGINEER");
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    ImGui::Combo("Damaged M113 near you", &s_tests.vehicle, damaged, 3);
    ImGui::PushTextWrapPos();
    ImGui::TextColored(ImColor(Dim), "It stands there from the start. An engineer beside it repairs it from the action menu; "
                                     "or send the squad's, with the command menu while looking at it. Be one yourself by your "
                                     "class on the gear screen.");
    ImGui::PopTextWrapPos();
    ImGui::Spacing();
    ImGui::PushTextWrapPos();
    ImGui::TextColored(ImColor(Dim), "The wounded go down 20 seconds after the squad is on the ground. Treat them, or send a man "
                                     "to, then call the MEDEVAC from the action menu or the radio. With the last box, hits that "
                                     "would kill leave a wounded man, in every team of ours; left untreated he still dies.");
    ImGui::PopTextWrapPos();
}

// The picked mission goes in: built and watched from now.
void StartRunning()
{
    s_nextCheck = s_clock + 2;
    s_nextWarning = 0;
    KeepStart(); // (a restart puts the campaign back as it is now)
    BuildMission();
    IssueKits();
    StartTests();
    // the mission's opening track
    const DateTime when = ClockAt(s_state, s_mission.start);
    const bool night = when.hour >= 20 || when.hour < 6;
    PlayMusic(s_mission.landing                       ? MusicLanding
              : s_mission.type == MissionType::Recon ? (night ? MusicNightRecon : MusicDayRecon)
                                                      : MusicAssaultStart,
              0);
}

// --- the mission planning screen ------------------------------------------------

// The offer's plan (the owner 12-28): where each team goes, worked out as
// BuildMission does it, the orders, and the ground round it as a picture of
// its own. Worked out again when the offer or what is sent with it changes.
struct PlanTeam
{
    std::string name;
    Pos at;
    bool woods = false;
    int view = 0; // of the objective (ViewOfObjective)
};
struct MissionPlan
{
    bool stale = false; // the teams' own plans have changed since
    int offerId = -1, support = -1, delta = -1; // what it was made for
    std::vector<PlanTeam> teams; // Bravo, Charlie: their step-off points
    bool deltaOverlooks = false; // Delta fires on the objective from deltaAt (the M2, the TOW)
    Pos deltaAt;
    int deltaView = 0;
    InsertionPlan ride;
    Orders orders;
    std::vector<Reinforcement> coming; // who may come to the objective's help
    bool escapes = false;              // ... and where its garrison runs, beaten
    Pos escape;
    Pos corner;         // the map's south-west corner
    float size = 0;     // ... and how far across, metres
    unsigned int texture = 0;
    // where the team goes in, as the teams' places were made for
    Pos insertion;
};
MissionPlan s_plan;
std::string s_planNote; // why the map's last click was no insertion point
enum class PlanTab
{
    Plan,
    Roster,
    Armory,
    Teams,
    Support,
    Test, // (the sample mission's)
};
PlanTab s_planTab = PlanTab::Plan; // the one open
// (automated tests: GP_TEST_PLANTOUR shows each tab of the plan for 4 s before
// GP_CAMPAIGN_AUTOSTART presses on)
float s_tourFrom = -1;
bool TourOver()
{
    return !getenv("GP_TEST_PLANTOUR") || (s_tourFrom >= 0 && Now() >= s_tourFrom + 4 * (int(PlanTab::Test) + 1));
}
ImGuiTabItemFlags TourTab(PlanTab tab)
{
    return !TourOver() && s_tourFrom >= 0 && int((Now() - s_tourFrom) / 4) == int(tab) ? ImGuiTabItemFlags_SetSelected : 0;
}
// On the Teams tab: whose plan, and what a click on the map sets for it.
int s_planTeam = 0;
enum class PlanTool
{
    Position,
    Waypoint,
    Start,
};
PlanTool s_planTool = PlanTool::Position;
bool s_planning = false; // the plan of s_offers[s_selected] is up (Phase::Choosing), not the island
bool s_geared = false;   // the squad's gear has been picked for it

void MakePlan(const MissionOffer& o)
{
    const int support = PlannedSupport(o), delta = o.m2Team ? o.deltaKind : -1;
    if (!s_plan.stale && s_plan.offerId == o.id && s_plan.support == support && s_plan.delta == delta &&
        Distance(s_plan.insertion, o.insertion) < 1)
    {
        return;
    }
    bool sameGround = s_plan.offerId == o.id && s_plan.texture;
    s_plan.stale = false;
    s_plan.insertion = o.insertion;
    s_plan.offerId = o.id;
    s_plan.support = support;
    s_plan.delta = delta;
    s_plan.teams.clear();
    s_plan.ride = MissionInsertion(o);
    MissionOffer going = o;
    going.friendlySupport = support;
    s_plan.orders = OrdersFor(s_state, going);
    if (support > 0 && o.type != MissionType::Defend)
    {
        std::vector<Pos> taken;
        int side = 0;
        for (int t = 0; t < std::max(1, support / FireTeam); t++)
        {
            Flank flank = TeamFlank(o, t, -side, taken);
            side = side == 0 ? flank.side : side;
            if (t < 2 && LandsHot(o) && TeamVehicle(o, t) < 0 && !o.teamPlan[t].placed && o.teamPlan[t].route.empty())
            {
                flank.at = Nearest({o.insertion.x + (t ? -120.f : 120.f), o.insertion.z}, 60, LandingGround); // (down with him, straight in)
                flank.woods = false;
            }
            if (t < 2 && TeamVehicle(o, t) >= 0)
            {
                flank.at = Nearest(flank.at, 150, VehicleGround);
                flank.woods = false;
            }
            taken.push_back(flank.at);
            s_plan.teams.push_back({FireTeamCallsign(t), flank.at, flank.woods, ViewOfObjective(flank.at, o.objective)});
        }
    }
    s_plan.deltaOverlooks = false;
    const Pos ground = GroundWayIn(o); // (Delta and the vehicles, not by air)
    if (o.m2Team)
    {
        const DeltaKind kind = DeltaKind(o.deltaKind);
        const bool vehicle = TeamVehicle(o, DeltaTeam) >= 0;
        s_plan.deltaOverlooks = vehicle || kind == DeltaKind::M2 || kind == DeltaKind::TOW;
        if (s_plan.deltaOverlooks)
        {
            // (it keeps clear of the fire teams, which are not there yet)
            std::vector<Squad> running;
            running.swap(s_squads);
            for (const PlanTeam& t : s_plan.teams)
            {
                Squad squad;
                squad.position = t.at;
                s_squads.push_back(std::move(squad));
            }
            s_plan.deltaAt = DeltaPosition(o, SupportByFirePosition(o.objective, ground));
            s_squads.swap(running);
            s_plan.deltaAt = vehicle ? Nearest(s_plan.deltaAt, 150, VehicleGround) : s_plan.deltaAt;
        }
        else
        {
            const bool mortar = kind == DeltaKind::Mortar;
            s_plan.deltaAt = DeltaPosition(
                o, Nearest(Away(ground, o.objective, mortar ? 300.f : 120.f), mortar ? 150.f : 100.f, StandingGround));
        }
    }
    s_plan.coming = ReinforcementsExpected(s_state, o);
    s_plan.escapes = EscapeRoute(s_state, o, s_plan.escape);
    s_plan.deltaView = o.m2Team ? ViewOfObjective(s_plan.deltaAt, o.objective) : 0;
    // the map: the mission's area, and everything the plan has in it, with room
    // round the objective to go in from any side of it
    float half = std::max(600.f, o.boundary);
    if (InsertionChoosable(o))
    {
        const float round = 1100;
        half = std::max({half, std::fabs(o.centre.x - o.objective.x) + round, std::fabs(o.centre.z - o.objective.z) + round});
    }
    auto cover = [&](Pos p)
    { half = std::max({half, std::fabs(p.x - o.centre.x) + 100, std::fabs(p.z - o.centre.z) + 100}); };
    cover(o.insertion);
    cover(o.objective);
    if (o.secondaryUnitId >= 0)
    {
        cover(o.secondary);
    }
    for (int id : o.stages)
    {
        if (const Site* s = s_state.FindSite(id))
        {
            cover(s->pos);
        }
    }
    half *= 1.08f;
    // (the insertion moved on it: the same map, unless it no longer takes it in)
    if (sameGround && half * 2 <= s_plan.size * 1.02f)
    {
        return;
    }
    s_plan.corner = {o.centre.x - half, o.centre.z - half};
    s_plan.size = 2 * half;
    if (s_plan.texture && s_freeTexture)
    {
        s_freeTexture(s_plan.texture);
    }
    s_plan.texture = 0;
    if (GLandscape && s_makeTexture)
    {
        s_plan.texture = s_makeTexture(MapPicture(s_plan.corner, s_plan.size, 10).data(), MapPixels, MapPixels);
    }
    LOG_INFO(Mission, "Campaign: plan of '{}': {:.0f} m across, {} fire teams, Delta {}", o.title, s_plan.size,
             s_plan.teams.size(), delta);
}

// A line from `a` to `b` with an arrow head, `dash` pixels on and off (0: solid);
// stops `shy` pixels short of b.
void PlanArrow(ImDrawList* d, ImVec2 a, ImVec2 b, ImU32 col, float width, float dash = 0, float shy = 18, bool head = true)
{
    const float len = std::hypot(b.x - a.x, b.y - a.y);
    if (len < shy + 6)
    {
        return;
    }
    const ImVec2 u((b.x - a.x) / len, (b.y - a.y) / len);
    const ImVec2 tip(b.x - u.x * shy, b.y - u.y * shy);
    const float end = len - shy - (head ? 8.f : 0.f);
    const ImU32 shadow = IM_COL32(0, 0, 0, 170);
    for (const auto& [c, w] : {std::pair<ImU32, float>{shadow, width + 2}, {col, width}})
    {
        for (float t = 0; t < end; t += dash > 0 ? 2 * dash : end)
        {
            const float t2 = dash > 0 ? std::min(end, t + dash) : end;
            d->AddLine(ImVec2(a.x + u.x * t, a.y + u.y * t), ImVec2(a.x + u.x * t2, a.y + u.y * t2), c, w);
        }
    }
    if (head)
    {
        const ImVec2 base(tip.x - u.x * 12, tip.y - u.y * 12);
        d->AddTriangleFilled(tip, ImVec2(base.x - u.y * 7, base.y + u.x * 7), ImVec2(base.x + u.y * 7, base.y - u.x * 7), shadow);
        d->AddTriangleFilled(ImVec2(tip.x - u.x, tip.y - u.y), ImVec2(base.x - u.y * 5, base.y + u.x * 5),
                             ImVec2(base.x + u.y * 5, base.y - u.x * 5), col);
    }
}

InsertBy MeansOfRide(Ride r)
{
    return r == Ride::Foot            ? InsertBy::Foot
           : r == Ride::Blackhawk     ? InsertBy::Helicopter
           : r == Ride::BlackhawkJump ? InsertBy::HelicopterJump
           : r == Ride::PlaneJump     ? InsertBy::PlaneJump
                                      : InsertBy::Vehicle;
}

// "M60A3" for the map, not "an M60A3".
std::string VehicleShort(int v)
{
    const std::string name = SquadVehicleName(SquadVehicle(v));
    return name.substr(name.find(' ') + 1);
}

// The mission area with the plan on it: our teams, their ways in and what each
// does there; the enemy as intel has him, and where he is expected to go.
void DrawPlanMap(const MapView& v, const MissionOffer& o)
{
    ImDrawList* d = ImGui::GetWindowDrawList();
    const ImVec2 max(v.min.x + v.size, v.min.y + v.size);
    if (s_plan.texture)
    {
        d->AddImage(static_cast<ImTextureID>(s_plan.texture), v.min, max);
    }
    else
    {
        d->AddRectFilled(v.min, max, IM_COL32(14, 18, 14, 255));
    }
    d->PushClipRect(v.min, max, true);
    const Pos far{v.origin.x + v.world, v.origin.z + v.world};
    auto shown = [&](Pos p, float margin = 0)
    { return p.x > v.origin.x - margin && p.z > v.origin.z - margin && p.x < far.x + margin && p.z < far.z + margin; };
    // the grid: every 100 m finely, every kilometre with its number
    const float island = GLandscape ? float(LandSize) : 12800.f;
    for (int k = std::max(0, int(std::ceil(v.origin.x / 100))); k * 100.f < std::min(far.x, island); k++)
    {
        const float x = v.To({k * 100.f, 0}).x;
        d->AddLine(ImVec2(x, v.min.y), ImVec2(x, max.y), IM_COL32(0, 0, 0, k % 10 ? 26 : 130));
    }
    for (int k = std::max(0, int(std::ceil(v.origin.z / 100))); k * 100.f < std::min(far.z, island); k++)
    {
        const float y = v.To({0, k * 100.f}).y;
        d->AddLine(ImVec2(v.min.x, y), ImVec2(max.x, y), IM_COL32(0, 0, 0, k % 10 ? 26 : 130));
    }
    char label[48];
    for (int k = std::max(0, int(v.origin.x / 1000)); k * 1000.f < std::min(far.x, island); k++)
    {
        snprintf(label, sizeof label, "%02d", k);
        MapText(d, ImVec2(v.To({k * 1000.f, 0}).x + 3, v.min.y + 2), IM_COL32(230, 230, 210, 220), label);
    }
    for (int k = std::max(0, int(v.origin.z / 1000)); k * 1000.f < std::min(far.z, island); k++)
    {
        snprintf(label, sizeof label, "%02d", k);
        MapText(d, ImVec2(v.min.x + 3, v.To({0, k * 1000.f}).y - 15), IM_COL32(230, 230, 210, 220), label);
    }

    // the mission area's edge
    d->AddCircle(v.To(o.centre), v.Metres(o.boundary), IM_COL32(0, 0, 0, 150), 96, 4);
    d->AddCircle(v.To(o.centre), v.Metres(o.boundary), Accent, 96, 1.5f);

    SymbolPlacer placer{d, {}};
    const ImU32 place = IM_COL32(240, 236, 220, 255);
    for (const Site& site : s_state.sites)
    {
        if (!shown(site.pos))
        {
            continue;
        }
        const ImVec2 p = v.To(site.pos);
        MapText(d, ImVec2(p.x + 14, p.y + 12), site.owner == Side::West ? Friendly : place, site.name.c_str());
        placer.Name(ImVec2(p.x + 7, p.y + 20), site.name);
    }

    // the enemy: his field positions and radars we know of, his units as intel
    // has them, and which way each is expected to move
    const ImU32 moves = IM_COL32(255, 96, 80, 235);
    for (const FieldPosition& f : s_state.positions)
    {
        const bool ours = f.side == Side::West;
        if ((!ours && !f.known) || !shown(f.pos))
        {
            continue;
        }
        const ImVec2 p = v.To(f.pos);
        const ImU32 col = ours ? Friendly : Hostile;
        const float a = f.facing / 57.29578f - 1.5707963f;
        d->PathArcTo(p, 9, a - 1.4f, a + 1.4f);
        d->PathStroke(IM_COL32(0, 0, 0, 200), 0, 5.f);
        d->PathArcTo(p, 9, a - 1.4f, a + 1.4f);
        d->PathStroke(col, 0, 2.5f);
        MapText(d, ImVec2(p.x + 12, p.y - 6), col, PositionName(f.kind));
    }
    for (const Radar& r : s_state.radars)
    {
        if (r.reported && RadarActive(s_state, r) && shown(r.pos))
        {
            const ImVec2 p = v.To(r.pos);
            d->AddQuad(ImVec2(p.x, p.y - 8), ImVec2(p.x + 8, p.y), ImVec2(p.x, p.y + 8), ImVec2(p.x - 8, p.y), Hostile, 2.5f);
            MapText(d, ImVec2(p.x + 11, p.y - 6), Hostile, "radar BRM-1K");
        }
    }
    const bool attack = o.type == MissionType::Assault || o.type == MissionType::Raid;
    for (const Intel& i : s_state.intel)
    {
        const Unit* u = s_state.FindUnit(i.unitId);
        if (!u || u->side != Side::East || u->strength <= 0)
        {
            continue;
        }
        const ImVec2 p = v.To(i.pos);
        const Site* guarded = u->guards >= 0 ? s_state.FindSite(u->guards) : nullptr;
        switch (u->kind)
        {
            case UnitKind::Patrol:
                // its road, there and back
                if (Distance(u->pos, u->route) > 1)
                {
                    PlanArrow(d, p, v.To(u->route), moves, 1.5f, 6, 4);
                    PlanArrow(d, p, v.To(u->pos), moves, 1.5f, 6, 4);
                }
                break;
            case UnitKind::Counterattack:
            case UnitKind::Scout:
                if (guarded && i.unitId != -1)
                {
                    PlanArrow(d, p, v.To(guarded->pos), moves, u->kind == UnitKind::Counterattack ? 4.f : 2.f, 9, 26);
                }
                break;
            case UnitKind::Spetsnaz:
                PlanArrow(d, p, v.To(u->route), moves, 2, 9, 26);
                break;
            case UnitKind::Reserve:
                PlanArrow(d, p, v.To(guarded ? guarded->pos : o.objective), moves, 3, 9, 26);
                break;
            default:
                break;
        }
        if (!shown(i.pos))
        {
            continue;
        }
        snprintf(label, sizeof label, i.low == i.high ? "%d" : "%d-%d", i.low, i.high);
        Symbol(d, placer.Clear(p), false, i.kind, EchelonFor(i.high), i.confidence < 0.6f, label);
    }

    // the objectives
    auto objective = [&](Pos at, const char* text)
    {
        const ImVec2 p = v.To(at);
        d->AddCircle(p, 22, IM_COL32(0, 0, 0, 190), 0, 5);
        d->AddCircle(p, 22, Accent, 0, 2.5f);
        MapText(d, ImVec2(p.x + 25, p.y - 7), Accent, text);
    };
    objective(o.objective, o.type == MissionType::Defend ? "Hold here" : o.type == MissionType::Recon ? "OBJ: observe" : "OBJ");
    for (size_t k = 1; k < o.stages.size(); k++)
    {
        const Site* from = s_state.FindSite(o.stages[k - 1]);
        const Site* s = s_state.FindSite(o.stages[k]);
        if (from && s)
        {
            PlanArrow(d, v.To(from->pos), v.To(s->pos), Friendly, 3, 0, 26);
            snprintf(label, sizeof label, "OBJ %d", int(k) + 1);
            objective(s->pos, label);
        }
    }
    if (o.secondaryUnitId >= 0)
    {
        const ImVec2 p = v.To(o.secondary);
        d->AddCircle(p, 16, Accent, 0, 1.5f);
        MapText(d, ImVec2(p.x + 19, p.y - 7), Accent, "secondary");
    }

    // who is likely to come to the garrison's help, and when after the first
    // shots; the way what is left of it will run (the mission goes by the same:
    // UpdateCollapse, UpdateRout)
    const ImU32 flees = IM_COL32(255, 190, 110, 235);
    // (a label on the part of the line the map shows)
    auto along = [&](Pos a, Pos b, float share)
    {
        float in0 = 1, in1 = 0;
        for (int k = 0; k <= 40; k++)
        {
            const float t = k / 40.f;
            if (shown({a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t}, -60))
            {
                in0 = std::min(in0, t);
                in1 = std::max(in1, t);
            }
        }
        const float t = in0 <= in1 ? in0 + (in1 - in0) * share : share;
        return v.To({a.x + (b.x - a.x) * t, a.z + (b.z - a.z) * t});
    };
    std::vector<ImVec4> tags; // (each clear of the others)
    auto tag = [&](ImVec2 at, ImU32 col, const std::string& text)
    {
        const ImVec2 size = ImGui::CalcTextSize(text.c_str());
        at.x = std::clamp(at.x + 10, v.min.x + 4, std::max(v.min.x + 4, max.x - size.x - 6));
        for (size_t k = 0; k < tags.size(); k++)
        {
            const ImVec4& o2 = tags[k];
            if (at.x < o2.z && at.x + size.x > o2.x && at.y < o2.w && at.y + size.y > o2.y)
            {
                at.y = o2.w + 3;
                k = size_t(-1); // (against all of them again)
            }
        }
        tags.push_back(ImVec4(at.x - 4, at.y - 1, at.x + size.x + 4, at.y + size.y + 1));
        d->AddRectFilled(ImVec2(at.x - 3, at.y - 1), ImVec2(at.x + size.x + 3, at.y + size.y + 1), IM_COL32(0, 0, 0, 170));
        d->AddText(at, col, text.c_str());
    };
    for (const Reinforcement& r : s_plan.coming)
    {
        PlanArrow(d, v.To(r.from), v.To(o.objective), moves, r.known ? 4.f : 2.f, r.known ? 0.f : 5.f, 26);
        tag(along(r.from, o.objective, 0.35f), moves, ReinforcementText(r));
    }
    if (s_plan.escapes)
    {
        // (a row of chevrons: no line of his or ours looks like it)
        const ImVec2 a = v.To(o.objective), b = v.To(s_plan.escape);
        const float len = std::max(1.f, std::hypot(b.x - a.x, b.y - a.y));
        const ImVec2 u((b.x - a.x) / len, (b.y - a.y) / len);
        for (float t = 32; t < std::min(len - 20, 2000.f); t += 15)
        {
            const ImVec2 c(a.x + u.x * t, a.y + u.y * t);
            const ImVec2 l(c.x - u.x * 7 - u.y * 7, c.y - u.y * 7 + u.x * 7), r(c.x - u.x * 7 + u.y * 7, c.y - u.y * 7 - u.x * 7);
            for (const auto& [col, w] : {std::pair<ImU32, float>{IM_COL32(0, 0, 0, 190), 4.5f}, {flees, 2.5f}})
            {
                d->AddLine(l, c, col, w);
                d->AddLine(r, c, col, w);
            }
        }
        tag(along(o.objective, s_plan.escape, 0.65f), flees, "beaten, they run this way");
    }

    // as near as he may go in, and on foot from which side
    if (InsertionChoosable(o))
    {
        const InsertBy by = o.insertBy != InsertBy::Suggested           ? o.insertBy
                                                                            : MeansOfRide(s_plan.ride.ride);
        const ImVec2 at = v.To(o.objective);
        const float r = v.Metres(InsertionNearest(o, by));
        const ImU32 line = IM_COL32(150, 210, 255, 130);
        if (by == InsertBy::Foot)
        {
            const Pos from = o.suggested ? o.suggestedInsertion : o.insertion;
            const float mid = std::atan2(-(from.z - o.objective.z), from.x - o.objective.x), turn = FootTurn / 57.29578f;
            d->PathArcTo(at, r, mid - turn, mid + turn);
            d->PathStroke(line, 0, 1.5f);
            const float far2 = v.Metres(InsertionFarthest);
            for (const float a : {mid - turn, mid + turn})
            {
                d->AddLine(ImVec2(at.x + r * std::cos(a), at.y + r * std::sin(a)),
                           ImVec2(at.x + far2 * std::cos(a), at.y + far2 * std::sin(a)), line, 1.f);
            }
        }
        else
        {
            d->AddCircle(at, r, line, 64, 1.5f);
        }
    }

    // ours: in by the insertion point, each team to its place, then the attack
    const ImVec2 in = v.To(o.insertion), obj = v.To(o.objective);
    if (o.boat || s_plan.ride.ride != Ride::Foot)
    {
        // (the ride in: from the sea, or from our side of it)
        const ImVec2 from = v.To(o.boat        ? o.seaward
                               : LandsHot(o) ? Away(GroundWayIn(o), o.insertion, 3300)
                                             : Away(o.insertion, o.objective, 3300));
        const float len = std::max(1.f, std::hypot(from.x - in.x, from.y - in.y)), show = std::min(len, 130.f);
        PlanArrow(d, ImVec2(in.x + (from.x - in.x) / len * show, in.y + (from.y - in.y) / len * show), in, Friendly, 2, 5, 20);
    }
    d->AddCircle(in, 12, IM_COL32(0, 0, 0, 190), 0, 5);
    d->AddCircle(in, 12, Friendly, 0, 2.5f);
    MapText(d, ImVec2(in.x + 15, in.y - 24), Friendly,
            o.boat ? "beach" : s_plan.ride.ride == Ride::Blackhawk ? "LZ" : RideJumps(s_plan.ride.ride) ? "drop zone" : "insertion");
    // (a way in by its waypoints, numbered; the team being planned in the accent colour)
    auto way = [&](Pos from, const TeamPlan& plan, Pos to, bool picked)
    {
        const ImU32 col = picked ? Accent : Friendly;
        ImVec2 a = v.To(from);
        int n = 0;
        for (const PlanPoint& w : plan.route)
        {
            const ImVec2 b = v.To(w.at);
            PlanArrow(d, a, b, col, 2, 6, 6, false);
            d->AddCircleFilled(b, 7, IM_COL32(0, 0, 0, 190));
            d->AddCircle(b, 7, col, 0, 1.5f);
            snprintf(label, sizeof label, "%d", ++n);
            const ImVec2 size = ImGui::CalcTextSize(label);
            d->AddText(ImVec2(b.x - size.x / 2, b.y - size.y / 2), col, label);
            a = b;
        }
        PlanArrow(d, a, v.To(to), col, 2, 6, 18);
    };
    // (fire onto either side of the objective)
    auto fire = [&](ImVec2 at)
    {
        const float len = std::max(1.f, std::hypot(obj.x - at.x, obj.y - at.y));
        const ImVec2 n(-(obj.y - at.y) / len * 20, (obj.x - at.x) / len * 20);
        const ImU32 col = IM_COL32(255, 214, 90, 220);
        d->AddLine(at, ImVec2(obj.x + n.x, obj.y + n.y), col, 1.5f);
        d->AddLine(at, ImVec2(obj.x - n.x, obj.y - n.y), col, 1.5f);
    };
    const bool planTeams = s_planTab == PlanTab::Teams && TeamsPlannable(o);
    for (size_t k = 0; k < s_plan.teams.size(); k++)
    {
        const PlanTeam& t = s_plan.teams[k];
        const ImVec2 at = v.To(t.at);
        const TeamPlan plan = TeamsPlannable(o) && k < 2 ? o.teamPlan[k] : TeamPlan();
        way(k < 2 && TeamVehicle(o, int(k)) >= 0 ? GroundWayIn(o) : o.insertion, plan, t.at, planTeams && s_planTeam == int(k));
        if (attack && plan.task == TeamTask::Suppress)
        {
            fire(at);
        }
        else if (attack && plan.task == TeamTask::Attack)
        {
            PlanArrow(d, at, obj, Friendly, 3, plan.role == TeamRole::SupportByFire ? 4.f : 0.f,
                      plan.role == TeamRole::SupportByFire ? std::max(26.f, v.Metres(200)) : 26.f);
        }
        if (plan.watch >= 0)
        {
            // the way it watches
            const float a = plan.watch / 57.29578f;
            const ImVec2 to(at.x + 60 * std::sin(a), at.y - 60 * std::cos(a));
            PlanArrow(d, at, to, Accent, 2, 0, 0);
        }
        const int vehicle = k < 2 ? TeamVehicle(o, int(k)) : -1;
        Symbol(d, placer.Clear(at), true, UnitKind::Infantry, Echelon::Team, false,
               vehicle >= 0 ? t.name + " (" + VehicleShort(vehicle) + ")" : t.name, vehicle >= 0);
    }
    if (o.m2Team)
    {
        const ImVec2 at = v.To(s_plan.deltaAt);
        const int vehicle = TeamVehicle(o, DeltaTeam);
        const TeamPlan& plan = o.teamPlan[DeltaTeam];
        if (vehicle >= 0)
        {
            way(GroundWayIn(o), plan, s_plan.deltaAt, planTeams && s_planTeam == DeltaTeam);
        }
        if (vehicle >= 0 ? attack && plan.task == TeamTask::Suppress : s_plan.deltaOverlooks)
        {
            fire(at);
        }
        else if (vehicle >= 0 && attack && plan.task == TeamTask::Attack)
        {
            PlanArrow(d, at, obj, Friendly, 3, plan.role == TeamRole::SupportByFire ? 4.f : 0.f, std::max(26.f, v.Metres(130)));
        }
        if (Pos start; DeltaStart(o, start))
        {
            way(start, o.teamPlan[DeltaTeam], s_plan.deltaAt, planTeams && s_planTeam == DeltaTeam);
            const ImVec2 from = v.To(start);
            d->AddCircle(from, 9, IM_COL32(0, 0, 0, 190), 0, 4);
            d->AddCircle(from, 9, Friendly, 0, 2);
            MapText(d, ImVec2(from.x + 12, from.y - 6), Friendly, "Delta in");
        }
        static const char* const what[DeltaKindCount] = {" (M2)", " (mortar)", " (Stingers)", " (TOW)"};
        Symbol(d, placer.Clear(at), true, UnitKind::Infantry, Echelon::Team, false,
               M2Callsign + (vehicle >= 0 ? " (" + VehicleShort(vehicle) + ")"
                                          : std::string(what[std::clamp(o.deltaKind, 0, DeltaKindCount - 1)])), vehicle >= 0);
    }
    // the player's team: straight at it on an attack, to watch it on a recon (and back)
    const bool recon = o.type == MissionType::Recon;
    if (o.type != MissionType::Defend)
    {
        PlanArrow(d, in, obj, Accent, recon ? 2.5f : 3.5f, recon ? 8.f : 0.f, recon ? 60.f : 26.f);
    }
    Symbol(d, placer.Clear(o.type == MissionType::Defend ? obj : in), true, recon ? UnitKind::Recon : UnitKind::Infantry,
           EchelonFor(TeamMen()), false, "Alpha (you)");
    d->PopClipRect();
    d->AddRect(v.min, max, Dim);
}

// Known air defences near the plan: no helicopter (the ground's own check).
bool PlanAirDefence(const MissionOffer& o)
{
    return GroundFor(o).airDefence;
}

// Whether the team can go in so at `p`, and why not ("": it can).
std::string InsertionGroundProblem(const MissionOffer& o, InsertBy by, Pos p)
{
    if (const std::string why = InsertionProblem(s_state, o, by, p); !why.empty())
    {
        return why;
    }
    if (by == InsertBy::Helicopter)
    {
        return LandingGround(p) ? "" : "No room for a Black Hawk to land there.";
    }
    if (!StandingGround(p))
    {
        return "Water, or too steep.";
    }
    if (by == InsertBy::HelicopterJump || by == InsertBy::PlaneJump)
    {
        // (they come down all round it)
        for (int k = 0; k < 8; k++)
        {
            if (!DryLand({p.x + 180 * std::sin(k * 0.785f), p.z + 180 * std::cos(k * 0.785f)}))
            {
                return "Too near the water to come down scattered.";
            }
        }
        return WoodsDistance(p, 80) < 60 ? "Woods: no place to come down by parachute." : "";
    }
    return by == InsertBy::Vehicle && WoodsDistance(p, 80) < 60 ? "Woods: no way in there for vehicles." : "";
}

// How the plan has him go in, the suggestion read as what it comes to.
InsertBy MeansOf(const MissionOffer& o)
{
    if (o.insertBy != InsertBy::Suggested)
    {
        return o.insertBy;
    }
    const Ride r = MissionInsertion(o).ride;
    return MeansOfRide(r);
}

// The nearest spot to `want` where he can go in so: false, none within reach.
bool FindInsertion(const MissionOffer& o, InsertBy by, Pos want, float reach, Pos& out)
{
    for (float r = 0; r <= reach; r += 25)
    {
        const int n = r > 0 ? std::max(8, int(r / 12)) : 1;
        for (int k = 0; k < n; k++)
        {
            const float a = 6.2831853f * k / n;
            const Pos p{want.x + r * std::sin(a), want.z + r * std::cos(a)};
            if (InsertionGroundProblem(o, by, p).empty())
            {
                out = p;
                return true;
            }
        }
    }
    return false;
}

// The plan changed: kept with the campaign, for the mission started again.
void PlanChanged(const MissionOffer& o)
{
    s_plan.stale = true;
    KeepPlan(s_state, o);
    WriteSave();
}

// The map clicked at `p`: he goes in there, or as near as he can.
void PlaceInsertion(MissionOffer& o, Pos p)
{
    const InsertBy by = MeansOf(o);
    Pos at;
    if (!FindInsertion(o, by, p, 75, at))
    {
        s_planNote = InsertionGroundProblem(o, by, p);
        return;
    }
    s_planNote.clear();
    KeepSuggestion(o);
    o.insertBy = by;
    MoveInsertion(o, at);
    LOG_INFO(Mission, "Campaign: insertion planned {} at {:.0f}, {:.0f}", InsertByName(by), at.x, at.z);
    PlanChanged(o);
}

// Why that vehicle is not to be had ("": it is).
std::string VehicleProblem(SquadVehicle v)
{
    return HaveVehicle(SquadVehicleClass(v)) ? CannotHaveVehicle(s_state, v) : "not in this build of the mod";
}

// The teams that go with it (0 Bravo, 1 Charlie, DeltaTeam).
std::vector<int> PlannableTeams(const MissionOffer& o)
{
    std::vector<int> teams;
    if (TeamsPlannable(o))
    {
        for (int t = 0; t < std::min(2, PlannedSupport(o) / FireTeam); t++)
        {
            teams.push_back(t);
        }
        if (o.m2Team)
        {
            teams.push_back(DeltaTeam);
        }
    }
    return teams;
}

std::string PlanTeamName(int team)
{
    return team == DeltaTeam ? std::string(M2Callsign) : FireTeamCallsign(team);
}

// Where the plan has the team wait.
Pos PlanTeamAt(const MissionOffer& o, int team)
{
    return team == DeltaTeam ? s_plan.deltaAt : team < int(s_plan.teams.size()) ? s_plan.teams[team].at : o.insertion;
}

// What is wrong with what the tool sets at `p` ("": nothing).
std::string PlanToolProblem(const MissionOffer& o, Pos p)
{
    if (!StandingGround(p))
    {
        return "Water, or too steep.";
    }
    if (o.teamPlan[s_planTeam].vehicle >= 0 && Woods(p))
    {
        return "Woods: no way in there for a vehicle.";
    }
    switch (s_planTool)
    {
        case PlanTool::Start:
            return DeltaStartProblem(s_state, o, p);
        case PlanTool::Waypoint:
            return int(o.teamPlan[s_planTeam].route.size()) >= PlanRouteMost
                       ? "No more than " + std::to_string(PlanRouteMost) + " waypoints."
                       : "";
        default:
            return TeamPlaceProblem(s_state, o, s_planTeam, p);
    }
}

// The map on the Teams tab: a click sets what the tool says for the team
// picked, a drag from its position the way it watches, a right click on a
// waypoint takes it away.
void PlanTeamInput(MissionOffer& o, const MapView& view, bool clicked)
{
    const std::vector<int> teams = PlannableTeams(o);
    if (std::find(teams.begin(), teams.end(), s_planTeam) == teams.end())
    {
        return;
    }
    TeamPlan& plan = o.teamPlan[s_planTeam];
    const ImVec2 mouse = ImGui::GetIO().MousePos;
    const Pos at = view.From(mouse), stands = PlanTeamAt(o, s_planTeam);
    auto near = [&](Pos p)
    {
        const ImVec2 q = view.To(p);
        return std::hypot(q.x - mouse.x, q.y - mouse.y) < 14;
    };
    static bool watching = false, turned = false;
    if (ImGui::IsItemActivated())
    {
        watching = s_planTeam != DeltaTeam && near(stands);
        turned = false;
    }
    if (watching && ImGui::IsItemActive() && (turned || !near(stands)))
    {
        turned = true;
        const float bearing = std::atan2(at.x - stands.x, at.z - stands.z) * 57.29578f;
        plan.watch = bearing < 0 ? bearing + 360 : bearing;
    }
    if (watching && turned && ImGui::IsItemDeactivated())
    {
        watching = turned = false;
        PlanChanged(o);
        return;
    }
    if (ImGui::IsItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right))
    {
        const auto hit = std::find_if(plan.route.begin(), plan.route.end(), [&](const PlanPoint& w) { return near(w.at); });
        if (hit != plan.route.end())
        {
            plan.route.erase(hit);
            PlanChanged(o);
        }
        return;
    }
    if (!clicked || turned)
    {
        if (ImGui::IsItemHovered() && !ImGui::IsItemActive())
        {
            const std::string why = PlanToolProblem(o, at);
            ImGui::SetTooltip("%d m from the objective%s%s", int(Distance(at, o.objective)), why.empty() ? "" : "\n", why.c_str());
        }
        return;
    }
    // (the nearest that will do, if it is not far)
    Pos p = Nearest(at, 40, plan.vehicle >= 0 ? VehicleGround : StandingGround);
    s_planNote = PlanToolProblem(o, p);
    if (!s_planNote.empty())
    {
        return;
    }
    switch (s_planTool)
    {
        case PlanTool::Start:
            plan.started = true;
            plan.start = p;
            break;
        case PlanTool::Waypoint:
        {
            PlanPoint w = plan.route.empty() ? PlanPoint() : plan.route.back(); // (as the last one)
            w.at = p;
            plan.route.push_back(w);
            break;
        }
        default:
            plan.placed = true;
            plan.at = p;
            break;
    }
    PlanChanged(o);
}

// What each team does and how, on the Teams tab.
// What the team is: on foot, or one of the vehicles the campaign has come far
// enough for (the owner 12-29). True: changed.
bool DrawTeamVehicle(MissionOffer& o, int team)
{
    TeamPlan& plan = o.teamPlan[team];
    const std::string none = NoVehicleTeams(s_state, o);
    auto named = [](int v)
    {
        return v < 0 ? std::string("on foot")
                     : std::string(SquadVehicleName(SquadVehicle(v))) + " (" + std::to_string(SquadVehicleCost(SquadVehicle(v))) +
                           " requisition)";
    };
    bool changed = false;
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(Text), "Goes");
    ImGui::SameLine(80);
    ImGui::SetNextItemWidth(220);
    ImGui::BeginDisabled(!none.empty() && plan.vehicle < 0);
    if (ImGui::BeginCombo("##vehicle", named(plan.vehicle).c_str()))
    {
        int others = 0; // (the requisition the other vehicles going take)
        for (const SquadVehicle v : VehiclesGoing(o))
        {
            others += SquadVehicleCost(v);
        }
        others -= plan.vehicle >= 0 ? SquadVehicleCost(SquadVehicle(plan.vehicle)) : 0;
        for (int v = -1; v < SquadVehicleCount; v++)
        {
            std::string why = v < 0 ? "" : !none.empty() ? none : VehicleProblem(SquadVehicle(v));
            if (v >= 0 && why.empty() && s_state.requisition < others + SquadVehicleCost(SquadVehicle(v)))
            {
                why = "not enough requisition";
            }
            ImGui::BeginDisabled(!why.empty());
            if (ImGui::Selectable((named(v) + (why.empty() ? "" : ": " + why)).c_str(), v == plan.vehicle) && v != plan.vehicle)
            {
                plan.vehicle = v;
                changed = true;
            }
            ImGui::EndDisabled();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    if (changed)
    {
        // (what it had as the other kind of team, where that no longer does;
        // nothing attached to a team that is a vehicle itself)
        plan.started = false;
        const auto bad = [&](Pos p) { return plan.vehicle >= 0 && Woods(p); };
        plan.placed = plan.placed && !bad(plan.at) && TeamPlaceProblem(s_state, o, team, plan.at).empty();
        plan.route.erase(std::remove_if(plan.route.begin(), plan.route.end(), [&](const PlanPoint& w) { return bad(w.at); }),
                         plan.route.end());
        if (plan.vehicle >= 0 && o.squadVehicle >= 0 && o.squadVehicleFor == team)
        {
            o.squadVehicle = -1;
        }
    }
    if (!none.empty())
    {
        ImGui::TextColored(ImColor(Dim), "No team can be a vehicle on this one: %s.", none.c_str());
    }
    else if (plan.vehicle >= 0)
    {
        ImGui::TextColored(ImColor(Dim), "Comes up behind the insertion point. Lost, it costs twice as much again, and %d manpower.",
                           SquadVehicleLossManpower);
    }
    return changed;
}

void DrawTeamPlans(MissionOffer& o)
{
    ImGui::Spacing();
    ImGui::TextColored(ImColor(Accent), "WHERE AND HOW");
    const std::vector<int> teams = PlannableTeams(o);
    if (teams.empty())
    {
        ImGui::TextColored(ImColor(Dim), "%s", TeamsPlannable(o) ? "You go alone." : "The mission decides it.");
        return;
    }
    if (std::find(teams.begin(), teams.end(), s_planTeam) == teams.end())
    {
        s_planTeam = teams.front();
    }
    for (int t : teams)
    {
        if (t != teams.front())
        {
            ImGui::SameLine();
        }
        ImGui::RadioButton(PlanTeamName(t).c_str(), &s_planTeam, t);
    }
    const bool delta = s_planTeam == DeltaTeam;
    const DeltaKind kind = DeltaKind(o.deltaKind);
    const bool mounted = o.teamPlan[s_planTeam].vehicle >= 0;
    if ((!delta || mounted) && s_planTool == PlanTool::Start)
    {
        s_planTool = PlanTool::Position;
    }
    TeamPlan& plan = o.teamPlan[s_planTeam];
    bool changed = false;
    ImGui::PushID(2600 + s_planTeam);
    ImGui::PushTextWrapPos();
    changed = DrawTeamVehicle(o, s_planTeam);
    if (!delta || mounted)
    {
        auto pick = [&](const char* text, const char* id, int count, int value, auto name)
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(ImColor(Text), "%s", text);
            ImGui::SameLine(80);
            ImGui::SetNextItemWidth(220);
            if (ImGui::BeginCombo(id, name(value)))
            {
                for (int k = 0; k < count; k++)
                {
                    if (ImGui::Selectable(name(k), k == value) && k != value)
                    {
                        value = k;
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            return value;
        };
        plan.task = TeamTask(pick("Task", "##task", 3, int(plan.task), [](int k) { return TeamTaskName(TeamTask(k)); }));
        if (plan.task == TeamTask::Attack)
        {
            plan.role = TeamRole(pick("Role", "##role", 3, int(plan.role), [](int k) { return TeamRoleName(TeamRole(k)); }));
        }
        plan.go = TeamGo(pick("Goes in", "##go", 4, int(plan.go), [](int k) { return TeamGoName(TeamGo(k)); }));
        ImGui::TextColored(ImColor(Dim), "%s", TeamPlanText(plan).c_str());
        if (!mounted && plan.task == TeamTask::Attack && plan.role == TeamRole::AntiTank &&
            TeamType(s_state.supportKit[s_planTeam][0]) != TeamType::AT)
        {
            ImGui::TextColored(ImColor(Hostile), "Without the AT kit it has little to do it with.");
        }
    }
    else if (kind == DeltaKind::M2)
    {
        ImGui::SetNextItemWidth(220);
        if (ImGui::BeginCombo("##fire", FireRuleName(plan.fire)))
        {
            for (int k = 0; k < 3; k++)
            {
                if (ImGui::Selectable(FireRuleName(FireRule(k)), FireRule(k) == plan.fire))
                {
                    changed = changed || FireRule(k) != plan.fire;
                    plan.fire = FireRule(k);
                }
            }
            ImGui::EndCombo();
        }
    }
    if (delta && !mounted && (kind == DeltaKind::M2 || kind == DeltaKind::TOW))
    {
        changed = ImGui::Checkbox("May move when it can't see the objective", &plan.reposition) || changed;
    }
    // where: in reach, and what it sees from there
    const Pos at = PlanTeamAt(o, s_planTeam);
    const int view = delta ? s_plan.deltaView : s_planTeam < int(s_plan.teams.size()) ? s_plan.teams[s_planTeam].view : 0;
    ImGui::TextColored(ImColor(Text), "%s %d m from the objective, %s.", delta ? "Sets up" : "Waits",
                       int(Distance(at, o.objective)),
                       view == 0                       ? "which it can't see from there"
                       : view < 3                      ? "and sees little of it"
                       : view < ObjectiveViewPoints    ? "and sees most of it"
                                                       : "with all of it in view");
    if (plan.watch >= 0)
    {
        ImGui::TextColored(ImColor(Text), "Watches %03d.", int(plan.watch + 0.5f) % 360);
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear##watch"))
        {
            plan.watch = -1;
            changed = true;
        }
    }
    ImGui::TextColored(ImColor(Text), "A click on the map sets its");
    const std::pair<PlanTool, const char*> tools[] = {
        {PlanTool::Position, "position"}, {PlanTool::Waypoint, "next waypoint"}, {PlanTool::Start, "start"}};
    for (const auto& [tool, name] : tools)
    {
        if (tool == PlanTool::Start && (!delta || mounted))
        {
            continue;
        }
        if (tool != PlanTool::Position)
        {
            ImGui::SameLine();
        }
        if (ImGui::RadioButton(name, s_planTool == tool))
        {
            s_planTool = tool;
            s_planNote.clear();
        }
    }
    if (!s_planNote.empty())
    {
        ImGui::TextColored(ImColor(Hostile), "%s", s_planNote.c_str());
    }
    // its waypoints, and how it goes to each
    static const char* const paces[] = {"slow", "normal", "fast"};
    static const char* const stances[] = {"any stance", "crouched", "prone"};
    static const char* const rules[] = {"Recon", "Assault", "Aggressive", "Return Fire"};
    int removed = -1;
    for (int k = 0; k < int(plan.route.size()); k++)
    {
        PlanPoint& w = plan.route[k];
        ImGui::PushID(k);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImColor(Text), "%d", k + 1);
        ImGui::SameLine(24);
        ImGui::SetNextItemWidth(80);
        changed = ImGui::Combo("##pace", &w.pace, paces, 3) || changed;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(100);
        changed = ImGui::Combo("##stance", &w.stance, stances, 3) || changed;
        ImGui::SameLine();
        ImGui::SetNextItemWidth(110);
        int rule = w.rules == SquadRulesReturnFire ? 3 : w.rules;
        if (ImGui::Combo("##rules", &rule, rules, 4))
        {
            w.rules = rule == 3 ? SquadRulesReturnFire : rule;
            changed = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("X"))
        {
            removed = k;
        }
        ImGui::PopID();
    }
    if (removed >= 0)
    {
        plan.route.erase(plan.route.begin() + removed);
        changed = true;
    }
    ImGui::TextColored(ImColor(Dim), "%s",
                       delta && !mounted ? "With a start or waypoints it walks in from there. Right-click a waypoint to remove it."
                             : "Drag from its position to set the way it watches. Right-click a waypoint to remove it.");
    if ((plan.placed || plan.started || !plan.route.empty()) && ImGui::SmallButton("Back to the suggested position"))
    {
        plan.placed = plan.started = false;
        plan.route.clear();
        changed = true;
    }
    ImGui::PopTextWrapPos();
    ImGui::PopID();
    if (changed)
    {
        PlanChanged(o);
    }
}

// How the team goes in, and where: the means to choose from, what speaks for
// and against each, the point picked on the map.
void DrawInsertion(MissionOffer& o)
{
    ImGui::Spacing();
    ImGui::TextColored(ImColor(Accent), "INSERTION");
    ImGui::TextColored(ImColor(Text), "%s.", InsertionText(s_plan.ride, TeamMen()).c_str());
    if (!InsertionChoosable(o))
    {
        ImGui::TextColored(ImColor(Dim), "How and where is set by the mission.");
        return;
    }
    const std::vector<InsertionOption> options = InsertionOptions(s_state, o, PlanAirDefence(o));
    for (const InsertionOption& option : options)
    {
        ImGui::PushID(int(option.by));
        ImGui::BeginDisabled(!option.allowed);
        if (ImGui::RadioButton(InsertByName(option.by), o.insertBy == option.by) && o.insertBy != option.by)
        {
            s_planNote.clear();
            KeepSuggestion(o);
            Pos at;
            if (option.by == InsertBy::Suggested)
            {
                ResetInsertion(o);
                PlanChanged(o);
            }
            // (where he goes in now, if it will do; else by the suggestion; else all round)
            else if (FindInsertion(o, option.by, o.insertion, 100, at) ||
                     FindInsertion(o, option.by, o.suggestedInsertion, 1200, at))
            {
                const Pos was = o.insertion;
                o.insertBy = option.by;
                if (Distance(at, was) > 1)
                {
                    MoveInsertion(o, at);
                }
                PlanChanged(o);
            }
            else
            {
                s_planNote = std::string(InsertByName(option.by)) + ": no ground for it here.";
            }
        }
        ImGui::EndDisabled();
        if (!option.allowed)
        {
            ImGui::SameLine();
            ImGui::TextColored(ImColor(Dim), "(%s)", option.why.c_str());
        }
        else if (o.insertBy == option.by)
        {
            ImGui::Indent();
            ImGui::PushTextWrapPos();
            for (const std::string& note : option.notes)
            {
                ImGui::TextColored(ImColor(note[0] == '+' ? IM_COL32(150, 220, 130, 255) : Hostile), "%c %s", note[0],
                                   note.c_str() + 1);
            }
            ImGui::PopTextWrapPos();
            ImGui::Unindent();
        }
        ImGui::PopID();
    }
    ImGui::PushTextWrapPos();
    if (!s_planNote.empty())
    {
        ImGui::TextColored(ImColor(Hostile), "%s", s_planNote.c_str());
    }
    if (const Ride ride = s_plan.ride.ride; ride == Ride::Blackhawk || ride == Ride::BlackhawkJump)
    {
        if (EscortGoes(o, ride))
        {
            ImGui::TextColored(ImColor(Text), "A Cobra goes in with you: the guns we know of first, then %d minutes of fire support, "
                                              "on red smoke and IR strobes too.%s",
                               int(EscortOnStation / 60),
                               CiviliansAt(o) ? " There are civilians: its gun only, no rockets or missiles." : "");
        }
        else if (o.airAvailable)
        {
            ImGui::TextColored(ImColor(Dim), "A Cobra can go in with you (Support tab).");
        }
    }
    ImGui::TextColored(ImColor(Dim), "%d m from the objective. Click the map to go in elsewhere.%s",
                       int(Distance(o.insertion, o.objective)),
                       FlankRoute(o) && MeansOf(o) == InsertBy::Vehicle ? " A flank route: the vehicles drive without lights."
                                                                        : "");
    ImGui::PopTextWrapPos();
}

// What is to be done, one by one.
void DrawObjectives()
{
    ImGui::Spacing();
    ImGui::TextColored(ImColor(Accent), "OBJECTIVES");
    ImGui::PushTextWrapPos();
    int n = 0;
    for (const std::string& line : s_plan.orders.objectives)
    {
        const bool secondary = line.rfind("Secondary: ", 0) == 0;
        ImGui::TextColored(ImColor(secondary ? Dim : Text), "%d. %s", ++n, line.c_str());
    }
    ImGui::PopTextWrapPos();
}

// Beside the plan: what the map shows, in words.
void DrawPlanText(const MissionOffer& o)
{
    auto paragraph = [](const char* head, const std::string& body)
    {
        if (body.empty())
        {
            return;
        }
        ImGui::Spacing();
        ImGui::TextColored(ImColor(Accent), "%s", head);
        ImGui::PushTextWrapPos();
        ImGui::TextColored(ImColor(Text), "%s", body.c_str());
        ImGui::PopTextWrapPos();
    };
    ImGui::Spacing();
    ImGui::Separator();
    paragraph("ENEMY", s_plan.orders.enemy);
    static const char* const Compass[] = {"north", "north-east", "east", "south-east", "south", "south-west", "west", "north-west"};
    std::string help;
    for (const Reinforcement& r : s_plan.coming)
    {
        help += (help.empty() ? "" : "\n") + std::string("From ") + "the " + std::string(Compass[int(std::atan2(r.from.x - o.objective.x, r.from.z - o.objective.z) / 0.7853982f + 8.5f) % 8]) + ": " + ReinforcementText(r) + ".";
    }
    paragraph("ENEMY REINFORCEMENTS (from the first shots)", help);
    if (s_plan.escapes)
    {
        const Site* to = NearestOwnedSite(s_plan.escape, Side::East, -1);
        paragraph("ENEMY ESCAPE ROUTE", "Beaten, what is left of them runs for " + (to ? to->name : std::string("his next garrison")) + ".");
    }
    paragraph("FRIENDLY FORCES", s_plan.orders.friendly);
    paragraph("MISSION", s_plan.orders.mission);
    paragraph("EXECUTION", s_plan.orders.execution);
    for (const PlanTeam& t : s_plan.teams)
    {
        ImGui::TextColored(ImColor(Friendly), "%s: waits %s, %d m from the objective", t.name.c_str(),
                           t.woods ? "in the woods" : "in the open", int(Distance(t.at, o.objective)));
    }
    if (o.m2Team)
    {
        const bool placed = TeamsPlannable(o) && o.teamPlan[DeltaTeam].placed;
        const int vehicle = TeamVehicle(o, DeltaTeam);
        ImGui::TextColored(ImColor(Friendly), "%s%s: %s, %d m from the objective", M2Callsign,
                           vehicle >= 0 ? (" (" + VehicleShort(vehicle) + ")").c_str() : "",
                           vehicle >= 0          ? "waits"
                           : s_plan.deltaOverlooks ? "overlooks the objective" : placed ? "sets up" : "stays by the insertion point",
                           int(Distance(s_plan.deltaAt, o.objective)));
    }
    paragraph("SUPPORT", s_plan.orders.support);
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::PushTextWrapPos();
    ImGui::TextColored(ImColor(Dim), "Map: blue rectangles are ours, red diamonds the enemy. A dashed diamond is only suspected; the "
                                     "number is how many are believed there. Red dashed arrows: where he is expected to move. "
                                     "To the objective: who may come to its help, a thin one only a road nobody has looked at. "
                                     "Chevrons: the way they run once beaten. "
                                     "Fine grid: 100 m.");
    ImGui::PopTextWrapPos();
}

// The gear picked: back to the plan, to start from there.
void BackToPlan()
{
    s_phase = Phase::Choosing;
    s_planning = true;
    s_geared = true;
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

void OpenScreen()
{
    s_phase = Phase::Choosing;
    // the commander's offensive, when the time has come (a campaign saved
    // before it: planned on opening)
    if (s_state.landed && s_state.offensive.target < 0 && !s_sample)
    {
        std::vector<std::string> planned;
        OffensivePlan(s_state, planned);
        for (const std::string& line : planned)
        {
            LOG_INFO(Mission, "Campaign: {}", line);
            s_state.log.push_back(ClockText(s_state, s_state.minutes) + ": " + line);
        }
    }
    LOG_INFO(Mission, "Campaign: offensive: {}", s_state.offensive.target >= 0 ? "planned" : OffensiveBlocked(s_state));
    // (automated tests: GP_TEST_OFFENSIVE has the offensive's objectives reconned)
    if (getenv("GP_TEST_OFFENSIVE"))
    {
        for (int id : s_state.offensive.stages)
        {
            if (Site* site = s_state.FindSite(id))
            {
                site->scoutedTurn = s_state.turn;
            }
        }
    }
    s_betweenLines.clear();
    s_areaPick = s_areaPlaced = false;
    MakeOffers();
    BuildIslandMap();
    s_planNote.clear();
    // the mission restarted: picked again
    for (size_t i = 0; i < s_offers.size(); i++)
    {
        s_selected = s_offers[i].id == s_restartOffer ? int(i) : s_selected;
    }
    s_restartOffer = -1;
    s_planning = s_geared = false;
    s_confirmNew = false;
    s_savedGrab = GEngine && GEngine->IsMouseGrabbed();
    if (GEngine)
    {
        GEngine->SetMouseGrab(false);
    }
}

// What is on offer now, each with its insertion; the one planned this turn picked.
void MakeOffers()
{
    s_offersStale = false;
    s_offers = Offers(s_state);
    if (s_sample)
    {
        KeepSampleOffer(s_state, s_offers);
    }
    // (the war over: no more missions; CampaignOutcome)
    if (s_state.outcome != CampaignGoesOn)
    {
        s_offers.clear();
    }
    // never an insertion in the sea, a forest or a village; on the base's
    // side of the objective; a recon's off the roads, by woods
    PlaceInsertions(s_offers, InsertionCost);
    // (a landing left in the sea: boats onto a beach)
    PlaceBoatLandings(s_offers);
    for (MissionOffer& o : s_offers)
    {
        KeepSuggestion(o);
    }
    // (planned already this turn: as it was)
    const int planned = RecallPlan(s_state, s_offers);
    s_selected = std::max(0, planned);
    s_plan.offerId = -1; // (the offers are new, whatever their numbers)
}

// Back to the game: into the mission the mouse is the player's view again
// (grabbed, whatever it was when the screen opened, or the cursor stays and
// stops the view turning at the screen's edge); otherwise as it was.
void CloseScreen(bool intoMission = false)
{
    if (GEngine)
    {
        GEngine->SetMouseGrab(intoMission || s_savedGrab);
    }
}

// the date a new campaign starts on, picked as it is begun (the owner 12-12)
int s_newMonth = CampaignState().startMonth, s_newDay = CampaignState().startDay;

// Day and month (the year always 1999, though the war can run on into the
// next: the owner 12-12); what the seasons are like follows from the date
// (GWorld's, set at each mission's start).
void DrawStartDate()
{
    static const char* const months[] = {"January", "February", "March",     "April",   "May",      "June",
                                         "July",    "August",   "September", "October", "November", "December"};
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(ImColor(Text), "Starting on");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
    ImGui::InputInt("##startday", &s_newDay);
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
    int month = s_newMonth - 1;
    if (ImGui::Combo("##startmonth", &month, months, 12))
    {
        s_newMonth = month + 1;
    }
    ImGui::SameLine();
    ImGui::TextColored(ImColor(Text), "%d", CampaignState().startYear);
    // (a day typed digit by digit: put right once it is done)
    if (!ImGui::IsAnyItemActive())
    {
        CampaignState valid;
        SetStartDate(valid, valid.startYear, s_newMonth, s_newDay);
        s_newMonth = valid.startMonth, s_newDay = valid.startDay;
    }
}

// Where his missile ship and his submarine tie up: by the port if the water
// is deep enough there, else by the town of his with the best berth; not both
// by one site if there is another. (No model of them in the mod: none.)
bool FindBerths()
{
    if (!GLandscape || !HaveVehicle("GR_MissileShip") || !HaveVehicle("GR_Jetty") || !HaveVehicle("GR_Submarine"))
    {
        return false;
    }
    const auto height = [](Pos p)
    {
        const float size = LandSize;
        return p.x < 100 || p.z < 100 || p.x > size - 100 || p.z > size - 100 ? 100.f : GLandscape->SurfaceY(p.x, p.z);
    };
    const auto clear = [](Pos p) { return ClearOfObjects(p, 6); };
    const auto search = [&](CampaignState::Berth& berth, const auto& find)
    {
        float best = 1e9f;
        CampaignState::Berth to = berth;
        for (const Site& s : s_state.sites)
        {
            if (s.owner != Side::East || s.kind == SiteKind::Hill)
            {
                continue;
            }
            if (const std::optional<CampaignState::Berth> b = find(s))
            {
                const float cost = Distance(b->pos, s.pos) - (s.features & FeaturePort ? 2000 : 0) +
                                   (s.id == s_state.shipBerth.siteId ? 5000 : 0);
                if (cost < best)
                {
                    best = cost;
                    to = *b;
                }
            }
        }
        const bool found = to.siteId >= 0 && berth.siteId < 0;
        berth = to;
        return found;
    };
    bool any = false;
    if (s_state.shipBerth.siteId < 0)
    {
        any = search(s_state.shipBerth, [&](const Site& s) { return FindShipBerth(s, height, clear); }) || any;
    }
    if (s_state.subBerth.siteId < 0)
    {
        any = search(s_state.subBerth, [&](const Site& s) { return FindSubBerth(s, height, clear, s_state.shipBerth); }) || any;
    }
    for (const CampaignState::Berth* b : {&s_state.shipBerth, &s_state.subBerth})
    {
        const Site* site = s_state.FindSite(b->siteId);
        LOG_INFO(Mission, "Campaign: berth for his {}: {} at {:.0f}, {:.0f}", b == &s_state.shipBerth ? "missile ship" : "submarine",
                 site ? site->name : std::string("none"), b->pos.x, b->pos.z);
    }
    return any;
}

void NewCampaign()
{
    const std::string world = (const char*)Glob.header.worldname;
    const uint32_t seed = uint32_t(std::chrono::system_clock::now().time_since_epoch().count());
    s_state = Generate(world, ReadSites(), seed, ReadCrossroads());
    s_state.roads = ReadRoadLinks(s_state.sites);
    FindBerths();
    SetStartDate(s_state, s_state.startYear, s_newMonth, s_newDay);
    WriteSave();
    LOG_INFO(Mission, "Campaign: new campaign on {} from {}: {} sites, {} units", world, ClockText(s_state, 0),
             s_state.sites.size(), s_state.units.size());
}

// The sample mission's campaign, in place of its last one: the same town made
// the same way each time (`town` of SampleTowns).
void NewSample(int town)
{
    const std::string world = (const char*)Glob.header.worldname;
    s_state = Generate(world, ReadSites(), SampleSeed, ReadCrossroads());
    s_state.roads = ReadRoadLinks(s_state.sites);
    SetStartDate(s_state, s_state.startYear, s_newMonth, s_newDay);
    const std::vector<int> towns = SampleTowns(s_state);
    s_sampleTown = towns.empty() ? 0 : town % int(towns.size());
    if (towns.empty() || !PrepareSample(s_state, towns[s_sampleTown], SampleGarrisons[s_sampleGarrison]))
    {
        LOG_WARN(Mission, "Campaign: sample: no town on {} for it", world);
    }
    else
    {
        const Site* at = s_state.FindSite(SampleTown(s_state));
        const Site* base = s_state.FindSite(s_state.baseSiteId);
        LOG_INFO(Mission, "Campaign: sample mission at {} from {}, {:.0f} m ({} towns to pick from)", at->name, base->name,
                 Distance(at->pos, base->pos), towns.size());
    }
    WriteSave();
}

void Begin(); // (below)
} // namespace

void Start()
{
    s_sample = s_sampleAgain = false;
    Begin();
}

void StartSample()
{
    s_sample = true;
    // (automated tests: GP_TEST_SAMPLE=<garrison>,<wounded>,<medic>,<spare>,<town>,<vehicle>, each the Test tab's choice by number)
    if (const char* test = getenv("GP_TEST_SAMPLE"))
    {
        int spare = 0, vehicle = 0;
        sscanf(test, "%d,%d,%d,%d,%d,%d", &s_sampleGarrison, &s_tests.wounded, &s_tests.medic, &spare, &s_sampleTown,
               &vehicle);
        s_sampleGarrison = std::clamp(s_sampleGarrison, 0, 2);
        s_tests = {std::clamp(s_tests.wounded, 0, 3), std::clamp(s_tests.medic, 0, 2), spare != 0, std::clamp(vehicle, 0, 2)};
        s_sampleTown = std::max(0, s_sampleTown);
    }
    Begin();
    s_sampleAgain = false;
}

namespace
{
void Begin()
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
    if (s_sample)
    {
        // (afresh, unless the same one is played again)
        if (!s_sampleAgain || !ReadSave(world, s_state) || SampleTown(s_state) < 0)
        {
            NewSample(s_sampleTown);
        }
    }
    else if (ReadSave(world, s_state))
    {
        // a campaign begun before the strategic points: added now
        if (const int added = AddFeatures(s_state, ReadSites()); added > 0)
        {
            LOG_INFO(Mission, "Campaign: {} strategic points added to the campaign", added);
            WriteSave();
        }
        // ... or before his missile ship and submarine
        if (s_state.shipBerth.siteId < 0 && s_state.subBerth.siteId < 0 && FindBerths())
        {
            WriteSave();
        }
    }
    else
    {
        NewCampaign();
    }
    // the woods, for his recon patrols (harder to see there)
    SetWoodsProbe([](Pos p) { return Woods(p); });
    // where the HQ camp can stand: level, dry, open ground (not in the trees, no buildings)
    SetCampGroundProbe(
        [](Pos p)
        {
            if (!StandingGround(p) || Woods(p) || NearRoad(p, 50) || !ClearOfObjects(p, 25))
            {
                return false;
            }
            for (int dz = -1; dz <= 1; dz++)
            {
                for (int dx = -1; dx <= 1; dx++)
                {
                    const Pos q{p.x + dx * 30.0f, p.z + dz * 30.0f};
                    if (!DryLand(q) ||
                        (GLandscape && GLandscape->GetGeography(int(q.x / LandGrid), int(q.z / LandGrid)).u.gradient > 2))
                    {
                        return false;
                    }
                }
            }
            return true;
        });
    SetCampFitsProbe([](Pos p) { return PlaceHq(IslandGround(), p).has_value(); });
    // the roads between the sites (a campaign begun before them: read now)
    if (s_state.roads.empty())
    {
        s_state.roads = ReadRoadLinks(s_state.sites);
    }
    // the field positions (a new campaign, or one begun before them)
    if (s_state.positionsTurn != s_state.turn)
    {
        TurnPositions();
        WriteSave();
    }
    s_playerGroup = group;
    s_team.clear();
    s_soldierUnit.clear();
    for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
    {
        if (AIUnit* unit = group->UnitWithID(id))
        {
            s_team.push_back(OLink<EntityAI>(unit->GetPerson()));
        }
    }
    s_clock = Now();
    // the screen once the mission is under way (Update runs only then; after
    // a briefing, should there be one); the gear screen only once a mission
    // is picked
    s_canRestart = false;
    s_phase = Phase::Pending;
    WeaponSelect::SkipStart();
}
} // namespace

void Reset()
{
    if (s_phase == Phase::Choosing || s_phase == Phase::Debrief)
    {
        CloseScreen();
    }
    s_phase = Phase::Idle;
    s_stoppageWest = s_stoppageEast = 1;
    s_spawned.clear();
    s_camps.clear();
    s_offDuty.clear();
    s_campPapers.clear();
    s_campPapersTaken = false;
    s_teamSeenTime = -1000;
    s_nextChase = s_nextLook = 0;
    s_entrances.clear();
    s_mortarPits.clear();
    s_team.clear();
    s_soldierUnit.clear();
    s_lifts.clear();
    s_convoys.clear();
    s_squads.clear();
    s_playerGroup = OLink<AIGroup>();
    s_reportOpen = false;
    ResetMedevac();
    Casualty::SpareOutright(false);
}

float StoppageFactor(bool west)
{
    return west ? s_stoppageWest : s_stoppageEast;
}

void Retry()
{
    if (!s_canRestart)
    {
        return;
    }
    s_canRestart = false;
    std::error_code ec;
    std::filesystem::copy_file(StartPath(s_state.world), SavePath(s_state.world),
                               std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        LOG_WARN(Mission, "Campaign: the mission restarted, but its start could not be put back ({})", ec.message());
        return;
    }
    s_restartOffer = s_mission.id;
    s_sampleAgain = s_sample;
    LOG_INFO(Mission, "Campaign: '{}' restarted: the campaign is as it was when it began", s_mission.title);
}

void SetTextureFunctions(unsigned int (*make)(const unsigned char* rgba, int width, int height),
                         void (*free)(unsigned int texture))
{
    s_makeTexture = make;
    s_freeTexture = free;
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
    if (s_phase == Phase::Pending)
    {
        RemoveBriefing();
        // (what happened since the last mission first: the queued cutscenes)
        NextCutsceneOrScreen();
        return;
    }
    // the gear picked: back to the plan, the mission started from there
    if (s_phase == Phase::Gear && !WeaponSelect::IsOpen())
    {
        KeepRoster();
        BackToPlan();
    }
    if (s_phase == Phase::Running)
    {
        UpdateRunning();
    }
    else if (s_phase == Phase::Outro)
    {
        UpdateOutro();
    }
    else if (s_phase == Phase::Cutscene)
    {
        UpdateCutscene();
    }
}


bool SquadOrdersAllowed()
{
    return s_phase == Phase::Running && s_state.rank >= SquadOrdersRank && !s_squads.empty();
}

int OrderableSquads()
{
    // (Bravo and Charlie, never Delta: first in the list)
    return SquadOrdersAllowed() ? int(std::count_if(s_squads.begin(), s_squads.end(), [](const Squad& q) { return q.index != DeltaTeam; }))
                                : 0;
}

const char* OrderableSquadName(int i)
{
    const Squad* s = OrderableSquad(i);
    return s ? s->name.c_str() : "";
}

bool OrderableSquadCentre(int i, float& x, float& z)
{
    const Squad* s = OrderableSquad(i);
    int n = 0;
    x = z = 0;
    for (const auto& man : s ? s->soldiers : std::vector<OLink<EntityAI>>{})
    {
        if (Alive(man))
        {
            x += man->Position().X();
            z += man->Position().Z();
            n++;
        }
    }
    if (n == 0)
    {
        return false;
    }
    x /= n;
    z /= n;
    return true;
}

std::vector<SquadWaypoint> OrderableSquadRoute(int i)
{
    const Squad* s = OrderableSquad(i);
    return s ? s->route : std::vector<SquadWaypoint>{};
}

int OrderableSquadRules(int i)
{
    const Squad* s = OrderableSquad(i);
    return s ? s->orderRules : 1;
}

int OrderableSquadPace(int i)
{
    const Squad* s = OrderableSquad(i);
    return s ? s->orderPace : 1;
}

// Ordered: the campaign's own plans for it given up.
void TakeSquad(Squad& s)
{
    if (!s.ordered)
    {
        s.ordered = true;
        s.ordersChanged = true;
        s.suppressing = false;
        s.burstPause = 1.5f;
        s.flanking = false;
        s.clearing = false;
        LOG_INFO(Mission, "Campaign: {} under the player's orders", s.name);
    }
}

void OrderSquadWaypoint(int i, float x, float z, bool append, bool suppress)
{
    Squad* s = OrderableSquad(i);
    if (!s)
    {
        return;
    }
    TakeSquad(*s);
    if (!append)
    {
        s->route.clear();
    }
    // nothing after a Suppress waypoint: a new one there moves it
    if (!s->route.empty() && s->route.back().suppress)
    {
        s->route.pop_back();
    }
    if (s->route.size() < 16)
    {
        s->route.push_back({x, z, suppress});
    }
    s->nextOrder = 0;
    s->suppressing = false;
    Hint(s->name + (suppress ? ": suppress, roger." : ": moving, roger."));
    // (one answer for a route clicked out point by point)
    if (s->route.size() == 1)
    {
        Says(SquadVoice(*s), suppress ? "gp_suppressroger" : "gp_moving", "GP_Wilco");
    }
}

void OrderSquadStop(int i, bool clearRoute)
{
    Squad* s = OrderableSquad(i);
    if (!s)
    {
        return;
    }
    TakeSquad(*s);
    s->route.clear();
    s->suppressing = false;
    SquadOrder(*s, "{doStop _x} forEach units gpcampgroup");
    Hint(s->name + (clearRoute ? ": route cleared, holding." : ": stopping."));
    Says(SquadVoice(*s), "gp_stopping", "GP_Roger");
}

void OrderSquadRules(int i, int rules)
{
    if (Squad* s = OrderableSquad(i))
    {
        TakeSquad(*s);
        s->orderRules = rules == SquadRulesReturnFire ? rules : std::clamp(rules, 0, 2);
        s->ordersChanged = true;
    }
}

void OrderSquadPace(int i, int pace)
{
    if (Squad* s = OrderableSquad(i))
    {
        TakeSquad(*s);
        s->orderPace = std::clamp(pace, 0, 2);
        s->ordersChanged = true;
    }
}

// The offer in words: its brief, what speaks for and against it, when and how
// it goes in.
void DrawOfferBrief(const MissionOffer& o, bool insertion = true)
{
    ImGui::TextColored(ImColor(Dim), "%s", o.brief.c_str());
    for (const std::string& note : o.notes)
    {
        const char mark = note.empty() ? ' ' : note[0];
        const ImU32 col = mark == '+' ? IM_COL32(150, 220, 130, 255)
                          : mark == '-' ? Hostile
                                        : Text;
        ImGui::TextColored(ImColor(col), "%s %s", mark == '+' ? "+" : mark == '-' ? "-" : " ",
                           note.size() > 1 ? note.c_str() + 1 : "");
    }
    ImGui::TextColored(
        ImColor(Text), "Goes in %s, %s%s", ClockText(s_state, o.start).c_str(),
        WeatherText(WeatherAt(s_state, o.start)).c_str(),
        o.start > s_state.minutes + 4 * 60
            ? (o.type == MissionType::Recon ? " (waiting for dark)" : " (waiting for first light)")
            : "");
    if (!insertion)
    {
        return; // (the plan has its own lines for it)
    }
    ImGui::TextColored(ImColor(Dim), "Insertion %d m from the objective; mission area %d m across.",
                       int(Distance(o.insertion, o.objective)), int(o.boundary * 2));
    ImGui::TextColored(ImColor(Text), "%s.", InsertionText(MissionInsertion(o), TeamMen()).c_str());
}

// What may be sent or bought for the offer: Delta, a vehicle, the battery,
// aircraft.
// `tab`: the teams that go, or the support bought for it. Any change kept (PlanChanged).
void DrawOfferOptions(int i, PlanTab tab)
{
    const MissionOffer& o = s_offers[i];
    const MissionOffer before = o;
    const bool teams = tab == PlanTab::Teams, support = tab == PlanTab::Support;
    ImGui::PushTextWrapPos();
    ImGui::Spacing();
    if (teams && o.supportOffered >= FireTeam && !o.landing)
    {
        // Bravo and Charlie: those to go of the ones there are
        for (int t = 0; t < o.supportOffered / FireTeam; t++)
        {
            bool goes = o.friendlySupport >= (t + 1) * FireTeam;
            ImGui::PushID(2500 + t);
            const std::string label = "Send " + FireTeamCallsign(t) + " (" + std::to_string(SupportTeamCost) + " manpower)";
            if (ImGui::Checkbox(label.c_str(), &goes))
            {
                // (Charlie never without Bravo)
                s_offers[i].friendlySupport = (goes ? t + 1 : t) * FireTeam;
                if (s_offers[i].friendlySupport == 0)
                {
                    s_offers[i].squadVehicle = -1;
                }
            }
            ImGui::PopID();
        }
    }
    else if (teams)
    {
        ImGui::TextColored(ImColor(Dim), "%s",
                           o.landing ? "Bravo and Charlie land with you." : "No other fire team is offered for this one.");
    }
    if (teams && PlannedSupport(o) < o.friendlySupport)
    {
        ImGui::TextColored(ImColor(Dim), "%s goes in place of one of them: there is no manpower for both.", M2Callsign);
    }
    if (teams && PlannedSupport(o) > 0 && s_state.rank >= TeamKitRank)
    {
        DrawSupportKits(PlannedSupport(o) / FireTeam);
        ImGui::Spacing();
    }
    // the M2 team, sent for this mission only
    if (teams && o.m2Available)
    {
        bool m2 = o.m2Team;
        const std::string label = std::string("Send ") + M2Callsign + ", the support team (" +
                                  std::to_string(M2TeamCost) + " manpower" +
                                  (o.m2DropsTeam ? ", in place of a fire team" : "") + "), with";
        if (ImGui::Checkbox(label.c_str(), &m2))
        {
            s_offers[i].m2Team = m2;
        }
        // (as which: the M2 from a position overlooking the
        // objective, a mortar on call, or Stingers over the team)
        static const char* const kinds[DeltaKindCount] = {"the M2: support by fire",
                                                          "a mortar: fire missions on call",
                                                          "Stingers: air defence",
                                                          "a TOW: anti-tank, overlooking the objective"};
        ImGui::SameLine();
        ImGui::SetNextItemWidth(std::min(260.f, ImGui::GetContentRegionAvail().x));
        // (all of them Delta's from the start; the owner 12-07: only the
        // player's own team buys the mortar and the TOW)
        if (ImGui::BeginCombo("##deltakind", kinds[std::clamp(s_offers[i].deltaKind, 0, DeltaKindCount - 1)]))
        {
            for (int k = 0; k < DeltaKindCount; k++)
            {
                if (ImGui::Selectable(kinds[k], k == s_offers[i].deltaKind))
                {
                    s_offers[i].deltaKind = k;
                }
            }
            ImGui::EndCombo();
        }
    }
    // a vehicle with Bravo or Charlie (one on foot itself), by the campaign's
    // progress
    const bool mounted[2] = {TeamVehicle(o, 0) >= 0, TeamVehicle(o, 1) >= 0};
    const int squads = std::min(2, PlannedSupport(o) / FireTeam);
    const bool attachable = (squads > 0 && !mounted[0]) || (squads > 1 && !mounted[1]);
    if (attachable && o.squadVehicle >= 0 && mounted[o.squadVehicleFor ? 1 : 0])
    {
        s_offers[i].squadVehicleFor = o.squadVehicleFor ? 0 : 1;
    }
    if (teams && attachable && !o.landing)
    {
        std::vector<std::string> labels = {"no vehicle"};
        for (int v = 0; v < SquadVehicleCount; v++)
        {
            labels.push_back(std::string(SquadVehicleName(SquadVehicle(v))) + " (" +
                             std::to_string(SquadVehicleCost(SquadVehicle(v))) + " requisition)");
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(ImColor(Text), "Attach");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(260);
        ImGui::PushID(3000);
        if (ImGui::BeginCombo("##sqveh", labels[o.squadVehicle + 1].c_str()))
        {
            for (int v = -1; v < SquadVehicleCount; v++)
            {
                int others = 0;
                for (const SquadVehicle going : VehiclesGoing(o))
                {
                    others += SquadVehicleCost(going);
                }
                others -= o.squadVehicle >= 0 ? SquadVehicleCost(SquadVehicle(o.squadVehicle)) : 0;
                std::string why = v < 0 ? "" : VehicleProblem(SquadVehicle(v));
                why = !why.empty() || v < 0 || s_state.requisition >= others + SquadVehicleCost(SquadVehicle(v))
                          ? why
                          : "not enough requisition";
                ImGui::BeginDisabled(!why.empty());
                if (ImGui::Selectable((labels[v + 1] + (why.empty() ? "" : ": " + why)).c_str(), v == o.squadVehicle))
                {
                    s_offers[i].squadVehicle = v;
                }
                ImGui::EndDisabled();
            }
            ImGui::EndCombo();
        }
        if (o.squadVehicle >= 0 && squads > 1 && !mounted[0] && !mounted[1])
        {
            ImGui::SameLine();
            ImGui::TextColored(ImColor(Text), "to");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(110);
            const char* squads[] = {"Bravo", "Charlie"};
            int which = o.squadVehicleFor;
            if (ImGui::Combo("##sqvehfor", &which, squads, 2))
            {
                s_offers[i].squadVehicleFor = which;
            }
        }
        ImGui::PopID();
        ImGui::TextColored(ImColor(Dim), "  (lost, it costs twice as much again, and %d manpower)",
                           SquadVehicleLossManpower);
    }
    // a Sergeant's artillery, bought for this mission only
    if (support && !o.artilleryAvailable && !o.casAvailable && !o.airAvailable)
    {
        ImGui::TextColored(ImColor(Dim), "None to be had for this mission.");
    }
    if (support && o.artilleryAvailable)
    {
        bool arty = o.artillery;
        const std::string label = "Buy the battery's support (" + std::to_string(ArtilleryCost) +
                                  " requisition): " + std::to_string(ArtilleryMissions) +
                                  " fire missions, called on the map's radio";
        if (ImGui::Checkbox(label.c_str(), &arty))
        {
            s_offers[i].artillery = arty;
        }
    }
    // a Sergeant's close air support, each aircraft bought for this mission
    for (int a = 0; a < CasAircraftCount; a++)
    {
        if (!support || !((o.casAvailable >> a) & 1))
        {
            continue;
        }
        bool buy = (o.casBought >> a) & 1;
        const std::string label = std::string("Buy CAS: ") + CasName(CasAircraft(a)) + " (" +
                                  std::to_string(CasCost(CasAircraft(a))) +
                                  " requisition), called on the map's radio";
        ImGui::PushID(1000 + a);
        if (ImGui::Checkbox(label.c_str(), &buy))
        {
            s_offers[i].casBought = o.casBought ^ (1u << a); // (ticked or not)
        }
        ImGui::PopID();
    }
    // a Cobra, sent for this mission only
    if (support && o.airAvailable)
    {
        bool air = o.airSupport;
        MissionOffer sent = o;
        sent.airSupport = true;
        const std::string label = "Send a Cobra (" + std::to_string(AirSupportCost) + " manpower; " +
                                  std::to_string(s_state.westAir) +
                                  " with the task force)";
        if (ImGui::Checkbox(label.c_str(), &air))
        {
            s_offers[i].airSupport = air;
        }
        ImGui::TextColored(ImColor(Dim), "  It %s%s.",
                           EscortGoes(sent, MissionInsertion(o).ride) ? "goes in with your helicopter" : "comes in when the assault opens",
                           CiviliansAt(o) ? ", with its gun only: civilians there" : "");
    }
    ImGui::PopTextWrapPos();
    if (o.friendlySupport != before.friendlySupport || o.m2Team != before.m2Team || o.deltaKind != before.deltaKind ||
        o.squadVehicle != before.squadVehicle || o.squadVehicleFor != before.squadVehicleFor ||
        o.artillery != before.artillery || o.casBought != before.casBought || o.airSupport != before.airSupport)
    {
        // (Delta's place by its weapon: one out of its new one's reach given up)
        TeamPlan& delta = s_offers[i].teamPlan[DeltaTeam];
        delta.placed = delta.placed && TeamPlaceProblem(s_state, o, DeltaTeam, delta.at).empty();
        PlanChanged(o);
    }
}

// The boxes of the ship's missile launchers, one along each side (model space,
// as `gr mod` builds it: BuildMissileShip; the other side's mirrored).
struct LauncherBox
{
    float x0 = 2.95f, x1 = 5.05f, y0 = 5.1f, y1 = 10.0f, z0 = -13.3f, z1 = -1.2f;
};

void NoteBurst(const AmmoType* ammo, Vector3Par pos)
{
    if (s_phase != Phase::Running || !s_ship || !ammo || !ammo->explosive || s_ship->IsDammageDestroyed())
    {
        return;
    }
    // (the game centres a model as it loads it, and may turn it round: put back by
    // where the AA man's point is, which the builder has at 0, 7.4, 24.5)
    const Shape* memory = s_ship->GetShape()->MemoryLevel();
    if (!memory || memory->FindNamedSel("gp_sam") < 0)
    {
        return;
    }
    const Vector3 sam = s_ship->GetShape()->MemoryPoint("gp_sam");
    const float bow = sam.Z() < 0 ? -1.f : 1.f; // (his point is towards the bow)
    const Vector3 shift(sam.X(), sam.Y() - 7.4f, sam.Z() - bow * 24.5f);
    const Vector3 in = s_ship->PositionWorldToModel(pos) - shift;
    const Vector3 at(in.X() * bow, in.Y(), in.Z() * bow);
    const bool charge = ammo->_simulation == AmmoShotPipeBomb || ammo->_simulation == AmmoShotTimeBomb;
    const bool shell = ammo->_simulation == AmmoShotShell && (IsHeavyShell(ammo) || (ammo->indirectHit >= 100 && ammo->hit >= 180));
    const bool antiTank = IsShapedCharge(ammo) && ammo->hit >= 100;
    if (!charge && !shell && !antiTank)
    {
        return;
    }
    auto ship = [](const std::string& script)
    {
        GWorld->GetGameState()->VarSet("gpcampship", GameValueExt(static_cast<Object*>(s_ship.GetLink())));
        Exec(script);
    };
    // the launchers: any anti-tank round on one, a charge or a shell by it
    const LauncherBox box;
    for (int side = 0; side < ShipLaunchers; side++)
    {
        const float x = side == 0 ? -at.X() : at.X();
        const float dx = std::max({box.x0 - x, x - box.x1, 0.f}), dy = std::max({box.y0 - at.Y(), at.Y() - box.y1, 0.f}),
                    dz = std::max({box.z0 - at.Z(), at.Z() - box.z1, 0.f});
        const float reach = antiTank ? 1.0f : 3.5f;
        if (s_shipLauncherOut[side] || dx * dx + dy * dy + dz * dz > reach * reach)
        {
            continue;
        }
        s_shipLauncherOut[side] = true;
        const Vector3 middle = s_ship->PositionModelToWorld(
            shift + Vector3((side == 0 ? -0.5f : 0.5f) * bow * (box.x0 + box.x1), box.y1, 0.5f * bow * (box.z0 + box.z1)));
        Exec("gpcampfire1 = \"Fire\" createVehicle [" + Num(middle.X()) + ", " + Num(middle.Z()) + ", 0]; gpcampfire1 setPosASL [" +
             Num(middle.X()) + ", " + Num(middle.Z()) + ", " + Num(middle.Y()) + "]");
        const bool both = s_shipLauncherOut[0] && s_shipLauncherOut[1];
        Hint(both ? "Both of the ship's missile launchers are destroyed." : "One of the ship's missile launchers is destroyed.");
        LOG_INFO(Mission, "Campaign: the ship's launcher {} knocked out by {}", side, static_cast<const char*>(ammo->GetName()));
    }
    // the ship itself: a charge aboard, a howitzer's shell on it
    if (std::fabs(at.Z()) > ShipHalfLength + 2 || std::fabs(at.X()) > 8)
    {
        return;
    }
    if (charge)
    {
        s_shipCharges++;
        LOG_INFO(Mission, "Campaign: a charge aboard the ship ({} of {})", s_shipCharges, ShipChargesToSink);
        if (s_shipCharges >= ShipChargesToSink)
        {
            ship("gpcampship setDammage 1");
        }
        else
        {
            ship("gpcampship setDammage " + Num(std::max(0.6f, s_ship->GetTotalDammage())));
            Hint("The ship is crippled: nothing on it will fire for a long while. One more charge sinks it.");
        }
    }
    else if (shell)
    {
        s_shipShells++;
        LOG_INFO(Mission, "Campaign: a heavy shell on the ship ({} of {})", s_shipShells, ShipShellsToSink);
        if (s_shipShells >= ShipShellsToSink)
        {
            ship("gpcampship setDammage 1");
        }
    }
}

bool IsScreenOpen()
{
    return s_phase == Phase::Choosing || s_phase == Phase::Debrief || s_reportOpen || s_fireOpen || s_casOpen || s_medOpen;
}

void Draw()
{
    // the outro is watched from here as well: Update does not run while its
    // camera is on, and this does every frame
    if (s_phase == Phase::Outro)
    {
        s_clock = Now();
        UpdateOutro();
    }
    // (a cutscene likewise: its camera on, Update does not run)
    if (s_phase == Phase::Cutscene)
    {
        s_clock = Now();
        UpdateCutscene();
    }
    if (s_reportOpen)
    {
        DrawReport();
        return;
    }
    if (s_fireOpen)
    {
        DrawFire();
        return;
    }
    if (s_casOpen)
    {
        DrawCas();
        return;
    }
    if (s_medOpen)
    {
        DrawMedevac();
        return;
    }
    if (!IsScreenOpen())
    {
        return;
    }
    if (s_phase == Phase::Choosing)
    {
        // (something done between turns changed them: the one picked stays picked)
        if (s_offersStale)
        {
            const std::string picked = s_selected < int(s_offers.size()) ? s_offers[s_selected].title : std::string();
            MakeOffers();
            for (size_t i = 0; i < s_offers.size(); i++)
            {
                s_selected = s_offers[i].title == picked ? int(i) : s_selected;
            }
        }
        // the men of whoever the plan is for; their gear picked again when that changes
        const int whose = s_planning && s_selected < int(s_offers.size()) ? s_offers[s_selected].special : int(SpecialNone);
        if (s_state.between.rosterOut != whose)
        {
            UseRoster(s_state, whose);
            s_geared = false;
        }
    }
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, GreenTheme::Screen);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1); // (buttons and boxes stand out from the black)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(io.DisplaySize.x * 0.03f, io.DisplaySize.y * 0.04f));
    ImGui::Begin("##campaign", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings);

    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextColored(ImColor(Accent), "%s: %s", s_sample ? "SAMPLE MISSION" : "CAMPAIGN", s_state.world.c_str());
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(ImColor(Dim), "%s    Turn %d    Requisition %d    Manpower %d    Operations points %d    %s",
                       ClockText(s_state, s_state.minutes).c_str(), s_state.turn, s_state.requisition, s_state.manpower,
                       s_state.between.points,
                       s_state.landed ? "Base established" : "Choose where to land");
    ImGui::Separator();
    ImGui::Spacing();

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (s_phase == Phase::Choosing && s_confirmNew)
    {
        avail.y -= ImGui::GetFrameHeightWithSpacing(); // (the start date's row under it all)
    }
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
    const bool planning = s_phase == Phase::Choosing && s_planning && shown;
    if (planning)
    {
        MakePlan(*shown);
        view.origin = s_plan.corner;
        view.world = s_plan.size;
        DrawPlanMap(view, *shown);
    }
    else
    {
        ImGui::GetWindowDrawList()->PushClipRect(view.min, ImVec2(view.min.x + view.size, view.min.y + view.size), true);
        DrawMap(view, shown);
        ImGui::GetWindowDrawList()->PopClipRect();
    }
    const bool area = s_phase == Phase::Choosing && !planning && s_areaPick;
    if (area)
    {
        ImDrawList* d = ImGui::GetWindowDrawList();
        d->PushClipRect(view.min, ImVec2(view.min.x + view.size, view.min.y + view.size), true);
        if (const std::optional<Pos> battery = BatteryAt(s_state))
        {
            d->AddCircle(view.To(*battery), view.Metres(ArtilleryRange), Friendly, 96, 1.5f);
            MapText(d, view.To(*battery), Friendly, "battery");
        }
        if (s_areaPlaced)
        {
            const ImVec2 c = view.To(s_areaAt);
            const float r = std::max(5.f, view.Metres(AreaFireReach));
            d->AddCircleFilled(c, r, IM_COL32(255, 80, 60, 70));
            d->AddCircle(c, r, Hostile, 0, 2);
        }
        d->PopClipRect();
    }
    if (planning && s_planTab == PlanTab::Teams && TeamsPlannable(*shown))
    {
        const bool clicked = ImGui::InvisibleButton("##planmap", ImVec2(view.size, view.size));
        PlanTeamInput(s_offers[s_selected], view, clicked);
    }
    else if (planning && s_planTab == PlanTab::Plan && InsertionChoosable(*shown))
    {
        if (ImGui::InvisibleButton("##planmap", ImVec2(view.size, view.size)))
        {
            PlaceInsertion(s_offers[s_selected], view.From(io.MousePos));
        }
        if (ImGui::IsItemHovered())
        {
            // (the distance from the objective under the cursor, and whether it will do)
            const Pos at = view.From(io.MousePos);
            const std::string why = InsertionGroundProblem(*shown, MeansOf(*shown), at);
            ImGui::SetTooltip("%d m from the objective%s%s", int(Distance(at, shown->objective)), why.empty() ? "" : "\n",
                              why.c_str());
        }
    }
    else if (area)
    {
        if (ImGui::InvisibleButton("##areamap", ImVec2(view.size, view.size)))
        {
            s_areaAt = view.From(io.MousePos);
            s_areaPlaced = true;
        }
        if (ImGui::IsItemHovered())
        {
            const Pos at = view.From(io.MousePos);
            std::string why;
            AreaFireAvailable(s_state, at, &why);
            ImGui::SetTooltip("Grid %s%s%s", GridText(at).c_str(), why.empty() ? "" : "\n", why.c_str());
        }
    }
    else
    {
        ImGui::Dummy(ImVec2(view.size, view.size));
    }
    ImGui::SameLine(0, io.DisplaySize.x * 0.02f);

    ImGui::BeginChild("side", ImVec2(0, view.size), ImGuiChildFlags_None, ImGuiWindowFlags_NoBackground);
    if (s_phase == Phase::Debrief)
    {
        // the war over (CampaignOutcome): its verdict above the mission's
        if (s_state.outcome != CampaignGoesOn)
        {
            ImGui::SetWindowFontScale(1.8f);
            ImGui::TextColored(ImColor(s_state.outcome == CampaignLost ? Hostile : Friendly), "%s",
                               CampaignResultTitle(s_state.outcome));
            ImGui::SetWindowFontScale(1.0f);
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ImColor(Text), "%s", s_state.outcomeWhy.c_str());
            ImGui::PopTextWrapPos();
            ImGui::Separator();
        }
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
        ImGui::TextColored(ImColor(Dim), s_sample ? "A sample mission: your campaign is as it was." : "The campaign is saved.");
        ImGui::Spacing();
        const float bw = ImGui::GetContentRegionAvail().x;
        // straight on to planning the next mission (the campaign mission
        // started again), or out to the main menu
        // (the war over: on to the campaign's end, a new one begun from there)
        if (s_sample)
        {
            // (again from its plan, as it was planned; another town from the main menu)
            // (automated tests: GP_TEST_AGAIN presses it once)
            static bool pressed = false;
            const bool press = !pressed && getenv("GP_TEST_AGAIN");
            pressed = pressed || press;
            if (ImGui::Button("Play it again", ImVec2(bw * 0.6f, 0)) || press)
            {
                CloseScreen();
                s_phase = Phase::Idle;
                Retry();
                DisplayMission::RequestRetry();
            }
        }
        else if (ImGui::Button(s_state.outcome != CampaignGoesOn ? "Campaign summary" : s_mission.special ? "Back to the island map" : "Next mission", ImVec2(bw * 0.6f, 0)))
        {
            CloseScreen();
            s_phase = Phase::Idle;
            s_canRestart = false; // (the result stands: the next mission)
            DisplayMission::RequestRetry();
        }
        ImGui::SameLine();
        if (ImGui::Button(s_sample ? "Exit" : "Exit campaign", ImVec2(0, 0)))
        {
            CloseScreen();
            s_phase = Phase::Idle;
            s_canRestart = false; // (the result stands)
            DisplayMission::RequestAbort();
        }
    }
    else if (planning)
    {
        ImGui::SetWindowFontScale(1.3f);
        ImGui::PushTextWrapPos();
        ImGui::TextColored(ImColor(Accent), "%s", shown->title.c_str());
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopTextWrapPos();
        if (ImGui::BeginTabBar("##plantabs"))
        {
            MissionOffer& offer = s_offers[s_selected];
            const PlanTab was = s_planTab;
            if (ImGui::BeginTabItem("Plan", nullptr, TourTab(PlanTab::Plan)))
            {
                s_planTab = PlanTab::Plan;
                ImGui::PushTextWrapPos();
                DrawOfferBrief(offer, false);
                ImGui::PopTextWrapPos();
                DrawObjectives();
                DrawInsertion(offer);
                DrawPlanText(offer);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Roster", nullptr, TourTab(PlanTab::Roster)))
            {
                s_planTab = PlanTab::Roster;
                DrawRoster(false);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Armory", nullptr, TourTab(PlanTab::Armory)))
            {
                s_planTab = PlanTab::Armory;
                DrawArmory(false);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Teams", nullptr, TourTab(PlanTab::Teams)))
            {
                s_planTab = PlanTab::Teams;
                DrawOfferOptions(s_selected, PlanTab::Teams);
                DrawTeamPlans(offer);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Support", nullptr, TourTab(PlanTab::Support)))
            {
                s_planTab = PlanTab::Support;
                DrawOfferOptions(s_selected, PlanTab::Support);
                ImGui::EndTabItem();
            }
            if (s_sample && ImGui::BeginTabItem("Test", nullptr, TourTab(PlanTab::Test)))
            {
                s_planTab = PlanTab::Test;
                DrawTests();
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
            if (s_planTab != was)
            {
                s_planNote.clear();
            }
        }
    }
    else
    {
        // a promotion: told of before the next mission is picked
        if (s_state.promotedTo >= 0)
        {
            ImGui::OpenPopup("Promotion");
        }
        ImGui::SetNextWindowSize(ImVec2(ImGui::GetIO().DisplaySize.x * 0.4f, 0));
        if (ImGui::BeginPopupModal("Promotion", nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar))
        {
            const float size = ImGui::GetTextLineHeight() * 4;
            const ImVec2 at = ImGui::GetCursorScreenPos();
            DrawInsignia(ImGui::GetWindowDrawList(), at, size, s_state.promotedTo);
            ImGui::SetCursorScreenPos(ImVec2(at.x + size, at.y));
            ImGui::SetWindowFontScale(1.4f);
            ImGui::TextColored(ImColor(Accent), "PROMOTED");
            ImGui::SetWindowFontScale(1.0f);
            ImGui::SetCursorScreenPos(ImVec2(at.x + size, ImGui::GetCursorScreenPos().y));
            ImGui::TextColored(ImColor(Text), "You are now a %s.", RankName(s_state.promotedTo));
            ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + size * 1.1f));
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ImColor(Dim), "%s", RankPerks(s_state.promotedTo).c_str());
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
            if (ImGui::Button("Carry on", ImVec2(ImGui::GetContentRegionAvail().x, 0)))
            {
                s_state.promotedTo = -1;
                WriteSave();
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        // the war over: its verdict, no more missions (a new campaign below)
        if (s_state.outcome != CampaignGoesOn)
        {
            ImGui::SetWindowFontScale(1.8f);
            ImGui::TextColored(ImColor(s_state.outcome == CampaignLost ? Hostile : Friendly), "%s",
                               CampaignResultTitle(s_state.outcome));
            ImGui::SetWindowFontScale(1.0f);
            ImGui::PushTextWrapPos();
            ImGui::TextColored(ImColor(Text), "%s", s_state.outcomeWhy.c_str());
            ImGui::TextColored(ImColor(Dim), "The campaign is over after %d operations. Start a new one below.",
                               s_state.operations);
            ImGui::PopTextWrapPos();
            ImGui::Spacing();
        }
        // hard mode: chosen before the landing (HardModeOperations operations,
        // then the war scored by the island held)
        else if (!s_state.landed && s_state.turn == 0)
        {
            bool hard = s_state.hardMode;
            if (ImGui::Checkbox("Hard mode: the war scored after 30 operations", &hard))
            {
                s_state.hardMode = hard;
                WriteSave();
            }
            ImGui::Spacing();
        }
        else if (s_state.hardMode)
        {
            ImGui::TextColored(ImColor(Dim), "Hard mode: %d operations left (recons not counted).",
                               std::max(0, HardModeOperations - s_state.operations));
            ImGui::Spacing();
        }
        if (s_areaPick)
        {
            DrawAreaFire();
        }
        ImGui::TextColored(ImColor(Accent), "MISSIONS");
        ImGui::Spacing();
        for (int i = 0; i < int(s_offers.size()); i++)
        {
            const MissionOffer& o = s_offers[i];
            if (o.special && (i == 0 || !s_offers[i - 1].special))
            {
                ImGui::Spacing();
                ImGui::TextColored(ImColor(Accent), "BEFORE THE ENEMY'S TURN");
            }
            ImGui::PushID(i);
            const bool selected = i == s_selected;
            if (ImGui::Selectable(o.title.c_str(), selected, ImGuiSelectableFlags_AllowDoubleClick))
            {
                s_selected = i;
                // (a double click: straight to its plan)
                s_planning = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            }
            if (o.withoutYou >= 0)
            {
                // (urgent: what becomes of it if he goes elsewhere)
                ImGui::SameLine();
                ImGui::TextColored(ImColor(o.withoutYou < 0.4f ? Hostile : Dim), "(%d%% without you)",
                                   int(std::lround(o.withoutYou * 20)) * 5);
            }
            ImGui::PopID();
            if (selected)
            {
                ImGui::Indent();
                ImGui::PushTextWrapPos();
                DrawOfferBrief(o);
                // (what goes with it is chosen on its plan)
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
        DrawBetween();
        DrawArmory();
        DrawStrategic();
        DrawRoster();
        DrawAir();
        DrawCasualties();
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
        static bool autoStarted = false; // (automated tests: GP_CAMPAIGN_AUTOSTART presses it once)
        const bool autoStart = !autoStarted && getenv("GP_CAMPAIGN_AUTOSTART") && !s_offers.empty() && TourOver();
        if (!TourOver() && s_tourFrom < 0 && !s_offers.empty())
        {
            s_planning = true;
            s_tourFrom = Now();
        }
        autoStarted = autoStarted || autoStart;
        // the island: on to the plan of the mission picked; the plan: the squad's
        // gear, then the start (once it is picked), or back to the island
        bool gear = autoStart, start = false;
        if (planning)
        {
            if (!s_geared)
            {
                gear = ImGui::Button("Squad and gear", ImVec2(w * 0.3f, 0)) || gear;
            }
            else
            {
                // (automated tests: the gear closed, straight on)
                start = ImGui::Button("Start mission", ImVec2(w * 0.3f, 0)) || autoStarted;
                ImGui::SameLine();
                gear = ImGui::Button("Squad and gear", ImVec2(w * 0.2f, 0));
            }
            ImGui::SameLine();
            if (ImGui::Button("Back to the island map", ImVec2(w * 0.2f, 0)))
            {
                s_planning = false;
            }
            if (!s_geared)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImColor(Dim), "Pick the squad and gear, then start from here.");
            }
        }
        else if (!s_offers.empty() && ImGui::Button("Plan mission", ImVec2(w * 0.3f, 0)))
        {
            s_planning = true;
        }
        if (gear || start)
        {
            if (const char* delta = getenv("GP_TEST_DELTA"); autoStart && delta && s_offers[s_selected].m2Available)
            {
                s_offers[s_selected].m2Team = true;
                s_offers[s_selected].deltaKind = std::string(delta) == "mortar" ? int(DeltaKind::Mortar)
                                                 : std::string(delta) == "stinger" ? int(DeltaKind::Stinger)
                                                 : std::string(delta) == "tow"     ? int(DeltaKind::TOW)
                                                                                   : int(DeltaKind::M2);
            }
            if (const char* pick = getenv("GP_TEST_PICK"); autoStart && pick)
            {
                // (automated tests: the first offer of that type)
                for (size_t k = 0; k < s_offers.size(); k++)
                {
                    const MissionType t = s_offers[k].type;
                    const std::string want = pick;
                    if ((want == "offensive" && IsOffensive(s_offers[k])) ||
                        (want == "intercept" && t == MissionType::Intercept) ||
                        (want == "saboteurs" && t == MissionType::Saboteurs) || (want == "raid" && t == MissionType::Raid) ||
                        (want == "defend" && t == MissionType::Defend) || (want == "recon" && t == MissionType::Recon) ||
                        (want == "assault" && t == MissionType::Assault))
                    {
                        s_selected = int(k);
                        break;
                    }
                }
            }
            if (const char* veh = getenv("GP_TEST_SQUADVEH"); autoStart && veh)
            {
                s_offers[s_selected].squadVehicle = atoi(veh); // (automated tests)
            }
            if (autoStart && getenv("GP_TEST_FIRE"))
            {
                s_offers[s_selected].artillery = s_offers[s_selected].artilleryAvailable;
                s_offers[s_selected].casBought = s_offers[s_selected].casAvailable;
            }
            s_mission = s_offers[s_selected];
            // (Delta in place of a fire team: the manpower for one or the other)
            s_mission.friendlySupport = PlannedSupport(s_mission);
            KeepPlan(s_state, s_offers[s_selected]);
            UseRoster(s_state, s_mission.special);
            WriteSave();
            CloseScreen(true);
        }
        if (start)
        {
            s_phase = Phase::Running;
            s_planning = s_geared = false;
            StartRunning();
        }
        else if (gear)
        {
            // the team's gear picked first (the mission waits), on soldiers
            // still standing where the mission began: built once it closes
            // (picked aboard the Black Hawk, the picks did not stay)
            // (each man starts on his class and weapons from the last mission)
            SyncSquad();
            OpenGear(0);
            if (WeaponSelect::IsOpen())
            {
                s_phase = Phase::Gear;
            }
            else
            {
                BackToPlan(); // (no gear screen: automated tests)
            }
        }
        ImGui::SameLine();
        if (planning)
        {
            // (the island's own buttons are there)
        }
        else if (s_sample)
        {
            if (ImGui::Button("Another town", ImVec2(w * 0.2f, 0)))
            {
                NewSample(s_sampleTown + 1);
                TurnPositions();
                OpenScreen();
            }
        }
        else if (!s_confirmNew)
        {
            if (ImGui::Button("New campaign", ImVec2(w * 0.2f, 0)))
            {
                s_confirmNew = true;
                // (as this one began)
                s_newMonth = s_state.startMonth, s_newDay = s_state.startDay;
            }
        }
        else
        {
            ImGui::NewLine();
            DrawStartDate();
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
        // out to the main menu; everything up to the last mission is in the
        // save, and the campaign mission picks it up again
        ImGui::SameLine();
        if (!planning && ImGui::Button("Exit", ImVec2(w * 0.12f, 0)))
        {
            s_confirmExit = true;
        }
        if (s_confirmExit && !planning)
        {
            ImGui::SameLine();
            ImGui::TextColored(ImColor(Text), s_sample ? "Exit to the main menu?" : "Exit to the main menu? Your progress is saved.");
            ImGui::SameLine();
            if (ImGui::Button("Exit now"))
            {
                s_confirmExit = false;
                CloseScreen();
                s_phase = Phase::Idle;
                DisplayMission::RequestAbort();
            }
            ImGui::SameLine();
            if (ImGui::Button("Stay"))
            {
                s_confirmExit = false;
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();
    GreenTheme::Pop();
}
} // namespace Poseidon::Campaign
