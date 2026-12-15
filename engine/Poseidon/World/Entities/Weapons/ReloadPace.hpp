#pragma once

// A reload's last part, quickened. The animations take two seconds or more from
// the new magazine's being in until the hands are still again; here the hand
// goes straight home and the reload is over.

#include <algorithm>

namespace Poseidon::ReloadPace
{
// Shares of the reload's animation: its last action done (the magazine in), and
// the hand back on the weapon; and the seconds from the one to the other, and
// from there to the end. (home, rest 0: as animated.)
struct Pace
{
    float in = 1, back = 1;
    float home = 0, rest = 0;
};

// A rifle's magazine (MagReload), standing, kneeling, prone: the hand has farther
// to come, the lower he is.
constexpr float Home[3] = {0.34f, 0.36f, 0.40f}, Rest = 0.22f;
// He lets go of the magazine that much of the way on: kneeling and prone the hand
// wanders about the weapon first, as animated.
constexpr float LetGo[3] = {0.0f, 0.35f, 0.35f};
// a launcher's barrel shut (LauncherReload)
constexpr float LauncherHome = 0.34f;
// a pistol's slide, and his hand round the grip again
constexpr float PistolHome = 0.16f, PistolRest = 0.14f;

// Seconds of the reload from `from` to `to` (shares of it), `speed` shares a
// second as animated. Never slower than that.
inline float Between(const Pace& pace, float speed, float from, float to)
{
    if (to <= from || speed <= 0)
    {
        return 0;
    }
    const auto part = [&](float begin, float end, float seconds)
    {
        const float length = std::min(to, end) - std::max(from, begin);
        if (length <= 0)
        {
            return 0.0f;
        }
        return seconds > 0 ? std::min(length * seconds / (end - begin), length / speed) : length / speed;
    };
    return part(-1e6f, pace.in, 0) + part(pace.in, pace.back, pace.home) + part(pace.back, 1, pace.rest) +
           part(1, 1e6f, 0);
}

// Where it is `seconds` after `from`.
inline float Advance(const Pace& pace, float speed, float from, float seconds)
{
    float t = from;
    for (const float end : {pace.in, pace.back, 1.0f})
    {
        const float needs = Between(pace, speed, t, end);
        if (t < end)
        {
            if (seconds < needs)
            {
                return t + (end - t) * seconds / needs;
            }
            seconds -= needs;
            t = end;
        }
    }
    return t + seconds * speed;
}
} // namespace Poseidon::ReloadPace
