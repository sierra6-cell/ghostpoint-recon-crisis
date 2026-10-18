#include <Poseidon/AI/SquadControl.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>

#include <cstdio>

#include <cstring>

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

const char* TeamName(Team team)
{
    return team == Alpha ? "Alpha" : team == Bravo ? "Bravo" : "";
}

// The last group fire teams were looked at for, so a group is split once (and
// a split the player changes in the command menu is kept).
const AIGroup* GTeamsChecked = nullptr;
} // namespace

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

    // The player keeps command of the squad from whichever soldier he is in.
    if (group->Leader() == current)
    {
        group->SelectLeader(target);
    }
    // The soldier left behind goes back to the AI, waiting for orders.
    if (IsAlive(current))
    {
        current->SetState(AIUnit::Wait);
    }

    Person* person = target->GetPerson();
    GWorld->SwitchCameraTo(target->GetVehicle(), GWorld->GetCameraTypeWanted());
    GWorld->SetPlayerManual(true);
    GWorld->SwitchPlayerTo(person);
    GWorld->SetRealPlayer(person);
    if (GWorld->UI())
    {
        GWorld->UI()->ResetVehicle(target->GetVehicle());
        RString hint = RString("Now controlling: ") + person->GetInfo()._name;
        const char* team = TeamName(GetTeam(target->ID() - 1));
        if (*team)
        {
            hint = hint + " (" + team + ")";
        }
        GWorld->UI()->ShowHint(hint);
    }
    ClearSelectedUnits();
    return true;
}

bool SwitchToNext(int direction)
{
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
    // only Ghost Recon squads, and only when nothing is assigned yet
    AIUnit* leader = group->Leader();
    EntityAI* vehicle = leader ? leader->GetVehicle() : nullptr;
    if (!vehicle || std::strncmp(vehicle->GetType()->GetName(), "GR_", 3) != 0)
    {
        return;
    }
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
    const int alpha = (count + 1) / 2;
    for (int n = 0; n < count; n++)
    {
        SetTeam(slots[n], n < alpha ? Alpha : Bravo);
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

// Rules of engagement per team (Alpha, Bravo, whole squad), cycled by the key.
Rules GRules[3] = {Rules::Assault, Rules::Assault, Rules::Assault};

int RulesIndex(Team team)
{
    return team == Alpha ? 0 : team == Bravo ? 1 : 2;
}

const char* OrderTeamName(Team team)
{
    return team == TeamMain ? "Squad" : TeamName(team);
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

const char* RulesName(Rules rules)
{
    switch (rules)
    {
        case Rules::Recon:
            return "Recon";
        case Rules::Suppress:
            return "Suppress";
        default:
            return "Assault";
    }
}

bool OrderHold(AIGroup* group, Team team)
{
    PackedBoolArray list = TeamList(group, team);
    if (Empty(list))
    {
        return false;
    }
    Command cmd;
    cmd._message = Command::Stop;
    cmd._context = Command::CtxUI;
    group->SendCommand(cmd, list);
    return true;
}

bool OrderAdvance(AIGroup* group, Team team, Vector3Par destination)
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
    group->SendCommand(cmd, list);
    return true;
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
    switch (rules)
    {
        case Rules::Recon:
            // sneak, fire only when fired upon
            group->SendBehaviour(CMStealth, list);
            group->SendSemaphore(AI::SemaphoreGreen, list);
            break;
        case Rules::Assault:
            // move with purpose, engage what they see
            group->SendBehaviour(CMAware, list);
            group->SendSemaphore(AI::SemaphoreYellow, list);
            break;
        case Rules::Suppress:
            // take cover, fire at will, spread out
            group->SendBehaviour(CMCombat, list);
            group->SendSemaphore(AI::SemaphoreRed, list);
            break;
    }
    return true;
}

void Update()
{
    AIGroup* group = PlayerGroup();
    if (!group)
    {
        GTeamsChecked = nullptr;
        GOrderTeam = TeamMain;
        return;
    }
    if (group != GTeamsChecked)
    {
        AssignFireTeams(group);
        GTeamsChecked = group;
        GOrderTeam = TeamMain;
    }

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
    if (!leader)
    {
        return;
    }
    for (Team team : {Alpha, Bravo})
    {
        if (input.GetActionToDo(team == Alpha ? UATeamAlpha : UATeamBravo))
        {
            // the same key again goes back to the whole squad
            GOrderTeam = GOrderTeam == team ? TeamMain : team;
            if (GOrderTeam == TeamMain)
            {
                ClearSelectedUnits();
                Hint("Orders: whole squad");
            }
            else
            {
                int n = SelectTeam(group, team);
                Hint(RString("Orders: ") + TeamName(team) + (n > 0 ? " team" : " team (nobody left)"));
            }
        }
    }

    const char* who = OrderTeamName(GOrderTeam);
    if (input.GetActionToDo(UATeamHold))
    {
        Hint(OrderHold(group, GOrderTeam) ? RString(who) + ": hold position" : RString(who) + ": nobody to order");
    }
    if (input.GetActionToDo(UATeamAdvance))
    {
        Vector3 to = LookPoint();
        char text[96];
        Person* player = GWorld->PlayerOn();
        float dist = player ? to.Distance(player->Position()) : 0;
        snprintf(text, sizeof(text), "%s: advance (%.0f m)", who, dist);
        Hint(OrderAdvance(group, GOrderTeam, to) ? RString(text) : RString(who) + ": nobody to order");
    }
    if (input.GetActionToDo(UATeamRegroup))
    {
        Hint(OrderRegroup(group, GOrderTeam) ? RString(who) + ": regroup on me" : RString(who) + ": nobody to order");
    }
    if (input.GetActionToDo(UATeamRules))
    {
        Rules& rules = GRules[RulesIndex(GOrderTeam)];
        rules = static_cast<Rules>((static_cast<int>(rules) + 1) % 3);
        if (GOrderTeam == TeamMain)
        {
            GRules[0] = GRules[1] = rules; // the whole squad covers both teams
        }
        Hint(OrderRules(group, GOrderTeam, rules) ? RString(who) + ": rules of engagement " + RulesName(rules)
                                                  : RString(who) + ": nobody to order");
    }
}
} // namespace Squad
} // namespace Poseidon
