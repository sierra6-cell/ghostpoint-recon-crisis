#include "GhostReconVehicles.hpp"

#include <Poseidon/Asset/Formats/GhostRecon/GhostReconFormats.hpp>
#include <Poseidon/Asset/Formats/P3D/OdolToMlod.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <map>
#include <numeric>
#include <set>
#include <stdexcept>
#include <tuple>

namespace fs = std::filesystem;
namespace GR = Poseidon::Asset::Formats::GhostRecon;
namespace MLOD = Poseidon::Asset::Formats::MLOD;

namespace PoseidonTools::GhostReconVehicles
{
namespace
{
using GR::Vec3;
using Lod = MLOD::WriterLod;
using Lods = std::vector<Lod>;

constexpr float LodViewGunner = 1000;
constexpr float LodViewCargo = 1200;
constexpr float LodRoadway = 3e15f;
constexpr float LodLandContact = 2e15f;

Vec3 operator+(const Vec3& a, const Vec3& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
Vec3 operator-(const Vec3& a, const Vec3& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Dot(const Vec3& a, const Vec3& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
float Length(const Vec3& a)
{
    return std::sqrt(Dot(a, a));
}

// Ghost Recon's vehicles (X forward, Y left, Z up) in a model file's frame
// (front -Z, left +X, up +Y). It changes handedness: faces keep their corners'
// order, and the cross product of a face's edges points into the solid.
Vec3 ToFile(const Vec3& v)
{
    return {v.y, v.z, -v.x};
}
// A normal in that frame: a model file's point into the solid too (else it is
// lit from the wrong side)
Vec3 NormalToFile(const Vec3& v)
{
    return {-v.y, -v.z, v.x};
}

std::vector<uint8_t> ReadBytes(const fs::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        throw std::runtime_error("cannot open " + path.string());
    }
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(in), {});
}

std::string Lower(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool StartsWith(const std::string& s, const char* start)
{
    return s.rfind(start, 0) == 0;
}

struct Corner
{
    Vec3 p, n;
    float u = 0, v = 0;
};

// Puts a LOD together face by face. Points are shared within a part (faces with
// the same selections), so parts can move on their own.
class LodMaker
{
  public:
    explicit LodMaker(float resolution) { _lod.resolution = resolution; }

    using Weights = std::map<std::string, float>;

    int Point(const Vec3& p, const Weights& in, int flags = 0)
    {
        const auto key = std::make_tuple(std::lround(p.x * 2000), std::lround(p.y * 2000), std::lround(p.z * 2000), in);
        const auto [it, added] = _points.try_emplace(key, static_cast<int>(_lod.points.size()));
        if (added)
        {
            _lod.points.push_back({p.x, p.y, p.z, flags});
            for (const auto& [name, weight] : in)
            {
                _selections[name].points[it->second] = weight;
            }
        }
        return it->second;
    }
    void Face(const std::string& texture, const std::vector<Corner>& corners, const std::vector<std::string>& in,
              int flags = 0)
    {
        Weights weights;
        for (const std::string& name : in)
        {
            weights[name] = 1;
        }
        Face(texture, corners, in, std::vector<Weights>(corners.size(), weights), flags);
    }
    void Face(const std::string& texture, const std::vector<Corner>& corners, const std::vector<std::string>& in,
              const std::vector<Weights>& weights, int flags = 0)
    {
        MLOD::WriterFace face;
        face.texture = texture;
        face.flags = flags;
        for (size_t c = 0; c < corners.size(); c++)
        {
            const Vec3& n = corners[c].n;
            const auto key = std::make_tuple(std::lround(n.x * 1000), std::lround(n.y * 1000), std::lround(n.z * 1000));
            const auto [it, added] = _normals.try_emplace(key, static_cast<int>(_lod.normals.size()));
            if (added)
            {
                _lod.normals.push_back({n.x, n.y, n.z});
            }
            face.vertices.push_back({Point(corners[c].p, weights[c]), it->second, corners[c].u, corners[c].v});
        }
        for (const std::string& name : in)
        {
            _selections[name].faces.push_back(static_cast<int>(_lod.faces.size()));
        }
        _lod.faces.push_back(std::move(face));
    }
    void Property(const char* name, const char* value) { _lod.properties.push_back({name, value}); }

    // The faces of `from` that `take` takes (by number), each corner moved by
    // `move`, in the selections they were in (`keep`: those of them)
    void Copy(const Lod& from, const std::function<bool(size_t)>& take,
              const std::function<Vec3(const Vec3&, const std::vector<std::string>&)>& move,
              const std::function<bool(const std::string&)>& keep = nullptr)
    {
        for (size_t f = 0; f < from.faces.size(); f++)
        {
            if (!take(f))
            {
                continue;
            }
            std::vector<std::string> in;
            for (const auto& s : from.selections)
            {
                if (f < s.faces.size() && s.faces[f] && (!keep || keep(s.name)))
                {
                    in.push_back(s.name);
                }
            }
            std::vector<Corner> corners;
            std::vector<Weights> weights;
            for (const auto& v : from.faces[f].vertices)
            {
                const auto& p = from.points[v.point];
                const auto& n = from.normals[v.normal];
                corners.push_back({move({p.x, p.y, p.z}, in), {n.x, n.y, n.z}, v.u, v.v});
                Weights w;
                for (const auto& s : from.selections)
                {
                    if (v.point < static_cast<int>(s.pointWeights.size()) && s.pointWeights[v.point] > 0 &&
                        (!keep || keep(s.name)))
                    {
                        w[s.name] = s.pointWeights[v.point];
                    }
                }
                weights.push_back(std::move(w));
            }
            Face(from.faces[f].texture, corners, in, weights, from.faces[f].flags);
        }
    }

    // Someone's or something's place: a proxy, looking `yaw` degrees to the
    // left of forward
    void Proxy(const std::string& name, const Vec3& at, float yaw)
    {
        const float a = yaw * 3.14159265f / 180;
        // (its triangle: the place, 2 cm behind it, 5 cm over it)
        const Vec3 behind{-0.02f * std::sin(a), 0, 0.02f * std::cos(a)};
        const Vec3 n{std::cos(a), 0, std::sin(a)};
        Face("", {{at, n}, {at + behind, n}, {at + Vec3{0, 0.05f, 0}, n}}, {"proxy:" + name});
    }

    Lod Finish()
    {
        for (const auto& [name, s] : _selections)
        {
            MLOD::WriterSelection out;
            out.name = name;
            out.pointWeights.assign(_lod.points.size(), 0.0f);
            out.faces.assign(_lod.faces.size(), false);
            for (const auto& [p, weight] : s.points)
            {
                out.pointWeights[p] = weight;
            }
            for (int f : s.faces)
            {
                out.faces[f] = true;
            }
            _lod.selections.push_back(std::move(out));
        }
        return std::move(_lod);
    }

  private:
    struct Selection
    {
        std::map<int, float> points;
        std::vector<int> faces;
    };
    Lod _lod;
    std::map<std::tuple<long, long, long, Weights>, int> _points;
    std::map<std::tuple<long, long, long>, int> _normals;
    std::map<std::string, Selection> _selections;
};

// A geometry LOD's convex parts, each a component of its own
class Solids
{
  public:
    explicit Solids(float resolution) : _maker(resolution) {}

    // Between two rings of as many corners, one over the other (each convex)
    void Between(const std::vector<Vec3>& low, const std::vector<Vec3>& high, const std::vector<std::string>& in = {})
    {
        char number[16];
        std::snprintf(number, sizeof(number), "Component%02d", ++_count);
        std::vector<std::string> selections = in;
        selections.push_back(number);
        Vec3 centre{};
        for (size_t i = 0; i < low.size(); i++)
        {
            centre = centre + low[i] + high[i];
        }
        const float n = 2.0f * low.size();
        centre = {centre.x / n, centre.y / n, centre.z / n};
        auto face = [&](std::vector<Vec3> ring)
        {
            Vec3 normal = Cross(ring[1] - ring[0], ring[2] - ring[0]);
            if (const float l = Length(normal); l > 1e-6f)
            {
                normal = {normal.x / l, normal.y / l, normal.z / l};
            }
            if (Dot(normal, ring[0] - centre) > 0) // (into the solid: ToFile)
            {
                std::reverse(ring.begin(), ring.end());
            }
            else
            {
                normal = {-normal.x, -normal.y, -normal.z};
            }
            for (size_t i = 1; i + 1 < ring.size(); i++)
            {
                _maker.Face("", {{ring[0], normal}, {ring[i], normal}, {ring[i + 1], normal}}, selections);
            }
        };
        face(low);
        face(high);
        for (size_t i = 0; i < low.size(); i++)
        {
            const size_t j = (i + 1) % low.size();
            face({low[i], low[j], high[j], high[i]});
        }
    }
    void Box(const Vec3& lo, const Vec3& hi, const std::vector<std::string>& in = {})
    {
        Between({{lo.x, lo.y, lo.z}, {hi.x, lo.y, lo.z}, {hi.x, lo.y, hi.z}, {lo.x, lo.y, hi.z}},
                {{lo.x, hi.y, lo.z}, {hi.x, hi.y, lo.z}, {hi.x, hi.y, hi.z}, {lo.x, hi.y, hi.z}}, in);
    }
    LodMaker& Maker() { return _maker; }
    Lod Finish() { return _maker.Finish(); }

  private:
    LodMaker _maker;
    int _count = 0;
};

// The geometry LOD with its mass, the fire geometry and the view geometry the
// same shapes (unless given)
void AddGeometries(Lods& lods, Lod geometry, float mass, const Lod* fire = nullptr)
{
    Lod other = fire ? *fire : geometry;
    geometry.resolution = MLOD::LodGeometry;
    geometry.mass.assign(geometry.points.size(), mass / geometry.points.size());
    lods.push_back(std::move(geometry));
    other.resolution = MLOD::LodFireGeometry;
    lods.push_back(other);
    other.resolution = MLOD::LodViewGeometry;
    lods.push_back(std::move(other));
}

Lod Memory(const std::vector<std::pair<std::string, Vec3>>& points)
{
    LodMaker maker(MLOD::LodMemory);
    for (const auto& [name, p] : points)
    {
        maker.Point(p, {{name, 1.0f}});
    }
    return maker.Finish();
}

void Write(const Context& context, const char* name, const Lods& lods)
{
    const auto bytes = MLOD::WriteMlod(lods);
    std::ofstream out(context.data3d / (std::string(name) + ".p3d"), std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!out)
    {
        throw std::runtime_error(std::string("cannot write ") + name + ".p3d");
    }
    std::cout << "  " << name << ".p3d: " << lods.front().faces.size() << " faces, " << lods.size() << " LODs"
              << std::endl;
}

// One of Ghost Recon's vehicles, its objects placed, in the file's frame
struct Vehicle
{
    fs::path file;
    GR::Model model;
    std::vector<GR::Placement> placements;

    explicit Vehicle(const fs::path& path) : file(path)
    {
        const auto data = ReadBytes(path);
        size_t objects = 0;
        model = GR::ReadPob(data, &objects);
        placements = GR::ReadPobPlacements(data, objects);
    }

    const GR::Placement* Find(const char* part) const
    {
        for (const auto& p : placements)
        {
            if (p.name.find(part) != std::string::npos)
            {
                return &p;
            }
        }
        return nullptr;
    }

    // The faces of every object `part` gives selections for (false: left out),
    // moved by `shift`; those of see-through textures last (`fromInside`: these
    // clearer, for one who looks out through them)
    void Faces(LodMaker& maker, const Context& context, const Vec3& shift,
               const std::function<bool(const std::string& object, const GR::Mesh&, std::vector<std::string>&)>& part,
               bool fromInside = false) const
    {
        for (const bool clear : {false, true})
        {
            for (const auto& place : placements)
            {
                for (const auto& object : model.objects)
                {
                    if (object.name != place.name)
                    {
                        continue;
                    }
                    for (const auto& mesh : object.meshes)
                    {
                        const bool textured =
                            mesh.textureIndex >= 0 && mesh.textureIndex < static_cast<int>(model.textures.size());
                        std::vector<std::string> in;
                        // (untextured: Ghost Recon's own shadow and collision shapes)
                        if (!textured || !part(object.name, mesh, in))
                        {
                            continue;
                        }
                        const std::string& name = model.textures[mesh.textureIndex].name;
                        if ((Lower(name).find("trans") != std::string::npos) != clear)
                        {
                            continue;
                        }
                        const std::string texture =
                            clear && fromInside ? context.clearGlass(file, name) : context.texture(file, name, false);
                        for (const auto& f : mesh.faces)
                        {
                            std::vector<Corner> corners;
                            for (int c = 0; c < 3; c++)
                            {
                                corners.push_back({ToFile(place.Apply(object.positions[f.position[c]])) + shift,
                                                   NormalToFile(place.Turn(mesh.normals[f.corner[c]])),
                                                   mesh.uvs[f.corner[c]].x, mesh.uvs[f.corner[c]].y});
                            }
                            maker.Face(texture, corners, in);
                        }
                    }
                }
            }
        }
    }
};

const Lod* FindLod(const Lods& lods, float resolution)
{
    for (const Lod& lod : lods)
    {
        if (std::fabs(lod.resolution - resolution) < resolution * 0.01f)
        {
            return &lod;
        }
    }
    return nullptr;
}

Lod::Point* NamedPoint(Lod& lod, const char* name)
{
    for (const auto& s : lod.selections)
    {
        for (size_t p = 0; Lower(s.name) == name && p < s.pointWeights.size(); p++)
        {
            if (s.pointWeights[p] > 0)
            {
                return &lod.points[p];
            }
        }
    }
    return nullptr;
}

// One more named point of a memory LOD, in every selection of `names`
void AddPoint(Lod& lod, const Vec3& at, const std::vector<std::string>& names)
{
    lod.points.push_back({at.x, at.y, at.z, 0});
    for (const std::string& name : names)
    {
        if (std::none_of(lod.selections.begin(), lod.selections.end(),
                         [&](const MLOD::WriterSelection& s) { return s.name == name; }))
        {
            MLOD::WriterSelection added;
            added.name = name;
            added.faces.assign(lod.faces.size(), false);
            lod.selections.push_back(std::move(added));
        }
    }
    for (MLOD::WriterSelection& s : lod.selections)
    {
        s.pointWeights.resize(lod.points.size(), 0.0f);
        if (std::find(names.begin(), names.end(), s.name) != names.end())
        {
            s.pointWeights.back() = 1;
        }
    }
}

// Which piece each face belongs to, faces that share points one piece: the
// pieces' faces
std::vector<std::vector<size_t>> Pieces(const Lod& lod)
{
    std::vector<int> parent(lod.points.size());
    std::iota(parent.begin(), parent.end(), 0);
    auto root = [&](int p)
    {
        while (parent[p] != p)
        {
            p = parent[p] = parent[parent[p]];
        }
        return p;
    };
    for (const auto& face : lod.faces)
    {
        for (const auto& v : face.vertices)
        {
            parent[root(v.point)] = root(face.vertices[0].point);
        }
    }
    std::map<int, std::vector<size_t>> pieces;
    for (size_t f = 0; f < lod.faces.size(); f++)
    {
        pieces[root(lod.faces[f].vertices[0].point)].push_back(f);
    }
    std::vector<std::vector<size_t>> out;
    for (auto& [first, faces] : pieces)
    {
        out.push_back(std::move(faces));
    }
    return out;
}

// Moves every point of a LOD (its selections by point)
void MovePoints(Lod& lod, const std::function<Vec3(const Vec3&, const std::function<bool(const char*)>&)>& move)
{
    for (size_t i = 0; i < lod.points.size(); i++)
    {
        auto in = [&](const char* start)
        {
            return std::any_of(lod.selections.begin(), lod.selections.end(), [&](const MLOD::WriterSelection& s)
                               { return StartsWith(Lower(s.name), start) && s.pointWeights[i] > 0; });
        };
        auto& p = lod.points[i];
        const Vec3 to = move({p.x, p.y, p.z}, in);
        p.x = to.x, p.y = to.y, p.z = to.z;
    }
}

bool Missing(const char* label, const std::vector<fs::path>& files)
{
    for (const fs::path& file : files)
    {
        if (!fs::exists(file))
        {
            std::cerr << "  warning: no " << file.filename().string() << ", " << label << " left out" << std::endl;
            return true;
        }
    }
    return false;
}

// --- the ships, out of the levels ------------------------------------------------

// What stands in a box of a level (`lo` to `hi`, its frame), its middle at
// (`cx`, `cy`) and its bow toward the level's -Y, in the file's frame
struct LevelPart
{
    fs::path file;
    GR::Model model;
    Vec3 lo, hi;
    float cx, cy;

    Vec3 Place(const Vec3& v) const { return {v.x - cx, v.z, v.y - cy}; }

    void Faces(LodMaker& maker, const Context& context,
               const std::function<bool(const std::string& texture, const std::array<Vec3, 3>& placed)>& take,
               bool mirrorBelowWater) const
    {
        auto inside = [&](const Vec3& p)
        { return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z; };
        for (const bool clear : {false, true})
        {
            for (const auto& object : model.objects)
            {
                for (const auto& mesh : object.meshes)
                {
                    if (mesh.textureIndex < 0 || mesh.textureIndex >= static_cast<int>(model.textures.size()))
                    {
                        continue;
                    }
                    const std::string name = Lower(model.textures[mesh.textureIndex].name);
                    const bool cutout = name.find("rail") != std::string::npos ||
                                        name.find("antenna") != std::string::npos ||
                                        name.find("tower") != std::string::npos;
                    if (cutout != clear)
                    {
                        continue;
                    }
                    std::string texture;
                    for (const auto& f : mesh.faces)
                    {
                        std::array<Vec3, 3> placed;
                        bool all = true;
                        for (int c = 0; c < 3; c++)
                        {
                            all = all && inside(object.positions[f.position[c]]);
                            placed[c] = Place(object.positions[f.position[c]]);
                        }
                        if (!all || !take(name, placed))
                        {
                            continue;
                        }
                        if (texture.empty())
                        {
                            texture = context.texture(file, model.textures[mesh.textureIndex].name, cutout);
                        }
                        std::vector<Corner> corners;
                        for (int c = 0; c < 3; c++)
                        {
                            const Vec3 n = Place(mesh.normals[f.corner[c]] + Vec3{cx, cy, 0});
                            corners.push_back({placed[c], {-n.x, -n.y, -n.z},
                                               mesh.uvs[f.corner[c]].x, mesh.uvs[f.corner[c]].y});
                        }
                        maker.Face(texture, corners, {});
                        // (its hull under the water is there on the side away from the quay only)
                        if (mirrorBelowWater && std::max({placed[0].y, placed[1].y, placed[2].y}) < 0.05f &&
                            std::min({placed[0].x, placed[1].x, placed[2].x}) >= -0.2f)
                        {
                            for (Corner& c : corners)
                            {
                                c.p.x = -c.p.x;
                                c.n.x = -c.n.x;
                            }
                            std::reverse(corners.begin(), corners.end());
                            maker.Face(texture, corners, {});
                        }
                    }
                }
            }
        }
    }
};

LevelPart ReadLevelPart(const fs::path& file, const Vec3& lo, const Vec3& hi, float cx, float cy)
{
    return {file, GR::ReadMapRooms(ReadBytes(file)), lo, hi, cx, cy};
}

// A ring of a hull's outline at a height: both sides' half width at `z0` and `z1`
std::vector<Vec3> HullRing(float z0, float w0, float z1, float w1, float y)
{
    return {{-w0, y, z0}, {w0, y, z0}, {w1, y, z1}, {-w1, y, z1}};
}

// A flat, textured, walked-on rectangle's or slope's corners (a ring), seen from
// above, and the same as a roadway face
void Plank(LodMaker& visual, LodMaker& road, const std::string& texture, std::array<Vec3, 4> ring, float thickness,
           float metres)
{
    Vec3 n = Cross(ring[1] - ring[0], ring[2] - ring[0]);
    if (n.y > 0) // (a face's edges' cross product points into the solid: ToFile)
    {
        std::swap(ring[1], ring[3]);
        n = {-n.x, -n.y, -n.z};
    }
    const float l = Length(n);
    const Vec3 up{-n.x / l, -n.y / l, -n.z / l};
    // (`out`: of the solid; the normals point into it)
    auto corner = [&](const Vec3& p, const Vec3& out, float u, float v)
    { return Corner{p, {-out.x, -out.y, -out.z}, u, v}; };
    std::vector<Corner> top;
    for (const Vec3& p : ring)
    {
        top.push_back(corner(p, up, p.x / metres, p.z / metres));
    }
    visual.Face(texture, top, {});
    road.Face(texture, top, {});
    std::vector<Corner> below;
    for (int i = 3; i >= 0; i--)
    {
        below.push_back(corner(ring[i] - Vec3{0, thickness, 0}, {0, -1, 0}, ring[i].x / metres, ring[i].z / metres));
    }
    visual.Face(texture, below, {});
    for (int i = 0; i < 4; i++)
    {
        const Vec3 a = ring[i], b = ring[(i + 1) % 4], down{0, thickness, 0};
        const float w = Length(b - a) / metres, h = thickness / metres;
        Vec3 side = Cross(b - a, down);
        const float s = std::max(Length(side), 1e-6f);
        side = {side.x / s, side.y / s, side.z / s};
        Vec3 middle{};
        for (const Vec3& p : ring)
        {
            middle = middle + Vec3{p.x / 4, p.y / 4, p.z / 4};
        }
        if (Dot(side, a - middle) < 0)
        {
            side = {-side.x, -side.y, -side.z};
        }
        visual.Face(
            texture,
            {corner(b, side, w, 0), corner(a, side, 0, 0), corner(a - down, side, 0, h), corner(b - down, side, w, h)},
            {});
    }
}
} // namespace

bool BuildRubberBoat(const Context& context)
{
    const fs::path file = context.grDir / "Mods" / "Mp2" / "Model" / "v_crrc.pob";
    if (Missing("the rubber boat", {file}))
    {
        return false;
    }
    const Vehicle boat(file);
    // six men on the tubes, three a side, looking in and forward, and the
    // coxswain on the left tube by the motor (its tiller to his right), sitting
    // as the Ural's co-driver does: his hips 1.14 m over his place
    auto crew = [](LodMaker& maker)
    {
        maker.Proxy("pbrdriver.01", {0.80f, -0.52f, 1.30f}, 0);
        const float along[] = {-1.25f, -0.45f, 0.35f};
        for (int i = 0; i < 3; i++)
        {
            maker.Proxy("cargo.0" + std::to_string(2 * i + 1), {0.80f, 0.02f, along[i]}, -65);
            maker.Proxy("cargo.0" + std::to_string(2 * i + 2), {-0.80f, 0.02f, along[i]}, 65);
        }
    };
    Lods lods;
    for (const float resolution : {1.0f, 4.0f, MLOD::LodViewPilot, LodViewCargo})
    {
        LodMaker maker(resolution);
        boat.Faces(maker, context, {},
                   [](const std::string&, const GR::Mesh&, std::vector<std::string>&) { return true; });
        crew(maker);
        if (resolution == 1.0f)
        {
            maker.Property("lodnoshadow", "1");
        }
        lods.push_back(maker.Finish());
    }
    // its hull, one piece to run into things with; to be shot at, its tubes, bow,
    // floor and motor (the men between them)
    Solids solid(MLOD::LodGeometry);
    solid.Between(HullRing(-1.75f, 0.55f, 2.0f, 0.75f, -0.15f), HullRing(-2.35f, 0.75f, 2.3f, 1.1f, 0.35f));
    Solids fire(MLOD::LodFireGeometry);
    fire.Box({0.72f, -0.05f, -1.4f}, {1.15f, 0.36f, 2.3f});
    fire.Box({-1.15f, -0.05f, -1.4f}, {-0.72f, 0.36f, 2.3f});
    fire.Between(HullRing(-2.3f, 0.6f, -1.4f, 1.1f, 0.0f), HullRing(-2.35f, 0.6f, -1.4f, 1.1f, 0.42f));
    fire.Box({-0.72f, -0.15f, -1.4f}, {0.72f, 0.03f, 1.9f});
    fire.Box({-0.2f, 0.1f, 1.25f}, {0.2f, 0.88f, 1.98f});
    const Lod fireLod = fire.Finish();
    AddGeometries(lods, solid.Finish(), 700, &fireLod);
    // (what floats and what grounds: its bottom, 18 points, a little under the
    // tubes' own: the boat floats with these 20 cm deep, the water then 10 cm
    // below the floor and not over it)
    LodMaker contact(LodLandContact);
    for (int i = 0; i < 6; i++)
    {
        for (const float side : {-0.6f, 0.0f, 0.6f})
        {
            contact.Point({side, side == 0 ? -0.33f : -0.27f, -1.7f + 0.7f * i}, {{"contact", 1.0f}});
        }
    }
    lods.push_back(contact.Finish());
    lods.push_back(Memory({{"pos driver", {1.9f, -0.1f, 1.3f}},
                           {"pos cargo", {1.9f, -0.1f, -0.4f}},
                           {"pos cargo", {-1.9f, -0.1f, -0.4f}},
                           {"zamerny", {0, 0.3f, 0}},
                           {"doplnovani", {1.4f, 0.2f, 0.8f}},
                           {"doplnovani2", {2.6f, 0.2f, 0.8f}}}));
    Write(context, "gr_crrc", lods);
    return true;
}

// The T-62: Ghost Recon's hull, turret and gun on the stock T-55's wheels and
// tracks (each wheel moved to where the T-62's is), with its crew, its inside
// and its shapes to hit. Both are life size, their turrets at the same place.
bool BuildT62(const Context& context)
{
    const fs::path file = context.grDir / "Mods" / "Mp2" / "Model" / "v_t62.pob", stock = context.data3d / "t55.p3d";
    if (Missing("the T-62", {file, stock}))
    {
        return false;
    }
    const Vehicle tank(file);
    Lods lods = MLOD::OdolToMlod(stock.string());
    // Ghost Recon's origin in the stock model's frame (whose middle is off to a side)
    const Vec3 shift{-0.711f, -1.04f, 1.30f};
    // along the hull: the stock running gear's ends and wheels, and the T-62's
    static const std::array<std::pair<float, float>, 9> along{{{-2.03f, -2.12f},
                                                               {-1.62f, -1.705f},
                                                               {-0.835f, -0.825f},
                                                               {0.295f, 0.195f},
                                                               {1.315f, 1.305f},
                                                               {2.305f, 2.585f},
                                                               {3.31f, 3.785f},
                                                               {4.23f, 4.585f},
                                                               {4.62f, 5.02f}}};
    auto stretch = [](float z)
    {
        size_t i = 1;
        while (i + 1 < along.size() && z > along[i].first)
        {
            i++;
        }
        const auto& a = along[i - 1];
        const auto& b = along[i];
        return a.second + (z - a.first) * (b.second - a.second) / (b.first - a.first);
    };
    // (a wheel keeps its shape: moved as its middle is)
    auto wheel = [](const std::string& name) -> const std::pair<float, float>*
    {
        const std::string n = Lower(name);
        if (n == "koll1" || n == "kolp1")
        {
            return &along[1];
        }
        if (n == "koll2" || n == "kolp2")
        {
            return &along[7];
        }
        if ((StartsWith(n, "kolol") || StartsWith(n, "kolop")) && n.size() == 6 && n[5] >= '1' && n[5] <= '5')
        {
            return &along[n[5] - '1' + 2];
        }
        return nullptr;
    };
    auto runningGear = [&](const std::string& name)
    { return wheel(name) || StartsWith(Lower(name), "pasoffset") || StartsWith(Lower(name), "podkolo"); };

    const GR::GeometryObject* gun = nullptr;
    const GR::Placement* gunPlace = tank.Find("<maingun>");
    for (const auto& object : tank.model.objects)
    {
        gun = gunPlace && object.name == gunPlace->name ? &object : gun;
    }
    if (!gun)
    {
        std::cerr << "  warning: no gun in v_t62.pob, the T-62 left out" << std::endl;
        return false;
    }
    const Vec3 pivot = ToFile(gunPlace->position) + shift;
    Vec3 tip{0, 0, FLT_MAX};
    for (const auto& p : gun->positions)
    {
        tip.z = std::min(tip.z, (ToFile(gunPlace->Apply(p)) + shift).z);
    }
    int tips = 0;
    for (const auto& p : gun->positions)
    {
        const Vec3 at = ToFile(gunPlace->Apply(p)) + shift;
        if (at.z < tip.z + 0.05f)
        {
            tip.x += at.x, tip.y += at.y, tips++;
        }
    }
    tip.x /= tips, tip.y /= tips;

    Lods out;
    for (Lod& lod : lods)
    {
        if (lod.resolution < 900)
        {
            // (Ghost Recon's one detail for all of them)
            LodMaker maker(lod.resolution);
            tank.Faces(maker, context, shift,
                       [](const std::string& object, const GR::Mesh&, std::vector<std::string>& in)
                       {
                           if (object.find("<turret>") != std::string::npos)
                           {
                               in = {"otocvez"};
                           }
                           else if (object.find("<maingun>") != std::string::npos)
                           {
                               in = {"otocvez", "otochlaven"};
                           }
                           return object.find("track>") == std::string::npos;
                       });
            auto in = [&](size_t f, const std::function<bool(const std::string&)>& name)
            {
                return std::any_of(lod.selections.begin(), lod.selections.end(), [&](const MLOD::WriterSelection& s)
                                   { return f < s.faces.size() && s.faces[f] && name(s.name); });
            };
            maker.Copy(
                lod, [&](size_t f) { return in(f, runningGear); },
                [&](const Vec3& p, const std::vector<std::string>& names)
                {
                    for (const std::string& name : names)
                    {
                        if (const auto* w = wheel(name))
                        {
                            return Vec3{p.x, p.y, p.z + w->second - w->first};
                        }
                    }
                    return Vec3{p.x, p.y, stretch(p.z)};
                },
                runningGear);
            // the crew's places, the flag's, the coaxial gun's flash and the headlight's glow
            maker.Copy(
                lod,
                [&](size_t f)
                {
                    return in(f, [](const std::string& name)
                              { return StartsWith(name, "proxy:") || name == "zasleh" || name == "l svetlo"; });
                },
                [](const Vec3& p, const std::vector<std::string>& names)
                {
                    const bool commander = std::any_of(names.begin(), names.end(), [](const std::string& name)
                                                       { return name.find("commanderout") != std::string::npos; });
                    const bool driver = std::any_of(names.begin(), names.end(), [](const std::string& name)
                                                    { return name.find("driverout") != std::string::npos; });
                    // (its cupola higher than the T-55's, and its deck at the driver's hatch)
                    return Vec3{p.x, p.y + (commander ? 0.14f : driver ? 0.32f : 0.0f), p.z};
                });
            Lod made = maker.Finish();
            made.properties = lod.properties;
            out.push_back(std::move(made));
            continue;
        }
        if (lod.resolution < 2000)
        {
            out.push_back(lod); // (from inside: the T-55's)
            continue;
        }
        if (std::fabs(lod.resolution - MLOD::LodMemory) < 1e13f)
        {
            auto set = [&](const char* name, const Vec3& to)
            {
                if (Lod::Point* p = NamedPoint(lod, name))
                {
                    p->x = to.x, p->y = to.y, p->z = to.z;
                }
                else
                {
                    std::cerr << "  warning: no " << name << " in t55.p3d" << std::endl;
                }
            };
            set("osahlavne", pivot);
            set("usti hlavne", tip);
            set("konec hlavne", tip + Vec3{0, 0, 1.035f});
            out.push_back(lod);
            continue;
        }
        // the shapes to hit and to run into, and what stands on the ground: the
        // hull drawn out as the running gear, the barrel to its muzzle
        MovePoints(lod,
                   [&](const Vec3& p, const std::function<bool(const char*)>& in)
                   {
                       if (in("otochlaven") || in("gun"))
                       {
                           return Vec3{p.x, p.y + pivot.y + 0.529f, p.z < -1 ? tip.z + (p.z + 4.27f) * 0.9f : p.z};
                       }
                       return in("otocvez") || in("otocvelitele") || in("turet") ? p : Vec3{p.x, p.y, stretch(p.z)};
                   });
        out.push_back(lod);
    }
    Write(context, "gr_t62", out);
    return true;
}

// The MH-60K: Ghost Recon's fuselage, tanks and refuelling probe, from outside
// and from inside, with the UH-60's rotors, instruments, seats in the back,
// crew and named points; its own two crewmen, part of the model, left out for
// real ones, and its left minigun, levelled, on a turret of its own.
namespace
{
constexpr int GunTexture = 2048;

// Black metal, a little uneven
std::vector<uint8_t> BlackMetal(int size)
{
    std::vector<uint8_t> rgba(static_cast<size_t>(size) * size * 4, 255);
    uint32_t state = 12345;
    for (size_t i = 0; i < rgba.size(); i += 4)
    {
        state = state * 1664525 + 1013904223;
        rgba[i] = rgba[i + 1] = rgba[i + 2] = static_cast<uint8_t>(27 + (state >> 24) % 6);
    }
    return rgba;
}

// The faces `guns` of `lod` laid out anew on `texture`: each side of each piece
// flat on it, none over another, all to one scale. The guns are alike, left and
// right, however each is turned: the right one's faces (-X) take the places of
// their left twins, the same in shape and in where they lay on the old texture.
// Which is whose: a right face's corner `v` is its left one's At(v, corners).
struct Twin
{
    size_t left;
    int turn;
    bool back;
    size_t At(size_t v, size_t corners) const
    {
        const int n = static_cast<int>(corners), k = static_cast<int>(v);
        return static_cast<size_t>((turn + (back ? -k : k) + n) % n);
    }
};
std::map<size_t, Twin> LayOutAnew(Lod& lod, const std::vector<size_t>& guns, const std::string& texture)
{
    auto at = [&](size_t f, size_t v) -> const Lod::Point& { return lod.points[lod.faces[f].vertices[v].point]; };
    auto middle = [&](size_t f)
    {
        Vec3 sum{0, 0, 0};
        const size_t n = lod.faces[f].vertices.size();
        for (size_t v = 0; v < n; v++)
        {
            sum = sum + Vec3{at(f, v).x, at(f, v).y, at(f, v).z};
        }
        return Vec3{sum.x / n, sum.y / n, sum.z / n};
    };
    // (how unlike two faces are, corner `v` of the one on corner (turn ± v) of the other)
    auto corner = [&](size_t f, int turn, bool back, size_t v)
    {
        const int n = static_cast<int>(lod.faces[f].vertices.size()), k = static_cast<int>(v);
        return static_cast<size_t>((turn + (back ? -k : k) + n) % n);
    };
    auto unlike = [&](size_t f, size_t g, int turn, bool back)
    {
        const size_t n = lod.faces[f].vertices.size();
        float sides = 0, off = 0;
        auto edge = [&](size_t face, size_t a, size_t b)
        {
            return std::hypot(at(face, a).x - at(face, b).x, at(face, a).y - at(face, b).y,
                              at(face, a).z - at(face, b).z);
        };
        for (size_t v = 0; v < n; v++)
        {
            const size_t next = (v + 1) % n, w = corner(g, turn, back, v);
            sides = std::max(sides, std::fabs(edge(f, v, next) - edge(g, w, corner(g, turn, back, next))));
            const auto &a = lod.faces[f].vertices[v], &b = lod.faces[g].vertices[w];
            off = std::max(off, std::hypot(a.u - b.u, a.v - b.v));
        }
        return sides + off;
    };
    struct Match
    {
        float cost;
        size_t right, left;
        int turn;
        bool back;
    };
    std::vector<Match> matches;
    for (size_t f : guns)
    {
        for (size_t g : guns)
        {
            const size_t n = lod.faces[f].vertices.size();
            if (middle(f).x > 0 || middle(g).x < 0 || lod.faces[g].vertices.size() != n)
            {
                continue;
            }
            Match best{0.1f, f, g, -1, false};
            for (int turn = 0; turn < static_cast<int>(n); turn++)
            {
                for (const bool back : {false, true})
                {
                    if (const float cost = unlike(f, g, turn, back); cost < best.cost)
                    {
                        best = {cost, f, g, turn, back};
                    }
                }
            }
            if (best.turn >= 0)
            {
                matches.push_back(best);
            }
        }
    }
    std::sort(matches.begin(), matches.end(), [](const Match& a, const Match& b) { return a.cost < b.cost; });
    std::map<size_t, Match> twin;
    std::set<size_t> taken;
    for (const int round : {0, 1}) // (each left face once; then what is over)
    {
        for (const Match& m : matches)
        {
            if (!twin.count(m.right) && (round || !taken.count(m.left)))
            {
                twin.emplace(m.right, m), taken.insert(m.left);
            }
        }
    }
    std::vector<size_t> own;
    for (size_t f : guns)
    {
        if (!twin.count(f))
        {
            own.push_back(f);
        }
    }
    // the sides: faces that share an edge's points and look about the same way
    std::map<size_t, Vec3> looks; // (out of the solid: ToFile; as long as twice the face's area)
    for (size_t f : own)
    {
        auto p = [&](size_t v) { return Vec3{at(f, v).x, at(f, v).y, at(f, v).z}; };
        Vec3 sum{0, 0, 0};
        for (size_t v = 2; v < lod.faces[f].vertices.size(); v++)
        {
            sum = sum + Cross(p(v) - p(0), p(v - 1) - p(0));
        }
        looks[f] = sum;
    }
    auto alike = [&](size_t f, size_t g)
    {
        const float size = Length(looks[f]) * Length(looks[g]);
        return size < 1e-12f || Dot(looks[f], looks[g]) > 0.87f * size; // (within 30 degrees)
    };
    using Key = std::tuple<long, long, long>;
    auto key = [&](size_t f, size_t v)
    { return Key{std::lround(at(f, v).x * 2000), std::lround(at(f, v).y * 2000), std::lround(at(f, v).z * 2000)}; };
    struct Side
    {
        std::vector<size_t> faces;
        float u0 = 1e9f, v0 = 1e9f, u1 = -1e9f, v1 = -1e9f, x = 0, y = 0;
        Vec3 across, down;
    };
    std::vector<Side> sides;
    std::set<size_t> done;
    auto flat = [&](const Side& side, size_t f, size_t v)
    {
        const Vec3 p{at(f, v).x, at(f, v).y, at(f, v).z};
        return std::pair{Dot(p, side.across), Dot(p, side.down)};
    };
    auto measure = [&](Side& side)
    {
        side.u0 = side.v0 = 1e9f, side.u1 = side.v1 = -1e9f;
        for (size_t f : side.faces)
        {
            for (size_t v = 0; v < lod.faces[f].vertices.size(); v++)
            {
                const auto [u, w] = flat(side, f, v);
                side.u0 = std::min(side.u0, u), side.u1 = std::max(side.u1, u);
                side.v0 = std::min(side.v0, w), side.v1 = std::max(side.v1, w);
            }
        }
    };
    for (size_t first : own)
    {
        if (!done.insert(first).second)
        {
            continue;
        }
        Side side;
        side.faces.push_back(first);
        for (size_t i = 0; i < side.faces.size(); i++)
        {
            const size_t f = side.faces[i];
            for (size_t g : own)
            {
                if (done.count(g) || !alike(first, g))
                {
                    continue;
                }
                int shared = 0;
                for (size_t v = 0; v < lod.faces[f].vertices.size(); v++)
                {
                    for (size_t w = 0; w < lod.faces[g].vertices.size(); w++)
                    {
                        shared += key(f, v) == key(g, w);
                    }
                }
                if (shared >= 2)
                {
                    done.insert(g);
                    side.faces.push_back(g);
                }
            }
        }
        // laid square: along whichever of its edges it takes the least room by
        // (as seen from outside, lying down)
        Vec3 out{0, 0, 0};
        for (size_t f : side.faces)
        {
            out = out + looks[f];
        }
        const float size = Length(out);
        out = size > 1e-12f ? Vec3{out.x / size, out.y / size, out.z / size} : Vec3{0, 1, 0};
        Side best = side;
        float least = FLT_MAX;
        for (size_t f : side.faces)
        {
            const size_t n = lod.faces[f].vertices.size();
            for (size_t v = 0; v < n; v++)
            {
                const auto &a = at(f, v), &b = at(f, (v + 1) % n);
                Vec3 edge{b.x - a.x, b.y - a.y, b.z - a.z};
                const float off = Dot(edge, out);
                edge = edge - Vec3{out.x * off, out.y * off, out.z * off};
                const float length = Length(edge);
                if (length < 1e-4f)
                {
                    continue;
                }
                side.across = Vec3{edge.x / length, edge.y / length, edge.z / length};
                side.down = Cross(out, side.across);
                measure(side);
                if (side.v1 - side.v0 > side.u1 - side.u0)
                {
                    side.across = side.down;
                    side.down = Cross(out, side.across);
                    measure(side);
                }
                if (const float room = (side.u1 - side.u0) * (side.v1 - side.v0); room < least)
                {
                    least = room, best = side;
                }
            }
        }
        side = std::move(best);
        sides.push_back(std::move(side));
    }
    auto wide = [](const Side& s) { return s.u1 - s.u0; };
    auto high = [](const Side& s) { return s.v1 - s.v0; };
    std::sort(sides.begin(), sides.end(), [&](const Side& a, const Side& b) { return high(a) > high(b); });
    constexpr float Gap = 5.0f / GunTexture;
    auto pack = [&](float scale)
    {
        std::vector<std::pair<float, float>> rows; // (how full, its top)
        std::vector<float> heights;
        float bottom = Gap;
        for (Side& s : sides)
        {
            const float w = wide(s) * scale + Gap, h = high(s) * scale + Gap;
            size_t row = 0;
            while (row < rows.size() && (rows[row].first + w > 1 || h > heights[row] + 1e-6f))
            {
                row++;
            }
            if (row == rows.size())
            {
                if (bottom + h > 1 || w + Gap > 1)
                {
                    return false;
                }
                rows.push_back({Gap, bottom}), heights.push_back(h);
                bottom += h;
            }
            s.x = rows[row].first, s.y = rows[row].second;
            rows[row].first += w;
        }
        return true;
    };
    float good = 0, bad = 10;
    for (int i = 0; i < 30; i++)
    {
        const float half = (good + bad) / 2;
        (pack(half) ? good : bad) = half;
    }
    pack(good);
    for (const Side& s : sides)
    {
        for (size_t f : s.faces)
        {
            for (size_t v = 0; v < lod.faces[f].vertices.size(); v++)
            {
                const auto [u, w] = flat(s, f, v);
                const float across = u - s.u0, down = w - s.v0;
                lod.faces[f].vertices[v].u = s.x + across * good;
                lod.faces[f].vertices[v].v = s.y + down * good;
            }
            lod.faces[f].texture = texture;
        }
    }
    for (const auto& [f, m] : twin)
    {
        for (size_t v = 0; v < lod.faces[f].vertices.size(); v++)
        {
            const auto& from = lod.faces[m.left].vertices[corner(m.left, m.turn, m.back, v)];
            lod.faces[f].vertices[v].u = from.u;
            lod.faces[f].vertices[v].v = from.v;
        }
        lod.faces[f].texture = texture;
    }
    std::cout << "  the miniguns: " << sides.size() << " pieces laid out, " << twin.size()
              << " faces of the right gun as the left's, " << std::lround(good * GunTexture) << " pixels a metre"
              << std::endl;
    std::map<size_t, Twin> twins;
    for (const auto& [f, m] : twin)
    {
        twins[f] = {m.left, m.turn, m.back};
    }
    return twins;
}
} // namespace

namespace
{
// A picture painted: rectangles, discs, rings, figures, in metres on a panel
struct Painting
{
    int width, height;
    float perMetre;
    std::vector<uint8_t> rgba;

    Painting(int w, int h, float scale)
        : width(w), height(h), perMetre(scale), rgba(static_cast<size_t>(w) * h * 4, 255)
    {
    }
    // each point's colour by how much of it is covered (0 to 1)
    void Fill(float x0, float y0, float x1, float y1, std::array<int, 3> color,
              const std::function<float(float, float)>& covered)
    {
        for (int y = std::max(0, static_cast<int>(y0 * perMetre) - 1); y < std::min<float>(height, y1 * perMetre + 1);
             y++)
        {
            for (int x = std::max(0, static_cast<int>(x0 * perMetre) - 1);
                 x < std::min<float>(width, x1 * perMetre + 1); x++)
            {
                const float a = std::clamp(covered((x + 0.5f) / perMetre, (y + 0.5f) / perMetre), 0.0f, 1.0f);
                uint8_t* p = &rgba[(static_cast<size_t>(y) * width + x) * 4];
                for (int c = 0; c < 3; c++)
                {
                    p[c] = static_cast<uint8_t>(p[c] + (color[c] - p[c]) * a);
                }
            }
        }
    }
    void Box(float x0, float y0, float x1, float y1, std::array<int, 3> color, float round = 0)
    {
        Fill(x0, y0, x1, y1, color,
             [&](float x, float y)
             {
                 const float dx = std::max({x0 + round - x, x - x1 + round, 0.0f}),
                             dy = std::max({y0 + round - y, y - y1 + round, 0.0f});
                 return dx + dy <= 0 ? 1.0f : (round - std::sqrt(dx * dx + dy * dy)) * perMetre + 0.5f;
             });
    }
    void Disc(float cx, float cy, float r, std::array<int, 3> color)
    {
        Fill(cx - r, cy - r, cx + r, cy + r, color,
             [&](float x, float y) { return (r - std::hypot(x - cx, y - cy)) * perMetre + 0.5f; });
    }
    void Stroke(float ax, float ay, float bx, float by, float thick, std::array<int, 3> color)
    {
        Fill(std::min(ax, bx) - thick, std::min(ay, by) - thick, std::max(ax, bx) + thick, std::max(ay, by) + thick,
             color,
             [&](float x, float y)
             {
                 const float lx = bx - ax, ly = by - ay;
                 const float t = std::clamp(((x - ax) * lx + (y - ay) * ly) / (lx * lx + ly * ly), 0.0f, 1.0f);
                 return (thick / 2 - std::hypot(x - ax - lx * t, y - ay - ly * t)) * perMetre + 0.5f;
             });
    }
};

// The UH-60's panel, metres from its middle and from its top edge down
constexpr float PanelHalf = 0.735f, PanelTop = -0.946f, PanelBottom = -1.303f, PanelSlope = 0.3735f;
constexpr float ScreenWide = 0.226f, ScreenHigh = 0.158f, ScreenTop = 0.082f;
constexpr float InnerScreen = 0.281f, OuterScreen = 0.575f; // (their middles)
constexpr float SmallWide = 0.066f, SmallHigh = 0.055f, SmallTop = 0.075f;
constexpr float ClockDown = 0.196f; // (its clock, in the middle)
constexpr int PanelWide = 2048, PanelHigh = 512; // (its picture, pixels)

std::vector<uint8_t> PaintUh60Panel(int width, int height)
{
    Painting p(width, height, width / (2 * PanelHalf));
    using Color = std::array<int, 3>;
    constexpr Color Grey{36, 37, 38}, Plate{29, 30, 31}, Seam{15, 16, 17}, Edge{44, 45, 46}, Black{9, 9, 10},
        Bezel{17, 18, 19}, Key{33, 34, 35}, Mark{140, 142, 140}, Screw{60, 61, 62}, Green{38, 92, 60};
    p.Box(0, 0, 2 * PanelHalf, PanelSlope + 0.02f, Grey);
    // (the paint a little uneven)
    uint32_t state = 777;
    for (size_t i = 0; i < p.rgba.size(); i += 4)
    {
        state = state * 1664525 + 1013904223;
        const int off = static_cast<int>(state >> 24) % 5 - 2;
        for (int c = 0; c < 3; c++)
        {
            p.rgba[i + c] = static_cast<uint8_t>(p.rgba[i + c] + off);
        }
    }
    auto screw = [&](float x, float y)
    {
        p.Disc(x, y, 0.0032f, Seam), p.Disc(x, y, 0.0025f, Screw);
        p.Stroke(x - 0.0016f, y - 0.0012f, x + 0.0016f, y + 0.0012f, 0.0007f, Seam);
    };
    auto plate = [&](float x0, float y0, float x1, float y1)
    {
        p.Box(x0 - 0.0012f, y0 - 0.0012f, x1 + 0.0012f, y1 + 0.0012f, Seam, 0.004f);
        p.Box(x0, y0, x1, y1, Edge, 0.003f), p.Box(x0 + 0.001f, y0 + 0.001f, x1, y1, Plate, 0.003f);
    };
    for (const float side : {-1.0f, 1.0f})
    {
        for (const float at : {InnerScreen, OuterScreen})
        {
            const float cx = PanelHalf + side * at, x0 = cx - ScreenWide / 2, x1 = cx + ScreenWide / 2;
            const float y0 = ScreenTop, y1 = ScreenTop + ScreenHigh;
            constexpr float Rim = 0.0175f;
            p.Box(x0 - Rim - 0.003f, y0 - Rim - 0.003f, x1 + Rim + 0.003f, y1 + Rim + 0.003f, Seam, 0.008f);
            p.Box(x0 - Rim, y0 - Rim, x1 + Rim, y1 + Rim, Bezel, 0.006f);
            p.Box(x0 - 0.003f, y0 - 0.003f, x1 + 0.003f, y1 + 0.003f, Black, 0.002f);
            // the keys round it, each with its mark
            auto key = [&](float x, float y, bool upright)
            {
                const float w = upright ? 0.0035f : 0.0062f, h = upright ? 0.0062f : 0.0035f;
                p.Box(x - w - 0.001f, y - h - 0.001f, x + w + 0.001f, y + h + 0.001f, Black, 0.002f);
                p.Box(x - w, y - h, x + w, y + h, Key, 0.0015f);
                p.Box(x - w * 0.5f, y - 0.0005f, x + w * 0.5f, y + 0.0005f, Mark);
            };
            for (int k = 0; k < 8; k++)
            {
                const float x = x0 + ScreenWide * (k + 0.5f) / 8;
                key(x, y0 - Rim / 2 - 0.001f, false), key(x, y1 + Rim / 2 + 0.001f, false);
            }
            for (int k = 0; k < 6; k++)
            {
                const float y = y0 + ScreenHigh * (k + 0.5f) / 6;
                key(x0 - Rim / 2 - 0.001f, y, true), key(x1 + Rim / 2 + 0.001f, y, true);
            }
            for (const float sx : {x0 - Rim + 0.004f, x1 + Rim - 0.004f})
            {
                screw(sx, y0 - Rim + 0.004f), screw(sx, y1 + Rim - 0.004f);
            }
        }
        // under the inner screen: two rows of keys, knobs and switches; under the
        // outer, the radio's row of green ones
        {
            const float cx = PanelHalf + side * InnerScreen, x0 = cx - 0.122f, x1 = cx + 0.122f, y0 = 0.270f,
                        y1 = 0.326f;
            plate(x0, y0, x1, y1);
            p.Stroke(cx - 0.06f, y0 + 0.004f, cx - 0.06f, y1 - 0.004f, 0.0009f, Seam);
            for (int k = 0; k < 8; k++)
            {
                const float x = cx - 0.045f + k * 0.0205f;
                p.Box(x - 0.0085f, y0 + 0.006f, x + 0.0085f, y0 + 0.017f, Black, 0.0015f);
                p.Box(x - 0.0065f, y0 + 0.009f, x + 0.0065f, y0 + 0.0135f, k % 3 ? Green : Mark);
                p.Box(x - 0.0065f, y0 + 0.023f, x + 0.0065f, y0 + 0.0245f, Mark);
                p.Disc(x, y0 + 0.036f, 0.0075f, Seam), p.Disc(x, y0 + 0.036f, 0.0062f, Black);
                p.Stroke(x, y0 + 0.036f, x, y0 + 0.029f, 0.003f, k % 2 ? Color{190, 192, 194} : Color{120, 122, 124});
                p.Box(x - 0.005f, y0 + 0.047f, x + 0.005f, y0 + 0.0483f, Mark);
            }
            for (int k = 0; k < 2; k++)
            {
                const float x = x0 + 0.019f + k * 0.026f;
                for (const float y : {y0 + 0.015f, y0 + 0.040f})
                {
                    p.Disc(x, y, 0.0092f, Seam), p.Disc(x, y, 0.0082f, Key), p.Disc(x, y, 0.0056f, Black);
                    p.Stroke(x, y, x + (k ? 0.004f : -0.004f), y - 0.006f, 0.0013f, Mark);
                }
            }
            for (const float sx : {x0 + 0.004f, x1 - 0.004f})
            {
                screw(sx, y0 + 0.004f), screw(sx, y1 - 0.004f);
            }
        }
        {
            const float cx = PanelHalf + side * OuterScreen, x0 = cx - 0.105f, x1 = cx + 0.105f, y0 = 0.272f,
                        y1 = 0.296f;
            plate(x0, y0, x1, y1);
            for (int k = 0; k < 6; k++)
            {
                const float x = cx - 0.075f + k * 0.03f;
                p.Box(x - 0.011f, y0 + 0.006f, x + 0.011f, y1 - 0.006f, Black, 0.0015f);
                p.Box(x - 0.007f, y0 + 0.0105f, x + 0.007f, y1 - 0.0105f, Green);
            }
            screw(x0 + 0.005f, (y0 + y1) / 2), screw(x1 - 0.005f, (y0 + y1) / 2);
        }
    }
    // the middle: the standby attitude's frame, a clock, a selector
    {
        const float cx = PanelHalf;
        p.Box(cx - 0.049f, SmallTop - 0.018f, cx + 0.049f, SmallTop + SmallHigh + 0.018f, Seam, 0.007f);
        p.Box(cx - 0.047f, SmallTop - 0.016f, cx + 0.047f, SmallTop + SmallHigh + 0.016f, Bezel, 0.006f);
        p.Box(cx - SmallWide / 2 - 0.002f, SmallTop - 0.002f, cx + SmallWide / 2 + 0.002f,
              SmallTop + SmallHigh + 0.002f, Black);
        for (const float sx : {cx - 0.042f, cx + 0.042f})
        {
            screw(sx, SmallTop - 0.011f), screw(sx, SmallTop + SmallHigh + 0.011f);
        }
        const float cy = ClockDown, r = 0.030f; // (its hands are the model's: PanelClock)
        p.Box(cx - r - 0.006f, cy - r - 0.006f, cx + r + 0.006f, cy + r + 0.006f, Seam, 0.012f);
        p.Disc(cx, cy, r + 0.003f, Bezel), p.Disc(cx, cy, r, Black);
        for (int k = 0; k < 60; k++)
        {
            const float a = k * 0.10472f, in = k % 5 ? 0.92f : 0.80f;
            p.Stroke(cx + std::sin(a) * r * in, cy - std::cos(a) * r * in, cx + std::sin(a) * r * 0.97f,
                     cy - std::cos(a) * r * 0.97f, k % 5 ? 0.0005f : 0.0011f, {205, 206, 200});
        }
        p.Disc(cx, cy, 0.0028f, Key);
        const float ky = 0.291f;
        p.Disc(cx, ky, 0.016f, Seam), p.Disc(cx, ky, 0.0145f, {150, 152, 154}), p.Disc(cx, ky, 0.011f, Key);
        p.Stroke(cx, ky, cx, ky - 0.012f, 0.0022f, {210, 212, 214});
        for (int k = -2; k <= 2; k++)
        {
            const float a = k * 0.55f;
            p.Stroke(cx + std::sin(a) * 0.019f, ky - std::cos(a) * 0.019f, cx + std::sin(a) * 0.023f,
                     ky - std::cos(a) * 0.023f, 0.0012f, Mark);
        }
    }
    // its edge's screws, the name plates over the screens
    for (int k = 0; k <= 10; k++)
    {
        const float x = 0.02f + k * (2 * PanelHalf - 0.04f) / 10;
        if (std::fabs(x - PanelHalf) < 0.25f)
        {
            screw(x, 0.016f);
        }
    }
    for (const float side : {-1.0f, 1.0f})
    {
        for (const float at : {0.105f, 0.4225f})
        {
            screw(PanelHalf + side * (at + 0.005f), 0.060f), screw(PanelHalf + side * (at + 0.005f), 0.3f);
        }
        p.Box(PanelHalf + side * 0.21f - 0.045f, 0.022f, PanelHalf + side * 0.21f + 0.045f, 0.040f, Seam, 0.002f);
        for (int row = 0; row < 2; row++)
        {
            p.Box(PanelHalf + side * 0.21f - 0.036f, 0.0265f + row * 0.0065f,
                  PanelHalf + side * 0.21f + 0.036f - row * 0.014f, 0.0287f + row * 0.0065f, Mark);
        }
    }
    return p.rgba;
}

// Leaves out the faces `drop` says, and adds one
void DropFaces(Lod& lod, const std::function<bool(const MLOD::WriterFace&)>& drop)
{
    std::vector<char> gone;
    for (const auto& face : lod.faces)
    {
        gone.push_back(drop(face));
    }
    auto shorten = [&](auto& list)
    {
        size_t to = 0;
        for (size_t f = 0; f < list.size(); f++)
        {
            if (f >= gone.size() || !gone[f])
            {
                list[to++] = list[f];
            }
        }
        list.resize(to);
    };
    for (auto& s : lod.selections)
    {
        shorten(s.faces);
    }
    shorten(lod.faces);
}
void AddFace(Lod& lod, const std::string& texture, const std::vector<Corner>& corners)
{
    MLOD::WriterFace face;
    face.texture = texture;
    for (const Corner& c : corners)
    {
        face.vertices.push_back({static_cast<int>(lod.points.size()), static_cast<int>(lod.normals.size()), c.u, c.v});
        lod.points.push_back({c.p.x, c.p.y, c.p.z, 0});
        lod.normals.push_back({c.n.x, c.n.y, c.n.z});
        if (!lod.mass.empty())
        {
            lod.mass.push_back(0);
        }
    }
    lod.faces.push_back(std::move(face));
    for (auto& s : lod.selections)
    {
        s.pointWeights.resize(lod.points.size(), 0.0f);
        s.faces.resize(lod.faces.size(), false);
    }
}
// Its live screens: the flight page on the outer two, the systems page on the
// inner, the flight page's attitude alone on the standby between them. `at`: the
// place that far across (the pilots' right positive, as the picture) and down.
void PanelScreens(const std::function<Vec3(float across, float down)>& at, const Vec3& normal,
                  const std::string& pages,
                  const std::function<void(const std::string&, const std::vector<Corner>&)>& add)
{
    auto screen = [&](float x, float top, float wide, float high, float u0, float v0, float u1, float v1)
    {
        const float a = x - wide / 2, b = x + wide / 2, bottom = top + high;
        add(pages, {{at(b, top), normal, u1, v0},
                    {at(a, top), normal, u0, v0},
                    {at(a, bottom), normal, u0, v1},
                    {at(b, bottom), normal, u1, v1}});
    };
    // (where the pages are on the screens' picture: MfdPages.hpp)
    constexpr float PageU = 0.645f, PageV = 0.5f;
    for (const float side : {-1.0f, 1.0f})
    {
        screen(side * OuterScreen, ScreenTop, ScreenWide, ScreenHigh, 0, 0, PageU, PageV);
        screen(side * InnerScreen, ScreenTop, ScreenWide, ScreenHigh, 0, PageV, PageU, 2 * PageV);
    }
    screen(0, SmallTop, SmallWide, SmallHigh, 44 / 172.0f * PageU, 0.17f * PageV, 128 / 172.0f * PageU, 0.85f * PageV);
}
// The hands of its clock, at twelve, one over the other, their points in the
// selections the engine turns to the time. `at`: that far across, down and off the panel.
void PanelClock(const std::function<Vec3(float across, float down, float over)>& at, const Vec3& normal,
                const std::string& texture,
                const std::function<void(const std::string&, const std::vector<Corner>&, const char*)>& add)
{
    struct Hand
    {
        const char* name;
        float length, tail, foot, tip; // (half as wide at its foot, at its tip)
    };
    constexpr Hand Hands[] = {{"gp clock hour", 0.0155f, 0.003f, 0.0016f, 0.0010f},
                              {"gp clock minute", 0.0235f, 0.003f, 0.0011f, 0.0006f},
                              {"gp clock second", 0.0255f, 0.007f, 0.0004f, 0.0003f}};
    float over = 0.0010f;
    for (const Hand& hand : Hands)
    {
        const float top = ClockDown - hand.length, bottom = ClockDown + hand.tail;
        add(texture,
            {{at(hand.tip, top, over), normal, 0.6f, 0.4f},
             {at(-hand.tip, top, over), normal, 0.4f, 0.4f},
             {at(-hand.foot, bottom, over), normal, 0.4f, 0.6f},
             {at(hand.foot, bottom, over), normal, 0.6f, 0.6f}},
            hand.name);
        over += 0.0007f;
    }
}
} // namespace

bool BuildMh60k(const Context& context, const Lods& uh60)
{
    const fs::path file = context.grDir / "Mods" / "Mp2" / "Model" / "v_blackhawk.pob",
                   stock = context.data3d / "uh-60.p3d";
    if (Missing("the MH-60K", uh60.empty() ? std::vector<fs::path>{file, stock} : std::vector<fs::path>{file}))
    {
        return false;
    }
    const Vehicle helicopter(file);
    Lods lods = uh60.empty() ? MLOD::OdolToMlod(stock.string()) : uh60;
    // the main rotor's axis over the stock one's, the wheels on the stock ground
    const Vec3 shift{0, -2.58f, 0.02f};
    const Vec3 mainRotor{0, 0.95f, 0}, tailRotor{-0.02f, 1.23f, 1.53f};
    // (the pilots sit further forward in the longer nose, the cabin's floor is
    // higher; its rear wall where the UH-60's is; the pilots on their cushions, not in them, and so high enough to see
    // the ground ahead over the hood)
    const Vec3 pilots{0, 0.34f, -1.10f}, cabin{0, 0.13f, 0};
    // the stock shapes drawn out to the real one's height and length of tail
    auto fit = [](const Vec3& p)
    { return Vec3{p.x, p.y < -2.4f ? p.y : -2.6f + (p.y + 2.6f) * 1.28f, p.z > 0 ? p.z * 1.13f : p.z * 1.05f}; };
    auto isMain = [](const std::string& name) { return StartsWith(Lower(name), "velka vrtule"); };
    auto isTail = [](const std::string& name) { return StartsWith(Lower(name), "mala vrtule"); };

    // the fuselage, and its windows
    auto textureOf = [&](const GR::Mesh& mesh) { return Lower(helicopter.model.textures[mesh.textureIndex].name); };
    auto fuselage = [&](const std::string& object, const GR::Mesh& mesh)
    {
        const std::string texture = textureOf(mesh);
        return object.find("<blade") == std::string::npos && texture.find("crew") == std::string::npos &&
               texture.find("blade") == std::string::npos;
    };
    LodMaker bodyMaker(1);
    helicopter.Faces(bodyMaker, context, shift,
                     [&](const std::string& object, const GR::Mesh& mesh, std::vector<std::string>&)
                     { return fuselage(object, mesh) && textureOf(mesh).find("trans") == std::string::npos; });
    Lod body = bodyMaker.Finish();
    auto windows = [&](LodMaker& maker, bool fromInside)
    {
        helicopter.Faces(
            maker, context, shift, [&](const std::string& object, const GR::Mesh& mesh, std::vector<std::string>&)
            { return fuselage(object, mesh) && textureOf(mesh).find("trans") != std::string::npos; }, fromInside);
    };

    // The left minigun: its pieces out in the left door, less its arm, the
    // post under it and the arm's brace. As made it points down, out and
    // forward; here straight ahead and level about its mount (the turret turns
    // it out again), all of it 25 cm further in, its grips within the gunner's
    // reach, and 9 cm up.
    const Vec3 mountShift{-0.25f, 0.09f, 0}, mount{1.97f, -0.69f, -4.78f}, pivot = mount + mountShift;
    const Vec3 gunner{pivot.x - 0.66f, -1.14f, pivot.z}; // (his feet on the cabin's floor)
    // The right one, in its door, a second gunner's: straight ahead as well, about
    // its own mount, moved in and up as the left (`rightHung`: where it was).
    const Vec3 rightShift{0.25f, 0.09f, 0}, rightHung{-1.9398f, -0.6499f, -4.7929f}, rightPivot = rightHung + rightShift;
    const Vec3 rightGunner{rightPivot.x + 0.66f, -1.14f, rightPivot.z};
    enum : char
    {
        Hull,
        Mount,
        Gun,
        RightMount,
        RightGun,
        Panel, // (the front of its instrument panel)
        Gone
    };
    std::vector<char> kind(body.faces.size(), Hull);
    size_t gunFaces = 0;
    for (const auto& piece : Pieces(body))
    {
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (size_t f : piece)
        {
            for (const auto& v : body.faces[f].vertices)
            {
                const auto& p = body.points[v.point];
                lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
                hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
            }
        }
        const bool right = hi.x < 0;
        if (right)
        {
            std::tie(lo.x, hi.x) = std::pair{-hi.x, -lo.x};
        }
        if (lo.x < 1.18f || hi.x > 2.7f || lo.y < -1.6f || hi.y > -0.3f || lo.z < -5.2f || hi.z > -4.5f ||
            body.faces[piece[0]].texture.find("interior") == std::string::npos)
        {
            continue;
        }
        const bool fixed = lo.x < 1.5f || lo.y < -1.25f || (lo.y < -1.0f && hi.x < 2.0f);
        for (size_t f : piece)
        {
            kind[f] = right ? (fixed ? RightMount : RightGun) : fixed ? Mount : Gun;
            gunFaces += !fixed && !right;
        }
    }
    if (gunFaces == 0)
    {
        std::cerr << "  warning: the MH-60K's left minigun not found" << std::endl;
    }
    // (both guns and their mounts lie on a part of the inside's texture left
    // unpainted, its filler's coloured squares, their pieces one over the other:
    // laid out anew on a texture of their own, black until the user paints it)
    std::string gunTexture;
    std::map<size_t, Twin> twins;
    {
        std::vector<size_t> guns;
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            const auto& face = body.faces[f];
            if (face.texture.find("interior") != std::string::npos &&
                std::all_of(face.vertices.begin(), face.vertices.end(),
                            [](const auto& v) { return v.u > 0.595f && v.u < 0.8f && v.v > 0.47f && v.v < 0.655f; }))
            {
                guns.push_back(f);
            }
        }
        gunTexture = context.picture("mh-60k_minigun", GunTexture, GunTexture, BlackMetal(GunTexture));
        twins = LayOutAnew(body, guns, gunTexture);
    }
    for (const auto& [f, twin] : twins)
    {
        if (f != twin.left)
        {
            kind[f] = kind[twin.left] == Gun ? RightGun : RightMount;
        }
    }
    auto unit = [](const Vec3& v)
    {
        const float l = Length(v);
        return Vec3{v.x / l, v.y / l, v.z / l};
    };
    const Vec3 aim = unit({0.75f, -0.56f, -0.34f}), side = unit(Cross(aim, {0, 1, 0})), over = Cross(side, aim);
    // (straight ahead, -Z: its side +X, over it +Y)
    auto level = [&](const Vec3& v) { return Vec3{Dot(v, side), Dot(v, over), -Dot(v, aim)}; };
    const float muzzle = 1.13f; // (from the mount, along the barrel)

    // The user's own minigun, if there is one: the "Minigun" in both doors, the
    // "Minigun_mount" under the left one; the right one's mount, posed another
    // way, takes its texture from it, face by face. Its middle in the file is
    // the gun's here, it points along +X there. (Its "Barrels", if they are an
    // object of their own, turn as it fires.)
    std::vector<std::vector<Corner>> ownGun, ownMount, ownBarrels;
    Vec3 barrelsAt{0, 0, 0}; // (a point on their axis)
    Vec3 gunMiddle{0, 0, 0};
    if (const std::vector<UserFace> own = context.blend("M134_Minigun.blend"); !own.empty())
    {
        Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            for (const auto& v : body.faces[f].vertices)
            {
                if (kind[f] == Gun)
                {
                    const auto& q = body.points[v.point];
                    const Vec3 p = pivot + level(Vec3{q.x, q.y, q.z} - mount);
                    lo = {std::min(lo.x, p.x), std::min(lo.y, p.y), std::min(lo.z, p.z)};
                    hi = {std::max(hi.x, p.x), std::max(hi.y, p.y), std::max(hi.z, p.z)};
                }
            }
        }
        gunMiddle = {(lo.x + hi.x) / 2, (lo.y + hi.y) / 2, (lo.z + hi.z) / 2};
        for (const UserFace& face : own)
        {
            std::vector<Corner> corners;
            for (const auto& c : face.corners)
            {
                corners.push_back(
                    {ToFile({c[0], c[1], c[2]}) + gunMiddle, NormalToFile({c[3], c[4], c[5]}), c[6], 1 - c[7]});
            }
            const std::string object = Lower(face.object);
            (object.find("mount") != std::string::npos    ? ownMount
             : object.find("barrel") != std::string::npos ? ownBarrels
                                                          : ownGun)
                .push_back(std::move(corners));
        }
        Vec3 from{1e9f, 1e9f, 1e9f}, to{-1e9f, -1e9f, -1e9f};
        for (const auto& face : ownBarrels)
        {
            for (const Corner& c : face)
            {
                from = {std::min(from.x, c.p.x), std::min(from.y, c.p.y), std::min(from.z, c.p.z)};
                to = {std::max(to.x, c.p.x), std::max(to.y, c.p.y), std::max(to.z, c.p.z)};
            }
        }
        barrelsAt = {(from.x + to.x) / 2, (from.y + to.y) / 2, (from.z + to.z) / 2};
    }
    if (!ownGun.empty() && !ownMount.empty())
    {
        size_t missed = 0;
        for (const auto& [f, twin] : twins)
        {
            auto& face = body.faces[f];
            const auto& left = body.faces[twin.left];
            const size_t n = left.vertices.size();
            if (kind[f] == RightGun)
            {
                kind[f] = Gone;
                continue;
            }
            auto off = [&](const std::vector<Corner>& mine, size_t turn)
            {
                float most = 0;
                for (size_t v = 0; v < n; v++)
                {
                    const auto& p = body.points[left.vertices[v].point];
                    most = std::max(most, Length(mine[(v + turn) % n].p - mountShift - Vec3{p.x, p.y, p.z}));
                }
                return most;
            };
            float best = 0.005f;
            const std::vector<Corner>* mine = nullptr;
            size_t turned = 0;
            for (const auto& candidate : ownMount)
            {
                for (size_t turn = 0; candidate.size() == n && turn < n; turn++)
                {
                    if (const float o = off(candidate, turn); o < best)
                    {
                        best = o, mine = &candidate, turned = turn;
                    }
                }
            }
            missed += !mine;
            for (size_t v = 0; mine && v < n; v++)
            {
                const Corner& c = (*mine)[(twin.At(v, n) + turned) % n];
                face.vertices[v].u = c.u, face.vertices[v].v = c.v;
            }
        }
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            if (kind[f] == Gun || kind[f] == RightGun || (kind[f] == Mount && body.faces[f].texture == gunTexture))
            {
                kind[f] = Gone;
            }
        }
        std::cout << "  the miniguns: the user's own, " << ownGun.size() + ownBarrels.size() << " and " << ownMount.size() << " faces, "
                  << ownBarrels.size() << " of them barrels"
                  << std::endl;
        if (missed)
        {
            std::cerr << "  warning: " << missed << " faces of the right minigun's mount not on the user's" << std::endl;
        }
    }
    else
    {
        ownGun.clear(), ownMount.clear(), ownBarrels.clear();
    }
    // (how the right gun hangs in its door, as made: from there to straight ahead)
    auto unhang = [](const Vec3& v)
    {
        return Vec3{v.x * 0.3398f + v.y * 0.1599f - v.z * 0.9268f, -v.x * 0.3910f + v.y * 0.9203f + v.z * 0.0154f,
                    v.x * 0.8554f + v.y * 0.3571f + v.z * 0.3752f};
    };
    const std::vector<std::string> leftGun{"otocvez", "otochlaven"}, rightGun{"otocvez2", "otochlaven2"};
    auto with = [](std::vector<std::string> in, const char* name)
    {
        in.push_back(name);
        return in;
    };
    auto addGun = [&](LodMaker& maker)
    {
        for (const auto& face : ownMount)
        {
            maker.Face(gunTexture, face, {});
        }
        auto both = [&](const std::vector<std::vector<Corner>>& faces, const std::vector<std::string>& left,
                        const std::vector<std::string>& right)
        {
            for (const auto& face : faces)
            {
                maker.Face(gunTexture, face, left);
                std::vector<Corner> other = face;
                for (Corner& c : other)
                {
                    c.p = c.p - pivot + rightPivot;
                }
                maker.Face(gunTexture, other, right);
            }
        };
        both(ownGun, leftGun, rightGun);
        both(ownBarrels, with(leftGun, "hlavne"), with(rightGun, "hlavne2"));
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            if (kind[f] != Gun && kind[f] != RightGun)
            {
                continue;
            }
            const bool right = kind[f] == RightGun;
            std::vector<Corner> corners;
            for (const auto& v : body.faces[f].vertices)
            {
                const auto& p = body.points[v.point];
                const auto& n = body.normals[v.normal];
                const Vec3 at{p.x, p.y, p.z}, out{n.x, n.y, n.z};
                corners.push_back(right ? Corner{rightPivot + unhang(at - rightHung), unhang(out), v.u, v.v}
                                        : Corner{pivot + level(at - mount), level(out), v.u, v.v});
            }
            maker.Face(body.faces[f].texture, corners, right ? rightGun : leftGun);
        }
        // (its flash the engine's flame: CfgVehicles flameFlash)
    };

    // the UH-60's seats in the back, out of its inside view: their cloth and frames
    const Lod* cabinView = FindLod(lods, LodViewCargo);
    std::vector<char> seat; // (1: cloth, 2: its tubes)
    if (cabinView)
    {
        for (const auto& face : cabinView->faces)
        {
            const std::string texture = Lower(face.texture);
            const bool cloth = texture.find("uh60_cargo_sedak.") != std::string::npos ||
                               texture.find("uh60_cargo_oper") != std::string::npos ||
                               texture.find("uh60_cargo_forward") != std::string::npos;
            const bool tube = texture.find("uh60_kargo_trub") != std::string::npos;
            const bool back = std::all_of(face.vertices.begin(), face.vertices.end(), [&](const MLOD::WriterVertex& v)
                                          { return cabinView->points[v.point].z > -4.1f; });
            seat.push_back(!back ? 0 : cloth ? 1 : tube ? 2 : 0);
        }
    }
    // Its other panels, the UH-60's: the console between the pilots and the box
    // behind it, the switches overhead, the breakers on the wall behind them
    // (painted over Ghost Recon's faces, by their place; overhead, longer than
    // the UH-60's, the breakers again behind the switches).
    {
        constexpr float Middle = -0.02f, OverRear = -5.62f, OverFront = -6.49f, Switches = 0.64f;
        const std::string console = "data\\uh60_pilot_centrpane.pac", over = "data\\uh60_pilot_toppanel.pac",
                          breakers = "data\\uh60_pilot_zahlpnl.pac";
        int found[4] = {0, 0, 0, 0};
        Vec3 overNormal{0, 0, 0}, overSide{0, 0, 0};
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            auto& face = body.faces[f];
            if (kind[f] != Hull || face.texture.find("interior") == std::string::npos)
            {
                continue;
            }
            Vec3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
            std::vector<Vec3> p;
            for (const auto& v : face.vertices)
            {
                const auto& q = body.points[v.point];
                p.push_back({q.x, q.y, q.z});
                lo = {std::min(lo.x, q.x), std::min(lo.y, q.y), std::min(lo.z, q.z)};
                hi = {std::max(hi.x, q.x), std::max(hi.y, q.y), std::max(hi.z, q.z)};
            }
            const Vec3 side = unit(Cross(p[1] - p[0], p[2] - p[0]));
            auto within = [&](const Vec3& a, const Vec3& b)
            {
                return lo.x > a.x - 0.02f && lo.y > a.y - 0.02f && lo.z > a.z - 0.02f && hi.x < b.x + 0.02f &&
                       hi.y < b.y + 0.02f && hi.z < b.z + 0.02f;
            };
            auto paint = [&](const std::string& texture, const std::function<std::pair<float, float>(const Vec3&)>& uv)
            {
                face.texture = texture;
                for (size_t v = 0; v < p.size(); v++)
                {
                    std::tie(face.vertices[v].u, face.vertices[v].v) = uv(p[v]);
                }
            };
            if (side.y < -0.9f && within({-0.30f, -1.04f, -6.76f}, {0.26f, -0.93f, -5.61f}))
            {
                found[0]++;
                paint(console, [&](const Vec3& q)
                      { return std::pair{0.5f + (q.x - Middle) / 0.57f, 1 + (-5.97f - q.z) * 1.57f}; });
            }
            else if (side.y < -0.9f && within({-0.18f, -0.89f, -5.97f}, {0.14f, -0.79f, -5.62f}))
            {
                found[1]++;
                paint(over, [&](const Vec3& q)
                      { return std::pair{0.502f + (q.x - Middle) * 1.12f, 0.04f + (-5.62f - q.z) * 1.55f}; });
            }
            else if (side.y > 0.9f && within({-0.27f, -0.13f, OverFront}, {0.24f, -0.05f, OverRear}))
            {
                found[2]++;
                const auto& n = body.normals[face.vertices[0].normal];
                overNormal = {n.x, n.y, n.z}, overSide = side;
                kind[f] = Gone;
            }
            else if (side.z > 0.9f && within({-1.16f, -0.13f, OverRear}, {1.12f, 0.10f, OverRear}))
            {
                found[3]++;
                paint(breakers, [&](const Vec3& q)
                      { return std::pair{0.5f + (q.x - Middle) / 2.29f, 0.3f + (0.10f - q.y) * 3.0f}; });
            }
        }
        if (found[0] != 4 || found[1] != 4 || found[2] != 4 || found[3] < 10)
        {
            std::cerr << "  warning: the MH-60K's other panels: " << found[0] << ", " << found[1] << ", " << found[2]
                      << ", " << found[3] << " faces found" << std::endl;
        }
        // (one piece of the slope overhead, from z0 back to z1)
        auto piece = [&](const std::string& texture, float x0, float x1, float z0, float z1, float u0, float u1,
                         float v0, float v1)
        {
            auto corner = [&](float x, float z, float u, float v)
            { return Corner{{x, -0.05f - 0.08f * (OverRear - z) / (OverRear - OverFront), z}, overNormal, u, v}; };
            std::vector<Corner> corners{corner(x0, z0, u0, v0), corner(x1, z0, u1, v0), corner(x1, z1, u1, v1),
                                        corner(x0, z1, u0, v1)};
            if (Dot(Cross(corners[1].p - corners[0].p, corners[2].p - corners[0].p), overSide) < 0)
            {
                std::reverse(corners.begin(), corners.end());
            }
            AddFace(body, texture, corners);
            kind.push_back(Hull);
        };
        if (found[2] > 0)
        {
            const float left = -0.27f, right = 0.24f, split = OverFront + Switches;
            piece(over, left, right, OverFront, split, 0, 1, 0.999f, 0);
            constexpr int Rows = 3;
            for (int row = 0; row < Rows; row++)
            {
                const float z0 = split + (OverRear - split) * row / Rows, z1 = split + (OverRear - split) * (row + 1) / Rows;
                piece(breakers, left, Middle, z0, z1, 0.03f, 0.29f, 0.99f, 0.66f);
                piece(breakers, Middle, right, z0, z1, 0.71f, 0.97f, 0.99f, 0.66f);
            }
        }
    }

    // Its instrument panel's front, the slope under the hood: the UH-60's panel on
    // it (the owner 12-26), its live screens over that, plain at its sides
    struct
    {
        float top = -1e9f, bottom = 1e9f, left = 1e9f, right = -1e9f; // (left, right: of its top edge)
    } front;
    for (size_t f = 0; f < body.faces.size(); f++)
    {
        const auto& face = body.faces[f];
        std::vector<Vec3> p;
        for (const auto& v : face.vertices)
        {
            const auto& q = body.points[v.point];
            p.push_back({q.x, q.y, q.z});
        }
        if (face.texture.find("interior") == std::string::npos ||
            !std::all_of(p.begin(), p.end(),
                         [](const Vec3& q)
                         { return q.z < -6.5f && q.z > -6.8f && q.y > -0.96f && q.y < -0.55f && std::fabs(q.x) < 1.2f; }))
        {
            continue;
        }
        const Vec3 n = Cross(p[1] - p[0], p[2] - p[0]);
        if (n.z > -0.85f * Length(n) || n.y > 0)
        {
            continue;
        }
        kind[f] = Panel;
        for (const Vec3& q : p)
        {
            front.top = std::max(front.top, q.y), front.bottom = std::min(front.bottom, q.y);
        }
    }
    for (size_t f = 0; f < body.faces.size(); f++)
    {
        for (const auto& v : body.faces[f].vertices)
        {
            if (const auto& q = body.points[v.point]; kind[f] == Panel && q.y > front.top - 0.01f)
            {
                front.left = std::min(front.left, q.x), front.right = std::max(front.right, q.x);
            }
        }
    }
    if (front.top < front.bottom)
    {
        std::cerr << "  warning: the front of the MH-60K's instrument panel not found" << std::endl;
    }
    const std::string panelPicture =
        context.picture("uh60m_panel", PanelWide, PanelHigh, PaintUh60Panel(PanelWide, PanelHigh));
    const std::string hands = context.plain("clock_hands", 214);
    Vec3 clockAt{0, 0, 0}, clockOut{0, 0, 0};
    const std::string pages = context.plain("mfd_pages", 4), plate = context.plain("uh60m_plate", 37);
    // on it, at that height
    auto onFront = [&](float x, float y)
    {
        Vec3 at{x, y, -6.6f};
        float best = -1e9f;
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            if (kind[f] != Panel)
            {
                continue;
            }
            const auto& face = body.faces[f];
            const auto &a = body.points[face.vertices[0].point], &b = body.points[face.vertices[1].point],
                       &c = body.points[face.vertices[2].point];
            const float whole = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
            const float kb = ((x - a.x) * (c.y - a.y) - (c.x - a.x) * (y - a.y)) / whole,
                        kc = ((b.x - a.x) * (y - a.y) - (x - a.x) * (b.y - a.y)) / whole, ka = 1 - kb - kc;
            if (const float in = std::min({ka, kb, kc}); in > best) // (the one it is in, or the nearest)
            {
                best = in;
                at.z = ka * a.z + kb * b.z + kc * c.z;
            }
        }
        return at;
    };
    auto addPanel = [&](LodMaker& maker, bool live)
    {
        for (size_t f = 0; f < body.faces.size(); f++)
        {
            if (kind[f] == Panel)
            {
                std::vector<Corner> corners;
                for (const auto& v : body.faces[f].vertices)
                {
                    const auto& p = body.points[v.point];
                    const auto& n = body.normals[v.normal];
                    corners.push_back({{p.x, p.y, p.z}, {n.x, n.y, n.z}, 0.5f, 0.5f});
                }
                maker.Face(plate, corners, {});
            }
        }
        if (front.top < front.bottom)
        {
            return;
        }
        const float middle = (front.left + front.right) / 2;
        const Vec3 top = onFront(middle, front.top), bottom = onFront(middle, front.bottom);
        const float slope = Length(bottom - top), scale = std::min(slope / PanelSlope, 1.04f);
        const Vec3 along = unit(bottom - top), seats{0, along.z, -along.y};
        // (`over`: the panel)
        auto at = [&](float across, float down, float over)
        {
            const float t = down * scale;
            return onFront(middle - across * scale, front.top + along.y * t) + Vec3{0, seats.y * over, seats.z * over};
        };
        const Vec3 n{-seats.x, -seats.y, -seats.z};
        for (const float x : {-PanelHalf, 0.0f}) // (two halves: it is a little bent)
        {
            const float u0 = (x + PanelHalf) / (2 * PanelHalf);
            maker.Face(panelPicture,
                       {{at(x + PanelHalf, 0, 0.003f), n, u0 + 0.5f, 0},
                        {at(x, 0, 0.003f), n, u0, 0},
                        {at(x, PanelSlope, 0.003f), n, u0, 0.999f},
                        {at(x + PanelHalf, PanelSlope, 0.003f), n, u0 + 0.5f, 0.999f}},
                       {});
        }
        if (live)
        {
            PanelScreens([&](float across, float down) { return at(across, down, 0.006f); }, n, pages,
                         [&](const std::string& texture, const std::vector<Corner>& corners)
                         { maker.Face(texture, corners, {}); });
            PanelClock([&](float across, float down, float over) { return at(across, down, 0.003f + over); }, n, hands,
                       [&](const std::string& texture, const std::vector<Corner>& corners, const char* name)
                       { maker.Face(texture, corners, {name}); });
            clockAt = at(0, ClockDown, 0), clockOut = at(0, ClockDown, 0.1f);
        }
    };

    if (const Lod* cargo = FindLod(lods, LodViewCargo); cargo && !FindLod(lods, LodViewGunner))
    {
        Lod view = *cargo;
        view.resolution = LodViewGunner;
        const auto at = std::find_if(lods.begin(), lods.end(), [](const Lod& l) { return l.resolution > 900; });
        lods.insert(at, std::move(view));
        cabinView = FindLod(lods, LodViewCargo); // (moved by the insertion)
    }

    Lods out;
    for (Lod& lod : lods)
    {
        if (lod.resolution < 2000)
        {
            LodMaker maker(lod.resolution);
            const bool inside = lod.resolution > 900, near = inside || lod.resolution < 4;
            maker.Copy(
                body, [&](size_t f)
                {
                    return kind[f] == Hull && (near || body.faces[f].texture.find("interior") == std::string::npos &&
                                                    body.faces[f].texture.find("uh60_pilot") == std::string::npos);
                },
                [](const Vec3& p, const std::vector<std::string>&) { return p; });
            if (near || lod.resolution < 8)
            {
                maker.Copy(
                    body, [&](size_t f) { return kind[f] == Mount; },
                    [&](const Vec3& p, const std::vector<std::string>&) { return p + mountShift; });
                maker.Copy(
                    body, [&](size_t f) { return kind[f] == RightMount; },
                    [&](const Vec3& p, const std::vector<std::string>&) { return p + rightShift; });
                addGun(maker);
            }
            auto any = [&](size_t f, const std::function<bool(const std::string&)>& name)
            {
                return std::any_of(lod.selections.begin(), lod.selections.end(), [&](const MLOD::WriterSelection& s)
                                   { return f < s.faces.size() && s.faces[f] && name(s.name); });
            };
            auto wanted = [&](const std::string& name)
            {
                return isMain(name) || isTail(name) || StartsWith(name, "proxy:") || name == "l svetlo" ||
                       name == "p svetlo";
            };
            auto isCopilot = [](const std::string& name) { return name.find("copilot") != std::string::npos; };
            maker.Copy(
                lod, [&](size_t f) { return any(f, wanted) && !any(f, isCopilot); },
                [&](const Vec3& p, const std::vector<std::string>& names)
                {
                    for (const std::string& name : names)
                    {
                        if (isMain(name))
                        {
                            return p + mainRotor;
                        }
                        if (isTail(name))
                        {
                            return p + tailRotor;
                        }
                        if (name.find("pilot") != std::string::npos)
                        {
                            return p + pilots;
                        }
                        if (name.find("proxy:cargo") != std::string::npos)
                        {
                            return p + cabin;
                        }
                    }
                    return fit(p);
                },
                wanted);
            if (lod.resolution < 12 || inside)
            {
                // the gunners stand at their guns, looking out; beside the pilot, in the
                // co-pilot's seat, one more passenger
                maker.Proxy("uh60gunner.01", gunner, 90);
                maker.Proxy("commander.01", rightGunner, -90);
                maker.Proxy("cargo.13", {0.54f, 0.22f, -6.02f}, 0);
            }
            if (cabinView && lod.resolution != MLOD::LodViewPilot)
            {
                maker.Copy(
                    *cabinView, [&](size_t f) { return seat[f] == 1 || (seat[f] == 2 && near); },
                    [&](const Vec3& p, const std::vector<std::string>&) { return p + cabin; });
            }
            if (near)
            {
                addPanel(maker, inside);
            }
            windows(maker, inside);
            Lod made = maker.Finish();
            made.properties = lod.properties;
            out.push_back(std::move(made));
            continue;
        }
        // (the men in the shapes to hit where they are in the others)
        if (std::fabs(lod.resolution - MLOD::LodFireGeometry) < 1e13f)
        {
            for (auto& s : lod.selections)
            {
                if (s.name.find("proxy:uh60copilot") != std::string::npos)
                {
                    s.name = "proxy:cargo.13";
                }
            }
            LodMaker maker(lod.resolution);
            maker.Copy(
                lod, [](size_t) { return true; },
                [&](const Vec3& p, const std::vector<std::string>& names)
                {
                    for (const std::string& name : names)
                    {
                        if (name == "proxy:cargo.13" || name.find("proxy:uh60pilot") != std::string::npos)
                        {
                            return p + pilots;
                        }
                        if (name.find("proxy:cargo") != std::string::npos)
                        {
                            return p + cabin;
                        }
                    }
                    return fit(p);
                });
            maker.Proxy("uh60gunner.01", gunner, 90);
            maker.Proxy("commander.01", rightGunner, -90);
            Lod made = maker.Finish();
            made.properties = lod.properties;
            out.push_back(std::move(made));
            continue;
        }
        MovePoints(lod, [&](const Vec3& p, const std::function<bool(const char*)>& in)
                   { return in("velka osa")  ? p + mainRotor
                            : in("mala osa") ? p + tailRotor
                                             : fit(p); });
        if (std::fabs(lod.resolution - MLOD::LodMemory) < 1e13f)
        {
            // the guns': what turns them, their mounts' axes, their muzzles
            for (const char* n : {"", "2"})
            {
                const Vec3 at = *n ? rightPivot : pivot;
                const std::string turns = std::string("otocvez") + n, gun = std::string("otochlaven") + n;
                AddPoint(lod, at, {std::string("osaveze") + n});
                AddPoint(lod, at + Vec3{0, -0.02f, 0}, {std::string("osaveze") + n});
                AddPoint(lod, at + Vec3{-0.05f, 0, 0}, {turns, std::string("osahlavne") + n});
                AddPoint(lod, at + Vec3{0.05f, 0, 0}, {turns, std::string("osahlavne") + n});
                AddPoint(lod, at + Vec3{0, 0, -muzzle}, {turns, gun, std::string("usti hlavne") + n});
                AddPoint(lod, at + Vec3{0, 0, -0.2f}, {turns, gun, std::string("konec hlavne") + n});
                AddPoint(lod, at + Vec3{0, 0.2f, 0.5f}, {turns, gun, *n ? "commanderview" : "gunnerview"});
                if (!ownBarrels.empty())
                {
                    AddPoint(lod, barrelsAt - pivot + at, {std::string("osa hlavni") + n});
                }
            }
            AddPoint(lod, clockAt, {"gp clock"});
            AddPoint(lod, clockOut, {"gp clock out"});
            AddPoint(lod, {2.0f, -2.55f, -4.6f}, {"pos gunner"});
            AddPoint(lod, {-2.0f, -2.55f, -4.6f}, {"pos commander"});
        }
        out.push_back(lod);
    }
    Write(context, "gr_mh60k", out);
    // (and a dark grey one, as the UH-60s: its outside alone repainted)
    for (auto& lod : out)
    {
        for (auto& face : lod.faces)
        {
            // (the doors, the windows' frames and the tailplane are on the windows' texture)
            if (const std::string texture = Lower(face.texture);
                texture.find("mh-60k_exterior") != std::string::npos || texture.find("mh-60k_trans.") != std::string::npos)
            {
                face.texture = context.grey(face.texture);
            }
        }
    }
    Write(context, "gr_mh60k_grey", out);
    return true;
}

bool BuildMissileShip(const Context& context)
{
    const fs::path file = context.grDir / "Mods" / "Origmiss" / "Map" / "MP05_Docks" / "mp05_docks.map";
    if (Missing("the missile ship", {file}))
    {
        return false;
    }
    const LevelPart ship = ReadLevelPart(file, {-48.7f, 121.9f, -7}, {-33.5f, 199.8f, 30}, -41.05f, 160.9f);
    const std::string concrete = context.texture(file, "mp05_floor_concrete_3.rsb", false);
    LodMaker near(1), far(4), road(LodRoadway);
    // (the ends of the quay's own two gangways, over its deck)
    auto take = [](const std::string& texture, const std::array<Vec3, 3>& p)
    {
        const bool gangway = texture.find("grill") != std::string::npos ||
                             (texture.find("dark generic") != std::string::npos && p[0].x > 4 && p[0].y < 7);
        return !gangway;
    };
    ship.Faces(near, context, take, true);
    ship.Faces(far, context, take, true);
    // to be walked on: its decks (the flat, painted ones up to the bridge's roof)
    ship.Faces(
        road, context,
        [&](const std::string& texture, const std::array<Vec3, 3>& p)
        {
            const Vec3 n = Cross(p[1] - p[0], p[2] - p[0]);
            const float area = Length(n) / 2;
            const bool deck = texture.find("redgrip") != std::string::npos ||
                              (texture.find("ship_side.") != std::string::npos && p[0].y < 10.5f);
            return take(texture, p) && deck && area > 0.4f && p[0].y > 4.5f && -n.y / (2 * area) > 0.75f;
        },
        false);
    // the brow, from the gap in its rail aft down to a pier alongside (left of it)
    constexpr float Deck = 4.85f, Pier = 1.6f, BrowFrom = 6.2f, BrowTo = 15.5f, BrowZ = 33.4f, BrowHalf = 0.8f;
    for (LodMaker* visual : {&near, &far})
    {
        LodMaker once(LodRoadway);
        Plank(*visual, visual == &near ? road : once, concrete,
              {{{BrowFrom, Deck + 0.05f, BrowZ - BrowHalf},
                {BrowTo, Pier + 0.03f, BrowZ - BrowHalf},
                {BrowTo, Pier + 0.03f, BrowZ + BrowHalf},
                {BrowFrom, Deck + 0.05f, BrowZ + BrowHalf}}},
              0.12f, 2.5f);
    }
    near.Property("lodnoshadow", "1");
    Lods lods;
    lods.push_back(near.Finish());
    lods.push_back(far.Finish());

    // its hull in slices (half widths by the frame's z: at the waterline and the
    // deck), its deckhouses, tower, radome, mast, launchers and gun
    Solids solid(MLOD::LodGeometry);
    struct Frame
    {
        float z, water, deck, top;
    };
    static const Frame frames[] = {{-38.6f, 0.05f, 0.1f, 6.25f}, {-24.8f, 3.4f, 3.9f, 5.65f},
                                   {-10.9f, 5.7f, 7.0f, 5.05f},  {-2.0f, 6.2f, 7.3f, 4.8f},
                                   {22.0f, 6.2f, 7.3f, 4.8f},    {38.7f, 5.1f, 6.3f, 4.8f}};
    for (size_t i = 0; i + 1 < std::size(frames); i++)
    {
        const Frame &a = frames[i], &b = frames[i + 1];
        // (the bow rakes forward over the water)
        const float bow = i == 0 ? 4.0f : 0.0f;
        std::vector<Vec3> low = HullRing(a.z + bow, a.water, b.z, b.water, -3.0f),
                          high = HullRing(a.z, a.deck, b.z, b.deck, 0);
        high[0].y = high[1].y = a.top - 0.03f;
        high[2].y = high[3].y = b.top - 0.03f;
        solid.Between(low, high);
        // its rails (a gap where the brow comes aboard)
        for (const float side : {-1.0f, 1.0f})
        {
            const float to = i + 2 == std::size(frames) && side > 0 ? 32.4f : b.z;
            const float wide = a.deck + (b.deck - a.deck) * (to - a.z) / (b.z - a.z);
            const float topTo = a.top + (b.top - a.top) * (to - a.z) / (b.z - a.z);
            std::vector<Vec3> rail{{side * a.deck, a.top, a.z},
                                   {side * (a.deck + 0.1f), a.top, a.z},
                                   {side * (wide + 0.1f), topTo, to},
                                   {side * wide, topTo, to}};
            std::vector<Vec3> over = rail;
            for (Vec3& p : over)
            {
                p.y += 1.25f;
            }
            solid.Between(rail, over);
        }
    }
    solid.Box({-6.3f, 4.8f, 38.6f}, {6.3f, 6.1f, 38.75f});
    solid.Between(HullRing(-18.8f, 2.95f, 5.1f, 2.95f, 4.8f), HullRing(-16.8f, 2.6f, 4.9f, 2.6f, 10.05f));
    solid.Between(HullRing(-9.2f, 2.6f, -3.6f, 2.6f, 10.1f), HullRing(-8.2f, 2.1f, -3.6f, 2.1f, 14.5f));
    solid.Box({-2.1f, 14.5f, -8.4f}, {2.1f, 18.6f, -4.3f});
    solid.Between(HullRing(-0.2f, 2.2f, 4.7f, 2.2f, 10.1f), HullRing(0.5f, 1.5f, 4.0f, 1.5f, 16.1f));
    solid.Between({{-3.1f, 4.8f, 2.2f},
                   {3.0f, 4.8f, 2.2f},
                   {6.0f, 4.8f, 8.2f},
                   {3.0f, 4.8f, 13.2f},
                   {-3.1f, 4.8f, 13.2f},
                   {-6.1f, 4.8f, 8.2f}},
                  {{-2.9f, 7.37f, 2.2f},
                   {2.7f, 7.37f, 2.2f},
                   {5.7f, 7.37f, 8.2f},
                   {2.7f, 7.37f, 13.2f},
                   {-2.9f, 7.37f, 13.2f},
                   {-5.9f, 7.37f, 8.2f}});
    solid.Box({-3.0f, 4.8f, 13.2f}, {2.9f, 7.37f, 27.2f});
    solid.Box({-2.1f, 4.8f, 28.3f}, {2.1f, 7.9f, 32.7f});
    solid.Box({-1.3f, 7.4f, 15.6f}, {1.3f, 12.6f, 18.2f});
    for (const float side : {-1.0f, 1.0f})
    {
        solid.Between({{side * 2.95f, 6.6f, -13.3f},
                       {side * 5.05f, 6.6f, -13.3f},
                       {side * 5.05f, 5.1f, -1.2f},
                       {side * 2.95f, 5.1f, -1.2f}},
                      {{side * 2.95f, 10.0f, -13.3f},
                       {side * 5.05f, 10.0f, -13.3f},
                       {side * 5.05f, 7.2f, -1.2f},
                       {side * 2.95f, 7.2f, -1.2f}});
    }
    AddGeometries(lods, solid.Finish(), 400000);
    lods.push_back(road.Finish());
    lods.push_back(Memory(
        {{"gp_brow", {BrowTo, Pier, BrowZ}}, {"gp_sam", {0, 7.4f, 24.5f}}, {"gp_papers", {4.6f, 4.85f, 15.0f}}}));
    Write(context, "gr_missile_ship", lods);

    // 10 m of a pier on piles, along Z, its top where the brow comes down
    LodMaker pier(1), pierRoad(LodRoadway);
    const std::string pile = context.texture(file, "mp05_conctere_generic.rsb", false);
    Plank(pier, pierRoad, concrete, {{{-1.6f, Pier, -5}, {1.6f, Pier, -5}, {1.6f, Pier, 5}, {-1.6f, Pier, 5}}}, 0.35f,
          3);
    Solids pierSolid(MLOD::LodGeometry);
    pierSolid.Box({-1.6f, Pier - 0.35f, -5}, {1.6f, Pier - 0.02f, 5});
    for (const float x : {-1.25f, 1.25f})
    {
        for (const float z : {-3.6f, 0.0f, 3.6f})
        {
            pierSolid.Box({x - 0.2f, -8, z - 0.2f}, {x + 0.2f, Pier - 0.35f, z + 0.2f});
            const Vec3 ring[] = {
                {x - 0.2f, 0, z - 0.2f}, {x + 0.2f, 0, z - 0.2f}, {x + 0.2f, 0, z + 0.2f}, {x - 0.2f, 0, z + 0.2f}};
            const Vec3 sides[] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
            for (int i = 0; i < 4; i++)
            {
                const Vec3 a = ring[i], b = ring[(i + 1) % 4], top{0, Pier - 0.35f, 0}, bottom{0, -8, 0};
                std::vector<Corner> face{{a + top, sides[i], 0, 0},
                                         {b + top, sides[i], 0.2f, 0},
                                         {b + bottom, sides[i], 0.2f, 4},
                                         {a + bottom, sides[i], 0, 4}};
                if (Dot(Cross(face[1].p - face[0].p, face[2].p - face[0].p), sides[i]) > 0)
                {
                    std::reverse(face.begin(), face.end());
                }
                for (Corner& c : face)
                {
                    c.n = {-c.n.x, -c.n.y, -c.n.z}; // (into the pile)
                }
                pier.Face(pile, face, {});
            }
        }
    }
    Lods jetty;
    jetty.push_back(pier.Finish());
    AddGeometries(jetty, pierSolid.Finish(), 60000);
    jetty.push_back(pierRoad.Finish());
    Write(context, "gr_jetty", jetty);
    return true;
}

bool BuildSubmarine(const Context& context)
{
    const fs::path file = context.grDir / "Mods" / "Origmiss" / "Map" / "m12_docks" / "m12_docks.map";
    if (Missing("the submarine", {file}))
    {
        return false;
    }
    const LevelPart boat = ReadLevelPart(file, {-151.3f, -115, -3.3f}, {-141, -9.5f, 12}, -146.1f, -62.0f);
    // (without the end of its gangway)
    auto take = [](const std::string& texture, const std::array<Vec3, 3>&)
    { return texture.find("sub") != std::string::npos; };
    Lods lods;
    for (const float resolution : {1.0f, 4.0f})
    {
        LodMaker maker(resolution);
        boat.Faces(maker, context, take, false);
        if (resolution == 1.0f)
        {
            maker.Property("lodnoshadow", "1");
        }
        lods.push_back(maker.Finish());
    }
    Solids solid(MLOD::LodGeometry);
    struct Frame
    {
        float z, wide, top;
    };
    static const Frame frames[] = {
        {-52.5f, 4.2f, 1.2f}, {-43.4f, 5.0f, 1.65f}, {18.7f, 5.0f, 1.45f}, {34.4f, 3.6f, 0.6f}, {52.0f, 0.6f, -1.2f}};
    for (size_t i = 0; i + 1 < std::size(frames); i++)
    {
        const Frame &a = frames[i], &b = frames[i + 1];
        std::vector<Vec3> high = HullRing(a.z, a.wide * 0.5f, b.z, b.wide * 0.5f, 0);
        high[0].y = high[1].y = a.top;
        high[2].y = high[3].y = b.top;
        solid.Between(HullRing(a.z, a.wide, b.z, b.wide, -3.2f), high);
    }
    solid.Between({{-0.4f, 1.4f, -15.4f},
                   {0.4f, 1.4f, -15.4f},
                   {2.1f, 1.4f, -10},
                   {0.3f, 1.4f, 12},
                   {-0.3f, 1.4f, 12},
                   {-2.1f, 1.4f, -10}},
                  {{-0.4f, 6.1f, -14.2f},
                   {0.4f, 6.1f, -14.2f},
                   {1.5f, 6.1f, -10},
                   {0.3f, 6.1f, 2},
                   {-0.3f, 6.1f, 2},
                   {-1.5f, 6.1f, -10}});
    solid.Box({-0.15f, -1.2f, 42}, {0.15f, 4, 52});
    AddGeometries(lods, solid.Finish(), 3000000);
    Write(context, "gr_submarine", lods);
    return true;
}

bool FitUh60Screens(
    Lods& lods, const std::function<std::string(const std::string&, int, int, const std::vector<uint8_t>&)>& picture,
    const std::function<std::string(const std::string&, uint8_t)>& plain)
{
    auto isPanel = [](const MLOD::WriterFace& face)
    {
        const std::string t = Lower(face.texture);
        return t.find("uh60_pilot_palubka1") != std::string::npos ||
               t.find("uh60_pilot_palubka2") != std::string::npos || t.find("uh60_pilot_palubka3") != std::string::npos;
    };
    std::string panel, pages, hands;
    std::vector<Vec3> clock; // (its middle, and out from it)
    for (Lod& lod : lods)
    {
        const auto first = std::find_if(lod.faces.begin(), lod.faces.end(), isPanel);
        if (first == lod.faces.end())
        {
            continue;
        }
        if (panel.empty())
        {
            panel = picture("uh60m_panel", PanelWide, PanelHigh, PaintUh60Panel(PanelWide, PanelHigh));
            pages = plain("mfd_pages", 4);
            hands = plain("clock_hands", 214);
        }
        // the gauges and their needles, on and just behind the panel
        DropFaces(lod,
                  [&](const MLOD::WriterFace& face)
                  {
                      const std::string t = Lower(face.texture);
                      if (isPanel(face) || t.find("palub_sir") != std::string::npos)
                      {
                          return false;
                      }
                      return std::all_of(face.vertices.begin(), face.vertices.end(),
                                         [&](const MLOD::WriterVertex& v)
                                         {
                                             const auto& p = lod.points[v.point];
                                             return std::fabs(p.x) < 0.78f && p.y > -1.32f && p.y < -0.93f &&
                                                    p.z > -5.80f && p.z < -5.55f;
                                         });
                  });
        // (down the slope: 0 at its top edge; the pilots' side is +Z)
        const float lean = (-5.628f + 5.737f) / PanelSlope, down = (PanelBottom - PanelTop) / PanelSlope;
        constexpr float PixelsHigh = 2 * PanelHalf / 4; // (the picture is four times as wide as high)
        for (auto& face : lod.faces)
        {
            if (isPanel(face))
            {
                face.texture = panel;
                for (auto& v : face.vertices)
                {
                    const auto& p = lod.points[v.point];
                    v.u = (PanelHalf - p.x) / (2 * PanelHalf);
                    v.v = std::min((PanelTop - p.y) / -down / PixelsHigh, 0.999f);
                }
            }
        }
        // (the pilots' right positive, as the picture)
        const float l = std::hypot(lean, down);
        const Vec3 out{0, lean / l * 0.003f, -down / l * 0.003f}; // (towards the seats)
        PanelScreens([&](float across, float t)
                     { return Vec3{-across, PanelTop + down * t, -5.737f + lean * t} + out; },
                     {0, -lean / l, down / l}, pages,
                     [&](const std::string& texture, const std::vector<Corner>& corners)
                     { AddFace(lod, texture, corners); });
        auto off = [&](float across, float t, float over)
        { return Vec3{-across, PanelTop + down * t, -5.737f + lean * t} + Vec3{0, lean / l * over, -down / l * over}; };
        PanelClock(off, {0, -lean / l, down / l}, hands,
                   [&](const std::string& texture, const std::vector<Corner>& corners, const char* name)
                   {
                       const size_t points = lod.points.size();
                       AddFace(lod, texture, corners);
                       if (std::none_of(lod.selections.begin(), lod.selections.end(),
                                        [&](const MLOD::WriterSelection& s) { return s.name == name; }))
                       {
                           MLOD::WriterSelection added;
                           added.name = name;
                           lod.selections.push_back(std::move(added));
                       }
                       for (auto& s : lod.selections)
                       {
                           s.pointWeights.resize(lod.points.size(), 0.0f);
                           s.faces.resize(lod.faces.size(), false);
                           if (s.name == name)
                           {
                               std::fill(s.pointWeights.begin() + points, s.pointWeights.end(), 1.0f);
                               s.faces.back() = true;
                           }
                       }
                   });
        clock = {off(0, ClockDown, 0), off(0, ClockDown, 0.1f)};
    }
    for (Lod& lod : lods)
    {
        if (!clock.empty() && std::fabs(lod.resolution - MLOD::LodMemory) < 1e13f)
        {
            AddPoint(lod, clock[0], {"gp clock"});
            AddPoint(lod, clock[1], {"gp clock out"});
        }
    }
    return !panel.empty();
}
} // namespace PoseidonTools::GhostReconVehicles
