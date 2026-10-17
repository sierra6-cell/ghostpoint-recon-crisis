#include <Poseidon/AI/SquadControl.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/World.hpp>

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

void Update()
{
    AIGroup* group = PlayerGroup();
    if (!group)
    {
        GTeamsChecked = nullptr;
        return;
    }
    if (group != GTeamsChecked)
    {
        AssignFireTeams(group);
        GTeamsChecked = group;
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
    for (Team team : {Alpha, Bravo})
    {
        if (input.GetActionToDo(team == Alpha ? UATeamAlpha : UATeamBravo) && group->Leader() &&
            group->Leader()->GetPerson() == GWorld->PlayerOn())
        {
            int n = SelectTeam(group, team);
            if (GWorld->UI())
            {
                GWorld->UI()->ShowHint(RString(TeamName(team)) + (n > 0 ? " team selected" : " team: nobody left"));
            }
        }
    }
}
} // namespace Squad
} // namespace Poseidon
