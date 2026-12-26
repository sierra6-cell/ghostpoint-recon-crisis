#include <Poseidon/World/Season.hpp>

#include <Poseidon/Core/Global.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace Poseidon
{
namespace
{
SeasonState s_season;
float s_lastTime = -1;
float s_lastLog = -1e9f;

float Ramp(float d, float a, float b)
{
    return std::clamp((d - a) / (b - a), 0.0f, 1.0f);
}

// the date: the mission's, or GHOSTPOINT_SEASON's
float DayOfYear()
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
            return 296.0f; // (23 October: in colour, starting to fall)
        }
        if (!std::strcmp(e, "latefall"))
        {
            return 318.0f; // (14 November: half bare)
        }
        if (!std::strcmp(e, "winter"))
        {
            return 20.0f; // (20 January)
        }
        if (!std::strcmp(e, "spring"))
        {
            return 80.0f; // (21 March: melting)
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

// the snow lying on a day of the year, on the whole (a mission starting then)
float CalendarSnow(float d)
{
    if (d >= 180)
    {
        return 0.85f * Ramp(d, 333, 358); // (from the end of November, deep by Christmas)
    }
    // (the thaw from mid February: deep through it, the thin snow going first
    // (GpSnowCover, by thaw) and the clumps through March; gone in the first
    // days of April; the owner 12-01)
    return 0.85f * (1 - 0.35f * Ramp(d, 44, 80)) * (1 - Ramp(d, 82, 93));
}
} // namespace

float SeasonDayOfYear()
{
    return DayOfYear();
}

const SeasonState& Season()
{
    return s_season;
}

void UpdateSeason(float precipitation, float sunNow, float overcast, float gameTime)
{
    static const bool off = std::getenv("GHOSTPOINT_NO_SEASONS") != nullptr;
    static const float forcedSnow = std::getenv("GHOSTPOINT_SNOW") ? static_cast<float>(std::atof(std::getenv("GHOSTPOINT_SNOW"))) : -1.0f;
    static const bool log = std::getenv("GPDBG_SEASON") != nullptr;
    SeasonState& s = s_season;
    if (off)
    {
        s = SeasonState();
        return;
    }
    s.on = true;
    const float d = DayOfYear();
    s.day = d;
    const bool secondHalf = d >= 180;
    // leaves: turning from mid September, in full colour by late October; falling
    // from late October, bare by the end of November; out again in late April
    s.autumn = secondHalf ? Ramp(d, 258, 293) : 0.0f;
    s.leafLoss = secondHalf ? Ramp(d, 298, 332) : 1 - Ramp(d, 96, 122);
    s.springGreen = secondHalf ? 0.0f : Ramp(d, 93, 112) * (1 - Ramp(d, 135, 165));
    // grass: browning through the fall, dormant in winter, green again in May
    s.grassDry = secondHalf ? Ramp(d, 245, 300) : 1 - Ramp(d, 78, 122);
    const float dormant = secondHalf ? Ramp(d, 318, 340) : 1 - Ramp(d, 66, 98);
    // the spring thaw (the owner 12-01: sooner): the thin snow going from mid
    // February, the clumps through March, all gone in the first days of April;
    // its water wetting the ground and filling the puddles as it goes
    s.thaw = secondHalf ? 0.0f : Ramp(d, 40, 90);
    s.meltWet = secondHalf ? 0.0f : Ramp(d, 48, 84) * (1 - Ramp(d, 100, 128));
    s.topGone = secondHalf ? 0.0f : Ramp(d, 50, 72);
    s.slush = secondHalf ? 0.0f : Ramp(d, 44, 56);
    s.mud = secondHalf ? 0.0f : Ramp(d, 62, 80) * (1 - Ramp(d, 108, 128));
    // the air: about -2 C late in January, 21 in July; warmest mid-afternoon,
    // less swing under cloud
    const float pi = 3.14159265f;
    const float hour = 24.0f * Glob.clock.GetTimeOfDay();
    const float mean = 9.5f - 11.5f * std::cos(2 * pi * (d - 20) / 365.0f);
    s.airTemp = mean + 4.0f * (1 - 0.6f * overcast) * std::cos(2 * pi * (hour - 15) / 24.0f);
    s.snowPrecip = s.airTemp < 1.0f;
    const float p = std::clamp(precipitation, 0.0f, 1.0f);
    s.snowing = s.snowPrecip ? p : 0.0f;
    // the snow on the ground: what lay there when the mission began, then more
    // while it snows, melting when it is above freezing (faster in sunshine)
    float dt = s_lastTime < 0 ? -1.0f : gameTime - s_lastTime;
    s_lastTime = gameTime;
    // (a new mission also when the date jumps: the menu's world ran first and
    // the mission's clock didn't go back, so a December mission kept the
    // menu's bare ground, autumn-looking, until restarted, the owner 12-09)
    {
        static float lastDay = -1000;
        float jump = std::fabs(d - lastDay);
        jump = std::min(jump, 365.0f - jump);
        if (jump > 0.05f) // (more than about an hour)
        {
            dt = -1.0f;
        }
        lastDay = d;
    }
    if (dt < 0 || dt > 600)
    {
        s.snow = CalendarSnow(d);
        // (a warm spell in the snow months: thinner)
        if (s.airTemp > 4 && s.snow > 0 && s.thaw <= 0)
        {
            s.snow *= std::clamp(1 - (s.airTemp - 4) / 8, 0.3f, 1.0f);
        }
    }
    else
    {
        if (s.snowing > 0.02f)
        {
            s.snow = std::min(1.0f, s.snow + dt * s.snowing / 600.0f); // (ten minutes of heavy snow: deep)
        }
        if (s.airTemp > 0.5f && s.snow > 0)
        {
            const float rate = (s.airTemp - 0.5f) * (0.25f + sunNow) / (3600.0f * 3.0f);
            s.snow = std::max(0.0f, s.snow - dt * rate);
        }
    }
    if (forcedSnow >= 0)
    {
        s.snow = std::clamp(forcedSnow, 0.0f, 1.0f);
    }
    // (what men and vehicles carry: the snow at the start, for the whole mission)
    if (dt < 0 || dt > 600)
    {
        s.snowStart = s.snow;
        s.missionStart = gameTime;
        s.stormStart = false;
    }
    // (the weather reaches its snowfall over the first moments)
    if (gameTime - s.missionStart < 60.0f && s.snowing > 0.15f)
        s.stormStart = true;
    s.melt = s.snow > 0.01f ? std::clamp((s.airTemp - 0.5f) / 5.0f, 0.0f, 1.0f) * std::min(1.0f, s.snow * 3) : 0.0f;
    // no grass in winter, nor through snow
    s.grass = (1 - dormant) * std::clamp(1 - s.snow * 3, 0.0f, 1.0f);
    // wet spells: the fall's (October, November) and the spring's (March, April)
    // keep their puddles
    s.persistPuddles = secondHalf ? Ramp(d, 268, 285) * (1 - Ramp(d, 335, 350)) : Ramp(d, 45, 62) * (1 - Ramp(d, 110, 125));
    // fog: fall mornings (about 4 to 10 o'clock, thickest at 7), damper after rain;
    // a snowstorm's flakes thick in the air
    const float fallFog = secondHalf ? Ramp(d, 262, 280) * (1 - Ramp(d, 330, 345)) : 0.0f;
    const float morning = std::max(0.0f, 1 - std::fabs(hour - 7.0f) / 3.5f);
    s.fogBoost = std::max(fallFog * 0.35f * morning * (0.6f + 0.4f * overcast), s.snowing * s.snowing * 0.55f);
    if (log && gameTime - s_lastLog > 10)
    {
        s_lastLog = gameTime;
        LOG_INFO(Graphics,
                 "Season: day {:.0f} {:.1f}h air {:.1f}C autumn {:.2f} leafLoss {:.2f} spring {:.2f} grassDry {:.2f} "
                 "grass {:.2f} snow {:.2f} snowing {:.2f} melt {:.2f} thaw {:.2f} meltWet {:.2f} puddlesHold {:.2f} fog+ {:.2f}",
                 d, hour, s.airTemp, s.autumn, s.leafLoss, s.springGreen, s.grassDry, s.grass, s.snow, s.snowing,
                 s.melt, s.thaw, s.meltWet, s.persistPuddles, s.fogBoost);
    }
}
} // namespace Poseidon
