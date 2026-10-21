#include <Poseidon/UI/WeaponSelect.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/World.hpp>

// (Logging.hpp's DebugLog macro would collide with ImGui::DebugLog)
#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>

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
};

struct Entry
{
    int id = 0;       // the soldier's ID in the group
    std::string name; // "Sgt. Smith"
    std::string kit;  // "Rifleman"
    Slot slots[KindCount];
};

bool s_open = false;
OLink<AIGroup> s_group;
std::string s_side;
std::vector<Entry> s_entries;
bool s_savedGrab = false;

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

std::string Label(const std::string& weapon)
{
    if (weapon.empty())
    {
        return "None";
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

// Swaps the soldier's weapon `from` (null: none) for `to` ("": none). The new
// one gets as many magazines as he had for the old (each muzzle: a grenade
// launcher's rounds too; `fresh` when he had none for it), kept even past his
// inventory slots if the new magazines are bigger.
void Swap(EntityAI* ai, const WeaponType* from, const std::string& to, int fresh)
{
    const WeaponType* weapon = to.empty() ? nullptr : WeaponTypes.New(to.c_str());
    if (weapon == from)
    {
        return;
    }
    std::vector<int> counts;
    if (from)
    {
        counts.assign(from->_muzzles.Size(), 0);
        std::vector<RStringB> oldMagazines;
        for (int i = 0; i < ai->NMagazines(); i++)
        {
            const Magazine* magazine = ai->GetMagazine(i);
            int muzzle = 0;
            if (magazine && LoadsInto(from, magazine->_type, muzzle))
            {
                counts[muzzle]++;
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
        for (const auto& name : oldMagazines)
        {
            ai->RemoveMagazines(name);
        }
        ai->RemoveWeapon(from->GetName());
    }
    if (!weapon)
    {
        return;
    }
    ai->AddWeapon(weapon->GetName());
    for (int m = 0; m < weapon->_muzzles.Size(); m++)
    {
        const MuzzleType* muzzle = weapon->_muzzles[m];
        if (!muzzle || muzzle->_magazines.Size() == 0)
        {
            continue;
        }
        const MagazineType* magazine = muzzle->_typicalMagazine ? muzzle->_typicalMagazine.GetRef()
                                                                 : muzzle->_magazines[0].GetRef();
        const int kept = m < static_cast<int>(counts.size()) ? counts[m] : 0;
        const int count = kept > 0 ? kept : fresh;
        for (int i = 0; i < count; i++)
        {
            if (ai->AddMagazine(magazine->GetName()) < 0 && i < kept)
            {
                ai->AddMagazine(magazine->GetName(), true);
            }
        }
    }
}

void Close(bool apply)
{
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
            bool changed = false;
            for (int k = 0; k < KindCount; k++)
            {
                const Slot& slot = entry.slots[k];
                if (!slot.shown || slot.weapons[slot.choice] == slot.current)
                {
                    continue;
                }
                Swap(ai, WeaponIn(ai, Kinds[k].mask), slot.weapons[slot.choice], Kinds[k].magazines);
                changed = true;
                LOG_INFO(AI, "Weapon select: {} ({}) {}: {}", entry.name, entry.kit, Kinds[k].title,
                         slot.labels[slot.choice]);
            }
            if (changed)
            {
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
    s_open = false;
    s_entries.clear();
    if (GEngine)
    {
        GEngine->SetMouseGrab(s_savedGrab);
    }
}

// Fills a slot from the pool `list` (may be null) and his weapon `own`.
void FillSlot(Slot& slot, const ParamEntry* list, const WeaponType* own, bool optional)
{
    slot.current = own ? (const char*)own->GetName() : "";
    if (optional)
    {
        slot.weapons.push_back("");
    }
    bool inPool = slot.current.empty() && optional;
    for (int i = 0; list && list->IsArray() && i < list->GetSize(); i++)
    {
        const RStringB name = (*list)[i];
        if (!WeaponTypes.New(name))
        {
            continue;
        }
        inPool = inPool || stricmp(name, slot.current.c_str()) == 0;
        slot.weapons.push_back((const char*)name);
    }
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
    // nothing to choose: a soldier with no launcher in a kit class without any
    slot.shown = slot.weapons.size() > 1;
}
} // namespace

void Begin(AIGroup* group)
{
    if (!group || !GWorld || GWorld->GetMode() == GModeNetware || Glob.time.toFloat() > StartWindow ||
        getenv("GR_SKIP_WEAPON_SELECT")) // (automated tests)
    {
        return;
    }
    Person* player = GWorld->PlayerOn();
    if (!player || !WeaponIn(player, MaskSlotPrimary))
    {
        return; // an unarmed player picks no weapons
    }
    const AICenter* center = group->GetCenter();
    const char* side = center ? SideName(center->GetSide()) : nullptr;
    const ParamEntry* pools = Pars.FindEntry("CfgGRWeaponPools");
    const ParamEntry* sidePools = side && pools ? pools->FindEntry(side) : nullptr;
    if (!sidePools)
    {
        return;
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
            for (int k = 0; k < KindCount; k++)
            {
                FillSlot(entry.slots[k], pool->FindEntry(Kinds[k].pool), WeaponIn(person, Kinds[k].mask),
                         Kinds[k].optional);
            }
            entries.push_back(std::move(entry));
        }
    }
    if (entries.empty())
    {
        return;
    }
    s_entries = std::move(entries);
    s_group = group;
    s_side = side;
    s_open = true;
    if (GEngine)
    {
        s_savedGrab = GEngine->IsMouseGrabbed();
        GEngine->SetMouseGrab(false);
    }
    LOG_INFO(AI, "Weapon select: {} soldiers ({})", s_entries.size(), s_side);
}

bool IsOpen()
{
    return s_open;
}

void Draw()
{
    if (!s_open)
    {
        return;
    }
    if (!s_group)
    {
        Close(false);
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(900, 0), ImGuiCond_Always);
    ImGui::Begin("Weapon Select", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextDisabled("Choose each soldier's weapons. The mission starts when you are ready.");
    ImGui::Spacing();
    if (ImGui::BeginTable("squad", 2 + KindCount, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
    {
        ImGui::TableSetupColumn("Soldier", ImGuiTableColumnFlags_WidthStretch, 1.1f);
        ImGui::TableSetupColumn("Class", ImGuiTableColumnFlags_WidthFixed, 80);
        for (const SlotKind& kind : Kinds)
        {
            ImGui::TableSetupColumn(kind.title, ImGuiTableColumnFlags_WidthStretch, 1.0f);
        }
        ImGui::TableHeadersRow();
        for (size_t i = 0; i < s_entries.size(); i++)
        {
            Entry& entry = s_entries[i];
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(entry.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(entry.kit.c_str());
            for (int k = 0; k < KindCount; k++)
            {
                Slot& slot = entry.slots[k];
                ImGui::TableNextColumn();
                if (!slot.shown)
                {
                    ImGui::TextDisabled("-");
                    continue;
                }
                ImGui::PushID(static_cast<int>(i * KindCount + k));
                ImGui::SetNextItemWidth(-1);
                if (ImGui::BeginCombo("##weapon", slot.labels[slot.choice].c_str()))
                {
                    for (size_t w = 0; w < slot.labels.size(); w++)
                    {
                        const bool selected = static_cast<int>(w) == slot.choice;
                        if (ImGui::Selectable(slot.labels[w].c_str(), selected))
                        {
                            slot.choice = static_cast<int>(w);
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }
    ImGui::Spacing();
    bool start = ImGui::Button("Start mission", ImVec2(160, 0));
    start = start || ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
    ImGui::SameLine();
    const bool keep = ImGui::Button("Keep the mission's weapons", ImVec2(220, 0));
    ImGui::End();
    if (start || keep)
    {
        Close(start);
    }
}
} // namespace WeaponSelect
} // namespace Poseidon
