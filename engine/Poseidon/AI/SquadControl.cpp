#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/AI/FieldRepair.hpp>
#include <Poseidon/Game/Campaign/StockRequisition.hpp>

#include <Poseidon/AI/CrewServed.hpp>
#include <Poseidon/AI/FirstAid.hpp>
#include <Poseidon/AI/QuickCommand.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/UnderFire.hpp>
#include <Poseidon/Audio/SoundScene.hpp>
#include <Poseidon/UI/OptionsUI.hpp>
#include <Poseidon/UI/OptionsUICommon.hpp>
#include <Poseidon/UI/Locale/MissionLanguageDetector.hpp>
#include <Poseidon/UI/WeaponSelect.hpp>
#include <Poseidon/Game/Campaign/Campaign.hpp>
#include <Random/randomGen.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>

#include <cstdio>

#include <cstring>
#include <vector>

namespace Poseidon
{
namespace Squad
{
namespace
{
bool IsAlive(const AIUnit* unit)
{
    return unit && unit->GetLifeState() == AIUnit::LSAlive && unit->GetPerson();
}

AIGroup* PlayerGroup()
{
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* unit = player ? player->Brain() : nullptr;
    return unit ? unit->GetGroup() : nullptr;
}

// The last group fire teams were looked at for, so a group is split once (and
// a split the player changes in the command menu is kept).
const AIGroup* GTeamsChecked = nullptr;

// Whether the running mission began with the player leading his group, looked
// at once each mission (by its folder, and again when it starts over).
RString GCommandMission;
float GCommandCheckedAt = 0;
bool GStartedInCommand = true;

// The stock missions' senses (StockSenses, StockSightLimit), kept each frame.
bool GStockSenses = false;
float GSightLimit = 0;
// the running mission's Intel view distance, read once each mission
RString GIntelMission;
float GIntelViewDistance = 900;
// its script's setViewDistance (the mission it was set in, and when)
RString GScriptViewMission;
float GScriptViewAt = 0;
float GScriptViewDistance = 0;

void UpdateStockSenses()
{
    GStockSenses = IsStockMission();
    // (each mission's verdict in the log, once)
    {
        static RString logged;
        const RString mission = GetMissionDirectory();
        if (GWorld && stricmp(mission, logged) != 0)
        {
            logged = mission;
            LOG_INFO(AI, "Squad: mission {} (campaign \"{}\", folder \"{}\"): stock mission {}", (const char*)mission,
                     (const char*)CurrentCampaign, (const char*)GetBaseDirectory(), GStockSenses ? "yes" : "no");
        }
    }
    if (!GStockSenses)
    {
        GSightLimit = 0;
        return;
    }
    const RString mission = GetMissionDirectory();
    if (stricmp(mission, GIntelMission) != 0)
    {
        GIntelMission = mission;
        const std::optional<float> intel = MissionLanguageDetector::DetectPreview(mission).missionViewDistance;
        GIntelViewDistance = intel ? *intel : 900.0f;
        LOG_INFO(AI, "Squad: stock mission {}: the AI sees no farther than its view distance, {:.0f} m",
                 (const char*)mission, GIntelViewDistance);
    }
    // (its script's, if set in this play of this mission: not a play before)
    const bool scripted = GScriptViewDistance > 0 && stricmp(mission, GScriptViewMission) == 0 &&
                          GScriptViewAt <= Glob.time.toFloat();
    GSightLimit = scripted ? GScriptViewDistance : GIntelViewDistance;
}
} // namespace

bool StockSenses()
{
    return GStockSenses;
}

float StockSightLimit()
{
    return GSightLimit;
}

bool StockAI(const AIGroup* group)
{
    // (the player's own group too when he does not command it: its leader
    // the mission's, as in the campaign's Training; the owner 12-06)
    return GStockSenses && group && (!group->IsAnyPlayerGroup() || !SquadPlayAllowed());
}

bool StockAI(const AIUnit* unit)
{
    return GStockSenses && unit && !unit->IsAnyPlayer() && StockAI(unit->GetGroup());
}

void NoteScriptViewDistance(float metres)
{
    GScriptViewMission = GetMissionDirectory();
    GScriptViewAt = Glob.time.toFloat();
    GScriptViewDistance = metres;
    if (GStockSenses)
    {
        GSightLimit = metres;
    }
}

bool IsStockMission()
{
    // a stock campaign's mission, or one of the game's own single missions
    // (not one of the mod's: the dynamic campaign and the squad missions are
    // in the mod's missions folder; nor the editor's, a user mission)
    if (IsUserMission())
    {
        return false;
    }
    if (CurrentCampaign.GetLength() > 0)
    {
        return true;
    }
    // (a campaign's mission played from its saved progress or the mission
    // list: the campaign's name not set, its folder is; the owner 12-06)
    if (strnicmp(GetBaseDirectory(), "campaigns/", 10) == 0 || strnicmp(GetBaseDirectory(), "campaigns\\", 10) == 0)
    {
        return true;
    }
    if (GetBaseDirectory().GetLength() > 0 || (GWorld && GWorld->GetMode() == GModeNetware))
    {
        return false;
    }
    // A single mission: packed, its subdirectory is "missions/"; unpacked, the
    // Missions folder of whichever game or mod folder has it (an absolute
    // path), so it is told by its name: the mod's own are gp_ and gr_
    // (gp_campaign, gr_squad, gr_test). (Only "missions/" was taken before,
    // so the unpacked stock missions were not counted; the owner 12-05.)
    const char* name = Glob.header.filename;
    return name && *name && strnicmp(name, "gp_", 3) != 0 && strnicmp(name, "gr_", 3) != 0 &&
           strnicmp(name, "__", 2) != 0;
}

bool SquadPlayAllowed()
{
    if (!IsStockMission())
    {
        return true;
    }
    const RString mission = GetMissionDirectory();
    const float now = Glob.time.toFloat();
    if (stricmp(mission, GCommandMission) != 0 || now < GCommandCheckedAt)
    {
        Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
        AIUnit* unit = player ? player->Brain() : nullptr;
        AIGroup* group = unit ? unit->GetGroup() : nullptr;
        if (!group)
        {
            return false; // (not yet in the mission: asked again)
        }
        GCommandMission = mission;
        GStartedInCommand = group->Leader() == unit;
        LOG_INFO(AI, "Squad: stock mission {}, the player {} in command: squad play {}", (const char*)mission,
                 GStartedInCommand ? "starts" : "does not start", GStartedInCommand ? "on" : "off");
    }
    GCommandCheckedAt = now;
    return GStartedInCommand;
}

namespace
{

// Puts the player in `target`, a living soldier of his group; with `lead`,
// `target` takes over the group's command.
void Become(AIUnit* target, bool lead);
} // namespace

const char* TeamName(Team team)
{
    // (the squad is Alpha: its fire teams Alpha-1 to Alpha-3)
    return team == Alpha ? "Alpha-1" : team == Bravo ? "Alpha-2" : team == Charlie ? "Alpha-3" : "Squad";
}

namespace
{
// The stance a soldier is in now, as a unit position (UPAuto: none to hold,
// e.g. with a launcher up, whose stances it does not tell apart).
UnitPosition StanceNow(AIUnit* unit)
{
    Man* man = unit ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
    if (!man)
    {
        return UPAuto;
    }
    switch (man->StanceUpDegree())
    {
        case ManPosBinocLying:
        case ManPosLyingNoWeapon:
        case ManPosLying:
        case ManPosHandGunLying:
            return UPDown;
        case ManPosCrouch:
        case ManPosHandGunCrouch:
            return UPMiddle;
        case ManPosCombat:
        case ManPosHandGunStand:
        case ManPosStand:
        case ManPosNoWeapon:
        case ManPosBinoc:
        case ManPosBinocStand:
            return UPUp;
        default:
            return UPAuto;
    }
}

// The soldiers the player put in a stance and left (switching to another):
// they keep it until they are given an order, or a stance.
std::vector<OLink<AIUnit>> GHeldStance;
// The stance of the soldier the player is in, when he got into him.
UnitPosition GStanceTaken = UPAuto;
} // namespace

namespace
{
void ApplyTeamRulesTo(AIUnit* unit); // below, with the rules of engagement
} // namespace

void ReleaseHeldStance(AIUnit* unit, bool ordered)
{
    for (size_t i = 0; i < GHeldStance.size(); i++)
    {
        if (GHeldStance[i].GetLink() != unit)
        {
            continue;
        }
        GHeldStance.erase(GHeldStance.begin() + i);
        if (ordered && IsAlive(unit))
        {
            // back to his team's ordered stance (Auto: his own choice)
            const Team team = GetTeam(unit->ID() - 1);
            const bool fireTeam = team == Alpha || team == Bravo || team == Charlie;
            const Stance stance = TeamOrders(fireTeam ? team : TeamMain).stance;
            unit->SetUnitPosition(stance == Stance::Up       ? UPUp
                                  : stance == Stance::Crouch ? UPMiddle
                                  : stance == Stance::Prone  ? UPDown
                                                             : UPAuto);
            LOG_INFO(AI, "Squad: {} no longer holds his stance (an order)", (const char*)unit->GetDebugName());
        }
        return;
    }
}

bool SwitchPlayerTo(AIUnit* target)
{
    if (!GWorld || !IsAlive(target))
    {
        return false;
    }
    Person* player = GWorld->PlayerOn();
    AIUnit* current = player ? player->Brain() : nullptr;
    if (!current || current == target || current->GetGroup() != target->GetGroup())
    {
        return false;
    }
    AIGroup* group = target->GetGroup();
    if (!group)
    {
        return false;
    }

    // As in Ghost Recon, the player commands the whole squad from whichever
    // soldier he is in.
    const bool lead = true;
    // The soldier left behind goes back to the AI, waiting for orders; put
    // in another stance than he was in when the player took him over, he
    // keeps it until he is ordered on (ReleaseHeldStance).
    if (IsAlive(current))
    {
        current->SetState(AIUnit::Wait);
        const UnitPosition now = StanceNow(current);
        if (now != UPAuto && now != GStanceTaken)
        {
            ReleaseHeldStance(current, false);
            GHeldStance.push_back(OLink<AIUnit>(current));
            current->SetUnitPosition(now);
            LOG_INFO(AI, "Squad: {} holds the stance he was left in", (const char*)current->GetDebugName());
        }
        // ... and his team's rules of engagement, given while the player was
        // in him (his fire held or free as theirs)
        ApplyTeamRulesTo(current);
    }
    Become(target, lead);
    return true;
}

namespace
{
// The player's squad and slot while he lives, for when he dies (by then his
// soldier's brain may have left the group).
OLink<AIGroup> GSquad;
int GSlot = 0;
bool GDying = false;
Foundation::Time GDiedAt;
// (his death camera held back while the squad fought on: NoteDeathUnseen)
bool GDeathUnseen = false;
OLink<Person> GUnseenDead;
OLink<EntityAI> GUnseenKiller;
} // namespace

void NotePlayerAlive(AIUnit* player)
{
    GSquad = player->GetGroup();
    GSlot = player->ID();
    GDying = false;
    GDeathUnseen = false;
}

void NoteDeathUnseen(Person* dead, EntityAI* killer)
{
    GDeathUnseen = true;
    GUnseenDead = dead;
    GUnseenKiller = killer;
}

namespace
{
// The next living soldier of the player's squad after his slot, or null.
// The next living soldier of the player's own fire team after his slot, or,
// with none left in it, of the whole squad; null when nobody is left.
AIUnit* NextInSquad()
{
    AIGroup* group = GSquad;
    const Team team = GSlot > 0 ? GetTeam(GSlot - 1) : TeamMain;
    for (int pass = team == TeamMain ? 1 : 0; group && pass < 2; pass++)
    {
        for (int step = 1; step < MAX_UNITS_PER_GROUP; step++)
        {
            const int slot = (GSlot - 1 + step) % MAX_UNITS_PER_GROUP;
            AIUnit* unit = group->UnitWithID(slot + 1);
            if (IsAlive(unit) && (pass == 1 || GetTeam(slot) == team))
            {
                return unit;
            }
        }
    }
    return nullptr;
}
} // namespace

bool FightsOn()
{
    // (not in a stock mission the player does not lead: there he falls as in
    // the stock game, its scripts waiting on his death; the owner 12-04)
    // (nor in any stock mission: its scripts wait on the soldier it made him
    // (aP in the helicopter, aP alive), and a mission went on with nobody to
    // fulfil them, Clean Sweep's helicopter never lifting off; the owner 12-05)
    return SquadPlayAllowed() && !IsStockMission() && NextInSquad() != nullptr;
}

bool ContinueAfterDeath()
{
    if (!SquadPlayAllowed() || IsStockMission())
    {
        return false;
    }
    AIUnit* next = NextInSquad();
    if (!next)
    {
        // the whole squad is down; killed with him, his death not yet seen
        if (GDeathUnseen)
        {
            GDeathUnseen = false;
            PlayPlayerKilled(GUnseenDead, GUnseenKiller);
        }
        return false;
    }
    if (!GDying)
    {
        GDying = true;
        GDiedAt = Glob.time;
        // Ghost Recon's sting for a fallen soldier (CfgMusic GR_Death1..6, in the mod)
        char track[16];
        std::snprintf(track, sizeof(track), "GR_Death%d", 1 + toIntFloor(GRandGen.RandomValue() * 5.999f));
        SoundPars sound;
        if (GSoundScene && FindMusic(track, sound))
        {
            GSoundScene->StartMusicTrack(sound);
        }
        return true;
    }
    if (Glob.time - GDiedAt < DeathPause)
    {
        return true; // the death is seen first
    }
    Become(next, true); // the player commands the squad from whoever he is in
    NotePlayerAlive(next);
    return true;
}

namespace
{
void Become(AIUnit* target, bool lead)
{
    AIGroup* group = target->GetGroup();
    if (lead && group->Leader() != target)
    {
        group->SelectLeader(target);
    }
    Person* person = target->GetPerson();
    GStanceTaken = StanceNow(target);
    GWorld->SwitchCameraTo(target->GetVehicle(), GWorld->GetCameraTypeWanted());
    GWorld->SetPlayerManual(true);
    GWorld->SwitchPlayerTo(person);
    GWorld->SetRealPlayer(person);
    if (GWorld->UI())
    {
        GWorld->UI()->ResetVehicle(target->GetVehicle());
        RString hint = RString("Now controlling: ") + person->GetInfo()._name;
        const Team team = GetTeam(target->ID() - 1);
        if (team == Alpha || team == Bravo || team == Charlie)
        {
            hint = hint + " (" + TeamName(team) + ")";
        }
        GWorld->UI()->ShowHint(hint);
    }
    ClearSelectedUnits();
}
} // namespace

bool SwitchToNext(int direction)
{
    if (!SquadPlayAllowed())
    {
        return false; // (a stock mission the player does not lead: he is who the mission made him)
    }
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* current = player ? player->Brain() : nullptr;
    AIGroup* group = current ? current->GetGroup() : nullptr;
    if (!group)
    {
        return false;
    }
    const int start = current->ID(); // slots are 1..MAX_UNITS_PER_GROUP
    for (int step = 1; step < MAX_UNITS_PER_GROUP; step++)
    {
        int id = ((start - 1 + direction * step) % MAX_UNITS_PER_GROUP + MAX_UNITS_PER_GROUP) % MAX_UNITS_PER_GROUP + 1;
        AIUnit* unit = group->UnitWithID(id);
        if (IsAlive(unit))
        {
            return SwitchPlayerTo(unit);
        }
    }
    return false;
}

void AssignFireTeams(AIGroup* group)
{
    if (!group)
    {
        return;
    }
    // any squad (Ghost Recon's or stock), only when nothing is assigned yet
    int slots[MAX_UNITS_PER_GROUP];
    int count = 0;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (group->UnitWithID(i + 1))
        {
            if (GetTeam(i) != TeamMain)
            {
                return;
            }
            slots[count++] = i;
        }
    }
    if (count < 2)
    {
        return;
    }
    // up to six men: two teams (Ghost Recon's); more: three
    const int teams = count > 6 ? 3 : 2;
    for (int n = 0; n < count; n++)
    {
        SetTeam(slots[n], FireTeams[n * teams / count]);
    }
}

int SelectTeam(AIGroup* group, Team team)
{
    if (!group)
    {
        return 0;
    }
    ClearSelectedUnits();
    int selected = 0;
    Person* player = GWorld->PlayerOn();
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = group->UnitWithID(i + 1);
        if (IsAlive(unit) && GetTeam(i) == team && unit->GetPerson() != player)
        {
            SetSelectedUnit(i, unit);
            selected++;
        }
    }
    return selected;
}

namespace
{
// The team the order keys command: TeamMain = the whole squad.
Team GOrderTeam = TeamMain;
// The whole squad selected (its soldiers too: the map's Squad button); with
// TeamMain and not, nobody is.
bool GSquadPicked = false;
// The map was open last frame (closing it deselects the teams).
bool GMapWasOpen = false;

// Standing orders per team (Alpha, Bravo, Charlie, whole squad).
Orders GOrders[4];
// The squad's formation was ordered (else the leader's own, the mission's, stays).
bool GSquadFormationSet = false;

int TeamIndex(Team team)
{
    return team == Alpha ? 0 : team == Bravo ? 1 : team == Charlie ? 2 : 3;
}

bool IsFireTeam(Team team)
{
    return team == Alpha || team == Bravo || team == Charlie;
}

const char* OrderTeamName(Team team)
{
    return TeamName(team);
}

// Living soldiers of the team (or the squad), not the player.
PackedBoolArray TeamList(AIGroup* group, Team team)
{
    PackedBoolArray list;
    Person* player = GWorld->PlayerOn();
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = group->UnitWithID(i + 1);
        if (IsAlive(unit) && unit->GetPerson() != player && (team == TeamMain || GetTeam(i) == team))
        {
            list.Set(i, true);
        }
    }
    return list;
}

// The fire team's leader: its living soldier in the lowest slot, not the
// player (whose own team follows him when it is with him).
AIUnit* TeamLeader(AIGroup* group, Team team)
{
    PackedBoolArray list = TeamList(group, team);
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            return group->UnitWithID(i + 1);
        }
    }
    return nullptr;
}

bool Empty(const PackedBoolArray& list)
{
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            return false;
        }
    }
    return true;
}

// Where the player is looking: the ground under the view's centre, up to
// MaxAdvance metres away, or that far along the view when it meets no ground.
Vector3 LookPoint()
{
    constexpr float MaxAdvance = 300;
    const Camera* camera = GScene ? GScene->GetCamera() : nullptr;
    Person* player = GWorld->PlayerOn();
    if (!camera)
    {
        return player ? player->Position() : VZero;
    }
    Vector3 pos = camera->Position();
    Vector3 dir = camera->Direction();
    for (float d = 2; d <= MaxAdvance; d += 1)
    {
        Vector3 p = pos + dir * d;
        if (p.Y() <= GLandscape->SurfaceYAboveWater(p.X(), p.Z()))
        {
            return p;
        }
    }
    Vector3 flat(dir.X(), 0, dir.Z());
    if (flat.SquareSize() < 1e-6f)
    {
        flat = Vector3(0, 0, 1);
    }
    flat.Normalize();
    return pos + flat * MaxAdvance;
}

void Hint(const RString& text)
{
    if (GWorld->UI())
    {
        GWorld->UI()->ShowHint(text);
    }
}
} // namespace

const char* StanceName(Stance stance)
{
    switch (stance)
    {
        case Stance::Up:
            return "Stand";
        case Stance::Crouch:
            return "Crouch";
        case Stance::Prone:
            return "Prone";
        default:
            return "Auto";
    }
}

const char* PaceName(Pace pace)
{
    switch (pace)
    {
        case Pace::Walk:
            return "Walk";
        case Pace::Fast:
            return "Fast";
        default:
            return "Normal";
    }
}

const char* FormationName(Formation formation)
{
    switch (formation)
    {
        case Formation::File:
            return "File";
        case Formation::Staggered:
            return "Staggered";
        case Formation::Line:
            return "Line";
        default:
            return "Wedge";
    }
}

const char* SpacingName(Spacing spacing)
{
    return spacing == Spacing::Tight ? "Tight" : spacing == Spacing::Wide ? "Wide" : "Normal";
}

float SpacingFactor(Spacing spacing)
{
    return spacing == Spacing::Tight ? 0.6f : spacing == Spacing::Wide ? 1.7f : 1.0f;
}

namespace
{
AI::Formation EngineFormation(Formation formation)
{
    switch (formation)
    {
        case Formation::File:
            return AI::FormColumn;
        case Formation::Staggered:
            return AI::FormStaggeredColumn;
        case Formation::Line:
            return AI::FormLine;
        default:
            return AI::FormWedge;
    }
}
} // namespace

const Orders& TeamOrders(Team team)
{
    return GOrders[TeamIndex(team)];
}

const char* RulesName(Rules rules)
{
    switch (rules)
    {
        case Rules::Recon:
            return "Recon";
        case Rules::Aggressive:
            return "Aggressive";
        case Rules::Suppress:
            return "Suppress";
        case Rules::ReturnFire:
            return "Return Fire";
        default:
            return "Assault";
    }
}

namespace
{
// The rules of engagement on the soldiers of `list`: their behaviour and
// fire discipline (Suppress fires as Aggressive does).
void ApplyRules(AIGroup* group, const PackedBoolArray& list, Rules rules)
{
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (AIUnit* unit = list.Get(i) ? group->UnitWithID(i + 1) : nullptr)
        {
            unit->SetReturnFire(rules == Rules::ReturnFire);
        }
    }
    switch (rules)
    {
        case Rules::ReturnFire:
            group->SendBehaviour(CMAware, list);
            group->SendSemaphore(AI::SemaphoreGreen, list);
            break;
        case Rules::Recon:
            // sneak, hold fire
            group->SendBehaviour(CMStealth, list);
            group->SendSemaphore(AI::SemaphoreGreen, list);
            break;
        case Rules::Assault:
            // move with purpose, engage what they see
            group->SendBehaviour(CMAware, list);
            group->SendSemaphore(AI::SemaphoreYellow, list);
            break;
        case Rules::Aggressive:
        case Rules::Suppress:
            // take cover, fire at will, spread out
            group->SendBehaviour(CMCombat, list);
            group->SendSemaphore(AI::SemaphoreRed, list);
            break;
    }
}

// One soldier given his fire team's (or the squad's) rules of engagement.
void ApplyTeamRulesTo(AIUnit* unit)
{
    AIGroup* group = unit ? unit->GetGroup() : nullptr;
    if (!group)
    {
        return;
    }
    const Team team = GetTeam(unit->ID() - 1);
    // (set on him silently, as he already heard them given)
    const Rules rules = GOrders[TeamIndex(IsFireTeam(team) ? team : TeamMain)].rules;
    unit->SetReturnFire(rules == Rules::ReturnFire);
    switch (rules)
    {
        case Rules::ReturnFire:
            unit->SetCombatModeMajor(CMAware);
            unit->SetSemaphore(AI::SemaphoreGreen);
            break;
        case Rules::Recon:
            unit->SetCombatModeMajor(CMStealth);
            unit->SetSemaphore(AI::SemaphoreGreen);
            break;
        case Rules::Assault:
            unit->SetCombatModeMajor(CMAware);
            unit->SetSemaphore(AI::SemaphoreYellow);
            break;
        case Rules::Aggressive:
        case Rules::Suppress:
            unit->SetCombatModeMajor(CMCombat);
            unit->SetSemaphore(AI::SemaphoreRed);
            break;
    }
}
} // namespace

namespace
{
// An order over the radio (said, and reported back when done), or, for the
// steps of a bound after the first, given silently.
void Give(AIGroup* group, Command& cmd, const PackedBoolArray& list, bool voiced)
{
    // all of one fire team (the whole of it or an element): the radio names it
    int said = -1;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            const int team = GetTeam(i);
            said = said == -1 || said == team ? team : -2;
        }
    }
    cmd._sayTeam = said == Alpha || said == Bravo || said == Charlie ? said : -1;
    // (said, the radio message releases a held stance; silent, here)
    for (int i = 0; !voiced && i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            ReleaseHeldStance(group->UnitWithID(i + 1), true);
        }
    }
    if (voiced)
    {
        group->SendCommand(cmd, list);
    }
    else
    {
        group->IssueCommandSilently(cmd, list);
    }
}

bool HoldTeam(AIGroup* group, Team team, bool voiced)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    Command cmd;
    cmd._message = Command::Stop;
    cmd._context = Command::CtxUI;
    cmd._keepTogether = team != TeamMain; // the team holds as one unit round its leader
    Give(group, cmd, list, voiced);
    return true;
}

bool MoveTeam(AIGroup* group, Team team, Vector3Par destination, bool voiced)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    Command cmd;
    cmd._message = Command::Move;
    cmd._context = Command::CtxUI;
    cmd._destination = destination;
    Give(group, cmd, list, voiced);
    return true;
}
} // namespace

bool OrderHold(AIGroup* group, Team team)
{
    return HoldTeam(group, team, true);
}

bool OrderAdvance(AIGroup* group, Team team, Vector3Par destination)
{
    return MoveTeam(group, team, destination, true);
}

bool OrderRegroup(AIGroup* group, Team team)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    Command cmd;
    cmd._message = Command::Join;
    cmd._context = Command::CtxUI;
    cmd._joinToSubgroup = group->MainSubgroup();
    group->SendCommand(cmd, list);
    return true;
}

bool OrderRules(AIGroup* group, Team team, Rules rules)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    ApplyRules(group, list, rules);
    return true;
}

bool OrderStance(AIGroup* group, Team team, Stance stance)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    const UnitPosition position = stance == Stance::Up       ? UPUp
                                  : stance == Stance::Crouch ? UPMiddle
                                  : stance == Stance::Prone  ? UPDown
                                                             : UPAuto;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            ReleaseHeldStance(group->UnitWithID(i + 1), false);
            group->UnitWithID(i + 1)->SetUnitPosition(position);
        }
    }
    return true;
}

namespace
{
SpeedMode PaceSpeed(Pace pace)
{
    return pace == Pace::Walk ? SpeedLimited : pace == Pace::Fast ? SpeedFull : SpeedNormal;
}
} // namespace

bool OrderPace(AIGroup* group, Team team, Pace pace)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    // the subgroups the team's soldiers are in now (a team moving on its own
    // gets a new one with each order; UpdateTeamUnits keeps that one's pace)
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            if (AISubgroup* subgroup = group->UnitWithID(i + 1)->GetSubgroup())
            {
                subgroup->SetSpeedMode(PaceSpeed(pace));
            }
        }
    }
    return true;
}

bool OrderAll(AIGroup* group, Team team, const Orders& orders)
{
    if (team == TeamMain && orders.formation != GOrders[TeamIndex(TeamMain)].formation)
    {
        GSquadFormationSet = true;
    }
    // (a Suppress waypoint's orders kept as Aggressive: the team's next
    // waypoints are not Suppress ones)
    Orders kept = orders;
    if (kept.rules == Rules::Suppress)
    {
        kept.rules = Rules::Aggressive;
    }
    GOrders[TeamIndex(team)] = kept;
    if (team == TeamMain)
    {
        for (Team t : FireTeams)
        {
            GOrders[TeamIndex(t)] = kept; // the whole squad covers every team
        }
    }
    const bool any = OrderRules(group, team, orders.rules);
    OrderStance(group, team, orders.stance);
    OrderPace(group, team, orders.pace);
    return any;
}

namespace
{
constexpr float BoundLength = 20;   // metres per bound
constexpr float BoundSpacing = 8;   // each team keeps this far to its side of the line
constexpr float BoundArrive = 10;   // a soldier this close to his bound point is there
constexpr float BoundDone = 20;     // both teams this close to the destination: finished
constexpr float BoundStillTime = 4; // or the whole team has stood still this long
constexpr float BoundTimeout = 120; // or the bound has taken this long
constexpr float BoundMinGain = 5;   // metres a bound must gain towards the destination

// Fire team bounds: the team in two elements (its leader's half and the
// rest), one moving while the other covers.
constexpr float TeamBoundLength = 20;  // metres per bound
constexpr float TeamBoundSpacing = 3;  // each element keeps this far to its side of the line
constexpr float TeamBoundDone = 12;    // both elements this close to the destination: finished

// One bound under way: where the moving soldiers are going and how it goes.
struct BoundLeg
{
    Vector3 point;
    Foundation::Time started;
    Foundation::Time stillSince;
    bool still = false;
    bool underWay = false; // someone moving has set off
};

void StartLeg(BoundLeg& leg, Vector3Par point)
{
    leg = BoundLeg();
    leg.point = point;
    leg.started = Glob.time;
}

struct BoundState
{
    bool active = false;
    const AIGroup* group = nullptr;
    Vector3 destination;
    Team moving = Alpha;
    BoundLeg leg;
    float arriveDist[2] = {1e9f, 1e9f}; // each team's distance to the destination after its last bound
    int stalls = 0;                     // bounds in a row that gained less than BoundMinGain
    // formation of each team's subgroup (Alpha, Bravo) while bounding
    AI::Formation formation[2] = {AI::FormNone, AI::FormNone};
};
BoundState GBound;

// the whole squad's destination (AdvanceSquad), shown on the map till reached
bool GSquadDestSet = false;
Vector3 GSquadDest;

Team OtherTeam(Team team)
{
    return team == Alpha ? Bravo : Alpha;
}

// Centre of the team's living soldiers (not the player); false when none.
bool TeamCentre(AIGroup* group, Team team, Vector3& centre)
{
    PackedBoolArray list = TeamList(group, team);
    Vector3 sum = VZero;
    int n = 0;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            sum += group->UnitWithID(i + 1)->Position();
            n++;
        }
    }
    if (n == 0)
    {
        return false;
    }
    centre = sum / float(n);
    return true;
}

// Alpha keeps to the left of the line to the destination, Bravo to the right.
Vector3 SideOffset(Team team, Vector3Par from, Vector3Par to)
{
    Vector3 dir(to.X() - from.X(), 0, to.Z() - from.Z());
    if (dir.SquareSize() < 1e-4f)
    {
        return VZero;
    }
    dir.Normalize();
    Vector3 right(dir.Z(), 0, -dir.X());
    return right * (team == Alpha ? -BoundSpacing : BoundSpacing);
}

UnitPosition StancePosition(Stance stance)
{
    return stance == Stance::Up       ? UPUp
           : stance == Stance::Crouch ? UPMiddle
           : stance == Stance::Prone  ? UPDown
                                      : UPAuto;
}

// Covering soldiers kneel facing `watch`; the others go back to the team's
// ordered stance.
void SetCovering(AIGroup* group, const PackedBoolArray& list, Team team, bool covering, Vector3Par watch)
{
    const UnitPosition ordered = StancePosition(GOrders[TeamIndex(team)].stance);
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (!list.Get(i))
        {
            continue;
        }
        AIUnit* unit = group->UnitWithID(i + 1);
        // prone stays prone; otherwise covering soldiers kneel
        unit->SetUnitPosition(covering ? (ordered == UPDown ? UPDown : UPMiddle) : ordered);
        if (covering)
        {
            unit->SetWatchPosition(watch);
        }
    }
}

void SetTeamCovering(AIGroup* group, Team team, bool covering, Vector3Par watch)
{
    SetCovering(group, TeamList(group, team), team, covering, watch);
}

// Sends `team` on its next bound: a bound past the other team (or to the
// destination when that is closer). False when the team has nobody left.
bool StartBound(AIGroup* group, Team team, bool voiced)
{
    Vector3 from;
    if (!TeamCentre(group, OtherTeam(team), from) && !TeamCentre(group, team, from))
    {
        return false;
    }
    Vector3 to = GBound.destination;
    Vector3 flat(to.X() - from.X(), 0, to.Z() - from.Z());
    const float dist = flat.Size();
    Vector3 point = to;
    if (dist > BoundLength)
    {
        point = from + flat * (BoundLength / dist);
    }
    point += SideOffset(team, from, to);
    point[1] = GLandscape->SurfaceYAboveWater(point.X(), point.Z());
    if (!MoveTeam(group, team, point, voiced))
    {
        return false;
    }
    SetTeamCovering(group, team, false, to);
    GBound.moving = team;
    StartLeg(GBound.leg, point);
    // the moving team in a wedge, the covering one in a line facing the destination
    GBound.formation[team == Alpha ? 0 : 1] = AI::FormWedge;
    GBound.formation[team == Alpha ? 1 : 0] = AI::FormLine;
    LOG_INFO(AI, "Bound: {} moves to [{:.0f}, {:.0f}], {:.0f} m from the destination", TeamName(team), point.X(),
             point.Z(), point.Distance(to));
    return true;
}

void EndBound(AIGroup* group, const char* message)
{
    if (GBound.active && group == GBound.group)
    {
        SetTeamCovering(group, Alpha, false, GBound.destination);
        SetTeamCovering(group, Bravo, false, GBound.destination);
        if (message)
        {
            LOG_INFO(AI, "Bound: {}", message);
            Hint(message);
        }
    }
    GBound.active = false;
}

// True when every soldier of `team` is back in the leader's subgroup (following
// him in formation), or the team has nobody.
bool TeamFollowsLeader(AIGroup* group, Team team)
{
    PackedBoolArray list = TeamList(group, team);
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            AIUnit* unit = group->UnitWithID(i + 1);
            if (unit && unit->GetSubgroup() != group->MainSubgroup())
            {
                return false;
            }
        }
    }
    return true;
}

// True when the soldiers of `list` have reached the leg's point (or stopped
// trying).
bool LegArrived(AIGroup* group, const PackedBoolArray& list, BoundLeg& leg)
{
    bool allThere = true, allStill = true;
    AIUnit* leader = nullptr; // the lowest slot, as for a team
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (!list.Get(i))
        {
            continue;
        }
        AIUnit* unit = group->UnitWithID(i + 1);
        if (!leader)
        {
            leader = unit;
        }
        Vector3 d = unit->Position() - leg.point;
        if (d.X() * d.X() + d.Z() * d.Z() > BoundArrive * BoundArrive)
        {
            allThere = false;
        }
        const float speed2 = unit->GetVehicle()->Speed().SquareSize();
        if (speed2 > 0.5f * 0.5f)
        {
            allStill = false;
        }
        if (speed2 > 1.5f * 1.5f)
        {
            leg.underWay = true;
        }
    }
    // the leader is there and the others have settled round him
    if (leader && allStill)
    {
        Vector3 d = leader->Position() - leg.point;
        if (d.X() * d.X() + d.Z() * d.Z() <= BoundArrive * BoundArrive)
        {
            return true;
        }
    }
    if (allThere)
    {
        return true;
    }
    const float elapsed = Glob.time - leg.started;
    if (elapsed > BoundTimeout)
    {
        return true;
    }
    // standing still for a while once under way (the order can take a few
    // seconds over the radio): as far as they will go
    if (allStill && (leg.underWay || elapsed > 30))
    {
        if (!leg.still)
        {
            leg.still = true;
            leg.stillSince = Glob.time;
        }
        return Glob.time - leg.stillSince > BoundStillTime;
    }
    leg.still = false;
    return false;
}

// True when the moving team has reached its bound point (or stopped trying).
bool BoundArrived(AIGroup* group)
{
    return LegArrived(group, TeamList(group, GBound.moving), GBound.leg);
}

void UpdateBound(AIGroup* group)
{
    if (!GBound.active)
    {
        return;
    }
    if (group != GBound.group)
    {
        GBound.active = false;
        return;
    }
    // Ordered to move fast, the teams just go: no leapfrogging.
    if (GOrders[TeamIndex(Alpha)].pace == Pace::Fast || GOrders[TeamIndex(Bravo)].pace == Pace::Fast)
    {
        const Vector3 to = GBound.destination;
        EndBound(group, "Bounding: stopped, moving fast");
        OrderAdvance(group, TeamMain, to);
        Hint("Moving fast: advancing without bounding");
        return;
    }
    // Ordered to follow (the command menu's formation orders put the soldiers
    // back with the leader): the bound is over.
    if (Glob.time - GBound.leg.started > 2 && TeamFollowsLeader(group, Alpha) && TeamFollowsLeader(group, Bravo))
    {
        EndBound(group, "Bounding: stopped, following");
        return;
    }
    if (!BoundArrived(group))
    {
        return;
    }
    Team arrived = GBound.moving, next = OtherTeam(arrived);
    // the team that is there kneels and covers the next one forward
    HoldTeam(group, arrived, false);
    SetTeamCovering(group, arrived, true, GBound.destination);

    Vector3 a, b;
    const bool hasA = TeamCentre(group, arrived, a), hasB = TeamCentre(group, next, b);
    auto near = [](Vector3Par p, Vector3Par q)
    { return (p.X() - q.X()) * (p.X() - q.X()) + (p.Z() - q.Z()) * (p.Z() - q.Z()) < BoundDone * BoundDone; };
    if ((!hasA || near(a, GBound.destination)) && (!hasB || near(b, GBound.destination)))
    {
        EndBound(group, "Bounding: both teams in position");
        HoldTeam(group, TeamMain, false);
        return;
    }
    // no headway (held up by the enemy, or the ground): after two bounds that
    // gained almost nothing, both teams halt where they are
    if (hasA)
    {
        Vector3 d = a - GBound.destination;
        const float dist = sqrtf(d.X() * d.X() + d.Z() * d.Z());
        float& last = GBound.arriveDist[arrived == Alpha ? 0 : 1];
        GBound.stalls = last - dist < BoundMinGain ? GBound.stalls + 1 : 0;
        last = dist;
        if (GBound.stalls >= 2)
        {
            EndBound(group, "Bounding: halted short of the objective");
            HoldTeam(group, Alpha, false);
            HoldTeam(group, Bravo, false);
            return;
        }
    }
    // a team with nobody left: the other carries on alone
    if (!hasB)
    {
        next = arrived;
    }
    if (!StartBound(group, next, false))
    {
        EndBound(group, "Bounding: nobody left to move");
        return;
    }
    char text[96];
    snprintf(text, sizeof(text), "Bounding: %s moving, %s covering", TeamName(next), TeamName(OtherTeam(next)));
    Hint(text);
}

// Bounding inside one fire team: its leader's element and the rest
// leapfrog towards the destination, one moving while the other covers.
enum class TeamBoundResult
{
    None,
    Arrived, // both elements at the destination
    Halted,  // no headway, or nobody left: they hold where they are
};

struct TeamBoundState
{
    bool active = false;
    Vector3 destination;
    PackedBoolArray element[2]; // slots of each element (0: the team leader's)
    int moving = 0;
    BoundLeg leg;
    float arriveDist[2] = {1e9f, 1e9f}; // each element's distance to the destination after its last bound
    int stalls = 0;
    TeamBoundResult result = TeamBoundResult::None;
    // a fighting retreat (OrderRetreat): the covering element faces the
    // enemy, and before each bound half the moving element throws smoke
    // towards him, then they wait for it to bloom
    bool retreat = false;
    Vector3 enemy;
    bool pending = false; // the moving element waiting for its smoke
    bool thrown = false;
    float throwAt = 0, moveAt = 0;
    Vector3 pendingPoint;
    PackedBoolArray throwers;
};
TeamBoundState GTeamBounds[3];

// Where a fire team's covering element watches: the enemy when falling
// back, the destination otherwise.
Vector3 CoverWatch(const TeamBoundState& bound)
{
    return bound.retreat ? bound.enemy : bound.destination;
}

TeamBoundState& TeamBoundOf(Team team)
{
    return GTeamBounds[team == Bravo ? 1 : team == Charlie ? 2 : 0];
}

// The element's soldiers still alive in the team (not the player).
PackedBoolArray ElementList(AIGroup* group, Team team, int element)
{
    const PackedBoolArray members = TeamList(group, team);
    const PackedBoolArray& part = TeamBoundOf(team).element[element];
    PackedBoolArray list;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (members.Get(i) && part.Get(i))
        {
            list.Set(i, true);
        }
    }
    return list;
}

bool ListCentre(AIGroup* group, const PackedBoolArray& list, Vector3& centre)
{
    Vector3 sum = VZero;
    int n = 0;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            sum += group->UnitWithID(i + 1)->Position();
            n++;
        }
    }
    if (n == 0)
    {
        return false;
    }
    centre = sum / float(n);
    return true;
}

void SendMove(AIGroup* group, const PackedBoolArray& list, Vector3Par destination, bool voiced)
{
    Command cmd;
    cmd._message = Command::Move;
    cmd._context = Command::CtxUI;
    cmd._destination = destination;
    Give(group, cmd, list, voiced);
}

void SendHold(AIGroup* group, const PackedBoolArray& list, bool voiced)
{
    Command cmd;
    cmd._message = Command::Stop;
    cmd._context = Command::CtxUI;
    cmd._keepTogether = true;
    Give(group, cmd, list, voiced);
}

// Sends the element on its next bound: past the other element, or to the
// destination when that is closer. False when it has nobody left.
bool StartTeamLeg(AIGroup* group, Team team, int element, bool voiced)
{
    TeamBoundState& bound = TeamBoundOf(team);
    const PackedBoolArray list = ElementList(group, team, element);
    Vector3 from;
    if (!ListCentre(group, ElementList(group, team, 1 - element), from) && !ListCentre(group, list, from))
    {
        return false;
    }
    if (Empty(list))
    {
        return false;
    }
    const Vector3 to = bound.destination;
    Vector3 flat(to.X() - from.X(), 0, to.Z() - from.Z());
    const float dist = flat.Size();
    Vector3 point = to;
    if (dist > TeamBoundLength)
    {
        point = from + flat * (TeamBoundLength / dist);
    }
    if (dist > 1e-2f)
    {
        // the leader's element to the left of the line, the other to the right
        Vector3 right(flat.Z() / dist, 0, -flat.X() / dist);
        point += right * (element == 0 ? -TeamBoundSpacing : TeamBoundSpacing);
    }
    point[1] = GLandscape->SurfaceYAboveWater(point.X(), point.Z());
    bound.moving = element;
    if (bound.retreat)
    {
        // falling back: the element turns to the enemy, half of it throws
        // smoke, and it moves once the smoke is up
        SendHold(group, list, voiced);
        SetCovering(group, list, team, true, bound.enemy);
        std::vector<AIUnit*> men;
        for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
        {
            if (list.Get(i))
            {
                men.push_back(group->UnitWithID(i + 1));
            }
        }
        bound.throwers = PackedBoolArray();
        const std::vector<AIUnit*> throwers = UnderFire::SmokeThrowers(men, bound.enemy);
        for (AIUnit* u : throwers)
        {
            bound.throwers.Set(u->ID() - 1, true);
        }
        const float now = Glob.time.toFloat();
        bound.pending = true;
        bound.thrown = false;
        bound.throwAt = now + 1.0f;
        bound.moveAt = throwers.empty() ? now : now + 1.0f + UnderFire::SmokeBloom;
        bound.pendingPoint = point;
        LOG_INFO(AI, "Team retreat: {} element {}: {} smoke, then back to [{:.0f}, {:.0f}]", TeamName(team), element,
                 int(throwers.size()), point.X(), point.Z());
        return true;
    }
    SendMove(group, list, point, voiced);
    SetCovering(group, list, team, false, to);
    StartLeg(bound.leg, point);
    LOG_INFO(AI, "Team bound: {} element {} moves to [{:.0f}, {:.0f}], {:.0f} m from the destination",
             TeamName(team), element, point.X(), point.Z(), point.Distance(to));
    return true;
}

// A retreating element whose smoke is up: on its way.
void SendPendingLeg(AIGroup* group, Team team)
{
    TeamBoundState& bound = TeamBoundOf(team);
    const PackedBoolArray list = ElementList(group, team, bound.moving);
    bound.pending = false;
    SendMove(group, list, bound.pendingPoint, false);
    SetCovering(group, list, team, false, bound.enemy);
    StartLeg(bound.leg, bound.pendingPoint);
}

void EndTeamBound(AIGroup* group, Team team)
{
    TeamBoundState& bound = TeamBoundOf(team);
    if (bound.active && group)
    {
        for (int e = 0; e < 2; e++)
        {
            SetCovering(group, ElementList(group, team, e), team, false, bound.destination);
        }
    }
    bound.active = false;
}

// The fire team to `destination` by bounds; false (nothing ordered) when it
// is to move fast or has fewer than two soldiers. `retreat`: a fighting
// retreat away from `enemy` (any pace, even one man).
bool StartTeamBound(AIGroup* group, Team team, Vector3Par destination, bool retreat = false,
                    Vector3Par enemy = VZero, bool voiced = true)
{
    if (!IsFireTeam(team) || (!retreat && GOrders[TeamIndex(team)].pace == Pace::Fast))
    {
        return false;
    }
    const PackedBoolArray members = TeamList(group, team);
    int count = 0;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        count += members.Get(i) ? 1 : 0;
    }
    if (count < (retreat ? 1 : 2))
    {
        return false;
    }
    TeamBoundState& bound = TeamBoundOf(team);
    bound = TeamBoundState();
    bound.active = true;
    bound.destination = destination;
    bound.retreat = retreat;
    bound.enemy = enemy;
    // alternate soldiers by slot: the leader, the third...; the second, the fourth...
    int n = 0;
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (members.Get(i))
        {
            bound.element[n++ % 2].Set(i, true);
        }
    }
    // the other element covers from where it is
    const PackedBoolArray covering = ElementList(group, team, 1);
    if (!Empty(covering))
    {
        SendHold(group, covering, false);
        SetCovering(group, covering, team, true, CoverWatch(bound));
    }
    if (!StartTeamLeg(group, team, 0, voiced))
    {
        bound.active = false;
        return false;
    }
    return true;
}

void UpdateTeamBounds(AIGroup* group)
{
    for (Team team : FireTeams)
    {
        TeamBoundState& bound = TeamBoundOf(team);
        if (!bound.active)
        {
            continue;
        }
        const Vector3 to = bound.destination;
        // ordered to move fast: the team just goes (a retreat still bounds)
        if (!bound.retreat && GOrders[TeamIndex(team)].pace == Pace::Fast)
        {
            EndTeamBound(group, team);
            OrderAdvance(group, team, to);
            Hint(RString(TeamName(team)) + ": moving fast, no bounding");
            continue;
        }
        const PackedBoolArray moving = ElementList(group, team, bound.moving);
        if (Empty(moving))
        {
            // the moving element is down: the other carries on, if anyone
            if (!StartTeamLeg(group, team, 1 - bound.moving, false))
            {
                EndTeamBound(group, team);
                bound.result = TeamBoundResult::Halted;
            }
            continue;
        }
        if (bound.pending)
        {
            // falling back: the smoke first, then off once it is up
            const float now = Glob.time.toFloat();
            if (!bound.thrown && now >= bound.throwAt)
            {
                bound.thrown = true;
                for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
                {
                    if (bound.throwers.Get(i) && moving.Get(i))
                    {
                        UnderFire::ThrowSmoke(group->UnitWithID(i + 1));
                    }
                }
            }
            if (now >= bound.moveAt)
            {
                SendPendingLeg(group, team);
            }
            continue;
        }
        if (!LegArrived(group, moving, bound.leg))
        {
            continue;
        }
        const int arrived = bound.moving;
        int next = 1 - arrived;
        // the element that is there kneels and covers the other forward (or
        // faces the enemy, falling back)
        SendHold(group, moving, false);
        SetCovering(group, moving, team, true, CoverWatch(bound));

        Vector3 a, b;
        const bool hasA = ListCentre(group, moving, a);
        const bool hasB = ListCentre(group, ElementList(group, team, next), b);
        auto near = [&](Vector3Par p)
        {
            return (p.X() - to.X()) * (p.X() - to.X()) + (p.Z() - to.Z()) * (p.Z() - to.Z()) <
                   TeamBoundDone * TeamBoundDone;
        };
        if ((!hasA || near(a)) && (!hasB || near(b)))
        {
            EndTeamBound(group, team);
            HoldTeam(group, team, false); // together again, holding
            bound.result = TeamBoundResult::Arrived;
            LOG_INFO(AI, "Team bound: {} in position", TeamName(team));
            continue;
        }
        // no headway: after two bounds that gained almost nothing, the team
        // halts where it is
        if (hasA)
        {
            Vector3 d = a - to;
            const float dist = sqrtf(d.X() * d.X() + d.Z() * d.Z());
            float& last = bound.arriveDist[arrived];
            bound.stalls = last - dist < BoundMinGain ? bound.stalls + 1 : 0;
            last = dist;
            if (bound.stalls >= 2)
            {
                EndTeamBound(group, team);
                HoldTeam(group, team, false);
                bound.result = TeamBoundResult::Halted;
                Hint(RString(TeamName(team)) + ": halted short of the objective");
                continue;
            }
        }
        if (!hasB)
        {
            next = arrived; // nobody left in the other element
        }
        if (!StartTeamLeg(group, team, next, false))
        {
            EndTeamBound(group, team);
            bound.result = TeamBoundResult::Halted;
        }
    }
}
} // namespace

namespace
{
bool RouteActive(Team team); // below, with the routes
bool RouteSuppressing(Team team); // ... its next waypoint a Suppress one
} // namespace

// Each fire team away from the player moves as one subgroup: keeps it led by
// the team leader and, while bounding, in the team's formation.
void UpdateTeamUnits(AIGroup* group)
{
    // Covering fire: the covering team while bounding, and a team on Suppress
    // that is not on the move, keep firing at enemies they saw lately. Rules
    // of engagement still apply (Recon holds fire).
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = group->UnitWithID(i + 1);
        if (!unit)
        {
            continue;
        }
        const Team team = GetTeam(i);
        bool covering = false;
        if (IsFireTeam(team) && unit->GetPerson() != GWorld->PlayerOn())
        {
            if (GBound.active && team != Charlie)
            {
                covering = team != GBound.moving;
            }
            else if (TeamBoundOf(team).active)
            {
                covering = !TeamBoundOf(team).element[TeamBoundOf(team).moving].Get(i);
            }
            else if (RouteSuppressing(team))
            {
                covering = true; // (and firing at the waypoint: UpdateRoutes)
            }
            else if (GOrders[TeamIndex(team)].rules == Rules::Aggressive && !RouteActive(team))
            {
                const AISubgroup* subgroup = unit->GetSubgroup();
                const Command* cmd = subgroup ? subgroup->GetCommand() : nullptr;
                covering = !cmd || cmd->_message != Command::Move;
            }
        }
        unit->SetCoveringFire(covering);

        // the team's pace in every subgroup of the team alone (a bounding
        // team's second element is one without the team leader)
        AISubgroup* subgroup = unit->GetSubgroup();
        if (IsFireTeam(team) && subgroup && subgroup != group->MainSubgroup())
        {
            bool teamOnly = true;
            for (int k = 0; k < subgroup->NUnits(); k++)
            {
                AIUnit* other = subgroup->GetUnit(k);
                if (other && GetTeam(other->ID() - 1) != team)
                {
                    teamOnly = false;
                }
            }
            const SpeedMode speed = PaceSpeed(GOrders[TeamIndex(team)].pace);
            if (teamOnly && subgroup->GetSpeedMode() != speed)
            {
                subgroup->SetSpeedMode(speed);
            }
        }
    }

    for (Team team : FireTeams)
    {
        AIUnit* leader = TeamLeader(group, team);
        AISubgroup* subgroup = leader ? leader->GetSubgroup() : nullptr;
        if (!subgroup || subgroup == group->MainSubgroup())
        {
            continue;
        }
        // only a subgroup of this team alone (the command menu can mix them)
        bool teamOnly = true;
        for (int i = 0; i < subgroup->NUnits(); i++)
        {
            AIUnit* unit = subgroup->GetUnit(i);
            if (unit && GetTeam(unit->ID() - 1) != team)
            {
                teamOnly = false;
            }
        }
        if (!teamOnly)
        {
            continue;
        }
        if (subgroup->Leader() != leader)
        {
            subgroup->SelectLeader(leader);
        }
        // the team's pace (its subgroup is made anew with each order)
        const SpeedMode speed = PaceSpeed(GOrders[TeamIndex(team)].pace);
        if (subgroup->GetSpeedMode() != speed)
        {
            subgroup->SetSpeedMode(speed);
        }
        // the team's formation and spacing (bounding sets its own formations)
        const Orders& orders = GOrders[TeamIndex(team)];
        const AI::Formation formation =
            GBound.active && team != Charlie ? GBound.formation[team == Alpha ? 0 : 1] : EngineFormation(orders.formation);
        if (formation != AI::FormNone && subgroup->GetFormation() != formation)
        {
            subgroup->SetFormation(formation);
            if (GBound.active)
            {
                Vector3 dir = GBound.destination - leader->Position();
                dir[1] = 0;
                if (dir.SquareSize() > 1)
                {
                    subgroup->SetDirection(dir.Normalized());
                }
            }
        }
        subgroup->SetFormationSpacing(SpacingFactor(orders.spacing));
    }
    // the squad's together (following the leader): the squad's orders
    if (AISubgroup* main = group->MainSubgroup())
    {
        const Orders& orders = GOrders[TeamIndex(TeamMain)];
        if (GSquadFormationSet && main->GetFormation() != EngineFormation(orders.formation))
        {
            main->SetFormation(EngineFormation(orders.formation));
        }
        main->SetFormationSpacing(SpacingFactor(orders.spacing));
    }
}

namespace
{
constexpr float RouteArrive = 8;     // the team leader this close to a waypoint is there
constexpr float RouteFacingTime = 5; // seconds the facing is kept up after arriving
constexpr size_t MaxRoutePoints = 16;

struct TeamRouteState
{
    std::vector<RoutePoint> points; // still to go, the next first
    bool sent = false;              // the move to points[0] is ordered
    bool bounding = false;          // ... and the team bounds there
    bool said = false;              // its first order has gone over the radio; the rest are silent
    Vector3 holdFacing = VZero;     // facing held after the last waypoint
    Foundation::Time facingUntil;
    Foundation::Time nextFacing;
    // firing at a Suppress waypoint: each man's bursts (Glob.time), by slot
    float burstUntil[MAX_UNITS_PER_GROUP] = {};
    float nextBurst[MAX_UNITS_PER_GROUP] = {};
    Vector3 aimOffset[MAX_UNITS_PER_GROUP] = {}; // each burst's point in the area
};
TeamRouteState GRoutes[3];

TeamRouteState& RouteOf(Team team)
{
    return GRoutes[team == Bravo ? 1 : team == Charlie ? 2 : 0];
}

bool RouteActive(Team team)
{
    return !RouteOf(team).points.empty();
}

// A later waypoint's orders, taken up without a word on the radio.
void OrdersSilently(AIGroup* group, Team team, const Orders& orders)
{
    Orders kept = orders;
    if (kept.rules == Rules::Suppress)
    {
        kept.rules = Rules::Aggressive;
    }
    GOrders[TeamIndex(team)] = kept;
    const PackedBoolArray list = TeamList(group, team);
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            ApplyTeamRulesTo(group->UnitWithID(i + 1));
        }
    }
    OrderStance(group, team, kept.stance);
    OrderPace(group, team, kept.pace);
}

bool RouteSuppressing(Team team)
{
    const TeamRouteState& route = RouteOf(team);
    return !route.points.empty() && route.points[0].orders.rules == Rules::Suppress;
}

// A team on a Suppress waypoint: where it is, each man (not the player) his
// rifle on a point of the area round the waypoint (SuppressRadius; a new
// point each burst, a metre up), firing at it in bursts of 1.5-3 s with
// pauses as long, each at his own time, and only once his rifle is on it
// (Man::AimWeaponForceFire); any enemy known there they engage as well
// (covering fire, UpdateTeamUnits).
void SuppressFire(AIGroup* group, Team team, TeamRouteState& route)
{
    const Vector3 centre = route.points[0].position;
    float radius = SuppressRadius(300);
    if (AIUnit* leader = TeamLeader(group, team))
    {
        const Vector3 d = leader->Position() - centre;
        radius = SuppressRadius(sqrtf(d.X() * d.X() + d.Z() * d.Z()));
    }
    const float now = Glob.time.toFloat();
    PackedBoolArray list = TeamList(group, team);
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = list.Get(i) ? group->UnitWithID(i + 1) : nullptr;
        Man* man = unit ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
        if (!man || !IsAlive(unit))
        {
            continue;
        }
        if (now >= route.nextBurst[i])
        {
            route.burstUntil[i] = now + 1.5f + 1.5f * GRandGen.RandomValue();
            route.nextBurst[i] = route.burstUntil[i] + 1.5f + 1.5f * GRandGen.RandomValue();
            // the burst's point: anywhere in the area, evenly
            const float a = 6.2831853f * GRandGen.RandomValue();
            const float r = radius * sqrtf(GRandGen.RandomValue());
            route.aimOffset[i] = Vector3(r * cosf(a), 0, r * sinf(a));
        }
        Vector3 at = centre + route.aimOffset[i];
        at[1] = GLandscape->SurfaceYAboveWater(at.X(), at.Z()) + 1.0f;
        man->SetAreaFire(at, now + 0.5f);
        unit->SetWatchPosition(at);
        const int slot = man->PrimaryFireSlot();
        if (now < route.burstUntil[i] && slot >= 0)
        {
            man->ForceFire(slot); // (as fast as the rifle fires)
        }
    }
}

void FaceTeam(AIGroup* group, Team team, Vector3Par dir)
{
    PackedBoolArray list = TeamList(group, team);
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        if (list.Get(i))
        {
            group->UnitWithID(i + 1)->SetWatchDirection(dir);
        }
    }
}

void UpdateRoutes(AIGroup* group)
{
    for (Team team : FireTeams)
    {
        TeamRouteState& route = RouteOf(team);
        AIUnit* leader = TeamLeader(group, team);
        // the facing ordered at the last waypoint, kept up while the hold sets in
        if (route.holdFacing.SquareSize() > 0 && leader)
        {
            if (Glob.time > route.facingUntil)
            {
                route.holdFacing = VZero;
            }
            else if (Glob.time > route.nextFacing)
            {
                FaceTeam(group, team, route.holdFacing);
                route.nextFacing = Glob.time + 1;
            }
        }
        if (route.points.empty())
        {
            continue;
        }
        if (!leader)
        {
            route.points.clear();
            continue;
        }
        if (route.points[0].orders.rules == Rules::Suppress)
        {
            // a Suppress waypoint: not gone to; the team holds where it is
            // and fires at it, till it is given another order
            if (!route.sent)
            {
                EndTeamBound(group, team);
                if (route.said)
                {
                    OrdersSilently(group, team, route.points[0].orders);
                }
                else
                {
                    OrderAll(group, team, route.points[0].orders);
                }
                route.said = true;
                HoldTeam(group, team, false); // (silently)
                route.sent = true;
                LOG_INFO(AI, "Route: {} suppressing [{:.0f}, {:.0f}]", TeamName(team), route.points[0].position.X(),
                         route.points[0].position.Z());
                Hint(RString(TeamName(team)) + ": suppressing");
            }
            SuppressFire(group, team, route);
            continue;
        }
        if (!route.sent)
        {
            // the leg takes up the waypoint's orders (only the first leg of a
            // route goes over the radio)
            const bool voiced = !route.said;
            route.said = true;
            if (voiced)
            {
                OrderAll(group, team, route.points[0].orders);
            }
            else
            {
                OrdersSilently(group, team, route.points[0].orders);
            }
            // by bounds, unless the leg is to be run fast (or one man is left)
            route.bounding = StartTeamBound(group, team, route.points[0].position, false, VZero, voiced);
            if (!route.bounding)
            {
                EndTeamBound(group, team);
                MoveTeam(group, team, route.points[0].position, voiced);
            }
            route.sent = true;
            LOG_INFO(AI, "Route: {} to [{:.0f}, {:.0f}]{}, {} waypoints to go", TeamName(team),
                     route.points[0].position.X(), route.points[0].position.Z(),
                     route.bounding ? " by bounds" : "", route.points.size());
            continue;
        }
        TeamBoundState& bound = TeamBoundOf(team);
        if (route.bounding && bound.active)
        {
            continue; // still bounding there
        }
        if (route.bounding && bound.result == TeamBoundResult::Halted)
        {
            // held up short of the waypoint: the rest of the route is dropped
            route.points.clear();
            bound.result = TeamBoundResult::None;
            continue;
        }
        const bool boundThere = route.bounding && bound.result == TeamBoundResult::Arrived;
        bound.result = TeamBoundResult::None;
        Vector3 d = leader->Position() - route.points[0].position;
        if (!boundThere && d.X() * d.X() + d.Z() * d.Z() > RouteArrive * RouteArrive)
        {
            route.bounding = false; // (a fast pace ended the bounding: on as an advance)
            continue;
        }
        const RoutePoint reached = route.points[0];
        route.points.erase(route.points.begin());
        if (!route.points.empty())
        {
            if (reached.facing.SquareSize() > 0)
            {
                FaceTeam(group, team, reached.facing);
            }
            route.sent = false; // the next leg is ordered on the next update
            continue;
        }
        // the last waypoint: hold there as a team, facing as ordered (silently:
        // it is the team that reports, "in position")
        HoldTeam(group, team, false);
        if (AISubgroup* subgroup = leader->GetSubgroup())
        {
            Command done;
            done._message = Command::Move;
            group->GetRadio().Transmit(new RadioMessageSubgroupAnswer(subgroup, group, AI::CommandCompleted, &done, true, leader),
                                       group->GetCenter()->GetLanguage());
        }
        if (reached.facing.SquareSize() > 0)
        {
            route.holdFacing = reached.facing;
            route.facingUntil = Glob.time + RouteFacingTime;
            route.nextFacing = Glob.time;
        }
        LOG_INFO(AI, "Route: {} in position", TeamName(team));
        Hint(RString(TeamName(team)) + ": in position");
    }
}

// Ends bounding and the routes of `team` (TeamMain: both teams).
void CancelPlans(AIGroup* group, Team team)
{
    EndBound(group, nullptr);
    GSquadDestSet = false;
    for (Team t : FireTeams)
    {
        if (team == TeamMain || team == t)
        {
            RouteOf(t) = TeamRouteState();
            EndTeamBound(group, t);
            TeamBoundOf(t).result = TeamBoundResult::None;
        }
    }
}
} // namespace

Team SelectedTeam()
{
    return GOrderTeam;
}

bool WholeSquadSelected()
{
    return GOrderTeam == TeamMain && GSquadPicked;
}

int SelectOrderTeam(AIGroup* group, Team team)
{
    GOrderTeam = team;
    GSquadPicked = false;
    if (!group)
    {
        return 0;
    }
    if (team == TeamMain)
    {
        ClearSelectedUnits();
        PackedBoolArray list = TeamList(group, TeamMain);
        int n = 0;
        for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
        {
            n += list.Get(i) ? 1 : 0;
        }
        return n;
    }
    return SelectTeam(group, team);
}

int ToggleOrderTeam(AIGroup* group, Team team)
{
    const bool picked = team == TeamMain ? WholeSquadSelected() : GOrderTeam == team;
    if (picked || !group)
    {
        return SelectOrderTeam(group, TeamMain); // nothing selected
    }
    if (team != TeamMain)
    {
        return SelectOrderTeam(group, team);
    }
    // the whole squad: every soldier but the player selected
    SelectOrderTeam(group, TeamMain);
    GSquadPicked = true;
    int selected = 0;
    Person* player = GWorld->PlayerOn();
    for (int i = 0; i < MAX_UNITS_PER_GROUP; i++)
    {
        AIUnit* unit = group->UnitWithID(i + 1);
        if (IsAlive(unit) && unit->GetPerson() != player)
        {
            SetSelectedUnit(i, unit);
            selected++;
        }
    }
    return selected;
}

void SetRoutePointOrders(AIGroup* group, Team team, int index, const Orders& orders)
{
    TeamRouteState& route = RouteOf(team);
    if (!IsFireTeam(team) || index < 0 || index >= int(route.points.size()))
    {
        return;
    }
    const bool wasSuppress = route.points[index].orders.rules == Rules::Suppress;
    const bool suppress = orders.rules == Rules::Suppress;
    route.points[index].orders = orders;
    if (suppress)
    {
        route.points.resize(index + 1); // nothing follows a Suppress waypoint
    }
    if (index == 0 && route.sent && group)
    {
        if (suppress != wasSuppress)
        {
            route.sent = false; // from going there to firing at it, or back
        }
        else
        {
            OrderAll(group, team, orders); // the leg the team is on
        }
    }
}

int AddRoutePoint(AIGroup* group, Team team, Vector3Par position, bool append)
{
    if (!group || !IsFireTeam(team) || Empty(TeamList(group, team)))
    {
        return -1;
    }
    EndBound(group, nullptr);
    TeamRouteState& route = RouteOf(team);
    if (!append)
    {
        route = TeamRouteState();
        EndTeamBound(group, team);
        TeamBoundOf(team).result = TeamBoundResult::None;
    }
    if (route.points.size() >= MaxRoutePoints ||
        (!route.points.empty() && route.points.back().orders.rules == Rules::Suppress))
    {
        return -1; // (nothing follows a Suppress waypoint)
    }
    RoutePoint point;
    point.position = position;
    point.position[1] = GLandscape->SurfaceYAboveWater(position.X(), position.Z());
    point.facing = VZero;
    point.orders = GOrders[TeamIndex(team)];
    route.points.push_back(point);
    return int(route.points.size()) - 1;
}

void SetRouteFacing(Team team, int index, Vector3Par towards)
{
    TeamRouteState& route = RouteOf(team);
    if (index < 0 || index >= int(route.points.size()))
    {
        return;
    }
    Vector3 dir(towards.X(), 0, towards.Z());
    if (dir.SquareSize() < 1e-4f)
    {
        route.points[index].facing = VZero;
        return;
    }
    dir.Normalize();
    route.points[index].facing = dir;
}

const std::vector<RoutePoint>& Route(Team team)
{
    return RouteOf(team).points;
}

void ClearRoute(Team team)
{
    RouteOf(team) = TeamRouteState();
}

AIUnit* TeamLeaderOf(AIGroup* group, Team team)
{
    return group ? TeamLeader(group, team) : nullptr;
}

bool OrderBound(AIGroup* group, Team first, Vector3Par destination)
{
    if (!group || Empty(TeamList(group, Alpha)) || Empty(TeamList(group, Bravo)))
    {
        return false;
    }
    // a team ordered to move fast does not bound: it just advances
    if (GOrders[TeamIndex(Alpha)].pace == Pace::Fast || GOrders[TeamIndex(Bravo)].pace == Pace::Fast)
    {
        CancelPlans(group, TeamMain);
        return OrderAdvance(group, TeamMain, destination);
    }
    CancelPlans(group, TeamMain);
    // a team ordered to move fast does not bound: the squad just advances
    if (GOrders[TeamIndex(Alpha)].pace == Pace::Fast || GOrders[TeamIndex(Bravo)].pace == Pace::Fast)
    {
        return OrderAdvance(group, TeamMain, destination);
    }
    GBound = BoundState();
    GBound.active = true;
    GBound.group = group;
    GBound.destination = destination;
    const Team moving = first == Bravo ? Bravo : Alpha;
    // the other team covers from where it is
    HoldTeam(group, OtherTeam(moving), false);
    SetTeamCovering(group, OtherTeam(moving), true, destination);
    if (!StartBound(group, moving, true))
    {
        GBound.active = false;
        return false;
    }
    return true;
}

bool AdvanceSquad(AIGroup* group, Vector3Par destination, bool* bounding)
{
    const bool fast = GOrders[TeamIndex(TeamMain)].pace == Pace::Fast;
    const bool teams = group && !Empty(TeamList(group, Alpha)) && !Empty(TeamList(group, Bravo));
    if (bounding)
    {
        *bounding = !fast && teams;
    }
    bool sent;
    if (!fast && teams)
    {
        sent = OrderBound(group, Alpha, destination);
    }
    else
    {
        CancelPlans(group, TeamMain);
        sent = OrderAdvance(group, TeamMain, destination);
    }
    GSquadDestSet = sent;
    GSquadDest = destination;
    return sent;
}

bool SquadDestination(AIGroup* group, Vector3& destination)
{
    if (!GSquadDestSet || !group)
    {
        return false;
    }
    Vector3 centre;
    if (!TeamCentre(group, TeamMain, centre))
    {
        GSquadDestSet = false;
        return false;
    }
    const Vector3 d = centre - GSquadDest;
    if (d.X() * d.X() + d.Z() * d.Z() < 15 * 15)
    {
        GSquadDestSet = false; // there
        return false;
    }
    destination = GSquadDest;
    return true;
}

float SuppressRadius(float distance)
{
    return std::clamp(25.0f * distance / 300.0f, 4.0f, 60.0f);
}

int AddSuppressPoint(AIGroup* group, Team team, Vector3Par position, bool append)
{
    if (!group || !IsFireTeam(team))
    {
        return -1;
    }
    TeamRouteState& route = RouteOf(team);
    if (append && !route.points.empty() && route.points.back().orders.rules == Rules::Suppress)
    {
        if (route.points.size() == 1)
        {
            append = false; // (the one being fired at: a new route)
        }
        else
        {
            route.points.pop_back(); // moved
        }
    }
    const int index = AddRoutePoint(group, team, position, append);
    if (index < 0)
    {
        return -1;
    }
    Orders orders = route.points[index].orders;
    orders.rules = Rules::Suppress;
    SetRoutePointOrders(group, team, index, orders);
    return index;
}

bool AdvanceTeam(AIGroup* group, Team team, Vector3Par destination, bool* bounding)
{
    if (team == TeamMain)
    {
        return AdvanceSquad(group, destination, bounding);
    }
    if (bounding)
    {
        *bounding = false;
    }
    if (!group)
    {
        return false;
    }
    CancelPlans(group, team);
    if (StartTeamBound(group, team, destination))
    {
        if (bounding)
        {
            *bounding = true;
        }
        return true;
    }
    return OrderAdvance(group, team, destination);
}

namespace
{
// The nearest enemy the group knows of near `centre` (seen in the last two
// minutes); false if none.
bool NearestEnemy(AIGroup* group, Vector3Par centre, Vector3& enemy)
{
    AICenter* center = group->GetCenter();
    if (!center)
    {
        return false;
    }
    float best = 1e10f;
    const TargetList& targets = group->GetTargetList();
    for (int i = 0; i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (!t || !t->idExact || t->destroyed || !t->IsKnown() || !center->IsEnemy(t->side) ||
            Glob.time - t->lastSeen > 120)
        {
            continue;
        }
        const float d2 = t->AimingPosition().DistanceXZ2(centre);
        if (d2 < best)
        {
            best = d2;
            enemy = t->AimingPosition();
        }
    }
    return best < 1e9f;
}
} // namespace

bool OrderRetreat(AIGroup* group, Team team)
{
    if (!group)
    {
        return false;
    }
    if (team == TeamMain)
    {
        bool any = false;
        for (Team t : FireTeams)
        {
            any = OrderRetreat(group, t) || any;
        }
        return any;
    }
    if (!IsFireTeam(team))
    {
        return false;
    }
    Vector3 centre;
    if (!ListCentre(group, TeamList(group, team), centre))
    {
        return false;
    }
    CancelPlans(group, team);
    Vector3 enemy;
    if (!NearestEnemy(group, centre, enemy))
    {
        // nobody known: back the way the team leader is not facing
        AIUnit* leader = TeamLeader(group, team);
        enemy = centre + leader->GetVehicle()->Direction() * RetreatDistance;
    }
    Vector3 away(centre.X() - enemy.X(), 0, centre.Z() - enemy.Z());
    if (away.SquareSize() < 1e-4f)
    {
        away = Vector3(0, 0, -1);
    }
    away.Normalize();
    Vector3 destination = centre + away * RetreatDistance;
    destination[1] = GLandscape->SurfaceYAboveWater(destination.X(), destination.Z());
    if (!StartTeamBound(group, team, destination, true, enemy))
    {
        return false;
    }
    Hint(RString(TeamName(team)) + ": smoke, falling back");
    LOG_INFO(AI, "Team retreat: {} falls back {:.0f} m from the enemy at [{:.0f}, {:.0f}]", TeamName(team),
             RetreatDistance, enemy.X(), enemy.Z());
    return true;
}

bool IsRetreating(Team team)
{
    if (team == TeamMain)
    {
        for (Team t : FireTeams)
        {
            if (IsRetreating(t))
            {
                return true;
            }
        }
        return false;
    }
    if (!IsFireTeam(team))
    {
        return false;
    }
    const TeamBoundState& bound = TeamBoundOf(team);
    return bound.active && bound.retreat;
}

bool IsBounding()
{
    return GBound.active;
}

void StopBounding()
{
    EndBound(PlayerGroup(), nullptr);
}

void StopPlans(Team team)
{
    if (AIGroup* group = PlayerGroup())
    {
        CancelPlans(group, team);
    }
}

Vector3 AimedPoint()
{
    return LookPoint();
}

void Update()
{
    Campaign::Update(); // the dynamic campaign's running mission
    CrewServed::Update(); // assistant gunners, setting up and packing up crew-served weapons
    FirstAid::Update();    // the men sent to casualties
    FieldRepair::Update(); // the engineers at work on vehicles
    UpdateStockSenses();   // the stock missions' senses and sight limit
    StockRequisition::Update(); // a stock campaign mission's requisition tally
    // (a stock mission: its squad play only if the player begins it in command;
    // looked at as it starts, the owner 12-04)
    const bool squadPlay = SquadPlayAllowed();
    AIGroup* group = PlayerGroup();
    if (!group)
    {
        GTeamsChecked = nullptr;
        GOrderTeam = TeamMain;
        GBound.active = false;
        GRoutes[0] = GRoutes[1] = GRoutes[2] = TeamRouteState();
        GTeamBounds[0] = GTeamBounds[1] = GTeamBounds[2] = TeamBoundState();
        return;
    }
    UpdateBound(group);
    UpdateTeamBounds(group);
    UpdateTeamUnits(group);
    UpdateRoutes(group);
    if (group != GTeamsChecked)
    {
        if (squadPlay)
        {
            AssignFireTeams(group);
        }
        GTeamsChecked = group;
        GOrderTeam = TeamMain;
        GSquadPicked = false;
        GSquadFormationSet = false;
        WeaponSelect::Begin(group); // the start of a mission: pick the squad's weapons
    }
    // leaving the map: no team selected any more (they were for its orders)
    const bool mapOpen = GWorld->HasMap();
    if (GMapWasOpen && !mapOpen && (GOrderTeam != TeamMain || GSquadPicked))
    {
        SelectOrderTeam(group, TeamMain);
    }
    GMapWasOpen = mapOpen;

    auto& input = InputSubsystem::Instance();
    if (input.GetActionToDo(UASquadNext))
    {
        SwitchToNext(+1);
    }
    if (input.GetActionToDo(UASquadPrev))
    {
        SwitchToNext(-1);
    }

    // Orders only from the squad leader (the player is made leader on every switch).
    const bool leader = group->Leader() && group->Leader()->GetPerson() == GWorld->PlayerOn();
    QuickCommand::Update(group, leader && squadPlay);
    if (!leader)
    {
        return;
    }
    for (Team team : FireTeams)
    {
        const UserAction key = team == Alpha ? UATeamAlpha : team == Bravo ? UATeamBravo : UATeamCharlie;
        if (input.GetActionToDo(key))
        {
            // the same key again goes back to the whole squad
            const Team selected = GOrderTeam == team ? TeamMain : team;
            // As in Ghost Recon, selecting another fire team takes the player
            // into its leader.
            if (selected != TeamMain)
            {
                Person* player = GWorld->PlayerOn();
                AIUnit* me = player ? player->Brain() : nullptr;
                if (me && GetTeam(me->ID() - 1) != team)
                {
                    if (AIUnit* lead = SquadPlayAllowed() ? TeamLeader(group, team) : nullptr)
                    {
                        SwitchPlayerTo(lead);
                    }
                }
            }
            const int n = SelectOrderTeam(group, selected);
            if (selected == TeamMain)
            {
                Hint("Orders: whole squad");
            }
            else
            {
                Hint(RString("Orders: ") + TeamName(team) + (n > 0 ? " team" : " team (nobody in it)"));
            }
        }
    }

    const char* who = OrderTeamName(GOrderTeam);
    if (input.GetActionToDo(UATeamHold))
    {
        CancelPlans(group, GOrderTeam);
        Hint(OrderHold(group, GOrderTeam) ? RString(who) + ": hold position" : RString(who) + ": nobody to order");
    }
    if (input.GetActionToDo(UATeamAdvance))
    {
        CancelPlans(group, GOrderTeam);
        Vector3 to = LookPoint();
        char text[96];
        Person* player = GWorld->PlayerOn();
        float dist = player ? to.Distance(player->Position()) : 0;
        if (GOrderTeam == TeamMain)
        {
            // the whole squad bounds there unless ordered to move fast
            bool bounding = false;
            const bool ok = AdvanceSquad(group, to, &bounding);
            snprintf(text, sizeof(text), bounding ? "Squad: bounding forward (%.0f m)" : "Squad: advance (%.0f m)", dist);
            Hint(ok ? RString(text) : RString(who) + ": nobody to order");
        }
        else
        {
            // the team bounds there unless ordered to move fast
            bool bounding = false;
            const bool ok = AdvanceTeam(group, GOrderTeam, to, &bounding);
            snprintf(text, sizeof(text), bounding ? "%s: bounding forward (%.0f m)" : "%s: advance (%.0f m)", who, dist);
            Hint(ok ? RString(text) : RString(who) + ": nobody to order");
        }
    }
    if (input.GetActionToDo(UATeamRegroup))
    {
        CancelPlans(group, GOrderTeam);
        Hint(OrderRegroup(group, GOrderTeam) ? RString(who) + ": regroup on me" : RString(who) + ": nobody to order");
    }
    if (input.GetActionToDo(UATeamBound))
    {
        // the selected team moves first (Alpha when the whole squad is selected)
        Vector3 to = LookPoint();
        char text[96];
        Person* player = GWorld->PlayerOn();
        float dist = player ? to.Distance(player->Position()) : 0;
        const Team first = GOrderTeam == Bravo ? Bravo : Alpha;
        if (GOrders[TeamIndex(Alpha)].pace == Pace::Fast || GOrders[TeamIndex(Bravo)].pace == Pace::Fast)
        {
            snprintf(text, sizeof(text), "Moving fast: advancing (%.0f m) without bounding", dist);
        }
        else
        {
            snprintf(text, sizeof(text), "Bounding (%.0f m): %s moving, %s covering", dist, TeamName(first),
                     TeamName(OtherTeam(first)));
        }
        Hint(OrderBound(group, first, to) ? RString(text) : RString("Bounding needs soldiers in both teams"));
    }
    if (input.GetActionToDo(UATeamRules))
    {
        Orders orders = GOrders[TeamIndex(GOrderTeam)];
        // Recon, Return Fire, Assault, Aggressive, and round again
        orders.rules = orders.rules == Rules::Recon        ? Rules::ReturnFire
                       : orders.rules == Rules::ReturnFire ? Rules::Assault
                       : orders.rules == Rules::Assault    ? Rules::Aggressive
                                                           : Rules::Recon;
        Hint(OrderAll(group, GOrderTeam, orders) ? RString(who) + ": rules of engagement " + RulesName(orders.rules)
                                                 : RString(who) + ": nobody to order");
    }
}
} // namespace Squad

float AISightRange()
{
    const float limit = Squad::StockSightLimit();
    return limit > 0 ? std::min(TACTICAL_VISIBILITY, limit) : TACTICAL_VISIBILITY;
}
} // namespace Poseidon
