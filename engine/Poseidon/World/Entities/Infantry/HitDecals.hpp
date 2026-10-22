#pragma once
// Wounds where bullets strike a soldier, as in Ghost Recon: a blood stain on
// the body exactly where the bullet went in, lying on the body's surface and
// moving with it.
//
// When a bullet hits, its line is traced against each of the soldier's visual
// LODs in his pose at that moment (the triangle it meets, or the one nearest
// the hit). Round that point, the body's triangles facing the same way are
// cut to the stain's square in the surface's plane: a small mesh of its own
// whose corners are points on the body's triangles, so that, drawn with the
// soldier (his LOD then animated), it is posed from the body's vertices and
// follows every bend. The stains' textures come from the mod (CfgGRWounds);
// without it, or with blood off, there are none.

#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>

#include <vector>

namespace Poseidon
{
class Man;
class LightList;

class HitDecals
{
  public:
    // A bullet struck `man` at `modelPos` (model space, in his current pose),
    // travelling along `modelDir` (model space, unit).
    void Add(Man& man, Vector3Par modelPos, Vector3Par modelDir);
    // The stains on the man's LOD `level`, which is animated now.
    void Draw(Man& man, int level, const Matrix4& transform, const Matrix4& invTransform, float z2,
              const LightList& lights, bool cockpit) const;
    bool Empty() const { return _decals.empty(); }

  private:
    // A point on one of the body's triangles.
    struct Corner
    {
        VertexIndex vertex[3] = {0, 0, 0};
        float bary[3] = {0, 0, 0};
        bool flip = false; // the triangle's winding faces into the body
    };
    // The stain on one LOD: its mesh, each of whose vertices is a Corner.
    struct LevelMesh
    {
        int level = -1;
        std::vector<Corner> corners;
        Ref<LODShapeWithShadow> mesh;
    };
    struct Decal
    {
        std::vector<LevelMesh> levels;
    };
    std::vector<Decal> _decals;
};
} // namespace Poseidon
