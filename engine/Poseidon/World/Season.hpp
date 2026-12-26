#pragma once

// Seasons: what the time of year does to the world. Fall turns the leaves and
// browns the grass, then strips the trees; winter's cold turns rain to snow,
// which lies where it falls and stays while it is cold; spring melts it into
// slush and puddles and brings the green back. The date is the mission's
// (Glob.clock); the snow on the ground and the puddles build up and go with
// the weather as the mission runs.
//
// GHOSTPOINT_SEASON=fall|autumn|winter|spring|summer (or a day of the year,
// 0-364) overrides the date; GHOSTPOINT_SNOW=0..1 holds the snow cover;
// GHOSTPOINT_NO_SEASONS turns it all off (summer as before).
namespace Poseidon
{
struct SeasonState
{
    bool on = false;
    float day = 182;          // day of the year (0 = 1 January)
    float autumn = 0;         // leaves turned (yellow, red, brown) 0..1
    float leafLoss = 0;       // leaves fallen 0..1 (bare in winter)
    float springGreen = 0;    // fresh light-green leaves and grass 0..1
    float grassDry = 0;       // grass and fields browned 0..1
    float grass = 1;          // ground grass standing 0..1 (none in winter or under snow)
    float airTemp = 15;       // the air now (C)
    float snow = 0;           // snow lying 0..1 (how deep: how steep a slope still holds it)
    float snowStart = 0;      // the snow lying when the mission began (men and vehicles keep it)
    float missionStart = -1;  // the game time it began (s)
    float snowing = 0;        // snow falling now 0..1
    bool snowPrecip = false;  // it is cold enough that what falls is snow
    float melt = 0;           // the snow melting now 0..1 (slush, water running)
    float thaw = 0;           // the spring thaw by the calendar 0..1 (mid February to early April): the thin
                              // snow goes first, the thick clumps last (the owner 12-01)
    float meltWet = 0;        // the ground wet from the thaw's water by the calendar 0..1, puddles growing
    // men and vehicles at the end of winter, as the snowstorms turn to rain (the owner 12-01):
    float topGone = 0;        // the snow on their tops gone 0..1 (late February to the second week of March)
    float slush = 0;          // what is caked low on them (wheels, boots, knees) turned to slush 0..1
    float mud = 0;            // and then to mud 0..1 (through mid March; drying off in late April)
    bool stormStart = false;  // the mission began in falling snow (weapons and faces take some then)
    float persistPuddles = 0; // wet spells: puddles stay full though the rain stops 0..1
    float fogBoost = 0;       // the season's own fog (fall mornings, a snowstorm) 0..1
};

// the day of the year (0 = 1 January): the mission's date, or GHOSTPOINT_SEASON's
float SeasonDayOfYear();
// the state this frame
const SeasonState& Season();
// once a frame: precipitation now (the weather's rain density 0..1), the sun on
// the ground 0..1, the game time (s)
void UpdateSeason(float precipitation, float sunNow, float overcast, float gameTime);
} // namespace Poseidon
