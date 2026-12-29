
#include <Poseidon/Graphics/Rendering/Shape/ClothMesh.hpp>
#include <Poseidon/Graphics/Rendering/Effects/AirMoves.hpp>
#include <Poseidon/Core/Application.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Dev/Diag/ScopedTimer.hpp>
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/Scene/Scene.hpp>
#include <Poseidon/IO/Streams/QBStream.hpp>
#include <Poseidon/IO/ParamFile/ParamFile.hpp>
#include <Poseidon/Graphics/Textures/TextureBank.hpp>
#include <Poseidon/World/Model/ModelCache.hpp>
#include <Poseidon/World/Model/ShapeAdapter.hpp>
#include <Poseidon/Input/InputSubsystem.hpp>
#include <Poseidon/World/Simulation/Animation/Animation.hpp>
#include <Poseidon/Graphics/Core/TLVertex.hpp>

#include <Poseidon/Graphics/Rendering/Primitives/Edges.hpp>
#include <Poseidon/Graphics/Rendering/Draw/SpecLods.hpp>

#include <Poseidon/Foundation/Algorithms/Qsort.hpp>
#include <Poseidon/Foundation/Common/Filenames.hpp>

#include <Poseidon/Core/Data3D.h>

#include <Poseidon/World/MapTypes.hpp>
#include <Poseidon/World/Season.hpp>
#include <Poseidon/World/World.hpp>
#include <Poseidon/World/Entities/Infantry/SoldierOld.hpp>
#include <Poseidon/World/Terrain/Landscape.hpp>
#include <Poseidon/AI/EntityAI.hpp>
#include <Poseidon/AI/EntityAIType.hpp>
#include <stdio.h>
#include <cmath>
#include <memory>
#include <string>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Containers/StaticArray.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/V3Quads.hpp>
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>
#include <Poseidon/Foundation/Types/RemoveLinks.hpp>
#include <Poseidon/Foundation/platform.hpp>
#include <unordered_map>
#include <cctype>
#include <cstdlib>
#include <Poseidon/Dev/Diag/StutterLog.hpp>
namespace
{
// Snow settling on a man or vehicle standing still (20 s and more) while it
// snows: ten minutes of heavy snow, deep (as on the ground); kept when it moves
// on. By object, its place and time last seen; started afresh each mission.
float SnowSettledOn(const Poseidon::Object* obj, const Poseidon::SeasonState& season)
{
    struct Settle
    {
        float x = 0, z = 0, y = 0, still = 0, last = 0, amount = 0;
    };
    static std::unordered_map<const Poseidon::Object*, Settle> settle;
    static float mission = -2;
    if (season.missionStart != mission)
    {
        settle.clear();
        mission = season.missionStart;
    }
    const float now = Glob.time.toFloat();
    const Vector3 pos = obj->Position();
    auto [it, fresh] = settle.try_emplace(obj);
    Settle& st = it->second;
    if (fresh)
    {
        st.x = pos.X(), st.y = pos.Y(), st.z = pos.Z(), st.still = now, st.last = now;
        return 0;
    }
    const float dt = std::clamp(now - st.last, 0.0f, 1.0f);
    st.last = now;
    if (Square(pos.X() - st.x) + Square(pos.Z() - st.z) + Square(pos.Y() - st.y) > 0.09f)
    {
        st.x = pos.X(), st.y = pos.Y(), st.z = pos.Z(), st.still = now;
    }
    else if (season.snowing > 0.02f && now - st.still > 20.0f)
    {
        st.amount = std::min(1.0f - season.snowStart, st.amount + dt * season.snowing / 600.0f);
    }
    return std::max(0.0f, st.amount);
}

// a man's dirt from lying and kneeling (Engine::SetDrawSeason2): on his knees
// and elbows (and less his hips and belly) lying, his right knee kneeling,
// snow on snow, mud on wet ground (in the spring's thaw, in the rain); it falls
// off as he stands and faster as he runs, the mud more slowly (the owner 12-01).
// {snow lying, snow kneeling, mud lying, mud kneeling}
void StanceDirtOn(const Poseidon::Man* man, const Poseidon::SeasonState& season, float out[4])
{
    using namespace Poseidon;
    struct Dirt
    {
        float d[4] = {0, 0, 0, 0};
        float last = 0;
    };
    static std::unordered_map<const Object*, Dirt> dirt;
    static float mission = -2;
    if (season.missionStart != mission)
    {
        dirt.clear();
        mission = season.missionStart;
    }
    static const float forced = std::getenv("GHOSTPOINT_STANCE_DIRT") ? float(std::atof(std::getenv("GHOSTPOINT_STANCE_DIRT"))) : -1.0f;
    const float now = Glob.time.toFloat();
    auto [it, fresh] = dirt.try_emplace(man);
    Dirt& st = it->second;
    const float dt = fresh ? 0.0f : std::clamp(now - st.last, 0.0f, 1.0f);
    st.last = now;
    if (!man->IsDammageDestroyed())
    {
        const int pos = man->StanceUpDegree();
        const bool lying = pos >= ManPosBinocLying && pos <= ManPosHandGunLying;
        const bool kneeling = pos == ManPosCrouch || pos == ManPosHandGunCrouch;
        // what the ground is: snow (some mud through it as it melts), or wet earth
        const float rain = GLandscape ? std::clamp(GLandscape->GetRainDensity() * 2.5f, 0.0f, 1.0f) : 0.0f;
        float snowGain = 0, mudGain = 0;
        if (season.snow > 0.12f)
        {
            snowGain = 1 - 0.6f * season.melt;
            mudGain = 0.6f * season.melt;
        }
        else
        {
            mudGain = std::max({rain, season.meltWet, season.persistPuddles * 0.5f});
        }
        const float speed = man->ObjectSpeed().Size();
        const float fall = speed > 0.6f ? std::min(speed / 3.0f, 2.0f) / 45.0f : 1.0f / 240.0f; // (a few minutes standing; ~20 s running)
        auto step = [&](float& snow, float& mud, bool on, float fill)
        {
            if (on)
            {
                snow = std::min(1.0f, snow + dt * snowGain / fill);
                mud = std::min(1.0f, mud + dt * mudGain / fill);
            }
            else
            {
                snow = std::max(0.0f, snow - dt * fall);
                mud = std::max(0.0f, mud - dt * fall * 0.25f); // (mud stays longer)
            }
        };
        step(st.d[0], st.d[2], lying, 4.0f);
        step(st.d[1], st.d[3], kneeling, 5.0f);
    }
    static const bool dbg = std::getenv("GPDBG_STANCE_DIRT") != nullptr;
    static float lastLog = -100;
    if (dbg && now - lastLog > 2 && man == GWorld->CameraOn())
    {
        lastLog = now;
        LOG_INFO(Graphics, "GPDBG stance dirt pos {} snow {:.2f}/{:.2f} mud {:.2f}/{:.2f}", man->StanceUpDegree(), st.d[0],
                 st.d[1], st.d[2], st.d[3]);
    }
    for (int i = 0; i < 4; i++)
        out[i] = forced >= 0 ? (i < 2 ? (season.snow > 0.12f ? forced : 0.0f) : (season.snow > 0.12f ? 0.0f : forced)) : st.d[i];
}

// a vehicle's dirt for the mission (Engine::SetDrawSeason2): a military one's
// running gear and lower hull muddied in wet weather and the spring's thaw
// (a civilian car keeps to the roads: clean), its wheels' and tracks' snow
// turning to slush as the spring goes on; set as the mission starts, not
// changing after (the owner 12-01). {mud, slush, 0, 0}
void VehicleDirtOn(const Poseidon::Object* obj, const Poseidon::SeasonState& season, float out[4])
{
    using namespace Poseidon;
    static std::unordered_map<const Object*, float> mudOf;
    static float mission = -2;
    if (season.missionStart != mission)
    {
        mudOf.clear();
        mission = season.missionStart;
    }
    const EntityAI* ai = dyn_cast<const EntityAI>(obj);
    const bool civilian = ai && ai->GetType() && ai->GetType()->GetTypicalSide() == TCivilian;
    float& mud = mudOf.try_emplace(obj, 0.0f).first->second;
    // (the weather reaches its rain over the mission's first moments: what it
    // comes to by two minutes in, then kept)
    if (!civilian && Glob.time.toFloat() - season.missionStart < 120.0f)
    {
        const float rain = GLandscape ? std::clamp(GLandscape->GetRainDensity() * 2.0f, 0.0f, 1.0f) : 0.0f;
        mud = std::max(mud, std::max({rain, season.meltWet, season.persistPuddles * 0.7f,
                                      season.snow > 0.05f ? season.melt * 0.8f : 0.0f}));
    }
    static const float forced = std::getenv("GHOSTPOINT_VEHICLE_MUD") ? float(std::atof(std::getenv("GHOSTPOINT_VEHICLE_MUD"))) : -1.0f;
    out[0] = civilian ? 0.0f : forced >= 0 ? forced : mud;
    out[1] = 0; // (the slush and mud late in the winter: the season's, skySeason3)
    out[2] = out[3] = 0;
}

// a tree's or bush's kind for the season (Engine::SetDrawSeason), from its
// model's name (Czech names first: the stock models are named in Czech), cached
int SeasonKindOf(const Poseidon::LODShape* lod)
{
    using namespace Poseidon;
    // (by the model's address and name: a model freed with the last mission
    // or the menu's scene leaves its address to another)
    static std::unordered_map<const LODShape*, std::pair<std::string, int>> cache;
    const char* lodName = lod->Name() ? lod->Name() : "";
    if (auto it = cache.find(lod); it != cache.end() && it->second.first == lodName)
    {
        return it->second.second;
    }
    const MapType type = lod->GetMapType();
    const bool tree = type == MapTree || type == MapSmallTree || type == MapForestBorder || type == MapForestTriangle ||
                      type == MapForestSquare;
    int kind = 0;
    std::string name = lod->Name() ? lod->Name() : "";
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    auto has = [&](std::initializer_list<const char*> words)
    {
        for (const char* w : words)
        {
            if (name.find(w) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    };
    const bool vegName = has({"str_", "strom", "tree", "krovi", "bush", "les_", "forest", "jehl"});
    if (tree || type == MapBush || vegName)
    {
        // (conifers, and the evergreen box: green all winter)
        if (has({"smrk", "smrc", "jedl", "borov", "jehl", "pine", "spruce", "fir_", "conif", "kosodrev", "buxus"}))
        {
            kind = 1;
        }
        else if (has({"briz", "birch", "topol", "poplar", "lip", "linden", "vrb", "willow", "jasan", "ash_", "habr",
                      "modrin", "larch", "akat"}))
        {
            kind = 2;
        }
        else if (has({"dub", "oak", "olse", "alder"}))
        {
            kind = 3;
        }
        // (the flowering cherry: pink in its picture, green but for its
        // blossom in the spring; the owner 12-02)
        else if (has({"sakura"}))
        {
            kind = 7;
        }
        else if (has({"buk", "beech", "javor", "maple", "kastan", "chestnut", "tresn", "cherry", "jablon", "apple",
                      "hrus", "pear", "ovoc", "fruit"}))
        {
            kind = 4;
        }
        else if (type == MapBush || has({"ker_", "bush", "krovi", "hedge"}))
        {
            kind = 6;
        }
        else if (tree || vegName)
        {
            kind = 5;
        }
    }
    // (a tall, narrow crown (a poplar, or a fir the names above miss): it holds
    // its snow in the winter instead of going bare, the owner 12-10)
    if (kind == 2 || kind == 5)
    {
        const Vector3 lo = lod->Min(), hi = lod->Max();
        const float h = hi.Y() - lo.Y(), w = std::max(hi.X() - lo.X(), hi.Z() - lo.Z());
        if (has({"topol", "poplar"}) || (h > 7.0f && w > 0.1f && h > 2.0f * w))
        {
            kind = 8;
        }
    }
    cache[lod] = {lodName, kind};
    static const bool log = std::getenv("GPDBG_SEASON") != nullptr;
    if (log && (kind > 0 || tree || type == MapBush))
    {
        std::string textures;
        if (lod->NLevels() > 0 && lod->Level(0))
        {
            const Shape* s0 = lod->Level(0);
            for (int i = 0; i < s0->NSections() && i < 6; i++)
            {
                const Texture* t = s0->GetSection(i).properties.GetTexture();
                textures += t ? static_cast<const char*>(t->GetName()) : "-";
                textures += " ";
            }
        }
        LOG_INFO(Graphics, "Season: model {} map type {} kind {} textures {}", name, static_cast<int>(type), kind, textures);
    }
    return kind;
}
} // namespace

// a tree's or bush's own number (Engine::SetDrawSeason), by where it stands (0: no plant)
float SeasonOwnOf(const Poseidon::Object* obj)
{
    if (!obj->GetShape() || SeasonKindOf(obj->GetShape()) == 0)
    {
        return 0;
    }
    const Vector3 pos = obj->Position();
    const float h = std::sin(pos.X() * 12.9898f + pos.Z() * 78.233f) * 43758.5453f;
    return h - std::floor(h);
}

extern bool DisableTextures;

namespace Poseidon
{

#ifdef _MSC_VER
#pragma warning(disable : 4355)
#endif

inline bool IsSpec(float resolution, float spec)
{
    return fabs(resolution - spec) < spec * 1e-3;
}

bool EnableHWTLState = true;

bool Shape::HasBlendSections() const
{
    if (_hasBlendSections < 0)
    {
        _hasBlendSections = 0;
        for (int i = 0; i < NSections(); i++)
        {
            auto* tex = GetSection(i).properties.GetTexture();
            if (tex && tex->GetAlphaClass() == Poseidon::AlphaStats::Blend)
            {
                _hasBlendSections = 1;
                break;
            }
        }
    }
    return _hasBlendSections != 0;
}

SectionClassFilter GSectionFilter = SectionClassFilter::All;

// A section's warmth to a thermal sight against its object's, by its texture:
// a track's links (pas, track) cooler than the hull and the road wheels, the
// road wheels (kola, kolo, wheel) a little warmer (their bearings, the tyres)
static float SectionHeatOf(const Texture* texture)
{
    static std::unordered_map<const Texture*, float> known;
    if (!texture)
    {
        return 1;
    }
    if (const auto it = known.find(texture); it != known.end())
    {
        return it->second;
    }
    std::string name = static_cast<const char*>(texture->Name());
    for (char& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    const std::string file = name.substr(name.find_last_of("\\/") == std::string::npos ? 0 : name.find_last_of("\\/") + 1);
    float f = 1;
    if (file.find("pas") != std::string::npos || file.find("track") != std::string::npos)
    {
        f = 0.6f;
    }
    else if (file.find("kol") != std::string::npos || file.find("wheel") != std::string::npos)
    {
        f = 1.1f;
    }
    known[texture] = f;
    return f;
}

extern int GPDebugWaterSeg; // (LandscapeRender.cpp, tests)
void Shape::Draw(class IAnimator* matSource, const LightList& lights, ClipFlags clip, int spec,
                 const Matrix4& transform, const Matrix4& invTransform)
{
#ifndef ACCESS_ONLY
    // if engine has T&L interface, use it
    // cannot use T&L on some surface types (OnSurface?)

    Engine* engine = GEngine;

    bool tlAble = ((spec & OnSurface) == 0 || engine->GetTLOnSurface()) && (clip & ClipUser0) == 0;
    if (GPDebugWaterSeg)
    {
        // (tests: how a sea segment is drawn: which path, which pass, its sections' alpha class)
        for (int i = 0; i < NSections(); i++)
        {
            const ShapeSection& sec = GetSection(i);
            Texture* tex = sec.properties.GetTexture();
            LOG_INFO(Graphics, "GPDBG waterdraw tl {} buf {} filter {} sect {} tex {} alpha {} special {:x}",
                     engine->GetTL() && EnableHWTLState && tlAble, _buffer ? 1 : 0, static_cast<int>(GSectionFilter), i,
                     tex ? static_cast<const char*>(tex->GetName()) : "-", tex ? static_cast<int>(tex->GetAlphaClass()) : -1,
                     static_cast<unsigned>(sec.properties.Special()));
        }
    }

    if (engine->GetTL() && EnableHWTLState && tlAble && _buffer)
    {
        if (BeginFaces() < EndFaces() && NSections() > 0)
        {
            engine->SetDrawHeat(engine->ThermalScene() ? engine->HeatOf(matSource->ThermalHeat()) : 0.0f);
            {
                const Object* so = dynamic_cast<const Object*>(matSource);
                engine->SetDrawStatic(so && so->Static());
            }
            // trees, bushes and forests sway (their tops the most), the bigger the
            // slower; a little even in a calm, more with the wind
            {
                const Object* obj = dynamic_cast<const Object*>(matSource);
                const LODShape* lod = obj ? obj->GetShape() : nullptr;
                const MapType type = lod ? lod->GetMapType() : MapHide;
                const bool tree = type == MapTree || type == MapSmallTree || type == MapForestBorder ||
                                  type == MapForestTriangle || type == MapForestSquare;
                const float height = lod ? lod->Max().Y() - lod->Min().Y() : 0;
                if ((tree || type == MapBush) && height > 0.2f)
                {
                    const float wind = std::sqrt(Square(engine->_swayScene[0]) + Square(engine->_swayScene[1]));
                    const float lean = (tree ? 0.012f : 0.03f) * height * (1 + 0.35f * std::min(wind, 12.0f));
                    engine->SetDrawSway(lod->Min().Y(), 1 / height, std::min(lean, tree ? 1.2f : 0.35f),
                                        std::clamp(1.6f / std::sqrt(height), 0.25f, 1.6f));
                }
                else
                {
                    engine->SetDrawSway(0, 0, 0, 0);
                }
            }
            // the season: which kind of tree, how far along it is, the snow it takes
            {
                const Object* obj = dynamic_cast<const Object*>(matSource);
                const LODShape* lod = obj ? obj->GetShape() : nullptr;
                const int kind = lod ? SeasonKindOf(lod) : 0;
                const float own = obj ? SeasonOwnOf(obj) : 0;
                // (the ground's own meshes have no object: they take the snow too;
                // what moves (vehicles, men) takes it too, men a little, by its
                // texture's pattern, its lowest part caked (wheels, tracks, boots),
                // the height of its bottom passed in place of a tree's number; a
                // vehicle's insides are marked on its vertices: ComputeSnowInside)
                if (!obj || obj->Static())
                {
                    // (the flowering cherry's blossom, mid April to early May,
                    // passed in its kind's fraction: 7 + 0.45 * blossom)
                    float kindF = static_cast<float>(kind);
                    if (kind == 7)
                    {
                        const float d = Season().day;
                        const float in = std::clamp((d - 98.0f) / 6.0f, 0.0f, 1.0f);
                        const float out = std::clamp((d - 118.0f) / 10.0f, 0.0f, 1.0f);
                        kindF += 0.45f * in * (1.0f - out);
                    }
                    engine->SetDrawSeason(kindF, own, 1.0f);
                }
                else
                {
                    const bool man = dynamic_cast<const Man*>(obj) != nullptr;
                    const float bottom = obj->Position().Y() + lod->Min().Y();
                    // (the snow it had at the mission's start, for the whole
                    // mission; more settling on its top only while it stands
                    // still in falling snow; the owner 11-30)
                    const SeasonState& season = Season();
                    const float settled = SnowSettledOn(obj, season);
                    engine->SetDrawSeason(man ? -1.0f : 0.0f, bottom, season.snowStart, 0.45f * settled);
                    float dirt[4];
                    if (man)
                        StanceDirtOn(static_cast<const Man*>(obj), season, dirt);
                    else
                        VehicleDirtOn(obj, season, dirt);
                    engine->SetDrawSeason2(dirt[0], dirt[1], dirt[2], dirt[3]);
                }
            }
            // tents, nets and truck covers stir in the wind, its own speed's and a rotor's wash
            if (_buffer->HasCloth())
            {
                const Object* obj = dynamic_cast<const Object*>(matSource);
                // (where it is drawn: a gun in a man's hands has no place of its own)
                Vector3 air = AirMoves::At(transform.Position() + VUp * 1.5f,
                                           Vector3(engine->_swayScene[0], 0, engine->_swayScene[1]), Glob.time.toFloat());
                float phase = 0;
                if (obj)
                {
                    air -= obj->ObjectSpeed();
                    phase = static_cast<float>((reinterpret_cast<uintptr_t>(obj) >> 6) % 64) * 0.1f;
                }
                const float speed = air.Size();
                engine->SetDrawCloth(ClothMesh::Strength(speed), ClothMesh::Quick(speed),
                                     std::fmod(engine->_swayScene[2], 60.0f), phase);
            }
            {
                float hot[24] = {};
                if (engine->ThermalScene())
                {
                    matSource->ThermalHotspots(hot);
                }
                engine->SetDrawHotspots(hot);
            }
            GEngine->PrepareMeshTL(lights, transform, render::SplitLegacy(spec));
            // (uploaded: nothing drawn another way after it sways or is hot)
            engine->SetDrawSway(0, 0, 0, 0);
            engine->SetDrawSeason(0, 0, 1);
            engine->SetDrawSeason2(0, 0, 0, 0);
            engine->SetDrawCloth(0, 0, 0, 0);
            {
                const float none[24] = {};
                engine->SetDrawHotspots(none);
            }
            const bool thermalSections = engine->ThermalScene();
            if (spec & (OnSurface | IsOnSurface))
            {
                engine->SetBias(0x10);
            }
            else
            {
                int bias = (spec & ZBiasMask) / ZBiasStep;
                // max. bias value is 3
                engine->SetBias(bias * 5);
            }
            // prepare sections (if neccessary)
            // prepare lights and materials

            // check if shape is dynamic or not
            bool dynamic = matSource->GetAnimated(*this);
            engine->BeginMeshTL(*this, spec, dynamic);
            // check first face properties
            int secBeg = -1;
            int secEnd = -1;
            Texture* secTexture = (Texture*)-1;
            int secSpecial = -1;
            int secMaterial = -1;
            TexMaterial* secSurfMat = nullptr;

            for (int i = 0; i < NSections(); i++)
            {
                const ShapeSection& sec = GetSection(i);
                if (sec.properties.Special() & (IsHidden | IsHiddenProxy))
                {
                    continue;
                }

                // per-section transparency routing: in the opaque pass draw only
                // opaque+cutout sections, in the back-to-front pass only blend ones.
                if (GSectionFilter != SectionClassFilter::All)
                {
                    auto* tex = sec.properties.GetTexture();
                    const bool isBlend = tex && tex->GetAlphaClass() == Poseidon::AlphaStats::Blend;
                    if ((GSectionFilter == SectionClassFilter::BlendOnly) != isBlend)
                    {
                        continue;
                    }
                }

                if (secBeg < 0)
                {
                    secBeg = i;
                    secEnd = i + 1;
                    secTexture = sec.properties.GetTexture();
                    secSpecial = sec.properties.Special();
                    secMaterial = sec.material;
                    secSurfMat = sec.surfMat;
                }
                else if (sec.properties.GetTexture() == secTexture && sec.properties.Special() == secSpecial &&
                         sec.material == secMaterial && sec.surfMat == secSurfMat && i == secEnd)
                {
                    // extend section
                    secEnd = i + 1;
                }
                else
                {
                    // flush section
                    TLMaterial mat;
                    matSource->GetMaterial(mat, GetSection(secBeg).material);
                    GetSection(secBeg).PrepareTL(mat, lights, spec);
                    if (thermalSections)
                    {
                        engine->SetSectionHeat(SectionHeatOf(GetSection(secBeg).properties.GetTexture()));
                    }
                    GEngine->DrawSectionTL(*this, secBeg, secEnd);
                    // open another section
                    secBeg = i;
                    secEnd = i + 1;
                    secTexture = sec.properties.GetTexture();
                    secSpecial = sec.properties.Special();
                    secMaterial = sec.material;
                    secSurfMat = sec.surfMat;
                }
            }
            if (secEnd > secBeg)
            {
                int matIndex = GetSection(secBeg).material;
                TLMaterial mat;
                matSource->GetMaterial(mat, matIndex);
                // flush section
                GetSection(secBeg).PrepareTL(mat, lights, spec);
                if (thermalSections)
                {
                    engine->SetSectionHeat(SectionHeatOf(GetSection(secBeg).properties.GetTexture()));
                }

                GEngine->DrawSectionTL(*this, secBeg, secEnd);
            }

            engine->EndMeshTL(*this);
        }
    }
    else
    {
        DoAssert(_face._sections.Size() == 0 || _face._sections[_face._sections.Size() - 1].end == EndFaces());

        // The section-class filter can split sections only on the hardware-T&L path
        // above; this non-TL fallback (OnSurface/ClipUser0 surfaces, or shapes with no
        // vertex buffer — e.g. the live tyre-track ribbon, rebuilt every frame) draws
        // the whole shape exactly once, in the pass DrawWholeShapeInPass routes it to:
        // surface overlays in the sorted on-surface (BlendOnly) pass so the road's
        // asphalt cannot repaint over them, everything else in the opaque pass.
        const bool surfaceOverlay = (spec & (OnSurface | IsOnSurface)) != 0 && HasBlendSections();
        if (DrawWholeShapeInPass(GSectionFilter, surfaceOverlay))
        {
            // custom T&L
            _face.Draw(matSource, lights, *this, clip, spec, transform, invTransform);
        }
    }
#endif
}

LODShapeWithShadow* ShapeBank::New(const char* name, bool reversed, bool shadow)
{
    char lowName[128];
    snprintf(lowName, sizeof(lowName), "%s", (const char*)name);
    strlwr(lowName);

    // Composite cache key: name + reversed + shadow flags.  This
    // replaces the previous linear-scan-with-bit-flag-matching: each
    // (name, reversed, shadow) tuple maps 1:1 to a unique cached
    // shape, so exact-tuple keying produces the same partition as
    // the original bit-flag matcher.  Length budget: max P3D path
    // ~128 + 4-char suffix; comfortably fits the asset paths in tree.
    char cacheKey[160];
    snprintf(cacheKey, sizeof(cacheKey), "%s|R%dS%d", lowName, reversed ? 1 : 0, shadow ? 1 : 0);

    int remNeeded = 0;
    if (reversed)
    {
        remNeeded |= REM_REVERSED;
    }
    if (!shadow)
    {
        remNeeded |= REM_NOSHADOW;
    }

    if (LODShapeWithShadow* existing = _cache.Lookup(cacheKey))
    {
        return existing;
    }
    // Lookup returned nullptr — either the key was never inserted, or a
    // previously-inserted shape was destroyed and its weak Link auto-nulled.
    // In the latter case the slot is still keyed but dead; drop it so the
    // upcoming Insert allocates a fresh slot instead of being short-circuited
    // by the "key already present" idempotency path in AssetCache::Insert.
    _cache.Remove(cacheKey);
    Dev::Stutter::Scope timed(Dev::Stutter::Work::Model, lowName);
    // Phase A measurement: cache-miss model load is one of the
    // top-three first-touch hitch sources (the other two are music
    // decode in WaveOAL and per-mip texture upload in
    // GlobLoadTexture).
    const auto _perfShapeLoadStart = ::Poseidon::Dev::Perf::Now();

    // ODOL models: new pipeline (ShapeAdapter) handles x64 layout correctly.
    // MLOD models: old pipeline — vertex expansion logic not yet matched in ShapeAdapter.
    LODShapeWithShadow* shape = nullptr;
    {
        Poseidon::ModelCache cache;
        auto model = cache.load(lowName);
        if (model && model->sourceFormat == "ODOL")
        {
            // ShapeAdapter sets shape name from model.sourcePath — must use
            // the original backslash path to match ShapeBank lookup key
            model->sourcePath = lowName;
            shape = Poseidon::Model::ShapeAdapter::convertToLODShape(*model, reversed);
        }
        else
            shape = new LODShapeWithShadow(lowName, reversed);
    }
    if (!shape)
        shape = new LODShapeWithShadow();
    FixKnownReversedNormals(shape);

    shape->SetRemarks(shape->Remarks() | remNeeded);
    if (!shadow)
    {
        shape->OrSpecial(NoShadow);
    }
    _cache.Insert(cacheKey, Link<LODShapeWithShadow>(shape));

    const double _perfShapeLoadMs = ::Poseidon::Dev::Perf::ElapsedMs(_perfShapeLoadStart);
    if (_perfShapeLoadMs >= 1.0)
    {
        LOG_DEBUG(Graphics, "PERF: ShapeBank::New {} took {:.2f}ms ({} LODs)", lowName, _perfShapeLoadMs,
                  shape->NLevels());
    }
    ::Poseidon::Dev::Perf::EmitTraceEventAssetNum(Poseidon::Foundation::LogCategory::Graphics, "ShapeBank::New",
                                                  _perfShapeLoadStart, static_cast<const char*>(lowName), "lods",
                                                  shape->NLevels());
    return shape;
}

void Shape::ConvertToVBuffer(VBType type)
{
    if (NVertex() <= 0)
    {
        return;
    }
    if (!ENGINE_CONFIG.enableHWTL)
    {
        return;
    }
    DoAssert(!_buffer);
    if (!_buffer)
    {
        Dev::Stutter::Scope timed(Dev::Stutter::Work::ModelBuffer);
        _buffer = GEngine->CreateVertexBuffer(*this, type);
    }
}

void Shape::ReleaseVBuffer()
{
    _buffer.Free();
}

void ShapeBank::ReleaseAllVBuffers()
{
    ForEach(
        [](LODShapeWithShadow& shape)
        {
            for (int l = 0; l < shape.NLevels(); l++)
            {
                Shape* level = shape.Level(l);
                level->ReleaseVBuffer();
            }
        });
}

bool LODShape::HasVBuffer() const
{
    for (int l = 0; l < NLevels(); l++)
    {
        if (Level(l) && Level(l)->GetVertexBuffer())
        {
            return true;
        }
    }
    return false;
}

void LODShape::OptimizeRendering()
{
    LODShape* shape = this;
    bool reload = false;
    for (int l = 0; l < shape->NLevels(); l++)
    {
        Shape* level = shape->Level(l);
        bool optimizeHW = false;
        bool optimizeSSE = false;
        if (ENGINE_CONFIG.enableHWTL)
        {
            optimizeHW = level->NVertex() > 0 && level->NFaces() > 0;
        }
        if (ENGINE_CONFIG.enablePIII)
        {
            optimizeSSE = !shape->GetAllowAnimation() && level->NVertex() >= 16;
        }
        if (optimizeHW || optimizeSSE)
        {
            ClipFlags globalLight = shape->GetAndHints() & ClipLightMask;
            if (globalLight != (shape->GetOrHints() & ClipLightMask))
            {
                globalLight = 0;
            }
            switch (globalLight)
            {
                case ClipLightCloud:
                case ClipLightSky:
                case ClipLightStars:
                case ClipLightLine:
                    optimizeHW = optimizeSSE = false;
            }
            if (level->Special() & (IsLight | OnSurface))
            {
                optimizeHW = optimizeSSE = false;
            }
        }
        // no optimize on geometry levels
        if (shape->Resolution(l) > 900)
        {
            // ignore some special levels
            if (l == shape->FindFireGeometryLevel() || l == shape->FindGeometryLevel() ||
                l == shape->FindViewGeometryLevel() || l == shape->FindViewPilotGeometryLevel() ||
                l == shape->FindViewCargoGeometryLevel() || l == shape->FindViewCommanderGeometryLevel() ||
                l == shape->FindViewGunnerGeometryLevel() || l == shape->FindMemoryLevel() || l == shape->FindPaths() ||
                l == shape->FindLandContactLevel() || l == shape->FindRoadwayLevel())
            {
                continue;
            }
        }
#if USE_QUADS
        if (optimizeSSE)
        {
            if (level->PosQuad().Size() <= 0)
            {
                level->ConvertToQArray();
            }
        }
#endif
        if (optimizeHW)
        {
            const RStringB tentString("tent");
            VBType type = shape->GetAllowAnimation() ? VBDynamic : VBStatic;
            if (shape->GetPropertyDammage() == tentString)
            {
                type = VBDynamic;
            }
            level->ConvertToVBuffer(type);
        }
        else
        {
            // check if there are some normal arrays
            if (level->NVertex() == 0)
            {
// back conversion not possible
#if USE_QUADS
                if (level->GetVertexBuffer() || level->PosQuad().Size() > 0)
#else
                if (level->GetVertexBuffer())
#endif
                {
                    // shape is not empty
                    // we need to reload shape
                    reload = true;
                }
            }
        }
    } // for (l)
    if (reload)
    {
        Fail("Reload not possible");
        RptF("Reloading %s", shape->Name());
    }
}

void ShapeBank::OptimizeAll()
{
    // first of all: flush all vertex buffers
    // recreate vertex buffers
    if (ENGINE_CONFIG.enableHWTL)
    {
        ReleaseAllVBuffers();
        LOG_DEBUG(Graphics, "ShapeBank::OptimizeAll");
    }
    ForEach([](LODShapeWithShadow& shape) { shape.OptimizeRendering(); });
}

void ShapeBank::Clear()
{
    _cache.Clear();
}

ShapeBank Shapes;

void PrepareTexture(Texture* texture, float z2, int special, float areaOTex);

void Shape::PrepareTextures(float z2, int special) const
{
#ifndef ACCESS_ONLY
    // hint mipmap for all textures used on this shape
    for (int t = 0; t < _textures.Size(); t++)
    {
        Texture* txt = _textures[t];
        if (txt)
        {
            float areaOTex = _areaOTex[t];
            PrepareTexture(txt, z2, special, areaOTex);
        }
    }
#endif
}

} // namespace Poseidon
