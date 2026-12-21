#pragma once

#include <algorithm>

// The grey of a closed sky and of the haze under it. The game's overcast sky picture
// (zatazeno) is a yellowish grey, about 165 165 156 at the horizon, and the distance fog
// takes its colour from there. As the clouds close it is turned to a cooler grey; with
// snow about, to a lighter, whiter one. A clear or partly clouded sky is left as it was.
namespace Poseidon
{
struct OvercastTone
{
    // the picture's colour x mul + add, both x the sky's light
    float mul[3] = {1, 1, 1};
    float add[3] = {0, 0, 0};
    float closed = 0; // 0..1: how much of the sky is the overcast picture
    float white = 0;  // 0..1: winter's
};

namespace Overcast
{
constexpr float ClosesFrom = 0.50f, ClosedAt = 0.66f; // (as the pictures blend: WeatherBasics)
constexpr float RainMul[3] = {0.92f, 0.96f, 1.0f}, RainAdd[3] = {0.0f, 0.005f, 0.03f};
constexpr float SnowMul[3] = {0.88f, 0.91f, 0.95f}, SnowAdd[3] = {0.16f, 0.17f, 0.19f};
constexpr float LightGreys = 0.6f;   // how far the sun's own colour is lost in closed cloud
constexpr float SnowClouds = 0.3f;   // added to the cloud layer's brightness in winter

// snow: lying 0..1; snowing: falling 0..1
inline OvercastTone Tone(float overcast, float snow, float snowing)
{
    OvercastTone t;
    t.closed = std::clamp((overcast - ClosesFrom) / (ClosedAt - ClosesFrom), 0.0f, 1.0f);
    // (a thin cover whitens it already)
    t.white = std::clamp(std::max(snow * 2, snowing), 0.0f, 1.0f);
    for (int i = 0; i < 3; i++)
    {
        const float mul = RainMul[i] + (SnowMul[i] - RainMul[i]) * t.white;
        const float add = RainAdd[i] + (SnowAdd[i] - RainAdd[i]) * t.white;
        t.mul[i] = 1 + (mul - 1) * t.closed;
        t.add[i] = add * t.closed;
    }
    return t;
}

// The sky's light under it: a low sun's red and yellow mostly gone.
template <class C>
C Light(const OvercastTone& t, const C& light)
{
    const float grey = 0.3f * light.R() + 0.59f * light.G() + 0.11f * light.B();
    const float by = LightGreys * t.closed;
    return C(light.R() + (grey - light.R()) * by, light.G() + (grey - light.G()) * by,
             light.B() + (grey - light.B()) * by, light.A());
}
template <class C>
C Mul(const OvercastTone& t, const C& light)
{
    return C(light.R() * t.mul[0], light.G() * t.mul[1], light.B() * t.mul[2], light.A());
}
template <class C>
C Add(const OvercastTone& t, const C& light)
{
    return C(light.R() * t.add[0], light.G() * t.add[1], light.B() * t.add[2], light.A());
}
} // namespace Overcast
} // namespace Poseidon
