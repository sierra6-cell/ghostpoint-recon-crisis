#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// Which cells of the grass's lattice are worth drawing.
//
// The grass shader places one clump per cell of a square lattice round the
// camera, and hides the clumps it finds have nothing to show. It has to run
// every vertex of them to do so, and most of the lattice is beside or behind
// the camera. Here whole blocks of cells are left out before that: those out of
// view, out of the ring's reach, or on ground where no grass grows. Only cells
// that would have drawn nothing are left out.
namespace Poseidon::GrassStrips
{

struct Ring
{
    float camera[3];       // world
    const float* view;     // 4 x 4, rotation only, a point being a row before it
    const float* proj;     // 4 x 4, likewise
    const float* texels;   // the ground: height, cover, blade height, tint
    int size;              // texels a side
    float originX, originZ, cell;
    float spacing;         // m between clumps
    float inner, outer;    // m from the camera; nothing nearer than inner is drawn
    int side;              // cells a side
    float lean;            // how far a blade may reach sideways from its cell (m)
};

// cells x0 .. x0 + w - 1 by z0 .. z0 + h - 1
struct Strip
{
    int x0, z0, w, h;
};

inline constexpr int kBlock = 16; // cells a side

// the ground under a block: false where nothing grows
inline bool GroundUnder(const Ring& r, float x0, float z0, float x1, float z1, float& low, float& high)
{
    const auto texel = [&](float w, float origin) { return static_cast<int>(std::floor((w - origin) / r.cell - 0.5f)); };
    const int i0 = std::max(texel(x0, r.originX), 0), i1 = std::min(texel(x1, r.originX) + 1, r.size - 1);
    const int j0 = std::max(texel(z0, r.originZ), 0), j1 = std::min(texel(z1, r.originZ) + 1, r.size - 1);
    float cover = 0, tall = 0;
    low = 1e10f, high = -1e10f;
    for (int j = j0; j <= j1; j++)
    {
        for (int i = i0; i <= i1; i++)
        {
            const float* t = r.texels + (static_cast<size_t>(j) * r.size + i) * 4;
            low = std::min(low, t[0]);
            high = std::max(high, t[0]);
            cover = std::max(cover, t[1]);
            tall = std::max(tall, t[2]);
        }
    }
    low -= 0.1f;
    high += tall * 1.7f + 0.1f; // (the tallest blade the shader makes of it)
    return cover > 0 && tall > 0;
}

// false when the box (relative to the camera) is wholly beyond one side of the view
inline bool InView(const Ring& r, const float lo[3], const float hi[3])
{
    int outAll = ~0;
    for (int c = 0; c < 8; c++)
    {
        const float p[3] = {c & 1 ? hi[0] : lo[0], c & 2 ? hi[1] : lo[1], c & 4 ? hi[2] : lo[2]};
        float v[4], q[4];
        for (int i = 0; i < 4; i++)
            v[i] = p[0] * r.view[i] + p[1] * r.view[4 + i] + p[2] * r.view[8 + i] + r.view[12 + i];
        for (int i = 0; i < 4; i++)
            q[i] = v[0] * r.proj[i] + v[1] * r.proj[4 + i] + v[2] * r.proj[8 + i] + v[3] * r.proj[12 + i];
        outAll &= (q[0] < -q[3] ? 1 : 0) | (q[0] > q[3] ? 2 : 0) | (q[1] < -q[3] ? 4 : 0) | (q[1] > q[3] ? 8 : 0) |
                  (q[3] <= 0 ? 16 : 0);
    }
    return outAll == 0;
}

// The blocks to draw, joined along x, the nearest rows first.
inline void Find(const Ring& r, std::vector<Strip>& out)
{
    out.clear();
    const float firstX = (std::floor(r.camera[0] / r.spacing) - r.side / 2) * r.spacing;
    const float firstZ = (std::floor(r.camera[2] / r.spacing) - r.side / 2) * r.spacing;
    // (a cell's worth more all round for the rounding of world positions)
    const float slack = r.spacing;
    for (int z = 0; z < r.side; z += kBlock)
    {
        const int h = std::min(kBlock, r.side - z);
        const float wz0 = firstZ + z * r.spacing - slack, wz1 = firstZ + (z + h) * r.spacing + slack;
        bool open = false;
        for (int x = 0; x < r.side; x += kBlock)
        {
            const int w = std::min(kBlock, r.side - x);
            const float wx0 = firstX + x * r.spacing - slack, wx1 = firstX + (x + w) * r.spacing + slack;
            const float dx0 = wx0 - r.camera[0], dx1 = wx1 - r.camera[0];
            const float dz0 = wz0 - r.camera[2], dz1 = wz1 - r.camera[2];
            const float nx = std::max({dx0, -dx1, 0.0f}), nz = std::max({dz0, -dz1, 0.0f});
            const float fx = std::max(-dx0, dx1), fz = std::max(-dz0, dz1);
            bool draw = nx * nx + nz * nz <= r.outer * r.outer &&
                        (r.inner <= 0 || fx * fx + fz * fz >= r.inner * r.inner);
            if (draw)
            {
                float low, high;
                draw = GroundUnder(r, wx0, wz0, wx1, wz1, low, high);
                const float lo[3] = {dx0 - r.lean, low - r.camera[1], dz0 - r.lean};
                const float hi[3] = {dx1 + r.lean, high - r.camera[1], dz1 + r.lean};
                draw = draw && InView(r, lo, hi);
            }
            if (draw && open)
                out.back().w += w;
            else if (draw)
                out.push_back({x, z, w, h});
            open = draw;
        }
    }
    const auto away = [&](const Strip& s) { return std::abs(s.z0 + s.h / 2 - r.side / 2); };
    std::stable_sort(out.begin(), out.end(), [&](const Strip& a, const Strip& b) { return away(a) < away(b); });
}

} // namespace Poseidon::GrassStrips
