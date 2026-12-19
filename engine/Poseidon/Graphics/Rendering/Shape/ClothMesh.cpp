#include <Poseidon/Graphics/Rendering/Shape/ClothMesh.hpp>

#include <cfloat>
#include <map>
#include <tuple>

namespace Poseidon::ClothMesh
{
namespace
{
using Key = std::tuple<int, int, int>;
Key KeyOf(const Vector3& p)
{
    const auto mm = [](float x) { return static_cast<int>(std::lround(x * 500)); };
    return {mm(p.X()), mm(p.Y()), mm(p.Z())};
}

Vector3 Least(const Vector3& a, const Vector3& b)
{
    return Vector3(std::min(a.X(), b.X()), std::min(a.Y(), b.Y()), std::min(a.Z(), b.Z()));
}
Vector3 Most(const Vector3& a, const Vector3& b)
{
    return Vector3(std::max(a.X(), b.X()), std::max(a.Y(), b.Y()), std::max(a.Z(), b.Z()));
}

// How far `p` is from a triangle.
float DistanceToTriangle(const Vector3& p, const Vector3& a, const Vector3& b, const Vector3& c)
{
    const Vector3 ab = b - a, ac = c - a, n = ab.CrossProduct(ac);
    const float nn = n.SquareSize();
    const auto toEdge = [&](const Vector3& from, const Vector3& along)
    {
        const float t = std::clamp((p - from).DotProduct(along) / std::max(along.SquareSize(), 1e-12f), 0.0f, 1.0f);
        return (p - from - along * t).Size();
    };
    const float edges = std::min({toEdge(a, ab), toEdge(a, ac), toEdge(b, c - b)});
    if (nn < 1e-12f)
    {
        return edges;
    }
    const Vector3 ap = p - a;
    const float v = ap.CrossProduct(ac).DotProduct(n) / nn, w = ab.CrossProduct(ap).DotProduct(n) / nn;
    return v >= 0 && w >= 0 && v + w <= 1 ? std::fabs(ap.DotProduct(n)) / std::sqrt(nn) : edges;
}

struct Triangle
{
    Vector3 a, b, c, lo, hi;
};

void AddAlong(const Vector3& a, const Vector3& b, std::vector<Vector3>& points)
{
    const int steps = std::clamp(static_cast<int>(std::ceil((b - a).Size() / 0.15f)), 1, 60);
    for (int s = 0; s <= steps; s++)
    {
        points.push_back(a + (b - a) * (static_cast<float>(s) / steps));
    }
}

// Points in order of x, for those near a place to be found without going through all.
struct Sorted
{
    std::vector<std::pair<float, int>> order;
    explicit Sorted(const std::vector<Vector3>& points)
    {
        for (size_t i = 0; i < points.size(); i++)
        {
            order.emplace_back(points[i].X(), static_cast<int>(i));
        }
        std::sort(order.begin(), order.end());
    }
    template <class Each> void Near(float x, float within, Each&& each) const
    {
        for (auto it = std::lower_bound(order.begin(), order.end(), std::make_pair(x - within, -1));
             it != order.end() && it->first <= x + within; ++it)
        {
            each(it->second);
        }
    }
};

// The places what is not cloth holds it: along its edges, wherever they come near.
void HeldByOthers(const Source& source, const std::vector<Triangle>& cloth, const Vector3& lo, const Vector3& hi,
                  std::vector<Vector3>& held)
{
    constexpr float Near = 0.12f;
    const auto outside = [](const Vector3& p, const Vector3& l, const Vector3& h)
    {
        return p.X() < l.X() - Near || p.Y() < l.Y() - Near || p.Z() < l.Z() - Near || p.X() > h.X() + Near ||
               p.Y() > h.Y() + Near || p.Z() > h.Z() + Near;
    };
    std::map<Key, bool> seen;
    std::vector<Vector3> along;
    for (const Face& face : source.faces)
    {
        if (face.cloth || face.cover || !face.solid)
        {
            continue;
        }
        along.clear();
        for (size_t i = 0; i < face.v.size(); i++)
        {
            AddAlong(source.pos[face.v[i]], source.pos[face.v[(i + 1) % face.v.size()]], along);
        }
        for (const Vector3& p : along)
        {
            if (outside(p, lo, hi) || !seen.emplace(KeyOf(p), true).second)
            {
                continue;
            }
            if (std::any_of(cloth.begin(), cloth.end(), [&](const Triangle& t)
                            { return !outside(p, t.lo, t.hi) && DistanceToTriangle(p, t.a, t.b, t.c) < Near; }))
            {
                held.push_back(p);
            }
        }
    }
}

// And where it is folded outwards over a frame: a tent's ridge, a cover's hoops.
void HeldByFrames(const Source& source, const Vector3& inside, std::vector<Vector3>& held)
{
    struct Side
    {
        Vector3 out, middle;
    };
    struct Edge
    {
        Vector3 a, b;
        std::vector<Side> sides;
    };
    std::map<std::pair<Key, Key>, Edge> edges;
    for (const Face& face : source.faces)
    {
        if (!face.cloth || face.net)
        {
            continue;
        }
        Vector3 middle(0, 0, 0), out(0, 0, 0);
        const size_t n = face.v.size();
        const Vector3 first = source.pos[face.v[0]];
        for (size_t i = 0; i < n; i++)
        {
            const Vector3 at = source.pos[face.v[i]];
            middle += at * (1.0f / n);
            out += (at - first).CrossProduct(source.pos[face.v[(i + 1) % n]] - first);
        }
        if (out.SquareSize() < 1e-12f)
        {
            continue;
        }
        out = out.Normalized();
        out = out.DotProduct(middle - inside) < 0 ? out * -1.0f : out;
        for (size_t i = 0; i < n; i++)
        {
            const Vector3 a = source.pos[face.v[i]], b = source.pos[face.v[(i + 1) % n]];
            const Key ka = KeyOf(a), kb = KeyOf(b);
            Edge& edge = edges[ka < kb ? std::make_pair(ka, kb) : std::make_pair(kb, ka)];
            edge.a = a, edge.b = b;
            edge.sides.push_back({out, middle});
        }
    }
    for (const auto& [key, edge] : edges)
    {
        bool folded = false;
        for (size_t i = 0; i < edge.sides.size(); i++)
        {
            for (size_t j = i + 1; j < edge.sides.size(); j++)
            {
                const float turn = edge.sides[i].out.DotProduct(edge.sides[j].out);
                const float below = (edge.sides[j].middle - edge.sides[i].middle).DotProduct(edge.sides[i].out);
                folded = folded || (turn < 0.99f && turn > -0.3f && below < 0); // (8 degrees)
            }
        }
        if (folded)
        {
            AddAlong(edge.a, edge.b, held);
        }
    }
}

// Every edge longer than `longest` cut in two, again and again: an edge is cut the same
// whichever face it is looked at from, so no gap opens between them.
void Cut(const Source& source, float longest, std::vector<Vector3>& pos, Mesh& mesh)
{
    std::map<std::pair<int, int>, int> middle;
    const auto halve = [&](int a, int b)
    {
        if ((pos[a] - pos[b]).SquareSize() <= longest * longest)
        {
            return -1;
        }
        const auto [it, fresh] =
            middle.emplace(std::make_pair(std::min(a, b), std::max(a, b)), static_cast<int>(pos.size()));
        if (fresh)
        {
            mesh.middles.push_back(it->first);
            pos.push_back((pos[a] + pos[b]) * 0.5f);
        }
        return it->second;
    };
    mesh.split.resize(source.faces.size());
    for (size_t f = 0; f < source.faces.size(); f++)
    {
        const Face& face = source.faces[f];
        std::vector<std::array<int, 3>>& tris = mesh.split[f];
        for (size_t i = 2; (face.cloth || face.cover) && i < face.v.size(); i++)
        {
            tris.push_back({face.v[0], face.v[i - 1], face.v[i]});
        }
        for (bool done = tris.empty(); !done;)
        {
            std::vector<std::array<int, 3>> finer;
            for (const auto& tri : tris)
            {
                std::array<int, 3> v = tri;
                std::array<int, 3> m = {halve(v[0], v[1]), halve(v[1], v[2]), halve(v[2], v[0])};
                const int cuts = (m[0] >= 0) + (m[1] >= 0) + (m[2] >= 0);
                // (turned for its first side to be one cut, and with two its first two)
                while (cuts > 0 && cuts < 3 && (m[0] < 0 || (cuts == 2 && m[1] < 0)))
                {
                    std::rotate(v.begin(), v.begin() + 1, v.end());
                    std::rotate(m.begin(), m.begin() + 1, m.end());
                }
                switch (cuts)
                {
                    case 0: finer.push_back(v); break;
                    case 1:
                        finer.push_back({v[0], m[0], v[2]});
                        finer.push_back({m[0], v[1], v[2]});
                        break;
                    case 2:
                        finer.push_back({m[0], v[1], m[1]});
                        finer.push_back({v[0], m[0], m[1]});
                        finer.push_back({v[0], m[1], v[2]});
                        break;
                    default:
                        finer.push_back({v[0], m[0], m[2]});
                        finer.push_back({m[0], v[1], m[1]});
                        finer.push_back({m[2], m[1], v[2]});
                        finer.push_back({m[0], m[1], m[2]});
                        break;
                }
            }
            done = finer.size() == tris.size();
            tris = std::move(finer);
        }
    }
}
} // namespace

// A gun's cover: each place lifted off it, all that meet there together. Which way is out
// goes by the way round its faces run, not by the model's normals (reversed in some).
Mesh BuildCover(const Source& source)
{
    Mesh mesh;
    std::vector<Vector3> pos = source.pos;
    Cut(source, CoverCut, pos, mesh);
    std::map<Key, std::pair<Vector3, float>> places;
    std::vector<bool> covers(pos.size(), false);
    for (const auto& tris : mesh.split)
    {
        for (const auto& tri : tris)
        {
            const Vector3 out = (pos[tri[1]] - pos[tri[0]]).CrossProduct(pos[tri[2]] - pos[tri[0]]);
            for (int v : tri)
            {
                covers[v] = true;
                auto& place = places.emplace(KeyOf(pos[v]), std::make_pair(Vector3(0, 0, 0), 0.0f)).first->second;
                place.first += out;
                place.second += out.Size();
            }
        }
    }
    mesh.moves.assign(pos.size() * 4, 0.0f);
    for (size_t v = 0; v < pos.size(); v++)
    {
        if (!covers[v])
        {
            continue;
        }
        // (both sides of a flap: they cancel out, it stays)
        const auto& [sum, all] = places[KeyOf(pos[v])];
        const Vector3 m = all > 1e-12f ? sum * (CoverReach / all) : Vector3(0, 0, 0);
        mesh.moves[v * 4] = m.X(), mesh.moves[v * 4 + 1] = m.Y(), mesh.moves[v * 4 + 2] = m.Z();
        mesh.moves[v * 4 + 3] = 1;
    }
    return mesh;
}

Mesh Build(const Source& source, float longest)
{
    if (std::any_of(source.faces.begin(), source.faces.end(), [](const Face& f) { return f.cover; }))
    {
        return BuildCover(source);
    }
    Mesh mesh;
    std::vector<Triangle> cloth;
    Vector3 lo(FLT_MAX, FLT_MAX, FLT_MAX), hi(-FLT_MAX, -FLT_MAX, -FLT_MAX);
    for (const Face& face : source.faces)
    {
        for (size_t i = 2; face.cloth && i < face.v.size(); i++)
        {
            Triangle t;
            t.a = source.pos[face.v[0]], t.b = source.pos[face.v[i - 1]], t.c = source.pos[face.v[i]];
            t.lo = Least(Least(t.a, t.b), t.c), t.hi = Most(Most(t.a, t.b), t.c);
            lo = Least(lo, t.lo), hi = Most(hi, t.hi);
            cloth.push_back(t);
        }
    }
    if (cloth.empty())
    {
        return mesh;
    }
    std::vector<Vector3> pos = source.pos;
    Cut(source, longest, pos, mesh);

    const Vector3 inside((lo.X() + hi.X()) / 2, lo.Y(), (lo.Z() + hi.Z()) / 2);
    std::vector<Vector3> held;
    HeldByOthers(source, cloth, lo, hi, held);
    HeldByFrames(source, inside, held);

    // the cloth's points, each place once, and the way out of it there
    std::map<Key, int> placeOf;
    std::vector<Vector3> places, outs;
    std::vector<int> at(pos.size(), -1);
    for (const auto& tris : mesh.split)
    {
        for (const auto& tri : tris)
        {
            const Vector3 a = pos[tri[0]];
            Vector3 out = (pos[tri[1]] - a).CrossProduct(pos[tri[2]] - a);
            out = out.DotProduct(a - inside) < 0 ? out * -1.0f : out;
            for (int v : tri)
            {
                if (at[v] < 0)
                {
                    const auto [it, fresh] = placeOf.emplace(KeyOf(pos[v]), static_cast<int>(places.size()));
                    if (fresh)
                    {
                        places.push_back(pos[v]);
                        outs.push_back(Vector3(0, 0, 0));
                    }
                    at[v] = it->second;
                }
                outs[at[v]] += out;
            }
        }
    }
    const float ground = lo.Y() + 0.03f;
    std::vector<Vector3> moves(places.size(), Vector3(0, 0, 0));
    const Sorted supports(held), around(places);
    for (size_t i = 0; i < places.size(); i++)
    {
        const Vector3 p = places[i];
        float away = std::max(std::min(p.Y() - ground, (p.Y() - source.rigidBelow) * 1.5f), 0.0f);
        away *= away;
        supports.Near(p.X(), FarEnough, [&](int h) { away = std::min(away, (p - held[h]).SquareSize()); });
        const float reach = Reach(std::sqrt(away));
        if (reach < 0.0005f)
        {
            continue;
        }
        // (smoothed: the same for what lies just over or under it)
        Vector3 way(0, 0, 0);
        constexpr float Round = 0.6f;
        around.Near(p.X(), Round,
                    [&](int k)
                    { way += outs[k] * std::max(1 - (places[k] - p).SquareSize() / (Round * Round), 0.0f); });
        if (way.SquareSize() > 1e-12f)
        {
            moves[i] = way.Normalized() * reach;
        }
    }
    mesh.moves.assign(pos.size() * 4, 0.0f);
    for (size_t v = 0; v < pos.size(); v++)
    {
        if (at[v] >= 0)
        {
            const Vector3& m = moves[at[v]];
            mesh.moves[v * 4] = m.X(), mesh.moves[v * 4 + 1] = m.Y(), mesh.moves[v * 4 + 2] = m.Z();
        }
    }
    return mesh;
}

std::vector<Kind> KindsOf(const std::vector<std::string>& textures)
{
    const auto starts = [](const std::string& s, const char* with) { return s.rfind(with, 0) == 0; };
    const auto has = [&](const char* with)
    { return std::any_of(textures.begin(), textures.end(), [&](const std::string& t) { return starts(t, with); }); };
    const bool truck5t = has("5t_plachta_hor"), ural = has("ural_kisna_t"), stove = has("stan_komin"),
               lean = has("astan_side2"), v3s = has("v3s_kisna_t"), guaz = has("uaz_strecha_top") && has("guaz_zadek_front"),
               uaz = has("uaztop");
    std::vector<Kind> kinds(textures.size());
    for (size_t i = 0; i < textures.size(); i++)
    {
        const std::string& t = textures[i];
        Kind& kind = kinds[i];
        kind.net = starts(t, "mask_sit_2x1") || starts(t, "maskovaci_sit");
        // (a rifle's camouflage cover: riflecover, scopecover)
        kind.cover = t.find("iw_srifle_m24_c") != std::string::npos;
        const bool truck = (truck5t && starts(t, "5t_plachta")) ||
                           (ural && (starts(t, "ural_kisna") || starts(t, "ural_plachta") || starts(t, "urins"))) ||
                           (v3s && (starts(t, "v3s_kisna") || t == "v3sidein" || t == "v3stropin" || t == "v3sfrtin"));
        // (the jeeps' canvas tops)
        const bool jeep = t == "mutt_plachtag" || (uaz && (t == "uaztop" || t == "uazbck")) ||
                          (guaz && (t == "uaz_strecha_top" || t == "guaz_zadek_front"));
        kind.hem = t == "5t_plachta_str" || t == "ural_kisna_s" ? 0.36f
                   : t == "v3s_kisna_s"                         ? 0.61f
                   : t == "mutt_plachtag"                       ? 0.65f
                   : t == "uazbck"                              ? 0.65f
                   : t == "guaz_zadek_front"                    ? 0.67f
                                                                : -1.0f;
        kind.cloth = kind.net || truck || jeep || starts(t, "stan2_") || (lean && starts(t, "astan_side")) ||
                     (stove && (t == "air_side" || t == "air_front"));
    }
    return kinds;
}
} // namespace Poseidon::ClothMesh
