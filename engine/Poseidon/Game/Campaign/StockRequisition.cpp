#include <Poseidon/Game/Campaign/StockRequisition.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/SquadControl.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Common/GamePaths.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Game/Campaign/CampaignModel.hpp>
#include <Poseidon/UI/OptionsUICommon.hpp>
#include <Poseidon/World/Entities/Infantry/Person.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Airplane.hpp>
#include <Poseidon/World/Entities/Vehicles/Air/Helicopter.hpp>
#include <Poseidon/World/Entities/Vehicles/Ground/Car.hpp>
#include <Poseidon/World/Entities/Vehicles/Ground/Tank.hpp>
#include <Poseidon/World/World.hpp>

#ifdef DebugLog
#undef DebugLog
#endif
#include <imgui.h>
#include <Poseidon/UI/GreenTheme.hpp>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace Poseidon
{
namespace StockRequisition
{
namespace
{
constexpr int WonReward = 60;
constexpr int ManKill = 5, CarKill = 15, StaticKill = 10, ArmourKill = 40, AirKill = 50;
constexpr int ManLost = 25;

// one campaign's: what each mission earned the last time it was played, which
// were won, what was spent and bought
struct State
{
    std::string campaign;
    std::map<std::string, int> earned;
    std::vector<std::string> won;
    int spent = 0;
    std::vector<std::string> unlocked;
};
State s_state;

// the running mission's tally
std::string s_mission;
float s_missionTime = 0;
int s_kills = 0, s_killPoints = 0, s_lost = 0;
// the last mission's, for the gear screen: its points and why
std::string s_lastLine;

std::filesystem::path SavePath(const std::string& campaign)
{
    return std::filesystem::path(GamePaths::Instance().UserContentDir()) / "campaign" /
           ("stock_" + campaign + ".gpr");
}

void Load(const std::string& campaign)
{
    if (s_state.campaign == campaign)
    {
        return;
    }
    s_state = State();
    s_state.campaign = campaign;
    std::ifstream in(SavePath(campaign), std::ios::binary);
    std::string line;
    while (std::getline(in, line))
    {
        std::istringstream words(line);
        std::string key;
        words >> key;
        if (key == "earned")
        {
            std::string mission;
            int points = 0;
            if (words >> mission >> points)
            {
                s_state.earned[mission] = points;
            }
        }
        else if (key == "won")
        {
            std::string mission;
            if (words >> mission)
            {
                s_state.won.push_back(mission);
            }
        }
        else if (key == "spent")
        {
            words >> s_state.spent;
        }
        else if (key == "unlocked")
        {
            std::string id;
            if (words >> id)
            {
                s_state.unlocked.push_back(id);
            }
        }
    }
}

void Save()
{
    const auto path = SavePath(s_state.campaign);
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    for (const auto& [mission, points] : s_state.earned)
    {
        out << "earned " << mission << " " << points << "\n";
    }
    for (const std::string& mission : s_state.won)
    {
        out << "won " << mission << "\n";
    }
    out << "spent " << s_state.spent << "\n";
    for (const std::string& id : s_state.unlocked)
    {
        out << "unlocked " << id << "\n";
    }
}

int Points()
{
    int total = 0;
    for (const auto& [mission, points] : s_state.earned)
    {
        total += points;
    }
    return std::max(0, total - s_state.spent);
}

// the dynamic campaign's rules, given this campaign's purchases
const Campaign::CampaignState& AsCampaign()
{
    static Campaign::CampaignState state;
    state.unlocked = s_state.unlocked;
    state.requisition = Points();
    return state;
}

std::string CannotBuy(const Campaign::ArmoryItem& item)
{
    const auto owned = [](const std::string& id)
    { return std::find(s_state.unlocked.begin(), s_state.unlocked.end(), id) != s_state.unlocked.end(); };
    if (owned(item.id))
    {
        return "bought";
    }
    if (!item.needs.empty() && !owned(item.needs))
    {
        for (const Campaign::ArmoryItem& first : Campaign::Armory())
        {
            if (first.id == item.needs)
            {
                return "needs " + first.name + " first";
            }
        }
        return "needs " + item.needs + " first";
    }
    // (as the campaign's sites held: missions won)
    const int won = static_cast<int>(s_state.won.size());
    if (won < item.sitesHeld)
    {
        return "needs " + std::to_string(item.sitesHeld) + (item.sitesHeld == 1 ? " mission" : " missions") + " won";
    }
    if (Points() < item.cost)
    {
        return "needs " + std::to_string(item.cost) + " points";
    }
    return "";
}

AIGroup* PlayerGroup()
{
    Person* player = GWorld ? GWorld->PlayerOn() : nullptr;
    AIUnit* unit = player ? player->Brain() : nullptr;
    return unit ? unit->GetGroup() : nullptr;
}

int KillValue(const EntityAI* killed)
{
    if (dyn_cast<const Person>(killed))
    {
        return ManKill;
    }
    if (dyn_cast<const Helicopter>(killed) || dyn_cast<const Airplane>(killed))
    {
        return AirKill;
    }
    if (dyn_cast<const Tank>(killed))
    {
        return killed->GetType()->GetFuelCapacity() <= 0 ? StaticKill : ArmourKill;
    }
    if (dyn_cast<const Car>(killed))
    {
        return CarKill;
    }
    return 0; // (a building, a crate)
}
} // namespace

bool Active()
{
    return CurrentCampaign.GetLength() > 0 && Squad::IsStockMission() && GWorld && GWorld->GetMode() == GModeArcade;
}

void Update()
{
    if (!Active())
    {
        return;
    }
    Load(static_cast<const char*>(CurrentCampaign));
    const std::string mission = static_cast<const char*>(CurrentMission);
    const float now = Glob.time.toFloat();
    if (mission != s_mission || now < s_missionTime)
    {
        s_mission = mission;
        s_kills = s_killPoints = s_lost = 0;
    }
    s_missionTime = now;
}

void OnDestroyed(EntityAI* killed, EntityAI* killer)
{
    if (!killed || !Active())
    {
        return;
    }
    AIGroup* squad = PlayerGroup();
    if (!squad)
    {
        return;
    }
    // one of his squad lost (not he: his death ends the mission)
    AIUnit* killedUnit = killed->CommanderUnit();
    Person* player = GWorld->PlayerOn();
    if (dyn_cast<Person>(killed) && killedUnit && killedUnit->GetGroup() == squad && killed != player)
    {
        s_lost++;
        return;
    }
    AIUnit* killerUnit = killer ? killer->CommanderUnit() : nullptr;
    if (!killerUnit || killerUnit->GetGroup() != squad || killer == killed)
    {
        return;
    }
    const AICenter* center = squad->GetCenter();
    const int value = KillValue(killed);
    if (center && center->IsEnemy(killed->KillSide()))
    {
        s_kills++;
        s_killPoints += value;
    }
    else if (center && value > 0 && killed->KillSide() == center->GetSide())
    {
        s_lost++; // (a friendly his squad killed)
    }
}

void MissionEnded(bool won)
{
    if (CurrentCampaign.GetLength() == 0 || !Squad::IsStockMission())
    {
        return;
    }
    Load(static_cast<const char*>(CurrentCampaign));
    const std::string mission = static_cast<const char*>(CurrentMission);
    if (mission.empty())
    {
        return;
    }
    const int points = (won ? WonReward : 0) + s_killPoints - ManLost * s_lost;
    s_state.earned[mission] = points;
    if (won && std::find(s_state.won.begin(), s_state.won.end(), mission) == s_state.won.end())
    {
        s_state.won.push_back(mission);
    }
    Save();
    char line[200];
    std::snprintf(line, sizeof(line), "Last mission (%s): %+d  (%s, %d enemy killed: %+d, %d of the squad lost: %+d)",
                  mission.c_str(), points, won ? "won: +60" : "not won", s_kills, s_killPoints, s_lost,
                  -ManLost * s_lost);
    s_lastLine = line;
    LOG_INFO(Mission, "Stock requisition: {} {} points ({} kills, {} lost), {} to spend", mission, points, s_kills,
             s_lost, Points());
    s_kills = s_killPoints = s_lost = 0;
}

bool WeaponAllowed(const char* weaponClass)
{
    return Campaign::WeaponAllowed(AsCampaign(), weaponClass ? weaponClass : "");
}

bool OptionAllowed(const char* kit, const char* label, bool pistol)
{
    return Campaign::OptionAllowed(AsCampaign(), label ? label : "", kit ? kit : "", pistol);
}

bool KitAllowed(const char* kit)
{
    return Campaign::KitAllowed(AsCampaign(), kit ? kit : "");
}

bool DrawArmory()
{
    if (!Active())
    {
        return false;
    }
    Load(static_cast<const char*>(CurrentCampaign));
    bool bought = false;
    ImGui::Spacing();
    if (!ImGui::CollapsingHeader(("REQUISITION (" + std::to_string(Points()) + " points)").c_str()))
    {
        return false;
    }
    if (!s_lastLine.empty())
    {
        ImGui::PushTextWrapPos();
        ImGui::TextColored(ImColor(GreenTheme::Dim), "%s", s_lastLine.c_str());
        ImGui::PopTextWrapPos();
    }
    ImGui::TextColored(ImColor(GreenTheme::Dim),
                       "A mission won +60, each enemy your squad kills +5 to +50, each man of it lost -25.");
    for (const Campaign::ArmoryItem& item : Campaign::Armory())
    {
        ImGui::PushID(item.id.c_str());
        const std::string why = CannotBuy(item);
        const bool owned = why == "bought";
        ImGui::TextColored(ImColor(owned ? GreenTheme::Accent : GreenTheme::Ink), "%s", item.name.c_str());
        ImGui::SameLine();
        if (owned)
        {
            ImGui::TextColored(ImColor(GreenTheme::Accent), "(in the kit)");
        }
        else if (why.empty())
        {
            if (ImGui::SmallButton(("Requisition: " + std::to_string(item.cost)).c_str()))
            {
                s_state.spent += item.cost;
                s_state.unlocked.push_back(item.id);
                Save();
                bought = true;
                LOG_INFO(Mission, "Stock requisition: {} bought ({} left)", item.id, Points());
            }
        }
        else
        {
            ImGui::TextColored(ImColor(GreenTheme::Dim), "%d (%s)", item.cost, why.c_str());
        }
        ImGui::PushTextWrapPos();
        ImGui::TextColored(ImColor(GreenTheme::Dim), "%s", item.description.c_str());
        ImGui::PopTextWrapPos();
        ImGui::PopID();
    }
    return bought;
}
} // namespace StockRequisition
} // namespace Poseidon
