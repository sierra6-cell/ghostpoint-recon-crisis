#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <Poseidon/Graphics/Rendering/Effects/AirMoves.hpp>
#include <Poseidon/Graphics/Rendering/Effects/Downwash.hpp>
#include <Poseidon/Graphics/Rendering/Effects/WindDust.hpp>
#include <Poseidon/Graphics/Rendering/Shape/ClothMesh.hpp>

#include <array>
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
    CHECK(KindsOf({"5t_plachta_str", "5t_plachta_hor"})[0].cloth);
    CHECK(KindsOf({"5t_plachta_str", "5t_plachta_hor"})[0].hem > 0); // (its foot is the bed's)
    CHECK(KindsOf({"v3s_kisna_s", "v3s_kisna_t"})[0].cloth);
    CHECK_FALSE(KindsOf({"v3s_kisna_b", "v3s_kisna_bd"})[0].cloth); // (the repair truck: no canvas)
    CHECK(KindsOf({"mutt_plachtag"})[0].cloth);
    CHECK_FALSE(KindsOf({"uazbck"})[0].cloth); // (no canvas top on it)
    CHECK(KindsOf({"uazbck", "uaztop"})[0].cloth);
    const ClothMesh::Kind cover = KindsOf({"iw_srifle_m24_camo"})[0];
    CHECK(cover.cover);
    CHECK_FALSE(cover.cloth);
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

TEST_CASE("a gun's cover only lifts off it, as one where its parts meet", "[cloth]")
{
    // (two sides of a box's edge, each with corners of its own there)
    ClothMesh::Source box;
    const auto side = [&](std::vector<Vector3> at)
    {
        ClothMesh::Face f;
        f.cover = true;
        for (const Vector3& p : at)
        {
            f.v.push_back(static_cast<int>(box.pos.size()));
            box.pos.push_back(p);
        }
        box.faces.push_back(f);
    };
    side({{0, 0, 0}, {0, 0, 0.1f}, {0.3f, 0, 0.1f}, {0.3f, 0, 0}}); // (up)
    side({{0, 0, 0}, {0.3f, 0, 0}, {0.3f, -0.1f, 0}, {0, -0.1f, 0}}); // (toward -z)
    const ClothMesh::Mesh mesh = ClothMesh::Build(box, 0.35f);
    std::vector<Vector3> pos = box.pos;
    for (const auto& [a, b] : mesh.middles)
    {
        pos.push_back((pos[a] + pos[b]) * 0.5f);
    }
    REQUIRE(mesh.moves.size() == pos.size() * 4);
    CHECK(pos.size() > box.pos.size());
    for (size_t i = 0; i < pos.size(); i++)
    {
        const Vector3 move(mesh.moves[i * 4], mesh.moves[i * 4 + 1], mesh.moves[i * 4 + 2]);
        CHECK(mesh.moves[i * 4 + 3] == 1);
        CHECK(move.Y() >= 0);
        CHECK(move.Z() <= 0);
        CHECK(move.Size() > 0.004f);
        CHECK(move.Size() <= ClothMesh::CoverReach * 1.001f);
        if (std::fabs(pos[i].Y()) < 1e-4f && std::fabs(pos[i].Z()) < 1e-4f)
        {
            CHECK(move.Y() == Approx(-move.Z()).epsilon(0.6)); // (no crack opens along it)
        }
    }
}

TEST_CASE("a light wind comes in gusts with calm between, a strong one never stops", "[cloth]")
{
    using AirMoves::Gust;
    const Vector3 here(5000, 0, 5000);
    const auto over = [&](float speed)
    {
        float least = 1e9f, most = 0, calm = 0;
        int spells = 0;
        bool up = false;
        const int steps = 6000; // (ten minutes)
        for (int i = 0; i < steps; i++)
        {
            const float blows = Gust(speed, here, 1000 + i * 0.1f);
            least = std::min(least, blows), most = std::max(most, blows);
            calm += blows < 0.5f;
            const bool now = blows > 1.2f;
            spells += now && !up;
            up = now;
            // (never a jolt)
            CHECK(std::fabs(Gust(speed, here, 1000.1f + i * 0.1f) - blows) < 0.9f);
        }
        return std::array<float, 4>{least, most, calm / steps, static_cast<float>(spells)};
    };
    const auto light = over(3), strong = over(10);
    CHECK(light[0] < 0.4f);
    CHECK(light[1] > 1.8f);
    CHECK(light[2] > 0.5f); // (calm more than half of the time)
    CHECK(light[3] > 20);
    CHECK(strong[0] > 0.85f);
    CHECK(strong[1] > 1.4f);
    CHECK(strong[3] > 15);
    CHECK(Gust(3, here, 1234.5f) == Gust(3, here, 1234.5f)); // (the same for all who ask)
}

TEST_CASE("a blast and a tank's gun push the air out, briefly", "[cloth]")
{
    using namespace AirMoves;
    for (Blast& b : GBlasts)
    {
        b = Blast();
    }
    const Vector3 at(5000, 1, 5000);
    NoteExplosion(at, 400, 10, 100);
    const Vector3 push = Pushed(at + Vector3(10, 0, 0), 100.2f);
    CHECK(push.X() > 4);
    CHECK(std::fabs(push.Z()) < 0.01f);
    CHECK(Pushed(at + Vector3(10, 0, 0), 99).Size() == 0);
    CHECK(Pushed(at + Vector3(10, 0, 0), 104).Size() < 0.1f);
    CHECK(Pushed(at + Vector3(80, 0, 0), 100.5f).Size() == 0);
    static const int gun = 0;
    const Vector3 far = at + Vector3(500, 0, 0);
    for (int i = 0; i < 20; i++) // (a machine gun: one place, not all eight)
    {
        NoteShot(&gun, far, false, 100.1f + i * 0.08f);
    }
    CHECK(Pushed(far + Vector3(2, 0, 0), 101.65f).X() > 2);
    CHECK(Pushed(at + Vector3(10, 0, 0), 100.2f).X() > 4);
    for (Blast& b : GBlasts)
    {
        b = Blast();
    }
}

TEST_CASE("only a dry wind lifts dust, and loose snow", "[cloth]")
{
    using WindDust::Lifted;
    CHECK(Lifted(2.5f, 0, 1e4f, 0, 0) == 0);
    CHECK(Lifted(5, 0, 1e4f, 0, 0) > 0.1f);
    CHECK(Lifted(9, 0, 1e4f, 0, 0) > 0.5f);
    CHECK(Lifted(9, 0.3f, 0, 0, 0) == 0);
    CHECK(Lifted(9, 0, 60, 0, 0) < 0.1f);
    CHECK(Lifted(9, 0, 60, 0.8f, 0) > 0.5f);
    CHECK(Lifted(9, 0, 1e4f, 0.8f, 0.6f) == 0);
}
