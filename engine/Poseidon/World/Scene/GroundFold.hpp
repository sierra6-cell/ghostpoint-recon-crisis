#pragma once

#include <Poseidon/Foundation/Math/Math3D.hpp>

#include <algorithm>
#include <cmath>

namespace Poseidon
{
// A square forest block follows the ground under it: one cell of the terrain,
// two flat triangles that meet on the diagonal. The first triangle's slope goes
// into the block's matrix; past the diagonal every point is raised (or lowered)
// in proportion to how far past it is, which the vertex shader does from two
// numbers. So the block's vertices never change, and any number of blocks can
// be drawn at once, each on its own ground.
struct GroundFold
{
    Matrix4 transform;  // model to world, on the first triangle's plane
    float rise = 0;     // metres up for each metre of x + z past the diagonal
    double line = 0;    // the diagonal: x + z (world)

    // Placed at `at` (its own matrix, not bent). y00..y11: the ground's height at
    // the cell's corners (first figure z, second x); (cellX, cellZ): the cell;
    // height: the model's own y in the ground's terms (y 0 is at y + height)
    static GroundFold Make(const Matrix4& at, float y00, float y01, float y10, float y11, int cellX, int cellZ,
                           float cell, float height)
    {
        GroundFold f;
        f.transform = at;
        const float slopeX = (y01 - y00) / cell, slopeZ = (y10 - y00) / cell;
        for (int k = 0; k < 3; k++)
        {
            f.transform(1, k) = slopeX * at(0, k) + slopeZ * at(2, k) + (k == 1 ? 1.0f : 0.0f);
        }
        const Vector3 p = at.Position();
        const float x = static_cast<float>(p.X() - static_cast<double>(cellX) * cell);
        const float z = static_cast<float>(p.Z() - static_cast<double>(cellZ) * cell);
        f.transform.SetPosition(Vector3(p.X(), y00 + slopeX * x + slopeZ * z + height, p.Z()));
        f.rise = (y11 - y10 - y01 + y00) / cell;
        f.line = (static_cast<double>(cellX) + cellZ + 1) * cell;
        return f;
    }

    // as the vertex shader has it
    Vector3 Place(Vector3Par model) const
    {
        Vector3 w = transform.FastTransform(model);
        const double past = static_cast<double>(w.X()) + w.Z() - line;
        w[1] += rise * static_cast<float>(std::max(past, 0.0));
        return w;
    }
};
} // namespace Poseidon
