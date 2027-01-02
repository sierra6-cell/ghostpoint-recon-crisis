#pragma once
#include <algorithm>
#include <string>
#include <vector>
// What an engineer can mend on a damaged vehicle (the owner 2027-01-02): simple
// things by himself (a thrown track, parts the vehicle carries a spare of), the
// rest only with a repair vehicle near. The rules alone, without the game.

namespace Poseidon::FieldRepair
{
enum class Part
{
    TrackL, TrackR,
    WheelLF, WheelRF, WheelLM, WheelRM, WheelR2, WheelLB, WheelRB,
    GunnerSight, CommanderSight, IrCommander, IrGunner, FuelTank,
    // (a repair vehicle's work)
    Engine, Transmission, Turret, TurretRing, Gun, Mantle, CommanderGun, Autoloader, Citv, PilotSight, MainRotor,
    TailRotor, Avionics, Hull,
    Count
};
// The parts a vehicle carries spares of.
enum class Spare
{
    None, // nothing needed but his tools
    TrackLinks,
    Wheel,
    Sight,
    Lamp,
    Count
};
constexpr int SpareKinds = int(Spare::Count);

struct Fault
{
    Part part = Part::Hull;
    Spare spare = Spare::None;
    bool simple = false; // mended in the field
    float seconds = 60;
};

// A part worn below this still does its work; from Broken on it is gone.
constexpr float Worth = 0.4f, Broken = 0.9f;
constexpr float TruckWithin = 50; // m from the vehicle to the repair vehicle

inline const char* PartName(Part part)
{
    static const char* const names[] = {
        "left track", "right track", "left front wheel", "right front wheel", "left middle wheel", "right middle wheel",
        "right second wheel", "left rear wheel", "right rear wheel", "gunner's sight", "commander's sight",
        "commander's infrared light", "gunner's infrared light", "leaking fuel tank", "engine", "transmission", "turret",
        "turret ring", "gun", "gun mounting", "commander's machine gun", "autoloader", "commander's thermal viewer",
        "pilot's sight", "main rotor", "tail rotor", "electronics", "hull"};
    static_assert(std::size(names) == size_t(Part::Count));
    return part < Part::Count ? names[int(part)] : "";
}

inline const char* SpareName(Spare spare)
{
    static const char* const names[] = {"", "track links", "wheels", "sights", "lamps"};
    static_assert(std::size(names) == size_t(SpareKinds));
    return names[int(spare)];
}

// The fault of `part` damaged by `damage` (0..1).
inline Fault FaultOf(Part part, float damage)
{
    const bool gone = damage >= Broken;
    switch (part)
    {
        // (thrown: links to join it again; only loosened: tightened)
        case Part::TrackL:
        case Part::TrackR: return {part, gone ? Spare::TrackLinks : Spare::None, true, gone ? 90.f : 40.f};
        case Part::WheelLF: case Part::WheelRF: case Part::WheelLM: case Part::WheelRM: case Part::WheelR2:
        case Part::WheelLB: case Part::WheelRB: return {part, Spare::Wheel, true, 60};
        case Part::GunnerSight:
        case Part::CommanderSight: return {part, Spare::Sight, true, 45};
        case Part::IrCommander:
        case Part::IrGunner: return {part, Spare::Lamp, true, 30};
        case Part::FuelTank: return {part, Spare::None, true, 40};
        case Part::Engine:
        case Part::Transmission:
        case Part::MainRotor: return {part, Spare::None, false, 90};
        default: return {part, Spare::None, false, 60};
    }
}

// How many of each spare a vehicle sets out with.
inline int SparesCarried(Spare spare, bool tracked, bool heavy)
{
    switch (spare)
    {
        case Spare::TrackLinks: return tracked ? 2 : 0;
        case Spare::Wheel: return tracked ? 0 : heavy ? 2 : 1;
        case Spare::Sight: return heavy ? 1 : 0;
        case Spare::Lamp: return heavy ? 1 : 0;
        default: return 0;
    }
}

// Whether he can mend it with what the vehicle still has.
inline bool InField(const Fault& fault, const int (&spares)[SpareKinds])
{
    return fault.simple && (fault.spare == Spare::None || spares[int(fault.spare)] > 0);
}

// Everything put right with a repair vehicle's crew and parts: how long (s).
inline float OverhaulSeconds(const std::vector<Fault>& faults)
{
    float sum = 0;
    for (const Fault& f : faults)
    {
        sum += f.seconds * 0.7f; // (more hands at it, the right tools)
    }
    return std::clamp(sum, 30.0f, 180.0f);
}

// "the engine, the turret ring" of those he can't mend alone ("": none).
inline std::string NeedsTruck(const std::vector<Fault>& faults, const int (&spares)[SpareKinds])
{
    std::string text;
    for (const Fault& f : faults)
    {
        if (!InField(f, spares))
        {
            text += std::string(text.empty() ? "the " : ", the ") + PartName(f.part) +
                    (f.simple ? std::string(" (no spare ") + SpareName(f.spare) + " left)" : "");
        }
    }
    return text;
}
} // namespace Poseidon::FieldRepair
