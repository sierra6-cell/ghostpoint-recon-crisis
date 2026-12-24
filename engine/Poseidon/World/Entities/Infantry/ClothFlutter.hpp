#pragma once

// Loose clothes in moving air: broad ripples down sleeves and trouser legs, and a
// soft hat's brim flapping, the stronger the air (the wind's, a rotor's wash, his
// own running). The models are coarse, a ring of points every 8 cm or so: no ripple
// shorter than a hand's breadth or two.

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <algorithm>
#include <cmath>

namespace Poseidon::ClothFlutter
{
using Foundation::Vector3;

constexpr float Calm = 1.0f, Gale = 13.0f; // m/s: nothing stirs; all it does
constexpr float Most = 0.014f;             // metres a ripple moves the cloth, in a gale
constexpr float BrimMost = 0.020f;         // and a brim's edge
constexpr float Near = 35.0f, Fade = 10.0f; // metres off it is seen (less the last few)

// How hard the air at `speed` works the cloth, 0 to 1.
inline float Strength(float speed)
{
    return std::pow(std::clamp((speed - Calm) / (Gale - Calm), 0.0f, 1.0f), 0.8f);
}

// More yet in a rotor's wash, harder than any wind here: x what it does in a gale,
constexpr float WashFull = 22.0f, WashMost = 2.2f;
inline float Wash(float speed)
{
    return 1 + (WashMost - 1) * std::clamp((speed - Gale) / (WashFull - Gale), 0.0f, 1.0f);
}
// and quicker the stronger the air: how much of it is the short quick flapping.
inline float Quick(float speed)
{
    return std::clamp((speed - 7.0f) / 9.0f, 0.0f, 1.0f);
}

// The air in an open helicopter's cabin (12-24, the UH-60's doors open): some of the air it
// flies through (`outside`, the wind less its speed), and its rotor's wash beating down
// through the door and swirling round (`rotor` 0 to 1, as fast as it turns), `up` and
// `aside` the helicopter's.
constexpr float CabinShare = 0.25f, CabinWash = 9.0f, CabinSwirl = 4.0f;
inline Vector3 InCabin(const Vector3& outside, const Vector3& up, const Vector3& aside, float rotor, float time)
{
    rotor = std::clamp(rotor, 0.0f, 1.0f);
    return outside * CabinShare + (-up * CabinWash + aside * (CabinSwirl * std::sin(time * 0.6f))) * rotor;
}

// How much of it shows `away` metres off (through a scope, as near as it looks).
inline float Seen(float away)
{
    return std::clamp((Near - away) / Fade, 0.0f, 1.0f);
}

// A travelling ripple, -1 to 1: `along` the cloth (radians of its longer wave), at `time`.
inline float Ripple(float along, double time, float phase, float quick = 0)
{
    const auto wave = [&](double perSecond, float k)
    { return static_cast<float>(std::sin(std::fmod(time * perSecond, 1.0) * 6.283185307 - along * k + phase * k)); };
    const float slow = 0.62f * wave(3.1, 1.0f) + 0.38f * wave(5.3, 1.7f);
    return quick > 0 ? slow + (0.6f * wave(7.3, 1.2f) + 0.4f * wave(11.7, 1.9f) - slow) * quick : slow;
}

constexpr float WaveLength = 0.30f; // metres, the longer one's on a limb

// How far out (metres, in if less than 0) a limb's cloth is at a point: `out` the way
// out of the limb there, `air` the way the air goes (unit). The side facing it is
// pressed flat; the lee side billows and flaps.
inline float Limb(const Vector3& out, const Vector3& air, float strength, float ripple)
{
    const float lee = 0.3f + 0.7f * std::max(0.0f, out.DotProduct(air));
    return Most * strength * lee * (0.35f + 0.65f * ripple);
}

// How far up a brim's edge is: its windward side lifted, the whole of it flapping.
inline float Brim(const Vector3& out, const Vector3& air, float strength, float ripple)
{
    return BrimMost * strength * (0.45f * std::max(0.0f, -out.DotProduct(air)) + 0.55f * ripple);
}

// How much of a boonie hat's point is its brim: `x`, `z` from the hat's middle (to the
// side and along the head), `down` from its top (metres). The face and the neck under it
// are narrower than it is.
inline float BrimShare(float x, float z, float down)
{
    if (down < 0.085f || down > 0.145f)
    {
        return 0;
    }
    const float t = std::clamp((std::sqrt(x * x / (0.12f * 0.12f) + z * z / (0.155f * 0.155f)) - 0.82f) / 0.14f, 0.0f, 1.0f);
    return t * t * (3 - 2 * t);
}
} // namespace Poseidon::ClothFlutter
