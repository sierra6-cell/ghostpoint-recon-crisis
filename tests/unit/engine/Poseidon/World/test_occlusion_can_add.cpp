#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Terrain/Occlusion.hpp>

#include <algorithm>
#include <random>
#include <vector>

using namespace Poseidon;

namespace
{
constexpr int kSide = 256;

struct Box
{
    Vector3 minMax[2];
};

// the outline of a box as the camera at the origin sees it, clipped and
// projected as an occluder is, drawn into the buffer
void Draw(Occlusion& occ, const Box& b)
{
    // the box's faces one by one: together they cover its outline
    static const int faces[6][4] = {{0, 1, 3, 2}, {4, 6, 7, 5}, {0, 4, 5, 1}, {2, 3, 7, 6}, {0, 2, 6, 4}, {1, 5, 7, 3}};
    for (const auto& f : faces)
    {
        for (int way = 0; way < 2; way++) // either winding: only one of them draws
        {
            OcclusionPoly p;
            for (int i = 0; i < 4; i++)
            {
                const int c = f[way ? 3 - i : i];
                p.Add(Vector3(b.minMax[c & 1][0], b.minMax[(c >> 1) & 1][1], b.minMax[c >> 2][2]));
            }
            p.Clip(0.01f, 1000.0f, ClipAll);
            if (p.N() < 3)
            {
                continue;
            }
            p.Perspective();
            occ.RenderProjectedPoly(p);
        }
    }
}

// each pixel's nearness, by which of a ladder of distances it hides
std::vector<int> Read(const Occlusion& occ)
{
    std::vector<int> out;
    out.reserve(kSide * kSide);
    for (int x = 0; x < kSide; x++)
    {
        for (int y = 0; y < kSide; y++)
        {
            int lo = -128, hi = 127; // the smallest z that is seen here
            while (lo < hi)
            {
                const int mid = lo + (hi - lo) / 2 - ((hi - lo) < 0);
                if (occ.SampleCoverage(x, y, 0, 0, static_cast<OccZType>(mid)) > 0)
                    hi = mid;
                else
                    lo = mid + 1;
            }
            out.push_back(lo);
        }
    }
    return out;
}

Box At(float x, float y, float z, float w, float h, float d)
{
    return Box{{Vector3(x - w, y - h, z - d), Vector3(x + w, y + h, z + d)}};
}
} // namespace

TEST_CASE("Occlusion::CanAdd leaves out only what changes nothing", "[World][Occlusion]")
{
    std::mt19937 rng(7);
    std::uniform_real_distribution<float> u(0.0f, 1.0f);
    for (int round = 0; round < 6; round++)
    {
        Occlusion all(kSide, kSide), some(kSide, kSide);
        all.Clear();
        some.Clear();
        int left = 0;
        for (int i = 0; i < 1500; i++)
        {
            // near ones first, as the game goes, all round the view
            const float z = 1.0f + 700.0f * static_cast<float>(i) / 1500.0f * (0.7f + 0.6f * u(rng));
            const Box b = At((u(rng) * 4 - 2) * z, (u(rng) * 2.4f - 1.2f) * z, z, 0.1f + 3 * u(rng), 0.2f + 8 * u(rng),
                             0.1f + 3 * u(rng));
            Draw(all, b);
            if (some.CanAdd(MIdentity, b.minMax, ClipAll))
                Draw(some, b);
            else
                left++;
        }
        CHECK(left > 500); // (it is worth asking)
        REQUIRE(Read(all) == Read(some));
    }
}

TEST_CASE("Occlusion::CanAdd: beside the view, hidden, and in plain sight", "[World][Occlusion]")
{
    Occlusion occ(kSide, kSide);
    occ.Clear();
    CHECK(occ.CanAdd(MIdentity, At(0, 0, 50, 5, 5, 1).minMax, ClipAll));
    CHECK_FALSE(occ.CanAdd(MIdentity, At(80, 0, 50, 5, 5, 1).minMax, ClipAll));  // to the right
    CHECK_FALSE(occ.CanAdd(MIdentity, At(0, 0, -50, 5, 5, 1).minMax, ClipAll)); // behind
    CHECK(occ.CanAdd(MIdentity, At(0, 0, 0, 5, 5, 5).minMax, ClipAll));         // round the camera

    Draw(occ, At(0, 0, 20, 10, 10, 1));
    CHECK_FALSE(occ.CanAdd(MIdentity, At(0, 0, 50, 5, 5, 1).minMax, ClipAll)); // behind the near one
    CHECK(occ.CanAdd(MIdentity, At(0, 0, 10, 2, 2, 1).minMax, ClipAll));       // in front of it
    CHECK(occ.CanAdd(MIdentity, At(24, 0, 50, 5, 5, 1).minMax, ClipAll));      // past its edge
}
