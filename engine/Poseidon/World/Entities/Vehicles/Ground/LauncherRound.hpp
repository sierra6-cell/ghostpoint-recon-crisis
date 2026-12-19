#pragma once

// A launcher loaded a round at a time in the open (the TOW's on its tripod or on a
// Humvee's roof, the Fagot's): its bridge clamp opened, the spent round thrown out, the
// new one slid in along the bore, the clamp closed; between the shot and that, the fired
// missile's tube still in it.

#include <Poseidon/World/Entities/Vehicles/Transport.hpp>
#include <Poseidon/World/Simulation/Animation/Animation.hpp>

namespace Poseidon
{
struct LauncherRoundType
{
    AnimationSection lockOpen, lockClosed, round;
    AnimationSection fired; // (the fired missile's tube)
    // (the new round as it is carried, its front closed: shown sliding in instead of
    // `round`, which shows once it is seated)
    AnimationSection roundClosed;
    RStringB casing; // a thing (config loadCasing); none: a rail, bare till the next is on it
    // which side it is thrown to (config loadCasingSide: 1 the right, -1 the left; 0 back
    // over the tripod)
    int casingSide = 0;
    float length = 0;
    Vector3 centre = VZero;

    // `ownNames`: the parts may go by the names of the .blend's objects too (TOW_Missile,
    // TOW_Missile_Fired)
    void Init(LODShapeWithShadow* shape, const ParamEntry& par, bool ownNames);
    bool On(int level) const { return round.GetSelection(level) >= 0; }
};

class LauncherRound
{
    float _total = 0; // the change's whole time, s
    bool _thrown = false;

    float Progress(const Magazine* magazine) const; // 0 to 1; -1: not being changed

  public:
    // Once a frame: `gun` the gun's place in the model as it is laid, `bore` the way out of it.
    void Simulate(const Transport& on, const LauncherRoundType& type, const Magazine* magazine, const Matrix4& gun,
                  Vector3Par bore);
    void Animate(LODShapeWithShadow* shape, int level, const LauncherRoundType& type, const Magazine* magazine,
                 Vector3Par bore) const;
    static void Restore(LODShapeWithShadow* shape, int level, const LauncherRoundType& type);
};
} // namespace Poseidon
