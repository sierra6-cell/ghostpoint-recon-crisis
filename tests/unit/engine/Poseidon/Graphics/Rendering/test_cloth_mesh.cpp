#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Downwash.hpp>
#include <Poseidon/Graphics/Rendering/Effects/WindDust.hpp>
#include <Poseidon/Graphics/Rendering/Shape/ClothMesh.hpp>

#include <cmath>
#include <map>

using namespace Poseidon;
using Catch::Approx;
using Foundation::Vector3;

namespace
{
// A ridge tent 4 m long (its ridge along z, 2 m up) and a net 10 cm over one side of it.
ClothMesh::Source Tent()
{
    ClothMesh::Source tent;
    for (const float lift : {0.0f, 0.1f})
    {
        for (const float z : {-2.0f, 2.0f})
        {
            tent.pos.push_back(Vector3(-2, lift, z));
            tent.pos.push_back(Vector3(0, 2 + lift, z));
            tent.pos.push_back(Vector3(2, lift, z));
        }
    }
    const auto face = [&](std::vector<int> v, bool net)
    {
        ClothMesh::Face f;
        f.v = std::move(v), f.cloth = true, f.net = net;
        tent.faces.push_back(f);
    };
    face({0, 1, 4, 3}, false);
    face({1, 2, 5, 4}, false);
    face({6, 7, 10, 9}, true);
    return tent;
}
} // namespace

TEST_CASE("a tent is cut fine without gaps, still at its ridge and the ground", "[cloth]")
{
    const ClothMesh::Source tent = Tent();
    const ClothMesh::Mesh mesh = ClothMesh::Build(tent, 0.35f);
    std::vector<Vector3> pos = tent.pos;
    for (const auto& [a, b] : mesh.middles)
    {
        REQUIRE(a < static_cast<int>(pos.size()));
        REQUIRE(b < static_cast<int>(pos.size()));
        pos.push_back((pos[a] + pos[b]) * 0.5f);
    }
    REQUIRE(mesh.moves.size() == pos.size() * 4);
    REQUIRE(mesh.split.size() == tent.faces.size());
    float area = 0;
    for (const auto& face : mesh.split)
    {
        std::map<std::pair<int, int>, int> edges;
        for (const auto& t : face)
        {
            const Vector3 cross = (pos[t[1]] - pos[t[0]]).CrossProduct(pos[t[2]] - pos[t[0]]);
            area += cross.Size() / 2;
            for (int i = 0; i < 3; i++)
            {
                const int a = t[i], b = t[(i + 1) % 3];
                CHECK(pos[a].Distance(pos[b]) <= 0.35f);
                edges[{std::min(a, b), std::max(a, b)}]++;
            }
        }
        // (an edge with one triangle is on the rim of it: else there is a gap)
        for (const auto& [edge, count] : edges)
        {
            const Vector3 m = (pos[edge.first] + pos[edge.second]) * 0.5f;
            const float y = m.Y() - (&face == &mesh.split[2] ? 0.1f : 0.0f);
            const bool rim = std::fabs(std::fabs(m.Z()) - 2) < 1e-3f || y < 1e-3f || y > 2 - 1e-3f;
            CHECK(count == (rim ? 1 : 2));
        }
    }
    CHECK(area == Approx(3 * 4 * std::sqrt(8.0f)).epsilon(0.001));
    float most = 0;
    for (size_t i = 0; i < pos.size(); i++)
    {
        const Vector3 move(mesh.moves[i * 4], mesh.moves[i * 4 + 1], mesh.moves[i * 4 + 2]);
        most = std::max(most, move.Size());
        if (pos[i].Y() < 0.02f || std::fabs(pos[i].X()) < 1e-3f)
        {
            CHECK(move.Size() < 0.005f);
        }
        if (move.Size() > 0.02f)
        {
            CHECK(move.Y() > 0); // outwards
        }
    }
    CHECK(most > 0.05f);
    // the net over it goes the same way as the tent under it, as far
    const auto near = [&](const Vector3& p, size_t from, size_t to)
    {
        Vector3 found(0, 0, 0);
        float best = 1e9f;
        for (size_t i = from; i < to; i++)
        {
            if (const float d = pos[i].Distance(p); d < best)
            {
                best = d, found = Vector3(mesh.moves[i * 4], mesh.moves[i * 4 + 1], mesh.moves[i * 4 + 2]);
            }
        }
        return found;
    };
    const Vector3 both = near(Vector3(-1, 1.0f, 0), 0, pos.size()), over = near(Vector3(-1, 1.1f, 0), 0, pos.size());
    CHECK((both - over).Size() < 0.015f);
}

TEST_CASE("what is cloth goes by all of a model's textures", "[cloth]")
{
    using ClothMesh::KindsOf;
    CHECK(KindsOf({"5t_plachta_str", "5t_kolo"})[0].cloth == false); // (a rigid box in its colours)
    CHECK(KindsOf({"5t_plachta_str", "5t_plachta_hor"})[0].truck);
    CHECK(KindsOf({"mask_sit_2x1_ridka"})[0].net);
    CHECK_FALSE(KindsOf({"astan_side1"})[0].cloth);
    CHECK_FALSE(KindsOf({"stan_snura", "stan2_side"})[0].cloth); // (a rope)
    CHECK(KindsOf({"stan_snura", "stan2_side"})[1].cloth);
}

TEST_CASE("a rotor's wash is felt as it raises dust, far out, and not from high up", "[cloth]")
{
    using namespace Downwash;
    static const int who = 0;
    const auto at = [&](float height, float out)
    {
        Note(&who, Vector3(5000, height, 5000), 7, 22, 0, 1);
        return Velocity(Vector3(5000 + out, 1.2f, 5000), 1).Size();
    };
    CHECK(at(8, 10) > 12);
    CHECK(at(8, 28) > 3);
    CHECK(at(29, 10) > 4);
    CHECK(at(60, 10) == 0);
    CHECK(at(8, 45) == 0);
    GRotors[0].time = -100;
}

TEST_CASE("only a dry wind lifts dust, and loose snow", "[cloth]")
{
    using WindDust::Lifted;
    CHECK(Lifted(3, 0, 1e4f, 0, 0) == 0);
    CHECK(Lifted(9, 0, 1e4f, 0, 0) > 0.5f);
    CHECK(Lifted(9, 0.3f, 0, 0, 0) == 0);
    CHECK(Lifted(9, 0, 60, 0, 0) < 0.1f);
    CHECK(Lifted(9, 0, 60, 0.8f, 0) > 0.5f);
    CHECK(Lifted(9, 0, 1e4f, 0.8f, 0.6f) == 0);
}
