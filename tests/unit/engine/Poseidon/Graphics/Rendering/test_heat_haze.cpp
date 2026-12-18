#include <catch2/catch_test_macros.hpp>

#include <Poseidon/Graphics/Rendering/Effects/HeatHaze.hpp>

using Poseidon::HeatHaze::BarrelShimmer;
using Poseidon::HeatHaze::Select;
using Poseidon::HeatHaze::Source;

namespace
{
Source At(float x, float y, float z, float radius, float strength)
{
    Source s;
    s.pos[0] = x, s.pos[1] = y, s.pos[2] = z;
    s.radius = radius;
    s.strength = strength;
    return s;
}
} // namespace

TEST_CASE("Heat haze: a fire's flames close together are one column", "[graphics][heathaze]")
{
    const float cam[3] = {0, 0, 0};
    std::vector<Source> in = {At(10, 0, 0, 1, 0.8f), At(10.3f, 0.2f, 0, 1, 0.6f), At(10, 0.4f, 0.1f, 0.8f, 0.9f)};
    const std::vector<Source> out = Select(in, cam, 16);
    REQUIRE(out.size() == 1);
    CHECK(out[0].radius >= 1.0f);
    CHECK(out[0].strength >= 0.9f);
    CHECK(out[0].strength <= 1.0f);
}

TEST_CASE("Heat haze: apart, far, weak or none are kept apart or dropped", "[graphics][heathaze]")
{
    const float cam[3] = {0, 0, 0};
    std::vector<Source> in = {At(10, 0, 0, 1, 0.8f), At(20, 0, 0, 1, 0.8f), At(1000, 0, 0, 5, 1),
                              At(5, 0, 0, 1, 0.001f), At(6, 0, 0, 0, 1)};
    const std::vector<Source> out = Select(in, cam, 16);
    REQUIRE(out.size() == 2);
    // (the nearer first)
    CHECK(out[0].pos[0] == 10);
}

TEST_CASE("Heat haze: only the ones that matter most, when too many", "[graphics][heathaze]")
{
    const float cam[3] = {0, 0, 0};
    std::vector<Source> in;
    for (int i = 0; i < 20; i++)
    {
        in.push_back(At(10.0f + 10.0f * i, 0, 0, 1, 0.8f));
    }
    const std::vector<Source> out = Select(in, cam, 4);
    REQUIRE(out.size() == 4);
    CHECK(out[3].pos[0] == 40);
}

TEST_CASE("Heat haze: a barrel under a heat shield shimmers less, its muzzle not", "[graphics][heathaze]")
{
    CHECK(BarrelShimmer(0.05f, false, false) == 0);
    CHECK(BarrelShimmer(1.0f, false, false) == 1);
    CHECK(BarrelShimmer(1.0f, true, false) < 0.5f);
    CHECK(BarrelShimmer(1.0f, true, true) == 1);
    CHECK(BarrelShimmer(0.4f, false, false) > BarrelShimmer(0.2f, false, false));
}
