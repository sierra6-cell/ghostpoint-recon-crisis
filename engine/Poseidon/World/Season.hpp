#pragma once

// Seasons, their colours (ported from the graphics build, Yev 12-06): the time
// of year turns the leaves in the fall (by the kind of tree, each at its own
// pace) and browns them as they would fall, browns the grass and the green
// ground, and brings fresh light green in the spring. The date is the
// mission's (Glob.clock). Snow, mud and the rest of the graphics build's
// seasons are not here.
//
// GHOSTPOINT_SEASON=fall|autumn|latefall|winter|spring|summer (or a day of the
// year, 0-364) overrides the date; GHOSTPOINT_NO_SEASONS turns it off.
namespace Poseidon
{
struct SeasonState
{
    bool on = false;
    float day = 182;       // day of the year (0 = 1 January)
    float autumn = 0;      // leaves turned (yellow, red, brown) 0..1
    float leafLoss = 0;    // leaves gone (here: browned, dead) 0..1
    float springGreen = 0; // fresh light-green leaves and grass 0..1
    float grassDry = 0;    // grass and fields browned 0..1
};

// the day of the year (0 = 1 January): the mission's date, or GHOSTPOINT_SEASON's
float SeasonDayOfYear();
// the state now (worked out again as the date changes)
const SeasonState& Season();
} // namespace Poseidon
