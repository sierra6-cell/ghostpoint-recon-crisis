#include <Poseidon/World/Entities/Infantry/HitDecals.hpp>

#include <Poseidon/World/Entities/Infantry/SoldierOldCommon.hpp>
#include <Poseidon/Graphics/Rendering/Effects/EffectTuning.hpp>
#include <Random/randomGen.hpp>

#include <array>
#include <cmath>

namespace Poseidon
{
namespace
{
constexpr size_t MaxDecals = 48; // per soldier (a blast leaves many); the oldest goes first
constexpr float RayBack = 0.6f;  // the bullet's line is traced from this far before the hit...
constexpr float RayAhead = 0.6f; // ...to this far past it (the fire geometry's boxes are not the body)
constexpr float Lift = 0.004f;   // the stain lies this far off the body
constexpr float VehicleLift = 0.012f; // a mark this far off a vehicle (seen from farther, its depth coarser)

// The stain models (CfgGRWounds) of each kind of wound, and their size range:
// bullet wounds (models[], sizeMin, sizeMax), a blast's burn on the side
// facing it (blastModels[]...) and its shrapnel's speckles (speckModels[]...).
struct WoundKind
{
    std::vector<Ref<LODShapeWithShadow>> shapes;
    float sizeMin = 0, sizeMax = 0;
    size_t maxTriangles = 160; // per stain and LOD
};
struct WoundModels
{
    bool loaded = false;
    WoundKind kinds[7]; // the wounds' three, the vehicles' marks' four (CfgGRVehicleHits)
};

const WoundModels& Models()
{
    // (never freed: destroyed at exit it outlived the renderer its textures are in)
    static WoundModels& models = *new WoundModels;
    if (!models.loaded)
    {
        models.loaded = true;
        static const char* const prefixes[3] = {"", "blast", "speck"};
        static const float defaults[3][2] = {{0.16f, 0.24f}, {0.7f, 0.9f}, {0.04f, 0.08f}};
        static const size_t triangles[3] = {160, 900, 40};
        const ParamEntry* cfg = Pars.FindEntry("CfgGRWounds");
        for (int k = 0; k < 3; k++)
        {
            WoundKind& kind = models.kinds[k];
            kind.sizeMin = defaults[k][0], kind.sizeMax = defaults[k][1];
            kind.maxTriangles = triangles[k];
            if (!cfg)
            {
                continue;
            }
            const std::string prefix = prefixes[k];
            auto name = [&](const char* tail)
            {
                std::string n = prefix.empty() ? std::string(tail) : prefix + tail;
                if (!prefix.empty())
                {
                    n[prefix.size()] = char(std::toupper(static_cast<unsigned char>(n[prefix.size()])));
                }
                return n;
            };
            if (const ParamEntry* list = cfg->FindEntry(name("models").c_str()))
            {
                for (int i = 0; i < list->GetSize(); i++)
                {
                    RStringB model = (*list)[i];
                    if (Ref<LODShapeWithShadow> shape = Shapes.New(::GetShapeName(model), false, false))
                    {
                        kind.shapes.push_back(shape);
                    }
                }
            }
            const std::string lo = name("sizeMin"), hi = name("sizeMax");
            if (cfg->FindEntry(lo.c_str()) && cfg->FindEntry(hi.c_str()))
            {
                kind.sizeMin = (*cfg) >> lo.c_str();
                kind.sizeMax = (*cfg) >> hi.c_str();
            }
        }
        // the marks rounds leave on vehicles: <kind>Models[], <kind>SizeMin, <kind>SizeMax
        static const char* const marks[4] = {"scuff", "gouge", "scorch", "soot"};
        static const float markSizes[4][2] = {{0.05f, 0.08f}, {0.12f, 0.2f}, {0.5f, 0.8f}, {0.28f, 0.36f}};
        const ParamEntry* vehicles = Pars.FindEntry("CfgGRVehicleHits");
        for (int m = 0; m < 4; m++)
        {
            WoundKind& kind = models.kinds[3 + m];
            kind.sizeMin = markSizes[m][0], kind.sizeMax = markSizes[m][1];
            kind.maxTriangles = 400;
            if (!vehicles)
            {
                continue;
            }
            const std::string base = marks[m];
            if (const ParamEntry* list = vehicles->FindEntry((base + "Models").c_str()))
            {
                for (int i = 0; i < list->GetSize(); i++)
                {
                    RStringB model = (*list)[i];
                    if (Ref<LODShapeWithShadow> shape = Shapes.New(::GetShapeName(model), false, false))
                    {
                        kind.shapes.push_back(shape);
                    }
                }
            }
            const std::string lo = base + "SizeMin", hi = base + "SizeMax";
            if (vehicles->FindEntry(lo.c_str()) && vehicles->FindEntry(hi.c_str()))
            {
                kind.sizeMin = (*vehicles) >> lo.c_str();
                kind.sizeMax = (*vehicles) >> hi.c_str();
            }
        }
    }
    return models;
}

// Ray (o + t d) against triangle a, b, c: the distance t and barycentric
// coordinates, or false.
bool RayTriangle(Vector3Par o, Vector3Par d, Vector3Par a, Vector3Par b, Vector3Par c, float& t, float bary[3])
{
    const Vector3 e1 = b - a, e2 = c - a;
    const Vector3 p = d.CrossProduct(e2);
    const float det = e1 * p;
    if (std::fabs(det) < 1e-9f)
    {
        return false;
    }
    const float inv = 1 / det;
    const Vector3 s = o - a;
    const float u = (s * p) * inv;
    if (u < 0 || u > 1)
    {
        return false;
    }
    const Vector3 q = s.CrossProduct(e1);
    const float v = (d * q) * inv;
    if (v < 0 || u + v > 1)
    {
        return false;
    }
    t = (e2 * q) * inv;
    bary[0] = 1 - u - v, bary[1] = u, bary[2] = v;
    return true;
}

// The point of triangle a, b, c nearest `p` (barycentric), and its distance squared.
float NearestOnTriangle(Vector3Par p, Vector3Par a, Vector3Par b, Vector3Par c, float bary[3])
{
    // project onto the plane, then clamp into the triangle by its edges
    const Vector3 ab = b - a, ac = c - a, ap = p - a;
    const float d1 = ab * ap, d2 = ac * ap;
    if (d1 <= 0 && d2 <= 0)
    {
        bary[0] = 1, bary[1] = 0, bary[2] = 0;
        return p.Distance2(a);
    }
    const Vector3 bp = p - b;
    const float d3 = ab * bp, d4 = ac * bp;
    if (d3 >= 0 && d4 <= d3)
    {
        bary[0] = 0, bary[1] = 1, bary[2] = 0;
        return p.Distance2(b);
    }
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0 && d1 >= 0 && d3 <= 0)
    {
        const float v = d1 / (d1 - d3);
        bary[0] = 1 - v, bary[1] = v, bary[2] = 0;
        return p.Distance2(a + ab * v);
    }
    const Vector3 cp = p - c;
    const float d5 = ab * cp, d6 = ac * cp;
    if (d6 >= 0 && d5 <= d6)
    {
        bary[0] = 0, bary[1] = 0, bary[2] = 1;
        return p.Distance2(c);
    }
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0 && d2 >= 0 && d6 <= 0)
    {
        const float w = d2 / (d2 - d6);
        bary[0] = 1 - w, bary[1] = 0, bary[2] = w;
        return p.Distance2(a + ac * w);
    }
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0 && (d4 - d3) >= 0 && (d5 - d6) >= 0)
    {
        const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        bary[0] = 0, bary[1] = 1 - w, bary[2] = w;
        return p.Distance2(b + (c - b) * w);
    }
    const float denom = 1 / (va + vb + vc);
    const float v = vb * denom, w = vc * denom;
    bary[0] = 1 - v - w, bary[1] = v, bary[2] = w;
    return p.Distance2(a + ab * v + ac * w);
}

bool IsVisualLevel(const LODShape* shape, int level, int insideView)
{
    return level == insideView || shape->Resolution(level) < 900;
}
} // namespace

namespace
{

// A point being clipped: where it is on its body triangle, and in the stain's
// plane (s, t: across it, from its centre).
struct ClipPoint
{
    float bary[3];
    float s, t;
};

// Sutherland-Hodgman against one edge of the stain's square: keeps the side
// where sign * (axis coordinate) <= limit.
std::vector<ClipPoint> ClipEdge(const std::vector<ClipPoint>& in, bool alongS, float sign, float limit)
{
    std::vector<ClipPoint> out;
    const size_t n = in.size();
    for (size_t i = 0; i < n; i++)
    {
        const ClipPoint& a = in[i];
        const ClipPoint& b = in[(i + 1) % n];
        const float da = sign * (alongS ? a.s : a.t) - limit;
        const float db = sign * (alongS ? b.s : b.t) - limit;
        if (da <= 0)
        {
            out.push_back(a);
        }
        if ((da <= 0) != (db <= 0))
        {
            const float f = da / (da - db);
            ClipPoint c;
            for (int k = 0; k < 3; k++)
            {
                c.bary[k] = a.bary[k] + (b.bary[k] - a.bary[k]) * f;
            }
            c.s = a.s + (b.s - a.s) * f;
            c.t = a.t + (b.t - a.t) * f;
            out.push_back(c);
        }
    }
    return out;
}

Vector3 CornerPos(const Shape* body, const VertexIndex v[3], const float b[3])
{
    return body->Pos(v[0]) * b[0] + body->Pos(v[1]) * b[1] + body->Pos(v[2]) * b[2];
}

Vector3 TriangleNormal(const Shape* body, const VertexIndex v[3], bool flip)
{
    const Vector3 a = body->Pos(v[0]);
    Vector3 n = (body->Pos(v[1]) - a).CrossProduct(body->Pos(v[2]) - a);
    if (n.SquareSize() < 1e-14f)
    {
        return VUp;
    }
    n.Normalize();
    return flip ? -n : n;
}
} // namespace

bool HitDecals::AddDecal(Object& man, Vector3Par modelPos, Vector3Par modelDir, int kindIndex)
{
    const WoundKind& models = Models().kinds[kindIndex];
    // (blood off: no wounds; a vehicle's marks regardless)
    if ((kindIndex < 3 && !ENGINE_CONFIG.blood) || models.shapes.empty())
    {
        return false;
    }
    LODShapeWithShadow* lodShape = man.GetShape();
    if (!lodShape)
    {
        return false;
    }
    // (a soldier's own inside view among his visual LODs; a vehicle's outside ones alone)
    const Man* soldier = dyn_cast<Man>(&man);
    const int insideView = soldier ? soldier->Type()->_insideView : -1;

    // the stain's look: one of the textures, its size, its turn
    const int variant = toIntFloor(GRandGen.RandomValue() * models.shapes.size()) % int(models.shapes.size());
    const float half = 0.5f * (models.sizeMin + (models.sizeMax - models.sizeMin) * GRandGen.RandomValue());
    const float angle = GRandGen.RandomValue() * 2 * H_PI;
    const Shape* look = models.shapes[variant]->LevelOpaque(0);
    if (!look || look->NFaces() <= 0)
    {
        return false;
    }
    const Poly& lookFace = look->Face(look->BeginFaces());

    Decal decal;
    decal.kind = kindIndex;
    decal.born = Glob.time.toFloat();
    const Vector3 from = modelPos - modelDir * RayBack;
    for (int level = 0; level < lodShape->NLevels(); level++)
    {
        Shape* body = lodShape->Level(level);
        if (!body || body->NFaces() <= 0 || !IsVisualLevel(lodShape, level, insideView))
        {
            continue;
        }
        man.Animate(level); // the pose the bullet met

        // where the bullet went in: the first triangle along its line, or
        // the one nearest the hit facing the shot
        Corner hit;
        bool found = false;
        float bestT = 1e10f, nearestD2 = Square(0.3f);
        for (Offset o = body->BeginFaces(); o < body->EndFaces(); body->NextFace(o))
        {
            const Poly& face = body->Face(o);
            for (int k = 1; k + 1 < face.N(); k++)
            {
                const VertexIndex vi[3] = {face.GetVertex(0), face.GetVertex(k), face.GetVertex(k + 1)};
                const Vector3 a = body->Pos(vi[0]), b = body->Pos(vi[1]), c = body->Pos(vi[2]);
                const Vector3 n = (b - a).CrossProduct(c - a);
                float t, bary[3];
                if (RayTriangle(from, modelDir, a, b, c, t, bary) && t >= 0 && t <= RayBack + RayAhead && t < bestT)
                {
                    bestT = t, nearestD2 = 0, found = true;
                    std::copy_n(vi, 3, hit.vertex);
                    std::copy_n(bary, 3, hit.bary);
                    hit.flip = n * modelDir > 0; // the side the bullet came from is the outside
                }
                if (bestT >= 1e10f && n * modelDir < 0)
                {
                    const float d2 = NearestOnTriangle(modelPos, a, b, c, bary);
                    if (d2 < nearestD2)
                    {
                        nearestD2 = d2, found = true;
                        std::copy_n(vi, 3, hit.vertex);
                        std::copy_n(bary, 3, hit.bary);
                        hit.flip = false;
                    }
                }
            }
        }
        if (!found)
        {
            man.Deanimate(level);
            continue;
        }

        // the stain's plane there: its centre, normal and axes
        const Vector3 centre = CornerPos(body, hit.vertex, hit.bary);
        const Vector3 normal = TriangleNormal(body, hit.vertex, hit.flip);
        Vector3 side = std::fabs(normal.Y()) < 0.9f ? normal.CrossProduct(VUp) : normal.CrossProduct(VAside);
        side.Normalize();
        const Vector3 other = normal.CrossProduct(side);
        const Vector3 axisS = side * std::cos(angle) + other * std::sin(angle);
        const Vector3 axisT = normal.CrossProduct(axisS);

        // the body's triangles round it facing the same way, cut to the square
        LevelMesh levelMesh;
        levelMesh.level = level;
        std::vector<std::array<int, 3>> triangles;
        std::vector<std::pair<float, float>> uvs; // per corner
        for (Offset o = body->BeginFaces(); o < body->EndFaces() && triangles.size() < models.maxTriangles; body->NextFace(o))
        {
            const Poly& face = body->Face(o);
            for (int k = 1; k + 1 < face.N(); k++)
            {
                const VertexIndex vi[3] = {face.GetVertex(0), face.GetVertex(k), face.GetVertex(k + 1)};
                const Vector3 n = TriangleNormal(body, vi, hit.flip);
                if (n * normal < 0.05f)
                {
                    continue; // facing away (the back of a limb, another part)
                }
                std::vector<ClipPoint> poly(3);
                bool near = false;
                for (int c = 0; c < 3; c++)
                {
                    const Vector3 d = body->Pos(vi[c]) - centre;
                    poly[c].bary[0] = c == 0, poly[c].bary[1] = c == 1, poly[c].bary[2] = c == 2;
                    poly[c].s = d * axisS;
                    poly[c].t = d * axisT;
                    near = near || std::fabs(d * normal) < half;
                }
                if (!near)
                {
                    continue; // in front of or behind the stain
                }
                poly = ClipEdge(poly, true, 1, half);
                poly = ClipEdge(poly, true, -1, half);
                poly = ClipEdge(poly, false, 1, half);
                poly = ClipEdge(poly, false, -1, half);
                if (poly.size() < 3)
                {
                    continue;
                }
                const int base = int(levelMesh.corners.size());
                for (const ClipPoint& p : poly)
                {
                    Corner corner;
                    std::copy_n(vi, 3, corner.vertex);
                    std::copy_n(p.bary, 3, corner.bary);
                    corner.flip = hit.flip;
                    levelMesh.corners.push_back(corner);
                }
                for (size_t i = 1; i + 1 < poly.size(); i++)
                {
                    triangles.push_back({base, base + int(i), base + int(i) + 1});
                }
                // the texture laid flat over the square
                for (const ClipPoint& p : poly)
                {
                    uvs.push_back({p.s / (2 * half) + 0.5f, 0.5f - p.t / (2 * half)});
                }
            }
        }
        man.Deanimate(level);
        if (triangles.empty())
        {
            continue;
        }

        // its mesh: positions set when drawn
        Ref<LODShapeWithShadow> lShape = new LODShapeWithShadow();
        Shape* shape = new Shape;
        lShape->AddShape(shape, 0);
        const int nVertex = int(levelMesh.corners.size());
        shape->ReallocTable(nVertex);
        for (int i = 0; i < nVertex; i++)
        {
            shape->SetPos(i) = VZero;
            shape->SetClip(i, ClipAll);
            shape->SetNorm(i) = VUp;
            shape->SetUV(i, uvs[i].first, uvs[i].second);
        }
        shape->CalculateHints();
        lShape->CalculateHints();
        for (const auto& tri : triangles)
        {
            Poly face;
            face.Init();
            face.SetN(3);
            face.SetSpecial(lookFace.Special() | ClampU | ClampV);
            face.SetTexture(lookFace.GetTexture());
            face.Set(0, tri[0]);
            face.Set(1, tri[1]);
            face.Set(2, tri[2]);
            shape->AddFace(face);
        }
        shape->OrSpecial(look->Special());
        lShape->SetAutoCenter(false);
        lShape->CalculateMinMax(true);
        shape->FindSections();
        levelMesh.mesh = lShape;
        decal.levels.push_back(std::move(levelMesh));
    }
    if (decal.levels.empty())
    {
        return false;
    }
    if (_decals.size() >= MaxDecals)
    {
        _decals.erase(_decals.begin());
    }
    _decals.push_back(std::move(decal));
    return true;
}

void HitDecals::Add(Man& man, Vector3Par modelPos, Vector3Par modelDir)
{
    AddDecal(man, modelPos, modelDir, 0);
}

void HitDecals::AddMark(Object& vehicle, Vector3Par modelPos, Vector3Par modelDir, int kind)
{
    const bool added = AddDecal(vehicle, modelPos, modelDir, std::clamp(kind, 3, 6));
    if (std::getenv("GPDBG_MARKS"))
    {
        LOG_INFO(AI, "GPDBG mark kind {} models {} added {} at {:.2f} {:.2f} {:.2f}", kind, Models().kinds[std::clamp(kind, 3, 6)].shapes.size(), added, modelPos.X(), modelPos.Y(), modelPos.Z());
    }
}

void HitDecals::AddBlast(Man& man, Vector3Par modelBlast, float strength)
{
    if (!ENGINE_CONFIG.blood)
    {
        return;
    }
    LODShapeWithShadow* lodShape = man.GetShape();
    Shape* body = lodShape ? lodShape->Level(0) : nullptr;
    if (!body || body->NPos() <= 0)
    {
        return;
    }
    // the centre of his body as it is posed now
    man.Animate(0);
    Vector3 sum = VZero;
    for (int i = 0; i < body->NPos(); i++)
    {
        sum += body->Pos(i);
    }
    man.Deanimate(0);
    const Vector3 centre = sum / float(body->NPos());
    Vector3 toward = centre - modelBlast;
    if (toward.SquareSize() < 1e-4f)
    {
        toward = VForward;
    }
    toward.Normalize();

    // the burn, on the side facing the blast
    AddDecal(man, centre, toward, 1);

    // the shrapnel: lines from the blast to points over that side
    Vector3 across = std::fabs(toward.Y()) < 0.9f ? toward.CrossProduct(VUp) : toward.CrossProduct(VAside);
    across.Normalize();
    const Vector3 along = across.CrossProduct(toward);
    const int specks = 4 + toIntFloor(14 * std::clamp(strength, 0.0f, 1.0f));
    for (int i = 0; i < specks; i++)
    {
        const float a = (GRandGen.RandomValue() - 0.5f) * 0.6f, b = (GRandGen.RandomValue() - 0.5f) * 1.3f;
        const Vector3 target = centre + across * a + along * b;
        Vector3 dir = target - modelBlast;
        if (dir.SquareSize() < 1e-4f)
        {
            continue;
        }
        dir.Normalize();
        AddDecal(man, target, dir, 2);
    }
}

void HitDecals::Draw(Object& man, int level, const Matrix4& transform, const Matrix4& invTransform, float z2,
                     const LightList& lights, bool cockpit) const
{
    if (_decals.empty() || (!ENGINE_CONFIG.blood && dyn_cast<Man>(&man)))
    {
        return;
    }
    const Shape* body = man.GetShape()->LevelOpaque(level);
    const float lift = dyn_cast<Man>(&man) ? Lift : VehicleLift;
    const bool thermal = GEngine->ThermalScene();
    for (const Decal& decal : _decals)
    {
        // (a round's mark on a vehicle, in a thermal sight: hot when fresh,
        // cooling to a little over the hull's warmth; the owner 12-10)
        float markHeat = -1;
        if (thermal && decal.kind >= Scuff && decal.kind <= Soot)
        {
            const float own = man.ThermalHeat();
            const float age = std::max(0.0f, Glob.time.toFloat() - decal.born);
            const float fresh = EffectTuning::MarkHeatFresh[decal.kind - Scuff];
            markHeat = own + EffectTuning::MarkHeatResidual +
                       std::max(0.0f, fresh - own - EffectTuning::MarkHeatResidual) * std::exp(-age / EffectTuning::MarkCoolTime[decal.kind - Scuff]);
        }
        for (const LevelMesh& levelMesh : decal.levels)
        {
            if (levelMesh.level != level || !levelMesh.mesh)
            {
                continue;
            }
            Shape* shape = levelMesh.mesh->Level(0);
            bool inRange = shape->NPos() == int(levelMesh.corners.size());
            for (const Corner& c : levelMesh.corners)
            {
                for (VertexIndex v : c.vertex)
                {
                    inRange = inRange && v < body->NPos();
                }
            }
            if (!inRange)
            {
                continue;
            }
            // posed from the body as it is now; lifted along the body's smooth
            // normals, so the pieces cut from neighbouring triangles meet at
            // their shared edges (each triangle's own normal would part them)
            const bool smooth = body->NNorm() == body->NPos();
            for (int i = 0; i < shape->NPos(); i++)
            {
                const Corner& c = levelMesh.corners[i];
                const Vector3 flat = TriangleNormal(body, c.vertex, c.flip);
                Vector3 n = flat;
                if (smooth)
                {
                    n = body->Norm(c.vertex[0]) * c.bary[0] + body->Norm(c.vertex[1]) * c.bary[1] +
                        body->Norm(c.vertex[2]) * c.bary[2];
                    if (n.SquareSize() < 1e-12f)
                    {
                        n = flat;
                    }
                    n.Normalize();
                    if (n * flat < 0)
                    {
                        n = -n;
                    }
                }
                shape->SetPos(i) = CornerPos(body, c.vertex, c.bary) + n * lift;
                shape->SetNorm(i) = n;
            }
            levelMesh.mesh->CalculateMinMax(true);
            int spec = shape->Special();
            if (cockpit)
            {
                spec |= NoDropdown | FogDisabled;
            }
            shape->PrepareTextures(z2, spec);
            if (markHeat >= 0)
            {
                // (its mesh, posed anew each frame, has no vertex buffer: OverrideHeat
                // alone never reached it, and it showed cold, as black as it is painted)
                GEngine->SetFlatHeat(markHeat);
            }
            shape->Draw(&man, lights, ClipAll, spec, transform, invTransform);
            if (markHeat >= 0)
            {
                GEngine->SetFlatHeat(0);
            }
        }
    }
}
} // namespace Poseidon
