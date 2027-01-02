#include <Poseidon/UI/WeaponSelect.hpp>
#include <Poseidon/Game/Campaign/StockRequisition.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/InventoryRules.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/AI/VehicleAI.hpp>
#include <Poseidon/World/Entities/Vehicles/Vehicle.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/Core/ModSystem.hpp>
#include <Poseidon/Graphics/Textures/Image.hpp>
#include <Poseidon/World/World.hpp>

// (Logging.hpp's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>
#include <Poseidon/UI/GreenTheme.hpp>

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

#include <string>
#include <vector>

namespace Poseidon
{
namespace WeaponSelect
{
namespace
{
// Shown only right at the start of a mission (not after loading a save).
constexpr float StartWindow = 5; // seconds of mission time

// The kinds of weapon a soldier picks: his primary weapon, sidearm, launcher.
struct SlotKind
{
    const char* pool;  // CfgGRWeaponPools list
    const char* title; // column
    int mask;          // weapon slot
    bool optional;     // may be none
    int magazines;     // magazines when he had none for the old weapon (each muzzle)
};
const SlotKind Kinds[] = {
    {"weapons", "Weapon", MaskSlotPrimary, false, 4},
    {"pistols", "Sidearm", MaskSlotHandGun, true, 3},
    {"launchers", "Launcher", MaskSlotSecondary, true, 2},
};
constexpr int KindCount = sizeof(Kinds) / sizeof(Kinds[0]);

struct Slot
{
    bool shown = false;
    std::string current;              // the weapon he has ("": none)
    std::vector<std::string> weapons; // choices ("": none); his own first when not in the pool
    std::vector<std::string> labels;  // their display names
    int choice = 0;
    std::vector<int> currentCounts; // magazines he has for his weapon, per muzzle
    std::vector<int> counts;        // magazines for the chosen weapon, per muzzle
};

// Grenade launcher rounds (and the like: a weapon's second muzzle) when he had none.
constexpr int SecondMuzzleRounds = 6;
constexpr int MaxMagazines = 20;

struct Entry
{
    int id = 0;       // the soldier's ID in the group
    std::string name; // "Sgt. Smith"
    std::string kit;    // "Rifleman" (the one picked for him)
    std::string ownKit; // his soldier class's
    Slot slots[KindCount];
    int markers[6] = {};    // hand grenades and target markers he carries (Markers)
    int markersHad[6] = {}; // (what he had as the screen opened)
};

// Target markers a soldier may carry for aircraft (the owner 12-02): red smoke
// (either side's), the IR strobe (the US's), at most MaxMarkers of each.
struct MarkerKind
{
    const char* magazine;
    const char* label;
    bool westOnly;
};
// The hand grenades come first (12-24: picked as the markers are, white smoke and frags; two
// of each issued to every soldier).
const MarkerKind Markers[] = {{"HandGrenade", "Frag grenades", false},
                              {"SmokeShell", "Smoke grenades (white)", false},
                              {"SmokeShellRed", "Red smoke grenades", false},
                              {"GR_IRStrobe", "IR strobes (NVG/FLIR)", true},
                              // (the engineer's, the owner 2027-01-02: in place of a launcher)
                              {"Mine", "Anti-tank mines", false},
                              {"PipeBomb", "C4 charges", false}};
constexpr int MarkerCount = 6;
constexpr int FirstCharge = 4;  // (Markers' engineer's ones)
constexpr int MaxCharges = 4;   // of both together
constexpr int GrenadeKinds = 2; // (Markers' first, the hand grenades)
constexpr int MaxMarkers = 4;
constexpr int MaxGrenades = 6;

bool s_open = false;
bool s_crate = false; // (open on an ammo crate: OpenCrate)
OLink<AIGroup> s_group;
std::string s_side;
// (offered: its magazine in the config, and the IR strobe the West's alone)
// (the Russians lay their own mines)
const char* MarkerMagazine(int m)
{
    return m == FirstCharge && s_side == "East" ? "MineE" : Markers[m].magazine;
}
bool MarkerOffered(int m, const std::string& kit)
{
    return (Pars >> "CfgWeapons").FindEntry(MarkerMagazine(m)) && (!Markers[m].westOnly || s_side == "West") &&
           (m < FirstCharge || stricmp(kit.c_str(), "Engineer") == 0);
}
// how many of marker `m` `ai` carries
int MarkersCarried(const EntityAI* ai, int m)
{
    int count = 0;
    for (int i = 0; ai && i < ai->NMagazines(); i++)
    {
        const Magazine* magazine = ai->GetMagazine(i);
        count += magazine && magazine->_type && stricmp(magazine->_type->GetName(), MarkerMagazine(m)) == 0 ? 1 : 0;
    }
    return count;
}
std::vector<Entry> s_entries;
bool s_savedGrab = false;
// A briefing was shown for this mission (its gear section opens the screen,
// so it is not shown again at the start); the screen is open from it; picks
// were made there.
bool s_briefing = false;
bool s_fromBriefing = false;
bool s_changedInBriefing = false;
// which weapons and attachment options may be picked this time (null: all;
// the campaign's armory)
WeaponFilter s_allowed = nullptr;
OptionFilter s_options = nullptr;
// the soldier classes he may be changed to (null: his own only), and the
// side's pools they come from
KitFilter s_kits = nullptr;
// (a stock mission: the player's own class may be changed, nobody else's; the owner 12-04)
bool s_kitsPlayerOnly = false;
// (an item bought on the screen: it opens again, offering it)
bool s_armoryBought = false;
bool AnyKit(const char*)
{
    return true;
}
const ParamEntry* s_sidePools = nullptr;
// the loadouts the next screen starts from, and what the last one ended with
std::vector<Loadout> s_startWith;
std::vector<Loadout> s_lastLoadouts;

bool Alive(const AIUnit* unit)
{
    return unit && unit->GetLifeState() == AIUnit::LSAlive && unit->GetPerson();
}

const WeaponType* WeaponIn(const EntityAI* ai, int mask)
{
    for (int i = 0; i < ai->NWeaponSystems(); i++)
    {
        const WeaponType* weapon = ai->GetWeaponSystem(i);
        // (a machine gun fills the launcher slot too: it is the primary weapon)
        if (weapon && (weapon->_weaponType & mask) != 0 &&
            (mask != MaskSlotSecondary || (weapon->_weaponType & MaskSlotPrimary) == 0))
        {
            return weapon;
        }
    }
    return nullptr;
}

const char* SideName(TargetSide side)
{
    switch (side)
    {
        case TWest:
            return "West";
        case TEast:
            return "East";
        case TGuerrila:
            return "Resistance";
        default:
            return nullptr;
    }
}

// Weapons with attachments (CfgGRAttachments >> <weapon>, written by the Ghost
// Recon tool): one class per combination, <weapon>_<codes> (one option's code
// from each slot, in order; the weapon itself is the combination baseCodes).
struct AttachmentSlot
{
    std::string name;                 // "Optic"
    std::vector<std::string> codes;   // one per option ("" for a slot's default)
    std::vector<std::string> labels;  // "ACOG"
    // who may pick each option: sides and kit classes ("East,Spetsnaz"; "": anyone)
    std::vector<std::string> allowed;
    // the code of another slot's option each goes only with ("": any)
    std::vector<std::string> needs;
    // where its parts are on the weapon's icons (fractions: x0, y0, x1, y1)
    bool hasBox = false;
    float box[4] = {0, 0, 1, 1};
};
struct AttachmentFamily
{
    std::string base;     // GR_M4
    std::string baseCodes;
    std::vector<AttachmentSlot> slots;
    // a weapon made in versions, each its own class (classes[]: codes, class)
    std::vector<std::pair<std::string, std::string>> classes;
    // other classes that are one of its combinations (aliases[]: class, codes)
    std::vector<std::pair<std::string, std::string>> aliases;
};

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

// Pairs of strings from a config array (a, b, a, b...).
std::vector<std::pair<std::string, std::string>> Pairs(const ParamEntry* list)
{
    std::vector<std::pair<std::string, std::string>> pairs;
    for (int i = 0; list && list->IsArray() && i + 1 < list->GetSize(); i += 2)
    {
        pairs.emplace_back((const char*)RStringB((*list)[i]), (const char*)RStringB((*list)[i + 1]));
    }
    return pairs;
}

const ParamEntry* FamilyEntry(const std::string& base)
{
    const ParamEntry* all = Pars.FindEntry("CfgGRAttachments");
    return all && !base.empty() ? all->FindEntry(base.c_str()) : nullptr;
}

// The family `weapon` belongs to ("": none): the weapon itself, or a variant of it.
std::string FamilyBase(const std::string& weapon)
{
    if (FamilyEntry(weapon))
    {
        return weapon;
    }
    const size_t cut = weapon.rfind('_');
    if (cut != std::string::npos && cut > 0 && FamilyEntry(weapon.substr(0, cut)))
    {
        return weapon.substr(0, cut);
    }
    // one of a family's own classes, or an alias of one of its combinations
    static std::map<std::string, std::string> members;
    static bool listed = false;
    if (!listed)
    {
        listed = true;
        const ParamEntry* all = Pars.FindEntry("CfgGRAttachments");
        for (int i = 0; all && i < all->GetEntryCount(); i++)
        {
            const ParamEntry& family = all->GetEntry(i);
            if (!family.IsClass())
            {
                continue;
            }
            const std::string name = (const char*)family.GetName();
            for (const auto& [codes, cls] : Pairs(family.FindEntry("classes")))
            {
                members[Lower(cls)] = name;
            }
            for (const auto& [cls, codes] : Pairs(family.FindEntry("aliases")))
            {
                members[Lower(cls)] = name;
            }
        }
    }
    const auto it = members.find(Lower(weapon));
    return it == members.end() ? "" : it->second;
}

AttachmentFamily LoadFamily(const std::string& base)
{
    AttachmentFamily family;
    family.base = base;
    const ParamEntry* entry = FamilyEntry(base);
    if (!entry)
    {
        return family;
    }
    family.baseCodes = (const char*)RStringB((*entry) >> "baseCodes");
    const ParamEntry& slots = (*entry) >> "slots";
    for (int s = 0; s < slots.GetSize(); s++)
    {
        AttachmentSlot slot;
        slot.name = (const char*)RStringB(slots[s]);
        const ParamEntry& cls = (*entry) >> slot.name.c_str();
        const ParamEntry& codes = cls >> "codes";
        const ParamEntry& labels = cls >> "labels";
        const ParamEntry* allowed = cls.FindEntry("allowed");
        const ParamEntry* needs = cls.FindEntry("needs");
        for (int o = 0; o < codes.GetSize() && o < labels.GetSize(); o++)
        {
            slot.codes.push_back((const char*)RStringB(codes[o]));
            slot.labels.push_back((const char*)RStringB(labels[o]));
            slot.allowed.push_back(allowed && o < allowed->GetSize() ? (const char*)RStringB((*allowed)[o]) : "");
            slot.needs.push_back(needs && o < needs->GetSize() ? (const char*)RStringB((*needs)[o]) : "");
        }
        if (const ParamEntry* box = cls.FindEntry("iconBox"); box && box->IsArray() && box->GetSize() == 4)
        {
            slot.hasBox = true;
            for (int k = 0; k < 4; k++)
            {
                slot.box[k] = (*box)[k];
            }
        }
        family.slots.push_back(std::move(slot));
    }
    family.classes = Pairs(entry->FindEntry("classes"));
    family.aliases = Pairs(entry->FindEntry("aliases"));
    return family;
}

// Whether a soldier of `side` and kit class `kit` may pick an option allowed to
// `who` (sides and kit classes, comma-separated; "": anyone).
bool AllowedFor(const std::string& who, const std::string& side, const std::string& kit)
{
    if (who.empty())
    {
        return true;
    }
    size_t from = 0;
    for (;;)
    {
        const size_t cut = who.find(',', from);
        const std::string name = who.substr(from, cut == std::string::npos ? std::string::npos : cut - from);
        if (name == side || name == kit)
        {
            return true;
        }
        if (cut == std::string::npos)
        {
            return false;
        }
        from = cut + 1;
    }
}

// Which option of each slot `weapon` (of `family`) has.
std::vector<int> ChoicesOf(const AttachmentFamily& family, const std::string& weapon)
{
    std::string codes =
        weapon == family.base ? family.baseCodes : weapon.substr(std::min(weapon.size(), family.base.size() + 1));
    for (const auto& [code, cls] : family.classes)
    {
        if (Lower(cls) == Lower(weapon))
        {
            codes = code;
        }
    }
    for (const auto& [cls, code] : family.aliases)
    {
        if (Lower(cls) == Lower(weapon))
        {
            codes = code;
        }
    }
    std::vector<int> choice(family.slots.size(), 0);
    size_t at = 0;
    for (size_t s = 0; s < family.slots.size(); s++)
    {
        const AttachmentSlot& slot = family.slots[s];
        int none = 0;
        bool found = false;
        for (size_t o = 0; o < slot.codes.size(); o++)
        {
            if (slot.codes[o].empty())
            {
                none = static_cast<int>(o);
            }
            else if (codes.compare(at, slot.codes[o].size(), slot.codes[o]) == 0)
            {
                choice[s] = static_cast<int>(o);
                at += slot.codes[o].size();
                found = true;
                break;
            }
        }
        if (!found)
        {
            choice[s] = none;
        }
    }
    return choice;
}

// Options that go only with another (the 9A-91's bipod on its suppressor):
// the one just picked in slot `picked` brings what it needs along; any other
// whose need is gone goes back to its slot's default. A need of "!" and codes
// (comma between: the SA80's rifle grenade, not on its compact or LSW barrel)
// those it may not go with: picked, it puts them back to their slots' defaults;
// one of them picked, it goes back to its own.
void ApplyNeeds(const AttachmentFamily& family, std::vector<int>& choice, size_t picked)
{
    auto has = [&](const std::string& code)
    {
        for (size_t t = 0; t < family.slots.size(); t++)
        {
            if (family.slots[t].codes[choice[t]] == code)
            {
                return true;
            }
        }
        return false;
    };
    auto toDefault = [&](size_t t)
    {
        for (size_t o = 0; o < family.slots[t].codes.size(); o++)
        {
            if (family.slots[t].codes[o].empty())
            {
                choice[t] = static_cast<int>(o);
                break;
            }
        }
    };
    // (the one picked first: what it rules out goes, before what others need is looked at)
    for (int pass = 0; pass < 2; pass++)
    {
        for (size_t s = 0; s < family.slots.size(); s++)
        {
            const AttachmentSlot& slot = family.slots[s];
            const std::string need = choice[s] < static_cast<int>(slot.needs.size()) ? slot.needs[choice[s]] : "";
            if (need.size() < 2 || need[0] != '!' || (pass == 0) != (s == picked))
            {
                continue;
            }
            std::stringstream list(need.substr(1));
            for (std::string code; std::getline(list, code, ',');)
            {
                for (size_t t = 0; t < family.slots.size(); t++)
                {
                    if (t != s && !code.empty() && family.slots[t].codes[choice[t]] == code)
                    {
                        if (s == picked)
                        {
                            toDefault(t);
                        }
                        else
                        {
                            toDefault(s);
                        }
                    }
                }
            }
        }
    }
    for (size_t s = 0; s < family.slots.size(); s++)
    {
        const AttachmentSlot& slot = family.slots[s];
        const std::string need = choice[s] < static_cast<int>(slot.needs.size()) ? slot.needs[choice[s]] : "";
        if (need.empty() || need[0] == '!' || has(need))
        {
            continue;
        }
        if (s == picked)
        {
            for (size_t t = 0; t < family.slots.size(); t++)
            {
                for (size_t o = 0; o < family.slots[t].codes.size(); o++)
                {
                    if (t != s && family.slots[t].codes[o] == need)
                    {
                        choice[t] = static_cast<int>(o);
                    }
                }
            }
        }
        else
        {
            for (size_t o = 0; o < slot.codes.size(); o++)
            {
                if (slot.codes[o].empty())
                {
                    choice[s] = static_cast<int>(o);
                    break;
                }
            }
        }
    }
}

// The class for one option of each slot.
std::string ClassOf(const AttachmentFamily& family, const std::vector<int>& choice)
{
    std::string codes;
    for (size_t s = 0; s < family.slots.size() && s < choice.size(); s++)
    {
        codes += family.slots[s].codes[choice[s]];
    }
    // a weapon made in versions: that version's own class
    for (const auto& [code, cls] : family.classes)
    {
        if (code == codes)
        {
            return cls;
        }
    }
    return codes == family.baseCodes ? family.base : family.base + "_" + codes;
}

// "ACOG, Suppressor, M203": the options other than none.
std::string AttachmentSummary(const std::string& weapon)
{
    const std::string base = FamilyBase(weapon);
    if (base.empty())
    {
        return "";
    }
    const AttachmentFamily family = LoadFamily(base);
    const std::vector<int> choice = ChoicesOf(family, weapon);
    std::string summary;
    for (size_t s = 0; s < family.slots.size(); s++)
    {
        const AttachmentSlot& slot = family.slots[s];
        if (slot.codes[choice[s]].empty() && slot.name != "Optic")
        {
            continue;
        }
        summary += (summary.empty() ? "" : ", ") + slot.labels[choice[s]];
    }
    return summary;
}

std::string Label(const std::string& weapon)
{
    if (weapon.empty())
    {
        return "None";
    }
    // a weapon with attachments: its own name (the attachments are listed apart)
    if (const std::string base = FamilyBase(weapon); !base.empty() && base != weapon)
    {
        return Label(base);
    }
    const WeaponType* type = WeaponTypes.New(weapon.c_str());
    const RStringB name = type ? type->GetDisplayName() : RStringB();
    return name.GetLength() > 0 ? std::string((const char*)name) : weapon;
}

// Whether `magazine` loads into any of `weapon`'s muzzles; which one in `muzzle`.
bool LoadsInto(const WeaponType* weapon, const MagazineType* magazine, int& muzzle)
{
    for (int m = 0; m < weapon->_muzzles.Size(); m++)
    {
        const MuzzleType* type = weapon->_muzzles[m];
        for (int i = 0; type && i < type->_magazines.Size(); i++)
        {
            if (type->_magazines[i] == magazine)
            {
                muzzle = m;
                return true;
            }
        }
    }
    return false;
}

// A crew-served weapon's rounds carrier (CfgWeapons carriesRoundsFor: the
// launcher whose rounds he carries for its gunner, roundsCarried of them):
// the rounds' magazine and count; null when `weapon` is none.
const MagazineType* CarriedRounds(const WeaponType* weapon, int& count)
{
    const ParamEntry* cls = weapon ? static_cast<const ParamEntry*>(weapon->_parClass) : nullptr;
    const ParamEntry* forEntry = cls ? cls->FindEntry("carriesRoundsFor") : nullptr;
    if (!forEntry)
    {
        return nullptr;
    }
    const RStringB forName = *forEntry;
    const WeaponType* served = WeaponTypes.New(forName);
    const MuzzleType* muzzle = served && served->_muzzles.Size() > 0 ? served->_muzzles[0].GetRef() : nullptr;
    if (!muzzle || muzzle->_magazines.Size() == 0)
    {
        return nullptr;
    }
    const ParamEntry* countEntry = cls->FindEntry("roundsCarried");
    count = countEntry ? countEntry->GetInt() : 3;
    return muzzle->_typicalMagazine ? muzzle->_typicalMagazine.GetRef() : muzzle->_magazines[0].GetRef();
}

// A grenade launcher's other rounds the soldier picks how many of, besides
// its typical one (frag): the white flare, smoke, buckshot, those of them its
// muzzle (`weapon`'s second) takes. A weapon's counts are one per muzzle, then
// one per such round (an old roster's, one per muzzle: none of these).
std::vector<const MagazineType*> ExtraRounds(const WeaponType* weapon)
{
    std::vector<const MagazineType*> extras;
    const MuzzleType* muzzle = weapon && weapon->_muzzles.Size() > 1 ? weapon->_muzzles[1].GetRef() : nullptr;
    for (const char* name : {"Flare", "GR_M203Smoke", "GR_M203SmokeRed", "GR_M203Buck"})
    {
        for (int i = 0; muzzle && i < muzzle->_magazines.Size(); i++)
        {
            const MagazineType* magazine = muzzle->_magazines[i];
            if (magazine && magazine != muzzle->_typicalMagazine.GetRef() && stricmp(magazine->GetName(), name) == 0)
            {
                extras.push_back(magazine);
            }
        }
    }
    return extras;
}

// The magazines `ai` carries for each of `weapon`'s muzzles (and of its
// launcher's other rounds: ExtraRounds).
std::vector<int> CountsOf(const EntityAI* ai, const WeaponType* weapon)
{
    const std::vector<const MagazineType*> extras = ExtraRounds(weapon);
    const int muzzles = weapon ? weapon->_muzzles.Size() : 0;
    std::vector<int> counts(muzzles + extras.size(), 0);
    for (int i = 0; weapon && i < ai->NMagazines(); i++)
    {
        const Magazine* magazine = ai->GetMagazine(i);
        int muzzle = 0;
        if (!magazine)
        {
            continue;
        }
        bool extra = false;
        for (size_t e = 0; e < extras.size(); e++)
        {
            if (magazine->_type == extras[e])
            {
                counts[muzzles + e]++;
                extra = true;
            }
        }
        if (!extra && LoadsInto(weapon, magazine->_type, muzzle))
        {
            counts[muzzle]++;
        }
    }
    return counts;
}

// Magazines for `weapon` ("": none) picked instead of a weapon he had `previous`
// of: as many for its rifle as he had, `fresh` if none; grenade launcher rounds
// likewise, SecondMuzzleRounds if none. A magazine with a loadoutCount (an
// RPK-74's 45-round magazines or drums) comes that many.
std::vector<int> DefaultCounts(const std::string& weapon, const std::vector<int>& previous, int fresh)
{
    const WeaponType* type = weapon.empty() ? nullptr : WeaponTypes.New(weapon.c_str());
    std::vector<int> counts(type ? type->_muzzles.Size() : 0, 0);
    const size_t muzzles = counts.size();
    for (size_t m = 0; m < muzzles; m++)
    {
        const int had = m < previous.size() ? previous[m] : 0;
        counts[m] = had > 0 ? had : m == 0 ? fresh : SecondMuzzleRounds;
        const MuzzleType* muzzle = type->_muzzles[static_cast<int>(m)];
        const MagazineType* magazine = muzzle && muzzle->_typicalMagazine ? muzzle->_typicalMagazine.GetRef() : nullptr;
        const ParamEntry* own = magazine ? magazine->_parClass->FindEntry("loadoutCount") : nullptr;
        if (own)
        {
            counts[m] = own->GetInt();
        }
    }
    // the launcher's other rounds: as many as he had, none if none
    const size_t extras = ExtraRounds(type).size();
    for (size_t e = 0; e < extras; e++)
    {
        counts.push_back(muzzles + e < previous.size() ? previous[muzzles + e] : 0);
    }
    return counts;
}

// Gives the soldier `to` ("": none) instead of his weapon `from` (null: none),
// with `counts` magazines for its muzzles (kept even past his inventory slots).
void Swap(EntityAI* ai, const WeaponType* from, const std::string& to, const std::vector<int>& counts)
{
    const WeaponType* weapon = to.empty() ? nullptr : WeaponTypes.New(to.c_str());
    if (from)
    {
        std::vector<RStringB> oldMagazines;
        for (int i = 0; i < ai->NMagazines(); i++)
        {
            const Magazine* magazine = ai->GetMagazine(i);
            int muzzle = 0;
            if (magazine && LoadsInto(from, magazine->_type, muzzle))
            {
                bool listed = false;
                for (const auto& name : oldMagazines)
                {
                    listed = listed || name == magazine->_type->GetName();
                }
                if (!listed)
                {
                    oldMagazines.push_back(magazine->_type->GetName());
                }
            }
        }
        int carried = 0;
        if (const MagazineType* rounds = CarriedRounds(from, carried))
        {
            oldMagazines.push_back(rounds->GetName()); // the rounds he carried for a gunner
        }
        for (const auto& name : oldMagazines)
        {
            ai->RemoveMagazines(name);
        }
        if (weapon != from)
        {
            ai->RemoveWeapon(from->GetName());
        }
    }
    if (!weapon)
    {
        return;
    }
    if (weapon != from)
    {
        ai->AddWeapon(weapon->GetName());
    }
    // a gunner's rounds carried for him (the assistant's)
    int carried = 0;
    if (const MagazineType* rounds = CarriedRounds(weapon, carried))
    {
        for (int i = 0; i < carried; i++)
        {
            if (ai->AddMagazine(rounds->GetName()) < 0)
            {
                ai->AddMagazine(rounds->GetName(), true);
            }
        }
    }
    for (int m = 0; m < weapon->_muzzles.Size(); m++)
    {
        const MuzzleType* muzzle = weapon->_muzzles[m];
        if (!muzzle || muzzle->_magazines.Size() == 0)
        {
            continue;
        }
        const MagazineType* magazine = muzzle->_typicalMagazine ? muzzle->_typicalMagazine.GetRef()
                                                                 : muzzle->_magazines[0].GetRef();
        const int count = m < static_cast<int>(counts.size()) ? counts[m] : 0;
        for (int i = 0; i < count; i++)
        {
            if (ai->AddMagazine(magazine->GetName()) < 0)
            {
                ai->AddMagazine(magazine->GetName(), true);
            }
        }
    }
    // the launcher's other rounds
    const std::vector<const MagazineType*> extras = ExtraRounds(weapon);
    for (size_t e = 0; e < extras.size(); e++)
    {
        const size_t at = weapon->_muzzles.Size() + e;
        const int count = at < counts.size() ? counts[at] : 0;
        for (int i = 0; i < count; i++)
        {
            if (ai->AddMagazine(extras[e]->GetName()) < 0)
            {
                ai->AddMagazine(extras[e]->GetName(), true);
            }
        }
    }
}

void Close(bool apply)
{
    if (apply)
    {
        s_lastLoadouts.clear();
        for (const Entry& entry : s_entries)
        {
            Loadout l;
            l.id = entry.id;
            l.kit = entry.kit;
            for (int k = 0; k < KindCount; k++)
            {
                const Slot& slot = entry.slots[k];
                l.weapons.push_back(slot.shown ? slot.weapons[slot.choice] : slot.current);
                l.counts.push_back(slot.shown ? slot.counts : slot.currentCounts);
            }
            l.markers.assign(entry.markers, entry.markers + MarkerCount);
            s_lastLoadouts.push_back(std::move(l));
        }
    }
    if (apply && s_group)
    {
        for (const Entry& entry : s_entries)
        {
            AIUnit* unit = s_group->UnitWithID(entry.id);
            if (!Alive(unit))
            {
                continue;
            }
            EntityAI* ai = unit->GetPerson();
            // his target markers, as many as picked
            for (int m = 0; m < MarkerCount; m++)
            {
                // (an engineer's charges handed in by one who changed class; another's,
                // a raid's, left him)
                const bool handsIn = m >= FirstCharge && stricmp(entry.ownKit.c_str(), "Engineer") == 0;
                if ((!MarkerOffered(m, entry.kit) && !handsIn) || entry.markers[m] == MarkersCarried(ai, m))
                {
                    continue;
                }
                ai->RemoveMagazines(MarkerMagazine(m));
                for (int i = 0; i < entry.markers[m]; i++)
                {
                    if (ai->AddMagazine(MarkerMagazine(m)) < 0)
                    {
                        ai->AddMagazine(MarkerMagazine(m), true);
                    }
                }
                LOG_INFO(AI, "Weapon select: {} carries {} {}", entry.name, entry.markers[m], MarkerMagazine(m));
            }
            bool changed = false;
            for (int k = 0; k < KindCount; k++)
            {
                const Slot& slot = entry.slots[k];
                if (!slot.shown || (slot.weapons[slot.choice] == slot.current && slot.counts == slot.currentCounts))
                {
                    continue;
                }
                Swap(ai, WeaponIn(ai, Kinds[k].mask), slot.weapons[slot.choice], slot.counts);
                changed = true;
                LOG_INFO(AI, "Weapon select: {} ({}) {}: {}", entry.name, entry.kit, Kinds[k].title,
                         slot.labels[slot.choice]);
            }
            if (changed)
            {
                // the new weapons loaded at once (the player's group's don't
                // reload by themselves: he started with an empty weapon)
                for (int s = 0; s < ai->NMagazineSlots();)
                {
                    const MagazineSlot& slot = ai->GetMagazineSlot(s);
                    if (!slot._magazine && slot._muzzle)
                    {
                        const int m = ai->FindMagazineByType(slot._muzzle);
                        if (m >= 0)
                        {
                            ai->ReloadMagazineTimed(s, m, true);
                        }
                    }
                    s += slot._muzzle ? std::max(1, slot._muzzle->_nModes) : 1;
                }
                ai->AutoReloadAll();
                if (const WeaponType* primary = WeaponIn(ai, MaskSlotPrimary))
                {
                    for (int i = 0; i < ai->NMagazineSlots(); i++)
                    {
                        if (ai->GetMagazineSlot(i)._weapon == primary)
                        {
                            ai->SelectWeapon(i);
                            break;
                        }
                    }
                }
            }
        }
    }
    if (apply && s_fromBriefing)
    {
        s_changedInBriefing = true;
    }
    s_fromBriefing = false;
    s_open = false;
    s_crate = false;
    s_allowed = nullptr;
    s_options = nullptr;
    s_kitsPlayerOnly = false;
    s_kits = nullptr;
    s_sidePools = nullptr;
    s_entries.clear();
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_savedGrab);
    }
}

// Fills a slot from the pool `list` (may be null) and his weapon `own`; with
// `fromPool` (a new class for him), his own weapon when it is not in the pool
// stays a choice but the pool's first (or none) is picked, with `magazines`.
void FillSlotFrom(Slot& slot, const std::vector<std::string>& names, const EntityAI* ai, const WeaponType* own,
                  bool optional, bool fromPool = false, int magazines = 0);
void FillSlot(Slot& slot, const ParamEntry* list, const EntityAI* ai, const WeaponType* own, bool optional,
              bool fromPool = false, int magazines = 0)
{
    std::vector<std::string> names;
    for (int i = 0; list && list->IsArray() && i < list->GetSize(); i++)
    {
        names.push_back((const char*)(RStringB)(*list)[i]);
    }
    FillSlotFrom(slot, names, ai, own, optional, fromPool, magazines);
}
// (the pool as names: a crate's, OpenCrate)
void FillSlotFrom(Slot& slot, const std::vector<std::string>& names, const EntityAI* ai, const WeaponType* own,
                  bool optional, bool fromPool, int magazines)
{
    slot.current = own ? (const char*)own->GetName() : "";
    slot.currentCounts = CountsOf(ai, own);
    slot.counts = slot.currentCounts;
    if (optional)
    {
        slot.weapons.push_back("");
    }
    bool inPool = slot.current.empty() && optional;
    // a weapon with attachments (or made in versions) once, as its family:
    // his own version of it if he has one
    const std::string hisFamily = slot.current.empty() ? "" : Lower(FamilyBase(slot.current));
    std::set<std::string> families;
    for (const std::string& nameText : names)
    {
        const RStringB name = nameText.c_str();
        if (!WeaponTypes.New(name))
        {
            continue;
        }
        const std::string base = FamilyBase((const char*)name);
        const std::string family = Lower(base.empty() ? std::string((const char*)name) : base);
        const bool his = stricmp(name, slot.current.c_str()) == 0 || family == hisFamily;
        // not yet his to pick (the campaign's locked weapons): his own stays
        if (!his && s_allowed && !s_allowed((const char*)name))
        {
            continue;
        }
        if (!families.insert(family).second)
        {
            continue;
        }
        inPool = inPool || his;
        slot.weapons.push_back(his ? slot.current : base.empty() ? std::string((const char*)name) : base);
    }
    const size_t poolCount = slot.weapons.size() - (optional ? 1 : 0);
    if (!inPool)
    {
        slot.weapons.insert(slot.weapons.begin() + (optional ? 1 : 0), slot.current);
    }
    for (size_t i = 0; i < slot.weapons.size(); i++)
    {
        slot.labels.push_back(Label(slot.weapons[i]));
        if (stricmp(slot.weapons[i].c_str(), slot.current.c_str()) == 0)
        {
            slot.choice = static_cast<int>(i);
        }
    }
    if (fromPool && !inPool && (optional || poolCount > 0))
    {
        // none (optional), or the pool's first (after his own)
        slot.choice = optional ? 0 : 1;
        slot.counts = slot.weapons[slot.choice].empty() ? std::vector<int>()
                                                         : DefaultCounts(slot.weapons[slot.choice], {}, magazines);
    }
    // nothing to choose: a soldier with no launcher in a kit class without any
    slot.shown = slot.weapons.size() > 1;
}
} // namespace

namespace
{
bool Open(AIGroup* group, bool fromBriefing);
}

// Begin's once a mission (MissionLoaded, or the mission's clock gone back,
// forgets it): the player's group looked at again later in the mission (it
// was gone a moment, or a new one) opened the screen a second time over the
// briefing's picks (Revenge; the owner 12-05).
bool s_begun = false;
float s_begunAt = 0;

void MissionLoaded()
{
    s_begun = false;
}

void Begin(AIGroup* group)
{
    const float now = Glob.time.toFloat();
    if (s_begun && now >= s_begunAt)
    {
        return;
    }
    if (group)
    {
        s_begun = true;
        s_begunAt = now;
    }
    if (s_briefing)
    {
        s_briefing = false; // picked in the briefing (its gear section)
        return;
    }
    if (!group || Glob.time.toFloat() > StartWindow || getenv("GR_SKIP_WEAPON_SELECT")) // (automated tests)
    {
        return;
    }
    Open(group, false);
}

void BriefingShown()
{
    s_briefing = true;
    s_changedInBriefing = false;
}

bool OpenFromBriefing()
{
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* unit = player ? player->Brain() : nullptr;
    return !s_open && unit && Open(unit->GetGroup(), true);
}

bool OpenWithBriefing()
{
    if (getenv("GR_SKIP_WEAPON_SELECT")) // (automated tests)
    {
        return false;
    }
    return OpenFromBriefing();
}

bool ChangedInBriefing()
{
    return s_changedInBriefing;
}

bool OpenFor(AIGroup* group, WeaponFilter allowed, OptionFilter options, KitFilter kits, bool playerKitOnly)
{
    // as from the briefing: the briefing (still to close) takes the picks
    // from the soldiers rather than put its own loadouts back over them
    if (s_open)
    {
        return false;
    }
    // (for this time only: Close forgets them)
    s_allowed = allowed;
    s_options = options;
    s_kits = kits;
    s_kitsPlayerOnly = playerKitOnly;
    const bool opened = Open(group, true);
    s_startWith.clear();
    if (!opened)
    {
        s_allowed = nullptr;
        s_options = nullptr;
        s_kits = nullptr;
        s_kitsPlayerOnly = false;
    }
    return opened;
}

HeaderDraw s_squadHeader = nullptr;
RosterList s_rosterList = nullptr;
RosterAssign s_rosterAssign = nullptr;
int s_maxTeam = 4;
int s_pickTeam = 0;                // the team the roster list adds to (0: closed)
int s_pendingId = -1, s_pendingTeam = 0; // an assignment, made once the frame is drawn
std::string s_rosterNote;
int s_selectUnit = 0;

void SetSquadHeader(HeaderDraw draw)
{
    s_squadHeader = draw;
}

void SetRoster(RosterList list, RosterAssign assign, int maxTeam)
{
    if (getenv("GP_PICK_TEAM")) // (automated tests: the roster list open)
    {
        s_pickTeam = 1;
    }
    s_rosterList = list;
    s_rosterAssign = assign;
    s_maxTeam = maxTeam;
}

void SetRosterNote(const std::string& note)
{
    s_rosterNote = note;
}

void SelectUnit(int unitId)
{
    s_selectUnit = unitId;
}

void StartWith(std::vector<Loadout> loadouts)
{
    s_startWith = std::move(loadouts);
}

const std::vector<Loadout>& LastLoadouts()
{
    return s_lastLoadouts;
}

void LoadoutsChanged()
{
    s_changedInBriefing = true;
}

void SkipStart()
{
    s_briefing = true; // as when a briefing was shown: Begin opens nothing
}

namespace
{
SquadNote s_squadNote = nullptr;
void (*s_supportPanel)() = nullptr;
}

// (null: "Start mission")
const char* s_doneLabel = nullptr;

void SetDoneLabel(const char* label)
{
    s_doneLabel = label;
}

void SetSquadNote(SquadNote note)
{
    s_squadNote = note;
}

void SetSupportPanel(void (*draw)())
{
    s_supportPanel = draw;
}

void ReplaceWeapon(EntityAI* ai, bool launcher, const std::string& weapon, int magazines)
{
    if (!ai || weapon.empty() || !WeaponTypes.New(weapon.c_str()))
    {
        return;
    }
    Swap(ai, WeaponIn(ai, launcher ? MaskSlotSecondary : MaskSlotPrimary), weapon, {magazines, 6});
}

void ApplyAndClose()
{
    if (s_open)
    {
        Close(true);
    }
}

void CloseFromBriefing()
{
    if (s_open && s_fromBriefing)
    {
        Close(true);
    }
}

namespace
{
bool Open(AIGroup* group, bool fromBriefing)
{
    if (!group || !GWorld || GWorld->GetMode() == GModeNetware)
    {
        return false;
    }
    Person* player = GWorld->PlayerOn();
    if (!player || !WeaponIn(player, MaskSlotPrimary))
    {
        return false; // an unarmed player picks no weapons
    }
    const AICenter* center = group->GetCenter();
    const char* side = center ? SideName(center->GetSide()) : nullptr;
    const ParamEntry* pools = Pars.FindEntry("CfgGRWeaponPools");
    const ParamEntry* sidePools = side && pools ? pools->FindEntry(side) : nullptr;
    if (!sidePools)
    {
        return false;
    }
    // a stock campaign's mission: what its requisition has bought, as the
    // dynamic campaign's armory (StockRequisition; the owner 12-04)
    const bool stockArmory = !s_allowed && !s_options && !s_kits && StockRequisition::Active();
    const bool dynamicCampaign = s_allowed != nullptr && !s_crate; // (OpenFor: the dynamic campaign's armory)
    if (stockArmory)
    {
        s_allowed = StockRequisition::WeaponAllowed;
        s_options = StockRequisition::OptionAllowed;
        s_kits = StockRequisition::KitAllowed;
        s_kitsPlayerOnly = true;
    }
    std::vector<Entry> entries;
    for (int pass = 0; pass < 2; pass++) // the player first
    {
        for (int id = 1; id <= MAX_UNITS_PER_GROUP; id++)
        {
            AIUnit* unit = group->UnitWithID(id);
            if (!Alive(unit) || (unit->GetPerson() == player) != (pass == 0))
            {
                continue;
            }
            Person* person = unit->GetPerson();
            const ParamEntry* kit = person->GetType()->GetParamEntry().FindEntry("grKitClass");
            if (!kit || !WeaponIn(person, MaskSlotPrimary))
            {
                continue;
            }
            const RStringB kitName = *kit;
            const ParamEntry* pool = sidePools->FindEntry(kitName);
            if (!pool)
            {
                continue;
            }
            Entry entry;
            entry.id = id;
            entry.name = (const char*)person->GetInfo()._name;
            entry.kit = (const char*)kitName;
            entry.ownKit = entry.kit;
            // his loadout from before (the campaign's roster): his class from
            // it, when it may still be picked
            const Loadout* before = nullptr;
            for (const Loadout& l : s_startWith)
            {
                before = l.id == id ? &l : before;
            }
            if (before && !before->kit.empty() && stricmp(before->kit.c_str(), entry.kit.c_str()) != 0 && s_kits &&
                s_kits(before->kit.c_str()))
            {
                if (const ParamEntry* theirs = sidePools->FindEntry(before->kit.c_str()))
                {
                    pool = theirs;
                    entry.kit = before->kit;
                }
            }
            const bool otherKit = entry.kit != entry.ownKit;
            // (the dynamic campaign: the squad leader may take the Specialist's
            // launchers too, whatever his class; the owner 12-07)
            const bool leaderAT = dynamicCampaign && unit == group->Leader();
            for (int k = 0; k < KindCount; k++)
            {
                const ParamEntry* list = pool->FindEntry(Kinds[k].pool);
                const ParamEntry* specialist = sidePools->FindEntry("Specialist");
                const ParamEntry* extra = specialist ? specialist->FindEntry(Kinds[k].pool) : nullptr;
                if (leaderAT && Kinds[k].mask == MaskSlotSecondary && extra && extra->IsArray())
                {
                    std::vector<std::string> names;
                    for (const ParamEntry* from : {list, extra})
                    {
                        for (int i = 0; from && from->IsArray() && i < from->GetSize(); i++)
                        {
                            const std::string name = (const char*)(RStringB)(*from)[i];
                            if (std::find(names.begin(), names.end(), name) == names.end())
                            {
                                names.push_back(name);
                            }
                        }
                    }
                    FillSlotFrom(entry.slots[k], names, person, WeaponIn(person, Kinds[k].mask), Kinds[k].optional,
                                 otherKit, Kinds[k].magazines);
                }
                else
                {
                    FillSlot(entry.slots[k], list, person, WeaponIn(person, Kinds[k].mask), Kinds[k].optional,
                             otherKit, Kinds[k].magazines);
                }
                // and his weapons from it, each where it is still on offer
                // (as a version of one of the slot's weapons: its attachments)
                Slot& slot = entry.slots[k];
                if (!before || k >= int(before->weapons.size()) || !slot.shown)
                {
                    continue;
                }
                const std::string& want = before->weapons[k];
                const std::string wantFamily = Lower(FamilyBase(want).empty() ? want : FamilyBase(want));
                for (size_t w = 0; w < slot.weapons.size(); w++)
                {
                    const std::string& have = slot.weapons[w];
                    const std::string family = Lower(FamilyBase(have).empty() ? have : FamilyBase(have));
                    if (family != wantFamily)
                    {
                        continue;
                    }
                    slot.weapons[w] = want;
                    slot.labels[w] = Label(want);
                    slot.choice = static_cast<int>(w);
                    // (the rounds he was given last time, not what he has left:
                    // a LAW fired or magazines spent are made up between missions)
                    auto any = [](const std::vector<int>& c) { return std::any_of(c.begin(), c.end(), [](int n) { return n > 0; }); };
                    const bool picked = k < int(before->counts.size()) && !want.empty() && any(before->counts[k]);
                    slot.counts = picked                  ? before->counts[k]
                                  : want == slot.current ? slot.currentCounts
                                                         : std::vector<int>();
                    if (!want.empty() && !any(slot.counts))
                    {
                        slot.counts = DefaultCounts(want, {}, Kinds[k].magazines);
                    }
                    break;
                }
            }
            // his target markers: what he has, or what he picked before
            for (int m = 0; m < MarkerCount; m++)
            {
                entry.markersHad[m] = MarkersCarried(person, m);
                entry.markers[m] = before && m < int(before->markers.size()) ? before->markers[m] : entry.markersHad[m];
            }
            entries.push_back(std::move(entry));
        }
    }
    if (entries.empty())
    {
        if (stockArmory)
        {
            s_allowed = nullptr;
            s_options = nullptr;
            s_kits = nullptr;
            s_kitsPlayerOnly = false;
        }
        return false;
    }
    s_entries = std::move(entries);
    s_group = group;
    s_side = side;
    s_sidePools = sidePools;
    // a stock mission's (single or campaign): the player picks his own class
    // too, any of his side's kits (the owner 12-04)
    if (!s_kits && Squad::IsStockMission())
    {
        s_kits = AnyKit;
        s_kitsPlayerOnly = true;
    }
    s_open = true;
    s_fromBriefing = fromBriefing;
    if (GEngine)
    {
        s_savedGrab = GEngine->IsMouseGrabbed();
        GEngine->SetMouseGrab(false);
    }
    LOG_INFO(AI, "Weapon select: {} soldiers ({})", s_entries.size(), s_side);
    return true;
}
} // namespace

bool IsOpen()
{
    return s_open;
}

namespace
{
// An ammo crate's stock contents as the mod's weapons (the owner 11-30): a class
// (or one it derives from, nearest first) and what it stands for. A Ghost
// Recon weapon stands for its own family. A magazine stands for what fires it
// (the stock magazines are named after their weapons).
struct CrateMapping
{
    const char* stock; // lower case
    std::vector<const char*> weapons;
};
const CrateMapping CrateMappings[] = {
    {"m4", {"GR_M4"}},                       // a short US rifle: the M4
    {"m16grenadelauncher", {"GR_M16"}},      // (its M203 an attachment)
    {"m16", {"GR_M16"}},
    {"m60", {"GR_M249", "GR_M240", "GR_M60"}}, // a US machine gun
    {"m21", {"GR_M24", "GR_M14", "GR_SR25"}},  // a US sniper rifle (the M21: the M14)
    {"hk", {"GR_MP5"}},                        // the MP5SD
    {"mm1", {"GR_M16"}},
    {"ak74su", {"GR_AKS74U"}},
    {"ak74grenadelauncher", {"GR_AK74"}}, // (its GP-25 an attachment)
    {"ak74", {"GR_AK74"}},
    {"ak47", {"GR_AK47"}},
    {"svddragunov", {"GR_SVD"}},
    {"pk", {"GR_PKM", "GR_RPK74"}}, // a Russian machine gun
    {"bizon", {"GR_Bizon", "GR_AKS74U"}},
    {"lawlauncher", {"LAWLauncher", "GR_AT4"}},
    {"carlgustavlauncher", {"CarlGustavLauncher"}},
    {"aalauncher", {"AALauncher"}},
    {"rpglauncher", {"RPGLauncher", "GR_RPG29"}},
    {"at4launcher", {"AT4Launcher"}},
    {"9k32launcher", {"9K32Launcher"}},
};

// `name` and the CfgWeapons classes it derives from, lower case, nearest first.
std::vector<std::string> ClassChain(const std::string& name)
{
    std::vector<std::string> chain;
    const ParamEntry* weapons = Pars.FindEntry("CfgWeapons");
    std::string at = name;
    for (int depth = 0; depth < 16 && !at.empty(); depth++)
    {
        chain.push_back(Lower(at));
        const ParamEntry* entry = weapons ? weapons->FindEntry(at.c_str()) : nullptr;
        const ParamClass* cls = entry ? entry->GetClassInterface() : nullptr;
        const char* base = cls ? cls->GetBaseName() : nullptr;
        at = base ? base : "";
    }
    return chain;
}

// What a crate's weapon or magazine class stands for (none: nothing the screen offers).
std::vector<std::string> CrateWeaponsFor(const std::string& name)
{
    std::vector<std::string> out;
    if (name.size() > 3 && stricmp(name.substr(0, 3).c_str(), "GR_") == 0)
    {
        const std::string base = FamilyBase(name);
        out.push_back(base.empty() ? name : base);
        return out;
    }
    for (const std::string& cls : ClassChain(name))
    {
        for (const CrateMapping& m : CrateMappings)
        {
            if (cls == m.stock)
            {
                for (const char* w : m.weapons)
                {
                    if (Pars.FindEntry("CfgWeapons") && (Pars >> "CfgWeapons").FindEntry(w))
                    {
                        out.push_back(w);
                    }
                }
                return out;
            }
        }
    }
    return out;
}

// A special forces crate: named so, or holding a suppressed weapon (the MP5SD,
// a GR "SD", the VSS) or its rounds
bool SpecialCrateName(const std::string& lower)
{
    for (const char* key : {"special", "specop", "blackop", "_sf", "sf_", "spetsnaz", "delta"})
    {
        if (lower.find(key) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}
bool SuppressedClass(const std::string& name)
{
    for (const std::string& cls : ClassChain(name))
    {
        if (cls == "hk" || cls == "gr_vss" || cls == "gr_asval" || cls.find("silenc") != std::string::npos ||
            (cls.rfind("gr_", 0) == 0 && cls.size() > 2 && cls.compare(cls.size() - 2, 2, "sd") == 0))
        {
            return true;
        }
    }
    return false;
}

struct CrateGear
{
    std::vector<std::string> lists[KindCount]; // weapon, sidearm, launcher (by slot)
    bool special = false;
};
CrateGear GearOf(const EntityAI* crate)
{
    CrateGear gear;
    const VehicleSupply* supply = dyn_cast<const VehicleSupply>(crate);
    if (!supply)
    {
        return gear;
    }
    std::vector<std::string> names;
    for (int i = 0; i < supply->GetWeaponCargoSize(); i++)
    {
        if (const WeaponType* w = supply->GetWeaponCargo(i))
        {
            names.push_back((const char*)w->GetName());
        }
    }
    for (int i = 0; i < supply->GetMagazineCargoSize(); i++)
    {
        const Magazine* m = supply->GetMagazineCargo(i);
        if (m && m->_type && m->_ammo > 0)
        {
            names.push_back((const char*)m->_type->GetName());
        }
    }
    gear.special = SpecialCrateName(Lower((const char*)crate->GetType()->GetName()));
    std::set<std::string> seen;
    for (const std::string& name : names)
    {
        gear.special = gear.special || SuppressedClass(name);
        for (const std::string& w : CrateWeaponsFor(name))
        {
            if (!seen.insert(Lower(w)).second)
            {
                continue;
            }
            const WeaponType* type = WeaponTypes.New(w.c_str());
            if (!type)
            {
                continue;
            }
            const int slots = type->_weaponType;
            const int k = (slots & MaskSlotPrimary) ? 0 : (slots & MaskSlotHandGun) ? 1 : (slots & MaskSlotSecondary) ? 2 : -1;
            if (k >= 0)
            {
                gear.lists[k].push_back(w);
            }
        }
    }
    return gear;
}

// The crate's attachment options: never the AN/PVS-4; suppressors and night
// sights only in a special forces crate (the owner 11-30)
bool s_crateSpecial = false;
bool CrateOption(const char* /*kit*/, const char* label, bool /*pistol*/)
{
    const std::string l = Lower(label ? label : "");
    if (l == "an/pvs-4")
    {
        return false;
    }
    if (!s_crateSpecial && (l == "1pn58" || l == "suppressor" || l == "pbs-1" || l == "suppressed" || l == "subsonic"))
    {
        return false;
    }
    return true;
}
} // namespace

bool IsGearCrate(const EntityAI* crate)
{
    if (!crate || !Pars.FindEntry("CfgGRWeaponPools") || !dyn_cast<const VehicleSupply>(crate))
    {
        return false;
    }
    const EntityAIType* type = crate->GetType();
    if (type->IsKindOf(VehicleTypes.New("WeaponHolder")))
    {
        return false; // a dropped weapon
    }
    for (const char* kind : {"ReammoBox", "HeavyReammoBox", "MachineGunBox"})
    {
        if (type->IsKindOf(VehicleTypes.New(kind)))
        {
            return true;
        }
    }
    return false;
}

bool CrateHasGear(const EntityAI* crate)
{
    const CrateGear gear = GearOf(crate);
    return !gear.lists[0].empty() || !gear.lists[1].empty() || !gear.lists[2].empty();
}

bool CrateOffers(const WeaponType* weapon)
{
    return weapon && !CrateWeaponsFor((const char*)weapon->GetName()).empty();
}

bool CrateTakesOneByOne(const MagazineType* magazine)
{
    return !magazine || CrateWeaponsFor((const char*)magazine->GetName()).empty();
}

bool OpenCrate(EntityAI* player, EntityAI* crate)
{
    Person* person = dyn_cast<Person>(player);
    AIUnit* unit = person ? person->Brain() : nullptr;
    AIGroup* group = unit ? unit->GetGroup() : nullptr;
    if (s_open || !group || !crate || !GWorld || GWorld->GetMode() == GModeNetware)
    {
        return false;
    }
    // the weapon in his hands resupplied at once: magazines for it (the
    // muzzle he has up: his rifle's, or his grenade launcher's rounds) as
    // many as he can carry (the owner 12-05)
    if (const int held = person->SelectedWeapon(); held >= 0 && held < person->NMagazineSlots())
    {
        const MagazineSlot& slot = person->GetMagazineSlot(held);
        const MagazineType* rounds = slot._muzzle && slot._muzzle->_typicalMagazine ? slot._muzzle->_typicalMagazine.GetRef() : nullptr;
        int added = 0;
        while (rounds && added < 20 && person->AddMagazine(rounds->GetName()) >= 0)
        {
            added++;
        }
        if (added > 0)
        {
            person->AutoReloadAll();
            LOG_INFO(AI, "Weapon select: {} resupplied from the crate ({} x {})", (const char*)person->GetDebugName(),
                     added, (const char*)rounds->GetName());
        }
    }
    const CrateGear gear = GearOf(crate);
    Entry entry;
    entry.id = unit->ID();
    entry.name = (const char*)person->GetInfo()._name;
    const ParamEntry* kit = person->GetType()->GetParamEntry().FindEntry("grKitClass");
    entry.kit = kit ? (const char*)(RStringB)*kit : "Rifleman";
    entry.ownKit = entry.kit;
    bool any = false;
    for (int k = 0; k < KindCount; k++)
    {
        FillSlotFrom(entry.slots[k], gear.lists[k], person, WeaponIn(person, Kinds[k].mask), Kinds[k].optional);
        any = any || !gear.lists[k].empty();
    }
    if (!any)
    {
        return false;
    }
    const AICenter* center = group->GetCenter();
    const char* side = center ? SideName(center->GetSide()) : nullptr;
    s_entries.clear();
    s_entries.push_back(std::move(entry));
    s_group = group;
    s_side = side ? side : "";
    s_sidePools = nullptr;
    s_allowed = nullptr;
    s_kits = nullptr;
    s_crateSpecial = gear.special;
    s_options = CrateOption;
    s_crate = true;
    s_open = true;
    s_fromBriefing = false;
    if (GEngine)
    {
        s_savedGrab = GEngine->IsMouseGrabbed();
        GEngine->SetMouseGrab(false);
    }
    LOG_INFO(AI, "Weapon select: crate {} ({} weapons, {} sidearms, {} launchers{})",
             (const char*)crate->GetType()->GetName(), gear.lists[0].size(), gear.lists[1].size(), gear.lists[2].size(),
             gear.special ? ", special forces" : "");
    return true;
}

namespace
{
// Weapon icons (<mod>\icons\<class>.png, written by the Ghost Recon tool), as
// GL textures; 0: none.
struct Icon
{
    unsigned int texture = 0;
    int width = 0, height = 0;
    bool shared = false; // another weapon's (freed with it)
};
std::map<std::string, Icon> s_icons;
TextureMaker s_makeTexture = nullptr;
TextureFreer s_freeTexture = nullptr;
int s_selected = 0; // the soldier whose loadout is shown
// The attachment menu: open (from a click on a weapon with attachments), for
// which slot kind and choice of the selected soldier.
bool s_openAttachments = false;
bool s_freeIconsNext = false; // the icons freed on the next frame (the screen closed)
int s_attachKind = 0, s_attachWeapon = 0;

bool FindIconFile(RStringB dir, void* context)
{
    auto* io = static_cast<std::pair<std::string, std::string>*>(context);
    const std::filesystem::path file = std::filesystem::path((const char*)dir) / "icons" / (io->first + ".png");
    std::error_code error;
    if (std::filesystem::exists(file, error))
    {
        io->second = file.string();
        return true;
    }
    return false;
}

const Icon& IconOf(const std::string& weapon)
{
    auto [it, fresh] = s_icons.try_emplace(weapon);
    if (fresh && !weapon.empty())
    {
        std::pair<std::string, std::string> io{weapon, ""};
        ModSystem::EnumDirectories(FindIconFile, &io);
        const Poseidon::Image image =
            io.second.empty() ? Poseidon::Image() : Poseidon::Image::FromFile(io.second).ToRGBA();
        if (image.valid() && s_makeTexture)
        {
            it->second = {s_makeTexture(image.data().data(), image.width(), image.height()), image.width(),
                          image.height()};
        }
        // a weapon with attachments with no icon of its own: its family's
        else if (const std::string base = FamilyBase(weapon); !base.empty() && base != weapon)
        {
            Icon shared = IconOf(base);
            shared.shared = true;
            s_icons[weapon] = shared;
            return s_icons[weapon];
        }
    }
    return it->second;
}

void FreeIcons()
{
    for (auto& [name, icon] : s_icons)
    {
        if (icon.texture && !icon.shared && s_freeTexture)
        {
            s_freeTexture(icon.texture);
        }
    }
    s_icons.clear();
}

// The icon fitted (aspect kept) into the box at `min`, `size`, centred.
void DrawIcon(ImDrawList* draw, const std::string& weapon, ImVec2 min, ImVec2 size, ImU32 tint)
{
    const Icon& icon = IconOf(weapon);
    if (!icon.texture)
    {
        return;
    }
    const float scale = std::min(size.x / icon.width, size.y / icon.height);
    const ImVec2 s(icon.width * scale, icon.height * scale);
    const ImVec2 a(min.x + (size.x - s.x) * 0.5f, min.y + (size.y - s.y) * 0.5f);
    draw->AddImage(static_cast<ImTextureID>(icon.texture), a, ImVec2(a.x + s.x, a.y + s.y), ImVec2(0, 0),
                   ImVec2(1, 1), tint);
}

const ImU32 Accent = GreenTheme::Accent; // the selection
const ImU32 Dim = GreenTheme::Dim;

// A clickable tile: the weapon's icon over its name; true when clicked.
bool Tile(const char* id, const std::string& weapon, const std::string& label, bool selected, ImVec2 size)
{
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const ImVec2 min = ImGui::GetCursorScreenPos();
    const bool clicked = ImGui::InvisibleButton(id, size);
    const bool hovered = ImGui::IsItemHovered();
    const ImVec2 max(min.x + size.x, min.y + size.y);
    draw->AddRectFilled(min, max,
                        selected  ? GreenTheme::Picked
                        : hovered ? GreenTheme::Hover
                                  : GreenTheme::Tile);
    draw->AddRect(min, max, selected ? Accent : GreenTheme::Line, 0, 0, selected ? 2.0f : 1.0f);
    const float textH = ImGui::GetTextLineHeight();
    DrawIcon(draw, weapon, ImVec2(min.x + 8, min.y + 6), ImVec2(size.x - 16, size.y - textH - 16),
             selected ? Accent : GreenTheme::Ink);
    const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
    draw->AddText(ImVec2(min.x + (size.x - textSize.x) * 0.5f, max.y - textH - 6),
                  selected ? Accent : GreenTheme::Ink, label.c_str());
    return clicked;
}
} // namespace

void SetTextureFunctions(TextureMaker make, TextureFreer free)
{
    s_makeTexture = make;
    s_freeTexture = free;
}

void Draw()
{
    if (s_freeIconsNext)
    {
        s_freeIconsNext = false;
        if (!s_open)
        {
            FreeIcons();
        }
    }
    if (!s_open)
    {
        return;
    }
    if (!s_group)
    {
        Close(false);
        FreeIcons();
        return;
    }
    if (s_selected >= static_cast<int>(s_entries.size()))
    {
        s_selected = 0;
    }
    const ImGuiIO& io = ImGui::GetIO();
    // a screen of its own: black, the game out of sight
    ImGui::SetNextWindowPos(ImVec2(0, 0), ImGuiCond_Always);
    ImGui::SetNextWindowSize(io.DisplaySize, ImGuiCond_Always);
    GreenTheme::Push();
    ImGui::PushStyleColor(ImGuiCol_WindowBg, GreenTheme::Screen);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(io.DisplaySize.x * 0.04f, io.DisplaySize.y * 0.05f));
    ImGui::Begin("##weaponselect", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextColored(ImColor(Accent), s_crate ? "AMMO CRATE" : "WEAPON SELECT");
    ImGui::SetWindowFontScale(1.0f);
    ImGui::TextColored(ImColor(Dim), s_crate ? "Take what you need from the crate. The mission waits until you are done."
                                             : "Pick each soldier's weapons. The mission waits until you are ready.");
    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    const float footer = ImGui::GetFrameHeightWithSpacing() * 1.8f;
    const float listW = ImGui::GetContentRegionAvail().x * 0.3f;
    const float bodyH = ImGui::GetContentRegionAvail().y - footer;

    // the squad
    // (the scrollbars always there: one showing only once the list was long
    // enough narrowed the tiles, which shortened the list and took it away
    // again, flickering on the edge; the owner 12-05)
    ImGui::BeginChild("squad", ImVec2(listW, bodyH), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_AlwaysVerticalScrollbar);
    {
        if (s_squadHeader)
        {
            s_squadHeader();
        }
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float rowH = ImGui::GetTextLineHeight() * 2 + 24;
        // the soldier to start on (the screen opened again: the one changed)
        if (s_selectUnit > 0)
        {
            for (size_t i = 0; i < s_entries.size(); i++)
            {
                s_selected = s_entries[i].id == s_selectUnit ? static_cast<int>(i) : s_selected;
            }
            s_selectUnit = 0;
        }
        // the campaign's roster: the fire teams, each a button (the roster's
        // soldiers to add to it) with its soldiers under it (a click: his
        // weapons; the boxed minus: back to the roster)
        const std::vector<RosterMan> roster = s_rosterList ? s_rosterList() : std::vector<RosterMan>();
        static const ImU32 teamColours[] = {IM_COL32(220, 70, 60, 255), IM_COL32(90, 200, 90, 255),
                                            IM_COL32(80, 140, 240, 255)};
        int out = 0;
        for (const RosterMan& man : roster)
        {
            out += man.team > 0 ? 1 : 0;
        }
        for (int t = 1; s_rosterList && t <= 3; t++)
        {
            const ImU32 colour = teamColours[t - 1];
            const bool picking = s_pickTeam == t;
            ImGui::PushStyleColor(ImGuiCol_Button, picking ? colour : GreenTheme::Tile);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, GreenTheme::Hover);
            ImGui::PushStyleColor(ImGuiCol_Text, picking ? IM_COL32(255, 255, 255, 255) : colour);
            const std::string label = "ALPHA-" + std::to_string(t) + (picking ? "   (pick a soldier on the right)" : "   +");
            if (ImGui::Button(label.c_str(), ImVec2(ImGui::GetContentRegionAvail().x, ImGui::GetFrameHeight() * 1.2f)))
            {
                s_pickTeam = picking ? 0 : t;
                s_rosterNote.clear();
            }
            ImGui::PopStyleColor(3);
            for (const RosterMan& man : roster)
            {
                if (man.team != t)
                {
                    continue;
                }
                int index = -1;
                for (size_t i = 0; i < s_entries.size(); i++)
                {
                    index = s_entries[i].id == man.unitId ? static_cast<int>(i) : index;
                }
                const bool selected = index >= 0 && index == s_selected && s_pickTeam == 0;
                const float minusW = man.leader ? 0.0f : ImGui::GetFrameHeight() * 1.2f;
                const ImVec2 min = ImGui::GetCursorScreenPos();
                const ImVec2 size(ImGui::GetContentRegionAvail().x - minusW, rowH);
                ImGui::PushID(man.id);
                if (ImGui::InvisibleButton("man", size) && index >= 0)
                {
                    s_selected = index;
                    s_pickTeam = 0;
                }
                const bool hovered = ImGui::IsItemHovered();
                const ImVec2 max(min.x + size.x, min.y + size.y);
                draw->AddRectFilled(min, max,
                                    selected  ? GreenTheme::Picked
                                    : hovered ? GreenTheme::Hover
                                              : GreenTheme::Tile);
                draw->AddRectFilled(min, ImVec2(min.x + 4, max.y), colour);
                std::string weapon;
                if (index >= 0)
                {
                    const Slot& primary = s_entries[index].slots[0];
                    weapon = primary.labels.empty() ? "" : primary.labels[primary.choice];
                    const float iconW = size.x * 0.34f;
                    DrawIcon(draw, primary.weapons[primary.choice], ImVec2(max.x - iconW - 8, min.y + 8),
                             ImVec2(iconW, size.y - 16), selected ? Accent : GreenTheme::Ink);
                }
                const std::string title = man.name + (man.leader ? "  (leader)" : "");
                draw->AddText(ImVec2(min.x + 14, min.y + 6), GreenTheme::Ink, title.c_str());
                draw->AddText(ImVec2(min.x + 14, min.y + 10 + ImGui::GetTextLineHeight()), selected ? Accent : Dim,
                              (man.kit + (weapon.empty() ? "" : ", " + weapon)).c_str());
                if (!man.leader)
                {
                    // the boxed red minus: back to the roster
                    ImGui::SameLine(0, 0);
                    const ImVec2 bmin = ImGui::GetCursorScreenPos();
                    const ImVec2 bsize(minusW, rowH);
                    if (ImGui::InvisibleButton("minus", bsize))
                    {
                        s_pendingId = man.id;
                        s_pendingTeam = 0;
                    }
                    const ImVec2 c(bmin.x + bsize.x / 2, bmin.y + bsize.y / 2);
                    const float h = bsize.x * 0.32f;
                    draw->AddRect(ImVec2(c.x - h - 3, c.y - h - 3), ImVec2(c.x + h + 3, c.y + h + 3),
                                  ImGui::IsItemHovered() ? IM_COL32(255, 90, 80, 255) : IM_COL32(190, 50, 40, 255), 2.0f,
                                  ImDrawFlags_None, 2.0f);
                    draw->AddLine(ImVec2(c.x - h + 2, c.y), ImVec2(c.x + h - 2, c.y), IM_COL32(230, 40, 30, 255), 4);
                }
                ImGui::PopID();
                ImGui::Dummy(ImVec2(0, 2));
            }
            ImGui::Spacing();
        }
        if (s_rosterList)
        {
            ImGui::TextColored(ImColor(Dim), "%d of %d men (your rank allows %d)", out, s_maxTeam, s_maxTeam);
            if (s_squadNote)
            {
                // a box: the team's size and how it goes in
                const std::string note = s_squadNote();
                ImDrawList* d = ImGui::GetWindowDrawList();
                const ImVec2 at = ImGui::GetCursorScreenPos();
                const ImVec2 size = ImGui::CalcTextSize(note.c_str());
                d->AddRectFilled(at, ImVec2(at.x + size.x + 16, at.y + size.y + 10), GreenTheme::Tile);
                d->AddRect(at, ImVec2(at.x + size.x + 16, at.y + size.y + 10), GreenTheme::Line);
                d->AddText(ImVec2(at.x + 8, at.y + 5), GreenTheme::Accent, note.c_str());
                ImGui::Dummy(ImVec2(size.x + 16, size.y + 12));
            }
            if (s_supportPanel)
            {
                s_supportPanel();
            }
        }
        for (size_t i = 0; !s_rosterList && i < s_entries.size(); i++)
        {
            const Entry& entry = s_entries[i];
            const bool selected = static_cast<int>(i) == s_selected;
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 size(ImGui::GetContentRegionAvail().x, rowH);
            ImGui::PushID(static_cast<int>(i));
            if (ImGui::InvisibleButton("soldier", size))
            {
                s_selected = static_cast<int>(i);
            }
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const ImVec2 max(min.x + size.x, min.y + size.y);
            draw->AddRectFilled(min, max,
                                selected  ? GreenTheme::Picked
                                : hovered ? GreenTheme::Hover
                                          : GreenTheme::Tile);
            if (selected)
            {
                draw->AddRectFilled(min, ImVec2(min.x + 4, max.y), Accent);
            }
            const Slot& primary = entry.slots[0];
            const float iconW = size.x * 0.38f;
            DrawIcon(draw, primary.weapons[primary.choice], ImVec2(max.x - iconW - 10, min.y + 8),
                     ImVec2(iconW, size.y - 16), selected ? Accent : GreenTheme::Ink);
            draw->AddText(ImVec2(min.x + 14, min.y + 8), GreenTheme::Ink, entry.name.c_str());
            draw->AddText(ImVec2(min.x + 14, min.y + 12 + ImGui::GetTextLineHeight()), selected ? Accent : Dim,
                          entry.kit.c_str());
            ImGui::Dummy(ImVec2(0, 4));
        }
        // a stock campaign's requisition: its points and armory (the owner 12-04)
        if (!s_rosterList && s_allowed == StockRequisition::WeaponAllowed && StockRequisition::DrawArmory())
        {
            s_armoryBought = true;
        }
    }
    ImGui::EndChild();
    ImGui::SameLine(0, ImGui::GetStyle().ItemSpacing.x * 4);

    // his loadout (or, picking a team's soldiers, the roster)
    ImGui::BeginChild("loadout", ImVec2(0, bodyH), ImGuiChildFlags_None,
                      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (s_rosterList && s_pickTeam > 0)
    {
        ImGui::SetWindowFontScale(1.3f);
        ImGui::TextColored(ImColor(Accent), "ADD TO ALPHA-%d", s_pickTeam);
        ImGui::SetWindowFontScale(1.0f);
        if (!s_rosterNote.empty())
        {
            ImGui::TextColored(ImColor(IM_COL32(255, 120, 100, 255)), "%s", s_rosterNote.c_str());
        }
        ImGui::Separator();
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float rowH = ImGui::GetTextLineHeight() * 2.6f + 16;
        int shown = 0;
        for (const RosterMan& man : s_rosterList())
        {
            if (man.team != 0)
            {
                continue;
            }
            shown++;
            const ImVec2 min = ImGui::GetCursorScreenPos();
            const ImVec2 size(std::min(ImGui::GetContentRegionAvail().x, 520.0f), rowH);
            ImGui::PushID(man.id);
            if (ImGui::InvisibleButton("pick", size))
            {
                s_pendingId = man.id;
                s_pendingTeam = s_pickTeam;
            }
            const bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();
            const ImVec2 max(min.x + size.x, min.y + size.y);
            draw->AddRectFilled(min, max, hovered ? GreenTheme::Hover : GreenTheme::Tile);
            draw->AddText(ImVec2(min.x + 12, min.y + 6), GreenTheme::Ink, man.name.c_str());
            draw->AddText(ImVec2(min.x + 200, min.y + 6), Dim, man.kit.c_str());
            // the experience meter, under the name
            const float barY = min.y + 12 + ImGui::GetTextLineHeight();
            const float barW = 160;
            draw->AddRectFilled(ImVec2(min.x + 12, barY), ImVec2(min.x + 12 + barW, barY + 6), GreenTheme::Button);
            draw->AddRectFilled(ImVec2(min.x + 12, barY), ImVec2(min.x + 12 + barW * man.experience, barY + 6), Accent);
            draw->AddText(ImVec2(min.x + 12 + barW + 10, barY - 4), Dim, "experience");
            ImGui::Dummy(ImVec2(0, 4));
        }
        if (shown == 0)
        {
            ImGui::TextColored(ImColor(Dim), "Nobody left on the roster: recruit more on the campaign screen.");
        }
    }
    else if (!s_entries.empty())
    {
        Entry& entry = s_entries[s_selected];
        ImGui::SetWindowFontScale(1.3f);
        ImGui::TextUnformatted(entry.name.c_str());
        ImGui::SetWindowFontScale(1.0f);
        ImGui::SameLine();
        ImGui::TextColored(ImColor(Dim), "  %s", entry.kit.c_str());
        // his class (the campaign): another kit class's pool for him
        AIUnit* shownUnit = s_group ? s_group->UnitWithID(entry.id) : nullptr;
        const bool shownPlayer = shownUnit && GWorld && shownUnit->GetPerson() == GWorld->PlayerOn();
        if (s_kits && s_sidePools && s_group && (!s_kitsPlayerOnly || shownPlayer))
        {
            ImGui::TextColored(ImColor(Dim), "Class:");
            for (int c = 0; c < s_sidePools->GetEntryCount(); c++)
            {
                const ParamEntry& kitPool = s_sidePools->GetEntry(c);
                if (!kitPool.IsClass() || !kitPool.FindEntry(Kinds[0].pool))
                {
                    continue;
                }
                const std::string kitName = (const char*)kitPool.GetName();
                const bool mine = stricmp(kitName.c_str(), entry.ownKit.c_str()) == 0;
                if (!mine && !s_kits(kitName.c_str()))
                {
                    continue;
                }
                const bool on = stricmp(kitName.c_str(), entry.kit.c_str()) == 0;
                ImGui::SameLine();
                ImGui::PushID(c);
                if (on)
                {
                    ImGui::PushStyleColor(ImGuiCol_Button, Accent);
                    ImGui::PushStyleColor(ImGuiCol_Text, GreenTheme::Tile);
                }
                const bool clicked = ImGui::SmallButton(kitName.c_str());
                if (on)
                {
                    ImGui::PopStyleColor(2);
                }
                ImGui::PopID();
                AIUnit* unit = s_group->UnitWithID(entry.id);
                if (clicked && !on && Alive(unit))
                {
                    // his slots again, from the new class's pools
                    Person* person = unit->GetPerson();
                    entry.kit = kitName;
                    const bool charges = stricmp(kitName.c_str(), "Engineer") == 0;
                    entry.markers[FirstCharge] = entry.markers[FirstCharge + 1] = charges ? MaxCharges / 2 : 0;
                    for (int k = 0; k < KindCount; k++)
                    {
                        entry.slots[k] = Slot();
                        FillSlot(entry.slots[k], kitPool.FindEntry(Kinds[k].pool), person,
                                 WeaponIn(person, Kinds[k].mask), Kinds[k].optional, !mine, Kinds[k].magazines);
                    }
                    s_openAttachments = false;
                    LOG_INFO(AI, "Weapon select: {} now {}", entry.name, entry.kit);
                }
            }
        }
        ImGui::Spacing();
        const float tileW = ImGui::GetContentRegionAvail().x / 4 - ImGui::GetStyle().ItemSpacing.x;
        const float tileH = std::max(84.0f, tileW * 0.42f);
        // the mod's inventory: no launcher with an under-barrel grenade launcher
        // or shotgun (only in the loadout: one picked up in the field is his)
        // the weapon chosen for slot `k` (his own when it shows no choice)
        auto chosenIn = [&](int k) -> const WeaponType*
        {
            const Slot& s = entry.slots[k];
            const std::string& name = s.shown ? s.weapons[s.choice] : s.current;
            return name.empty() ? nullptr : WeaponTypes.New(name.c_str());
        };
        auto changed = [&](int k)
        {
            const Slot& s = entry.slots[k];
            return s.shown && s.weapons[s.choice] != s.current;
        };
        const WeaponType* chosenPrimary = chosenIn(0);
        const WeaponType* chosenLauncher = chosenIn(2);
        const bool launcherBarred = InventoryRules::Active() && InventoryRules::UnderBarrelOf(chosenPrimary) !=
                                                                    InventoryRules::UnderBarrel::None;
        for (int k = 0; k < KindCount; k++)
        {
            Slot& slot = entry.slots[k];
            if (!slot.shown)
            {
                continue;
            }
            const bool launcherSlot = Kinds[k].mask == MaskSlotSecondary;
            if (launcherSlot && launcherBarred && !slot.weapons[slot.choice].empty() && (changed(0) || changed(k)))
            {
                slot.choice = 0; // none
                slot.counts.clear();
            }
            ImGui::Spacing();
            ImGui::TextColored(ImColor(Dim), "%s", Kinds[k].title);
            if (launcherSlot && launcherBarred)
            {
                ImGui::SameLine();
                ImGui::TextColored(ImColor(Accent), "  (none with an M203, GP-25 or MasterKey)");
            }
            ImGui::Separator();
            ImGui::Spacing();
            const float right = ImGui::GetWindowPos().x + ImGui::GetWindowContentRegionMax().x;
            for (size_t w = 0; w < slot.weapons.size(); w++)
            {
                ImGui::PushID(k * 100 + static_cast<int>(w));
                if (Tile("tile", slot.weapons[w], slot.labels[w], static_cast<int>(w) == slot.choice,
                         ImVec2(tileW, tileH)))
                {
                    if (launcherSlot && launcherBarred && !slot.weapons[w].empty())
                    {
                        // (not with his rifle's under-barrel launcher or shotgun)
                    }
                    else if (static_cast<int>(w) != slot.choice)
                    {
                        slot.choice = static_cast<int>(w);
                        slot.counts = slot.weapons[w] == slot.current
                                          ? slot.currentCounts
                                          : DefaultCounts(slot.weapons[w], slot.counts, Kinds[k].magazines);
                    }
                    // a weapon with attachments: its attachment menu
                    if (!FamilyBase(slot.weapons[w]).empty())
                    {
                        s_openAttachments = true;
                        s_attachKind = k;
                        s_attachWeapon = static_cast<int>(w);
                    }
                }
                ImGui::PopID();
                const float next = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x + tileW;
                if (w + 1 < slot.weapons.size() && next < right)
                {
                    ImGui::SameLine();
                }
            }
            // the chosen weapon's attachments
            if (const std::string summary = AttachmentSummary(slot.weapons[slot.choice]); !summary.empty())
            {
                ImGui::TextColored(ImColor(Dim), "Attachments: %s  (click the weapon to change them)",
                                   summary.c_str());
            }
            // how many magazines (and grenade launcher rounds) he carries for it
            const WeaponType* chosen =
                slot.weapons[slot.choice].empty() ? nullptr : WeaponTypes.New(slot.weapons[slot.choice].c_str());
            // a crew-served weapon's rounds or part: what it is for
            int carried = 0;
            if (const MagazineType* rounds = CarriedRounds(chosen, carried))
            {
                const RStringB roundsName = rounds->_displayName;
                ImGui::TextColored(ImColor(Dim), "%d rounds (%s) for the gunner: beside him he reloads much faster",
                                   carried, (const char*)roundsName);
            }
            if (const ParamEntry* note = chosen ? chosen->_parClass->FindEntry("crewNote") : nullptr)
            {
                const RStringB text = *note;
                ImGui::TextColored(ImColor(Dim), "%s", (const char*)text);
            }
            for (int m = 0; chosen && m < chosen->_muzzles.Size() && m < static_cast<int>(slot.counts.size()); m++)
            {
                const MuzzleType* muzzle = chosen->_muzzles[m];
                if (!muzzle || muzzle->_magazines.Size() == 0)
                {
                    continue;
                }
                const MagazineType* magazine = muzzle->_typicalMagazine ? muzzle->_typicalMagazine.GetRef()
                                                                         : muzzle->_magazines[0].GetRef();
                const RStringB magazineName = magazine->_displayName;
                std::string label = m == 0 ? std::string(Kinds[k].mask == MaskSlotSecondary ? "Rockets" : "Magazines")
                                           : std::string((const char*)RStringB(muzzle->_displayName)) + " rounds";
                if (magazineName.GetLength() > 0 && m == 0)
                {
                    label += std::string(" (") + (const char*)magazineName + ")";
                }
                // as many as the mod's inventory lets him carry with these weapons
                int limit = MaxMagazines;
                if (InventoryRules::Active())
                {
                    const WeaponType* primary = launcherSlot ? chosenPrimary : k == 0 ? chosen : chosenPrimary;
                    const WeaponType* launcher = launcherSlot ? chosen : chosenLauncher;
                    const InventoryRules::Kind kind = InventoryRules::KindOf(magazine, primary, launcher);
                    const int rule = InventoryRules::Limit(kind, primary, launcher);
                    limit = rule >= 0 ? rule : MaxMagazines;
                }
                // (the launcher's frag rounds share the allowance with its other rounds)
                int own = limit;
                for (size_t e = static_cast<size_t>(chosen->_muzzles.Size()); m == 1 && e < slot.counts.size(); e++)
                {
                    own -= slot.counts[e];
                }
                own = std::max(0, own);
                slot.counts[m] = std::min(slot.counts[m], own);
                ImGui::PushID(k * 1000 + 500 + m);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImColor(Dim), "%s", label.c_str());
                ImGui::SameLine(tileW * 1.5f);
                if (launcherSlot && InventoryRules::IsDisposable(chosen))
                {
                    slot.counts[m] = 1;
                    ImGui::Text(" 1  (single shot, thrown away once fired)");
                    ImGui::PopID();
                    continue;
                }
                if (ImGui::Button("-", ImVec2(32, 0)) && slot.counts[m] > 0)
                {
                    slot.counts[m]--;
                }
                ImGui::SameLine();
                ImGui::Text("%2d", slot.counts[m]);
                ImGui::SameLine();
                if (ImGui::Button("+", ImVec2(32, 0)) && slot.counts[m] < own)
                {
                    slot.counts[m]++;
                }
                ImGui::SameLine();
                ImGui::TextColored(ImColor(Dim), " max %d", limit);
                ImGui::PopID();
                // the launcher's other rounds (flare, smoke, buckshot), out of
                // the same allowance
                if (m != 1)
                {
                    continue;
                }
                const std::vector<const MagazineType*> extras = ExtraRounds(chosen);
                const size_t first = static_cast<size_t>(chosen->_muzzles.Size());
                if (slot.counts.size() < first + extras.size())
                {
                    slot.counts.resize(first + extras.size(), 0);
                }
                for (size_t e = 0; e < extras.size(); e++)
                {
                    int used = slot.counts[1];
                    for (size_t o = 0; o < extras.size(); o++)
                    {
                        used += o == e ? 0 : slot.counts[first + o];
                    }
                    int& count = slot.counts[first + e];
                    const int room = std::max(0, limit - used);
                    count = std::min(count, room);
                    const RStringB extraName = extras[e]->_displayName;
                    ImGui::PushID(k * 1000 + 700 + static_cast<int>(e));
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(ImColor(Dim), "  %s",
                                       extraName.GetLength() > 0 ? (const char*)extraName : (const char*)extras[e]->GetName());
                    ImGui::SameLine(tileW * 1.5f);
                    if (ImGui::Button("-", ImVec2(32, 0)) && count > 0)
                    {
                        count--;
                    }
                    ImGui::SameLine();
                    ImGui::Text("%2d", count);
                    ImGui::SameLine();
                    if (ImGui::Button("+", ImVec2(32, 0)) && count < room)
                    {
                        count++;
                    }
                    ImGui::PopID();
                }
            }
        }

        // target markers for aircraft (the owner 12-02): red smoke, and the US's IR
        // strobe; aircraft make out every unit within 50 m of one (100 m
        // with a FLIR). Thrown (the grenade key); the M203's red smoke is
        // with its rounds above.
        {
            ImGui::Spacing();
            for (int m = 0; m < MarkerCount; m++)
            {
                if (!MarkerOffered(m, entry.kit))
                {
                    entry.markers[m] = 0;
                    continue;
                }
                if (m == 0)
                {
                    ImGui::TextColored(ImColor(Dim), "Hand grenades");
                }
                if (m == GrenadeKinds)
                {
                    ImGui::TextColored(ImColor(Dim), "Target markers for aircraft (they see every unit within 50 m, 100 m with FLIR)");
                }
                if (m == FirstCharge)
                {
                    ImGui::TextColored(ImColor(Dim), "Mines and charges (4 in all)");
                }
                const int most = m < GrenadeKinds ? MaxGrenades
                                 : m < FirstCharge ? MaxMarkers
                                                   : MaxCharges - entry.markers[m == FirstCharge ? FirstCharge + 1 : FirstCharge];
                ImGui::PushID(9000 + m);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImColor(Dim), "  %s", Markers[m].label);
                ImGui::SameLine(tileW * 1.5f);
                if (ImGui::Button("-", ImVec2(32, 0)) && entry.markers[m] > 0)
                {
                    entry.markers[m]--;
                }
                ImGui::SameLine();
                ImGui::Text("%2d", entry.markers[m]);
                ImGui::SameLine();
                if (ImGui::Button("+", ImVec2(32, 0)) && entry.markers[m] < most)
                {
                    entry.markers[m]++;
                }
                ImGui::PopID();
            }
        }

        // (automated tests: the player's weapon's menu open)
        static bool testOpened = false;
        if (!testOpened && getenv("GR_OPEN_ATTACHMENTS") && s_selected == 0 &&
            !FamilyBase(entry.slots[0].weapons[entry.slots[0].choice]).empty())
        {
            testOpened = true;
            s_openAttachments = true;
            s_attachKind = 0;
            s_attachWeapon = entry.slots[0].choice;
        }
        // the attachment menu of the weapon clicked: a row of options per slot
        if (s_openAttachments)
        {
            ImGui::OpenPopup("##attachments");
            s_openAttachments = false;
        }
        // the attachment window: the weapon large, as it is, each slot's
        // options beside its part (sights above, magazine and underbarrel
        // below, muzzle to the right); slots with no place on the picture in
        // rows under it
        const float popupW = std::min(io.DisplaySize.x * 0.82f, 1500.0f);
        ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                                ImVec2(0.5f, 0.5f));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, GreenTheme::Panel);
        ImGui::PushStyleColor(ImGuiCol_Border, GreenTheme::Line);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24, 18)); // (not the screen's wide margins)
        if (ImGui::BeginPopupModal("##attachments", nullptr,
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar))
        {
            Slot& slot = entry.slots[s_attachKind];
            std::string& weapon = slot.weapons[s_attachWeapon];
            const AttachmentFamily family = LoadFamily(FamilyBase(weapon));
            std::vector<int> choice = ChoicesOf(family, weapon);
            ImGui::SetWindowFontScale(1.3f);
            ImGui::TextColored(ImColor(Accent), "%s", Label(weapon).c_str());
            ImGui::SetWindowFontScale(1.0f);
            ImGui::TextColored(ImColor(Dim), "Attachments");
            ImGui::Separator();
            ImGui::Spacing();
            bool changed = false;
            // the options shown in a slot: those his side and kit may pick,
            // and the one his weapon has
            auto shown = [&](size_t s, size_t o)
            {
                const AttachmentSlot& row = family.slots[s];
                return choice[s] == static_cast<int>(o) ||
                       (AllowedFor(row.allowed[o], s_side, entry.kit) &&
                        (!s_options || s_options(entry.kit.c_str(), row.labels[o].c_str(), Kinds[s_attachKind].mask == MaskSlotHandGun)));
            };
            // an option's button; true when it was picked
            auto option = [&](size_t s, size_t o, ImVec2 at)
            {
                const bool on = choice[s] == static_cast<int>(o);
                ImGui::SetCursorScreenPos(at);
                ImGui::PushStyleColor(ImGuiCol_Button, on ? GreenTheme::ButtonOn : GreenTheme::Button);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? GreenTheme::ButtonOnHover : GreenTheme::ButtonHover);
                ImGui::PushStyleColor(ImGuiCol_Text, on ? GreenTheme::Accent : GreenTheme::Ink);
                ImGui::PushID(static_cast<int>(s * 100 + o));
                const bool clicked = ImGui::Button(family.slots[s].labels[o].c_str()) && !on;
                ImGui::PopID();
                ImGui::PopStyleColor(3);
                if (clicked)
                {
                    choice[s] = static_cast<int>(o);
                    ApplyNeeds(family, choice, s);
                    changed = true;
                }
            };
            const ImGuiStyle& style = ImGui::GetStyle();
            const float buttonH = ImGui::GetFrameHeight();
            const float textH = ImGui::GetTextLineHeight();
            const float laneH = textH + 4 + buttonH + 10; // the slot's name over its buttons
            auto buttonW = [&](const std::string& label)
            { return ImGui::CalcTextSize(label.c_str()).x + 2 * style.FramePadding.x; };

            enum class Side
            {
                Above,
                Below,
                Right
            };
            struct Group
            {
                size_t slot;
                Side side;
                std::vector<size_t> options;
                float w = 0, h = 0; // its size
                float x = 0, y = 0; // above and below: x across the picture, its lane; right: y down it
                int lane = 0;
            };
            std::vector<Group> groups;
            std::vector<size_t> rows;
            for (size_t s = 0; s < family.slots.size(); s++)
            {
                const AttachmentSlot& row = family.slots[s];
                if (!row.hasBox)
                {
                    rows.push_back(s);
                    continue;
                }
                Group g;
                g.slot = s;
                g.side = row.name == "Muzzle"                                ? Side::Right
                         : row.name == "Magazine" || row.name == "Underbarrel" ? Side::Below
                                                                               : Side::Above;
                for (size_t o = 0; o < row.labels.size(); o++)
                {
                    if (shown(s, o))
                    {
                        g.options.push_back(o);
                    }
                }
                const float nameW = ImGui::CalcTextSize(row.name.c_str()).x;
                if (g.side == Side::Right)
                {
                    for (size_t o : g.options)
                    {
                        g.w = std::max(g.w, buttonW(row.labels[o]));
                    }
                    g.w = std::max(g.w, nameW);
                    g.h = textH + 4 + g.options.size() * (buttonH + style.ItemSpacing.y);
                }
                else
                {
                    for (size_t o : g.options)
                    {
                        g.w += buttonW(row.labels[o]) + style.ItemSpacing.x;
                    }
                    g.w = std::max(g.w - style.ItemSpacing.x, nameW);
                    g.h = laneH;
                }
                groups.push_back(std::move(g));
            }
            const float areaW = popupW - 48;
            float rightW = 0;
            for (const Group& g : groups)
            {
                rightW = g.side == Side::Right ? std::max(rightW, g.w + 40) : rightW;
            }
            float picW = areaW - rightW;
            const Icon& icon = IconOf(weapon);
            const float aspect = icon.width > 0 ? float(icon.height) / icon.width : 0.35f;
            float picH = picW * aspect;
            // (a pistol's picture is nearly square: at the window's width it
            // was taller than the screen, the owner 12-11; no taller than 40% of it)
            if (const float maxPicH = io.DisplaySize.y * 0.4f; picH > maxPicH)
            {
                picH = maxPicH;
                picW = picH / aspect;
            }
            // lanes above and below: each group over (under) its part, moved
            // out a lane where it would cover another
            int lanes[2] = {0, 0};
            for (size_t i = 0; i < groups.size(); i++)
            {
                Group& g = groups[i];
                const AttachmentSlot& row = family.slots[g.slot];
                if (g.side == Side::Right)
                {
                    g.y = 0.5f * (row.box[1] + row.box[3]) * picH - 0.5f * g.h;
                    continue;
                }
                const float cx = 0.5f * (row.box[0] + row.box[2]) * picW;
                g.x = std::clamp(cx - 0.5f * g.w, 0.0f, std::max(0.0f, areaW - g.w));
                for (g.lane = 0;; g.lane++)
                {
                    bool clear = true;
                    for (size_t j = 0; j < i; j++)
                    {
                        const Group& o = groups[j];
                        clear = clear && !(o.side == g.side && o.lane == g.lane && g.x < o.x + o.w + 16 &&
                                           o.x < g.x + g.w + 16);
                    }
                    if (clear)
                    {
                        break;
                    }
                }
                int& n = lanes[g.side == Side::Above ? 0 : 1];
                n = std::max(n, g.lane + 1);
            }
            // the right side's groups, top to bottom, none over another
            {
                std::vector<Group*> right;
                for (Group& g : groups)
                {
                    if (g.side == Side::Right)
                    {
                        right.push_back(&g);
                    }
                }
                std::sort(right.begin(), right.end(), [](const Group* a, const Group* b) { return a->y < b->y; });
                float bottom = -1e9f;
                for (Group* g : right)
                {
                    g->y = std::max(g->y, bottom + 8);
                    bottom = g->y + g->h;
                }
            }
            const ImVec2 origin = ImGui::GetCursorScreenPos();
            const float picTop = origin.y + lanes[0] * laneH + 6;
            float bottom = picTop + picH + 6 + lanes[1] * laneH;
            ImDrawList* draw = ImGui::GetWindowDrawList();
            DrawIcon(draw, weapon, ImVec2(origin.x, picTop), ImVec2(picW, picH), GreenTheme::Ink);
            for (const Group& g : groups)
            {
                const AttachmentSlot& row = family.slots[g.slot];
                const ImVec2 boxMin(origin.x + row.box[0] * picW, picTop + row.box[1] * picH);
                const ImVec2 boxMax(origin.x + row.box[2] * picW, picTop + row.box[3] * picH);
                ImVec2 at, from, to;
                if (g.side == Side::Right)
                {
                    at = ImVec2(origin.x + picW + 40, picTop + g.y);
                    from = ImVec2(at.x - 6, at.y + 0.5f * textH);
                    to = ImVec2(boxMax.x, 0.5f * (boxMin.y + boxMax.y));
                    bottom = std::max(bottom, at.y + g.h);
                }
                else if (g.side == Side::Above)
                {
                    at = ImVec2(origin.x + g.x, picTop - 6 - (g.lane + 1) * laneH);
                    from = ImVec2(at.x + 0.5f * g.w, at.y + laneH - 8);
                    to = ImVec2(0.5f * (boxMin.x + boxMax.x), boxMin.y);
                }
                else
                {
                    at = ImVec2(origin.x + g.x, picTop + picH + 6 + g.lane * laneH + 8);
                    from = ImVec2(at.x + 0.5f * g.w, at.y - 4);
                    to = ImVec2(0.5f * (boxMin.x + boxMax.x), boxMax.y);
                }
                // a line from the buttons to the part
                draw->AddLine(from, to, GreenTheme::Line, 1.0f);
                draw->AddCircleFilled(to, 3.0f, GreenTheme::Dim);
                draw->AddText(at, GreenTheme::Dim, row.name.c_str());
                ImVec2 b(at.x, at.y + textH + 4);
                for (size_t o : g.options)
                {
                    option(g.slot, o, b);
                    if (g.side == Side::Right)
                    {
                        b.y += buttonH + style.ItemSpacing.y;
                    }
                    else
                    {
                        b.x += buttonW(row.labels[o]) + style.ItemSpacing.x;
                    }
                }
            }
            ImGui::SetCursorScreenPos(ImVec2(origin.x, bottom + 6));
            ImGui::Dummy(ImVec2(areaW, 1));
            // the rest: a row each
            const float labelW = ImGui::GetCursorPosX() + ImGui::CalcTextSize("Underbarrel").x + 24;
            for (size_t s : rows)
            {
                const AttachmentSlot& row = family.slots[s];
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(ImColor(Dim), "%s", row.name.c_str());
                bool first = true;
                for (size_t o = 0; o < row.labels.size(); o++)
                {
                    if (!shown(s, o))
                    {
                        continue;
                    }
                    ImGui::SameLine(first ? labelW : 0);
                    first = false;
                    option(s, o, ImGui::GetCursorScreenPos());
                }
            }
            if (changed)
            {
                // the class for the new combination; magazines for its muzzles
                // (a second for an underbarrel launcher)
                weapon = ClassOf(family, choice);
                slot.labels[s_attachWeapon] = Label(weapon);
                if (s_attachWeapon == slot.choice)
                {
                    slot.counts = weapon == slot.current
                                      ? slot.currentCounts
                                      : DefaultCounts(weapon, slot.counts, Kinds[s_attachKind].magazines);
                }
            }
            ImGui::Spacing();
            ImGui::Separator();
            ImGui::PushStyleColor(ImGuiCol_Button, GreenTheme::ButtonOn);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, GreenTheme::ButtonOnHover);
            ImGui::PushStyleColor(ImGuiCol_Text, GreenTheme::Accent);
            if (ImGui::Button("Done", ImVec2(160, ImGui::GetFrameHeight() * 1.2f)) ||
                ImGui::IsKeyPressed(ImGuiKey_Escape))
            {
                ImGui::CloseCurrentPopup();
            }
            ImGui::PopStyleColor(3);
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
    }
    ImGui::EndChild();

    // start
    ImGui::Separator();
    ImGui::Spacing();
    ImGui::PushStyleColor(ImGuiCol_Button, GreenTheme::ButtonOn);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, GreenTheme::ButtonOnHover);
    // from the briefing: back to it (the picks kept, or not); at the start: on to the mission
    bool start = ImGui::Button(s_crate          ? "Take"
                               : s_fromBriefing ? "Back to briefing"
                               : s_doneLabel    ? s_doneLabel
                                                : "Start mission",
                               ImVec2(220, ImGui::GetFrameHeight() * 1.3f));
    ImGui::PopStyleColor(2);
    // (Enter starts it, but not from the attachment menu)
    start = start || (!ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId) &&
                      (ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter)));
    // (automated tests: GP_GEAR_AUTOCLOSE=<frames> starts it after that many frames)
    if (const char* frames = getenv("GP_GEAR_AUTOCLOSE"))
    {
        static int shown = 0;
        start = start || ++shown > atoi(frames);
    }
    ImGui::SameLine();
    const bool keep = ImGui::Button(s_crate ? "Close the crate" : s_fromBriefing ? "Back without changes" : "Keep the mission's weapons",
                                    ImVec2(260, ImGui::GetFrameHeight() * 1.3f));
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
    GreenTheme::Pop();
    if (start || keep)
    {
        Close(start);
        s_doneLabel = nullptr;
        s_freeIconsNext = true; // (next frame: this one still draws them)
        s_selected = 0;
        s_pickTeam = 0;
        s_pendingId = -1;
        return;
    }
    // a soldier added to a team or taken back: the campaign does it (the
    // screen closed with its picks and opened again)
    if (s_pendingId >= 0 && s_rosterAssign)
    {
        const int id = s_pendingId, team = s_pendingTeam;
        s_pendingId = -1;
        s_rosterNote.clear();
        s_rosterAssign(id, team);
    }
    // an armory item bought (a stock campaign): the picks kept, the screen
    // opened again offering it
    if (s_armoryBought)
    {
        s_armoryBought = false;
        if (s_open && !s_crate)
        {
            AIGroup* group = s_group;
            const bool fromBriefing = s_fromBriefing;
            const int selected = s_selected;
            Close(true);
            s_startWith = s_lastLoadouts;
            Open(group, fromBriefing);
            s_startWith.clear();
            s_selected = std::min(selected, std::max(0, static_cast<int>(s_entries.size()) - 1));
        }
    }
}
} // namespace WeaponSelect
} // namespace Poseidon
