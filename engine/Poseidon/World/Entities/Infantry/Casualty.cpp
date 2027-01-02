#include <Poseidon/World/Entities/Infantry/Casualty.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>
#include <utility>

namespace Poseidon::Casualty
{
namespace
{
constexpr float StableMinutes = 60; // longer than this to live: he will keep
constexpr float TensionMinutes = 5; // what a chest full of air leaves him
constexpr float PressureTime = 4;   // minutes until a sealed chest is full

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

// The injury at `place` of a kind `tool` might be for (the worst one there).
template <class Want>
Injury* Find(State& state, Place place, Want want)
{
    Injury* best = nullptr;
    for (Injury& injury : state.injuries)
    {
        if (injury.place == place && want(injury) && (!best || LossOf(injury) > LossOf(*best)))
        {
            best = &injury;
        }
    }
    return best;
}

bool IsChest(const Injury& injury)
{
    return injury.kind == Kind::Lung;
}
bool Breathing(const State& state)
{
    return std::any_of(state.injuries.begin(), state.injuries.end(),
                       [](const Injury& i) { return i.kind == Kind::Lung || i.kind == Kind::Airway; });
}
bool BloodLoss(const State& state)
{
    return std::any_of(state.injuries.begin(), state.injuries.end(), [](const Injury& i) { return i.kind != Kind::Airway; });
}
} // namespace

bool IsArm(Region region)
{
    return region == Region::UpperArm || region == Region::Forearm || region == Region::Hand;
}

bool IsLimb(Region region)
{
    return IsArm(region) || region == Region::Thigh || region == Region::Calf || region == Region::Foot;
}

bool RegionOfBone(const char* bone, Place& place)
{
    struct Entry
    {
        const char* name;
        Region region;
        Side side;
    };
    static const Entry table[] = {
        {"bricho", Region::Abdomen, Side::Middle},    {"spinelow", Region::Abdomen, Side::Middle},
        {"spineroot01", Region::Abdomen, Side::Middle}, {"pelvis", Region::Groin, Side::Middle},
        {"lzadek", Region::Groin, Side::Left},        {"pzadek", Region::Groin, Side::Right},
        {"zebra", Region::Chest, Side::Middle},       {"spinemid", Region::Chest, Side::Middle},
        {"spine1", Region::Chest, Side::Middle},      {"hrudnik", Region::Chest, Side::Middle},
        {"spinetop", Region::Chest, Side::Middle},    {"spine2", Region::Chest, Side::Middle},
        {"chest", Region::Chest, Side::Middle},       {"krk", Region::Neck, Side::Middle},
        {"neck", Region::Neck, Side::Middle},         {"neck2", Region::Neck, Side::Middle},
        {"hlava", Region::Head, Side::Middle},        {"head", Region::Head, Side::Middle},
        {"lrameno", Region::Shoulder, Side::Left},    {"prameno", Region::Shoulder, Side::Right},
        {"lbiceps", Region::UpperArm, Side::Left},    {"pbiceps", Region::UpperArm, Side::Right},
        {"lbicep", Region::UpperArm, Side::Left},     {"rbicep", Region::UpperArm, Side::Right},
        {"lupperarm", Region::UpperArm, Side::Left},  {"rupperarm", Region::UpperArm, Side::Right},
        {"lloket", Region::Forearm, Side::Left},      {"ploket", Region::Forearm, Side::Right},
        {"lforearm", Region::Forearm, Side::Left},    {"rforearm", Region::Forearm, Side::Right},
        {"lruka", Region::Hand, Side::Left},          {"pruka", Region::Hand, Side::Right},
        {"lhand", Region::Hand, Side::Left},          {"rhand", Region::Hand, Side::Right},
        {"lstehno", Region::Thigh, Side::Left},       {"pstehno", Region::Thigh, Side::Right},
        {"lthigh", Region::Thigh, Side::Left},        {"rthigh", Region::Thigh, Side::Right},
        {"lholen", Region::Calf, Side::Left},         {"pholen", Region::Calf, Side::Right},
        {"lcalf", Region::Calf, Side::Left},          {"rcalf", Region::Calf, Side::Right},
        {"lchodidlo", Region::Foot, Side::Left},      {"pchodidlo", Region::Foot, Side::Right},
        {"lfoot", Region::Foot, Side::Left},          {"rfoot", Region::Foot, Side::Right},
        {"lprsty", Region::Foot, Side::Left},         {"pprsty", Region::Foot, Side::Right},
        {"ltoe", Region::Foot, Side::Left},           {"rtoe", Region::Foot, Side::Right},
    };
    const std::string name = Lower(bone ? bone : "");
    for (const Entry& e : table)
    {
        if (name == e.name)
        {
            place = {e.region, e.side};
            return true;
        }
    }
    return false;
}

Place Refine(Place place, bool fromFront, float roll)
{
    switch (place.region)
    {
        case Region::Head:
            if (fromFront && roll < 0.35f)
            {
                place.region = Region::Face;
            }
            break;
        case Region::Abdomen:
            if (roll < 0.25f)
            {
                place.region = Region::Groin;
            }
            break;
        case Region::UpperArm:
            if (roll < 0.2f)
            {
                place.region = Region::Shoulder;
            }
            break;
        default:
            break;
    }
    return place;
}

std::string CalibreOf(const std::string& ammoClass, float hit)
{
    const std::string n = Lower(ammoClass);
    const auto has = [&](const char* part) { return n.find(part) != std::string::npos; };
    if (has("buckshot") || has("shell_"))
    {
        return "buckshot";
    }
    if (has("45acp"))
    {
        return ".45";
    }
    if (has("sp6") || has("pab9") || has("9x39"))
    {
        return "9 x 39 mm";
    }
    if (has("9mm"))
    {
        return "9 mm";
    }
    if (has("14_5") || has("145"))
    {
        return "14.5 mm";
    }
    if (has("bullet30"))
    {
        return "30 mm";
    }
    if (has("12_7") || has("bullet50") || has("127"))
    {
        return "12.7 mm";
    }
    if (has("7_6") || has("762") || has("m134"))
    {
        return "7.62 mm";
    }
    if (hit >= LargeCalibreHit)
    {
        return "heavy round";
    }
    // (the stock rifle bullets: the East's end with E)
    if (n.rfind("bullet", 0) == 0)
    {
        return n.back() == 'e' ? "5.45 mm" : "5.56 mm";
    }
    return "";
}

namespace
{
bool s_spare = false;
}

void SpareOutright(bool on)
{
    s_spare = on;
}

bool KillsOutright(const Strike& s)
{
    if (s_spare)
    {
        return false;
    }
    if (s.cause == Cause::Bullet)
    {
        return s.place.region == Region::Head ||
               (s.hit >= LargeCalibreHit && !IsLimb(s.place.region) && s.place.region != Region::Shoulder);
    }
    return s.nearness >= BlastKills;
}

void AddInjuries(State& state, const Strike& strike, Rolls& rolls)
{
    const auto add = [&](Place place, Cause cause)
    {
        Injury i;
        i.place = place;
        i.cause = cause;
        i.round = cause == Cause::Bullet ? strike.round : "";
        const auto between = [&](float lo, float hi) { return lo + (hi - lo) * rolls.Next(); };
        switch (place.region)
        {
            case Region::Head: // (a fragment: the scalp and face)
            case Region::Face:
                i.place.region = Region::Face;
                i.kind = Kind::Airway;
                i.minutes = between(4, 8);
                break;
            case Region::Neck:
            case Region::Groin:
            case Region::Shoulder:
                i.kind = Kind::Junctional;
                i.minutes = between(2, 4);
                break;
            case Region::Chest:
                i.kind = Kind::Lung;
                i.minutes = between(8, 15);
                if (i.place.side == Side::Middle)
                {
                    i.place.side = rolls.Next() < 0.5f ? Side::Left : Side::Right;
                }
                break;
            case Region::Abdomen:
                i.kind = Kind::Internal;
                i.minutes = between(20, 40);
                break;
            default:
            {
                // a limb: the artery more often high on it, and with a heavy round
                const bool high = place.region == Region::UpperArm || place.region == Region::Thigh;
                const bool heavy = cause == Cause::Bullet && strike.hit >= LargeCalibreHit;
                const float artery = heavy ? 1.0f : high ? 0.5f : place.region == Region::Hand || place.region == Region::Foot ? 0.1f : 0.35f;
                const float roll = rolls.Next();
                if (roll < artery)
                {
                    i.kind = Kind::Artery;
                    i.minutes = between(3, 5);
                }
                else
                {
                    i.kind = roll < artery + 0.5f * (1 - artery) ? Kind::Bone : Kind::Flesh;
                    i.minutes = i.kind == Kind::Bone ? between(30, 45) : between(40, 60);
                }
                break;
            }
        }
        // (a second wound in the same place only makes it worse)
        for (Injury& old : state.injuries)
        {
            if (old.place == i.place && old.kind == i.kind)
            {
                old.minutes = std::max(1.0f, old.minutes * 0.7f);
                old.dressings = 0;
                old.sealed = false;
                return;
            }
        }
        state.injuries.push_back(i);
    };
    if (strike.cause == Cause::Bullet)
    {
        add(strike.place, Cause::Bullet);
        return;
    }
    // a blast: its fragments here and there, and close to it its burn
    if (strike.nearness > BlastKills * 0.5f)
    {
        Injury burn;
        burn.place = {Region::Chest, Side::Middle};
        burn.cause = Cause::Blast;
        burn.kind = Kind::Burns;
        burn.minutes = 15 + 10 * rolls.Next();
        const bool had = std::any_of(state.injuries.begin(), state.injuries.end(),
                                     [](const Injury& i) { return i.kind == Kind::Burns; });
        if (!had)
        {
            state.injuries.push_back(burn);
        }
    }
    static const Region where[] = {Region::Thigh, Region::Calf,    Region::Forearm, Region::UpperArm,
                                   Region::Foot,  Region::Abdomen, Region::Chest,   Region::Face};
    const int pieces = 1 + int(rolls.Next() * 1.999f);
    for (int p = 0; p < pieces; p++)
    {
        const Region region = where[std::min(7, int(rolls.Next() * 8))];
        const bool sided = IsLimb(region) || region == Region::Chest;
        const Side side = !sided ? Side::Middle : rolls.Next() < 0.5f ? Side::Left : Side::Right;
        add({region, side}, Cause::Fragment);
    }
}

float LossOf(const Injury& i)
{
    const float raw = 100 / std::max(0.5f, i.minutes);
    float left = 1; // how much of it goes on
    switch (i.kind)
    {
        case Kind::Flesh:
            left = i.dressings > 0 ? 0.05f : i.tourniquet ? 0.1f : 1;
            break;
        case Kind::Bone:
            left = (i.dressings > 0 ? 0.35f : i.tourniquet ? 0.45f : 1) * (i.splinted ? 0.2f : 1);
            break;
        case Kind::Artery:
            left = i.tourniquet ? (i.dressings > 0 ? 0.01f : 0.03f) : i.dressings > 1 ? 0.35f : i.dressings > 0 ? 0.5f : 1;
            break;
        case Kind::Junctional: // (packed, then packed again and pressed)
            left = i.dressings > 1 ? 0.02f : i.dressings > 0 ? 0.25f : 1;
            break;
        case Kind::Lung:
            if (i.tube)
            {
                return raw * 0.05f;
            }
            left = i.sealed ? 0.1f : i.dressings > 0 ? 0.6f : 1;
            return raw * left + (i.pressure >= 1 ? 100 / TensionMinutes : 0);
        case Kind::Internal: // (the field cannot mend it)
            left = i.dressings > 0 ? 0.4f : 1;
            break;
        case Kind::Airway:
            left = (i.tube ? 0.05f : i.recovery ? 0.2f : 1) * (i.dressings > 0 ? 0.8f : 1);
            break;
        case Kind::Burns:
            left = i.dressings > 0 ? 0.3f : 1;
            break;
        default:
            break;
    }
    return raw * left;
}

float LossPerMinute(const State& state)
{
    float loss = 0;
    for (const Injury& i : state.injuries)
    {
        float one = LossOf(i);
        if (state.bagged && (i.kind == Kind::Lung || i.kind == Kind::Airway) && i.pressure < 1)
        {
            one *= 0.5f;
        }
        if (state.fluids > 0 && i.kind != Kind::Lung && i.kind != Kind::Airway)
        {
            one *= 0.6f;
        }
        loss += one;
    }
    return state.morphine > 0 ? loss * 0.9f : loss;
}

float MinutesLeft(const State& state)
{
    const float loss = LossPerMinute(state);
    return loss <= 0 ? 999.0f : std::min(999.0f, state.condition / loss);
}

bool IsStable(const State& state)
{
    // (by the rate, not by what he has left: a man stopped at 20 stays there.
    // A sealed chest keeps only until the air gathers)
    for (const Injury& i : state.injuries)
    {
        if (i.sealed && !i.tube)
        {
            return false;
        }
    }
    return state.condition > 0 && MinutesLeft(state) >= StableMinutes * std::max(0.25f, state.condition / 100);
}

bool Tick(State& state, float seconds)
{
    while (seconds > 0 && state.condition > 0)
    {
        const float step = std::min(seconds, 5.0f);
        seconds -= step;
        for (Injury& i : state.injuries)
        {
            if (i.sealed && !i.tube)
            {
                i.pressure = std::min(1.0f, i.pressure + step / (PressureTime * 60));
            }
        }
        state.condition -= LossPerMinute(state) * step / 60;
    }
    state.condition = std::max(0.0f, state.condition);
    return state.condition > 0;
}

bool IsGeneral(Tool tool)
{
    switch (tool)
    {
        case Tool::Recovery:
        case Tool::BagMask:
        case Tool::Fluids:
        case Tool::Morphine:
        case Tool::Adrenaline:
            return true;
        default:
            return false;
    }
}

const char* ToolName(Tool tool)
{
    static const char* const names[] = {"Tourniquet",       "Field dressing",  "Makeshift sling", "Recovery position",
                                        "Lift the dressing", "Occlusive dressing", "Chest needle", "Chest tube",
                                        "Airway tube",      "Bag and mask",    "IV fluids",       "Morphine",
                                        "Adrenaline",       "Splint"};
    static_assert(sizeof(names) / sizeof(names[0]) == size_t(Tool::Count), "a name for each");
    return names[int(tool)];
}

Result Use(State& state, Tool tool, Place place)
{
    const auto any = [](const Injury&) { return true; };
    switch (tool)
    {
        case Tool::Tourniquet:
        {
            if (!IsLimb(place.region))
            {
                return {false, 8, "A tourniquet can't hold there. Pack it with dressings."};
            }
            Injury* i = Find(state, place, [](const Injury& w) { return !w.tourniquet; });
            if (!i)
            {
                return {false, 8, "No bleeding there that needs a tourniquet."};
            }
            i->tourniquet = true;
            return {true, 12, i->kind == Kind::Artery ? "The tourniquet is tight, the artery has stopped."
                                                      : "The tourniquet is on. A dressing would have done."};
        }
        case Tool::Dressing:
        {
            Injury* i = Find(state, place, [](const Injury& w)
                             { return w.dressings < (w.kind == Kind::Junctional || w.kind == Kind::Artery ? 2 : 1) && !w.sealed && !w.tube; });
            if (!i)
            {
                return {false, 6, Find(state, place, any) ? "It is dressed already." : "No wound there."};
            }
            i->dressings++;
            switch (i->kind)
            {
                case Kind::Artery:
                    return {true, 15, i->tourniquet ? "Dressed, and the tourniquet holds." : "It soaks through. An artery needs a tourniquet."};
                case Kind::Junctional:
                    return {true, 20, i->dressings > 1 ? "Packed tight, the bleeding has stopped." : "Packed. It still bleeds: pack it again."};
                case Kind::Lung: // (a field dressing and its wrapper hold the air in as well)
                    i->sealed = true;
                    return {true, 15, "The chest wound is sealed. Watch for air building up."};
                case Kind::Internal:
                    return {true, 20, "Covered. He bleeds inside: he needs a surgeon."};
                case Kind::Burns:
                    return {true, 25, "The burns are covered."};
                case Kind::Airway:
                    return {true, 15, "Dressed. He still has trouble breathing."};
                case Kind::Bone:
                    return {true, 15, i->splinted ? "Dressed and held still." : "Dressed. The bone needs holding still."};
                default:
                    return {true, 15, "Dressed, the bleeding has stopped."};
            }
        }
        case Tool::Sling:
        case Tool::Splint:
        {
            Injury* i = Find(state, place, [](const Injury& w) { return w.kind == Kind::Bone && !w.splinted; });
            if (!i)
            {
                return {false, 10, "No broken bone there."};
            }
            if (tool == Tool::Sling && !IsArm(place.region))
            {
                // (the other leg as the splint: slow, but every man can)
                i->splinted = true;
                return {true, 40, "Tied to his other leg."};
            }
            i->splinted = true;
            return {true, tool == Tool::Sling ? 20.0f : 15.0f, tool == Tool::Sling ? "The arm is in a sling." : "Splinted."};
        }
        case Tool::Recovery:
        {
            bool helped = false;
            for (Injury& i : state.injuries)
            {
                if (i.kind == Kind::Airway && !i.recovery && !i.tube)
                {
                    i.recovery = helped = true;
                }
            }
            return {helped, 8, helped ? "On his side, his mouth drains. He breathes." : "He breathes as well on his back."};
        }
        case Tool::Vent:
        case Tool::Needle:
        {
            Injury* i = Find(state, place, IsChest);
            if (!i || !i->sealed || i->pressure < 0.1f)
            {
                return {false, 10, "No air has built up there."};
            }
            // (the needle stays in a while, so the air takes longer to gather again)
            const bool needle = tool == Tool::Needle;
            i->pressure = needle ? -1.5f : 0;
            return {true, needle ? 15.0f : 8.0f, needle ? "Air hisses out. He breathes easier." : "The air comes out from under it. Watch it."};
        }
        case Tool::Occlusive:
        {
            Injury* i = Find(state, place, [](const Injury& w) { return IsChest(w) && !w.sealed && !w.tube; });
            if (!i)
            {
                return {false, 8, "No open chest wound there."};
            }
            i->sealed = true;
            i->dressings = std::max(1, i->dressings);
            i->pressure = -0.5f; // (taped on three sides: it lets some out)
            return {true, 12, "Taped on three sides. Watch for air building up."};
        }
        case Tool::ChestTube:
        {
            Injury* i = Find(state, place, [](const Injury& w) { return IsChest(w) && !w.tube; });
            if (!i)
            {
                return {false, 10, "No chest wound there."};
            }
            i->tube = true;
            i->pressure = 0;
            return {true, 60, "The tube drains. The lung holds."};
        }
        case Tool::AirwayTube:
        {
            Injury* i = nullptr;
            for (Injury& w : state.injuries)
            {
                i = w.kind == Kind::Airway && !w.tube ? &w : i;
            }
            if (!i)
            {
                return {false, 10, "His airway is clear."};
            }
            i->tube = true;
            return {true, 15, "The airway is open."};
        }
        case Tool::BagMask:
        {
            if (state.bagged || !Breathing(state))
            {
                return {false, 5, state.bagged ? "He is being bagged already." : "He breathes on his own."};
            }
            state.bagged = true;
            return {true, 10, "Breathing for him."};
        }
        case Tool::Fluids:
        {
            if (!BloodLoss(state) || state.fluids >= 2)
            {
                return {false, 20, state.fluids >= 2 ? "He can't take more." : "He has lost no blood."};
            }
            state.fluids++;
            // (poured into a man who still bleeds, half runs out again)
            state.condition = std::min(100.0f, state.condition + (LossPerMinute(state) > 8 ? 5.0f : 12.0f));
            return {true, 40, "The drip is running."};
        }
        case Tool::Morphine:
        {
            if (state.condition < 35 || state.morphine > 0)
            {
                state.morphine++;
                state.condition = std::max(1.0f, state.condition - 12);
                return {false, 10, "Too much for him: his breathing slows."};
            }
            state.morphine++;
            return {true, 10, "The pain goes."};
        }
        case Tool::Adrenaline:
        {
            if (state.condition >= 25 || state.adrenaline > 0)
            {
                return {false, 10, "It does nothing for him now."};
            }
            state.adrenaline++;
            state.condition += 10;
            return {true, 10, "His heart picks up."};
        }
        default:
            return {};
    }
}

Kit SoldierKit()
{
    Kit kit;
    kit.left[int(Tool::Tourniquet)] = 1;
    kit.left[int(Tool::Dressing)] = 2;
    return kit;
}

Kit MedicKit()
{
    Kit kit;
    const std::pair<Tool, int> bag[] = {{Tool::Tourniquet, 4}, {Tool::Dressing, 10}, {Tool::Occlusive, 3}, {Tool::Needle, 4},
                                        {Tool::ChestTube, 1},  {Tool::AirwayTube, 3}, {Tool::BagMask, 1},  {Tool::Fluids, 4},
                                        {Tool::Morphine, 6},   {Tool::Adrenaline, 3}, {Tool::Splint, 3}};
    for (const auto& [tool, count] : bag)
    {
        kit.left[int(tool)] = count;
    }
    return kit;
}

bool NeedsKit(Tool tool)
{
    return tool != Tool::Sling && tool != Tool::Recovery && tool != Tool::Vent;
}

int Left(const Kit& kit, Tool tool)
{
    return NeedsKit(tool) ? kit.left[int(tool)] : -1;
}

bool Has(const Kit& his, const Kit& mine, Tool tool)
{
    return !NeedsKit(tool) || Left(his, tool) > 0 || Left(mine, tool) > 0;
}

void Spend(Kit& his, Kit& mine, Tool tool)
{
    if (!NeedsKit(tool) || tool == Tool::BagMask) // (the bag and mask are used again)
    {
        return;
    }
    Kit& from = his.left[int(tool)] > 0 ? his : mine;
    from.left[int(tool)] = std::max(0, from.left[int(tool)] - 1);
}

int PickHelper(const std::vector<Helper>& men, bool inContact, bool asked)
{
    const int fit = int(men.size());
    int best = -1;
    float bestCost = 1e9f;
    for (int i = 0; i < fit; i++)
    {
        const Helper& h = men[i];
        if (h.busy || h.distance > AidReach)
        {
            continue;
        }
        if (!asked)
        {
            // (a lost fight saves nobody: no one leaves it pinned down, nor far
            // across it, nor when only a pair is left)
            if (h.suppressed > 0.5f || (inContact && (fit < 3 || h.distance > 80 || h.heavy)))
            {
                continue;
            }
        }
        const float cost = h.distance + (h.medic ? -200.0f : 0) + (h.heavy ? 150.0f : 0) + (h.leader ? 60.0f : 0) + h.suppressed * 80;
        if (cost < bestCost)
        {
            bestCost = cost;
            best = i;
        }
    }
    return best;
}

bool NextStep(const State& state, const Kit& his, const Kit& mine, Tool& tool, Place& place)
{
    const auto have = [&](Tool t) { return Has(his, mine, t); };
    // the one that kills him soonest first, by what each tool would save
    float best = 0.05f;
    bool found = false;
    for (int t = 0; t < int(Tool::Count); t++)
    {
        const Tool candidate = Tool(t);
        if (!have(candidate) || candidate == Tool::Morphine || candidate == Tool::BagMask)
        {
            continue;
        }
        if ((candidate == Tool::Sling && have(Tool::Splint)) || (candidate == Tool::Vent && have(Tool::Needle)))
        {
            continue; // (he has the real thing)
        }
        for (const Injury& i : state.injuries)
        {
            // a dressing where a tourniquet belongs, a tourniquet where a dressing does
            if ((candidate == Tool::Tourniquet) != (i.kind == Kind::Artery && !i.tourniquet) && !IsGeneral(candidate) &&
                candidate == Tool::Tourniquet)
            {
                continue;
            }
            if (candidate == Tool::Dressing && i.kind == Kind::Lung && have(Tool::Occlusive))
            {
                continue;
            }
            // (an artery with no tourniquet left: packed, for what it holds)
            if (candidate == Tool::Dressing && i.kind == Kind::Artery && !i.tourniquet && have(Tool::Tourniquet))
            {
                continue;
            }
            State after = state;
            const Result r = Use(after, candidate, i.place);
            if (!r.helped)
            {
                continue;
            }
            float gain = (LossPerMinute(state) - LossPerMinute(after)) / std::sqrt(std::max(5.0f, r.seconds));
            if (candidate == Tool::Vent || candidate == Tool::Needle)
            {
                gain = i.pressure >= 0.7f ? std::max(gain, 0.5f) : 0;
            }
            if (candidate == Tool::Adrenaline)
            {
                gain = state.condition < 15 ? 0.3f : 0;
            }
            if (gain > best)
            {
                best = gain;
                tool = candidate;
                place = i.place;
                found = true;
            }
        }
    }
    return found;
}

std::string PlaceName(Place p)
{
    static const char* const names[] = {"head",      "face",    "neck", "chest", "abdomen", "groin", "armpit",
                                        "upper arm", "forearm", "hand", "thigh", "lower leg", "foot"};
    static_assert(sizeof(names) / sizeof(names[0]) == size_t(Region::Count), "a name for each");
    const std::string side = p.side == Side::Left ? "left " : p.side == Side::Right ? "right " : "";
    return side + names[int(p.region)];
}

std::string CauseText(const Injury& i)
{
    switch (i.cause)
    {
        case Cause::Bullet:
            return i.round.empty() ? "Gunshot wound" : "Gunshot wound, " + i.round;
        case Cause::Fragment:
            return "Fragment wound";
        default:
            return "Blast and burns";
    }
}

std::string PlaceText(const Injury& i)
{
    static const char* const organs[] = {"muscle", "bone", "artery", "deep vessels", "lung", "organs", "airway", "skin"};
    static_assert(sizeof(organs) / sizeof(organs[0]) == size_t(Kind::Count), "one for each");
    if (i.kind == Kind::Burns)
    {
        return "chest and arms, skin";
    }
    return PlaceName(i.place) + ", " + organs[int(i.kind)];
}

std::string EffectsText(const State& state, const Injury& i)
{
    std::vector<std::string> out;
    const float raw = 100 / std::max(0.5f, i.minutes);
    const bool running = LossOf(i) > raw * 0.2f;
    switch (i.kind)
    {
        case Kind::Flesh:
            out.push_back(running ? "slow blood loss" : "bleeding stopped");
            break;
        case Kind::Bone:
            out.push_back(i.dressings > 0 || i.tourniquet ? "bleeding stopped" : "blood loss");
            out.push_back(i.splinted ? "fracture held" : "broken bone");
            break;
        case Kind::Artery:
        case Kind::Junctional:
            out.push_back(!running ? "bleeding stopped" : i.dressings > 0 ? "still bleeding" : "heavy blood loss");
            break;
        case Kind::Lung:
            out.push_back(i.tube             ? "chest drained"
                          : i.pressure >= 1  ? "tension pneumothorax"
                          : i.pressure > 0.5f ? "air building up in the chest"
                          : i.sealed         ? "sealed"
                                             : "open pneumothorax");
            break;
        case Kind::Internal:
            out.push_back("bleeding inside");
            break;
        case Kind::Airway:
            out.push_back(running ? "blocked airway" : "airway open");
            break;
        case Kind::Burns:
            out.push_back(i.dressings > 0 ? "burns covered" : "burns, swelling");
            break;
        default:
            break;
    }
    if (state.condition < 50 && i.kind != Kind::Airway && i.kind != Kind::Lung)
    {
        out.push_back(state.condition < 25 ? "deep shock" : "shock");
    }
    if (state.morphine == 0)
    {
        out.push_back("pain");
    }
    std::string text;
    for (const std::string& s : out)
    {
        text += (text.empty() ? "" : ", ") + s;
    }
    return text;
}

Precedence PrecedenceOf(const State& state)
{
    const float left = MinutesLeft(state);
    if (!IsStable(state) && (state.condition < 8 || left < 2))
    {
        return Precedence::Delta;
    }
    if (left < 15 || state.condition < 25)
    {
        return Precedence::Alpha;
    }
    return !IsStable(state) || state.condition < 50 ? Precedence::Bravo : Precedence::Charlie;
}

const char* PrecedenceText(Precedence p)
{
    static const char* const names[] = {"Alpha (critical)", "Bravo (urgent)", "Charlie (delayed)", "Delta (expectant)"};
    return names[int(p)];
}

Recovery Hospital(const State& state, float minutes, bool hospitalHeld, float roll)
{
    State then = state;
    Recovery out;
    out.lives = then.condition > 0 && Tick(then, minutes * 60);
    if (!out.lives)
    {
        return out;
    }
    float days = 3, never = 0;
    for (const Injury& i : then.injuries)
    {
        float d = 0, n = 0;
        switch (i.kind)
        {
            case Kind::Flesh:
                d = 5;
                break;
            case Kind::Bone:
                d = 28, n = 0.1f;
                break;
            case Kind::Artery:
                d = 14, n = 0.1f;
                break;
            case Kind::Junctional:
                d = 24, n = 0.15f;
                break;
            case Kind::Lung:
                d = 35, n = 0.2f;
                break;
            case Kind::Internal:
                d = 40, n = 0.3f;
                break;
            case Kind::Airway:
                d = 21, n = 0.2f;
                break;
            case Kind::Burns:
                d = 20, n = 0.15f;
                break;
            default:
                break;
        }
        // (the longest counts whole, the others a quarter)
        days = d > days ? d + days * 0.25f : days + d * 0.25f;
        never = std::max(never, n);
    }
    // (worse the lower he was when they got him)
    const float low = 1 - then.condition / 100;
    days *= 1 + 0.5f * low;
    never += 0.25f * low * low;
    if (hospitalHeld)
    {
        days *= 0.6f;
        never *= 0.6f;
    }
    out.returns = roll >= never;
    out.days = out.returns ? std::max(1, int(std::lround(days))) : 0;
    return out;
}

std::string Save(const State& s)
{
    std::ostringstream out;
    out << "1 " << int(s.down) << ' ' << s.condition << ' ' << s.fluids << ' ' << s.morphine << ' ' << s.adrenaline << ' '
        << int(s.bagged) << ' ' << int(s.stabilised) << ' ' << s.injuries.size();
    for (const Injury& i : s.injuries)
    {
        std::string round = i.round.empty() ? "-" : i.round;
        std::replace(round.begin(), round.end(), ' ', '_');
        out << ' ' << int(i.place.region) << ' ' << int(i.place.side) << ' ' << int(i.cause) << ' ' << int(i.kind) << ' '
            << round << ' ' << i.minutes << ' ' << int(i.tourniquet) << ' ' << i.dressings << ' ' << int(i.splinted) << ' '
            << int(i.sealed) << ' ' << int(i.tube) << ' ' << int(i.recovery) << ' ' << int(i.found) << ' ' << i.pressure;
    }
    return out.str();
}

bool Load(State& state, const std::string& text)
{
    std::istringstream in(text);
    State s;
    int version = 0;
    size_t count = 0;
    if (!(in >> version >> s.down >> s.condition >> s.fluids >> s.morphine >> s.adrenaline >> s.bagged >> s.stabilised >> count) ||
        version != 1 || count > 64)
    {
        return false;
    }
    for (size_t n = 0; n < count; n++)
    {
        Injury i;
        int region = 0, side = 0, cause = 0, kind = 0;
        if (!(in >> region >> side >> cause >> kind >> i.round >> i.minutes >> i.tourniquet >> i.dressings >> i.splinted >>
              i.sealed >> i.tube >> i.recovery >> i.found >> i.pressure) ||
            region < 0 || region >= int(Region::Count) || side < 0 || side > 2 || cause < 0 || cause > 2 || kind < 0 ||
            kind >= int(Kind::Count))
        {
            return false;
        }
        i.place = {Region(region), Side(side)};
        i.cause = Cause(cause);
        i.kind = Kind(kind);
        if (i.round == "-")
        {
            i.round.clear();
        }
        std::replace(i.round.begin(), i.round.end(), '_', ' ');
        s.injuries.push_back(i);
    }
    state = s;
    return true;
}
} // namespace Poseidon::Casualty
