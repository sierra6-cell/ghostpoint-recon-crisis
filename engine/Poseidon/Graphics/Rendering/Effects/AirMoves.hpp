#pragma once

// The air about cloth (clothes, tents, nets, truck covers) and loose dust: the wind not
// steady but in gusts, at odd moments and for a second or two, calm between; in strong
// wind always blowing, with harder spells of a few seconds. A rotor's wash (Downwash) is
// added to that as it is, steady. An explosion or a heavy gun firing nearby is a short
// push outwards.

#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Downwash.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace Poseidon::AirMoves
{
using Foundation::Vector3;

constexpr float Light = 3.5f, Strong = 8.5f; // m/s: gusts with calm between; always blowing

// 0 to 1, always the same for the same two numbers.
inline float Chance(int64_t slot, uint32_t which)
{
    uint64_t h = static_cast<uint64_t>(slot) * 0x9E3779B97F4A7C15ull + which * 0xC2B2AE3D27D4EB4Full;
    h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ull;
    h = (h ^ (h >> 27)) * 0x94D049BB133111EBull;
    return static_cast<float>((h ^ (h >> 31)) >> 40) / 16777216.0f;
}

// Now and then a spell (0 to 1): in each `every` seconds one, at a moment of its own and
// `least` to `most` seconds long, or with a chance of 1 - `often` none.
inline float Spell(float time, float every, float least, float most, float often, uint32_t which)
{
    const float at = time / every;
    const auto slot = static_cast<int64_t>(std::floor(at));
    if (Chance(slot, which) > often)
    {
        return 0;
    }
    const float length = least + (most - least) * Chance(slot, which + 1);
    const float from = (every - length) * Chance(slot, which + 2);
    const float x = ((at - static_cast<float>(slot)) * every - from) / length;
    if (x <= 0 || x >= 1)
    {
        return 0;
    }
    const auto smooth = [](float t) { return t * t * (3 - 2 * t); };
    // (up quickly, dying away slower; some harder than others)
    const float shape = x < 0.25f ? smooth(x / 0.25f) : x < 0.55f ? 1.0f : 1 - smooth((x - 0.55f) / 0.45f);
    return shape * (0.6f + 0.4f * Chance(slot, which + 3));
}

// How hard a wind of `speed` (m/s on average) blows at a place at a moment, x that. The
// gusts cross the country, so two men or tents apart do not feel them together.
inline float Gust(float speed, const Vector3& place, float time)
{
    const float here = time - (place.X() * 0.11f + place.Z() * 0.07f);
    const float light = 0.35f + 1.9f * std::max(Spell(here, 9.0f, 1.6f, 3.2f, 0.75f, 1),
                                                0.7f * Spell(here, 14.3f, 1.2f, 2.5f, 0.6f, 11));
    const float strong = 0.9f + 0.75f * std::max(Spell(here, 12.0f, 3.0f, 6.0f, 0.8f, 21),
                                                 0.6f * Spell(here, 7.7f, 1.5f, 3.0f, 0.5f, 31));
    const float k = std::clamp((speed - Light) / (Strong - Light), 0.0f, 1.0f);
    return light + (strong - light) * k;
}

// A push of air: from an explosion, or a gun's muzzle.
struct Blast
{
    const void* who = nullptr; // (a gun's: its own, one after another)
    Vector3 pos = Vector3(0, 0, 0);
    float reach = 0;    // m
    float speed = 0;    // m/s, at its middle
    float lasting = 0;  // s, down to 1/e
    float delay = 0;    // s for each metre out
    float born = -1000; // game time, s
};
constexpr int MostBlasts = 8;
inline Blast GBlasts[MostBlasts];

inline void Note(const Blast& blast)
{
    int slot = 0;
    for (int i = 0; i < MostBlasts; i++)
    {
        if (blast.who && GBlasts[i].who == blast.who)
        {
            slot = i;
            break;
        }
        // (the one longest over, or of a time not yet come: an earlier save)
        const auto age = [&](const Blast& b) { return b.born > blast.born ? 1e9f : blast.born - b.born; };
        slot = age(GBlasts[i]) > age(GBlasts[slot]) ? i : slot;
    }
    GBlasts[slot] = blast;
}

// An explosion of `energy` (its indirect damage x its range, as the view's shake goes by).
inline void NoteExplosion(const Vector3& pos, float energy, float range, float time)
{
    Note({nullptr, pos, std::clamp(10 + 2.5f * range, 12.0f, 60.0f), std::clamp(8 + 0.35f * std::sqrt(energy), 10.0f, 34.0f),
          0.6f, 1 / 150.0f, time});
}
// A gun fired: a tank's or a howitzer's `big`, else a round of a machine gun or a
// small cannon's, the next keeping it up.
inline void NoteShot(const void* who, const Vector3& pos, bool big, float time)
{
    Note(big ? Blast{who, pos, 26, 22, 0.5f, 1 / 150.0f, time} : Blast{who, pos, 6, 9, 0.25f, 0, time - 0.05f});
}

// The air it sets moving at `pos`.
inline Vector3 Pushed(const Vector3& pos, float now)
{
    Vector3 v(0, 0, 0);
    for (const Blast& b : GBlasts)
    {
        if (now < b.born || now - b.born > 5 || b.reach <= 0)
        {
            continue;
        }
        const Vector3 off = pos - b.pos;
        const float away = off.Size();
        const float age = now - b.born - away * b.delay;
        if (away >= b.reach || age <= 0)
        {
            continue;
        }
        const float near = 1 - away / b.reach;
        const float speed = b.speed * near * std::min(age / 0.05f, 1.0f) * std::exp(-age / b.lasting);
        v += (away > 0.1f ? off * (1 / away) : Vector3(0, 1, 0)) * speed;
    }
    return v;
}

// All of it at `pos`, the wind `wind` on average.
inline Vector3 At(const Vector3& pos, const Vector3& wind, float now)
{
    return wind * Gust(wind.Size(), pos, now) + Downwash::Velocity(pos, now) + Pushed(pos, now);
}
} // namespace Poseidon::AirMoves
