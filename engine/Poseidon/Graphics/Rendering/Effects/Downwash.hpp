#pragma once

// A helicopter's rotor downwash: the air its main rotor drives down, spreading
// out along the ground beneath it. The rotors turning now note themselves each
// frame (Helicopter::SimulateDownwash); smoke and dust drift with the air they
// are in (Cloudlet::Simulate), the trees and bushes under one bend away (the
// vertex shader's sway, Engine::SetDownwash).

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon::Downwash
{
struct Rotor
{
    Vector3 hub = VZero;   // the rotor's middle (world)
    float radius = 0;      // its blades' reach (m)
    float speed = 0;       // the air it drives down through its disc (m/s)
    float groundY = 0;     // the ground under it (world y)
    float time = -100;     // when it noted itself (game time, s)
};

constexpr int MaxRotors = 4;
inline Rotor GRotors[MaxRotors];

// (a rotor turning now: its own slot kept, else the oldest)
inline void Note(const void* who, Vector3Par hub, float radius, float speed, float groundY, float time)
{
    static const void* owners[MaxRotors] = {};
    int slot = -1;
    for (int i = 0; i < MaxRotors && slot < 0; i++)
    {
        if (owners[i] == who)
        {
            slot = i;
        }
    }
    if (slot < 0)
    {
        slot = 0;
        for (int i = 1; i < MaxRotors; i++)
        {
            if (GRotors[i].time < GRotors[slot].time)
            {
                slot = i;
            }
        }
        owners[slot] = who;
    }
    GRotors[slot] = {hub, radius, speed, groundY, time};
}

constexpr float Reach = 6.0f; // rotor radii out, along the ground
constexpr float GroundFrom = 42.0f, GroundFull = 22.0f; // m up: the wash first felt there; all of it

// The air's speed at `pos` from the rotors turning (zero away from them): down
// through each disc, out along the ground below it, weaker the further out.
inline Vector3 Velocity(Vector3Par pos, float now)
{
    Vector3 v = VZero;
    for (const Rotor& r : GRotors)
    {
        if (now - r.time > 0.5f || r.speed <= 0 || r.radius <= 0)
        {
            continue;
        }
        const float dx = pos.X() - r.hub.X(), dz = pos.Z() - r.hub.Z();
        const float d = std::sqrt(dx * dx + dz * dz);
        const float below = r.hub.Y() - pos.Y();
        const float aboveGround = pos.Y() - r.groundY;
        if (below < -1 || d > Reach * r.radius)
        {
            continue;
        }
        // (the column under the disc, slowing as it nears the ground and fans out)
        const float column = std::clamp(1.0f - d / r.radius, 0.0f, 1.0f);
        const float groundNear = std::clamp(1.0f - aboveGround / (0.6f * r.radius + 1), 0.0f, 1.0f);
        v[1] -= r.speed * column * (1 - groundNear);
        // (along the ground: out from under it, slowing the further it spreads, none past
        // its reach; from as high up as it raises dust)
        const float felt = std::clamp((GroundFrom - (r.hub.Y() - r.groundY)) / (GroundFrom - GroundFull), 0.0f, 1.0f) *
                           std::clamp((Reach - d / r.radius) / 1.5f, 0.0f, 1.0f);
        if (d > 0.1f && groundNear > 0)
        {
            const float out = r.speed * 0.9f * groundNear * felt * std::clamp(d / r.radius, 0.0f, 1.0f) /
                              (1 + 0.6f * std::max(d - r.radius, 0.0f) / r.radius);
            v[0] += dx / d * out;
            v[2] += dz / d * out;
        }
    }
    return v;
}
} // namespace Poseidon::Downwash
