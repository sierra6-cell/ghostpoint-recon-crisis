#pragma once

// The dynamic campaign's war state and rules, with no engine dependencies
// (plain C++, unit tested on its own). The campaign director
// (Campaign.hpp) feeds it the island's sites, turns its mission offers into
// missions, and hands it back what happened in them.
//
// Positions are world metres: x east, z north, as the engine's Vector3 X and
// Z (script positions [x, z, height]).

#include <cstdint>
#include <functional>
#include <optional>
#include <map>
#include <string>
#include <vector>

namespace Poseidon::Campaign
{
struct Pos
{
    float x = 0;
    float z = 0;
};

float Distance(Pos a, Pos b);
// The war's own dice, 0 to 1 (its saved generator).
struct CampaignState;
float WarRoll(CampaignState& state);

enum class Side
{
    West,
    East,
    Resistance,
    None,
};

// What a site is. Towns come from the world's map names (CfgWorlds >> world
// >> Names: NameCityCapital, NameCity, NameVillage, NameLocal), hills from the
// landscape's mountain tops.
enum class SiteKind
{
    Capital,
    City,
    Village,
    Local,
    Hill,
};

// Strategic points (key terrain, in doctrine's terms): what the game finds
// on the island (the airfield's hangars and towers, the military base, the
// port's pier and cranes, the hospitals, the fuel stations, the castle and
// the towns on high ground) and what holding each gives:
// - airfield: precision strikes and parachute insertions (to come);
// - military base: manpower every turn; heavier armour (to come);
// - port: requisition and manpower every turn;
// - fuel: heavier armour (to come);
// - hospital: men lost cost less manpower (some of the wounded come back);
// - high ground: fresh intel every turn on every garrison within 3 km;
//   artillery called from further (to come).
// Each makes a site worth more (requisition, manpower) and more strongly held.
enum Feature : uint32_t
{
    FeatureAirfield = 1,
    FeaturePort = 2,
    FeatureMilitaryBase = 4,
    FeatureFuel = 8,
    FeatureHospital = 16,
    FeatureHighGround = 32,
};
// "airfield, fuel station"
std::string FeatureText(uint32_t features);
// Requisition for taking a site with these features (100 for one with none).
int SiteValue(uint32_t features);
// Manpower it brings in when taken (ManpowerForSite for one with none).
int SiteManpower(uint32_t features);
// Manpower it brings in every turn it is held, by its worth (1 for one with
// no features; a port and a base have their own, larger, trickle on top).
int SiteManpowerPerTurn(uint32_t features);
// Soldiers its garrison has on top of what its kind gives it.
int GarrisonFor(uint32_t features);
// How far a site on high ground sees, and the trickles every turn
constexpr float HighGroundView = 3000;
constexpr int PortRequisition = 15, PortManpower = 5, BaseManpower = 10;
constexpr int HospitalLossCost = 3;

struct Site
{
    int id = 0;
    std::string name;
    SiteKind kind = SiteKind::Village;
    Pos pos;
    Side owner = Side::None;
    int scoutedTurn = -1; // last turn a recon team looked at it
    uint32_t features = 0; // strategic features (Feature flags)
};

// A site as the engine reports it at campaign start.
struct SiteSeed
{
    std::string name;
    SiteKind kind = SiteKind::Village;
    Pos pos;
    bool mainland = true; // on the island's largest land mass (not an islet)
    float coast = 0;      // metres to the sea
    uint32_t features = 0; // strategic features (Feature flags) the game found there
};

enum class UnitKind
{
    Infantry, // garrison or rifle unit
    Recon,    // the player's team
    Patrol,   // moving infantry
    Headquarters,
    Checkpoint, // a few men holding a crossroads
    DefenceLine, // dug in at a treeline covering a town
    Counterattack, // forming up to retake a site of ours (`guards`), until it goes in
    Reserve,       // the enemy commander's reserve behind an objective of our offensive
    Scout,         // his recon patrol: out to `guards` (a site of ours) by `route`, then home (guards -1)
    Spetsnaz,      // his saboteurs, put down at `pos` by helicopter, after our asset `guards` (at `route`)
};

// NATO echelon by strength: team up to 5, squad up to 13, platoon up to 45,
// company above.
enum class Echelon
{
    Team,
    Squad,
    Platoon,
    Company,
};
Echelon EchelonFor(int strength);

struct Unit
{
    int id = 0;
    Side side = Side::East;
    UnitKind kind = UnitKind::Infantry;
    int strength = 0;      // soldiers alive
    int startStrength = 0; // at campaign start
    Pos pos;
    int siteId = -1;  // the site it holds, or -1
    float morale = 1; // 0..1, for later phases
    Pos route;        // a road patrol's other end (it walks pos to route and back); = pos otherwise
    int guards = -1;  // a defence line: the site whose approaches it holds
};

// What one side believes about one enemy unit.
struct Intel
{
    int unitId = 0;
    Pos pos; // where it was seen (or a rough guess)
    UnitKind kind = UnitKind::Infantry;
    int seen = 0; // soldiers actually counted, 0 when only reported
    int low = 0;  // estimated strength range
    int high = 0;
    int turn = 0;         // when it was last refreshed
    float confidence = 0; // 0..1; falls with every hour it is not refreshed
    int64_t seenAt = 0;   // campaign clock (minutes) when it was last refreshed
};

enum class MissionType
{
    Assault, // take a site: clear its garrison, then hold it
    Recon,   // see a site's garrison without being seen, then get out
    Defend,  // hold a site of ours against a counterattack (targetUnitId)
    Rescue,  // CSAR: reach a downed aircrew of ours and bring them out (downedId)
    Hunt,    // find a downed enemy aircrew and capture (or kill) them before they get away (downedId)
    Intercept, // catch an enemy recon patrol (targetUnitId) before it gets back across its lines
    Saboteurs, // stop his saboteurs (targetUnitId) before they destroy one of our assets
    Raid,      // destroy one of his HQ assets (raidAsset) at siteId, then get back out
};

// The air war. Each side's helicopters: the task force's Cobras off its ship
// (WestAirStart, AirfieldAircraft more while it holds an airfield), the
// East's Hinds (EastAirStart, more while it holds one). One of ours may go
// with an assault, a defence or a rescue (the player chooses, for
// AirSupportCost manpower); one of theirs comes to a strategic site's aid,
// always once the East is on guard (EnemyPosture 2), and hunts for a downed
// crew of ours half the time. One lost is replaced every AirReplaceTurns.
constexpr int WestAirStart = 1, EastAirStart = 2, AirfieldAircraft = 2, AirReplaceTurns = 3;
constexpr int AirSupportCost = 12;
// An aircraft down (shot down or crashed) with its crew alive on the ground:
// ours to be rescued (a CSAR mission, offered at once), theirs to be hunted;
// left for another mission, ours are taken prisoner (held at the nearest
// garrison, freed when it is taken) and theirs get back to their lines, and
// either way the East learns what they saw (its garrisons on alert for
// EastAlertTurns).
struct Downed
{
    int id = 0;
    Side side = Side::West;
    Pos pos;              // where it came down
    int crew = 0;         // alive on the ground
    int64_t at = 0;       // campaign clock (minutes)
    std::string aircraft; // "Cobra", "Hind"
};
struct Prisoners
{
    int siteId = -1;
    int count = 0;
};
constexpr int EastAlertTurns = 3;
constexpr int RescueReward = 60, CaptureReward = 120, HuntKillReward = 20;
constexpr int RescueManpower = 10; // (a crew brought back is a crew that flies again)
constexpr int FreedManpower = 5;   // each prisoner freed

// How a team of ours carries out its part, as planned on the planning screen
// (the owner 12-29). Bravo and Charlie, and as far as it goes for them, Delta.
// What sends it in:
enum class TeamGo
{
    Opens,   // the radio call, or the assault opening (your fire, a defender down)
    AtOnce,  // as soon as it is in position
    Contact, // as Opens, and once it is fired at itself
    Radio,   // the radio call only, whatever happens
};
enum class TeamRole
{
    Assault,
    SupportByFire, // closes up to a firing position only
    AntiTank,      // his vehicles first
};
enum class TeamTask
{
    Attack,
    Suppress, // from where it is, on the objective
    CutOff,   // from where it is, on whoever leaves the objective or comes to it
};
// Delta's M2: at the enemy it sees, at the objective whether it sees him or not, or both
enum class FireRule
{
    Both,
    Aimed,
    Area,
};
// A point of a team's way in, and how it goes there from the one before.
struct PlanPoint
{
    Pos at;
    int pace = 1;   // slow, normal, fast
    int rules = 4;  // as its orders in the mission (UI SquadRules): Recon, Assault, Aggressive, 4 Return Fire
    int stance = 0; // as it likes, crouched, down
};
constexpr int PlanRouteMost = 8;
struct TeamPlan
{
    bool placed = false; // `at` is his choice, else the game's suggestion stands
    Pos at;
    float watch = -1; // the bearing it watches from there, degrees (-1: the objective)
    TeamGo go = TeamGo::Opens;
    TeamRole role = TeamRole::Assault;
    TeamTask task = TeamTask::Attack;
    std::vector<PlanPoint> route; // on its way there
    // Delta only
    bool started = false; // it goes in at `start`
    Pos start;
    FireRule fire = FireRule::Both;
    bool reposition = false; // the M2 or TOW moves when it can't see the objective
    int vehicle = -1;        // the team is this vehicle (SquadVehicle) and its crew
};

// How the player has the team go in (MissionPlan.hpp); Suggested: as the game picks.
enum class InsertBy
{
    Suggested,
    Foot,
    Vehicle,
    Helicopter,
    HelicopterJump, // by parachute from a Black Hawk
    PlaneJump,      // ... from a plane, high over his air defences (an airfield held)
};
struct MissionOffer
{
    int id = 0;
    MissionType type = MissionType::Assault;
    int siteId = -1;
    int targetUnitId = -1; // the enemy unit there as the intel says (-1: none known)
    Pos objective;
    Pos insertion;
    float boundary = 0;      // radius round the middle of insertion and objective
    Pos centre;              // the boundary's centre
    int friendlySupport = 0; // an AI rifle squad sent along (soldiers), 0 = none
    int supportWanted = 0;   // what intel calls for (more than friendlySupport: not paid for)
    uint32_t siteFeatures = 0; // the objective's strategic features (an assault: what taking it gives)
    int lossCost = 5;          // manpower a man lost costs (less with a hospital held)
    bool m2Available = false;  // the M2 team may go with it (the player chooses)
    bool m2Team = false;       // ... and goes
    bool m2DropsTeam = false;  // ... in place of a fire team (no manpower for both)
    int deltaKind = 0;         // ... as which (DeltaKind)
    // a vehicle with Bravo or Charlie (SquadVehicle; -1: none)
    int squadVehicle = -1;
    int squadVehicleFor = 0; // 0 Bravo, 1 Charlie
    // an assault's secondary objective: a checkpoint intel knows of on the
    // way in (-1: none), and where intel puts it
    int secondaryUnitId = -1;
    Pos secondary;
    bool landing = false;    // the campaign's first mission: seize the landing zone
    // ... put ashore by boats (no dry ground out of the enemy's hearing for
    // the Black Hawks: a coastal objective); `seaward` out on the open sea
    // off the beach, where the boats come in from
    bool boat = false;
    Pos seaward;
    int64_t start = 0;       // campaign clock (minutes) at insertion
    std::string title;
    std::string brief;
    // the air war: one of our helicopters may go (and does, when chosen); one
    // of theirs comes; the downed crew a rescue or a hunt is for
    bool airAvailable = false;
    bool airSupport = false;
    // a Sergeant's artillery: the battery at the main base in range (and
    // requisition for it); bought for the mission
    bool artilleryAvailable = false;
    bool artillery = false;
    // ... and close air support: the aircraft that may be bought (bits by
    // CasAircraft) and those bought
    uint32_t casAvailable = 0;
    uint32_t casBought = 0;
    bool enemyAir = false;
    int downedId = -1;
    // what speaks for and against it (the landing's choices): each starts
    // with '+' (for), '-' (against) or ' ' (neither)
    std::vector<std::string> notes;
    // an offensive (OffensivePlan): its objectives in order (sites; the
    // first is siteId, the last the strategic one), their features and
    // garrisons, and the enemy's reserve behind them
    std::vector<int> stages;
    std::vector<uint32_t> stageFeatures;
    std::vector<int> stageUnits;
    int reserveUnitId = -1;
    // the front (FrontGap): the gap in the enemy's line it goes through (-1:
    // none crossed); a road in from our lines (RoadLinked: else tracked
    // vehicles or a Black Hawk, at a cost, and one fire team at most on
    // foot); what the ride in cost in manpower (set when it goes in)
    float gap = -1;
    bool roadIn = true;
    int rideCost = 0;
    // a multi-prong attack's (ProngShares): which (0 his, which we defend
    // against; 1 ours), and this location's share of manpower and
    // requisition (-1: the whole of them)
    int prong = -1;
    int allotManpower = -1, allotRequisition = -1;
    // a raid's target: one of his HQ assets (Asset::id, EnemyAssets)
    int raidAsset = -1;
    // an urgent one: the chance it goes well without the player (Unattended; -1: not one)
    float withoutYou = -1;
    // one of the special teams' (SpecialKind, BetweenTurns.hpp): extra, before the turn's own
    int special = 0;
    // a sniper's: the garrison's officer (a raid, with no raidAsset)
    bool officer = false;
    // his submarine's: the battery's fire missions given for it, not bought
    bool strikeGranted = false;
    // the player's plan (MissionPlan): how he goes in, and the point moved by
    // him; as the game suggested it (kept once `suggested`), and the fire teams
    // it offered (friendlySupport: those that go)
    InsertBy insertBy = InsertBy::Suggested;
    bool insertionMoved = false;
    bool suggested = false;
    Pos suggestedInsertion, suggestedCentre;
    float suggestedBoundary = 0;
    int supportOffered = -1;
    TeamPlan teamPlan[3]; // Bravo's, Charlie's and Delta's
    // a field position's recon, raid or defence (PositionMissions.hpp):
    // FieldPosition::id, no site; what the texts call it
    int positionId = -1;
    std::string place;
    // one of his radar BRM-1Ks in the area (Radar::id, -1: none): the game puts it
    // there with its guards; an assault takes it as a secondary objective when
    // it was reported (radarReported)
    int radarId = -1;
    bool radarReported = false;
};

// The recon report (sent from the map's radio on a recon): what was seen,
// how many, and where (a 6-figure grid reference: 100 m squares).
enum class ReportKind
{
    Infantry, // his garrison: at the objective, in its posts, on its squares
    Armour,
    Vehicles, // trucks and cars
    Support,  // supply trucks and ammo
    Aircraft,
    StaticWeapon, // machine guns and grenade launchers on mounts
    Roving,       // infantry on a roving patrol
    PatrolCamp,   // a patrol camp of his (the owner 12-29: found by following its patrol)
};
constexpr int ReportKindCount = 8;
const char* ReportKindName(ReportKind kind);

struct ReportLine
{
    ReportKind kind = ReportKind::Infantry;
    int count = 0;
    Pos pos;            // the middle of the reported grid square
    bool right = false; // roughly right (the game checks it against what was there)
    int unitId = -1;    // ... of this enemy unit's men (-1: the one nearest)
};

// A 6-figure grid reference ("034071": easting 034, northing 071, in 100 m
// squares from the map's south-west corner) and the middle of its square;
// false when it is not 6 digits.
bool ParseGrid(const std::string& text, Pos& middle);
std::string GridText(Pos pos);
// Roughly right: something there, the count within about a third (at least
// one either way). The square is right when what was there is within one
// square of it (ReportSlack).
bool ReportRight(int reported, int actual);
constexpr float ReportSlack = 100;
// Requisition for each roughly right line (at most ReportPaidLines of them),
// and how far from a report an enemy unit takes its count into intel (a
// road patrol: from anywhere along its road).
// Requisition for each enemy killed, and for bringing the whole team back (a
// share of it for part of the team).
constexpr int RequisitionPerKill = 5;
constexpr int RequisitionTeamBack = 25;
constexpr int ReportReward = 60; // (4x the first 15: plenty to spend it on now)
constexpr int ReportPaidLines = 6;
constexpr float ReportReach = 300;

// Where everything a report could name was at one moment (the game keeps
// one every 15 s of the mission). A line is roughly right when it is right
// for any of them: a patrol counts in the square it was in when the team saw
// it, as well as wherever it has walked on to. `actual`: the count in its
// square at the best of them.
struct ReportSighting
{
    ReportKind kind = ReportKind::Infantry;
    Pos pos;
    int group = -1;  // the men of one group: reported as one
    int unitId = -1; // the enemy unit it is of
    bool hasHome = false; // it has a square of its own, or a place it roves round
    Pos home;
};
using ReportSnapshot = std::vector<ReportSighting>;
int ReportCount(const ReportSnapshot& snapshot, ReportKind kind, Pos middle);
bool ReportLineRight(const ReportLine& line, const std::vector<ReportSnapshot>& history, int& actual);
// The whole report (the owner 12-29): sets each line's `right` (and `unitId`).
// Infantry goes by its groups: a line is right for one group's count, where
// that group was seen or at its own square (a roving patrol: within
// ReportRovingReach of either), however many others were near; or for the
// count of all of them there. One group is not paid for twice.
constexpr float ReportRovingReach = 500;
void ScoreReport(std::vector<ReportLine>& lines, const std::vector<ReportSnapshot>& history, std::vector<int>& actual);

// What happened in a mission, as the director collects it.
struct Spotted
{
    int unitId = 0;
    int seen = 0; // soldiers of it the player's side knew about
    Pos pos;
};

struct EnemyLoss
{
    int unitId = 0;
    int killed = 0;
};

struct MissionResult
{
    int offerId = 0;
    bool objectiveDone = false;
    int friendlyStart = 0; // the player's team at insertion
    int friendlyLost = 0;
    int supportLost = 0;
    int garrisonLost = 0; // our own base and towns' men lost
    int positionLost = 0; // the men of the field position the mission was about lost
    int m2Lost = 0;       // the M2 team's men lost
    int minutes = 0; // how long the mission took, insertion to the end
    bool documents = false; // the command post's map table and radio searched
    bool campPapers = false; // the papers in a patrol camp of his taken
    bool alerted = false;   // a patrol or checkpoint saw the team before the assault
    bool secondaryDone = false; // the checkpoint on the way cleared
    std::vector<int> fireTeamLost; // men lost by each fire team sent, in order (Bravo, Charlie)
    std::vector<ReportLine> report; // a recon's report (the last one sent)
    std::vector<EnemyLoss> enemyLosses;
    std::vector<Spotted> spotted;
    // the air war: aircraft lost in the mission (crew: alive on the ground at
    // its end), and a rescue's or a hunt's crew
    struct AircraftDown
    {
        Side side = Side::West;
        Pos pos;
        int crew = 0;
        std::string aircraft;
        bool cas = false; // close air support: not the task force's helicopters
    };
    std::vector<AircraftDown> aircraftDown;
    std::vector<int> soldiersLost; // the roster's soldiers killed (their ids)
    // men brought back alive but hurt (the medic system): not among the lost above
    enum class WoundedOf
    {
        Team,
        Support, // (Bravo, Charlie)
        Garrison,
        Delta
    };
    struct WoundedMan
    {
        WoundedOf of = WoundedOf::Team;
        int soldier = -1;     // the roster's (his id), -1: no name of his own
        bool returns = false; // false: he lives, but goes home
        int days = 0;         // in hospital
    };
    std::vector<WoundedMan> wounded;
    int crewRescued = 0;  // a rescue: brought out
    int crewCaptured = 0; // a hunt: taken
    int crewKilled = 0;   // either: dead
    std::vector<int> casLost; // close air support lost (CasAircraft)
    bool squadVehicleLost = false; // the vehicle with Bravo or Charlie
    std::vector<int> teamVehiclesLost; // the vehicles that were teams themselves (SquadVehicle)
    int stagesTaken = 0;           // an offensive: its objectives taken, in order
    bool reserveCommitted = false; // ... the enemy's reserve sent in
    bool assetLost = false;        // saboteurs: they destroyed what they came for
    bool enemyHqHit = false;       // his HQ's command post vehicle destroyed
    bool enemyReconHit = false;    // his HQ's BRM-1K destroyed
    bool enemyScudHit = false;     // his Scud launcher destroyed
    bool enemyShipHit = false;     // his missile ship sunk
    int enemyShipLaunchers = 0;    // ... its missile launchers knocked out (0 to 2), afloat or not
    bool enemyShipCrippled = false; // ... a C4 charge aboard: afloat, nothing on it works
    bool enemySubHit = false;      // his submarine sunk
    bool officerKilled = false;    // the garrison's officer (MissionOffer::officer)
    int commander = 0;             // General Guba: 1 taken alive, 2 killed
    // his radar BRM-1K in the area (MissionOffer::radarId): its guards saw the
    // team; its logs taken (a recon); destroyed; taken intact (an assault)
    bool radarSpotted = false;
    bool radarIntel = false;
    bool radarDestroyed = false;
    bool radarCaptured = false;
    std::vector<std::pair<int, int>> enemyVehicles; // a counterattack's vehicles: (EnemyVehicle, VehicleFate)
};

// Manpower: the forces the task force can send with the team, a pool of its
// own (apart from requisition, which is the armory's). Sending a fire team
// costs SupportTeamCost (the landing's are free), every man lost costs
// SupportLossCost (the team's own; a bit less for the other squads', who are replaced
// from it), every site taken brings in ManpowerForSite, and ManpowerPerTurn comes
// in as replacements every turn, whatever the mission was. An assault gets the
// fire teams manpower allows, up to what intel calls for.
constexpr int ManpowerStart = 60;
constexpr int SupportTeamCost = 10;
constexpr int SupportLossCost = 5;
constexpr int ManpowerForSite = 40;
constexpr int ManpowerPerTurn = 3;
// A recon done brings in ReconManpower, and every roughly right line of its
// report more (ReportLineManpower), up to ReportManpowerMax in all.
constexpr int ReconManpower = 8;
constexpr int ReportManpowerMax = 18;

// Callsigns: the player's team, and the fire teams sent with it (the first
// "Bravo", the second "Charlie": the stock campaign's, which its radio lines
// name; HQ is Papa Bear), each with its record over the
// campaign: missions gone out on, men lost (killed; each replaced).
constexpr const char* PlayerCallsign = "Alpha"; // the player is Alpha One
// The M2 team (3 men, the gun in parts: receiver, tripod, barrel and
// ammunition): sent with an assault for M2TeamCost manpower, once
// M2TeamSites sites are held; it sets the gun up on a support-by-fire
// position overlooking the objective and fires on it once the assault opens.
constexpr const char* M2Callsign = "Delta";
constexpr int M2TeamCost = 8;
constexpr int M2TeamSites = 2;
std::string FireTeamCallsign(int index);
struct TeamRecord
{
    std::string callsign;
    int missions = 0;
    int lost = 0;
};

// A man of the team (by his ID in the group): the class picked for him on
// the gear screen and his weapons, one per slot (weapon, sidearm, launcher;
// "": none), with their magazines. A replacement takes the same.
struct RosterEntry
{
    int id = 0;
    std::string kit;
    std::vector<std::string> weapons;
    std::vector<std::vector<int>> counts;
    // the soldier (the roster: the task force's men, each of a class, kept
    // from mission to mission): his name, the missions he came back from
    // (his experience), the fire team he goes out in (0: none, stays back;
    // 1-3: Alpha-1 to Alpha-3) and whether he is the team leader (the
    // player's man: always out, in Alpha-1)
    std::string name;
    int missions = 0;
    int team = 0;
    bool leader = false;
};
// The roster's soldiers: experience (missions survived) makes them better
// (SoldierSkill, the AI's skill: aim, spotting, nerve under fire); more are
// recruited for requisition (RecruitCost, by class); the player takes out
// as many as his rank allows (MaxTeam), in up to three fire teams.
constexpr int StartReserves = 4; // (a rifleman, a gunner, a medic, an engineer)
constexpr int MaxFireTeams = 3;
float SoldierSkill(int missions);
float SoldierExperience(int missions); // 0..1, for the meter
int RecruitCost(const std::string& kit);
// Why a soldier of class `kit` cannot be recruited now ("" when he can).
struct CampaignState;
std::string CannotRecruit(const CampaignState& state, const std::string& kit);
bool Recruit(CampaignState& state, const std::string& kit);
int TeamCount(const CampaignState& state); // soldiers in fire teams
// Puts soldier `id` in fire team `team` (0: back on the roster); false when
// the player's rank allows no more out, or he is the leader taken back.
bool AssignTeam(CampaignState& state, int id, int team);
// A campaign begun before the roster (its soldiers unnamed): names them, the
// first the leader, all in Alpha-1, and adds StartReserves.
void EnsureRoster(CampaignState& state);
// A name no soldier of the roster has.
std::string SoldierName(CampaignState& state);
int SoldierId(const CampaignState& state); // a new one

// The player's rank: PFC, Specialist, Corporal, Sergeant, Sergeant First
// Class, Master Sergeant. Rank points come from missions done (an assault
// most, a recon least, a recon's right report lines a good deal more) and go
// for men lost (the team's own more than another squad's) and for a recon
// seen; more lost than gained comes off the points toward the next rank, never
// below none of them (no demotion).
constexpr int RankCount = 6;
const char* RankName(int rank);   // "Private First Class"
const char* RankAbbrev(int rank); // "PFC"
int RankThreshold(int rank);      // points from `rank` to the next (0: the top)
int MaxTeam(int rank);            // the team the player may lead: 4, 6, then 8
std::string RankPerks(int rank);  // what a promotion to `rank` lets him do
constexpr int RankAssault = 40, RankDefend = 35, RankRescue = 30, RankHunt = 25, RankRecon = 20;
constexpr int RankPerReportLine = 4, RankPerManLost = 8, RankPerOtherLost = 4, RankSeenOnRecon = 10;
struct MissionOffer;
struct MissionResult;
struct Patient
{
    int64_t back = 0; // the campaign clock
    int manpower = 0;
    int soldier = -1;
};
// The wounded (the medic system, docs/MEDIC-PLAN.md): a man brought back alive
// costs the manpower of a man lost, and gives it back when he returns from the
// hospital. The roster's stays on it meanwhile, out of the teams.
const Patient* InHospital(const CampaignState& state, int soldier); // null: he is not
std::string HospitalText(const CampaignState& state, const Patient& patient); // "back in 5 days"
int WoundedManpower(const MissionOffer& offer, const MissionResult& result);
void TakeWounded(CampaignState& state, const MissionOffer& offer, const MissionResult& result, std::vector<std::string>& lines);
// Those whose time has come, back.
void ReturnWounded(CampaignState& state, std::vector<std::string>& lines);
// A man fit to lead made the leader when there is none (a new one, if nobody is).
void ReplaceLeader(CampaignState& state, std::vector<std::string>& lines);
// A mission's rank points: what it earned and what it cost.
void RankPointsFor(const MissionOffer& offer, const MissionResult& result, int& earned, int& lost);

// A road between two sites (read from the island's road net), with no other
// site on it.
struct RoadLink
{
    int a = -1, b = -1;
    float length = 0;
};

// Where a garrison beaten at `pos` falls back to: the nearest of his garrisons
// still standing, but for `siteId`'s own; null: nowhere.
const Unit* RefugeFrom(const CampaignState& state, Pos pos, int siteId);

// The campaign's cutscenes (the owner 11-28): what happened between missions that
// is worth seeing, queued as it happens (CampaignState::cutscenes) and played
// before the next campaign screen opens, each with its music and radio:
// - Beachhead: the landing's site taken: a time-lapse of Chinooks bringing in
//   troops and stores, and the camp going up (pos: the base).
// - Sabotage: an asset of ours destroyed by his saboteurs or a Scud: the
//   devastation (pos: where; text: what).
// - Vehicles: armour or aircraft coming to a side (an airfield taken or
//   retaken; our squad vehicles at the rank that brings them): them being
//   brought in (side; detail 0 armour, 1 helicopters; pos: where).
// - CrashSite: an aircraft down with its crew alive, before the rescue or the
//   hunt: the wreck, the crew running (side: whose; pos: where; text: what).
// - Prisoners: enemy taken (an aircrew, saboteurs, General Guba): brought
//   into our camp (pos: the base; detail: how many; text: who).
enum class CutsceneKind
{
    Beachhead,
    Sabotage,
    Vehicles,
    CrashSite,
    Prisoners,
    Counterattack, // his first counterattack massing, seen from our site (pos: where it forms up; at: our site; detail: men)
    SiteFalls,     // a strategic point or the capital taken by either side (side: the taker; detail 1: the capital)
    Guba,          // General Guba taken (detail 1) or killed (2), at his HQ (pos)
    Ending,        // the war over (detail: CampaignResult), an epilogue (pos: the capital or the base)
};
struct Cutscene
{
    CutsceneKind kind = CutsceneKind::Beachhead;
    Side side = Side::West;
    Pos pos;
    int detail = 0;
    std::string text;
    Pos at; // a second place: (Counterattack) our site it is seen from
};

// One of his radar BRM-1Ks (the owner 12-08), out in the woods watching our lines:
// where; the turn it moves on (its radar off till quietUntil, then up again
// somewhere else); our recon reported it where it is now (the battery can fire
// on it, an assault in its area takes it as a secondary objective)
struct Radar
{
    int id = 0;
    Pos pos;
    int moveTurn = 0;
    int quietUntil = -1;
    bool reported = false;
};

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
    Ambush,      // at the edge of the woods by a road
    MortarPit,   // its mortars support the sites near it
    SupplyPoint, // what is set up near it is ready sooner
    AirDefence,  // a gun and missiles on open high ground
};
// A field position of either side (PositionPlan.hpp): a camp, an overlook, an
// outpost. `pos` and `turn` set every piece of it (PlacePosition).
struct FieldPosition
{
    int id = 0;
    Side side = Side::East;
    PositionKind kind = PositionKind::PatrolCamp;
    Pos pos;
    float turn = 0;   // degrees
    float facing = 0; // degrees
    int siteId = -1;  // the site it is there for
    int strength = 0; // its men
    int sinceTurn = 0;   // there since
    int hitTurn = -100;  // last attacked, shelled or struck
    bool leaving = false; // it held, and goes elsewhere before the next turn
    bool known = false;   // the other side knows where it is
    bool watch = false;   // an overlook watching a town of the other side's
    float ready = 1;      // how far it is set up (0 to 1): all it does is scaled by it
    float gain = 0.25f;   // ... and by how much more each turn
    int launchers = 0;    // its static anti-tank missile launchers
    int mortars = 0;
};
// One destroyed or taken: none of its kind for that site before `until`.
struct PositionGap
{
    Side side = Side::East;
    PositionKind kind = PositionKind::PatrolCamp;
    int siteId = -1;
    int until = 0;
};

// An urgent mission the player did not take, and what goes to it in his place
// (Unattended.hpp).
struct Unattended
{
    MissionType type = MissionType::Defend;
    int id = -1; // the enemy unit, or the crew down (Downed::id)
    Pos at;
    int holders = 0; // our men there already
    int teams = 0;   // fire teams sent
    bool guns = false, aircraft = false, vehicles = false;
    float theirs = 0;
    float chance = 0; // that it goes our way
};

struct CampaignState
{
    int version = 1;
    std::string world;
    uint32_t seed = 0;
    uint32_t rng = 0; // the generator's running state, saved
    int turn = 0;
    // the campaign clock: minutes since the start date's midnight
    int startYear = 1999, startMonth = 7, startDay = 17;
    int64_t minutes = 4 * 60 + 30; // the landing goes in at dawn
    int requisition = 0;
    int manpower = ManpowerStart; // for the support sent with the team (ManpowerFor)
    int nextId = 1;
    int playerUnitId = -1;
    bool landed = false;
    int mostTaken = 0; // the most sites taken since the landing held at any time (EnemyPosture)
    int baseSiteId = -1; // the main base (the landing's site): the enemy never counterattacks it
    // the HQ (its command post, officer, command track, ammo crates, helicopter):
    // at the base, moved away from the front after a Scud hit or once the
    // enemy knows where it is (-1: the base); his Scuds aimed where he last
    // knew it to be (-1: nowhere yet)
    int hqSiteId = -1, scudAim = -1;
    // (the owner 12-08) the HQ camp out in the field (HqPos): where, and how many
    // times it has moved (its assets' ids change with it: what he knew of
    // them is of no use after); his Scud's aim there (scudAimSet)
    bool hqField = false;
    Pos hqPos;
    int hqMoves = 0;
    // our HQ camp and the vehicle pool with it: how far set up, and what it
    // gains a turn: 0.5 the turn it moved, from HqStruckReady up over
    // HqStruckTurns after a Scud hit it (the owner 2026-12-13); till then no attack
    // on two fronts of ours, and after a hit fewer replacements
    float hqReady = 1, hqGain = 0.5f;
    bool scudAimSet = false;
    Pos scudAimPos;
    // the word he had of the HQ there: which camp of ours (hqMoves), when, and
    // how exactly (metres either way); ScudError
    int scudAimMove = -1, scudAimTurn = 0;
    float scudAimError = 0;
    // the last mission planned (MissionPlan: KeepPlan, RecallPlan)
    struct Plan
    {
        int turn = -1, type = 0, siteId = -1, unitId = -1, special = 0;
        Pos objective;
        int insertBy = 0;
        bool moved = false;
        Pos insertion;
        int support = 0, delta = -1, vehicle = -1, vehicleFor = 0;
        bool artillery = false, air = false;
        uint32_t cas = 0;
        TeamPlan teams[3];
    };
    Plan plan;
    // his radar BRM-1Ks out in the woods (Radar), the last one's id, and no new
    // one before radarNextTurn (one lost is replaced in time)
    std::vector<Radar> radars;
    int radarSerial = 0;
    int radarNextTurn = 0;
    int lastCounterattackTurn = -100;
    std::vector<int> landingSites; // choices for the first mission
    std::vector<Site> sites;
    std::vector<Unit> units;
    std::vector<Intel> intel; // the West's picture of the East
    std::vector<RoadLink> roads; // the roads between the sites (none: every site reachable)
    std::vector<int> eastKnows;  // our sites his recon patrols have seen and reported (ScoutPatrols)
    std::vector<int> eastAssets; // our assets he has learned of otherwise (Asset::id)
    int lastSpetsnazTurn = -100; // his last sabotage operation
    int lastTeamTurn = -100;     // the last team of his of any kind to come in (EnemyTeamDue)
    // what he has given up on (ScoutGiveUp, ...): our sites his recon patrols
    // were stopped going to and our assets his saboteurs were stopped going
    // for (id, how many); our sites his counterattacks were beaten off at
    // (site id: how many, the biggest one's men)
    std::map<int, int> scoutsStopped, saboteursStopped;
    struct Retake
    {
        int failed = 0;
        int men = 0;
    };
    std::map<int, Retake> retakes;
    // the HQ assets lost (each side's command post and command track): a
    // command post's loss cuts that side's radio reports until ...RadioDownUntil,
    // a command track's slows its reinforcements until ...ReinforceSlowUntil;
    // his lost so far; the last turn our battery fired on his
    int eastRadioDownUntil = -1, eastReinforceSlowUntil = -1;
    int westRadioDownUntil = -1, westReinforceSlowUntil = -1;
    int eastHqLost = 0, eastReconLost = 0;
    int lastHqFireTurn = -100;
    // his Scud: lost until eastScudDownUntil (then replaced), lost so far, its last strike
    int eastScudDownUntil = -1, eastScudLost = 0, lastScudTurn = -100;
    // his missile ship and his submarine (the owner 12-24): where each ties up
    // (found on the island by the game; no site: none), and whether it is sunk
    struct Berth
    {
        int siteId = -1;  // the site it lies by: his, or it has put to sea
        Pos pos;          // the middle of the hull
        float facing = 0; // the bow's bearing, radians
        Pos shore;        // on the land beside it
        bool sunk = false;
    };
    Berth shipBerth, subBerth;
    // the ship's missile launchers out of action, till they are repaired
    int shipLaunchersOut = 0, shipRepairedTurn = -1;
    bool shipReported = false; // (its coming in told once)
    // his armour (CounterattackVehicles): what he has, what is being
    // repaired (kind, the turn it is back), what is lost for good and what
    // its crews abandoned (for the resistance, later); his vehicles lost
    // lately (each counterattack's, a third off each time); his
    // counterattacks so far
    struct ArmourPool
    {
        int stock[4] = {99, 24, 6, 4}; // trucks, BMP-1s, BMP-2s, T-72s
        std::vector<std::pair<int, int>> repairs;
        int lost[4] = {0, 0, 0, 0};
        int abandoned[4] = {0, 0, 0, 0};
        int recentLosses = 0;
        int counterattacks = 0;
    } armour;
    // the initiative: each side's multi-prong attack (ProngPlan), and the
    // turn each last made the other answer it (an attack of ours he had to
    // answer; one of his we had to)
    struct ProngPlan
    {
        int staging = -1;         // the site it is massed at (-1: none planned)
        std::vector<int> targets; // the sites it goes at, at once
        int readyTurn = -1;       // the turn it goes in
        bool known = false;       // (his) our outposts have seen the massing
        std::vector<int> attacks; // (his) the counterattacks it launched
        int bonusMen = 0;         // the player's unused share, to the other locations (men)
        int lastTurn = -100;      // the last one launched or broken up
        bool hit = false;         // (ours) its staging area's assets hit by his saboteurs
    } eastProng, westProng;
    int westPressure = -100, eastPressure = -100;
    // the field positions (PositionTurn): those there, those lost lately, and the
    // last turn they were gone over (-1: never, an older save too)
    std::vector<FieldPosition> positions;
    std::vector<PositionGap> positionGaps;
    int positionsTurn = -1;
    // what is done between turns (BetweenTurns.hpp)
    struct Between
    {
        int points = 3; // operations points
        struct Upgrade
        {
            int level = 0;
            int turn = -1; // the last one built
        };
        std::map<int, Upgrade> upgrades; // by site
        std::map<int, int> shaken;       // his units: until which turn
        struct Alarm
        {
            Pos at;
            int until = 0;
        };
        std::vector<Alarm> alarms; // his garrisons near here are on alert
        struct Team
        {
            int usedTurn = -1;
            int readyTurn = 0; // after losses
            std::vector<RosterEntry> roster;
        };
        Team teams[3];      // by SpecialKind (0: none)
        int rosterOut = 0;  // whose men `roster` holds: the regulars', or a special team's
        std::vector<RosterEntry> regulars; // ... kept here while it is not theirs
        int huntTurn = -1, hunted = -1;    // a fire team sent after the saboteurs: when, and which
        std::vector<Pos> spoiled;          // his positions destroyed: he does not come back there
        std::vector<int> assaults;         // the sites on offer to assault when a special team went out
        int assaultsTurn = -1;
    } between;
    // what goes to the urgent missions the last one left (Apply to EnemyTurn,
    // the same moment: not saved)
    std::vector<Unattended> unattended;
    std::vector<std::string> log;
    std::vector<std::string> unlocked; // the armory's items bought (ArmoryItem::id)
    std::vector<RosterEntry> roster;   // the team's classes and loadouts, kept from mission to mission
    // the wounded who will be back: when (the campaign clock), the manpower that
    // comes back with him, and who he is (the roster's id, -1: one of the others)
    std::vector<Patient> hospital;
    std::vector<TeamRecord> teams;     // each callsign's missions and men lost
    // the last fight (an assault, or the team seen): what puts the lines on alert
    Pos lastFight;
    int64_t lastFightAt = -1;
    // the air war: each side's helicopters, crews down, ours held prisoner,
    // the East on alert from what its crews saw (until that turn)
    int westAir = WestAirStart;
    int eastAir = EastAirStart;
    std::vector<Downed> downed;
    std::vector<Prisoners> prisoners;
    int eastAlertUntil = -1;
    // close air support lost: the assaults each aircraft sits out still (by CasAircraft)
    int casGrounded[4] = {0, 0, 0, 0};
    // an SFC's choice of the other squads' kit (Bravo, Charlie): TeamType and option
    int supportKit[2][2] = {{0, 0}, {0, 0}};
    // what the enemy commander has learned of how we fight (EnemyAdaptation)
    struct Lessons
    {
        int reconSpotted = 0;        // our recons seen
        int nightAssaults = 0;       // our assaults at night
        int heavyGuns = 0;           // missions our M2 came on
        int counterattacksFailed = 0; // his counterattacks beaten off
        int aircraftLost = 0;        // his helicopters brought down
        int armourSeen = 0;          // missions our armour came on
    } lessons;
    // the friendly commander's offensive (OffensivePlan): a strategic
    // objective and the objectives on the way to it, in order
    struct Offensive
    {
        int target = -1;          // the strategic objective (a site), -1: none planned
        std::vector<int> stages;  // the objectives in order, the target last
        int plannedTurn = -1;
        int reserveId = -1;       // the enemy's reserve behind it (a Reserve unit)
        int nextTurn = 0;         // no new plan before this turn (after a failure)
        int recentLosses = 0;     // our men lost lately (each mission's, a third off each turn)
        int counterFrom = -1;     // the reserve unused: it counterattacks this site next (EnemyTurn)
    } offensive;
    // the player's rank, his points toward the next one, and a promotion to
    // tell him of before the next mission (-1: none)
    int rank = 0;
    int rankPoints = 0;
    int promotedTo = -1;
    // how the war ends (CampaignOutcome): hard mode (chosen at the start: the
    // war scored after HardModeOperations operations); the outcome once
    // decided (CampaignResult) and why
    bool hardMode = false;
    int operations = 0; // the operations so far, recons not counted (an older save: its turns)
    // General Guba, the enemy commander (AssetKind::Commander): 0 at large, 1
    // taken alive, 2 killed; either way the war is won (CampaignOutcome)
    int gubaFate = 0;
    // his command without Guba: no counterattacks, multi-prong attacks,
    // saboteurs or Scud strikes before this turn (EastLeaderless)
    int eastLeaderlessUntil = -1;
    // the cutscenes queued since the last campaign screen (played, then cleared)
    std::vector<Cutscene> cutscenes;
    int outcome = 0;
    std::string outcomeWhy;

    const Site* FindSite(int id) const;
    Site* FindSite(int id);
    const Unit* FindUnit(int id) const;
    Unit* FindUnit(int id);
    const Intel* FindIntel(int unitId) const;
    // the living enemy unit holding a site, or null
    const Unit* GarrisonOf(int siteId) const;
};

// The date the campaign clock starts on, the nearest there is to the one given
// (31 February: the 28th or 29th).
constexpr int FirstStartYear = 1980, LastStartYear = 2030;
void SetStartDate(CampaignState& state, int year, int month, int day);

// A date and time on the campaign clock.
struct DateTime
{
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
};
DateTime ClockAt(const CampaignState& state, int64_t minutes);
constexpr int64_t RestAfterAssault = 4 * 60; // minutes, consolidating a taken site
// "18 Jul 1999 05:10"
std::string ClockText(const CampaignState& state, int64_t minutes);

// When a mission planned at `ready` actually goes in: assaults wait for
// first light rather than go in between 22:00 and 04:30; recons wait for
// dark (20:30) rather than go in between 06:00 and 19:00.
// (`firstLight`: minutes after midnight, by the time of year: FirstLight)
int64_t StartTime(MissionType type, int64_t ready, int firstLight = 4 * 60 + 30);
int FirstLight(const CampaignState& state, int64_t minutes);

// The weather on the campaign clock: not random from mission to mission, but
// fronts passing over the island (one every two or three days, the sky
// clouding over ahead of each, rain under the thick of it, clearing behind),
// with morning mist in the valleys on clear nights. The same for a campaign
// (its seed) at the same hour.
struct Weather
{
    float overcast = 0; // 0..1
    float fog = 0;      // 0..1
    float rain = 0;     // 0..1
};
Weather WeatherAt(const CampaignState& state, int64_t minutes);
// "clear", "overcast, rain", "fog"...
std::string WeatherText(const Weather& weather);

// A fresh campaign on `world` from its sites: NATO lands, the East holds the
// towns and some hills; the West knows only roughly where the big garrisons
// are.
// Between the towns: a patrol of 3 to 5 on the road from each town to each
// of its two nearest neighbours within 3.5 km (at most 10), and a
// checkpoint of 3 or 4 at the `crossroads` (the game finds them on the road
// net) 400 m or more from any site and 800 m from each other (at most 10);
// none of them known to intel.
CampaignState Generate(const std::string& world, const std::vector<SiteSeed>& seeds, uint32_t seed,
                       const std::vector<Pos>& crossroads = {});
// A campaign begun before the strategic points: each seed's features on its
// site (by name), and a site added (held by the East, garrisoned) for each
// strategic point not at one. Returns the sites changed or added.
int AddFeatures(CampaignState& state, const std::vector<SiteSeed>& seeds);
// Whether the West holds a site with `feature`.
bool HeldFeature(const CampaignState& state, uint32_t feature);
// How many helicopters a side can have (WestAirStart / EastAirStart, more
// with an airfield).
int AirCap(const CampaignState& state, Side side);
const Downed* FindDowned(const CampaignState& state, int id);
// An offer's secondary objective: "checkpoint" or "defence line".
std::string SecondaryName(const CampaignState& state, const MissionOffer& offer);
// The East's posture, as the war goes against it: at first its garrisons sit
// in the town squares, not expecting attack (0); with 2 or more towns taken
// it fortifies the towns (sandbagged strongpoints, emplaced machine guns at
// their edges) (1); with 4 or more it also holds defence lines in the
// treelines round them (2): DefenceLine units of 3 to 6 (more with
// commotion), sandbagged at the edge of the woods 250 to 400 m out towards
// us, a tent and a fire deeper in, a pair walking the edge. A town's line
// falls back with its garrison when the town is taken. It goes by the most
// sites taken at any time (mostTaken), so a site won back does not make the
// enemy relax.
int SitesTaken(const CampaignState& state);
int EnemyPosture(const CampaignState& state);
constexpr float DefenceLineOut = 320;
constexpr int MaxDefenceLine = 6;
// A defence line on alert (a fight within 3 km in the last day): its fires
// are out.
bool DefenceAlert(const CampaignState& state, Pos at, int64_t now);

// The missions the player can pick now.
std::vector<MissionOffer> Offers(const CampaignState& state);

// The friendly commander's large-scale offensive. Once the task force has a
// foothold (OffensiveSites taken) and the enemy is answering with heavier
// units (trucks and armour in his counterattacks, helicopters, or his towns
// dug in), the commander weighs what he has (manpower for two fire teams and
// more), how it has gone lately (our recent losses), the player (his rank
// and his points) and intel, and picks a strategic objective (a strategic
// point, a city or the capital, within OffensiveReach of our sites) and the
// enemy-held sites on the way to it (within OffensiveCorridor of the line,
// at most OffensiveStages in all). Each of them is reconned first (the recon
// offers come first); then the offensive is offered: one mission, the
// objectives taken in order, the fire teams flanking each in turn.
// The enemy holds a reserve behind the strategic objective: slow at an
// objective (OffensiveSlow), it reinforces the next one (the strategic
// objective, if that is next); very slow (OffensiveVerySlow), the one being
// fought for; it takes longer to come at night. Unused, it counterattacks the
// last objective taken the next turn (a Defend mission).
// With too many casualties (OffensiveCasualties of the force down), the
// mission ends with the last objective taken held. Every objective not taken
// costs rank points, requisition and manpower, and reinforces the strategic
// objective (which wants a new recon); the commander waits a while before the
// next offensive.
constexpr int OffensiveSites = 3;
constexpr int OffensiveRank = 2;       // a Corporal's at least
constexpr int OffensiveManpower = 40;  // two fire teams and some to spare
constexpr int OffensiveLossesMax = 8;  // recent losses this high: not now
constexpr float OffensiveReach = 5000;
constexpr float OffensiveCorridor = 900;
constexpr int OffensiveStages = 3;
constexpr int OffensiveSupport = 2 * 4; // two fire teams
constexpr int OffensiveStageMax = 16;  // an objective intel puts higher: not one for us
constexpr float OffensiveSlow = 20 * 60, OffensiveVerySlow = 35 * 60; // s at an objective
constexpr float OffensiveReserveDay = 3 * 60, OffensiveReserveNight = 8 * 60; // s for the reserve to come
constexpr float OffensiveCasualties = 0.5f;
constexpr int OffensiveFailRank = 15, OffensiveFailRequisition = 40, OffensiveFailManpower = 10;
constexpr int OffensiveFailReinforce = 3; // men added to the strategic objective per objective failed
constexpr int OffensiveCooldown = 4;
constexpr int OffensiveBonus = 30;        // rank points for taking the strategic objective
constexpr int OffensiveReserveMin = 4, OffensiveReserveMax = 10;
// Why no offensive is planned now ("" when one can be).
std::string OffensiveBlocked(const CampaignState& state);
// Plans (or drops) the offensive after a turn; lines for the debriefing.
void OffensivePlan(CampaignState& state, std::vector<std::string>& lines);
// The offensive's objectives that want a recon first.
std::vector<int> OffensiveReconsNeeded(const CampaignState& state);
bool IsOffensive(const MissionOffer& offer);

// The front and the roads (both sides'). The front runs through the
// forwardmost sites held: a way from one of our sites to a site of theirs
// crosses it between the sites intel knows of within FrontReach of it, one
// on each side; the gap between them is their distance apart less the
// ground each garrison holds (FrontHold). Through a gap of ReconGap or more
// a recon goes; through one of AttackGap or more, an attack on what lies
// behind ("Attack through the gap"). A site is supplied while its owner's
// roads (or tracks, between sites TrackLink apart) run from it, through
// sites the owner holds, to the owner's rear: for us the base or a port;
// for the enemy the capital, a military base, an airfield or a port, or a
// site of his out of our reach. A garrison of his cut off is short of
// supplies and morale (CutMorale): weaker, sends no one and is sent no one,
// gives up sooner, and is open to an attack the turn after; a site of ours
// cut off and CutOffReach from any of ours that is not gets no Defend
// mission when it is counterattacked (no one gets there in time): its own
// men's strength against the attack's decides it.
constexpr float FrontHold = 300;
constexpr float FrontReach = 1500;
constexpr float ReconGap = 500, AttackGap = 1000;
constexpr float TrackLink = 1200;
constexpr float CutOffReach = 2000;
constexpr float CutMorale = 0.5f;
constexpr int CutGarrisonHolders = 6; // our men holding a site, with 2 more for each site of ours within 1.5 km
constexpr int TrackedRideCost = 5, AirliftRideCost = 6; // manpower, with no road in
// The gap the way from `from` to `to` crosses (-1: no front crossed; 0:
// none, a garrison sits on the way).
float FrontGap(const CampaignState& state, Pos from, const Site& to);
// A road runs from a site of `side` straight to site `siteId`.
bool RoadLinked(const CampaignState& state, int siteId, Side side);
// Site `siteId` is on its owner's supply roads (above).
bool Supplied(const CampaignState& state, int siteId);
// A site of ours cut off too far for the team to get there in time.
bool OutOfReach(const CampaignState& state, int siteId);
// Our men holding a site of ours, and what a site is worth.
int Holders(const CampaignState& state, const Site& site);
float SiteWorth(const CampaignState& state, const Site& site);
// The enemy garrisons' morale by their supply (cut off: CutMorale); lines
// for the debriefing on what was cut off or opened again.
std::vector<std::string> UpdateSupply(CampaignState& state);

// How much likelier `side`'s weapons are to stop in a mission at `at`
// (StoppageChance): CutStoppage times when the nearest site of `side` within
// StoppageReach is cut off from supply (Supplied), and 1 + (1 - morale) times
// by the mean morale of its units within StoppageReach.
constexpr float StoppageReach = 3000;
constexpr float CutStoppage = 2;
float AreaStoppageFactor(const CampaignState& state, Pos at, Side side);

// His recon patrols (UnitKind::Scout): each turn (EnemyTurn) he sends one
// (two once on guard) of 3 or 4 from a garrison near our front through a
// gap of ReconGap or more in it towards a site of ours he has not seen, the
// most worth seeing first. One walks ScoutLeg a turn there and back. On the
// way, each ScoutStep of it may be seen: by each site of ours within
// ScoutWatch (the high ground's HighGroundView), and by our helicopters over
// our lines (none where his AA is), far less in the woods (the game's
// SetWoodsProbe). Seen, intel has it and the next offers include
// intercepting it: the team after it, a Black Hawk overhead calling where it
// is; taken prisoner its men talk (every garrison within 3 km of its home
// pinned down), killed they tell a little. Back across his lines it reports
// what it saw (eastKnows: he counterattacks those sites the more readily),
// and the mission is failed, not to be tried again.
constexpr int ScoutMen = 4;
constexpr float ScoutLeg = 2000, ScoutStep = 250, ScoutWatch = 1500;
constexpr float ScoutSiteSees = 0.1f, ScoutAirSees = 0.05f, ScoutWoods = 0.35f;
constexpr float ScoutReach = 4000; // the sites of ours his patrols go to: this near his
constexpr int ScoutCaptureReward = 60, ScoutKillReward = 10;
// A Spetsnaz recon team (a Scout whose morale is SpetsnazScout): through a
// gap of AttackGap or more, once he is on guard and has helicopters, half
// his patrols; put down by helicopter 1 km short of its target (the
// helicopter seen 7 times in 10: a rough grid), and only a third as easy
// to see on its way as a patrol on foot.
constexpr float SpetsnazScout = 2.f;
constexpr float SpetsnazScoutSeen = 0.35f;
bool IsSpetsnazScout(const Unit& u);
void SetWoodsProbe(std::function<bool(Pos)> woods);
std::vector<std::string> ScoutPatrols(CampaignState& state);
// His teams behind our lines (recon patrols, Spetsnaz recon, saboteurs) come
// in one a turn at most, and for two turns after one no other does (the owner
// 12-31); those already out go on.
constexpr int EnemyTeamGap = 3;
bool EnemyTeamDue(const CampaignState& state);

// Our strategic assets (OurAssets), from the sites held: at the base, the
// command post with its officer, the command M113, ammunition crates and
// the helicopters on the ground; at a military base (else the base) an
// ammunition truck and a repair truck; at a fuel station (else the base) a
// fuel truck. The enemy knows of those at the sites his recon patrols have
// seen (eastKnows), and some learned when he retakes a site of ours
// (eastAssets: the convoy routes through it, and by chance another).
enum class AssetKind
{
    AmmoTruck,
    FuelTruck,
    RepairTruck,
    AmmoCrates,
    CommandPost,
    CommandTrack,
    Helicopter,
    Officer,
    Convoy, // a supply convoy's route (ConvoyRoutes): siteId its far end, `from` its near one
    Scud,   // his Scud launcher (EnemyAssets only)
    Commander, // General Guba, the enemy commander, at his HQ (EnemyAssets only; to capture or kill)
    MissileShip, // his missile ship, moored (EnemyAssets only; MissileShipIn)
    Submarine,   // his submarine, moored (EnemyAssets only; SubmarineIn)
};
constexpr int AssetKindCount = 13;
struct Asset
{
    int id = 0; // site * 16 + kind
    AssetKind kind = AssetKind::AmmoCrates;
    int siteId = -1;
    Pos pos;
    int from = -1; // a convoy's: the site it sets out from
    bool field = false; // the HQ camp's, out in the field: his knowing of siteId tells him nothing of it
};
const char* AssetName(AssetKind kind);  // "the ammunition truck"
const char* AssetClass(AssetKind kind); // the game's class for it
// "the supply convoy from Provins to Figari", else AssetName
std::string AssetLabel(const CampaignState& state, const Asset& asset);
// Our supply convoys' routes: from the base out along the roads between our
// sites (each road once, the nearer end first), the convoys on them on a
// schedule. The enemy learns of those touching a site his recon patrols
// saw, and of those by a site of ours he retakes.
std::vector<RoadLink> ConvoyRoutes(const CampaignState& state);
std::vector<Asset> OurAssets(const CampaignState& state);
// His missile ship: in from ShipArriveTurn, moored by a site he holds, until
// sunk (with the site lost it puts to sea). While it is in, its missiles keep
// our helicopters out within ShipAaRange: none flies the team in, none
// supports it, and of the close air support only the A-10 comes. His
// submarine: in from SubArriveTurn, found by a recon of its site.
constexpr int ShipArriveTurn = 4, SubArriveTurn = 7;
constexpr float ShipAaRange = 4000;
// One of its two launchers knocked out: half the reach; both, or C4
// charge set off aboard: none. Repaired after so many turns.
constexpr int ShipLaunchers = 2, ShipLauncherRepair = 5, ShipCrippledRepair = 8;
int ShipLaunchersOut(const CampaignState& state);
float ShipAaReach(const CampaignState& state); // metres, as it is now
constexpr int EnemyShipReward = 120, EnemySubReward = 150;
bool MissileShipIn(const CampaignState& state);
bool SubmarineIn(const CampaignState& state);
// Where each can lie by the shore near `site` (none: no water deep enough):
// `height` the ground's over the sea at low water (the tide comes up as much
// as 5 m), `clear` whether nothing stands there. The ship along the shore, its
// left side to it, a jetty's length off; the submarine further out, `off` the
// ship's own berth.
constexpr float ShipHalfLength = 39, ShipBrowOut = 15.5f, ShipBrowAft = 33.4f; // (the gangway's foot)
constexpr float JettyTop = 1.6f, JettyLongest = 100, SubHalfLength = 53;
std::optional<CampaignState::Berth> FindShipBerth(const Site& site, const std::function<float(Pos)>& height,
                                                  const std::function<bool(Pos)>& clear);
std::optional<CampaignState::Berth> FindSubBerth(const Site& site, const std::function<float(Pos)>& height,
                                                 const std::function<bool(Pos)>& clear,
                                                 const CampaignState::Berth& off);
// The foot of the ship's gangway, and the way from it to the shore (a unit vector).
Pos BrowFoot(const CampaignState::Berth& berth);
Pos ShoreWay(const CampaignState::Berth& berth);
bool ShipKeepsHelicoptersOut(const CampaignState& state, Pos p);
bool ShipKeepsHelicoptersOut(const CampaignState& state, const MissionOffer& offer); // (its way in or its objective)
bool AssetKnown(const CampaignState& state, const Asset& asset);
// What an asset destroyed costs: lines for the debriefing.
std::vector<std::string> AssetDestroyed(CampaignState& state, const Asset& asset);
// His saboteurs (UnitKind::Spetsnaz): once on guard, with helicopters and
// one of our assets known, every few turns (SpetsnazCooldown) he puts a
// team of SpetsnazMen down by helicopter in the woods SpetsnazInsert from
// it, deep in our lines. The helicopter is always seen: the next offers
// include stopping them ("Saboteurs"), a rough grid of the drop, the target
// unknown. Not stopped, the next turn they destroy it. Taken alive (they
// rarely give up) or killed, they tell where they came from, and by chance
// where his strategic points' garrisons are.
constexpr int SpetsnazMen = 5;
constexpr float SpetsnazInsert = 1500;
// (the owner 12-29: later in the war than they came, and rarer)
constexpr int SpetsnazFirstTurn = 12, SpetsnazCooldown = 5;
constexpr int SaboteurCaptureReward = 100, SaboteurKillReward = 15;
std::vector<std::string> SpetsnazOps(CampaignState& state);
// HQ assets (both sides): a command post (ours the 5t, his the Ural) and a
// command track (ours the M113, his the BRM-1K). They show on the strategic
// map; each side learns of the other's by patrols, recon and captured towns.
// His saboteurs go for ours; his become targets for our raids (MissionType::
// Raid) and the base battery's HQ fire missions. Losing a command post cuts
// that side's radio reports (ours: our outposts report nothing; his: his
// patrols' findings never get back) for RadioDownTurns; losing a command
// track slows its reinforcements (ours: replacements halved; his: half-size
// reinforcements) for ReinforceSlowTurns. A lost one of his is replaced once
// that is over.
constexpr int RadioDownTurns = 3, ReinforceSlowTurns = 4;
constexpr int EnemyHqReward = 80, EnemyReconReward = 40;
// General Guba, the enemy commander: with his HQ (its command post's site), seen
// there only by a recon of it in the last GubaFreshTurns turns (he moves
// about: older intel is no use); then a raid can take him alive (he gives up
// once his guards are down and the team is on him) or kill him; taken alive
// is worth more. Either is a heavy blow to the East (the owner 11-28), not the
// war won: for GubaLeaderlessTurns no counterattacks, no multi-prong attack,
// no saboteurs or Scud strikes (those forming up go home, his reserves are
// cut by GubaReserveCut, and new ones too meanwhile); his reinforcements
// half-size for GubaReinforceSlowTurns.
constexpr int GubaFreshTurns = 2;
constexpr int GubaCaptureReward = 300, GubaKillReward = 150;
constexpr int GubaLeaderlessTurns = 4, GubaReinforceSlowTurns = 6;
constexpr float GubaReserveCut = 0.5f;
bool EastLeaderless(const CampaignState& state);
// His Scud launcher (a strategic asset too, at his rearmost garrison): in
// play only while we have the means to hunt it (our helicopters, or the
// player's rank for Delta's special teams); then, once he is on guard, it
// strikes a site of ours he knows of (the base first, else the one worth
// most) every ScudCooldown turns (ScudStrike manpower and requisition), and
// none he knows of, none; destroyed (EnemyScudReward), it is out of the war
// for ScudReplaceTurns.
constexpr int ScudCooldown = 3, ScudReplaceTurns = 6, EnemyScudReward = 100;
constexpr int ScudStrikeManpower = 8, ScudStrikeRequisition = 40;
// How close it lands (the owner 12-31): within ScudError of where he last had
// word of our HQ: seen by a patrol, near exact; told, or a radar's fix from
// far off, rougher; and wider for every turn since. Within ScudDirect of the
// HQ it does all of the above, within ScudNear half, further off nothing. He
// is not told which: his next goes to the same place, until a recon of his
// finds the HQ elsewhere or that place empty (HqSeenFrom).
constexpr float ScudErrorSeen = 60, ScudErrorTold = 150, ScudErrorRadar = 0.06f, ScudErrorPerTurn = 120;
constexpr float ScudDirect = 150, ScudNear = 400, HqSeenFrom = 600;
void HqSighted(CampaignState& state, float error);
float ScudError(const CampaignState& state);
std::vector<std::string> ScudStrikes(CampaignState& state);
// The HQ camp (its command post, officer, M577, ammo crates, helicopter;
// the owner 12-08): at the base at first, then out in the field: on level, open
// ground by woods in the area we hold (nearer one of our sites than any of
// his), away from the front and never at a site (HqClearOfSites); it moves,
// all of it, after a Scud hits it or once the enemy knows where it is.
constexpr float HqClearOfSites = 700;  // metres from any site
constexpr float HqFromFront = 1500;    // at least this far from his nearest site
constexpr float HqWithinOurs = 3000;   // at most this far from the site of ours nearest it
constexpr float HqFullCamp = 4000;     // a place the whole camp fits is worth so many metres further back
// Whether it fits at a place (the game's; none set: anywhere).
void SetCampFitsProbe(std::function<bool(Pos)> fits);
Pos HqPos(const CampaignState& state);
// "grid 1234 5678, 1.2 km NE of Figari"
std::string HqWhere(const CampaignState& state);
// Whether the enemy knows where the HQ is (its site, or its camp's assets).
bool HqKnown(const CampaignState& state);
// The HQ camp moved to a new spot (as above) he does not know of, once he
// knows where it is (or a Scud hit it): the lines for the log.
std::vector<std::string> MoveHq(CampaignState& state, bool afterStrike);
constexpr float HqStruckReady = 0.25f;
constexpr int HqStruckTurns = 5;
float HqReplacements(const CampaignState& state); // the part of the replacements that comes in, 0.6 to 1
// Ground a camp can stand on: level, dry, open (the game's; none: any).
void SetCampGroundProbe(std::function<bool(Pos)> ground);
bool ScudInPlay(const CampaignState& state);
constexpr int HqFireCost = 100;       // requisition, a fire mission on one of his HQ assets
constexpr int HqFireCooldown = 2;     // turns between them
constexpr float HqFireFresh = 0.7f;   // its chance on fresh intel (the site scouted in the last 2 turns)
constexpr float HqFireStale = 0.35f;  // ... on older intel (it may have moved)
bool WestRadioDown(const CampaignState& state);
bool EastRadioDown(const CampaignState& state);
bool WestReinforceSlow(const CampaignState& state);
bool EastReinforceSlow(const CampaignState& state);
// His HQ assets standing (kind CommandPost: the command post Ural at his HQ;
// CommandTrack: the BRM-1K at his military base nearest our base, else his HQ).
std::vector<Asset> EnemyAssets(const CampaignState& state);
std::vector<Asset> EnemyAssetsAt(const CampaignState& state, int siteId);
bool EnemyAssetKnown(const CampaignState& state, const Asset& asset);
const char* EnemyAssetName(AssetKind kind);  // "the command post Ural"
const char* EnemyAssetClass(AssetKind kind); // "GR_UralCommand"
// What one of his destroyed does (lines for the debriefing).
std::vector<std::string> EnemyAssetDestroyed(CampaignState& state, AssetKind kind, const std::string& how);
// The base battery's fire mission on one of his (asset id): false and why when
// it cannot be fired.
bool HqFireAvailable(const CampaignState& state, const Asset& asset, std::string* why);
std::vector<std::string> HqFireMission(CampaignState& state, int assetId);

// His radar BRM-1Ks (the owner 12-08): RadarCount of them, each deployed in the
// woods behind his lines watching ours (RadarRange). While its radar is up
// it feeds him: our sites in range, by chance each turn, and our HQ camp. It
// stays put RadarStayMin..Max turns, then moves (radar off RadarQuietMin..Max
// turns) to somewhere new. Between missions a friendly aircraft or recon
// vehicle at some grid picks up each one's faint signal on a bearing, so the
// player can triangulate it ("no radar signal detected" while it moves).
// In a mission's area the game puts it there with its guards. A recon's
// armour line in its square reports it (RadarReportReward; then the battery
// can fire on it, and an assault in its area takes it as a secondary
// objective). Seen by its guards, it moves. Its logs taken (a recon, sneaking
// up) tell what he knows of us. Destroyed: RadarDestroyReward, less
// RadarAlertDeduction when the objective's garrison is alerted (it is
// reinforced). Taken intact (an assault, the guards gone): RadarCaptureReward,
// and by chance it gives away one of his strategic assets.
constexpr int RadarCount = 2;
constexpr int RadarFirstTurn = 2; // (none at the landing)
constexpr int RadarStayMin = 3, RadarStayMax = 5;
constexpr int RadarQuietMin = 2, RadarQuietMax = 3;
constexpr int RadarReplaceTurns = 4;
constexpr float RadarRange = 4000;
constexpr float RadarNearObjective = 2000; // a mission takes in a radar this near its objective (the owner 12-10)
constexpr float RadarReportFind = 150; // an armour line this near it reports it
constexpr int RadarReportReward = 120, RadarIntelReward = 80, RadarDestroyReward = 150, RadarAlertDeduction = 50,
              RadarCaptureReward = 250;
constexpr int RadarAlertMen = 4;
constexpr float RadarFireChance = 0.8f;
bool RadarActive(const CampaignState& state, const Radar& radar);
const Radar* FindRadar(const CampaignState& state, int id);
// Where one goes: in the woods (the game's probe) behind his lines, in
// reach of ours, away from every site and the other radars and `avoid`.
bool RadarSpot(CampaignState& state, Pos avoid, Pos& spot);
std::string RadarName(const Radar& radar);
// Each turn: new ones out, the due ones moving, what they tell him, and the
// signal lines for the player.
std::vector<std::string> RadarTurn(CampaignState& state);
// What his radar's logs say he knows of us.
std::vector<std::string> RadarLogs(const CampaignState& state);
bool RadarFireAvailable(const CampaignState& state, const Radar& radar, std::string* why);
std::vector<std::string> RadarFireMission(CampaignState& state, int radarId);
// (fire on the area it is in: destroyed, or off somewhere else)
std::vector<std::string> RadarShelled(CampaignState& state, int radarId);

// The initiative and multi-prong attacks (both sides). A commander with the
// initiative (the other has not made him answer an attack for
// ProngInitiative turns) plans to go at two of the other side's sites at
// once: he masses at a staging site of his for ProngMassTurns (our outposts
// seeing it when it is watched), then both go in the same turn. Of his, the
// player defends one; the other is decided by the strength there (our men
// holding it, more with sites of ours near, and the player's unused share)
// against the attack's. Of ours, the player leads one; the other is our
// force (its share) against the garrison. Manpower and requisition are
// shared between the locations by their worth (ProngShares): the player
// spends only his location's share, and what he leaves goes to the other.
// A plan is broken up when its commander has to answer the other side: his,
// by an attack of ours at his staging area (always) or an assault of ours
// that took a site (half the time); ours, by his counterattack on our
// staging site, his saboteurs hitting the assets there, or his own
// multi-prong attack.
constexpr int ProngMassTurns = 2, ProngCooldown = 5, ProngInitiative = 2;
constexpr float ProngStagingHit = 1500; // an attack this near his staging site breaks up his massing
std::vector<std::pair<int, float>> ProngShares(const CampaignState& state, const std::vector<int>& targets);
bool HisProngAttack(const CampaignState& state, int unitId);
// His plan each enemy turn (EnemyTurn): planned, massed, launched.
std::vector<std::string> EastProngTurn(CampaignState& state);
// Ours planned (Apply, after the turn).
void WestProngPlan(CampaignState& state, std::vector<std::string>& lines);
// After a mission (Apply): plans broken up, our other prongs decided, the
// player's unused share passed on.
void ProngAfterMission(CampaignState& state, const MissionOffer& offer, const MissionResult& result,
                       std::vector<std::string>& lines);

// The friendly support sent with the team against `enemy` (intel's high
// estimate), in fire teams of 4: none against 5 or fewer, one against up to
// 9, two above that.
constexpr int FireTeam = 4;
int SupportFor(int enemy);
// What a mission's result does to manpower (less what it cost).
// What a man costs from a squad the player does not lead (fire teams, the M2
// team, garrisons): a bit less than one of his own (lossCost).
int OtherSquadLossCost(int lossCost);
// Manpower for all the men a mission lost.
int LossManpower(const MissionOffer& offer, const MissionResult& result);
int ManpowerFor(const MissionOffer& offer, const MissionResult& result);
// What a line of the report is worth when it is right: 3 for something big
// (armour, aircraft, a platoon or more on foot), 2 for vehicles, support,
// static weapons or a squad, 1 for a few men.
int ReportLineManpower(const ReportLine& line);
// All the right lines of a recon's report together.
int ReportManpower(const MissionResult& result);
// "a fire team of 4" / "two fire teams of 4"
std::string SupportText(int soldiers);

// Moves each insertion point that `usable` rejects (the game says: sea,
// forest, buildings, steep ground) to the nearest spot it accepts, at about
// the same distance from the objective, and reframes the mission area. An
// offer with no usable spot keeps its point.
void PlaceInsertions(std::vector<MissionOffer>& offers, const std::function<bool(Pos)>& usable);
// The same, picking the spot `cost` scores lowest (InsertionUnusable or more:
// not usable), and never more than 60 degrees off the way from the base
// (the offer's first insertion is on it), so the team goes in from the base's
// side: the landing, with no base, anywhere round the objective.
constexpr float InsertionUnusable = 1e9f;
// The landing's LZ: LandingStandoff m out from the objective, and none of the
// enemy within LandingClear m of it (out of hearing of the Black Hawks).
constexpr float LandingStandoff = 1500, LandingClear = 1000;
void PlaceInsertions(std::vector<MissionOffer>& offers, const std::function<float(const MissionOffer&, Pos)>& cost);

// A mission's orders for the briefing, as a five-paragraph order: the
// situation (enemy, friendly), the mission, the commander's intent, the
// execution, service support, and command and signal; and its objectives,
// in order.
struct Orders
{
    std::string enemy, friendly, mission, intent, execution, support, command;
    std::vector<std::string> objectives;
};
Orders OrdersFor(const CampaignState& state, const MissionOffer& offer);

// Requisition points a result earns.
int RequisitionFor(const MissionOffer& offer, const MissionResult& result);

// Strength range estimated from soldiers seen: what was seen is a floor, and
// part of a site is always out of sight.
void EstimateFromSeen(int seen, UnitKind kind, int& low, int& high);

// Writes a mission's result into the state and ends the turn: losses,
// intel, site ownership, requisition, intel ageing. Returns lines for the
// debriefing.
std::vector<std::string> Apply(CampaignState& state, const MissionOffer& offer, const MissionResult& result);

// The enemy's turn, after each mission (once Apply has written its result):
// first a counterattack the player did not answer goes in and retakes its
// site; then the East makes one move, two once it is on guard (EnemyPosture
// 1 or more), the best of these by force ratio and the worth of the ground:
// - counterattack a site of ours (never the main base): men spared by the
//   garrisons within reach form up 1.3 km from it. It is known at once, and
//   the next offers include defending the site; go elsewhere and it falls;
// - reinforce a garrison on the front from the quiet rear, up to
//   ReinforceCap (or the strength it started with);
// - give up a town it cannot hold (weak and with ours close round it): a
//   rearguard of 2 stays, the rest go to the nearest other garrison.
// Intel only hears of a reinforcement or a withdrawal when a site of ours is
// close enough to see it. Returns lines for the debriefing.
constexpr int CounterattackMin = 8;          // what it takes to go at a site at all
constexpr int CounterattackMax = 24;         // ... at most (less early on)
constexpr int CounterattackCooldown = 3;     // turns from one to the next
constexpr float CounterattackReach = 3500;   // garrisons this near send men
constexpr float CounterattackFormUp = 1300;  // how far from the site it forms up
constexpr int CounterattackHolders = 4;      // ours lost when a site falls with no one sent
constexpr int ReinforceCap = 10;             // (assaults are only offered on what intel puts at 12 or less)
constexpr float RearDistance = 4000;         // a garrison this far from any site of ours is in the rear
constexpr int GiveUpMax = 6;                 // only a garrison this weak gives up its town
constexpr int Rearguard = 2;
// What he gives up on (the owner 12-07): a site of ours after ScoutGiveUp of his
// recon patrols going to it were stopped (no more sent there), one of our
// assets after SaboteurGiveUp of his saboteur teams going for it were, and
// retaking a site of ours once RetakeGiveUp of his counterattacks on it were
// beaten off (his men's morale gone), or after one beaten off when the
// garrisons near it cannot send more men than it had (nothing to escalate
// with). A site's records go once it is his again.
constexpr int ScoutGiveUp = 3, SaboteurGiveUp = 2, RetakeGiveUp = 2;
bool GaveUpScouting(const CampaignState& state, int siteId);
bool GaveUpSabotage(const CampaignState& state, int assetId);
bool GaveUpRetaking(const CampaignState& state, int siteId, int men);
// A counterattack of `men` on `siteId` beaten off; lines for the debriefing
// when he gives up on it.
void RetakeFailed(CampaignState& state, int siteId, int men, std::vector<std::string>& lines);
// Forgets what he gave up on at the sites of ours he holds again (EnemyTurn).
void ForgetGivenUp(CampaignState& state);
constexpr int DefendReward = 100;            // requisition for holding a site
const Unit* PendingCounterattack(const CampaignState& state);
std::vector<std::string> EnemyTurn(CampaignState& state);

// How the war ends (the owner 11-28). Won: the capital taken, or no site left to
// the East. Lost: the landing's base retaken, or no team left to field (the
// roster empty, and no manpower or requisition to recruit one). Hard mode
// (chosen at the start): after HardModeOperations operations, scored by the
// share of the sites held (decisive at HardModeDecisive, partial at
// HardModePartial, else a defeat). Not before the landing.
enum CampaignResult
{
    CampaignGoesOn = 0,
    CampaignWon = 1,         // a decisive victory
    CampaignPartialWin = 2,  // hard mode: part of the island held
    CampaignLost = -1,       // relieved of command
};
constexpr int HardModeOperations = 30;
constexpr float HardModeDecisive = 2.0f / 3.0f, HardModePartial = 1.0f / 3.0f;
// Decides it, once (state.outcome, outcomeWhy), its lines for the debriefing
// added; returns the outcome (CampaignGoesOn while the war goes on).
int CampaignOutcome(CampaignState& state, std::vector<std::string>& lines);
// "CAMPAIGN WON", "PARTIAL VICTORY", "RELIEVED OF COMMAND"
const char* CampaignResultTitle(int outcome);

// Text save format (one record per line); Load returns false on a bad file.
std::string Save(const CampaignState& state);
bool Load(const std::string& text, CampaignState& state);

const char* SideName(Side side);
const char* SiteKindName(SiteKind kind);
const char* EchelonName(Echelon echelon);

// The armory: what requisition buys. Each item unlocks weapons (classes, in
// the gear screen) and attachment options (by label: "AN/PVS-4", or part of
// one: "Suppress") and kit classes (the gear screen's class choice:
// "Sniper"), for so many points, once the task force holds so many sites
// (and has bought the item it `needs` first). Everything not in an item is
// there from the start, except the OICW, M98, L96, PSG1, SA80 and MM1, out of the
// campaign for now.
struct ArmoryItem
{
    std::string id;
    std::string name;
    std::string description;
    int cost = 0;
    int sitesHeld = 0;
    std::string needs; // an item bought first ("": none)
    std::vector<std::string> weapons;
    std::vector<std::string> options;
    std::vector<std::string> kits;
    // the class its options are for ("Rifleman", "Support", "Specialist",
    // "Sniper"; "": every class): an optic bought class by class
    std::string kit;
};
const std::vector<ArmoryItem>& Armory();
int SitesHeld(const CampaignState& state);
bool Unlocked(const CampaignState& state, const std::string& id);
// Why `id` cannot be bought now ("" when it can).
std::string CannotUnlock(const CampaignState& state, const std::string& id);
// Buys `id`: the points paid, a line in the log; false when it cannot be.
bool Unlock(CampaignState& state, const std::string& id);
// Whether the gear screen may offer a weapon class / an attachment option /
// a soldier class (kit).
bool WeaponAllowed(const CampaignState& state, const std::string& weaponClass);
// A saved loadout's weapon as the mod has it now: itself, or what replaced a
// weapon taken out of it (the owner 12-12).
std::string CurrentWeaponClass(const std::string& weaponClass);
// (for a soldier of class `kit`; "": every class's items needed; `pistol`: on
// his sidearm, whose suppressor is there from the start)
bool OptionAllowed(const CampaignState& state, const std::string& label, const std::string& kit = "",
                   bool pistol = false);
bool KitAllowed(const CampaignState& state, const std::string& kit);

// --- insertion -------------------------------------------------------------------

// How the team gets to its insertion point: driven there from a town of ours
// (or a few hundred metres back) by vehicles it does not command, which then
// leave (but an M113 or M2A2, which stays to support the assault); flown in
// by a Black Hawk; or on foot.
enum class Ride
{
    Foot,
    Humvees, // a fire team (3 men) in each
    Truck,
    M113,
    M2A2,
    Blackhawk,
    Boats, // the landing on a coast (MissionOffer::boat): Mark II boats, 6 men each
    BlackhawkJump, // out of a Black Hawk by parachute, without it landing
    PlaneJump,     // ... and out of a plane, too high to be seen here
};
const char* RideName(Ride ride);  // "a truck", "an M113", "HMMWVs"...
const char* RideClass(Ride ride); // its vehicle's class ("" on foot)
int RideSeats(Ride ride);         // the men each vehicle carries
bool RideStays(Ride ride);        // it stays to support the assault (the armour)
bool RideJumps(Ride ride);        // they come down by parachute

// What the director knows of the insertion point.
struct InsertionGround
{
    bool open = true;        // not in or by the woods: vehicles get there
    bool flat = true;        // the way in drivable (a recon's HMMWVs)
    bool outOfSight = true;  // beyond the enemy's sight and hearing of vehicles
    bool airDefence = false; // enemy AA near: no Black Hawk
};
struct InsertionPlan
{
    Ride ride = Ride::Foot;
    int vehicles = 0;
    std::string why; // on foot: why
};
// M113s and M2A2s come once a few sites are held (the main base and three more)
constexpr int ArmourSitesHeld = 4;
// How a mission's team of `men` goes in.
InsertionPlan PlanInsertion(const CampaignState& state, const MissionOffer& offer, int men,
                            const InsertionGround& ground);
// "8 men, inserted by an M113"; "4 men, inserted on foot (the insertion point is in the woods)"
std::string InsertionText(const InsertionPlan& plan, int men);

// --- artillery ---------------------------------------------------------------------

// A Sergeant (and up) may buy the battery at the main base for a mission, in
// range of the objective: ArtilleryMissions calls for fire, each an abridged
// call: a grid (6 figures: area fire on the 100 m square; 8: precision on the
// 10 m one) and the round (HE, smoke, illumination); Danger Close when our
// men are within DangerClose of the target.
constexpr int ArtilleryRank = 3; // Sgt.
constexpr int ArtilleryCost = 120; // requisition
constexpr float ArtilleryRange = 12000;
constexpr int ArtilleryMissions = 3;
constexpr float DangerClose = 600;
enum class Round
{
    HE,
    Smoke,
    Illumination,
};
const char* RoundName(Round round);
struct FireMission
{
    Pos target;
    bool precision = false; // an 8-figure grid
    Round round = Round::HE;
    bool dangerClose = false;
    int rounds = 0;   // fired
    float spread = 0; // m round the target they fall within
};
// The 8-figure grid's middle (easting, northing in 10 m squares); false when
// it is not 8 digits.
bool ParseGrid8(const std::string& text, Pos& middle);
std::string GridText8(Pos pos);
// The call for fire: false (and why) when the grid is no grid.
bool PlanFireMission(const std::string& grid, Round round, const std::vector<Pos>& friends, FireMission& out,
                     std::string& why);

// Delta, the support team a Specialist (and up) may call in: the M2 (support
// by fire), a mortar (fire missions on call, a 6- or 8-figure grid),
// Stingers (air defence over the team), or a TOW (anti-tank, overlooking the
// objective).
enum class DeltaKind
{
    M2,
    Mortar,
    Stinger,
    TOW,
};
constexpr int DeltaKindCount = 4;
constexpr int DeltaRank = 1; // SPC
constexpr int MortarMissions = 4;
constexpr float MortarRange = 3500;
const char* DeltaName(DeltaKind kind); // "the M2", "a mortar", "Stingers"

// The enemy commander's answer to how we fight (CampaignState::lessons):
// - spotted on recon twice, or three assaults at night: night scopes (the
//   1PN58), which his men take up once they are alerted;
// - our M2 twice: more PKMs, an NSV in every nest;
// - RPG-75s turned on our emplaced guns and machine gunners (once he is on
//   guard, or has met the M2);
// - two assaults at night: pickets out at night, a UAZ or BRDM with its
//   lights on;
// - his counterattacks come in trucks, then with BMP-1s, BMP-2s and tanks as
//   more of them are beaten off (no more than the player's rank allows);
// - once towns are lost, troops dropped by helicopter (the Mi-8, then the
//   Mi-17, then the Mi-24 as he loses aircraft or our armour shows up);
// - his gunships the Mi-24V (Hind-E), joined by the Mi-24P (Hind-F) once he has
//   lost aircraft or our armour has shown up.
struct EnemyAdaptation
{
    bool nightOptics = false;
    bool heavyGuns = false;
    bool rpgsOnGuns = false;
    bool nightPickets = false;
    int armour = 0;  // 0 on foot, 1 trucks, 2 BMP-1, 3 BMP-2, 4 tanks
    int airlift = 0; // 0 none, 1 Mi-8, 2 Mi-17, 3 Mi-24
    bool hindP = false; // the Mi-24P flies with the Mi-24V
};
EnemyAdaptation AdaptationOf(const CampaignState& state);
const char* ArmourClassFor(int armour);  // the vehicle a counterattack brings ("" none)
const char* AirliftClassFor(int airlift); // the helicopter troops are dropped from

// His counterattacks' vehicles. By how many counterattacks he has made:
// trucks for the first two, then a truck and a BMP-1, two BMP-1s, a BMP-1
// and a BMP-2, two BMP-2s, a BMP-2 and a T-72, then two T-72s; none heavier
// than the player's rank allows (PFC trucks, SPC BMP-1s, Cpl. BMP-2s, Sgt.
// tanks); each from his stock (ArmourPool), the next lighter when he has
// none left. Trucks drop their men out of sight of the objective; armour
// goes in with the infantry, or, when he has lost vehicles lately
// (ArmourCautious), holds back in sight of the objective out of our
// infantry's reach. A vehicle damaged enough, or with a crewman down,
// makes off: repaired, it is back in ArmourRepairTurns; destroyed, it is
// gone from his stock; abandoned by its crew, it is ours (for the
// resistance, later). He makes good his stock while he holds a military
// base: a BMP-1 every 2 turns, a BMP-2 every 5, a T-72 every 8.
enum class EnemyVehicle
{
    Truck,
    BMP1,
    BMP2,
    T72,
};
constexpr int EnemyVehicleKinds = 4;
enum class VehicleFate
{
    Intact,
    Damaged,   // made off damaged: repaired
    Destroyed, // gone for good
    Abandoned, // its crew bailed out
};
constexpr int ArmourRepairTurns = 3;
constexpr int ArmourCautiousLosses = 2;
constexpr int ArmourStockMax[4] = {99, 24, 6, 4};
const char* EnemyVehicleClass(EnemyVehicle v); // "Ural", "BMP", "BMP2", "T72"
const char* EnemyVehicleName(EnemyVehicle v);  // "BMP-1"
std::vector<EnemyVehicle> CounterattackVehicles(const CampaignState& state);
bool ArmourCautious(const CampaignState& state);
// A counterattack's vehicles back from it (Apply, a Defend's): lines for the
// debriefing.
std::vector<std::string> ArmourBack(CampaignState& state, const std::vector<std::pair<int, int>>& vehicles);

// The other squads' fire teams (Bravo, Charlie), whose kit an SFC (and up)
// picks: the team's type, then its option. Each type's first option comes
// with it (heavy support and snipers are bought first, TeamTypeCost); each
// other option is bought once (TeamOptionCost).
enum class TeamType
{
    Rifle,
    Grenadier,
    Support,
    AT,
    AA,
    Heavy,
    Sniper,
};
constexpr int TeamTypeCount = 7;
constexpr int TeamKitRank = 0; // any: he plans the teams whatever his rank (the owner 12-29; was an SFC's)
constexpr int TeamTypeCost = 200;
constexpr int TeamOptionCost = 100;
const char* TeamTypeName(TeamType type);
const std::vector<const char*>& TeamOptions(TeamType type);
bool TeamOptionOwned(const CampaignState& state, TeamType type, int option);
// "" when bought; else why not (not enough requisition, ...)
std::string BuyTeamOption(CampaignState& state, TeamType type, int option);
int TeamOptionPrice(const CampaignState& state, TeamType type, int option); // 0: owned
// Each man of a fire team of that kit: his soldier class, the weapon he is
// given instead of his class's own ("": his own), in which slot.
struct KitMan
{
    const char* soldierClass;
    const char* weapon;
    bool launcher;
};
std::vector<KitMan> TeamKitMen(TeamType type, int option);

// A vehicle of ours sent with Bravo or Charlie (one squad, not both), or a team
// of its own (TeamPlan::vehicle), once the campaign has come far enough for it
// (CannotHaveVehicle; the owner 12-29: progress, not rank). Each its requisition;
// lost, it costs twice that and SquadVehicleLossManpower besides.
enum class SquadVehicle
{
    Jeep,
    M113,
    M2A2,
    M1A1,
    M60,
    M1A2,
    Linebacker,
};
constexpr int SquadVehicleCount = 7;
constexpr int SquadVehicleLossManpower = 10;
const char* SquadVehicleName(SquadVehicle v);
const char* SquadVehicleClass(SquadVehicle v);
int SquadVehicleCost(SquadVehicle v);
// What it still takes to have it ("": nothing): sites held, and for the armour
// a fuel station, for the M1s a port to land them at. What the island has none
// of is not asked for.
std::string CannotHaveVehicle(const CampaignState& state, SquadVehicle v);
// The vehicles the plan takes along, with a squad or as a team.
std::vector<SquadVehicle> VehiclesGoing(const MissionOffer& offer);

// --- close air support ---------------------------------------------------------------

// A Sergeant (and up) may buy aircraft for a mission (each its requisition),
// called in from the map's radio with a CAS request: target lines with their
// grids. Each one keeps away from the AA it fears (known AA near the targets:
// not called); it takes out its priority targets first (the UH-60 emplaced
// guns, the AH-1 BMP-2s, the AH-64 Shilkas then BMP-2s), then the lines'.
// An aircraft lost costs requisition and manpower on top, and sits out the
// next CasGroundedAssaults assaults. The AH-64 and the A-10's point strike
// come with the airfield held.
enum class CasAircraft
{
    UH60,
    AH1,
    AH64,
    A10,
};
constexpr int CasAircraftCount = 4;
constexpr int CasLossRequisition = 100;
constexpr int CasLossManpower = 10;
constexpr int CasGroundedAssaults = 2;
const char* CasName(CasAircraft a);  // "UH-60", "AH-1"...
const char* CasClass(CasAircraft a); // its vehicle class
int CasCost(CasAircraft a);          // requisition
// What each fears (an enemy AA kind known near its targets: not sent).
enum class AirThreat
{
    Strela,
    Shilka,
    BMP2,
    T72,
};
// Whether `threats` (known near the target) keep the aircraft away (the UH-60
// fears Strelas, Shilkas, BMP-2s and more than one T-72; the AH-1 Strelas and
// Shilkas; the AH-64 Strelas; the A-10 none).
bool CasThreatened(CasAircraft a, const std::vector<AirThreat>& threats);
// The aircraft a mission may buy (bits by CasAircraft).
uint32_t CasAvailableFor(const CampaignState& state, const MissionOffer& offer);
} // namespace Poseidon::Campaign
