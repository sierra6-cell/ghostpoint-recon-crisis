#include <Poseidon/World/Season.hpp>
#include <Poseidon/World/Terrain/GroundClutter.hpp>

#include <Poseidon/AI/EntityAI.hpp>
#include <Poseidon/World/Entities/Vehicles/House.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Graphics/Textures/TextureBank.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Scene/Object.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/World.hpp>

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_map>
#include <vector>

namespace Poseidon::GroundClutter
{

namespace
{
constexpr int kGridSize = 240;     // texels a side (grass reaches half of it less kRecentre)
constexpr float kGridCell = 1.0f;  // metres a texel
constexpr float kRecentre = 20.0f; // camera this far from the grid's centre: rebuild it

struct State
{
    const Landscape* land = nullptr;
    std::string landName;
    std::unordered_map<const Texture*, Clutter> surfaces;
    std::vector<float> texels;
    float originX = 0, originZ = 0;
    bool valid = false;
    unsigned version = 0;
};
State g;

void ForLandscape(const Landscape& land)
{
    const char* name = land.GetName();
    if (g.land == &land && g.landName == (name ? name : ""))
    {
        return;
    }
    g.land = &land;
    g.landName = name ? name : "";
    g.surfaces.clear();
    g.valid = false;
}

const Clutter& SurfaceClutter(const Texture* tex)
{
    auto it = g.surfaces.find(tex);
    if (it != g.surfaces.end())
    {
        return it->second;
    }
    Clutter c;
    if (tex)
    {
        const char* name = tex->GetName();
        const RStringB env = tex->GetSoundEnv();
        c = ClassifySurface(name ? name : "", (const char*)env ? (const char*)env : "");
        // (one line per ground texture, for tuning the table to an island)
        LOG_INFO(World, "Grass: ground '{}' (sound '{}') grows {} (cover {:.2f}, {:.2f} m)", name ? name : "?",
                 (const char*)env ? (const char*)env : "", KindName(c.kind), c.density, c.height);
    }
    return g.surfaces.emplace(tex, c).first->second;
}

// steep ground (cliffs, embankments) grows less
float SlopeFactor(float dX, float dZ)
{
    const float slope = std::sqrt(dX * dX + dZ * dZ);
    return std::clamp(1.0f - (slope - 0.9f) / 0.5f, 0.0f, 1.0f);
}

// The ground's own clutter at (x, z), before roads and buildings.
Clutter GroundAt(const Landscape& land, float x, float z, float& y)
{
    float dX = 0, dZ = 0;
    Texture* tex = nullptr;
    y = land.SurfaceY(x, z, &dX, &dZ, &tex);
    Clutter c = SurfaceClutter(tex);
    if (y < land.GetSeaLevel() + 0.2f)
    {
        c.density = 0;
    }
    c.density *= SlopeFactor(dX, dZ);
    return c;
}

// The texels under objects with a surface of their own (roads, floors,
// bridges, runways) bare.
void ClearUnderObjects(const Landscape& land)
{
    const float x0 = g.originX, z0 = g.originZ, extent = kGridSize * kGridCell;
    const float grid = land.GetLandGrid();
    const int range = land.GetLandRange();
    const int gx0 = std::max(0, static_cast<int>(std::floor(x0 / grid)) - 1);
    const int gz0 = std::max(0, static_cast<int>(std::floor(z0 / grid)) - 1);
    const int gx1 = std::min(range - 1, static_cast<int>(std::floor((x0 + extent) / grid)) + 1);
    const int gz1 = std::min(range - 1, static_cast<int>(std::floor((z0 + extent) / grid)) + 1);
    for (int gz = gz0; gz <= gz1; gz++)
    {
        for (int gx = gx0; gx <= gx1; gx++)
        {
            const ObjectList& list = land.GetObjects(gz, gx);
            for (int i = 0; i < list.Size(); i++)
            {
                Object* obj = list[i];
                // (only what stays put: a truck's or a tank's deck left a bare
                // square where it had stood until the grid was next made)
                if (obj && !obj->Static())
                {
                    continue;
                }
                LODShape* lShape = obj ? obj->GetShape() : nullptr;
                Shape* roadway = lShape ? lShape->RoadwayLevel() : nullptr;
                if (!roadway)
                {
                    continue;
                }
                const Vector3 mn = roadway->Min(), mx = roadway->Max();
                const bool boxed = mx.X() - mn.X() > 0.01f && mx.Z() - mn.Z() > 0.01f;
                const float radius = lShape->BoundingSphere();
                const Vector3 pos = obj->Position();
                const int i0 = std::max(0, static_cast<int>((pos.X() - radius - x0) / kGridCell));
                const int i1 = std::min(kGridSize - 1, static_cast<int>((pos.X() + radius - x0) / kGridCell));
                const int j0 = std::max(0, static_cast<int>((pos.Z() - radius - z0) / kGridCell));
                const int j1 = std::min(kGridSize - 1, static_cast<int>((pos.Z() + radius - z0) / kGridCell));
                Matrix4Val inv = obj->GetInvTransform();
                for (int j = j0; j <= j1; j++)
                {
                    for (int k = i0; k <= i1; k++)
                    {
                        float* t = &g.texels[(j * kGridSize + k) * 4];
                        if (t[1] <= 0)
                        {
                            continue;
                        }
                        const float x = x0 + (k + 0.5f) * kGridCell, z = z0 + (j + 0.5f) * kGridCell;
                        if (boxed)
                        {
                            const Vector3 m = inv.FastTransform(Point3(x, t[0], z));
                            if (m.X() >= mn.X() - 0.4f && m.X() <= mx.X() + 0.4f && m.Z() >= mn.Z() - 0.4f &&
                                m.Z() <= mx.Z() + 0.4f)
                            {
                                t[1] = 0;
                            }
                        }
                        else
                        {
                            // no box to go by: ask the surfaces themselves
                            Texture* landTex = nullptr;
                            Texture* topTex = nullptr;
                            float dX, dZ;
                            land.SurfaceY(x, z, &dX, &dZ, &landTex);
                            land.RoadSurfaceY(x, z, nullptr, nullptr, &topTex);
                            if (topTex != landTex)
                            {
                                t[1] = 0;
                            }
                        }
                    }
                }
            }
        }
    }
}

void Rebuild(const Landscape& land, float camX, float camZ)
{
    g.originX = std::floor(camX / kGridCell) * kGridCell - kGridSize * kGridCell * 0.5f;
    g.originZ = std::floor(camZ / kGridCell) * kGridCell - kGridSize * kGridCell * 0.5f;
    g.texels.assign(static_cast<size_t>(kGridSize) * kGridSize * 4, 0.0f);
    for (int j = 0; j < kGridSize; j++)
    {
        const float z = g.originZ + (j + 0.5f) * kGridCell;
        for (int i = 0; i < kGridSize; i++)
        {
            const float x = g.originX + (i + 0.5f) * kGridCell;
            float y = 0;
            const Clutter c = GroundAt(land, x, z, y);
            float* t = &g.texels[(j * kGridSize + i) * 4];
            t[0] = y;
            t[1] = c.density;
            t[2] = c.height;
            t[3] = c.tint;
        }
    }
    ClearUnderObjects(land);
    g.valid = true;
    g.version++;
}
} // namespace

void DrawForScene(const Landscape& land, Scene& scene)
{
    if (!GEngine)
    {
        return;
    }
    const float range = GEngine->GetGrassRange();
    if (range <= 0)
    {
        return;
    }
    // (winter, or snow lying: no grass)
    if (Poseidon::Season().on && Poseidon::Season().grass < 0.02f)
    {
        return;
    }
    const Camera* cam = scene.GetCamera();
    if (!cam)
    {
        return;
    }
    const Vector3 camPos = cam->Position();
    // high above the ground nothing within reach grows
    const float camGround = land.SurfaceY(camPos.X(), camPos.Z());
    if (camPos.Y() - camGround > range)
    {
        return;
    }
    ForLandscape(land);
    const float half = kGridSize * kGridCell * 0.5f;
    if (!g.valid || std::abs(camPos.X() - (g.originX + half)) > kRecentre ||
        std::abs(camPos.Z() - (g.originZ + half)) > kRecentre)
    {
        Rebuild(land, camPos.X(), camPos.Z());
        // (which ground is under the camera, for tuning the table to an island)
        Texture* camTex = nullptr;
        float cdX = 0, cdZ = 0;
        land.SurfaceY(camPos.X(), camPos.Z(), &cdX, &cdZ, &camTex);
        const char* camTexName = camTex ? camTex->GetName() : nullptr;
        LOG_INFO(World, "Grass: camera at [{:.0f},{:.0f}] over ground '{}'", camPos.X(), camPos.Z(),
                 camTexName ? camTexName : "?");
    }

    Engine::GrassFrame f;
    f.texels = g.texels.data();
    f.size = kGridSize;
    f.cell = kGridCell;
    f.originX = g.originX;
    f.originZ = g.originZ;
    f.version = g.version;
    f.range = std::min(range, half - kRecentre - 2);
    if (const LightSun* sun = scene.MainLight())
    {
        const Color dif = sun->Diffuse(), amb = sun->Ambient();
        // through the eye's filter as the ground is lit (the goggles' gain, the brightness setting)
        const Color accom = GEngine->GetAccomodateEye();
        f.sunDiffuse[0] = dif.R() * accom.R(), f.sunDiffuse[1] = dif.G() * accom.G(), f.sunDiffuse[2] = dif.B() * accom.B();
        f.ambient[0] = amb.R() * accom.R(), f.ambient[1] = amb.G() * accom.G(), f.ambient[2] = amb.B() * accom.B();
    }
    // the local lights round the camera, nearest first (the renderer takes 8)
    LightList near;
    {
        LightList work;
        const LightList& found = scene.SelectLights(camPos, f.range, work);
        std::vector<Light*> sorted;
        for (int i = 0; i < found.Size(); i++)
        {
            if (found[i])
                sorted.push_back(found[i]);
        }
        std::sort(sorted.begin(), sorted.end(), [&](const Light* a, const Light* b)
                  { return a->SquareDistance(camPos) < b->SquareDistance(camPos); });
        for (Light* l : sorted)
        {
            near.Add(l);
        }
    }
    f.lights = &near;
    // the soldiers and vehicles in the grass: of what is drawn this frame
    // (on the ground, not flying), the nearest the camera
    {
        struct P
        {
            float d2, x, y, z, r, flat;
        };
        std::vector<P> found;
        // (all of them round the camera, not only those drawn this frame: one
        // just out of view, or a handful more than fit, came and went as the
        // view turned, and the grass with them)
        const int nObjs = GWorld ? GWorld->NVehicles() : 0;
        for (int i = 0; i < nObjs; i++)
        {
            const Object* o = GWorld->GetVehicle(i);
            const EntityAI* e = o ? dyn_cast<const EntityAI>(o) : nullptr;
            // (not houses, sheds, walls and the like: those are EntityAI too,
            // as supply points, and each flattened the grass round it as a
            // vehicle would, a different handful of them as they came into
            // and out of view, so grass blinked in and out near towns)
            if (!e || e->Airborne() || !o->GetShape() || o->Static() || dyn_cast<const Building>(o))
                continue;
            const Vector3 pos = o->Position();
            const float d2 = pos.Distance2(camPos);
            if (d2 > Square(f.range + 10.0f))
                continue;
            const float bs = o->GetShape()->BoundingSphere();
            const float ground = GLandscape ? GLandscape->SurfaceY(pos.X(), pos.Z()) : pos.Y();
            if (pos.Y() - ground > bs + 1.5f)
                continue; // (up on something, or in the air)
            const bool soldier = bs < 1.6f;
            // a man parts the blades round his feet standing, a little wider
            // crouching, his whole body's width lying (the owner 11-30: smaller standing)
            float manR = 0.45f;
            if (const Man* m = soldier ? dyn_cast<const Man>(o) : nullptr)
            {
                const int pos = m->StanceUpDegree();
                manR = pos == ManPosCrouch || pos == ManPosHandGunCrouch ? 0.32f
                       : pos >= ManPosCombat                             ? 0.22f
                                                                         : 0.45f;
            }
            // a vehicle's sphere reaches its ends: the blades part across its width
            found.push_back({d2, pos.X(), ground, pos.Z(), soldier ? manR : bs * 0.55f, soldier ? 0.25f : 0.9f});
        }
        std::sort(found.begin(), found.end(), [](const P& a, const P& b) { return a.d2 < b.d2; });
        for (const P& p : found)
        {
            if (f.pusherCount >= Engine::GrassFrame::MaxPushers)
                break;
            float* q = f.pushers[f.pusherCount++];
            q[0] = p.x, q[1] = p.y, q[2] = p.z, q[3] = p.r, q[4] = p.flat;
        }
    }
    GEngine->FlushQueues();
    GEngine->DrawGrass(f);
}

Clutter At(const Landscape& land, float x, float z)
{
    ForLandscape(land);
    float y = 0;
    Clutter c = GroundAt(land, x, z, y);
    if (c.density <= 0)
    {
        return c;
    }
    // on a road, a floor or a bridge: nothing grows
    float dX, dZ;
    Texture* landTex = nullptr;
    Texture* topTex = nullptr;
    land.SurfaceY(x, z, &dX, &dZ, &landTex);
    land.RoadSurfaceY(x, z, nullptr, nullptr, &topTex);
    if (topTex != landTex)
    {
        c.density = 0;
        return c;
    }
    return ClutterWithPatch(c, x, z);
}

float HiddenFactor(const EntityAI* viewer, const EntityAI* target, float distance)
{
    if (!GLandscape || !viewer || !target || target->Airborne() || target->GetRadius() > 2.5f)
    {
        return 1;
    }
    // what grows where he is, looked up again once he has moved
    struct Spot
    {
        float x = 1e10f, z = 1e10f;
        float groundY = 0;
        Clutter c;
    };
    static std::unordered_map<const EntityAI*, Spot> spots;
    if (spots.size() > 4096)
    {
        spots.clear();
    }
    const Vector3 pos = target->Position();
    Spot& s = spots[target];
    if (std::abs(s.x - pos.X()) > 0.5f || std::abs(s.z - pos.Z()) > 0.5f)
    {
        ForLandscape(*GLandscape);
        s.x = pos.X();
        s.z = pos.Z();
        s.groundY = GLandscape->SurfaceY(pos.X(), pos.Z());
        s.c = At(*GLandscape, pos.X(), pos.Z());
    }
    if (s.c.density <= 0)
    {
        return 1;
    }
    const float eyeAbove = viewer->AimingPosition().Y() - s.groundY;
    const float conceal =
        GrassConcealment(s.c.density, s.c.height, BodyHeightForStance(target->StanceSize()), distance, eyeAbove);
    return 1 - 0.92f * conceal;
}

} // namespace Poseidon::GroundClutter
