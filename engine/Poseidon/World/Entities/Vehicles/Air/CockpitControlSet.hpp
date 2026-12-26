#pragma once

// A model's cockpit controls (CockpitControls.hpp), found in its inside views
// as it is loaded and set to the inputs as it is drawn.

#include <Poseidon/World/Entities/Vehicles/Air/CockpitControls.hpp>
#include <Poseidon/World/Entities/Infantry/HandsOnControls.hpp>
#include <Poseidon/World/Simulation/Animation/Animation.hpp>

#include <vector>

namespace Poseidon
{
// (tests: GP_TEST_CONTROLS="forward right yaw power", shown in place of the inputs)
CockpitControls::Inputs TestedInputs(const CockpitControls::Inputs& in);

class CockpitControlSet
{
  public:
    void Init(LODShape* shape);
    void Animate(LODShape* shape, int level, const CockpitControls::Inputs& in) const;
    void Restore(LODShape* shape, int level) const;
    // Where the pilot's hands and feet are with these inputs, in the model's frame (false: not known)
    bool Hands(const LODShape* shape, const CockpitControls::Inputs& in, HandsOnControls& hands) const;

  private:
    struct Part
    {
        CockpitControls::Control control;
        Animation animation;
    };
    std::vector<Part> _parts;
    const CockpitControls::Known* _known = nullptr;
};
} // namespace Poseidon
