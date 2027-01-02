// The men brought back wounded (the medic system, docs/MEDIC-PLAN.md): their
// time in hospital, and back from it. What a wound takes is Casualty::Hospital's.
#include <Poseidon/Game/Campaign/CampaignModel.hpp>

#include <algorithm>

namespace Poseidon::Campaign
{
namespace
{
constexpr int64_t Day = 24 * 60;

int ManpowerOf(const MissionOffer& offer, MissionResult::WoundedOf of)
{
    return of != MissionResult::WoundedOf::Team ? OtherSquadLossCost(offer.lossCost) : offer.special ? 0 : offer.lossCost;
}

std::string Men(int n)
{
    return std::to_string(n) + (n == 1 ? " man" : " men");
}
} // namespace

const Patient* InHospital(const CampaignState& state, int soldier)
{
    for (const Patient& p : state.hospital)
    {
        if (soldier >= 0 && p.soldier == soldier)
        {
            return &p;
        }
    }
    return nullptr;
}

std::string HospitalText(const CampaignState& state, const Patient& patient)
{
    const int64_t days = (std::max<int64_t>(0, patient.back - state.minutes) + Day - 1) / Day;
    return days <= 1 ? "back tomorrow" : "back in " + std::to_string(days) + " days";
}

int WoundedManpower(const MissionOffer& offer, const MissionResult& result)
{
    int cost = 0;
    for (const MissionResult::WoundedMan& w : result.wounded)
    {
        cost += ManpowerOf(offer, w.of);
    }
    return cost;
}

void ReplaceLeader(CampaignState& state, std::vector<std::string>& lines)
{
    if (state.roster.empty() ||
        std::any_of(state.roster.begin(), state.roster.end(), [](const RosterEntry& r) { return r.leader; }))
    {
        return; // (nobody at all: EnsureRoster makes a new team)
    }
    RosterEntry* next = nullptr;
    for (RosterEntry& r : state.roster)
    {
        if (r.team > 0 && (!next || (r.team == 1 && next->team != 1)))
        {
            next = &r;
        }
    }
    for (RosterEntry& r : state.roster)
    {
        next = !next && !InHospital(state, r.id) ? &r : next;
    }
    if (!next)
    {
        // (all of them in hospital: a man sent up)
        RosterEntry r;
        r.id = SoldierId(state);
        r.kit = "Rifleman";
        r.name = SoldierName(state);
        state.roster.push_back(r);
        next = &state.roster.back();
    }
    next->team = std::max(1, next->team);
    next->leader = true;
    lines.push_back(next->name + " leads the team now.");
}

void TakeWounded(CampaignState& state, const MissionOffer& offer, const MissionResult& result, std::vector<std::string>& lines)
{
    int others = 0, othersHome = 0;
    for (const MissionResult::WoundedMan& w : result.wounded)
    {
        const int64_t back = state.minutes + std::max(0, result.minutes) + std::max(1, w.days) * Day;
        auto man = std::find_if(state.roster.begin(), state.roster.end(),
                                [&](const RosterEntry& r) { return w.soldier >= 0 && r.id == w.soldier; });
        const bool named = man != state.roster.end();
        if (offer.special && w.of == MissionResult::WoundedOf::Team)
        {
            if (named)
            {
                lines.push_back("Wounded: " + man->name + (w.returns ? "." : ", sent home."));
                if (!w.returns)
                {
                    state.roster.erase(man);
                }
            }
            continue; // (their team sits it out as a whole: SpecialBack)
        }
        if (w.returns)
        {
            state.hospital.push_back({back, ManpowerOf(offer, w.of), named ? w.soldier : -1});
        }
        if (!named)
        {
            others++;
            othersHome += w.returns ? 0 : 1;
            continue;
        }
        lines.push_back("Wounded: " + man->name +
                        (w.returns ? ", " + HospitalText(state, state.hospital.back()) + "." : ". He will live, but he is going home."));
        man->leader = false;
        man->team = 0;
        if (!w.returns)
        {
            state.roster.erase(man);
        }
    }
    if (others > 0)
    {
        lines.push_back(Men(others) + " of the other teams wounded" +
                        (othersHome == 0 ? std::string(".") : ", " + std::to_string(othersHome) + " of them sent home."));
    }
    if (!result.wounded.empty() && !offer.special)
    {
        ReplaceLeader(state, lines);
    }
}

void ReturnWounded(CampaignState& state, std::vector<std::string>& lines)
{
    int others = 0, manpower = 0;
    std::string names;
    for (const Patient& p : state.hospital)
    {
        if (p.back > state.minutes)
        {
            continue;
        }
        manpower += p.manpower;
        // (the roster holds a special team's men while they are out)
        bool known = false;
        for (const std::vector<RosterEntry>* men : {&state.roster, &state.between.regulars})
        {
            for (const RosterEntry& r : *men)
            {
                if (p.soldier >= 0 && r.id == p.soldier && !known)
                {
                    known = true;
                    names += (names.empty() ? "" : ", ") + r.name;
                }
            }
        }
        others += known ? 0 : 1;
    }
    state.hospital.erase(std::remove_if(state.hospital.begin(), state.hospital.end(),
                                        [&](const Patient& p) { return p.back <= state.minutes; }),
                         state.hospital.end());
    if (names.empty() && others == 0)
    {
        return;
    }
    state.manpower += manpower;
    lines.push_back("Back from hospital: " + names + (names.empty() || others == 0 ? "" : " and ") +
                    (others > 0 ? Men(others) + " of the other teams" : std::string()) + " (+" + std::to_string(manpower) +
                    " manpower).");
}
} // namespace Poseidon::Campaign
