#include <catch2/catch_test_macros.hpp>
#include <Poseidon/World/Terrain/GrassStrips.hpp>

#include <random>
#include <vector>

using namespace Poseidon;

namespace
{
constexpr int kSize = 256;

struct Meadow
{
    std::vector<float> texels = std::vector<float>(kSize * kSize * 4);
    float view[16]{}, proj[16]{};
    GrassStrips::Ring ring{};

    Meadow(float yaw, float pitch, float eye, unsigned seed)
    {
        std::mt19937 rng(seed);
        for (int j = 0; j < kSize; j++)
        {
            for (int i = 0; i < kSize; i++)
            {
                float* t = &texels[(j * kSize + i) * 4];
                t[0] = 20 + 6 * std::sin(i * 0.05f) + 4 * std::cos(j * 0.07f);
                const bool bare = ((i / 12) + (j / 12)) % 3 == 0; // a road, a field, a house
                t[1] = bare ? 0.0f : 0.35f;
                t[2] = bare ? 0.0f : 0.2f + 0.3f * static_cast<float>(rng() % 100) / 100.0f;
            }
        }
        const float c = std::cos(yaw), s = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
        // the camera's right, up and forward, as columns
        const float right[3] = {c, 0, -s}, up[3] = {-s * sp, cp, -c * sp}, fwd[3] = {s * cp, sp, c * cp};
        for (int i = 0; i < 3; i++)
            view[i * 4] = right[i], view[i * 4 + 1] = up[i], view[i * 4 + 2] = fwd[i];
        view[15] = 1;
        proj[0] = 1.2f, proj[5] = 2.1f, proj[10] = 1.0f, proj[11] = 1.0f, proj[14] = -0.1f;
        ring = {{2128.3f, 0, 5127.6f}, view, proj, texels.data(), kSize, 2000, 5000, 1, 0.45f, 30, 60, 0, 2.0f};
        ring.camera[1] = Ground(ring.camera[0], ring.camera[2]) + eye;
        ring.side = static_cast<int>(std::ceil(2 * ring.outer / ring.spacing)) + 2;
    }
    const float* Texel(float x, float z) const
    {
        const int i = static_cast<int>(x - 2000), j = static_cast<int>(z - 5000);
        return i < 0 || j < 0 || i >= kSize || j >= kSize ? nullptr : &texels[(j * kSize + i) * 4];
    }
    float Ground(float x, float z) const { return Texel(x, z)[0]; }
};
} // namespace

TEST_CASE("GrassStrips: every clump that can be seen is drawn once", "[World][Clutter]")
{
    std::mt19937 rng(5);
    std::uniform_real_distribution<float> u(0, 1);
    for (int round = 0; round < 40; round++)
    {
        const Meadow s(u(rng) * 6.28f, u(rng) * 1.6f - 0.8f, round % 4 ? 1.7f : 25.0f, round);
        const auto& r = s.ring;
        std::vector<GrassStrips::Strip> strips;
        GrassStrips::Find(r, strips);
        std::vector<int> drawn(r.side * r.side);
        for (const auto& t : strips)
        {
            REQUIRE((t.x0 >= 0 && t.z0 >= 0 && t.x0 + t.w <= r.side && t.z0 + t.h <= r.side));
            for (int z = t.z0; z < t.z0 + t.h; z++)
                for (int x = t.x0; x < t.x0 + t.w; x++)
                    drawn[z * r.side + x]++;
        }
        int missed = 0, twice = 0, seen = 0, total = 0;
        for (int z = 0; z < r.side; z++)
        {
            for (int x = 0; x < r.side; x++)
            {
                const int n = drawn[z * r.side + x];
                total += n;
                twice += n > 1;
                const float wx = (std::floor(r.camera[0] / r.spacing) + x - r.side / 2 + u(rng)) * r.spacing;
                const float wz = (std::floor(r.camera[2] / r.spacing) + z - r.side / 2 + u(rng)) * r.spacing;
                const float d = std::hypot(wx - r.camera[0], wz - r.camera[2]);
                const float* t = s.Texel(wx, wz);
                if (!t || t[1] == 0 || d > r.outer || d < r.inner)
                    continue;
                // some point of a blade in it, leaning as far as it may
                const float p[3] = {wx - r.camera[0] + (u(rng) - 0.5f) * 2, t[0] - r.camera[1] + u(rng) * t[2],
                                    wz - r.camera[2] + (u(rng) - 0.5f) * 2};
                float v[3], q[4];
                for (int i = 0; i < 3; i++)
                    v[i] = p[0] * s.view[i] + p[1] * s.view[4 + i] + p[2] * s.view[8 + i];
                q[0] = v[0] * s.proj[0], q[1] = v[1] * s.proj[5], q[3] = v[2];
                if (q[3] > 0 && std::abs(q[0]) < q[3] && std::abs(q[1]) < q[3])
                {
                    seen++;
                    missed += n == 0;
                }
            }
        }
        CHECK(missed == 0);
        CHECK(twice == 0);
        CHECK((seen == 0 || total > 0));
        CHECK(total < r.side * r.side * 6 / 10); // (and most of the rest is not)
    }
}
