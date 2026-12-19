#include <Poseidon/World/Entities/Vehicles/Ground/LauncherRound.hpp>

#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/World/Scene/Thing.hpp>

#include <algorithm>

namespace Poseidon
{
namespace
{
// A round's change by the share of its time: the clamp opened, the spent round out of it
// and thrown, the new one in and seated, the clamp closed.
constexpr float ClampOpen = 0.05f, CaseOut = 0.15f, RoundIn = 0.45f, RoundSeated = 0.85f, ClampClosed = 0.92f;

void Show(const AnimationSection& part, LODShapeWithShadow* shape, int level, bool shown)
{
    if (part.GetSelection(level) >= 0)
    {
        shown ? part.Unhide(shape, level) : part.Hide(shape, level);
    }
}
} // namespace

void LauncherRoundType::Init(LODShapeWithShadow* shape, const ParamEntry& par, bool ownNames)
{
    lockOpen.Init(shape, "lock_open", nullptr);
    lockClosed.Init(shape, "lock_closed", nullptr);
    round.Init(shape, "load_round", ownNames ? "tow_missile" : nullptr);
    fired.Init(shape, "fired_round", ownNames ? "tow_missile_fired" : nullptr);
    roundClosed.Init(shape, "load_round_closed", nullptr);
    casingSide = par.FindEntry("loadCasingSide") ? static_cast<int>(par >> "loadCasingSide") : 0;
    casing = RStringB();
    if (const ParamEntry* thing = par.FindEntry("loadCasing"))
    {
        casing = *thing;
    }
    // (its length the longest side of its box, in the first LOD)
    length = 0;
    if (shape->NLevels() > 0 && round.GetSelection(0) >= 0)
    {
        const Shape* first = shape->Level(0);
        const NamedSelection& sel = first->NamedSel(round.GetSelection(0));
        Vector3 lo(1e9f, 1e9f, 1e9f), hi(-1e9f, -1e9f, -1e9f);
        for (int i = 0; i < sel.Size(); i++)
        {
            const Vector3 p = first->Pos(sel[i]);
            lo = Vector3(std::min(lo.X(), p.X()), std::min(lo.Y(), p.Y()), std::min(lo.Z(), p.Z()));
            hi = Vector3(std::max(hi.X(), p.X()), std::max(hi.Y(), p.Y()), std::max(hi.Z(), p.Z()));
        }
        if (sel.Size() > 0)
        {
            length = std::max({hi.X() - lo.X(), hi.Y() - lo.Y(), hi.Z() - lo.Z()});
            centre = (lo + hi) * 0.5f;
        }
    }
}

float LauncherRound::Progress(const Magazine* magazine) const
{
    if (!magazine || magazine->_reloadMagazine <= 0 || _total <= 0)
    {
        return -1;
    }
    return std::clamp(1 - magazine->_reloadMagazine / _total, 0.0f, 1.0f);
}

void LauncherRound::Simulate(const Transport& on, const LauncherRoundType& type, const Magazine* magazine,
                             const Matrix4& gun, Vector3Par bore)
{
    if (!type.On(0))
    {
        return;
    }
    // (the change's whole time: what was left of it when it began)
    const float left = magazine ? magazine->_reloadMagazine : 0;
    if (left <= 0)
    {
        _total = 0;
        _thrown = false;
        return;
    }
    if (_total <= 0 || left > _total)
    {
        _total = left;
        _thrown = false;
    }
    if (_thrown || Progress(magazine) < CaseOut || type.casing.GetLength() == 0 ||
        !on.EnableVisualEffects(SimulateVisibleNear))
    {
        return;
    }
    _thrown = true;
    // lifted out of the tube and thrown back over the tripod
    Matrix4 at;
    at.SetDirectionAndUp(bore, VUp);
    at.SetPosition(gun.FastTransform(type.centre));
    // (the Fagot's: pushed off to the side)
    const Vector3 push = type.casingSide != 0
                             ? bore * -0.3f + at.DirectionAside() * (1.6f * type.casingSide) + VUp * 1.0f
                             : bore * -1.2f + VUp * 1.5f;
    if (VehicleType* casing = dynamic_cast<VehicleType*>(VehicleTypes.New(type.casing)))
    {
        CreateThing(casing, on.Transform() * at, on.Speed() + on.Transform().Rotate(push));
    }
}

void LauncherRound::Animate(LODShapeWithShadow* lods, int level, const LauncherRoundType& type,
                            const Magazine* magazine, Vector3Par bore) const
{
    Shape* shape = lods->Level(level);
    if (!shape || !type.On(level))
    {
        return;
    }
    const float p = Progress(magazine);
    const bool open = p >= ClampOpen && p < ClampClosed;
    Show(type.lockOpen, lods, level, open);
    Show(type.lockClosed, lods, level, !open);
    // (nothing in it: fired, till the next is in; none left)
    const bool shot = !magazine || (p < 0 && magazine->_ammo <= 0);
    bool spent = type.casing.GetLength() == 0 && (shot || (p >= 0 && p < RoundIn));
    // (a fired missile's tube of its own: shown from the shot till it is thrown out at
    // the change, the loaded round meanwhile gone until the new one goes in)
    if (type.fired.GetSelection(level) >= 0)
    {
        Show(type.fired, lods, level, shot || (p >= 0 && p < CaseOut));
        spent = spent || shot || (p >= 0 && p < RoundIn);
    }
    const bool sliding = p >= RoundIn && p < RoundSeated;
    // (the Fagot's: the carried round, its front closed, sliding in; the loaded one, its
    // front open, once it is seated)
    const bool closed = type.roundClosed.GetSelection(level) >= 0;
    Show(type.round, lods, level, !(spent || (p >= CaseOut && p < RoundIn) || (closed && sliding)));
    if (closed)
    {
        Show(type.roundClosed, lods, level, sliding);
    }
    if (sliding)
    {
        const float back = 1 - (p - RoundIn) / (RoundSeated - RoundIn);
        shape->SaveOriginalPos();
        const AnimationSection& in = closed ? type.roundClosed : type.round;
        in.TransformOver(lods, Matrix4(MTranslation, bore * (-back * type.length)), level);
    }
}

void LauncherRound::Restore(LODShapeWithShadow* shape, int level, const LauncherRoundType& type)
{
    type.round.Restore(shape, level);
    if (type.roundClosed.GetSelection(level) >= 0)
    {
        type.roundClosed.Restore(shape, level);
    }
}
} // namespace Poseidon
