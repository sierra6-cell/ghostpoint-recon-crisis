#include <Poseidon/AI/FieldRepair.hpp>

#include <Poseidon/AI/AI.hpp>
#include <Poseidon/AI/FirstAid.hpp>
#include <Poseidon/AI/UnderFire.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Logging/Logging.hpp>
#include <Poseidon/Game/Commands/GameStateExt.hpp>
#include <Poseidon/Game/UiActions.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/UI/InGame/InGameUI.hpp>
#include <Poseidon/UI/InGame/InGameUIImpl.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/World.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Poseidon::FieldRepair
{
namespace
{
constexpr int Everything = -1, LookOver = -2; // (an action's param besides a Part)
constexpr float Beside = 2.5f;                // m from its sides
constexpr float OrderEvery = 6, WorkMoveEvery = 3, GiveUpAfter = 120;

struct Job
{
    OLink<Man> man;
    OLink<Transport> vehicle;
    int what = LookOver;  // a Part, or Everything
    bool working = false; // at it
    float left = 0, total = 1;
    float since = 0, nextOrder = 0, nextMove = 0;
    Vector3 at = VZero; // (where the vehicle stood)
};
std::vector<Job> s_jobs;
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
        state->VarSet("gpfixman", GameValueExt(static_cast<Object*>(man)));
        state->Execute(script.c_str());
    }
}

bool Fit(const Man* man)
{
    const AIUnit* unit = man ? man->Brain() : nullptr;
    return unit && unit->GetLifeState() == AIUnit::LSAlive && !man->IsDammageDestroyed() && unit->IsFreeSoldier();
}

bool ByPlayer(const Man* man)
{
    return GWorld && GWorld->PlayerOn() == man;
}

std::string Name(const Transport* vehicle)
{
    return static_cast<const char*>(vehicle->GetType()->GetDisplayName());
}

// How far `pos` is outside the vehicle's own box, along the ground.
float OffSide(const Transport* vehicle, Vector3Par pos)
{
    const LODShapeWithShadow* shape = vehicle->GetShape();
    if (!shape)
    {
        return vehicle->Position().Distance(pos);
    }
    const Vector3 p = vehicle->PositionWorldToModel(pos);
    const float dx = std::max({shape->Min().X() - p.X(), p.X() - shape->Max().X(), 0.0f});
    const float dz = std::max({shape->Min().Z() - p.Z(), p.Z() - shape->Max().Z(), 0.0f});
    return std::hypot(dx, dz);
}

// Where he works at it: beside the part.
Vector3 WorkPlace(const Transport* vehicle, int what, Vector3Par from)
{
    const LODShapeWithShadow* shape = vehicle->GetShape();
    if (!shape)
    {
        return vehicle->Position();
    }
    const Vector3 lo = shape->Min(), hi = shape->Max();
    float side = vehicle->PositionWorldToModel(from).X() < (lo.X() + hi.X()) / 2 ? -1.0f : 1.0f, along = 0.5f;
    switch (Part(std::max(what, 0)))
    {
        case Part::TrackL: case Part::WheelLM: side = what < 0 ? side : -1.0f; break;
        case Part::WheelLF: side = -1, along = 0.8f; break;
        case Part::WheelLB: side = -1, along = 0.2f; break;
        case Part::TrackR: case Part::WheelRM: side = 1; break;
        case Part::WheelRF: side = 1, along = 0.8f; break;
        case Part::WheelR2: side = 1, along = 0.6f; break;
        case Part::WheelRB: side = 1, along = 0.2f; break;
        case Part::Engine: case Part::Transmission: along = 0.15f; break;
        default: break;
    }
    return vehicle->PositionModelToWorld(
        Vector3(side < 0 ? lo.X() - 1.0f : hi.X() + 1.0f, 0, lo.Z() + along * (hi.Z() - lo.Z())));
}

bool Mendable(const Transport* vehicle)
{
    return vehicle && !vehicle->IsDammageDestroyed() && !vehicle->BeyondRepair();
}

Transport* TruckNear(const Transport* vehicle, AICenter* center)
{
    for (int i = 0; GWorld && i < GWorld->NVehicles(); i++)
    {
        Transport* truck = dyn_cast<Transport>(GWorld->GetVehicle(i));
        if (truck && truck != vehicle && !truck->IsDammageDestroyed() && truck->GetRepairCargo() > 0 &&
            truck->Position().Distance2(vehicle->Position()) < Square(TruckWithin) &&
            !(center && center->IsEnemy(truck->GetTargetSide())))
        {
            return truck;
        }
    }
    return nullptr;
}

AICenter* CenterOf(const Man* man)
{
    AIUnit* unit = man ? man->Brain() : nullptr;
    return unit && unit->GetGroup() ? unit->GetGroup()->GetCenter() : nullptr;
}

bool AtWork(const Man* man)
{
    return std::any_of(s_jobs.begin(), s_jobs.end(), [&](const Job& j) { return j.man == man; });
}

bool BeingMended(const Transport* vehicle)
{
    return std::any_of(s_jobs.begin(), s_jobs.end(), [&](const Job& j) { return j.vehicle == vehicle; });
}

// The next thing he can do there: what he can mend alone, then the rest with
// the repair vehicle (one near: all of it at once). LookOver: nothing.
int NextWork(Transport* vehicle, AICenter* center)
{
    const std::vector<Fault> faults = vehicle->Faults();
    if (faults.empty() || !Mendable(vehicle))
    {
        return LookOver;
    }
    const auto& spares = vehicle->Spares();
    const bool all = std::all_of(faults.begin(), faults.end(), [&](const Fault& f) { return InField(f, spares); });
    if (!all && TruckNear(vehicle, center))
    {
        return Everything;
    }
    for (const Fault& f : faults)
    {
        if (InField(f, spares))
        {
            return int(f.part);
        }
    }
    return LookOver;
}

std::string What(int what)
{
    return what == Everything ? "everything" : std::string("the ") + PartName(Part(what));
}

// What is left that wants a repair vehicle, as a hint's end.
std::string Rest(Transport* vehicle)
{
    const std::string rest = NeedsTruck(vehicle->Faults(), vehicle->Spares());
    return rest.empty() ? "" : "Still to do with a repair vehicle within 50 m: " + rest + ".";
}

AIUnit* EngineerOf(AIGroup* group, Vector3Par at)
{
    AIUnit* best = nullptr;
    float nearest = 1e9f;
    for (int id = 1; group && id <= MAX_UNITS_PER_GROUP; id++)
    {
        AIUnit* unit = group->UnitWithID(id);
        const Man* man = unit ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
        if (!Fit(man) || unit->IsAnyPlayer() || !man->IsEngineer() || AtWork(man))
        {
            continue;
        }
        const float d = man->Position().Distance2(at);
        if (d < nearest)
        {
            nearest = d;
            best = unit;
        }
    }
    return best;
}

void Begin(Man* man, Transport* vehicle, int what)
{
    Job job;
    job.man = man;
    job.vehicle = vehicle;
    job.what = what;
    job.since = Now();
    job.at = vehicle->Position();
    s_jobs.push_back(job);
}

bool Stirred()
{
    for (UserAction a : {UAMoveForward, UAMoveBack, UAMoveFastForward, UAMoveSlowForward, UAMoveLeft, UAMoveRight,
                         UATurnLeft, UATurnRight})
    {
        if (InputSubsystem::Instance().GetAction(a) > 0.1f)
        {
            return true;
        }
    }
    return false;
}

void Done(const Job& job, Man* man, Transport* vehicle)
{
    LOG_INFO(AI, "Field repair: {} mended {} of {}", (const char*)man->GetDebugName(), What(job.what),
             (const char*)vehicle->GetDebugName());
    if (job.what == Everything)
    {
        if (Transport* truck = TruckNear(vehicle, CenterOf(man)))
        {
            truck->LoadRepairCargo(-std::min(truck->GetRepairCargo(), vehicle->GetType()->GetCost() * 0.1f));
        }
        vehicle->Repair(1);
        return;
    }
    vehicle->UseSpare(Part(job.what));
    vehicle->SetPartHit(Part(job.what), 0);
}

// One man's job goes on by `dt` s; false: it is over.
bool Step(Job& job, float dt)
{
    Man* man = job.man;
    Transport* vehicle = job.vehicle;
    const float now = Now();
    if (!Fit(man) || !vehicle)
    {
        return false;
    }
    const bool player = ByPlayer(man);
    const bool ours = player || (man->Brain()->GetGroup() && man->Brain()->GetGroup()->IsAnyPlayerGroup());
    auto over = [&](const std::string& why)
    {
        if (ours)
        {
            Hint((player ? "" : FirstAid::NameOf(man) + ": ") + why);
        }
        return false;
    };
    if (!Mendable(vehicle))
    {
        return over(Name(vehicle) + " is past mending.");
    }
    if (!player && man->Brain()->IsAnyPlayer())
    {
        return false;
    }
    if (vehicle->Position().Distance2(job.at) > Square(3.0f) || vehicle->Speed().SquareSize() > Square(1.0f))
    {
        return over(Name(vehicle) + " has moved off.");
    }
    if (!job.working)
    {
        const float off = OffSide(vehicle, man->Position());
        const Vector3 place = WorkPlace(vehicle, job.what, man->Position());
        if (!player && (off > Beside || (place.DistanceXZ2(man->Position()) > Square(2.5f) && now - job.since < 20)))
        {
            if (now - job.since > GiveUpAfter)
            {
                return over("can't reach " + Name(vehicle) + ".");
            }
            if (now >= job.nextOrder)
            {
                char at[96];
                std::snprintf(at, sizeof at, "gpfixman doMove [%.1f,%.1f,0]", place.X(), place.Z());
                Script(man, at);
                job.nextOrder = now + OrderEvery;
            }
            return true;
        }
        job.working = true;
        job.total = 0;
        if (!player)
        {
            Script(man, "doStop gpfixman");
        }
        Script(man, "gpfixman playMove \"CombatToMedic\"");
        job.nextMove = now + WorkMoveEvery;
    }
    if (player && now - job.since > 1 && Stirred()) // (not for the last step to it)
    {
        return over("You leave off: it will have to be begun again.");
    }
    if (OffSide(vehicle, man->Position()) > Beside + 1.5f)
    {
        return over("too far from " + Name(vehicle) + ": the work is left off.");
    }
    if (vehicle->IsBurning())
    {
        return over(Name(vehicle) + " is on fire: keep off till it is out.");
    }
    if (now >= job.nextMove)
    {
        Script(man, "gpfixman playMove \"Medic\"");
        job.nextMove = now + WorkMoveEvery;
    }
    if (job.total <= 0)
    {
        const std::vector<Fault> faults = vehicle->Faults();
        if (job.what == Everything)
        {
            job.total = OverhaulSeconds(faults);
        }
        for (const Fault& f : faults)
        {
            if (int(f.part) == job.what && InField(f, vehicle->Spares()))
            {
                job.total = f.seconds;
            }
        }
        if (job.total <= 0 || faults.empty())
        {
            return false; // (seen to already)
        }
        job.left = job.total;
    }
    if (job.what == Everything && !TruckNear(vehicle, CenterOf(man)))
    {
        return over("the repair vehicle is gone: it must stay within 50 m.");
    }
    // (slower under fire)
    job.left -= dt / (1 + UnderFire::SuppressionOf(man));
    if (job.left > 0)
    {
        return true;
    }
    Done(job, man, vehicle);
    std::string told = Name(vehicle) + ": " + What(job.what) + (job.what == Everything ? " put right." : " mended.");
    // a man of the squad goes on to the next thing he can do
    job.what = player ? LookOver : NextWork(vehicle, CenterOf(man));
    job.total = 0;
    const bool more = job.what != LookOver;
    if (const std::string rest = more ? "" : Rest(vehicle); !rest.empty())
    {
        told += " " + rest;
    }
    if (ours)
    {
        Hint((player ? "" : FirstAid::NameOf(man) + ": ") + told);
    }
    return more;
}

void Release(const Job& job)
{
    Man* man = job.man;
    if (!Fit(man))
    {
        return;
    }
    if (job.working)
    {
        Script(man, "gpfixman playMove \"MedicToCombat\"");
    }
    if (!man->Brain()->IsAnyPlayer())
    {
        Script(man, "gpfixman doFollow (leader gpfixman)");
    }
}
} // namespace

void Update()
{
    const float now = Now();
    if (now < s_last)
    {
        s_jobs.clear(); // (a mission begun, a save loaded)
    }
    const float dt = std::clamp(now - s_last, 0.0f, 1.0f);
    s_last = now;
    for (size_t i = 0; i < s_jobs.size();)
    {
        if (Step(s_jobs[i], dt))
        {
            i++;
            continue;
        }
        Release(s_jobs[i]);
        s_jobs.erase(s_jobs.begin() + i);
    }
}

void AddActions(Transport* vehicle, UIActions& actions, AIUnit* unit, bool now)
{
    Man* man = unit && unit->IsFreeSoldier() ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
    if (!man || !Mendable(vehicle) || !vehicle->IsLocal() || BeingMended(vehicle) ||
        vehicle->Speed().SquareSize() > Square(0.5f) || OffSide(vehicle, man->Position()) > (now ? Beside : 50.0f))
    {
        return;
    }
    AICenter* center = CenterOf(man);
    if (center && center->IsEnemy(vehicle->GetTargetSide()))
    {
        return;
    }
    if (!man->IsEngineer())
    {
        if (unit->IsPlayer() && CanSend(unit->GetGroup(), vehicle))
        {
            actions.Add(ATCallEngineer, vehicle, 0.53f, 0, true, false);
        }
        return;
    }
    const std::vector<Fault> faults = vehicle->Faults();
    if (faults.empty() || AtWork(man))
    {
        return;
    }
    const auto& spares = vehicle->Spares();
    int fixable = 0;
    for (const Fault& f : faults)
    {
        if (InField(f, spares))
        {
            actions.Add(ATRepairPart, vehicle, 0.56f - 0.001f * int(f.part), int(f.part), fixable++ == 0, true);
        }
    }
    if (TruckNear(vehicle, center))
    {
        actions.Add(ATRepairPart, vehicle, 0.57f, Everything, true, true);
    }
    else if (fixable < int(faults.size()))
    {
        actions.Add(ATRepairPart, vehicle, 0.52f, LookOver, fixable == 0, true);
    }
}

RString ActionName(const UIAction& action)
{
    if (action.type == ATCallEngineer)
    {
        return RString("Have the engineer repair it");
    }
    if (action.type != ATRepairPart)
    {
        return RString();
    }
    const int what = action.param;
    return RString(what == LookOver     ? "Look over the damage"
                   : what == Everything ? "Repair it all with the repair vehicle"
                                        : ("Repair the " + std::string(PartName(Part(what)))).c_str());
}

void Perform(Man* man, const UIAction& action)
{
    Transport* vehicle = dyn_cast<Transport, EntityAI>(action.target);
    if (!Fit(man) || !vehicle)
    {
        return;
    }
    if (action.type == ATCallEngineer)
    {
        Send(man->Brain()->GetGroup(), vehicle);
        return;
    }
    if (!man->IsEngineer() || BeingMended(vehicle) || AtWork(man))
    {
        return;
    }
    if (action.param == LookOver)
    {
        if (ByPlayer(man))
        {
            Hint(Name(vehicle) + ". " + Rest(vehicle));
        }
        return;
    }
    Begin(man, vehicle, action.param);
}

bool CanSend(AIGroup* group, const EntityAI* entity)
{
    Transport* vehicle = const_cast<Transport*>(dyn_cast<const Transport>(entity));
    if (!vehicle || !Mendable(vehicle) || BeingMended(vehicle) || vehicle->Speed().SquareSize() > Square(0.5f) ||
        !EngineerOf(group, vehicle->Position()))
    {
        return false;
    }
    return !vehicle->Faults().empty();
}

bool Send(AIGroup* group, EntityAI* entity)
{
    Transport* vehicle = dyn_cast<Transport>(entity);
    AIUnit* unit = vehicle && CanSend(group, vehicle) ? EngineerOf(group, vehicle->Position()) : nullptr;
    Man* man = unit ? dyn_cast<Man>(unit->GetPerson()) : nullptr;
    if (!man)
    {
        Hint("No engineer can go to it.");
        return false;
    }
    const int what = NextWork(vehicle, CenterOf(man));
    if (what == LookOver)
    {
        Hint(FirstAid::NameOf(man) + ": " + Name(vehicle) + ". " + Rest(vehicle));
        return false;
    }
    Begin(man, vehicle, what);
    Hint(FirstAid::NameOf(man) + " (engineer) goes to repair " + Name(vehicle) + ": " + What(what) + " first.");
    return true;
}

void Draw(Font* font)
{
    for (const Job& job : s_jobs)
    {
        if (!font || !job.working || job.total <= 0 || !ByPlayer(job.man))
        {
            continue;
        }
        const float w = GEngine->Width2D(), h = GEngine->Height2D();
        const Rect2DPixel clip(0, 0, w, h);
        const MipInfo plain = GEngine->TextBank()->UseMipmap(nullptr, 0, 0);
        const float bw = 0.32f * h, bh = 0.012f * h, x = 0.5f * (w - bw), y = 0.72f * h;
        const float done = std::clamp(1 - job.left / job.total, 0.0f, 1.0f);
        GEngine->Draw2D(plain, PackedColor(12, 20, 12, 200), Rect2DPixel(x, y, bw, bh), clip);
        GEngine->Draw2D(plain, PackedColor(120, 220, 110, 230), Rect2DPixel(x, y, bw * done, bh), clip);
        char text[128];
        std::snprintf(text, sizeof text, "Repairing %s: %.0f s (move to stop)", What(job.what).c_str(), job.left);
        const float size = 0.024f, tw = GEngine->GetTextWidth(size, font, text);
        GEngine->DrawText(Point2DFloat(0.5f - 0.5f * tw, y / h - 1.5f * size), size, font, PackedColor(190, 235, 180, 255),
                          text);
    }
}
} // namespace Poseidon::FieldRepair
