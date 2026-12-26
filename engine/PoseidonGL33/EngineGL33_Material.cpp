#include <cstdlib>
#include <PoseidonGL33/EngineGL33.hpp>

#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>

static inline float PlaneDistance2(const Plane& p1, const Plane& p2)
{
    float d = Square(p1.D() - p2.D());
    d += p1.Normal().Distance2(p2.Normal());
    return d;
}


// Cheap order-sensitive signature of a draw's light list (count + element
// pointers). Lights are static within a frame and the material cache is reset
// at pass boundaries, so identity by pointer is sufficient to tell whether two
// draws were handed the same set of local lights.
static uint64_t LightsSignature(const LightList& lights)
{
    uint64_t sig = static_cast<uint64_t>(lights.Size());
    for (int i = 0; i < lights.Size(); i++)
        sig = sig * 1099511628211ull ^ reinterpret_cast<uintptr_t>(static_cast<const Light*>(lights[i]));
    return sig;
}

#ifndef NDEBUG
// Signature of the frame-constant lighting inputs DoSetMaterial folds into its
// upload (MainLight NightEffect, sun diffuse/ambient, sun-enable) but
// deliberately leaves OUT of the per-draw cache key — they are constant within a
// frame and the cache is invalidated each frame (InitDraw), so they cannot go
// stale. The debug tripwire in SetMaterial asserts that invariant holds.
static uint64_t MaterialFrameInputsSig(const render::LegacySpec& spec, bool sunEnabled)
{
    LightSun* sun = GScene->MainLight();
    float night = sun->NightEffect();
    if (static_cast<std::uint32_t>(spec.material & render::Material::DisableSun) != 0)
        night = 1.0f;
    const Color d = sun->Diffuse();
    const Color a = sun->Ambient();
    const float vals[] = {night, d.R(), d.G(), d.B(), d.A(), a.R(), a.G(), a.B(), a.A()};
    uint64_t h = sunEnabled ? 14695981039346656037ull : 1099511628211ull;
    for (float f : vals)
    {
        uint32_t bits;
        std::memcpy(&bits, &f, sizeof(bits));
        h = (h ^ bits) * 1099511628211ull;
    }
    return h;
}
#endif

// Set material and lights for rendering — low-level path that updates
// pixel-shader specular selection and uploads material constants.
void EngineGL33::DoSetMaterial(const TLMaterial& mat, const LightList& lights, const Poseidon::render::LegacySpec& spec)
{
    _materialSet = mat;
    // Cache key narrows to the only material bit SetMaterial actually
    // compares against: DisableSun.  Other bits in `spec.material` are
    // not part of the material-state contract here.
    _materialSetSpec = static_cast<int>(static_cast<std::uint32_t>(spec.material & Poseidon::render::Material::DisableSun));
    _materialSetLightsSig = LightsSignature(lights);
#ifndef NDEBUG
    _materialFrameInputsSig = MaterialFrameInputsSig(spec, _sunEnabled);
#endif

    PROFILE_DX_SCOPE(3mat);

    UploadVSMaterialConstants(mat, _sunEnabled);

    // Local lights illuminate geometry only at night; DisableSun materials
    // (which the legacy SetupLights forced to full night) always receive them.
    float night = GScene->MainLight()->NightEffect();
    if (static_cast<std::uint32_t>(spec.material & render::Material::DisableSun) != 0)
        night = 1.0f;
    UploadVSLights(lights, mat, night);

    if (mat.specularPower > 0)
        SelectPixelShaderSpecular(PSSSpecular);
    else
        SelectPixelShaderSpecular(PSSNormal);
}

// Set material and lights with caching — high-level path used by callers,
// avoids redundant DoSetMaterial calls when the active state already matches.
namespace Poseidon { extern int GPDebugWaterSeg; }
const float* GpVsLightBlock(int& count); // (EngineGL33_Shaders.cpp)
void GpVsMatSlots(float out[20]);
void EngineGL33::SetMaterial(const TLMaterial& mat, const LightList& lights, const Poseidon::render::LegacySpec& spec)
{
    if (Poseidon::GPDebugWaterSeg)
        LOG_INFO(Graphics, "GPDBG water mat specPow {} spec {:.2f} {:.2f} {:.2f} dif {:.2f} {:.2f} {:.2f} {:.2f} amb {:.2f} emi {:.2f} cached {} specSel {}", mat.specularPower, mat.specular.R(), mat.specular.G(), mat.specular.B(), mat.diffuse.R(), mat.diffuse.G(), mat.diffuse.B(), mat.diffuse.A(), mat.ambient.R(), mat.emmisive.R(), mat == _materialSet ? 1 : 0, static_cast<int>(_pixelShaderSpecularSel));
    const int narrowedKey = static_cast<int>(static_cast<std::uint32_t>(spec.material & Poseidon::render::Material::DisableSun));
    // A hit skips the upload only if the light slots still hold exactly what
    // this material's upload left there and the camera hasn't moved (they are
    // camera-relative): a pass that rewrote them behind the cache's back left
    // a road piece drawn with no lamps for a frame. GPDBG_NOMATCACHE: no cache.
    static const bool noCache = std::getenv("GPDBG_NOMATCACHE") != nullptr;
    int nBlk = 0;
    const float* blk = GpVsLightBlock(nBlk);
    float matNow[20];
    GpVsMatSlots(matNow);
    if (!noCache && mat == _materialSet && _materialSetSpec == narrowedKey && LightsSignature(lights) == _materialSetLightsSig &&
        std::memcmp(_materialSetCam, _frameState.cameraPos, sizeof(_materialSetCam)) == 0 &&
        std::memcmp(_materialSetLightBlk, blk, sizeof(_materialSetLightBlk)) == 0 &&
        std::memcmp(_materialSetMatSlots, matNow, sizeof(matNow)) == 0)
    {
        return;
    }
    DoSetMaterial(mat, lights, spec);
    std::memcpy(_materialSetCam, _frameState.cameraPos, sizeof(_materialSetCam));
    std::memcpy(_materialSetLightBlk, GpVsLightBlock(nBlk), sizeof(_materialSetLightBlk));
    GpVsMatSlots(_materialSetMatSlots);
}

// Forget what SetMaterial last uploaded, so the next call uploads again (after
// a pass wrote the material or light constants behind its back).
void EngineGL33::InvalidateMaterialCache()
{
    _materialSetSpec = -1;
    _materialSetLightsSig = ~0ull;
}

void EngineGL33::EnableSunLight(bool enable)
{
    if (_sunEnabled == enable)
        return;
    _sunEnabled = enable;
    _frameState.sunEnabled = enable;
    if (!IsIn3DPass())
        return;
    UploadFrameConstants(_frameState);

    _materialSetSpec = -1;
    _materialSet.diffuse = Color(-1, -1, -1, -1);
    _materialSet.ambient = Color(-1, -1, -1, -1);
    _materialSet.forcedDiffuse = Color(-1, -1, -1, -1);
    _materialSet.emmisive = Color(-1, -1, -1, -1);
    _materialSet.specFlags = 0;
}
