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

constexpr float LodViewCargo = 1200;
constexpr float LodRoadway = 3e15f;
constexpr float LodLandContact = 2e15f;

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 Cross(const Vec3& a, const Vec3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec3& a) { return std::sqrt(Dot(a, a)); }

// Ghost Recon's vehicles (X forward, Y left, Z up) in a model file's frame
// (front -Z, left +X, up +Y). It changes handedness: faces keep their corners'
// order, and the cross product of a face's edges points into the solid.
Vec3 ToFile(const Vec3& v) { return {v.y, v.z, -v.x}; }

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

bool StartsWith(const std::string& s, const char* start) { return s.rfind(start, 0) == 0; }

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
    std::cout << "  " << name << ".p3d: " << lods.front().faces.size() << " faces, " << lods.size() << " LODs" << std::endl;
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
    // moved by `shift`; those of see-through textures last
    void Faces(LodMaker& maker, const Context& context, const Vec3& shift,
               const std::function<bool(const std::string& object, const GR::Mesh&, std::vector<std::string>&)>& part) const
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
                        const std::string texture = context.texture(file, name, false);
                        for (const auto& f : mesh.faces)
                        {
                            std::vector<Corner> corners;
                            for (int c = 0; c < 3; c++)
                            {
                                corners.push_back({ToFile(place.Apply(object.positions[f.position[c]])) + shift,
                                                   ToFile(place.Turn(mesh.normals[f.corner[c]])), mesh.uvs[f.corner[c]].x,
                                                   mesh.uvs[f.corner[c]].y});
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

// Moves every point of a LOD (its selections by point)
void MovePoints(Lod& lod, const std::function<Vec3(const Vec3&, const std::function<bool(const char*)>&)>& move)
{
    for (size_t i = 0; i < lod.points.size(); i++)
    {
        auto in = [&](const char* start)
        {
            return std::any_of(lod.selections.begin(), lod.selections.end(),
                               [&](const MLOD::WriterSelection& s)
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
        {
            return p.x >= lo.x && p.x <= hi.x && p.y >= lo.y && p.y <= hi.y && p.z >= lo.z && p.z <= hi.z;
        };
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
                            corners.push_back({placed[c], Place(mesh.normals[f.corner[c]] + Vec3{cx, cy, 0}),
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
    auto corner = [&](const Vec3& p, const Vec3& normal, float u, float v) { return Corner{p, normal, u, v}; };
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
        visual.Face(texture, {corner(b, side, w, 0), corner(a, side, 0, 0), corner(a - down, side, 0, h), corner(b - down, side, w, h)},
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
    // coxswain by the motor (its tiller to his right)
    auto crew = [](LodMaker& maker)
    {
        maker.Proxy("pbrdriver.01", {0.62f, 0.12f, 1.35f}, 0);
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
        boat.Faces(maker, context, {}, [](const std::string&, const GR::Mesh&, std::vector<std::string>&) { return true; });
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
    // (what floats and what grounds: its bottom, 18 points)
    LodMaker contact(LodLandContact);
    for (int i = 0; i < 6; i++)
    {
        for (const float side : {-0.6f, 0.0f, 0.6f})
        {
            contact.Point({side, side == 0 ? -0.2f : -0.12f, -1.7f + 0.7f * i}, {{"contact", 1.0f}});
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
                    // (its cupola higher than the T-55's)
                    return Vec3{p.x, p.y + (commander ? 0.14f : 0.0f), p.z};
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
                           return Vec3{p.x, p.y + pivot.y + 0.529f,
                                       p.z < -1 ? tip.z + (p.z + 4.27f) * 0.9f : p.z};
                       }
                       return in("otocvez") || in("otocvelitele") || in("turet") ? p : Vec3{p.x, p.y, stretch(p.z)};
                   });
        out.push_back(lod);
    }
    Write(context, "gr_t62", out);
    return true;
}

// The MH-60K: Ghost Recon's fuselage, tanks and refuelling probe, with the
// UH-60's rotors, cockpit, crew and named points; its own two crewmen, part of
// the model, left out for real ones.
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
    // (the pilots sit further forward in the longer nose, the cabin's floor is higher)
    const Vec3 pilots{0, 0.20f, -1.10f}, cabin{0, 0.16f, -0.9f};
    // the stock shapes drawn out to the real one's height and length of tail
    auto fit = [](const Vec3& p)
    { return Vec3{p.x, p.y < -2.4f ? p.y : -2.6f + (p.y + 2.6f) * 1.28f, p.z > 0 ? p.z * 1.13f : p.z * 1.05f}; };
    auto isMain = [](const std::string& name) { return StartsWith(Lower(name), "velka vrtule"); };
    auto isTail = [](const std::string& name) { return StartsWith(Lower(name), "mala vrtule"); };

    Lods out;
    for (Lod& lod : lods)
    {
        if (lod.resolution < 900)
        {
            LodMaker maker(lod.resolution);
            const bool near = lod.resolution < 4;
            helicopter.Faces(maker, context, shift,
                             [&](const std::string& object, const GR::Mesh& mesh, std::vector<std::string>&)
                             {
                                 const std::string texture = Lower(helicopter.model.textures[mesh.textureIndex].name);
                                 return object.find("<blade") == std::string::npos &&
                                        texture.find("crew") == std::string::npos &&
                                        texture.find("blade") == std::string::npos &&
                                        (near || texture.find("interior") == std::string::npos);
                             });
            auto any = [&](size_t f, const std::function<bool(const std::string&)>& name)
            {
                return std::any_of(lod.selections.begin(), lod.selections.end(), [&](const MLOD::WriterSelection& s)
                                   { return f < s.faces.size() && s.faces[f] && name(s.name); });
            };
            auto wanted = [&](const std::string& name)
            { return isMain(name) || isTail(name) || StartsWith(name, "proxy:") || name == "l svetlo" || name == "p svetlo"; };
            maker.Copy(
                lod, [&](size_t f) { return any(f, wanted); },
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
            Lod made = maker.Finish();
            made.properties = lod.properties;
            out.push_back(std::move(made));
            continue;
        }
        if (lod.resolution < 2000)
        {
            out.push_back(lod); // (from inside: the UH-60's)
            continue;
        }
        MovePoints(lod,
                   [&](const Vec3& p, const std::function<bool(const char*)>& in)
                   {
                       return in("velka osa")   ? p + mainRotor
                              : in("mala osa") ? p + tailRotor
                                               : fit(p);
                   });
        out.push_back(lod);
    }
    Write(context, "gr_mh60k", out);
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
    ship.Faces(road, context,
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
    static const Frame frames[] = {{-38.6f, 0.05f, 0.1f, 6.25f}, {-24.8f, 3.4f, 3.9f, 5.65f}, {-10.9f, 5.7f, 7.0f, 5.05f},
                                   {-2.0f, 6.2f, 7.3f, 4.8f},    {22.0f, 6.2f, 7.3f, 4.8f},   {38.7f, 5.1f, 6.3f, 4.8f}};
    for (size_t i = 0; i + 1 < std::size(frames); i++)
    {
        const Frame &a = frames[i], &b = frames[i + 1];
        // (the bow rakes forward over the water)
        const float bow = i == 0 ? 4.0f : 0.0f;
        std::vector<Vec3> low = HullRing(a.z + bow, a.water, b.z, b.water, -3.0f), high = HullRing(a.z, a.deck, b.z, b.deck, 0);
        high[0].y = high[1].y = a.top - 0.03f;
        high[2].y = high[3].y = b.top - 0.03f;
        solid.Between(low, high);
        // its rails (a gap where the brow comes aboard)
        for (const float side : {-1.0f, 1.0f})
        {
            const float to = i + 2 == std::size(frames) && side > 0 ? 32.4f : b.z;
            const float wide = a.deck + (b.deck - a.deck) * (to - a.z) / (b.z - a.z);
            const float topTo = a.top + (b.top - a.top) * (to - a.z) / (b.z - a.z);
            std::vector<Vec3> rail{{side * a.deck, a.top, a.z}, {side * (a.deck + 0.1f), a.top, a.z},
                                   {side * (wide + 0.1f), topTo, to}, {side * wide, topTo, to}};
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
    solid.Between({{-3.1f, 4.8f, 2.2f}, {3.0f, 4.8f, 2.2f}, {6.0f, 4.8f, 8.2f}, {3.0f, 4.8f, 13.2f}, {-3.1f, 4.8f, 13.2f}, {-6.1f, 4.8f, 8.2f}},
                  {{-2.9f, 7.37f, 2.2f}, {2.7f, 7.37f, 2.2f}, {5.7f, 7.37f, 8.2f}, {2.7f, 7.37f, 13.2f}, {-2.9f, 7.37f, 13.2f}, {-5.9f, 7.37f, 8.2f}});
    solid.Box({-3.0f, 4.8f, 13.2f}, {2.9f, 7.37f, 27.2f});
    solid.Box({-2.1f, 4.8f, 28.3f}, {2.1f, 7.9f, 32.7f});
    solid.Box({-1.3f, 7.4f, 15.6f}, {1.3f, 12.6f, 18.2f});
    for (const float side : {-1.0f, 1.0f})
    {
        solid.Between({{side * 2.95f, 6.6f, -13.3f}, {side * 5.05f, 6.6f, -13.3f}, {side * 5.05f, 5.1f, -1.2f}, {side * 2.95f, 5.1f, -1.2f}},
                      {{side * 2.95f, 10.0f, -13.3f}, {side * 5.05f, 10.0f, -13.3f}, {side * 5.05f, 7.2f, -1.2f}, {side * 2.95f, 7.2f, -1.2f}});
    }
    AddGeometries(lods, solid.Finish(), 400000);
    lods.push_back(road.Finish());
    lods.push_back(Memory({{"gp_brow", {BrowTo, Pier, BrowZ}},
                           {"gp_sam", {0, 7.4f, 24.5f}},
                           {"gp_papers", {4.6f, 4.85f, 15.0f}}}));
    Write(context, "gr_missile_ship", lods);

    // 10 m of a pier on piles, along Z, its top where the brow comes down
    LodMaker pier(1), pierRoad(LodRoadway);
    const std::string pile = context.texture(file, "mp05_conctere_generic.rsb", false);
    Plank(pier, pierRoad, concrete, {{{-1.6f, Pier, -5}, {1.6f, Pier, -5}, {1.6f, Pier, 5}, {-1.6f, Pier, 5}}}, 0.35f, 3);
    Solids pierSolid(MLOD::LodGeometry);
    pierSolid.Box({-1.6f, Pier - 0.35f, -5}, {1.6f, Pier - 0.02f, 5});
    for (const float x : {-1.25f, 1.25f})
    {
        for (const float z : {-3.6f, 0.0f, 3.6f})
        {
            pierSolid.Box({x - 0.2f, -8, z - 0.2f}, {x + 0.2f, Pier - 0.35f, z + 0.2f});
            const Vec3 ring[] = {{x - 0.2f, 0, z - 0.2f}, {x + 0.2f, 0, z - 0.2f}, {x + 0.2f, 0, z + 0.2f}, {x - 0.2f, 0, z + 0.2f}};
            const Vec3 sides[] = {{0, 0, -1}, {1, 0, 0}, {0, 0, 1}, {-1, 0, 0}};
            for (int i = 0; i < 4; i++)
            {
                const Vec3 a = ring[i], b = ring[(i + 1) % 4], top{0, Pier - 0.35f, 0}, bottom{0, -8, 0};
                std::vector<Corner> face{{a + top, sides[i], 0, 0}, {b + top, sides[i], 0.2f, 0},
                                         {b + bottom, sides[i], 0.2f, 4}, {a + bottom, sides[i], 0, 4}};
                if (Dot(Cross(face[1].p - face[0].p, face[2].p - face[0].p), sides[i]) > 0)
                {
                    std::reverse(face.begin(), face.end());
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
    auto take = [](const std::string& texture, const std::array<Vec3, 3>&) { return texture.find("sub") != std::string::npos; };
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
    static const Frame frames[] = {{-52.5f, 4.2f, 1.2f}, {-43.4f, 5.0f, 1.65f}, {18.7f, 5.0f, 1.45f}, {34.4f, 3.6f, 0.6f}, {52.0f, 0.6f, -1.2f}};
    for (size_t i = 0; i + 1 < std::size(frames); i++)
    {
        const Frame &a = frames[i], &b = frames[i + 1];
        std::vector<Vec3> high = HullRing(a.z, a.wide * 0.5f, b.z, b.wide * 0.5f, 0);
        high[0].y = high[1].y = a.top;
        high[2].y = high[3].y = b.top;
        solid.Between(HullRing(a.z, a.wide, b.z, b.wide, -3.2f), high);
    }
    solid.Between({{-0.4f, 1.4f, -15.4f}, {0.4f, 1.4f, -15.4f}, {2.1f, 1.4f, -10}, {0.3f, 1.4f, 12}, {-0.3f, 1.4f, 12}, {-2.1f, 1.4f, -10}},
                  {{-0.4f, 6.1f, -14.2f}, {0.4f, 6.1f, -14.2f}, {1.5f, 6.1f, -10}, {0.3f, 6.1f, 2}, {-0.3f, 6.1f, 2}, {-1.5f, 6.1f, -10}});
    solid.Box({-0.15f, -1.2f, 42}, {0.15f, 4, 52});
    AddGeometries(lods, solid.Finish(), 3000000);
    Write(context, "gr_submarine", lods);
    return true;
}
} // namespace PoseidonTools::GhostReconVehicles
