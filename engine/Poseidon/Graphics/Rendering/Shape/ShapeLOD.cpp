
#include <Poseidon/Foundation/Strings/RString.hpp>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <cmath>
#include <string>
#include <utility>
#include <vector>
#include <Poseidon/Foundation/Common/FltOpts.hpp>
#include <Poseidon/Foundation/Containers/Array.hpp>
#include <Poseidon/Foundation/Containers/BoolArray.hpp>
#include <Poseidon/Foundation/Framework/AppFrame.hpp>
#include <Poseidon/Foundation/Framework/DebugLog.hpp>
#include <Poseidon/Foundation/Framework/Log.hpp>
#include <Poseidon/Foundation/Math/Math3D.hpp>
#include <Poseidon/Foundation/Math/Math3DP.hpp>
#include <Poseidon/Foundation/Memory/FastAlloc.hpp>
#include <Poseidon/Foundation/Types/Pointers.hpp>
#include <Poseidon/Foundation/platform.hpp>

// Defined at global scope in World/Object code (unwrapped subsystems).
namespace Poseidon
{
class Object;
}
namespace Poseidon
{
Object* NewObject(Poseidon::Foundation::RString typeName, Poseidon::Foundation::RString shapeName);
}
Poseidon::Object* NewProxyObject(Poseidon::Foundation::RString shapeName);

namespace Poseidon
{

#if defined(_M_X64) || defined(_M_AMD64)
} // namespace Poseidon
#include <intrin.h>
namespace Poseidon
{
#elif defined(__x86_64__)
} // namespace Poseidon
#include <x86intrin.h>
namespace Poseidon
{
#endif
} // namespace Poseidon
#include <Poseidon/Core/Application.hpp>
#include <Poseidon/Core/Config/EngineConfig.hpp>
#include <Poseidon/Graphics/Rendering/Shape/Shape.hpp>
#include <Poseidon/Graphics/Core/Engine.hpp>
#include <Poseidon/Core/Global.hpp>
#include <Poseidon/World/Scene/Object.hpp>
#include <Poseidon/IO/Streams/QBStream.hpp>
#include <Poseidon/IO/ParamFileExt.hpp>
#include <Poseidon/Graphics/Textures/TextureBank.hpp>
#include <Poseidon/World/Simulation/Animation/Animation.hpp>
#include <Poseidon/Graphics/Core/TLVertex.hpp>
#include <Poseidon/IO/FileServer.hpp>
#include <Poseidon/Foundation/Strings/StrFormat.hpp>

#include <Poseidon/IO/Streams/SerializeBin.hpp>

#include <Poseidon/Graphics/Rendering/Primitives/Edges.hpp>
#include <Poseidon/Graphics/Rendering/Draw/SpecLods.hpp>

#include <Poseidon/Foundation/Common/Filenames.hpp>

#include <Poseidon/Core/Data3D.h>
#include <cstdlib>
#include <unordered_map>
#include <cctype>

#include <Poseidon/World/MapTypes.hpp>

#include <Poseidon/Graphics/Rendering/Shape/ShapeShared.hpp>
namespace Poseidon
{

const char* LevelName(float resolution)
{
    static char buf[256];
    if (IsSpec(resolution, GEOMETRY_SPEC))
    {
        return "geometry";
    }
    else if (IsSpec(resolution, MEMORY_SPEC))
    {
        return "memory";
    }
    else if (IsSpec(resolution, LANDCONTACT_SPEC))
    {
        return "landContact";
    }
    else if (IsSpec(resolution, ROADWAY_SPEC))
    {
        return "roadway";
    }
    else if (IsSpec(resolution, PATHS_SPEC))
    {
        return "paths";
    }
    else if (IsSpec(resolution, HITPOINTS_SPEC))
    {
        return "hitpoints";
    }
    else if (IsSpec(resolution, VIEW_GEOM_SPEC))
    {
        return "geometryView";
    }
    else if (IsSpec(resolution, FIRE_GEOM_SPEC))
    {
        return "geometryFire";
    }
    else if (IsSpec(resolution, VIEW_PILOT_GEOM_SPEC))
    {
        return "geometryViewPilot";
    }
    else if (IsSpec(resolution, VIEW_GUNNER_GEOM_SPEC))
    {
        return "geometryViewGunner";
    }
    else if (IsSpec(resolution, VIEW_COMMANDER_GEOM_SPEC))
    {
        return "geometryViewCommander";
    }
    else if (IsSpec(resolution, VIEW_CARGO_GEOM_SPEC))
    {
        return "geometryViewCargo";
    }
    snprintf(buf, sizeof(buf), "%g", resolution);
    return buf;
}

static const char* LevelName(LODShape* shape, Shape* level)
{
    for (int i = 0; i < shape->NLevels(); i++)
    {
        if (shape->Level(i) == level)
        {
            return LevelName(shape->Resolution(i));
        }
    }
    return "Error";
}

void LODShape::CalculateHints()
{
    _andHints = ~0;
    _orHints = 0;
    for_each_alpha for (int level = 0; level < NLevels(); level++)
    {
        Shape* shape = Level(level);
        if (!shape)
        {
            continue;
        }
        _andHints &= shape->GetAndHints();
        _orHints |= shape->GetOrHints();
    }
#if ALPHA_SPLIT
    Shape* oShape = LevelOpaque(0);
    Shape* aShape = LevelAlpha(0);
    if (!aShape || oShape->NFaces() >= aShape->NFaces())
        aShape = oShape;
#else
    Shape* aShape = LevelOpaque(0);
#endif
    _color = aShape->_color, _colorTop = aShape->_colorTop;
    float alpha = _color.A8() * (1.0 / 255);
    float transparency = 1 - alpha * 1.5;

    if (transparency >= 0.99)
    {
        _viewDensity = 0;
    }
    if (transparency > 0.01)
    {
        _viewDensity = log(transparency) * 6;
    }
    else
    {
        _viewDensity = -10;
    }
}

void LODShape::DefineMinMax(int level)
{
    Shape* oShape = LevelOpaque(level);
    Shape* aShape = LevelOpaque(level);
    _minMax[0] = oShape->Min();
    _minMax[1] = oShape->Max();
    if (aShape)
    {
        SaturateMin(_minMax[0], aShape->Min());
        SaturateMin(_minMax[1], aShape->Max());
    }
    CalculateBoundingSphere();
}

void LODShape::CalculateBoundingSphereRadius()
{
    float maxSphere2 = 0;
    for (int level = 0; level < _nLods; level++)
    {
        Shape* shape = Level(level);
        if (!shape)
        {
            continue;
        }
        for (int i = 0; i < shape->_pos.Size(); i++)
        {
            const V3& pos = shape->_pos[i];
            float sphere2 = pos.SquareSize();
            saturateMax(maxSphere2, sphere2);
        }
        for (int p = 0; p < shape->_phase.Size(); p++)
        {
            for (int i = 0; i < shape->_phase[p].Size(); i++)
            {
                const Vector3& pos = shape->_phase[p][i];
                float sphere2 = pos.SquareSize();
                saturateMax(maxSphere2, sphere2);
            }
        }
    }
    _boundingSphere = sqrt(maxSphere2);
}

void LODShape::CalculateBoundingSphere()
{
    // -_boundingCenter center is original zero positioned in new coordinate system
    // when you add _boundingCenter to object coordinates, you will get original position

    // calculate bounding sphere from min-max information
    Vector3 oldBoundingCenter = _boundingCenter;
    Vector3 changeBoundingCenter = VZero;
    if (!_lockAutoCenter)
    {
        if (_autoCenter && NLevels() > 0)
        {
            // consider only clipflags of
            changeBoundingCenter = (_minMax[0] + _minMax[1]) * 0.5;
            // for OnSurface shapes do not change y component
            Shape* level0 = Level(0);
            if ((level0->GetAndHints() & ClipLandOn) && (level0->Special() & OnSurface))
            {
                changeBoundingCenter[1] = 0;
            }
        }
        else
        {
            // we might need to reset bounding center to zero
            changeBoundingCenter = -_boundingCenter;
        }

        if (changeBoundingCenter.SquareSize() < 1e-10 && _boundingSphere > 0)
        {
            // note: bounding sphere may be changed even when center is not
            CalculateBoundingSphereRadius();
            return; // no change
        }
    }
    _boundingCenter += changeBoundingCenter;
    _minMax[0] -= changeBoundingCenter;
    _minMax[1] -= changeBoundingCenter;
    _aimingCenter -= changeBoundingCenter;

    float maxSphere2 = 0;
    for_each_alpha for (int level = 0; level < _nLods; level++)
    {
        Shape* shape = Level(level);
        if (!shape)
        {
            continue;
        }
        for (int i = 0; i < shape->_pos.Size(); i++)
        {
            V3& pos = shape->_pos[i];
            pos -= changeBoundingCenter;
            float sphere2 = pos.SquareSize();
            saturateMax(maxSphere2, sphere2);
        }
        for (int p = 0; p < shape->_phase.Size(); p++)
        {
            for (int i = 0; i < shape->_phase[p].Size(); i++)
            {
                Vector3& pos = shape->_phase[p][i];
                pos -= changeBoundingCenter;
                float sphere2 = pos.SquareSize();
                saturateMax(maxSphere2, sphere2);
            }
        }
        // change min-max offsets of all lods
        shape->_minMax[0] -= changeBoundingCenter;
        shape->_minMax[1] -= changeBoundingCenter;
        shape->_bCenter -= changeBoundingCenter;
        shape->_minMaxOrig[0] -= changeBoundingCenter;
        shape->_minMaxOrig[1] -= changeBoundingCenter;
        shape->_bCenterOrig -= changeBoundingCenter;
        // change proxy positions
        for (int i = 0; i < shape->_proxy.Size(); i++)
        {
            ProxyObject* proxy = shape->_proxy[i];
            Object* pobj = proxy->obj;
            pobj->SetPosition(pobj->Position() - changeBoundingCenter);
            // recalc. inverse transform
            proxy->invTransform = pobj->InverseScaled();
        }
    }
    _boundingSphere = sqrt(maxSphere2);
    // d coefs of planes are changed
    if (changeBoundingCenter.SquareSize() > 0.01)
    {
        for_each_alpha for (int level = 0; level < _nLods; level++)
        {
            Shape* shape = Level(level);
            if (shape)
            {
                shape->RecalculateNormals(false);
            }
        }
    }
}

void LODShape::CalculateMinMax(bool recalcLevels)
{
    //  calculate only for first LOD-level
    //  we assume this will be valid for the other too
    //  scan through all vertices of all levels
    if (recalcLevels)
    {
        for_each_alpha for (int level = 0; level < NLevels(); level++)
        {
            Shape* shape = Level(level);
            if (!shape)
            {
                continue;
            }
            shape->CalculateMinMax();
            shape->StoreOriginalMinMax();
        }
    }

    // calculate min-max of all levels
    _minMax[0] = Vector3(1e10, 1e10, 1e10);    // min
    _minMax[1] = Vector3(-1e10, -1e10, -1e10); // max
    //_minMax[0]=Vector3(COORD_MAX,COORD_MAX,COORD_MAX); // min
    //_minMax[1]=Vector3(COORD_MIN,COORD_MIN,COORD_MIN); // max
    for_each_alpha for (int level = 0; level < NLevels(); level++)
    {
        Shape* shape = Level(level);
        if (!shape)
        {
            continue;
        }
        SaturateMin(_minMax[0], shape->Min());
        SaturateMax(_minMax[1], shape->Max());
    }

    CalculateBoundingSphere();
}

void LODShape::CheckForcedProperties()
{
    const ParamEntry& notes = Pars >> "CfgModels";
    char shortName[256];
    GetFilename(shortName, GetName());
    while (strpbrk(shortName, " -/()"))
    {
        *strpbrk(shortName, " -/()") = '_';
    }
    const ParamEntry* modelNotes = notes.FindEntry(shortName);
    if (modelNotes)
    {
        // check if some properties are defined
        const ParamEntry* props = modelNotes->FindEntry("properties");
        if (props && NLevels() > 0)
        {
            // scan properties and add them into geometry or topmost level
            Shape* geom = GeometryLevel();
            if (!geom)
            {
                geom = Level(0);
            }
            for (int i = 0; i < props->GetSize() - 1; i += 2)
            {
                RStringB propName = (*props)[i];
                RStringB propVal = (*props)[i + 1];
                geom->SetProperty(propName, propVal);
            }
            // some force properties may change meaning of some shapes
            ScanShapes();
        }
    }
}

void LODShape::ScanProperties()
{
    const char* armor = PropertyValue("armor");
    if (armor && *armor)
    {
        _armor = atof(armor);
    }
    else
    {
        _armor = 200;
    }
    if (_armor > 1e-10)
    {
        _invArmor = 1 / _armor;
        _logArmor = log(_armor);
    }
    else
    {
        _invArmor = 1e10;
        _logArmor = 25;
    }
}

void LODShape::CalculateMass()
{
    // mass should always be stored in geometry
    Shape* shape = GeometryLevel();
    if (!shape)
    {
        return;
    }
    if (_massArray.Size() == 0)
    {
        return;
    }
    double totalMass = 0;
    int i;
    // calculate position of center of mass
    Vector3 sum(VZero);
    for (i = 0; i < shape->_pointToVertex.Size(); i++)
    {
        Vector3Val r = shape->Pos(shape->_pointToVertex[i]);
        float m = _massArray[i];
        totalMass += m;
        sum += r * m;
    }
    if (totalMass > 0.0)
    {
        _centerOfMass = sum * (1 / totalMass);
    }
    else
    {
        _centerOfMass = VZero;
    }

    Matrix3 totalInertia(M3Zero);
    for (i = 0; i < shape->_pointToVertex.Size(); i++)
    {
        //{{FIX inertia
        Vector3Val r = shape->Pos(shape->_pointToVertex[i]) - _centerOfMass;
        //}}FIX inertia
        float m = _massArray[i];
        Matrix3Val rTilda = r.Tilda();
        totalInertia -= rTilda * rTilda * m;
    }
    _mass = totalMass;
    if (totalMass > 0)
    {
        _invInertia = totalInertia.InverseGeneral();
        _invMass = 1 / totalMass;
    }
    else
    {
        _invInertia = M3Identity;
        _invMass = 1;
    }
}

// LOD implementation

void LODShape::DoClear()
{                        // forget everything but name
    _canOcclude = false; // do not use for occlusions unless told otherwise
    _canBeOccluded = false;
    _autoCenter = true;
    _allowAnimation = false;
    _lockAutoCenter = false;
    _special = 0;
    _andHints = _orHints = 0; // default: no hints
    _nLods = 0;
    _remarks = 0;
    _boundingCenter = VZero;
    _geometryCenter = VZero;
    _boundingSphere = 0;
    _minMax[0] = VZero;
    _minMax[1] = VZero;
    _geometry = _memory = _landContact = _roadway = _hitpoints = _paths = -1;
    _geometryFire = _geometryView = -1;

    _geometryViewPilot = -1;
    _geometryViewGunner = -1;
    _geometryViewCommander = -1;
    _geometryViewCargo = -1;

    _invInertia.SetIdentity();
    _centerOfMass = VZero;
    _mass = 0;
    _invMass = 1e10;
    _aimingCenter = VZero;
    _geomComponents = new ConvexComponents();
    _viewComponents = new ConvexComponents();
    _fireComponents = new ConvexComponents();
    _massArray.Clear();
    _viewDensity = -100;
    _color = PackedBlack;
    _colorTop = PackedBlack;
}

void LODShape::DoConstruct()
{
    _name = "";
    DoClear();
}

void LODShape::DoConstruct(const LODShape& src, bool copyAnimations)
{
    // copy shapes, not only references
    for_each_alpha for (int i = 0; i < src._nLods; i++)
    {
        if (src._lods[i])
        {
            _lods[i] = new Shape(*src._lods[i], copyAnimations);
        }
        else
        {
            _lods[i] = nullptr;
        }
        _resolutions[i] = src._resolutions[i];
    }
    _nLods = src._nLods;

    _autoCenter = src._autoCenter;
    _lockAutoCenter = src._lockAutoCenter;
    _allowAnimation = src._allowAnimation;
    _minMax[0] = src._minMax[0], _minMax[1] = src._minMax[1];
    _boundingCenter = src._boundingCenter;
    _boundingSphere = src._boundingSphere;
    _special = src._special;
    _remarks = src._remarks;
    _andHints = src._andHints;
    _orHints = src._orHints;
    _geometry = src._geometry;
    _geometryFire = src._geometryFire;
    _geometryView = src._geometryView;

    _geometryViewPilot = src._geometryViewPilot;
    _geometryViewCommander = src._geometryViewCommander;
    _geometryViewGunner = src._geometryViewGunner;
    _geometryViewCargo = src._geometryViewCargo;

    _memory = src._memory;
    _landContact = src._landContact;
    _roadway = src._roadway;
    _paths = src._paths;
    _hitpoints = src._hitpoints;
    _name = ""; // copy name is empty
    _invInertia = src._invInertia;
    _mass = src._mass;
    _invMass = src._invMass;
    _centerOfMass = src._centerOfMass;
    _aimingCenter = src._aimingCenter;
    if (copyAnimations)
    {
        _geomComponents = new ConvexComponents(*src._geomComponents);
        _viewComponents = new ConvexComponents(*src._viewComponents);
        _fireComponents = new ConvexComponents(*src._fireComponents);
        if (src._massArray.Size() > 0 && GeometryLevel())
        {
            _massArray = src._massArray;
        }
        else
        {
            _massArray.Clear();
        }
    }
    else
    {
        _geomComponents = new ConvexComponents();
        _viewComponents = new ConvexComponents();
        _fireComponents = new ConvexComponents();
        _massArray.Clear();
    }
}

void LODShape::DoDestruct()
{
#if VERBOSE
    if (_name[0])
    {
        LOG_DEBUG(Graphics, "Destruct shape {}", (const char*)_name);
    }
#endif
    int i;
    for (i = 0; i < _nLods; i++)
    {
        _lods[i].Free();
    }
    _nLods = 0;
}

void LODShape::OptimizeShapes()
{
    // Skip LOD optimization when no Application is available (tools/studio context)
    if (!GApp)
        return;

    // delete LODs that are too complex
    // this reduces memory usage
    int i = 0;
    // scan normal LODs
    for (; i < _nLods; i++)
    {
        if (_resolutions[i] >= 900)
        {
            break;
        }
        float relRes = _resolutions[i] / _boundingSphere;
        // LOG_DEBUG(Graphics, "  {}: Relative resolution: {:.3f}",i,relRes);
        if (relRes > ENGINE_CONFIG.objectLODLimit)
        {
            break; // this LOD is neccessary
        }
        int needed = atoi(_lods[i]->PropertyValue("lodneeded"));
        if (needed >= 2)
        {
            break;
        }
    }
    int n = i - 1; // last LOD is always neccesary

    for (i = 0; i < n; i++)
    {
        // delete too complex LODs
        _lods[i] = nullptr;
        LOG_DEBUG(Graphics, "Dropped {}: {} ({})", (const char*)_name, i, _resolutions[i]);
    }

    // remove any nullptr LODs
    int d = 0;
    for (int s = 0; s < _nLods; s++)
    {
        if (_lods[s])
        {
            // delete any vdecal lods (used for some trees)
            if (s != 0 && (_lods[s]->GetAndHints() & ClipDecalMask) != ClipDecalNone && _lods[s]->NPos() > 0)
            {
                LOG_DEBUG(Graphics, "VDecal  {}: {} ({})", (const char*)_name, s, _resolutions[s]);
            }
            else if (ENGINE_CONFIG.enableHWTL && atoi(_lods[s]->PropertyValue("notl")) > 0)
            {
                LOG_DEBUG(Graphics, "TL dropped {}: {} ({})", (const char*)_name, s, _resolutions[s]);
            }
            else
            {
                _resolutions[d] = _resolutions[s];
                _lods[d] = _lods[s];
                _lods[d]->SetLevel(d);
                d++;
            }
        }
    }
    for (int s = d; s < _nLods; s++)
    {
        _lods[s] = nullptr;
    }
    _nLods = d;

    // scan shadow LODs
    for (i = 0; i < _nLods; i++)
    {
        if (_resolutions[i] >= 900)
        {
            break;
        }
        float relRes = _resolutions[i] / _boundingSphere;
        if (relRes > ENGINE_CONFIG.shadowLODLimit)
        {
            break; // this LOD is neccessary
        }
    }
    n = i - 1; // last LOD is always neccesary

    // optimize shadow LODs
    // if some lod is disabled for shadowing
    // all lods before it should be disabled to
    for (i = 0; i < n; i++)
    {
        // disable shadows of too complex LODs
        if (_lods[i]->FindProperty("lodnoshadow") < 0)
        {
            _lods[i]->_prop.Add(NamedProperty("lodnoshadow", "1"));
        }
    }
    ScanShapes();
}

} // namespace Poseidon
#include <Poseidon/World/Terrain/Landscape.hpp>
namespace Poseidon
{

DEFINE_FAST_ALLOCATOR(ProxyObject)

static RString ReplacesChars(RString shapeName, char c, char w)
{
    if (!strchr(shapeName, c))
    {
        return shapeName;
    }
    shapeName.MakeMutable();
    char* str = shapeName.MutableData();
    while (*str)
    {
        if (*str == c)
        {
            *str = w;
        }
        str++;
    }
    return shapeName;
}

bool GReplaceProxies = true;

void LODShape::Load(QIStream& f, bool reversed)
{
    DoClear();

#if VERBOSE
    LOG_DEBUG(Graphics, "Load {}, {}", (const char*)_name, reversed ? "Reversed" : "");
#endif

    // check optimized load
    int seekStart = f.tellg();
    if (LoadOptimized(f))
    {
        // reverse all vector data if necessary
        if (reversed)
        {
            Reverse();
            _remarks |= REM_REVERSED;
        }
        if (!CheckLegalCreator())
        {
            RptF("Bad file format (%s).", Name());
        }
        return;
    }
    f.seekg(seekStart, QIOS::beg);
    // check magic

    _special = 0;
    _remarks = 0;

    if (reversed)
    {
        _remarks |= REM_REVERSED;
    }

    // load all LODs and their setups respectivelly
    // check for LOD header
    char magic[4];
    int nLods = 1;
    bool tagged = false;
    int ver = 0;

    _mass = 0;
    _invMass = 1e10;
    _invInertia.SetZero();
    _centerOfMass = Vector3(VZero);

    f.read(magic, sizeof(magic));
    if (f.fail() || f.eof())
    {
        WarningMessage("Error loading %s (Magic)", (const char*)_name);
        goto Error;
    }
    if (!strncmp(magic, "NLOD", sizeof(magic)))
    {
        // LOD header - we will load multiple LODs
        Log("Warning: NLOD format in object %s", (const char*)_name);
        tagged = true;
        f.read((char*)&nLods, sizeof(nLods));
        if (f.fail() || f.eof())
        {
            WarningMessage("Error loading %s (nLods)", (const char*)_name);
            goto Error;
        }
    }
    else if (!strncmp(magic, "MLOD", sizeof(magic)))
    {
        // LOD header - we will load multiple LODs
        tagged = true;
        f.read((char*)&ver, sizeof(ver));
        f.read((char*)&nLods, sizeof(nLods));
        if (f.fail() || f.eof())
        {
            WarningMessage("Error loading %s (nLods)", (const char*)_name);
            goto Error;
        }
    }
    else
    {
        ErrorMessage("Warning: preNLOD format in object %s", (const char*)_name);
        f.seekg(-(int)sizeof(magic), QIOS::cur);
        Fail("Very old object loaded.");
    }
    int major, minor;
    major = ver >> 8;
    minor = ver & 0xff;
    if (major > 1) // only format versions 1.xx supported
    {
        WarningMessage("%s: Unsupported version %d.%02d", (const char*)_name, major, minor);
        goto Error;
    }

    for (int i = 0; i < nLods; i++)
    {
#if VERBOSE > 1
        LOG_DEBUG(Graphics, "  Load level {}", i);
#endif
        Ref<Shape> shape = new Shape();
        float resolution = 0;

        int startShapeInStream = f.tellg();

        bool wasMassArray = _massArray.Size() > 0;
        resolution = shape->LoadTagged(f, reversed, ver, false, _massArray, tagged);

        bool geometryOnly = ResolGeometryOnly(resolution);
        if (geometryOnly && shape->NFaces() > 0)
        {
            // to avoid unnecessary vertex sharing,
            // reload geometry with no normals
            int endShapeInStream = f.tellg();
            f.seekg(startShapeInStream, QIOS::beg);

            // revert state - massArray might be set during LoadTagged
            if (!wasMassArray)
            {
                _massArray.Clear();
            }

            shape = new Shape();
            shape->LoadTagged(f, reversed, ver, false, _massArray, tagged);
            // revert to new position
            f.seekg(endShapeInStream, QIOS::beg);
        }

        if (shape->_loadWarning)
        {
            LOG_DEBUG(Graphics, "Warnings in {}:{}", (const char*)_name, resolution);
        }
        AddShape(shape, resolution);

        // scan selections for proxy objects

        // scan for proxies
        for (int i = 0; i < shape->_sel.Size(); i++)
        {
            static const char proxyName[] = "proxy:";
            static int proxyNameLen = strlen(proxyName);

            const NamedSelection& sel = shape->_sel[i];
            const char* selName = sel.Name();

            if (strncmp(selName, proxyName, proxyNameLen))
            {
                continue;
            }
            selName += proxyNameLen;

            if (sel.Size() != 3)
            {
                RptF("%s:%s: Bad proxy object definition %s", (const char*)_name, LevelName(this, shape), sel.Name());
                continue;
            }

            // check if proxy selection is hidden
            if (sel.Faces().Size() != 1)
            {
                RptF("%s: Proxy object should be single face %s", (const char*)_name, sel.Name());
                if (sel.Faces().Size() < 1)
                {
                    continue;
                }
            }

            Poly& face = shape->FaceIndexed(sel.Faces()[0]);
            face.OrSpecial(IsHiddenProxy | NoTexMerger);
            face.SetTexture(nullptr);
            if ((face.Special() & (IsHidden | IsHiddenProxy)) == 0)
            {
                LOG_DEBUG(Graphics, "{}:{}: Proxy face should be hidden {}", (const char*)_name, LevelName(this, shape),
                          sel.Name());
            }

            char shapeName[256];
            snprintf(shapeName, sizeof(shapeName), "%s", (const char*)selName);
            char* ext = strchr(shapeName, '.');
            int id = -1;
            if (ext)
            {
                *(ext++) = 0;
                id = atoi(ext);
            }
            // it is proxy: define it

            Ref<ProxyObject> obj = new ProxyObject;
            // create object from shape name
            // shape name may be name of some vehicle class
            //  replace any spaces with '_';
            if (GReplaceProxies)
            {
                RString proxyType = RString("Proxy") + ReplacesChars(shapeName, ' ', '_');
                RString proxyShape = GetShapeName(shapeName);
                Ref<Object> pobj = NewObject(proxyType, proxyShape);
                if (!pobj)
                {
                    RptF("Cannot create proxy object %s", shapeName);
                    continue;
                }
                obj->obj = pobj;
            }
            else
            {
                obj->obj = NewProxyObject(shapeName);
            }
            obj->name = shapeName;
            obj->id = id;
            // get proxy object coordinates
            // scan selection
            int pi0 = sel[0], pi1 = sel[1], pi2 = sel[2];

            const V3* p0 = &shape->Pos(pi0);
            const V3* p1 = &shape->Pos(pi1);
            const V3* p2 = &shape->Pos(pi2);

            float dist01 = p0->Distance2(*p1);
            float dist02 = p0->Distance2(*p2);
            float dist12 = p1->Distance2(*p2);

            // p0,p1 should be the shortest distance
            if (dist01 > dist02)
            {
                swap(p1, p2), swap(dist01, dist02); // swap points 1,2
            }
            if (dist01 > dist12)
            {
                swap(p0, p2), swap(dist01, dist12); // swap points 0,2
            }
            // p0,p2 should be the second shortest distance
            if (dist02 > dist12)
            {
                swap(p0, p1), swap(dist02, dist12);
            }
            //  verify results

            Matrix4 trans;
            trans.SetPosition(*p0);
            trans.SetDirectionAndUp((*p1 - *p0), (*p2 - *p0));
            LODShapeWithShadow* pshape = obj->obj->GetShape();
            if (pshape)
            {
                trans.SetPosition(trans.FastTransform(pshape->BoundingCenter()));
            }
            obj->obj->SetTransform(trans);
            obj->invTransform = trans.InverseScaled();
            obj->selection = i;
            obj->obj->SetDestructType(DestructNo);
            shape->_proxy.Add(obj);
        }

        if (shape->_sel.Size() <= 0)
        {
            // no selections: we may safely optimize
            shape->Optimize();
        }

        // scan for sections
        if (Pars.FindEntry("CfgModels"))
        {
            const ParamEntry& notes = Pars >> "CfgModels";
            // note: shape name may contain spaces
            char shortName[256];
            GetFilename(shortName, GetName());
            while (strpbrk(shortName, " -/()"))
            {
                *strpbrk(shortName, " -/()") = '_';
            }
            if (notes.FindEntry(shortName))
            {
                shape->DefineSections(notes >> shortName);
            }
            else
            {
                shape->DefineSections(notes >> "default");
            }
            if (!geometryOnly)
            {
                shape->FindSections();
            }
        }
    }
    PoseidonAssert(_nLods >= 1);

    // map type
    {
        const char* mapType = PropertyValue("map");
        if (!*mapType)
        {
            // LOG_DEBUG(Graphics, "{}: No map type {}",(const char *)(const char *)_name,mapType);
            _mapType = MapHide;
        }
        else if (stricmp(mapType, "TREE") == 0)
        {
            _mapType = MapTree;
        }
        else if (stricmp(mapType, "SMALL TREE") == 0)
        {
            _mapType = MapSmallTree;
        }
        else if (stricmp(mapType, "BUSH") == 0)
        {
            _mapType = MapBush;
        }
        else if (stricmp(mapType, "BUILDING") == 0)
        {
            _mapType = MapBuilding;
        }
        else if (stricmp(mapType, "HOUSE") == 0)
        {
            _mapType = MapHouse;
        }
        else if (stricmp(mapType, "FOREST BORDER") == 0)
        {
            _mapType = MapForestBorder;
        }
        else if (stricmp(mapType, "FOREST TRIANGLE") == 0)
        {
            _mapType = MapForestTriangle;
        }
        else if (stricmp(mapType, "FOREST SQUARE") == 0)
        {
            _mapType = MapForestSquare;
        }
        else if (stricmp(mapType, "CHURCH") == 0)
        {
            _mapType = MapChurch;
        }
        else if (stricmp(mapType, "CHAPEL") == 0)
        {
            _mapType = MapChapel;
        }
        else if (stricmp(mapType, "CROSS") == 0)
        {
            _mapType = MapCross;
        }
        else if (stricmp(mapType, "ROCK") == 0)
        {
            _mapType = MapRock;
        }
        else if (stricmp(mapType, "BUNKER") == 0)
        {
            _mapType = MapBunker;
        }
        else if (stricmp(mapType, "FORTRESS") == 0)
        {
            _mapType = MapFortress;
        }
        else if (stricmp(mapType, "FOUNTAIN") == 0)
        {
            _mapType = MapFountain;
        }
        else if (stricmp(mapType, "VIEW-TOWER") == 0)
        {
            _mapType = MapViewTower;
        }
        else if (stricmp(mapType, "LIGHTHOUSE") == 0)
        {
            _mapType = MapLighthouse;
        }
        else if (stricmp(mapType, "QUAY") == 0)
        {
            _mapType = MapQuay;
        }
        else if (stricmp(mapType, "FUELSTATION") == 0)
        {
            _mapType = MapFuelstation;
        }
        else if (stricmp(mapType, "HOSPITAL") == 0)
        {
            _mapType = MapHospital;
        }
        else if (stricmp(mapType, "FENCE") == 0)
        {
            _mapType = MapFence;
        }
        else if (stricmp(mapType, "WALL") == 0)
        {
            _mapType = MapWall;
        }
        else if (stricmp(mapType, "HIDE") == 0)
        {
            _mapType = MapHide;
        }
        else if (stricmp(mapType, "BUSSTOP") == 0)
        {
            _mapType = MapBusStop;
        }
        else
        {
            RptF("%s: Unknown map type %s", (const char*)_name, mapType);
            _mapType = MapHide;
        }
    }
    // move (0,0,0) to the geometry center
    {
        const char* autoCenter = PropertyValue("autocenter");
        if (*autoCenter && atoi(autoCenter) == 0)
        {
            _autoCenter = false;
        }
        CalculateMinMax();
        CalculateHints();
        // calculate mass, center of mass and inertia
        if (_massArray.Size() > 0)
        {
            CalculateMass();
        }
    }
    // autodetect if animation should be allowed
    if (_orHints & (ClipLandMask | ClipDecalMask))
    {
        _allowAnimation = true;
    }
    if ((_orHints & ClipLightMask) == (_andHints & ClipLightMask))
    {
        ClipFlags light = _orHints & ClipLightMask;
        switch (light)
        {
            case ClipLightSky:
            case ClipLightCloud:
            case ClipLightStars:
            case ClipLightLine:
                _allowAnimation = true;
                break;
        }
    }

    {
        const char* animated = PropertyValue("animated");
        if (*animated)
        {
            _allowAnimation = atoi(animated) != 0;
        }
    }

    for (int i = 0; i < _nLods; i++)
    {
        if (_resolutions[i] < 900)
        {
            saturateMin(_resolutions[i], BoundingSphere() * 2);
        }
    }
    // remove too complex LODs
    OptimizeShapes();
    // scan only normal LODs

    for (int i = 0; i < _nLods; i++)
    {
        if (_resolutions[i] < 900 && _lods[i])
        {
            Shape* oShape = _lods[i];
            if (oShape)
            {
                _special |= oShape->Special();
            }
        }
    }
    CalculateMinMax();
    if (_massArray.Size() > 0)
    {
        CalculateMass();
    }

    CheckForcedProperties();
    InitConvexComponents();
    ScanProperties();
    CalculateHints();

    _propertyClass = PropertyValue("class");
    _propertyDammage = PropertyValue("dammage");

    {
        int complexity = LevelOpaque(0)->NFaces();
        float size = BoundingSphere();
        Shape* view = ViewGeometryLevel();
        int viewComplexity = view ? view->NFaces() : 0;
        // check size and complexity
        // large or simple objects may occlude
        if (viewComplexity <= 0)
        {
            _canOcclude = false; // view geometry empty
        }
        else if (size > 5)
        {
            _canOcclude = true;
        }
        else if (size > 2 && viewComplexity <= 6)
        {
            _canOcclude = true;
        }
        // large or complex objects may be occluded
        if (complexity >= 6)
        {
            _canBeOccluded = true;
        }
        if (size > 5)
        {
            _canBeOccluded = true;
        }
        // allow override with property
        const char* expCanOcclude = PropertyValue("canocclude");
        const char* expCanBeOccluded = PropertyValue("canbeoccluded");
        if (*expCanOcclude)
        {
            _canOcclude = atoi(expCanOcclude) != 0;
        }
        if (*expCanBeOccluded)
        {
            _canBeOccluded = atoi(expCanOcclude) != 0;
        }
    }

    if (GUseFileBanks && !CheckLegalCreator())
    {
        RptF("Bad file format (%s).", Name());
    }

    return;
Error:
    // create empty shape
    _lods[0] = new Shape();
    _lods[0]->SetLevel(0);
    _resolutions[0] = 0.0f;
    _nLods = 1;
}

void LODShape::PrepareProperties(const ParamEntry& cfg)
{
    // read names of selections that must not split across sections
}

void LODShape::Reload(QIStream& f, bool reversed)
{
    Log("Reload shape %s", (const char*)_name);

    Load(f, reversed);
}

void LODShape::Load(const char* name, bool reversed)
{
    // convert Data.. structures into Poly
    // load external file, convert ...
    // if applied outside constructor, Unload should be performed first
    // on error return empty object
    char nameTemp[1024];
    if (strlen(name) > sizeof(nameTemp))
    {
        WarningMessage("Name '%s' too long.");
    }
    strncpy(nameTemp, name, sizeof(nameTemp)); // save name
    nameTemp[sizeof(nameTemp) - 1] = 0;
    strlwr(nameTemp);
    _name = nameTemp;

    QIFStream f;
    if (GFileServer)
    {
        GFileServer->Open(f, _name);
    }
    else
    {
        f.open(_name);
    }
    if (f.fail())
    {
        WarningMessage("Cannot open object %s", (const char*)_name);
        return;
    }
    Load(f, reversed);
}

ConvexComponents* LODShape::GetConvexComponents(int level) const
{
    if (level == FindGeometryLevel())
    {
        return _geomComponents;
    }
    else if (level == FindFireGeometryLevel())
    {
        return _fireComponents;
    }
    else if (level == FindViewGeometryLevel())
    {
        return _viewComponents;
    }
    else if (level == FindViewPilotGeometryLevel())
    {
        return _viewPilotComponents;
    }
    else if (level == FindViewGunnerGeometryLevel())
    {
        return _viewGunnerComponents;
    }
    else if (level == FindViewCommanderGeometryLevel())
    {
        return _viewCommanderComponents;
    }
    else if (level == FindViewCargoGeometryLevel())
    {
        return _viewCargoComponents;
    }
    else
    {
        return nullptr;
    }
}

void LODShape::FindHitComponents(FindArray<int>& hits, const char* name) const
{
    // scan firegeometry components
    hits.Resize(0);
    Shape* geom = FireGeometryLevel();
    if (!geom)
    {
        return;
    }
    int sel = geom->FindNamedSel(name);
    if (sel < 0)
    {
        return;
    }
    // check if it is in some Component%02d selection
    const NamedSelection& namedSel = geom->NamedSel(sel);

    for (int i = 1; i < 1000; i++)
    {
        char name[64];
        snprintf(name, sizeof(name), "Component%02d", i);
        int selIndex = geom->FindNamedSel(name);
        if (selIndex < 0)
        {
            break;
        }
        const NamedSelection& sel = geom->NamedSel(selIndex);
        if (sel.IsSubset(namedSel) || namedSel.IsSubset(sel))
        {
            // selection in component or component in selection
            hits.AddUnique(i - 1);
        }
    }
}

void LODShape::InvalidateConvexComponents(int level)
{
    ConvexComponents* cc = GetConvexComponents(level);
    if (cc)
    {
        cc->Invalidate();
    }
}

void LODShape::RecalculateConvexComponentsAsNeeded(int level)
{
    ConvexComponents* cc = GetConvexComponents(level);
    if (cc)
    {
        cc->RecalculateAsNeeded(Level(level));
    }
}

void LODShape::InitConvexComponents(ConvexComponents& cc, Shape* geom)
{
    geom->RecalculateNormalsAsNeeded();
    for (int i = 1; i < 1000; i++)
    {
        char name[64];
        snprintf(name, sizeof(name), "Component%02d", i);
        int selIndex = geom->FindNamedSel(name);
        if (selIndex < 0)
        {
            break;
        }
        const NamedSelection& sel = geom->NamedSel(selIndex);
        if (sel.Faces().Size() < 4)
        {
            if (sel.Faces().Size() > 0)
            {
                RptF("Strange convex component %s in %s:%s", (const char*)_name, (const char*)name,
                     LevelName(this, geom));
            }
            continue;
        }
        ConvexComponent* component = new ConvexComponent;
        cc.Add(component);
        component->Init(geom, name);
    }
    cc.Validate();
}

void LODShape::InitCC(Ref<ConvexComponents>& cc, Shape* shape)
{
    if (shape)
    {
        cc = new ConvexComponents();
        InitConvexComponents(*cc, shape);
        if (cc->RecalculateEdges(shape))
        {
            RptF("Shape %s:%s - bad components", (const char*)Name(), LevelName(this, shape));
        }
    }
}

void LODShape::InitConvexComponents()
{
    Shape* geom = GeometryLevel();
    Shape* fire = FireGeometryLevel();
    Shape* view = ViewGeometryLevel();
    if (geom)
    {
        InitConvexComponents(*_geomComponents, geom);
    }
    if (fire)
    {
        if (fire == geom)
        {
            _fireComponents = _geomComponents;
        }
        else
        {
            InitConvexComponents(*_fireComponents, fire);
        }
    }
    if (view)
    {
        if (view == geom)
        {
            _viewComponents = _geomComponents;
        }
        else if (view == fire)
        {
            _viewComponents = _fireComponents;
        }
        else
        {
            InitConvexComponents(*_viewComponents, view);
        }

        const char* expCanOcclude = PropertyValue("canocclude");
        if (*expCanOcclude && atoi(expCanOcclude) == 0)
        {
            // occlusion disabled - no edges
        }
        else
        {
            if (_viewComponents->RecalculateEdges(view))
            {
                RptF("Shape %s:%s - bad components", (const char*)Name(), LevelName(this, view));
            }
        }
    }

    if (geom)
    {
        _geometryCenter = (geom->Max() + geom->Min()) * 0.5;
        _geometrySphere = geom->Max().Distance(geom->Min()) * 0.5;
        _aimingCenter = _geometryCenter;
    }
    else
    {
        _geometrySphere = _boundingSphere;
        _geometryCenter = _boundingCenter;
        _aimingCenter = _boundingCenter;
    }
    // override aiming point if necessary
    const char* aimName = "zamerny";
    if (MemoryPointExists(aimName))
    {
        _aimingCenter = MemoryPoint(aimName);
    }

    InitCC(_viewPilotComponents, ViewPilotGeometryLevel());
    InitCC(_viewGunnerComponents, ViewGunnerGeometryLevel());
    InitCC(_viewCommanderComponents, ViewCommanderGeometryLevel());
    InitCC(_viewCargoComponents, ViewCargoGeometryLevel());
}

const RStringB& LODShape::PropertyValue(const char* name) const
{
    Shape* level = GeometryLevel();
    if (level)
    {
        const RStringB& value = level->PropertyValue(name);
        if (value.GetLength() > 0)
        {
            return value;
        }
    }
    level = _lods[0];
    if (!level)
    {
        Fail("No shape");
        return Foundation::RStringBEmpty;
    }
    return level->PropertyValue(name);
}

int LODShape::FindLevel(float resolution, bool noDecal) const
{
    // find first suitable LOD level
    PoseidonAssert(_nLods >= 1);
    if (resolution < 900)
    {
        // find normal LOD
        int i = 1;
        for (; i < _nLods; i++)
        {
            float aRes = _resolutions[i];
            if (aRes > resolution)
            {
                break; // this one is too rough
            }
            if (aRes >= 900)
            {
                break; // memory or special LOD
            }
        }
        i--;
        while (i > 0 && !_lods[i])
        {
            i--;
        }
        if (noDecal)
        {
            while (i > 0 && _lods[i] && _lods[i - 1] && (_lods[i]->GetAndHints() & ClipDecalMask) != ClipDecalNone)
            {
                i--;
            }
        }
        return _lods[i] ? i : -1;
    }
    else
    {
        // find special LOD
        float minDiff = 1e20;
        int minI = -1;
        for (int i = 0; i < _nLods; i++)
        {
            if (!_lods[i])
            {
                continue;
            }
            float diff = fabs(_resolutions[i] - resolution);
            if (minDiff > diff)
            {
                minDiff = diff, minI = i;
            }
        }
        return minI;
    }
}

bool LODShape::IsSpecLevel(int level, float spec) const
{
    return (level >= 0 && _resolutions[level] > spec * 0.99 && _resolutions[level] < spec * 1.01);
}

int LODShape::FindSpecLevel(float spec) const
{
    int level = FindLevel(spec);
    if (level >= 0 && _resolutions[level] > spec * 0.99 && _resolutions[level] < spec * 1.01)
    {
        return level;
    }
    return -1;
}

int LODShape::FindSqrtLevel(float resolution2, bool noDecal) const
{
    // find first suitable LOD level
    PoseidonAssert(_nLods >= 1);
    // only normal LOD searched
    int i = 1;
    for (; i < _nLods; i++)
    {
        float aRes = _resolutions[i];
        if (aRes * aRes > resolution2)
        {
            break; // this one is too rough
        }
        if (aRes >= 900)
        {
            break; // memory LOD
        }
    }
    i--;
    if (noDecal)
    {
        while (i > 0 && _lods[i - 1] && (_lods[i]->GetAndHints() & ClipDecalMask) != ClipDecalNone)
        {
            i--;
        }
    }
    return i;
}

int LODShape::FindNearestWithoutProperty(int i, const char* property) const
{
    if (i == LOD_INVISIBLE)
    {
        return i;
    }
    PoseidonAssert(i < _nLods);
    PoseidonAssert(i >= 0);
    while (i > 0 && _lods[i] && _lods[i]->FindProperty(property) >= 0)
    {
        i--;
    }
    while (i < _nLods && _lods[i] && _resolutions[i] < 900 && _lods[i]->FindProperty(property) >= 0)
    {
        i++;
    }
    if (i >= _nLods)
    {
        return -1;
    }
    return i;
}

int Shape::PointIndex(const char* name) const
{
    int index = FindNamedSel(name);
    if (index < 0)
    {
        return -1;
    }
    const Selection& sel = NamedSel(index);
    // selection should be one point only
    if (sel.Size() < 1)
    {
        LOG_ERROR(Graphics, "No point in selection {}.", name);
        return -1;
    }
    return sel[0];
}

const V3& Shape::NamedPosition(const char* name, const char* altName) const
{
    int pIndex = PointIndex(name);
    if (pIndex >= 0)
    {
        return Pos(pIndex);
    }
    if (altName)
    {
        int pIndex = PointIndex(altName);
        if (pIndex >= 0)
        {
            return Pos(pIndex);
        }
    }
    return V3Zero;
}

void LODShape::ScanProxies(bool modifyFaces)
{
    extern bool GReplaceProxies;
    for (int l = 0; l < _nLods; l++)
    {
        Shape* shape = _lods[l];
        if (!shape)
            continue;
        for (int i = 0; i < shape->_sel.Size(); i++)
        {
            static const char proxyName[] = "proxy:";
            static int proxyNameLen = strlen(proxyName);
            const NamedSelection& sel = shape->_sel[i];
            const char* selName = sel.Name();
            if (strncmp(selName, proxyName, proxyNameLen))
                continue;
            selName += proxyNameLen;
            if (sel.Size() != 3)
            {
                RptF("%s: Bad proxy object definition %s", (const char*)_name, sel.Name());
                continue;
            }
            if (sel.Faces().Size() < 1)
                continue;
            if (modifyFaces)
            {
                Poly& face = shape->FaceIndexed(sel.Faces()[0]);
                face.OrSpecial(IsHiddenProxy | NoTexMerger);
                face.SetTexture(nullptr);
            }
            char shapeName[256];
            snprintf(shapeName, sizeof(shapeName), "%s", (const char*)selName);
            char* ext = strchr(shapeName, '.');
            int id = -1;
            if (ext)
            {
                *(ext++) = 0;
                id = atoi(ext);
            }
            Ref<ProxyObject> obj = new ProxyObject;
            if (GReplaceProxies)
            {
                RString proxyType = RString("Proxy") + ReplacesChars(shapeName, ' ', '_');
                RString proxyShape = GetShapeName(shapeName);
                Ref<Object> pobj = NewObject(proxyType, proxyShape);
                if (!pobj)
                {
                    RptF("Cannot create proxy object %s", shapeName);
                    continue;
                }
                obj->obj = pobj;
            }
            else
            {
                obj->obj = NewProxyObject(shapeName);
            }
            obj->name = shapeName;
            obj->id = id;
            int pi0 = sel[0], pi1 = sel[1], pi2 = sel[2];
            const V3* p0 = &shape->Pos(pi0);
            const V3* p1 = &shape->Pos(pi1);
            const V3* p2 = &shape->Pos(pi2);
            float dist01 = p0->Distance2(*p1);
            float dist02 = p0->Distance2(*p2);
            float dist12 = p1->Distance2(*p2);
            if (dist01 > dist02)
            {
                swap(p1, p2);
                swap(dist01, dist02);
            }
            if (dist01 > dist12)
            {
                swap(p0, p2);
                swap(dist01, dist12);
            }
            if (dist02 > dist12)
            {
                swap(p0, p1);
                swap(dist02, dist12);
            }
            Matrix4 trans;
            trans.SetPosition(*p0);
            trans.SetDirectionAndUp((*p1 - *p0), (*p2 - *p0));
            LODShapeWithShadow* pshape = obj->obj->GetShape();
            if (pshape)
                trans.SetPosition(trans.FastTransform(pshape->BoundingCenter()));
            obj->obj->SetTransform(trans);
            obj->invTransform = trans.InverseScaled();
            obj->selection = i;
            obj->obj->SetDestructType(DestructNo);
            shape->_proxy.Add(obj);
        }
    }
}

DEFINE_FAST_ALLOCATOR(LODShapeWithShadow)
LODShapeWithShadow::LODShapeWithShadow() = default;

LODShapeWithShadow::LODShapeWithShadow(const char* name, bool reversed) : LODShape(name, reversed) {}

LODShapeWithShadow::LODShapeWithShadow(QIStream& f, bool reversed) : LODShape(f, reversed) {}

LODShape::LODShape()
{
    DoConstruct();
}
LODShape::LODShape(const LODShape& src, bool copyAnimations)
{
    DoConstruct(src, copyAnimations);
    ScanProperties();
}
void LODShape::operator=(const LODShape& src)
{
    DoDestruct();
    DoConstruct(src, true);
}
LODShape::~LODShape()
{
    DoDestruct();
}

LODShape::LODShape(const char* name, bool reversed)
{
    DoConstruct();
    Load(name, reversed);
}
LODShape::LODShape(QIStream& f, bool reversed)
{
    DoConstruct();
    Load(f, reversed);
}

const V3& LODShape::NamedPoint(int level, const char* name, const char* altName) const
{
    Shape* shape = Level(level);
    int pIndex = shape->PointIndex(name);
    if (pIndex >= 0)
    {
        return shape->Pos(pIndex);
    }
    if (altName)
    {
        int pIndex = shape->PointIndex(altName);
        if (pIndex >= 0)
        {
            return shape->Pos(pIndex);
        }
    }
    return V3Zero;
}

const V3& LODShape::MemoryPoint(const char* name, const char* altName) const
{
    Shape* memory = MemoryLevel();
    if (!memory)
    {
        return V3Zero;
    }
    return memory->NamedPosition(name, altName);
}

bool LODShape::MemoryPointExists(const char* name) const
{
    Shape* memory = MemoryLevel();
    if (!memory)
    {
        return false;
    }
    int pIndex = memory->PointIndex(name);
    return pIndex >= 0;
}

bool LODShape::IsInside(Vector3Par pos) const
{
    // make sure there is well defined geometry LOD
    if (_geomComponents->Size() <= 0)
    {
        return false;
    }

    GeometryLevel()->RecalculateNormalsAsNeeded();
    RecalculateGeomComponentsAsNeeded();
    // all calculation will be performed in model space
    for (int iThis = 0; iThis < _geomComponents->Size(); iThis++)
    {
        const ConvexComponent& cThis = *(*_geomComponents)[iThis];
        // check intersection will all convex components
        if (cThis.IsInside(pos))
        {
            return true;
        }
    }
    return false;
}

void LODShape::OrSpecial(int special)
{
    _special |= special;
    for_each_alpha for (int i = 0; i < _nLods; i++)
    {
        if (_lods[i])
        {
            _lods[i]->OrSpecial(special);
        }
    }
}
void LODShape::AndSpecial(int special)
{
    _special &= special;
    for_each_alpha for (int i = 0; i < _nLods; i++)
    {
        if (_lods[i])
        {
            _lods[i]->AndSpecial(special);
        }
    }
}
void LODShape::SetSpecial(int special)
{
    _special = special;
    for_each_alpha for (int i = 0; i < _nLods; i++)
    {
        if (_lods[i])
        {
            _lods[i]->SetSpecial(special);
        }
    }
}
void LODShape::RescanSpecial()
{
    _special = 0;
    for_each_alpha for (int i = 0; i < _nLods; i++)
    {
        if (_resolutions[i] > 900)
        {
            continue;
        }
        if (_lods[i])
        {
            _special |= _lods[i]->Special();
        }
    }
}

void LODShape::ScanShapes()
{
    _geometry = -1;
    _geometryFire = -1;
    _geometryView = -1;

    _geometryViewPilot = -1;
    _geometryViewGunner = -1;
    _geometryViewCommander = -1;
    _geometryViewCargo = -1;

    _memory = -1;
    _landContact = -1;
    _roadway = -1;
    _hitpoints = -1;
    _paths = -1;
    for (int i = 0; i < _nLods; i++)
    {
        float resolution = _resolutions[i];
        if (resolution > 900)
        {
            if (IsSpec(resolution, GEOMETRY_SPEC))
            {
                _geometry = i;
            }
            else if (IsSpec(resolution, MEMORY_SPEC))
            {
                _memory = i;
            }
            else if (IsSpec(resolution, LANDCONTACT_SPEC))
            {
                _landContact = i;
            }
            else if (IsSpec(resolution, ROADWAY_SPEC))
            {
                _roadway = i;
            }
            else if (IsSpec(resolution, PATHS_SPEC))
            {
                _paths = i;
            }
            else if (IsSpec(resolution, HITPOINTS_SPEC))
            {
                _hitpoints = i;
            }
            else if (IsSpec(resolution, VIEW_GEOM_SPEC))
            {
                _geometryView = i;
            }
            else if (IsSpec(resolution, FIRE_GEOM_SPEC))
            {
                _geometryFire = i;
            }
            else if (IsSpec(resolution, VIEW_PILOT_GEOM_SPEC))
            {
                _geometryViewPilot = i;
            }
            else if (IsSpec(resolution, VIEW_GUNNER_GEOM_SPEC))
            {
                _geometryViewGunner = i;
            }
            else if (IsSpec(resolution, VIEW_COMMANDER_GEOM_SPEC))
            {
                _geometryViewCommander = i;
            }
            else if (IsSpec(resolution, VIEW_CARGO_GEOM_SPEC))
            {
                _geometryViewCargo = i;
            }
            else if (resolution < 2000) // cockpit LOD
            {
            }
            else if (resolution < 10000) // spec cockpit LOD
            {
            }
            else
            {
                LOG_DEBUG(Graphics, "{}: Uknown spec lod ({})", (const char*)Name(), resolution);
            }
        }
    }
    if (_geometry >= 0)
    {
        // geometry is made alpha transparent
        _lods[_geometry]->OrSpecial(IsAlpha | IsAlphaFog | IsColored);
    }
    if (_geometryView >= 0)
    {
        // geometry is made alpha transparent
        _lods[_geometryView]->OrSpecial(IsAlpha | IsAlphaFog | IsColored);
    }
    if (_geometryFire >= 0)
    {
        // geometry is made alpha transparent
        _lods[_geometryFire]->OrSpecial(IsAlpha | IsAlphaFog | IsColored);
    }
    if (_geometryView < 0)
    {
        _geometryView = _geometry;
    }
    if (_geometryFire < 0)
    {
        _geometryFire = _geometryView;
    }
    if (_geometry >= 0)
    {
        const char* fireGeom = _lods[_geometry]->PropertyValue("firegeometry");
        if (atoi(fireGeom) > 0)
        {
            _geometryFire = _geometry;
        }
        const char* viewGeom = _lods[_geometry]->PropertyValue("viewgeometry");
        if (atoi(viewGeom) > 0)
        {
            _geometryView = _geometry;
        }
    }
}

void LODShape::AddShape(Shape* shape, float resolution)
{
    // added to the end of the LOD list
    PoseidonAssert(_nLods < MAX_LOD_LEVELS);
    _lods[_nLods] = shape;
    _resolutions[_nLods] = resolution;
    shape->SetLevel(_nLods);
    _nLods++;
    ScanShapes();
}

void LODShape::ChangeShape(int level, Shape* shape)
{
    PoseidonAssert(level < _nLods);
    _lods[level] = shape;
    if (shape)
    {
        shape->SetLevel(level);
    }
}

namespace
{
// A first-person view LOD (gunner 1000, pilot 1100, cargo 1200, commander...):
// drawn in place of the graphic LODs when looking through the man's own eyes.
static bool IsFirstPersonViewLOD(float resolution)
{
    return resolution >= 999.0f && resolution < 1500.0f;
}

void TurnGraphicNormalsRound(LODShape* lShape, bool alsoViewLODs)
{
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        const float res = lShape->Resolution(l);
        if (res >= 900.0f && !(alsoViewLODs && IsFirstPersonViewLOD(res)))
            continue;
        Shape* shape = lShape->Level(l);
        if (!shape)
            continue;
        if (shape->OriginalPosValid())
        {
            shape->RestoreOriginalPos();
            shape->ClearOriginalPos();
        }
        for (int i = 0; i < shape->NPos(); i++)
            shape->SetNorm(i) = -shape->Norm(i);
        shape->InvalidateBuffer();
    }
}
// The share of a LOD's faces whose vertex normals run along the face's own
// winding (0..1), or -1 with too few faces to tell. A reversed export reads
// near 0 or near 1 throughout; what matters is whether two LODs agree.
float WindingAgreement(const Shape* shape)
{
    if (!shape)
        return -1.0f;
    int along = 0, counted = 0;
    for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
    {
        const Poly& face = shape->Face(o);
        if (face.N() < 3)
            continue;
        const int a = face.GetVertex(0), b = face.GetVertex(1), c = face.GetVertex(2);
        if (a < 0 || b < 0 || c < 0 || a >= shape->NPos() || b >= shape->NPos() || c >= shape->NPos())
            continue;
        const Vector3 n = (shape->Pos(b) - shape->Pos(a)).CrossProduct(shape->Pos(c) - shape->Pos(a));
        const Vector3 vn = shape->Norm(a) + shape->Norm(b) + shape->Norm(c);
        const float k = n.DotProduct(vn);
        if (k > 1e-9f)
            along++, counted++;
        else if (k < -1e-9f)
            counted++;
    }
    return counted < 8 ? -1.0f : static_cast<float>(along) / counted;
}

// The first-person view LODs of a model turned round by name: in each, the
// faces whose normals run against their winding the same way as the outside
// LOD's (the same reversed export: the TOW's, NSV's, M198's and D-30's gunner
// views, lit from behind and all sky sheen, the owner 12-19) are turned, the rest
// left (the HMMWV TOW's gunner view, already right; the BRDM-2's and M1's
// stock interiors beside the owner's own reversed parts). Decided per vertex, by
// the faces using it.
int TurnMatchingViewLODsRound(LODShape* lShape)
{
    float outside = -1.0f;
    for (int l = 0; l < lShape->NLevels() && outside < 0; l++)
    {
        if (lShape->Resolution(l) < 900.0f)
            outside = WindingAgreement(lShape->Level(l));
    }
    if (outside < 0)
        return 0;
    const bool reversedAlong = outside >= 0.5f; // (the reversed kind: normals along the winding)
    int turned = 0;
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        if (!IsFirstPersonViewLOD(lShape->Resolution(l)))
            continue;
        Shape* shape = lShape->Level(l);
        if (!shape || shape->NPos() == 0)
            continue;
        std::vector<int> vote(shape->NPos(), 0);
        bool any = false;
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
        {
            const Poly& face = shape->Face(o);
            if (face.N() < 3)
                continue;
            const int a = face.GetVertex(0), b = face.GetVertex(1), c = face.GetVertex(2);
            if (a < 0 || b < 0 || c < 0 || a >= shape->NPos() || b >= shape->NPos() || c >= shape->NPos())
                continue;
            const Vector3 n = (shape->Pos(b) - shape->Pos(a)).CrossProduct(shape->Pos(c) - shape->Pos(a));
            const float k = n.DotProduct(shape->Norm(a) + shape->Norm(b) + shape->Norm(c));
            if (std::fabs(k) <= 1e-9f)
                continue;
            const int v = (k > 0) == reversedAlong ? 1 : -1;
            for (int i = 0; i < face.N(); i++)
            {
                const int at = face.GetVertex(i);
                if (at >= 0 && at < shape->NPos())
                    vote[at] += v, any = any || v > 0;
            }
        }
        if (!any)
            continue;
        if (shape->OriginalPosValid())
        {
            shape->RestoreOriginalPos();
            shape->ClearOriginalPos();
        }
        int here = 0;
        for (int i = 0; i < shape->NPos(); i++)
        {
            if (vote[i] > 0)
                shape->SetNorm(i) = -shape->Norm(i), here++;
        }
        shape->InvalidateBuffer();
        turned += here > 0 ? 1 : 0;
    }
    return turned;
}
// by name: the Nogova conifers; the owner's LAW and Carl Gustaf exports (thin
// tubes the outward test reads as correct)
bool KnownReversed(const char* name)
{
    // (and the campaign's: the owner's vehicles, their wrecks' pieces and the crew-served
    // guns, built from his blends, every face's normal against its winding;
    // box-shaped, the outward test reads them 50-63%, and vehicles aren't
    // tested at all. The handheld M60 and the GR sniper read under 60% too)
    // (GPDBG_NO_NAME_FLIP: none turned by name, to compare)
    static const bool off = std::getenv("GPDBG_NO_NAME_FLIP") != nullptr;
    if (off)
        return false;
    for (const char* family :
         {"o\\tree\\smrk_", "o\\tree\\les_nw_jehl_", "o\\tree\\dd_borovice", "gr\\w\\law_ext", "gr\\w\\law_col",
          "gr\\w\\carlgustaf84", "gr\\w\\cg_rounds", "\\gr_m1a1", "\\gr_m1a2", "\\gr_m6", "\\gr_t80", "\\gr_brm1",
          "\\gr_brdm2", "\\gr_hmmwv_", "\\gr_m577", "\\gr_ural_cmd", "\\gr_truck5t_cmd", "\\gr_ah64d_lb", "\\gr_sandbags",
          "\\gr_camo_mg", "\\nvg_","gr\\w\\m198", "gr\\w\\d30", "gr\\w\\podnos", "gr\\w\\m252", "gr\\w\\m2_tripod",
          "gr\\w\\m2_receiver", "gr\\w\\m2_barrelbag", "gr\\w\\m2_medium", "gr\\w\\tow", "gr\\w\\nsv", "gr\\w\\ags17",
          "gr\\w\\m60.", "gr\\rw_sniper", "gr\\w\\fagot", "\\gr_brdm_strela"})
    {
        if (strstr(name, family))
            return true;
    }
    return false;
}
// Ghost Recon parts fitted onto stock models (the GR T-72 turret on the stock
// hull): only the faces with these textures are reversed, the rest is right
bool ReversedPartTexture(const char* textureName)
{
    if (!textureName)
        return false;
    std::string name(textureName);
    for (char& c : name)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* part : {"gr\\v\\iv_tank_t72"})
    {
        if (name.find(part) != std::string::npos)
            return true;
    }
    return false;
}

// turns round the normals of the vertices of faces textured with a reversed part
int TurnReversedPartsRound(LODShape* lShape)
{
    int turned = 0;
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        if (lShape->Resolution(l) >= 900.0f)
            continue;
        Shape* shape = lShape->Level(l);
        if (!shape || shape->NPos() == 0)
            continue;
        std::vector<char> flip(shape->NPos(), 0);
        bool any = false;
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
        {
            const Poly& face = shape->Face(o);
            Texture* tex = face.GetTexture();
            if (!tex || !ReversedPartTexture(tex->GetName()))
                continue;
            for (int i = 0; i < face.N(); i++)
            {
                const int v = face.GetVertex(i);
                if (v >= 0 && v < shape->NPos())
                    flip[v] = 1, any = true;
            }
        }
        if (!any)
            continue;
        if (shape->OriginalPosValid())
        {
            shape->RestoreOriginalPos();
            shape->ClearOriginalPos();
        }
        for (int i = 0; i < shape->NPos(); i++)
        {
            if (flip[i])
                shape->SetNorm(i) = -shape->Norm(i), turned++;
        }
        shape->InvalidateBuffer();
    }
    return turned;
}
} // namespace

// Models known to have reversed normals that the outward test cannot tell
// (tree crowns of leaf cards measure 26-53% either way; thin tubes):
// see KnownReversed. Checked by name on load.
void FixKnownReversedNormals(LODShape* lShape)
{
    if (!lShape)
        return;
    const char* name = lShape->GetName();
    if (!name)
        return;
    if (KnownReversed(name))
    {
        // (the view LODs judged against the outside one before it is turned)
        const int views = TurnMatchingViewLODsRound(lShape);
        TurnGraphicNormalsRound(lShape, false);
        LOG_INFO(Graphics, "Model '{}': known reversed normals, turned round ({} view LODs too)", name, views);
        return;
    }
    if (const int turned = TurnReversedPartsRound(lShape))
        LOG_INFO(Graphics, "Model '{}': {} normals of reversed Ghost Recon parts turned round", name, turned);
}

// The snow's inside test: from each vertex, can the sky be seen straight up
// and at 30 degrees all round, past the model's own faces? Each direction a
// depth map of the model looked at from that side (the highest face along it
// in each 4 cm cell); a vertex sees that way when nothing in its cell stands
// above it. Inside: it sees less than ~45% of the sky it faces (a seat with
// doors and a windscreen round it; a cab's floor under its roof). Wheels and
// tracks (by their selections' and textures' names) are always outside: their
// own fenders over them would hide them, and their snow goes round with them.
namespace
{
bool SnowWheelName(const char* name)
{
    if (!name)
        return false;
    std::string n(name);
    for (char& c : n)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : {"kolo", "kola", "koles", "wheel", "track", "pas_", "pasy", "tire", "tyre", "podkol"})
        if (n.find(w) != std::string::npos)
            return true;
    return n.rfind("kol", 0) == 0;
}
bool SnowRotorName(const char* name)
{
    if (!name)
        return false;
    std::string n(name);
    for (char& c : n)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (const char* w : {"vrtule", "rotor", "blade", "propeller"})
        if (n.find(w) != std::string::npos)
            return true;
    return false;
}
} // namespace

void ComputeSnowInside(LODShape* lShape)
{
    if (!lShape)
        return;
    constexpr int kDirs = 9;
    Vector3 dirs[kDirs];
    dirs[0] = Vector3(0, 1, 0);
    for (int k = 0; k < 8; k++)
    {
        const float a = k * 0.785398f;
        dirs[k + 1] = Vector3(0.866f * std::cos(a), 0.5f, 0.866f * std::sin(a));
    }
    int marked = 0, total = 0;
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        const float res = lShape->Resolution(l);
        if (res >= 1300.0f || (res >= 900.0f && res < 1000.0f))
            continue; // (graphic LODs and the seats' views only)
        Shape* shape = lShape->Level(l);
        if (!shape || shape->NPos() < 8 || !shape->_snowInside.empty())
            continue;
        const int n = shape->NPos();
        std::vector<char> wheel(n, 0), rotor(n, 0);
        for (int i = 0; i < shape->NNamedSel(); i++)
        {
            const NamedSelection& sel = shape->NamedSel(i);
            const bool w = SnowWheelName(sel.Name()), r = SnowRotorName(sel.Name());
            if (!w && !r)
                continue;
            for (int j = 0; j < sel.Size(); j++)
                if (sel[j] < n)
                    (w ? wheel : rotor)[sel[j]] = 1;
        }
        // (the faces as triangles)
        std::vector<int> tris;
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
        {
            const Poly& face = shape->Face(o);
            const bool wheelTex = face.GetTexture() && SnowWheelName(face.GetTexture()->GetName());
            for (int i = 0; i < face.N(); i++)
            {
                if (wheelTex && face.GetVertex(i) < n)
                    wheel[face.GetVertex(i)] = 1;
            }
            // (rotor blades turn: they shelter nothing)
            bool blade = false;
            for (int i = 0; i < face.N(); i++)
                blade = blade || (face.GetVertex(i) < n && rotor[face.GetVertex(i)]);
            for (int i = 2; i < face.N() && !blade; i++)
            {
                tris.push_back(face.GetVertex(0));
                tris.push_back(face.GetVertex(i - 1));
                tris.push_back(face.GetVertex(i));
            }
        }
        if (tris.empty())
            continue;
        std::vector<float> seen(n, 0.0f), faced(n, 0.0f);
        std::vector<char> roofed(n, 0); // (straight up, its own body above it)
        for (int k = 0; k < kDirs; k++)
        {
            const Vector3 d = dirs[k];
            const Vector3 u = k == 0 ? Vector3(1, 0, 0) : Vector3(-d.Z(), 0, d.X()).Normalized();
            const Vector3 w = d.CrossProduct(u);
            float u0 = 1e9f, u1 = -1e9f, w0 = 1e9f, w1 = -1e9f;
            std::vector<float> pu(n), pw(n), ph(n);
            for (int i = 0; i < n; i++)
            {
                Vector3Val p = shape->Pos(i);
                pu[i] = p.DotProduct(u), pw[i] = p.DotProduct(w), ph[i] = p.DotProduct(d);
                u0 = std::min(u0, pu[i]), u1 = std::max(u1, pu[i]);
                w0 = std::min(w0, pw[i]), w1 = std::max(w1, pw[i]);
            }
            const float cell = std::max(0.04f, std::max(u1 - u0, w1 - w0) / 320.0f);
            const int nu = static_cast<int>((u1 - u0) / cell) + 2, nw = static_cast<int>((w1 - w0) / cell) + 2;
            std::vector<float> top(static_cast<size_t>(nu) * nw, -1e9f);
            for (size_t t = 0; t + 2 < tris.size(); t += 3)
            {
                const int a = tris[t], b = tris[t + 1], c = tris[t + 2];
                if (a >= n || b >= n || c >= n)
                    continue;
                const float ax = (pu[a] - u0) / cell, ay = (pw[a] - w0) / cell;
                const float bx = (pu[b] - u0) / cell, by = (pw[b] - w0) / cell;
                const float cx = (pu[c] - u0) / cell, cy = (pw[c] - w0) / cell;
                const float area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
                const int x0 = std::max(0, static_cast<int>(std::floor(std::min({ax, bx, cx}))));
                const int x1 = std::min(nu - 1, static_cast<int>(std::ceil(std::max({ax, bx, cx}))));
                const int y0 = std::max(0, static_cast<int>(std::floor(std::min({ay, by, cy}))));
                const int y1 = std::min(nw - 1, static_cast<int>(std::ceil(std::max({ay, by, cy}))));
                if (std::fabs(area) < 1e-6f)
                {
                    // (edge-on: its highest point in its cells)
                    const float h = std::max({ph[a], ph[b], ph[c]});
                    for (int y = y0; y <= y1; y++)
                        for (int x = x0; x <= x1; x++)
                            top[static_cast<size_t>(y) * nu + x] = std::max(top[static_cast<size_t>(y) * nu + x], h);
                    continue;
                }
                for (int y = y0; y <= y1; y++)
                {
                    for (int x = x0; x <= x1; x++)
                    {
                        const float px = x + 0.5f, py = y + 0.5f;
                        float l1 = ((bx - px) * (cy - py) - (cx - px) * (by - py)) / area;
                        float l2 = ((cx - px) * (ay - py) - (ax - px) * (cy - py)) / area;
                        float l3 = 1 - l1 - l2;
                        const float m = -0.5f / std::max(1.0f, std::sqrt(std::fabs(area))); // (a half cell's slack)
                        if (l1 < m || l2 < m || l3 < m)
                            continue;
                        l1 = std::clamp(l1, 0.0f, 1.0f), l2 = std::clamp(l2, 0.0f, 1.0f), l3 = std::clamp(l3, 0.0f, 1.0f);
                        const float h = (l1 * ph[a] + l2 * ph[b] + l3 * ph[c]) / std::max(l1 + l2 + l3, 1e-6f);
                        float& tp = top[static_cast<size_t>(y) * nu + x];
                        tp = std::max(tp, h);
                    }
                }
            }
            const float weight = k == 0 ? 2.0f : 1.0f;
            for (int i = 0; i < n; i++)
            {
                // (the sky on the side it faces; the engine's normals point in)
                const Vector3 out = -shape->Norm(i);
                if (out.DotProduct(d) < -0.25f)
                    continue;
                faced[i] += weight;
                // (looked from a little way out from its face, 15 cm: an
                // upright wall's own higher points no longer stand over it, so
                // a side below its top isn't taken for an inside; a real roof
                // or overhang above still covers it. the owner 12-22: the HMMWV's
                // rear doors had mud only on their upper band)
                // (not in the crew's views (900-1300): open shells with no
                // closed hull, where moving in towards the crew takes a point
                // out from under the little cover it has)
                const float ol = out.Size();
                const Vector3 o = ol > 1e-6f && res < 900.0f ? shape->Pos(i) + out * (0.15f / ol) : shape->Pos(i);
                const float ou = o.DotProduct(u), ow = o.DotProduct(w), oh = o.DotProduct(d);
                const int x = std::clamp(static_cast<int>((ou - u0) / cell), 0, nu - 1);
                const int y = std::clamp(static_cast<int>((ow - w0) / cell), 0, nw - 1);
                if (oh >= top[static_cast<size_t>(y) * nu + x] - (0.06f + cell * 1.5f))
                    seen[i] += weight;
                else if (k == 0)
                    roofed[i] = 1;
            }
        }
        // (each wheel on its own: the wheel's points (by selection or texture
        // name) joined by their faces and by sharing a place into pieces, a
        // piece about as tall as it is long and narrow across one wheel's part
        // (its tyre, its disc, its hub), the parts of one wheel by their common
        // middle. Each point gets where it is from that middle across the
        // wheel (y, z over its radius: Shape::_snowBody {y, z, 0, 5}), so the
        // pixels between know how far out they are, on a disc made of its rim's
        // points alone too: the tyre caked, the hub cleaner; the owner 12-01)
        {
            std::vector<int> parent(n);
            for (int i = 0; i < n; i++)
                parent[i] = i;
            auto find = [&](int a)
            {
                while (parent[a] != a)
                    a = parent[a] = parent[parent[a]];
                return a;
            };
            auto unite = [&](int a, int b) { parent[find(a)] = find(b); };
            for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
            {
                const Poly& face = shape->Face(o);
                for (int k = 1; k < face.N(); k++)
                {
                    const int a = face.GetVertex(0), b = face.GetVertex(k);
                    if (a < n && b < n && wheel[a] && wheel[b])
                        unite(a, b);
                }
            }
            std::unordered_map<long long, int> at;
            for (int i = 0; i < n; i++)
            {
                if (!wheel[i])
                    continue;
                const Vector3 q = shape->Pos(i);
                const long long key = (static_cast<long long>(std::lround(q[0] * 1000)) * 73856093LL) ^
                                      (static_cast<long long>(std::lround(q[1] * 1000)) * 19349663LL) ^
                                      (static_cast<long long>(std::lround(q[2] * 1000)) * 83492791LL);
                auto [it, fresh] = at.try_emplace(key, i);
                if (!fresh && shape->Pos(it->second).Distance2(q) < 1e-6f)
                    unite(i, it->second);
            }
            struct Piece
            {
                Vector3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
                int count = 0;
            };
            std::unordered_map<int, Piece> pieces;
            for (int i = 0; i < n; i++)
            {
                if (!wheel[i])
                    continue;
                Piece& pc = pieces[find(i)];
                const Vector3 q = shape->Pos(i);
                for (int k = 0; k < 3; k++)
                    pc.lo[k] = std::min(pc.lo[k], q[k]), pc.hi[k] = std::max(pc.hi[k], q[k]);
                pc.count++;
            }
            struct Wheel
            {
                float cx, cy, cz, rad;
            };
            std::vector<Wheel> wheels;
            std::unordered_map<int, Wheel> pieceWheel;
            for (auto& [root, pc] : pieces)
            {
                const float dx = pc.hi[0] - pc.lo[0], dy = pc.hi[1] - pc.lo[1], dz = pc.hi[2] - pc.lo[2];
                if (pc.count < 4 || dy < 0.1f || std::fabs(dy - dz) > 0.25f * std::max(dy, dz) || dx > 0.9f * dy)
                    continue; // (not round: a track, a fender)
                pieceWheel[root] = {0.5f * (pc.lo[0] + pc.hi[0]), 0.5f * (pc.lo[1] + pc.hi[1]), 0.5f * (pc.lo[2] + pc.hi[2]),
                                    0.5f * std::max(dy, dz)};
            }
            // (a hub's or a disc's piece measured by the biggest round piece
            // about the same middle: its wheel)
            for (auto& [root, w] : pieceWheel)
            {
                Wheel best = w;
                for (const auto& [r2, o] : pieceWheel)
                {
                    if (o.rad > best.rad && std::fabs(o.cy - w.cy) < 0.15f * o.rad && std::fabs(o.cz - w.cz) < 0.15f * o.rad &&
                        std::fabs(o.cx - w.cx) < o.rad)
                        best = o;
                }
                wheels.push_back(best);
                w = best;
            }
            int onWheels = 0;
            for (int i = 0; i < n; i++)
            {
                if (!wheel[i])
                    continue;
                auto it = pieceWheel.find(find(i));
                if (it == pieceWheel.end())
                    continue;
                if (shape->_snowBody.empty())
                    shape->_snowBody.assign(static_cast<size_t>(n) * 4, 0.0f);
                const Vector3 q = shape->Pos(i);
                float* b = &shape->_snowBody[static_cast<size_t>(i) * 4];
                b[0] = (q[1] - it->second.cy) / it->second.rad;
                b[1] = (q[2] - it->second.cz) / it->second.rad;
                b[2] = 0;
                b[3] = 5; // (a wheel's point)
                onWheels++;
            }
            shape->_snowWheel.assign(n, -1.0f);
            for (int i = 0; i < n; i++)
            {
                if (!shape->_snowBody.empty() && shape->_snowBody[static_cast<size_t>(i) * 4 + 3] > 4.5f)
                    shape->_snowWheel[i] = 1; // (counted in the log)
            }
            (void)onWheels;
        }
        shape->_snowInside.assign(n, 0);
        for (int i = 0; i < n; i++)
        {
            // (under its own roof: inside unless it sees nearly all the rest of
            // the sky, a dashboard's top under a cab's roof with open windows)
            if (!wheel[i] && faced[i] > 0 && seen[i] < (roofed[i] ? 0.8f : 0.45f) * faced[i])
                shape->_snowInside[i] = 1;
        }
        // (the copies of one point facing about the same way (within 60
        // degrees), one per face round it with its own normal: outside when
        // any of them is, so neighbouring faces agree and the dirt and snow
        // don't stop along the faces' edges; an inner skin's copies facing
        // the other way aren't dragged out with the outer's)
        {
            std::unordered_map<long long, std::vector<int>> same;
            for (int i = 0; i < n; i++)
            {
                const Vector3 q = shape->Pos(i);
                const long long key = (static_cast<long long>(std::lround(q[0] * 1000)) * 73856093LL) ^
                                      (static_cast<long long>(std::lround(q[1] * 1000)) * 19349663LL) ^
                                      (static_cast<long long>(std::lround(q[2] * 1000)) * 83492791LL);
                same[key].push_back(i);
            }
            for (const auto& [key, list] : same)
            {
                if (list.size() < 2)
                    continue;
                std::vector<char> out(list.size(), 0);
                for (size_t a = 0; a < list.size(); a++)
                {
                    if (shape->_snowInside[list[a]])
                        continue;
                    for (size_t b = 0; b < list.size(); b++)
                        if (shape->_snowInside[list[b]] && shape->Norm(list[a]).DotProduct(shape->Norm(list[b])) > 0.5f *
                                                                std::max(1e-6f, shape->Norm(list[a]).Size() * shape->Norm(list[b]).Size()))
                            out[b] = 1;
                }
                for (size_t b = 0; b < list.size(); b++)
                    if (out[b])
                        shape->_snowInside[list[b]] = 0;
            }
            for (int i = 0; i < n; i++)
                marked += shape->_snowInside[i] ? 1 : 0;
        }
        total += n;
    }
    LOG_INFO(Graphics, "Snow: '{}' {} of {} vertices inside", lShape->GetName() ? (const char*)lShape->GetName() : "-", marked,
             total);
    ComputeSnowRest(lShape);
}

void ComputeSnowRest(LODShape* lShape, bool held)
{
    if (!lShape)
        return;
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        const float res = lShape->Resolution(l);
        if (res >= 1300.0f || (res >= 900.0f && res < 1000.0f))
            continue;
        Shape* shape = lShape->Level(l);
        if (!shape || shape->NPos() == 0 || !shape->_snowRest.empty())
            continue;
        const int n = shape->NPos();
        float bottom = shape->Pos(0).Y();
        for (int i = 1; i < n; i++)
            bottom = std::min(bottom, shape->Pos(i).Y());
        const bool inside = shape->_snowInside.size() >= static_cast<size_t>(n);
        shape->_snowRest.resize(static_cast<size_t>(n) * 4);
        for (int i = 0; i < n; i++)
        {
            float* r = &shape->_snowRest[static_cast<size_t>(i) * 4];
            r[0] = 1;
            r[1] = -shape->Norm(i).Y(); // (the engine's normals point in)
            r[2] = held ? 10.0f : shape->Pos(i).Y() - bottom; // (what is held: never down at the boots)
            // (w: 1 inside; a wheel's point -(0.01 + how far out from its middle))
            const bool wheelInfo = shape->_snowWheel.size() >= static_cast<size_t>(n) && shape->_snowWheel[i] >= 0;
            r[3] = inside && shape->_snowInside[i] ? 1.0f : 0.0f;
            (void)wheelInfo;
        }
        // GPDBG_SEASON: what the snow has to go by, per LOD
        static const bool dbg = std::getenv("GPDBG_SEASON") != nullptr;
        if (dbg)
        {
            int upCount = 0, lowCount = 0, wheelCount = 0;
            for (int i = 0; i < n; i++)
            {
                wheelCount += shape->_snowWheel.size() > static_cast<size_t>(i) && shape->_snowWheel[i] > 0 ? 1 : 0;
                upCount += shape->_snowRest[static_cast<size_t>(i) * 4 + 1] > 0.6f ? 1 : 0;
                lowCount += shape->_snowRest[static_cast<size_t>(i) * 4 + 2] < 0.3f ? 1 : 0;
            }
            LOG_INFO(Graphics, "Snow rest: '{}' lod {} res {}: {} vertices, {} facing up, {} low, {} on wheels, height {:.2f}",
                     lShape->GetName() ? (const char*)lShape->GetName() : "-", l, res, n, upCount, lowCount, wheelCount,
                     lShape->Level(l)->Max().Y() - bottom);
        }
    }
}

// Some converted models (all the Ghost Recon soldiers and weapons) come with
// their normals reversed against the engine's convention (which points them
// into the body; the renderer turns them out), so the sun lit the side facing
// away from it. Each graphic LOD is checked: if most normals point away from
// the LOD's centre the model is reversed and they are turned round. Idempotent
// (a model shared by several types is flipped once) and leaves correct models
// alone.
void FixReversedNormals(LODShape* lShape, const char* what)
{
    if (!lShape)
        return;
    if (lShape->GetName() && KnownReversed(lShape->GetName()))
        return; // turned round by name already (ShapeBank::New)
    // One decision for the whole model (every graphic LOD turned the same
    // way), so a soldier does not swap the lit side as its LOD changes.
    // Long thin models (weapons): the direction to a vertex is taken across
    // the long axis only, or the barrel's normals look sideways to the test.
    int outward = 0, counted = 0;
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        if (lShape->Resolution(l) >= 900.0f) // graphic LODs only (not shadow, geometry, memory...)
            continue;
        Shape* shape = lShape->Level(l);
        if (!shape || shape->NPos() < 8)
            continue;
        const int n = shape->NPos();
        Vector3 c(0, 0, 0);
        Vector3 lo = shape->Pos(0), hi = shape->Pos(0);
        for (int i = 0; i < n; i++)
        {
            Vector3Val p = shape->Pos(i);
            c += p;
            lo = Vector3(std::min(lo.X(), p.X()), std::min(lo.Y(), p.Y()), std::min(lo.Z(), p.Z()));
            hi = Vector3(std::max(hi.X(), p.X()), std::max(hi.Y(), p.Y()), std::max(hi.Z(), p.Z()));
        }
        c = c * (1.0f / n);
        const float ext[3] = {hi.X() - lo.X(), hi.Y() - lo.Y(), hi.Z() - lo.Z()};
        int longAxis = 0;
        for (int a = 1; a < 3; a++)
            if (ext[a] > ext[longAxis])
                longAxis = a;
        float second = 0;
        for (int a = 0; a < 3; a++)
            if (a != longAxis)
                second = std::max(second, ext[a]);
        const bool thin = ext[longAxis] > 2.0f * second;
        for (int i = 0; i < n; i++)
        {
            Vector3 d = shape->Pos(i) - c;
            if (thin)
                d = Vector3(longAxis == 0 ? 0.0f : d.X(), longAxis == 1 ? 0.0f : d.Y(), longAxis == 2 ? 0.0f : d.Z());
            const float k = d.DotProduct(shape->Norm(i));
            if (k > 1e-5f)
                outward++, counted++;
            else if (k < -1e-5f)
                counted++;
        }
    }
    if (counted < 8)
        return;
    const int pct = outward * 100 / counted;
    // (the faces' own winding is the surer test: the reversed export has
    // nearly every normal along its face's winding, 97-100% on every carried
    // Ghost Recon gun; the outward test misread some bulky or splayed ones,
    // the PKM, M82A1 and M14, which were then lit from behind, pale and
    // bluish with the sky's sheen, the owner 12-22. GPDBG_NO_WINDING_FLIP: the
    // outward test alone, to compare)
    static const bool noWinding = std::getenv("GPDBG_NO_WINDING_FLIP") != nullptr;
    int along = 0, wound = 0;
    for (int l = 0; l < lShape->NLevels(); l++)
    {
        if (lShape->Resolution(l) >= 900.0f)
            continue;
        const Shape* shape = lShape->Level(l);
        const float a = WindingAgreement(shape);
        if (a < 0)
            continue;
        int faces = 0;
        for (Offset o = shape->BeginFaces(); o < shape->EndFaces(); shape->NextFace(o))
            faces++;
        along += static_cast<int>(a * faces + 0.5f), wound += faces;
    }
    const int alongPct = wound > 0 ? along * 100 / wound : -1;
    const bool byWinding = !noWinding && alongPct >= 90;
    if (pct < 60 && !byWinding) // correct models sit far below; the reversed ones seen were 65-85%
    {
        LOG_DEBUG(Graphics, "{} model '{}': normals {}% outward, {}% along the winding, kept", what,
                  (const char*)lShape->GetName(), pct, alongPct);
        return;
    }
    // (soldiers and weapons: their first-person view LODs come from the same
    // reversed export, so they are turned round too, or the moon and sun light
    // the player's own arms and gun from the far side)
    TurnGraphicNormalsRound(lShape, true);
    LOG_INFO(Graphics, "{} model '{}': normals reversed ({}% outward, {}% along the winding), turned round in every graphic LOD",
             what, (const char*)lShape->GetName(), pct, alongPct);
}

} // namespace Poseidon
