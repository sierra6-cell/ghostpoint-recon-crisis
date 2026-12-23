#pragma once

// How a weapon is held beyond the rifles' animations: up and ahead of him prone,
// where those have it too low and too near; a machine gun's stock held from below
// with the left hand while its bipod stands on something; and the box under a gun
// fed from the right (the PKM's) held from below while it does not.

#include <Poseidon/World/Entities/Weapons/BeltReload.hpp>

namespace Poseidon::WeaponHold
{
using Foundation::Matrix4;
using Foundation::Vector3;

constexpr float Up = 0.05f, Ahead = 0.05f; // metres, prone: as high before the eye as standing
constexpr float Time = 0.35f;              // seconds, into either and back

// `share` a step of `dt` on, towards 1 or back to 0.
inline float Step(float share, bool on, float dt)
{
    return std::clamp(share + (on ? dt : -dt) / Time, 0.0f, 1.0f);
}

// Where the left hand holds the stock from below: its underside this far from its end.
// Or where the model says, as the middle of the hand there (its point
// "understock"): the palm this much above.
constexpr float HandHalf = 0.02f;
constexpr float FromEnd = 0.09f, Around = 0.05f, Narrow = 0.04f;
struct Stock
{
    bool found = false;
    bool grip = false; // (`under` a grip's: where the fist is round it, as a foregrip's)
    Vector3 under = Vector3(0, 0, 0);
};
inline Stock FindStock(const Vector3* points, int n, const Vector3& back)
{
    const Vector3 right = back.CrossProduct(Vector3(0, 1, 0));
    float rear = -1e6f, low = 1e6f;
    for (int i = 0; i < n; i++)
    {
        rear = std::max(rear, points[i].DotProduct(back));
    }
    Stock stock;
    for (int i = 0; i < n; i++)
    {
        if (std::fabs(points[i].DotProduct(back) - (rear - FromEnd)) < Around &&
            std::fabs(points[i].DotProduct(right)) < Narrow)
        {
            low = std::min(low, points[i].Y());
            stock.found = true;
        }
    }
    if (stock.found)
    {
        stock.under = back * (rear - FromEnd) + Vector3(0, low, 0);
    }
    return stock;
}

// Lying behind the gun with that hand under its stock, or at its feed cover and its
// box, the left elbow rests on the ground under his shoulder: down, and only this
// much out to the side (of Wrist::Hung's way out).
constexpr float ProneOut = 0.5f;

// The left hand on either, palm up (`like`, `wrist`: as BeltReload::Pose's).
inline Matrix4 UnderStock(const Vector3& under, const Vector3& back, const Matrix4& like, const Vector3& wrist)
{
    const Vector3 up(0, 1, 0), right = back.CrossProduct(up);
    return BeltReload::Pose(like, wrist, under, back * 0.1f + up * 0.15f + right * 0.95f, up + right * 0.1f, 0.115f,
                            0.03f);
}
inline Matrix4 UnderBox(const BeltReload::Place& at, const Matrix4& like, const Vector3& wrist)
{
    const Vector3 under(at.box.X(), at.boxLow, at.box.Z());
    return BeltReload::Pose(like, wrist, under, at.To(-0.5f, 0.1f, 0.85f), at.To(0, 1, 0.15f), 0.115f, 0.03f);
}
} // namespace Poseidon::WeaponHold
