#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Core/Global.hpp>

#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Graphics/Rendering/Lighting/Lights.hpp>
#include <Poseidon/World/Scene/Object.hpp>
#include <Poseidon/World/Scene/ObjectClasses.hpp>
#include <Poseidon/World/Scene/Camera/Camera.hpp>
#include <Poseidon/World/Simulation/FrameInv.hpp>
#include <Poseidon/Graphics/Rendering/Primitives/Poly.hpp>
#include <Poseidon/Graphics/Shadow/ShadowMath.hpp>

#include <chrono>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <iterator>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>

#include <cstdlib>
#include <vector>
#include <array>
#include <utility>
#include <Poseidon/Foundation/Containers/StreamArray.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Math/MathOpt.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>

// Test/debug instrumentation: count of solid shadow-caster vertices contributed by
// PROXIES (weapon, crew) on the last depth pass. >0 proves the proxy actually cast.
// Read by the triShadowProxyVerts verb.

namespace Poseidon
{
static int g_lastShadowProxyVerts = 0;
} // namespace Poseidon
int LastShadowProxyVertCount()
{
    using namespace Poseidon;
    return g_lastShadowProxyVerts;
}
namespace Poseidon
{
// (tests: GPDBG_SHADOW_UNPOSED: vehicles cast from their rest pose, as before)
static bool GPDBG_SHADOW_UNPOSED()
{
    static const bool on = std::getenv("GPDBG_SHADOW_UNPOSED") != nullptr;
    return on;
}

// World-space caster-vert cache for STATIC casters. Re-walking every visible
// caster's faces and re-transforming ~450k verts to camera-relative each frame
// cost 4.1 ms CPU in a battle scene; statics never change pose, so their world
// verts are collected once and emitted with a bulk camera subtract (~10× less
// work). Dynamic casters (units) still collect live each frame.
namespace
{
struct StaticCasterCache
{
    OLink<Object> obj; // nulls on delete; also catches address reuse
    int geomLOD = -1;
    Vector3 pos = VZero; // transform fingerprint — destruction rotates/moves
    Vector3 dir = VZero;
    std::vector<float> solidWorld; // xyz world
    struct AlphaChunk
    {
        Texture* tex;
        int first; // vertex index into alphaWorld (5 floats per vertex)
        int count;
    };
    std::vector<AlphaChunk> alphaChunks;
    std::vector<float> alphaWorld; // xyzuv world
    Vector3 center = VZero; // a sphere round all of the above
    float radius = 0;
    unsigned lastUsed = 0; // the pass that last drew it
};
std::unordered_map<Object*, StaticCasterCache> s_staticCasterCache;
// Bound the cache footprint: long camera travel accumulates stale entries. Over
// the cap, what no recent pass drew goes; what is in use stays, however much it
// is (dropping everything made a view of over 1024 statics rebuild them all every
// frame). The cap then moves up to twice what was left, so that a big view isn't
// searched every frame.
constexpr size_t kStaticCasterCacheCap = 1024;
constexpr unsigned kStaticCasterKeepPasses = 120;
size_t s_staticCasterCacheCap = kStaticCasterCacheCap;
unsigned s_casterPass = 0;

// Caster vertices with the runs of them that reach the same cascades
struct CasterStream
{
    std::vector<float> verts;
    std::vector<Engine::ShadowCasterRange> ranges;

    void Clear()
    {
        verts.clear();
        ranges.clear();
    }
    // the vertices added from `from` (a float index) on reach `cascades`
    void Mark(size_t from, int floatsPerVertex, unsigned cascades)
    {
        const int first = static_cast<int>(from) / floatsPerVertex;
        const int count = static_cast<int>(verts.size()) / floatsPerVertex - first;
        if (count <= 0)
        {
            return;
        }
        if (!ranges.empty() && ranges.back().cascades == cascades)
        {
            ranges.back().vertexCount += count;
            return;
        }
        ranges.push_back({first, count, cascades});
    }
};

// (tests: GPDBG_NO_SHADOW_CULL: every caster into every cascade, as before)
bool ShadowCullOff()
{
    static const bool off = std::getenv("GPDBG_NO_SHADOW_CULL") != nullptr;
    return off;
}
} // namespace

// Shadow-map depth pass — extracted from Scene::DrawObjectsAndShadowsPass2 so
// Scene.cpp stays under the file-size limit.  Collects the visible casters
// (solid + alpha-cutout per texture, camera-relative) plus their proxies, builds
// the tiered omni+frustum cascades, and renders them.  Off by default.
void Scene::RenderShadowMapDepthPass(int nDraw, bool sunShadows, bool rainCover)
{
    namespace sm = Poseidon::shadow;
    extern bool gPerfDumpShadowsOnce;
    extern int gSmDepthCachedCasters;
    const auto depthT0 = std::chrono::steady_clock::now();
    int censusCasters = 0, censusRebuilds = 0, censusCached = 0, censusCulled = 0;
    [[maybe_unused]] int rainExtraCasters = 0;
    static std::unordered_set<Object*> s_castThisFrame; // (what the rain's cover still needs)
    // Solid casters (opaque) → xyz; alpha-cutout casters (foliage) → xyz+uv
    // grouped per texture so the depth pass can alpha-discard on the caster
    // texture and cast a leaf silhouette instead of a solid quad blob.
    static CasterStream s_solid;                                          // solid: 3 floats/vert
    std::vector<float>& smVerts = s_solid.verts;
    static std::vector<float> smAlphaVerts;                               // alpha: 5 floats/vert (xyz+uv)
    static std::vector<Engine::ShadowCasterBatch> smAlphaBatches;         // per-texture ranges
    static std::vector<Engine::ShadowCasterRange> smAlphaRanges;          // the same, by the cascades reached
    static std::unordered_map<Texture*, CasterStream> s_alphaByTex;       // scratch, reused
    constexpr unsigned kAllCascades = ~0u;
    s_solid.Clear();
    smAlphaRanges.clear();
    smAlphaVerts.clear();
    smAlphaBatches.clear();
    g_lastShadowProxyVerts = 0;
    for (auto& kv : s_alphaByTex)
    {
        kv.second.Clear();
    }
    s_casterPass++;
    if (s_staticCasterCache.size() > s_staticCasterCacheCap)
    {
        for (auto it = s_staticCasterCache.begin(); it != s_staticCasterCache.end();)
        {
            it = s_casterPass - it->second.lastUsed > kStaticCasterKeepPasses ? s_staticCasterCache.erase(it)
                                                                              : std::next(it);
        }
        s_staticCasterCacheCap = std::max(kStaticCasterCacheCap, s_staticCasterCache.size() * 2);
    }
    const int kSkipMask = NoShadow | ShadowDisabled | IsHidden | IsHiddenProxy;
    const int kAlphaMask = IsAlpha | IsTransparent;
    const Vector3 camPos = GetCamera()->Position(); // camera-relative render (PrepareMeshTLImpl)
    // Only collect casters within the shadow-map far distance (= distanceCoef *
    // SHADOW visibility distance); nothing beyond it samples them, so distanceCoef
    // doubles as the caster-collection budget. Pair the reach with
    // ENGINE_CONFIG.shadowsZ — the Game-menu Shadows slider, already clamped to the
    // object distance (no casters live past where objects draw).
    const Engine::ShadowMapTuning smCap = GEngine->GetShadowMapTuning();
    const float smCamNear = GetCamera()->ClipNear();
    const float smShadowsZ =
        smCap.maxRange > 0 ? floatMin(ENGINE_CONFIG.shadowsZ, smCap.maxRange) : ENGINE_CONFIG.shadowsZ;
    const float smShadowFar = smCamNear + smCap.distanceCoef * (smShadowsZ - smCamNear);
    const float smCasterMaxDist2 = Square(smShadowFar);

    // Cascaded shadow maps fit in camera-relative space, snapped to a world grid
    // (ShadowMath::BuildShadowCascadesTiered, proven by [ShadowMath] unit tests), so
    // the shadow stays world-anchored (no crawl/jump) while the casters stay
    // camera-relative. Built before the casters are gathered: each is then drawn
    // only into the tiers it reaches.
    const Engine::ShadowMapTuning& tune = smCap;
    const int smRes = tune.resolution;
    const Camera* cam = GetCamera();
    Vector3Val cF = cam->Direction();
    Vector3Val cR = cam->DirectionAside();
    Vector3Val cU = cam->DirectionUp();
    Vector3Val sd = _mainLight->ShadowDirection();

    sm::CascadeBuildParams bp;
    bp.camPos = {camPos.X(), camPos.Y(), camPos.Z()};
    bp.forward = {cF.X(), cF.Y(), cF.Z()};
    bp.right = {cR.X(), cR.Y(), cR.Z()};
    bp.up = {cU.X(), cU.Y(), cU.Z()};
    bp.tanHalfX = cam->Left(); // tan(hfov/2)
    bp.tanHalfY = cam->Top();  // tan(vfov/2)
    bp.nearD = cam->ClipNear();
    // Pair the cascade reach with the shadow visibility distance (Game-menu Shadows
    // slider, clamped to the object distance), not the camera far-clip: the frustum
    // tiers cover exactly as far as shadows are meant to render.
    bp.farD = tune.maxRange > 0 ? floatMin(ENGINE_CONFIG.shadowsZ, tune.maxRange) : ENGINE_CONFIG.shadowsZ;
    bp.sunDir = {sd.X(), sd.Y(), sd.Z()};
    bp.count = tune.cascadeCount;
    bp.distanceCoef = tune.distanceCoef;
    bp.splitCoef = tune.splitCoef;
    bp.resolution = smRes;
    bp.zPad = 50.0f;
    bp.omniCount = tune.omniCount;
    bp.omniCoef[0] = tune.omniCoef0;
    bp.omniCoef[1] = tune.omniCoef1;
    const sm::CascadeSet cs = sm::BuildShadowCascadesTiered(bp);

    // Walk one shape's faces in WORLD space, dispatching triangles to the emit
    // callbacks. Used for live (camera-relative stream) and cache (world-space
    // store) collection so both share the classification + triangulation.
    auto walkShape = [&](Shape* s, const FrameBase& frame, auto&& emitSolid, auto&& emitAlpha)
    {
        for (Offset o = s->BeginFaces(); o < s->EndFaces(); s->NextFace(o))
        {
            const Poly& f = s->Face(o);
            sm::CasterMode mode = sm::ClassifyShadowCaster(f.Special(), kSkipMask, kAlphaMask);
            if (mode == sm::CasterMode::Skip)
            {
                continue;
            }
            Texture* tex = f.GetTexture();
            if (mode == sm::CasterMode::AlphaTest && !tex)
            {
                mode = sm::CasterMode::Solid; // no texture to test — cast solid
            }
            int fn = f.N();
            for (int k = 1; k + 1 < fn; k++)
            {
                int i0 = f.GetVertex(0), ia = f.GetVertex(k), ib = f.GetVertex(k + 1);
                Vector3 w0 = frame.PositionModelToWorld(s->Pos(i0));
                Vector3 wa = frame.PositionModelToWorld(s->Pos(ia));
                Vector3 wb = frame.PositionModelToWorld(s->Pos(ib));
                if (mode == sm::CasterMode::Solid)
                {
                    emitSolid(w0, wa, wb);
                }
                else
                {
                    emitAlpha(tex, s, w0, i0, wa, ia, wb, ib);
                }
            }
        }
    };

    // Live (uncached) collection — camera-relative into the stream buffers.
    auto liveSolid = [&](const Vector3& w0, const Vector3& wa, const Vector3& wb)
    {
        auto push = [&](const Vector3& w)
        {
            smVerts.push_back(w.X() - camPos.X());
            smVerts.push_back(w.Y() - camPos.Y());
            smVerts.push_back(w.Z() - camPos.Z());
        };
        const size_t from = smVerts.size();
        push(w0);
        push(wa);
        push(wb);
        s_solid.Mark(from, 3, kAllCascades);
    };
    auto liveAlpha =
        [&](Texture* tex, Shape* s, const Vector3& w0, int i0, const Vector3& wa, int ia, const Vector3& wb, int ib)
    {
        CasterStream& stream = s_alphaByTex[tex];
        std::vector<float>& buf = stream.verts;
        const size_t from = buf.size();
        auto push = [&](const Vector3& w, int vi)
        {
            buf.push_back(w.X() - camPos.X());
            buf.push_back(w.Y() - camPos.Y());
            buf.push_back(w.Z() - camPos.Z());
            buf.push_back(tex->UToLogical(s->U(vi)));
            buf.push_back(tex->VToLogical(s->V(vi)));
        };
        push(w0, i0);
        push(wa, ia);
        push(wb, ib);
        stream.Mark(from, 5, kAllCascades);
    };
    auto collectShape = [&](Shape* s, const FrameBase& frame) { walkShape(s, frame, liveSolid, liveAlpha); };

    // Cached static collection: build the entry's world-space buffers once,
    // emit per frame with a bulk camera-relative subtract.
    auto buildStaticEntry = [&](StaticCasterCache& e, Object* obj, int geomLOD, Shape* s)
    {
        e.obj = obj;
        e.geomLOD = geomLOD;
        e.pos = obj->Position();
        e.dir = obj->Direction();
        e.solidWorld.clear();
        e.alphaChunks.clear();
        e.alphaWorld.clear();
        auto cacheSolid = [&](const Vector3& w0, const Vector3& wa, const Vector3& wb)
        {
            auto push = [&](const Vector3& w)
            {
                e.solidWorld.push_back(w.X());
                e.solidWorld.push_back(w.Y());
                e.solidWorld.push_back(w.Z());
            };
            push(w0);
            push(wa);
            push(wb);
        };
        auto cacheAlpha = [&](Texture* tex, Shape* sh, const Vector3& w0, int i0, const Vector3& wa, int ia,
                              const Vector3& wb, int ib)
        {
            if (e.alphaChunks.empty() || e.alphaChunks.back().tex != tex)
            {
                e.alphaChunks.push_back({tex, static_cast<int>(e.alphaWorld.size() / 5), 0});
            }
            auto push = [&](const Vector3& w, int vi)
            {
                e.alphaWorld.push_back(w.X());
                e.alphaWorld.push_back(w.Y());
                e.alphaWorld.push_back(w.Z());
                e.alphaWorld.push_back(tex->UToLogical(sh->U(vi)));
                e.alphaWorld.push_back(tex->VToLogical(sh->V(vi)));
            };
            push(w0, i0);
            push(wa, ia);
            push(wb, ib);
            e.alphaChunks.back().count += 3;
        };
        // (a forest block bent to its own ground: its shape is as made, or as the
        // last one to ask left it)
        const ForestPlain* forest = dyn_cast<ForestPlain>(obj);
        const bool folded = forest && forest->Folded();
        if (folded)
        {
            obj->Animate(geomLOD);
        }
        walkShape(s, *obj, cacheSolid, cacheAlpha);
        if (folded)
        {
            s->RestoreOriginalPos();
            s->RestoreMinMax();
        }
        // the sphere from the vertices themselves (a forest block's matrix is
        // skewed, so its model's own radius wouldn't do)
        Vector3 lo(1e10f, 1e10f, 1e10f), hi(-1e10f, -1e10f, -1e10f);
        auto grow = [&](const std::vector<float>& v, size_t stride)
        {
            for (size_t i = 0; i + 3 <= v.size(); i += stride)
            {
                for (int k = 0; k < 3; k++)
                {
                    lo[k] = std::min(lo[k], v[i + k]);
                    hi[k] = std::max(hi[k], v[i + k]);
                }
            }
        };
        grow(e.solidWorld, 3);
        grow(e.alphaWorld, 5);
        const bool any = lo.X() <= hi.X();
        e.center = any ? (lo + hi) * 0.5f : obj->Position();
        e.radius = any ? lo.Distance(hi) * 0.5f : 0.0f;
    };
    const float camX = camPos.X(), camY = camPos.Y(), camZ = camPos.Z();
    // The rain's cover map has casters of its own: only what stands still (a
    // soldier or a vehicle passing over wet ground doesn't dry it)
    static std::vector<float> s_rainVerts, s_rainAlphaVerts;
    static std::vector<Engine::ShadowCasterBatch> s_rainBatches;
    static std::unordered_map<Texture*, std::vector<float>> s_rainAlphaByTex;
    // (and soldiers and vehicles on their own: they keep the falling drops off,
    // out of a cab and from under a truck, but don't dry the ground)
    // (what stands still only when the engine wants it redrawn: it keeps its map)
    const bool rainStatic = rainCover && GEngine->WantRainCoverStatic();
    static std::vector<float> s_rainMovingVerts;
    s_rainMovingVerts.clear();
    s_rainVerts.clear();
    s_rainAlphaVerts.clear();
    s_rainBatches.clear();
    for (auto& kv : s_rainAlphaByTex)
    {
        kv.second.clear();
    }
    // world to camera-relative, `count` vertices of `stride` floats (xyz first)
    auto appendRelative = [&](const float* src, size_t count, size_t stride, std::vector<float>& out)
    {
        const size_t base = out.size();
        out.resize(base + count * stride);
        float* dst = out.data() + base;
        for (size_t i = 0; i < count; i++, src += stride, dst += stride)
        {
            dst[0] = src[0] - camX;
            dst[1] = src[1] - camY;
            dst[2] = src[2] - camZ;
            for (size_t k = 3; k < stride; k++)
            {
                dst[k] = src[k];
            }
        }
    };
    auto emitCachedEntryTo = [&](const StaticCasterCache& e, std::vector<float>& solidOut,
                                 std::unordered_map<Texture*, std::vector<float>>& alphaOut)
    {
        appendRelative(e.solidWorld.data(), e.solidWorld.size() / 3, 3, solidOut);
        for (const StaticCasterCache::AlphaChunk& chunk : e.alphaChunks)
        {
            appendRelative(e.alphaWorld.data() + static_cast<size_t>(chunk.first) * 5,
                           static_cast<size_t>(chunk.count), 5, alphaOut[chunk.tex]);
        }
    };

    auto emitCachedEntry = [&](const StaticCasterCache& e)
    {
        unsigned reached = kAllCascades;
        if (!ShadowCullOff())
        {
            const Vector3 c = e.center - camPos;
            reached = sm::CascadeMaskForSphere(cs, {c.X(), c.Y(), c.Z()}, e.radius);
            if (reached == 0)
            {
                censusCulled++;
                return;
            }
        }
        const size_t from = smVerts.size();
        appendRelative(e.solidWorld.data(), e.solidWorld.size() / 3, 3, smVerts);
        s_solid.Mark(from, 3, reached);
        for (const StaticCasterCache::AlphaChunk& chunk : e.alphaChunks)
        {
            CasterStream& stream = s_alphaByTex[chunk.tex];
            const size_t alphaFrom = stream.verts.size();
            appendRelative(e.alphaWorld.data() + static_cast<size_t>(chunk.first) * 5,
                           static_cast<size_t>(chunk.count), 5, stream.verts);
            stream.Mark(alphaFrom, 5, reached);
        }
    };
    for (int i = 0; i < nDraw; i++)
    {
        SortObject* oi = _drawMergers[i];
        if (!oi->object || !oi->shape)
        {
            continue;
        }
        // Beyond the shadow range nothing samples this caster's depth.
        if (oi->distance2 > smCasterMaxDist2)
        {
            continue;
        }
        // Cast gate INDEPENDENT of the engine's shadow DISTANCE cull. The engine sets
        // shadowLOD = INVISIBLE beyond _shadowFogMaxRange (a near range tuned for the
        // projected path), which would leave the full-VD frustum tiers with no
        // casters. Shadow maps want every real caster the camera can see, so gate
        // only on "this never casts" (model NoShadow flag / CastShadow opt-out);
        // per-face NoShadow / alpha is still handled by ClassifyShadowCaster below.
        if ((oi->shape->Special() & NoShadow) || !oi->object->CastShadow())
        {
            continue;
        }
        // Visible objects cast from their DRAW LOD (silhouette matches the screen,
        // faithful at any distance); an object that is itself off-screen (drawLOD
        // invisible) but whose shadow falls into view — e.g. someone behind the
        // camera — casts from its shadow LOD so the omni tiers still pick it up.
        int geomLOD = (oi->drawLOD != LOD_INVISIBLE) ? oi->drawLOD : oi->shadowLOD;
        if (geomLOD == LOD_INVISIBLE)
        {
            continue;
        }
        // Caster LOD is re-selected at a biased distance: a depth-map texel covers
        // decimetres, so a caster needs far fewer vertices than its screen draw —
        // 250 battle soldiers at the 744-vert LOD dominated the collection (4 ms
        // CPU/frame). Never select finer than the draw LOD, and keep the screen
        // LOD untouched near the camera where the silhouette is texel-resolved.
        if (smCap.casterLodBias > 1.0f)
        {
            const float biased2 = oi->distance2 * Square(smCap.casterLodBias);
            int coarse = LevelFromDistance2(oi->shape, biased2, oi->object->Scale(), oi->object->Direction(),
                                            GetCamera()->Direction());
            if (coarse != LOD_INVISIBLE && coarse > geomLOD)
            {
                geomLOD = coarse;
            }
        }
        const FrameBase& fb = *oi->object;
        Shape* s = oi->shape->LevelOpaque(geomLOD);
        if (!s || s->NPos() <= 0)
        {
            continue;
        }
        censusCasters++;
        if (rainStatic)
        {
            s_castThisFrame.insert(oi->object);
        }
        if (oi->object->Static())
        {
            StaticCasterCache& e = s_staticCasterCache[oi->object];
            if (e.obj != oi->object || e.geomLOD != geomLOD || (e.pos - oi->object->Position()).SquareSize() != 0 ||
                (e.dir - oi->object->Direction()).SquareSize() != 0)
            {
                buildStaticEntry(e, oi->object, geomLOD, s);
                censusRebuilds++;
            }
            else
            {
                censusCached++;
            }
            e.lastUsed = s_casterPass;
            emitCachedEntry(e);
            if (rainStatic)
            {
                emitCachedEntryTo(e, s_rainVerts, s_rainAlphaByTex);
            }
        }
        else
        {
            const size_t before = smVerts.size();
            // a vehicle's moving parts as drawn (its turret and gun turned, a
            // helicopter's rotors spinning, the still blades or the blurred disc
            // shown as its rotor's speed has it): its shape holds the rest pose
            // between draws, so it is posed for its shadow too. (A soldier's
            // pose reaches his shadow without it.)
            Object* posed = oi->object;
            const bool pose = !dyn_cast<Man>(posed) && !GPDBG_SHADOW_UNPOSED();
            if (pose)
            {
                posed->Animate(geomLOD);
            }
            collectShape(s, fb);
            if (pose)
            {
                posed->Deanimate(geomLOD);
            }
            if (rainCover && oi->object->Position().DistanceXZ2(camPos) < Square(92.0f))
            {
                s_rainMovingVerts.insert(s_rainMovingVerts.end(), smVerts.begin() + static_cast<std::ptrdiff_t>(before),
                                         smVerts.end());
            }
        }

        // Proxies (the soldier's weapon, vehicle crew, ...) cast from their
        // substituted model — the parent holds only an IsHiddenProxy placeholder
        // (skipped above; that placeholder was the "proxy arrow"). Mirror the
        // projected path's proxy loop (Scene.cpp DrawExShadow): gate on
        // CastProxyShadow, compose the proxy world transform, cast its visible LOD.
        Object* obj = oi->object;
        const size_t solidBeforeProxy = smVerts.size();
        const int proxyCount = obj->GetProxyCount(geomLOD);
        for (int pi = 0; pi < proxyCount; pi++)
        {
            if (!obj->CastProxyShadow(geomLOD, pi))
            {
                continue;
            }
            Matrix4 ptrans = obj->Transform(), pinv = obj->GetInvTransform();
            LODShapeWithShadow* pshape = nullptr;
            Object* proxy = obj->GetProxy(pshape, geomLOD, ptrans, pinv, *obj, pi);
            if (!proxy || !pshape)
            {
                continue;
            }
            const float pdist2 = ptrans.Position().Distance2(camPos);
            int plevel =
                LevelFromDistance2(pshape, pdist2, ptrans.Scale(), ptrans.Direction(), GetCamera()->Direction());
            if (plevel == LOD_INVISIBLE)
            {
                continue;
            }
            Shape* ps = pshape->LevelOpaque(plevel);
            if (!ps || ps->NPos() <= 0)
            {
                continue;
            }
            FrameWithInverse pframe(ptrans, pinv);
            collectShape(ps, pframe);
        }
        g_lastShadowProxyVerts += static_cast<int>((smVerts.size() - solidBeforeProxy) / 3);
    }
    // The rain's cover map also wants what is round and above the camera that the
    // view didn't draw (a camera inside a house leaves its roof out of the list;
    // a roof behind the camera still keeps the rain off what's in view), and what
    // casts no sun shadow by choice still keeps the rain off. Static map objects
    // within the map's reach; cast solid or cut-out as for the sun.
    if (rainStatic && GLandscape)
    {
        constexpr float kCoverReach = 92.0f; // (the 128 m map's corners)
        int xMin, xMax, zMin, zMax;
        ObjRadiusRectangle(xMin, xMax, zMin, zMax, camPos, camPos, kCoverReach);
        for (int x = xMin; x <= xMax; x++)
        {
            for (int z = zMin; z <= zMax; z++)
            {
                const ObjectList& list = GLandscape->GetObjects(z, x);
                for (int i = 0; i < list.Size(); i++)
                {
                    Object* obj = list[i];
                    if (!obj || !obj->Static() || s_castThisFrame.count(obj))
                    {
                        continue;
                    }
                    LODShapeWithShadow* shp = obj->GetShape();
                    if (!shp || shp->NLevels() <= 0)
                    {
                        continue;
                    }
                    // (not what lies on the ground itself, roads and the like: a road
                    // in the cover kept the rain off its own surface, in texel-sized
                    // dry squares where the depths fought)
                    if (shp->Special() & (OnSurface | IsOnSurface))
                    {
                        continue;
                    }
                    const float d2 = obj->Position().DistanceXZ2(camPos);
                    if (d2 > Square(kCoverReach + shp->BoundingSphere()))
                    {
                        continue;
                    }
                    int lod = LevelFromDistance2(shp, d2 * Square(std::max(smCap.casterLodBias, 1.0f)), obj->Scale(),
                                                 obj->Direction(), GetCamera()->Direction());
                    if (lod == LOD_INVISIBLE)
                    {
                        continue;
                    }
                    Shape* cs = shp->LevelOpaque(lod);
                    if (!cs || cs->NPos() <= 0 || (cs->Special() & (OnSurface | IsOnSurface)))
                    {
                        continue;
                    }
                    StaticCasterCache& e = s_staticCasterCache[obj];
                    if (e.obj != obj || e.geomLOD != lod || (e.pos - obj->Position()).SquareSize() != 0 ||
                        (e.dir - obj->Direction()).SquareSize() != 0)
                    {
                        buildStaticEntry(e, obj, lod, cs);
                    }
                    e.lastUsed = s_casterPass;
                    emitCachedEntryTo(e, s_rainVerts, s_rainAlphaByTex);
                    rainExtraCasters++;
                }
            }
        }
    }
    s_castThisFrame.clear();
    gSmDepthCachedCasters = censusCached;
    // Flatten the per-texture alpha buckets into one buffer + batch ranges.
    for (auto& kv : s_alphaByTex)
    {
        const std::vector<float>& v = kv.second.verts;
        if (v.empty())
        {
            continue;
        }
        Engine::ShadowCasterBatch batch;
        batch.texture = kv.first;
        batch.firstVertex = static_cast<int>(smAlphaVerts.size() / 5);
        batch.vertexCount = static_cast<int>(v.size() / 5);
        smAlphaVerts.insert(smAlphaVerts.end(), v.begin(), v.end());
        for (const Engine::ShadowCasterRange& r : kv.second.ranges)
        {
            smAlphaRanges.push_back({batch.firstVertex + r.firstVertex, r.vertexCount, r.cascades});
        }
        smAlphaBatches.push_back(batch);
    }
    if (gPerfDumpShadowsOnce)
    {
        const double collectMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - depthT0).count();
        LOG_INFO(Graphics,
                 "PERF smdepth: {} casters ({} cached, {} rebuilt, {} outside every cascade), {} solid + {} alpha verts "
                 "collected in {:.2f} ms CPU",
                 censusCasters, censusCached, censusRebuilds, censusCulled, (int)(smVerts.size() / 3),
                 (int)(smAlphaVerts.size() / 5),
                 collectMs);
        gPerfDumpShadowsOnce = false;
    }

    float vps[4 * 16];
    for (int c = 0; c < cs.count; c++)
    {
        memcpy(vps + c * 16, cs.camRelVP[c].m.data(), sizeof(float) * 16);
    }
    const float camFwd[3] = {cF.X(), cF.Y(), cF.Z()};
    Engine::ShadowCasterSet casterSet;
    casterSet.solidXYZ = smVerts.data();
    casterSet.solidVertexCount = static_cast<int>(smVerts.size() / 3);
    casterSet.alphaXYZUV = smAlphaVerts.data();
    casterSet.alphaVertexCount = static_cast<int>(smAlphaVerts.size() / 5);
    casterSet.alphaBatches = smAlphaBatches.data();
    casterSet.alphaBatchCount = static_cast<int>(smAlphaBatches.size());
    casterSet.solidRanges = s_solid.ranges.data();
    casterSet.solidRangeCount = static_cast<int>(s_solid.ranges.size());
    casterSet.alphaRanges = smAlphaRanges.data();
    casterSet.alphaRangeCount = static_cast<int>(smAlphaRanges.size());
    if (sunShadows)
    {
        GEngine->RenderShadowDepthScene(vps, cs.splitViewDist, camFwd, cs.count, cs.omniCount, smRes, casterSet);
    }
    // the same casters from the sky: what the rain can't reach (dry under roofs)
    if (rainCover)
    {
        // (cut-outs lying on the ground, a road's or a verge's, keep no rain off
        // anything: left out, or they dried their own surface in texel squares)
        static const bool logCover = std::getenv("GPDBG_RAINCOVER_REDRAWS") != nullptr;
        for (auto& kv : s_rainAlphaByTex)
        {
            if (kv.second.empty())
            {
                continue;
            }
            Engine::ShadowCasterBatch batch;
            batch.texture = kv.first;
            batch.firstVertex = static_cast<int>(s_rainAlphaVerts.size() / 5);
            int dropped = 0;
            const std::vector<float>& v = kv.second;
            for (size_t t = 0; t + 15 <= v.size(); t += 15)
            {
                bool low = GLandscape != nullptr;
                for (int k = 0; k < 3 && low; k++)
                {
                    const float* q = v.data() + t + k * 5;
                    const float wx = q[0] + camX, wy = q[1] + camY, wz = q[2] + camZ;
                    low = wy - GLandscape->SurfaceY(wx, wz) < 0.5f;
                }
                if (low)
                {
                    dropped++;
                    continue;
                }
                s_rainAlphaVerts.insert(s_rainAlphaVerts.end(), v.begin() + static_cast<std::ptrdiff_t>(t),
                                        v.begin() + static_cast<std::ptrdiff_t>(t + 15));
            }
            batch.vertexCount = static_cast<int>(s_rainAlphaVerts.size() / 5) - batch.firstVertex;
            if (rainStatic && logCover)
            {
                const char* tn = kv.first ? static_cast<const char*>(kv.first->GetName()) : "";
                LOG_INFO(Graphics, "RainCover: cut-out '{}' {} triangles, {} on the ground left out", tn ? tn : "",
                         v.size() / 15, dropped);
            }
            if (batch.vertexCount >= 3)
            {
                s_rainBatches.push_back(batch);
            }
        }
        Engine::ShadowCasterSet rainSet;
        rainSet.solidXYZ = s_rainVerts.data();
        rainSet.solidVertexCount = static_cast<int>(s_rainVerts.size() / 3);
        rainSet.alphaXYZUV = s_rainAlphaVerts.data();
        rainSet.alphaVertexCount = static_cast<int>(s_rainAlphaVerts.size() / 5);
        rainSet.alphaBatches = s_rainBatches.data();
        rainSet.alphaBatchCount = static_cast<int>(s_rainBatches.size());
        Engine::ShadowCasterSet movingSet;
        movingSet.solidXYZ = s_rainMovingVerts.data();
        movingSet.solidVertexCount = static_cast<int>(s_rainMovingVerts.size() / 3);
        GEngine->RenderRainCover(rainSet, movingSet);
    }
}

} // namespace Poseidon
