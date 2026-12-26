#pragma once

// Vehicles in the snow (the owner 12-02): instead of the summer's dust, a low spray
// of powder that doesn't go far, settles quickly and still drifts with the
// wind, and clumps thrown up just behind the wheels and tracks, falling back
// at once. The dust itself is toned down while snow lies.

#include <Poseidon/Graphics/Rendering/Effects/Smokes.hpp>
#include <Poseidon/World/Season.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <algorithm>
#include <cstdlib>

namespace Poseidon::EffectTuning
{
// how much the ground throws up snow, not dust, 0..1 (lying snow, not slush)
inline float VehicleSnowGround()
{
    static const bool off = std::getenv("GHOSTPOINT_NO_SNOW_SPRAY") != nullptr;
    const Poseidon::SeasonState& s = Poseidon::Season();
    if (off || !s.on)
        return 0.0f;
    const float t = std::clamp((s.snow - 0.06f) / 0.2f, 0.0f, 1.0f);
    return t * t * (3 - 2 * t) * (1.0f - std::clamp(s.melt * 1.5f, 0.0f, 1.0f));
}

inline void TuneVehicleSnowMist(DustSource& mist)
{
    mist.SetShape(GScene->Preloaded(CloudletBasic));
    mist.SetSize(0.3f, 0.35f);
    mist.SetAlpha(0.35f);
    mist.SetGrowFrom(0.45f);
    mist.SetTimes(1.4f, 1.0f);
    mist.SetFades(0.25f, 0.05f, 0.7f);
    mist.SetClimbRate(-1.6f, -1.4f, 0.5f); // (settles: falls back, never rises far)
    mist.SetInterval(0.06f);
    mist.SetWindCoef(0.8f);
    mist.ResetTemperatureTable();
}

inline void TuneVehicleSnowClumps(DustSource& clumps)
{
    clumps.SetShape(GScene->Preloaded(CloudletBasic));
    clumps.SetSize(0.07f, 0.2f);
    clumps.SetAlpha(0.9f);
    clumps.SetGrowFrom(1.0f);
    clumps.SetTimes(0.65f, 1.0f);
    clumps.SetFades(0.0f, 0.02f, 0.15f);
    clumps.SetClimbRate(-9.8f, -7.0f, 4.0f); // (thrown, then falling)
    clumps.SetInterval(0.035f);
    clumps.SetWindCoef(0.1f);
    clumps.ResetTemperatureTable();
}

// pos: behind the wheel or track on the ground; vehicle: its velocity
inline void SimulateVehicleSnow(DustSource& mist, DustSource& clumps, Vector3Par pos, Vector3Par vehicle,
                                float speedSize, float snowK, float deltaT)
{
    if (snowK <= 0.01f || speedSize < 1.0f)
        return;
    const float d = std::clamp(speedSize / 14.0f, 0.0f, 1.0f) * snowK;
    mist.SetColor(Color(1.0f, 1.0f, 1.03f)); // (white: lit, it reads grey enough)
    mist.Simulate(pos + vehicle * 0.1f, vehicle * 0.3f, d, deltaT);
    clumps.SetColor(Color(1.0f, 1.0f, 1.02f));
    clumps.Simulate(pos + vehicle * 0.04f, vehicle * 0.55f + Vector3(0, 1.0f + speedSize * 0.06f, 0), d, deltaT);
}
} // namespace Poseidon::EffectTuning
