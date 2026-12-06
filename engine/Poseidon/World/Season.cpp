#include <Poseidon/World/Season.hpp>

#include <Poseidon/Core/Global.hpp>

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace Poseidon
{
namespace
{
SeasonState s_season;
float s_seasonDay = -1;

float Ramp(float d, float a, float b)
{
    return std::clamp((d - a) / (b - a), 0.0f, 1.0f);
}
} // namespace

float SeasonDayOfYear()
{
    static const float forced = []
    {
        const char* e = std::getenv("GHOSTPOINT_SEASON");
        if (!e || !*e)
        {
            return -1.0f;
        }
        if (!std::strcmp(e, "fall") || !std::strcmp(e, "autumn"))
        {
            return 296.0f; // (23 October: in colour)
        }
        if (!std::strcmp(e, "latefall"))
        {
            return 318.0f; // (14 November)
        }
        if (!std::strcmp(e, "winter"))
        {
            return 20.0f; // (20 January)
        }
        if (!std::strcmp(e, "spring"))
        {
            return 105.0f; // (15 April: fresh green)
        }
        if (!std::strcmp(e, "summer"))
        {
            return 182.0f;
        }
        return std::clamp(static_cast<float>(std::atof(e)), 0.0f, 364.99f);
    }();
    if (forced >= 0)
    {
        return forced;
    }
    return std::clamp(Glob.clock.GetTimeInYear() * 365.0f, 0.0f, 364.99f);
}

const SeasonState& Season()
{
    static const bool off = std::getenv("GHOSTPOINT_NO_SEASONS") != nullptr;
    if (off)
    {
        return s_season; // (all summer)
    }
    const float d = SeasonDayOfYear();
    if (d == s_seasonDay)
    {
        return s_season;
    }
    s_seasonDay = d;
    SeasonState& s = s_season;
    s.on = true;
    s.day = d;
    const bool secondHalf = d >= 180;
    // leaves: turning from mid September, in full colour by late October; gone
    // by the end of November; out again in late April (the graphics build's)
    s.autumn = secondHalf ? Ramp(d, 258, 293) : 0.0f;
    s.leafLoss = secondHalf ? Ramp(d, 298, 332) : 1 - Ramp(d, 96, 122);
    s.springGreen = secondHalf ? 0.0f : Ramp(d, 93, 112) * (1 - Ramp(d, 135, 165));
    // grass: browning through the fall, dormant in winter, green again in May
    s.grassDry = secondHalf ? Ramp(d, 245, 300) : 1 - Ramp(d, 78, 122);
    return s;
}
} // namespace Poseidon
