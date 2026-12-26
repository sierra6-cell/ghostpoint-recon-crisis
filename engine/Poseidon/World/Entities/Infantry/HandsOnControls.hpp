#pragma once

// What a vehicle's driver has his hands round and his feet on: a pilot's stick,
// collective or throttle, and pedals (Transport::DriverHands, Man::HoldControls).

#include <Poseidon/Foundation/Math/Math3D.hpp>

namespace Poseidon
{
struct HandsOnControls
{
    struct Grip
    {
        bool held = false;
        // the middle of what the hand is closed round; along it, the thumb's end
        // up; and the way his fingers start round it, across it
        Vector3 at = VZero, along = VUp, front = VForward;
    };
    Grip left, right;
    static constexpr float LeanMost = 0.08f; // a shoulder forward, to reach

    struct Foot
    {
        bool moved = false;  // (by `by` from where his animation has it)
        bool placed = false; // (with the ball of it at `at` first)
        Vector3 at = VZero, by = VZero;
    };
    Foot leftFoot, rightFoot;

    // (from one frame to another)
    void Move(const Matrix4& to)
    {
        for (Grip* grip : {&left, &right})
        {
            grip->at = to.FastTransform(grip->at);
            grip->along = to.Rotate(grip->along).Normalized();
            grip->front = to.Rotate(grip->front).Normalized();
        }
        for (Foot* foot : {&leftFoot, &rightFoot})
        {
            foot->at = to.FastTransform(foot->at);
            foot->by = to.Rotate(foot->by);
        }
    }
};
} // namespace Poseidon
