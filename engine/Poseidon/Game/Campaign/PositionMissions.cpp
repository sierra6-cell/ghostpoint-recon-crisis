#include <Poseidon/Game/Campaign/PositionMissions.hpp>

#include <Poseidon/Game/Campaign/PositionEffects.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Campaign
{
namespace
{
Pos Toward(Pos from, Pos to, float metres)
{
    const float d = std::max(1.0f, Distance(from, to));
    return {from.x + (to.x - from.x) * metres / d, from.z + (to.z - from.z) * metres / d};
}

const Site* Ours(const CampaignState& state, Pos at)
{
    const Site* best = nullptr;
    for (const Site& s : state.sites)
    {
        if (s.owner == Side::West && (!best || Distance(s.pos, at) < Distance(best->pos, at)))
        {
            best = &s;
        }
    }
    return best;
}

// 0 to 1, the same for a position all turn.
float Chance(const CampaignState& state, int id, uint32_t salt)
{
    uint32_t h = state.seed ^ uint32_t(id + 3) * 2654435761u ^ uint32_t(state.turn + 11) * 40503u ^ salt * 2246822519u;
    h ^= h >> 15;
    h *= 2246822519u;
    h ^= h >> 13;
    h *= 3266489917u;
    h ^= h >> 16;
    return float(h & 0xffffff) / float(0x1000000);
}

MissionOffer Mission(MissionType type, const FieldPosition& p, Pos objective, Pos insertion, float margin)
{
    MissionOffer o;
    o.type = type;
    o.positionId = p.id;
    o.objective = objective;
    o.insertion = insertion;
    o.centre = {(objective.x + insertion.x) / 2, (objective.z + insertion.z) / 2};
    o.boundary = Distance(objective, insertion) / 2 + margin;
    return o;
}

// How much losing it hurts him.
int Worth(PositionKind k)
{
    switch (k)
    {
        case PositionKind::CommandPost: return 4;
        case PositionKind::Artillery:
        case PositionKind::VehiclePool:
        case PositionKind::MainCamp: return 3;
        case PositionKind::HillOutpost:
        case PositionKind::WoodedHill:
        case PositionKind::MortarPit:
        case PositionKind::SupplyPoint:
        case PositionKind::AirDefence: return 2;
        default: return 1;
    }
}

bool Hill(PositionKind k)
{
    return k == PositionKind::HillOutpost || k == PositionKind::WoodedHill;
}

void Support(const CampaignState& state, MissionOffer& o, int enemy)
{
    o.supportWanted = SupportFor(enemy);
    o.friendlySupport = std::min(o.supportWanted, std::max(0, state.manpower) / SupportTeamCost * FireTeam);
}

std::string SupportLine(const MissionOffer& o, const char* does)
{
    if (!o.friendlySupport)
    {
        return {};
    }
    std::string text = SupportText(o.friendlySupport);
    text[0] = char(std::toupper(text[0]));
    return " " + text + " " + does + " with you (" + std::to_string(o.friendlySupport / FireTeam * SupportTeamCost) +
           " manpower).";
}
} // namespace

std::string PositionPlace(const FieldPosition& p)
{
    return std::string(p.side == Side::West ? "our " : "the enemy ") + PositionName(p.kind) + " at grid " + GridText(p.pos);
}

bool PositionBroken(int men, int left)
{
    return left <= men / 4;
}

std::vector<MissionOffer> PositionOffers(const CampaignState& state)
{
    std::vector<MissionOffer> offers;
    if (!state.landed)
    {
        return offers;
    }
    // his coming for one of ours
    for (const Unit& u : state.units)
    {
        const int id = u.strength > 0 ? TargetPosition(u) : -1;
        const auto p = std::find_if(state.positions.begin(), state.positions.end(),
                                    [&](const FieldPosition& f) { return f.id == id && f.side == Side::West; });
        if (id < 0 || p == state.positions.end())
        {
            continue;
        }
        MissionOffer o = Mission(MissionType::Defend, *p, p->pos, Toward(p->pos, u.pos, -150), 700);
        o.place = PositionPlace(*p);
        o.targetUnitId = u.id;
        const Intel* known = state.FindIntel(u.id);
        const int low = known ? known->low : u.strength, high = known ? known->high : u.strength;
        Support(state, o, high - p->strength / 2);
        o.title = "Defend " + o.place;
        o.brief = "The enemy knows where it is and is coming for it: intel puts " + std::to_string(low) + " to " +
                  std::to_string(high) + " men against the " + std::to_string(p->strength) +
                  " there. Hold it. If you go elsewhere, they hold it alone." + SupportLine(o, "holds") +
                  " Held, it moves before he tries again" + (Hill(p->kind) ? " if another hill near will do" : "") + ".";
        offers.push_back(o);
    }
    // those of his we know of: raid them, what hurts him most first
    std::vector<const FieldPosition*> known, unknown;
    for (const FieldPosition& p : state.positions)
    {
        const Site* from = Ours(state, p.pos);
        if (p.side != Side::East || p.leaving || !from || Distance(from->pos, p.pos) > PositionMissionReach)
        {
            continue;
        }
        if (p.known)
        {
            known.push_back(&p);
        }
        else if (Chance(state, p.id, 1) < PositionSuspected)
        {
            unknown.push_back(&p);
        }
    }
    auto near = [&](const FieldPosition* p) { return Distance(Ours(state, p->pos)->pos, p->pos); };
    std::sort(known.begin(), known.end(), [&](const FieldPosition* a, const FieldPosition* b)
              { return Worth(a->kind) != Worth(b->kind) ? Worth(a->kind) > Worth(b->kind) : near(a) < near(b); });
    for (size_t i = 0; i < known.size() && int(i) < PositionRaids; i++)
    {
        const FieldPosition& p = *known[i];
        const Site* from = Ours(state, p.pos);
        MissionOffer o = Mission(MissionType::Raid, p, p.pos,
                                 Toward(p.pos, from->pos, std::min(800.0f, near(&p) * 0.8f)), 1100);
        o.place = PositionPlace(p);
        const int low = std::max(1, p.strength - 3), high = p.strength + 3;
        Support(state, o, high);
        o.title = "Raid " + o.place;
        o.brief = "We know where it is: " + std::to_string(low) + " to " + std::to_string(high) +
                  " men, sandbags and machine guns. Break it up" +
                  (Hill(p.kind) ? " and take the hill: it is ours then." : ", then get back to the insertion point.") +
                  SupportLine(o, "attacks") + " If some of them hold, they move, and we have to find them again.";
        offers.push_back(o);
    }
    // one we only suspect: about where
    std::sort(unknown.begin(), unknown.end(), [&](const FieldPosition* a, const FieldPosition* b) { return near(a) < near(b); });
    if (!unknown.empty())
    {
        const FieldPosition& p = *unknown.front();
        const float a = 6.2831853f * Chance(state, p.id, 2), r = PositionRough * std::sqrt(Chance(state, p.id, 3));
        const Pos about{p.pos.x + r * std::cos(a), p.pos.z + r * std::sin(a)};
        const Site* from = Ours(state, about);
        MissionOffer o = Mission(MissionType::Recon, p, about,
                                 Toward(about, from->pos, std::min(900.0f, Distance(from->pos, about) * 0.8f)), 1100);
        o.place = "a suspected enemy position near grid " + GridText(about);
        o.title = "Recon: suspected enemy position near grid " + GridText(about);
        o.brief = "There are signs of an enemy position somewhere within " + std::to_string(int(PositionRough)) +
                  " m of there: tracks, radio, smoke. Find it, see what it is and what holds it, stay unseen, and come "
                  "back to the insertion point. Once we know where it is, we can shell it or raid it.";
        offers.push_back(o);
    }
    return offers;
}

std::vector<std::string> PositionMission(CampaignState& state, const MissionOffer& offer, const MissionResult& result)
{
    std::vector<std::string> lines;
    auto add = [&](const std::vector<std::string>& more) { lines.insert(lines.end(), more.begin(), more.end()); };
    const bool done = result.objectiveDone;
    if (offer.type == MissionType::Defend)
    {
        // what is left of them goes home
        for (Unit& u : state.units)
        {
            if (u.id != offer.targetUnitId || u.strength <= 0)
            {
                continue;
            }
            Unit* refuge = nullptr;
            for (Unit& g : state.units)
            {
                if (g.side == Side::East && g.siteId >= 0 && g.strength > 0 &&
                    (!refuge || Distance(g.pos, u.pos) < Distance(refuge->pos, u.pos)))
                {
                    refuge = &g;
                }
            }
            if (refuge)
            {
                refuge->strength += u.strength;
            }
            u.strength = 0;
        }
    }
    FieldPosition* p = FindFieldPosition(state, offer.positionId);
    if (!p)
    {
        return lines;
    }
    const std::string place = PositionPlace(*p);
    const std::string at = std::string(PositionName(p->kind)) + " at grid " + GridText(p->pos);
    const int lost = std::max(0, result.positionLost);
    switch (offer.type)
    {
        case MissionType::Recon:
            if (done)
            {
                p->known = true;
                lines.push_back("Found: " + place + ", about " + std::to_string(p->strength) +
                                " men. We can shell it or raid it.");
            }
            else
            {
                lines.push_back("The recon of " + offer.place + " failed.");
            }
            break;
        case MissionType::Raid:
            if (done)
            {
                const bool hill = Hill(p->kind);
                lines.push_back(hill ? "His " + at + " is taken: it is ours now."
                                     : "His " + at + " is destroyed: he needs turns to set up another.");
                add(PositionLost(state, offer.positionId, Side::West));
            }
            else
            {
                const int before = p->strength;
                add(PositionFought(state, offer.positionId, lost, Side::West));
                const FieldPosition* now = FindFieldPosition(state, offer.positionId);
                lines.push_back("The raid on " + place + " failed" +
                                (!now || now->side != Side::East ? ", but too few are left there to go on."
                                 : now->strength < before        ? ": it held, and moves now."
                                                                 : "."));
            }
            break;
        case MissionType::Defend:
            if (done)
            {
                PositionHeld(state, offer.positionId, p->strength - lost);
                lines.push_back("Our " + at + " held: the attack is broken.");
            }
            else
            {
                lines.push_back("Our " + at + " is lost.");
                add(PositionLost(state, offer.positionId, Side::East));
            }
            break;
        default:
            break;
    }
    return lines;
}

} // namespace Poseidon::Campaign
