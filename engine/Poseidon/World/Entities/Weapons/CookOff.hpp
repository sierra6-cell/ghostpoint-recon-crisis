#pragma once

// A gun so hot that its rounds go off by themselves. A closed bolt holds a round in the hot
// chamber: past the weapon's threshold (WeaponType::_cookOffHeat, in StoppageChance's heat) it
// cooks off after a few seconds, and the gun loads the next. Its hammer is caught (the trigger is
// let go), so that one too has to heat through first: a shot every few seconds, never its full
// rate, slower as it cools. An open bolt has no round there at rest: it only fails to stop when
// the trigger is let go, at its full rate (a runaway gun), and far hotter. Either stops when empty, when
// its magazine or belt is taken out, or as long as its handle is held back; held (or out) a few
// seconds, the open chamber cools until it is safe. Pure: unit-tested.

#include <algorithm>
#include <cmath>

namespace Poseidon::CookOff
{
constexpr float Hotter = 0.3f;                     // over its threshold: as hot as it gets
constexpr float StaysHot = 0.85f;                  // of the threshold: a runaway gun's goes on down to this
constexpr float NoneHottest = 1.6f;                // (a weapon whose rounds never cook off)
constexpr float LongSoak = 4.0f, ShortSoak = 1.0f; // s in the chamber, at the threshold and at its hottest
constexpr float AiringTime = 10.0f;                // s to lose about two thirds of its heat, the chamber open

inline float Hottest(float threshold)
{
    return threshold > 0 ? threshold + Hotter : NoneHottest;
}
// How long a round lies in the chamber before it goes off (heat at the threshold or over).
inline float Soak(float heat, float threshold)
{
    const float over = std::clamp((heat - threshold) / Hotter, 0.0f, 1.0f);
    return LongSoak + (ShortSoak - LongSoak) * over;
}
inline float Aired(float heat, float seconds)
{
    return seconds > 0 ? heat * std::exp(-seconds / AiringTime) : heat;
}
// How near it is, 0..1, from `from` of the threshold up to it: its barrel's smoke (SmokeFrom),
// and the warning that it is about to (WarnFrom).
constexpr float SmokeFrom = 0.55f, WarnFrom = 0.8f;
inline float Nearness(float heat, float threshold, float from)
{
    return threshold > 0 ? std::clamp((heat / threshold - from) / (1 - from), 0.0f, 1.0f) : 0.0f;
}

struct Gun
{
    float soaked = 0;     // of the round's time in the chamber, 0..1
    float slow = 1;       // this round's time against the usual: no two alike
    bool running = false; // firing by itself: at its full rate (an open bolt), or round after round
    bool airing = false;  // stopped by hand while it was: its chamber open and cooling

    // A shot was fired: a new round in the chamber; an open bolt this hot no longer catches.
    void Fired(float heat, float threshold, bool openBolt, float slower = 1)
    {
        soaked = 0;
        slow = slower;
        running = running || (openBolt && threshold > 0 && heat >= threshold);
    }
    // `deltaT` on; `loaded`: a round to fire, the action shut and whole; `opened`: its action
    // held open or its magazine being changed. True: it goes off if it can.
    bool Update(float heat, float threshold, bool openBolt, bool loaded, bool opened, float deltaT)
    {
        airing = opened && (airing || running);
        if (!loaded || opened || threshold <= 0 || heat < threshold * (running ? StaysHot : 1.0f))
        {
            soaked = 0;
            running = false;
            return false;
        }
        if (openBolt)
        {
            return running;
        }
        // (each round its own time in the chamber, the one after a cook-off as well)
        soaked = std::min(1.0f, soaked + deltaT / (Soak(heat, threshold) * slow));
        running = running || soaked >= 1;
        return soaked >= 1;
    }
};
} // namespace Poseidon::CookOff
