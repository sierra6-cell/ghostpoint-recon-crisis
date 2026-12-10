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
class Object;
class LightList;

class HitDecals
{
  public:
    // A bullet struck `man` at `modelPos` (model space, in his current pose),
    // travelling along `modelDir` (model space, unit).
    void Add(Man& man, Vector3Par modelPos, Vector3Par modelDir);
    // A round struck a vehicle: a mark of kind `kind` (a VehicleMark) there.
    enum VehicleMark
    {
        Scuff = 3, // a rifle's bullet: bare metal
        Gouge = 4, // 12.7 to 30 mm: a gouge, its rim bright
        Scorch = 5, // a shell's, a missile's burst: blackened
        Soot = 6,   // a sight struck: charred
    };
    void AddMark(Object& vehicle, Vector3Par modelPos, Vector3Par modelDir, int kind);
    // A blast at `modelBlast` (model space) reached him, `strength` 0..1: a burn
    // on the side facing it and its shrapnel's speckles round it.
    void AddBlast(Man& man, Vector3Par modelBlast, float strength);
    // The stains on the man's LOD `level`, which is animated now.
    void Draw(Object& body, int level, const Matrix4& transform, const Matrix4& invTransform, float z2,
              const LightList& lights, bool cockpit) const;
    bool Empty() const { return _decals.empty(); }

  private:
    // A stain of kind `kind` (0 bullet, 1 burn, 2 speckle) where the line along
    // `modelDir` through `modelPos` meets the body; false when it does not.
    bool AddDecal(Object& body, Vector3Par modelPos, Vector3Par modelDir, int kind);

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
        int kind = 0;      // (0 bullet, 1 burn, 2 speckle; a VehicleMark)
        float born = 0;    // Glob.time, s: a mark's heat (fresh, hot to a thermal sight)
    };
    std::vector<Decal> _decals;
};
} // namespace Poseidon
