#include <Poseidon/World/EarlyLoad.hpp>

#include <Poseidon/AI/EntityAI.hpp>
#include <Poseidon/Core/Progress.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Graphics/Textures/TextureBank.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/World/Entities/Vehicles/Vehicle.hpp>
#include <Poseidon/World/Entities/Weapons/Weapons.hpp>
#include <Poseidon/World/World.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <unordered_set>

namespace Poseidon::EarlyLoad
{

namespace
{
constexpr float TexturesAtMostSeconds = 10; // (added to the mission's loading)
constexpr int WreckPartsAtMost = 160;

std::string Lower(const char* text)
{
    std::string s = text ? text : "";
    for (char& c : s)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// (never destroyed: at the program's end the vehicle types go first)
std::vector<Ref<EntityType>>& Held()
{
    static auto* held = new std::vector<Ref<EntityType>>;
    return *held;
}

double Seconds(std::chrono::steady_clock::time_point from)
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - from).count();
}
} // namespace

bool Enabled(What what, const char* without)
{
    const std::string list = Lower(without);
    if (list.find("all") != std::string::npos)
    {
        return false;
    }
    static const char* const names[] = {"textures", "wrecks", "screens", "ground"};
    return list.find(names[static_cast<int>(what)]) == std::string::npos;
}

bool Enabled(What what)
{
    static const std::string without = Lower(std::getenv("GHOSTPOINT_NO_EARLY"));
    return Enabled(what, without.c_str());
}

std::string ModelKey(const char* shapeName)
{
    std::string key = Lower(shapeName);
    if (const size_t slash = key.find_last_of("\\/"); slash != std::string::npos)
    {
        key.erase(0, slash + 1);
    }
    if (const size_t dot = key.rfind('.'); dot != std::string::npos)
    {
        key.resize(dot);
    }
    return key;
}

bool IsWreckPartOf(const char* name, const std::vector<std::string>& modelKeys)
{
    const std::string part = Lower(name);
    constexpr const char* Prefix = "gr_wreck_";
    const size_t skip = std::strlen(Prefix);
    if (part.compare(0, skip, Prefix) != 0)
    {
        return false;
    }
    return std::any_of(modelKeys.begin(), modelKeys.end(),
                       [&](const std::string& key)
                       {
                           return !key.empty() && part.size() > skip + key.size() + 1 &&
                                  part.compare(skip, key.size(), key) == 0 && part[skip + key.size()] == '_';
                       });
}

void Release()
{
    for (const Ref<EntityType>& type : Held())
    {
        type->VehicleRelease();
    }
    Held().clear();
}

void Models(World& world)
{
    Release();
    if (!Enabled(What::Wrecks))
    {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    std::vector<std::string> keys;
    for (int i = 0; i < world.NVehicles(); i++)
    {
        const EntityAI* vehicle = dynamic_cast<const EntityAI*>(world.GetVehicle(i));
        const LODShape* shape = vehicle ? vehicle->GetShape() : nullptr;
        if (!shape)
        {
            continue;
        }
        const std::string key = ModelKey(shape->GetName());
        if (std::find(keys.begin(), keys.end(), key) == keys.end())
        {
            keys.push_back(key);
        }
    }
    const ParamEntry& vehicles = Pars >> "CfgVehicles";
    for (int i = 0; i < vehicles.GetEntryCount() && static_cast<int>(Held().size()) < WreckPartsAtMost; i++)
    {
        const ParamEntry& entry = vehicles.GetEntry(i);
        if (!entry.IsClass() || !IsWreckPartOf(entry.GetName(), keys))
        {
            continue;
        }
        Ref<EntityType> type = VehicleTypes.New(entry.GetName());
        if (!type)
        {
            continue;
        }
        type->VehicleAddRef();
        Held().push_back(type);
        ProgressRefresh();
    }
    LOG_INFO(Core, "Early loading: {} wreck parts in {:.0f} ms", Held().size(), Seconds(start) * 1000);
}

void Textures(World& world)
{
    if (Enabled(What::Screens) && GEngine)
    {
        GEngine->PrepareScreenPrograms();
    }
    AbstractTextBank* bank = GEngine ? GEngine->TextBank() : nullptr;
    if (!bank || !Enabled(What::Textures))
    {
        return;
    }
    const auto start = std::chrono::steady_clock::now();
    // (what is nearest to the player first, in case there is no room or time for all)
    std::vector<std::pair<float, const Entity*>> order;
    const Object* viewer = world.CameraOn();
    for (int i = 0; i < world.NVehicles(); i++)
    {
        if (const Entity* vehicle = world.GetVehicle(i))
        {
            order.emplace_back(viewer ? viewer->Position().Distance2(vehicle->Position()) : 0.0f, vehicle);
        }
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });

    std::unordered_set<const void*> seen;
    int loaded = 0;
    bool room = true;
    auto add = [&](const LODShape* shape)
    {
        if (!shape || !seen.insert(shape).second)
        {
            return;
        }
        for (int l = 0; l < shape->NLevels() && room; l++)
        {
            const Shape* level = shape->Level(l);
            for (int t = 0; level && t < level->NTextures() && room; t++)
            {
                Texture* texture = level->GetTexture(t);
                if (texture && seen.insert(texture).second)
                {
                    room = bank->LoadAhead(texture) && Seconds(start) < TexturesAtMostSeconds;
                    loaded++;
                }
            }
        }
        ProgressRefresh();
    };
    for (const auto& [distance2, vehicle] : order)
    {
        add(vehicle->GetShape());
        if (const EntityAI* armed = dynamic_cast<const EntityAI*>(vehicle))
        {
            for (int w = 0; w < armed->NWeaponSystems(); w++)
            {
                if (const WeaponType* weapon = armed->GetWeaponSystem(w))
                {
                    add(weapon->_model.GetRef());
                }
            }
        }
        if (!room)
        {
            break;
        }
    }
    for (const Ref<EntityType>& part : Held())
    {
        if (room)
        {
            add(part->GetShape());
        }
    }
    LOG_INFO(Core, "Early loading: {} textures in {:.0f} ms{}", loaded, Seconds(start) * 1000,
             room ? "" : " (no more room or time)");
}

void GroundWanted(std::vector<Cell>& out, float x, float z, float toX, float toZ, float radius, float cell)
{
    out.clear();
    const float reach = radius + 0.7072f * cell; // (to a cell's corner)
    const int x0 = static_cast<int>(std::floor((std::min(x, toX) - reach) / cell));
    const int x1 = static_cast<int>(std::floor((std::max(x, toX) + reach) / cell));
    const int z0 = static_cast<int>(std::floor((std::min(z, toZ) - reach) / cell));
    const int z1 = static_cast<int>(std::floor((std::max(z, toZ) + reach) / cell));
    for (int i = x0; i <= x1; i++)
    {
        for (int j = z0; j <= z1; j++)
        {
            const float cx = (i + 0.5f) * cell, cz = (j + 0.5f) * cell;
            const float here = (cx - x) * (cx - x) + (cz - z) * (cz - z);
            const float there = (cx - toX) * (cx - toX) + (cz - toZ) * (cz - toZ);
            if (std::min(here, there) <= reach * reach)
            {
                out.push_back({i, j, there});
            }
        }
    }
    std::sort(out.begin(), out.end(), [](const Cell& a, const Cell& b) { return a.distance2 < b.distance2; });
}

void Ahead(float& x, float& z, float speedX, float speedZ, float seconds, float most)
{
    float dx = speedX * seconds, dz = speedZ * seconds;
    const float far = std::sqrt(dx * dx + dz * dz);
    if (far > most)
    {
        dx *= most / far;
        dz *= most / far;
    }
    x += dx;
    z += dz;
}

} // namespace Poseidon::EarlyLoad
