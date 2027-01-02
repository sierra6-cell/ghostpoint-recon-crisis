#include <Poseidon/AI/FirstAid.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/AI/UnderFire.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/World.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

namespace Poseidon::FirstAid
{
namespace
{
constexpr float LookEvery = 2;       // s: the other teams look for a man down
constexpr float OrderEvery = 6;      // s: the way to him given again
constexpr float WorkMoveEvery = 3;   // s: the kneeling move given again (CrewServed's)
constexpr float AtHim = 3.0f;        // m: near enough to begin
constexpr float GiveUpAfter = 120;   // s on the way
constexpr float ContactWithin = 200; // m: a known enemy this near is a fight

struct Job
{
    OLink<Man> helper, casualty;
    bool asked = false;   // (the player's: told of in hints)
    bool working = false; // at him
    bool acting = false;  // a tool in use
    Casualty::Tool tool = Casualty::Tool::Dressing;
    Casualty::Place place;
    float doneAt = 0;
    float since = 0, nextOrder = 0, nextMove = 0;
    bool told = false; // (that he keeps, or that more can't be done)
};
std::vector<Job> s_jobs;
OLink<Man> s_players; // the player is at work on him
float s_nextLook = 0;
float s_last = 0;

float Now()
{
    return Glob.time.toFloat();
}

void Hint(const std::string& text)
{
    if (GWorld && GWorld->UI())
    {
        GWorld->UI()->ShowHint(RString(text.c_str()));
    }
}

void Script(Man* man, const std::string& script)
{
    if (GameState* state = GWorld ? GWorld->GetGameState() : nullptr)
    {
        state->VarSet("gpaidman", GameValueExt(static_cast<Object*>(man)));
        state->Execute(script.c_str());
    }
}

bool Fit(const Man* man)
{
    const AIUnit* unit = man ? man->Brain() : nullptr;
    return unit && unit->GetLifeState() == AIUnit::LSAlive && !man->IsDammageDestroyed();
}

AIGroup* PlayerGroup()
{
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* unit = player ? player->Brain() : nullptr;
    return unit ? unit->GetGroup() : nullptr;
}

bool Heavy(const Man* man)
{
    for (int i = 0; i < man->NWeaponSystems(); i++)
    {
        const WeaponType* weapon = man->GetWeaponSystem(i);
        if (weapon && (weapon->_weaponType & MaskSlotSecondary) != 0)
        {
            return true;
        }
    }
    return false;
}

bool InContact(AIGroup* group, Vector3Par at)
{
    AICenter* center = group->GetCenter();
    const TargetList& targets = group->GetTargetList();
    for (int i = 0; center && i < targets.Size(); i++)
    {
        const Target* t = targets[i];
        if (t && t->idExact && !t->destroyed && !t->vanished && t->IsKnown() && center->IsEnemy(t->side) &&
            Glob.time - t->lastSeen < 30 && t->position.Distance2(at) < Square(ContactWithin))
        {
            return true;
        }
    }
    return false;
}

Job* JobOf(const Man* casualty)
{
    for (Job& job : s_jobs)
    {
        if (job.casualty == casualty)
        {
            return &job;
        }
    }
    return nullptr;
}

bool Send(AIGroup* group, Man* casualty, bool asked)
{
    std::vector<Man*> men;
    std::vector<Casualty::Helper> helpers;
    for (int id = 1; group && id <= MAX_UNITS_PER_GROUP; id++)
    {
        AIUnit* unit = group->UnitWithID(id);
        Man* man = unit ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
        if (!Fit(man) || unit->IsAnyPlayer() || man == casualty)
        {
            continue;
        }
        Casualty::Helper h;
        h.distance = man->Position().Distance(casualty->Position());
        h.medic = man->IsMedic();
        h.heavy = Heavy(man);
        h.leader = group->Leader() == unit;
        h.suppressed = UnderFire::SuppressionOf(man);
        h.busy = !unit->IsFreeSoldier() ||
                 std::any_of(s_jobs.begin(), s_jobs.end(), [&](const Job& job) { return job.helper == man; });
        men.push_back(man);
        helpers.push_back(h);
    }
    const int pick = Casualty::PickHelper(helpers, InContact(group, casualty->Position()), asked);
    if (pick < 0)
    {
        return false;
    }
    Job job;
    job.helper = men[pick];
    job.casualty = casualty;
    job.asked = asked;
    job.since = Now();
    s_jobs.push_back(job);
    LOG_INFO(AI, "First aid: {} goes to {} ({:.0f} m{})", (const char*)men[pick]->GetDebugName(),
             (const char*)casualty->GetDebugName(), helpers[pick].distance, asked ? ", called" : "");
    return true;
}

// Every casualty of ours, with his group.
template <class Do>
void EachCasualty(Do what)
{
    AIGroup* mine = PlayerGroup();
    AICenter* ours = mine ? mine->GetCenter() : nullptr;
    for (TargetSide side : {TEast, TWest, TGuerrila})
    {
        AICenter* center = GWorld ? GWorld->GetCenter(side) : nullptr;
        if (!center || !ours || !ours->IsFriendly(side))
        {
            continue;
        }
        for (int g = 0; g < center->NGroups(); g++)
        {
            AIGroup* group = center->GetGroup(g);
            for (int id = 1; group && id <= MAX_UNITS_PER_GROUP; id++)
            {
                AIUnit* unit = group->UnitWithID(id);
                Man* man = unit ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
                if (man && man->IsCasualty())
                {
                    what(man, group);
                }
            }
        }
    }
}

// Whether anything is left to do for him by a man with this kit (or it will
// be soon: air gathering in a sealed chest).
bool NeedsAid(Man* casualty, Man* helper)
{
    Casualty::Tool tool;
    Casualty::Place place;
    const Casualty::Kit mine = helper ? helper->GetAidKit() : Casualty::SoldierKit();
    return Casualty::NextStep(casualty->GetCasualty(), casualty->GetAidKit(), mine, tool, place);
}

void Release(Job& job)
{
    Man* helper = job.helper;
    if (Fit(helper))
    {
        if (job.working)
        {
            Script(helper, "gpaidman playMove \"MedicToCombat\"");
        }
        Script(helper, "gpaidman doFollow (leader gpaidman)");
    }
}

// One man's job goes on; false: it is over.
bool Step(Job& job)
{
    Man* helper = job.helper;
    Man* man = job.casualty;
    const float now = Now();
    if (!man || !man->IsCasualty())
    {
        if (job.asked && man)
        {
            Hint(NameOf(man) + " is dead.");
        }
        return false;
    }
    if (!Fit(helper) || helper->Brain()->IsAnyPlayer() || man == s_players)
    {
        return false; // (shot, taken over by the player, or the player does it himself)
    }
    const float away = helper->Position().Distance(man->Position());
    if (!job.working)
    {
        if (away > AtHim)
        {
            if (now - job.since > GiveUpAfter)
            {
                if (job.asked)
                {
                    Hint(NameOf(helper) + " can't reach " + NameOf(man) + ".");
                }
                return false;
            }
            if (now >= job.nextOrder)
            {
                char at[96];
                std::snprintf(at, sizeof at, "gpaidman doMove [%.1f,%.1f,0]", man->Position().X(), man->Position().Z());
                Script(helper, at);
                job.nextOrder = now + OrderEvery;
            }
            return true;
        }
        job.working = true;
        Script(helper, "doStop gpaidman; gpaidman playMove \"CombatToMedic\"");
        job.nextMove = now + WorkMoveEvery;
    }
    if (away > AtHim * 2)
    {
        job.working = job.acting = false; // (driven off him: back again)
        job.since = now;
        return true;
    }
    if (now >= job.nextMove)
    {
        Script(helper, "gpaidman playMove \"Medic\"");
        job.nextMove = now + WorkMoveEvery;
    }
    Casualty::State& state = man->GetCasualty();
    if (job.acting)
    {
        if (now < job.doneAt)
        {
            return true;
        }
        job.acting = false;
        Casualty::Spend(man->GetAidKit(), helper->GetAidKit(), job.tool);
        const Casualty::Result done = Casualty::Use(state, job.tool, job.place);
        LOG_INFO(AI, "First aid: {} at {}: {} ({:.0f} left)", Casualty::ToolName(job.tool), Casualty::PlaceName(job.place),
                 done.text, state.condition);
    }
    if (Casualty::NextStep(state, man->GetAidKit(), helper->GetAidKit(), job.tool, job.place))
    {
        // (a rifleman is slower at it than the medic, and under fire so is anyone)
        Casualty::State trial = state;
        const float takes = Casualty::Use(trial, job.tool, job.place).seconds;
        job.acting = true;
        job.doneAt = now + takes * (helper->IsMedic() ? 1.0f : 1.5f) * (1 + UnderFire::SuppressionOf(helper));
        return true;
    }
    const bool stable = Casualty::IsStable(state);
    if (!job.told)
    {
        job.told = true;
        if (job.asked)
        {
            char text[160];
            std::snprintf(text, sizeof text, stable ? "%s is stable." : "%s has been treated, but needs a surgeon: %s.",
                          NameOf(man).c_str(), Casualty::PrecedenceText(Casualty::PrecedenceOf(state)));
            Hint(text);
        }
    }
    // he stays by a sealed chest, to let the air out again
    return std::any_of(state.injuries.begin(), state.injuries.end(), [](const Casualty::Injury& i) { return i.sealed && !i.tube; });
}
} // namespace

std::string NameOf(const Man* man)
{
    const AIUnit* unit = man ? man->Brain() : nullptr;
    if (!unit)
    {
        return "He";
    }
    const std::string name = static_cast<const char*>(unit->GetPerson()->GetInfo()._name);
    return unit->GetGroup() == PlayerGroup() ? std::to_string(unit->ID()) + (name.empty() ? "" : ", " + name) : name;
}

bool IsHelped(const Man* casualty)
{
    return casualty && (s_players == casualty || JobOf(casualty) != nullptr);
}

void PlayerTreats(Man* casualty, bool on)
{
    s_players = on ? casualty : nullptr;
}

Man* NearestCasualty(Vector3Par at, float reach)
{
    Man* nearest = nullptr;
    float best = Square(reach);
    EachCasualty(
        [&](Man* man, AIGroup*)
        {
            const float d = man->Position().Distance2(at);
            if (d < best && !IsHelped(man))
            {
                best = d;
                nearest = man;
            }
        });
    return nearest;
}

bool CallForAid(Man* casualty)
{
    if (!casualty || !casualty->IsCasualty())
    {
        return false;
    }
    if (IsHelped(casualty))
    {
        Hint("Someone is with him already.");
        return false;
    }
    if (!Send(PlayerGroup(), casualty, true))
    {
        Hint("Nobody near enough can go to him.");
        return false;
    }
    Hint(NameOf(s_jobs.back().helper) + (s_jobs.back().helper->IsMedic() ? " (medic)" : "") + " is on his way.");
    return true;
}

void Update()
{
    const float now = Now();
    if (now < s_last)
    {
        s_jobs.clear(); // (a mission begun, a save loaded)
        s_nextLook = 0;
        s_players = nullptr;
    }
    s_last = now;
    for (size_t i = 0; i < s_jobs.size();)
    {
        if (Step(s_jobs[i]))
        {
            i++;
            continue;
        }
        Release(s_jobs[i]);
        s_jobs.erase(s_jobs.begin() + i);
    }
    if (now < s_nextLook)
    {
        return;
    }
    s_nextLook = now + LookEvery;
    // the other teams see to their own; the player's squad waits for his word
    EachCasualty(
        [&](Man* man, AIGroup* group)
        {
            if (!group->IsAnyPlayerGroup() && !IsHelped(man) && NeedsAid(man, nullptr))
            {
                Send(group, man, false);
            }
        });
}
} // namespace Poseidon::FirstAid
