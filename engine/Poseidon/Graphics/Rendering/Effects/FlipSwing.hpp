#pragma once

#include <algorithm>
#include <cmath>

namespace Poseidon
{
// A lingering puff's flipbook (vehicle dust, which hangs about for most of a
// minute): played at a natural speed through the full part of its sheet and
// back again, without a stop or a jump, whatever the sheet's first and last
// frames look like. `age` s old, there and back every `period` s, from
// `offset` (0..1) of that. Returns the phase, 0..1.
constexpr float SwingFrom = 0.12f, SwingTo = 0.85f;
inline float FlipSwing(float age, float period, float offset)
{
    const float turns = age / std::max(period, 0.1f) + offset;
    const float t = turns - std::floor(turns);
    const float there = t < 0.5f ? t * 2 : 2 - t * 2;
    // (eased where it turns)
    const float eased = there * there * (3 - 2 * there);
    return SwingFrom + (SwingTo - SwingFrom) * (0.5f * there + 0.5f * eased);
}
} // namespace Poseidon
