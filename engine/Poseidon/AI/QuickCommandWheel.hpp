#pragma once

#include <algorithm>
#include <cmath>

// The quick command menu's wheel: which of its slots the mouse has pushed to.
// Apart from the running game, so that unit tests cover it.
namespace Poseidon::QuickCommand
{
constexpr int Slots = 8; // the first straight up, then clockwise

// Of `x` (right) and `y` (down), in wheel radii: -1 within `dead` of the middle.
inline int SlotAt(float x, float y, float dead = 0.35f)
{
    if (x * x + y * y < dead * dead)
    {
        return -1;
    }
    constexpr float turn = 6.2831853f;
    const float angle = std::atan2(x, -y); // 0 up, clockwise
    const int slot = static_cast<int>(std::floor(angle / turn * Slots + 0.5f));
    return ((slot % Slots) + Slots) % Slots;
}

// The pointer moved, kept on the wheel (so that it turns back at once).
inline void Push(float& x, float& y, float dx, float dy)
{
    x += dx;
    y += dy;
    const float r = std::sqrt(x * x + y * y);
    if (r > 1)
    {
        x /= r;
        y /= r;
    }
}

// Whether something at `cosine` (of its angle off the view's middle) is under
// the marker: within a few degrees.
constexpr float MarkerDegrees = 4;
inline bool UnderMarker(float cosine, float degrees = MarkerDegrees)
{
    return cosine >= std::cos(degrees * 3.14159265f / 180);
}
} // namespace Poseidon::QuickCommand
