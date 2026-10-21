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

struct Entry
{
    int slot = 0;            // the soldier's ID in the group
    std::string name;        // "Sgt. Smith"
    std::string kit;         // "Rifleman"
    std::string current;     // his primary weapon now
    std::vector<std::string> weapons; // choices: his own first when not in the pool
    std::vector<std::string> labels;  // their display names
    int choice = 0;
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

const WeaponType* PrimaryWeapon(const EntityAI* ai)
{
    for (int i = 0; i < ai->NWeaponSystems(); i++)
    {
        const WeaponType* weapon = ai->GetWeaponSystem(i);
        if (weapon && (weapon->_weaponType & MaskSlotPrimary) != 0)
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

// Swaps the soldier's primary weapon `from` for `to`: as many magazines for the
// new one as he had for the old (each muzzle: a grenade launcher's rounds
// too; three when the old weapon had none for it).
void Swap(EntityAI* ai, const WeaponType* from, const char* to)
{
    const WeaponType* weapon = WeaponTypes.New(to);
    if (!weapon || weapon == from)
    {
        return;
    }
    std::vector<int> counts(from->_muzzles.Size(), 0);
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
        int count = m < static_cast<int>(counts.size()) ? counts[m] : 0;
        if (count == 0)
        {
            count = m == 0 ? 4 : 3;
        }
        for (int i = 0; i < count; i++)
        {
            // (a swap keeps his ammunition: past his slots if the new magazines are bigger)
            if (ai->AddMagazine(magazine->GetName()) < 0)
            {
                ai->AddMagazine(magazine->GetName(), true);
            }
        }
    }
    ai->AutoReloadAll();
    for (int i = 0; i < ai->NMagazineSlots(); i++)
    {
        if (ai->GetMagazineSlot(i)._weapon == weapon)
        {
            ai->SelectWeapon(i);
            break;
        }
    }
}

void Close(bool apply)
{
    if (apply && s_group)
    {
        for (const Entry& entry : s_entries)
        {
            AIUnit* unit = s_group->UnitWithID(entry.slot);
            if (!Alive(unit) || entry.weapons[entry.choice] == entry.current)
            {
                continue;
            }
            EntityAI* ai = unit->GetPerson();
            if (const WeaponType* from = PrimaryWeapon(ai))
            {
                Swap(ai, from, entry.weapons[entry.choice].c_str());
                LOG_INFO(AI, "Weapon select: {} ({}) takes the {}", entry.name, entry.kit,
                         entry.labels[entry.choice]);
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
} // namespace

void Begin(AIGroup* group)
{
    if (!group || !GWorld || GWorld->GetMode() == GModeNetware || Glob.time.toFloat() > StartWindow)
    {
        return;
    }
    Person* player = GWorld->PlayerOn();
    if (!player || !PrimaryWeapon(player))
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
            const WeaponType* primary = PrimaryWeapon(person);
            const ParamEntry* kit = person->GetType()->GetParamEntry().FindEntry("grKitClass");
            if (!primary || !kit)
            {
                continue;
            }
            const RStringB kitName = *kit;
            const ParamEntry* pool = sidePools->FindEntry(kitName);
            const ParamEntry* list = pool ? pool->FindEntry("weapons") : nullptr;
            if (!list || !list->IsArray())
            {
                continue;
            }
            Entry entry;
            entry.slot = id;
            entry.name = (const char*)person->GetInfo()._name;
            entry.kit = (const char*)kitName;
            entry.current = (const char*)primary->GetName();
            bool inPool = false;
            for (int i = 0; i < list->GetSize(); i++)
            {
                const RStringB name = (*list)[i];
                if (!WeaponTypes.New(name))
                {
                    continue;
                }
                inPool = inPool || stricmp(name, primary->GetName()) == 0;
                entry.weapons.push_back((const char*)name);
            }
            if (!inPool)
            {
                entry.weapons.insert(entry.weapons.begin(), entry.current);
            }
            for (size_t i = 0; i < entry.weapons.size(); i++)
            {
                entry.labels.push_back(Label(entry.weapons[i]));
                if (stricmp(entry.weapons[i].c_str(), entry.current.c_str()) == 0)
                {
                    entry.choice = static_cast<int>(i);
                }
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
    ImGui::SetNextWindowSize(ImVec2(620, 0), ImGuiCond_Always);
    ImGui::Begin("Weapon Select", nullptr,
                 ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::TextDisabled("Choose each soldier's weapon. The mission starts when you are ready.");
    ImGui::Spacing();
    if (ImGui::BeginTable("squad", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerH))
    {
        ImGui::TableSetupColumn("Soldier", ImGuiTableColumnFlags_WidthStretch, 1.2f);
        ImGui::TableSetupColumn("Class", ImGuiTableColumnFlags_WidthFixed, 90);
        ImGui::TableSetupColumn("Weapon", ImGuiTableColumnFlags_WidthStretch, 1.6f);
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
            ImGui::TableNextColumn();
            ImGui::PushID(static_cast<int>(i));
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##weapon", entry.labels[entry.choice].c_str()))
            {
                for (size_t w = 0; w < entry.labels.size(); w++)
                {
                    const bool selected = static_cast<int>(w) == entry.choice;
                    if (ImGui::Selectable(entry.labels[w].c_str(), selected))
                    {
                        entry.choice = static_cast<int>(w);
                    }
                }
                ImGui::EndCombo();
            }
            ImGui::PopID();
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
